#ifndef LOGINCONF_H
#define LOGINCONF_H


// 登录态缓存：只在网络线程写（登录/退出流程），界面要显示登录状态请看
// LoginClient 的信号，不要直接读这里——这是一个无锁全局对象。
class LoginConf
{
public:
    LoginConf();
    static LoginConf &instance();

    bool isUamLogin = false;  // 是否统一认证登录
    bool isLoginPasscode = false;  // 是否启用验证码校验登录（仅本地登录）
    bool isSweepLogin = false;  // 统一认证登录情况下是否开启扫码登录
    bool isLogin = false;  // 是否已登录
    bool isMessagePasscode = false;  //是否显示短信验证

};

#endif // LOGINCONF_H
