#include "app/flows/updateflow.h"

#include "app/services/iupgradecontroller.h"
#include "core/domain/literals.h"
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
        m_upgrade->setNewVersion(verInfo[_("version")].toString());
        m_upgrade->setUpgradeUrl(verInfo[_("downloadUrl")].toString());
        // 新协议字段：包内容 SHA-256。服务端没给就留空，由 UpgradeManager 决定策略。
        m_upgrade->setExpectedSha256(verInfo[_("sha256")].toString());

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
