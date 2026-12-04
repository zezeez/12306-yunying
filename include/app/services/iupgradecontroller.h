#ifndef APP_IUPGRADECONTROLLER_H
#define APP_IUPGRADECONTROLLER_H

#include <QString>

// 升级动作的窄接口：UpdateFlow 只决定"要不要更新"，真正的下载/安装由实现负责。
// 实现（UpgradeManager）持有 QProgressDialog，所以必须留在 view 侧构造；
// 单测用一个记录调用的假实现即可，不需要任何 GUI 依赖。
class IUpgradeController
{
public:
    virtual ~IUpgradeController() = default;
    virtual void wireServiceEvents() = 0;
    virtual void setNewVersion(const QString &newVer) = 0;
    virtual void setUpgradeUrl(const QString &url) = 0;
    virtual void setExpectedSha256(const QString &hash) = 0;
    virtual void prepareUpgrade() = 0;
    // 这份更新清单能不能用（下载地址在允许名单内、有摘要、传输受控）。
    // 判定规则由实现给出（core::update::checkUpdateManifest），
    // 流程只负责在提示用户之前先问一句。
    virtual bool manifestAcceptable(const QString &downloadUrl, const QString &sha256) const = 0;
};

#endif // APP_IUPGRADECONTROLLER_H
