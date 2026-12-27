#include "app/views/dialogs/selltimequerydialog.h"
#include <QDate>
#include "core/domain/literals.h"
#include <QIcon>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QPushButton>
#include <QTimer>
#include "net/transport/networkexecutor.h"
#include "net/contracts/iqueryservice.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"

#include <algorithm>

SellTimeQueryDialog::SellTimeQueryDialog(net::NetworkExecutor *executor, IQueryService *query, const ConfigData *config, QWidget *parent)
    : QDialog(parent)
    , m_executor(executor)
    , m_query(query)
{
    m_config = config;
    setWindowTitle(tr("起售时间查询"));
    setWindowIcon(QIcon(QStringLiteral(":/icon/images/ticket.ico")));
    setAccessibleName(tr("起售时间查询对话框"));
    QVBoxLayout *vlayout = new QVBoxLayout;
    QHBoxLayout *hlayout = new QHBoxLayout;
    QLabel *la = new QLabel(tr("起售车站: "));
    queryStaLe = new CompleteEdit(this);
    queryStaLe->setObjectName(QStringLiteral("sellTimeStationEdit"));
    queryStaLe->setAccessibleName(tr("起售车站"));
    la->setBuddy(queryStaLe);
    QPushButton *pb = new QPushButton(tr("查询"));
    pb->setObjectName(QStringLiteral("sellTimeQueryButton"));
    pb->setAccessibleName(tr("查询起售时间"));
    // 唯一 Enter 路径走 returnPressed -> queryScName；关闭 autoDefault 防止 QDialog
    // 默认按钮与 returnPressed 叠加造成重复查询（L68：只保留单一触发链）。
    pb->setAutoDefault(false);
    pb->setDefault(false);
    m_queryPb = pb;
    m_queryTimer = new QTimer(this);
    m_queryTimer->setSingleShot(true);
    m_queryTimer->setInterval(12 * 1000);
    msgLabel = new QLabel;
    // L59：状态文案使用中性深色，不再套用 formError 红色错误样式。
    msgLabel->setObjectName(QStringLiteral("sellTimeStatusLabel"));
    msgLabel->setWordWrap(true);
    dispLabel = new QLabel;
    dispLabel->setObjectName(QStringLiteral("sellTimeResultLabel"));
    dispLabel->setWordWrap(true);
    dispLabel->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    dispLabel->setAccessibleName(tr("起售查询结果"));
    connect(pb, &QPushButton::clicked, this, &SellTimeQueryDialog::queryScName);
    // M18：起售查询同样使用 CompleteEdit，回车提交当前补全后直接发起查询。
    connect(queryStaLe, &QLineEdit::returnPressed, this, &SellTimeQueryDialog::queryScName);
    hlayout->addWidget(la);
    hlayout->addWidget(queryStaLe, 1);
    hlayout->addWidget(pb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    vlayout->addWidget(msgLabel);

    // L59：结果放进可滚动区域并允许换行/复制，长结果不再撑大对话框。
    QScrollArea *resultScroll = new QScrollArea(this);
    resultScroll->setObjectName(QStringLiteral("sellTimeResultScroll"));
    resultScroll->setWidgetResizable(true);
    resultScroll->setWidget(dispLabel);
    vlayout->addWidget(resultScroll, 1);
    setLayout(vlayout);
    setMinimumSize(480, 360);
    resize(560, 420);
}

SellTimeQueryDialog::~SellTimeQueryDialog()
{

}

void SellTimeQueryDialog::setup()
{

}

void SellTimeQueryDialog::setStationCodeResolver(std::function<QString(const QString &)> resolver)
{
    stationCodeResolver = std::move(resolver);
}

QString SellTimeQueryDialog::getInputStaCode()
{
    QString staCode;
    QString staName = queryStaLe->text().trimmed();
    if (staName.isEmpty()) {
        msgLabel->setText(_("请先输入起售车站"));
        return staCode;
    }
    staCode = stationCodeResolver ? stationCodeResolver(staName) : QString();
    if (staCode.isEmpty()) {
        msgLabel->setText(_("该站点不存在，请更换站点后再试"));
        return staCode;
    }
    msgLabel->clear();
    return staCode;
}

void SellTimeQueryDialog::finishQuery(const QString &message, quint64 generation)
{
    // M23：旧代的超时/回包/失败不得改写新一轮的按钮、文案与结果。
    if (generation != 0 && generation != m_queryGeneration) {
        return;
    }
    m_queryTimer->stop();
    if (m_queryPb != nullptr) {
        m_queryPb->setEnabled(true);
        m_queryPb->setText(tr("查询"));
    }
    if (!message.isEmpty()) {
        msgLabel->setText(message);
    }
}

void SellTimeQueryDialog::queryScName()
{
    const quint64 generation = ++m_queryGeneration;
    cityStaName.clear();
    dispLabel->clear();
    const QString staCode = getInputStaCode();
    if (staCode.isEmpty()) {
        finishQuery(QString(), generation);
        return;
    }
    // 发请求时冻结本轮站名与站码：中途改输入框不影响在途回包链。
    m_stationNameSnapshot = queryStaLe->text().trimmed();
    m_staCodeSnapshot = staCode;
    // 在途时保持按钮可点：用户再次点击以新代次重查，旧代超时/回包按代次丢弃（M23）。
    m_queryPb->setEnabled(true);
    m_queryPb->setText(tr("查询中…"));
    msgLabel->setText(tr("正在查询 %1 起售时间…").arg(m_stationNameSnapshot));
    // 旧代超时连接先断开，避免多次点击累积多个超时回调。
    m_queryTimer->disconnect(this);
    connect(m_queryTimer, &QTimer::timeout, this, [this, generation]() {
        finishQuery(tr("查询超时，请检查网络后重试"), generation);
    });
    m_queryTimer->start();
    const QString code = staCode;
    m_executor->post([query = m_query, code, generation]() {
        query->queryScName(code, generation);
    });
}

void SellTimeQueryDialog::queryScNameReply(quint64 generation,
                                           const core::SaleTimeStations &stations)
{
    if (generation != m_queryGeneration) {
        return;
    }
    if (stations.isEmpty()) {
        finishQuery(_("暂无查询结果"), generation);
        return;
    }
    cityStaName = stations.codeToName;
    queryAllCacheSaleTime(generation);
}

void SellTimeQueryDialog::queryAllCacheSaleTime(quint64 generation)
{
    m_executor->post([query = m_query, generation]() {
        query->queryAllCacheSaleTime(generation);
    });
}

void SellTimeQueryDialog::queryAllCacheSaleTimeReply(quint64 generation,
                                                     const core::SaleTimeCatalog &catalog)
{
    if (generation != m_queryGeneration) {
        return;
    }
    QString dispMsg;
    int count = 0;
    if (!catalog.ok) {
        finishQuery(_("查询失败，返回结果错误"), generation);
        return;
    }
    if (catalog.isEmpty()) {
        finishQuery(_("暂无查询结果"), generation);
        return;
    }
    // 只显示刚才查询的那几个车站：起售时刻表是全站的，界面按查询范围取。
    // QMap 按站码字典序迭代（BXP 先于 VNP）对用户没有意义：改为按站名区域
    // 设置排序（localeAwareCompare），显示顺序稳定可读（L77 键序修正）。
    struct StationSaleTime {
        QString name;
        QString saleTime;
    };
    QList<StationSaleTime> ordered;
    for (auto it = cityStaName.cbegin(); it != cityStaName.cend(); ++it) {
        const QString saleTime = catalog.saleTimeByStationCode.value(it.key());
        if (saleTime.size() < 4) {
            continue;
        }
        ordered.append({it.value(), saleTime});
    }
    std::sort(ordered.begin(), ordered.end(),
              [](const StationSaleTime &a, const StationSaleTime &b) {
                  return QString::localeAwareCompare(a.name, b.name) < 0;
              });
    for (const StationSaleTime &entry : ordered) {
        dispMsg += entry.name + _(": ") + entry.saleTime.sliced(0, 2) + _(":") + entry.saleTime.sliced(2, 2) + _("    ");
        count++;
        if (count > 3) {
            count = 0;
            dispMsg += _("\n");
        }
    }
    dispLabel->setText(dispMsg);
    queryLcTime(generation);
}

void SellTimeQueryDialog::queryLcTime(quint64 generation)
{
    if (generation != m_queryGeneration || m_staCodeSnapshot.isEmpty()) {
        return;
    }

    QString date = (*m_config).userConfig.tourDate;
    if (!date.isEmpty()) {
        date.remove('-');
    } else {
        date = QDate::currentDate().toString(_("yyyyMMdd"));
    }
    const QString code = m_staCodeSnapshot;
    m_executor->post([query = m_query, code, date, generation]() {
        query->queryLcTime(code, date, generation);
    });
}

void SellTimeQueryDialog::queryLcTimeReply(quint64 generation,
                                           const core::RelayTimeList &relays)
{
    if (generation != m_queryGeneration) {
        return;
    }
    QString dispMsg;
    int count = 0;
    if (relays.isEmpty()) {
        finishQuery(QString(), generation);
        // 查询链已收口：清掉“正在查询…”状态提示，避免提示与可点按钮并存（L77）。
        msgLabel->clear();
        return;
    }
    finishQuery(QString(), generation);
    msgLabel->clear();
    dispMsg += _("\n\n同城换乘时间参考: \n");
    for (const core::RelayTimeEntry &entry : relays.entries) {
        const QString staFromName = cityStaName.value(entry.fromStationCode);
        const QString staToName = cityStaName.value(entry.toStationCode);
        if (staFromName.isEmpty() || staToName.isEmpty()) {
            continue;
        }
        dispMsg += _("%1->%2(%3): ").arg(staFromName, staToName,
                                         entry.fromStationCode != entry.toStationCode ? _("同城") : _("站内"));
        int hours, minutes;
        // L77：整除而非 >60 判断，恰好 60 分钟显示“1小时0分钟”而非“0分钟”。
        hours = entry.relayMinutes / 60;
        minutes = entry.relayMinutes % 60;
        dispMsg += hours > 0 ? _("%1小时%2分钟").arg(hours).arg(minutes) + _("    "): _("%1分钟").arg(minutes) + _("    ");
        count++;
        if (count > 1) {
            count = 0;
            dispMsg += _("\n");
        }
    }
    dispLabel->setText(dispLabel->text() + dispMsg);
}

void SellTimeQueryDialog::setQueryText(const QString &text)
{
    queryStaLe->setText(text);
}

void SellTimeQueryDialog::setCompleter(InputCompleter *ic)
{
    queryStaLe->setCompleter(ic);
}

// 起售时间、缓存起售时间与临客查询的返回都在本对话框内消化。
// 载荷已经是强类型：接线直接连槽，不用再拷贝一份 QVariantMap。
void SellTimeQueryDialog::wireServiceEvents()
{
    IQueryService *query = m_query;
    connect(query, &IQueryService::saleTimeStationsReceived,
            this, &SellTimeQueryDialog::queryScNameReply, Qt::QueuedConnection);
    connect(query, &IQueryService::saleTimeCatalogReceived,
            this, &SellTimeQueryDialog::queryAllCacheSaleTimeReply, Qt::QueuedConnection);
    connect(query, &IQueryService::relayTimeListReceived,
            this, &SellTimeQueryDialog::queryLcTimeReply, Qt::QueuedConnection);
    connect(query, &IQueryService::saleTimeQueryFailed, this,
            [this](quint64 generation, const QString &reason) {
                finishQuery(reason, generation);
            }, Qt::QueuedConnection);
}
