#include "app/flows/updateflow.h"

#include "app/services/iupgradecontroller.h"
#include "core/domain/literals.h"
#include "core/update/update_manifest.h"
#include "version.h"

#include <QPointer>

namespace app {

UpdateFlow::UpdateFlow(IUpgradeController *upgrade, QObject *parent)
    : QObject(parent)
    , m_upgrade(upgrade)
{
    m_upgrade->wireServiceEvents();
}

void UpdateFlow::showUpdateInfo(const QVariantMap &varMap)
{
    // status = 0 不需要更新 / 1 需要更新 / 2 错误
    switch (varMap[_("status")].toInt()) {
    case 0:
        break;
    case 1: {
        const QVariantMap verInfo = varMap[_("verInfo")].toMap();
        const QString version = verInfo[_("version")].toString();
        const QString downloadUrl = verInfo[_("downloadUrl")].toString();
        const QString sha256 = verInfo[_("sha256")].toString();

        // 版本回滚保护：被重放的旧清单会让用户装回旧版本。
        if (!version.isEmpty()
            && core::update::compareVersions(version, QString::fromLatin1(THISVERSION)) < 0) {
            emit errorOccurred(_("更新失败"),
                               _("服务端返回的版本低于当前版本，已忽略本次更新。"));
            break;
        }
        // 清单先过一遍校验（地址在允许名单内、有摘要、传输受控）：
        // 过不了就不要提示用户更新，更不要下载。
        if (!m_upgrade->manifestAcceptable(downloadUrl, sha256)) {
            emit errorOccurred(_("更新失败"), _("更新包未通过校验，已忽略本次更新。"));
            break;
        }

        m_upgrade->setNewVersion(version);
        m_upgrade->setUpgradeUrl(downloadUrl);
        m_upgrade->setExpectedSha256(sha256);

        QString msg;
        msg += _("新版本可用，是否更新？\n");
        msg += _("新版本：\n") + verInfo[_("version")].toString() + _("\n");
        msg += _("当前版本：\n") + _(THISVERSION) + _("\n\n");
        msg += _("更新日志：\n") + verInfo[_("changeLog")].toString() + _("\n");

        QPointer<UpdateFlow> guard(this);
        emit confirmationRequested(_("版本更新"), msg, FlowPromptStyle::VersionInfo,
                                   [guard](bool yes) {
                                       if (yes && guard) {
                                           guard->confirm();
                                       }
                                   });
        break;
    }
    case 2: {
        const QString msg = varMap[_("msg")].toString();
        if (!msg.isEmpty()) {
            emit errorOccurred(_("更新失败"), msg);
        }
        break;
    }
    default:
        break;
    }
}

void UpdateFlow::confirm()
{
    m_upgrade->prepareUpgrade();
}

} // namespace app
