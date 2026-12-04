#ifndef VERSION_H
#define VERSION_H

#define THISVERSION "0.4.0"
#define CHECKUPDATEURL "http://101.201.78.185:8080/api/checkUpdate"
// 明文 HTTP 更新只允许这一台主机；其余下载地址必须是 HTTPS（见 UpgradeManager）。
#define CHECKUPDATEHOST "101.201.78.185"
// 允许提供更新包的主机（逗号分隔）。更新清单里的下载地址主机必须落在名单内：
// 清单本身走的是未加密的通道，若地址可以随便填，更新包就能被指向任意第三方站点。
#define UPDATE_DOWNLOAD_HOSTS "101.201.78.185"
// 允许明文传输的下载主机（更新服务还没上 HTTPS）。名单外的主机一律要求 https。
#define UPDATE_INSECURE_HOSTS "101.201.78.185"

#endif // VERSION_H
