#ifndef CORE_UPDATE_UPDATE_MANIFEST_H
#define CORE_UPDATE_UPDATE_MANIFEST_H

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace core::update {

// 更新清单能不能用。清单由服务端下发，客户端在使用前逐条判定。
enum class ManifestVerdict {
    Ok,
    EmptyUrl,          // 清单没给下载地址
    MalformedUrl,      // 地址非法或没有主机
    UntrustedHost,     // 下载主机不是内置的更新域名
    InsecureTransport, // 明文传输：一律拒绝，没有例外
    MissingDigest,     // 清单没给摘要
    MalformedDigest    // 摘要不是 64 位十六进制
};

// 校验更新清单的下载地址与摘要（fail-closed）：
//  - 下载地址主机必须等于内置的 UPDATE_DOWNLOAD_HOST（见 version.h）；
//  - 传输必须是 https，不存在"允许明文"的例外主机；
//  - 摘要必须存在且是 64 位十六进制——没有摘要就装，等于没校验。
//
// 注意：这只保证"地址本身可信"。地址与摘要同样来自清单，清单必须用
// core::update::verifyEd25519 验签后才允许走到这里（见 UpdateInfo::parse）。
ManifestVerdict checkUpdateManifest(const QString &downloadUrl, const QString &sha256);

// 摘要是否匹配（十六进制大小写不敏感）。摘要格式不合法一律判不匹配。
bool digestMatches(const QString &expectedSha256, const QByteArray &content);

// 摘要是否匹配**文件**（流式计算，不把整个文件读进内存）。
//
// 更新包可能上百 MB：把它 readAll 进内存再算摘要，峰值是包大小的两倍。
// 落盘之后按块流式算，内存占用与包大小无关。
bool digestMatchesFile(const QString &expectedSha256, const QString &filePath);

// 版本号格式是否安全可用作目录名。
//
// 服务端下发的版本号会直接拼进暂存目录、目标目录、版本指针和启动命令。
// 这里只允许 ASCII 数字点分格式，末尾可带 -rcN；任何分隔符、路径片段、
// 空白或非 ASCII 字符都拒绝，避免 "x/../../evil" 逃出安装根目录。
bool isValidVersionString(const QString &version);

// 版本号比较：按 "." 分段比数字（"0.10.0" > "0.9.0"）。返回 <0 / 0 / >0。
int compareVersions(const QString &left, const QString &right);

// 候选版本是否比当前版本新。用于挡住被重放的旧清单（版本回滚）。
bool isNewerVersion(const QString &candidate, const QString &current);

} // namespace core::update

#endif // CORE_UPDATE_UPDATE_MANIFEST_H
