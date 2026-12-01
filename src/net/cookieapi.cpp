#include "net/cookieapi.h"

#include <QByteArray>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QTimer>

#include "core/data/appconfig.h"
#include "core/data/sessiondata.h"
#include "core/domain/literals.h"

namespace {
// 单行上限：Cookie 头再长也不会超过这个量级，用它挡住异常文件把内存读爆。
constexpr qint64 kMaxCookieLine = 64 * 1024;
const QString kCookieFilePath = QStringLiteral("/cookies");
// Cookie 变化后合并落盘的延迟：连发请求时只会写一次盘。
constexpr int kCookieSaveDelayMs = 2000;
}  // namespace

CookieAPI::CookieAPI(QObject *parent) : QNetworkCookieJar(parent)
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
    save();
}

void CookieAPI::scheduleSave()
{
    if (m_saveTimer) {
        m_saveTimer->start();
    } else {
        save();
    }
}

void CookieAPI::load()
{
    QFile file(getAppCachePath() + kCookieFilePath);
    if (!file.open(QFile::ReadOnly)) {
        return;
    }

    QList<QNetworkCookie> allCookieList;
    QNetworkCookie cookieParse;
    QString domain;
    QByteArray line = file.readLine(kMaxCookieLine);
    while (!line.isEmpty()) {
        line.truncate(line.length() - 1);  // 去掉行尾换行
        const QString text = QString::fromUtf8(line);
        if (text.startsWith(_("domain="))) {
            domain = text.sliced(7);
        } else if (!line.isEmpty()) {
            QList<QNetworkCookie> cookieList = cookieParse.parseCookies(line);
            for (auto &cookie : cookieList) {
                cookie.setDomain(domain);
            }
            allCookieList.append(cookieList);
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
    const QString path = getAppCachePath() + kCookieFilePath;
    // QSaveFile 写入临时文件后 rename，进程被杀不会留下半截文件导致登录态丢失。
    QSaveFile file(path);
    if (!file.open(QFile::WriteOnly)) {
        qWarning() << "open cookie file for write failed:" << path << file.errorString();
        return;
    }
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);

    QByteArray header;
    QString savedDomain;
    const QList<QNetworkCookie> cookieList = allCookies();
    for (const auto &cookie : cookieList) {
        const QString domain = cookie.domain();
        if (domain != savedDomain) {
            header.append(_("domain=%1\n").arg(domain).toUtf8());
            savedDomain = domain;
        }
        header.append(_("%1; path=%2\n").arg(cookie.toRawForm(QNetworkCookie::NameAndValueOnly), cookie.path()).toUtf8());
    }
    if (!header.isEmpty() && file.write(header) != header.size()) {
        qWarning() << "write cookie file failed:" << path << file.errorString();
        file.cancelWriting();
        return;
    }
    if (!file.commit()) {
        qWarning() << "commit cookie file failed:" << path << file.errorString();
    }
}

bool CookieAPI::setCookiesFromUrl(const QList<QNetworkCookie> &cookieList, const QUrl &url)
{
    const int before = allCookies().size();
    const bool accepted = QNetworkCookieJar::setCookiesFromUrl(cookieList, url);
    if (accepted && allCookies().size() != before) {
        // 合并落盘：延迟窗口内的多次变更只写一次，析构时再兜底写一次。
        scheduleSave();
    }
    return accepted;
}
