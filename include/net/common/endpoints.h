#ifndef NET_COMMON_ENDPOINTS_H
#define NET_COMMON_ENDPOINTS_H

// 12306 协议端点与票种常量：只被 netlib 内部使用，界面层不应包含本头。
#define PASSPORT_APPID "otn"
#define PASSPORT_BASEURL "https://kyfw.12306.cn/passport/"
#define BASEURL "https://kyfw.12306.cn"
// 起售查询（/index/otn/index12306/*）现由 www.12306.cn 提供，
// 打 kyfw.12306.cn 会返回 openresty 404（与官网 sale_time.html 的
// dynimic_url_path_ie 一致）。
#define WWWBASEURL "https://www.12306.cn"
#define PASSPORT_APPTK_STATIC PASSPORT_BASEURL "web/auth/uamtk-static"
#define PASSPORT_LOGIN PASSPORT_BASEURL "web/login"
#define PASSPORT_UAMTK PASSPORT_BASEURL "web/auth/uamtk"
#define UAMAUTHCLIENT BASEURL PUBLICNAME "/uamauthclient"
#define PUBLICNAME "/otn"
#define SENDMOBILEMSG BASEURL PUBLICNAME"/login/sendMobileMsg"
#define SLIDE_PASSPORT_URL PASSPORT_BASEURL "web/slide-passcode"
#define CHECK_LOGIN_PASSPORT_URL PASSPORT_BASEURL "web/checkLoginVerify"
#define SMS_VERIFICATION PASSPORT_BASEURL "web/getMessageCode"
#define APPKEY "FFFF0N000000000085DE"

#define LOGINCONFURL BASEURL PUBLICNAME "/login/conf"
// 获取JSSIONID、route、BipServerOtn cookie
#define INITLOGINCOOKIE BASEURL PUBLICNAME "/resources/login.html"
// 获取REPEAT_SUBMIT_TOKEN/leftTicket串
#define INITDC BASEURL PUBLICNAME "/confirmPassenger/initDc"
// 获取车站名称/拼音信息
#define STATIONNAMEURL BASEURL PUBLICNAME "/resources/js/framework/station_name.js?station_version="

#define QUERYTICKETBASEURL BASEURL PUBLICNAME "/leftTicket/queryE"

// USERAGENT 在 net/common/useragent.h：请求构造头只需要这一个常量，
// 不该为此把整张端点表拖进来。

#define LEFTTICKETINIT BASEURL PUBLICNAME "/leftTicket/init"
#define QEURYTRAINSTOPSTATION BASEURL PUBLICNAME "/czxx/queryByTrainNo"

// 本地登录
#define GETPASSCODENEW BASEURL PUBLICNAME "/passcodeNew/getPassCodeNew?module=login&rand=sjrand&"
#define CHECKRANDCODEANSYN BASEURL PUBLICNAME "/passcodeNew/checkRandCodeAnsyn"
// 与浏览器实际加载的 login_kf_js.js 一致：本地登录走 KF 端点。
#define LOGINAYSNSUGGEST BASEURL PUBLICNAME "/login/loginAysnSuggestKF"
#define GETBANNERS BASEURL PUBLICNAME "/index12306/getLoginBanner"
#define LOGINSLIDE BASEURL PUBLICNAME "/slide/loginSlide"

#define USERLOGIN  BASEURL PUBLICNAME "/login/userLogin"
#define INITMY12306API  BASEURL PUBLICNAME "/index/initMy12306Api"

// 扫码登录
#define QR BASEURL "/passport/web/create-qr"
#define QR64 BASEURL "/passport/web/create-qr64"
#define CHECKQR BASEURL "/passport/web/checkqr"

#define LOGOUT BASEURL PUBLICNAME "/login/loginOut"

// 订单
// 检查用户是否登陆，下单前需要检查
#define LOGINCHECKUSER  BASEURL PUBLICNAME "/login/checkUser"
// 获取购票人信息 (乘车人信息)
#define GETPASSENGERINFODTOS BASEURL PUBLICNAME "/confirmPassenger/getPassengerDTOs"
// 提交下单请求
#define SUBMITORDERREQUEST BASEURL PUBLICNAME "/leftTicket/submitOrderRequest"
// 检查订单信息 (是否能购票，是否有未支付的订单)
#define CHECKORDERINFO BASEURL PUBLICNAME "/confirmPassenger/checkOrderInfo"
// 获取排队人数、余票信息
#define GETQUEUECOUNT BASEURL PUBLICNAME "/confirmPassenger/getQueueCount"
// sync
#define CONFIRMSINGLE BASEURL PUBLICNAME "/confirmPassenger/confirmSingle"
// async
#define CONFIRMSINGLEFORQUEUE BASEURL PUBLICNAME "/confirmPassenger/confirmSingleForQueue"
#define QUERYORDERWAITTIME BASEURL PUBLICNAME "/confirmPassenger/queryOrderWaitTime"
#define RESULTORDERFORDCQUEUE BASEURL PUBLICNAME "/confirmPassenger/resultOrderForDcQueue"

// 候补
#define CHECHFACE BASEURL PUBLICNAME "/afterNate/chechFace"
#define SUBMITCANDIDATEORDERQUEST BASEURL PUBLICNAME "/afterNate/submitOrderRequest"
#define PASSENGERINITAPI BASEURL PUBLICNAME "/afterNate/passengerInitApi"
#define CANDIDATEGETQUEUECOUNT BASEURL PUBLICNAME "/afterNate/getQueueNum"
#define CONFIRMHB BASEURL PUBLICNAME "/afterNate/confirmHB"
#define CANDIDATEQUERYQUEUE BASEURL PUBLICNAME "/afterNate/queryQueue"
#define LINEUPTOPAYCONFIRM BASEURL PUBLICNAME "/view/lineUp_payConfirm.html"

// 支付
#define QUERYNOCOMPLETEORDER BASEURL PUBLICNAME "/queryOrder/queryMyOrderNoComplete"
#define PAYNOCOMPLETEORDER BASEURL PUBLICNAME "/queryOrder/continuePayNoCompleteMyOrder"
#define PAYORDERINIT BASEURL PUBLICNAME "/payOrder/init"
#define PAYCHECKNEW BASEURL PUBLICNAME "/payOrder/paycheckNew"
#define PAYGATEWAY "https://epay.12306.cn/pay/payGateway"
#define PAYWEBBUSINESS "https://epay.12306.cn/pay/webBusiness"

// 候补支付
#define CQUERYQUEUE BASEURL PUBLICNAME "/afterNateOrder/queryQueue"
#define CPAYNOCOMPLETEORDER BASEURL PUBLICNAME "/afterNateOrder/continuePayNoCompleteMyOrder"
#define CPAYORDERINIT BASEURL PUBLICNAME "/afterNatePay/payOrderInit"
#define CPAYCHECK BASEURL PUBLICNAME "/afterNatePay/paycheck"

// 起售查询（域名为 www.12306.cn，见 WWWBASEURL）
#define QUERYALLCACHESALETIME WWWBASEURL "/index/otn/index12306/queryAllCacheSaleTime"
#define QUERYSCNAME WWWBASEURL "/index/otn/index12306/queryScSname"
#define QUERYLCTIME WWWBASEURL "/index/otn/index12306/queryLCtime"

// 票类别
//
// 失效场景：这里还有一整套枚举值宏（TICKETADULT / PASSENGERADULT / CARDTWO …），
// 它们从未被任何代码引用，却是"协议常量泄漏到界面"的典型样本：一旦有界面
// 代码想用，第一个念头就是 include 本头，于是 URL 与密钥一起进了界面。
// 现在删掉：需要时按领域定义强类型枚举，不要再从协议头里捡字符串常量。

#define TICKETQUERYCOMMON "00"
#define TICKETQUERYSTUDENT "0X00"


#endif // NET_COMMON_ENDPOINTS_H
