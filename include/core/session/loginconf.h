#ifndef LOGINCONF_H
#define LOGINCONF_H

// login/conf 回包里的登录方式开关。
//
// 以前这是一个进程级单例（LoginConf::instance()），字段公开、谁都能写：
// 某次"本地端点要求切 UAM"把 isUamLogin 置 true 后没有任何复位点，退出或
// 切换登录方式后会把旧值带进下一轮，于是下一次账号密码登录会莫名其妙走
// UAM。现在它是 LoginClient 的普通成员（值对象），生命周期与登录域一致，
// 不再有无锁的全局可变状态；字段私有，只能经 setFromLoginConfReply()/reset()
// 更新，并由 LoginClient 在网络线程内独占访问。
class LoginConf
{
public:
    // 一次 login/conf 回包的完整结论。finishLogin() 用它决定状态机怎么走。
    void setFromLoginConfReply(bool uamLogin, bool loginPasscode, bool sweepLogin,
                               bool login, bool messagePasscode)
    {
        isUamLogin_ = uamLogin;
        isLoginPasscode_ = loginPasscode;
        isSweepLogin_ = sweepLogin;
        isLogin_ = login;
        isMessagePasscode_ = messagePasscode;
    }

    // 退出登录、回包缺失或新一轮探测开始前清空：任何旧值都不得跨轮次存活。
    void reset() { *this = LoginConf(); }

    bool isUamLogin() const { return isUamLogin_; }
    bool isLoginPasscode() const { return isLoginPasscode_; }
    bool isSweepLogin() const { return isSweepLogin_; }
    bool isLogin() const { return isLogin_; }
    bool isMessagePasscode() const { return isMessagePasscode_; }

private:
    bool isUamLogin_ = false;        // 是否统一认证登录
    bool isLoginPasscode_ = false;   // 是否启用验证码校验登录（仅本地登录）
    bool isSweepLogin_ = false;      // 统一认证登录情况下是否开启扫码登录
    bool isLogin_ = false;           // 是否已登录
    bool isMessagePasscode_ = false; // 是否显示短信验证
};

#endif // LOGINCONF_H
