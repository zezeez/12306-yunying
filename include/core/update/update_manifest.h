#ifndef CORE_UPDATE_UPDATE_MANIFEST_H
#define CORE_UPDATE_UPDATE_MANIFEST_H

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace core::update {

// 更新清单能不能用。清单由服务端下发，客户端在使用前逐条判定。
enum class ManifestVerdict {
    Ok,
    EmptyUrl,         // 清单没给下载地址
    MalformedUrl,     // 地址非法或没有主机
    UntrustedHost,    // 下载主机不在允许名单里
    InsecureTransport, // 明文传输，且该主机不在"允许明文"名单里
    MissingDigest,    // 清单没给摘要
    MalformedDigest   // 摘要不是 64 位十六进制
};

// 校验更新清单的下载地址与摘要：
//  - 下载地址必须落在允许提供更新包的主机名单里（清单说去哪下，就只能去名单里的机器）；
//  - 除明确允许明文的主机外，传输必须是 https；
//  - 摘要必须存在且是 64 位十六进制——没有摘要就装，等于没校验。
ManifestVerdict checkUpdateManifest(const QString &downloadUrl, const QString &sha256,
                                    const QStringList &allowedHosts,
                                    const QStringList &insecureHosts);

// 摘要是否匹配（十六进制大小写不敏感）。摘要格式不合法一律判不匹配。
bool digestMatches(const QString &expectedSha256, const QByteArray &content);

// 摘要是否匹配**文件**（流式计算，不把整个文件读进内存）。
//
// 更新包可能上百 MB：把它 readAll 进内存再算摘要，峰值是包大小的两倍。
// 落盘之后按块流式算，内存占用与包大小无关。
bool digestMatchesFile(const QString &expectedSha256, const QString &filePath);

// 版本号比较：按 "." 分段比数字（"0.10.0" > "0.9.0"）。返回 <0 / 0 / >0。
int compareVersions(const QString &left, const QString &right);

// 候选版本是否比当前版本新。用于挡住被重放的旧清单（版本回滚）。
bool isNewerVersion(const QString &candidate, const QString &current);

} // namespace core::update

#endif // CORE_UPDATE_UPDATE_MANIFEST_H
