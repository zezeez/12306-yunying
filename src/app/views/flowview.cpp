#include "app/views/flowview.h"

#include "app/views/dialogs/logindialog.h"
#include "core/domain/literals.h"
#include "net/contracts/iloginservice.h"
#include "net/transport/networkexecutor.h"

#include <QDialog>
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

FlowView::FlowView(net::NetworkExecutor *executor, ILoginService *login, ConfigData *config,
                   QWidget *window, QObject *parent)
    : QObject(parent)
    , m_window(window)
    , m_loginDialog(new LoginDialog(executor, login, config, window))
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
    QMessageBox::warning(m_window, title, message);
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
    QLabel label(&scrollArea);
    label.setText(message);
    label.setMargin(10);
    scrollArea.setWidget(&label);
    vlayout.addWidget(&scrollArea);

    QPushButton yes(tr("是"), &dialog);
    QPushButton no(tr("否"), &dialog);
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

    dialog.setStyleSheet("QDialog { background-color: #EEE9E9; }"
                         "QLabel { background-color: #F5F5F5; } "
                         "QScrollArea { background-color: #F5F5F5; }");
    dialog.resize(300, 300);
    dialog.exec();
}

void FlowView::showStopStationTable(const QString &title, const QVariantMap &data)
{
    const QVariantMap data1 = data[_("data")].toMap();
    const QVariantList rows = data1[_("data")].toList();
    if (rows.isEmpty()) {
        return;
    }

    const QStringList headers = {
        _("站序"), _("站名"), _("到站时间"), _("出站时间"), _("停靠时间")
    };
    const QStringList columns = {
        _("station_no"), _("station_name"), _("arrive_time"), _("start_time"), _("stopover_time")
    };

    QDialog dialog(m_window);
    dialog.setWindowTitle(title);
    QVBoxLayout layout(&dialog);
    QTableWidget table(rows.size(), headers.size(), &dialog);
    table.setHorizontalHeaderLabels(headers);
    table.setSelectionMode(QAbstractItemView::NoSelection);
    table.setEditTriggers(QAbstractItemView::NoEditTriggers);

    QString disp;
    for (int i = 0; i < rows.size(); ++i) {
        const QVariantMap row = rows[i].toMap();
        if (i == 0) {
            disp += row[_("station_train_code")].toString() + _("  ");
            disp += row[_("start_station_name")].toString() + _("->");
            disp += row[_("end_station_name")].toString() + _("  ");
            const QString trainClass = row[_("train_class_name")].toString();
            disp += trainClass.isEmpty() ? _("  ") : trainClass + _("  ");
            disp += row[_("service_type")].toString() == '0' ? _("无空调") : _("有空调");
        }
        for (int j = 0; j < columns.size(); ++j) {
            const QString value = row[columns[j]].toString();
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
