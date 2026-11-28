# 架构说明

本文记录 12306 云映客户端的模块划分、依赖规则与关键设计决策。改动代码前请先读一遍，
尤其是「依赖规则」与「不变量」两节，`scripts/check_layers.py` 会在 CI 里校验前者。

## 1. 分层

代码按依赖方向分三层，箭头不可逆：

```
corelib (静态库)  ←  netlib (静态库)  ←  app (可执行文件)
                        ↑
                      tests
```

| 层 | 目录 | 内容 | 允许依赖 |
| --- | --- | --- | --- |
| core | `include/core/`、`src/core/` | 领域数据类型、配置/会话数据、协议解析、车次/席别选择算法、订单状态机 | 仅 QtCore 与 `include/core/`、`lib/` 中的纯 C++ 代码 |
| net | `include/net/`、`src/net/` | HTTP 传输、Cookie、12306 协议请求与响应处理、NetHelper、订单流程实现 | core + QtNetwork/QtXml |
| app | `include/app/`、`src/app/` | 界面、内置第三方库、升级器 | core + net + QtWidgets/QtCharts 等 |
| tests | `tests/` | 单元测试，链接 corelib | core + QtTest |

`core` 层严禁出现 `NetHelper`、`MainWindow`、`AppConfig`、`QWidget`、`QMessageBox` 或
`extern MainWindow *w` 这类符号（`include/core/data/` 例外，它定义 `AppConfig`/`SessionData`），
也不得 include `net/`、`app/`、`nethelper.h`、`mainwindow.h`、`cookieapi.h`。
`net` 层不得 include `app/`、`mainwindow.h`；`app` 不得 include `app/ui/` 之外的下层内部头。
违反时 `python scripts/check_layers.py` 会以非零状态码退出，CI 会失败。

### core 的内容

```
include/core/domain/     passenger.h        乘客数据结构
                         grabselection.h    抢票输入（席别/车次/乘客）的选择结果
                         data_types.h       车次信息字段与席位常量
                         train_fields.h     TrainInfoEnum 字段下标
                         seat_codes.h       席别代码常量（SEATYXYIDENG 等）
                         train_description.h 车次描述格式化
                         frozentrain.h      冻结车次表
                         station_name_version.h 车站表版本号
                         literals.h         `_()` 字面量宏
include/core/data/       appconfig.h        全局配置（单例，持有 ConfigData）
                         config_keys.h      全部配置键的唯一声明处
                         config_schema.h    配置键/类型/默认值的表 + ConfigField
                         config_store.h     带校验的配置读写（ConfigStore）
                         configdata.h       抢票/候补参数结构（内存视图）
                         sessiondata.h      会话状态与车站缓存
                         appdata.h          会话数据聚合
                         loginconf.h        登录配置（服务端下发）
include/core/protocol/   traininfoparser.h  车次列表文本解析
include/core/analysis/   analysis.h         车次/席别选择算法
                         selection_context.h 选择算法需要的全部外部输入
include/core/net/        request_params.h   请求参数编码（纯字符串处理）
include/core/log/        log_bus.h          日志总线（唯一的 messageLogged 信号）
include/core/orderflow/  orderflow.h        购票/候补状态机（事件 → 状态）
                         flow_context.h     状态间共享数据（sessionId/token/values）
```

### net 的内容

```
include/net/nethelper.h     NetHelper：唯一的网络门面（信号 + 协议方法）
include/net/networkadapter.h  QNetworkAccessManager 封装，按 reply 分发回调
include/net/cookieapi.h       12306 Cookie 落盘/恢复
include/net/midstation.h      中间站查询（购票 + 候补两条流程）
include/net/cdn.h             CDN 节点选择
include/net/query/queryticket.h        余票查询
include/net/orderflow/orderflowimpl.h  订单流程实现（状态机的动作注册处）
src/net/*.cpp                 上述实现 + login.cpp + paymethod.cpp
src/net/orderflow/orderflow_requests.cpp  订单/候补的发请求与等待轮询
src/net/orderflow/orderflow_replies.cpp   回调解析，产出状态机事件
src/net/orderflow/orderflow_notify.cpp    邮件/微信/提示音等通知
```

### app 的内容

```
src/app/ui/             主窗口、各对话框与控件（ui/dialog、ui/widget）
src/app/ui/main.cpp     入口
src/app/ui/sysutil.cpp  界面用的系统工具（含改系统时间）
src/app/serverip.cpp    登录服务器 IP 探测
src/app/upgrademanager.cpp 升级包下载（已知债务，见第 6 节）
lib/                    内置库（base64、dns、ntp、smtp、sm4、qt-notify）
```

## 2. 构建

顶层 `yunying.pro` 是 SUBDIRS 工程，构建顺序固定为 corelib → netlib → app → tests：

```
qmake          # 生成顶层 Makefile
make -j8       # 或 Windows 下的 nmake / mingw32-make
```

各子工程的入口：`src/core/corelib.pro`（静态库 `corelib`）、`src/net/netlib.pro`
（静态库 `netlib`）、`src/app/app.pro`（主程序 `yuny`）、`tests/tests.pro`（测试）。
用 Qt Creator 打开顶层 `yunying.pro` 即可，不要单独打开子工程。

所有子工程都 `include` 了根目录的 `common.pri`：在 GCC/Clang 下把
`-Wunused-variable`、`-Wreturn-type`、`-Winit-self` 三类告警升为错误。这几类正是重构后
最容易留下的残渣（删了赋值忘了删局部变量、分支漏 return），所以不留到 review 阶段。

**注意：所有 `.pro`/`.pri` 文件必须是纯 ASCII。** qmake 在 Windows 上按本地代码页读取工程文件，
文件里出现中文注释会导致整份工程被解析为空（表现为 `undefined reference to qMain`、
TARGET 回退成 `yunying.exe`、stderr 出现 `MultiByteToWideChar: Cannot convert multibyte text`）。

改了 `.pro` 里的源文件列表或 `SOURCES`/`HEADERS` 之后，记得让 qmake 重新生成子工程 Makefile；
旧的构建目录里残留的 Makefile 会继续引用已删除的文件（报 `No rule to make target ...`），
最省事的办法是换一个干净的构建目录。

## 3. 测试

```
make check
```

会依次构建并运行 `tests/parser`（车次信息解析）、`tests/orderflow`（状态机事件与转移、
`FlowContext` 读写）、`tests/description`（车次描述拼装）、`tests/requestparams`
（表单体拼装与 `finish()` 截断）与 `tests/config`（配置 schema 唯一性、默认值、读写往返、
未声明键被拒绝）。
测试数据通过 `QFINDTESTDATA` 按源码位置查找，因此可在任意构建目录下运行。
CI（`.github/workflows/build.yml`）在构建后执行同样的 `make check` 与分层校验。

## 4. 不变量

- **车次描述只有一种拼法**：`core::trainLabel(code, from, to)` 与
  `core::trainLabelWithTime(code, from, to, start, arrive, spend)`，不要就地手拼。
  该字符串同时是「已选车次」配置、冻结车次表、车次索引表的 key，格式一改就会失配。
  历史格式 `"G1 (北京 上海"` 少了右括号，已统一为 `"G1 (北京 上海)"`；
  升级后用户本地保存的已选车次需要重新勾选一次。
- **状态机只认「事件」，不认「下一状态」**：实现函数（`OrderFlowImpl::processXxxReply`、
  `requestXxx` 等）返回 `app::OrderEvent`/`app::CandidateEvent` 或 `bool`，绝不自己决定状态；
  `core/orderflow` 用 `(from, event) -> to` 表算出下一状态。`dispatch()` 返回
  `app::DispatchResult`：`Rejected` 表示当前状态没有这条边（状态没动），`Accepted` 表示已推进，
  `ActionFailed` 表示边上的动作（发请求/收尾）返回 false、状态已走 `(from, Failed)` 的 err 边
  并跑过终态钩子。调用方靠它区分「事件被忽略」和「这一步真失败了、已经收过尾」。
  状态间数据只走 `app::FlowContext`（`orderContext`/`candidateContext`，`sessionId`/`token`/
  `values`），实现类不再为了传值新增成员变量。
- **运行状态只有一个来源：状态机。** `SessionData` 不再有 `runStatus`/`lastRunStatus`/
  `candidateRunStatus`/`lastRunSuccess` 这类手工副本（原先四处赋值互相覆盖，导致「已成功」判断
  和真实流程不同步）。要判断流程是否在跑用 `OrderFlowImpl::isBusy()`，判断是否已成功用
  `orderState()/candidateState()`；「是否处于抢票模式」仍看主窗口的 `grabTicketPbStatus`（那是
  UI 开关，不是流程状态）。终态（Succeeded/Failed）不会自己回到 Idle，开始新一轮任务前调
  `OrderFlowImpl::resetFlows()`，停止任务时 `stopTicketFlows()` 内部也会复位。
- **core 不读全局单例**：`Analysis` 需要的一切都从 `core::SelectionContext` 传入，
  包括日志回调、冻结车次判定回调、候选席别记录回调。
- **网络只从 net 层出去**：`net` 以下的代码不构造 `QNetworkAccessManager`，也不拼
  `QNetworkRequest`；`net` 以上的代码不直接发请求，只调 `NetHelper` 的方法与信号。
- **NetHelper 不再转发订单流程**：需要驱动购票/候补流程的地方（主窗口、登录流程）调
  `NetHelper::orderFlowService()->…`，不要为了「顺手」在 NetHelper 上再加一层同名转发方法。
- **日志只有一个出口：`core::LogBus`。** net 层与时间同步模块都调 `LogBus::post()`，
  界面只连一次 `LogBus::messageLogged` 到 `MainWindow::formatOutput`。新模块不要再声明自己的
  `logMessage` 信号，否则日志会散成多条通道、顺序和目的地都不可控。
- **表格里不塞控件。** 需要按钮、图标就自定义 delegate 用 `QStyle` 画（`IconDelegate` 画
  席别图标、`ButtonDelegate` 画“预订”按钮），数据放 model 的 role。表格会排序、会重置模型，
  藏在单元格里的 `QWidget` 不会跟着走，还得靠 `sender()` + property 反查行；delegate 拿到的
  是 `QModelIndex`，天然跟着数据走。整列的状态切换（比如抢票时禁用按钮）只改 delegate 上的
  一个标志位，不要遍历所有行。
- **配置键只有一处声明。** 所有 QSettings 键都写在 `include/core/data/config_keys.h` 的
  `core::kXxx` 常量里，并且在 `configFields()`（`src/core/data/config_schema.cpp`）里声明
  类型与默认值；读写统一走 `core::ConfigStore`，不要直接 `QSettings::setValue(_("..."))`。
  未声明的键写入会被拒绝、读取会返回 fallback 并打 qWarning——拼错键名会立刻暴露，而不是
  静默读到默认值（历史上 `candidate_setting/prio_candidate` 读成了 `only_candidate` 就是这样
  藏住的）。默认值只写在 schema 里；只有「当天日期」这类随运行时刻变化的键例外，由调用方在
  读取时传 fallback。
- **终态清理只有一个出口：状态机的终态钩子。** `OrderFlow::setTerminalHandler()` /
  `CandidateFlow::setTerminalHandler()` 注册的清理函数在「进入 Failed 或 Cancelled」时被调用
  一次，负责停计时器、清 `candidateInfo`、记失败统计、复位 referer。reply 解析函数只返回
  `Failed` 事件，**不要**再在函数里手工清理：重复清理会让 `netStatInc` 翻倍，也会让「哪个
  函数忘了清」重新变成问题。已经处在终态时再来的 `Failed`（迟到的回调、取消后又补一个失败）
  不会再次触发；用户主动取消只清理、不计失败统计。
- **配置装载只有一个入口。** `ConfigData::loadFromStore()`（`src/core/data/configdata.cpp`）
  在 `AppConfig` 构造时被调用一次，把 `ConfigStore` 里的键装进内存快照；界面构造控件时只
  负责把当前值显示出来并接好信号，不再「靠用户打开过设置页」来初始化字段。结构体字段的
  类内初始化器提供与 schema 一致的兜底值，所以即使新装用户从未打开设置页，抢票间隔、冻结
  时长、时间窗、邮件端口等也都是确定的默认值。新增配置项要同时改三处：`config_keys.h` 的
  常量、`config_schema.cpp` 的类型与默认值、`configdata.cpp` 的装载（以及保存端）。
- **传输层回调是 `std::function<void(QNetworkReply*)>`**：`post/get/get2/anyGet` 都收
  `NetHelper::ReplyHandler`，新代码直接传 lambda；旧式 `void (NetHelper::*)(QNetworkReply*)`
  仍可通过 `bindMember` 重载使用，但不要在新代码里用。

## 5. 关键决策

1. **四个 qmake 子工程，不引入 CMake。** CI 已有 qmake 矩阵构建，换构建系统会同时失去本机与
   CI 的可验证性。拆出 `netlib` 是为了让「协议/传输」与「界面」在编译期就无法互相 include，
   而不是靠约定。
2. **NetHelper 与 NetworkAdapter 同级，都留在 net 层。** `NetHelper` 是 12306 协议的编排层
   （登录、余票、订单、候补的请求与响应），`NetworkAdapter` 只负责把 `QNetworkRequest` 发出去
   并按 reply 找回回调。把 `NetHelper` 的 160 个方法拆成 core 接口再回注实现，成本高于收益；
   让两者同在 net 层，UI 只依赖 net 层对外暴露的门面。
3. **`OrderFlow`/`CandidateFlow` 状态机在 core，动作注册在 net。** 状态转移表在
   `include/core/orderflow/orderflow.h`/`src/core/orderflow/orderflow.cpp`，动作（真正的网络
   调用）由 `OrderFlowImpl::configureOrderMachines()` 用 `setAction(from, to, action)` 注册；
   同一个 `to` 可有不同来源边（如 `CheckingOrder→Confirming` 是 `confirmSingle`，
   `CheckingQueue→Confirming` 是 `confirmSingleForQueue`），因此动作挂边而非挂状态。
4. **`Analysis` 去 UI 化。** 原先 `src/analysis.cpp` 里 `extern MainWindow *w` 直接操作界面与
   全局配置；现在输入是 `core::SelectionContext`（席别、已选车次、乘客、配置快照、回调），
   调用点只剩主窗口、中间站窗口与订单流程实现。
5. **`lib/` 归 app。** 内置的 ntp/dns/smtp 等库被就地改造成依赖 `mainwindow.h` 与
   `NetHelper`（例如 `lib/ntp/src/ntp.cpp` 调 `w->formatOutput`），不能进 core；
   其中 `base64`/`sm4` 被 net 层使用，但由 app 一起编译链接即可。
6. **共享数据层在 `core/data/`。** 配置、会话、车站缓存原先在 `include/app/data/`，
   但 net 层的 `SessionData`/`AppConfig` 依赖它，只能下沉到 core；`check_layers.py` 对
   `core/data` 放宽了 `AppConfig` 标识符检查（定义处），其它 core 文件仍禁止。
7. **配置读写走 schema，而不是散落的字符串键。** 原先 79 个键分散在 6 个对话框/主窗口的
   `QSettings` 调用里，键名靠手写、默认值写在各调用点、类型靠 `.value<T>()` 各自转换，
   拼错键也不会报错（`candidate_setting/prio_candidate` 曾被读成 `only_candidate`）。
   现在键在 `config_keys.h`、类型与默认值在 `configFields()`，`ConfigStore` 负责默认值回落、
   类型校验与未声明键拒绝，`tests/config` 守住这条约定。

## 6. 已知债务

- 更新链路仍未修：`include/version.h` 用明文 HTTP + 硬编码地址，`src/upgrademanager.cpp`
  下载压缩包后不做签名校验直接解压执行（用户已确认暂缓）。
- 登录密码用 SM4/ECB 与 `SM4_KEY_SECRET` 加密后存本地。该密钥是 12306 登录协议内置的公开
  密钥（前端 js 里同样明文），因此本地存储只是混淆，等价于明文；改成安全存储需要迁移
  已有配置，暂缓。
- `ConfigData` 仍是启动/保存时从 `ConfigStore` 拷贝出来的内存快照，界面各处直接改它的字段，
  只有保存时才写回；也就是说「内存里的配置」与「落盘的配置」仍可能短暂不一致。要做成单一
  数据源，得让界面绑定到可以发信号的配置对象，改动面较大，暂缓。
- `NetHelper`/`AppConfig` 仍是全局单例。主窗口已改成构造时取一次、之后走
  `m_net`/`m_appConfig`/`m_config` 成员（文件内 0 处单例调用），但各对话框仍直接
  `NetHelper::instance()`；要彻底去掉单例得给每个对话框传入依赖。
- `OrderFlowImpl`/`QueryTicket` 目前仍由 `NetHelper` 持有与构造（`orderFlowService()`
  只是把指针借出去）。彻底解耦需要让主窗口持有服务对象、`NetHelper` 只接收已构造好的
  依赖，改动面涉及构造顺序与 100 多处信号连接，暂缓。
- `src/core/net/request_params.cpp` 的 `%1=%2&` 拼接没有统一做 percent-encoding；不少调用点
  自己先 `toPercentEncoding()` 了（`leftTicketStr` 等），统一编码会二次编码，所以暂时保持
  现状。用户名/消息里含 `&`、`+` 时仍可能构造出错误请求。
- `OrderFlowImpl::chechFace()` 只用候选日期的第一趟车生成验证码请求，而 `confirmHB()` 会遍历
  该日期的全部车次/席别；首选车无票时整条候补会被拦下。12306 的语义未确认，暂不改。
- `lib/` 仍编在 app 工程里、没有独立的 qmake 目标；`lib/ntp` 已改为发信号/写 `LogBus`，
  不再 include `mainwindow.h`，`lib/dns`、`lib/smtp` 的 UI 依赖尚未清理。

## 7. 历史

- `pre-layering-baseline`：分层改造前的基线。
- 之后依次完成：缺陷修复与 MinGW 可编译、按真实依赖重排目录、车次描述统一、
  主窗口状态成员化、`Analysis` 去 UI/单例、corelib/app/tests 拆分、
  状态机事件化（`OrderEvent`/`CandidateEvent` + `FlowContext`）、
  `core/data` 下沉与 netlib 拆分（`corelib ← netlib ← app`）、
  `orderflowimpl` 按职责拆成四个文件、日志统一到 `core::LogBus`、
  主窗口单例收敛为成员、补齐 `ReqParam`/`FlowContext` 单测与 `common.pri` 告警门槛、
  配置读写改为 `config_keys.h` + `configFields()` + `ConfigStore` 的 schema 模式
  （79 个键、171 处调用点、新增 `tests/config`）、
  车次表的“预订”列改用 `ButtonDelegate` 画按钮，不再每行创建 `QPushButton`。

代码审查（m03009）后的修复批次：

- 修掉 7 个 P0：主窗口自初始化指针（`m_appConfig(&(*m_appConfig))` 的 UB）、`confirmSingle()`
  误用 `CONFIRMSINGLEFORQUEUE`、增开列车起始小时读写键不一致、抢票页「接受增开列车」写进
  `candidateSetting` 而非 `grabSetting`、「余票不足时：不提交」不持久化、乘车人接口参数名
  `_json_attr` 拼错、以及配置 POD 无初始化且只有 3 个查询键在启动时装载。
- 配置侧新增 `ConfigData::loadFromStore()` 与 `core::candidateEndMinutes()`（候补截止时间表由
  装载端与设置对话框共用），schema 的 `ticket/partial_submit` 默认值对齐界面（true）。
- P1/P2 中确认并修复的：`seat_type_code` 为空时取首字符越界；候补日期不再靠 URL 子串反推，
  由 `queryDiffDateTicket(date)` 的 lambda 显式传给解析函数；HTTP 302 重定向上限 5 次
  （计数存在 `QNetworkRequest` 属性里）；`login.cpp` 里必然为假的 `isLogin` 嵌套判断删除；
  `LoginConf` 的五个 bool 加类内初始化器，`onLogin()` 不再拷贝单例。
- 未改的 P1/P2（理由见「已知债务」）：`chechFace()` 只取首趟车、`ReqParam` 统一
  percent-encoding。

终态清理集中化：

- `OrderFlow`/`CandidateFlow` 新增 `setTerminalHandler()`，`enter()` 在真正进入 Failed 或
  Cancelled 时调用一次（`from` 已是终态或 `from == to` 时跳过）。
- `OrderFlowImpl::onOrderFlowTerminal()` / `onCandidateFlowTerminal()` 取代原来的
  `cleanupOrderFailure()` / `cleanupCandidateFailure()`，在 `configureOrderMachines()` 里注册。
- 删掉 `src/net/orderflow/orderflow_replies.cpp`、`orderflow_requests.cpp` 里 51 处手工清理
  调用（以及紧随其后的冗余计时器停止块）；`handleError()` 只负责把状态推到 Failed。
- 取消（`Cancelled`）也走同一个钩子，但不计失败统计。补了两个用例：
  `terminalHandlerRunsOncePerFailure()`（重复 Failed 不重复清理、新一轮会再清理）与
  `terminalHandlerCoversCancel()`（取消触发、取消后的 Failed 不再触发、Succeeded 不触发）。

dispatch() 结果枚举化：

- `dispatch()` 由 `bool` 改为返回 `app::DispatchResult`（`Rejected` / `Accepted` /
  `ActionFailed`），`enter()` 同步改返回类型；`OrderFlowImpl::applyOrderEvent()`/
  `applyCandidateEvent()` 把结果透传出来。
- 以前 `false` 既可能是「没有这条边」也可能是「动作失败并已跳 Failed」，调用方无法区分，
  于是只能一律当忽略处理。现在动作失败的那条路径能明确报出去（`ActionFailed`，终态钩子已跑
  过一次），被拒绝的事件（`Rejected`）状态没动、也没有清理副作用。
- 测试全部改为断言具体结果，并补了 `dispatchResultDistinguishesRejectionFromActionFailure()`
  覆盖「拒绝时状态与终态钩子都不动」和「动作失败时落到 Failed 且钩子跑一次」。
