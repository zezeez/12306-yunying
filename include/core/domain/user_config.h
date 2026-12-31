#ifndef CORE_DOMAIN_USER_CONFIG_H
#define CORE_DOMAIN_USER_CONFIG_H

#include <QString>

// 用户的查询意图与登录身份。
//
// 这两项与「抢票策略」「候补设置」「通知」「支付」是不同领域的事，
// 失效场景：全挤在 data_types.h 里，改一个字段会连带重编二十多个文件。
// 现在按领域拆开，谁要用什么就包含什么。

// 一次查询的出发地/到达地/日期。
struct UserConfig {
    QString staFromName;
    QString staToName;
    // 三字码由站名 + 站点目录推导，属于运行期派生状态；经 ConfigData::setStationCodes
    // 写入，没有配置键也不落盘。
    QString staFromCode;
    QString staToCode;
    QString tourDate;
    // 登录态下的匿名查询：开启后余票查询只带 JSESSIONID（CookieScope::Session），
    // 不带 tk/uamtk 等登录 Cookie；关闭时用 CookieScope::Full 带全部会话 Cookie。
    // 两种作用域都带 JSESSIONID，所以都不会触发 12306 的 error.html 重定向。
    bool anonymousQuery = false;
    // 余票/票价显示是界面状态，不属于配置模型：由 MainWindow 持有并注入控制器。
};

struct UserLoginInfo {
    QString account;
    QString passwd;
    QString userName;
    // 是否记住密码：与密码一起由 ConfigData 持有，取消勾选时要连密文一起清掉。
    bool keepPasswd = false;
};

#endif // CORE_DOMAIN_USER_CONFIG_H
