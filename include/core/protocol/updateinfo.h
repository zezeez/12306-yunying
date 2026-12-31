#ifndef CORE_PROTOCOL_UPDATEINFO_H
#define CORE_PROTOCOL_UPDATEINFO_H

#include "core/update/ed25519.h"
#include "core/update/update_manifest.h"

#include <QMetaType>
#include <QString>
#include <QVariantMap>

namespace core {

// 更新检查的结果状态。
//
// 服务端用 status 字段表达三件事：无需更新、有新版本、检查出错。
// 失效场景：界面直接 switch 一个裸整数，0/1/2 的含义只写在注释里；
// 现在它是一个具名枚举。
enum class UpdateStatus {
    UpToDate = 0, // 不需要更新
    Available = 1, // 有新版本
    Failed = 2,    // 检查本身出错
};

// 一次更新检查的结果。
//
// 失效场景：界面拿的是整份 QVariantMap：自己摸 "status" 判分支、自己摸 "verInfo"
// 里的四个字段、自己摸 "msg" 取错误说明。键名拼错只会静默拿到空串。
// 现在解析在 core 做一次，界面拿到的都是有名字的字段。
struct UpdateInfo {
    UpdateStatus status = UpdateStatus::UpToDate;

    // status == Available 时有效：
    QString version;     // 新版本号
    QString downloadUrl; // 更新包地址
    QString sha256;      // 更新包摘要
    QString changeLog;   // 更新日志（只用于展示，不进签名）
    // 服务端对规范消息的 Ed25519 签名，base64 编码。
    QString signature;

    // status == Failed 时有效：服务端给的说明。
    QString errorText;

    // version 是否通过了安全格式校验。非法版本号直接拒绝，不能进入路径拼接。
    bool versionValid = true;
    // 清单签名是否验过。默认 false（fail-closed）：只有 parse 用内置公钥
    // 验过签的"有新版本"清单才是 true。直接构造的 UpdateInfo 不得绕过这道门。
    bool signatureValid = false;

    bool hasUpdate() const { return status == UpdateStatus::Available; }
    bool hasError() const { return status == UpdateStatus::Failed; }

    // platform 来自客户端本地而不是清单：签名必须覆盖"这次更新是给哪个平台
    // 的"，否则攻击者可以把 Linux 包签给 Windows 用户。
    static UpdateInfo parse(const QVariantMap &payload, const QString &platform)
    {
        UpdateInfo result;
        const int rawStatus = payload.value(QStringLiteral("status")).toInt();
        switch (rawStatus) {
        case 1:
            result.status = UpdateStatus::Available;
            break;
        case 2:
            result.status = UpdateStatus::Failed;
            break;
        default:
            result.status = UpdateStatus::UpToDate;
            break;
        }

        const QVariantMap verInfo = payload.value(QStringLiteral("verInfo")).toMap();
        result.version = verInfo.value(QStringLiteral("version")).toString();
        result.downloadUrl = verInfo.value(QStringLiteral("downloadUrl")).toString();
        result.sha256 = verInfo.value(QStringLiteral("sha256")).toString();
        result.changeLog = verInfo.value(QStringLiteral("changeLog")).toString();
        result.signature = verInfo.value(QStringLiteral("signature")).toString();
        result.errorText = payload.value(QStringLiteral("msg")).toString();

        // 服务端在世界各种版本的协议里都不可信：版本号在解析处就定生死。
        result.versionValid = core::update::isValidVersionString(result.version);

        // 端到端验签：摘要和下载地址都来自同一份清单，只有签名能证明它们
        // 确实由持有内置私钥的更新服务发出。校验失败时不清除字段——日志与
        // 诊断仍能看到服务端给了什么，但 signatureValid=false 会挡住安装。
        if (result.status == UpdateStatus::Available) {
            const QByteArray message = core::update::manifestSigningMessage(
                result.version, result.downloadUrl, result.sha256, platform);
            result.signatureValid = !message.isEmpty()
                && core::update::verifyEd25519(
                       message, QByteArray::fromBase64(result.signature.toLatin1()),
                       core::update::trustedUpdatePublicKey());
        } else {
            // 无需更新 / 检查出错时没有 verInfo，不参与安装决策。
            result.signatureValid = true;
        }
        return result;
    }
};

} // namespace core

Q_DECLARE_METATYPE(core::UpdateInfo)

#endif // CORE_PROTOCOL_UPDATEINFO_H
