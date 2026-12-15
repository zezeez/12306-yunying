#ifndef VERSION_H
#define VERSION_H

#define THISVERSION "0.4.0"

// 更新检查与更新包只允许走加密通道、同一个固定域名。
// 不再有明文 HTTP 端点、IP 白名单或"允许明文"例外：那套机制在清单本身
// 可被在途篡改时是循环论证（地址与摘要会被一起换掉）。
#define CHECKUPDATEURL "https://update.your_domain.com/api/checkUpdate"
#define UPDATE_DOWNLOAD_HOST "update.your_domain.com"

// 更新服务端尚未部署：上面的域名目前不可达。设为 1 之前 checkUpdate()
// 不发出站请求，避免每台客户端都去请求一个不存在的地址。
// 签名链与 HTTPS/fail-closed 规则已经就位，服务端就绪后把这个宏改成 1 即可。
// F17：关闭开关意味着真实更新链路没有运行时压力；F01 的语义反转由
// scripts/check_release_packaging.py + tst_update_install 结构门禁兜底，
// 打开开关前必须保持这两道门禁全绿。
#define UPDATE_CHECK_ENABLED 0

#endif // VERSION_H
