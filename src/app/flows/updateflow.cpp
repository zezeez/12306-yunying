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

void UpdateFlow::showUpdateInfo(const core::UpdateInfo &info)
{
    // status = 0 不需要更新 / 1 需要更新 / 2 错误（core::UpdateStatus 已经具名）
    if (info.hasError()) {
        if (!info.errorText.isEmpty()) {
            emit errorOccurred(_("更新失败"), info.errorText);
        }
        return;
    }
    if (!info.hasUpdate()) {
        return;
    }
    // 上一个确认框还在等用户时，新回包只做丢弃：此时再写 m_upgrade 会改掉
    // 用户正在看的那次更新，再 emit 一次会叠出第二个对话框。
    if (m_confirmationPending) {
        return;
    }

    const QString version = info.version;
    const QString downloadUrl = info.downloadUrl;
    const QString sha256 = info.sha256;

    // 版本号会直接拼进安装路径。解析层已经校验过一次，这里再按值判一次：
    // 直接构造的 UpdateInfo（测试、其它调用方）也绕不过这道门。
    if (!info.versionValid || !core::update::isValidVersionString(version)) {
        emit errorOccurred(_("更新失败"), _("服务端返回的版本号不合法，已忽略本次更新。"));
        return;
    }

    // 端到端签名：清单里的下载地址、摘要、版本、平台来自同一条响应，
    // "摘要匹配"只是自证——中间人把地址和摘要一起换掉照样能通过。
    // 只有验过内置公钥签名的清单才允许进入后面的下载与安装。
    if (!info.signatureValid) {
        emit errorOccurred(_("更新失败"), _("更新清单未通过签名校验，已忽略本次更新。"));
        return;
    }

    // 版本回滚保护：被重放的旧清单会让用户装回旧版本。
    if (!version.isEmpty()
        && core::update::compareVersions(version, QString::fromLatin1(THISVERSION)) < 0) {
        emit errorOccurred(_("更新失败"),
                           _("服务端返回的版本低于当前版本，已忽略本次更新。"));
        return;
    }
    // 清单先过一遍校验（地址在允许名单内、有摘要、传输受控）：
    // 过不了就不要提示用户更新，更不要下载。
    if (!m_upgrade->manifestAcceptable(downloadUrl, sha256)) {
        emit errorOccurred(_("更新失败"), _("更新包未通过校验，已忽略本次更新。"));
        return;
    }

    m_upgrade->setNewVersion(version);
    m_upgrade->setUpgradeUrl(downloadUrl);
    m_upgrade->setExpectedSha256(sha256);

    QString msg;
    msg += _("新版本可用，是否更新？\n");
    msg += _("新版本：\n") + version + _("\n");
    msg += _("当前版本：\n") + _(THISVERSION) + _("\n\n");
    msg += _("更新日志：\n") + info.changeLog + _("\n");

    QPointer<UpdateFlow> guard(this);
    m_confirmationPending = true;
    emit confirmationRequested(_("版本更新"), msg, FlowPromptStyle::VersionInfo,
                               [guard](bool yes) {
                                   if (!guard) {
                                       return;
                                   }
                                   guard->m_confirmationPending = false;
                                   if (yes) {
                                       guard->confirm();
                                   }
                               });
}

void UpdateFlow::confirm()
{
    m_confirmationPending = false;
    m_upgrade->prepareUpgrade();
}

} // namespace app
