#include "app/views/widgets/querypanel.h"
#include "app/services/theme.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QButtonGroup>
#include <QComboBox>
#include <QDateEdit>
#include <QFrame>
#include <QHBoxLayout>
#include <QAction>
#include <QActionGroup>
#include <QCheckBox>
#include <QIcon>
#include <QLabel>
#include <QAccessible>
#include <QMenu>
#include <QPushButton>
#include <QToolButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QVBoxLayout>
#include <QWidget>

#include "app/presentation/station_usage_store.h"
#include "app/views/widgets/completeredit.h"
#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "core/domain/order_limits.h"
#include "core/domain/query_date.h"
#include "core/domain/literals.h"
#include "core/domain/seat_type_catalog.h"
#include "core/log/log_bus.h"

namespace app {
namespace {

QString dateStorageFormat()
{
    // 存储格式只在 core 里声明一次，控件与配置读写共用。
    return QLatin1String(core::kQueryDateStorageFormat);
}

} // namespace

QueryPanel::QueryPanel(const ConfigData *config, StationDirectory *directory, core::LogBus *log,
                       core::ConfigService &configService, QWidget *parent)
    : QObject(parent),
      m_config(config),
      m_configService(configService),
      m_directory(directory),
      m_log(log),
      m_usageStore(std::make_unique<StationUsageStore>())
{
    m_widget = new QWidget(parent);
    m_outer = new QVBoxLayout(m_widget);
    m_outer->setContentsMargins(0, 0, 0, 0);
    m_outer->setSpacing(2);

    m_row = new QHBoxLayout;
    m_row->setContentsMargins(0, 0, 0, 0);
    // 一行里控件多，间距收紧 2px 给右侧按钮和 chip 留出完整显示宽度。
    m_row->setSpacing(6);
    m_outer->addLayout(m_row);

    const auto addGroupLabel = [this](const QString &text) {
        QLabel *label = new QLabel(text);
        label->setObjectName(QStringLiteral("queryGroupLabel"));
        label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        m_row->addWidget(label);
    };
    const auto addSeparator = [this]() {
        QFrame *line = new QFrame;
        line->setObjectName(QStringLiteral("querySeparator"));
        line->setFrameShape(QFrame::VLine);
        line->setFrameShadow(QFrame::Plain);
        m_row->addWidget(line);
    };

    // 控件宽度以字体度量（一个汉字的宽度 em）为基准设置上下限，
    // 150% 缩放或大字体下自动放宽，而不再依赖固定像素值。
    const int em = qMax(8, m_widget->fontMetrics().horizontalAdvance(QStringLiteral("汉")));
    const int stationMin = qMax(96, em * 6);
    const int stationMax = qMax(110, em * 8);
    const int dateMin = qMax(116, em * 8);
    const int queryBtnMin = qMax(76, em * 5);

    // 第一组：行程（出发 / 到达 / 交换 / 日期 / 快捷日期）。
    addGroupLabel(tr("行程"));

    QLabel *label = nullptr;
    m_row->addWidget(label = new QLabel(tr("出发")));
    label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_row->addWidget(m_fromLe = new CompleteEdit);
    m_fromLe->setObjectName(QStringLiteral("fromStationEdit"));
    label->setBuddy(m_fromLe);
    m_fromLe->setPlaceholderText(_("简拼/全拼/汉字"));
    m_fromLe->setToolTip(tr("出发站，可输入简拼/全拼/汉字（Ctrl+F）"));
    m_fromLe->setAccessibleName(tr("出发站"));
    // 站名够用即可：一行里还挤着交换、日期、三个快捷按钮和右侧动作区。
    // 上限压到 110px，避免编辑框按 Expanding 抢走按钮/chip 的显示宽度；
    // 多出来的空间交给行尾 addStretch，编辑框不越长越好。
    m_fromLe->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_fromLe->setMinimumWidth(stationMin);
    m_fromLe->setMaximumWidth(stationMax);
    connect(m_fromLe, &CompleteEdit::editingFinished, this, &QueryPanel::onFromEdited);

    m_row->addWidget(m_swapPb = new QPushButton);
    m_swapPb->setObjectName(QStringLiteral("iconButton"));
    m_swapPb->setIcon(QIcon(QStringLiteral(":/icon/images/swap.png")));
    m_swapPb->setToolTip(tr("交换出发站与到达站"));
    m_swapPb->setAccessibleName(tr("交换出发站与到达站"));
    m_swapPb->setFixedSize(28, 28);
    connect(m_swapPb, &QPushButton::clicked, this, &QueryPanel::onSwapClicked);

    m_row->addWidget(label = new QLabel(tr("到达")));
    label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_row->addWidget(m_toLe = new CompleteEdit);
    m_toLe->setObjectName(QStringLiteral("toStationEdit"));
    label->setBuddy(m_toLe);
    m_toLe->setPlaceholderText(_("简拼/全拼/汉字"));
    m_toLe->setToolTip(tr("到达站，可输入简拼/全拼/汉字"));
    m_toLe->setAccessibleName(tr("到达站"));
    m_toLe->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_toLe->setMinimumWidth(stationMin);
    m_toLe->setMaximumWidth(stationMax);
    connect(m_toLe, &CompleteEdit::editingFinished, this, &QueryPanel::onToEdited);

    m_row->addWidget(new QLabel(tr("日期")));
    m_row->addWidget(m_dateDe = new QDateEdit);
    m_dateDe->setMinimumWidth(dateMin);
    m_dateDe->setMaximumWidth(qMax(120, dateMin + em));
    m_dateDe->setCalendarPopup(true);
    // 显示格式与后端存储格式一致（yyyy-MM-dd），避免 Qt 默认 M/d/yyyy
    // 在窄框里显示成 2026/12/8 这种不规整形式。
    m_dateDe->setDisplayFormat(dateStorageFormat());
    m_dateDe->setToolTip(tr("乘车日期（可选未来 14 天）"));
    m_dateDe->setAccessibleName(tr("乘车日期"));
    connect(m_dateDe, &QDateEdit::dateChanged, this, &QueryPanel::onDateChanged);

    // 快捷日期：三个 chip 与日期框保持同一状态，点哪个都落到同一个 dateChanged。
    m_dateGroup = new QButtonGroup(this);
    m_dateGroup->setExclusive(true);
    const auto addDateChip = [this](const QString &text, int days, QPushButton **button) {
        QPushButton *chip = new QPushButton(text);
        chip->setObjectName(QStringLiteral("chipButton"));
        chip->setCheckable(true);
        chip->setToolTip(tr("切换到%1").arg(text));
        chip->setAccessibleName(tr("选择%1").arg(text));
        m_dateGroup->addButton(chip, days);
        m_row->addWidget(chip);
        connect(chip, &QPushButton::clicked, this, [this, days]() {
            m_dateDe->setDate(QDate::currentDate().addDays(days));
        });
        *button = chip;
    };
    addDateChip(tr("今天"), 0, &m_todayPb);
    addDateChip(tr("明天"), 1, &m_tomorrowPb);
    addDateChip(tr("后天"), 2, &m_afterPb);

    m_row->addStretch(1);
    addSeparator();

    // 第二组：动作。学生票复选框紧挨查询按钮，按官网语义切换查询 purpose_codes
    // （0X00 / ADULT）与提交票种；学生优惠票每学年 4 次单程、学年内随时可用。
    // 纯运行期状态，不进持久化配置，重启后默认成人票。
    m_row->addWidget(m_studentCb = new QCheckBox(tr("学生票")));
    m_studentCb->setObjectName(QStringLiteral("studentTicketCheckBox"));
    m_studentCb->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_studentCb->setToolTip(tr("购买学生票（每学年 4 次单程，学年内随时可用）；仅可选择学生身份乘车人，"
                               "须登录本人账号完成当学年在校资质核验，优惠区间须与学生证一致，乘车时携带学生证"));
    m_studentCb->setAccessibleName(tr("学生票"));
    m_studentCb->setChecked(m_configService.studentTicket());
    connect(m_studentCb, &QCheckBox::toggled, this, &QueryPanel::onStudentToggled);

    m_row->addWidget(m_queryPb = new QPushButton);
    m_queryPb->setText(tr("查询"));
    m_queryPb->setObjectName(QStringLiteral("queryButton"));
    m_queryPb->setToolTip(tr("按当前条件查询余票（F5）"));
    m_queryPb->setAccessibleName(tr("查询"));
    m_queryPb->setMinimumHeight(30);
    m_queryPb->setMinimumWidth(queryBtnMin);
    connect(m_queryPb, &QPushButton::clicked, this, [this]() {
        if (m_queryBusy) {
            emit queryStopRequested();
        } else {
            emit queryRequested();
        }
    });
    // 站名框回车（含补全提交后的 returnPressed）发起查询；抢票/查询中不打断在途轮询。
    connect(m_fromLe, &CompleteEdit::returnPressed, this, [this]() {
        const UserConfig &uc = m_config->getUserConfig();
        if (uc.staToCode.isEmpty()) {
            m_toLe->setFocus();
            return;
        }
        if (!m_queryBusy) {
            emit queryRequested();
        }
    });
    connect(m_toLe, &CompleteEdit::returnPressed, this, [this]() {
        const UserConfig &uc = m_config->getUserConfig();
        if (uc.staFromCode.isEmpty()) {
            m_fromLe->setFocus();
            return;
        }
        if (!m_queryBusy) {
            emit queryRequested();
        }
    });

    addSeparator();

    // 第三组：显示选项。可勾选状态让“当前是否显示票价”一眼可见。
    m_row->addWidget(m_showTypePb = new QPushButton);
    m_showTypePb->setText(tr("显示票价"));
    m_showTypePb->setObjectName(QStringLiteral("displayToggle"));
    m_showTypePb->setCheckable(true);
    m_showTypePb->setToolTip(tr("勾选后在余票单元格显示票价"));
    m_showTypePb->setAccessibleName(tr("显示票价"));
    // 改用 toggled 而非 clicked——菜单 action 的 toggled 会 setChecked
    // 按钮，若业务只挂 clicked，从「更多→显示票价」切换时 setChecked 不产生
    // clicked，showTypeToggled 永不执行，菜单勾选态与真实票价显示相反。
    connect(m_showTypePb, &QPushButton::toggled, this, &QueryPanel::showTypeToggled);

    // 自动刷新：默认关闭，避免无谓地打 12306；间隔由用户选择，开关状态可见。
    m_row->addSpacing(12);
    m_autoRefreshPb = new QPushButton(tr("自动刷新"));
    m_autoRefreshPb->setObjectName(QStringLiteral("displayToggle"));
    m_autoRefreshPb->setCheckable(true);
    m_autoRefreshPb->setToolTip(tr("开启后按设定间隔自动刷新余票；抢票或查询在途时跳过本拍并顺延"));
    m_autoRefreshPb->setAccessibleName(tr("自动刷新开关"));
    m_row->addWidget(m_autoRefreshPb);

    m_refreshIntervalCb = new QComboBox;
    m_refreshIntervalCb->setObjectName(QStringLiteral("refreshInterval"));
    m_refreshIntervalCb->setToolTip(tr("自动刷新间隔"));
    m_refreshIntervalCb->setAccessibleName(tr("自动刷新间隔"));
    // 文案去掉「数字」与「秒」之间的空格：最窄的下拉框也要完整显示「60秒」。
    for (int seconds : {5, 10, 15, 30, 60}) {
        m_refreshIntervalCb->addItem(tr("%1秒").arg(seconds), seconds);
    }
    m_refreshIntervalCb->setCurrentIndex(2); // 15 秒
    m_row->addWidget(m_refreshIntervalCb);
    m_refreshHint = new QLabel(tr("已关闭"));
    m_refreshHint->setObjectName(QStringLiteral("refreshHint"));
    m_refreshHint->setToolTip(tr("自动刷新当前状态"));
    m_refreshHint->setAccessibleName(tr("自动刷新状态"));
    m_row->addWidget(m_refreshHint);
    connect(m_autoRefreshPb, &QPushButton::toggled, this, [this](bool checked) {
        m_autoRefreshEnabled = checked;
        emit autoRefreshChanged(m_autoRefreshEnabled, m_autoRefreshSeconds);
    });
    connect(m_refreshIntervalCb, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int index) {
        m_autoRefreshSeconds = m_refreshIntervalCb->itemData(index).toInt();
        for (QAction *action : m_refreshIntervalActions) {
            action->setChecked(action->data().toInt() == m_autoRefreshSeconds);
        }
        if (m_autoRefreshEnabled) {
            emit autoRefreshChanged(true, m_autoRefreshSeconds);
        }
    });

    // 窄窗口收纳：菜单里的开关与面板按钮双向同步，功能不因隐藏而丢失。
    m_morePb = new QToolButton;
    // 下拉箭头交给 QToolButton 的 ::menu-indicator 绘制，文案不再写死“▾”。
    m_morePb->setText(tr("更多"));
    m_morePb->setObjectName(QStringLiteral("moreButton"));
    m_morePb->setPopupMode(QToolButton::InstantPopup);
    m_morePb->setToolTip(tr("显示选项、自动刷新与扩展查询入口"));
    m_morePb->setAccessibleName(tr("更多查询选项"));
    m_moreMenu = new QMenu(m_morePb);
    m_autoRefreshAction = m_moreMenu->addAction(tr("自动刷新"));
    m_autoRefreshAction->setCheckable(true);
    m_showPriceAction = m_moreMenu->addAction(tr("显示票价"));
    m_showPriceAction->setCheckable(true);
    // 刷新间隔子菜单：窄窗下下拉框被收纳，这里必须能改间隔；
    // 与下拉框双向同步，且与下拉框同用的是 m_autoRefreshSeconds。
    QMenu *intervalMenu = m_moreMenu->addMenu(tr("刷新间隔"));
    auto *intervalGroup = new QActionGroup(intervalMenu);
    for (int seconds : {5, 10, 15, 30, 60}) {
        QAction *action = intervalMenu->addAction(tr("%1秒").arg(seconds));
        action->setCheckable(true);
        action->setData(seconds);
        action->setChecked(seconds == m_autoRefreshSeconds);
        intervalGroup->addAction(action);
        m_refreshIntervalActions.append(action);
        connect(action, &QAction::triggered, this, [this, seconds]() {
            const int index = m_refreshIntervalCb->findData(seconds);
            if (index >= 0) {
                m_refreshIntervalCb->setCurrentIndex(index);
            }
        });
    }
    // 状态项：显示 setRefreshHint 的实时文案，不可触发。
    m_refreshStatusAction = m_moreMenu->addAction(tr("已关闭"));
    m_refreshStatusAction->setEnabled(false);
    m_morePb->setMenu(m_moreMenu);
    m_morePb->hide();
    m_row->addWidget(m_morePb);
    connect(m_autoRefreshPb, &QPushButton::toggled, m_autoRefreshAction, &QAction::setChecked);
    connect(m_autoRefreshAction, &QAction::toggled, m_autoRefreshPb, &QPushButton::setChecked);
    connect(m_showTypePb, &QPushButton::toggled, m_showPriceAction, &QAction::setChecked);
    connect(m_showPriceAction, &QAction::toggled, m_showTypePb, &QPushButton::setChecked);

    m_errorLabel = new QLabel;
    m_errorLabel->setObjectName(QStringLiteral("fieldError"));
    m_errorLabel->setWordWrap(true);
    m_errorLabel->hide();
    m_outer->addWidget(m_errorLabel);

    m_widget->setLayout(m_outer);
    QWidget::setTabOrder(m_fromLe, m_toLe);
    QWidget::setTabOrder(m_toLe, m_dateDe);
    QWidget::setTabOrder(m_dateDe, m_todayPb);
    QWidget::setTabOrder(m_todayPb, m_tomorrowPb);
    QWidget::setTabOrder(m_tomorrowPb, m_afterPb);
    QWidget::setTabOrder(m_afterPb, m_studentCb);
    QWidget::setTabOrder(m_studentCb, m_queryPb);
    QWidget::setTabOrder(m_queryPb, m_showTypePb);
    QWidget::setTabOrder(m_showTypePb, m_autoRefreshPb);
    QWidget::setTabOrder(m_autoRefreshPb, m_refreshIntervalCb);
}

void QueryPanel::appendWidget(QWidget *w)
{
    m_row->addWidget(w);
    if (w != nullptr) {
        m_extraWidgets.append(QPointer<QWidget>(w));
        // 控件独立销毁时清掉弱引用与菜单项，后续循环解引用不再悬空。
        connect(w, &QObject::destroyed, this, [this, w]() {
            for (int i = m_extraWidgets.size() - 1; i >= 0; --i) {
                if (m_extraWidgets.at(i).isNull()) {
                    m_extraWidgets.removeAt(i);
                }
            }
            if (QAction *action = m_extraWidgetActions.take(w)) {
                if (m_moreMenu != nullptr) {
                    m_moreMenu->removeAction(action);
                }
                action->deleteLater();
            }
        });
        // 窄窗收纳时隐藏了扩展控件，必须在“更多”菜单里提供同等入口。
        if (m_moreMenu != nullptr && !m_extraWidgetActions.contains(w)) {
            if (!m_extraMenuSeparatorAdded) {
                m_moreMenu->addSeparator();
                m_extraMenuSeparatorAdded = true;
            }
            const QPushButton *pb = qobject_cast<const QPushButton *>(w);
            QString label = pb != nullptr ? pb->text() : w->accessibleName();
            if (label.isEmpty()) {
                label = w->toolTip();
            }
            QAction *action = m_moreMenu->addAction(label);
            action->setEnabled(w->isEnabled());
            m_extraWidgetActions.insert(w, action);
            connect(action, &QAction::triggered, this, [guard = QPointer<QWidget>(w)]() {
                QWidget *widget = guard.data();
                if (widget == nullptr || !widget->isEnabled()) {
                    return;
                }
                if (QAbstractButton *b = qobject_cast<QAbstractButton *>(widget)) {
                    b->click();
                }
            });
        }
    }
}

void QueryPanel::focusFromStation()
{
    m_fromLe->setFocus(Qt::ShortcutFocusReason);
    m_fromLe->selectAll();
}

InputCompleter *QueryPanel::createCompleter(QObject *parent)
{
    InputCompleter *completer = new InputCompleter(m_completionIndex, parent);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    // 弹窗继承全局 QListView 主题，不再内联一套旧样式（起售查询对话框同）。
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

void QueryPanel::handleConfigCleared()
{
    if (m_usageStore) {
        m_usageStore->clear();
        if (m_completionIndex) {
            m_completionIndex->applyUsage(m_usageStore->usage());
        }
    }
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
        updateStationCodes(fromCode, toCode);
        // 目录就绪补齐三字码不是「条件已变更」，清掉旧提示并发独立信号。
        clearValidationError();
        emit codesResolved();
    }
}

void QueryPanel::refreshStationCodesFromDirectory()
{
    const UserConfig &uc = m_config->getUserConfig();
    const QString fromCode = uc.staFromName.isEmpty()
        ? QString() : m_directory->codeByName.value(uc.staFromName);
    const QString toCode = uc.staToName.isEmpty()
        ? QString() : m_directory->codeByName.value(uc.staToName);
    updateStationCodes(fromCode, toCode);
    clearValidationError();
    emit codesResolved();
}

bool QueryPanel::updateStationCodes(const QString &fromCode, const QString &toCode)
{
    const bool changed = (fromCode != m_lastFromCode) || (toCode != m_lastToCode);
    m_configService.setStationCodes(fromCode, toCode);
    m_lastFromCode = fromCode;
    m_lastToCode = toCode;
    return changed;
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
    updateStationCodes(m_directory->codeByName.value(uc.staFromName),
                       m_directory->codeByName.value(uc.staToName));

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
    syncDateChips(effectiveDate);
    clearValidationError();
}

void QueryPanel::syncDateChips(const QDate &date)
{
    const int days = QDate::currentDate().daysTo(date);
    QAbstractButton *matched = m_dateGroup->button(days);
    // 无匹配 chip（如选了“大后天”）时，临时关闭互斥把旧选中清掉，
    // 否则日期框已是新日期、chip 却停在旧的高亮上。
    const bool needsReset = !matched;
    if (needsReset) {
        m_dateGroup->setExclusive(false);
    }
    for (QAbstractButton *button : m_dateGroup->buttons()) {
        button->setChecked(button == matched);
    }
    if (needsReset) {
        m_dateGroup->setExclusive(true);
    }
}

bool QueryPanel::commitStationEdits()
{
    // 焦点还在编辑框里时 editingFinished 不会触发，模型仍是上一次提交的站名。
    // 查询/抢票前强制把“文本与模型不一致”的框提交一次，避免按旧站执行。
    const UserConfig &uc = m_config->getUserConfig();
    if (m_fromLe->text().trimmed() != uc.staFromName) {
        onFromEdited();
    }
    if (m_toLe->text().trimmed() != uc.staToName) {
        onToEdited();
    }
    // 解析失败（Missing）会在 onFromEdited/onToEdited 里标红（m_errorField 非空）；
    // 目录未就绪走的是 clearValidationError，不算失败——查询路径另有提示。
    // 用校验状态而非三字码判断，避免把“目录暂未加载”误判成无效站名。
    return m_errorField == nullptr;
}

bool QueryPanel::isEditingStation() const
{
    const auto editing = [](const CompleteEdit *edit) {
        if (edit == nullptr) {
            return false;
        }
        if (edit->hasFocus()) {
            return true;
        }
        const QCompleter *comp = edit->completer();
        return comp != nullptr && comp->popup() != nullptr && comp->popup()->isVisible();
    };
    return editing(m_fromLe) || editing(m_toLe);
}

bool QueryPanel::hasUncommittedStationDraft() const
{
    const UserConfig &uc = m_config->getUserConfig();
    return m_fromLe->text().trimmed() != uc.staFromName
        || m_toLe->text().trimmed() != uc.staToName
        || m_errorField == m_fromLe || m_errorField == m_toLe;
}

bool QueryPanel::prepareQueryCondition(bool commitEdits)
{
    // 自动刷新走 commitEdits=false，只读已提交模型，不提交草稿、不抢焦点。
    const bool committed = commitEdits ? commitStationEdits() : true;
    const UserConfig &uc = m_config->getUserConfig();
    const bool directoryReady = !m_directory->isEmpty();

    if (!committed) {
        // commitStationEdits() 已标红具体出错框；手动提交在此补焦点迁移与简短 Toast，
        // 避免重复再发一次 Alert（onFromEdited/onToEdited 内已发过）。
        if (commitEdits) {
            if (m_errorField != nullptr) {
                m_errorField->show();
                m_errorField->raise();
                m_errorField->setFocus(Qt::OtherFocusReason);
            }
            emit validationToastRequested(m_errorLabel->text());
        }
        return false;
    }
    if (uc.staFromName.trimmed().isEmpty()) {
        showValidationError(tr("请先填写出发站"), m_fromLe, commitEdits);
        return false;
    }
    if (uc.staToName.trimmed().isEmpty()) {
        showValidationError(tr("请先填写到达站"), m_toLe, commitEdits);
        return false;
    }
    if (uc.staFromCode.isEmpty() || uc.staToCode.isEmpty()) {
        if (!directoryReady) {
            // 目录异步加载中：不是用户的输入错误，不报"请先填写"，目录就绪后自动重解析。
            showValidationError(tr("车站目录尚未加载完成，请稍候重试"), nullptr, commitEdits);
            postLog(_("车站目录尚未加载完成，暂无法解析出发/到达站三字码"));
        } else {
            showValidationError(tr("未能识别车站三字码，请重新选择出发站或到达站"),
                                uc.staFromCode.isEmpty() ? m_fromLe : m_toLe, commitEdits);
        }
        return false;
    }
    // 自动刷新拍（commitEdits=false）不得清掉未提交草稿的红框/错误文案。
    if (commitEdits) {
        clearValidationError();
    }
    return true;
}

void QueryPanel::setFlowBusy(bool busy)
{
    m_flowBusy = busy;
    if (!busy && m_grabPolling) {
        // 抢票流程结束必须清掉轮询态，否则主查询按钮永久灰态停在
        // “抢票轮询中”（禁用提示还说“无需手动停止”）。不能在 setQueryBusy(false)
        // 里无条件清：抢票轮间隙依赖它保留轮询文案。
        m_grabPolling = false;
        refreshQueryButtonAppearance();
    }
    updateControlEnabled();
}

void QueryPanel::refreshQueryButtonAppearance()
{
    // 忙态切危险按钮（红色 + 危险描边），让“再点一次会停止”一眼可见；
    // 空闲恢复主色查询按钮。重试态文案/tooltip/读屏名统一带 。
    const QString normalName = QStringLiteral("queryButton");
    const QString dangerName = QStringLiteral("dangerButton");
    if (m_queryPb->objectName() != (m_queryBusy ? dangerName : normalName)) {
        m_queryPb->setObjectName(m_queryBusy ? dangerName : normalName);
        app::theme::repolish(m_queryPb);
    }
    if (m_grabPolling) {
        m_queryPb->setText(tr("抢票轮询中"));
        m_queryPb->setToolTip(tr("抢票自动轮询，无需手动停止"));
        m_queryPb->setAccessibleName(tr("抢票轮询中"));
    } else if (m_queryBusy) {
        m_queryPb->setText(tr("停止查询"));
        m_queryPb->setToolTip(tr("放弃本轮查询（在途请求会被中止）"));
        m_queryPb->setAccessibleName(tr("停止查询"));
    } else if (m_queryRetry) {
        m_queryPb->setText(tr("重试查询"));
        m_queryPb->setToolTip(tr("重试查询（F5）"));
        m_queryPb->setAccessibleName(tr("重试查询（F5）"));
    } else {
        m_queryPb->setText(tr("查询"));
        m_queryPb->setToolTip(tr("按当前条件查询余票（F5）"));
        m_queryPb->setAccessibleName(tr("查询（F5）"));
    }
}

void QueryPanel::setQueryBusy(bool busy)
{
    m_queryBusy = busy;
    if (busy) {
        m_queryRetry = false;
        m_grabPolling = false;
    } else if (!m_flowBusy && m_grabPolling) {
        // 抢票已结束但最后一轮查询在途：结算时也不该再把按钮写回轮询态。
        m_grabPolling = false;
    }
    refreshQueryButtonAppearance();
    updateControlEnabled();
}

void QueryPanel::setGrabPolling(bool polling)
{
    m_grabPolling = polling && m_queryBusy;
    refreshQueryButtonAppearance();
    updateControlEnabled();
}

void QueryPanel::syncMoreMenuFromState()
{
    if (m_autoRefreshAction != nullptr) {
        const QSignalBlocker blocker(m_autoRefreshAction);
        m_autoRefreshAction->setChecked(m_autoRefreshPb != nullptr && m_autoRefreshPb->isChecked());
    }
    if (m_showPriceAction != nullptr) {
        const QSignalBlocker blocker(m_showPriceAction);
        m_showPriceAction->setChecked(m_showTypePb != nullptr && m_showTypePb->isChecked());
    }
    if (m_refreshStatusAction != nullptr && m_refreshHint != nullptr) {
        m_refreshStatusAction->setText(tr("自动刷新：%1").arg(m_refreshHint->text()));
    }
    for (auto it = m_extraWidgetActions.begin(); it != m_extraWidgetActions.end(); ++it) {
        QWidget *w = it.key();
        QAction *action = it.value();
        if (w == nullptr || action == nullptr) {
            continue;
        }
        const QPushButton *pb = qobject_cast<const QPushButton *>(w);
        const QString label = pb != nullptr ? pb->text() : w->accessibleName();
        if (!label.isEmpty() && action->text() != label) {
            action->setText(label);
        }
        action->setEnabled(w->isEnabled());
    }
}

void QueryPanel::setQueryRetry(bool retry)
{
    m_queryRetry = retry;
    if (!m_queryBusy) {
        refreshQueryButtonAppearance();
    }
}

void QueryPanel::updateControlEnabled()
{
    const bool enabled = !m_flowBusy && !m_queryBusy;
    // Qt 6.12 在禁用持有焦点的 QLineEdit 时会同步发 editingFinished，
    // 把用户没提交的半截输入（如“北”）误写进配置。程序化禁用不是用户提交，
    // 用 QSignalBlocker 挡住这一次同步信号；真正的用户提交路径不受影响。
    {
        const QSignalBlocker fromBlock(m_fromLe);
        m_fromLe->setEnabled(enabled);
    }
    {
        const QSignalBlocker toBlock(m_toLe);
        m_toLe->setEnabled(enabled);
    }
    m_swapPb->setEnabled(enabled);
    m_dateDe->setEnabled(enabled);
    m_todayPb->setEnabled(enabled);
    m_tomorrowPb->setEnabled(enabled);
    m_afterPb->setEnabled(enabled);
    // 查询按钮在手动查询忙态下用于“停止”；抢票轮询中不可点。
    m_queryPb->setEnabled(!m_grabPolling && (m_queryBusy || !m_flowBusy));
    m_studentCb->setEnabled(enabled);
    m_showTypePb->setEnabled(enabled);
    // 自动刷新开关始终可改：查询慢或抢票中时用户也必须能关掉它。
    m_autoRefreshPb->setEnabled(true);
    m_refreshIntervalCb->setEnabled(true);
    for (const QPointer<QWidget> &guard : m_extraWidgets) {
        QWidget *w = guard.data();
        if (w == nullptr) {
            continue;
        }
        if (w != nullptr) {
            w->setEnabled(enabled);
            // 更多菜单里的扩展入口同步启用态，不出现菜单可点但控件被禁用的分叉。
            if (QAction *action = m_extraWidgetActions.value(w, nullptr)) {
                action->setEnabled(enabled);
            }
        }
    }
}

void QueryPanel::repolish(QWidget *widget)
{
    if (widget == nullptr) {
        return;
    }
    app::theme::repolish(widget);
    widget->update();
}

void QueryPanel::showValidationError(const QString &message, QWidget *field, bool focusField)
{
    if (m_errorField != nullptr && m_errorField != field) {
        m_errorField->setProperty("error", false);
        repolish(m_errorField);
    }
    m_errorField = field;
    if (m_errorField != nullptr) {
        m_errorField->setProperty("error", true);
        repolish(m_errorField);
    }
    // 错误标签与出错控件建立 buddy 关系，并写进无障碍名称（不只靠红色区分）。
    m_errorLabel->setBuddy(field);
    m_errorLabel->setText(message);
    m_errorLabel->setVisible(!message.isEmpty());
    if (message.isEmpty()) {
        return;
    }
    if (QAccessible::isActive()) {
        QAccessibleEvent event(m_errorLabel, QAccessible::Alert);
        QAccessible::updateAccessibility(&event);
    }
    if (focusField) {
        if (m_errorField != nullptr) {
            m_errorField->show();
            m_errorField->raise();
            m_errorField->setFocus(Qt::OtherFocusReason);
        }
        emit validationToastRequested(message);
    }
}

void QueryPanel::clearValidationError()
{
    showValidationError(QString(), nullptr);
}

void QueryPanel::clearValidationErrorFor(QWidget *field)
{
    if (field != nullptr && m_errorField == field) {
        showValidationError(QString(), nullptr);
    }
}

void QueryPanel::setShowPriceLabel(bool showPrice)
{
    // 文案固定，用 checked 状态表达当前是否显示票价。
    const QSignalBlocker blocker(m_showTypePb);
    m_showTypePb->setChecked(showPrice);
    m_showTypePb->setText(tr("显示票价"));
    syncMoreMenuFromState();
}

void QueryPanel::onStudentToggled(bool checked)
{
    // 只改活模型，不写 QSettings：学生票复选框纯运行期生效。
    m_configService.setStudentTicket(checked);
    if (checked) {
        postLog(_("已开启学生票：仅可选择学生身份乘车人，须登录本人账号完成当学年在校资质核验，优惠区间须与学生证一致，乘车时携带学生证。"));
        const QString allowedSeats =
            core::SeatTypeCatalog::studentTicketSelectableSeatNames().join(QStringLiteral("、"));
        postLog(_("学生票仅支持 %1 席别，单笔订单最多 %2 位乘车人。")
                    .arg(allowedSeats, QString::number(core::kMaxPassengersPerOrder)));
        emit validationToastRequested(
            tr("学生票模式只能提交学生身份乘车人，不能提交成人；已选成人将不会提交。"
               "仅支持%1，单笔订单最多%2人。")
                .arg(allowedSeats)
                .arg(core::kMaxPassengersPerOrder));
    }
    // 切换购票模式后旧余票/票种已失效，清掉已选车次并催一次重查。
    emit selectionChanged();
}

void QueryPanel::setAutoRefresh(bool enabled, int seconds)
{
    m_autoRefreshEnabled = enabled;
    m_autoRefreshSeconds = seconds > 0 ? seconds : 15;
    const QSignalBlocker blockButton(m_autoRefreshPb);
    const QSignalBlocker blockCombo(m_refreshIntervalCb);
    m_autoRefreshPb->setChecked(enabled);
    const int index = m_refreshIntervalCb->findData(m_autoRefreshSeconds);
    if (index >= 0) {
        m_refreshIntervalCb->setCurrentIndex(index);
    }
    m_refreshHint->setText(enabled ? tr("等待刷新") : tr("已关闭"));
    // QSignalBlocker 抑制了 setChecked 的 toggled，恢复勾选后必须
    // 显式发布一次事实，否则 MainWindow 的 autoRefreshChanged 处理器不执行，
    // 界面显示"自动刷新已开启"但定时器从不启动。
    emit autoRefreshChanged(m_autoRefreshEnabled, m_autoRefreshSeconds);
    syncMoreMenuFromState();
}

void QueryPanel::setRefreshHint(const QString &text)
{
    if (m_refreshHint != nullptr) {
        m_refreshHint->setText(text);
    }
    // 更多菜单里的状态项也要实时反映，窄窗下这是唯一可见的状态出口。
    if (m_refreshStatusAction != nullptr) {
        m_refreshStatusAction->setText(tr("自动刷新：%1").arg(text));
    }
}

void QueryPanel::setCompact(bool compact)
{
    if (m_compact == compact) {
        return;
    }
    m_compact = compact;
    // 紧凑模式保留可见的自动刷新状态标签（#refreshHint），自动刷新不再
    // 只剩“更多”菜单里一行不可触发的禁用项。
    for (QWidget *w : {qobject_cast<QWidget *>(m_showTypePb),
                       qobject_cast<QWidget *>(m_autoRefreshPb),
                       qobject_cast<QWidget *>(m_refreshIntervalCb)}) {
        if (w != nullptr) {
            w->setVisible(!compact);
        }
    }
    if (m_refreshHint != nullptr) {
        m_refreshHint->setVisible(true);
    }
    for (const QPointer<QWidget> &guard : m_extraWidgets) {
        QWidget *w = guard.data();
        if (w == nullptr) {
            continue;
        }
        if (w != nullptr) {
            w->setVisible(!compact);
        }
    }
    if (m_morePb != nullptr) {
        m_morePb->setVisible(compact);
    }
    syncMoreMenuFromState();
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
        // 空输入不能只清校验错误就返回——旧 staFromCode 仍留在模型里，
        // queryTicket 会按旧站点发查询。显式清空名称与三字码并通知订阅者。
        clearValidationErrorFor(m_fromLe);
        updateStationCodes(QString(), uc.staToCode);
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kQueryTicketFromStationName, QString());
        emit selectionChanged();
        return;
    }

    const StationCodeResolution resolved = resolveStationCode(*m_directory, name);
    if (resolved.status == StationCodeStatus::DirectoryNotReady) {
        clearValidationErrorFor(m_fromLe);
        // 目录由网络异步加载，启动期可能比用户输入晚到。此时 codeByName 空
        // 不代表站名无效：先把站名落盘，installCompleters() 拿到目录后会补三字码。
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kQueryTicketFromStationName, name);
        postLog(_("车站目录尚未加载完成，已保存出发站名称'%1'，待目录就绪后解析三字码")
                            .arg(name));
        return;
    }
    if (resolved.status == StationCodeStatus::Missing) {
        const QString message =
            _("未找到出发站“%1”，请检查站名是否正确").arg(name);
        showValidationError(message, m_fromLe);
        postLog(_("抱歉，未找到出发站名称为'%1'的站点代码，请检查出发站的站点名称是否正确")
                            .arg(name));
        return;
    }
    clearValidationErrorFor(m_fromLe);
    // 站名只走 ConfigService 单一入口（经绑定表同步模型），不再手工双写模型。
    // 放在 emit 之前，保证订阅者看到的模型已是最新值。
    const bool changed = updateStationCodes(resolved.code, uc.staToCode);
    core::ConfigService &setting = m_configService;
    setting.setValue(core::kQueryTicketFromStationName, name);
    if (changed) {
        emit selectionChanged();
    }
}

void QueryPanel::onToEdited()
{
    const UserConfig &uc = m_config->getUserConfig();
    const QString name = m_toLe->text().trimmed();
    if (name.isEmpty())
    {
        // 清空到达站同样要同步模型，阻止按旧 staToCode 查询。
        clearValidationErrorFor(m_toLe);
        updateStationCodes(uc.staFromCode, QString());
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kQueryTicketToStationName, QString());
        emit selectionChanged();
        return;
    }

    const StationCodeResolution resolved = resolveStationCode(*m_directory, name);
    if (resolved.status == StationCodeStatus::DirectoryNotReady) {
        clearValidationErrorFor(m_toLe);
        core::ConfigService &setting = m_configService;
        setting.setValue(core::kQueryTicketToStationName, name);
        postLog(_("车站目录尚未加载完成，已保存到达站名称'%1'，待目录就绪后解析三字码")
                            .arg(name));
        return;
    }
    if (resolved.status == StationCodeStatus::Missing) {
        const QString message =
            _("未找到到达站“%1”，请检查站名是否正确").arg(name);
        showValidationError(message, m_toLe);
        postLog(_("抱歉，未找到到达站名称为'%1'的站点代码，请检查到达站的站点名称是否正确")
                            .arg(name));
        return;
    }
    clearValidationErrorFor(m_toLe);
    const bool changed = updateStationCodes(uc.staFromCode, resolved.code);
    core::ConfigService &setting = m_configService;
    setting.setValue(core::kQueryTicketToStationName, name);
    if (changed) {
        emit selectionChanged();
    }
}

void QueryPanel::onDateChanged(const QDate &date)
{
    const QString text = date.toString(dateStorageFormat());
    core::ConfigService &setting = m_configService;
    setting.setValue(core::kQueryTicketTourDate, text);
    // 日期框与三个快捷 chip 共用同一个状态：手动改日期时 chip 跟着变，
    // 选了非快捷日期时旧 chip 取消高亮。
    syncDateChips(date);
    // 改日期不应清掉站名校验红框，无效文本仍在输入框中。
    emit selectionChanged();
}

void QueryPanel::onSwapClicked()
{
    clearValidationErrorFor(m_fromLe);
    clearValidationErrorFor(m_toLe);
    const UserConfig &uc = m_config->getUserConfig();

    const QString from = m_fromLe->text().trimmed();
    const QString to = m_toLe->text().trimmed();
    m_fromLe->setText(to);
    m_toLe->setText(from);

    // 站名经 ConfigService 单一入口交换（绑定表同步模型），用局部变量保存交换前的
    // 值，避免直接 swap 模型成员。
    const QString fromName = uc.staToName;
    const QString toName = uc.staFromName;
    core::ConfigService &setting = m_configService;
    setting.setValue(core::kQueryTicketFromStationName, fromName);
    setting.setValue(core::kQueryTicketToStationName, toName);

    // 交换后的两个站名都要重新解析，且必须区分"没填"、"目录没到"和"站名真的不存在"。
    const StationCodeResolution fromResolved = resolveStationCode(*m_directory, fromName);
    const StationCodeResolution toResolved = resolveStationCode(*m_directory, toName);
    if (fromResolved.status == StationCodeStatus::Empty
        || toResolved.status == StationCodeStatus::Empty) {
        // 单侧为空：只解析非空那一侧，保留它原有的三字码，不能顺手清空有效站码。
        const QString fromCode = fromResolved.status == StationCodeStatus::Found
                                     ? fromResolved.code : QString();
        const QString toCode = toResolved.status == StationCodeStatus::Found
                                   ? toResolved.code : QString();
        updateStationCodes(fromCode, toCode);
        postLog(_("已交换站名；空的三字码留空，有效侧三字码保持不变"));
        if (!fromCode.isEmpty() || !toCode.isEmpty()) {
            emit selectionChanged();
        }
        return;
    }
    // 目录未就绪时先把站名交换落盘，三字码留空，等 installCompleters() 补齐；
    // 不能把启动时序误报成用户的输入错误。
    if (fromResolved.status == StationCodeStatus::DirectoryNotReady
        || toResolved.status == StationCodeStatus::DirectoryNotReady) {
        updateStationCodes(QString(), QString());
        postLog(_("车站目录尚未加载完成，已交换站名，待目录就绪后解析三字码"));
        // 站名已变：通知主窗口清空旧路线结果与已选车次，避免"站名新、表格旧"。
        emit selectionChanged();
        return;
    }
    if (fromResolved.status == StationCodeStatus::Missing) {
        // 交换后新的出发站是原到达站：提示必须与 fromCode 对应，不能拿交换前的站名。
        showValidationError(_("未找到出发站“%1”，请检查站名是否正确").arg(fromName), m_fromLe);
        postLog(_("抱歉，未找到出发站名称为'%1'的站点代码，请检查出发站的站点名称是否正确")
                            .arg(fromName));
        emit selectionChanged();
        return;
    }
    if (toResolved.status == StationCodeStatus::Missing) {
        // 同理，新的到达站是原出发站。
        showValidationError(_("未找到到达站“%1”，请检查站名是否正确").arg(toName), m_toLe);
        postLog(_("抱歉，未找到到达站名称为'%1'的站点代码，请检查到达站的站点名称是否正确")
                            .arg(toName));
        emit selectionChanged();
        return;
    }

    updateStationCodes(fromResolved.code, toResolved.code);
    emit selectionChanged();
}

} // namespace app
