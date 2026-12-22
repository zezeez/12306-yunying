#include "core/config/data_paths.h"
#include "net/transport/cookieapi.h"

#include <QFile>
#include <QSaveFile>
#include <QTimer>

#include "core/log/log_bus.h"
#include "core/session/sessiondata.h"
#include "core/domain/literals.h"

namespace {
// 单行上限：Cookie 头再长也不会超过这个量级，用它挡住异常文件把内存读爆。
constexpr qint64 kMaxCookieLine = qint64(64) * 1024;
// 延迟构造：QStringLiteral 在静态初始化阶段可能抛异常。
const QString &cookieFileName()
{
    static const QString name = QStringLiteral("/cookies");
    return name;
}
// Cookie 变化后合并落盘的延迟：连发请求时只会写一次盘。
constexpr int kCookieSaveDelayMs = 2000;

// 去掉行尾换行；最后一行可能没有换行符。
void chompNewline(QByteArray &line)
{
    if (line.endsWith('\n')) {
        line.chop(1);
    }
    if (line.endsWith('\r')) {
        line.chop(1);
    }
}
}  // namespace

CookieAPI::CookieAPI(core::LogBus *log, QObject *parent)
    : CookieAPI(log, getAppCachePath(), parent)
{
}

CookieAPI::CookieAPI(core::LogBus *log, const QString &cacheDir, QObject *parent)
    : QNetworkCookieJar(parent), m_cacheDir(cacheDir), m_log(log)
{
    load();
    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(kCookieSaveDelayMs);
    connect(m_saveTimer, &QTimer::timeout, this, [this]() { save(); });
}

CookieAPI::~CookieAPI()
{
    if (m_saveTimer) {
        m_saveTimer->stop();
    }
    // #21：仅在确有未落盘变更时补写，避免每次退出都无条件序列化+写盘。
    if (m_dirty) {
        save();
    }
}

QByteArray CookieAPI::serialize(const QList<QNetworkCookie> &cookieList)
{
    QByteArray content;
    QString savedDomain;
    bool hasDomainLine = false;
    for (const QNetworkCookie &cookie : cookieList) {
        // P1-8：保留 Qt 规范化后的原始 domain（父域带前导点 ".12306.cn"）。
        // 旧实现剥掉前导点、加载时也不 normalize，导致父域 Cookie 重启后退化为
        // host-only "12306.cn"，cookiesForUrl("kyfw.12306.cn") 不再命中。
        // 前导点是区分「父域 Cookie」与「host-only Cookie」的唯一信息，必须落盘保留。
        QString domain = cookie.domain();
        if (!hasDomainLine || domain != savedDomain) {
            content.append(_("domain=%1\n").arg(domain).toUtf8());
            savedDomain = domain;
            hasDomainLine = true;
        }
        // Full 形式带 expires / path / secure / httponly / sameSite。Domain 由
        // 上面的分组行承载，这里清掉：避免同一份信息写两遍，也让没带 Domain
        // 属性的 Cookie 在读回时能套用分组行。
        QNetworkCookie withoutDomain = cookie;
        withoutDomain.setDomain(QString());
        content.append(withoutDomain.toRawForm(QNetworkCookie::Full));
        content.append('\n');
    }
    return content;
}

QByteArray CookieAPI::snapshot() const
{
    return serialize(allCookies());
}

void CookieAPI::markDirtyIfChanged() const
{
    // #21：只做一次序列化（修改后的快照），与上次落盘快照比较。
    // 旧实现在每次修改前后各序列化一次，这里省掉修改前那次。
    const QByteArray now = snapshot();
    if (now == m_lastSavedSnapshot) {
        return;
    }
    m_dirty = true;
    scheduleSave();
}

void CookieAPI::scheduleSave() const
{
    if (m_saveTimer) {
        // 合并落盘：延迟窗口内的多次变更只写一次，析构时再兜底写一次。
        m_saveTimer->start();
    } else {
        save();
    }
}

void CookieAPI::load()
{
    QFile file(m_cacheDir + cookieFileName());
    if (!file.open(QFile::ReadOnly)) {
        return;
    }

    QList<QNetworkCookie> allCookieList;
    QString domain;
    QByteArray line = file.readLine(kMaxCookieLine);
    while (!line.isEmpty()) {
        chompNewline(line);
        if (!line.isEmpty()) {
            const QString text = QString::fromUtf8(line);
            if (text.startsWith(_("domain="))) {
                domain = text.sliced(7);
            } else {
                const QList<QNetworkCookie> parsed = QNetworkCookie::parseCookies(line);
                for (QNetworkCookie cookie : parsed) {
                    // 新版文件已在 Cookie 原始行里写了 Domain；旧版只有分组行。
                    if (cookie.domain().isEmpty()) {
                        cookie.setDomain(domain);
                    }
                    allCookieList.append(cookie);
                }
            }
        }
        line = file.readLine(kMaxCookieLine);
    }
    file.close();

    if (!allCookieList.isEmpty()) {
        setAllCookies(allCookieList);
    }
}

void CookieAPI::save() const
{
    const QString path = m_cacheDir + cookieFileName();
    // QSaveFile 写入临时文件后 rename，进程被杀不会留下半截文件导致登录态丢失。
    QSaveFile file(path);
    if (!file.open(QFile::WriteOnly)) {
        reportError(_("Cookie 文件写入失败，登录态可能无法保留：%1").arg(file.errorString()));
        return;
    }
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);

    const QByteArray content = serialize(allCookies());
    if (!content.isEmpty() && file.write(content) != content.size()) {
        reportError(_("Cookie 文件写入失败，登录态可能无法保留：%1").arg(file.errorString()));
        file.cancelWriting();
        return;
    }
    if (!file.commit()) {
        reportError(_("Cookie 文件写入失败，登录态可能无法保留：%1").arg(file.errorString()));
        return;
    }
    // 记录本次落盘内容：下次修改后只序列化一次即可判断是否需要写盘。
    m_lastSavedSnapshot = content;
    m_dirty = false;
}

void CookieAPI::reportError(const QString &message) const
{
    // Cookie 落盘失败是"下次启动要重新登录"的唯一线索，必须走唯一日志出口。
    if (m_log) {
        m_log->post(message);
    }
}

bool CookieAPI::setCookiesFromUrl(const QList<QNetworkCookie> &cookieList, const QUrl &url)
{
    m_suppressNestedHooks = true;
    const bool accepted = QNetworkCookieJar::setCookiesFromUrl(cookieList, url);
    m_suppressNestedHooks = false;
    if (accepted) {
        markDirtyIfChanged();
    }
    return accepted;
}

bool CookieAPI::insertCookie(const QNetworkCookie &cookie)
{
    if (m_suppressNestedHooks) {
        return QNetworkCookieJar::insertCookie(cookie);
    }
    const bool accepted = QNetworkCookieJar::insertCookie(cookie);
    if (accepted) {
        markDirtyIfChanged();
    }
    return accepted;
}

bool CookieAPI::updateCookie(const QNetworkCookie &cookie)
{
    if (m_suppressNestedHooks) {
        return QNetworkCookieJar::updateCookie(cookie);
    }
    const bool accepted = QNetworkCookieJar::updateCookie(cookie);
    if (accepted) {
        markDirtyIfChanged();
    }
    return accepted;
}

bool CookieAPI::deleteCookie(const QNetworkCookie &cookie)
{
    if (m_suppressNestedHooks) {
        return QNetworkCookieJar::deleteCookie(cookie);
    }
    const bool accepted = QNetworkCookieJar::deleteCookie(cookie);
    if (accepted) {
        markDirtyIfChanged();
    }
    return accepted;
}

bool CookieAPI::captureAnonymousSession()
{
    const QList<QNetworkCookie> cookies = allCookies();
    // 已有登录态 Cookie 时，Jar 里的 JSESSIONID 是登录成功后换发的值，
    // 不能冒充匿名会话快照。
    for (const QNetworkCookie &cookie : cookies) {
        // #21：compare(CaseInsensitive) 不产生 toLower() 的临时 QByteArray 分配。
        const QByteArray name = cookie.name();
        if (name.compare("tk", Qt::CaseInsensitive) == 0
            || name.compare("uamtk", Qt::CaseInsensitive) == 0) {
            // 拒绝即可，不清空已有快照：清空只由 clearAnonymousSession()
            // 在登录态失效时显式负责，避免误调用破坏已捕获的匿名会话。
            return false;
        }
    }
    for (const QNetworkCookie &cookie : cookies) {
        if (cookie.name().compare("JSESSIONID", Qt::CaseInsensitive) == 0 &&
            !cookie.value().isEmpty()) {
            m_anonymousSessionId = cookie.value();
            return true;
        }
    }
    // F04/R2-M8：无 JSESSIONID 时不清空已有快照。清空职责唯一收敛到
    // clearAnonymousSession()（登录态失效时显式调用）；capture 失败只表示
    // "本次没捕到"，不应擦掉此前已成功建立的匿名会话。
    return false;
}

QByteArray CookieAPI::loginSessionId() const
{
    for (const QNetworkCookie &cookie : allCookies()) {
        if (cookie.name().compare("JSESSIONID", Qt::CaseInsensitive) == 0) {
            return cookie.value();
        }
    }
    return QByteArray();
}

bool CookieAPI::hasLoginCookies() const
{
    for (const QNetworkCookie &cookie : allCookies()) {
        // #21：免掉 toLower() 的临时分配，大小写无关比较直接用 compare。
        const QByteArray name = cookie.name();
        if (name.compare("tk", Qt::CaseInsensitive) == 0
            || name.compare("uamtk", Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

bool CookieAPI::deleteCookiesFromUrl(const QUrl &url)
{
    const QList<QNetworkCookie> matches = cookiesForUrl(url);
    bool accepted = false;
    for (const QNetworkCookie &cookie : matches) {
        // 直接走基类删除，落盘由本函数统一标记一次。
        accepted = QNetworkCookieJar::deleteCookie(cookie) || accepted;
    }
    if (accepted) {
        markDirtyIfChanged();
    }
    return accepted;
}
