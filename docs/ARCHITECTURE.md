# 架构说明

本文记录 12306 云映客户端的模块划分、依赖规则与关键设计决策。改动代码前请先读一遍，
尤其是「依赖规则」与「不变量」两节，`scripts/check_layers.py` 会在 CI 里校验前者。

> **关于本文里的数字**：测试套件数、门禁数这类量化断言，
> 事实来源是 `docs/PROJECT_STATUS.md`（由 `python scripts/project_status.py --write`
> 生成，CI 会检查它是否与代码一致）。本文里出现的行数与用例数属于历史批次记录，
> 描述的是当时那一次改动的结果，不是当前快照。

## 1. 分层

代码按依赖方向分三层，箭头不可逆：

```
corelib (静态库)  ←  netlib (静态库)  ←  applib (app 层静态库)  ←  app/yuny (仅组合根)
                        ↑                      ↑
                        └────────────────── tests
```

| 层 | 目录 | 内容 | 允许依赖 |
| --- | --- | --- | --- |
| core | `include/core/`、`src/core/`（domain/config/session/protocol/selection/orderflow/log） | 纯值对象、配置与会话、报文解析、选车算法、订单状态机 | 仅 QtCore 与 `include/core/`、`lib/` |
| net | `include/net/`、`src/net/`（transport/common/contracts/login/query/support/pay/orderflow） | HTTP 传输、指标、对 app 的契约面、六个协议域；`networkstack.*` 单独留在根目录 | core + QtNetwork/QtXml |
| app | `include/app/`、`src/app/`（shell/state/presentation/flows/views/services/charts/platform） | 界面、应用级编排、通知与升级服务、图表控件、平台工具 | core + net + QtWidgets/QtCharts 等 |
| tests | `tests/core/`、`tests/net/` | 按层分组、每个套件自包含的单元测试 | core + net + QtTest |

`core` 层严禁出现 `NetworkStack`、`MainWindow`、`AppConfig`、`QWidget`、`QMessageBox` 或
`extern MainWindow *w` 这类符号（`include/core/config/`、`include/core/session/` 例外，它定义 `AppConfig`/`SessionData`），
也不得 include `net/`、`app/`、`networkstack.h`、`mainwindow.h`、`cookieapi.h`。
`net` 层不得 include `app/`、`mainwindow.h`；`app` 的界面文件不得 include 未被白名单放行的 net 实现头。`app/platform/` 是“工具箱”：只能依赖 core 与 `lib/` 里的纯算法库（SM4/base64 的实现归 corelib），不得回头依赖 `app/`、`net/`，这样它才能被任何一层摘下来单独复用。
违反时 `python scripts/check_layers.py` 会以非零状态码退出，CI 会失败。

#### 层门禁的边界与已接受的例外（评审第 12 条）

门禁说"已保证"之前必须先说清它**没**保证什么，否则盲区会变成虚假的安全感。
三处过去被误读的边界，现在的处理如下：

| 盲区 | 过去 | 现在 |
| --- | --- | --- |
| `QT_CORE_HEADERS` 放行 `QObject`/`QTimer`，带线程亲和性的 core 对象（如旧 `FrozenTrain`）不会被拦 | 白名单是全局的，任何 core 头都能用 | `check_layers.py::core_thread_affinity_findings()` 逐文件扫 core，只有下表的两处例外放行；新增带 `QObject/QTimer/Q_OBJECT` 的 core 对象直接失败 |
| `DATA_LAYER` 把整个 config/session 目录从标识符检查摘出去 | 目录内 `QWidget`/`MainWindow` 也不查 | 只豁免 `AppConfig` 一个标识符（定义处），其余禁用符号照常扫描 |
| net 能 include `core/config/*`，类型耦合（问题 6）拦不住 | 只禁 `app/` 与 `mainwindow.h` | net 禁引用 `AppConfig` 标识符、禁 include/传递包含 `core/config/appconfig.h`；配置一律经注入的 `ConfigSnapshot` 值类型；`configdata.h`、`data_paths.h` 这类纯值/路径头仍可用 |
| `check_cdn_callback_lifetime.py` 不覆盖 Prober 在途 socket（问题 1） | 一份门禁被当成全覆盖 | 由 `check_cdn_lifetime_deep.py` 守 Prober 的 socket 父对象/`abortInFlight`/延迟回调代次与 Controller 的 `waitFor*` 禁令；两份都在 `scripts/gates.txt`，CI 同跑 |

core 里 `QObject`/`QTimer` 的**已接受例外**只有两处，理由与约束一并登记在
`check_layers.py::CORE_QT_AFFINITY_ALLOWED`，新增条目必须同样写明理由：

- `core/log/log_bus.*`：日志总线必须是 `QObject` 才能跨线程 `emit`；无可变状态，
  只由 GUI 线程构造/析构，线程亲和性不构成隐患。
- `core/config/appconfig.*`：去抖落盘的 `QTimer` 归 `AppConfig` 所有；`AppConfig`
  只在 GUI 线程构造，`data()`/`commitNow()` 已有运行时线程断言。

### core 的内容

```
include/core/domain/     passenger.h        乘客数据结构
                         passenger_type.h   票类型枚举（成人/儿童/学生/残军）
                         grabselection.h    抢票输入（席别/车次/乘客）的选择结果
                         user_config.h      查询意图与登录身份
                         grab_setting.h     抢票策略（席别/车次/候补/轮询节奏）
                         candidate_info.h   候补乘车人与车次信息
                         notify_setting.h   邮件与微信通知
                         pay_setting.h      支付方式与开关
                         general_setting.h  通用偏好（音乐/时间同步/时间区间）
                         price_bucket.h     价格档位（core 只说档位，不说第几列）
                         train_fields.h     TrainInfoEnum 字段下标
                         seat_codes.h       席别代码常量（SEATYXYIDENG 等）
                         seat_type_catalog.h 席别目录（席别名单的唯一事实源）
                         ticket_count.h     余票值对象（有/售罄/无数据的语义常量）
                         train_description.h 车次展示文本与车次身份的构造
                         train_identify_key.h 车次身份（结构化选择键）
                         train_type_filter.h 车型筛选（可见/可用）
                         train_prefix.h     车次前缀
                         station_directory.h 车站目录
                         submit_draft.h     下单草稿
                         email_address.h    邮箱地址校验
                         clock_skew.h       时钟偏差判定
                         frozentrain.h      冻结车次表
                         station_name_version.h 车站表版本号
                         literals.h         `_()` 字面量宏
include/core/config/     appconfig.h        全局配置（单例，持有 ConfigData）
                         config_keys.h      全部配置键的唯一声明处
                         config_schema.h    配置键/类型/默认值的表 + ConfigField
                         config_store.h     带校验的配置读写（ConfigStore）
                         config_bindings.h  配置键与 ConfigData 字段的绑定
                         configdata.h       抢票/候补参数结构（内存视图）
                         candidate_end_minutes.h 候补截止时间的分钟数换算
                         data_paths.h       应用数据目录
                         secret_codec.h     平台凭据后端（DPAPI/Keychain/libsecret）
include/core/session/    sessiondata.h      会话状态与车站缓存
                         loginconf.h        登录配置（服务端下发）
include/core/protocol/   traininfoparser.h  车次列表文本解析
                         request_params.h   请求参数编码（纯字符串处理）
                         http_reply.h       响应分类（传输层判定 + 内容判定 + 失败类别）
                         ntp_protocol.h     NTP 应答校验（origin 回显/层级/偏差）
                         ticketqueryresult.h 查询结果类型
                         train_row_fields.h 车次行字段下标
                         stationcodemap.h   站码表
                         sm4key.h           SM4 密钥常量
include/core/selection/  analysis.h         车次/席别选择算法的组合入口（core::analysis）
                         analysis_result.h 算法的输出类型（车次/余票矩阵/席别/提交串/失败原因/事实）
                         selection_snapshot.h 算法的输入快照与中间结果（SelectionSnapshot / TrainSelection / SeatSelection）
                         ticket_matrix.h  余票矩阵（构建与计数）
                         train_selector.h 车次挑选 + 共享候选过滤流水线
                         seat_allocator.h  席别挑选
                         submit_formatter.h 提交串生成
                         selection_context.h 选择算法需要的全部外部输入
                         train_row.h       车次行
include/core/log/        log_bus.h          日志总线（唯一的 messageLogged 信号）
include/core/orderflow/  orderflow.h        购票/候补状态机（策略 + 转移表，机器行为来自 FlowMachine）
                         flow_machine.h    通用状态机模板（template<State,Event,Context>）
                         flow_context.h    流程上下文基类 + OrderContext / CandidateContext
                         flow_strategy.h   策略定义
                         flow_epoch.h       轮次纪元
                         submit_command.h  下单命令
                         candidate_reply.h 候补回包
                         round_state.h     轮次内暂存（随 Begin 创建、随终态销毁）
include/core/update/     update_manifest.h  更新清单与摘要校验
                         update_install.h   更新包落地（同卷 staging + 原子 rename + 版本指针）
```

### net 的内容

```
include/net/networkstack.h    组合根：按依赖顺序构造网络对象图 + shutdown 顺序
include/net/transport/networkexecutor.h 线程调度：post() 投递 + 发布配置快照 + 关停门闩
include/net/common/protocolclient.h  域类基类：只注入 HTTP / 事件总线 / 日志三样
include/net/transport/networkadapter.h  QNetworkAccessManager 封装，按 reply 分发回调
include/net/transport/cookieapi.h       12306 Cookie 落盘/恢复
include/net/query/midstation.h      中间站查询（购票 + 候补两条流程）
include/net/query/queryticket.h        余票查询
include/net/contracts/iorderflowservice.h 订单/候补对界面的唯一接口（状态查询 + 选人/选席/启动）
include/net/contracts/isupportservice.h          支撑域接口（更新/下载/微信/IP 归属/中间站开关，含信号）
include/net/contracts/ipayservice.h              支付域接口（未完成订单、候补排队、支付状态与页面事实）
include/net/contracts/iloginservice.h            登录域接口（扫码/短信/UAM 入口 + 登录态与二维码信号）
include/net/contracts/iqueryservice.h            查票域接口（余票/经停站/乘车人/起售时间 + 结果信号）
include/net/orderflow/orderflowimpl.h  订单/候补门面：命令分派 + 事实事件转译（仅 net 内部使用）
include/net/orderflow/flowcontroller.h  两条流程共用的底座（协议三件套 + 兄弟域依赖 + 失败分流）
include/net/orderflow/orderflowcontroller.h    订单这一条流程（状态机/策略/上下文/轮次/请求回包）
include/net/orderflow/candidateflowcontroller.h 候补这一条流程（同上，互不认识对方）
src/net/*.cpp                 上述实现 + login/loginclient.cpp + pay/payclient.cpp
src/net/orderflow/orderflowcontroller_requests.cpp    订单的发请求与等待轮询
src/net/orderflow/orderflowcontroller_replies.cpp     订单的回调解析，产出状态机事件
src/net/orderflow/candidateflowcontroller_requests.cpp 候补的发请求与等待轮询
src/net/orderflow/candidateflowcontroller_replies.cpp  候补的回调解析，产出状态机事件
```

### app 的内容

```
src/app/               main.cpp（唯一组合根）；shell/state/presentation/flows/
                       views/{dialogs,widgets,delegates}/services/charts/platform/
src/app/main.cpp     入口
src/app/platform/sysutil.cpp   系统工具（含改系统时间），编进 app
src/app/platform/secret_store.cpp 凭据编解码（DPAPI 外壳），编进 app

src/app/services/upgrademanager.cpp 升级包下载与落地（见第 7 节）
src/app/services/updaterollback.cpp 启动对账：读待确认标记，决定退回旧版本
src/app/services/mailrequestregistry.cpp 邮件请求注册表：每次发送一件独立的事
src/app/services/theme.cpp       外观主题（#12）：按 Appearance/Theme 配置加载
                       main.qss / main-dark.qss 变体 + 浅色/深色调色板；
                       深色变体由 scripts/generate_dark_qss.py 从浅色生成，
                       C++ 端颜色（图表网格、日志错误行）经 Notifier::darkChanged
                       订阅切换即时刷新。main.cpp 装配启动主题，
                       设置对话框转发切换信号给主窗口 applyTheme。
lib/                    内置库（base64、dns、ntp、smtp、sm4、qt-notify）
```

## 2. 构建

顶层 `yunying.pro` 是 SUBDIRS 工程，构建顺序固定为 corelib → netlib → cdnproxy / applib → app → tests：

```
qmake          # 生成顶层 Makefile
make -j8       # 或 Windows 下的 nmake / mingw32-make
```

各子工程的入口：`src/core/corelib.pro`（静态库 `corelib`）、`src/net/netlib.pro`
（静态库 `netlib`）、`src/applib/applib.pro`（app 层静态库 `applib`，收录 `src/app/`
下除 `main.cpp`/`appruntime.cpp`/`cdnfacade.cpp` 外的全部实现及 `smtp`/`ntp`/`qt-notify`，
主程序 `yuny` 与所有测试统一链接它，测试不再重复编译 app 源文件）、`src/app/app.pro`
（主程序 `yuny`，仅组合根 + 可执行文件资源）、`tests/tests.pro`（测试）。
用 Qt Creator 打开顶层 `yunying.pro` 即可，不要单独打开子工程。

所有子工程都 `include` 了根目录的 `common.pri`：在 GCC/Clang 下把
`-Wunused-variable`、`-Wreturn-type`、`-Winit-self` 三类告警升为错误。

所有子工程都声明 `CONFIG += c++17`。Qt 6 本身就要求 C++17，写 `c++11` 时在部分工具链上
只是碰巧通过（取决于 `CONFIG` 顺序），升级编译器后可能被降级成 C++11 而编译失败。这几类正是重构后
最容易留下的残渣（删了赋值忘了删局部变量、分支漏 return），所以不留到 review 阶段。

**注意：所有 `.pro`/`.pri` 文件必须是纯 ASCII。** qmake 在 Windows 上按本地代码页读取工程文件，
文件里出现中文注释会导致整份工程被解析为空（表现为 `undefined reference to qMain`、
TARGET 回退成 `yunying.exe`、stderr 出现 `MultiByteToWideChar: Cannot convert multibyte text`）。

macOS 26 / Xcode 26 的 SDK 移除了 `AGL.framework`，而 Qt 6.6 的 macx mkspec 仍会通过
`QMAKE_LIBS_OPENGL`/`QMAKE_LIBS_OPENGL_QT` 追加 `-framework AGL`。`common.pri` 在 `macx`
作用域里把两者改为只链接 `-framework OpenGL`，并加上 `CONFIG += sdk_no_version_check`，
因此 Qt 6.6 仍可在新 SDK 上构建；升级 Qt 后可删除这段兼容配置。

### 发布流水线

`.github/workflows/` 下三个工作流：

- `build.yml`：推送/PR 时构建 + `make check` + 分层校验。分层校验在 Windows 用
  `python`、其它平台用 `python3`。
- `release.yml`：打过 tag 后出 Linux AppImage、Windows zip、macOS dmg 三个包，统一用
  `action-gh-release` 往**同一个** release 里加资产（所以不需要、也不应该再有单独的
  `create_release` job）。
- `release-macos-arm64.yml`：同一 tag 下补一个 arm64 预发布包，同样用 `action-gh-release@v2`；
  `action-gh-release` 是幂等的，两个工作流先后跑不会因为 release 已存在而失败。

发布 job 必须带 `permissions: contents: write`，否则默认只读 token 会让上传返回 403。
打包时打的是 `src/app/release/` 下的产物（SUBDIRS 工程的可执行文件不在仓库根），
Windows 用 `windeployqt`、macOS 用 `macdeployqt`、Linux 用 `linuxdeploy --plugin qt`。

改了 `.pro` 里的源文件列表或 `SOURCES`/`HEADERS` 之后，记得让 qmake 重新生成子工程 Makefile；
旧的构建目录里残留的 Makefile 会继续引用已删除的文件（报 `No rule to make target ...`），
最省事的办法是换一个干净的构建目录。

## 3. 测试

```
make check
```

会构建并运行 `tests/tests.pro` 中 `SUBDIRS` 声明的全部测试套件（当前套件清单与数量
以 `tests/tests.pro` 的 `SUBDIRS` 为权威源，汇总快照见 `docs/PROJECT_STATUS.md`，由
`python scripts/project_status.py` 生成并由 CI 校验）。单套测试内包含多少用例，以各套件
`tst_*.cpp` 的测试槽实际声明为准（例如跨域流程测试 `tests/app/tst_flows.cpp` 的 private slots）。

按目录分组（仅作结构导览，不作为完整清单）：

- `tests/core/`：协议与表单体解析、状态机转移、车次身份与展示文本、配置 schema 与完整性
  （遍历 `configFields()` 校验每个键都被 `ConfigData::loadFromStore()` 读取）、车次/席别
  选择算法、加密与时钟/密钥/回滚等领域单测。
- `tests/net/`：net 层行为单测（响应分类、重定向重放、Cookie 隔离与恢复、DNS/CDN、
  流式下载与端点静态断言等），直接链接 `netlib`。
- `tests/app/`：Presenter/Controller/Flow 与各控件、对话框、主窗口外壳的 QtTest 测试，
  使用假 service / 假 view 与 `QT_QPA_PLATFORM=offscreen` 运行。

测试数据通过 `QFINDTESTDATA` 按源码位置查找，因此可在任意构建目录下运行。
CI（`.github/workflows/build.yml`）在构建后执行同样的 `make check` 与分层校验。

## 4. 线程模型

进程里有两个线程，边界是硬性的：

- **界面线程**：`QApplication`、全部 widget、`MainWindow`/`SettingDialog`，以及
  `AppConfig::data()` 这个可写的「活配置」。只有这个线程读写活配置。
- **网络线程**：`net::NetworkStack` 和它持有的 `HttpTransport`、`OrderFlowService`、`QueryTicket`、
  `LoginClient`、`PayClient`、`SupportClient`、`MidTrainQuery` 及各自的 `QTimer`。
  `main.cpp` 里创建 `netThread`，整个网络栈在**该线程内构造**——`QNetworkAccessManager`、
  `CookieJar`、`QTimer` 的线程亲和性都取构造线程，先构造再 `moveToThread` 会让它们留在界面线程。

跨越这条边界的规则：

- **界面 → 网络**只走 `NetworkExecutor::post()`：它把闭包用 `Qt::QueuedConnection` 投递到网络线程
  （当前已在网络线程时直接执行）。界面线程不要直接调用网络对象的方法。
- **每个网络域入口自带运行时守卫**：`QueryTicket`/`LoginClient`/`PayClient`/`SupportClient`/
  `MidTrainQuery` 的公开命令都在入口调 `requireNetworkThread()`（统一委托
  `ProtocolClient::requireNetworkThread`），以自身 `QObject` 的 `thread()` 判定。debug 下断言
  立即暴露误用，release 下记日志并拒绝执行——所以跨线程碰 `QTimer`/handler 表不只是靠
  「调用方记得 post」的纪律。`MidTrainQuery` 直接持有值成员 `QTimer`（不经 `NetworkStack`
  转调），`start`/`stop` 同样纳入守卫；`check_net_thread_guard.py` 锁定这条契约（派生类委托、
  头文件声明、两个入口守卫），防止新增无守卫的 timer 入口。
- **配置**：`ConfigData` 的字段是裸 `QString`/`QVector`，没有锁，也不做原子替换，因此网络线程
  **从不**读 `AppConfig::data()`，只读组合根注入的 provider 返回的不可变快照
  （`ConfigSnapshot = std::shared_ptr<const ConfigData>`，net 侧统一用 `ProtocolClient::ConfigSnapshot`）。
  `post()` 在入队前调用组合根注入的 `beforePostHook`：界面线程按版本 `ensureFresh()`（必要时
  `publish()`），所以网络任务开始处理时至少能看到「提交那一刻」的配置；非 GUI 线程投递时钩子
  返回 false，调度器写一条 LogBus 诊断后仍照常投递（快照可能过期）。任务运行中界面继续改设置
  只会改活对象，与正在读快照的网络线程不再共享内存。provider 返回 `shared_ptr`，
  **拿到引用不代表安全**：
  每次调用都可能返回不同对象，两次 `snapshot()` 之间上一份就可能被释放。需要连续读多个
  字段时，先取一份 `ConfigSnapshot` 自己持有（`const ConfigSnapshot cfg = config();`
  然后 `cfg->...`），不要让两次调用拼一个表达式——旧实现里 `snapshotRef()` 返回引用，
  恰好存在「第一次调用返回的引用在第二次调用时被析构」的 use-after-free 窗口，已删除。
  评审 7：`ProtocolClient::configSnapshot()` 不再有「未注入 provider 就静默回落默认
  `ConfigData`」的兜底——缺 provider 或 provider 给出空快照都 `qFatal` 当场失败（release
  也生效）。装配遗漏若被静默降级，就会用空日期/空站码/默认开关发请求，排查成本极高；
  单测因此必须显式注入 provider（`tst_net.cpp` 的 `testConfigProvider()`），并有一个用例
  断言请求确实带上了注入快照里的值，而不是空默认值。
- **日志总线归界面线程**：`core::LogBus` 在 `main()` 里创建，`HttpTransport` 只持有引用；
  网络线程往 `LogBus::post()` 投递文本（走排队连接），界面线程直接读。这样任何一侧
  析构它都不会发生在“别人的线程”里。
- **网络线程的上下文对象也归网络线程**：`main()` 里的 `netContext` 是堆对象，
  在网络线程里构造与 `delete`（退出时先 `quit()`/`wait()`，再 `moveToThread` 回界面线程
  析构），不再出现“网络线程创建、界面线程析构”的亲和性违例；`MainWindow` 也不再泄漏，
  在删 `NetworkStack` 之前先析构，避免组件的定时器/连接在域接口悬空后被触发。
- **对话框的异步对象挂父树**：`app::NotificationService` 的 `SimpleSmtpEmail` 会话与
  `LoginDialog` 的 `qrCodeRefreshTimer`/`smsCountdownTimer` 一律
  `new Xxx(this)`，信号槽 receiver 也是对象本身。这样所有者析构后回调自动断开、
  子对象由 QObject 父树兜底回收，不必依赖"回调里清理"这条唯一路径（回调一旦断开，
  无父对象就会连同还在跑的定时器一起泄漏）。倒计时状态用成员而非函数内 `static`，
  否则所有对话框实例共享同一计数。短信倒计时还必须等 `smsRequestAccepted()` 事实回来后才启动：
  点击时只禁用按钮并投递命令，非法状态收到的 `loginFlowRejected(SmsRequested)` 会恢复按钮而不误导用户。
- **状态查询只读原子量**：`isActive()`/`state()` 允许任意线程调用，但实现必须是单次
  `load()` 后比较（多次 `load()` 之间状态可能迁移），且只读 `std::atomic` 成员。
  给这些函数加字段前先想清楚：UI 线程会并发调用它们。
- **网络 → 界面**只走信号：各 `I*Service` 上的事实信号（订单成功/失败、登录失效、
  候补结束、消息文本等），连接方式为 `Qt::QueuedConnection`（同线程的直连除外）。
  网络线程**不写配置、不发 UI 命令**：`AppController` 把事实翻译成幂等动作，例如
  候补结束由 `candidateFinished` 触发 `AppController` 请求关闭候补视图，勾选项与
  `ConfigData` 的修改都发生在界面线程。
- **运行期状态归网络线程**：例如服务端只提供有限的候补截止时间档位，`CandidateFlowController` 会就近
  修正到最接近的一档，修正结果只存在本轮候补的轮次暂存里（`CandidateRoundState::endMinutesOverride`），
  不回写用户配置，下一轮候补也不会继承它。
- **状态机的原子量**（`std::atomic<int> currentState`）只服务于界面侧的只读查询
  （`isTicketFlowBusy()` 等）；转移表本身只在网络线程内执行，没有第二个写者。
- 新增跨线程数据时二选一：传不可变快照（值拷贝或 `shared_ptr<const>`），或发信号。
  把 `ConfigData`/`SessionData` 的引用交给另一线程是禁止的。

`main.cpp` 在创建网络线程之前先 `AppConfig::instance().publish()`，让配置的首次构造、
读盘与首份快照都发生在界面线程。

### net 契约：只有事实，没有 UI 命令

`include/net/contracts/*.h` 是 net 与 app 之间唯一的接口面。它上面的信号
**只陈述事实**，不指挥界面。逐条清单：

| 契约 | 事实信号 |
| --- | --- |
| `ILoginService` | `loginSucceeded()` / `logoutSucceeded()` / `loginConfProbed(bool)` / `loginProbeFailed(core::FeedbackMessage)` / `loginProbeRejected()` / `qrCodeLoginAvailable(bool)` / `qrCodeLoadingChanged(bool)` / `qrCodeReceived(core::QrCodePayload)` / `qrCodeStatusChanged(int)` / `loginStageChanged(core::LoginStage)` / `loginFlowStateChanged(core::loginflow::LoginFlowState)` / `loginFlowRejected(QString)` / `smsRequestAccepted()` / `smsSendFinished(bool success, QString message)` / `loginCredentialsRejected()` / `loginReminderChanged(QString)` / `loginStateLost()` / `loginMessage(QString)` |
| `IQueryService` | `ticketAnalysisReady(core::analysis::TicketQueryAnalysis)` / `flowCommandsReady(core::analysis::FlowCommands)` / `stopStationResultReceived(core::StopStationTable)` / `stopStationFailed(QString)` / `queryFailed(quint64 generation, core::FeedbackMessage)` |

| `ISaleTimeService` | `saleTimeStationsReceived(quint64 generation, core::SaleTimeStations)` / `saleTimeCatalogReceived(quint64 generation, core::SaleTimeCatalog)` / `relayTimeListReceived(quint64 generation, core::RelayTimeList)` / `saleTimeQueryFailed(quint64 generation, QString)` |
| `IFrozenTrainService` | `frozenTrainsUpdated(QMap<core::TrainIdentifyKey,int> 剩余秒数)` |
| `IPassengerService` | `passengerListsUpdated(QList<core::Passenger> 选中, QList<core::Passenger> 未选)` / `sessionExpired()` / `passengerNotice(core::FeedbackMessage)` / `passengerRefreshFinished(bool ok)` |
| `IOrderFlowService` | `orderSucceeded()` / `candidateFinished(bool succeeded, bool onlyCandidate)` / `candidateBlocked()` / `existingPendingCandidateOrder()` / `flowTerminated(core::orderflow::FlowTermination)` / `ticketedNoticeReady(core::notify::TicketedNotice)` / `seatSelectionNotice(QString)` / `trainFrozen(QString, int)` |
| `IPayService` | `paymentPageReady(QUrl)` / `paymentStateChanged(core::payflow::PayFlowState)` / `paymentFinished(core::payflow::PayFlowState, QString, QString)` |
| `ISupportService` | `wxNotifyReplyReceived(core::WxNotifyReply)` / `wxNotifyStatusReceived(core::WxNotifyStatus)` / `webhookReplyReceived(core::WebhookReply)` / `updateInfoReceived(core::UpdateInfo)` / `downloadProgressInitialized(qint64, qint64)` / `downloadFailed(QUrl, quint64)` / `downloadFinished(QUrl, QString, quint64)` / `downloadProgressUpdated(qint64, qint64)` / `stationNamesReceived(StationDirectory)` / `stationNamesFetchFailed(QString)` / `midStationNotificationReady(net::MidStationNotice,QUrl)` |

三条规则：

- **信号名里不出现"请界面做某事"**。以前是 `hideQrCodeTabRequested` /
  `showSmsVerificationRequested` / `paymentPageOpenRequested` /
  `passengerDialogHideRequested` / `midStationNotificationRequested` 这类
  `*Requested` 命令：网络线程在替界面决定长什么样。现在改成事实——
  `qrCodeLoginAvailable(bool)`（服务端支不支持扫码）、`loginStageChanged`
  （当前要哪种凭据）、`paymentPageReady`（网关页面已就绪）、
  `sessionExpired`（登录态失效）、`midStationNotificationReady`（提醒已产生）。
- **`flowCommandsReady` 也是事实而非命令**：它声明"回包分析后，用这一轮冻结
  的选择应当发起这些下单/候补/补查动作"，由 `NetworkStack` 在同一网络线程内
  翻译成 `IOrderFlowService` 调用。界面发起查询时把选座、车次号映射、补查标志
  随 `AnalysisRequest` 冻结，网络线程据此直接组装命令；GUI 的 `QueryPresenter`
  只消费 `ticketAnalysisReady` 做渲染/文案/终态，不再回读界面快照 post 回来。
  界面拿到事实后自己决定怎么呈现；事实是幂等的，重复收到也不会翻出第二种状态
  （旧实现里 `hideQrCodeTab`/`showQrCodeTab` 靠 `tabWidget->count()` 兜底，
  是"恰好不翻"的巧合，不是保证）。
- **载荷是 core 的值类型，不是 `QVariantMap`**。协议回包在 net 层就解包成
  有名字有类型的字段（`core::QrCodePayload` / `core::StopStationTable` /
  `core::SaleTimeStations` / `core::SaleTimeCatalog` / `core::RelayTimeList` /
  `core::WxNotifyReply` / `core::WxNotifyStatus` / `core::UpdateInfo`），
  界面与流程对象不再自己摸 `"image"`、`"station_no"`、`"errno"` 这类字符串键。
  键名写错只会静默拿到空值——这类错误只有 `tests/core/protocol` 能发现。
- **跨线程的结构化载荷要先注册**：`qRegisterMetaType<core::...>()`，
  否则排队连接会静默丢掉信号（连接建立成功、槽永远不响）。

## 5. 不变量

- **车次身份是结构化值对象，不是拼出来的串**：`core::trainLabel(code, from, to)` 返回
  `core::TrainIdentifyKey`（车次号 + 出发站 + 到达站），相等性由字段比较得出，
  `QSet`/`QHash`/`QMap` 都直接用它当键。
  展示文本是另一件事：`core::trainLabelWithTime(...)` 与 `core::trainKeyText(key)`
  生成的字符串只给人看，怎么改都不影响键。
  历史上键与展示文本共用一个拼出来的串，界面把展示文本按空格切开再拼键，
  右括号被吃掉，勾选的车次对算法完全不可见；现在键不再需要反解析，
  中间站查询（`MidTrainQuery`）也不再按空格切串还原车次号与站名。
  `scripts/check_selection_key.py` 守着这条不变量：车次身份集合不得退回字符串容器，
  `KeyRole` 里的键不得 `toString()`，`core::trainLabelBody` 只允许出现在定义处与测试里。
- **乘车人身份同样是结构化值对象**：`core::Passenger::operator==`（姓名 + 证件号 + 票种）
  是"是否同一人"的唯一判据，同名成人/学生、同名不同证件号都是不同的人。
  `IQueryService::passengerListsUpdated` 传 `QList<core::Passenger>` 而非拼好的展示串；
  `DoubleListKeyAdapter<core::Passenger>` 把 Passenger 放进 `KeyRole`，
  `addSelectedPassenger` / `addUnSelectedPassenger` 按 `operator==` 搬移，不再按名字 `findItems`。
  `PassengerDialog::syncSelection()` 经适配层 `rightListKeys()` 读 `QList<core::Passenger>`
  写入 `SelectionModel::setPassengers(...)`；模型里的 `passengerItems()` 是身份来源，
  `passengers()` 只是派生展示串，摘要/抢票提示与按名接口继续用展示串，不反解析文本。
  上移/下移触发的 `listOrderChanged` 同样走 `syncSelection()`，保证提交顺序写回模型。
  展示串由 `Passenger::displayName()`（`name(typeName)`）单独生成，只给人看，且不参与判等。
  `SelectionContext::passengerItems` / `GrabSelection::passengerItems` 把同一份身份带到算法与
  候补流程：`SubmitFormatter::build` 和 `generateCandidateTicketInfo` 都用
  `Passenger::operator==` 从网络侧完整资料里反查证件/EncStr，不再按展示串或姓名拼接匹配；
  找不到身份时整条跳过并记事件，绝不拿同名另一人的证件顶上。
- **车次号与 12306 内部编号是两回事**：`core::TrainIdentifyKey::m_trainCode` 是显示车次号
  （如 `G1`），`core::TrainChoice::trainNo` 才是 12306 内部编号（请求参数用）。
  不要把两者混用，也不要用 `trainNoMap`（按车次号索引）去区分同一车次号的不同区段。
- **状态机只认「事件」，不认「下一状态」**：实现函数（`OrderFlowController::processXxxReply`、
  `requestXxx` 等）返回 `core::OrderEvent`/`core::CandidateEvent` 或 `bool`，绝不自己决定状态；
  `core/orderflow` 用 `(from, event) -> to` 表算出下一状态。`dispatch()` 返回
  `core::DispatchResult`：`Rejected` 表示当前状态没有这条边（状态没动），`Accepted` 表示已推进，
  `ActionFailedTerminated` 表示边上的动作（发请求/收尾）返回 false、状态已走 `(from, Failed)` 的
  err 边并跑过终态钩子，`ActionFailedNoTerminalEdge` 表示动作失败但该状态没有失败出口。
  调用方靠它区分「事件被忽略」和「这一步真失败了、已经收过尾」。
  状态间数据只走 `core::FlowContext` 的两个派生类（`OrderContext`/`CandidateContext`），
  实现类不再为了传值新增成员变量；跨状态共享的只有 `values` 与冻结的 `config`，
  流程身份归登录域、令牌归各自流程的凭据位。
- **订单与候补是两个互不认识的对象。** `OrderFlowController` 与 `CandidateFlowController`
  各自持有状态机、策略、上下文与轮次暂存；门面 `OrderFlowService` 只做命令分派与事实事件
  转译，不持有任何一轮的状态（`check_flow_strategy.py` 守着这条边界）。
  上下文按类型分开也意味着：订单动作拿不到候补的累积车次，候补动作拿不到订单的令牌；
  `config()` 读的是**本流程**冻结的那份快照，不再因为「另一条流程在跑」而改读别人的配置。
- **中间站查询只有一个执行者，传输层只有一个请求入口。** `MidTrainQuery` 对外只有
  `start(selection)` / `stop()` / `isComplete()`，共享的 `QueryProtocolState&` 由组合根
  显式注入，没有 owner 反向指针，也不把 `session()` / `protocolState()` 暴露出去。
  `HttpTransport` 只暴露 `send(HttpRequest, Handler)`：请求形态由 `HttpRequest` 值描述，
  重定向 / Referer / RTT / 响应分类分别交给 `RedirectReplayer` / `RefererPolicy` /
  `RttTracker` / `ReplyClassifier`（`tst_endpoints` 源码断言守住边界）。
- **运行状态只有一个来源：状态机。** `SessionData` 不再有 `runStatus`/`lastRunStatus`/
  `candidateRunStatus`/`lastRunSuccess` 这类手工副本（原先四处赋值互相覆盖，导致「已成功」判断
  和真实流程不同步）。要判断流程是否在跑用 `OrderFlowService::isBusy()`，判断是否已成功用
  `orderState()/candidateState()`；「是否处于抢票模式」仍看主窗口的 `grabTicketPbStatus`（那是
  UI 开关，不是流程状态）。终态（Succeeded/Failed）不会自己回到 Idle，停止任务时
  `stopTicketFlows()` 内部会先派发 `Cancelled` 再复位两个状态机。
- **core 不读全局单例**：`core::analysis` 需要的一切都从 `core::SelectionContext` 传入，
  其中包括冻结车次的 `QSet<TrainIdentifyKey>` 值快照；候选发现的席别只由
  `CandidateResult::discoveredSeatTypes` 返回。算法只返回结果，不回调界面、不写日志、
  不回写调用方上下文——同一份快照可以重放。`scripts/check_analysis_purity.py` 守着这条边界。
- **算法只给事实，措辞在 app 层**：`core::analysis` 产出的是结构化结果
  （`AnalysisResult`：车次、余票矩阵、席别分配、提交串、失败原因，外加一串
  `AnalysisEvent` 事实），不产出任何面向用户的中文句子。措辞集中在
  `app/presentation/analysismessages.cpp`（`analysisMessages` / `candidateMessages` /
  `midStationMessage`），由组合根 `app/main.cpp` 通过 `net::PresentationMessages` 注入 net 层。
  改一句提示文案不该动 core，core 也不该知道提示长什么样。
  `check_layers.py` 会拦下 core 里出现的中文字面量（协议取值除外）。
- **席别只有一张事实表**：`core::SeatTypeCatalog` 的一张表同时住着每个席别的
  余票字段、提交码、票价字母、价格档位，以及三种次序——表格列序 `displayRank`、
  **选择对话框次序 `selectRank`**、**价格次序 `priceRank`**。
  由它派生出三份名单：选择对话框的席别名单（`selectableSeatNames()`）、
  余票矩阵读的字段（`namedFields()`）、价格由低到高/由高到低的顺序
  （`priceOrderIndexes()` / `expensiveOrderIndexes()`，后者是前者的逆序）。
  这三份名单以前各写一份：选择界面硬编码 12 项且**漏了「软座」**（软座在表格与
  算法里都支持，用户却在界面上勾不到——漂移已经发生过一次），余票字段自建一份，
  价格顺序抄了三份。现在任何一份名单都只能由表派生。
  五个查询入口（`byField` / `byName` / `bySubmitCode` / `byPriceCode` /
  `byTicketIndex`）不逐行扫描这张表：字段与余票矩阵列用定长数组直取，名字、
  提交码、票价字母用一次性构建的 `QHash`。事实表只在建索引时遍历一次，
  `scripts/check_seat_lookup.py` 守着这条复杂度约定。
- **余票值只有一套语义**：`core::TicketCount` 把 12306 的“有/无/无数据”命名为
  `kPlenty` / `kSoldOut` / `kUnknown`，并提供 `isPlenty()` / `isSoldOut()` /
  `isUnknown()` / `hasTickets()`。矩阵与结果仍用 `int` 承载，便于聚合和跨层传递；
  但解析、候补判定、席别分配与界面文案都从这一个值对象取语义，不再各自硬编码。
  `kPlenty` 取 10000，是“有/充足”的哨兵值，不表示恰好 10000 张；`countTickets()`
  按各席别真实累加（售罄/无数据不计），两列“有”的总量高于一列“有”加一列 1 张，
  选车时才按这个总量挑最充足的车次。
- **协议码只在 core 定义**：票种的“学生票在非学生模式降级为成人票”走
  `core::effectivePassengerTypeCode()`；席别的“不支持码”“卧铺判定”“可在线选座名单”
  分别走 `SeatTypeCatalog::unsupportedCode()` / `isBerthSubmitCode()` /
  `reservableSubmitCodes()`，席别提交码本身始终是席别事实表的一列。
  提交格式化、候补生成、订单请求和选座界面都不许再写 `"3"` / `QChar('W')` 这类裸码；
  `scripts/check_type_codes.py` 守着这条边界（测试里保留字面量钉住协议）。
  `selectRank` 同时是**提交优先级**（对话框里的先后就是提交先后），改动它等于改策略。
- **运行时选择不进配置**：`GrabTicketSetting` 只放配置。「本轮选了谁、选了哪个席别」
  属于每轮的状态，由各自上下文冻结（`OrderContext::submitCommand` /
  `CandidateContext::selection`）。以前配置里挂着 `selectedPassenger` /
  `selectedDjPassenger` / `seatTypeCode` 三个字段，全仓从没写入过，
  `whatsSelect()` 却照着读——账号里有受让人时判断恒为 false，下单参数不反映真实选择。
  现在 `whatsSelect` 由本轮冻结的命令自己回答（`SubmitCommand::whatsSelect()`）。
- **车次规则只有一条解析路径**：`core::analysis::TrainSelector::resolveRule()` 是唯一的
  规则解析点（显式指定优先，否则按配置快照的四条优先级开关，全关时回落「余票充足优先」）。
  组合入口 `analyze()` 与单元入口共用它。旧实现里两个入口的前置判断分叉：
  同一个配置一个判「没选到」、一个回落到余票充足，两个结果。
- **四条车次规则共享一条候选过滤流水线**：`core::analysis::TrainCandidateFilter`
  收拢了「空行、冻结车次、未勾选、指定车次号」这几步前置判断；
  规则只负责在通过过滤的候选里排序。以前每条规则各抄一遍，抄漏一处就等于
  这条规则与别的规则行为不一致。
- **网络只从 net 层出去**：`net` 以下的代码不构造 `QNetworkAccessManager`，也不拼
  `QNetworkRequest`；`net` 以上的代码不直接发请求，只调 `NetworkExecutor::post()` 与各域接口的信号。
- **组合根不转发域方法**：需要驱动购票/候补流程的地方（主窗口、登录流程）只拿
  `IOrderFlowService *`（`main.cpp` 里从 `NetworkStack::orderFlowService()` 取一次），
  不要在组合根上再加一层同名转发方法。
- **日志只有一个出口：`core::LogBus`。** net 层与时间同步模块都调 `LogBus::post()`，
  界面只连一次 `LogBus::messageLogged` 到 `MainWindow::formatOutput`。新模块不要再声明自己的
  `logMessage` 信号，否则日志会散成多条通道、顺序和目的地都不可控。
- **表格里不塞控件。** 需要按钮、图标就自定义 delegate 用 `QStyle` 画（`IconDelegate` 画
  席别图标、`ButtonDelegate` 画“预订”按钮），数据放 model 的 role。表格会排序、会重置模型，
  藏在单元格里的 `QWidget` 不会跟着走，还得靠 `sender()` + property 反查行；delegate 拿到的
  是 `QModelIndex`，天然跟着数据走。整列的状态切换（比如抢票时禁用按钮）只改 delegate 上的
  一个标志位，不要遍历所有行。
- **用户在列表里的操作只由视图反馈，模型不反灌通知源。** `SelectionModel` 是选择的唯一真相，
  但"谁有权改视图"按变更来源分工：用户在车次/乘客/席别对话框里搬动条目时，`DoubleListWidget`
  自己 `takeItem/addItem` 的即时结果就是用户想要的最终状态；随后 `syncSelection()` 把右列
  keys 写回模型时，模型广播的 `selectionChanged` **必须跳过发起者自己**，否则等于拿刚从视图
  读出的同一份数据再按快照重画一遍——模型若做了任何规范化（去重/排序/过滤），用户会看到
  自己刚排好的列表被"无形的手"改掉，比不同步更迷惑。做法是发起者侧置位标记（当前是
  `TrainNoDialog::m_selfUpdating`，由 `syncSelection()` 用 `QScopedValueRollback` 在
  `setTrains()` 调用期间持有），`renderFromSnapshot()` 见到标记直接返回；不改成给
  `selectionChanged` 加 sender 参数或让模型记住 source——那会把"某个视图可以不一致"写进模型。
  **边界**：这条只豁免"用户操作 → 写模型"这一圈。外部来源改模型（查询结果灌入、
  `clearForNewQuery()`、抢票自动补车次）时标记不置位，对话框照常按快照重绘——用户没碰列表，
  视图不跟着变只会看到过期状态。这几个入口都不发视图计数信号，只靠模型广播驱动，所以
  "视图会发通知"不能替代反灌。
- **配置键只有一处声明。** 所有 QSettings 键都写在 `include/core/config/config_keys.h` 的
  `core::kXxx` 常量里，并且在 `configFields()`（`src/core/config/config_schema.cpp`）里声明
  类型与默认值；读写统一走 `core::ConfigStore`，不要直接 `QSettings::setValue(_("..."))`。
  未声明的键写入会被拒绝、读取会返回 fallback 并打 qWarning——拼错键名会立刻暴露，而不是
  静默读到默认值（历史上 `candidate_setting/prio_candidate` 读成了 `only_candidate` 就是这样
  藏住的）。默认值只写在 schema 里；只有「当天日期」这类随运行时刻变化的键例外，由调用方在
  读取时传 fallback。删除一个键时也要同时删三处（常量、schema、装载与写入点），
  否则会留下「有 schema 默认值、但从来没被读」的死键。
  类型转换集中在可单测的 `core::coerceConfigValue()`：bool 必须显式解析 QSettings 落盘的
  `"true"/"false"` 字符串。不能用 `QVariant::toBool()` 兜底——它对 `"false"` 也返回 true，
  会把关闭的设置读成开启；无法识别的串返回无效值，读取回落默认、写入直接拒绝。
  `scripts/check_config_coercion.py` 固定这条契约。
- **界面默认值不得硬写。** 控件的初值一律取自 `ConfigData`（它由 `loadFromStore()` 装好），
  不要 `sbTime->setValue(24)` 这类构造时硬写——那会把用户上次保存的值覆盖掉。出发时间过滤
  就是反例修复：`setting/departure_start_hour`、`setting/departure_end_hour` 两个键负责持久化，
  设置页只负责显示与写回。
- **终态清理只有一个出口：状态机的终态钩子。** `OrderFlow::setTerminalHandler()` /
  `CandidateFlow::setTerminalHandler()` 注册的清理函数在「进入 Failed 或 Cancelled」时被调用
  一次，负责停计时器、清 `candidateInfo`、记失败统计、复位 referer。reply 解析函数只返回
  `Failed` 事件，**不要**再在函数里手工清理：重复清理会让 `netStatInc` 翻倍，也会让「哪个
  函数忘了清」重新变成问题。已经处在终态时再来的 `Failed`（迟到的回调、取消后又补一个失败）
  不会再次触发；用户主动取消只清理、不计失败统计。
- **失败事实也只有一个出口：同一条终态钩子。** 钩子的签名带 `core::FailureCategory`，
  类别由失败判定处写进 `FlowContext`（`FlowController::recordFailure`），钩子读走它，
  控制器据此发一条 `IOrderFlowService::flowTerminated(FlowTermination)`。
  `FlowTermination` 带四件事：哪条流程（订单/候补）、失败还是取消、失败类别、给用户看的短说明。
  界面据此决定停不停抓票，不再靠解析失败文案。
  **不要**在 reply 解析函数里 `emit` 失败信号：以前失败散落在六处，其中两处发生在
  「决定要不要重试」之前，界面会先收到失败、流程却还在跑；候补侧更是完全没有对外通知，
  人证核验未通过、排队超过余票、重试预算耗尽都不告诉界面，界面于是继续抓票。
  取消不是失败：终态钩子在目标状态是 Cancelled 时一律报 `FailureCategory::None`。
- **候补的选择快照随这一轮冻结。** `CandidateContext::selection` 是本轮候补冻结下来的
  `GrabSelection`（乘车人、候补席别、候选车次），Begin/Resume 时从控制器上的待用输入冻结进来，
  流程期间只读这一份；`setPassengerNames`/`setCandidateSelection` 在流程活跃时拒绝改写。
  控制器成员上那份是「还没开始一轮时的待用值」，不是本轮的事实——
  界面在定时抢票的待触发窗口里改过乘车人，就会用新乘客配旧席别/旧车次。
  界面侧因此在**真正开始抓票那一刻**一次性投递乘车人、席别与车次（`GrabController::
  publishSelectionSnapshot`），保证三者来自同一份选择。
- **抢票是三态，不是布尔。** `app::GrabState` 有 `Idle`/`Pending`（定时抢票已排队）/
  `Grabbing`（正在刷票）三态。启动与停止各有幂等入口 `start()`/`stop()`，
  网络侧的成功/失效事件、维护避让定时器只调它们；界面入口 `toggle()` 只是
  「空闲就 start，否则就 stop」。
  **不要**让后台回调调 `toggle()`：旧实现里维护避让定时器直接调 `toggle()`，
  于是后台 tick 获得了「从停止翻成启动」的能力——第一次触发是停止，4 小时后再次触发就变成了启动。
  「停止」的意图也不要走 `toggle()`：主窗口的停止请求调的是幂等的 `stopGrab()`。
  **启动前不单独探测登录态**：登录态由 `LoginClient` 的 5 分钟保活定时器持续维护；即便
  登录失效，下单流程首步 `requestCheckUser`（`processCheckUserReply`）与候补首步
  `chechFace()` 都会 `reportSessionLost()` 并要求重新登录。因此 `GrabController` 不持有
  `ILoginService`、`getLoginConf()` 只在程序启动时调用一次，不再有 `WaitingLogin` 等待态
  与探测看门狗。`scripts/check_login_probe.py` 反向锁住这条边界。
- **配置装载只有一个入口。** `ConfigData::loadFromStore()`（`src/core/config/configdata.cpp`）
  在 `AppConfig` 构造时被调用一次，把 `ConfigStore` 里的键装进内存快照；界面构造控件时只
  负责把当前值显示出来并接好信号，不再「靠用户打开过设置页」来初始化字段。结构体字段的
  类内初始化器提供与 schema 一致的兜底值，所以即使新装用户从未打开设置页，抢票间隔、冻结
  时长、时间窗、邮件端口等也都是确定的默认值。新增配置项要同时改三处：`config_keys.h` 的
  常量、`config_schema.cpp` 的类型与默认值、`configdata.cpp` 的装载（以及保存端）。
- **传输层回调是 `std::function<void(QNetworkReply*)>`**：`post/get/get2/anyGet` 都收
  `HttpTransport::ReplyHandler`，一律直接传 lambda（旧式的成员函数指针重载已删除）。
- **net 契约只发事实，不发 UI 命令**：契约信号名里不得出现"请界面做某事"的
  措辞（`show*` / `hide*` 这类动作动词，也不再有 `*Requested`），载荷不得是
  `QVariantMap`。逐条清单与理由见第 4 节"net 契约"一节；
  `scripts/check_net_contract.py` 守着这条不变量。

## 6. 关键决策

1. **使用 qmake 子工程，不引入 CMake。** CI 已有 qmake 矩阵构建，换构建系统会同时失去本机与
   CI 的可验证性。拆出 `netlib` 让「协议/传输」与「界面」在**链接期**分属不同目标：corelib
   不链接任何子工程，netlib 只链接 corelib，applib 链接 netlib 与 corelib，app（`yuny`）
   只保留组合根并链接 applib、netlib 与 corelib。三个子工程共用
   `include/` 根，跨层 include 在编译期仍能解析——真正拦住它的是 `scripts/check_layers.py`
   静态门禁（含 `.pro` 的链接方向与 `lib/` 编译归属检查），不是预处理器。`lib/sm4` 与
   `lib/base64` 只在 corelib 编译一次，netlib 与 app 通过 corelib 取符号。
2. **组合根与线程调度已经分家，没有"网络门面"这个东西了。**
   `net::NetworkStack`（`include/net/networkstack.h`）只做组合根：按依赖顺序
   （状态 → 传输 → 查票 → 支撑 → 支付 → 登录 → 订单流 → 中间站）构造对象图、
   在 `wireDomainCollaboration()` 里用信号接好域间协作、「停定时器 → 取消在途请求 →
   删协议对象 → 销毁传输层」的 `shutdown()` 顺序，对外只给 `I*Service` 指针。
   `net::NetworkExecutor`（`include/net/transport/networkexecutor.h`）只做线程调度：
   `post()` 投递闭包、投递前 `AppConfig::publish()`、关停门闩。
   协议编排在 `LoginClient` / `QueryTicket` / `PayClient` / `SupportClient` / `OrderFlowService`，
   它们经 `net::EventClient` / `net::ProtocolClient` 只拿到「HTTP + 指标 + 日志」三样，
   彼此靠接口或注入的回调协作，不再有 `owner.` 反向指针。
   界面只依赖 `NetworkExecutor` + `NetMetrics` + 用到的几个 `I*Service`，
   `check_layers.py` 的 `UI_NET_ALLOWED` 就是这份清单。
3. **`OrderFlow`/`CandidateFlow` 状态机在 core，动作注册在 net。** 状态转移表在
   `include/core/orderflow/orderflow.h`/`src/core/orderflow/orderflow.cpp`，机器行为（动作失败
   怎么走、终态钩子什么时候跑、迟到的 `Failed` 怎么拒）由 `include/core/orderflow/flow_machine.h`
   的 `FlowMachine<State, Event, Context>` 模板统一实现；动作（真正的网络调用）由
   `OrderFlowController::configureMachine()` / `CandidateFlowController::configureMachine()`
   用 `setAction(from, event, to, action)` 注册；
   同一个 `to` 可有不同来源边（如 `CheckingOrder→Confirming` 是 `confirmSingle`，
   `CheckingQueue→Confirming` 是 `confirmSingleForQueue`），因此动作挂边而非挂状态。
   支付流程用同一个 `FlowMachine` 模板：`core/payflow/payflow.h` 固定普通订单、候补、
   订单/候补成功后的直接唤起四条入口与合流后的「等公网 IP → 收银台」尾段；`PayClient`
   的回包只把结果派成事件，下一步请求全挂在边的动作上，失败与 Referer 清理只在终态钩子
   做一次。`scripts/check_pay_flow.py` 守着「回包不直接发请求」这条边界。
   公网 IP 在登录成功后由 `NetworkStack` 触发 `PayClient::warmPublicIp()` 经 STUN 预热一次；
   此后 `requestPublicIp()` 在 `kPublicIpCacheTtlMs`（30 分钟）内直接复用 `m_warmPublicIp`，
   不再为每笔支付重跑 STUN。判定是纯函数 `core::payflow::publicIpCacheFresh()`（IP 非空、
   时间戳有效、now 不早于取到时刻且未超 TTL），缓存命中只填 `publicIp`/`ipCompleted`
   锁存，绝不在状态机动作里同步 `advance(IpReady)`（会重入；推进仍由 payForm 回包的补发逻辑负责）。
   `scripts/check_public_ip_cache.py` 守着这条短路契约。
4. **`Analysis` 去 UI 化。** 原先 `src/analysis.cpp` 里 `extern MainWindow *w` 直接操作界面与
   全局配置；现在输入是纯值的 `core::SelectionContext`（席别、已选车次、乘客、配置快照、
   冻结车次集合），调用点只剩主窗口、中间站窗口与订单流程实现。
5. **`lib/` 归 app。** 内置的 ntp/dns/smtp 等库被就地改造成依赖 `mainwindow.h` 与
   界面对象（例如 `lib/ntp/src/ntp.cpp` 调 `w->formatOutput`），不能进 core；
   其中 `base64`/`sm4` 被 net 层使用，但由 app 一起编译链接即可。
6. **共享数据层在 `core/data/`。** 配置、会话、车站缓存原先在 `include/app/data/`，
   但 net 层的 `SessionData`/`AppConfig` 依赖它，只能下沉到 core；`check_layers.py` 对
   `core/data` 放宽了 `AppConfig` 标识符检查（定义处），其它 core 文件仍禁止。
7. **配置读写走 schema，而不是散落的字符串键。** 原先 76 个键分散在 6 个对话框/主窗口的
   `QSettings` 调用里，键名靠手写、默认值写在各调用点、类型靠 `.value<T>()` 各自转换，
   拼错键也不会报错（`candidate_setting/prio_candidate` 曾被读成 `only_candidate`）。
   现在键在 `config_keys.h`、类型与默认值在 `configFields()`，`ConfigStore` 负责默认值回落、
   类型校验与未声明键拒绝，`tests/config` 守住这条约定。

## 7. 已知债务

- F33/F34/F25（组合根注记）：`NetworkStack` 裸指针只在 `main.cpp` 的单一删除点释放，
  GUI 侧捕获的是域接口视图，所有投递都排在 `delete mainWindow` 之前；app/net 两处
  single-flight 是刻意的分层防御（前者决定是否发起、后者决定是否执行）；退出期
  `SecretStore::waitForPending()` 与 `AppConfig::commitNow()` 顺序不可交换，前者归还
  busy 许可，后者才做整份写盘。
- 更新链：`include/version.h` 的清单地址已改为 **HTTPS + 固定域名**，不再有明文 HTTP
  端点或"允许明文"例外；下载主机白名单、强制摘要匹配、"无摘要也放行"分支已删除、
  版本回滚保护都已就位（fail-closed）。`UPDATE_CHECK_ENABLED` 目前为 0，因为更新服务
  尚未部署，客户端不发无谓请求。剩下的唯一缺口是**清单签名**：需要服务端对清单签名后
  客户端才能校验收信任根；客户端侧校验点已预留，待服务端配合接入。
- 登录密码的本地存储已交给**操作系统安全存储**（见 `app::SecretStore` / `app::SecretBackend`）：
  Windows DPAPI、macOS Keychain、Linux libsecret，落盘串带 `dpapi:v2:` / `keychain:v1:` /
  `libsecret:v1:` 前缀；找不到任何后端时 protect() 失败，绝不退回明文或内置密钥。
  旧格式（`dpapi:v1:`、无前缀纯 SM4）仍能读出并在下次保存时自动升级。这里的 SM4
  （`SM4_KEY_SECRET`，12306 协议内置公开密钥）只用于**本地登录端点**与旧格式迁移；
  浏览器实际加载的 `login_kf_js.js` 在统一认证分支把密码原文 POST 到
  `/passport/web/login`（HTTPS），C++ 已按同一契约分流，`scripts/check_login_flow.py`
  防止包装再漏进 UAM 链路。
- `ConfigData` 仍是启动/保存时从 `ConfigStore` 拷贝出来的内存快照，界面各处直接改它的字段，
  只有保存时才写回；也就是说「内存里的配置」与「落盘的配置」仍可能短暂不一致。跨线程那一半
  已经收口（网络线程只读 `AppConfig::snapshot()` 发布的不可变快照，见第 4 节），剩下的
  「界面内单一数据源」需要让界面绑定到可以发信号的配置对象，改动面较大，暂缓。
- `AppConfig` 仍是全局单例，但只出现在组合根：`main.cpp` 创建并
  `publish()`，`MainWindow` 构造时取一次 `m_config`，之后通过构造参数交给
  `SettingDialog`/`TrainNoDialog`/`SeatTypeDialog`/`PassengerDialog`/`LoginDialog`/
  `SellTimeQueryDialog`、`SelectionPanel` 与 `SessionFlow`（`MainWindow` 自己也从构造函数
  拿 `ConfigData *`）。  `src/app` 里 `AppConfig::instance()` 仍出现在组合根 `appruntime.cpp`（66/87/93/106/226，
  发布/快照/ensureFresh/构造 ConfigData/提交），`ConfigService::setStationCodes()` 也经
  `AppConfig::instance().data()` 同步派生站码（`config_service.cpp:104`）；
  单例尚未完全收敛到 `main.cpp`。彻底去掉单例需要引入配置服务定位器，暂缓。
- ~~`OrderFlowImpl`/`QueryTicket` 由 `NetHelper` 持有与构造~~：已解决。两者都由
  `net::NetworkStack` 按依赖顺序构造，域类之间只通过 `ILoginService`/`IQueryService`/
  `IPayService` 与注入的回调协作。
- 界面层已不再 include 任何 net 实现头：订单流、支撑域、支付域、登录域、查票域都只经
  `I*Service` 接口（`check_layers.py` 的 `ui` 禁忌就是这五个实现头的清单）。net 内的
  互相调用（`MidStation` 调 `QueryTicket`、登录成功后拉乘车人与余票）保持不变。
- `src/core/protocol/request_params.cpp` 的 `%1=%2&` 拼接没有统一做 percent-encoding；不少调用点
  自己先 `toPercentEncoding()` 了（`leftTicketStr` 等），统一编码会二次编码，所以暂时保持
  现状。用户名/消息里含 `&`、`+` 时仍可能构造出错误请求。
- ~~`InputCompleterData` 的值语义赋值与每实例 3 张 65536 项固定数组~~：已解决。
  站名/全拼/简拼三份 key 在 `app::StationCompletionIndex`（`app/presentation`）里排序并共享，
  前缀查询走 `lower_bound`，结果去重且限长；`InputCompleter` 禁用拷贝/移动，
  使用 `UnfilteredPopupCompletion`，重算入口只有 `update()`。输入法预编辑经
  `preeditString` 喂入，普通编辑经 `textEdited` 喂入；旧的按字节计数回退栈已删除。
  候选项现在是一等结构 `StationCompletionCandidate{display, name, weight}`：排序第一关键字是
  `weight`，由内置热门站表（`station_hot_weights.cpp`，分四档）与用户使用次数加成共同得出；
  同权重时按简拼、全拼、站名来源顺序稳定排序，再按 key 保证确定性。`InputCompleter` 选中候选
  后经 `stationActivated` 上报站名，`QueryPanel::recordStationUsage()` 写入
  `StationUsageStore`（独立 QSettings 表，不进 `ConfigData` 绑定表）并调用 `applyUsage()`
  就地刷新权重，不重建 key 排序。`scripts/check_completer.py` 守住这些不变量，
  `tests/app/completer` 覆盖纯索引、权重与持久化逻辑。
- 站名→三字码的解析必须区分"目录未就绪"与"站名不存在"：车站目录经网络异步到达，
  而 `restoreQueryConditionUi()` 会在启动时先把配置里的站名回填进输入框。若此时
  `editingFinished` 先于目录到达触发，空 `codeByName` 查不到合法站名（如"广州北"），
  旧实现会误报"未找到站点代码"。现在 `core::resolveStationCode()` 一次给出
  `DirectoryNotReady` / `Found` / `Missing` 三态，`QueryPanel` 的出发站、到达站与交换
  三个入口都先判目录未就绪：只落盘站名并记一条不同的诊断，等目录到达后由
  `installCompleters()` 补齐三字码；只有目录已加载且确实无此站名才报输入错误。
  `scripts/check_log_diagnostics.py` 固定这一契约，`tests/core/description` 覆盖三态。
- Qt 控件的布局所有权必须单一：2026-12-05 的 `0xc0000374` 堆损坏根因是
  `MultiAreaLabel` 把值成员 `QGridLayout` 经 `layout()` 暴露，支付设置页再用
  `addLayout()` 把它交给 Qt 布局树；布局析构时 `deleteAll()` 对内嵌地址调用
  `operator delete`，Debug CRT 的 `CrtIsValidHeapPointer` 校验失败。现在布局由
  `new QGridLayout(this)` 堆分配并经 `setLayout()` 归本 widget 所有，格子 label
  挂同一父树、析构不再手动 `delete`，支付设置页改用 `addWidget(mlabel)`；
  `show()/hide()` 显式调用 `QWidget` 基类版本以隐藏整块布局项。
  `scripts/check_widget_ownership.py` 固定这些不变量，防止值成员布局回潮。
- 余票查询的 Cookie 三态与"登录态下的匿名查询"：历史上 `get2` 走第二个
  `QNetworkAccessManager`（`nam2` + 独立 `cookieJar2`），查询的 `JSESSIONID` 在那个独立
  会话里闭环；`39e2fff` 重构删掉 `nam2`，改为单一 `QNAM` + `CookieAPI`（见「单一会话」），
  查询与登录从此共享同一 `CookieJar`。但 `HttpRequest::query()`（原 `get2`）仍设
  `anonymous=true`，`NetworkAdapter::applyAnonymity()` 把 `CookieLoadControlAttribute`
  切到 `Manual`，查询请求因此丢掉 `JSESSIONID`，被 302 到
  `www.12306.cn/mormhweb/logFiles/error.html`（正文"网络可能存在问题，请您重试一下"），
  `parseJson()` 据此报"12306响应异常，可能此设备已暂时被限制访问"——看似设备限流，
  实为请求缺会话 Cookie。
  - 现在用请求级 `net::http::CookieScope{Full,Session,None}` 取代 `bool anonymous`，
    不再恢复第二个 QNAM：`Full` 带 Jar 里全部 Cookie（普通请求与默认查询）；
    `Session` 只带匿名会话的 `JSESSIONID`，过滤 `tk`/`uamtk` 等登录态；`None` 一条不带
    （公网 IP、升级包、支付网关探测）。`Session`/`None` 的 Cookie 隔离必须**双向封死**：
    `CookieLoadControlAttribute=Manual` 关掉 QNAM 自动补 Cookie，`CookieSaveControlAttribute=Manual`
    阻止回包 `Set-Cookie` 写回共享 Jar。只封"出"不封"进"时，匿名查询回包换发的
    `JSESSIONID` 会覆盖登录态值，下单就带上错误会话——这正是旧版 `nam2` 独立 Jar
    天然避免、合并 Jar 后必须显式补上的一环。两个属性都只作用于各自的请求，
    `Full` 保持默认 `Automatic` 正常读写 Jar；Session 再由 `setHeaders()` 手动拼
    Cookie 头——`Manual` 只拦截 QNAM 自动行为，不影响显式 Cookie 头。
  - **两种模式的 `JSESSIONID` 必须是两个不同的值**：12306 登录成功后会换发
    `JSESSIONID`（session fixation 防护），Jar 合并后新值直接覆盖匿名值，若 Session
    仍从 `cookiesForUrl()` 取，拿到的就是登录态会话，服务器照样能关联登录身份——
    这不是真正的匿名查询。因此 `CookieAPI` 持有一份独立的匿名会话快照
    （`captureAnonymousSession()` / `anonymousSessionId()` / `clearAnonymousSession()`，
    纯内存、不进 `allCookies()`、不落盘）：
    - 启动时 `/resources/login.html`（`initLoginCookieReply()`）在匿名阶段捕获当前
      `JSESSIONID`；Jar 里已有 `tk`/`uamtk` 时拒绝捕获，避免把登录态值当匿名快照。
      四个登录入口（BeginConf/Password/Sms/Qr）动作里兜底捕获；`loginStateLost` 时清空。
      这套捕获只适用于「Jar 确实无登录 Cookie 的匿名阶段」：记住登录重启时 Cookie
      文件已恢复 `tk`/`uamtk`，捕获必然失败，且它不读回包，不能当引导入口。
    - R1-B5.3：组合根按 `query_ticket/anonymous_query` 配置在启动 post 中投递一次
      `NetworkStack::establishAnonymousSession(bool)`；设置页从关切到开时也投递一次。
      `HttpTransport` 内部复核两个前提（开启 + 快照为空）并 single-flight，通过
      `HttpRequest::anonymousSessionBootstrap()` 以零 Cookie（None）访问
      `LEFTTICKETINIT`，从原始 `Set-Cookie` 读匿名 `JSESSIONID` 写入内存快照；
      失败只记诊断、不循环重试。它是查询侧唯一允许用 `None` 访问该端点的路径，
      `initLoginCookie()` 的默认 Full 请求不得复用。引导不读写共享 Jar。
    - `setHeaders()` 的 Session 分支只用快照手动拼 `JSESSIONID=`；快照为空时
      **失败关闭**（不拼 Cookie 头、不回退 Jar 值），避免把登录会话当匿名查询。
      日志区分「未捕获」「引导失败」「网络错误」。Full 始终用 Jar 里的值。
    - 匿名查询回包刷新快照时，若新值等于 Jar 的登录 `JSESSIONID`，或 Jar 仍有
      `tk`/`uamtk` 且值未变化，一律拒绝，避免服务端回显造成「假恢复」。
    这样 manager 与 CookieJar 仍只有一套，隔离下沉到请求级 + 一份内存快照。
    - 匿名查询回包若换发 `JSESSIONID`，`NetworkAdapter::finish()` 只对 Session
      scope 从响应头读出新值，经 `setAnonymousSessionId()` 刷新内存快照；它不进
      Jar、不落盘，等价于旧版 `cookieJar2` 收下匿名会话、主 Jar 保留登录态的效果。
      `Full` 与 `None` 回包都不触发刷新，避免登录换发值或探测回包污染匿名快照。
  - 用户设置 `query_ticket/anonymous_query`（默认 false）经 `queryCookieScope()` 映射：
    true → `Session`（匿名查询，登录后不带登录信息）、false → `Full`。绝不映射到
    `None`——丢掉 `JSESSIONID` 会直接回到 error.html。一般设置页提供「匿名余票查询」
    勾选框；三个查询调用点（主查询、沿途站、候补跨日期）都按快照里的配置传 scope，
    `AppConfig` 的去抖快照让设置变更在下次查询生效，无需重建网络栈。
  - `JSESSIONID` 是容器会话标识而非登录态，未登录时由 `leftTicket/init`、`login/conf`
    下发，登录后同样要带。`tests/net` 的 `queryRequestCarriesSessionCookie()` 与
    `sessionScopeFiltersLoginCookies()` 用真实 QNAM + 本地 server 卡住三态行为，后者
    刻意让匿名值 `ANON1` 与登录换发值 `LOGIN9` 不同，断言 Session 带前者、Full 带后者；
    `sessionReplyDoesNotPolluteLoginJar()` 再让匿名回包换发 `ANON2`，断言 Jar 里的
    `LOGIN9 + tk` 未被污染、快照刷新为 `ANON2`——这条卡住 Save=Manual 与快照刷新闭环。
    `scripts/check_query_cookie.py` 防止 scope 映射回退、任一方 Manual 被删、匿名快照
    被绕过、匿名工厂被误改或设置链路断裂。
- `extern MainWindow *w` 已从 5 个对话框与 `sysutil` 中移除：选中摘要改成
  `selectedTipsChanged` / `seatSelectionChanged` 信号由主窗口连接，设置页日志走 `LogBus`，
  对时走 `timeSyncRequested`，系统时间工具改为注入 `core::LogBus *`。
  乘车人/席别/车次的当前选择已收敛到 `app::SelectionModel`：对话框在列表变化时写入模型，
  主窗口、选车算法与网络快照都只读它，`getSelectedPassenger()` 一类的反向查询与
  `syncSelectedPassengerSnapshot()` 均已删除。残留：`selected*TipsLabel` 仍是 `MainWindow`
  的 public 成员。
- `MainWindow` 仍是 god class：查询栏、表格、抢票控制都还挂在它身上。拆分按
  「先叶子后中心」推进：第一批已拆出日志区（`app::LogDock`）与状态栏区
  （`app::StatusBarPanel`），第二批拆出选择区（`app::SelectionPanel`，四个对话框、
  四个 tips 标签与 `SelectionModel` 归它所有），主窗口保留同名委托方法以稳定调用点；
  第三批把表格行的数据翻译下沉为 `core::TrainRowBuilder`、Qt 角色写入收进
  `app::TrainTableWidget`；第四批把查询条件行（出发站/到达站/换站/日期/查询/票价切换）
  与站名解析、条件写回配置收进 `app::QueryPanel`；第五批把抓票状态机（定时抢票、
  四种刷票模式的轮询间隔、维护窗口避让）与提示音播放收进 `app::GrabController` /
  `app::MusicController`，主窗口只保留按钮与“状态变化后怎么显示”的接线。
  第六批把查询结果的解析、抢票分析、提交草稿拼装、经停补查收进 `app::QueryPresenter`
  （`include/app/presentation/querypresenter.h`），窗口只接收 `rowsReady()` / `clearRowsRequested()`
  / `logMessage()`；它不碰控件，抢票状态、选中项与 `SelectionContext` 都由回调注入。
  第七批把 `connectNetEvents()` 里与单个组件强相关的连接下沉给组件自己：
  `LoginDialog::wireNetEvents()`（二维码/短信/账号密码各页切换、登录提示、消息框）、
  `SellTimeQueryDialog::wireNetEvents()`（起售时间/缓存起售时间/临客）、
  `SettingDialog::wireServiceEvents()`（邮件、微信通知状态回执）、
  `UpgradeManager::wireNetEvents()`（升级包下载进度）、`LogDock::wireLogBus()`（日志总线）。
  主窗口的连接由 45 条降到 20 条，只保留跨组件编排：登录成功/失效后的界面切换、查询结果、
  选中项快照、支付页打开、冻结车次等。
  第八批把表格视图收进 `app::TrainTableController`（`include/app/presentation/traintablecontroller.h`）：
  `QTableView`/`QStandardItemModel`、备注按钮代理、右键菜单、余票/票价切换、增开列车时间判定
  都在控制器里，主窗口只把 `view()` 放进布局，`MainWindow` 降到 875 行。第十批把版本更新
  （`app::UpdateFlow`）、停靠站查询（`app::StopStationFlow`）与登录态（`app::SessionFlow`）
  各自收进一个流程对象：登录页改为 `SessionFlow` 持有，`UpgradeManager` 不再挂在主窗口上；
  `MainWindow` 到 649 行。第十一批把查询结果从 `QVariantMap` 换成协议类型：
  `core::TicketQueryResult`（`include/core/protocol/ticketqueryresult.h`）只有 `stationMap`
  （`core::StationCodeMap`，三字码 → 站名）与 `trains`（`TrainInfoParser` 按 `ETRAININFOMAX`
  解析好的行）两个字段，解析在 net 层 `QueryTicket` 收到响应时做一次；
  `ticketQueryResultReceived` 发这个结构，`QueryPresenter`、`MainWindow::updateTableView`、
  `TrainRowBuilder`、`Analysis` 全部改用 `core::StationCodeMap`，界面侧不再出现
  `"map"`/`"result"` 字符串键。`QueryTicket` 构造函数注册了该结构的元类型，跨线程排队连接
  不会静默丢结果。第十二批把「查询结果渲染」整段搬进表格控制器：
  `app::TrainTableController::present(const core::TicketQueryResult&)` 负责过滤条件组装
  （出行时段、车型显隐、票价/余票模式、抢票中跳过耗时统计）、调 `TrainRowBuilder`、
  写表格、同步「已选车次」并发出 `logMessage()` 汇总；车型显隐与抢票状态由主窗口用
  `setShowTypesProvider()` / `setGrabActiveChecker()` 注入，控制器不认识设置页或抓票控制器。
  `MainWindow::updateTableView` 与 47 行渲染逻辑一起删除，主窗口只留一条
  「`rowsReady` → `present()`」的延迟调度。`MainWindow` 到 609 行（第十二批当时的历史值，
  非当前快照；量化现状见 `docs/PROJECT_STATUS.md`）。
  第十二批之后，界面与订单/候补的耦合再收一层：新增 `IOrderFlowService`
  （`include/net/contracts/iorderflowservice.h`），只暴露界面真正驱动的 11 个入口
  （选人/选席快照、启动、停止、状态查询），`OrderFlowService` 实现它，
  `NetworkStack::orderFlowService()` 返回接口指针；app 侧 4 个文件改 include 接口头，
  `check_layers.py` 也新增「ui 不得 include `net/orderflow/orderflowimpl.h`」的规则。
  剩余的是窗口/菜单编排本身、其余域的门禁与协议类型化。
- `lib/` 仍编在 app 工程里、没有独立的 qmake 目标；`lib/ntp` 已改为发信号/写 `LogBus`，
  不再 include `mainwindow.h`，`lib/dns`、`lib/smtp` 的 UI 依赖尚未清理。

## 8. 历史

- `pre-layering-baseline`：分层改造前的基线。
- 之后依次完成：缺陷修复与 MinGW 可编译、按真实依赖重排目录、车次描述统一、
  主窗口状态成员化、`Analysis` 去 UI/单例、corelib/app/tests 拆分、
  状态机事件化（`OrderEvent`/`CandidateEvent` + `FlowContext`）、
  `core/data` 下沉与 netlib 拆分（`corelib ← netlib ← app`）、
  `orderflowimpl` 按职责拆成四个文件、日志统一到 `core::LogBus`、
  主窗口单例收敛为成员、补齐 `ReqParam`/`FlowContext` 单测与 `common.pri` 告警门槛、
  配置读写改为 `config_keys.h` + `configFields()` + `ConfigStore` 的 schema 模式
  （76 个键、171 处调用点、新增 `tests/config`）、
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

第三轮补上「谁来消费返回值」这一环：

- `dispatch()` 加 `[[nodiscard]]`，`OrderFlowImpl::applyOrderEvent()`/`applyCandidateEvent()`
  是唯一收口点，经 `reportDispatchResult()` 把 `Rejected`（迟到的回调、界面重复触发）和
  `ActionFailed` 写进 `core::LogBus`；事件为 `None` 时不记日志，因为「本步不推进状态」是正常
  返回，不是错误。
- 此前 25 处调用（`orderflow_replies.cpp` 16、`orderflow_requests.cpp` 3、
  `orderflowimpl.cpp` 6）全部丢弃返回值，被拒绝的事件只剩 core 里一条 `qWarning`，
  界面上完全看不见。`tests/core/orderflow/tst_orderflow.cpp` 里两处「迟到的 Failed 不应重复清理」也从
  丢弃返回值改成断言 `Rejected`，正好锁住这条语义。

代码审查第二轮（H1-H6 / M1-M6）：

- **H1**：`startOrStopGrabTicket()` 不再在切换开关前调用 `resetFlows()`。那会让状态先回到
  Idle，随后 `stopTicketFlows()` 看到 `isActive() == false` 不派发 `Cancelled`，取消路径的终态
  钩子永远不跑（`candidateInfo.diffDateTrain` 不清，下一轮候补会走 `Resume` 分支卡住）。
  现在只在停止路径里复位：先 `Cancelled`，再 `resetFlows()`。
- **H2**：`checkReplyOk()` 处理 301/302 时复制原请求头（跳过 Cookie/Host/Content-Length/
  Connection）重发，并直接 `return -1`，不再把 3xx 的 body 当业务 JSON 解析；原来同一个 handler
  会收到两次回调（一次 3xx、一次重发结果），业务层会重复处理。
- **H3**：出发时间过滤补 `setting/departure_start_hour` / `setting/departure_end_hour` 两个键，
  `ConfigData::loadFromStore()` 装载（带 0..23 / start+1..24 的夹取），设置页初值取自
  `ConfigData` 并在 `valueChanged` 里写回，不再构造时硬写 24。
- **H4**：清掉三个死键：`email_notify/sender_domain`（无对应字段，发件地址另由 `sender_mail`
  持久化）、`train/prefer_def`（界面单选状态，业务读 `preferGPrio/preferDPrio`）、
  `grab_setting/grab_short_long` 与 `grab_setting/grab_long`（对应界面已下掉）。
- **H5**：`setAction()` 拒绝给「没有 Failed 边、又不是终态」的状态挂动作，`enter()` 在
  `targetOf(from, Failed) == from` 时只打 qWarning 并返回 `ActionFailed`，不再假装状态变了。
- **H6**：`candidateEntry()` 的白名单补上 `CandidateFlowCancelled`（状态机里 Cancelled→Begin/
  Resume 是合法边，白名单不能比状态机更严）；`dInfo.train[0].seatType` 的判断改成
  `std::any_of` 遍历全部车次；`chechFace()` 改为遍历所有车次/席别拼 `secretList`。
- **M1**：表格的 `QStandardItemModel`、`IconDelegate`、`ButtonDelegate` 都以 `tableView` 为父，
  析构只 `delete tableView`，不再手工 `delete tableView->itemDelegate()`。
- **M2**：订单/候补两个轮询计时器的所有删除点收敛到
  `stopAndDeleteOrderTimer()` / `stopAndDeleteCandidateTimer()`。
- **M5**：net 层里 `emit logMessage(...)` 的 `emit` 前缀全部去掉（`logMessage` 是普通方法，
  `emit` 是空宏，留着会误导人以为可以 connect）；`Cdn::logMessage` 是真信号，保留。
- **M6**：删掉主窗口里从未使用的 `m_appConfig` 成员。
- 新增测试：`loaderCoversEverySchemaKey()`（schema 完整性，见「测试」一节）、
  `setActionRejectsStateWithoutFailedEdge()`、`tests/endpoints`（端点常量与重定向上限的源码级断言）。
- 9 个 `.pro` 的 `CONFIG += c++11` 统一改为 `c++17`；三个工作流的发布/打包步骤修复
  （`windeloyqt` 拼写、`$env:VERSION` 不展开、缺少 `permissions: contents: write`、
  引用不存在的 `yy.yuny.desktop`、重复的 `create_release`、`QMAKE_EXTRA_CONF` 不是 qmake 参数、
  Qt 版本不一致），并用 PyYAML 校验过三个 YAML 仍可解析。

UI 去外部耦合与配置线程边界（本轮）：

- 配置跨线程：`AppConfig` 增加不可变快照（`snapshot()` / `publish()`），
  网络线程只读快照，界面写入在 `NetworkExecutor::post()` 入队时冻结，详情见「线程模型」。
  后续去掉了返回引用的 `snapshotRef()`：它每次调用都换掉线程本地缓存，同一表达式
  调两次就可能在两次调用之间把上一份快照析构掉（`orderflow_replies.cpp` 的额外候补
  日期比较正是这种写法），现在一律由调用方持一份 `ConfigSnapshot`。
- 线程边界收尾：`core::LogBus` 改由界面线程持有，`HttpTransport` 只存引用；`main.cpp`
  的 `netContext` 改为网络线程内构造/析构；`isActive()` 改为单次 `load()`；
  `QVector<PassengerInfo>` 的元类型注册移进 `QueryTicket` 构造函数。
  网络线程不再写配置：候补截止时间回填改为 `OrderFlowImpl` 内的运行期覆盖，登录账号
  不再回写 `account`。
- 状态机返回值：`dispatch()` 标 `[[nodiscard]]`，`OrderFlowImpl` 的两个 `apply*Event()`
  是唯一收口点，`Rejected` / `ActionFailed` 现在都会进日志。
- 新增 `tests/analysis`（42 个用例，覆盖选车、余票、席别优先级、学生票、冻结车次、
  候补分支），测试套数由六套变七套。
- 界面层去除 `extern MainWindow *w`：三个列表对话框改发 `selectedTipsChanged`，
  `SeatDialog` 只报 `seatSelectionChanged` 并暴露 `selectedSeatCount()`，座位标签由
  `MainWindow::refreshSeatTips()` 合成（顺带修好乘客数变化不刷新座位标签）；设置页日志
  走 `LogBus`、对时走 `timeSyncRequested`；`SysUtil::setSysTime` 注入 `core::LogBus *`。

选择模型抽取：

- 新增 `app::SelectionModel`（`include/app/state/selectionmodel.h`、`src/app/state/selectionmodel.cpp`），
  持有乘客、席别、车次列表与车次集合；setter 内容不变时直接返回，不发信号。
- 三个列表对话框改为在 `syncSelection()` 里写入模型，删除 `getSelectedPassenger()` /
  `getSelectedSeatType()` / `getSelectedTrainList()` / `getSelectedTrainSet()` 与它们的成员缓存。
- `MainWindow` 改为 `SelectionModel` 的唯一读取方，`buildSelectionContext()` 与抢票/经停/提交
  前的取值全部换成模型 getter；原 `syncSelectedPassengerSnapshot()` 换成
  `pushSelectedPassengersToNet()`，用 `QTimer::singleShot(0)` 合并同一事件循环内的多次变化，
  避免登录刷新时逐条 post。

FlowContext 键常量化与 P2 清理：

- `include/core/orderflow/flow_context.h` 新增 `app::flowkeys` 命名空间，
  `candidateDate` / `reserve_no` / `token` 三个键集中为 `inline constexpr char[]`；
  `orderflowimpl.cpp`、`orderflow_requests.cpp` 与 `tests/core/orderflow/tst_orderflow.cpp` 不再写字面量，
  拼错键名从「运行时静默拿到空 QVariant」变成编译期报错。
- `RequestParams` 删掉 `finish()`/`get()` 的中间态：`toString()`/`toUtf8()` 一次成型
  （不带尾随 `&`）。**编码在 `put()` 收口**：`put(key, QString)` 由构建器做百分号编码
  （站名里的 `&`/`=`/空格 不再破坏表单体），`put(key, Encoded)` 原样输出，只用于调用方
  已编码的值和 `passengerTicketStr`/`secretList`/`plans` 这类含 `,` `_` `#` `|` 分隔符的
  结构串。`tst_request_params.cpp` 覆盖「普通值被编码」「保留字符被转义」「已编码值不被
  二次编码」「结构串分隔符原样输出」「重复序列化不修改参数表」等 12 个用例。
- 删除 `ConfigData::isTimeInRange()`（与 `core::timeInRange()` 重复且无调用方）；
  `MainWindow::readSettings()` 改名 `restoreQueryConditionUi()`，只回填控件、解析站名三字码
  与校验日期，不再重读一遍 `ConfigStore`（`ConfigData::loadFromStore()` 已装载）。
- `Analysis` 的余票矩阵改成只读：`trainSelectSeatType` 在本地 `budget` 上扣减，
  同一份解析结果重复调用得到相同答案（旧实现直接改 `trainTicketInfo[...] -= take`，
  第二次调用会选到别的席别）；`ensureTicketInfo()` 在每个公开入口隐式完成初始化，
  调用方/测试不再需要记得先调 `initTrainTicketInfo()`，`trainNoIdx` 同时加了上下界检查。
- `TrainFilter::showTypes`（256 长 `QVector<bool>`）换成 `core::TrainTypeFilter`：
  空集合 = 全部显示。旧实现空向量时 `typeShown()` 恒为 false，设置页尚未构造
  （provider 返回空向量）会把表格过滤成空表——把"界面未初始化"变成业务结果。
  `grabMode`/`flowBusy` 两个界面瞬时状态暂时保留并在头注释里标注为已知债务。
- 新增 `app::SecretStore`（`include/app/platform/secret_store.h`）：本地密码/邮箱授权码不再只做
  "公开密钥 SM4"，写入时在 SM4 之上再套 Windows DPAPI（绑定当前用户，需链接 `crypt32`），
  落盘格式 `dpapi:v1:<base64>`；旧的无前缀 SM4 格式仍可读，下次保存自动升级。
  读取失败（换用户/换机器）按"没有保存过"处理，不吐乱码。
- 取消"记住密码"/"记住授权码"时立刻 `ConfigStore::remove()` 删掉已落盘的密文
  （旧实现只把布尔值改成 false，密文一直留在 QSettings 里）。
- `src/net/networkAdapter.cpp` → `transport/networkadapter.cpp`（同层其它文件都是全小写）；
  新增 `.clang-format`（Allman、4 空格、120 列、指针靠类型）与 `.clang-tidy`
  （只开 bugprone/performance/modernize/analyzer 等不会与现有风格冲突的检查）。
- 新增 `scripts/check_headers.py`：core 不得写 `namespace app`、`core/domain` 不得
  include QtWidgets/QtNetwork、net 不得 include QtWidgets。`REFACTOR_PLAN.md` 增加
  进度表（批次 → 状态 → 提交），并明确记录"本机无 C++ 工具链、未编译未跑测试"。
- 文档与守卫同步：README 徽章 C++-11 → C++-17；`app.pro` 头注释改为链接 `netlib`；
  `orderflowimpl.h` / `queryticket.h` 的 include guard 前缀 `CORE_` → `NET_`。

界面组件化（第一批：LogDock / StatusBarPanel）：

- 新增 `app::LogDock`（`include/app/views/widgets/logdock.h`）：运行日志、历史提交窗口、时延曲线
  归它所有；`MainWindow::formatOutput()` / `formatWithColorOutput()` 变成一行委托，
  「抢票期间同时写历史」用注入的谓词判断，LogDock 不再认识购票流程。
  过滤、搜索、清空、历史提交工具条也由 LogDock 自己创建；`QDockWidget::setWidget()`
  直接持有它，不再外包 `logContainer`，`widget()` 的类型就是 `LogDock`。
- 新增 `app::StatusBarPanel`：登录按钮、下一轮请求进度、网络质量图标与档位缓存
  归它所有；按钮只发 `loginRequested` / `logoutRequested`，登录还是注销由主窗口决定。
  原先 `updateLoginButtonStatus()` 靠 `disconnect(SIGNAL(pressed()))` 反复重连，现在只连一次。
- `MainWindow` 由 2254 行降到 2149 行，删掉 `createHistoryInfoDialog()`、`initStatusBars()`
  与 8 个控件成员；`app.pro` 登记两个新源文件。

界面组件化（第二批：SelectionPanel）：

- 新增 `SelectionPanel`（`include/app/views/widgets/selectionpanel.h`）：持有四个选择对话框、
  四个「已选 x/y」标签与 `SelectionModel`；tips 联动、座位人数合成、乘客名单防抖推送
  （`QTimer::singleShot(0)` 合并）、「收起乘车人窗口」的跨线程转接都由它完成，
  主窗口不再持有这些控件，`connectDialogSignals()` 只剩「设置页发对时意图」一条连接。
- 选择结果统一经 `SelectionPanel::passengers()/seatTypes()/trainList()/trainSet()` 或
  `selection()` 读取，`buildSelectionContext()` 不再反向问对话框。
- `MainWindow` 再减 65 行（2149 → 2084），删除 4 个对话框指针、4 个标签指针、
  `m_selectionModel` 与 `pushSelectedPassengersToNet()`；`app.pro` 登记新文件。

表格行构建（第三批：TrainRowBuilder）：

- `MainWindow::updateTableView` 原先约 340 行，一半是数据翻译、一半是
  `QStandardItemModel` 写入。数据那一半下沉为 `core::TrainRowBuilder`
  （`include/core/selection/train_row.h`）：车次类型过滤、出发时间窗、跨天历时、
  席别候补判定、票价解析都返回纯数据（`TrainRow` / `TrainSeatCell`），不依赖
  QtWidgets，可单测。
- Qt 那一半收进 `app::TrainTableWidget`：保留“值没变就不 setData”的批量刷新优化，
  以及 `ToolTip`（票价）/ `WhatsThis`（余票文本）/ `UserRole`（座位码位）三个角色的约定，
  `switchTableTicketShowType()` 的来回切换语义不变；余票颜色规则只留一份实现。
- `updateTableView` 从约 340 行降到约 60 行；顺带修掉“过滤后表格尾部残留空行”
  （行数按实际显示行设置）。
- 保持现状的已知怪癖：商务座列“为空则跳过”的原判断拿列号与字段号比较，恒不成立，
  该列始终写入（空值显示 `--`）；重构未顺手改变表格长相。
- `tests/analysis` 增加 6 个 `TrainRowBuilder` 用例（类型过滤、时间窗、跨天、候补位、
  票价与显示模式、无效车次与备注裁剪），用例总数 36 → 42。

查询条件行（第四批：QueryPanel）：

- 新增 `app::QueryPanel`（`include/app/views/widgets/querypanel.h`）：出发站、到达站、换站、
  日期、查询、余票/票价切换这一行控件由它自建；站名到三字码的解析、条件写回
  `ConfigStore`、以及“条件变了要清空已选车次”的判定都在面板内部完成，主窗口只接
  `queryRequested()` / `selectionChanged()` / `logMessage()` 三个信号。
- 站名补全器改为 `QueryPanel::installCompleters()` 注入（`createCompleter()` 同时给
  起售查询对话框复用），补全弹窗样式只留一份；`MainWindow::setStationNameCompleter()`
  只剩“解析目录 → 投递给网络线程 → 交给面板”三件事。
- `MainWindow` 由 1775 行降到 1596 行：删掉 6 个查询控件成员、4 个站名/日期处理槽与
  `swapStation()`，抓票模式用 `setFlowBusy()` 一行禁用/恢复整行，票价切换文案走
  `setShowPriceLabel()`；`app.pro` 登记新文件。

抢票控制与提示音（第五批：GrabController / MusicController）：

- 新增 `app::GrabController`（`include/app/presentation/grabcontroller.h`）：`toggle()` 是唯一入口，
  内部持有原来的四个定时器（查询、定时抢票、进度条、维护窗口避让）与刷票模式判定；
  开始前的校验、确认框、候补选择快照照旧，但只发 `grabStateChanged()` / `pendingStateChanged()`
  / `queryDue()` / `logMessage()` / `progress*()` 信号，不再直接改按钮和面板。
- 新增 `app::MusicController`：播放器、循环方式、自定义音乐与“播放 10 分钟后自动停止”收进
  一个对象，界面只按 `playingChanged()` 改按钮文案；退出时由 QObject 父子关系回收。
- 顺带清掉两处隐式耦合：`NetEvents::grabToggleRequested/musicToggleRequested` 直接连到控制器；
  `processQueryTicketReply` 里“候补成功即结束任务”由 `m_grab->toggle()` 触发，语义不变。
- `MainWindow` 由 1596 行降到 1298 行（头文件 195 → 173 行）：删掉 4 个定时器成员、
  `player`/`stopMusicTimer`、`grabTicketPbStatus`/`playingMusic` 等 9 个状态成员和 12 个成员函数。

查询结果分派（第六批：QueryPresenter）：

- 新增 `app::QueryPresenter`：`onTicketData()` 承接原 `processQueryTicketReply()` 的全部逻辑
  （站点表/结果列表为空时的清表与提示、抢票模式下的候补与提交分析、`SubmitTicketDraft` 拼装、
  座位/床铺快照投递、经停补查），只发 `rowsReady()` / `clearRowsRequested()` / `logMessage()`。
- 界面相关的读操作一律注入：`setGrabStateChecker()`（是否抢票中）、`setGrabStopRequest()`
  （候补成功即停）、`setContextBuilder()`（`SelectionContext`）、`setTrainAutoAddFilter()`
  （增开列车是否自动加入）；`TrainNoDialog` / `SeatDialog` / `SelectionModel` 以指针传入，
  但只用于取快照值再 `post()` 到网络线程。
- 顺带去掉字符串反射：原来 `QMetaObject::invokeMethod(this, "updateTableView", ...)` 改为
  `rowsReady` 信号 + `QTimer::singleShot(0, ...)`，渲染仍在处理完分派之后。
- `MainWindow` 删掉 `processQueryTicketReply()` 与 `reQueryMidOn` 成员（后者移入 presenter），
  查询结果连接直接指向 `QueryPresenter::onTicketData`；`MainWindow` 1123 行、头文件 173 行。

连接接线下沉（第七批：组件自接线）：

- `connectNetHelperEvents()` 从 45 条连接收到 20 条。登录对话框订阅 `LoginClient` 的九个
  界面信号与 `NetEvents::messageBoxRequested`（`messageBoxRequested` 全工程只有这一个消费者），
  起售查询对话框订阅三个 `QueryTicket` 时间数据信号，设置页订阅邮件/微信/候补结束，
  升级管理器订阅四个下载信号，日志区订阅 `core::LogBus`。
- 删掉这 13 段连接后，`MainWindow` 里不再出现二维码、短信、微信通知、升级包流程的控件细节。
  行为上有一处可见变化：网络层发来的消息框以前以主窗口为父，现在以登录对话框为父；
  登录过期等提示可能出现在主窗口之上、登录对话框之下的层级，功能不受影响。
- `MainWindow` 由 1125 行降到 1063 行（头文件 173 行）。剩下的连接都是“多组件联动”，
  拆出去反而会让组件互相引用，按路线图到此为止。

车次字头分类（新版车次编排适配）：

- 国铁集团新版《列车车次编排规定》把动车组字头从 G/D/C 扩到 X/G/T/K/D/C/S，普速侧保留
  Z/N/V/Y。原先「读首字母」的逻辑散在两处：表格筛选（`src/core/selection/train_row.cpp`）
  与「G/D 优先」（`src/core/selection/analysis.cpp`），设置页还硬编码了下拉式复选框列表。
- 新增 `include/core/domain/train_prefix.h`：`core::TrainCategory` 枚举 + `trainCategoryOf()`、
  `trainFilterKey()`、`isHighSpeed()`。三个函数都是 header-only 的 constexpr 分支，
  core 与界面共用同一张表；以后调整字头只改这一处。
- 筛选：每个字头独立成组（`trainFilterKey` 返回字头本身），未识别字头仍落「其他」，
  设置页新增 X/S/N/V/Y 五个复选框（第二行），「全选」一并联动。
- 优先级：「G 字头优先」改为 `core::isHighSpeed()`，X 与 G 同属 350 km/h 及以上，
  否则改革后 X 车次会被这条规则误杀。
- 测试：`tests/analysis` 新增 `trainPrefixMappingFollowsNewNumbering`（11 个字头的分类、
  未识别字头落 O、X/G 算高速、D/Z 不算），用例总数 42 → 43。

可构建性与门禁加固（第八批：交付前自检）：

- 修掉 `src/app/main.cpp` 里 `splash->finish(w)` 引用已删除全局变量的问题（改为局部
  `mainWindow`）。这是交付快照唯一的编译阻断点。
- `corelib.pro`/`netlib.pro` 在单配置构建（Linux/macOS 官方 mkspec、无
  `debug_and_release`）下显式设 `DESTDIR = $$OUT_PWD/debug|release`，与 netlib/app/tests
  里 `$$OUT_PWD/../core/debug|release` 的查找路径对齐；Windows 多配置仍交给 qmake 分目录。
- 重写 `scripts/check_layers.py`：扫描前剥离注释与字符串字面量（`train_row` 注释里提到
  `MainWindow` 不再误报）；core 层改为 QtCore 头白名单，`QWidget`/`QtNetwork` 这类跨模块
  依赖直接报错；新增「`mainwindow.h` 只能被它自己的实现与程序入口包含」规则；tests 也纳入
  扫描（只允许依赖 core）。当前 136 个文件通过。
- `tests/config` 的常量一致性用例从手选 5 个键改成全量 76 个、双向校验（常量↔schema）；
  新增 `nonNumericIntIsIgnored`，钉住「非数字字符串不再静默变成 0」。
- `ConfigStore` 的 int 强转用 `toInt(&ok)` 区分空串与非法串，非法串告警并回退默认值。
- `train_row.cpp` 的售价列映射由函数内 mutable `QHash` 改为静态初始化，去掉潜在数据竞争。
- 删除残留的 0 字节文件 `[netlib` 与 `images/splash.jpeg.bak`；`appconfig.h` 守卫改为
  `CORE_DATA_APPCONFIG_H`；删掉 `MainWindow` 里两个只有声明没有定义的死函数。
- `QueryPresenter` 自动添加增开列车时改用当前查询站名拼键，和下拉列表的键保持一致，
  修掉「同一趟车被重复加入」的隐患。
- 文档同步：`src/net` 文件清单改为 `login/loginclient.cpp`/`pay/payclient.cpp`，core 占比 42%→37%。

本机构建与表格视图（第九批：TrainTableController）：

- 本机装好 Qt 6.6.2（`mingw_64`）+ MinGW 13.1 后首次跑通完整构建与全部测试：7 个测试套件、
  97 个用例全绿，`yuny.exe` 启动冒烟不再崩溃。
- 修掉两个真实崩溃：`SellTimeQueryDialog`/`PassengerDialog` 的构造参数 `nh` 遮蔽同名成员，
  构造函数体从未把 `nh` 存进成员，所有网络调用都是空指针；新增的 `wireNetEvents()` 在启动时
  立刻触发，暴露了这个原有缺陷。
- 状态机语义收口：`dispatch()` 在终态再收到 `Failed` 时返回 `Rejected` 并告警（此前返回
  `Accepted`，测试与实现各说各话）；`setAction()` 的护栏放行「成功后重新开始」的入边
  （`Succeeded → CheckingUser/CheckingFace/Confirming`），动作失败返回 `ActionFailed` 且状态留在
  `Succeeded`。
- 测试修正：`timeInRange` 跨零点用例改为钉住「不支持跨零点」；提交串用例改为按 `_` 拆旅客、
  再按 `%2C` 拆字段；订单流程两处终态用例按新语义断言；新增 `setActionGuardAllowsTerminalReentry`。
- 表格：新增 `app::TrainTableController` 接管视图、模型、两个代理、右键菜单、余票/票价切换与
  增开列车时间判定；`MainWindow` 1066 → 875 行，删除 10 个控件成员与 10 个成员函数。
- `.pro` 里的中文注释改为英文：Windows 版 qmake 无法解析含非 ASCII 的 UTF-8 工程文件，
  会把工程当空工程处理；改完后 Windows 可直接 `qmake` 仓库，不再需要转 GBK。

流程对象化（第十批：UpdateFlow / StopStationFlow / SessionFlow）：

- 新增 `app::UpdateFlow`（`include/app/flows/updateflow.h`）：持有 `UpgradeManager`，
  解析 `/support` 的 `status/verInfo`、拼版本说明对话框、用户确认后准备下载；主窗口只连
  `SupportClient::updateInfoReceived` 一条线，`UpgradeManager` 成员与两个成员函数随之删除。
- 新增 `app::StopStationFlow`（`include/app/flows/stopstationflow.h`）：从表格选中行取
  车次/出发/到达（`UserRole` 三字码）与出行日期，异步请求后把结果排成弹窗表格；主窗口只保留
  “右键菜单 → `querySelected()`”与“结果 → `show()`”两条连线，`queryStopStionArgs` 成员删除。
- 新增 `app::SessionFlow`（`include/app/flows/sessionflow.h`）：持有 `LoginDialog`，
  接管登录成功/失效/注销与 `mainWindowShowRequested`，登录按钮状态与状态栏文案改用
  `loginStateChanged(bool)` / `statusMessage(QString)` 信号；“抢票中注销要确认”通过注入的
  判定函数判断，流程本身不认识抓票控制器。
- `MainWindow` 875 → 649 行，删除 8 个成员函数与 `loginDialog`、`UpgradeManager` 两个成员；
  `connectNetHelperEvents()` 里登录相关 4 条连接一起下沉，主窗口只剩跨组件编排。
- 验证：本机 Qt 6.6.2 + MinGW 构建零告警，7 个套件 97 个用例全绿，`yuny.exe` 启动正常。

- 第十一批：查询结果改为协议类型。新增 `core::StationCodeMap`（`stationcodemap.h`，含
  `VariantMap` 转换）与 `core::TicketQueryResult`（`ticketqueryresult.h/.cpp`，`parse()` 负责
  `"map"`/`"result"` 的解包与 `TrainInfoParser` 解析）；`QueryTicket::ticketDataReceived`
  改成 `ticketQueryResultReceived(const core::TicketQueryResult&)`，`tests/core/parser/tst_parser.cpp`
  新增 `parsesQueryEnvelope` 用例（覆盖缺 `map`/缺 `result` 的空结果分支）。`Analysis`、
  `TrainRowBuilder`、`QueryPresenter`、`MidStationQuery`、候补刷新与 `MainWindow` 的站名表
  都换成 `StationCodeMap`，一路上的 `.value(...).toString()` 随之消失。
- 验证：7 个套件 98 个用例全绿，构建零告警，`yuny.exe` 启动正常，`check_layers` 147 文件通过。

第十二批：查询结果渲染归表格控制器

- 新增 `app::TrainTableController::present()`：从 `MainWindow::updateTableView` 整段搬来的
  渲染流程——按配置组装 `core::TrainFilter`、调 `core::TrainRowBuilder::build()`、写表格行、
  把可预订车次写进「已选车次」下拉列表，并按 `ComputeExtras` 决定是否输出汇总日志。
- 依赖改成注入：`setShowTypesProvider(std::function<QVector<bool>()>)` 取设置页的车型显隐，
  `setGrabActiveChecker(std::function<bool()>)` 取抢票状态，`setFlowActive()` 记住流程是否在跑；
  `logMessage(QString)` 信号由主窗口接到日志区。控制器不再反向依赖 `SettingDialog`/`GrabController`。
- `MainWindow` 删除 `updateTableView()`（47 行）与对应声明，行数 649 → 609；
  `QueryPresenter::rowsReady` 改为在事件循环里转给 `m_table->present()`。
- 验证：构建零告警，7 个套件 98 个用例全绿，`yuny.exe` 启动正常，`check_layers` 147 文件通过。

订单流接口与发布流水线（第十三批）

- 新增 `IOrderFlowService`（`include/net/contracts/iorderflowservice.h`）：`OrderFlowImpl`
  改为继承它，11 个界面入口标 `override`；`NetHelper::orderFlowService()` 返回接口指针，
  net 内部需要实现细节的地方（登录失效推终态、提交时读已选乘车人）改用 friend 能看到的
  `orderFlowImpl`。app 侧 `mainwindow.cpp`、`querypresenter.cpp`、`grabcontroller.cpp`、
  `selectionpanel.cpp` 改 include 接口头，再也没有界面文件认识 `OrderFlowImpl`。
- `check_layers.py` 的 `ui` 层禁忌再加上 `net/orderflow/orderflowimpl.h`，当前 148 个文件通过。
- `release.yml` 的触发器从 `on: create: tags:` 改成 `on: push: tags:`：`create` 事件没有
  `tags` 过滤器（GitHub 只对 `push` 支持 `branches`/`tags`），原写法不会触发，标签发布会
  静默失效；三个 `softprops/action-gh-release@v1` 一并升到 `@v2`，与 mac 工作流一致。
- 验证：构建零告警，7 个套件 98 个用例全绿，`yuny.exe` 启动正常。

第十四批：配置由调用方注入

- 6 个对话框的构造函数多一个 `ConfigData *config` 参数，设置页/车次/席别/乘车人/登录/
  起售查询从此读写调用方给的那份配置，不再每个回调里 `AppConfig::instance()`。原先
  `SettingDialog` 一个文件就有 62 处、`TrainNoDialog` 12 处。
- 依赖沿调用链传递：`MainWindow`（`m_config`）→ `SelectionPanel` → 三个选择对话框；
  `MainWindow` → `SessionFlow` → `LoginDialog`；`MainWindow` → `SettingDialog` /
  `SellTimeQueryDialog`。`SelectionPanel` 与 `SessionFlow` 因此也各多一个 `config` 参数。
- 回调里的 `m_config` 需要 `this` 捕获：原来无捕获的 lambda 有多处，编译期会逐个报
  "`this` was not captured"，改成 `[this]` / `[this, widget]`；连接上下文本来就是
  `this`，对话框析构时 Qt 会断开，不存在悬空。
- 结果：`src/app` 内 `AppConfig::instance()` 由 87 处降到 2 处，都在 `main.cpp`
  （第 51 行 `publish()`、第 69 行取 `ConfigData*` 交给主窗口）。验证：构建零告警，7 个套件 98 个用例全绿，
  `yuny.exe` 启动正常，`check_layers.py` 148 个文件通过。

第十六批：登录域接口化

- 新增 `include/net/contracts/iloginservice.h`：`ILoginService` 只放界面驱动的 10 个入口
  （`initLoginCookie`/`getLoginConf`/`onLogin`/`onSmsVerificationLogin`/`createQrCode`/
  `checkQrCode`/`sendSmsRequest`/`logout`/`loginIndex`/`passportUamtk`）与 13 条信号。
  `LoginClient : ILoginService`，方法标 `override`，信号声明从实现类删掉、直接 `emit`
  继承来的；构造改成 `: ILoginService(&owner)`（基类不再是 `QObject`）。
- `NetHelper::login()` 返回接口指针，`loginClient` 成员也改成接口类型；net 内部只有
  保活定时器需要 `keepLogin()`，那里 `static_cast<LoginClient *>` 回来，其余调用点
  （`orderflow_replies.cpp` 5 处 `getLoginConf()`）不需要改。
- app 侧 5 个文件（`main.cpp`、`mainwindow.cpp`、`grabcontroller.cpp`、
  `sessionflow.cpp`、`logindialog.cpp`）改 include 接口头，`&LoginClient::` 全部换
  `&ILoginService::`；`mainwindow.cpp` 里那行早已不用的 include 顺手删掉。
- `check_layers.py` 的 `ui` 禁忌再加 `net/login/loginclient.h`，151 个文件通过。
- 验证：构建零告警，7 个套件 98 个用例全绿，`yuny.exe` 启动正常。

第十八批：界面可达的网络头收窄

- `NetHelper` 头文件去掉不再需要的传递包含：`QMap`、`QHash`、`QPointer`、`QSet`、
  `QTemporaryFile`、`QNetworkRequest`、`net/transport/networkadapter.h`、`core/domain/grabselection.h`。
  其中 `orderflowimpl.h` 一直在蹭 `grabselection.h` 的传递包含，改为自己显式包含——顺带
  把一处隐藏依赖变成了明依赖。
- 删掉 `NetHelper::isOrderFlow()` / `isCandidateFlow()` 两个包装：只有 net 内部（状态机
  回调）用得到，走 `OrderFlowImpl` 自己的同名方法即可。
- `check_layers.py` 增加界面层白名单：`ui` 能 include 的 net 头只有 `nethelper.h`、
  `netevents.h` 与五个 `I*Service`；新增实现头必须先抽接口。当前 152 个文件通过。
- 验证：构建零告警，7 个套件 98 个用例全绿，`yuny.exe` 启动正常。
- 仍留着的传递包含：`nethelper.h` 为了持有 `HttpTransport`/`MidTrainQuery`/`SessionData`
  这些值成员，还得包含对应实现头；要彻底断开得把这些成员改成指针或 pimpl，暂时不动。

第十七批：查票域接口化

- 新增 `include/net/contracts/iqueryservice.h`：`IQueryService` 收 12 个入口（余票、车站票、经停站、
  乘车人、车站目录、起售时间、临客时刻、冻结车次）与 8 条信号；`QueryTicket` 改为继承，
  方法标 `override`，信号块删除。构造函数改成 `: IQueryService(&owner)`。
- `NetHelper::query()` 返回接口指针，`queryTicketImpl` 成员也换接口类型；net 内部
  （`login/loginclient.cpp` 登录成功拉乘车人/余票、`query/midstation.cpp` 车站票与经停站、
  `orderflow_replies.cpp` 冻结车次）经由 `owner.query()` 调用，方法都在接口里，无需改。
- 接口头要 `#include "net/common/querytype.h"`：`enum QUERYTYPE` 的完整定义在那儿，
  前置声明对 `enum X` 形参不够（编译器报 "use of enum without previous declaration"）。
- app 侧 6 个文件改 include 接口头，`&QueryTicket::` 换 `&IQueryService::`，
  `selltimequerydialog.cpp` 的局部变量改 `IQueryService *query`。
- `check_layers.py` 的 `ui` 禁忌补齐第五个实现头 `net/query/queryticket.h`，152 个文件通过。
- 验证：构建零告警，7 个套件 98 个用例全绿，`yuny.exe` 启动正常。

第十五批：支撑域与支付域接口化

- 新增 `include/net/contracts/isupportservice.h` 与 `include/net/contracts/ipayservice.h`：`ISupportService`
  与 `IPayService` 都是带 `Q_OBJECT` 的抽象基类，只放界面真正用到的入口与信号。`SupportClient`
  与 `PayClient` 改为继承它们，实现方法标 `override`；信号声明移到接口，实现类直接 `emit`
  继承来的信号，界面因此不必为了 `connect` 而 include 实现头。
- `NetHelper::support()` / `NetHelper::pay()` 的返回类型改成接口指针，实现放进
  `src/net/nethelper.cpp`（头文件只前置声明）。net 内部需要具体类型的地方（登录后取公网 IP、
  支付页临时文件登记、车站名落盘）改用 friend 可见的 `supportClient` / `payClient` 成员，
  不再绕道接口。
- `HAS_CDN` 分支已整体删除：它依赖 Qt6 已移除的 `QNetworkRequest::setIpAddress`，且默认关闭，
  只会在启用时把界面线程直接接到网络线程的 `Cdn` 对象上（数据竞争）。`lib/dns` 随之不再
  被 app 使用，`supportclient_cdn.cpp` / `cdn.cpp` / `serverip.cpp` 一并删除。
- app 侧 6 个文件的 include 从 `net/support/supportclient.h` / `net/pay/payclient.h` 换成接口头，
  `&SupportClient::xxx` / `&PayClient::xxx` 的信号指针同步改成接口类。
- `check_layers.py` 的 `ui` 禁忌加入这两个实现头（脚本会打印实际扫描文件数）。
- 验证：构建零告警，7 个套件 98 个用例全绿，`yuny.exe` 启动正常。

第十九批：SM4 与 base64 的越界修复

- `sm4_decrypt_ecb()` 先校验密文长度：`olen == 0` 或不是 `SM4_BLOCK_SIZE` 的倍数直接返回空串。
  原来按 16 字节块循环时不看 `olen`，`decode_base64("AAAA")` 得到 3 字节后会越界读 13 字节、
  越界写 12 字节。输出缓冲同时改成按 `olen + 1` 分配的 `QByteArray`。
- `pad_to_origin_size()` 换成 `unpad_to_origin_size()`：检查 `size > 0`、块对齐、`1 <= pad_len <= 16`
  且 `pad_len <= size`，不合法返回 false。原来的 `size - pad_len` 在 `pad_len > size` 时会无符号
  回绕成巨大的 `size_t`，随后 `out[ori_len] = 0` 写进越界地址——用错密钥或密文损坏时概率很高。
- `key_to_raw()` 改成填充固定 16 字节数组：短密钥补零、长密钥截断。原来 `new uint8_t[key_size]`
  只 `memset(key, 0, sizeof(*key))` 一个字节，而 `sm4_set_key()` 恒定读 16 字节。
- `encode_base64()` 的分配从 `len << 1` 改成 `4 * ((len + 2) / 3) + 1`：len 为 1/2/4 时原分配
  都比实际写入少 1 字节。
- 顺带修正编码方向：加密改用 `plain.toUtf8()`、解密用 `QString::fromUtf8(data, len)`。原实现
  加密逐 `QChar::toLatin1()`、解密却用 `QString((const char *)out)`（按 UTF-8 解释并以 NUL
  截断），非 ASCII 口令必然乱码；纯 ASCII 口令的密文两种写法字节一致，旧配置仍可解。
- `sm4.h` 增加 `sm4_encrypt_ecb_blocks()` / `sm4_decrypt_ecb_blocks()` 两个裸块接口，只为
  已知答案测试服务（应用不用）；`pad_to_*`、`key_to_raw` 收成文件内 `static`。
- 新增 `tests/sm4`（29 个用例）。本机 MinGW 13.1 不带 ASan 运行时，未能在 sanitizer 下跑；
  用例覆盖了报告里列出的四类非法输入。
- 验证：构建零告警，8 个套件 127 个用例全绿，`yuny.exe` 启动正常。

第二十批：日志里不再出现证件号

- 审查发现两处泄露：`orderflow_requests.cpp` 的候补确认在 `qDebug() << param.get()`
  里打印整串请求体（含 `passengerInfo` 的证件号），`transport/httptransport.cpp` 在 JSON 解析失败时
  打印整个响应体（取乘车人接口的响应带 `passenger_id_no`）。release 构建同样输出到 stderr。
- `RequestParams` 新增 `keys()`：按 `put()` 顺序返回参数名。请求日志统一改成
  `qDebug() << __FUNCTION__ << "请求参数：" << param.keys()`，只暴露参数名不暴露值。
  改了候补确认、人脸核验、支付网关三处；`tests/request_params` 加两个用例覆盖 `keys()`
  在序列化前后的行为。
- JSON 解析失败时只记录字节数，不再落原文；`repeatSubmitToken` 只记录长度（该 token 可以
  重放提交）；设置页两处微信通知返回的 `varMap` 改成 `varMap.keys()`。
- 新增 `scripts/check_redaction.py`：扫描 `src/`、`lib/`、`include/` 下的日志语句，出现
  `param.get()`、`content`、`varMap` 这类整体转储就失败。第二十二批起它还守住唯一的日志
  出口 `LogBus::post(...)`，不再只认 `qDebug()`。已接入 `build.yml`（Windows/Unix
  两个分支），当前 129 个用例、153 个文件通过。
- 验证：构建零告警，8 个套件 129 个用例全绿，`yuny.exe` 启动正常。

> 关于用例数：上表 129 是第 19 批当时的快照；第二十一批在 `tst_analysis` 新增 3 个
> （席别表一致性、选席幂等 + 隐式初始化、空过滤器语义），`tst_request_params` 重写为 12 个；
> 第二十二批又加了 `tests/net` 的 43 个（响应分类、重定向解析、关停顺序）；
> 第二十四批把其中两个改名为 `networkStack*` 并新增 1 个，合计 **189** 个用例、9 个套件。
> HTTP 传输层的 Cookie 合并落盘与更新链校验仍缺自动化用例。
> 当前套件数与门禁数见 `docs/PROJECT_STATUS.md`。

第二十一批：按四份架构评审逐条改造（进行中）

> 验证状态：改动先在只有静态门禁的机器上写了一版，随后装入 **Qt 6.8.3 (mingw_64) +
> MinGW 13.1** 做了真实构建。首次编译暴露 5 处问题（重复成员声明、前置声明写进类体
> 变成嵌套类型、枚举未加 `core::orderflow::` 限定、缺 `#include "version.h"`、
> 删 HAS_CDN 时遗留的 `getIpLocation` 链接错误），已全部修掉（提交 `77ffaa3`）。
> 现状：`yuny.exe` release 构建成功，测试套件与用例数见 `docs/PROJECT_STATUS.md`
> （该文件由 `python scripts/project_status.py --write` 生成，CI 会检查它是否过期），
> debug 构建（Q_ASSERT 生效）同样全通过，`-Wall -Wextra` 下**零告警**，`-platform offscreen`
> 冒烟运行 12 秒无崩溃。一键脚本：`scripts/build.sh`。

已完成的改造：

- **协议字段安全**：新增 `core::TrainRowFields`（越界访问退化为告警 + 空串，`satisfies(n)`
  供消费者声明最低字段数）。`TrainInfoParseOptions` 增加 `requiredFields`，解析器按
  `max(minimumFields, requiredFields)` 校验；候补解析改为要求 39 个字段（原先把下限写成
  `ESEATTYPES`=35，而 `Analysis::mayCandidate()` 要读下标 37/38）。
  `Analysis` 内部容器换成 `QVector<core::TrainRowFields>`，`mayCandidate()` 入口再加一次
  `satisfies(kTrainRowSeatFields)` 兜底。
- **表格视图所有权**：`TrainTableController` 自持 `m_viewHost` 容器并把 `QTableView` 放进去，
  不再在析构里 `delete` 已 reparent 的视图（原先与 `central widget` 双重释放）；右键菜单挂到容器上。
- **配置写入单一落点（第二十三批重做）**：`ConfigStore::setValue()` 是唯一写入入口——
  按 schema 强制类型 → 秘密字段加密落盘 → 写入 QSettings → 通过 `ConfigData::setValue()`
  同步内存模型 → `AppConfig::touch()` 安排一次去抖提交（300ms 内多次写入只落一次盘、
  只发布一次快照）。旧实现"每次写入都整份 `loadFromStore()` + `publish()`"已删除：
  批量改 N 项不再产生 N 次全量 IO 与 N 次跨线程通知。`AppConfig::commitNow()`
  （退出时调用）把整份模型写回磁盘，且等于 schema 默认值的项不落盘，所以"取消记住密码"
  删掉的键不会被退出时的提交又写回来。线程规则：非 GUI 线程写配置只告警、不动模型、
  不重建快照（快照只由界面线程发布）。
- **配置冻结粒度**：`core::orderflow::FlowContext` 新增 `config`（`shared_ptr<const ConfigData>`），
  订单/候补流程在 `Begin`/`Resume` 冻结一份，全程通过 `OrderFlowImpl::config()` 读取，
  不再每步 `AppConfig::instance().snapshot()`。
- **命名空间归位**：`core/orderflow/*` 从 `namespace app` 迁到 `core::orderflow`，
  net 侧统一 `using namespace core::orderflow`。
- **状态机返回值**：`DispatchResult` 拆成 `ActionFailedTerminated`（已落到失败终态）与
  `ActionFailedNoTerminalEdge`（动作失败但该状态没有失败出口，状态未变），调用方分别记日志。
- **传输层**：301/302 由 `HttpTransport` 内部按**原方法原 body** 重放（上限 5 次），
  不再用 GET 重放 POST、也不再把「已重发」当成业务失败；QR 登录重试改成 1s/2s/3s 退避且最多 3 次；
  支付初始化/网关失败后不再继续下一步。
- **单一会话**：删除第二个 `QNetworkAccessManager`，匿名请求改为「不发 Cookie 头」的同一 manager；
  新增 `abortAllReplies()` 支撑关停。匿名是真的匿名：`NetworkAdapter::get/post` 对
  `anonymous=true` 显式设 `CookieLoadControlAttribute=Manual`——只靠 `setHeaders` 不拼手动
  Cookie 头不够，QNAM 默认仍会从共享 CookieJar 自动补上；anyGet/anyPost 及其重放都传该开关。
- **传输层状态表**：删掉只写不读的 `redirectSources`（重放所需的 method/body/headers/handler
  全由 `replayAware` 的 lambda 按值捕获，不用按 reply 存表），彻底消除「1024 条整体 clear 误伤
  在途请求重放源、乘客信息长期滞留」。RTT 计时项在 `replayAware` 业务回调之后统一收口，
  绕过 `replyIsOk` 的 handler（如公网 IP 回调）也不再让 `rttMap` 条目常驻。`setHeader` 不再把
  上一个 API 地址写回共享 `refererUrl`——Referer 只取页面基准，由 `resetRefererUrl()` 显式推进。
- **关停顺序**：`NetworkStack::shutdown()` 固定为「停定时器 → 取消在途 → 删协议对象 → 释放传输层/中间站」，
  析构兜底调用，幂等。
- **请求代次**：订单与候补是两条独立状态机，`core::orderflow::FlowEpochs` 各持一个 generation。
  订单请求经 `orderReply()`、候补请求（含跨日期查票）经 `candidateReply()` 包装，各自捕获发起时
  本流程的代次；只有该流程自己的启动命令推进自己的代次——`submitFromQuery()` 推进订单，
  `candidateEntry()` 推进候补，互不误伤。一条迟到的查询结果进入候补流程时，在途订单的轮询回包
  照常受理（原先单一 `m_flowEpoch` 会让候补入口把订单回包全部作废）。「取消全部」是唯一同时
  作废两条流程在途回包的显式动作：`stopTicketFlows()` → `stopAll()`。余票轮询加单飞标记，
  慢网络下不叠加请求。
- **Cookie 落盘**：改为 2s 去抖 + `QSaveFile` 原子替换 + 0600 权限，落盘失败告警。
- **更新链**：下载地址只接受 https（或写死的更新服务主机，`CHECKUPDATEHOST`）；服务端可返回
  `sha256`，有值必须匹配，明文 HTTP 无校验值一律拒绝；包先解到临时目录再整目录替换；
  `exit(0)` 改为 `QCoreApplication::exit(0)`；7za 从程序目录查找。
- **SMTP**：整段会话 `qDebug() << data`（含 AUTH PLAIN 的 base64 凭据）改为只记响应码与长度；
  关闭 SSL 时直接失败（不再明文发凭据，也不再静默吞 `sslErrors`）；socket 挂到对象树。
- **门禁**：`check_redaction.py` 重写为「语句级」扫描，覆盖 qDebug/qInfo/qWarning/qCritical、
  `std::cerr/cout`、`.noquote()`/`.toUtf8()`/多行流式表达式，并扫 `.h`；新增
  `scripts/selftest_redaction.py`（15 个正反用例）证明门禁本身有效。
  `check_layers.py` 增加**传递 include 闭包**检查（门面头透传实现头会失败）、把 `src/app/charts`
  纳入分层、给 app 层加上 net 限制。
- **构建**：`common.pri` 统一 GCC/Clang `-Wall -Wextra`、MSVC `/W4`（`/WX` 待告警清零后再开），
  release 定义 `QT_NO_DEBUG_OUTPUT`；8 个测试工程收敛到 `tests/testcase.pri`，
  并修正 7 个工程写错的 `common.pri` 相对路径（原先它们根本没吃到统一编译选项）。
- **门面收窄**：`nethelper.h` 不再 include `httptransport.h`/`midstation.h`，两个成员改成
  `std::unique_ptr` + 前置声明；中间站查询给界面一个 `restartMidStationQuery(...)` 值语义入口。
  删除 `HAS_CDN` 整条分支（`cdn.*`、`serverip.*`、`supportclient_cdn.cpp`、`lib/dns` 不再进 app）。
- **删除空壳头**：`core/data/appdata.h` 只是 include 两个配置头，已删除并改为直接包含。

尚未完成（见 `REFACTOR_PLAN.md`）：`HttpResult` 错误模型（S4）、net 内部跨域协调器（S7/S8）、
orderflow 按用例拆分与动作表带 event（S9/S10）、`NetEvents` 拆分（S16）、
`MainWindow`/`SettingDialog` 巨型类拆分、发布产物与签名。
（凭据保护与 net 层单测已在此后追平，见文末第二十二批。）

第二十二批：netlib 自包含 + 传输层判定抽成纯函数 + 第一套 net 层单元测试

> 目标：结束"net 层 4800 行完全没有自动化覆盖、只能靠真实 12306 回归"的状态
> （评审 P1 5 与 S12），并把 S2/S4 里"靠 int 返回值猜语义"的判定挪进可测的纯函数。

- **netlib 自包含**：`src/net/netlib.pro` 自己编译 `lib/sm4`、`lib/base64` 并加它们的
  include 路径；`src/app/app.pro` 不再顺手补这两个对象。此前 `netlib` 单独链接必然
  出现未解析符号，所以连"加一个 net 测试"都做不到。
- **新增 `core::ReplyKind`**（`include/core/protocol/http_reply.h`）：把
  `isRetryableTransportError()`、`isRedirectStatus()`、`isJsonContentType()`、
  `resolveRedirectUrl()`、`classifyReply()` 做成无状态纯函数，`HttpTransport` 改为调用它们。
  `replyIsOk()` 的 JSON 判定从只认 `application/json` 前缀放宽到兼容
  `...; charset=utf-8` 与 `application/vnd.api+json`。
- **`tests/net` 套件（43 个用例）**：覆盖响应分类矩阵、重定向地址解析（绝对/绝对路径/
  相对路径/空白）、Content-Type 识别、`replyKindName` 稳定性，以及 `NetworkStack` 的
  **重复 `shutdown()` 幂等** 和 **关停后 `post()` 不再执行**——后者是 S6 那个"析构顺序
  靠未声明行为才能工作"的直接回归测试。
- **`tests/tests.pro` / `yunying.pro`**：新增 `net` 子工程，`tests.depends = corelib netlib`；
  `tests/testcase.pri` 增加 `NET_TESTS` 开关（静态库顺序：netlib 在 corelib 之前）。
- **`scripts/check_layers.py`**：tests 层从"只许 core"放宽为"core + net，仍禁 app"。
- 踩到一个 qmake 坑并写进注释：**裸 `NET_TESTS { ... }` 形式的作用域在 qmake 6.8 里会被
  静默跳过**（变量明明有值、块就是不执行），必须写 `contains(NET_TESTS, 1) { ... }`。
  全仓库扫过一遍，其余 `.pro/.pri` 里只有 `win32-msvc*`、`*-g++*`、`msvc`、`CONFIG(...)`
  这类合法作用域，没有同样的隐患。

### 第二十三批：配置系统收敛为「单一模型 + 单一写入入口」

针对评审「配置系统：双数据源 + 隐藏副作用（高）」，做了四件事：

1. **键 ↔ 成员只有一张表**。新增 `core::ConfigBinding`（`include/core/config/config_bindings.h`、
   `src/core/config/config_bindings.cpp`）：每个键声明 `get(ConfigData)→QVariant`、
   `set(ConfigData, QVariant)`、是否秘密字段。`ConfigData::loadFromStore()` 与新增的
   `saveToStore()` 都只遍历这张表，`configdata.cpp` 里那 70 行手写映射消失了。
   schema（键/类型/默认值）与绑定表（键 → 成员）必须覆盖同一组键，
   `tests/core/config/tst_config.cpp::everySchemaKeyHasABinding()` 把漏项变成测试失败，
   所以「schema 加了键、loader 忘了读」不会再等到用户重启才暴露。
2. **补上从未装载的键**。`kLoginUsername` / `kLoginPasswd` / `kLoginKeepPasswd` 现在进
   `UserLoginInfo`（新增 `keepPasswd` 字段），`kSeatTypeSelectedSeatType` 明确划为
   「界面自有状态」，在绑定表里以空 get/set 登记、测试里显式豁免——两条路都是显式的，
   不再是「schema 里有、loader 里没有」的静默缺口。
3. **秘密字段编解码只放持久化层**。`ConfigStore::setValue()` 按绑定表的 `secret` 标记
   调用 `core::protectSecret()` 后写盘，`value()` 读盘时调用 `core::decodeSecret()` 解码；
   两条路径都不对调用方可见，模型与调用方看到的永远是明文。原先读取端有两处手动解密
   （`ConfigData::loadFromStore()` 与 `LoginDialog` 回填密码框）——它们是「读到了密文」的
   直接证据，且 guard 期从活模型读本就是明文、再解一次会变乱码；两处均已删除。
   `SecretCodec::decode()` 带显式错误：磁盘有密文却解出空串时（换机器/数据损坏），
   `value()` 告警并回落默认值，不把密文或乱码交给调用方。对外不再暴露
   `unprotectSecret()`，避免新代码「记得解/忘了解」两种表示。
4. **`AppConfig` 不再伪装成线程安全单例**。`data()` 增加了「仅界面线程」断言，
   `publish()` 保留同样的断言；新增 `instanceExists()` 供 `ConfigStore` 判断
   「要不要同步内存模型」（单测里没有 AppConfig 时退化为纯持久化）。
   `AppConfig::noteExternalWrite()` 是 `ConfigStore` 写入后的唯一回调，
   声明为公开但注释标明「只给 ConfigStore 用」，不再是藏在实现里的全局副作用。
5. **`ConfigWriteGuard` 的两条策略拆开**。原先 guard 下 `setValue()` 忽略
   `noteExternalWrite()` 的返回值：模型持有的键同步了，UI 自管的键（`binding.set`
   为空）则连模型带磁盘一起静默丢弃，`remove()` 更是整个忽略——同一调用在 guard
   内外行为完全不同，注释承诺的「同步模型、跳过磁盘」只对一半键成立。现在明确为
   「抑制落盘」是硬约束、「同步模型」只对有 setter 的键成立；无处可去的写入
   `qWarning` 显式报告并由 `takeSuppressedWrites()` 收集诊断（只记录不重放——
   控件初值重放会覆盖磁盘现值，正是 guard 要防的）。`remove()` 同理告警+收集：
   删除无法只同步模型（默认值随后会被 commit 写回），guard 下完整跳过但不再静默。
6. **非 GUI 写入在写盘前拒绝 + 抑制状态全局化**。原先 `setValue()` 先写 QSettings，
   `noteExternalWrite()` 才因非 GUI 线程返回 false——模型没同步，下次整份提交会用模型
   覆盖磁盘，写入静默丢失（当前无网络线程写配置的调用方，属潜伏）。现在 `setValue()`/
   `remove()` 在写盘**之前**检查线程并显式拒绝告警，`noteExternalWrite()` 的同名检查
   降为第二道防线。guard 的抑制计数从 `ConfigStore` 的 `thread_local` 移入 `AppConfig`
   的静态原子量：活模型是全局单例，抑制状态必须对所有线程一致可见，否则「主线程持有
   guard、工作线程写配置」会出现一半被抑制一半落盘。
7. **去抖注释与实现对齐**。旧注释称「300ms 内多次写入只落一次盘」，失实：每次
   `setValue()` 都写 QSettings 并 `sync()`；`saveToStore()` 里每个键经 `setValue()`
   再各刷一次，栈上 `ConfigStore` 析构又刷一次。去抖真正省的是「整份模型重写 + 快照
   发布」：300ms 内 N 次写入只触发一次 `commitNow()`。现在 `syncModel=false` 的搬运
   路径不逐键 sync，由 `saveToStore()` 末尾统一 `sync()` 一次，注释同步改正。
8. **默认值比较按 getter 表示空间归一化**。`saveToStore()` 的"等于默认值就删"对两类键失效：
   `grab_ticket_time` 的 schema 默认是 `""`、getter 却恒格式化成 `HH:mm:ss`（全 0 时是
   `00:00:00`），两者永不等，于是每次提交都把默认时刻写盘；候补额外日期的默认值是
   "当天日期"这类运行期值，schema 里声明成无效 QVariant，模型里的当天值也永远比不中，
   导致 `contains()` 恒为 true、依赖"没配置过"的兜底分支被永久遮蔽。现在
   `effectiveDefaultValue()` 集中给出静态/动态有效默认，`normalizedDefaultOf()` 把默认值
   经 `binding.set→get` 搬进 getter 的表示空间；`saveToStore()`/`value()`/`remove()` 三处
   共用这两步，磁盘只留真正改过的键。

配套测试（`tests/core/config/tst_config.cpp`）：`bindingGetSetRoundTrips`（绑定表逐键 `set(get(x)) == x`）、
`defaultsAreNormalizedToGetterSpace`（schema 默认值归一化后等于全新模型的 getter 值）、
`dynamicDefaultKeysAreNotPersisted`（动态默认键与派生默认值键不落盘、改过才落盘）；
以及这一批既有的 `everySchemaKeyHasABinding`（schema 与绑定表覆盖同一组键）、
`perKeyWriteUpdatesLiveModelButNotSnapshot`（写一项：模型立即变、快照等提交才变）、
`saveToStoreRoundTripsThroughLoad`（整份模型 → 磁盘 → 再装载，含派生字段往返）、
`secretFieldsAreEncryptedOnDisk`（磁盘是密文、模型是明文，用一个可逆的假 `SecretCodec` 验证）。

仍未做（见 REFACTOR_PLAN.md）：`AppConfig::data()` 目前仍是公有可变引用（只加了断言），
彻底关掉需要把 `MainWindow` 等处的 `m_config->field = x` 全部改成带信号的 setter；
`schema` 的默认值与各领域头（`user_config.h` / `grab_setting.h` / …）的类内初始化器仍是两份（运行时以 schema 为准）。

### 第二十四批：拆掉 NetHelper（组合根 / 线程调度 / 域门面三件事分家）

评审指出 `NetHelper` 同时扮演组合根、线程调度器、生命周期编排、共享协议状态与域门面五种角色，
net 内部 13 个文件持 `NetHelper &owner`、约 320 处调用，域类之间靠 `owner` 互相摸到对方的实现。
按"先拆职责、再删类"的顺序做了五步：

1. **拆出线程调度**：新增 `net::NetworkExecutor`（`include/net/transport/networkexecutor.h`），
   `post()` 原样搬过去（含 `m_shutdown` 门闩与跨线程前 `AppConfig::publish()`）。
2. **域类改构造注入**：新增 `net::EventClient`/`net::ProtocolClient` 两个非 QObject 基类，
   只注入「HTTP + `NetEvents` + `LogBus`」；`LoginClient` 多拿 `SessionData` 与
   `net::QueryProtocolState`（`leftTicketUrl` + `FrozenTrain`，从 NetHelper 抽出），
   `PayClient` 多拿 `net::TempFileRegistry`（切断 `PayClient → SupportClient::addTempFile`），
   `OrderFlowImpl` 改拿 `ILoginService& / IQueryService& / IPayService&` 三个现成接口。
   登录保活定时器从 NetHelper 的成员搬进 `LoginClient`（唯一使用者就是它）。
3. **切断跨域环**：`MidStationQuery`/`MidTrainQuery` 直接持有 `HttpTransport&` 自己发请求，
   `QueryTicket` 不再回调 `owner.midStationQuery()`；`QueryTicket` 需要"拉车站名"与
   "取已选乘车人"时改为组合根注入的两个 `std::function`。
   `LoginClient` 不再认识查票/支付/订单流：登录成功后的「拉乘车人 / 取公网 IP / 初始化余票」
   与登录失效后的「流程收尾 + 停抓票」都搬到 `NetworkStack::wireDomainCollaboration()`。
4. **组合根 `net::NetworkStack`**：按依赖顺序构造对象图（`query → support → pay → login →
   orderFlow → midTrain`），域间协作在构造末尾接线；`shutdown()` 保持原有四段顺序
   （停定时器 → `abortAll()` → 删协议对象 → 释放传输层/中间站），`tests/net` 覆盖幂等。
5. **删除 `include/net/nethelper.h` / `src/net/nethelper.cpp`**，并把 `restartMidStationQuery()`
   按职责挪到 `IQueryService`（它本来就是查票域的动作）。

界面侧：25 个文件不再拿 `NetHelper*`，改按实际用途接收 `NetworkExecutor* + NetEvents* +
LogBus* + 1~3 个 `I*Service`。排队闭包一律**按值捕获接口指针**
（`[login = m_login]() { login->...; }`），不再捕获界面对象的 `this`——否则界面析构后
排队单元会在网络线程里踩悬空指针。

纪律（写进门禁与文档）：
- `check_layers.py` 的 `UI_NET_ALLOWED` 增加 `net/transport/networkexecutor.h`，并新增
  `COMPOSITION_ROOT = {"src/app/main.cpp"}`：只有组合根允许包含 net 的全部具体类型。
  原 `net/nethelper.h` 条目随文件删除。
- 所有带 `QTimer`/`QNetworkAccessManager` 的对象仍然只在网络线程构造（`main.cpp` 用
  `BlockingQueuedConnection` 在网络线程里 `new NetworkStack`），`shutdown()` 的四段顺序不变。

验证：`scripts/build.sh` 全量重建 0 error / 0 warning，9 个套件 **189** 个用例全绿；
四个静态门禁 174 / 96 / 167 文件 + 15 个自测用例全过；
`yuny.exe -platform offscreen` 跑 10 秒无崩溃。


### 第二十四批：统一响应结果类型 + 瞬时失败有界重试

针对评审第 10 条「错误模型仍是 int 0/-1，所有失败都是终态」，与第 1 条的三态修复合并收口：

- **结果类型取代 int**：`core::ReplyResult`（`include/core/protocol/http_reply.h`）同时携带
  `ReplyKind`（发生了什么）与 `FailureCategory`（该怎么处理）。`Ok` / `Redirect` /
  `Transient` / `SessionExpired` / `BusinessRejected` / `Protocol` / `Fatal` 都是显式值；
  `HttpTransport::checkResult()`、`checkReplyOk()`、`replyIsOk()` 全部返回该类型，约 40 处
  调用点从 `== -1` / `< 0` 改成 `isOk()`，不再靠整数符号猜语义。
- **重定向与失败彻底分开**：`Redirect` 的 `category=None`，`isFailure()` 为假；
  `RedirectLimit`（超限/无 Location）才是 `Protocol` 失败。第 1 条引入的同步重放因此
  不会被调用方重新归类成另一种不可分辨的失败。
- **分类依据集中在纯函数**：DNS/超时/断连 → `Transient`，429/500/502/503/504 → `Transient`，
  其它 4xx、证书/取消 → `Fatal`，非 JSON/解析失败/重定向超限/缺字段 → `Protocol`。
  业务层的 `status=false` 用 `withCategory()` 覆盖成会话失效、系统忙或业务拒绝，
  `kind` 同步标成 `BusinessError`，日志里能看到「哪一步 / 什么类型」而不是只有一行失败。
- **HTML 正文端点的例外**：`/otn/leftTicket/init` 返回的本来就是 HTML（内嵌
  `station_name.js?station_version=`），`leftTicketInitReply()` 用 `checkReplyOk()` 做传输层
  检查后直接 `readAll()` 读正文；不走 `replyIsOk()`/`parseJson()`，否则会把预期的
  `text/html` 误报成「非 JSON 响应」并误计 `EBADREPLY`。`scripts/check_log_diagnostics.py`
  固定这条边界。
- **有界重试**：订单/候补状态机新增 `Retry` 自环，只对只读步骤开放。瞬时失败经
  `handleOrderCheck()` / `handleCandidateCheck()` 分流：先按步骤计数（每步最多 3 次，
  400/800/1600ms 退避、封顶 4000ms），再派发 `Retry` 重发该步请求；计数耗尽或类别不可重试
  才进 `Failed`。重试计时器带流程代次与步骤状态双重校验，换代次/进入终态/取消全部时撤销。
- **提交与确认不重试**：`Submitting` / `Confirming` 没有 `Retry` 边——超时可能是"请求已到
  服务端但回包丢了"，盲目重发会重复下单。这类步骤遇到瞬时失败会明确记日志并终止，
  提示去 12306 核对订单状态，属于刻意的保守策略。
- **候补排队只留一套计时器**：排队轮询的 `Retry` 在瞬时失败时先停原计时器，再由退避重试
  接管；成功回包按服务端 waitTime 重新起轮询，避免两套定时器并发查同一状态。
- **测试**：`tests/net` 增加结果分类矩阵、业务覆盖、真实 QNAM 的 503 可重试断言；
  `tests/orderflow` 增加退避曲线、`Retry` 自环保持状态、提交/确认无 `Retry` 边等用例。


### 第二十五批：Cookie 持久化改为完整快照触发 + 全属性往返

针对评审第 11 条（已知项 6.6 的一部分）：

- **变更检测不再数数量**：`CookieAPI::setCookiesFromUrl()` 旧实现只比较 `allCookies().size()`，
  服务端同名同数量刷新 token（值变、expiry 变、Secure/HttpOnly 变）永远不写盘，崩溃后
  恢复出旧 token。现在所有会改动 Cookie 集合的虚方法（`setCookiesFromUrl` /
  `insertCookie` / `updateCookie` / `deleteCookie` / `deleteCookiesFromUrl`）统一走
  `snapshot()`：把完整序列化结果作为前后快照，内容不同才触发去抖写盘；没变化不写盘。
- **属性完整落盘**：`save()` 从 `NameAndValueOnly + path` 改为写
  `QNetworkCookie::toRawForm(Full)`，expires / path / secure / HttpOnly / sameSite 都进文件；
  Domain 仍由 `domain=` 分组行承载（Cookie 自身那份被清掉，避免重复写）。`load()` 改用
  `parseCookies()` 还原这些属性，只在解析出的 Cookie 没带 Domain 时套用分组行。
- **兼容旧文件**：旧版 `domain=` + `name=value; path=...` 行继续可读；读回时缺的属性为空，
  下次保存自动升级为完整格式。行尾处理兼容无换行与 CRLF。
- **保留正确部分**：写入仍走 `QSaveFile` 临时文件 + rename，权限仍是仅属主可读写；
  去抖 2000ms 不变，析构兜底写一次不变。
- **可测性**：新增带 `cacheDir` 的构造重载，`tests/net` 用临时目录做三组断言：同名同数量
  刷新后值/expiry/Secure/HttpOnly/path/domain 完整往返；无变化时不覆盖文件；旧格式可读。
  测试把去抖计时器压到 0，走的是真实的 `scheduleSave()` 路径而非直接调 `save()`。


### 第二十六批：配置模型收为只读 + 写入门禁

针对评审第 14 条（已知 2.1/2.5），H6 只建立了"约定式"单一写入口，这里把它收紧成契约：

- **对外只读**：`ConfigData` 去掉 `getUserConfig()` / `getUserLoginInfo()` /
  `getGrabTicketSetting()` 的非 const 重载，也不再提供 `setUserLoginName()` /
  `setUserLoginPaswd()`。界面拿到的永远是 const 引用；要改持久化键只能走
  `ConfigStore::setValue()` → `ConfigData::setValue()`（绑定表）。
- **运行期派生量显式化**：站点三字码由站名 + 站点目录推导，没有配置键。新增
  `ConfigData::setStationCodes()` 作为唯一入口；`QueryPanel` 原来直接写
  `staFromCode`/`staToCode` 的五处全部改掉，交换与回填都在局部变量里算好再一次性设置。
- **界面状态离开配置模型**：`showTicketPrice` 从 `UserConfig` 移到 `MainWindow` 的
  `m_showTicketPrice`，通过 `setShowPriceProvider()` 注入 `GrabController` 和
  `TrainTableController`。没有键的状态不再混进快照，也不再被误当成持久化配置。
- **登录凭据**：`LoginDialog::verifyInput()` 改走 `ConfigStore`（秘密字段在那里加密）。
  `onLogin()` 不再 `remove()` 凭据——那会在 `post()` 发布快照前把模型清空；"记住密码"
  改为由 `ConfigData::saveToStore()` 统一判断：未勾选时两个键不落盘，勾选时照常落盘。
- **机器门禁**：新增 `scripts/check_config_writes.py` 并接入 `build.sh`。它扫描
  `src/`/`include/`（模型与绑定表所在的 `core/data` 除外），禁止非 const 配置结构引用、
  经 getter 或公开成员的写入、以及直写派生三字码；脚本自带 selftest 防漏报/误报。
  这条门禁取代"评审时自觉"，让新出现的直写在 CI 阶段就失败。
- **测试**：`tst_config.cpp` 用 `static_assert` 锁住三个访问器的 const 返回类型，
  并验证三字码无绑定键、未勾选记住密码时凭据不落盘而勾选后落盘为密文。


### 第二十七批：SessionData 拆分——每轮暂存归流程上下文

针对评审第 15 条（已知 3.4/3.6），也是第 2 条的结构性根因：

- **Draft / Info 合并且归流程所有**：删除 `SessionData::submitTicketInfo`（`SubmitTicketInfo`
  结构一并删掉）。它的"草稿"半边本就是 `SubmitTicketDraft` → `SubmitCommand`，
  "运行期令牌"半边新建 `core::orderflow::SubmitRuntime`（`repeatSubmitToken` /
  `purposeCodes` / `trainLocation` / `keyCheckIsChange` / `leftTicketStr` / `isAsync`）。
  两者都挂在 `orderContext`：命令在 `submitFromQuery` 冻结，令牌在 `initDcReply` 产生，
  下一轮 `clear()` 一次性作废，不再有"提交流程整体覆盖共享结构体"的窗口。
- **候补暂存也搬出共享对象**：`CandidateInfo` 从 `SessionData` 移到 `candidateContext`。
  `FlowContext::clear()` 故意不清它——`candidateEntry()` 正是靠 `diffDateTrain` 是否有值
  来决定 Begin 还是 Resume；新增 `clearCandidate()` 供候补终态/成功时显式整轮丢弃。
- **跨域要 token 走显式注入**：订单流是令牌唯一生产者。`initDcReply` 校验令牌齐全后调
  `IPayService::setSubmitToken()` 交给支付域，`PayClient` 从此只读自己的副本——构造不再
  注入 `SessionData`，include 也删掉。查票域要带 token 取乘车人则由组合根注入
  `QueryTicket::setSubmitTokenProvider()`，运行时读订单流当前令牌。两个消费者都不再翻
  共享暂存区，令牌换代也不再需要"记得同步多个字段"。
- **SessionData 收窄**：只保留真正跨会话/跨流程的共享数据——车站码表、乘车人名册、
  apptk/uamtk 登录令牌。订单/候补/支付/查票同时读写一个大对象的结构性问题消失。
- **机器门禁**：新增 `scripts/check_session_scratch.py` 并接入 `build.sh`，禁止
  `SessionData` 再声明每轮暂存字段，也禁止生产代码经 SessionData 接收器读这些字段
  （含 selftest 防漏报/误报）。
- **测试**：`tst_orderflow` 验证两个上下文的暂存互不影响、`clear()` 只换订单暂存而保留
  候补累积、`clearCandidate()` 显式清空、`SubmitRuntime::hasRequiredTokens()` 的完整语义；
  `tst_net` 验证 `IPayService::setSubmitToken()` 注入契约。


### 第二十八批：订单/候补各持一份流程策略对象

针对评审 3.3（第 16 条）：两条流程以前靠布尔参数分流——net 回调里写死
`isOrderFlow(State)` / `isCandidateFlow(State)`，候补入口另有一份状态白名单，
代次、重试预算、重试计时器、轮询计时器在 `OrderFlowImpl` 里各写两遍。改动：

- **一条流程一个 `core::orderflow::FlowStrategy`**：代次（`FlowEpoch`）、
  `RetryPolicy` 与重试预算、重试/轮询计时器、回包包装、期望状态校验全部收进
  一个对象。订单与候补各持一个实例，彼此的代次与预算互不影响；`stopAll()`
  只是依次作废两个策略对象的代次，不再有 `FlowEpochs` 双槽容器。
- **状态由状态机判定**：`FlowStrategy` 的状态读取器注入自两个状态机，
  `expect(expected, stage)` 负责比较与告警。回包函数只声明自己处理哪一步，
  不再有 `isOrderFlow` / `isCandidateFlow` 两套硬编码实现。入口与可重试性
  改由转移表推导（`canBegin` / `canResume` / `canRetry`），候补入口的白名单
  和「这一步能不能重试」的 Optional 参数一并删除。
- **失败分流合一**：`classifyCheckFailure()` 统一做日志分类、重定向放行、
  瞬时失败判定、预算消费与重试排期；两个薄适配层只负责把决策映射成各自
  状态机的事件。重试超时后还会比对「排期时的状态」与「触发时的状态」，
  状态被其它回包推进过就丢弃，保留旧实现的保护语义。
- **计时器归策略对象**：轮询与重试计时器由策略对象创建、改间隔、停止，
  `OrderFlowImpl` 不再有成对的 `queryOrderTimer` / `queryCandidateTimer`
  与四个 `stopAndDelete*` 方法。
- **机器门禁**：新增 `scripts/check_flow_strategy.py` 并接入 `build.sh`，
  禁止旧的硬编码形态回潮，并强制 `handle*Check` 只带三个参数（含 selftest）。
- **测试**：`tst_orderflow` 验证两条代次独立、状态机推导入口/重试边、
  策略对象自带预算与独立参数、`expect` 从状态机读实际状态、换代次后旧回包被丢弃。


### 第二十九批：UI 边界与注释对齐（第 17 条）

针对评审 9.5/9.6 的新增证据：presenter 的「不碰控件」注释与实现不符、设置页
把车型显隐公开给主窗口反向读取、主窗口成员大面积 public，形成
「对话框 ↔ 主窗口 ↔ presenter」三向直连。改动：

- **presenter 真正不碰控件**：`QueryPresenter` 删除 `TrainNoDialog` /
  `SeatDialog` 前置声明、头文件与裸指针成员，构造函数不再接收对话框；
  新增四个窄回调（`setTrainExistsChecker` / `setTrainAutoAdder` /
  `setSeatChoiceReader` / `setTrainNoMapReader`）。`addTrain` /
  `addSelectedTrain` / `getChoosedSeats` / `getChoosedBeds` /
  `getTrainNoMap` 全部移到 `SelectionPanel` 的同名窄接口里，控件操作只发生在
  拥有对话框的对象中；座位/床铺读成 `app::SeatChoice` 值快照后再投递网络线程。
  注释与实现现在一致，不再是「声称纯逻辑、实际写控件」。
- **设置页收敛存储入口**：`SettingDialog` 的 62 个局部 `ConfigStore` 实例改为
  唯一成员 `m_settings`，所有槽通过 `core::ConfigStore &setting = m_settings`
  写入；写入仍只走 `ConfigStore::setValue()`，不再每次构造 `QSettings`。
- **车型显隐封装**：`trainTypeShowVec` 由 public 字段改为 private
  `m_trainTypeShowVec` + `setTrainTypeVisible()` 写入口 + `visibleTrainTypes()`
  只读快照；MainWindow 通过访问器读取。筛选分组随后从一般设置页独立为
  `FilterDialog`，该封装与 `filterChanged` 一并归它所有。
- **主窗口成员收口**：`MainWindow` 的成员块（原 116-158 行）全部移入
  `private`，外部只能经原有窄方法交互；构造接线仍在窗口内部完成。
- **机器门禁**：新增 `scripts/check_ui_boundary.py` 并接入 `build.sh`，含 selftest：
  禁止 presenter 再出现对话框类型/控件调用、强制四个回调存在与注释一致；
  禁止旧 `trainTypeShowVec` 直写与局部 `ConfigStore`；检查 MainWindow 成员
  必须在 private 区。
- **仍属后续**：`SettingDialog` 的约 80 个 `connect` 与 1600 行体量未拆成
  `SettingsView` / `NotificationService` / `GrabModePolicy`（完整 9.6 仍待做）；
  本批只修掉被评审点名的边界穿透与注释失实。**（整页拆分已在第四十二批完成。）**


### 第三十批：轮询节奏与按时刻触发彻底分离（第 18 条）

针对评审 9.4 / H5 残留：`EFIXEDTIME` 一个枚举值同时承担「1 秒轮询、15 次后
回落」和「按时刻触发」两种语义；设置页把它标成“定时抢票模式”，
`GrabController` 又在启动抢票时读单选按钮并反向 `setQueryTicketMode()` 改用户
设置（还落盘）。改动：

- **枚举改名而不改值**：`EFIXEDTIME` → `EFASTINTERVAL`，显式固定数值 4（旧配置
  原样兼容），注释写明它只描述轮询节奏；`ECUSTOM = 5` 保持。两个历史值
  `ELONGINTERVAL` / `ESHORTANDLONG` 也固定数值，仅供旧配置读取。
- **控制器只读配置模型**：`GrabController` 不再接收 `SettingDialog*`，不再调用
  `setQueryTicketMode()` / `is*Mode()`，轮询节奏只从
  `ConfigData::grabSetting.grabMode` 读取；构造函数与 MainWindow 接线同步收紧。
  这样“用户选的模式”只有用户能改，控制器没有改写入口。
- **15 次回落改为运行期状态**：`m_fastIntervalRounds` /
  `m_fastIntervalFallbackNotified` 只影响本次抢票的间隔（前 15 次 1 秒，之后
  本轮 3 秒），开始/结束时复位，并只提示一次；不再写 `grab_mode`。
- **定时排队不碰模式**：`fixedTimeGrab` 命中未来时刻时只启动定时器并提示
  “刷票模式保持不变”；即时启动分支删除“自动切换为默认模式”的回写。
- **设置页去掉改写接口**：删除 `isShortMode/isRandomMode/isFixedTimeMode/
  isCustomMode/setQueryTicketMode` 五个不再有调用方的方法，单选按钮改名
  `fastIntervalRb`，文案改为“高频模式(间隔1秒，连续15次后本轮按默认间隔)”。
- **测试与门禁**：`tst_config` 增加“旧值 4 = EFASTINTERVAL 且不等于
  fixedTimeGrab”“勾选定时触发也不改 grab_mode”两条隔离断言；新增
  `scripts/check_grab_mode.py` 并接入 `build.sh`，禁止旧符号回潮、禁止
  GrabController 写配置或依赖 SettingDialog。


### 第三十一批：`NetEvents` 拆分（S16 / 6.7）

`NetEvents` 名义上是网络事件总线，实际混着三类职责：14 个信号里 8 个是
“请界面做某事”的 UI 命令，3 个是网络度量，且整个 `.cpp` 只有计数快照与
小时差值的 `QTimer`。更严重的是 `grabToggleRequested/musicToggleRequested`
以 toggle 语义跨线程投递：排队期间用户手动停止后，订单成功的 toggle 会再
把它翻回开始；订单成功与登录失效同轮各发一次则连续翻转两次。

改动分四层：

- **指标独立**：`NetMetrics` 接手 `inc()`、`sample_/snapshot_`、小时快照定时器，
  以及 `statisticsUpdated/delayUpdated/networkQualityUpdated`。UI 只通过
  `QueuedConnection` 收值拷贝，不跨线程读 `sample_`。`ProtocolClient` 的注入从
  “HTTP + 事件总线 + 日志”变成“HTTP + 指标 + 日志”，`netStatInc()` 走指标对象。
- **事实回到各服务接口**：`ILoginService` 加 `loginMessage/loginStateLost`，
  `IQueryService` 加 `sessionExpired/infoMessage/frozenTrainChanged`，
  `ISupportService` 加 `stationNamesReceived/midStationNotificationRequested`；
  `IOrderFlowService` 改为 `QObject` 并声明 `orderSucceeded/orderFailed/
  candidateFinished/mailReady/wxNotifyReady`。`UiMessageType` 与
  “Warning/温馨提示”文案移出 net，弹窗样式由界面决定。
- **app 层翻译**：`AppController` 位于 `app/ui`（分层门禁禁止 `app/` 直接依赖
  `app/ui/`），把事实翻译成 `GrabController::stopGrab()`、
  `MusicController::playMusic()` 等**幂等**动作；两个控制器新增 public 幂等槽，
  原来的 toggle 仍只服务于用户点击。跨线程排队导致的反向翻转由此消失。
- **通知脱离对话框**：`NotificationService` 拥有 SMTP 发送、超时定时器与微信
  状态回执；`SettingDialog` 只编辑配置并展示状态，订单通知不再取决于设置页
  是否存活。

`netevents.h/.cpp` 已删除，构建清单、分层白名单与文档同步更新。
Qt 6.9.3 + MinGW 13.1 全量构建零警告，9 套件 244 用例与 9 项静态门禁全通过。

## 第三十二批：按构建单元 → 职责边界 → 变化原因重排目录

`include/` 与 `src/` 保持**同构镜像**：实现头仍留在 `include/<layer>/<子域>/`，
靠 `scripts/check_mirror.py` 保证「每个 `src/.../x.cpp` 都有 `include/.../x.h`」，
白名单只有 `main.cpp` 与 5 个按职责拆开的实现文件。

- **零风险批**：`tests/` 按 `core/` + `net/` 分组并让每个套件自包含（`tst_*.cpp` 与 `.pro` 同目录）；
  `resources/` 收拢 images/ui/qss/qrc；文档进 `docs/`。`music/` 有意保留根目录——
  `config_bindings.cpp` 写死了运行时相对路径 `music/preset%1.mp3`，不能随编译资源搬动。
  `completeedit.h` 改名 `completeredit.h`，`data_paths.cpp` 补同名头。
- **app 批**：`ui/widget/` 按视图/代理/控制器/流程拆到 `views/`、`presentation/`、`flows/`；
  顶层归 `shell/`、`state/`、`services/`；`src/chart` → `src/app/charts`，
  `src/utils` → `src/app/platform`。门禁 `layer_of()` 删掉 chart/utils 两个"层"，
  `platform/` 保留「不得依赖界面或 net」的单向规则。
- **core/net 批**：`core/net` → `core/protocol`（消灭与 netlib 同名的歧义），
  `core/data` 拆 `config/` + `session/`，`core/analysis` → `selection/`；
  net 按 `transport/common/contracts` + 六个协议域分目录，`networkstack.*` 留根。
  `UI_NET_ALLOWED`、`DATA_LAYER`、`COMPOSITION_ROOT`、`MAINWINDOW_HEADER` 及四个门禁脚本的硬编码路径同步。
- **收尾**：`12306.h` 拆两半——83 个协议端点常量进 `net/common/endpoints.h`，
  `SM4_KEY_SECRET` 进 `core/protocol/sm4key.h`（第三十七批从 `core/domain/app_constants.h`
  移过来的：它是协议密钥，不是 domain 概念）；4 个 UI 文件对它零命中，直接删死 include。
  新增第 10 项镜像门禁。`build.sh` 的测试扫描改为按源码套件映射（每个套件必须恰好 1 个 exe），
  并在源码比 exe 新时强制重建，避免清理被安全策略拦下后用陈旧二进制报通过。

**未做**：命名空间细分（`core::config`、`net::transport`、`app::presentation` 等）需要改全部
`namespace core/net/app` 的引用点，与目录镜像没有编译依赖，单独一批处理。

全量构建零警告，9 套件 244 用例与 10 项静态门禁全通过。

## 第三十三批：关停门闩原子化 + 配置快照按版本发布

`NetworkExecutor` 原来有三个隐含契约：关停标志靠时序、投递前隐式发布配置、每次投递
全量深拷贝配置。这一批把它们分别变成类型保证、显式装配和按需拷贝。

- **数据竞争**：`m_shutdown` 是裸 bool，`post()` 在界面线程读、`markShutdown()` 在网络线程
  写（`NetworkStack` 的析构由 `main()` 用 `BlockingQueuedConnection` 投递），是标准的 C++ UB；
  此前只靠「先删 MainWindow、再 shutdown」的时序约定避开。改为 `std::atomic<bool>`
  （acquire/release），并删掉零调用点的 `isShutdown()`。门闩检查做两遍：第一次挡住关停后
  才发起的命令，第二次在**网络线程执行已排队任务前**，挡住「检查通过但排队期间才关停」
  的窗口——atomic 消除的是 UB，单次检查仍会让已排队任务碰上正在析构的协议对象。
- **解耦**：`post()` 不再 include `core/config/appconfig.h`，也不再直接调 `publish()`。
  新增 `setBeforePostHook(std::function<void()>)`，由组合根 `NetworkStack` 在构造期注入
  `AppConfig::ensureFresh()`；钩子只在跨线程投递前、调用方（界面）线程执行，同线程直接
  执行与关停后丢弃都不调用。30 个 `post()` 调用点零改动。这样调度器只认一个
  `std::function`，不再隐式依赖「调用方必须在界面线程」——`publish()` 的
  `Q_ASSERT(onGuiThread())` 在 release 下会消失，而它深拷贝活对象那一步本身无锁
  （`QWriteLocker` 只保护快照指针的 swap），从错误线程调用就是真实竞争。
  另外 `publish()/ensureFresh()` 在断言之外补了运行期拒绝：release 下从非界面线程
  调用只告警并返回，不会无锁读活对象，也不读非原子的版本计数。
- **按版本 COW**：`AppConfig` 加 `std::atomic<quint64> m_revision` 与 `ensureFresh()`：
  版本未变就直接复用已发布的 `shared_ptr<const ConfigData>`（快照不可变，共享安全），
  变过才 `publish()` 深拷贝。两个活对象写入口都必须标记版本——
  `noteExternalWrite()`（经 `ConfigStore::setValue`）与 `ConfigData::setStationCodes()`
  （站点三字码是没有配置键的运行期派生量，最容易漏，漏了网络线程会一直读旧码）。
  构造末尾把已发布版本对齐到当前 revision，避免第一次调用白拷一次。
- **防回流**：`check_layers.py` 新增 `contract_guards()`：调度器两个文件不得出现
  `AppConfig/ConfigData/ensureFresh/publish`，`configdata.cpp` 必须保留 `noteModelMutation()`。
- **取舍**：没有采用「把发布移到 presenter/controller 命令边界」——30 个 `post()`
  分散在 dialogs/widgets/flows/services/shell，搬迁要改全部调用点，且只是把深拷贝换个
  位置、次数不变，还把「发命令前必须刷新快照」变成易漏的人工约定。计划 6.8 的
  「`post()` 携带 `ConfigSnapshot`，网络线程不读全局活配置」也没做，网络线程仍读
  `AppConfig::snapshot()`，该项保持未完成。
- 测试：`tst_config` 加 2 例（未变时复用同一 shared_ptr、两类写入口都触发刷新），
  `tst_net` 加 1 例（钩子只在跨线程边界触发、关停后不触发）。

全量构建零警告，9 套件 247 用例与 10 项静态门禁全通过。

## 第三十四批：网络线程上下文对象的销毁顺序

- **问题**：`main.cpp` 原来用
  `QMetaObject::invokeMethod(netContext, [netContext]() { delete netContext; }, Qt::BlockingQueuedConnection)`
  收尾。lambda 在网络线程执行，但 `invokeMethod` 在回调返回后仍持有并访问接收者；
  「以自己为接收者的回调里 delete 自己」是 Qt 明确不建议的模式，轻则调试器报错、
  重则访问已释放内存。`delete stack` 不同——它删的是另一个对象，接收者全程存活。
- **改法**：上下文对象改由
  `QObject::connect(&netThread, &QThread::finished, netContext, &QObject::deleteLater)`
  释放。`finished` 在事件循环停止后从关联线程发出，Qt 在线程收尾阶段仍会处理
  `DeferredDelete`（官方文档明确推荐用这个组合释放线程内对象），因此对象
  **在所属线程、且一定在停线程之后**才销毁，也不再需要一次额外的 `invokeMethod`。
- **顺序统一**：`delete mainWindow` → 网络线程内 `delete stack`（它拥有
  `QNetworkAccessManager` / `CookieJar` / `QTimer`，受线程亲和性约束必须在所属线程析构）
  → `netThread.quit()/wait()` → 上下文对象随线程收尾自动释放。主线程不再 `delete`
  任何属于网络线程的对象，`quit()` 之前也不再有「删完再停」的反向动作。
- **取舍**：未采用「栈对象 + `wait()` 后随作用域析构」——那样析构时对象的亲和性
  仍指向已停止的 `netThread`，本质仍是跨线程析构（对这个无 timer、无 pending
  events 的纯 QObject 通常不出事，但不严谨）；也没在 `quit()` 前把亲和性移回主线程，
  因为 `moveToThread()` 只能从当前所属线程调用，又要再绕一层 `invokeMethod`。
  `delete stack` 同样没有挪到 `wait()` 之后：它必须在网络线程内析构。
- **防回流**：`check_layers.py::contract_guards()` 增加两条——`main.cpp` 不得出现
  `delete netContext` / `delete this`，且必须保留 `&QThread::finished` 与 `deleteLater`
  的接线。全仓排查后，自删模式只有这一处。
- **验证边界**：改动位于程序入口的正常关停路径，`tests/` 不链接 app 目标，
  无法直接测 `main()`；改在 `tst_net` 守住它所依赖的 Qt 语义——
  `QThread::finished → deleteLater` 会在 `wait()` 返回前、于所属线程销毁对象。
  退出阶段的端到端观察仍需一次「启动后关闭主窗口」的 smoke，本环境无 GUI 会话未自动执行。

全量构建零警告，9 套件 248 用例与 10 项静态门禁全通过。

## 第三十五批：订单/候补拆成两个流程控制器 + 通用状态机模板

- **问题一（上帝对象）**：`OrderFlowImpl` 同时实现订单与候补的全部逻辑，约 50 个
  请求/回包/处理方法分散在三个 cpp（合计 2400 余行）。更糟的是它同时持有两条流程的
  「轮次内状态」——排队等待秒数、查询等待时间正文、选座/选铺能力、待轮询的备选日期、
  候补截止时间的就近修正档位——而文件里的注释却写着「每轮的草稿、token、候补暂存都归
  两个 FlowContext 所有」。注释与实现直接矛盾。
  更隐蔽的是 `config()`：它在候补激活时会自动改读候补上下文的配置快照，于是「订单流程
  读到的配置」取决于「候补在不在跑」，两条流程无法独立推理。
- **问题二（复制粘贴的状态机）**：`OrderFlow` 与 `CandidateFlow` 是两份逐字复制的实现：
  `addTransition`/`reset`/`dispatch`/`enter`/`setTerminalHandler`/`notifyTerminal`/
  `canAttachAction`/`setAction`/`isActive`/`canBegin`/`canRetry` 成对出现，逻辑一致，
  只换了枚举类型；`flowretry::delayMs` 与 `RetryPolicy::delayMs` 还重复实现了同一套退避算法。
- **改法一（拆对象）**：
  - `OrderFlowController` / `CandidateFlowController` 各自持有状态机、策略、上下文与轮次
    暂存，互相不认识；共用的底座 `FlowController` 只提供协议三件套（传输/日志/指标）、
    兄弟域依赖（会话/协议状态/登录/查票/支付）与失败分流。
  - 门面 `OrderFlowService`（原 `OrderFlowImpl`）只做三件事：把界面命令分派给对应控制器、
    把控制器的事实事件转成域信号、执行「取消全部」这类必须同时作用于两条流程的动作。
    它不再持有任何一轮的状态。
  - `core::orderflow::FlowContext` 变成基类，派生 `OrderContext`（草稿快照 + 服务端凭据）
    与 `CandidateContext`（跨日期车次/旅客/候选席别）。类型上就分开了：订单动作拿不到
    候补的累积数据，反之亦然。`config()` 改为读「本流程」冻结的快照。
  - 新增 `core::orderflow::round_state.h`：`OrderRoundState` / `CandidateRoundState`
    承载全部轮次内状态，随 Begin/Resume 创建、随终态销毁。读取路径拿不到活跃轮次时只会
    读到空值，不会把上一轮的残留当成这一轮的。
- **改法二（去复制）**：`include/core/orderflow/flow_machine.h` 提供
  `template <typename State, typename Event, typename Context> class FlowMachine`。
  机器行为（动作失败改走失败边、终态钩子何时跑一次、迟到的 `Failed` 如何被拒、
  「没有失败出边的状态」能不能挂动作）只此一份实现，由 `FlowPolicy` 描述各自的终态、
  失败/取消/重入/重试事件。`OrderFlow` / `CandidateFlow` 退化成「策略 + 转移表」两份薄壳。
  退避算法只保留 `RetryPolicy::delayMs` 一份，`flowretry` 退化为纯常量。
- **取舍**：`FlowMachine` 用模板而不是表驱动的一份实现，是因为两套枚举的类型不同，
  表驱动需要把枚举降级成整数再到处转型；模板让「动作拿到哪种上下文」也变成类型的一部分。
  代价是 `flow_machine.h` 只能进头文件（不能单独编成 .cpp），接受。
- **顺带清掉的死代码**：`FlowContext::sessionId`（只写不读）、`FlowContext::token`
  （只被 clear）、`flowkeys::kToken`（生产代码从不使用）确认无引用后删除。流程身份归登录域，
  令牌归各自流程的凭据位（`OrderContext::submitRuntime` / `CandidateContext::candidateInfo`），
  不再挂在两流程共用的基类上蒙混「跨状态共享」。
- **防回流**：`check_flow_strategy.py` 增加断言——两个控制器各自必须声明
  `FlowStrategy` / 状态机 / 上下文；门面 `orderflowimpl.h` 不得再出现
  `OrderFlow`/`CandidateFlow`/`FlowContext`/`RoundState` 成员。
  `check_mirror.py` 的白名单换成新的四个拆分实现文件。
- **验证边界**：全量构建零警告，9 套件 253 用例与 10 项静态门禁全通过；
  新增用例覆盖 FlowMachine 模板在两套枚举上的行为一致、上下文类型隔离、轮次暂存的生命周期。


### 第三十六批：中间站查询去三层包装 + 传输层请求值化（P1 问题 5、6）

- **问题 5（MidStation 三层包装）**：原实现是 `MidTrainQuery → MidStationQuery → MidStation`
  三层，每层都重复 `init/start/stop/clear/isEmpty/complete/pause` 与
  `selectedSeatTypes/passengerCount`；`MidStationQuery` 为了拿 `leftTicketUrl`/`frozenTrain`
  持有 `MidTrainQuery *owner` 反向指针，而 `MidTrainQuery` 又公开 `session()`/`protocolState()`
  把共享状态所有权暴露给任意调用方——注释说"环已经断了"，`owner->protocolState()`
  却仍是一条隐式依赖。
- **改法**：三层合成一个类 `MidTrainQuery`，车次队列、车站队列与选座参数各只有一份；
  `QueryProtocolState&` 与 `SessionData&` 由组合根构造注入，`_leftTicketUrl` / `frozenTrain`
  直接读注入的引用。对外只暴露 `start(MidStationSelection)` / `stop()` / `isComplete()`：
  旧版 `clear()` + `initTrain()` + `start()` 三步收进一次调用，调用方不再判断残留。
  `NetworkStack::restartMidStationQuery()` 只负责把界面选择打包成值并投递。
- **问题 6（HttpTransport 混装）**：原文件 517 行，`post×2 / get×3 / get2×2 / anyGet×2 /
  anyPost` 共 9 个入口，重定向捕获、Referer 规则、RTT 样本与 ReplyResult 判定全挤在一起。
- **改法**：新增值类型 `net::http::HttpRequest { method, url, headers, body,
  redirectPolicy, anonymous, referer, rtt }`，命名工厂 `get/post/query/anonymousGet/
  anonymousPost` 复刻旧重载的语义；`HttpTransport` 只留 `send(const HttpRequest&, Handler)`
  一个入口，57 个调用点全部改成显式值构造。四项横切关注点拆成四个策略对象：
  `RedirectReplayer`（按原方法重放，handler 随请求走，超限交回分类层）、
  `RefererPolicy`（页面基准只读、显式 `reset()` 推进）、
  `RttTracker`（计时项注册/收口/样本汇总）、
  `ReplyClassifier`（传输错误 / 重定向 / HTTP 状态 / JSON 解析的唯一分类）。
- **取舍**：`RedirectReplayer` 不直接持有 `NetworkAdapter`，而是由 `HttpTransport` 注入
  一个回指 `send()` 的 resender。这样重定向重放仍走唯一入口，不会在策略对象里长出
  第二套请求构造逻辑；代价是构造后必须调一次 `setResender()`，可由类型保证的顺序成本接受。
- **防回流**：`tst_endpoints` 新增两条源码断言——`midstation.h` 不得出现 owner 成员 /
  `session()` / `protocolState()` 且对外只有三个方法；`httptransport.h` 不得出现旧重载，
  四个策略对象必须在场。`tst_net` 新增工厂语义用例，锁住匿名 / Referer / RTT 的
  旧重载语义不被悄悄改掉。
- **验证边界**：全量构建零警告，9 套件 256 用例与 10 项静态门禁全通过。

### 第三十七批：core 去表格/界面概念 + 协议常量归位（P2 问题 7、8）

- **问题 7（core 混入表格/UI 概念）**：`core/domain/data_types.h` 是 252 行的 god header——
  表格列枚举、位宏、用户配置、登录信息、席别优先级、候补、邮件/微信通知、支付设置全在
  一处，被 22 个文件包含；改一处就触发大范围重编译。`core/selection/train_row.h` 的
  `TrainSeatCell` 直接带 `int column`（注释写着「TrainTableColumnEnum」），`TrainFilter`
  还带着 `grabMode`/`flowBusy` 两个界面瞬时状态——core 因此知道"界面此刻在不在抢票"。
- **改法**：`data_types.h` 拆成 7 个按领域命名的头：`user_config.h`（查询意图与登录身份）、
  `grab_setting.h`（抢票策略与轮询节奏）、`candidate_info.h`（候补乘车人与车次）、
  `notify_setting.h`（邮件/微信）、`pay_setting.h`（支付方式）、`general_setting.h`（通用偏好）、
  `passenger_type.h`（票类型枚举）。20 个包含点全部改成细粒度直引，不再经过聚合头；
  顺带把过去靠 `data_types.h` 传递 Qt 头的 4 个文件补上直接 include。
- **表格布局移出 core**：新增 `core/domain/price_bucket.h` 的 `core::PriceBucket`——
  「这一格是哪个价格档位」是领域事实（「二等座的票和无座的票不是一档」是票价串本身的语义），
  「表格第几列」是展示决策。`SeatTypeInfo::tableColumn` 换成 `bucket`，
  `TrainSeatCell::column` 换成 `bucket`，`displayColumns()` 换成 `displayBuckets()`，
  `tableColumnOfPriceCode()` 换成 `bucketOfPriceCode()`（返回 `std::optional`，区分
  「未登记」与「其他档」）。列枚举与位宏整体搬进新的 app 层头
  `app/views/traintablecolumn.h`，由 `columnOfPriceBucket()` 负责档位→列的翻译。
- **界面状态移出 core**：`TrainFilter` 改名 `TrainRowRequest`，`grabMode`/`flowBusy` 两个
  界面瞬时状态换成两个显式开关 `wantExtras`（要不要算跨天历时/票价/加入已选车次）与
  `wantBookableCount`（要不要统计可预订车次）。app 层在
  `TrainTableController::present()` 里做翻译：`wantExtras = !grabbing && !flowBusy`、
  `wantBookableCount = !grabbing`——语义与旧实现逐位一致，但 core 不再认识"抢票中"。
- **问题 8（协议常量泄漏）**：`12306.h` 已在更早的批次拆成 `net/common/endpoints.h`
  与 `core/domain/app_constants.h`，UI 不再直接包含。本批把残余的两处漏光堵上：
  `SM4_KEY_SECRET` 从 `core/domain/app_constants.h` 移到 `core/protocol/sm4key.h`
  （它是协议密钥，不是 domain 概念；网络层与平台层共用一份，core/domain 不再背着它）；
  `USERAGENT` 从端点表拆到 `net/common/useragent.h`，
  `net/transport/http_request.h` 因此不必再拖进整张端点表。
  端点表里 30 个无人引用的枚举值宏（证件类型 `CARD*`、票类别 `TICKET*`、
  乘客类别 `PASSENGER*`）删除：`PASSENGERADULT` 改为 `core::PassengerType` 强类型枚举
  （`core/domain/passenger_type.h`），其余本就无人引用。
- **取舍**：`PriceBucket` 与旧表格列是一一对应的 11 档，而席别是 12 种——
  商务座与特等座同档（与旧实现一致：两格写同一列，后者覆盖前者）。
  这层"同档"关系由领域语义决定，不是表格排布的偶然，因此放 core 成立；
  若将来表格要把商务/特等拆成两列，只需改 app 层映射，core 不动。
- **防回流**：`check_layers.py` 增加三条护栏——`data_types.h` 与
  `core/domain/app_constants.h` 不得复活；`http_request.h` 不得包含端点表；
  core 全树不得出现表格列常量（`E*COL`）与界面状态名（`flowBusy`/`computeExtras`）。
  `tst_endpoints` 新增两条源码断言，`tst_analysis` 新增一条用例锁住
  `wantExtras`/`wantBookableCount` 的语义。
- **验证边界**：全量构建零警告，9 套件 259 用例与 10 项静态门禁全通过。

### 第三十八批：Analysis 收敛为 core::analysis 自由函数（P2 问题 9）

- **问题 9（全局类 + 出参 + goto）**：`class Analysis` 是全局作用域的类（`analysis.h:13`），
  不是 `core::` 命名空间的一部分；`analysisTrain(std::pair<QString,QString> &ticketStr, ...)`、
  `analysisOneTrain(QVector<...> &seatVec, ...)`、`mayCandidate(..., QStringList &messages, ...)`
  三个入口把"算出来的结果"（提交串、席别向量）和"给用户看的句子"（消息串）塞进同一个调用。
  余票矩阵是类的私有成员，调用方得记得 `initTrainTicketInfo()`；四个车次挑选方法与两个席别
  挑选方法各自复制了一遍骨架；770 行的 cpp 里还有一处 `goto again;`——条件太紧时跳回
  去掉条件重跑一轮。措辞（"正在选择席别，使用规则：…"）直接写死在 core 里，
  `SelectionContext::log` 回调是它唯一的出口。
- **改法**：`class Analysis` 与 5 个全局自由函数全部删除，改为 `core::analysis` 命名空间下的
  自由函数，输入是不可变的 `SelectionSnapshot`（车次行 + `SelectionContext` + 车站表），
  输出是显式的 `AnalysisResult`——车次、余票矩阵、席别分配、提交串、失败原因
  （`FailureReason`）、实际采用的规则，外加一串结构化事实 `AnalysisEvent`
  （采用了哪条规则 / 选了哪趟车 / 取了哪个席别几张 / 余票是否不足 / 席别有没有提交码）。
  四条车次规则合并为 `selectTrainByRule(..., TrainRule rule, ...)` 一份实现，
  五条席别规则合并为 `selectSeatTypesWith(...)` 一个 `switch`；`goto again` 换成
  "带条件跑一轮，条件太紧再去掉条件跑一轮"的两轮循环，语义逐位一致。
- **措辞下沉到 app**：core 里的 11 处中文文案全部删除，`SelectionContext::log` 回调与
  `logOutput()` 一并消失。措辞集中在新文件 `app/presentation/analysismessages.cpp`
  （`analysisMessages` / `candidateMessages` / `midStationMessage`）。net 层需要文案时
  走 `net::PresentationMessages`——两个 `std::function` 与一个纯数据载荷
  （`net/common/presentationmessages.h`），由组合根 `app/main.cpp` 接到 app 的实现上。
  中间站通知从"net 层自己拼 HTML"改成"net 层给结构化载荷 `net::MidStationNotice`，
  app 层拼正文"。
- **分析在回包线程完成（M8）**：界面发起查询时把选择模型、配置与代次冻结成
  `core::analysis::AnalysisRequest` 值快照，随查询命令投递到网络线程；
  `QueryTicket::queryTicketReply()` 在同一次回包解析里筛出可预订/候选行、补齐快照，
  直接调用唯一的 `analyzeBatch()`，然后把 `TicketQueryAnalysis`（回包 + 已筛行 + 分析事实）
  经 `QueuedConnection` 一条信号送回界面。GUI 只消费这个值对象：渲染、文案、提交草稿与
  经停补查，不再为了拿分析结果另发通知；按 generation 丢弃迟到的回包。候选流程也共用
  `analyzeBatch()`，先后与短路规则只有一份实现。`scripts/check_analysis_thread.py`
  守着「不回 GUI 通知、界面不调用分析」这条边界。
- **快照去副作用（M7）**：`SelectionContext` 的 `isTrainFrozen` / `addCandidateSeatType`
  两个 `std::function` 删除，冻结车次改为 `QSet<TrainIdentifyKey>` 值集合（app 从
  `m_frozenTrains` 拷出，net 从 `FrozenTrain::snapshot()` 拷出）；`analyzeCandidate()`
  不再一边回调写回一边把结果放进 `CandidateResult`，`discoveredSeatTypes` 成为唯一
  事实出口，由 `QueryPresenter` / `CandidateFlowController` 在分析结束后统一提交。
- **取舍**：`analyzeSingleTrain()` 原有一个 `quiet` 参数，用来压制"要不要打扰用户"的日志；
  日志通道搬到 app 层之后，core 已经不需要知道结果会不会被显示，这个参数没有存在意义，
  连同 `selectSeatTypesWith` 里的分支一起去掉——事实一律产出，要不要说由 app 决定。
  `SubmitInfo` 因此补上 `unsupportedSeatTypes`：原来"席别没有提交码"这条事实只存在于
  消息串里，现在也进了结果对象。
- **防回流**：`check_layers.py` 新增三条护栏——core 全树不得出现全局 `class Analysis`
  与那批退役的自由函数名；core 里不得出现 `goto`；core 里的中文字面量只允许协议取值
  （席别名、"有/无"、"候补/预订/起售"）与调试日志字段名，其余一律视为措辞漏回算法层。
  `tst_analysis` 全部断言改为针对结构化事实（`usedTrainRule` / `usedSeatRule` /
  `countEvents` / `pickedSeat`），不再比对中文句子。
- **验证边界**：全量构建零警告，9 套件 259 用例与 10 项静态门禁全通过
  （`tst_analysis` 50 用例，其余 8 套件 209 用例）。

Flow 渲染边界（审查第 13 条）：

- `GrabController` / `SessionFlow` / `StopStationFlow` / `UpdateFlow` 不再构造
  `QMessageBox` / `QDialog`，也不写内联 `setStyleSheet`。四个类只发意图信号：
  `confirmationRequested(title, question, FlowPromptStyle, onYes)`、`errorOccurred`、
  `loginPage*Requested`、`stopStationResultReady`；用户选择经回调回传后才推进状态。
- 新增 `app::FlowView`（`include/app/views/flowview.h`）：唯一持有 `LoginDialog`
  与渲染样式的地方。`Question` 用富文本 `QMessageBox`、`Warning` 用警告框、
  `VersionInfo` 用复用 `main.qss` 的版本对话框；停靠站表格也在这里拼装。
- 依赖收窄：`SessionFlow` 不再持有登录页；`StopStationFlow` 的行数据由
  `TrainTableController::selectedStopStationArgs()` 通过窄回调注入；`UpdateFlow`
  只认 `IUpgradeController`，`UpgradeManager`（含 `QProgressDialog`）由主窗口持有。
- 新增 `tests/app/tst_flows.cpp`：8 个用例用假 service + 假 view 验证"确认前不改状态、
  确认后迁移、停止不再询问、意图信号内容"，进程里没有 `QWidget`。
  `check_layers.py` 相应允许 tests 依赖 flow/state，但仍禁止 `app/views/` 与 shell。
- 验证：10 套件 267 用例、10 项静态门禁全通过，全量构建零告警。

审查报告 High 五条（状态所有权与信任边界）：

- **车次选择键统一**（H1）：`core::TrainChoice`（`include/core/domain/train_description.h`）
  从结构化字段（车次号/起讫站/时刻）生成选择键 `label()` 与展示文本 `displayLabel()`，
  两者同源。界面不再从展示文本反解析键位——以前 `TrainNoDialog::syncSelection()`
  把展示文本按空格切开拼键，右括号被吃掉，拼出的 "G1 (北京南 上海虹桥" 与算法用的
  "G1 (北京南 上海虹桥)" 永远不相等，用户勾选的车次对选车算法完全不可见。
  `trainLabelMatchPrefix()` 这个反解析补丁函数已删除；新增 `trainLabelBody()`
  明确"键与展示文本的公共部分"。
- **列表只有一份状态**（H4）：`DoubleListWidget` 删掉 `leftListString` /
  `rightListString` 两份影子 `QStringList`，`leftListContent()` / `rightListContent()`
  直接来自控件里的条目。条目用 `Qt::UserRole` 携带键（`DoubleListWidget::KeyRole`），
  新增 `moveLeftItemToRightByKey()` / `moveRightItemToLeftByKey()` / `rightListKeys()`，
  移动与读取都按键走，不再靠展示文本匹配。
- **通用列表控件零业务依赖**（H4 续）：`DoubleListWidget` 只认 `KeyRole` 里的 `QVariant`，
  键的相等与空值判定由 `setKeyOps()` 注入，头文件和实现都不 include 任何 `core/domain` 头，
  也不出现 `TrainIdentifyKey` / `Passenger`。具体身份统一走 `DoubleListKeyAdapter<T>`
  模板适配层（`install()` / `addLeftItem()` / `rightListKeys()` / `setContent()`），
  车次和乘车人共用同一份搬移逻辑；`scripts/check_selection_key.py` 守住这条边界。
- **等待队列的失败判定回到状态机**（H2）：`queryOderWaitTimeReply()` 原来直接丢掉
  `handleOrderCheck()` 的返回值，"重试预算耗尽"这类终态永远走不到，流程会一直停在
  `OrderFlowWaitingQueue`（`isBusy()` 恒真，计时器继续每秒发请求）。现在拆成
  `processQueryOrderWaitTimeReply()` → `applyEvent()`，与其余回包同一形状。
- **候补入口按可用边选事件**（H3）：`CandidateFlow::entryEvent(hasDiffDate)` 由状态机的
  转移表决定派 `Begin` 还是 `Resume`。`CandidateFlowWaitingDiffDate` 只有 `Begin` 边，
  以前入口按"有没有改签日期数据"反推事件，在该状态里数据必然非空，于是永远选 `Resume`
  被状态机拒掉，跨日期候补永久停滞。换代次与清上下文的副作用也推迟到确认要开一轮之后。
- **更新链硬化**（H5）：新增 `core::update`（`include/core/update/update_manifest.h`）：
  下载地址必须在允许名单内（`UPDATE_DOWNLOAD_HOSTS`）、除名单内明文主机外必须 https、
  摘要必须存在且是 64 位十六进制——"无摘要也放行"的分支删除。另加版本回滚保护
  （被重放的旧清单不装）。`UpdateFlow` 在提示用户之前先问 `IUpgradeController`
  清单能不能用，过不了就不提示也不下载。
  **剩余缺口**：清单本身仍走明文 HTTP（`CHECKUPDATEURL`），在途攻击者仍能同时替换
  地址与摘要。要闭合需要服务端提供 HTTPS 与清单签名（客户端已具备强制摘要与主机
  白名单，签名校验待服务端配合后接入）。
- **防回流**：新增 `scripts/check_selection_key.py`（车次键不得从展示文本反解析、
  影子表不得复活、对话框必须按键读列表）；`check_flow_strategy.py` 增加"失败判定必须
  被接住"一条（`handle*Check` 的返回值不得丢弃）；`check_layers.py` 的 QtCore 白名单
  补 `QCryptographicHash`。
- **验证边界**：全量构建零警告，11 套件 281 用例与 11 项静态门禁全通过
  （新增 `tst_update_manifest` 11 用例；`tst_orderflow` 42、`tst_train_description` 7、
  `tst_flows` 9）。

### 第三十九批：终态事实统一产出 + 候补快照冻结 + 抢票三态（Medium 1/2/3）

审查报告 Medium 第 1～3 条：终态失败事实没有在状态机出口统一产出、候补选择快照留在控制器
成员上没随 Begin 冻结、抢票用 bool + toggle() 兼作状态机。三条都在同一处出问题——
**「这一轮发生了什么」这件事没有唯一的出口**，于是每个调用点都自己发信号、自己判状态。

- **终态事实只有一个出口（Medium 1）**：终态钩子的签名从 `void(State)` 变成
  `void(State, core::FailureCategory)`。失败类别由失败判定处写进 `FlowContext`
  （新增 `failureCategory` / `failureDetail` 两个字段，`FlowController::recordFailure`
  是唯一写入口），钩子读走它，控制器据此发一条
  `IOrderFlowService::flowTerminated(core::orderflow::FlowTermination)`。
  `FlowTermination` 带四件事：哪条流程（`FlowKind`）、失败还是取消（`FlowOutcome`）、
  失败类别、给用户看的短说明。
  reply 解析函数里六处散落的 `emit orderFailed(...)` 全部删除（其中两处原本发生在
  「决定要不要重试」之前），`orderFailed` 信号本身也一并删除——失败只有一个通道，
  两个通道必然漂移。
  候补侧此前**完全没有**对外通知：人证核验未通过、排队超过余票、重试预算耗尽、
  候补单号缺失……这些路径现在都会走到终态钩子，界面因而能停抓票。
  `AppController` 按事实决定动作：订单失败一律停抓票；候补失败只在「只候补不购票」
  模式下停抓票（两种模式并存时候补失败后订单流程还要继续）。
  取消不是失败：目标状态是 Cancelled 时钩子一律报 `FailureCategory::None`。
- **候补快照随这一轮冻结（Medium 2）**：`CandidateContext` 新增 `GrabSelection selection`，
  Begin/Resume 时从控制器上的待用输入冻结进来，流程期间只读这一份；
  `setPassengerNames` / `setCandidateSelection` 在流程活跃时拒绝改写并记一条日志。
  控制器成员 `m_selection` 改名为 `m_pendingSelection`：它是「还没开始一轮时的待用值」，
  不是本轮的事实。界面侧相应地在**真正开始抓票那一刻**一次性投递乘车人、席别与车次
  （`GrabController::publishSelectionSnapshot`），保证三者来自同一份选择——
  否则定时抢票的待触发窗口里换掉乘车人，就会用新乘客配旧席别/旧车次。
- **抢票是三态（Medium 3）**：新增 `app::GrabState`（`Idle` / `Pending` 定时抢票已排队 /
  `Grabbing` 正在刷票）。启动与停止各有幂等入口 `start()` / `stop()`，界面入口 `toggle()`
  只做「空闲就 start，否则就 stop」。维护避让定时器改成只做维护（停这一轮 + 重新计时），
  **不再调 `toggle()`**——旧实现里后台 tick 因此获得了「从停止翻成启动」的能力：
  第一次触发是停止，4 小时后再次触发就变成了启动。
  主窗口的停止请求（`setGrabStopRequest`）也从 `toggle()` 改成幂等的 `stopGrab()`：
  「停止」的意图不该交给接收方去猜当前状态。
  界面上「是否处于抓票模式」改看 `isActive()`（含排队），与旧行为一致；
  「是否正在刷票」看 `isGrabbing()`。
- **防回流**：新增不变量四条（失败事实一个出口、候补快照随轮冻结、抢票三态、取消不是失败），
  写进 `docs/ARCHITECTURE.md` 第 5 节。
- **验证边界**：全量构建零警告，11 套件 290 用例与 11 项静态门禁全通过
  （`tst_orderflow` 42 → 45，新增终态类别、失败事实清理、快照冻结三条；
  `tst_flows` 9 → 10，新增抢票排队态一条）。

### 第四十批：席别目录成为唯一事实源 + 运行时选择退出配置 + core::analysis 拆分（Medium 4/5/6）

- **问题 4（名为单一事实表，实有三份平行硬编码）**：`core::SeatTypeCatalog` 声称是席别的
  唯一事实源，实际三处各写一份：选择对话框硬编码 12 项席别名
  （`seattypedialog.cpp:41`）**漏了「软座」**——软座在表格和算法里都支持，
  用户却在界面上勾不到，漂移已经发生过一次；`analysis.cpp:42` 自建 13 个余票字段；
  价格顺序另抄三份（两份便宜优先 + 一份贵优先，贵优先那份恰好是便宜优先的逆序）。
- **改法**：`SeatTypeInfo` 增加两种次序，与既有的 `displayRank` 一起住在事实表里——
  `selectRank`（选择对话框次序，也就是提交优先级）与 `priceRank`（价格由低到高，
  「其他」不参与）。三份名单全部由表派生：`selectableSeatNames()` /
  `namedFields()` / `priceOrderIndexes()` + `expensiveOrderIndexes()`（= 前者的逆序）。
  `SeatTypeDialog` 改读目录，名单补回「软座」，次序不变（仍是提交优先级）。
  `tst_analysis` 新增一条用例把三份派生结果与历史名单逐项对齐。
- **问题 5（死字段 + 恒假的参数）**：`GrabTicketSetting` 挂着
  `selectedPassenger` / `selectedDjPassenger` / `seatTypeCode` 三个字段，
  全仓从来没有写入点，`SessionData::whatsSelect()` 却照着读：账号里有受让人时
  判断恒为 false，三个下单请求的 `whatsSelect` 参数不反映真实选择。
  三个死字段与 `SessionData::whatsSelect()` 一起删除；`whatsSelect` 改由本轮冻结的
  命令回答（`SubmitCommand::whatsSelect()`：提交串里有乘车人才算选了乘车人），
  和本轮其余事实同源，不会被下一份查询回包改掉。
  `GrabTicketSetting` 从此只放配置——「本轮选了谁」是运行时状态，归各流程上下文冻结。
- **问题 6（888 行多职责模块 + 前置判断分叉 + 三个零调用入口）**：`core::analysis`
  一个文件里塞着选车、选席、提交串、候补分析与余票矩阵；四条车次规则各抄了一遍
  「空行/冻结/未勾选/车次号/余票计数」的扫描骨架；`selectTrain` 与 `analyze` 的
  前置判断分叉（同一个配置，一个判「没选到」、一个回落到余票充足）；
  `selectTrain` / `selectSeatTypes` / `buildSubmitInfo` 在生产代码零调用。
- **改法**：拆成三个单元 + 一个共享流水线 +
  `include/core/selection/analysis.h` 只剩组合入口：
  - `core::analysis::TicketMatrix`（`ticket_matrix.h/.cpp`）：余票矩阵的构建与计数；
  - `core::analysis::TrainSelector`（`train_selector.h/.cpp`）：车次挑选 +
    `TrainCandidateFilter` 候选过滤流水线（空行/冻结/未勾选/车次号收成一处）；
  - `core::analysis::SeatAllocator`（`seat_allocator.h/.cpp`）：在一趟车上分席别；
  - `core::analysis::SubmitFormatter`（`submit_formatter.h/.cpp`）：拼提交串；
  - `core::analysis::analyze` / `analyzeSingleTrain` / `analyzeCandidate`（`analysis.cpp`
    从 891 行降到 193 行）：只做编排，把三段事实合成 `AnalysisResult`。
  三个零调用入口 `selectTrain` / `selectSeatTypes` / `buildSubmitInfo` 删除，
  单元入口就是 `TrainSelector::select` / `SeatAllocator::select` / `SubmitFormatter::build`；
  规则解析只剩 `TrainSelector::resolveRule()` 一条路径，两个入口的分叉随之消失
  （旧 `selectTrain` 的「四条规则全关 → 没选到」判定一并作废：现在统一回落
  「余票充足优先」，生产路径行为不变）。
  `core::timeInRange` 的声明随车次挑选单元搬到 `train_selector.h`。
- **取舍**：`core::analysis` 的类型（`SelectionSnapshot` / `TrainSelection` /
  `SeatSelection`）单独成头 `selection_snapshot.h`——它们是三个单元共同的词汇表，
  和对外入口混在一起会让拆分只停在文件层面。
- **防回流**：新增不变量三条（席别只有一张事实表、运行时选择不进配置、
  车次规则只有一条解析路径 / 四条规则共享一条候选过滤流水线），
  写进 `docs/ARCHITECTURE.md` 第 5 节。
- **验证边界**：全量构建零警告，11 套件 294 用例与 11 项静态门禁全通过
  （`tst_analysis` 51 → 53，新增「三份名单由表派生」与「四条规则共享同一条过滤流水线 /
  规则解析只有一条路径」三条；`tst_orderflow` 45 → 46，新增 `whatsSelect` 跟随本轮选择一条）。

### 第四十一批：net 契约只发事实，载荷一律类型化（Medium 15）

- **问题 15（UI 命令冒充事实 + QVariantMap 载荷）**：`include/net/contracts/*.h` 上有
  11 个 `*Requested` 信号直接指挥界面——`hideQrCodeTabRequested` /
  `showQrCodeTabRequested` / `showSmsVerificationRequested` /
  `hideSmsVerificationRequested` / `hideUserNamePasswordRequested` /
  `showUserNamePasswordRequested` / `showLoadingQrCodeRequested` /
  `loadedQrCodeReceived` / `mainWindowShowRequested` /
  `passengerDialogHideRequested` / `paymentPageOpenRequested` /
  `midStationNotificationRequested`：网络线程在替界面决定长什么样
  （要不要露扫码页签、要不要弹短信验证、要不要收起乘车人窗口、要不要打开支付页），
  与本文件第 4 节「网络线程不发 UI 命令」的明文规则冲突。
  同一批里还有 8 个 `QVariantMap` 载荷（`iloginservice.h:40`、
  `iqueryservice.h:47/51/52/53`、`isupportservice.h:30/31/32`）：
  界面与流程对象自己摸 `"image"`、`"uuid"`、`"station_no"`、
  `"station_telecode"`、`"errno"`、`"pushid"`、`"verInfo"` 这些字符串键，
  键名写错只会静默拿到空值，界面还不知道自己拿到了什么。
  `docs/REFACTOR_PLAN.md` 的 6.7 却把"net 不再发 UI 命令"标成已完成——它只做完了
  `NetEvents` 的拆分，契约上的 UI 命令一条没动。
- **改法一：命令 → 事实**。契约信号全部改成陈述事实，呈现方式由 app 层决定：
  - `hideQrCodeTabRequested` / `showQrCodeTabRequested` →
    `qrCodeLoginAvailable(bool)`（服务端支不支持扫码登录这一个事实）；
  - `showSmsVerificationRequested` / `hideSmsVerificationRequested` /
    `hideUserNamePasswordRequested` / `showUserNamePasswordRequested` →
    `loginStageChanged(core::LoginStage)`（当前要账号密码还是短信验证码）；
  - `showLoadingQrCodeRequested` → `qrCodeLoadingChanged(bool)`；
  - `mainWindowShowRequested` → 并入 `loginSucceeded`（本来就是同一件事）；
  - `passengerDialogHideRequested` → 删除，由 `sessionExpired` 驱动
    （两个信号本来就在同一处连着发）；
  - `paymentPageOpenRequested` → `paymentPageReady(QUrl)`；
  - `midStationNotificationRequested` → `midStationNotificationReady`。
  `LoginDialog` 相应长出 `setQrCodeLoginAvailable` / `applyLoginStage` /
  `setQrCodeLoading` 三个"事实 → 呈现"的入口；`SelectionPanel` 改听
  `sessionExpired` 收起乘车人窗口；`SessionFlow` 不再单独听
  `mainWindowShowRequested`。
- **改法二：map → 值类型**。协议回包在 net 层就解包成 core 的值类型，
  解析只做一次，界面不再摸字符串键。新增（均为纯头 + inline `parse()`，
  与 `core/protocol/stationcodemap.h` 同一形状，因此不需要改 `corelib.pro`
  的 SOURCES 段）：
  - `core::QrCodePayload`（`include/core/protocol/qrcode.h`）：uuid + 解好的图片；
  - `core::StopStationTable` / `core::StopStationRow`
    （`include/core/protocol/stopstation.h`）：经停站表，首行的车次号/起讫站/
    车种/空调标记一并提出来；
  - `core::SaleTimeStations` / `core::SaleTimeCatalog` / `core::RelayTimeList`
    （`include/core/protocol/saletime.h`）：起售车站、缓存起售时刻、同城换乘时刻；
  - `core::WxNotifyReply` / `core::WxNotifyStatus`
    （`include/core/protocol/wxnotify.h`）：微信回执与状态，
    `wxstatus` 那层 JSON 也解到 core；
  - `core::UpdateInfo` / `core::UpdateStatus`
    （`include/core/protocol/updateinfo.h`）：更新检查结果，
    `status` 从裸整数变成具名枚举；
  - `core::LoginStage`（`include/core/domain/login_stage.h`）：登录阶段。
  这些类型跨线程传递前都要 `qRegisterMetaType`，否则排队连接会静默丢信号。
- **顺带修掉的一个真缺口**：本地登录成功（`loginCheck == "Y"`）以前只发
  `mainWindowShowRequested`：主窗口弹出来了，但保活定时器没启动、
  `initMy12306Api` 没跑、乘车人也没拉（那些都挂在 `loginSuccess()` 上，
  而它只在统一认证那条路上被调用）。现在本地登录也走 `loginSuccess()`，
  "登录成功"只有 `loginSucceeded` 一个出口。
- **取舍**：`loginStageChanged` 只描述**凭据的种类**，不描述界面有几个页签：
  短信验证是弹窗还是切换输入区，由界面决定。`qrCodeLoginAvailable(bool)`
  取代 `show/hide` 两个方向——事实是幂等的，界面自己持有"扫码入口在不在"
  的状态，重复收到同一事实不会翻出第二种状态（旧实现靠 `tabWidget->count()`
  兜底，是"恰好不翻"的巧合）。
- **防回流**：新增不变量一条（net 契约只发事实、载荷不用 `QVariantMap`），
  写进本文件第 5 节；新增门禁 `scripts/check_net_contract.py`
  （契约信号名不得是 UI 动作动词或 `*Requested`，载荷不得是 `QVariantMap`），
  接入 `scripts/gates.txt`，门禁数 13 → 14。
  第 4 节补一节"net 契约：只有事实，没有 UI 命令"，给出逐条信号清单。
- **测试**：新增 `tests/core/protocol` 套件（10 个用例）：五个新载荷类型的
  `parse()` 各自覆盖正常形状与边界（二维码 base64、经停站表有无首行附加字段、
  `"代码,站名"` 拆分、`status` 失败分支、`wxstatus` 非法 JSON、缺 `wxstatus`）。
  `tests/app/tst_flows.cpp` 的两个用例改成直接构造值类型。
- **验证边界**：14 项静态门禁全通过（新增 `check_net_contract.py`），
  `docs/PROJECT_STATUS.md` 重新生成（测试套件 17 → 18，契约声明 41 → 35）。
  全量构建与全部测试套件待跑（本批改动尚未编译验证）。

### 第四十二批：设置页按页签拆成六个分区（Medium 第 17 条）

针对评审 Medium 段 E 组「接口与分层」：`SettingDialog` 一个类里塞了六个页签的
全部构建逻辑——1367 行实现、76 行头、约 80 个 `connect`，改一个页签要在同一个
文件里翻另外五个；它同时还反向持有 `NetworkExecutor`、`LogBus`、
`ISupportService`（存了从不使用）、对外暴露一串控件指针。改动：

- **拆成基类 + 六个分区类**。新增 `app::SettingsPage`
  （`include/app/views/dialogs/settings/settingspage.h`）作为分区基类，只持三样
  东西：全设置页共用的那一个 `core::ConfigStore &m_settings`、已装载的
  `ConfigData *m_config`、以及 `app::NotificationService *m_notifications`。
  六个分区分别是 `GeneralSettingsPage`（一般设置：时间服务器、提示音乐、主题与
  匿名查询；车型/同城站/出发时间筛选已独立为 `FilterDialog`）、`GrabSettingsPage`
  （抢票设置）、`CandidateSettingsPage`（候补设置）、`NotifySettingsPage`（邮件通知）、
  `WxNotifySettingsPage`（微信通知）、`PaySettingsPage`（支付设置）。
- **分区之间不互相持有、也不互相调用**：需要跨分区的事由 `SettingDialog` 编排。
  每个分区只认自己的控件——`shortRb`/`randomRb`/`fastIntervalRb`/`customRb` 归
  抢票分区，`candidateCB` 归候补分区，`emailTestMsgLa` 归邮件分区，
  `wxNotifyLabel` 归微信分区。原来这些控件是 `SettingDialog` 的 public 字段，
  谁都能拿到指针改。
- **车型显隐归独立筛选对话框**：字头到显隐的映射只有
  `FilterDialog::setTrainTypeVisible()` 一个写入口，向量是 private，
  对外只给 `visibleTrainTypes()` 只读快照；`MainWindow` 直接读取
  `filterDialog->visibleTrainTypes()`。

- **筛选独立成页**：车型显隐、过滤同城站与出发时间区间移入 `FilterDialog`，
  入口为余票结果标题行 `refreshPb` 前的「查看•修改筛选」链接按钮；
  `filterChanged` 由 `FilterDialog` 发出，主窗口据此重过滤最近一次结果，
  「调整」链接与 `filterAdjustRequested` 也统一打开该对话框。
- **时间服务器对时信号走转发**：分区发 `GeneralSettingsPage::timeSyncRequested()`，
  `SettingDialog` 用信号到信号转发成自己的 `timeSyncRequested()`，
  `MainWindow` 那一端仍只认 `SettingDialog`——应用级动作不泄漏到分区。
- **候补结束不改配置**：候补成功/失败都不清「候补购票」勾选框——那是用户的
  持久选择，清掉会让下次启动丢失候补设置。防重复候补由运行时的
  `m_candidateSucceeded` 标志负责，不再回写配置。
- **通知回执各分区自己订阅**：`SettingDialog::wireServiceEvents()` 转发给
  邮件/微信两个分区，由它们把 `mailStatus` / `wxNotifyStatus` 接到自己的状态
  标签上。投递仍在 `app::NotificationService` 里，与设置页是否存活无关。
- **依赖收口**：`SettingDialog` 的构造函数不再收 `NetworkExecutor`、`LogBus`、
  `ISupportService`——这三个成员存了但全文件从未使用。无人调用的 `log()` 与
  两条只有声明没有定义的死方法（`setSelectedTrainNo()` /
  `setUnselectedTrainNo()`，同名实现在 `TrainNoDialog`）一并删掉。
- **薄壳**：`SettingDialog` 从 1367 行降到 79 行，头文件从 76 行降到 71 行，
  只剩「建六个分区 + 转发三个窄接口 + 一个只读快照」。
- **搬运方式**：六个页签的构建函数体是按行号原样搬过去的，不是重写——
  逐字比对确认零遗漏，差异只有两处父对象替换（`this` → 页签控件，
  因为分区不是 QWidget）与 `setTrainTypeVisible` 的调用点。
- **门禁同步**：`scripts/check_ui_boundary.py` 改为按新布局检查（薄壳 + 基类 +
  六个分区），「共享 ConfigStore 引用 ≥50 处」「车型显隐写入 ≥15 处」两个计数
  改为对 `src/app/views/dialogs/settings/` 整个目录汇总；
  `scripts/check_grab_mode.py` 的 `fastIntervalRb` 路径改指抢票分区；
  `scripts/project_status.py` 的盯住清单纳入 14 个新文件。
  `scripts/check_mirror.py` 无需改动：新目录天然满足 `src/` 与 `include/` 同名镜像。
- **验证边界**：**全量构建零告警，18 套件 417 用例与 14 项静态门禁全通过**
  （Qt 6.12.1 + MinGW 15.1.0，release，`JOBS=4`）。

### 第四十三批：编译验证发现的四处真实缺陷

全量构建第一次跑起来就翻了四个跟头——都是前面几批改造留下的、静态门禁
抓不到的问题。门禁读源码查结构，编译与链接才查得出手。

- **命名空间遮蔽**：`include/net/transport/redirect_replayer.h` 把
  `namespace core { class LogBus; }` 写在 `namespace net::http` **内部**，
  于是凭空多出一个 `net::http::core`：同文件里的 `core::LogBus`、
  `core::isRedirectStatus`、`core::resolveRedirectUrl` 全被解析到这个空壳，
  编译报「is not a member of 'net::http::core'」。
  前置声明必须写在**全局作用域**（`namespace net::http` 之前）。
  同批的 `networkstack.h` / `cookieapi.h` / `networkadapter.h` /
  `networkexecutor.h` 四个文件的 `namespace core` 都在 `namespace net` 之前，
  没有这个问题——**位置差一行，含义差一层**。
- **`_()` 宏的来源头跟着代码走**：`src/net/transport/networkexecutor.cpp`
  用了 `_(...)` 却没 include `core/domain/literals.h`。拆文件时这类
  「靠间接包含才拿得到」的依赖最容易被切掉。
- **拆文件时 Qt 控件头要逐个核对**：四个设置分区页缺 `QGroupBox` /
  `QComboBox` / `QSpinBox` / `QGridLayout`。这里有个坑：用正则聚合控件类型
  时 `QGroupBox` 与 `QCheckBox` 都以 `Box` 结尾，会被 `sort -u` 掩盖成
  「已经有了」——**控件类型必须逐个精确核对，不能靠聚合**。
- **lambda 里的同名成员要显式限定**：`notificationservice.cpp` 的 lambda 中
  `log(errorDetail)` 与「日志总线类型 `log`」同名，编译期报
  `'log' is not captured`。写 `this->log(...)` 即可。
- **链接期才暴露的 moc 登记遗漏**：`tests/app/notify/notify.pro` 把
  `lib/smtp/src/smtp.cpp` 编进套件，却没把 `lib/smtp/include/smtp.h`
  登记进 `HEADERS`，qmake 因此不生成 `moc_smtp.cpp`，
  链接报缺 `SmtpEmail::staticMetaObject`。
  **规则**：套件里编了带 `Q_OBJECT` 的 .cpp，就必须把对应 .h 登记进 `HEADERS`
  （`corelib`/`netlib` 静态库里的头不用登记，它们自带 moc）。
- **断言跟不上重构的两处**：① `tst_endpoints::redirectsAreCapped()` 断言
  `reply_classifier.cpp` 里有超限判定，但 finding 15 已把判定搬进
  `core::classifyReply`——断言跟到新事实源，并**补一条反向断言**
  （传输层不得再有第二份判定，防止分叉复活）。
  ② `tst_mailrequest::failureIsReportedOnce()` 期望提示含「登录失败」，
  但 `NotificationService` 优先取了机器码（`error` = "535"）。
  改为**人话优先**：`errorDetail` 是给人看的，`error` 是给机器看的码，
  机器码只在有码没话时单独报，或作为补充附在人话后面。
- **测试类的归属与写法**：判定函数 `core::classifyReply` 的本体在 core，
  它的行为断言就该在 `tests/core/protocol`（本批新增的套件）而不是
  `tests/net/net`。另：`QTEST_APPLESS_MAIN` **只跑一个测试类**，
  在同一文件里写第二个类等于没写（不报错也不执行）——要么合并进同一个类，
  要么自己写 main。
- **编译期自检**：改动文件不多时，先用
  `g++ -fsyntax-only -Wall -Wextra` 逐文件过一遍，一次性暴露全部编译错误，
  再上全量构建，比反复全量重建快得多。
- **验证边界**：**全量构建零告警，18 套件 417 用例与 14 项静态门禁全通过**。

### 第四十四批：安全与失败处理、观测与门禁（Medium 7～14）

前面几批改的是结构，这一批改的是**「出了事怎么办」**——失败路径的结论是否
唯一、诊断是否看得见、日志是否只有一个出口、CI 与发布是否真的守住这些。

#### 失败处理（Medium 7/8）：邮件会话一次一结论

- **每次发送一个独立会话**：原先所有发送挤在一个 `SmtpEmail` 上，
  一次失败会污染后续发送。现在 `app::MailRequestRegistry` 为每次发送建独立
  会话 + 独立计时器，用请求号把完成、超时、终止对到同一次发送上。
- **完成路径唯一**：超时与完成走同一条 `finish()`，只生效一次。
  超时之后才到的完成通知（以及反过来）被忽略——不会再出现
  「同一封邮件既收到成功又收到失败」两条互相矛盾的回执。
- **诊断出口下沉到库**：`lib/smtp` 原先直接写 `std::cerr`，release 下界面
  日志栏里什么都看不到，附件被悄悄丢掉也没人知道。现在库通过
  `setDiagnosticSink()` 把诊断交给宿主，宿主写进日志总线。
  **库不决定措辞，宿主决定**——这跟「协议层不写死文案」是同一条规矩。
- **一次会话只有一个结论**：`SimpleSmtpEmail` 增加 `sessionFinished`，
  成功之后服务器断开、失败之后又来一次 TLS 错误，都不再报第二次。

#### 更新链与回滚（Medium 9/10）

- **下载走受限写盘器**：`net::LimitedFileWriter` 限制写入路径不越出目标目录、
  限制单次写入量，下载中断不会留下半个可被当成安装包的文件。
- **启动对账**：`app::UpdateRollback` 在启动时核对「版本指针」与「待确认标记」，
  两者不一致说明上次更新没走完，按既定策略回滚。回滚逻辑不放在
  `UpgradeManager` 的安装回调里——那里只管安装，不管善后。
- **对应测试**：新增 `tests/app/rollback`（启动对账）与
  `tests/net/download`（受限写盘）两个套件。

#### 日志出口与脱敏（Medium 11/12）

- **日志只有一个出口**：`core::LogBus` 是界面日志栏的唯一来源。
  为了既守住这条不变量、又不让调用点失去 `<<` 的手感，新增
  `core::logLine()`——它用 `QDebug` 拼行，但**不再自己往 stderr 写**，
  拼好的整行交给 `LogBus`。
  **这一点在 release 下尤其要紧**：`QT_NO_DEBUG_OUTPUT` 会把 `qDebug`
  编译掉，用 `qDebug` 记的东西在发布版里直接消失。
- **脱敏门禁 + 自测**：新增 `scripts/check_log_sinks.py` 守着「日志只从
  LogBus 出站」，配套 `scripts/selftest_log_sinks.py` 自测门禁本身有效
  （门禁也得能被测，否则它坏了没人知道）。

#### CI 与发布跑全部门禁与测试（Medium 13）

- **发布流水线加了闸门 job**：`release.yml` 新增 `verify` job，跑
  `scripts/run_gates.py` 与全部测试套件；两个打包 job 都 `needs: verify`。
  **评审指出发布流水线完全不跑测试与门禁，tag 可以发布一个测试未通过的
  提交**——现在过不了闸门就出不了包。
- **门禁清单只有一份**：`scripts/gates.txt` 是唯一清单，本地
  `scripts/build.sh`、PR CI（`build.yml`）与发布流水线跑的是同一份，
  不会各自漂移。

#### 架构文档同步（Medium 14）

- 本批与前几批的改动同步进 `ARCHITECTURE.md`（第四十一～四十四批），
  `REFACTOR_PLAN.md` 的批次表与门禁清单同步重写。
- `docs/PROJECT_STATUS.md` 由 `scripts/project_status.py` 生成并被门禁守着
  （「清单与代码不一致」直接判失败）——**文档不再靠人记得更新**。

#### 登录流程状态机（批次 14）

- 登录不再是「回包函数调下一步请求」的隐式调用链。`core::loginflow::LoginFlow`
  复用订单流的 `FlowMachine`：本地密码、UAM、短信、扫码四条入口在
  「POST `/otn/login/userLogin` → uamtk → uamauthclient → `/otn/login/conf`」合流，
  `LoginSucceeded` 只有一个落点。
- 本地端点回 `uamflag=1` 时在同一轮内换编码重走 UAM 前置校验；扫码轮询与
  取码退避都是自环，不会被迟到回包推回起点。回包判定抽成 `judge*()` 纯函数，
  `LoginClient` 的 `*Reply()` 只发布事实并派事件，发请求只写在状态机边动作里。
- `LoginContext` 不复制明文密码：一轮内读流程开始时冻结的 `ConfigSnapshot`；
  `ILoginService` 收掉 `userLogin()`/`passportUamtk()` 单步动作，改暴露
  `loginFlowState()` 与 `loginFlowStateChanged()`。界面在扫码授权后只停轮询，
  不再驱动登录的下一步。
- `check_login_flow.py` 同时守浏览器抓到的 JS 契约与状态机形状（回包不直调请求、
  `dispatch()` 只在 `advance()` 里），已用临时探针负向验证。
- 会话失效只有一个 conf 重探入口：`initMy12306ApiReply()` 只发布 `loginStateLost`
  事实，`LoginClient` 排队后用 `canBeginConf()` 判断是否重新探测。排队既等边动作
  落定状态，也避免保活回包在登录流程中途派 `BeginConf` 打断本轮登录；
  `NetworkStack` 只处理订单流收尾，不再重复调 `getLoginConf()`。
- conf / uamtk-static 属于后台自检，用户切到扫码页时允许 `BeginQr` 抢占
  （`LoginProbingConf`/`LoginCheckingUam` → `LoginFetchingQr`）。抢占后自检回包
  虽仍能更新 `LoginConf`，但 `getLoginConfReply()` / `uamtkStaticReply()` 会按
  当前状态拦住事件派发——取码态自身也有 `Succeeded` 出边，只靠状态机会把
  迟到的 conf 成功回包误当成取码成功。

#### 验证边界

**全量构建零告警，21 套件 435 用例与 17 项静态门禁全通过**
（Qt 6.12.1 + MSVC2022，Release）。

### 第四十五批：抢票清单纳入候补与支付状态

- 右侧「抢票清单」按「必填条件 / 可选步骤」分组：乘车人、车次、席别必填；
  选座/铺、候补购票、主动支付可选。候补与支付原先只在设置页里藏开关，
  用户看不出它们也是抢票流程的一步；现在清单里有状态行与「编辑」入口。
- 开关仍在 `CandidateSettingsPage` / `PaySettingsPage`：切换即写 `ConfigService`
  的 `kCandidateSettingCandidateTicket` / `kPaySettingActivePay`，并发
  `optionalSettingChanged()`，经 `SettingDialog` 转发给 `MainWindow`，由
  `SelectionPanel::refreshOptionalState()` 重读配置刷新只读状态文字。
  清单只展示「启用 · 优先候补」等摘要，绝不回写配置。
- 「只候补不购票 / 优先候补 / 强制候补」三个细项决定摘要里的模式文字，
  写完配置也发 `optionalSettingChanged()`；漏发会出现设置页已切到
  「强制候补」而清单仍显示旧模式的问题。
- 清单的「编辑」只发 `settingsPageRequested` 意图，`MainWindow` 转给
  `SettingDialog::showSettingsPage()` 落到对应页签。候补结束不改「候补购票」
  配置，勾选框状态保留到下次启动。
- 分组标题已表达必填/可选，行名与摘要不再重复标「必填」；必填校验仍由
  `SelectionPanel::focusField()` 的红色标记承担，不依赖文案。
- `QTableView::item:hover` 的浅色背景会盖掉选中底色，而 `IconDelegate` 自绘列
  在选中时用 `HighlightedText`（白色）画字，叠加后白字白底看不见；新增
  `QTableView::item:selected:hover` 显式保持选中底色与白字。
- `QComboBox` 原来沿用 Qt 示例的灰色渐变样式，与界面其他控件的浅蓝描边白底
  不一致；改为同色系白底 / `#C7DCF0` 边框 / 6px 圆角 / 蓝色文字，弹出项同色系。
- 自动刷新间隔框保留标准 `::drop-down` 箭头（14px），靠紧凑 padding 与去空格
  文案把宽度由 78px 收到 62–66px；实测文字区 39–43px，完整容纳 36px 文本，
  箭头位于右侧且不被裁切。曾尝试用 `background-image` 画箭头并隐藏
  `::drop-down`，Qt 却把背景箭头画在左侧、右侧箭头被裁掉，已回退该方案。
- 设置对话框左侧分类不用 `QTabWidget::West`：Qt 会把页签文字旋转 90° 竖排，
  QSS 改不了方向；现改为 `QListWidget#settingsCategories` + 隐藏 tabBar 的
  `QTabWidget`，文字天然横排。两边只同步当前项，`showSettingsPage()` 仍按
  页签文字定位对应分区，不复制页面内容。

### 第四十六批：CDN 节点调度（本地 CONNECT 代理）

- 设置对话框新增「CDN 设置」分区：启用开关、代理端口（默认 8899）、按行粘贴
  的 IP 列表。IP 文本只写 `ConfigService`，「应用节点」才发 `cdnConfigChanged()`；
  开关/端口变化立即发通知，关闭时主窗口仍投递一次，保证网络层停掉子进程。
- 配置键集中在 `config_keys.h`：`cdn_proxy/enabled`、`cdn_proxy/port`、
  `cdn_proxy/ip_list`，三者都在 `configFields()` 声明；设置页不解析 IP、不启动进程。
- `net::cdn::parseConfig()` 属于协议层：一行一个 IP，忽略空行与 `#` 注释，去重，
  拒绝非法地址/环回/组播/广播，最多 64 个；端口越界回退 8899 并写日志。
- `NetworkStack::applyCdnConfig()` 是网络线程唯一入口：解析、探测后交给
  `net::cdn::Controller` 管理子进程（配置变化通过 stdin 管道下发，端口变化才重启；
  父进程消失时助手随管道 EOF 退出）。**切换 CDN 不会清 QNAM 连接缓存**：该 API 会
  销毁 QNAM 内部网络线程并中断在途请求，ProxyFactory 按请求动态读取 Runtime 即可。
  子进程参数携带端口
  和通过探测的 IP 列表；配置变化即重启，关闭时 terminate 后 kill 兜底。
- `net::cdn::ProxyFactory` 只把 `kyfw.12306.cn` 解析成 `127.0.0.1:<port>` 的
  HTTP 代理，其他主机（含本地代理地址）一律 `NoProxy`。不调用全局
  `setUseSystemConfiguration()`，避免影响其他 QNAM。URL、Host、SNI、证书校验、
  Cookie 域与重定向全部保持原样。
- `cdnproxy/` 是独立可执行文件子项目，位于项目根目录，构建后放到 app 同目录。它只监听
  `127.0.0.1`，接受 `CONNECT kyfw.12306.cn:443`，按给定 IP 顺序尝试连接，
  连上后回 200 并双向转发字节；不解密 TLS、不缓存响应。子进程的 stdout
  诊断由 Controller 转进 `core::LogBus`，不产生第二个日志出口。

### 第四十七批：CDN 节点先探测再用（恢复历史测速语义）

- 历史实现里 `Cdn::startTest()` 对每个节点用 `QSslSocket::connectToHostEncrypted()`
  连 443、`setPeerVerifyName("kyfw.12306.cn")` 校验证书，3 秒超时，
  `encrypted()` 到达才算可用。重构时这段被删掉，用户填什么 IP 就交给代理什么 IP。
- 新增 `net::cdn::Prober` 恢复同一语义：并发对每个候选地址做 TLS 握手，
  SNI 用域名、证书按域名校验；`errorOccurred` / `sslErrors` / 超时一律淘汰，
  只按输入顺序回传可用地址。生产路径用系统 CA 证书，不忽略证书错误。
- `NetworkStack::applyCdnConfig()` 的顺序改为「停旧代理 → 探测 →（不清连接缓存）→
  只把可用节点交给 Controller」。探测期间请求走直连，未验证的节点不先接流量；
  `generation` 计数让连续配置变化和关闭操作作废上一轮探测，迟到结果不能启动代理。
- 探测汇总（通过数/总数、前 8 个失败 IP）写进 `core::LogBus`；设置页提示
  「先做 TLS 可用性测试，只有可用节点交给代理」。`Prober` 支持注入探测函数，
  `tst_cdn` 用确定性注入覆盖可用过滤、取消和多轮覆盖，另用真实 TLS 路径测超时。
- CDN 设置页新增「测试节点」按钮，只探测不启用：`CdnSettingsPage::cdnTestRequested`
  经 `SettingDialog` 到主窗口，由组合根投递到 `NetworkStack::testCdnNodes()`；
  探测使用独立的 `m_cdnTestProber`，不会停掉正在运行的代理。结果通过回调
  排回界面线程，`SettingDialog::showCdnTestResult()` 在页面内显示
  「x/y 可用」及可用/不可用 IP 摘要。

### 第四十八批：代码评审高优先级修复（H1-H5）

- **H1 查询单飞/重定向竞态**：新增 `net::http::RequestHandle`，随 `HttpRequest` 按
  `shared_ptr` 沿重定向链传递，每跳由 `HttpTransport::send()` 更新为当前活动 reply；
  取消时 `abortActive()` 命中的是重放后的真实在途 hop，而不是已结束的首发 reply。
  `RedirectReplayer::replay()` 改为返回真实 reply（一等公民）。
  `QueryTicket` 把每轮的输入、取消标记、token、句柄装进独立 `TicketQueryContext`，
  由回包 handler 按值持有；`queryTicketReply()` 先做 context 身份校验，迟到回包
  （含重定向重放）直接拒绝，绝不释放别人的单飞名额或用别人的输入做分析。
- **H2 SecretStore 守卫与提交重入**：`runSecretTask()` 超时不再提前 `unlock()`，
  守卫改由绑定在 worker 完成信号上的 `guardWatcher` 释放——守卫随任务存活，
  超时只让等待方拿到失败。`AppConfig::commitNow()` 加 `m_committing` 护栏，
  嵌套事件循环里的重入只标记 `m_commitPending`，外层提交结束后补一次，
  不再在 `saveToStore()` 循环中途重写同一份模型。
- **H3 升级杀死新版本**：`UpgradeManager::startProcess()` 改用
  `QProcess::startDetached()`，新版本与宿主彻底解耦，成功/失败路径都不留
  `QProcess` 实例。析构里断开 watcher 回调后按 `isFinished()` 做有界等待，
  卡死任务不再永久拖住退出。
- **H4 零结果卡忙态**：`QueryPresenter` 新增单一终态信号 `querySettled()`，
  有结果、零结果、下单成功后丢弃都会发一次；主窗口只在它的处理器里清忙态、
  停看门狗。忙态不再依赖"有数据"这个副产物；迟到（代次过期）回包不发终态。
- **H5 配置读路径 qFatal**：新增 `AppConfig::liveDataForRead()`，非 GUI 线程返回
  空指针而非走进 `data()` 的 `qFatal`。`ConfigStore::value()` 写挂起路径与
  `isPersistableKey()` 都改走它，非 GUI 读安全回落到磁盘/默认值，进程不再因
  工作线程偶发读配置而 abort。

### 第四十九批：代码评审中优先级与卫生修复（M1–M9 + 低优先级）

- **低优先级**：修正升级进度 `%10` 格式串为 `%9`；`train_row_fields` 的越界告警去抖标记改
  `std::atomic<bool>` 消除数据竞争；扫码加载动画的 `QMovie` 设 label 为父对象（析构级联释放）
  且在移除扫码页签前主动停止。`iqueryservice.h` 的线程契约在 H1 批次已修正，无需重复改。
- **M8 临时文件死参数**：`TempFileRegistry::add(file, timeoutMs)` 真正生效——保存到期时刻，
  `add()`/`sweep()` 时惰性回收过期文件；PayClient 的支付页生命周期从 1s 调整为 30min
  （1s 会误删仍在展示的 `file://` 支付页，这正是旧实现不敢让超时生效的原因）。
- **M5 共享数据袋**：`QueryProtocolState` / `SessionData` 的公开字段改为访问器，
  明确标注生产者/消费者与写入域；修正"冻结车次：查票侧写入、下单侧查询"的反向注释
  （实际是下单侧写、查票侧读）。
- **M6/M7 配置契约**：`configdata.h` 如实列出两条磁盘写入路径（整份提交 vs 单键即时写），
  不再声称"只有 saveToStore 落盘"；脚本门禁降级为额外防线说明。
- **M1 线程契约强制化**：`QueryTicket` / `PayClient` 的每个网络命令入口加
  `requireNetworkThread()`（debug 断言 + release 告警拒绝），把 IQueryService/IPayService
  的注释承诺变成代码事实；界面菜单直连支付服务改为显式 `NetworkExecutor::post()`，
  不再靠 connect 的 context object 隐式转线程。
- **M2 配置注入边界**：投递前钩子与快照提供者都由 `app/main.cpp` 组合根构造并注入
  `NetworkStack`；net 层不 include `core/config/appconfig.h`、不触达 `AppConfig` 全局单例。
  net 域统一用 `ProtocolClient::ConfigSnapshot`，经 `configSnapshot()` 读配置，未注入时
  返回默认快照，脱离单例也能单测。钩子返回 bool：非界面线程拒绝刷新快照时由
  `NetworkExecutor` 记一条可诊断日志（任务照常执行，调用方知道快照可能过期）。
- **M4 core 去 QTimer**：新增纯接口 `core::orderflow::FlowTimer`（无 Qt 依赖），
  `FlowStrategy` 改为通过注入的工厂获取计时器，不再 include QTimer / 持有 QObject*；
  net 层 `net::orderflow::QtFlowTimer` 用 QTimer 实现并挂在控制器线程。
- **M3 MainWindow 拆分（部分）**：抽出 `app::QuerySessionController` 持有查询代次与
  单飞占位状态，代次推进/终态身份判定可独立单测；自动刷新定时器与 UI 展示仍在窗口，
  属后续继续拆分的边界。
- **M9 UpgradeManager 拆分（部分）**：抽出 `app::UpgradeLauncher` 作为可注入的
  detached 启动策略（失败返回 0、成功返回 pid、不保留进程实例），可独立测试 detached 语义；
  下载/解压流程仍在 UpgradeManager，属后续继续拆分的边界。

### 第五十批：日志栏显示侧性能修正

- **LogDock 换用 `QPlainTextEdit`**：运行日志与历史提交窗口都从 `QTextBrowser` 换过来。
  两者都设了 `maximumBlockCount(5000)`，但 `QTextBrowser` 的富文本布局在头部淘汰时会
  从位置 0 重走整篇文档（实测 Qt 5.14.2 下 5000 行约 3.8ms/行，且随行数线性增长）；
  `QPlainTextEdit` 的布局只处理变更块，同样上限下含光标操作约 0.215ms/行。
- 颜色继续写进字符的 `QTextCharFormat`，不依赖控件默认文本色；纯文本日志不再被
  `QTextBrowser::append()` 当 HTML 解析。代价是不再有可点击链接：`setOpenExternalLinks(true)`
  随控件移除，日志视图本来也按纯文本插入，没有富文本锚点。
- **只在用户本来就停在底部时自动滚动**：追加前检查纵向滚动条是否在底部，是才
  `setTextCursor()` + `ensureCursorVisible()`；用户向上翻看时不再被每行强行拉回。
- 两个控件沿用 QSS 的 `QPlainTextEdit` 家族规则获得边框/焦点样式，不影响设置页的
  IP 输入框；对象名 `logBrowser` / `logHistoryBrowser` 仅用于等宽字体规则
  （`QPlainTextEdit#logBrowser` / `QPlainTextEdit#logHistoryBrowser`，I83），
  不再声称存在 `QTextEdit#logBrowser` 之类选择器。
- 过滤重放用的日志缓存 `m_logEntries` 由 `QVector<QPair<...>>` 改为
  `std::deque<std::pair<...>>`：超过 5000 行时 `pop_front()` 是 O(1)，
  不再每次 `QVector::remove(0, n)` 搬移整段（此前约 100–200KB 的 memmove）。

### 第五十一批：输入控件样式统一到当前风格

- `QDateEdit` / `QComboBox` / `QSpinBox` / `QDateTimeEdit` 不再各自散落一套样式：
  合并为一组 `输入控件家族` 规则，与 `QLineEdit` 同款——`#C7DCF0` 描边、6px 圆角、
  白底、`#16568C` 字，`hover`/`focus` 转 `#F4F9FF` + `#66A9DE`，`disabled` 灰底灰字。
  `QComboBox QAbstractItemView` 弹出项并入同组；日历内嵌 `QSpinBox` 只收紧
  padding/min-height 适配窄导航栏。
- **下拉/步进按钮区去掉方形底色**：`background: transparent` + `subcontrol-origin: border`
  + 贴右对齐，不再盖住 6px 圆角边框；箭头用现成的 `arrow_drop_up/down@14px.png`
  深灰小三角，不指定 pressed 变体。自动刷新间隔框保留 `::drop-down` 宽度约束
  （文本区容「60秒」的布局需要）。
- **`QDateEdit` 的子控件规则必须逐类写全**：Qt 不会把 `QDateTimeEdit` 的子控件
  选择器自动套到子类 `QDateEdit` 上，且 `setCalendarPopup(true)` 的日期框走
  `::drop-down` 日历按钮而非上下步进按钮——首轮漏写 `QDateEdit::drop-down` /
  `::down-arrow`，日期框便露出系统默认方形按钮。现四类控件（含日期框的日历
  与步进两种形态）均显式声明，渲染已截图核对一致。
- **日期框末尾数字被"箭头遮盖"的真因是宽度上限，不是箭头样式**：查询面板曾把
  日期框 `setMaximumWidth(110)`，110px 放不下 `yyyy-MM-dd` 文本，末尾数字被挤到
  按钮下，看起来像箭头盖住了它。调 QSS 按钮宽度/padding 治标不治本；正解是在
  `querypanel.cpp` 把宽度设为 120px（真实桌面平台截图验证文本完整显示、箭头不重叠；
  再宽则挤占同一行其他控件）。QSS 侧日期框单独收紧 `padding-right: 2px` + 16px
  按钮作为配套。
- **"不用图片画箭头"的两条路都试过，均走不通，保留图标方案**：
  1. 纯 QSS `border` 三角：Qt 样式引擎把 subcontrol 渲染成实心方块，不是三角。
  2. `QProxyStyle` 拦截箭头：箭头由 `drawComplexControl` 内部绘制，不走
     `PE_IndicatorArrow*` 原语；而且本应用设了 QSS，Qt 用 `QStyleSheetStyle`
     完全接管 complex control，连 `drawComplexControl` 都不向代理转发（实测两种
     拦截均为 0 次调用）。QSS 里一旦声明 `::down-arrow` 又会自己接管该子控件，
  代理更没机会。要纯代码绘制只能子类化四类控件重写 `paintEvent`，需改十几处
  实例化点，代价大于收益，故不采用。

### 第五十二批：CDN 地域 DNS 预设（按省 + 运营商 / 海外组）
- 需求 DSL：先预设不同地域的递归 DNS，在 CDN 页面选一个地域，用该地域 DNS 解析
  `kyfw.12306.cn` 得到该地域的 CDN 节点，加入节点下拉框。原理是 12306 的 GSLB
  依据递归 DNS 出口 IP 判断地域、返回就近节点。
- 新增纯数据契约头 `include/net/contracts/cdn_dns_regions.h`：`CdnDnsRegion`（省名/稳定 key/
  各运营商 DNS）+ `CdnDnsIspServers`（电信/联通/移动/海外）。内置 31 个省级行政区的
  三家运营商 DNS（多源交叉取一致值）与一个海外组（8.8.8.8 / 9.9.9.9）。空 key 回退
  到首项北京，未知 key 返回空。该头已按"纯数据契约"加入 `check_layers.py` 的 UI 白名单。
- **移除历史 12 台公共 DNS**：删除 `dns_a.h` 的 `dnsServers()`；`DnsResolver::start(done, servers)`
  只查传入的地域 DNS 组，空列表直接收口回调空结果，不再有公共 DNS 回退。
  `dnsServersForRegion()` 成为唯一 DNS 来源。
- 数据流：`CdnSettingsPage` 新增地域下拉框 `m_regionCombo`（填充地域名、itemData 存 key，
  选中写 `kCdnDnsRegion` 并只发 `cdnRegionDnsRequested`、不自动启用代理）→ `SettingDialog`
  → `MainWindow` → `CdnSettingsController::requestDnsAddresses()` 读 `kCdnDnsRegion` 经
  `dnsServersForRegion()` 换算服务器组 → 注入的 resolver → `CdnFacade::resolveCdnDns(done, servers)`
  → `NetworkStack::resolveCdnAddresses(done, servers)` → `DnsResolver::start(done, servers)`。
  结果仍走 `dnsAddressesReady` → `appendCdnDnsAddresses` 入节点框，并补查地理位置。
- 配置键 `kCdnDnsRegion`（String，默认空）已在 `config_keys.h` / `config_schema.cpp` /
  `config_bindings.cpp` 三处注册，UI 自管不进快照。
- **启动不再主动获取 CDN**：删除 `appruntime.cpp` 首帧后的 `requestCdnDnsResolve()` 触发；
  DNS 解析改由用户在设置页选地域时触发。恢复首项的位置补查 `requestCdnNodeLocations()`
  按需触发：仅当启动时 CDN 开关（`kCdnProxyEnabled`）已开启才在首帧补查；CDN 关闭时启动
  不查地理位置，延迟到用户在设置页勾选开启 CDN（`m_enableCb` 从关到开）时通过
  `requestLocationsForPending()` 补查，随后 DNS 新节点仍由 `appendDnsAddresses` 补查。
- 门禁 `check_cdn_dns.py` 删去 12 台公共 DNS 断言，改为守地域表（31 省 + 海外、三家运营商、
  海外 DNS）、`start()` 空列表直接收口、启动不得触发 DNS、地域信号链；`selftest_gates.py`
  夹具同步（复制列表加新头、启动触发违规反转为"重引入必红"）。`tst_cdn` 新增
  `dnsRegionTableHasAllProvincesAndIsp` / `dnsResolverUsesOnlyProvidedServers`。

### 第五十三批：修复 DnsResolver 生产路径 readyRead 的 UAF 崩溃
- 现象：实测崩溃堆栈 `QUdpSocket::hasPendingDatagrams` → `QAbstractSocket::isValid`
  → `d_func()` → `QScopedPointer::get`，崩在 `dns_a.cpp` 的 readyRead lambda。
- 根因：生产路径 `readyRead` lambda 的 `while (self->m_socket->hasPendingDatagrams())`
  在循环体内 `onReply()`。最后一条有效应答使 `m_pending` 归零并触发 `finalizeRound()`，
  后者把 `m_socket` abort + deleteLater 后置为 `nullptr`。循环回到条件判断时就在空指针
  上调用 `hasPendingDatagrams()`。海外组只 2 台服务器（m_pending 小），两条应答同批到达
  时更容易走到这条路径，把既有隐患暴露出来。
- 修复：lambda 改为捕获 `round`，用局部 `const QPointer<QUdpSocket> socket = self->m_socket;`
  持有本轮 socket，循环条件加 `socket && self->m_active && self->m_round.isCurrent(round)`。
  `finalizeRound()` 置 `m_active=false` 后下一轮条件即短路退出；QPointer 在 socket 被真正
  删除时自动置空，双保险杜绝空指针/悬空解引用，也防止旧 socket 残留数据串到新一轮。
- 门禁：`check_cdn_dns.py` 禁止 readyRead 循环直接解引用 `self->m_socket`，要求局部 QPointer
  + 代次/活动守卫；`selftest_gates.py` 新增"readyRead 直接解引用 socket 必红"夹具（144/144）。
- 验证：`tst_cdn` 25 用例全过、全套 31 个测试二进制 680 用例全过；`run_gates` 54/54。

### 第五十四批：CDN DNS 收口日志细化（诊断「0 条地址」）
- 现象：用户选国内地域 DNS 解析 `kyfw.12306.cn` 得到 0 条地址，旧日志只说「得到 0 条」，
  分不清是 DNS 服务器不可达还是应答报文中无 A/AAAA 记录。实测确认是网络环境：内网 DNS
  （10.249.x.x）下国内运营商 DNS 的 UDP 53 直连全部超时，海外组 8.8.8.8 / 9.9.9.9 可通。
  海外组能解析证明完整解析链路（发查询/事务号/CNAME/A 记录提取/回调）正常，非代码缺陷。
- 改动：`DnsResolver` 新增 `m_queriesIssued`（本轮实际发出查询数，`claimId()` 处累计）；
  `finalizeRound()` 在 `m_ids.clear()` 前先算 `unanswered = m_ids.size()`、`answered = 发出 - 未应答`，
  收口日志改为「发出 N 条查询，应答 M / 无应答 K，得到 R 条地址记录（A/AAAA）」。
  这样「全无应答」= 网络不可达，「有应答但 0 地址」= 解析/记录问题，一眼可辨。
- 门禁：`check_cdn_dns.py` 要求收口日志含发出/应答/无应答/得到四段计数；`selftest_gates.py`
  新增「收口日志缺诊断计数必红」夹具（145/145）。
- 验证：`tst_cdn` 25/25、全套 31 二进制 680 用例全过、`run_gates` 54/54。
- 说明：地域 DNS 方案依赖「能直连该地域递归 DNS」这一前提；受限网络（内网/代理拦截 UDP 53）
  下国内组不可用属预期。未加系统 DNS 兜底或自定义 DNS 组（用户本轮仅选日志细化）。

### 第五十五批：CDN 地域节点解析改为 HTTPDNS + UDP 直连双模式
- 背景：用户要求「只要拿到该地区的 CDN 节点，速度次要」，且明确 CDN 节点有时效性、不能
  静态预设。实测确认三个事实：
  1) 省级运营商递归 DNS（219.141.136.10 等）有源 IP ACL，跨网查询静默 DROP，本机全超时；
  2) 公共 DNS（114 / 阿里 / 腾讯 / 8.8.8.8 / 1.1.1.1）虽可达，但无论带哪个省市的 EDNS
     Client Subnet，权威 DNS 都返回同一小撮 IP，无法按省市分化；
  3) 腾讯 DNSPod 公开 HTTPDNS `http://119.29.29.29/d?dn=kyfw.12306.cn&ip=<客户端IP>` 走
     HTTP 80 可达，传入不同省市运营商的代表 IP 会实时返回不同地区的 CDN 节点（北京/上海/
     广东/浙江/江苏/四川/联通/移动均实测分化，93/93 组有效），且每次请求实时向权威查询，
     无静态清单时效性问题。
- 地域表扩展（`include/net/contracts/cdn_dns_regions.h`）：结构不变（31 省 × 电信/联通/移动
  + 海外组），新增纯值类型 `CdnDnsQuery`、模式常量 `kCdnDnsModeHttpDns` / `kCdnDnsModeUdp`，
  以及纯函数 `httpDnsClientIpForServer()`（从省级运营商 DNS 派生同 /24 段代表客户端 IP，
  末段 50/51）、`httpDnsClientIpsForRegion()`、`cdnDnsQueryForRegion()`。海外组无省级归属，
  两种模式都回退 UDP 直连 8.8.8.8 / 9.9.9.9。
- 解析链路：`DnsResolver::start(Result, const net::CdnDnsQuery &)` 按模式分发到 `startHttpDns()`
  或 `startUdp()`，两条路径共享 `RoundToken` 代次、3s 硬超时、事务号去重、`m_queriesIssued`
  四段计数日志与收口逻辑；HTTPDNS 用并发 `QTcpSocket` + 局部 QPointer + 代次守卫，
  `finishOne()` 统一收口，`cleanupHttpSockets()` 在 cancel/finalize 时统一回收。
  `ICdnOperations` / `NetworkStack` / `CdnFacade` / `CdnSettingsController` / `MainWindow` /
  `appruntime` 全链路改传 `CdnDnsQuery`。
- 配置与 UI：新增 `kCdnDnsMode`（`cdn_proxy/dns_mode`，String，默认 `httpdns`）并四处注册
  （keys/schema/bindings/tst_config）；设置页新增 `m_modeCombo`（`cdnModeCombo`）在 HTTPDNS
  与 UDP 直连间切换，切换后按当前地域重新解析；与 `kCdnDnsRegion` 同为 UI 自管键。
  收口日志带 `HTTPDNS` / `UDP` 模式标签。
- 门禁与单测：`check_cdn_dns.py` 守双模式契约、模式配置键四处注册、UI 下拉框、start 分发；
  `selftest_gates.py` 新增「移除 HTTPDNS 查询路径必红」夹具并更新日志锚点（146/146）；
  `tst_cdn` 新增 `httpDnsClientIpsDerivedFromProvincialDns` /
  `httpDnsRequestAndResponseParsing` / `cdnDnsQueryForRegionSwitchesMode`。

### 第五十六批：CDN 地域节点解析改为 ECS UDP DNS（省 × 运营商代表网段）
- 背景：用户要求「把 cdnDnsRegions 换成每个省份每个运营商一个代表网段，用 ECS 的 UDP DNS
  查询报文向 119.29.29.29 / 223.5.5.5 查询」。实测确认：EDNS0 OPT 的 NAME 必须是单字节
  根标签 `0x00`（写成两字节 `0x00 0x00` 会让 119.29.29.29 静默丢弃）；规范编码后，两台
  公共 DNS 均按 ECS 返回分化的 CDN 节点（北京电信 `219.141.136.0/24` →
  `101.96.159.x / 180.163.117.194`，广东电信 `202.96.128.0/24` →
  `113.96.132.73 / 119.147.118.144`），且应答的 Additional 段回显 OPT 记录。
- 地域表（`include/net/contracts/cdn_dns_regions.h`）：`CdnDnsIspServers` 改为
  `CdnDnsIspSubnet`（运营商 + 一个 IPv4 CIDR），31 省 × 电信/联通/移动共 93 条 `/24`
  代表网段（沿用原省级运营商递归 DNS 所在 /24），末尾保留海外组（空网段、不带 ECS）。
  新增 `cdnDnsServers()`（119.29.29.29 / 223.5.5.5）、`dnsIspSubnetsForRegion()`、
  `ecsSubnetsForRegion()`；`CdnDnsQuery` 简化为 `subnets` + `servers`，
  `cdnDnsQueryForRegion(key)` 统一构造 ECS 查询描述。
- 查询链路（`dns_a.h/.cpp`）：移除 HTTPDNS 路径（HTTP 80 TCP、响应解析、模式配置键与
  UI 下拉框）；`buildAQuery` / `buildAaaaQuery` 增加可选 `ecsSubnet` 参数，
  `appendEcsOpt()` 按 RFC 7871 追加 EDNS0 OPT + ECS 选项（OPTION-CODE=8、FAMILY=1、
  SOURCE PREFIX-LENGTH=24、SCOPE=0、ADDRESS=前 3 字节，主机位清零），ARCOUNT=1，
  UDP 载荷上限 1232；非法 CIDR 直接拒绝发包。
  `DnsResolver::startUdp()` 对每台服务器 × 每个代表网段发一条带 ECS 的查询，
  海外组发不带 ECS 的普通查询；保留随机事务号、来源/Question 校验、QPointer 防 UAF、
  代次与 3s 硬超时、四段收口计数日志（模式标签 `ECS` / `UDP`）。
- 配置与 UI：删除 `kCdnDnsMode`（keys/schema/bindings/tst_config 四处）与
  `m_modeCombo`；设置页仅保留地域下拉框，收口文案统一为 ECS 解析提示。
- 门禁与单测：`check_cdn_dns.py` 改为守 93 条 /24、两台 ECS 公共 DNS、OPT/ECS 编码、
  禁用 HTTPDNS 残余与 kCdnDnsMode；`selftest_gates.py` 违规十二改为「UDP 查询丢失 ECS
  选项必红」（153/153）；`tst_cdn` 替换为 `ecsSubnetsDerivedFromProvincialIsp` /
  `ecsDnsQueryEncodesEdnsClientSubnet` / `cdnDnsQueryForRegionUsesEcsAndPublicServers` /
  `dnsResolverSendsEcsQueriesToServers`（35/35）。

### 第五十七批：移除海外组并补充地域建议值提示

- 用户要求「去掉海外组，tooltips 增加说明地域仅为建议值，cdn 节点以实际获取的为准」。
- `include/net/contracts/cdn_dns_regions.h`：删除 `overseas` / 「海外」地域条目，`cdnDnsRegions()`
  仅保留 31 个省级行政区（93 条 /24 代表网段）；`CdnDnsIspSubnet::isp` 与
  `ecsSubnetsForRegion()` 去掉海外分支，未知 key（含已移除的 `overseas`）直接返回空。
- `src/app/views/dialogs/settings/cdnsettingspage.cpp`：地域下拉框与可选 CDN 节点下拉框的
  tooltip 均补充「地域仅为建议值，CDN 节点以实际获取的为准」；`check_cdn_dns.py` 同步守
  31 项地域表、禁止海外组与两条 tooltip 文案。
- 注释与单测同步：`config_keys.h`、`dns_a.h/.cpp`、`cdnsettingscontroller.cpp` 去掉海外组表述；
  `tst_cdn` 断言 `regions.size() == 31`、`overseas` 不再匹配任何地域。

### 第五十八批：代表网段归属交叉核验与纠偏

- 用户反馈「部分地域网段是错的，比如 218.30.19.0/24 实际上是北京的网段」（db-ip 归属
  `Beijing / ChinaNet Backbone Network`）。原表以公开省级运营商递归 DNS 所在 /24 直接推导，
  但部分 DNS 已迁址或地理库归属变化，导致 ECS 计税走错地域。
- 校验口径：下载 ip2region 原始分省运营商库 `ipv4_source.txt`（国家|省|市|运营商），
  生成 93 个「省 × 运营商」的精确 /24 候选池；再用 ip-api 批量接口与 db-ip 逐条核验
  地理归属，关键争议段以 ipinfo.io 复核。首轮 93 条中 db-ip 与 ip-api 一致标出 25 条误归外省。
- 替换 22 条误判网段，包括陕西电信 `218.30.19.0/24` → `218.30.160.0/24`（ip2region /
  ip-api / ipinfo 三方一致：陕西西安 AS4134）、宁夏电信 `202.100.0.0/24` →
  `202.100.114.0/24`、西藏电信 `202.98.224.0/24` → `202.98.239.0/24`、甘肃电信
  `202.100.64.0/24` → `202.100.66.0/24`、海南联通 `211.97.96.0/24` → `113.58.134.0/24`
  及 17 条移动段。替换后 93 条网段互不重复，ip2region 全部 93/93 判本省本运营商，
  ip-api 90/93 判本省本运营商。
- 剩余西藏/青海/宁夏 3 条移动段被 ip-api / db-ip 统一归广东（AS9808 集团出口的粗粒度
  归属），已遍历三省 ip2region 移动候选池均无国际库判本省者；ip2region 与 ipinfo.io
  均判其为本省本运营商，故保留并在头注释中说明数据源口径。
- `tst_cdn` 增加 93 条网段全局唯一性与陕西电信归属回归断言；`check_cdn_dns.py` 改为仅扫
  代码段统计子网数、守唯一性与禁止 `218.30.19.0/24` 回归。

### 第五十九批：ECS 代表网段归属口径统一为 ipcn.chacuo.net

- 按用户指定，省 × 运营商代表网段的归属以 `ipcn.chacuo.net` 的运营商分省表
  （`i_CHINANET` / `i_UNICOM` / `i_CMNET`）为唯一仲裁口径，不再跨库反复比对；
  头注释同步说明数据来源。
- 按该表核验 93 条网段，仅 2 条不在对应省与运营商区间内，已替换：
  天津电信 `219.150.32.0/24` → `219.150.64.0/24`、
  陕西电信 `218.30.160.0/24` → `61.134.1.0/24`。
  替换后 93 条互不重复且 93/93 全部落入 ipcn 对应省/运营商区间。
- `tst_cdn` 与 `check_cdn_dns.py` 的归属回归断言同步更新为天津电信
  `219.150.64.0/24`、陕西电信 `61.134.1.0/24`，继续禁止误用归属北京的
  `218.30.19.0/24`。

### 第六十批：按用户指定收紧 4 条代表网段

- 按用户指定更新 4 条 ECS 代表网段（均落在 ipcn.chacuo.net 对应省/运营商区间内）：
  陕西移动 `111.18.104.0/24` → `39.137.10.0/24`、
  甘肃移动 `111.11.180.0/24` → `36.138.246.0/24`、
  天津电信 `219.150.64.0/24` → `123.150.0.0/24`、
  陕西电信 `61.134.1.0/24` → `113.132.0.0/24`。
- `tst_cdn` 与 `check_cdn_dns.py` 同步回归断言，并禁止再误用归属北京的
  `218.30.19.0/24` 与 `111.18.104.0/24`。

### 第六十一批：移动运营商不再使用 111.* 代表网段

- 按 ipcn.chacuo.net 的 `移动|广西` / `移动|海南` 区间替换最后 2 条移动 `111.*` 段：
  广西移动 `111.58.138.0/24` → `39.137.138.0/24`、
  海南移动 `111.29.108.0/24` → `39.134.136.0/24`。
  至此 93 条中移动运营商已无 111 网段，且全部落在 ipcn 对应省/运营商区间内。
- `tst_cdn` 增加「移动代表网段不得以 111. 开头」全表断言与广西/海南新段断言；
  `check_cdn_dns.py` 同步禁止移动 111.* 回归。

### 第六十二批：IP 地理位置查询多接口回退链

- `iplocation.h/.cpp` 的地理位置查询从单一 db-ip 扩展为 4 接口按序回退：
  `http://api.db-ip.com/v2/free/` → `http://ip-api.com/json/`（fields 限定）
  → `https://ipwho.is/` → `https://ipinfo.io/<ip>/json`。
- 主接口 db-ip 免费额度耗尽时返回 HTTP 200 + `{"errorCode":"OVER_QUERY_LIMIT"}`，
  解析为空同样视为失败；任一接口无应答、超时、HTTP/网络出错或解析结果为空时
  请求下一接口，直到取得非空位置或回退链耗尽才收口该 IP。
- 新增 `parseIpApiLocation` / `parseIpWhoIsLocation` / `parseIpInfoLocation`
  与统一 `formatLocation`，位置文本仍为「区域 - 城市」；备选接口单次超时上限
  1.5 秒（主接口 3 秒）。代次、取消、成功 TTL / 失败负缓存契约保持不变。
- `tst_cdn` 新增 `dnsIpLocationFallbackChain` 与备选接口解析断言；`check_cdn_dns.py`
  守回退链契约，`selftest_gates.py` 新增「移除多接口回退必红」夹具；README
  与 `networkstack.h` 同步说明。

### 第六十三批：恢复 HTTP DNS 为备选方案，UI 可选 DNS ECS / HTTP DNS

- 背景：ECS UDP DNS 作为主方案保留，但部分网络环境封锁 UDP 53；恢复旧版 HTTPDNS
  作为备选方案，设置页「解析方式」提供「DNS ECS」（默认）与「HTTP DNS」两项。
- `cdn_dns_regions.h` 恢复模式常量 `kCdnDnsModeEcs` / `kCdnDnsModeHttpDns` 与
  `CdnDnsQuery::mode` / `clientIps`；新增 `httpDnsClientIpForSubnet()` 从 93 条 ECS
  代表网段派生末段 50 的同网段代表客户端 IP，`httpDnsClientIpsForRegion()` 按地域
  聚合三家运营商；`cdnDnsQueryForRegion(key, mode)` 按模式构造 ECS 或 HTTPDNS 描述。
- `dns_a.h/.cpp` 恢复 HTTPDNS 路径：`kHttpDnsHost = 119.29.29.29:80`、
  `buildHttpDnsRequest()`、`parseHttpDnsResponse()`（2xx / Content-Length / chunked /
  64 KiB 上限）、`startHttpDns()` 并发 `QTcpSocket`、`cleanupHttpSockets()`、
  `setHttpDnsEndpointForTest()`；`DnsResolver::start()` 按 `query.mode` 分发到
  `startHttpDns` 或 `startUdp`，收口日志模式标签区分 `ECS` / `HTTPDNS` / `UDP`。
- 配置与 UI：恢复 `kCdnDnsMode`（`cdn_proxy/dns_mode`，默认 `ecs`）在 keys/schema/
  bindings/tst_config 四处注册；设置页恢复 `m_modeCombo`（`cdnModeCombo`）与切换重解析，
  地域与节点 tooltip 均保留「地域仅为建议值，CDN 节点以实际获取的为准」；控制器按
  地域 + 模式构造查询描述。
- 门禁与单测：`tst_cdn` 恢复 4 个 HTTPDNS 用例并适配网段派生（40/40）；
  `check_cdn_dns.py` 改为守 ECS + HTTPDNS 双路径、双模式配置键与 UI 下拉框；
  `selftest_gates.py` 新增「移除 HTTPDNS 备选路径必红」夹具（156/156）。

### 第六十四批：IP 归属查询移除 db-ip 并追加运营商

- 用户要求位置文本直接拼上运营商、不再使用 db-ip v2 free（免费接口不返回 ISP/ASN
  且额度易耗尽）。`iplocation.h/.cpp` 删除 `kIpLocationEndpoint` 与 `parseIpLocation`，
  回退链收敛为 `http://ip-api.com/json/` → `https://ipwho.is/` → `https://ipinfo.io/<ip>/json`。
- `ip-api` 的 `fields` 增加 `isp,org,as`；新增 `pickIsp()` 按 `isp → org → as` 取非空
  运营商：`parseIpApiLocation` 读顶层字段，`parseIpWhoIsLocation` 读 `connection` 子对象，
  `parseIpInfoLocation` 读 `org`。`formatLocation()` 在「区域 - 城市」文本后拼
  ` · 运营商`，无运营商时只输出位置文本。
- 首接口超时仍为 `m_timeoutMs`（3 秒），后续接口上限 1.5 秒；代次、取消、成功 TTL /
  失败负缓存与回退语义不变。
- `tst_cdn` 重写位置解析与回退链用例；`check_cdn_dns.py` 禁止 db-ip 与 `parseIpLocation`
  回归、守 `isp,org,as` 与运营商拼接；`selftest_gates.py` 新增「位置文本丢失运营商拼接
  必红」「恢复 db-ip 免费接口必红」「ip-api 未申请运营商字段必红」（159/159）；
  README 同步说明。

### 第六十五批：时延图区分 30 分钟均值桶与逐请求样本两种横轴口径

- 修正「过去 4.5 小时」：9 个采样槽 `0..8` 是 8 个 30 分钟间隔 = 过去 4 小时；
  进一步核对发现两个 `LineChartView` 实例的数据节拍并不相同：
  - `MainWindow::delayChart` 由 `NetMetrics::delayUpdated` 驱动，来自 `RttTracker`
    每 30 分钟对所有成功 RTT 求均值，故横轴为 30 分钟均值桶，标题「过去 4 小时（每格 30 分钟）」；
  - `LogDock::m_latencyChart` 由 `NetMetrics::networkQualityUpdated` 驱动，
    `RttTracker::finish()` 每个成功请求都发一次，故横轴为「最近 9 次采样」，与 30 分钟无关。
- `linechart.h/.cpp` 新增 `BucketMode { Time30Min, PerSample }` 与 `setBucketMode()`，
  由 `refreshBucketLabels()` 统一维护横轴标题后缀、空态文案与悬停读数
  （「N 分钟前」/「最新 · 第 N 次前」），与 setter 调用顺序无关；`mainwindow.cpp`
  显式设定 `Time30Min`，`logdock.cpp` 设定 `PerSample` 并把标题改为「最近 9 次采样」。
- `check_clock_contract.py` 守两条数据链与双口径文案；`selftest_gates.py` 新增
  「内嵌时延图退回时间刻度必红」「内嵌时延图漏设 PerSample 必红」（162/162）。

### 第六十六批：多线程生命周期与关停机制整改（P0–P2）

本批针对静态评审中「跨线程对象生命周期靠约定而非机制保证」的问题逐项落地：

- **P0-1 跨线程 QPointer 数据竞争**：`NotificationService` 删掉 `QPointer<ISupportService>`，
  改用 `net::AliveToken`（`std::shared_ptr<std::atomic<bool>>`）；析构首行置 false，
  网络侧执行前判活。`check_notification_flow.py` 同步禁止退回 QPointer。
- **P0-2 关停路径**：`AppRuntime` 不再用无超时的 `BlockingQueuedConnection` 删除
  `NetworkStack`，改为「异步投递 delete + 任务末尾 quit 网络线程」；`wait(10000)`
  超时后不再让运行中的 QThread 随栈析构，而是显式 `terminate()` + `wait()` 并记录诊断。
- **P1-3 后台任务归属**：`NetworkStack::shutdown()` 去掉全局
  `QThreadPool::globalInstance()->waitForDone()`；`SupportClient` 与 `UpgradeManager`
  各自持有专属线程池与取消令牌，前者析构有界等待本模块任务，车站目录解析与写盘
  工作线程不再捕获裸 `LogBus*`。
- **P1-4 组合根职责拆分**：新增 `net::cdn::ConfigCoordinator`，接管 CDN 代次、
  探测等待、代理终态与完成回调约 150 行状态机；`NetworkStack` 保留线程校验与
  薄委托，成员手工 reset 顺序与业务状态解耦。
- **P1-5 NetworkExecutor**：`post()` 返回 bool；`beforePostHook()` 移出 `m_postMutex`
  并在返回 false 时拒绝任务（不再带旧快照执行下单）；任务执行加统一异常边界，
  不让异常穿过 Qt 事件循环。
- **P2-6 跨线程门面统一**：新增 `app::NetworkFacade` 与五个同接口 GUI 代理
  （`SupportProxy` / `LoginProxy` / `PayProxy` / `QueryProxy` / `OrderFlowProxy`），
  所有命令按值冻结并经 `postToNet` 在网络两侧判活，网络信号以 QueuedConnection
  转发；`appruntime.cpp` 只把代理交给 MainWindow，启动引导与关停均经门面。
- **P2-8 SecretStore**：提供真正异步的 `protectAsync` / `unprotectAsync` /
  `removeAsync`（结果排回界面线程回调）；新增 `SecretStore::shutdown()` 停止并
  join 懒加载的 SecretWorker，退出阶段调用，不再常驻线程。
  注意：`core::SecretCodec` 仍是同步契约（启动装载与退出整份提交依赖它），
  因此在 macOS Keychain / Linux libsecret 上，配置冷启动读密与整份提交写密
  仍可能阻塞调用线程；新界面路径应优先使用异步 API，后续可继续把配置持久化
  整体迁到后台任务+版本校验以彻底消除 GUI 冻结。
- **P2-9/10/11**：`CdnSettingsController` 析构走不发光信号的 `cancelDnsWithoutSignal()`；
  `QueryPresenter` 只按 `QuerySessionController` 登记的代次等值过滤、不再自增；
  `HttpTransport::clearConnectionCache()` 补齐 `requireNetworkThread` 守卫。

门禁：`check_network_facade.py` 新增并登记；相关门禁同步指向新归属文件；
全量 63 项门禁与 28 套测试通过。

### 第六十七批：查票结果命令分派解耦（评审第 7 条）

- 新增 `net::QueryOutcomeCoordinator`（`include/net/query/queryoutcomecoordinator.h`、
  `src/net/query/queryoutcomecoordinator.cpp`）：只依赖 `IOrderFlowService` 接口与
  一个经停补查分派回调，集中持有 `candidateFirst` 顺序、关停作废（`deactivate()` +
  `isActive` 守卫）与单条命令的异常边界；不认识 `QueryTicket`、`MidTrainQuery` 或
  `NetworkStack`，可独立单测。
- `NetworkStack::wireDomainCollaboration()` 的 `flowCommandsReady` 连接保留
  `Qt::DirectConnection`（网络线程同步执行、无界面往返延迟），函数体缩减为
  `m_queryOutcome->dispatch(commands)`；`shutdown()` 先调 `deactivate()` 再销毁。
- `check_flow_convergence.py` 与 `tst_net.cpp` 同步锁定顺序、异常隔离与取消语义。

### 第六十八批：UI 界面设计与交互评审整改

- **UI-1 通知栈**：新增 `app::ResultNoticeCenter`，结果区上方所有横幅（阻断确认、抢票状态条、成功/待支付、中止、冻结、通知投递失败）统一注册优先级、最多 2 槽、阻断态独占、TTL 与「还有 N 条提醒」折叠计数；冻结提示按剩余秒数更新并在到期后自动收起，中止与投递提醒有界显示。
- **UI-2 右键定位**：`TrainTableController::customContextMenuRequested` 先用 `indexAt(pos)` 定位并选中点击行（已在该行多选集合内则保留多选），菜单以 `viewport()->mapToGlobal(pos)` 弹出；停靠站查询在多选时禁用并提示「请先只选中一行」，不再静默只查第一行。
- **UI-4 设置保存范式**：保持自动保存，新增底部「✓ 已自动保存」反馈（`core::ConfigService::WriteObserver` 非 QObject 回调）与「恢复本页默认值」（按配置 schema 默认值恢复当前页、排除凭据键并重建该页控件）；按评审要求**不做逐项撤销**。
- **UI-5 导航去重**：移除顶栏重复「工具」菜单与查询条「起售查询」按钮，原生菜单栏作为唯一完整功能目录（「操作」菜单补齐「冻结车次」）。
- **UI-7 起售结构化结果**：`SellTimeQueryDialog` 用 `QTableWidget`（车站/起售时间/同城换乘时间参考）替代大段拼接文本，支持排序、行筛选与 Ctrl+C 复制选中行，保留 12 秒超时与代次防旧回包。
- **UI-8 状态枚举与页 ID**：`NotificationService` 新增 `DeliveryState` 与 `mailResult` 信号，设置页按枚举着色；`SettingDialog::showSettingsPage` 按稳定页索引跳转，不再匹配中文标题。
- **UI-9 响应式度量**：`MainWindow::compactWidthThreshold()` 按字体高度与查询条 `minimumSizeHint()` 推导折叠阈值；`QueryPanel` 控件宽度以汉字 em 度量设定上下限。
- 新增门禁 `check_ui_review_fixes.py`（64 项），补齐通知栈/设置反馈/起售表格单测；全量构建、28 套测试与 64 项门禁通过。

### 第六十九批：修复门面信号转发失效（运行时回归）

- **根因**：`ServiceProxy::forwardSignals()` 从 `m_impl->metaObject()->methodOffset()` 起遍历信号。
  真实的 `LoginClient` / `SupportClient` 等实现继承带 `Q_OBJECT` 的接口且自身不声明 signals，
  moc 生成的 `methodOffset() == methodCount()`（等于接口方法数），导致循环一次都不执行，
  五个代理**一条信号都未转发**：启动登录探测、站名目录、二维码与登录消息全部到不了界面；
   而 `NetMetrics` 的独立信号链路不受影响，因此实时时延表仍有数据。
- **修复**：改从 `this->metaObject()->methodOffset()`（接口自身信号区间）遍历，按签名用
  `src->indexOfSignal(target.methodSignature())` 在实现元对象中定位信号后建立
  `Qt::QueuedConnection`。同时收紧 `check_network_facade.py` 禁止退回 `src->methodOffset()`。
- **回归**：`tst_shell` 新增 `networkFacadeForwardsRealImplSignals`，用真实
  `NetworkStack` + `NetworkFacade` 验证 `loginConfProbed` / `qrCodeReceived` /
  `stationNamesReceived` 跨线程转发；此前单测只用自带 `Q_OBJECT` 的 Fake 实现，
  掩盖了真实实现的元对象形态差异。

### 第七十批：修复抢票清单启动误折叠

- **根因**：UI-9 引入的 `compactWidthThreshold()` 把查询条完整态的
  `minimumSizeHint().width()`（实测 1130px）加上 320 作为阈值下限，得到 1450px；
  默认窗口宽 1200px 与常见 1366px 都小于它，导致每次启动都按“窄窗口”自动折叠
  右侧抢票清单，即便用户偏好 `kMainWindowListVisible=true` 已保存。
  同时 `fontScale = fontMetrics().height() / 14` 的硬编码 14px 基准也不准确。
- **修复**：改为按当前字体相对默认界面字体的比例缩放 1100 基准，并以汉字 em 的 60 倍
  作为保守下限；不再把随 `setCompact()` 变化且含可收纳扩展项的查询条完整宽度计入阈值，
  消除与紧凑模式的相互依赖。默认字体下阈值为 1100，1200/1366 宽窗口稳定展开清单；
  放大系统字号或 150% 缩放时阈值随字体同步提高。
- **回归**：`tst_shell` 新增 `listPanelStaysExpandedAtDefaultWidth`，预置
  `kMainWindowListVisible=true` 与 1200 宽几何后构造 `MainWindow`，验证清单展开且
  开关文案不含“已折叠”。

### 第七十一批：修复启动时两个「开始抢票」按钮

- **根因**：`MainWindow::syncListPanelVisibility()` 用 `m_listPanel->isVisible()` 决定顶栏
  `m_compactGrabPb` 的显隐；`restoreUiState()` 期间主窗口尚未 `show()`，子部件
  `isVisible()` 恒为 false，于是顶栏紧凑按钮被错误显示，随后主窗口显示时右侧清单内
  的主按钮也可见，出现两个「开始抢票」。
- **修复**：用逻辑显隐 `listShouldShow = m_listUserVisible && !compact` 同时驱动
  `m_listPanel` 与 `m_compactGrabPb`（严格互斥），不再读取尚未 show 的子部件
  `isVisible()`。同步更新 `check_layout_responsive.py` 与 `selftest_gates.py` 断言。
- **回归**：`tst_shell` 的 `listPanelStaysExpandedAtDefaultWidth` 与
  `compactRefreshHintAndToolMenu` 均断言可见的抢票主按钮数恒为 1。
