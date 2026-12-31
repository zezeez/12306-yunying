#include "app/views/widgets/selectionpanel.h"

#include <QGridLayout>
#include <QStyle>
#include <QLabel>
#include <QFontMetrics>
#include <QPushButton>
#include <QResizeEvent>
#include <QSizePolicy>
#include <QTimer>
#include <QWidget>

#include "core/config/config_keys.h"
#include "core/config/config_service.h"
#include "core/domain/seat_type_catalog.h"

#include "app/views/dialogs/passengerdialog.h"
#include "app/views/dialogs/seatdialog.h"
#include "app/views/dialogs/seattypedialog.h"
#include "app/views/dialogs/trainnodialog.h"
#include "app/views/widgets/bedwidget.h"
#include "app/state/selectionmodel.h"
#include "net/transport/networkexecutor.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/ipassengerservice.h"
#include "net/contracts/iorderflowservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/iorderflowservice.h"

ElidedLabel::ElidedLabel(const QString &text, QWidget *parent)
    : QLabel(text, parent)
{
    // 关键：不让 sizeHint 随文本变长，否则 QGridLayout 会把第 2 列撑开，
    // 挤到第 3 列按钮的位置（文字盖住按钮，但按钮几何仍在、仍可点击）。
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    setElidedText(text);
}

void ElidedLabel::setElidedText(const QString &text)
{
    m_fullText = text;
    updateTooltip();
    applyElide();
}

void ElidedLabel::setHint(const QString &hint)
{
    m_hint = hint;
    updateTooltip();
}

void ElidedLabel::updateTooltip()
{
    setToolTip(m_hint.isEmpty() ? m_fullText
                                : tr("%1\n%2").arg(m_fullText, m_hint));
}

void ElidedLabel::applyElide()
{
    // 用 contentsRect 扣掉 QSS padding，留 2px 余量避免文字贴到按钮列。
    const int avail = qMax(0, contentsRect().width() - 2);
    QLabel::setText(QFontMetrics(font()).elidedText(m_fullText, Qt::ElideRight, avail));
}

void ElidedLabel::resizeEvent(QResizeEvent *event)
{
    QLabel::resizeEvent(event);
    // splitter 拖窄后按新列宽重新省略，长文本不再溢出。
    applyElide();
}

SelectionPanel::SelectionPanel(net::NetworkExecutor *executor, IQueryService *query,
                               IPassengerService *passenger,
                               IOrderFlowService *orderFlow, const ConfigData *config,
                               core::ConfigService &configService,
                               QWidget *dialogParent, QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_query(query)
    , m_passenger(passenger)
    , m_orderFlow(orderFlow)
    , m_configService(&configService)
{
    m_selectionModel = new SelectionModel(this);
    m_passengerDialog = new PassengerDialog(m_executor, m_passenger, m_selectionModel, config, configService, dialogParent);
    m_trainNoDialog = new TrainNoDialog(m_selectionModel, config, configService, dialogParent);
    m_seatTypeDialog = new SeatTypeDialog(m_selectionModel, config, configService, dialogParent);
    m_seatDialog = new SeatDialog(dialogParent);

    // 登录态失效只是一个事实：乘车人窗口要不要收起由选择区自己决定，
    // 要不要停抓票由 AppController 决定。以前网络层直接发"把窗口藏起来"的
    // 命令，这里是它唯一的消费者。
    if (m_passenger != nullptr) {
        connect(m_passenger, &IPassengerService::sessionExpired,
                m_passengerDialog, &PassengerDialog::hide, Qt::QueuedConnection);
        connect(m_passenger, &IPassengerService::sessionExpired,
                this, &SelectionPanel::clearForSessionChange, Qt::QueuedConnection);
    }

    // 标签由选择区自己维护；“已选座位”还要知道乘客人数，因此由这里合成。
    // 对话框只广播"选择变了"；摘要统一由选择模型合成，行内直接显示姓名/车次。
    connect(m_passengerDialog, &PassengerDialog::selectedTipsChanged,
            this, [this](const QString &) { refreshSummaries(); });
    connect(m_seatTypeDialog, &SeatTypeDialog::selectedTipsChanged,
            this, [this](const QString &) { refreshSummaries(); });
    connect(m_trainNoDialog, &TrainNoDialog::selectedTipsChanged,
            this, [this](const QString &) { refreshSummaries(); });
    connect(m_selectionModel, &SelectionModel::selectionChanged,
            this, &SelectionPanel::refreshSummaries);
    connect(m_seatDialog, &SeatDialog::seatSelectionChanged, this, [this]() {
        // 座位/铺位也纳入唯一快照：不再等查询时临时去对话框里读。
        m_syncingSeatFromDialog = true;
        m_selectionModel->beginBatch();
        for (QChar code : core::SeatTypeCatalog::reservableSubmitCodes()) {
            app::SeatChoice choice;
            choice.seats = m_seatDialog->getChoosedSeats(code);
            choice.bedLow = m_seatDialog->getChoosedBeds(BEDLOW);
            choice.bedMiddle = m_seatDialog->getChoosedBeds(BEDMIDDLE);
            choice.bedHigh = m_seatDialog->getChoosedBeds(BEDHIGH);
            m_selectionModel->setSeatChoice(code, choice);
        }
        m_selectionModel->endBatch();
        m_syncingSeatFromDialog = false;
        refreshSeatTips();
    });
    // 模型是唯一真相源：会话切换/外部清空时由快照重绘对话框，且过滤掉
    // 本次同步源为 SeatDialog 的回会事件。
    connect(m_selectionModel, &SelectionModel::seatChoicesChanged, this, [this]() {
        if (m_syncingSeatFromDialog) {
            return;
        }
        m_seatDialog->applyFromSnapshot(m_selectionModel->snapshot().seatChoices);
    });
    connect(m_selectionModel, &SelectionModel::passengersChanged, this, &SelectionPanel::refreshSeatTips);
    // 选择模型是唯一数据源，变化直接推给网络线程。
    connect(m_selectionModel, &SelectionModel::passengersChanged,
            this, &SelectionPanel::pushSelectedPassengersToNet);

    m_widget = new QWidget;
    m_widget->setObjectName(QStringLiteral("checklist"));
    QGridLayout *gLayout = new QGridLayout(m_widget);
    gLayout->setContentsMargins(0, 0, 0, 0);
    gLayout->setHorizontalSpacing(8);
    gLayout->setVerticalSpacing(3);
    gLayout->setColumnStretch(1, 1);

    m_passengerTips = new ElidedLabel(QObject::tr("未选择"));
    m_trainTips = new ElidedLabel(QObject::tr("未选择"));
    m_seatTypeTips = new ElidedLabel(QObject::tr("未选择"));
    m_seatTips = new ElidedLabel(seatTipsText(0, 0));
    for (ElidedLabel *tips : {m_passengerTips, m_trainTips, m_seatTypeTips, m_seatTips}) {
        tips->setObjectName(QStringLiteral("checklistValue"));
    }

    // 清单按「必填条件 / 可选步骤」分组：候补与支付也是抢票流程的一部分。
    // 分组标题已表达必填/可选，行名不再重复标注；开关归设置页，清单只读状态。
    const auto addSection = [&](int row, const QString &text) {
        QLabel *section = new QLabel(text);
        section->setObjectName(QStringLiteral("checklistSection"));
        gLayout->addWidget(section, row, 0, 1, 3);
    };

    // 每一行都是「条件名 / 当前值 / 编辑」：先看现状，再点编辑改。
    const auto addRow = [&](int row, const QString &name, ElidedLabel *tips,
                            QPushButton **button, const QString &title) {
        QLabel *nameLabel = new QLabel(name);
        nameLabel->setObjectName(QStringLiteral("checklistName"));
        gLayout->addWidget(nameLabel, row, 0);
        gLayout->addWidget(tips, row, 1);
        QPushButton *edit = new QPushButton(QObject::tr("编辑"));
        edit->setObjectName(QStringLiteral("linkButton"));
        edit->setToolTip(QObject::tr("编辑%1").arg(title));
        edit->setAccessibleName(QObject::tr("编辑%1").arg(title));
        edit->setFlat(true);
        gLayout->addWidget(edit, row, 2, 1, 1, Qt::AlignRight);
        *button = edit;
    };

    // 候补/支付的开关归设置页，清单只显示状态；「编辑」入口仍在同一行。
    const auto addStatusRow = [&](int row, const QString &name, ElidedLabel **status,
                                  QPushButton **button, const QString &title) {
        QLabel *nameLabel = new QLabel(name);
        nameLabel->setObjectName(QStringLiteral("checklistName"));
        gLayout->addWidget(nameLabel, row, 0);
        ElidedLabel *value = new ElidedLabel(QObject::tr("未启用"));
        value->setObjectName(QStringLiteral("checklistValue"));
        gLayout->addWidget(value, row, 1);
        QPushButton *edit = new QPushButton(QObject::tr("编辑"));
        edit->setObjectName(QStringLiteral("linkButton"));
        edit->setToolTip(QObject::tr("编辑%1").arg(title));
        edit->setAccessibleName(QObject::tr("编辑%1").arg(title));
        edit->setFlat(true);
        gLayout->addWidget(edit, row, 2, 1, 1, Qt::AlignRight);
        *status = value;
        *button = edit;
    };

    addSection(0, QObject::tr("必填条件"));
    QPushButton *passengerPb = nullptr;
    addRow(1, QObject::tr("乘车人"), m_passengerTips, &passengerPb, QObject::tr("乘车人"));
    connect(passengerPb, &QPushButton::clicked, m_passengerDialog, &PassengerDialog::show);

    QPushButton *trainPb = nullptr;
    addRow(2, QObject::tr("车次"), m_trainTips, &trainPb, QObject::tr("车次"));
    connect(trainPb, &QPushButton::clicked, m_trainNoDialog, &TrainNoDialog::show);

    QPushButton *seatTypePb = nullptr;
    addRow(3, QObject::tr("席别"), m_seatTypeTips, &seatTypePb, QObject::tr("席别"));
    connect(seatTypePb, &QPushButton::clicked, m_seatTypeDialog, &SeatTypeDialog::show);

    addSection(4, QObject::tr("可选步骤"));
    QPushButton *seatPb = nullptr;
    addRow(5, QObject::tr("选座/铺"), m_seatTips, &seatPb, QObject::tr("选座/铺"));
    connect(seatPb, &QPushButton::clicked, m_seatDialog, &SeatDialog::show);

    QPushButton *candidatePb = nullptr;
    addStatusRow(6, QObject::tr("候补购票"), &m_candidateStatus, &candidatePb, QObject::tr("候补设置"));
    connect(candidatePb, &QPushButton::clicked, this, [this]() {
        emit settingsPageRequested(QStringLiteral("candidate"));
    });

    QPushButton *payPb = nullptr;
    addStatusRow(7, QObject::tr("主动支付"), &m_payStatus, &payPb, QObject::tr("支付设置"));
    connect(payPb, &QPushButton::clicked, this, [this]() {
        emit settingsPageRequested(QStringLiteral("pay"));
    });

    // 清单外层是 widgetResizable 的滚动容器：不给最后一行下面留空白行，富余高度会均摊到
    // 这 8 个数据行上，行间距被拉大、清单看起来散成一屏。尾行吃掉全部多余高度，行贴顶排布。
    gLayout->setRowStretch(gLayout->rowCount(), 1);

    // 初始文案由合成逻辑统一产出，避免写死值与规则漂移；seat 未选时显示
    // "未选择（可选 N）"，N 随乘车人数变化（passengersChanged 已连接刷新）。
    refreshSummaries();
    // 只读展示：从配置读一次，清单不会回写任何配置。
    refreshOptionalState();
}

SelectionModel *SelectionPanel::selection() const
{
    return m_selectionModel;
}

const QStringList &SelectionPanel::passengers() const
{
    return m_selectionModel->passengers();
}

const QList<QString> &SelectionPanel::seatTypes() const
{
    return m_selectionModel->seatTypes();
}

const QList<core::TrainIdentifyKey> &SelectionPanel::trainList() const
{
    return m_selectionModel->trainList();
}

const QSet<core::TrainIdentifyKey> &SelectionPanel::trainSet() const
{
    return m_selectionModel->trainSet();
}

PassengerDialog *SelectionPanel::passengerDialog() const
{
    return m_passengerDialog;
}

TrainNoDialog *SelectionPanel::trainNoDialog() const
{
    return m_trainNoDialog;
}

SeatTypeDialog *SelectionPanel::seatTypeDialog() const
{
    return m_seatTypeDialog;
}

SeatDialog *SelectionPanel::seatDialog() const
{
    return m_seatDialog;
}

bool SelectionPanel::hasTrain(const core::TrainIdentifyKey &trainKey) const
{
    // 可选车次集合来自模型：换查询条件后模型清空，这里立刻跟着变。
    return m_selectionModel->knownTrains().contains(trainKey);
}

void SelectionPanel::autoAddTrain(const core::TrainChoice &choice)
{
    // #17：一次增开要改「已知车次」和「选中集合」两处，各自都会 flushDirty。
    // 包进批处理，把两次 trainsChanged/selectionChanged 合并为一次刷新。
    m_selectionModel->beginBatch();
    m_selectionModel->addKnownTrain(choice);
    m_selectionModel->selectTrains({choice.label()});
    m_selectionModel->endBatch();
}

void SelectionPanel::addTrains(const QList<core::TrainChoice> &choices)
{
    // 表格一次会刷新上百趟车：批量写入，结束时只广播一次。
    m_selectionModel->beginBatch();
    for (const core::TrainChoice &choice : choices) {
        m_selectionModel->addKnownTrain(choice);
    }
    m_selectionModel->endBatch();
}

void SelectionPanel::replaceKnownTrains(const QList<core::TrainChoice> &choices)
{
    m_selectionModel->replaceKnownTrains(choices);
}

void SelectionPanel::finishAddingTrains()
{
    if (m_trainNoDialog) {
        m_trainNoDialog->addTrainFinish();
    }
}

void SelectionPanel::selectTrain(const core::TrainIdentifyKey &trainKey)
{
    m_selectionModel->selectTrains({trainKey});
}

void SelectionPanel::unselectTrain(const core::TrainIdentifyKey &trainKey)
{
    m_selectionModel->unselectTrains({trainKey});
}

void SelectionPanel::selectAllTrains()
{
    m_selectionModel->selectAllKnownTrains();
}

void SelectionPanel::clearSelectedTrains()
{
    m_selectionModel->clearSelectedTrains();
}

void SelectionPanel::clearForQueryChange()
{
    m_selectionModel->clearForNewQuery();
}

void SelectionPanel::clearForSessionChange()
{
    // H4：抢票锁定态下 clearPassenger() 会被 isEdit 门控吞掉，必须走强制清空。
    m_passengerDialog->clearPassengerForced();
    m_selectionModel->clearForSessionChange();
    // 对话框不是第二真相源：模型清空后由快照重绘座位/铺位与席别列表，
    // 避免界面显示上一账号的选择、而提交快照为空或回灌旧勾选。
    m_seatDialog->applyFromSnapshot(m_selectionModel->snapshot().seatChoices);
    m_seatTypeDialog->renderFromSnapshot(m_selectionModel->seatTypes());
    pushSelectedPassengersToNet();
    refreshSummaries();
}

app::SeatChoice SelectionPanel::seatChoice(QChar seatType) const
{
    return m_selectionModel->seatChoice(seatType);
}

QMap<QString, QString> SelectionPanel::trainNoMap() const
{
    return m_selectionModel->trainNoMap();
}

void SelectionPanel::setUp()
{
    m_passengerDialog->setUp();
    m_trainNoDialog->setUp();
    m_seatTypeDialog->setUp();
    // 列表刚填充完，把当前（可能为空的）乘客选择推一次给网络线程。
    pushSelectedPassengersToNet();
}

void SelectionPanel::focusField(const QString &field)
{
    clearFieldErrors();
    QLabel *target = nullptr;
    QWidget *dialog = nullptr;
    if (field == QLatin1String("passenger")) {
        target = m_passengerTips;
        dialog = m_passengerDialog;
    } else if (field == QLatin1String("train")) {
        target = m_trainTips;
        dialog = m_trainNoDialog;
    } else if (field == QLatin1String("seat")) {
        target = m_seatTypeTips;
        dialog = m_seatTypeDialog;
    }
    if (target != nullptr) {
        target->setProperty("error", true);
        target->style()->unpolish(target);
        target->style()->polish(target);
    }
    if (dialog != nullptr) {
        dialog->show();
        dialog->raise();
    }
}

void SelectionPanel::markMissing(const QStringList &fields)
{
    // P1-4：先清旧红标，再按本次缺项一次性全标红——此前每轮只标一处，
    // 用户修好第一处才发现第二处还缺。
    clearFieldErrors();
    for (const QString &field : fields) {
        QLabel *target = nullptr;
        if (field == QLatin1String("passenger")) {
            target = m_passengerTips;
        } else if (field == QLatin1String("train")) {
            target = m_trainTips;
        } else if (field == QLatin1String("seat")) {
            target = m_seatTypeTips;
        }
        if (target != nullptr) {
            target->setProperty("error", true);
            target->style()->unpolish(target);
            target->style()->polish(target);
        }
    }
}

void SelectionPanel::clearFieldErrors()
{
    for (QLabel *tips : {m_passengerTips, m_trainTips, m_seatTypeTips, m_seatTips}) {
        if (tips != nullptr && tips->property("error").toBool()) {
            tips->setProperty("error", false);
            tips->style()->unpolish(tips);
            tips->style()->polish(tips);
        }
    }
}

void SelectionPanel::refreshOptionalState()
{
    // 只读状态：设置页是开关的唯一控制方，这里仅重读配置刷新文字。
    refreshOptionalSummaries();
}

void SelectionPanel::refreshOptionalSummaries()
{
    if (m_configService == nullptr || m_candidateStatus == nullptr || m_payStatus == nullptr) {
        return;
    }

    const bool candidate = m_configService->value(core::kCandidateSettingCandidateTicket, false).toBool();
    QString candidateText = candidate ? QObject::tr("启用") : QObject::tr("未启用");
    if (candidate) {
        QStringList modes;
        if (m_configService->value(core::kCandidateSettingOnlyCandidate, false).toBool()) {
            modes << QObject::tr("只候补");
        }
        if (m_configService->value(core::kCandidateSettingPrioCandidate, false).toBool()) {
            modes << QObject::tr("优先候补");
        }
        if (m_configService->value(core::kCandidateSettingForceCandidate, false).toBool()) {
            modes << QObject::tr("强制候补");
        }
        if (!modes.isEmpty()) {
            candidateText += QObject::tr(" · %1").arg(modes.join(QStringLiteral("/")));
        }
    }
    m_candidateStatus->setElidedText(candidateText);
    m_candidateStatus->setHint(QObject::tr("开关在设置页；“编辑”可调整候补参数"));
    m_candidateStatus->setAccessibleName(QObject::tr("候补购票状态，%1").arg(candidateText));

    const bool pay = m_configService->value(core::kPaySettingActivePay, false).toBool();
    const QString payText = pay ? QObject::tr("启用 · 打开支付页") : QObject::tr("未启用");
    m_payStatus->setElidedText(payText);
    m_payStatus->setHint(QObject::tr("开关在设置页；“编辑”可选择支付方式"));
    m_payStatus->setAccessibleName(QObject::tr("主动支付状态，%1").arg(payText));
}

void SelectionPanel::refreshSeatTips()
{
    // 未选座显示"未选择（可选 N）"（N 随乘车人数变化，passengersChanged 会
    // 触发本函数）；已选显示 x/N。文案规则集中在 seatTipsText 里。
    const int passengerCount = static_cast<int>(m_selectionModel->passengers().size());
    m_seatDialog->setPassengerCount(passengerCount);
    QString text = seatTipsText(m_seatDialog->selectedSeatCount(), passengerCount);
    // 铺位偏好也要在摘要里可见，否则用户设了上/中/下铺却看不到任何反馈。
    const int high = m_seatDialog->getChoosedBeds(BEDHIGH);
    const int middle = m_seatDialog->getChoosedBeds(BEDMIDDLE);
    const int low = m_seatDialog->getChoosedBeds(BEDLOW);
    QStringList beds;
    if (high > 0) { beds << QObject::tr("上铺×%1").arg(high); }
    if (middle > 0) { beds << QObject::tr("中铺×%1").arg(middle); }
    if (low > 0) { beds << QObject::tr("下铺×%1").arg(low); }
    if (!beds.isEmpty()) {
        text += QObject::tr("，%1").arg(beds.join(QStringLiteral(" ")));
    }
    m_seatTips->setElidedText(text);
}

void SelectionPanel::refreshSummaries()
{
    const auto brief = [](const QStringList &items) {
        const int limit = 3;
        QString text = items.mid(0, limit).join(QStringLiteral("、"));
        if (items.size() > limit) {
            text += QObject::tr("…等 %1 项").arg(items.size());
        }
        return text;
    };

    const QStringList passengers = m_selectionModel->passengers();
    m_passengerTips->setElidedText(passengers.isEmpty()
                                       ? checklistUnselectedText(m_passengerDialog->candidateCount())
                                       : QObject::tr("已选 %1 人：%2")
                                             .arg(passengers.size())
                                             .arg(brief(passengers)));

    // L56：按用户选择顺序原样输出 trainKeyText（自带完整括号），不再删左括号或字典序重排。
    QStringList trains;
    for (const core::TrainIdentifyKey &key : m_selectionModel->trainList()) {
        trains.append(core::trainKeyText(key));
    }
    m_trainTips->setElidedText(trains.isEmpty()
                                   ? checklistUnselectedText(m_trainNoDialog->candidateCount())
                                   : QObject::tr("已选 %1 趟：%2").arg(trains.size()).arg(brief(trains)));

    const QList<QString> seatTypes = m_selectionModel->seatTypes();
    m_seatTypeTips->setElidedText(seatTypes.isEmpty()
                                      ? checklistUnselectedText(m_seatTypeDialog->candidateCount())
                                      : QObject::tr("已选 %1 类：%2")
                                            .arg(seatTypes.size())
                                            .arg(brief(seatTypes)));
    refreshSeatTips();
}

void SelectionPanel::pushSelectedPassengersToNet()
{
    if (m_passengerPushPending) {
        return;
    }
    m_passengerPushPending = true;
    // 单次事件循环后统一投递：登录/刷新会逐条 add 乘车人，每次都 post 会在网络线程排队。
    QTimer::singleShot(0, this, [this]() {
        m_passengerPushPending = false;
        const QStringList names = m_selectionModel->passengers();
        const QList<core::Passenger> items = m_selectionModel->passengerItems();
        m_executor->post([orderFlow = m_orderFlow, names, items]() {
            orderFlow->setSelectedPassengerNames(names);
            orderFlow->setSelectedPassengerItems(items);
        });
    });
}
