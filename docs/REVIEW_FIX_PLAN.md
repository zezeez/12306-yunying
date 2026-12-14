# 代码评审修复计划

> **最新状态（2026-12-14）**：来源《云映（12306 客户端）代码评审报告》，问题编号 H1–H2 / M1–M4 / A1–A6，共 12 项；**12 项全部实施并通过测试/门禁**。其中 A5 经两次需求收敛后定为「只记录 Analyse（analyzeBatch）耗时，超 10ms 告警」并完成。见下方「2026-12-14 新一轮评审修复计划」与「实施记录」。
> 历史计划（2026-12-09）：来源 A1–A11、T1–T11，见本文件第 0–9 节。**两套编号相互独立，请勿混用。**

---

## 2026-12-14 新一轮评审修复计划（H/M/A）

> 来源：《云映（12306 客户端）代码评审报告》
> 评审范围：`src/` 约 4.1 万行（corelib → netlib → app），重点为跨线程契约、生命周期管理与架构分层。
> 状态：**12 项全部完成**。A5 原为「net 线程 CPU 时间预算与度量」，先改为「记录余票/候补流程处理时间」，最终按用户要求收窄为「只记录 Analyse（analyzeBatch）耗时，超 10ms 告警」后实施。下列行号是评审时位置，实施时已按实际代码核对。
> 注意：下列行号来自评审报告，实施前需按当前代码核对实际位置。

### 优先级总览

| 优先级 | 编号 | 问题 | 会话任务 | 状态 |
|--------|------|------|----------|------|
| P0 | H1 | SecretStore 跨线程解锁 + 在途计数窗口 | #4 | 已完成 |
| P0 | H2 | CDN 代理控制器端口竞争 | #5 | 已完成 |
| P1 | M1 | CDN 代理 QProcess 对象泄漏 | #6 | 已完成 |
| P1 | M2 | infoMessage 语义重载误停查询看门狗 | #7 | 已完成 |
| P1 | M3 | 登录态丢失漏处理候补流程 | #8 | 已完成 |
| P2 | M4 | FlowTimer 回调期自毁契约与 UAF 隐患 | #9 | 已完成 |
| P2 | A3 | UpgradeManager 析构后安装任务越界写入 | #10 | 已完成 |
| P2 | A1 | MainWindow 查询编排职责未收敛 | #11 | 已完成 |
| P2 | A2 | GUI 直调 net 层 `tryBeginTicketQuery` 破坏边界 | #12 | 已完成 |
| P3 | A4 | `HttpTransport::send` 缺统一线程闸口 | #13 | 已完成 |
| P3 | A5 | Analyse（analyzeBatch）耗时超 10ms 告警（需求变更） | #14 | 已完成 |
| P3 | A6 | 其他代码质量问题（4 项） | #15 | 已完成 |

### 实施记录（2026-12-14）

- **H1**：`QMutex` 换成 worker 可合法释放的 `QSemaphore`；在途计数在 GUI 投递前 +1；`waitForPending()` 改为有界等待并保留诊断日志；异常路径归还许可。补 offload 路径回归测试与门禁。
- **H2 / M1**：CDN 控制器引入显式 `Phase`（Idle/Stopping/Running），新进程只从旧进程 `finished` / 确认 NotRunning 路径启动；统一 `finalizeProcess()` 并补 `deleteLater()`；NetworkStack 的客户端配置由控制器负责重启衔接。
- **M2**：`infoMessage` 拆为 `queryFailed` / `passengerNotice`；只有前者 `settle()` 并清忙态；架构文档、测试与门禁同步更新。
- **M3**：`loginStateLost` 简化为按 `isBusy()` 判定，`handleError()` 内部同时 fail 订单与候补两条流程。
- **M4**：`FlowTimer` 接口写明"回调返回后实现对象可能已销毁"；`FlowStrategy` 延迟销毁定时器；补回调内自毁测试与专用门禁。
- **A3**：安装写入函数增加 `shouldAbort` 剪除点，`UpgradeManager` 以弱令牌在每次破坏性操作前检查宿主存活。
- **A1**：新增纯函数 `app::buildQueryRequest()` 并脱离 QWidget 单测；MainWindow 只做控件读取与 UI 副作用。
- **A2**：单飞名额上移到 `QuerySessionController` 的自有原子量；GUI 不再直调 `tryBeginTicketQuery()` / `isTicketQueryInFlight()`；新增静态门禁拦截回归。
- **A4**：net 域线程守卫收敛为单一共享实现；`HttpTransport::send()` 增加统一闸口与非 QObject 线程锚点；补跨线程 send 测试与门禁夹具。
- **A6**：删除无使用者的 `m_pendingAnalysis` 与重复 token 不变式；收紧无 `QCoreApplication` 时的 GUI 线程判定；抑制写入诊断改为进程级、互斥保护。
- **A5（需求变更）**：先由用户改为「记录余票/候补流程处理耗时」，随后进一步收窄为「只记录 Analyse 耗时」。新增 `net::ProcessLatencyGuard`（`include/net/common/processlatency.h`，steady_clock 墙钟计时，默认阈值 10ms，仅超阈值时经 LogBus 告警，文案含流程名与毫秒数）；守卫只包住 `queryTicketReply()` 中的 `core::analysis::analyzeBatch(request)` 调用，解析、选行、快照补齐与候补回包流程均不挂钩；新增 `check_process_latency.py` 门禁与自测夹具（含「候补流程新增守卫必红」），`tst_net.cpp` 补「超阈值告警/未超不刷屏」运行时用例。
- **实施中发现并修正**：A1 引入的构建器存在编译错误（`ConfigData` 命名空间、`quint64` 声明、测试日期类型），此前增量脚本未将其判为失败；已在 A4 阶段修正并重新验证。后续构建以 `build-release/build.log` 无 error/warning 为准。
- **验证方式**：`QT_DIR=... MINGW_DIR=... INCREMENTAL=1 scripts/build.sh`（增量构建 + 全部单测 + 40 项门禁 + 门禁自测），最终全部通过；`build-release/build.log` 无 error/warning。12 项全部完成。

### P0 — 必须优先处理

#### H1 — SecretStore 跨线程解锁与在途计数窗口（任务 #4）

- 位置：`secret_store.cpp:98`、`secret_store.cpp:79-88`、`main.cpp:233`
- 问题：GUI 线程 `tryLock()`、QtConcurrent worker 中 `TaskGuard` 析构 `unlock()`，违反 QMutex 必须由加锁线程解锁的契约（Windows 下 SRWLock 属未定义行为）。`inFlightCount` 直到 worker 内才 +1，任务入队到开始执行存在窗口，退出时 `waitForPending()` 可能提前返回，导致静态对象析构与 worker 并发。另有无限自旋等待，以及 `QtConcurrent::run` 抛异常时锁永久悬挂。
- 修复方向：用 `std::counting_semaphore<1>` 替换 QMutex（worker 端 release 合法），或改为 worker 内 `tryLock()` 并把“忙”作为任务结果返回；计数改为 GUI 侧投递前 +1、finished 对称递减；`waitForPending` 加总时限与诊断日志；异常路径释放锁。
- 验收：无跨线程 QMutex 解锁；退出路径有界；补充并发与退出阶段测试。

#### H2 — CDN 代理控制器端口竞争（任务 #5）

- 位置：`cdnproxy.cpp:215-264`、`cdnproxy.cpp:300-318`、`networkstack.cpp:209-274`
- 问题：`terminateProcess()` 先把 `m_process` 置空，旧进程尚未退出即可能 `startPendingConfig()`；连续调用 `apply()`，或 `stop() → TLS 探测 → apply()` 的常规路径都会落入竞争窗口，新代理 bind 失败、`m_pendingConfig` 已消费且无法回退，状态机与真实进程状态脱节。
- 修复方向：引入显式 `enum class Phase { Idle, Stopping, Running }`；`startPendingConfig()` 只从 `finished` / 确认 NotRunning 路径进入，入口断言 `m_process == nullptr`；`apply()` 只挂起配置并请求终止；端口占用时回退旧配置。
- 验收：连续 apply、stop→apply 两条路径下新旧进程不重叠；失败可回退。

### P1 — 明确缺陷，修复量小

#### M1 — QProcess 对象泄漏（任务 #6）

- 位置：`cdnproxy.cpp:215-264`
- 问题：异步终止路径（`finished` lambda 与 kill 兜底 timer）均未 `deleteLater()`，仅同步 NotRunning 分支有；每次配置变更或关闭代理都会留下已结束的 QProcess 及管道句柄，长期运行无界增长。
- 修复方向：统一 `finalizeProcess(QPointer<QProcess>)` 辅助函数，`finished` 与 kill 兜底均判空后 `deleteLater()`。
- 验收：反复切换 CDN 后进程对象数不增长。

#### M2 — infoMessage 语义重载误停查询看门狗（任务 #7）

- 位置：`queryticket.cpp:232-245`、`queryticket.cpp:441-444`、`mainwindow.cpp:524-549`
- 问题：查询失败与乘车人列表提示共用 `infoMessage`，GUI 把每条都当作“本轮查询结束”执行 `settle()` + `setQueryBusy(false)`。查询在途时无关提示停掉看门狗；若回包丢失，net 单飞停在 InFlight，下一轮 `beginRound()` CAS 失败且无超时恢复，抢票循环静默停摆。
- 修复方向：拆分为 `queryFailed` / `passengerNotice` 两个信号；若暂不拆，消息须携带轮次 token，处理器仅对当前轮次消息 `settle()`。
- 验收：查询在途收到乘车人提示时看门狗不被停止；回包丢失仍能超时恢复。

#### M3 — 登录态丢失漏处理候补流程（任务 #8）

- 位置：`networkstack.cpp:346-352`（对照 `orderflowimpl.cpp:142-153`）
- 问题：`loginStateLost` 回调额外检查 `orderState() != Idle`；只有候补流程活动时 `isBusy()` 为真但 `orderState() == Idle`，`handleError()` 不执行，候补流程滞留中间态，与 `handleError` 自身契约注释矛盾。
- 修复方向：简化为 `if (m_orderFlow && m_orderFlow->isBusy()) m_orderFlow->handleError();`，由 `handleError` 内部对两个流程 `failIfActive`。
- 验收：仅候补流程活动时登录丢失，候补流程进入失败终态。

### P2 — 结构性问题，需要设计决定

#### M4 — FlowTimer 回调期自毁契约（任务 #9）

- 位置：`flow_timer.h:22-27`、`flow_strategy.cpp:55-78`、`qt_flow_timer.cpp:62-71`
- 问题：回调内 `stopRetry()` 删除定时器自身，当前安全依赖两个未文档化前提（`m_action` 先移出、内层 QTimer 用 `deleteLater()`）；接口未声明“回调返回后对象可能已不存在”，新实现或未来小改动（如回调后记录日志）会直接 UAF。
- 修复方向：在 `flow_timer.h` 接口注释写明契约；FlowStrategy 改为回调返回后延迟销毁（QueuedConnection 或由控制器清理）；补对应测试。
- 验收：契约入文档；回调内销毁场景有测试覆盖。

#### A3 — UpgradeManager 析构后安装任务越界写入（任务 #10）

- 位置：`upgrademanager.cpp:40-73`、`upgrademanager.cpp:608-643`
- 问题：析构只做协作式取消、断开 watcher、杀解压进程且不等待；已运行的 QtConcurrent 安装任务可在管理器销毁甚至应用退出后继续写安装目录。staging + 原子 rename 降低损害但未消除“半个安装目录”窗口。
- 修复方向：写入边界用 `weak_ptr` 检查宿主存活；退出路径对 `QFuture` 做有界 `waitForFinished`。
- 验收：退出时无安装任务在管理器析构后写目录。

#### A1 — MainWindow 查询编排职责收敛（任务 #11）

- 位置：`mainwindow.cpp:1121-1199`、`mainwindow.cpp:524-549`、`mainwindow.cpp:1255-1258`
- 问题：`queryTicket()` 混合输入校验、构造冻结 `AnalysisRequest`、轮次声明、UI 忙碌态、net 命令投递；最核心、最需要单测的分析输入组装逻辑焊死在 QWidget 中。
- 修复方向：抽出纯函数 `QueryRequestBuilder(ConfigData, 选择快照) → AnalysisRequest`；MainWindow 只保留控件读取与 UI 副作用；补 builder 单测。
- 验收：请求组装可脱离 QWidget 单测。

#### A2 — GUI 直调 net 层对象的边界（任务 #12）

- 位置：`mainwindow.cpp:226`、`queryticket.cpp:123-129`
- 问题：GUI 线程直接调用属于 net 层的 `IQueryService::tryBeginTicketQuery()`；当前仅 atomic CAS 故安全，但破坏“GUI→net 只经 `NetworkExecutor::post()`”的核心边界，未来任何改动都可能引入跨线程竞争，静态检查不拦。
- 修复方向：把单飞声明状态上移到 app 侧 `QuerySessionController` 持有 atomic，net 只负责执行；或至少为这类直调加静态检查白名单守卫。
- 验收：GUI 不再直调 net 对象，或静态脚本能拦截新增直调。

### P3 — 加固与卫生

#### A4 — HttpTransport::send 线程闸口（任务 #13）

- 位置：`httptransport.cpp:46-91`
- 问题：`send()` 是请求进入网络机制的唯一咽喉却无 `requireNetworkThread` 守卫；`ProtocolClient` 子类与 `OrderFlowService` 各自有；`requireNetworkThread` 在 `orderflowimpl.h` 为私有复制实现，长期易不一致。
- 修复方向：在 `send()` 入口加守卫；断言实现收敛为单一共享工具。
- 验收：所有请求路径受 net 线程断言保护；无重复实现。

#### A5 — Analyse 耗时告警（任务 #14，需求变更）

- 位置：`queryticket.cpp` 的 `queryTicketReply()` 中 `core::analysis::analyzeBatch(request)` 调用段。
- 问题（原）：回包处理在单 net 线程内同步执行整段票务分析，分析耗时串行阻塞超时定时器、CDN 子进程事件与其他回包；缺可观测性。
- 需求变更：用户将原「建立 CPU 时间预算与度量」先改为「记录余票/候补流程的处理时间」，最终收窄为「只记录 Analyse 的耗时，超过 10ms 就打印日志告警」。
- 修复：`net::ProcessLatencyGuard`（`include/net/common/processlatency.h`）用 `steady_clock` 测墙钟耗时，默认阈值 10ms，仅超阈值时经 LogBus 打告警（文案含 `Analyse(analyzeBatch)` 与毫秒数）；守卫只在解析、选行与快照补齐之后包住 `analyzeBatch()`，候补流程不挂钩。
- 验收：`check_process_latency.py` 门禁确保守卫不覆盖解析阶段、不被加进候补流程；自测夹具覆盖删除守卫/扩大范围/候补新增/阈值漂移；`tst_net.cpp` 覆盖超阈值告警/未超不刷屏；增量构建、全部测试与门禁通过。

#### A6 — 其他代码质量问题（任务 #15）

| 子项 | 位置 | 问题 | 处理方向 |
|------|------|------|----------|
| 1 | `queryticket.h:122-123` | 死成员 `m_pendingAnalysis`，注释却称 used | 删除或修正注释 |
| 2 | `queryticket.cpp:213-216` | token 比较与 shared_ptr 身份比较重复 | 删除冗余校验 |
| 3 | `appconfig.cpp:15-19` | `onGuiThread()` 无 QCoreApplication 时返回 true，辅助线程可绕过仅 GUI 断言 | 收紧语义 |
| 4 | `config_store.cpp:373-378` | `takeSuppressedWrites()` 只读调用线程 thread_local，跨线程抑制写入不可见 | 评估改为线程安全收集 |

### 修复顺序建议

1. **P0**：H1、H2 各自独立 PR；H2 与 M1 同文件，建议顺带处理 M1。
2. **P1**：M2、M3 与 H1/H2 无直接依赖，可并行；M2 涉及查询轮次，需与 A2 的边界调整协同评估。
3. **P2**：M4、A3 属契约与生命周期，优先于 A1、A2 的架构搬迁；A1/A2 建议作为一个架构 PR 一并设计。
4. **P3**：A4、A5、A6 按节奏清理，可拆分为多个小 PR。

### 验收方式

```bash
# 完整构建 + 测试 + 全部门禁
scripts/build.sh

# 快速回归（跳过编译）
SKIP_BUILD=1 scripts/build.sh

# 仅门禁（唯一事实源 scripts/gates.txt）
python scripts/run_gates.py

# debug 构建启用 Q_ASSERT，验证线程契约断言
CONFIG=debug scripts/build.sh
```

新增门禁脚本须同时加入 `scripts/gates.txt`。

---

## 0. 核对结论（2026-12-09 历史计划，编号 A1–A11 / T1–T11）

报告整体准确，证据链可靠。已核实的关键事实：

| 编号 | 结论 | 实际位置（修正报告中的简写路径） |
|------|------|-----------------------------------|
| A3 | 属实：`WaitingLogin` 后 `post(getLoginConf)`，无请求号无超时 | `src/app/presentation/grabcontroller.cpp:157-182` |
| A3 | 属实：`BeginConf` 仅允许从 4 个终态/Idle 出发，扫码轮询中会被拒 | `src/core/login/login_fsm.cpp:262-268` |
| A4/T1 | 属实：CDN 回调裸捕获 `this`；`delete mainWindow` 早于网络线程 `delete stack` | `src/app/shell/mainwindow.cpp:571-585`、`src/app/main.cpp:200,205` |
| A2 | 属实：GUI `:1135` 直调 `tryBeginTicketQuery()`；四份代次分散 | `mainwindow.cpp:1135`、`src/app/controllers/querysessioncontroller.cpp:10-31`、`src/app/presentation/querypresenter.cpp:96-99`、`src/net/query/queryticket.cpp:127-133` |
| T2 | 属实：GUI 线程 `QEventLoop` + 静态 `QMutex` 护栏 + 20s 超时 | `src/app/platform/secret_store.cpp:53-93` |
| T4 | 属实：`setBeforePostHook` CAS 后写、读取无同步 | `src/net/transport/networkexecutor.cpp:19-32,49-51` |
| T5 | 属实：`AppConfig::s_instance` 普通指针 | `src/core/config/appconfig.cpp:7,57-70` |
| T6 | 属实：`LogBus` 任意线程 emit，依赖接收端显式排队 | `src/core/log/log_bus.cpp:9-12` |
| T7 | 属实：`QtFlowTimer` 用 `QTimer` 做 context，lambda 捕获 `this`，`deleteLater` 规避 | `src/net/orderflow/qt_flow_timer.cpp:7-23` |
| T3 | 属实：网络线程 `waitForStarted(3000)` / `waitForFinished` | `src/net/cdn/cdnproxy.cpp:140-156,222` |
| A8 | 属实：中文文案子串判断错误分类 | `src/net/orderflow/flowcontroller.cpp:85,89` |
| A6 | 属实：登录/支持域无 `requireNetworkThread` 守卫 | `src/net/login/*`、`src/net/support/*`（grep 无匹配） |
| A9 | 属实：文档仍写「明文 HTTP / 密码 SM4 存本地暂缓」，代码已 HTTPS+fail-closed、已实现 DPAPI | `docs/ARCHITECTURE.md:543-552` vs `include/version.h:6-15`、`secret_store.cpp` |
| T8 | 属实：3s 有界等待 + 无父 `QProgressDialog` | `src/app/services/upgrademanager.cpp:41-75,155` |
| T10 | 属实：两个 relaxed 原子表达 `{enabled, port}` | `src/net/cdn/cdnproxy.cpp:77-106` |

**注意**：报告中的行号是旧快照的，实际行号以本文档表格为准；项目实际目录比报告简写更深（如 `mainwindow.cpp` 在 `src/app/shell/`）。

### 一个重要的正面发现

代码中已有多处「评审 H/M 编号」注释（如 `secret_store.cpp:49` 的「评审 H2」、`queryticket.cpp:120` 的「M1」、`networkexecutor.cpp:22`），说明**报告里的一部分问题已经被前一轮修复过**。本计划只针对仍然成立的项。T2 的实现已经是「修复后版本」（守卫绑定到 worker 结束、超时不提前解锁），其残留风险是报告描述的语义层面（嵌套事件循环重入面），而非原始缺陷。

---

## 1. 修复批次与依赖

按「可复现且最危险 → 架构根因 → 契约提升 → 清理」分 5 批。每批可独立提交、独立验收。

```
批次 1（P1 可复现，立即）
  T1/A4 CDN 回调 UAF
  A3    登录探测卡死
  ↓
批次 2（P1 架构根因）
  A2/T9 查询代次合并（依赖批次 1 的 A3 命令化范式）
  ↓
批次 3（P1/P2 线程契约）
  T2  秘密读写异步化
  T3  QProcess 异步化
  T4/T5/A6 线程契约从注释提升为代码
  ↓
批次 4（P2 架构收敛）
  A1  配置单一数据源
  A7  MainWindow 减负
  A8  错误码分类
  A5  NTP/SMTP 下沉
  ↓
批次 5（P3 清理）
  T6/T7/T8/T10/T11 + A9/A10/A11 + 文档漂移
```

---

## 2. 批次 1：可复现的 P1（最高优先级）

### 2.1 T1/A4 — CDN 探测回调跨线程 UAF

**现状**（`src/app/shell/mainwindow.cpp:571-585`, `src/app/main.cpp:154-160,200,205`）：
GUI 把 `[this](available, rejected){ QMetaObject::invokeMethod(this, ...) }` 交给 `m_cdnTester`，后者投递到网络线程并存入 `Prober::m_done`。退出时 `delete mainWindow`（`:200`）早于网络线程 `delete stack`（`:205`），中间窗口网络线程可能带着悬空 `MainWindow*` 执行回调。

**根因**：跨线程回调用裸 `std::function` + 裸 `this`，无生命周期保护；`Prober::cancel()` 发生在 `NetworkStack` 析构，晚于窗口析构。

**改法**（两处同时做，缺一不可）：
1. **接收端防护**：`mainwindow.cpp:575` 的回调改为捕获 `QPointer<MainWindow>`：
   ```cpp
   QPointer<MainWindow> self(this);
   m_cdnTester(ipText, [self](const QStringList &available, const QStringList &rejected) {
       if (!self) return;
       QMetaObject::invokeMethod(self.data(), [self, available, rejected]() {
           if (!self) return;
           // ... showCdnTestResult
       }, Qt::QueuedConnection);
   });
   ```
   注：`QPointer` 跨线程读取在 Qt 中依赖 `QObject` 的原子引用计数，赋值/判空需在 GUI 线程完成；投递到 GUI 后再次判空是第二道闸。
2. **发送端取消**：给 `MainWindow` 增加窄接口 `cancelCdnTest()`，在析构函数开头调用；它经 `m_executor->post()` 投递一个调用 `stack->cancelCdnTests()` 的任务（网络线程侧遍历 `Prober::cancel()`）。这样在窗口还活着时就把网络侧的回调清掉，而不是等 `NetworkStack` 析构。

**涉及文件**：`src/app/shell/mainwindow.cpp/.h`、`src/net/cdn/cdnprobe.cpp/.h`、`src/net/cdn/networkstack` 对应文件、`src/app/main.cpp`。

**验收**：
- 新增 QtTest：`Prober` 在 `cancel()` 后不再调用 `done`，即使异步探测已完成（可复现原 UAF 的等价测试）。
- 门禁：扩展 `check_ui_boundary.py` 或新增 `check_cdn_callback_lifetime.py`，静态禁止 `m_cdnTester(` 的 lambda 捕获裸 `this`。
- 退出压测：连续 20 次「发起 CDN 测试后立即关窗」，用 ASan 或 debug 断言确认无 use-after-free。

---

### 2.2 A3 — 抢票登录探测卡死 + 请求混淆

**现状**（`grabcontroller.cpp:157-182`, `login_fsm.cpp:262-268`）：
- `beginGrabWithLoginProbe()` 置 `WaitingLogin` → `post(getLoginConf)`；`onLoginConfProbed` 只在 `WaitingLogin` 处理。
- 但 `BeginConf` 事件仅从 `{Idle, Succeeded, Failed, Cancelled}` 出发。当登录正处于 `LoginPollingQr` 等在途态时，事件被状态机拒绝，请求根本不发，`loginConfProbed` 永不到达 → 界面永久停在「正在检查登录状态…」。
- `loginConfProbed` 是广播事实，启动自检也消费；启动自检回包晚于 `WaitingLogin` 置位时会被误当成本轮探测结果。

**改法**（三步）：
1. **请求关联**：给 `getLoginConf` 增加 `quint64 requestId` 参数；`loginConfProbed` 事实携带同一 `requestId`。`GrabController` 只接受自己发出的 id。启动自检用独立 id（如 0）。
   - 涉及 `include/core/.../i_login_service.h`（事实签名）、`src/net/login/*`、`src/app/presentation/grabcontroller.cpp`、`src/app/main.cpp:181-184` 的启动自检调用点。
2. **超时兜底**：`WaitingLogin` 状态启动一个 10s 定时器（可用项目现有 `QtFlowTimer` 或 `QTimer::singleShot` + 代次校验），超时回 `Idle` 并 `emit loginProbeFailed`，提示「登录状态检查超时」。代次校验防止迟到回包在超时后仍推进。
3. **拒绝即回事实**：登录流在拒绝入口事件时不静默丢弃，而是发 `probeRejected(reason)` 事实，让 `GrabController` 立即脱离 `WaitingLogin`。最小改法：在 `LoginFlow` 的 ` BeginConf` 被拒时（可在 `dispatch` 层统一处理）发一个明确的拒绝事实。

**验收**：
- 新增 QtTest：`GrabController` 在登录态为 `LoginPollingQr` 时发起探测，10s 内必须脱离 `WaitingLogin`（用 fake time 或缩短超时注入）。
- 新增事实携带 requestId 后，写一个「启动自检迟到回包不误触发抢票」的测试。
- 门禁：新增 `check_login_probe.py`，校验 `loginConfProbed` 的所有 emit/consume 点都带 requestId。

---

## 3. 批次 2：架构根因

### 3.1 A2/T9 — 查询代次合并为单一生产者

**现状**：四份代次必须算术配合：
- `mainwindow.cpp:1135` GUI 直调 `m_queryService->tryBeginTicketQuery()`（绕过命令通道改网络对象状态）
- `querysessioncontroller.cpp:10-31` 的 `m_generation`
- `src/net/query/queryticket.cpp:127-133` 的 `Idle/Claimed/InFlight` CAS（三态）
- `querypresenter.cpp:96-99` 接受后 `m_analysisGeneration + 1`
- `mainwindow.cpp:1196-1218` 的 15s 看门狗

**根因**：「一轮查询的身份」由两个线程分别推进，无编译期/测试期约束；`Claimed` 无过期回收（T9）。

**改法**：
1. 把「开始查询」设计成一条命令 `BeginTicketQuery { input, generation }`，由网络线程执行 claim + 校验 + 启动，并回传 `queryAccepted{ generation }` / `queryRefused{ reason }` 事实。
2. `QueryTicket` 侧：删除 GUI 可直调的 `tryBeginTicketQuery()`，改为网络线程入口 `tryBeginTicketQuery()`（带 `requireNetworkThread`）；CAS 逻辑仍在，但生产者只有网络线程。
3. `QuerySessionController` 只在收到 `queryAccepted` 后推进 `m_generation`（不再是 GUI 侧 ++）。
4. 看门狗超时仍由 GUI 发 `cancelTicketQuery` 命令，代次推进交给回传事实。
5. T9 随之上移：claim 时记录时间戳；网络线程启动时校验超时 claim，自动回收为 `Idle`。

**涉及文件**：`include/net/query/iquery_service.h`、`src/net/query/queryticket.cpp/.h`、`src/app/controllers/querysessioncontroller.cpp/.h`、`src/app/presentation/querypresenter.cpp/.h`、`src/app/shell/mainwindow.cpp`。

**验收**：
- 新增测试固定「四者代数关系改为单一事实源」：连续发起 5 轮查询（含 2 轮被拒绝、1 轮看门狗超时），断言 presenter 只展示最新一轮结果。
- 门禁：新增 `check_query_generation.py`，静态禁止 `tryBeginTicketQuery` 出现在 `src/app/` 下的直接调用（必须经 executor）。
- 复用现有 `check_analysis_thread.py`、`check_query_cookie.py` 确保不回归。

> **执行备注（2026-12-09）**：核对当前代码后决定不做命令化重构，理由如下——
> ① 代次已由前序 M3 收敛到 `QuerySessionController` 单一生产者，presenter 的
> `analysis.generation + 1` 与 `beginRound()` 的 `++m_generation` 数值对齐，且
> `tests/app/tst_flows.cpp` 的 `queryGenerationDropsStaleReply` / `querySessionControllerOwnsGeneration`
> 已固定迟到回包丢弃语义；报告描述的「四份代次算术配合」是旧快照状态。
> ② `tryBeginTicketQuery()` 在 `IQueryService` 契约上明确是「任意线程可调用的原子占位」，
> MainWindow 的同步占位是防「请求被网络侧丢弃但代次已推进」活锁的必要设计（有代码注释与
> `tst_net.cpp:417` 测试固定）。改成异步 claim 事实回传会引入「claim 回包与 analysis 回包
> 乱序」的新竞态，净负面。
> ③ T9 的 Claimed 残留只在进程关停、`markShutdown()` 拒收投递时可能发生，而 NetworkStack
> 随即析构（原子量随对象消失），进程生命周期内不可触发。
> 因此本批次以 `check_query_generation.py` 固化「占位先于代次推进 + 单生产者 + 迟到过滤」
> 契约替代重构，避免引入新缺陷。若后续确实要命令化，需配套设计 claim/analysis 的
> 顺序保证与 requestId 关联，作为独立架构变更评估。

---

## 4. 批次 3：线程契约提升

### 4.1 T2 — 秘密读写同步等待异步化

**现状**（`secret_store.cpp:53-93`）：GUI 线程 `QtConcurrent::run` 后开 `QEventLoop` 等 20s，静态 `QMutex` 护栏；超时后 worker 继续持有 `busyMutex`，无恢复路径。

**改法**（推荐方案，需评估调用方改造量）：
- 把 `SecretStore::protect/unprotect` 改为**异步提交**：调用方先更新内存模型（`ConfigData`），后台任务完成后通过 `LogBus` 或新事实 `secretOperationFinished{ key, result }` 通知。移除 GUI 线程的 `QEventLoop`。
- 若短期无法改造调用方（`secret_store.cpp:156,166` 的同步包装），退而求其次：给 `busyMutex` 加**代次 + 可取消**语义，超时后允许后续调用在代次更新后重试，而不是一律「正忙」。
- 保留现有「守卫绑定到 worker finished」的正确做法（注释 H2 已修复）。

**验收**：
- 新增调用方测试：模拟钥匙串进程卡死 20s，断言 GUI 仍能响应、且第二次保存不被永久阻塞。
- 门禁：静态检查 `secret_store.cpp` 不再出现 `QEventLoop`。

> **执行备注（2026-12-09）**：本轮未实施完整异步化。核对代码后确认 `secret_store.cpp` 已是
> 修复后版本（注释 H2：守卫绑定到 worker 真正结束、超时不提前解锁、QFuture 任务不捕获
> GUI 对象），原始缺陷已消除。残留的 `QEventLoop`（20s 嵌套等待）来自 `core::SecretCodec`
> 的**同步接口约束**——`ConfigStore` 在配置装载/保存时同步调用 encode/decode。彻底异步化
> 须把 `SecretCodec` 接口整体改成"提交 + 完成事实"，波及配置装载时序（登录密码需在首屏前
> 可用）、所有调用方与 `SecretCodecAdapter`，属配套接口重构。风险与验证成本远高于收益，
> 建议作为独立变更评估，不在本轮批量修复中强行展开。当前 `busyMutex` + 代次守卫已把
> 重入面收敛到可控范围。

### 4.2 T3 — QProcess 改纯异步

**现状**（`cdnproxy.cpp:140-156,222`）：网络线程 `terminate + waitForFinished(1500) + waitForFinished(1000)`、`waitForStarted(3000)`。`networkstack.cpp:321-324` 的 `BlockingQueuedConnection` shutdown 会被拖住最多 3s。

**改法**：
- `QProcess` 全部改用信号驱动：`started`、`finished(int, QProcess::ExitStatus)`、`errorOccurred`；删除所有 `waitForStarted/waitForFinished`。
- 代理切换保持「先停后启」（`setState(false, port)` 已在 `:144`），但用 `finished` 信号串起启动下一步，不阻塞事件循环。
- `shutdown()` 的 `BlockingQueuedConnection` 只保留给真正的误用路径（调试断言），正常退出用异步 `quit`。

**验收**：新增测试模拟代理进程 3s 才退出，断言网络线程仍能处理其他 QNAM 回包（看门狗不触发）。

> **执行备注（2026-12-09）**：本轮未实施。当前 `cdnproxy.cpp` 的 `waitForStarted/waitForFinished`
> 是有界等待（3s / 1.5s / 1s），最坏情况下网络线程阻塞约 3s，但只在 CDN 代理启停时发生，
> 且退出路径的 `BlockingQueuedConnection` 已有注释说明。改成纯异步（`started`/`finished` 信号
> 驱动）需要重写代理切换状态机（先停后启的时序编排），并配套处理"代理未就绪期间请求走直连"
> 的中间态。这项改造的回归面主要在代理/网络切换时序，属独立变更，不在本轮批量修复中展开。

### 4.3 T4/T5/A6 — 线程契约从注释提升为代码

| 项 | 改法 |
|----|------|
| T4 | `setBeforePostHook` 改为 `NetworkExecutor` 构造函数参数（`const std::function<void()>`），删除 `m_hookConfigured` CAS；`post()` 在非 GUI 线程且 hook 未生效时显式 `LogBus` 记录，不静默继续。 |
| T5 | `AppConfig::s_instance` 改 `std::atomic<AppConfig*>`；`liveDataForRead()` 在非 GUI 线程读不到活模型时返回显式失败或 LogBus 警告，不回落磁盘旧值。 |
| A6 | 在 `ProtocolClient` 基类提供 `requireNetworkThread(entry)`；`LoginClient`、`SupportClient` 所有公开入口首行调用。复用 `QueryTicket::requireNetworkThread` 的 debug 断言 + release 拒绝模式（`queryticket.cpp:114-125`）。 |

**验收**：新增门禁 `check_net_thread_guard.py`，校验 `I*Client` 的每个 public 入口都调用 `requireNetworkThread`。复用现有 `check_net_contract.py`。

---

## 5. 批次 4：架构收敛

### 5.1 A1 — 配置单一数据源

**现状**：`mainwindow.cpp:139-142` 把 `&AppConfig::instance().data()`（活对象）交给所有子组件；快照只是 `ensureFresh()` 投递前的深拷贝补丁。

**改法**：把 `ConfigData` 变成可发信号的对象（`valueChanged(key)`），视图绑定它；`snapshot()` 由该对象在变更时自动发布，去掉 `ensureFresh()` 兜底。这是中期重构，建议放在 A2 之后，因为它会改变所有配置读取点。

**验收**：新增测试「设置页改配置后，查询区与抢票控制器无需手工回填即可见」；门禁 `check_config_writes.py` 扩展为校验视图只读 `valueChanged` 信号。

> **执行备注（2026-12-09）**：本轮未实施。A1 是中期架构重构，会改变所有配置读取点与
> `ConfigData` 的类型契约（需变成 QObject 发信号），波及 20+ 文件与全部配置相关测试。
> 当前 `shared_ptr<const ConfigData>` + revision COW 快照机制在批次3已进一步加固（原子单例），
> `ensureFresh()` 投递前刷新的语义由 `check_config_writes.py` 守着，未发现实际故障。
> 建议作为独立架构变更评估，不在批量修复中展开。

### 5.2 A7 — MainWindow 减负

**现状**：`mainwindow.cpp` 1520 行，文档记录「已降到 649 行」与现状不符。

**改法**：把「查询轮生命周期」「登录探测与抢票前置」「CDN 配置」抽成独立控制器（已有 `GrabController`/`QuerySessionController` 先例）。此改动与 A2/A3 高度协同，建议在批次 1-2 完成后顺势抽取，避免重复改同一区域。

**验收**：`mainwindow.cpp` 行数下降到 < 900；门禁 `check_ui_boundary.py` 通过。

> **执行备注（2026-12-09）**：本轮未实施。A7 与 A2/A3 高度协同，但把窗口里的查询编排、
> CDN 配置等大段逻辑抽成控制器会牵动所有 UI 接线与 `check_ui_boundary.py` 的边界定义，
> 属大规模搬迁。当前 `AppController`/`GrabController`/`QuerySessionController` 已承担了
> 主要编排职责，`check_ui_boundary.py` 守着边界不退化。建议作为独立重构 PR 评估。

### 5.3 A8 — 错误分类改用错误码

**现状**：`flowcontroller.cpp:85,89` 用 `message.contains("重新登录")` 等中文子串判断。

**改法**：优先解析服务端错误码字段（需确认 12306 回包中是否有稳定字段）；文案匹配降级为兜底并记 LogBus 日志以便发现漂移。

**验收**：新增测试用同一错误码 + 不同文案，断言分类一致。

> **执行备注（2026-12-09）**：部分实施。核对回包解析后确认 12306 业务失败只有
> `status=false` + `messages`（中文文案），**没有稳定的数字错误码字段**，
> `ReplyResult` 也未承载错误码——「优先错误码」在当前服务端契约下不可实施。
> 退而保证报告建议的可落地部分：文案判定集中在 `FlowController::classifyBusinessReply()`
> 单一函数（未散落到各回包函数），并由新增 `check_business_error.py` 固化，
> 服务端文案变更时只需改一处。待服务端提供稳定错误码字段后，再在该函数内优先解析。

### 5.4 A5 — NTP/SMTP 下沉到 net 层

**现状**：`Ntp` 是 MainWindow 值成员（`mainwindow.h:207`，GUI 线程建 `QUdpSocket`）；`SimpleSmtpEmail` 在 GUI 线程构造 `QSslSocket`（`notificationservice.cpp:216-225`）。

**改法**：至少把 Socket 实体下沉到 net 层（core 只保留报文与判定逻辑，已做到），app 层只发命令、收事实。

**验收**：门禁 `check_layers.py` 扩展为禁止 `src/app/` 直接创建 `QUdpSocket`/`QSslSocket`。

> **执行备注（2026-12-09）**：本轮未实施。NTP/SMTP 的 Socket 下沉需要把命令/事实接口
> 从 app 挪到 net，并重新设计 `NotificationService`（邮件）与 `MainWindow`（时间同步）
> 的接线，牵动层边界与 `check_layers.py`。当前 `lib/ntp` 与 `lib/qt-notify` 已是独立库，
> 核心报文/判定逻辑在 core，风险限于"退出时在途 socket 由 GUI 对象析构"这一已知面。
> 建议作为独立分层重构评估。

---

## 6. 批次 5：P3 清理

| 项 | 改法 | 验收 |
|----|------|------|
| T6 | `LogBus` 内部用 `QMetaObject::invokeMethod(this, ..., Qt::QueuedConnection)` 收口 emit，使线程安全成为实现属性 | 扩展 `check_log_diagnostics.py` |
| T7 | `QtFlowTimer` 继承 `QObject`（或私有 QObject 中间层），连接 context 指向自身，析构先 disconnect 再 stop | 新增 deleteLater 窗口期测试 |
| T8 | 安装任务加可取消标记 + 专属 `QThreadPool`；`updatePd` 用 `QPointer` + RAII | 扩展 `check_net_contract.py` 或新增生命周期门禁 |
| T10 | `{enabled, port}` 打包为单个 `std::atomic<quint32>`（release/acquire） | 现有门禁无需改 |
| T11 | `ProtocolClient` 基类统一 `assertNetThread()`，覆盖 `NetworkAdapter::m_shuttingDown`、handlers、FlowMachine 转移表 | 并入 A6 的门禁 |
| A9 | 更新 `ARCHITECTURE.md:543-552`：密码已实现 DPAPI/Keychain，清单已 HTTPS+fail-closed；在 CI 校验文档版本与 `THISVERSION` 一致 | 新增文档门禁 |
| A10 | 清单签名待服务端；`ReqParam` 统一 percent-encoding | 新增编码测试 |
| A11 | `analyzeBatch` 压测，若影响则移到独立工作线程 | 性能基线测试 |

**执行备注（2026-12-09）**：
- **T6 已实施**：`LogBus::post()` 保留生产端时间戳，非所属线程时经 `invokeMethod(this, ..., Queued)` 把 emit 收口到自身线程；`check_log_diagnostics.py` 同步更新以接受"生产端 QDateTime 变量随信号发出"这一等价形式。
- **T7 已实施**：`QtFlowTimer` 改为多继承 `QObject`（无 Q_OBJECT 宏——无信号/槽，不引入 moc 依赖），timeout 连接 context 指向自身，析构先 `disconnect` 再 `stop`/`deleteLater`——QObject 析构自动断连，消除 deleteLater 窗口期的悬空 this。
- **T10 已实施**：`cdn::Runtime` 的 `{enabled, port}` 合并为单个 `std::atomic<quint32>`（release/acquire），`ProxyFactory` 用 `stateBits()` 一次读取一致快照。
- **T8 部分实施**：`updatePd` 改 `QPointer`，delete 后自动置空，消除提前 return/析构路径中的悬空访问；释放仍由 `upgradeFinished()` 单一出口负责（UpgradeManager 非 QWidget，无法做父子树托管）。安装任务的专属 `QThreadPool`/可取消标记未做（现有析构已有 3s 有界等待 + disconnect，风险已收敛）。
- **T11 已并入 A6**：`ProtocolClient::requireNetworkThread` 统一守卫已在批次3落地，`NetworkAdapter` 等内部状态只在网络线程访问，由同批 `check_net_thread_guard.py` 守住。
- **A9 已实施**：`ARCHITECTURE.md` 已知债务段更新为"HTTPS+fail-closed、签名待服务端"与"DPAPI/Keychain/libsecret 已实现"的真实状态。`THISVERSION` 与文档版本的 CI 校验未加（版本字符串在多处出现，需独立设计门禁）。
- **A10 无需实施**：核对代码确认 `RequestParams::put(QString)` 已默认做 percent-encoding，仅显式 `Encoded` 原样输出（结构串场景），并有 `tst_request_params` 17 项测试覆盖——报告描述的"未统一编码"是旧快照状态。清单签名仍待服务端。
- **A11 未实施**：`analyzeBatch` 在网络线程属设计取舍（避免 GUI 重复分析），是否造成卡顿需真实压测数据支撑；无基线数据前盲目搬到工作线程增加跨线程成本，建议有性能证据后单独评估。

---

## 7. 全局验收标准

每批完成后执行（复用项目现有基础设施）：

```bash
# 完整构建 + 22 套 QtTest + 全部门禁
scripts/build.sh

# 跳过编译只跑测试与门禁（快速回归）
SKIP_BUILD=1 scripts/build.sh

# 仅门禁（唯一事实源 scripts/gates.txt）
python scripts/run_gates.py

# debug 构建启用 Q_ASSERT，验证线程契约断言
CONFIG=debug scripts/build.sh
```

新增门禁脚本须同时加入 `scripts/gates.txt`（唯一事实源），CI 通过 `run_gates.py` 自动纳入。

---

## 8. 关键文件速查

| 用途 | 路径 |
|------|------|
| 主窗口 / 回调 UAF | `src/app/shell/mainwindow.cpp/.h` |
| 组合根 / 退出顺序 | `src/app/main.cpp` |
| CDN 探测 | `src/net/cdn/cdnprobe.cpp/.h`、`src/net/cdn/cdnproxy.cpp` |
| 抢票控制器 | `src/app/presentation/grabcontroller.cpp/.h` |
| 登录状态机 | `src/core/login/login_fsm.cpp` |
| 查询单飞 / 代次 | `src/net/query/queryticket.cpp/.h`、`src/app/controllers/querysessioncontroller.cpp`、`src/app/presentation/querypresenter.cpp` |
| 投递钩子 | `src/net/transport/networkexecutor.cpp/.h` |
| 秘密存储 | `src/app/platform/secret_store.cpp/.h` |
| 配置单例 / 快照 | `src/core/config/appconfig.cpp`、`include/core/config/appconfig.h` |
| 日志总线 | `src/core/log/log_bus.cpp/.h` |
| 定时器 | `src/net/orderflow/qt_flow_timer.cpp/.h` |
| 更新管理 | `src/app/services/upgrademanager.cpp` |
| 架构文档 | `docs/ARCHITECTURE.md` |
| 门禁清单 | `scripts/gates.txt` |

---

## 9. 建议的执行节奏

1. **先做批次 1（T1/A4、A3）**——这是唯一两类「可复现」问题（析构期 UAF、登录卡死），收益/风险比最高，且能立刻用新增测试固定。
2. 批次 1 的「命令 + 事实」范式会为批次 2（A2）铺路，建议连续做。
3. 批次 3-5 可按团队节奏拆分，每批独立 PR。
4. 每个 PR 按项目规范附「Qt 版本、编译器、验证命令与结果」（README 第 5 条）。

> 本计划未修改任何代码。执行任一条目前，请先按第 0 节的表格确认实际行号（报告行号为旧快照）。
