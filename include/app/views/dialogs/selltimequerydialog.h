#ifndef SELLTIMEQUERYDIALOG_H
#define SELLTIMEQUERYDIALOG_H
#include <functional>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QTableWidget>
#include "app/views/widgets/completeredit.h"

#include "core/protocol/saletime.h"

namespace net { class NetworkExecutor; }
class ISaleTimeService;
class ConfigData;
class QPushButton;
class QTimer;
class QShortcut;

class SellTimeQueryDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SellTimeQueryDialog(net::NetworkExecutor *executor, ISaleTimeService *query, const ConfigData *config, QWidget *parent = nullptr);
    ~SellTimeQueryDialog();
    void setup();
    // 起售时间/缓存/临客查询的返回在本对话框内接线。
    void wireServiceEvents();
    QString getInputStaCode();
    void queryScName();
    // 三个回包都已经是有名字有类型的载荷，并携带本轮代次：本对话框不再解析协议字符串。
    void queryScNameReply(quint64 generation, const core::SaleTimeStations &stations);
    void queryAllCacheSaleTime(quint64 generation);
    void queryAllCacheSaleTimeReply(quint64 generation, const core::SaleTimeCatalog &catalog);
    void queryLcTime(quint64 generation);
    void queryLcTimeReply(quint64 generation, const core::RelayTimeList &relays);
    void setQueryText(const QString &text);
    void setCompleter(InputCompleter *ic);
    // 站名→站码在界面侧解析，不再跨线程读网络层的会话表。
    void setStationCodeResolver(std::function<QString(const QString &)> resolver);

private:
    net::NetworkExecutor *m_executor = nullptr;
    ISaleTimeService *m_query = nullptr;
    std::function<QString(const QString &)> stationCodeResolver;
    QLabel *msgLabel;
    // UI-7：结构化结果表（车站 / 起售时间 / 同城换乘时间参考），支持排序、筛选与复制。
    QTableWidget *resultTable = nullptr;
    QLineEdit *filterLe = nullptr;
    CompleteEdit *queryStaLe;
    QPushButton *m_queryPb = nullptr;
    QTimer *m_queryTimer = nullptr;
    QMap<QString, QString> cityStaName;
    // M23：每轮查询自增代次，超时/回包先比对代次；站名与站码在发请求时冻结。
    quint64 m_queryGeneration = 0;
    QString m_stationNameSnapshot;
    QString m_staCodeSnapshot;
    void finishQuery(const QString &message = QString(), quint64 generation = 0);
    void applyResultFilter();
    void copySelectedRows();

    // 配置由调用方注入，对话框不再自取全局单例。
    const ConfigData *m_config = nullptr;
};

#endif // SELLTIMEQUERYDIALOG_H
