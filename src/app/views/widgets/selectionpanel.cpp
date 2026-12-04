#include "app/views/widgets/selectionpanel.h"

#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QWidget>

#include "app/views/dialogs/passengerdialog.h"
#include "app/views/dialogs/seatdialog.h"
#include "app/views/dialogs/seattypedialog.h"
#include "app/views/dialogs/trainnodialog.h"
#include "app/views/widgets/bedwidget.h"
#include "app/state/selectionmodel.h"
#include "net/transport/networkexecutor.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/iorderflowservice.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/iorderflowservice.h"

SelectionPanel::SelectionPanel(net::NetworkExecutor *executor, IQueryService *query, IOrderFlowService *orderFlow, ConfigData *config, QWidget *dialogParent, QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_query(query)
    , m_orderFlow(orderFlow)
{
    m_selectionModel = new SelectionModel(this);
    m_passengerDialog = new PassengerDialog(m_executor, m_query, m_selectionModel, config, dialogParent);
    m_trainNoDialog = new TrainNoDialog(m_selectionModel, config, dialogParent);
    m_seatTypeDialog = new SeatTypeDialog(m_selectionModel, config, dialogParent);
    m_seatDialog = new SeatDialog(dialogParent);

    // 登录态失效只是一个事实：乘车人窗口要不要收起由选择区自己决定，
    // 要不要停抓票由 AppController 决定。以前网络层直接发"把窗口藏起来"的
    // 命令，这里是它唯一的消费者。
    connect(m_query, &IQueryService::sessionExpired,
            m_passengerDialog, &PassengerDialog::hide, Qt::QueuedConnection);

    // 标签由选择区自己维护；“已选座位”还要知道乘客人数，因此由这里合成。
    connect(m_passengerDialog, &PassengerDialog::selectedTipsChanged,
            this, [this](const QString &tips) { m_passengerTips->setText(tips); });
    connect(m_seatTypeDialog, &SeatTypeDialog::selectedTipsChanged,
            this, [this](const QString &tips) { m_seatTypeTips->setText(tips); });
    connect(m_trainNoDialog, &TrainNoDialog::selectedTipsChanged,
            this, [this](const QString &tips) { m_trainTips->setText(tips); });
    connect(m_seatDialog, &SeatDialog::seatSelectionChanged, this, &SelectionPanel::refreshSeatTips);
    connect(m_selectionModel, &SelectionModel::passengersChanged, this, &SelectionPanel::refreshSeatTips);
    // 选择模型是唯一数据源，变化直接推给网络线程。
    connect(m_selectionModel, &SelectionModel::passengersChanged,
            this, &SelectionPanel::pushSelectedPassengersToNet);

    m_widget = new QWidget;
    QGridLayout *gLayout = new QGridLayout(m_widget);
    m_passengerTips = new QLabel(QObject::tr("已选0/0"));
    m_trainTips = new QLabel(QObject::tr("已选0/0"));
    m_seatTypeTips = new QLabel(QObject::tr("已选0/0"));
    m_seatTips = new QLabel(QObject::tr("已选0/0"));

    QPushButton *pb = new QPushButton(QObject::tr("选择乘车人"));
    connect(pb, &QPushButton::clicked, m_passengerDialog, &PassengerDialog::show);
    gLayout->addWidget(pb, 0, 0, 1, 1);
    gLayout->addWidget(m_passengerTips, 0, 1, 1, 1);

    pb = new QPushButton(QObject::tr("选择车次"));
    connect(pb, &QPushButton::clicked, m_trainNoDialog, &TrainNoDialog::show);
    gLayout->addWidget(pb, 1, 0, 1, 1);
    gLayout->addWidget(m_trainTips, 1, 1, 1, 1);

    pb = new QPushButton(QObject::tr("选择席别"));
    connect(pb, &QPushButton::clicked, m_seatTypeDialog, &SeatTypeDialog::show);
    gLayout->addWidget(pb, 2, 0, 1, 1);
    gLayout->addWidget(m_seatTypeTips, 2, 1, 1, 1);

    pb = new QPushButton(QObject::tr("选座/铺"));
    connect(pb, &QPushButton::clicked, m_seatDialog, &SeatDialog::show);
    gLayout->addWidget(pb, 3, 0, 1, 1);
    gLayout->addWidget(m_seatTips, 3, 1, 1, 1);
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
    return m_trainNoDialog != nullptr && m_trainNoDialog->hasTrain(trainKey);
}

void SelectionPanel::autoAddTrain(const core::TrainChoice &choice)
{
    if (m_trainNoDialog == nullptr) {
        return;
    }
    m_trainNoDialog->addTrain(choice);
    m_trainNoDialog->addSelectedTrain(choice.label());
}

app::SeatChoice SelectionPanel::seatChoice(QChar seatType) const
{
    app::SeatChoice choice;
    if (m_seatDialog == nullptr) {
        return choice;
    }
    choice.seats = m_seatDialog->getChoosedSeats(seatType);
    choice.bedLow = m_seatDialog->getChoosedBeds(BEDLOW);
    choice.bedMiddle = m_seatDialog->getChoosedBeds(BEDMIDDLE);
    choice.bedHigh = m_seatDialog->getChoosedBeds(BEDHIGH);
    return choice;
}

QMap<QString, QString> SelectionPanel::trainNoMap() const
{
    return m_trainNoDialog != nullptr ? m_trainNoDialog->getTrainNoMap()
                                      : QMap<QString, QString>();
}

void SelectionPanel::setUp()
{
    m_passengerDialog->setUp();
    m_trainNoDialog->setUp();
    m_seatTypeDialog->setUp();
    // 列表刚填充完，把当前（可能为空的）乘客选择推一次给网络线程。
    pushSelectedPassengersToNet();
}

void SelectionPanel::refreshSeatTips()
{
    m_seatTips->setText(QObject::tr("已选%1/%2")
                        .arg(m_seatDialog->selectedSeatCount())
                        .arg(m_selectionModel->passengers().size()));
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
        m_executor->post([orderFlow = m_orderFlow, names]() { orderFlow->setSelectedPassengerNames(names); });
    });
}
