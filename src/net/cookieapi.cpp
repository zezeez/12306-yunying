#include "net/cookieapi.h"

#include <QByteArray>
#include <QDir>
#include <QFile>

#include "core/data/appdata.h"
#include "core/domain/literals.h"

namespace {
// 单行上限：Cookie 头再长也不会超过这个量级，用它挡住异常文件把内存读爆。
constexpr qint64 kMaxCookieLine = 64 * 1024;
const QString kCookieFilePath = QStringLiteral("/cookies");
}  // namespace

CookieAPI::CookieAPI(QObject *parent) : QNetworkCookieJar(parent)
{
    load();
}

CookieAPI::~CookieAPI()
{
    save();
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
    QFile file(getAppCachePath() + kCookieFilePath);
    if (!file.open(QFile::WriteOnly | QFile::Truncate)) {
        return;
    }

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
    if (!header.isEmpty()) {
        file.write(header);
    }
    file.close();
}

bool CookieAPI::setCookiesFromUrl(const QList<QNetworkCookie> &cookieList, const QUrl &url)
{
    const int before = allCookies().size();
    const bool accepted = QNetworkCookieJar::setCookiesFromUrl(cookieList, url);
    if (accepted && allCookies().size() != before) {
        // 每次收到新 Cookie 就落盘：程序被强杀时也不会丢掉整段登录态。
        save();
    }
    return accepted;
}
