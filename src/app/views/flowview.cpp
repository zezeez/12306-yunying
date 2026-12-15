#include "app/views/flowview.h"

#include "app/views/dialogs/logindialog.h"
#include "core/domain/literals.h"
#include "net/contracts/iloginservice.h"
#include "net/transport/networkexecutor.h"

#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QMetaType>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <QWidget>

namespace app {

FlowView::FlowView(net::NetworkExecutor *executor, ILoginService *login, const ConfigData *config,
                   core::ConfigService &configService, QWidget *window, QObject *parent)
    : QObject(parent)
    , m_window(window)
    , m_loginDialog(new LoginDialog(executor, login, config, configService, window))
{
    qRegisterMetaType<FlowConfirmation>("FlowConfirmation");
    qRegisterMetaType<FlowPromptStyle>("FlowPromptStyle");
    m_loginDialog->wireServiceEvents();
}

void FlowView::showConfirmation(const QString &title, const QString &question,
                                FlowPromptStyle style, const FlowConfirmation &onYes)
{
    if (style == FlowPromptStyle::VersionInfo) {
        showVersionDialog(title, question, onYes);
        return;
    }
    if (style == FlowPromptStyle::Question) {
        // 抢票是有副作用的操作：确认放在结果区顶部，默认焦点在"取消"，
        // 用户仍能看表格、看日志、按停止；回调由主窗口在用户选择后调用。
        emit inlineConfirmationRequested(title, question, style, onYes);
        return;
    }

    const QMessageBox::Icon icon = style == FlowPromptStyle::Warning
                                       ? QMessageBox::Warning
                                       : QMessageBox::Information;
    QMessageBox box(icon, title, question, QMessageBox::Yes | QMessageBox::No, m_window);
    box.setTextFormat(style == FlowPromptStyle::Question ? Qt::RichText : Qt::AutoText);
    const bool yes = box.exec() == QMessageBox::Yes;
    if (onYes) {
        onYes(yes);
    }
}

void FlowView::showError(const QString &title, const QString &message)
{
    // 抢票过程中的错误若弹模态框会挡住横幅、进度和停止入口；
    // 改为结果区可关闭的横幅，重复错误只覆盖同一条。
    emit inlineErrorRequested(title, message);
}

void FlowView::setUpLoginPage()
{
    m_loginDialog->setUp();
}

void FlowView::showLoginPage(bool show)
{
    if (show) {
        m_loginDialog->reset();
        m_loginDialog->show();
    } else {
        m_loginDialog->hide();
    }
}

void FlowView::showVersionDialog(const QString &title, const QString &message,
                                 const FlowConfirmation &onYes)
{
    QDialog dialog(m_window);
    dialog.setWindowTitle(title);

    QVBoxLayout vlayout(&dialog);
    QScrollArea scrollArea(&dialog);
    scrollArea.setObjectName(QStringLiteral("dialogScrollArea"));
    scrollArea.setFrameShape(QFrame::NoFrame);
    scrollArea.setWidgetResizable(true);
    QLabel label(&scrollArea);
    label.setObjectName(QStringLiteral("dialogText"));
    label.setText(message);
    label.setWordWrap(true);
    label.setAlignment(Qt::AlignLeft | Qt::AlignTop);
    label.setTextInteractionFlags(Qt::TextBrowserInteraction);
    scrollArea.setWidget(&label);
    vlayout.addWidget(&scrollArea);

    QPushButton yes(tr("是"), &dialog);
    yes.setObjectName(QStringLiteral("primaryButton"));
    QPushButton no(tr("否"), &dialog);
    no.setObjectName(QStringLiteral("secondaryButton"));
    connect(&yes, &QPushButton::clicked, &dialog, [&dialog, &onYes]() {
        dialog.accept();
        if (onYes) {
            onYes(true);
        }
    });
    connect(&no, &QPushButton::clicked, &dialog, [&dialog, &onYes]() {
        dialog.reject();
        if (onYes) {
            onYes(false);
        }
    });

    QHBoxLayout hlayout;
    hlayout.addStretch();
    hlayout.addWidget(&yes);
    hlayout.addWidget(&no);
    hlayout.addStretch();
    vlayout.addLayout(&hlayout);

    // 对话框底色、卡片与按钮全部复用 main.qss，不再写内联颜色。
    dialog.resize(360, 300);
    dialog.exec();
}

void FlowView::showStopStationTable(const QString &title, const core::StopStationTable &stopTable)
{
    // F31：single-flight。exec() 会重入事件循环，期间同一回包链可能再次投递
    // 本站表格；重复打开会叠出多层模态循环。用 RAII 保证异常/提前返回也复位。
    if (m_stopStationDialogOpen) {
        return;
    }
    m_stopStationDialogOpen = true;
    struct DialogGuard {
        bool &flag;
        ~DialogGuard() { flag = false; }
    } guard{m_stopStationDialogOpen};

    const QVector<core::StopStationRow> &rows = stopTable.rows;
    if (rows.isEmpty()) {
        return;
    }

    const QStringList headers = {
        _("站序"), _("站名"), _("到站时间"), _("出站时间"), _("停靠时间")
    };

    QDialog dialog(m_window);
    dialog.setWindowTitle(title);
    QVBoxLayout layout(&dialog);
    QTableWidget table(static_cast<int>(rows.size()), static_cast<int>(headers.size()), &dialog);
    table.setHorizontalHeaderLabels(headers);
    table.setSelectionMode(QAbstractItemView::NoSelection);
    table.setEditTriggers(QAbstractItemView::NoEditTriggers);

    // 车次号、起讫站、车种与空调标记：协议里它们只在首行，现在由 core 提出来，
    // 界面直接拼摘要行。
    QString disp;
    disp += stopTable.trainCode + _("  ");
    disp += stopTable.startStationName + _("->");
    disp += stopTable.endStationName + _("  ");
    const QString trainClass = stopTable.trainClassName;
    disp += trainClass.isEmpty() ? _("  ") : trainClass + _("  ");
    disp += stopTable.airConditioned ? _("有空调") : _("无空调");

    for (int i = 0; i < rows.size(); ++i) {
        const core::StopStationRow &row = rows.at(i);
        const QStringList values = {
            row.stationNo, row.stationName, row.arriveTime, row.startTime, row.stopoverTime
        };
        for (int j = 0; j < values.size(); ++j) {
            const QString &value = values.at(j);
            auto *item = new QTableWidgetItem(value);
            item->setToolTip(value);
            table.setItem(i, j, item);
        }
    }
    table.horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    layout.addWidget(new QLabel(disp, &dialog));
    layout.addWidget(&table);
    dialog.resize(350, 250);
    dialog.exec();
}

} // namespace app
