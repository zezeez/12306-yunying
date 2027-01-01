#include "net/net_meta_types.h"

#include <QList>
#include <QMap>
#include <QMetaType>
#include <QVector>

#include "core/domain/login_stage.h"
#include "core/domain/passenger.h"
#include "core/domain/station_directory.h"
#include "core/domain/train_identify_key.h"
#include "core/login/login_fsm.h"
#include "core/notify/ticketed_notice.h"
#include "core/orderflow/orderflow.h"
#include "core/payflow/payflow.h"
#include "core/protocol/feedback.h"
#include "core/protocol/qrcode.h"
#include "core/protocol/saletime.h"
#include "core/protocol/stopstation.h"
#include "core/protocol/ticketqueryresult.h"
#include "core/protocol/updateinfo.h"
#include "core/protocol/webhook.h"
#include "core/protocol/wxnotify.h"
#include "core/selection/analysis_batch.h"
#include "net/common/presentationmessages.h"

namespace net {

void registerNetMetaTypes()
{
    // 函数内 static：进程内只执行一次注册，之后只是一次布尔判断。
    // 清单按“余票查询 / 登录 / 订单流 / 支付 / 支撑”分组，新增跨线程信号参数时
    // 把它加到这里，并用 QMetaType::fromType<T>().isValid() 的单测覆盖。
    static const bool registered = [] {
        // 余票查询与经停站
        qRegisterMetaType<QVector<PassengerInfo>>("QVector<PassengerInfo>");
        qRegisterMetaType<QList<core::Passenger>>("QList<core::Passenger>");
        qRegisterMetaType<core::TicketQueryResult>("core::TicketQueryResult");
        qRegisterMetaType<core::analysis::TicketQueryAnalysis>(
            "core::analysis::TicketQueryAnalysis");
        qRegisterMetaType<core::analysis::FlowCommands>("core::analysis::FlowCommands");
        qRegisterMetaType<core::TrainIdentifyKey>("core::TrainIdentifyKey");
        qRegisterMetaType<QMap<core::TrainIdentifyKey, int>>(
            "QMap<core::TrainIdentifyKey, int>");
        qRegisterMetaType<core::StopStationTable>("core::StopStationTable");
        qRegisterMetaType<core::SaleTimeStations>("core::SaleTimeStations");
        qRegisterMetaType<core::SaleTimeCatalog>("core::SaleTimeCatalog");
        qRegisterMetaType<core::RelayTimeList>("core::RelayTimeList");
        qRegisterMetaType<core::FeedbackMessage>("core::FeedbackMessage");
        // 登录
        qRegisterMetaType<core::LoginStage>("core::LoginStage");
        qRegisterMetaType<core::QrCodePayload>("core::QrCodePayload");
        qRegisterMetaType<core::loginflow::LoginFlowState>("core::loginflow::LoginFlowState");
        // 订单流
        qRegisterMetaType<core::orderflow::FlowTermination>("core::orderflow::FlowTermination");
        qRegisterMetaType<core::notify::TicketedNotice>("core::notify::TicketedNotice");
        // 支付
        qRegisterMetaType<core::payflow::PayFlowState>("core::payflow::PayFlowState");
        // 支撑（通知 / 升级 / 站名目录 / 经停通知）
        qRegisterMetaType<core::WxNotifyReply>("core::WxNotifyReply");
        qRegisterMetaType<core::WxNotifyStatus>("core::WxNotifyStatus");
        qRegisterMetaType<core::WebhookReply>("core::WebhookReply");
        qRegisterMetaType<core::UpdateInfo>("core::UpdateInfo");
        qRegisterMetaType<StationDirectory>("StationDirectory");
        qRegisterMetaType<net::MidStationNotice>("net::MidStationNotice");
        return true;
    }();
    Q_UNUSED(registered);
}

} // namespace net
