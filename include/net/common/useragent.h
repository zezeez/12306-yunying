#ifndef NET_COMMON_USERAGENT_H
#define NET_COMMON_USERAGENT_H

// 请求头里的 User-Agent。12306 端点对客户端标识敏感，与端点常量同属协议层。
//
// 单独成头是因为它被 net/transport/http_request.h（值类型头）需要，
// 而 http_request.h 不该为此把整个端点表拖进来——那会让一个请求构造器
// 依赖上全部协议地址。
#define USERAGENT "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36"

#endif // NET_COMMON_USERAGENT_H
