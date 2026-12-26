#include "app/views/flowview.h"

#include "app/views/dialogs/logindialog.h"
#include "core/domain/literals.h"
#include "net/contracts/iloginservice.h"
#include "net/transport/networkexecutor.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMetaType>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>

namespace app {

namespace {
// P1-23：把停靠站表当前选中的行拼成制表符文本，供 Ctrl+C/右键复制。
// selectedOnly=false 时复制全部行。
QString stopStationRowsAsText(const QTableWidget *table, bool selectedOnly)
{
    QList<int> rows;
    if (selectedOnly) {
        QSet<int> seen;
        const QList<QTableWidgetItem *> items = table->selectedItems();
        for (const QTableWidgetItem *item : items) {
            const int row = item->row();
            if (!seen.contains(row)) {
                seen.insert(row);
                rows.append(row);
            }
        }
        std::sort(rows.begin(), rows.end());
    } else {
        for (int i = 0; i < table->rowCount(); ++i) {
            rows.append(i);
        }
    }
    QStringList lines;
    lines.reserve(rows.size());
    for (int row : rows) {
        QStringList cells;
        for (int col = 0; col < table->columnCount(); ++col) {
            const QTableWidgetItem *item = table->item(row, col);
            cells.append(item != nullptr ? item->text() : QString());
        }
        lines.append(cells.join(QLatin1Char('\t')));
    }
    return lines.join(QLatin1Char('\n'));
}
} // namespace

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
    // H7：有副作用的确认（如注销放弃排队）默认必须落在"No"，回车不能误注销。
    box.setDefaultButton(QMessageBox::No);
    box.setEscapeButton(QMessageBox::No);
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
    no.setDefault(true);
    connect(&yes, &QPushButton::clicked, &dialog, [&dialog]() { dialog.accept(); });
    connect(&no, &QPushButton::clicked, &dialog, [&dialog]() { dialog.reject(); });

    QHBoxLayout hlayout;
    hlayout.addStretch();
    hlayout.addWidget(&yes);
    hlayout.addWidget(&no);
    hlayout.addStretch();
    vlayout.addLayout(&hlayout);

    // 对话框底色、卡片与按钮全部复用 main.qss，不再写内联颜色。
    dialog.resize(360, 300);
    // M34：Esc/X 关闭走 QDialog::Rejected；只有 exec() 返回 Accepted 才算同意，
    // 否则 onYes 永不结算、m_confirmationPending 永久挂起。
    const int rc = dialog.exec();
    if (onYes) {
        onYes(rc == QDialog::Accepted);
    }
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

    // P1-23："出站时间"统一为"发车时间"，与 12306 用语一致。
    const QStringList headers = {
        _("站序"), _("站名"), _("到站时间"), _("发车时间"), _("停靠时间")
    };

    QDialog dialog(m_window);
    dialog.setWindowTitle(title);
    QVBoxLayout layout(&dialog);
    QTableWidget table(static_cast<int>(rows.size()), static_cast<int>(headers.size()), &dialog);
    table.setHorizontalHeaderLabels(headers);
    // P1-23：只读但要能选中复制——站序与真实行号重复，隐藏垂直表头。
    table.setSelectionMode(QAbstractItemView::ExtendedSelection);
    table.setSelectionBehavior(QAbstractItemView::SelectRows);
    table.setEditTriggers(QAbstractItemView::NoEditTriggers);
    table.verticalHeader()->setVisible(false);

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
            // P1-23：时间列（到站/发车/停靠）居中，站名列左对齐更易读。
            if (j == 2 || j == 3 || j == 4) {
                item->setTextAlignment(Qt::AlignCenter);
            }
            table.setItem(i, j, item);
        }
    }
    // P1-23：站名列拉伸吃掉多余宽度，站序/时间列按内容，避免五列等宽挤压站名。
    table.horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table.horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    for (int col = 2; col < static_cast<int>(headers.size()); ++col) {
        table.horizontalHeader()->setSectionResizeMode(col, QHeaderView::ResizeToContents);
    }
    // P1-23：Ctrl+C 复制选中行，右键菜单可复制行/全部。
    auto copySelected = [&table]() {
        const QString text = stopStationRowsAsText(&table, true);
        if (!text.isEmpty()) {
            QApplication::clipboard()->setText(text);
        }
    };
    QAction *copyRowAction = new QAction(_("复制本行"), &dialog);
    copyRowAction->setShortcut(QKeySequence::Copy);
    connect(copyRowAction, &QAction::triggered, &dialog, copySelected);
    QAction *copyAllAction = new QAction(_("复制全部"), &dialog);
    connect(copyAllAction, &QAction::triggered, &dialog, [&table]() {
        const QString text = stopStationRowsAsText(&table, false);
        if (!text.isEmpty()) {
            QApplication::clipboard()->setText(text);
        }
    });
    table.addAction(copyRowAction);
    table.addAction(copyAllAction);
    table.setContextMenuPolicy(Qt::ActionsContextMenu);

    layout.addWidget(new QLabel(disp, &dialog));
    layout.addWidget(&table);
    dialog.resize(420, 280);
    dialog.exec();
}

} // namespace app
