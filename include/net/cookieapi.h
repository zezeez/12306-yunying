#ifndef COOKIEAPI_H
#define COOKIEAPI_H

#include <QNetworkCookieJar>
#include <QNetworkCookie>
#include <QList>
#include <QUrl>

// 会话 Cookie 的持久化。
//
// 存储格式为每行一条：domain 行以 "domain=" 开头，其后是同域下的 Cookie 原始键值行。
// 该文件是明文，仅用于本机免登录；不要把它当作安全存储（见 ARCHITECTURE.md 的已知债务）。
class CookieAPI : public QNetworkCookieJar
{
    Q_OBJECT
public:
    explicit CookieAPI(QObject *parent = nullptr);
    ~CookieAPI() override;

    // 把当前 Cookie 写入缓存目录，失败时静默返回。
    void save() const;

    // 立即把内存中的 Cookie 落盘；Cookie 集发生变化时由 setCookiesFromUrl 调用。
    bool setCookiesFromUrl(const QList<QNetworkCookie> &cookieList, const QUrl &url) override;

private:
    void load();
};

#endif // COOKIEAPI_H
