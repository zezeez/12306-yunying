#ifndef CORE_DOMAIN_DATA_TYPES_H
#define CORE_DOMAIN_DATA_TYPES_H
#include <QByteArray>
#include <QHash>
#include <QMultiHash>
#include <QPair>
#include <QStringList>
#include <QMap>
#include <QIODevice>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QMetaType>
#include <QString>
#include <QVariantMap>
#include <QVector>
#include "core/domain/passenger.h"
#include "core/domain/train_fields.h"

enum TrainTableColumnEnum {
    ETRAINNOCOL = 0,
    EFROMSTATIONCOL,
    ETOSTATIONCOL,
    ESTARTTIMECOL,
    EARRIVETIMECOL,
    EUSEDTIMECOL,
    ESPECIALSEATCOL,
    EPRIFIRSTPRISEATCOL,
    EFIRSTPRISEATCOL,
    ESECONDPRISEATCOL,
    EADVSOFTCROUCHCOL,
    ESOFTCROUCHCOL,
    EHARDCROUCHCOL,
    ESOFTSEATCOL,
    EHARDSEATCOL,
    ENOSEATCOL,
    EOTHERCOL,
    EREMARKCOL,
    ETRAINTABLECOLUMNENDTOTAL
};

enum SHOWTRAINTYPE {
    EALL,
    EGTRAIN,
    EDTRAIN,
    ECTRAIN,
    EZTRAIN,
    ETTRAIN,
    EKTRAIN,
    EOTRAIN
};

// 刷票的「轮询节奏」策略，与「按时刻触发」的 grab_fixed_time 完全无关。
// 数值即落盘格式，不能重排：4 是历史值 EFIXEDTIME（旧名字同时被误读成
// “按时刻抢票”，因此改名），5 是自定义秒数。
enum GRABTICKETMODEE {
    ESHORTINTERVAL = 0,
    ELONGINTERVAL = 1,   // 历史值，已下线；仅用于旧配置兼容
    ESHORTANDLONG = 2,   // 历史值，已下线；仅用于旧配置兼容
    ERANDOM = 3,
    EFASTINTERVAL = 4,   // 1 秒轮询；连续 15 次后本轮回落到默认间隔，不改配置
    ECUSTOM = 5
};

struct UserConfig {
    QString staFromName;
    QString staToName;
    // 三字码由站名 + 站点目录推导，属于运行期派生状态；经 ConfigData::setStationCodes()
    // 写入，没有配置键也不落盘。
    QString staFromCode;
    QString staToCode;
    QString tourDate;
    // 余票/票价显示是界面状态，不属于配置模型：由 MainWindow 持有并注入控制器。
};

#define MAX_ALPHA_NUM 26
#define ISFUXING(x) (((x) & (1 << 0)) != 0)
#define ISZINENG(x) (((x) & (1 << 1)) != 0)
#define ISDONGGAN(x) (((x) & (1 << 2)) != 0)
#define CANCANDIDATE(x) (((x) & (1 << 3)) != 0)

#define SETFUXING(x, b) ((x) = (x) | ((b) << 0))
#define SETZINENG(x, b) ((x) = (x) | ((b) << 1))
#define SETDONGGAN(x, b) ((x) = (x) | ((b) << 2))
#define SETCANCANDIDATE(x, b) ((x) = (x) | ((b) << 3))

struct UserLoginInfo {
    QString account;
    QString passwd;
    QString userName;
    // 是否记住密码：与密码一起由 ConfigData 持有，取消勾选时要连密文一起清掉。
    bool keepPasswd = false;
};

// SubmitTicketInfo 已删除：它的"草稿"部分由 core/domain/submit_draft.h 的
// SubmitTicketDraft 承载并冻结进 SubmitCommand，"运行期令牌"部分由
// core/orderflow/submit_command.h 的 SubmitRuntime 承载，二者都归流程上下文所有。
// 不要再引入一份同时被订单/候补/支付/查票读写的提交结构。

struct SeatTypePrioSetting {
    bool strictSeatTypePrio = false;
    bool sufficientSeatTypePrio = false;
    bool priceLowSeatTypePrio = false;
    bool priceHighSeatTypePrio = false;
    bool priceLowSeatTypePrioWhensufficient = true;
};

struct TimeRange {
    int beginHour = 8;
    int beginMinute = 0;
    int endHour = 12;
    int endMinute = 0;
};

struct TrainPrioSetting {
    bool strictTrainPrio = false;
    bool strictStartTimePrio = false;
    bool sufficientTicketPrio = true;
    bool travelTimeShortPrio = false;
    bool preferGPrio = false;
    bool preferDPrio = false;
    bool preferTimeRangePrio = false;
    struct TimeRange timeRange;
};

struct TicketSetting {
    bool partialSubmit = true;
};

struct CandidateSetting {
    int selectedEndCandidateMinutes = 180;
    int endCandidateMinutes = 0;
    bool isCandidate = false;
    bool prioCandidate = false;
    bool onlyCandidate = false;
    bool forceCandidate = false;
    bool acceptNoSeat = false;
    bool acceptNewTrain = false;
    bool extraCandidateDateEn = false;
    bool extraCandidateDate2En = false;
    QString extraCandidateDate;
    QString extraCandidateDate2;
    int extraCandidateStartHour = 0;
    int extraCandidateEndHour = 1;
};

struct CandidateTrainInfo
{
    QString trainCode;
    QString secretStr;
    QVector<QChar> seatType;
};

struct CandidateDateInfo {
    QVector<struct CandidateTrainInfo> train;
    QString date;
    bool hasUpdate = false;
};

Q_DECLARE_METATYPE(CandidateDateInfo)

struct CandidateInfo {
    QVector<struct CandidateDateInfo> diffDateTrain;
    QString submitSecretStr;
    QVector<QString> passengers;
    QVector<QChar> allSeatType;
};

struct EmailNofity {
    bool notifyEmailEnable = false;
    QString senderEmailAddress;
    QString authCode;
    QVector<QString> receiverEmailAddress;
    QString emailServer;
    quint16 emailPort = 465;
    bool enableSsl = true;
    bool keepAuthCode = true;
    bool advanceMode = false;
};

struct WxNotify {
    bool enable = false;
    bool keepSendKey = true;
    QString sendKey;
};

struct NotifySetting {
    struct EmailNofity emailNotify;
    struct WxNotify wxNotify;
};

struct GrabTicketSetting {
    QVector<PassengerInfo> selectedPassenger;  //  选中的旅客信息
    QVector<PassengerInfo> selectedDjPassenger;  // 选中的受让人旅客信息
    QVector<QChar> seatTypeCode;
    struct SeatTypePrioSetting seatTypePrio;
    struct TrainPrioSetting trainPrio;
    struct TicketSetting ticketSetting;
    bool autoFrozenTrain = true;
    bool fixedTimeGrab = false;
    bool acceptNewTrain = false;
    bool isStudent = false;
    bool queryMidStation = false;
    int frozenSeconds = 120;
    QString grabTicketDate = QStringLiteral("0");
    int grabTicketHour = 0;
    int grabTicketMinute = 0;
    int grabTicketSecond = 0;
    enum GRABTICKETMODEE grabMode = ESHORTINTERVAL;
    int grabIntervalSeconds = 3;
    int newTrainStartHour = 0;
    int newTrainEndHour = 24;
};

struct GeneralSetting {
    bool autoSyncServerTime = true;
    bool playMusic = true;
    bool stopAfterTime = true;
    bool customMusic = false;
    QString musicPath;
    QString customMusicPath;
    QString timeServer = QStringLiteral("ntp1.nim.ac.cn");
    int startTimeRange1 = 0;
    int startTimeRange2 = 24;
};

enum PayMethodE {
    EALIPAY,
    EWXPAY,
    EUNIONPAY,
    EGONGSHANGYHPAY,
    ENONGYEYHPAY,
    EZHONGGUOYHPAY,
    EJIANSHEYHPAY,
    EZHAOSHANGYHPAY,
    EYOUCHUYHPAY,
    EJIAOTONGYHPAY,
    EZHONGTIEYTPAY,
    EVISAPAY,
    EPAYMETHODMAX
};

struct PaySetting {
    bool activePay = false;
    enum PayMethodE payMethod = EALIPAY;
};

QString seatTypeSubmtiCodeTransToDesc(QChar seatType);
QChar seatTypeEnumTransToSubmitCode(enum TrainInfoEnum seatType);
QString getAppDataPath();
QString getAppCachePath();

#endif // CORE_DOMAIN_DATA_TYPES_H
