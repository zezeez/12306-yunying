# 重构执行计划（按评审建议逐条落地）

本清单把四份架构评审（core/analysis、net、安全与构建、UI）里的**全部**问题按"修复批次"排序。
每一批都是可独立提交、可静态验证的改动；批内条目直接引用评审编号，便于对照。

状态图例：`[ ]` 待做 / `[x]` 已完成 / `[~]` 部分完成（已在条目后注明剩余项）

---

## 批次 0 安全网（工具与门禁）

- [ ] 0.1 `scripts/check_layers.py`：改为**传递闭包**检查 include、纳入 `src/app/charts`、给 `app` 增加 net 规则、禁止 UI 使用具体 net 类型、`core/data` 不再跳过标识符扫描、移除全局 `GRANDFATHERED` 白名单（改为逐文件精确豁免）
- [ ] 0.2 `scripts/check_redaction.py`：覆盖 `qDebug/qInfo/qWarning/qCritical`、`.noquote()/.toUtf8()/.toStdString()`、`std::cerr/cout`、多行流式输出与字符串内 `//`；增加**负向样例**自测
- [ ] 0.3 新增 `scripts/check_headers.py`：核心头不得出现 `namespace app`、`core` 不得 include `net/`、`domain` 不得 include QtWidgets/QtNetwork

## 批次 1 协议字段安全（core 问题 1）

- [ ] 1.1 新增 `include/core/protocol/train_row_fields.h`：`TrainRowFields` 强类型（构造时校验最小字段数、`operator[]`/`at()` 越界返回空并告警、`requiredFields` 由消费者能力声明）
- [ ] 1.2 `TrainInfoParseOptions` 增加 `requiredFields`，`isValid()` 取 `max(minimumFields, requiredFields)`；默认值改为 `ETRAININFOMAX` 的命名常量
- [ ] 1.3 修复 `src/net/orderflow/orderflow_replies.cpp` 候补行只校验 `ESEATTYPES` 却访问 37/38 的真实越界：改为按消费者需求声明字段数
- [ ] 1.4 `Analysis::mayCandidate`/`initTrainTicketInfo` 改用带边界检查的访问器

## 批次 2 配置：单一可变模型 + 写入唯一入口（core 问题 2、3、11、9 部分）

- [~] 2.1 新增 `core::ConfigService`：唯一读写入口，`set*()` 后统一写 `ConfigStore` + `AppConfig::publish()` + `changed` 信号；`ConfigData` 字段收敛为 private + 访问器（第四十五批：ConfigService 门面已落地，视图不再构造 ConfigStore；`ConfigData` 字段仍公开、未加 `changed` 信号）
- [ ] 2.2 schema 驱动：`ConfigField` 增加"装载/写回"访问器（`apply`/`read` 函数指针），`loadFromStore()` 由表驱动，默认值只在 schema 一处
- [ ] 2.3 `ConfigStore::contains/remove` 也走声明校验
- [ ] 2.4 登录键（`kLoginUsername/kLoginPasswd/kLoginKeepPasswd`）、`kCdnMainCdn`、`kSeatTypeSelectedSeatType` 纳入 `ConfigData`，删除 UI 侧直接 `QSettings`
- [ ] 2.5 `AppConfig`：`snapshot()` 只由 `ConfigService` 发布；流程 Start 时把快照写入 `FlowContext` 并全程只读；`data()` 收为 private（改为 `ConfigService` 注入）
- [x] 2.6 设置页 90 处 `ConfigStore` 双写改为只写 `ConfigService`（第四十五批：6 个分区共享组合根注入的 `ConfigService`，视图内已无 `ConfigStore` 实例；门禁 `check_config_service.py` 固定）

## 批次 3 订单流程（core 问题 4、5、6、10；net S3、S10、S14、S15）

- [ ] 3.1 `DispatchResult` 拆分：`ActionFailedTerminated` / `ActionFailedNoTerminalEdge`（含 from/to/terminalRan）
- [ ] 3.2 动作注册键改为 `(event, from)`，`setAction` 校验事件存在；补"遍历所有非终态转移都有动作"的测试
- [x] 3.3 删除 net 回调里的 `isOrderFlow(...)` 硬编码与候补入口白名单，改由状态机判定（第二十八批）
- [x] 3.4 `FlowContext` 承载全部跨状态数据（选座/排队/回包/冻结快照），删除 `OrderFlowImpl` 的隐式成员与未使用的 `sessionId/token/kToken`（第三十五批：`OrderRoundState`/`CandidateRoundState` 承载轮次暂存，`FlowContext::sessionId/token` 与 `flowkeys::kToken` 确认为死代码后删除）
- [ ] 3.5 流程 generation/epoch：停止即作废在途回包；中间站/周期查询单飞
- [ ] 3.6 `SubmitTicketDraft` 与 `SubmitTicketInfo` 合并为组合关系，每轮 Begin 整体替换

## 批次 4 Analysis 收敛（core 问题 7、8、12、14、15、18）

- [ ] 4.1 新增 `core::SeatTypeCatalog`：席位元数据单一表（字段下标/提交码/名称/表格列/价格字母），删除 5 张平行映射与硬编码字符
- [ ] 4.2 `Analysis` 构造时完成校验与解析，选席别只读；库存扣减移到独立分配器
- [ ] 4.3 `SelectionContext` 唯一输入：删除重复参数，构造函数强制注入，不允许空上下文
- [ ] 4.4 日志统一走 `core::LogBus`，删除 `SelectionContext::log` 回调与组件 `logMessage` 信号
- [x] 4.5 `TrainRowBuilder` 只输出事实，过滤/展示策略回到 app；`showTypes` 改强类型 `TrainTypeFilter`（第三十七批：`TrainFilter` → `TrainRowRequest`，`grabMode`/`flowBusy` 换成 `wantExtras`/`wantBookableCount`）
- [ ] 4.6 `Analysis` 拆为 `SeatTypeCatalog` / `TrainSelector` / `SubmitInfoFormatter`
- [x] 4.7 全局 `class Analysis` 与 5 个自由函数删除，改为 `core::analysis` 命名空间下的自由函数：
      输入不可变 `SelectionSnapshot`，输出显式 `AnalysisResult`（车次/余票矩阵/席别/提交串/
      `FailureReason`/结构化事实 `AnalysisEvent`）；四条车次规则与五条席别规则各自合并成一份实现；
      `goto again` 换成两轮循环；core 里的中文措辞与 `SelectionContext::log` 通道删除，
      措辞集中到 `app/presentation/analysismessages.cpp`，经组合根注入 net（第三十八批）
- [x] 4.8 `SelectionContext` 退化为纯值快照：删除 `isTrainFrozen` / `addCandidateSeatType`
      回调，冻结车次以 `QSet<TrainIdentifyKey>` 传入；发现的席别只经
      `CandidateResult::discoveredSeatTypes` 返回，调用方在分析结束后统一提交（M7）

- [x] 4.9 分析在回包线程完成：`core::analysis::AnalysisRequest` 值快照随查询命令投递，
      `TicketQueryAnalysis` / `AnalysisOutcome` 值对象随回包一次送回 GUI；`analyzeBatch()`
      是唯一入口（含候选流程），界面只消费结果并按代次丢弃迟到回包（M8）

## 批次 5 领域类型（core 问题 9、13、17、19、20）

- [ ] 5.1 抢票模式/优先级改为 `enum class` + 策略对象，装载时校验互斥；删除 `fixedTimeGrab`、`endCandidateMinutes`、重复 `acceptNewTrain`
- [ ] 5.2 `StationDirectory` 提供两个具名方向方法（`nameByCode`/`codeByName`），删除无方向别名与裸指针 getter
- [x] 5.3 `data_types.h` 拆分：`user_config.h` / `grab_setting.h` / `candidate_info.h` / `notify_setting.h` / `pay_setting.h` / `general_setting.h` / `passenger_type.h`；表格列枚举与位标志移出 core（进 `app/views/traintablecolumn.h`）；死声明删除；路径函数移到 `data` 命名头（第三十七批）
- [ ] 5.4 `SessionData` 拆分 `SessionTokens` / `PassengerRoster` / `OrderScratch`；`AppData` 删除或成为真正组合根；`FrozenTrain` 拆纯表 + 定时器服务（**纯表部分已完成**：core 去 QObject/QTimer/死信号，1Hz 驱动移到 `NetworkStack`，写入口收进 `QueryProtocolState`；门禁 `check_frozen_train_purity.py`）
- [ ] 5.5 `RequestParams` 合并 `finish()` 进 `toString()`，构建器内统一 percent-encoding；移到 `core/protocol`

## 批次 6 网络层（net S1–S18）

- [x] 6.1 线程门禁：`Cdn`/`ServerIp` 随 HAS_CDN 一起删除；`NetworkStack::restartMidStationQuery()` 与 executor 保留线程断言
- [x] 6.2 窄门面：`nethelper.h/.cpp` 已删除，`net::NetworkStack` 只对外给 `executor()/events()/logBus()` + 六个 `I*Service`；`check_layers.py` 用 `UI_NET_ALLOWED` + `COMPOSITION_ROOT` 守住
- [ ] 6.3 `shutdown()` 显式顺序：停定时器 → abort reply → 清 handler → 删协议对象 → 销毁 transport；所有权统一 `unique_ptr`
- [ ] 6.4 重定向收敛到 `HttpTransport`（保留 method/body，非 GET 不重放，上限+最终响应语义）
- [ ] 6.5 统一错误模型 `HttpResult{category,httpStatus,contentType,body,error}`，替换 `-1` 语义
- [ ] 6.6 单一 CookieJar + `Session` 对象；Cookie 异步去抖 + 原子替换 + 保留属性/过期
- [x] 6.7 `NetEvents` 按域拆分，net 不再发 UI 命令；app 侧 `AppController` 翻译事件
      （见第三十一批；**这句当时只做完了前半截**——`NetEvents` 拆了、`AppController`
      建了，但契约上仍有 11 个 `*Requested` UI 命令与 8 个 `QVariantMap` 载荷。
      真正清掉是第四十一批：命令改成事实信号（`qrCodeLoginAvailable` /
      `loginStageChanged` / `qrCodeLoadingChanged` / `paymentPageReady` /
      `midStationNotificationReady` / `sessionExpired`），载荷改成 core 值类型；
      门禁 `scripts/check_net_contract.py` 守着）
- [ ] 6.8 `post()` 携带 `ConfigSnapshot`，网络线程不再读全局活配置
      （第三十三批未采用此形状：改为组合根注入 beforePost 钩子 + 版本号 COW 快照，
      网络线程仍读 `AppConfig::snapshot()`，但发布不再由调度器负责、也不再每次深拷贝）
- [x] 6.9 net 内部跨域调用改为组合根接线 + 构造注入接口，`NetHelper &owner` 反向指针与 `friend` 环全部消失
- [x] 6.10 `NetworkExecutor::m_shutdown` 改 `std::atomic<bool>`（门闩在投递前与网络线程执行前各查一次）；
      删零调用点的 `isShutdown()`；配置发布从调度器移出为组合根注入的 `beforePost` 钩子，
      `AppConfig::ensureFresh()` 按版本号 COW 避免每次投递深拷贝；`check_layers.py` 加防回流护栏（见第三十三批）
- [x] 6.11 `main.cpp` 不再「在以 `netContext` 为接收者的回调里 `delete netContext`」：
      改接 `QThread::finished → QObject::deleteLater`，统一为「停线程后再销毁」，
      `check_layers.py` 加护栏禁止该模式回流（见第三十四批）
- [x] 6.12 `MidTrainQuery → MidStationQuery → MidStation` 三层合成一个类；删 owner 反向指针，
      `QueryProtocolState&` 构造注入；对外只剩 `start/stop/isComplete`（第三十六批）
- [x] 6.13 `HttpTransport` 的 9 个请求重载收敛为 `HttpRequest` 值类型 + `send()` 单入口；
      重定向 / Referer / RTT / 响应分类拆成四个策略对象（第三十六批）
- [x] 6.14 协议常量归位：`SM4_KEY_SECRET` 移入 `core/protocol/sm4key.h`、`USERAGENT` 移入
      `net/common/useragent.h`；端点表里无人引用的证件/票类/乘客类枚举宏删除，
      `PASSENGERADULT` 改 `core::PassengerType` 强类型枚举（第三十七批）

## 批次 7 安全（安全 P0 1–3）

- [ ] 7.1 更新链：HTTPS + 域名白名单 + SHA-256 校验 + detached 签名校验 + 临时目录暂存 + 原子替换 + fail-closed
- [ ] 7.2 凭据：`CredentialStore` 接口（Windows DPAPI / 其他平台回退），取消"记住"即删除密文；配置文件权限收紧
- [ ] 7.3 SMTP 强制 TLS 并处理 `sslError`；日志删除原始会话输出
- [ ] 7.4 统一日志接口 + 结构化敏感字段，release 关闭 `qDebug`

## 批次 8 构建与测试（构建 P1 4–6、P2 8–11、UI P2 14）

- [x] 8.1 共享库的编译归属统一：sm4/base64 只编进 corelib，netlib 与 app 通过 corelib 取符号；`scripts/check_layers.py` 守着唯一归属与链接方向
- [ ] 8.2 移除源码正则测试 `tst_endpoints`，改为真实请求构造/解析断言
- [ ] 8.3 `IHttpTransport` + fake 仍未做。缺口不是传输语义——`tests/net` 已用本地 `QTcpServer` 覆盖请求构造、重定向、Referer/RTT 与响应分类；真正缺的是 **reply → 域事件** 这一段：各 `*Client::*Reply()` 现在是挂在 `http().send()` 上的 lambda，测试无法喂入 canned reply 后断言信号。要做的是给这段映射加可注入接缝（而不是再包一层假网络）。
- [ ] 8.4 `common.pri` 统一 `-Wall -Wextra` / `/W4 /WX`；ASan 独立开关覆盖 tests；测试 `.pri` 模板
- [ ] 8.5 `HAS_CDN` 死配置移除或移植；CI/README 单一事实源
- [ ] 8.6 发布产物：音乐进 qrc、7za 随包或内置解压、平台化更新布局、签名/公证、linuxdeploy 固定版本

## 批次 9 UI（UI P0 1–4、P1 5–11、P2 12–13）

- [ ] 9.1 `TrainTableController` 用容器 widget 持有 view，去掉 `delete m_view` 与 `QMenu` 泄漏
- [ ] 9.2 `SelectionService`：唯一写入口 + 不可变快照 + `changed` 信号；`TrainNoDialog` 只渲染；座位进快照
- [ ] 9.3 车次 label 统一 `core::trainLabel/trainLabelWithTime`；换站/换日期清空右侧选择并发信号
- [ ] 9.4 `GrabState` 状态机（Idle/Pending/Grabbing/Stopping），停止等到收尾；`grabMode` 与按时刻触发已拆开、控制器不再读 radio（第三十批）；状态机与停止收尾仍待做
- [ ] 9.5 `MainWindow` 成员收为 private（第二十九批已做）、删死成员（Low 批：`lastStaFromCode`/`lastStaToCode`）、头文件只留指针（Low 批：具体对话框/图表/通知头移进 .cpp）、组件构造注入；仍待做：把 17 个无外部调用者的 public 方法收进 private、拆构造函数装配、菜单动作不再以 `m_net` 为 context
- [x] 9.6 `SettingDialog` 拆 `SettingsView` / `ConfigService` / `NotificationService` / `GrabModePolicy`（presenter 控件调用、单一 ConfigStore、车型显隐封装见第二十九批；整页拆分见第四十二批——已拆成 `app::SettingsPage` 基类 + 六个分区类，`SettingDialog` 退化为薄壳；第四十五批：六个分区与所有对话框改接注入的 `ConfigService`）
- [ ] 9.7 登录/起售/停靠站/更新流程改为 DTO + Flow 对象，UI 不解析 JSON
- [ ] 9.8 `NetEventRouter` 统一订阅生命周期；`NotificationService` 独立于设置页
- [ ] 9.9 定时器/对话框/Notify 所有权（parent/成员/`QPointer`），异步回调用 `QPointer`
- [ ] 9.10 `UpdateService` 独立进程/线程：状态机、原子替换、回滚、取消必达终态，删除 `exit(0)`

## 批次 10 文档与一致性（文档 P2 11、P3 12、UI P2 16）

- [ ] 10.1 `ARCHITECTURE.md` 按现状重写：NetHelper 定位、状态源、线程边界、MainWindow 公共面、lib 依赖、指标（用例数/文件数）
- [ ] 10.2 文档中的可量化断言加 CI 校验（脚本生成而非手写）
- [ ] 10.3 命名/文件布局统一（`networkAdapter.*` → `networkadapter.*` 等），常量按域集中，弹窗上移 UI
- [ ] 10.4 引入 `.clang-format` / `.clang-tidy` 与命名规则

## 批次 11 支付流程状态机

- [x] 11.1 新增 `core::payflow::PayFlow`：普通订单、候补、订单/候补成功后的直接唤起四条入口，
      两条分支在 `PayWaitingIp` 合流；公网 IP 与 payForm 并行到达谁先到都不卡住
- [x] 11.2 `PayClient` 的所有回包改为「解析成事实 → 派事件」，下一步请求只挂在状态机已有边的
      动作上；失败与 Referer 清理只在终态钩子做一次，`payState()`/`paymentStateChanged` 对外可见
- [x] 11.3 `IPayService` 不再暴露 `getMyPublicIp/payCheckNew/cpayOrderInit` 单步动作：登录侧只
      预热 IP，订单/候补侧只发「成功」事实；`scripts/check_pay_flow.py` 守着这条边界
- [x] 11.4 新增 `tests/core/payflow` 套件（15 用例），覆盖两条完整链路、IP 先到/迟到、
      无待支付单、无支付页、终态只收尾一次、动作失败回退与回包判定纯函数

## 批次 12 席别目录 O(1) 查询

- [x] 12.1 事实表只在构建索引时遍历一次：`byField`/`byTicketIndex` 用定长数组直取，
      `byName`/`bySubmitCode`/`byPriceCode` 用预建 `QHash`，空键、越界与首条优先语义不变
- [x] 12.2 `tests/core/analysis` 补齐全表往返、无名占位列、越界/未知键与重复查询断言；
      新增 `scripts/check_seat_lookup.py` 拦截五个函数里重新出现的循环与整表扫描

## 批次 13 浏览器抓包校准登录流程

- [x] 13.1 在 kyfw.12306.cn 用浏览器实际加载的 `login_kf_js.js` 走一遍登录并与 C++ 对齐：
      本地端点改 `loginAysnSuggestKF`，回包按 `status/data.loginCheck/otherMsg/message/uamflag` 分流；
      UAM 登录按 JS 提交明文密码（HTTPS），成功后先 POST `/otn/login/userLogin(_json_att=)`
      建立会话再取 uamtk/tk
- [x] 13.2 新增 `core::loginflow` 纯函数统一参数构造、回包解析与凭据格式校验；
      `tests/core/protocol` 用抓包样本补齐断言，`scripts/check_login_flow.py` 固定上述契约

## 批次 14 登录流程状态机

- [x] 14.1 新增 `core::loginflow::LoginFlow`（复用 `FlowMachine`）：本地密码、UAM、
      短信、扫码四条入口在「建 /otn 会话 → 取 tk → 授权客户端 → conf」合流；
      `uamflag=1` 在同一轮内换编码重走前置校验，扫码轮询与退避重试落在自环上
- [x] 14.2 `LoginClient` 回包只发布事实并派事件，请求只挂在状态机边动作上；
      `ILoginService` 收掉 `userLogin()`/`passportUamtk()` 单步动作，新增
      `loginFlowState()` 与 `loginFlowStateChanged()`；扫码成功不再由界面驱动下一步
- [x] 14.3 新增 `tests/core/loginfsm`（16 用例）；`check_login_flow.py` 同时固定
      浏览器抓包契约与「回包不直调下一步、dispatch 只在 advance 里」的状态机形状

---

## 进度更新

下面按"批次 → 状态 → 对应提交"记录实际落地情况。

构建与测试环境（已在本机装好并跑通）：**Qt 6.12.1 (mingw_64) + MinGW 15.1 + GCC 15.1**，
`qmake CONFIG+=release` 全量构建 `yuny.exe` 通过，**18 个测试套件 417 个用例全绿**，
编译告警为 0。一键脚本见 `scripts/build.sh`（`JOBS=4`；`-j8` 会触发
`cc1plus.exe: out of memory`）。

| 批次 | 状态 | 提交 | 说明 |
| --- | --- | --- | --- |
| 1 协议字段安全 | 已完成 | f0fa68e | `TrainRowFields` 强类型 + `requiredFields` + 候补行 37/38 越界修复 |
| 2 配置单一入口 | 完成（2.1 部分） | f0fa68e / 8050ad2 / cb7180a / 待提交 | 绑定表（74 键）驱动装载与保存，schema↔绑定由测试强制；登录键进模型；秘密字段加密下沉到 `ConfigStore`；写入改为「同步模型 + 300ms 去抖提交」，退出 `commitNow()`，默认值不落盘。**第四十五批**：新增 `core::ConfigService` 门面（组合根注入、视图内零 `ConfigStore`），SMTP 映射/密码原样/时间区间跨日/查询日期夹持四条规则下沉 core 并补 12 个单测。**仍未做**：`ConfigData` 字段收敛为 private + `changed` 信号，`data()` 仍是公有可变引用（仅加断言） |
| 3 订单流程 | 部分 | 7ca4165 / b27285e | `DispatchResult` 拆 Terminated/NoTerminalEdge、流程 epoch、余票单飞、`FlowContext.config` 快照冻结；动作表带 event、删除 `isOrderFlow` 硬编码已做；**未做** SubmitTicket 合并（详见第二十八批） |
| 4 Analysis 收敛 | 部分 | 8050ad2 / ecfcfee / 078f1da / 待提交 | 席别唯一事实表 `SeatTypeCatalog`、余票矩阵只读、入口隐式初始化、`TrainTypeFilter`；**已做** `grabMode/flowBusy` 退出 core（第三十七批：改 `TrainRowRequest` 的两个显式开关，表格列布局移到 app）；**第三十八批**：`class Analysis` 与全局自由函数删除，改 `core::analysis` 自由函数 + 不可变 `SelectionSnapshot` 输入 + 显式 `AnalysisResult` 输出；四条车次规则、五条席别规则各自合并；`goto again` 消除；core 中文措辞与 `SelectionContext::log` 删除，措辞下沉 app 并经组合根注入 net；**M7**：`SelectionContext` 两个回调删除，冻结车次以 `QSet<TrainIdentifyKey>` 值集合传入，发现的席别只经 `CandidateResult::discoveredSeatTypes` 返回并由调用方统一提交，门禁 `check_analysis_purity.py` 守边界；**M8**：分析在回包线程随回包一次完成，`AnalysisRequest` 随查询冻结投递、`TicketQueryAnalysis` 一条值对象回到 GUI，界面不再另发通知，结果按代次丢弃迟到回包，候选流程共用 `analyzeBatch()`，门禁 `check_analysis_thread.py` 守边界；**未做** `SelectionContext` 唯一注入、LogBus 统一、Analysis 三段拆分 |
| 5 领域类型 | 部分 | 8050ad2 | `RequestParams` 去掉 `finish()` 中间态 + `Encoded` 强类型；**已做** `data_types.h` 按领域拆成 7 个头、表格列与位标志移出 core、协议枚举宏改领域枚举（第三十七批）；**未做** bool 策略改 enum、`StationDirectory` 方向强类型、`SessionData` 拆分 |
| 6 网络层 | 部分 | 7329cc5 / 7ca4165 / b27285e / 6733bc0 / 待提交 | 重定向按原 method/body 重放、单 CookieJar、`shutdown()` 顺序、`m_flowEpoch`、Cookie 去抖 + `QSaveFile`、QR 退避、`nethelper.h` 前置声明 + `unique_ptr`、HAS_CDN 全删；netlib 自包含（自带 sm4/base64）、响应分类与重定向解析抽成 `core::ReplyKind` 纯函数并单测、`tests/net` 套件 44 用例；**已删 NetHelper**：拆出 `net::NetworkExecutor`（线程调度）、`net::NetworkStack`（组合根）、`net::ProtocolClient/EventClient`（域基类）、`net::QueryProtocolState`、`net::TempFileRegistry`，13 个域文件约 320 处 `owner.` 全部改为构造注入，UI 25 个文件改为窄依赖；**已完成** `NetEvents` 拆分：指标独立为 `NetMetrics`，单域事实事件回到各 `I*Service`，app 侧 `AppController` 翻译成幂等动作，通知投递抽成 `NotificationService`；**第四十一批**：契约上的 11 个 `*Requested` UI 命令改成事实信号、8 个 `QVariantMap` 载荷改成 core 值类型，门禁 `check_net_contract.py` 守着；**未做** 完整 `HttpResult`（仍 int 0/-1）、`IHttpTransport` 注入 |
| 7 安全 | 部分 | b27285e / 178862a 后 | 更新链 HTTPS/sha256/暂存目录/`QCoreApplication::exit`、SMTP 强制 TLS、日志不再输出邮件会话原文、脱敏门禁重写 + 自测、Cookie 0600；新增 `app::SecretStore`（DPAPI 包裹 SM4，兼容旧格式）、取消"记住"即删密文；**Low 批**：凭据在写入口就按"记住"开关决定是否落盘（不再等 300ms 后删）、`lib/smtp` 自己拒绝地址里的 CR/LF（新增 `tests/app/smtp`）；**未做** 更新包签名、非 Windows 的 Keychain/libsecret |
| 8 构建与测试 | 部分 | b27285e / 77ffaa3 / a8f0c31 / 待提交 | `common.pri` 统一 `-Wall -Wextra` / `/W4`、release 关 `qDebug`、`tests/testcase.pri` 收敛测试工程（原 include 路径是坏的）、`check_headers.py` 新增；netlib 自包含并由 `tests/net` 覆盖；**Low 批**：sm4/base64 改由 corelib 唯一编译（app/platform 单独编译也能链接），测试套件增至 **19 套**（新增 `app/smtp`）；**第四十二/四十三批**：测试套件扩到 **18 套 417 用例**（新增 `core/protocol`、`core/updateinstall`、`net/download`、`app/rollback`、`app/notify`），`core::classifyReply` 的行为断言从 net 套件搬进 core 套件；`scripts/build.sh` 统一「构建 + 测试 + 门禁」，CI 与发布流水线跑同一份门禁清单；**未做** CI 固定 Qt/ASan 选项、`/WX`、MSVC 构建验证 |
| 9 UI | 部分 | f0fa68e / b27285e / 待提交 | `TrainTableController` 视图所有权修复、`appdata.h` 删除、经停查询改走 `IQueryService::restartMidStationQuery`、25 个界面文件改窄依赖（`NetworkExecutor + NetMetrics + LogBus + 1~3 个 I*Service`）、排队闭包改为按值捕获接口指针；`NetEvents` 已删除，UI 命令改由 `AppController` 发幂等动作；`SettingDialog` 已按页签拆成六个分区（第四十二批）；**未做** `SelectionService`、`GrabState` |
| 10 文档 | 部分 | b27285e / 8050ad2 / 178862a 后 | `ARCHITECTURE.md` 的 HAS_CDN、NetHelper 定位、`finish()`、RequestParams 段落同步；新增 `.clang-format`/`.clang-tidy`、`networkAdapter.cpp` 改名；**未做** 指标自动生成、全量格式化 |
| 11 支付状态机 | 完成 | 9503303 | `core::payflow::PayFlow` 固定四条入口与合流尾段；`PayClient` 回包只派事件、动作只发本步请求，失败只在终态钩子收口；`IPayService` 收掉单步动作、加 `payState()`/`paymentStateChanged`；新增 `tests/core/payflow`（15 用例）与 `check_pay_flow.py` 门禁 |
| 12 席别查询 O(1) | 完成 | 310a628 | 字段/矩阵列用定长数组、名字/提交码/票价字母用预建 QHash；新增 `check_seat_lookup.py` 门禁 |
| 13 登录流程校准 | 完成 | a9ace3a | 按浏览器实际加载的 `login_kf_js.js` 对齐本地端点、UAM 明文密码、`userLogin` 会话步骤与回包分流；新增 `core::loginflow` 纯函数与 `check_login_flow.py` 门禁 |
| 14 登录状态机 | 完成 | 待提交 | `core::loginflow::LoginFlow` 固定四条入口与合流尾段；`LoginClient` 回包只派事件、动作只发本步请求；`ILoginService` 收掉单步动作并暴露状态；新增 `tests/core/loginfsm`（16 用例），`check_login_flow.py` 同时守协议契约与状态机形状 |
| 15 车站统计写入（L2） | 完成 | 待提交 | `StationUsageStore` 改为 `QObject + QTimer`：`record()` 只更新内存计数并重启 1 秒空闲定时器，只有 `commitNow()` 做一次全表序列化与 `sync()`，析构兜底提交；新增 `kMaxEntries=512` 与单调序号 LRU 淘汰（老配置按次数降序裁剪）；`check_completer.py` 禁止 `record()` 内 `setValue/sync` 并要求淘汰与去抖；新增 2 个单测 |

### 门禁现状

门禁只有一份清单（`scripts/gates.txt`），本地 `scripts/build.sh`、CI
（`scripts/run_gates.py`）与发布流水线跑的是同一份。当前 **26 项**，
以 `scripts/gates.txt` 为唯一事实源；第四十五批新增 `check_config_service.py`，
固定「视图不构造 ConfigStore、SMTP 映射/密码裁剪/时间区间回绕不回流到视图」；
第四十六批新增 `check_analysis_purity.py`，固定「分析快照无回调、发现的席别只有一条回写路径」；第四十七批新增 `check_analysis_thread.py`，固定「分析在回包线程完成、GUI 只消费值结果且按代次丢弃迟到回包」；`check_completer.py` 同时守「车站统计 `record()` 内不落盘、有上限与 LRU 淘汰」（L2）。

逐项的实测输出以 `docs/PROJECT_STATUS.md` 与 `scripts/run_gates.py` 的运行结果为准
（那份清单由 `python scripts/project_status.py --write` 生成，不再在本文里抄一份数字）。

`check_layers.py` 第三十八批新增三条护栏：core 全树不得出现全局 `class Analysis` 与那批
退役的自由函数名；core 里不得出现 `goto`；core 里的中文字面量只允许协议取值
（席别名、"有/无"、"候补/预订/起售"）与调试日志字段名，其余一律视为界面措辞漏回算法层。

`check_net_contract.py` 是第四十一批新增的：net 契约上的信号不得是 UI 动作动词
或 `*Requested`，载荷不得是 `QVariantMap`。

### 本机验证记录（Qt 6.8.3 + MinGW 13.1）

首次真实编译暴露并修掉了 5 个问题（提交 `77ffaa3`），说明"只靠 grep 复核"确实不够：

1. `httptransport.h` 的 `RedirectSource` 里 `anonymous` 重复声明（重命名时旧行没删）
2. `nethelper.h` 把两个前置声明写进了类体 → 变成嵌套类型，`nethelper.cpp` 全篇
   `invalid use of incomplete type`
3. `querypresenter.cpp` 三个状态枚举未随 namespace 迁移加 `core::orderflow::` 限定
4. `services/upgrademanager.cpp` 缺 `#include "version.h"`
5. 删 HAS_CDN 时连带删了 `getIpLocation` 实现但接口还在 → 链接失败；该入口已无调用方，
   从 `ISupportService`/`SupportClient`/`NetEvents` 一并移除

另外把 16 处已弃用的 `QCheckBox::stateChanged(int)` 改成 `toggled(bool)`（Qt 6.7 起弃用），
现在 `-Wall -Wextra` 下**零告警**。

```
release: yuny.exe 构建成功
tests  : analysis 48 / config 13 / description 7 / endpoints 5 / net 43 / orderflow 15
         parser 6 / requestparams 12 / sm4 29  →  178 passed, 0 failed
debug  : 同样全绿（Q_ASSERT 生效，无断言触发）
smoke  : yuny.exe -platform offscreen 启动后持续运行 12s 未崩溃、无错误输出
```

---

## 验证方式（本机无 C++ 工具链）

一条命令跑完全部检查：

```bash
scripts/build.sh              # release 构建 + 全部测试套件 + 全部门禁
CONFIG=debug scripts/build.sh # debug 构建（Q_ASSERT 生效）
SKIP_BUILD=1 scripts/build.sh # 只跑门禁（几秒钟）
```

测试套件数与门禁数以 `docs/PROJECT_STATUS.md` 为准（由
`python scripts/project_status.py --write` 生成；用例数要真跑一遍才有意义，
由 `scripts/build.sh` 的 `Totals:` 输出）。

工具链路径默认取 `C:/Qt/6.8.3/mingw_64` 与 `C:/Qt/Tools/mingw1310_64`，
可用 `QT_DIR` / `MINGW_DIR` 环境变量覆盖。脚本对"出现任何 warning"也会失败——
这份代码现在的基线是零告警，新增告警视为回归。
