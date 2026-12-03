#ifndef CORE_DOMAIN_APP_CONSTANTS_H
#define CORE_DOMAIN_APP_CONSTANTS_H

// 12306 登录协议内置的 SM4 密钥（前端 js 里也是明文）。
// 本地"记住密码"复用同一把密钥，只是混淆而不是加密：能读到本机配置文件的人
// 同样能解出明文，不要把它当作安全存储。
// 它不属于协议端点，故与 net/common/endpoints.h 分开；platform/secret_store.cpp 使用。
#define SM4_KEY_SECRET "tiekeyuankp12306"

#endif // CORE_DOMAIN_APP_CONSTANTS_H
