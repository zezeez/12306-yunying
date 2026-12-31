#include "app/views/dialogs/selltimequerydialog.h"
#include <QDate>
#include "core/domain/literals.h"
#include <QApplication>
#include <QClipboard>
#include <QHeaderView>
#include <QIcon>
#include <QKeySequence>
#include <QShortcut>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <QPushButton>
#include <QTimer>
#include "net/transport/networkexecutor.h"
#include "net/contracts/isaletimeservice.h"
#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"

#include <algorithm>

SellTimeQueryDialog::SellTimeQueryDialog(net::NetworkExecutor *executor, ISaleTimeService *query, const ConfigData *config, QWidget *parent)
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
    // UI-7：结构化结果表替代大段拼接文本，支持按列排序、行筛选与复制单行。
    resultTable = new QTableWidget(0, 3, this);
    resultTable->setObjectName(QStringLiteral("sellTimeResultTable"));
    resultTable->setAccessibleName(tr("起售查询结果"));
    resultTable->setHorizontalHeaderLabels({tr("车站"), tr("起售时间"), tr("同城换乘时间参考")});
    resultTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    resultTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    resultTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
    resultTable->setSortingEnabled(true);
    resultTable->verticalHeader()->hide();
    resultTable->horizontalHeader()->setStretchLastSection(true);
    resultTable->setWordWrap(false);
    auto *copyShortcut = new QShortcut(QKeySequence::Copy, resultTable);
    copyShortcut->setContext(Qt::WidgetShortcut);
    connect(copyShortcut, &QShortcut::activated, this, &SellTimeQueryDialog::copySelectedRows);
    filterLe = new QLineEdit(this);
    filterLe->setObjectName(QStringLiteral("sellTimeResultFilter"));
    filterLe->setPlaceholderText(tr("筛选车站或换乘时间…"));
    filterLe->setAccessibleName(tr("筛选起售结果"));
    connect(filterLe, &QLineEdit::textChanged, this, &SellTimeQueryDialog::applyResultFilter);
    connect(pb, &QPushButton::clicked, this, &SellTimeQueryDialog::queryScName);
    // M18：起售查询同样使用 CompleteEdit，回车提交当前补全后直接发起查询。
    connect(queryStaLe, &QLineEdit::returnPressed, this, &SellTimeQueryDialog::queryScName);
    hlayout->addWidget(la);
    hlayout->addWidget(queryStaLe, 1);
    hlayout->addWidget(pb);
    hlayout->addStretch();
    vlayout->addLayout(hlayout);
    vlayout->addWidget(msgLabel);
    vlayout->addWidget(filterLe);
    vlayout->addWidget(resultTable, 1);
    setLayout(vlayout);
    setMinimumSize(520, 360);
    resize(620, 440);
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
    if (resultTable != nullptr) {
        resultTable->setSortingEnabled(false);
        resultTable->setRowCount(0);
        resultTable->setSortingEnabled(true);
    }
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
    if (!catalog.ok) {
        finishQuery(_("查询失败，返回结果错误"), generation);
        return;
    }
    if (catalog.isEmpty()) {
        finishQuery(_("暂无查询结果"), generation);
        return;
    }
    // 只显示刚才查询的那几个车站；按站名区域排序（localeAwareCompare），顺序稳定可读。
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
    resultTable->setSortingEnabled(false);
    resultTable->setRowCount(ordered.size());
    for (int row = 0; row < ordered.size(); ++row) {
        const QString formatted = ordered[row].saleTime.sliced(0, 2) + _(":")
                                + ordered[row].saleTime.sliced(2, 2);
        resultTable->setItem(row, 0, new QTableWidgetItem(ordered[row].name));
        resultTable->setItem(row, 1, new QTableWidgetItem(formatted));
        resultTable->setItem(row, 2, new QTableWidgetItem);
    }
    resultTable->setSortingEnabled(true);
    resultTable->sortItems(0, Qt::AscendingOrder);
    applyResultFilter();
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
    finishQuery(QString(), generation);
    msgLabel->clear();
    // 把同城换乘参考写到对应车站行：按站名反查表格行，不拼接到文本末尾。
    QMap<QString, QStringList> relayByFrom;
    for (const core::RelayTimeEntry &entry : relays.entries) {
        const QString staFromName = cityStaName.value(entry.fromStationCode);
        const QString staToName = cityStaName.value(entry.toStationCode);
        if (staFromName.isEmpty() || staToName.isEmpty()) {
            continue;
        }
        const int hours = entry.relayMinutes / 60;
        const int minutes = entry.relayMinutes % 60;
        const QString duration = hours > 0 ? _("%1小时%2分钟").arg(hours).arg(minutes)
                                           : _("%1分钟").arg(minutes);
        relayByFrom[staFromName].append(
            _("%1->%2(%3) %4").arg(staFromName, staToName,
                                   entry.fromStationCode != entry.toStationCode ? _("同城") : _("站内"),
                                   duration));
    }
    if (relayByFrom.isEmpty() || resultTable == nullptr) {
        return;
    }
    resultTable->setSortingEnabled(false);
    for (int row = 0; row < resultTable->rowCount(); ++row) {
        QTableWidgetItem *nameItem = resultTable->item(row, 0);
        if (nameItem == nullptr) {
            continue;
        }
        const QStringList items = relayByFrom.value(nameItem->text());
        if (!items.isEmpty()) {
            QTableWidgetItem *relayItem = resultTable->item(row, 2);
            if (relayItem == nullptr) {
                relayItem = new QTableWidgetItem;
                resultTable->setItem(row, 2, relayItem);
            }
            relayItem->setText(items.join(QStringLiteral("; ")));
            relayItem->setToolTip(items.join(QLatin1Char('\n')));
        }
    }
    resultTable->setSortingEnabled(true);
    applyResultFilter();
}

void SellTimeQueryDialog::applyResultFilter()
{
    if (resultTable == nullptr || filterLe == nullptr) {
        return;
    }
    const QString needle = filterLe->text().trimmed();
    for (int row = 0; row < resultTable->rowCount(); ++row) {
        bool visible = needle.isEmpty();
        for (int col = 0; col < resultTable->columnCount(); ++col) {
            QTableWidgetItem *item = resultTable->item(row, col);
            if (item != nullptr && item->text().contains(needle, Qt::CaseInsensitive)) {
                visible = true;
                break;
            }
        }
        resultTable->setRowHidden(row, !visible);
    }
}

void SellTimeQueryDialog::copySelectedRows()
{
    if (resultTable == nullptr) {
        return;
    }
    const QList<QTableWidgetSelectionRange> ranges = resultTable->selectedRanges();
    QStringList lines;
    for (const auto &range : ranges) {
        for (int row = range.topRow(); row <= range.bottomRow(); ++row) {
            if (resultTable->isRowHidden(row)) {
                continue;
            }
            QStringList cells;
            for (int col = range.leftColumn(); col <= range.rightColumn(); ++col) {
                QTableWidgetItem *item = resultTable->item(row, col);
                cells << (item != nullptr ? item->text() : QString());
            }
            lines << cells.join(QLatin1Char('\t'));
        }
    }
    if (!lines.isEmpty() && QApplication::clipboard() != nullptr) {
        QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
    }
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
    ISaleTimeService *query = m_query;
    connect(query, &ISaleTimeService::saleTimeStationsReceived,
            this, &SellTimeQueryDialog::queryScNameReply, Qt::QueuedConnection);
    connect(query, &ISaleTimeService::saleTimeCatalogReceived,
            this, &SellTimeQueryDialog::queryAllCacheSaleTimeReply, Qt::QueuedConnection);
    connect(query, &ISaleTimeService::relayTimeListReceived,
            this, &SellTimeQueryDialog::queryLcTimeReply, Qt::QueuedConnection);
    connect(query, &ISaleTimeService::saleTimeQueryFailed, this,
            [this](quint64 generation, const QString &reason) {
                finishQuery(reason, generation);
            }, Qt::QueuedConnection);
}
