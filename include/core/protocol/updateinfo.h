#ifndef CORE_PROTOCOL_UPDATEINFO_H
#define CORE_PROTOCOL_UPDATEINFO_H

#include <QMetaType>
#include <QString>
#include <QVariantMap>

namespace core {

// 更新检查的结果状态。
//
// 服务端用 status 字段表达三件事：无需更新、有新版本、检查出错。
// 以前界面直接 switch 一个裸整数，0/1/2 的含义只写在注释里；
// 现在它是一个具名枚举。
enum class UpdateStatus {
    UpToDate = 0, // 不需要更新
    Available = 1, // 有新版本
    Failed = 2,    // 检查本身出错
};

// 一次更新检查的结果。
//
// 以前界面拿的是整份 QVariantMap：自己摸 "status" 判分支、自己摸 "verInfo"
// 里的四个字段、自己摸 "msg" 取错误说明。键名拼错只会静默拿到空串。
// 现在解析在 core 做一次，界面拿到的都是有名字的字段。
struct UpdateInfo {
    UpdateStatus status = UpdateStatus::UpToDate;

    // status == Available 时有效：
    QString version;     // 新版本号
    QString downloadUrl; // 更新包地址
    QString sha256;      // 更新包摘要
    QString changeLog;   // 更新日志

    // status == Failed 时有效：服务端给的说明。
    QString errorText;

    bool hasUpdate() const { return status == UpdateStatus::Available; }
    bool hasError() const { return status == UpdateStatus::Failed; }

    static UpdateInfo parse(const QVariantMap &payload)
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
        result.errorText = payload.value(QStringLiteral("msg")).toString();
        return result;
    }
};

} // namespace core

Q_DECLARE_METATYPE(core::UpdateInfo)

#endif // CORE_PROTOCOL_UPDATEINFO_H
