#include "app/views/dialogs/selltimequerydialog.h"
#include <QDate>
#include "core/domain/literals.h"
#include <QVBoxLayout>
#include <QPushButton>
#include <QTimer>
#include "net/transport/networkexecutor.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/iqueryservice.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"

SellTimeQueryDialog::SellTimeQueryDialog(net::NetworkExecutor *executor, IQueryService *query, const ConfigData *config, QWidget *parent)
    : QDialog(parent)
    , m_executor(executor)
    , m_query(query)
{
    m_config = config;
    QVBoxLayout *vlayout = new QVBoxLayout;
    QHBoxLayout *hlayout = new QHBoxLayout;
    QLabel *la = new QLabel(tr("起售车站: "));
    queryStaLe = new CompleteEdit(this);
    QPushButton *pb = new QPushButton(tr("查询"));
    m_queryPb = pb;
    m_queryTimer = new QTimer(this);
    m_queryTimer->setSingleShot(true);
    m_queryTimer->setInterval(12 * 1000);
    connect(m_queryTimer, &QTimer::timeout, this, [this]() {
        finishQuery(tr("查询超时，请检查网络后重试"));
    });
    msgLabel = new QLabel;
    msgLabel->setObjectName(QStringLiteral("formError"));
    dispLabel = new QLabel;
    connect(pb, &QPushButton::clicked, this, &SellTimeQueryDialog::queryScName);
    hlayout->addWidget(la);
    hlayout->addWidget(queryStaLe);
    hlayout->addWidget(pb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    vlayout->addWidget(msgLabel);
    vlayout->addWidget(dispLabel);
    vlayout->addStretch();
    setLayout(vlayout);
    resize(450, 300);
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

void SellTimeQueryDialog::finishQuery(const QString &message)
{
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
    cityStaName.clear();
    dispLabel->clear();
    QString staCode = getInputStaCode();
    if (staCode.isEmpty()) {
        finishQuery();
        return;
    }
    m_queryPb->setEnabled(false);
    m_queryPb->setText(tr("查询中…"));
    msgLabel->setText(tr("正在查询起售时间…"));
    m_queryTimer->start();
    const QString& code = staCode;
    m_executor->post([query = m_query, code]() { query->queryScName(code); });
}

void SellTimeQueryDialog::queryScNameReply(const core::SaleTimeStations &stations)
{
    if (stations.isEmpty()) {
        finishQuery(_("暂无查询结果"));
        return;
    }
    cityStaName = stations.codeToName;
    queryAllCacheSaleTime();
}

void SellTimeQueryDialog::queryAllCacheSaleTime()
{
    m_executor->post([query = m_query]() { query->queryAllCacheSaleTime(); });
}

void SellTimeQueryDialog::queryAllCacheSaleTimeReply(const core::SaleTimeCatalog &catalog)
{
    QString dispMsg;
    int count = 0;
    if (!catalog.ok) {
        finishQuery(_("查询失败，返回结果错误"));
        return;
    }
    if (catalog.isEmpty()) {
        finishQuery(_("暂无查询结果"));
        return;
    }
    // 只显示刚才查询的那几个车站：起售时刻表是全站的，界面按查询范围取。
    for (auto it = cityStaName.cbegin(); it != cityStaName.cend(); ++it) {
        const QString saleTime = catalog.saleTimeByStationCode.value(it.key());
        if (saleTime.size() < 4) {
            continue;
        }
        dispMsg += it.value() + _(": ") + saleTime.sliced(0, 2) + _(":") + saleTime.sliced(2, 2) + _("    ");
        count++;
        if (count > 3) {
            count = 0;
            dispMsg += _("\n");
        }
    }
    dispLabel->setText(dispMsg);
    queryLcTime();
}

void SellTimeQueryDialog::queryLcTime()
{
    QString staCode = getInputStaCode();
    if (staCode.isEmpty()) {
        return;
    }

    QString date = (*m_config).userConfig.tourDate;
    if (!date.isEmpty()) {
        date.remove('-');
    } else {
        date = QDate::currentDate().toString(_("yyyyMMdd"));
    }
    const QString& code = staCode;
    m_executor->post([query = m_query, code, date]() { query->queryLcTime(code, date); });
}

void SellTimeQueryDialog::queryLcTimeReply(const core::RelayTimeList &relays)
{
    QString dispMsg;
    int count = 0;
    if (relays.isEmpty()) {
        finishQuery();
        return;
    }
    finishQuery();
    //qDebug() << cityStaName;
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
        hours = entry.relayMinutes > 60 ? entry.relayMinutes / 60 : 0;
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
            [this](const QString &reason) { finishQuery(reason); }, Qt::QueuedConnection);
}
