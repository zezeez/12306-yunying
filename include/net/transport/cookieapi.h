#ifndef COOKIEAPI_H
#define COOKIEAPI_H

#include <QByteArray>
#include <QList>
#include <QNetworkCookie>
#include <QNetworkCookieJar>
#include <QString>
#include <QUrl>

class QTimer;
namespace core { class LogBus; }

// 会话 Cookie 的持久化。
//
// 存储格式：每行一条 Cookie，域由前一行 "domain=" 分组行承载：
//   domain=kyfw.12306.cn
//   tst_token=abc; expires=...; path=/; secure; httponly
// 完整属性（expires / path / secure / httponly / sameSite）写在 Cookie 原始行里，
// 读回时用 QNetworkCookie::parseCookies() 还原；分组行只在 Cookie 自己没有
// Domain 属性时兜底，并继续兼容旧版的 "name=value; path=..." 文件。
// 该文件是明文，仅用于本机免登录；不要把它当作安全存储（见 docs/ARCHITECTURE.md 已知债务）。
class CookieAPI : public QNetworkCookieJar
{
    Q_OBJECT
public:
    // log 是日志总线的注入点（可为空）：Cookie 落盘失败是用户唯一能感知
    // "登录态没保住"的线索，它必须走唯一出口，而不是 qWarning 进 stderr。
    explicit CookieAPI(core::LogBus *log = nullptr, QObject *parent = nullptr);
    // 隔离测试用：指定持久化目录，文件名仍固定为 /cookies。
    explicit CookieAPI(core::LogBus *log, const QString &cacheDir, QObject *parent = nullptr);
    ~CookieAPI() override;

    // 把当前 Cookie 原子写入缓存目录（临时文件 + rename），失败时记警告。
    void save() const;

    // 会改变 Cookie 集合的操作只置脏标记并去抖落盘；不再为每次修改做
    // 修改前/修改后两次全量序列化（那是网络线程上的一份大 QByteArray 拷贝）。
    bool setCookiesFromUrl(const QList<QNetworkCookie> &cookieList, const QUrl &url) override;
    bool insertCookie(const QNetworkCookie &cookie) override;
    bool updateCookie(const QNetworkCookie &cookie) override;
    bool deleteCookie(const QNetworkCookie &cookie) override;
    // Qt 6 移除了 QNetworkCookieJar::deleteCookiesFromUrl()，这里用 cookiesForUrl()
    // + deleteCookie() 保持同样的按 URL 清理语义和落盘钩子。
    bool deleteCookiesFromUrl(const QUrl &url);

    // 匿名会话 JSESSIONID 快照。Jar 合并后登录会换发 JSESSIONID，覆盖
    // initLoginCookie 阶段下发的匿名值；Session 作用域必须带匿名值才能真正
    // 做到"登录态下的匿名查询"。该快照独立于 Jar、不落盘：
    //   captureAnonymousSession(): 在匿名阶段（initLoginCookie 回包后）取当前
    //     JSESSIONID 存快照；若 Jar 里已有 tk/uamtk 说明已进入登录态，拒绝捕获。
    //   anonymousSessionId(): 供 NetworkAdapter 手动拼 Session Cookie 头；空值
    //     表示尚未建立——此时 Session 失败关闭，绝不使用 Jar 里的登录 JSESSIONID。
    //   clearAnonymousSession(): 登录态失效时清空，由匿名引导按需重新建立。
    // 注意：captureAnonymousSession() 只适用于「Jar 确实没有登录 Cookie 的匿名
    // 阶段」。记住登录重启后 Jar 里已有 tk/uamtk，它必然拒绝且不会读回包，
    // 不能当作引导入口；那种场景走 HttpRequest::anonymousSessionBootstrap()。
    bool captureAnonymousSession();
    QByteArray anonymousSessionId() const { return m_anonymousSessionId; }
    // 登录态指纹：刷新匿名快照时用它拒绝服务端回显的登录 JSESSIONID，
    // 避免把"假恢复"当成新匿名会话接受。
    QByteArray loginSessionId() const;
    bool hasLoginCookies() const;
    // 匿名引导回包或 Session 查询回包换发了 JSESSIONID，用新值建立/刷新快照：
    // 只写内存快照，不进 Jar、不落盘——等价于旧版 nam2 独立 Jar 里回包
    // Set-Cookie 自动更新匿名会话，而登录态 Jar 完全不受影响。
    void setAnonymousSessionId(const QByteArray &id) { m_anonymousSessionId = id; }
    void clearAnonymousSession() { m_anonymousSessionId.clear(); }

private:
    void load();
    void scheduleSave() const;
    // #21：修改后只序列化一次，与上次落盘快照比较；相同则不写盘。
    // 旧实现要序列化两次（修改前 + 修改后），这里去掉修改前那次。
    void markDirtyIfChanged() const;
    // 落盘失败统一从这里报，保证每条都走同一个日志出口。
    void reportError(const QString &message) const;
    static QByteArray serialize(const QList<QNetworkCookie> &cookieList);
    QByteArray snapshot() const;

    QString m_cacheDir;
    // 匿名会话 JSESSIONID，纯内存，不进 allCookies()、不落盘。
    QByteArray m_anonymousSessionId;
    QTimer *m_saveTimer = nullptr;
    // #21：上次成功落盘的快照。mutable 因为 markDirtyIfChanged()/save() 是 const。
    mutable QByteArray m_lastSavedSnapshot;
    mutable bool m_dirty = false;
    // 日志总线：落盘失败必须让用户看见（可为空表示调用方不关心）。
    core::LogBus *m_log = nullptr;
    // Qt 6 的 setCookiesFromUrl() 会回调 insertCookie/deleteCookie 虚方法，
    // 期间要跳过子钩子，避免一次逻辑变更触发多次落盘。
    bool m_suppressNestedHooks = false;
};

#endif // COOKIEAPI_H
