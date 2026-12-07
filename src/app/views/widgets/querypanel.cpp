#include "app/views/widgets/querypanel.h"

#include <QAbstractItemView>
#include <QDateEdit>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QWidget>

#include "app/presentation/station_usage_store.h"
#include "app/views/widgets/completeredit.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "core/domain/query_date.h"
#include "core/domain/literals.h"
#include "core/log/log_bus.h"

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
    // 存储格式只在 core 里声明一次，控件与配置读写共用。
    return QLatin1String(core::kQueryDateStorageFormat);
}

} // namespace

QueryPanel::QueryPanel(ConfigData *config, StationDirectory *directory, core::LogBus *log,
                       core::ConfigService &configService, QWidget *parent)
    : QObject(parent),
      m_config(config),
      m_configService(configService),
      m_directory(directory),
      m_log(log),
      m_usageStore(std::make_unique<StationUsageStore>())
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

InputCompleter *QueryPanel::createCompleter(QObject *parent)
{
    InputCompleter *completer = new InputCompleter(m_completionIndex, parent);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->popup()->setStyleSheet(QString::fromLatin1(kCompleterStyle));
    connect(completer, &InputCompleter::stationActivated,
            this, [this](const QByteArray &stationName) { recordStationUsage(stationName); });
    return completer;
}

void QueryPanel::recordStationUsage(const QByteArray &stationName)
{
    if (!m_usageStore || !m_completionIndex || stationName.isEmpty())
    {
        return;
    }
    m_usageStore->record(stationName);
    m_completionIndex->applyUsage(m_usageStore->usage());
}

void QueryPanel::installCompleters(const StationDirectory &dir)
{
    m_completionIndex = StationCompletionIndex::build(dir, m_usageStore->usage());
    m_fromLe->setCompleter(createCompleter(m_fromLe));
    m_toLe->setCompleter(createCompleter(m_toLe));

    // 目录来得比配置晚：站名有、三字码还空着的，这里补齐。
    // 三字码是没有配置键的派生状态，走显式入口而不是直接写模型字段。
    const UserConfig &uc = m_config->getUserConfig();
    const QString fromCode = (!uc.staFromName.isEmpty() && uc.staFromCode.isEmpty())
        ? dir.codeByName.value(uc.staFromName) : uc.staFromCode;
    const QString toCode = (!uc.staToName.isEmpty() && uc.staToCode.isEmpty())
        ? dir.codeByName.value(uc.staToName) : uc.staToCode;
    if (fromCode != uc.staFromCode || toCode != uc.staToCode) {
        m_config->setStationCodes(fromCode, toCode);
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
    const UserConfig &uc = m_config->getUserConfig();

    m_fromLe->setText(uc.staFromName);
    m_toLe->setText(uc.staToName);
    m_config->setStationCodes(m_directory->codeByName.value(uc.staFromName),
                              m_directory->codeByName.value(uc.staToName));
    m_lastFromCode = m_config->getUserConfig().staFromCode;
    m_lastToCode = m_config->getUserConfig().staToCode;

    // 日期规范化（历史日期、未来超出 14 天、非法格式）归 core 的纯规则；
    // 视图只负责把结果回填控件，并在被夹持时经 ConfigService 写回配置。
    const QDate curDate = QDate::currentDate();
    const QString normalized = m_configService.normalizedQueryDate(curDate);
    const QDate effectiveDate =
        QDate::fromString(normalized, QLatin1String(core::kQueryDateStorageFormat));
    {
        const QSignalBlocker blocker(m_dateDe);
        m_dateDe->setDate(effectiveDate);
    }
    if (normalized != uc.tourDate) {
        m_configService.setQueryDate(normalized);
    }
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

void QueryPanel::postLog(const QString &message) const
{
    if (m_log) {
        m_log->post(message);
    }
}

void QueryPanel::onFromEdited()
{
    const UserConfig &uc = m_config->getUserConfig();
    const QString name = m_fromLe->text().trimmed();
    if (name.isEmpty())
    {
        return;
    }

    const StationCodeResolution resolved = resolveStationCode(*m_directory, name);
    if (resolved.status == StationCodeStatus::DirectoryNotReady) {
        // 目录由网络异步加载，启动期可能比用户输入晚到。此时 codeByName 空
        // 不代表站名无效：先把站名落盘，installCompleters() 拿到目录后会补三字码。
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kQueryTicketFromStationName, name);
        postLog(_("车站目录尚未加载完成，已保存出发站名称'%1'，待目录就绪后解析三字码")
                            .arg(name));
        return;
    }
    if (resolved.status == StationCodeStatus::Missing) {
        postLog(_("抱歉，未找到出发站名称为'%1'的站点代码，请检查出发站的站点名称是否正确")
                            .arg(name));
        return;
    }
    // 站名只走 ConfigService 单一入口（经绑定表同步模型），不再手工双写模型。
    // 放在 emit 之前，保证订阅者看到的模型已是最新值。
    m_config->setStationCodes(resolved.code, uc.staToCode);
    core::ConfigService &setting = m_configService;
    setting.setValue(core::kQueryTicketFromStationName, name);
    if (resolved.code != m_lastFromCode) {
        m_lastFromCode = resolved.code;
        emit selectionChanged();
    }
}

void QueryPanel::onToEdited()
{
    const UserConfig &uc = m_config->getUserConfig();
    const QString name = m_toLe->text().trimmed();
    if (name.isEmpty())
    {
        return;
    }

    const StationCodeResolution resolved = resolveStationCode(*m_directory, name);
    if (resolved.status == StationCodeStatus::DirectoryNotReady) {
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kQueryTicketToStationName, name);
        postLog(_("车站目录尚未加载完成，已保存到达站名称'%1'，待目录就绪后解析三字码")
                            .arg(name));
        return;
    }
    if (resolved.status == StationCodeStatus::Missing) {
        postLog(_("抱歉，未找到到达站名称为'%1'的站点代码，请检查到达站的站点名称是否正确")
                            .arg(name));
        return;
    }
    m_config->setStationCodes(uc.staFromCode, resolved.code);
    core::ConfigService &setting = m_configService;
    setting.setValue(core::kQueryTicketToStationName, name);
    if (resolved.code != m_lastToCode) {
        m_lastToCode = resolved.code;
        emit selectionChanged();
    }
}

void QueryPanel::onDateChanged(const QDate &date)
{
    const QString text = date.toString(dateStorageFormat());
    core::ConfigService &setting = m_configService;
    setting.setValue(core::kQueryTicketTourDate, text);
    emit selectionChanged();
}

void QueryPanel::onSwapClicked()
{
    const UserConfig &uc = m_config->getUserConfig();

    const QString from = m_fromLe->text();
    m_fromLe->setText(m_toLe->text());
    m_toLe->setText(from);

    // 站名经 ConfigService 单一入口交换（绑定表同步模型），用局部变量保存交换前的
    // 值，避免直接 swap 模型成员。
    const QString fromName = uc.staToName;
    const QString toName = uc.staFromName;
    core::ConfigService &setting = m_configService;
    setting.setValue(core::kQueryTicketFromStationName, fromName);
    setting.setValue(core::kQueryTicketToStationName, toName);

    // 交换后的两个站名都要重新解析，且必须区分"目录没到"和"站名真的不存在"。
    // 目录未就绪时先把站名交换落盘，三字码留空，等 installCompleters() 补齐；
    // 不能把启动时序误报成用户的输入错误。
    const StationCodeResolution fromResolved = resolveStationCode(*m_directory, fromName);
    const StationCodeResolution toResolved = resolveStationCode(*m_directory, toName);
    if (fromResolved.status == StationCodeStatus::DirectoryNotReady
        || toResolved.status == StationCodeStatus::DirectoryNotReady) {
        m_config->setStationCodes(QString(), QString());
        postLog(_("车站目录尚未加载完成，已交换站名，待目录就绪后解析三字码"));
        return;
    }
    if (fromResolved.status == StationCodeStatus::Missing) {
        // 交换后新的出发站是原到达站：提示必须与 fromCode 对应，不能拿交换前的站名。
        postLog(_("抱歉，未找到出发站名称为'%1'的站点代码，请检查出发站的站点名称是否正确")
                            .arg(fromName));
        return;
    }
    if (toResolved.status == StationCodeStatus::Missing) {
        // 同理，新的到达站是原出发站。
        postLog(_("抱歉，未找到到达站名称为'%1'的站点代码，请检查到达站的站点名称是否正确")
                            .arg(toName));
        return;
    }

    m_config->setStationCodes(fromResolved.code, toResolved.code);
    m_lastFromCode = fromResolved.code;
    m_lastToCode = toResolved.code;
    emit selectionChanged();
}

} // namespace app
