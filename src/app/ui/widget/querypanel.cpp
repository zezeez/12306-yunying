#include "app/ui/widget/querypanel.h"

#include <QAbstractItemView>
#include <QDateEdit>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QWidget>

#include "app/ui/widget/completeedit.h"
#include "core/data/config_keys.h"
#include "core/data/config_store.h"
#include "core/data/configdata.h"
#include "core/domain/literals.h"

namespace app {
namespace {

// 站名补全弹窗的样式（原先在 setStationNameCompleter 里复制了三份）。
const char *const kCompleterStyle =
    "background-color: #F5F5F5;"
    "color: #000000;"
    "border: 1px solid #BEBEBE;"
    "border-radius: 5px;"
    "padding: 2px 2px 2px 2px;"
    "min-width: 8px;"
    "font: 13px \"Arial\";";

QString dateStorageFormat()
{
    return QStringLiteral("yyyy-MM-dd");
}

} // namespace

QueryPanel::QueryPanel(ConfigData *config, StationDirectory *directory, QWidget *parent)
    : QObject(parent),
      m_config(config),
      m_directory(directory)
{
    m_widget = new QWidget(parent);
    m_row = new QHBoxLayout;
    m_row->setContentsMargins(0, 0, 0, 0);
    m_row->setSpacing(20);

    QLabel *label = nullptr;
    m_row->addWidget(label = new QLabel(tr("出发站: ")));
    label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_row->addWidget(m_fromLe = new CompleteEdit);
    m_fromLe->setPlaceholderText(_("简拼/全拼/汉字"));
    m_fromLe->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    m_fromLe->setMaximumWidth(120);
    connect(m_fromLe, &CompleteEdit::editingFinished, this, &QueryPanel::onFromEdited);

    m_row->addWidget(m_swapPb = new QPushButton);
    m_swapPb->setIcon(QIcon(QStringLiteral(":/icon/images/swap.png")));
    connect(m_swapPb, &QPushButton::clicked, this, &QueryPanel::onSwapClicked);

    m_row->addWidget(label = new QLabel(tr("到达站: ")));
    label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_row->addWidget(m_toLe = new CompleteEdit);
    m_toLe->setPlaceholderText(_("简拼/全拼/汉字"));
    m_toLe->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    m_toLe->setMaximumWidth(120);
    connect(m_toLe, &CompleteEdit::editingFinished, this, &QueryPanel::onToEdited);

    m_row->addWidget(new QLabel(tr("日期: ")));
    m_row->addWidget(m_dateDe = new QDateEdit);
    m_dateDe->setMinimumWidth(105);
    m_dateDe->setCalendarPopup(true);
    connect(m_dateDe, &QDateEdit::dateChanged, this, &QueryPanel::onDateChanged);
    m_row->addStretch();

    m_row->addWidget(m_queryPb = new QPushButton);
    m_queryPb->setText(tr("查询"));
    connect(m_queryPb, &QPushButton::clicked, this, &QueryPanel::queryRequested);

    m_row->addWidget(m_showTypePb = new QPushButton);
    m_showTypePb->setText(tr("显示票价"));
    connect(m_showTypePb, &QPushButton::clicked, this, &QueryPanel::showTypeToggled);

    m_widget->setLayout(m_row);
    QWidget::setTabOrder(m_fromLe, m_toLe);
}

void QueryPanel::appendWidget(QWidget *w)
{
    m_row->addWidget(w);
}

InputCompleter *QueryPanel::createCompleter(const StationDirectory &dir, QObject *parent)
{
    InputCompleter *completer = new InputCompleter(parent);
    completer->setStationData(dir);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->popup()->setStyleSheet(QString::fromLatin1(kCompleterStyle));
    return completer;
}

void QueryPanel::installCompleters(const StationDirectory &dir)
{
    m_fromLe->setCompleter(createCompleter(dir, m_fromLe));
    m_toLe->setCompleter(createCompleter(dir, m_toLe));

    // 目录来得比配置晚：站名有、三字码还空着的，这里补齐。
    UserConfig &uc = m_config->getUserConfig();
    if (!uc.staFromName.isEmpty() && uc.staFromCode.isEmpty()) {
        uc.staFromCode = dir.codeByName.value(uc.staFromName);
    }
    if (!uc.staToName.isEmpty() && uc.staToCode.isEmpty()) {
        uc.staToCode = dir.codeByName.value(uc.staToName);
    }
}

bool QueryPanel::hasCompleter() const
{
    return m_fromLe->completer() != nullptr && m_toLe->completer() != nullptr;
}

void QueryPanel::restoreFromConfig()
{
    // 配置由 ConfigData::loadFromStore() 装载，这里只回填控件，
    // 并补上 loadFromStore 不做的事：站名→三字码解析与日期合法性校验。
    UserConfig &uc = m_config->getUserConfig();

    m_fromLe->setText(uc.staFromName);
    uc.staFromCode = m_directory->codeByName.value(uc.staFromName);

    m_toLe->setText(uc.staToName);
    uc.staToCode = m_directory->codeByName.value(uc.staToName);
    m_lastFromCode = uc.staFromCode;
    m_lastToCode = uc.staToCode;

    const QDate curDate = QDate::currentDate();
    const QDate setDate = QDate::fromString(uc.tourDate, dateStorageFormat());
    m_dateDe->setDate(!setDate.isValid() || setDate < curDate ? curDate : setDate);
    m_dateDe->setDateRange(curDate, curDate.addDays(14));
}

void QueryPanel::setFlowBusy(bool busy)
{
    m_fromLe->setEnabled(!busy);
    m_toLe->setEnabled(!busy);
    m_swapPb->setEnabled(!busy);
    m_dateDe->setEnabled(!busy);
    m_queryPb->setEnabled(!busy);
    m_showTypePb->setEnabled(!busy);
}

void QueryPanel::setShowPriceLabel(bool showPrice)
{
    m_showTypePb->setText(showPrice ? tr("显示余票") : tr("显示票价"));
}

void QueryPanel::onFromEdited()
{
    UserConfig &uc = m_config->getUserConfig();
    const QString name = m_fromLe->text().trimmed();
    uc.staFromName = name;
    uc.staFromCode = m_directory->codeByName.value(name);
    if (uc.staFromCode.isEmpty()) {
        emit logMessage(_("抱歉，未找到出发站名称为'%1'的站点代码，请检查出发站的站点名称是否正确")
                            .arg(uc.staFromName));
        return;
    }
    if (uc.staFromCode != m_lastFromCode) {
        m_lastFromCode = uc.staFromCode;
        emit selectionChanged();
    }

    core::ConfigStore setting;
    setting.setValue(core::kQueryTicketFromStationName, name);
}

void QueryPanel::onToEdited()
{
    UserConfig &uc = m_config->getUserConfig();
    const QString name = m_toLe->text().trimmed();
    uc.staToName = name;
    uc.staToCode = m_directory->codeByName.value(name);
    if (uc.staToCode.isEmpty()) {
        emit logMessage(_("抱歉，未找到到达站名称为'%1'的站点代码，请检查到达站的站点名称是否正确")
                            .arg(uc.staToName));
        return;
    }
    if (uc.staToCode != m_lastToCode) {
        m_lastToCode = uc.staToCode;
        emit selectionChanged();
    }

    core::ConfigStore setting;
    setting.setValue(core::kQueryTicketToStationName, name);
}

void QueryPanel::onDateChanged(const QDate &date)
{
    const QString text = date.toString(dateStorageFormat());
    m_config->getUserConfig().tourDate = text;
    emit selectionChanged();

    core::ConfigStore setting;
    setting.setValue(core::kQueryTicketTourDate, text);
}

void QueryPanel::onSwapClicked()
{
    UserConfig &uc = m_config->getUserConfig();

    const QString from = m_fromLe->text();
    m_fromLe->setText(m_toLe->text());
    m_toLe->setText(from);

    uc.staFromName.swap(uc.staToName);
    uc.staFromCode.swap(uc.staToCode);
    if (uc.staFromCode.isEmpty()) {
        emit logMessage(_("抱歉，未找到出发站名称为'%1'的站点代码，请检查出发站的站点名称是否正确")
                            .arg(uc.staFromName));
        return;
    }
    if (uc.staToCode.isEmpty()) {
        emit logMessage(_("抱歉，未找到到达站名称为'%1'的站点代码，请检查到达站的站点名称是否正确")
                            .arg(uc.staToName));
        return;
    }
    m_lastFromCode = uc.staFromCode;
    m_lastToCode = uc.staToCode;
    emit selectionChanged();

    core::ConfigStore setting;
    setting.setValue(core::kQueryTicketFromStationName, uc.staFromName);
    setting.setValue(core::kQueryTicketToStationName, uc.staToName);
}

} // namespace app
