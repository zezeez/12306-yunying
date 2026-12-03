#include "app/flows/updateflow.h"

#include "net/contracts/isupportservice.h"
#include "core/domain/literals.h"
#include "version.h"

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace app {

UpdateFlow::UpdateFlow(net::NetworkExecutor *executor, ISupportService *support, QWidget *dialogParent, QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_support(support)
    , m_dialogParent(dialogParent)
    , m_upgrade(executor, support)
{
    m_upgrade.wireServiceEvents();
}

void UpdateFlow::showUpdateInfo(const QVariantMap &varMap)
{
    // status = 0 不需要更新
    // status = 1 需要更新
    // status = 2 错误
    int status = varMap[_("status")].toInt();
    QString msg;
    //QString url;
    QVariantMap verInfo;
    //QMessageBox::StandardButton button;
    QLabel *msgLabel;
    QScrollArea *scrollArea;
    QDialog dialog;
    QVBoxLayout vlayout;
    QHBoxLayout hlayout;
    QPushButton yes(tr("是")), no(tr("否"));

    switch (status) {
    case 0:
        break;
    case 1:
        verInfo = varMap[_("verInfo")].toMap();
        m_upgrade.setNewVersion(verInfo[_("version")].toString());
        m_upgrade.setUpgradeUrl(verInfo[_("downloadUrl")].toString());
        // 新协议字段：包内容 SHA-256。服务端没给就留空，由 UpgradeManager 决定策略。
        m_upgrade.setExpectedSha256(verInfo[_("sha256")].toString());
        msg += _("新版本可用，是否更新？\n");
        msg += _("新版本：\n") + verInfo[_("version")].toString() + _("\n");
        msg += _("当前版本：\n") + _(THISVERSION) + _("\n\n");
        msg += _("更新日志：\n") + verInfo[_("changeLog")].toString() + _("\n");
        msgLabel = new QLabel;
        msgLabel->setText(msg);
        msgLabel->setMargin(10);
        scrollArea = new QScrollArea;
        scrollArea->setWidget(msgLabel);
        vlayout.addWidget(scrollArea);
        connect(&yes, &QPushButton::clicked, this, [&dialog, this]() {
            dialog.close();
            confirm();
        });
        connect(&no, &QPushButton::clicked, &dialog, [&dialog]() {
            dialog.close();
        });
        hlayout.addStretch();
        hlayout.addWidget(&yes);
        hlayout.addWidget(&no);
        hlayout.addStretch();
        vlayout.addLayout(&hlayout);
        dialog.setLayout(&vlayout);
        dialog.setStyleSheet("QDialog { background-color: #EEE9E9; }"
                             "QLabel { background-color: #F5F5F5; } "
                             "QScrollArea { background-color: #F5F5F5; }");
        dialog.resize(300, 300);
        dialog.exec();

        // msgLabel would be destroyed when destroying scrollArea
        delete scrollArea;

        /*button = QMessageBox::information(this, _("版本更新"), msg, QMessageBox::Yes | QMessageBox::No);
        if (button == QMessageBox::Yes) {
            url = verInfo[_("downloadUrl")].toString();
            QDesktopServices::openUrl(QUrl(url));
        }*/
        break;
    case 2:
        msg = varMap[_("msg")].toString();
        if (!msg.isEmpty()) {
             QMessageBox::warning(m_dialogParent, _("更新失败"), msg);
        }
        break;
    default:
        break;
    }
}

void UpdateFlow::confirm()
{
    m_upgrade.prepareUpgrade();
}
} // namespace app
