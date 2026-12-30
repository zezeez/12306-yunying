#ifndef NET_QUERY_QUERYTICKET_H
#define NET_QUERY_QUERYTICKET_H

#include <QObject>
#include <QMap>
#include <atomic>
#include <functional>
#include <memory>

#include "core/domain/passenger.h"
#include "core/flow/request_token.h"
#include "core/protocol/ticketqueryresult.h"
#include "core/selection/analysis_batch.h"
#include "net/contracts/iqueryservice.h"
#include "net/common/protocolclient.h"
#include "net/transport/request_handle.h"

class SessionData;
class QNetworkReply;
namespace net { class NetworkStack; class QueryProtocolState; }
#include "core/domain/station_directory.h"

// 查票域：余票查询、经停站、乘车人、起售/临客时刻、冻结车次。
// 依赖在构造时注入；对外入口都在 IQueryService 上，界面只认识接口。
// 需要兄弟域的两处动作（拉车站名文件、取当前选中的乘车人快照）用回调注入，
// 查票域不再伸手去拿订单流或支撑域的具体对象。
class QueryTicket : public IQueryService, public net::ProtocolClient
{
    Q_OBJECT

public:
    ~QueryTicket() override;
    void leftTicketInit() override;
    void preconnectTicketHost() override;
    void queryTicket(const core::analysis::AnalysisRequest &input) override;
    bool tryBeginTicketQuery() override;
    void cancelTicketQuery() override;
    bool isTicketQueryInFlight() const override;
    void queryTrainStopStation(const QList<QString> &args, enum QUERYTYPE queryType) override;
    // 乘车人列表：登录后、下单前各拉一次。
    void getPassengerInfo() override;
    // 车站目录由界面解析后交给这里落库；界面只按名字查码，不再持有 SessionData。
    void installStationDirectory(const StationDirectory &dir) override;
    QString stationCode(const QString &stationName) const override;
    // 起售时间：单站 / 全量缓存。
    void queryScName(const QString &staCode, quint64 generation) override;
    void queryAllCacheSaleTime(quint64 generation) override;
    // 临客时刻。
    void queryLcTime(const QString &staCode, const QString &date,
                     quint64 generation) override;
    void restartMidStationQuery(const QList<core::TrainIdentifyKey> &selectedTrains,
                                const QMap<QString, QString> &trainNoMap,
                                const QList<QString> &selectedSeatType,
                                int passengerCount) override;
    void requestFrozenTrainSnapshot() override;
    void removeFrozenTrains(const QList<core::TrainIdentifyKey> &trainKeys) override;
    void clearFrozenTrains() override;

    // 组合根专用：把「谁真正执行经停查询」接进来（见 NetworkStack）。
    void setMidStationRestarter(std::function<void(const QList<core::TrainIdentifyKey> &,
                                                   const QMap<QString, QString> &,
                                                   const QList<QString> &, int)> restarter)
    {
        m_restartMidStation = std::move(restarter);
    }

    // 取乘车人时要不要带 REPEAT_SUBMIT_TOKEN：由组合根注入"当前下单令牌"的读取器。
    // 查票域不再翻 SessionData 里那份会被下一轮回包整体覆盖的提交暂存。
    void setSubmitTokenProvider(std::function<QString()> provider)
    {
        m_submitTokenProvider = std::move(provider);
    }

private:
    friend class net::NetworkStack;

    // 网络线程入口护栏：对象在哪个线程构造，命令就只能在那个线程执行。
    // debug 下断言（测试立即暴露误用），release 下告警并返回 false 拒绝执行，
    // 让 IQueryService 头文件里写的线程契约成为代码事实而不是注释纪律（M1）。
    bool requireNetworkThread(const char *entry) const;

    // 一轮查询的全部可变状态按请求实例化，随回包 handler 一起传递。
    // 这样上一轮（含重定向重放）的迟到回包只会看到自己那一份输入/取消标记，
    // 不会读到下一轮的数据，也不会释放下一轮占用的单飞名额（评审 H1）。
    struct TicketQueryContext {
        // 身份由 shared_ptr 唯一确定（A6：不再维护重复的 token 不变式）。
        core::analysis::AnalysisRequest input;      // 界面发起时冻结的输入
        bool canceled = false;                      // 只由网络线程读写
        net::http::RequestHandlePtr handle;         // 当前活动 hop 的 reply
    };
    using TicketQueryContextPtr = std::shared_ptr<TicketQueryContext>;

    QueryTicket(HttpTransport &http, NetMetrics &metrics, core::LogBus &log,
                SessionData &sessionData, net::QueryProtocolState &state,
                std::function<void()> requestStationNames,
                std::function<void(const QString &)> publishLocalStationNames,
                std::function<QList<PassengerInfo>()> selectionPassengers);

    void leftTicketInitReply(QNetworkReply *reply);
    void queryTicketReply(const TicketQueryContextPtr &ctx, QNetworkReply *reply);
    void queryTrainStopStationReply(QNetworkReply *reply, quint64 serial);
    // R2-P1-10：epoch 按值冻结在请求闭包里，绝不放共享成员，
    // 避免后发请求覆盖 earlier 回包的代次校验。
    void getPassengerInfoReply(QNetworkReply *reply, quint64 epoch);
    void queryScNameReply(QNetworkReply *reply, quint64 serial, quint64 generation);
    void queryAllCacheSaleTimeReply(QNetworkReply *reply, quint64 serial, quint64 generation);
    void queryLcTimeReply(QNetworkReply *reply, quint64 serial, quint64 generation);

    // R2-P2-10：纯展示类查询（经停/起售/临客）各走一条代次。快速切换车次时
    // 旧回包到达即丢弃，避免迟到结果覆盖用户当前的选择。每条通道独立，
    // 避免一条通道的新请求误伤另一条通道的在途回包。
    core::flow::RoundToken m_stopStation;
    core::flow::RoundToken m_saleTimeStations;
    core::flow::RoundToken m_saleTimeCatalog;
    core::flow::RoundToken m_relayTime;

    SessionData &sessionData;
    net::QueryProtocolState &m_state;
    // 「让支撑域去拉车站名文件」与「取当前选中的乘车人快照」：注入的动作，
    // 而不是对兄弟域对象的反向引用。
    std::function<void()> m_requestStationNames;
    // 传本地缓存文件路径，由支撑域在工作线程读盘 + 解析，网络线程只等完成通知。
    std::function<void(const QString &)> m_publishLocalStationNames;
    // 结构化乘车人快照，用于把服务端名册按 Passenger::operator== 分组。
    std::function<QList<PassengerInfo>()> m_selectionPassengers;
    // 重启经停查询的实际执行者（MidTrainQuery），由组合根注入。
    std::function<void(const QList<core::TrainIdentifyKey> &, const QMap<QString, QString> &,
                       const QList<QString> &, int)> m_restartMidStation;
    // 当前下单令牌的读取器（由订单流提供），未接线时取乘车人不带该字段。
    std::function<QString()> m_submitTokenProvider;
    // 配置只读：查票读的是当前已发布的快照，不持有界面线程的活对象。
    // 返回 shared_ptr 而不是引用：连续两次取快照可能拿到不同对象，引用会悬空。
    ProtocolClient::ConfigSnapshot config() const;

    // 余票轮询的单飞状态：上一次查询没回来之前不再发新请求。
    // 抓票定时器的间隔可能短于一次慢请求，旧结果乱序回来会覆盖新结果。
    // 原子量用于 net 内部防重入（直调路径/测试）；GUI 侧占位已上移到
    // app::QuerySessionController，正常路径不会从界面线程调用这里，
    // 避免"请求被丢弃但代次已推进"。取值见 queryticket.cpp 的
    // TicketQueryState（0 空闲 / 1 已占位 / 2 在途）。
    std::atomic<int> m_ticketQueryState{0};
    // 当前在途请求的上下文，只由网络线程读写。
    // 回包 handler 按值持有 context 的 shared_ptr，因此能校验"这是不是当前
    // 这一轮"，并在取消/新查询覆盖后安全地识别迟到回包。
    TicketQueryContextPtr m_activeTicketQuery;
};

#endif // NET_QUERY_QUERYTICKET_H
