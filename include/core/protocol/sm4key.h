#ifndef CORE_PROTOCOL_SM4KEY_H
#define CORE_PROTOCOL_SM4KEY_H

// 12306 登录协议内置的 SM4 密钥（前端 js 里也是明文）。
//
// 本地"记住密码"复用同一把密钥，只是混淆而不是加密：能读到本机配置文件的人
// 同样能解出明文，不要把它当作安全存储。
//
// 它既不是端点也不是界面常量，而是协议编解码的一部分，所以放在 core/protocol
// ——网络层的登录请求与 app 层的本地存储都要用，但两边都不该各自藏一份。
// （失效场景：它放在 core/domain/app_constants.h：名字叫 app 常量，却让 core 层
// 白白背上一把协议密钥）
#define SM4_KEY_SECRET "tiekeyuankp12306"

#endif // CORE_PROTOCOL_SM4KEY_H
