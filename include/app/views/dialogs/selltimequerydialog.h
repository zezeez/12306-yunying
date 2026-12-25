#ifndef SELLTIMEQUERYDIALOG_H
#define SELLTIMEQUERYDIALOG_H
#include <functional>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include "app/views/widgets/completeredit.h"

#include "core/protocol/saletime.h"

namespace net { class NetworkExecutor; }
class IQueryService;
class ConfigData;
class QPushButton;
class QTimer;

class SellTimeQueryDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SellTimeQueryDialog(net::NetworkExecutor *executor, IQueryService *query, const ConfigData *config, QWidget *parent = nullptr);
    ~SellTimeQueryDialog();
    void setup();
    // 起售时间/缓存/临客查询的返回在本对话框内接线。
    void wireServiceEvents();
    QString getInputStaCode();
    void queryScName();
    // 三个回包都已经是有名字有类型的载荷：本对话框不再解析协议字符串。
    void queryScNameReply(const core::SaleTimeStations &stations);
    void queryAllCacheSaleTime();
    void queryAllCacheSaleTimeReply(const core::SaleTimeCatalog &catalog);
    void queryLcTime();
    void queryLcTimeReply(const core::RelayTimeList &relays);
    void setQueryText(const QString &text);
    void setCompleter(InputCompleter *ic);
    // 站名→站码在界面侧解析，不再跨线程读网络层的会话表。
    void setStationCodeResolver(std::function<QString(const QString &)> resolver);

private:
    net::NetworkExecutor *m_executor = nullptr;
    IQueryService *m_query = nullptr;
    std::function<QString(const QString &)> stationCodeResolver;
    QLabel *msgLabel;
    QLabel *dispLabel;
    CompleteEdit *queryStaLe;
    QPushButton *m_queryPb = nullptr;
    QTimer *m_queryTimer = nullptr;
    QMap<QString, QString> cityStaName;
    void finishQuery(const QString &message = QString());

    // 配置由调用方注入，对话框不再自取全局单例。
    const ConfigData *m_config = nullptr;
};

#endif // SELLTIMEQUERYDIALOG_H
