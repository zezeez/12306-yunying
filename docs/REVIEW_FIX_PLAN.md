# 代码评审修复计划

> **最新状态（2026-12-14）**：来源《云映（12306 客户端）代码评审报告》，问题编号 H1–H2 / M1–M4 / A1–A6，共 12 项；**12 项全部实施并通过测试/门禁**。其中 A5 经两次需求收敛后定为「只记录 Analyse（analyzeBatch）耗时，超 10ms 告警」并完成。见下方「2026-12-14 新一轮评审修复计划」与「实施记录」。
> 历史计划（2026-12-09）：来源 A1–A11、T1–T11，见本文件第 0–9 节。
> 追加计划（2026-12-14 第二轮）：R2-H1–H3 / R2-M7–M8 / R2-L1–L3 / R2-L6–L8 / R2-A1–A2，共 13 项；**P0 三项（R2-H1/H2/H3）已修复（`d7239fa`）；M7/M8 批次B 已修、L1–L3/L6–L8 批次C 已修；A1/A2 部分缓解（架构债保留）**；编号与上一轮 H/M/A 隔离，见「第二轮评审修复计划（R2）」章节。
> 追加计划（2026-12-15 支付域专项）：报告编号 P-H1–H3 / P-M1–M5 / P-L1–L4，共 12 项，本节映射为 `PAY-` 前缀；**11 项已修复并通过增量构建/全测试/门禁，`PAY-L2` 经权衡保留为架构债注记**，见「支付域专项修复计划（PAY）」章节。`PAY-H1` 与 `R2-L6` 同源、`PAY-H1/M1/M2` 的静默面归入 `R2-A1`，已交叉引用。
> 追加计划（2026-12-15 全项目评审）：报告编号 F01–F43（F16 被反驳剔除，实为 42 项），本节映射为 `R3-F` 前缀；**42 项均已实施或按评审结论补强注记，全部批次通过增量构建、全测试与 42/42 门禁**，见「第三轮全项目评审修复计划（R3）」章节。R3 与 R2/PAY 多处同源，已交叉引用。
> 追加计划（2026-12-15 第三轮后新发现）：报告编号 N01–N85 中的 21 组新发现，本节保持 `N` 前缀；按发布/配置密钥/登录会话/时钟/UI 泄漏分 A–E 五个批次实施，见「第三轮后新发现修复计划（N）」章节。**六套编号（H/M/A、R2、PAY、R3-F、历史 A/T、N）相互独立，请勿混用。**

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

## 2026-12-14 第二轮评审修复计划（R2）

> 来源：用户追加的评审意见，按原报告顺序保留 H/M/L/A 分类，但统一加 `R2-` 前缀以与本文件上一轮 H1–H2 / M1–M4 / A1–A6 及 2026-12-09 历史 A1–A11 / T1–T11 隔离。第四部分架构节的 A1/A2 与上一轮 A1/A2 同名，务必用 `R2-A1`/`R2-A2` 区分。
> 原文编号跳过 R2-L4/R2-L5，按原文保留，不补号。
> 状态：13 项均已对照当前代码核实并完成处置；**P0 三项（R2-H1/H2/H3）与 M7/M8/L1–L3/L6–L8 共 11 项已修复并通过增量构建、全部单测与门禁**；`R2-A1`/`R2-A2` 的部分缓解项按架构债保留注记。其中 R2-A1 含报告表述需修正之处，见该项「核实」。
> 核对日期：2026-12-14；下列位置为核实时的当前代码位置，实施时须再次按实际代码确认。

### 总览

| 优先级 | 编号 | 问题 | 状态 |
|--------|------|------|------|
| P0 | R2-H1 | 未勾选“记住密码”仍调用 `protectSecret`，明文进系统钥匙串 | 已修复 |
| P0 | R2-H2 | 凭据保护期间嵌套事件循环重入，旧 `coerced` 覆盖新输入 | 已修复 |
| P0 | R2-H3 | `SettingDialog` 早于 `NotificationService` 构造，7 个页面持有 `nullptr` | 已修复 |
| P1 | R2-M7 | `reportSessionLost` 清空匿名快照后无重建路径 | **已修复（批次B，=R3-F05）** |
| P1 | R2-M8 | 启动匿名引导快照被并发的 `initLoginCookie` 失败回包清空 | **已修复（批次B，=R3-F04）** |
| P1 | R2-L1 | ExistingOrder 成功路径漏清 `candidateInfo`，下一轮误走 Resume | **已修复（批次C，=R3-F07）** |
| P1 | R2-L2 | 混合模式“已有待支付候补订单”每轮重复 `checkFace` | **已修复（批次C，=R3-F08，新增 `candidateBlocked` 会话级事实）** |
| P1 | R2-L3 | 余票 `status=false` 且 `messages` 为空时无终态事实，等 15s 假超时 | **已修复（批次C，=R3-F06，空消息补默认 `queryFailed`）** |
| P1 | R2-L6 | `paymentStateChanged` 无消费者，支付失败在界面无可见结果 | **已修复（批次C，=R3-F09=PAY-H1，新增 `paymentFinished` 出口）** |
| P1 | R2-L7 | `keepAuthCode=true` 时清空授权码无效，旧码仍发信 | **已修复（批次C，空文本走 `remove`）** |
| P1 | R2-L8 | 取消记住/删除秘密键只删 QSettings，钥匙串条目永久残留 | **已修复（批次C，=R3-F22，`SecretCodec/Backend::remove`）** |
| P2 | R2-A1 | “无终态/静默失败”跨多域系统性缺失，缺统一终态事实 | 部分缓解（批次B/C 已为登录/支付补可见出口；跨域统一信号接口作为架构债保留） |
| P2 | R2-A2 | MainWindow 隐式组装二十余组件，构造顺序缺陷且缺接线测试 | 部分缓解（R2-H3 已修构造顺序；完整组合根注入重构作为架构债保留） |

### P0 — 高危

#### R2-H1 — 未勾选“记住密码”仍调用 `protectSecret`

- 位置：`src/core/config/config_store.cpp:261-295`、`src/app/views/dialogs/logindialog.cpp` 的 `verifyInput()`、`include/core/config/config_schema.cpp:57`。
- 核实：非持久化键在 `:265-267` 只把 `writesToDisk` 置为 `false`，但秘密绑定分支仍无条件在 `:279` 调用 `protectSecret()`；`kLoginKeepPasswd` 默认 `false`，登录框无条件 `setCredentials()`。因此 macOS/Linux 上即使用户未勾选，也会执行 `security add-generic-password` / `secret-tool store`；Windows 上则产生无谓 DPAPI 调用。
- 修复方向：仅当 `writesToDisk` 为真时才调用 `protectSecret()`；未勾选时只做 `noteExternalWrite()` + `touch()`，不接触系统凭据后端。
- 验收：spy 后端单测中 `keepPasswd=false` 时 `protect()` 调用次数必须为 0；登录仍拿到明文凭据。
- **实施（2026-12-14）**：`config_store.cpp` secret 分支加 `&& writesToDisk` 守卫；`appconfig.h/.cpp` 新增只读 `currentRevision()`；`tst_config.cpp` 新增 `CountingSecretCodec` 与 `secretIsNotProtectedWhenRememberUnchecked`（未勾选 protect=0、勾选 protect>0），并修正 `secretIsNotPersistedWithoutBackend` 的隐含前置（显式勾选后再断言 no-backend 告警）。全部通过。

#### R2-H2 — 嵌套事件循环返回后旧值覆盖新输入

- 位置：`src/core/config/config_store.cpp:275-302`、`src/app/platform/secret_store.cpp:104-135`。
- 核实：`runSecretTask()` 在 GUI 线程用 `QEventLoop` 等待 worker，嵌套循环会派发后续按键；重入 `setValue()` 虽因 `tryAcquire` 失败而快速返回，但外层仍在 `:300-301` 用进入保护前的 `coerced` 调用 `noteExternalWrite()`，把模型覆盖回首字符。邮箱授权码默认“记住”（`config_schema.cpp:39`），因此逐字输入会被截断。
- 修复方向：在调用 `protectSecret()` 之前先写模型；返回后不再用旧值回写。或记录进入保护前的 `m_revision`，版本变化时跳过旧值 `noteExternalWrite()` 并合并最新值。根本上应按 key 串行化/合并 pending 值，禁止 GUI 嵌套循环里同键重入互相覆盖。
- 验收：新增“嵌套输入期间按键不丢”回归测试；登录框在密码保护期间重试登录不再丢失最新输入。
- **实施（2026-12-14）**：`setValue()` 把模型同步提前到 `protectSecret()` 之前，记录 `revisionAfterModelWrite()`；返回后若 `currentRevision()` 变化，判定为嵌套重入、跳过旧密文写盘，模型与去抖提交保留最新值。新增 `NestedInputSecretCodec` 与 `nestedInputIsNotOverwrittenByStaleProtect`（protect 内嵌 setValue 完整值，断言模型/磁盘均为完整值而非首字符）。全部通过。

#### R2-H3 — `SettingDialog` 持有空 `NotificationService`

- 位置：`src/app/shell/mainwindow.cpp` 构造函数中 `createDockWidget()` 与 `m_notifications = new app::NotificationService(...)` 的先后关系、`settingdialog.cpp:49-55`、各设置页（如 `wxnotifysettingspage.cpp` 的“测试”按钮）。
- 核实：`createDockWidget()` 在 `m_notifications` 赋值之前调用，其中 `new SettingDialog(m_notifications, ...)` 把默认 `nullptr` 传给 7 个页面；之后没有 setter 修正。微信“测试”按钮直接 `m_notifications->sendWxNotify(msg)` 会空指针崩溃；邮件测试与 `wireServiceEvents()` 也会静默失败。
- 修复方向：把 `NotificationService` 的创建与信号连接移到 `createDockWidget()` 之前，或由 `main.cpp` 组合根构造后注入。SettingDialog 采用非空契约（引用参数或构造期 `Q_ASSERT`），禁止再传空指针。
- 验收：用真实 `NotificationService` 构造 `SettingDialog` 的接线测试；微信/邮件测试按钮与状态回执均可用。
- **实施（2026-12-14）**：`mainwindow.cpp` 把 `m_notifications` 的 new 与两条 wx 回执连接上移到 `createDockWidget()` 之前；`settingdialog.cpp` 构造期加 `Q_ASSERT(m_notifications != nullptr)`、`setUp()` 加空指针 guard（release 防线，遵循 LogBus 单一出口不写日志）。因本套件的 widget 测试不编 netlib、完整 GUI 冒烟测试需引入大量链接依赖，改用新增门禁 `check_settingdialog_wiring.py`（校验构造顺序 + 非空契约 + 空指针 guard）+ 三个负向自测夹具锁回归；微信/邮件回执信号本身已有 `tst_mailrequest.cpp` 覆盖。全部通过。

### P1 — 明确缺陷

#### R2-M7 — 匿名会话快照清空后无重建路径

- 位置：`src/net/login/loginclient.cpp:73-94`、`src/net/transport/cookieapi.cpp:217-239`、`src/app/main.cpp` 启动引导段。
- 核实：`reportSessionLost()` 调用 `clearAnonymousSession()`；重新登录时 `captureAnonymousSession()` 发现 Jar 仍有 `tk`/`uamtk` 便直接返回 `false`，而启动引导只在初始化时执行一次，之后无 `establishAnonymousSession()` 路径。此后 Session 作用域查询持续失败关闭，直到重启或切换匿名查询开关。
- 修复方向：监听 `loginStateLost` / `loginSucceeded`，读取当前配置快照后重新投递 `establishAnonymousSession(anonymousQuery)`；或在 `reportSessionLost()` 清空后立即按配置重新引导。
- 验收：登录失效→重新登录→匿名查询可用；补对应 State/网络集成测试。

#### R2-M8 — 启动匿名引导被 `initLoginCookie` 失败回包擦除

- 位置：`src/net/login/loginclient.cpp:351-358`、`src/net/transport/cookieapi.cpp:230-238`。
- 核实：`initLoginCookieReply()` 丢弃 `checkReplyOk()` 结果，无论回包是否成功都调用 `captureAnonymousSession()`；当 Jar 中没有 `JSESSIONID` 时，`:237` 直接 `m_anonymousSessionId.clear()`，可擦掉刚刚成功建立的匿名快照。已有 `tk`/`uamtk` 分支已改为“拒绝但不清空”，但无 `JSESSIONID` 分支仍会清空。
- 修复方向：仅在 `checkReplyOk().isOk()` 时捕获；`captureAnonymousSession()` 在 Jar 无 `JSESSIONID` 时不清空已有快照，把清空职责唯一收敛到 `clearAnonymousSession()`。
- 验收：并发引导成功 + `login.html` 失败时匿名快照保留；无 JSESSIONID 回包不擦除已有值。

#### R2-L1 — ExistingOrder 成功路径漏清候补上下文

- 位置：`src/net/orderflow/candidateflowcontroller.cpp:355-360`（对比 `:362-393` 的 `completeCandidateSuccess()`）、`src/net/orderflow/candidateflowcontroller.cpp` 的 `entry()` / Resume 分支、`include/core/orderflow/flow_machine.h` 的入口事件推导。
- 核实：`completeExistingCandidateSuccess()` 只 `emit candidateFinished(true,true)` + `endRound()`，没有 `m_context.clearCandidate()`；而 `Succeeded` 不是 Failed/Cancelled，终态钩子不会清理。下一轮若 `diffDateTrain` 非空，`entryEvent()` 选 Resume，沿用旧日期条目并跳过 `chechFace()`/提交/乘客初始化。
- 修复方向：`completeExistingCandidateSuccess()` 先 `m_context.clearCandidate()`；Resume 分支显式处理“无同日期匹配”（追加新条目并丢弃旧轮残留）；`confirmHB()` 仅在真正执行过提交时才跳过首个计划。
- 验收：ExistingOrder 后立即改日期/车次再候补，必须从校验入口开始且不复用旧条目。

#### R2-L2 — 混合模式“已有待支付候补订单”每轮重复 checkFace

- 位置：`src/net/orderflow/candidateflowcontroller_replies.cpp` 的 `processCheckFaceReply()`、`src/app/shell/appcontroller.cpp` 的 `candidateFinished`/`grabStateChanged` 处理、`src/app/presentation/querypresenter.cpp` 的 `candidateEntry()` 投递。
- 核实：混合模式返回“已有待支付候补订单”时只 `emit candidateFinished(false,false)`，随后走 Failed。当前 `m_candidateSucceeded` 仅在 `succeeded==true` 时置位，因此下一轮分析仍产出候选，`candidateEntry` 再次 `Begin → chechFace`，重复请求/日志/`flowTerminated`，直到用户停止。
- 修复方向：增加会话级 `candidateBlocked`/`Settled` 标志（由 `grabStateChanged(true)` 复位），置位后关闭 `wantCandidate` 并丢弃 `candidateEntry`；或限制自动入口只允许从 Idle 进入。
- 验收：混合模式遇到一次“已有待支付订单”后，后续查询不再发 `checkFace`；新一轮抓票标志复位后恢复。

#### R2-L3 — 余票 `status=false` 且消息为空时无终态事实

- 位置：`src/net/query/queryticket.cpp:239-254`、`src/app/shell/mainwindow.cpp` 的 `queryFailed` 与看门狗接线。
- 核实：该分支已复位单飞名额并更新 `leftTicketUrl`，但只有 `messages` 非空才 `emit queryFailed()`；空消息时既不发 `queryFailed` 也不发 `ticketAnalysisReady`，界面保持“查询中”直到 15s 看门狗误报超时。
- 修复方向：该分支无论 `messages` 是否为空都发终态 `FeedbackMessage`（如“余票接口地址已更新，请重试”）。
- 验收：`{\"status\":false,\"messages\":[]}` 回包立即清忙态并提示，不触发看门狗假超时。

#### R2-L6 — `paymentStateChanged` 零消费

- 位置：`src/net/pay/payclient.cpp:75-96,181`、`src/app/shell/mainwindow.cpp` 的相关连接段。
- 核实：全仓生产代码只有 `payclient.cpp:181` 一处 `emit paymentStateChanged()`，app 侧没有任何消费者；终态只 `logMessage(failureDetail)`。主动支付关闭后点“支付未支付订单”会因 `requireActivePay` 失败进入 Failed，界面无提示；“无待支付订单”与传输失败同理。
- 修复方向：主界面订阅 `paymentStateChanged` 与失败事实，给出可见结果（提示/对话框/状态面板），并把 `failureDetail` 一并送到界面。
- 验收：补 `PayClient → MainWindow` 接线测试；三条失败路径均有可见反馈。

#### R2-L7 — `keepAuthCode=true` 时清空授权码无效

- 位置：`src/app/views/dialogs/settings/notifysettingspage.cpp:129-145,291-297`、`src/core/config/config_schema.cpp:39`。
- 核实：输入框 `textChanged` 的第一分支要求 `keepAuthCode && !text.isEmpty()`，第二分支要求 `!keepAuthCode`；空文本且 `keep=true` 时两分支都不命中，既不 `setValue` 也不 `remove`。退出时 `ConfigData::saveToStore()` 仍把模型里的旧授权码写回磁盘，通知服务继续用旧码发信。
- 修复方向：空文本且 `keep=true` 时 `remove(kEmailNotifyAuthCode)`（或写空串并同步清理）；在模型层统一“清空即删除”语义，避免每个视图各写一套。
- 验收：清空授权码后重启，模型与磁盘均为空，发信不再使用旧码。

#### R2-L8 — 删除秘密键不清理系统凭据后端

- 位置：`src/core/config/config_store.cpp:318-355`、`include/app/platform/secretbackend.h:27-57`、`src/app/views/dialogs/logindialog.cpp` 取消记住分支、`src/core/config/configdata.cpp` 的 `saveToStore()`。
- 核实：`SecretBackend` 接口只有 `protect()`/`unprotect()`，没有 `remove()`；`ConfigStore::remove()` 只 `m_settings.remove(key)` 并复位模型。macOS/Linux 上钥匙串/Secret Service 中 service=yunying 的明文条目永久残留，同用户其他进程仍可读出。
- 修复方向：`SecretBackend` 增加 `remove(key, error)`（Keychain `security delete-generic-password`，libsecret `secret-tool clear`）；`ConfigStore::remove()` 对秘密绑定经 `runSecretTask()` 调用删除；`saveToStore()` 中秘密键退回默认值时同样清理。
- 验收：取消“记住密码/授权码”后系统凭据后端查询不到对应条目；spy 后端记录 `remove()` 调用。

### P2 — 架构与设计

#### R2-A1 — “无终态/静默失败”是系统性缺失，非孤立 bug

- 位置：`include/core/orderflow/flow_machine.h`、`include/net/contracts/iloginservice.h` / `iqueryservice.h`、`src/app/shell/mainwindow.cpp` 的终态消费段，以及 `src/app/flows/sessionflow.cpp`。
- 核实：报告列举的 5 条同源表现中，R2-L3（余票空消息无终态）、R2-L6（支付终态零消费）、R2-L2（候补既有订单循环重入）已在前文逐条核实属实。登录侧：`LoginClient` 在 `LoginFailed` 时只把 `failureDetail` 交给 `logMessage()`，`ILoginService` 未向界面发携带失败类别与终态结果的统一信号，登录按钮可能停在“登录中…”；登录探测的拒绝路径（如 `getLoginConf()` 的 `loginProbeRejected()`、`DispatchResult::ActionFailedNoTerminalEdge`）同样只 `logMessage()` 或不发事实——三态（成功/未登录/探测失败）在契约层未统一收口。乘车人获取失败的静默 `return` 散落在回包处理里，同样无终态出口。
  - **报告表述需修正**：报告把“WX/SMTP 失败不回执”列为未核查同源表现，但当前 `NotificationService` 已有 `mailStatus()` / `wxNotifyStatus()` 回执信号，且在 `onWxNotifyReply()` / `onWxNotifyStatus()` / `mailFinished` 接线里对失败 emit 了可见提示；该域的问题实为 R2-H3 的构造顺序缺陷导致设置页 `wireServiceEvents()` 提前 return、回执接不上，而非“服务层不回执”。实施时按 R2-H3 修复，不重复造信号。
- 根因：事实出口由各调用点自行决定是否 emit，状态机终态没有统一收口；界面侧没有“任何流程进入终态必有可见结果”的强制契约。
- 修复方向：在 `FlowMachine` / 服务契约层定义统一终态事实（携带失败类别与终态结果），状态机进入 Failed / Cancelled / Succeeded 时统一发出，GUI 只消费这一事实；把“每条失败路径必须有终态信号”写成静态门禁或单测（可复用 `scripts/check_*.py` + `scripts/gates.txt` 的既有模式）。
- 验收：新增终态门禁，覆盖查询/登录/支付/候补/通知五域的失败分支；每条失败路径均有对应终态事实断言；不因 R2-H3 修复重复添加回执信号。

#### R2-A2 — MainWindow 构造函数隐式组装，制造 H3 且缺接线测试

- 位置：`src/app/shell/mainwindow.cpp:330-493`（`createDockWidget()` 在 `:352`，`m_notifications = new app::NotificationService(...)` 在 `:478`），`src/app/main.cpp` 组合根。
- 核实：构造函数内直接 `new` 出 `m_session`（`:334`）、`m_statusPanel`（`:348`）、`m_music`（`:359`）、`m_grab`（`:366`）、`m_notifications`（`:478`）、`m_appController`（`:484`）等二十余个组件，成员间依赖只靠代码先后，编译器与现有测试均无感知；R2-H3（`SettingDialog` 拿到空 `NotificationService`）正是这一根因的直接后果，在无任何告警下编译并穿过现有测试。`queryTicket()` 同时承担校验、输入组装、UI 忙碌态与网络命令，亦属此类。
- 修复方向：非 UI 组件（服务、控制器、`NotificationService`、设置页依赖）由 `main.cpp` 组合根构造完成后注入 MainWindow；MainWindow 退化为信号路由与视图编排。为关键接线补“用真实组件构建窗口”的冒烟测试，构造期以非空契约（引用或 `Q_ASSERT`）固定依赖。
- 验收：接线冒烟测试以真实 `NotificationService` 构建 `SettingDialog` 并验证微信/邮件测试按钮与状态回执；成员构造顺序不再由隐式先后决定；`queryTicket()` 的输入组装可独立测试。

### 建议实施顺序

1. **P0 先行（已完成）**：R2-H3 必现崩溃、R2-H1 安全/隐私问题、R2-H2 凭据保护嵌套覆盖三项均已修复并通过验证。
2. **会话与状态机**：R2-M7/R2-M8 一起处理（都围绕匿名会话生命周期）；R2-L1/R2-L2 一起处理（都围绕候补终态清场与下一轮入口）。
3. **终态与可见性**：R2-L3、R2-L6 都是“事实没送到界面”，可共用一轮 UI 接线测试。
4. **秘密清理收尾**：R2-L7、R2-L8 都涉及“清空/删除即真正移除秘密”，建议同批修改并共用 spy 后端测试。
5. **架构治理（R2-A1/R2-A2，建议单独排期）**：R2-A2 与 R2-H3 同根，宜与 P0 的 H3 一并处理（组合根注入 + 接线冒烟测试）；R2-A1 是跨多域系统性改造，放在 P0/P1 具体缺陷修完后统一设计统一终态事实与门禁，避免与单条修复互相冲突。

### 验收方式

```bash
# 增量构建 + 全部单测 + 全部门禁（用户约定日常使用增量）
QT_DIR=... MINGW_DIR=... INCREMENTAL=1 scripts/build.sh

# 仅门禁
python scripts/run_gates.py
```

新增门禁脚本须同时加入 `scripts/gates.txt`；涉及凭据后端的用例优先用 spy 后端，不依赖 macOS Keychain / libsecret 真实服务。

---

## 支付域专项修复计划（PAY，2026-12-15）

> 来源：用户粘贴的《支付域专项代码审查报告》（12 条独立缺陷：3 高 / 5 中 / 4 低；另有 22 条未核查候选）。
> 编号隔离：报告 `P-H1` → `PAY-H1`，`P-M1` → `PAY-M1`，`P-L1` → `PAY-L1`；与 H/M/A、R2、历史 A/T 三套编号互不相干。
> 状态：**12 项均已对照当前代码核对并完成处置：11 项已修复，`PAY-L2` 保留架构债注记；所有批次均通过增量构建、全测试与门禁。** 核对日期 2026-12-15；报告行号是旧快照，以本节「当前位置」为准。
> 交叉引用：`PAY-H1` 与 `R2-L6`（`paymentStateChanged` 零消费）同源，合并实施；`PAY-H1/M1/M2` 的「静默无终态」面归入 `R2-A1` 系统性改造；`PAY-M4` 独立处理。

### 核对结论（与报告的偏差）

| 项 | 核对结果 | 说明 |
|---|---|---|
| 全部 12 项 | 实质结论成立 | 高/中/低分级维持；报告行号普遍漂移，见各条当前位置 |
| P-H3 | **需修正事实** | 取公网 IP 已由 `ifconfig.me` 改为 **STUN Binding**（`payclient.cpp:253-273`，带事务 ID 校验）；但「失败也派 `IpReady`、无就绪锁存、`PayCheckingOrder` 自环吞掉、`PayWaitingIp` 无超时」仍成立，竞态结论不变且更易命中 |
| P-M1 | 部分已修、结论仍成立 | 已新增 `PayPageVerdict::Failed` 处理空正文（`payflow.cpp:55`、`payclient.cpp:524-527`）；但 HTTP 4xx/5xx、RedirectLimit、200 JSON 业务失败仍归 `NoPage`，`Content-Type` 仍大小写敏感且未 trim，2xx HTML 误判「已打开支付页」仍成立 |
| P-L4 | 门禁描述略旧 | `check_pay_flow.py:69-87` 已增加 HTML 正文端点必须用 `checkReplyOk()` 的检查；但仍不校验 verdict→事件映射、用户可见出口、IP 失败先到竞态，log-and-return 静默分支照样通过 |
| 报告第 6 节候选 | 一条过时 | 「`requestPublicIp` 盲信 ifconfig.me 返回体」已被 STUN 替代；其余 21 条未核查候选不进入本节 12 项，修复时按需评估 |
| P-M2 / P-L2 | 保留但标注 | P-M2 候补端点语义、P-L2 取消路径可达性各有一名核查员反驳；实施前先复验范围，不直接当既定结论 |
| 报告 P-M2 的「修复」段 | 内容错配 | 实际写的是 P-M3 的「忙时拒绝改 pending」，本节已归位到 `PAY-M3` |
| P-H1 | 与 R2-L6 重复 | 不另立号；`PAY-H1` 扩展为「统一结局出口（含 NoPage/NoPendingOrder）」，与 `R2-L6` 合并实施 |

### 总览

| 优先级 | 编号 | 报告编号 | 问题 | 当前位置 | 状态 |
|---|---|---|---|---|---|
| P0 | PAY-H1 | P-H1 | 支付失败 / 无收银台 / 无待支付单无用户可见出口 | `src/net/pay/payclient.cpp:76-82,170-185`、`src/app/shell/mainwindow.cpp:591-597,659,923-924` | **已修复（批次C，=R2-L6=R3-F09；新增 `paymentFinished` 结局出口，终态钩子 + NoPage/NoPending 三处统一 emit，GUI 状态栏+日志 dock 消费）** |
| P0 | PAY-H2 | P-H2 | 手动支付被默认关闭的 activePay 拦截 | `src/net/pay/payclient.cpp:90-99,123-126,146-149`、`src/core/config/config_schema.cpp:60` | **已修复（批次D1，移除两条手动成功边的 requireActivePay；开关仅约束自动唤起路径）** |
| P0 | PAY-H3 | P-H3 | IP 失败回包先到，`IpReady` 被自环吞掉，卡在 `PayWaitingIp` | `src/net/pay/payclient.cpp:253-273,406-429,646-665`、`src/core/payflow/payflow.cpp:90-93,128-131` | **已修复（批次D1，PayContext 新增 ipCompleted 锁存，成功/失败都置位；两处补发条件改用锁存；tst_payflow 15→16 + check_pay_flow 结构门禁）** |
| P1 | PAY-M1 | P-M1 | 收银台回包判定盲区：错误吞成 NoPage，错误页当成成功 | `src/core/payflow/payflow.cpp:43-56`、`src/net/pay/payclient.cpp:497-529` | **已修复（批次D2，judge 按 ReplyKind 分流 HTTP/重定向/JSON 错误→Failed 并透传 category；Content-Type 大小写归一；tst_payflow 修正固化断言。假成功强校验因误杀风险保留注记）** |
| P1 | PAY-M2 | P-M2 | 查询回包忽略 status/messages/isRelogin，业务错误当无订单 | `src/net/pay/payclient.cpp:286-314,562-584`、`src/core/payflow/payflow.cpp:7-13,23-33` | **已修复（批次D2，rejectQueryBusinessFailure 统一分流 status/messages/isRelogin；候补 data.status 仍由 judge 判；check_pay_flow 结构门禁）** |
| P1 | PAY-M3 | P-M3 | 支付机忙时 `payAfter*Succeeded` 被静默拒绝 | `src/net/pay/payclient.cpp:170-185,237-251`、`src/core/payflow/payflow.cpp:104-114` | **已修复（批次D3，m_pendingAutoPay 挂起被拒意图，advance 检测回 Idle/终态后 queued 补发，不再静默丢弃）** |
| P1 | PAY-M4 | P-M4 | activePay 三处口径不一致；候补通知删掉支付截止提醒 | `src/net/orderflow/orderflowcontroller.cpp:194,291-292`、`candidateflowcontroller.cpp:279,386-387`、`src/app/services/notificationservice.cpp:96-108,177-182` | **已修复（批次D2，候补通知始终保留支付提醒；H2 已移除手动边实时检查、自动路径用冻结快照；手动查询入口清陈旧 token；更新 tst_mailrequest 断言）** |
| P1 | PAY-M5 | P-M5 | 支付域不识别会话失效；payCheckNew 步骤级 fail-open | `src/net/pay/payclient.cpp:365-378,406-429,625-665` | **已修复（批次D2，isRelogin 判 SessionExpired 并注入 notifier→LoginClient::reportSessionLost；payForm/tranData 前置校验；payOrderInit/cpayOrderInit 扫描登录页 HTML）** |
| P2 | PAY-L1 | P-L1 | 支付页临时文件惰性回收、删除失败吞掉、短写当成功 | `src/net/transport/tempfileregistry.cpp:13-47`、`src/net/pay/payclient.cpp:531-551` | **已修复（批次D2，written==size 校验、残文件即删；sweep remove() 失败保留条目重试）** |
| P2 | PAY-L2 | P-L2 | `Cancelled`/`PayCancelled` 死路径，无取消入口 | `src/core/payflow/payflow.cpp:97-100`、`include/net/contracts/ipayservice.h` | 注记保留（权衡：关停路径若在支付页生成后取消会破坏用户支付；PAY-H3 锁存已消除主卡死场景，取消入口需 UI 配合单独排期） |
| P2 | PAY-L3 | P-L3 | payMethod 无下界校验，负值导致 `banks[-1]` | `src/core/config/config_bindings.cpp:180-185`、`src/net/pay/payclient.cpp:475-489` | **已修复（批次D1，绑定 setter clamp 到 [0,EPAYMETHODMAX)，取用点再次 clamp）** |
| P2 | PAY-L4 | P-L4 | 测试与门禁盲区，固化缺陷断言 | `tests/core/payflow/tst_payflow.cpp:263-272`、`scripts/check_pay_flow.py:69-87,130-178` | **已修复（批次D1/D2，check_pay_flow 增 IP 锁存/查询业务分流结构门禁+selftest 夹具，tst_payflow 修正 HttpStatusError→Failed 并补用例，tst_mailrequest 断言同步）** |

### P0 — 立即

#### PAY-H1 — 统一支付结局出口（合并 R2-L6）

- 核对：终态钩子 `payclient.cpp:76-82` 只 `logMessage(failureDetail)`；`paymentStateChanged` 仅 `payclient.cpp:183` 一处 emit、全仓零 connect（`ipayservice.h:56`）；`payState()` 无调用方；MainWindow 只接 `paymentPageReady`（`mainwindow.cpp:591-597`）；日志 dock 默认 hide（`:659`），仅当 QSettings 有 `logVisible` 才恢复（`:923-924`）；`NoPage`/`NoPendingOrder` 回 PayIdle，不设 failureDetail。
- 修复方向：`IPayService` 增加可消费的结局事实（建议 `paymentFinished(PayFlowState, FailureCategory, QString detail)`，或复用既有反馈通道），终态钩子与 `NoPage`/`NoPendingOrder` 分支统一 emit；MainWindow 用 toast / 状态栏 / 日志栏自动展开展示；`payState()` 被使用或删除。与 `R2-L6`、`R2-A1` 共用同一终态收口，不重复造信号。
- 验收：`requireActivePay` 拒绝、业务拒绝、传输失败、5xx/无页面、无待支付单、打开浏览器失败六条路径均有 GUI 可见结果；新增 `PayClient → MainWindow` 接线测试；`paymentStateChanged` 有消费者。

#### PAY-H2 — 移除手动支付边上的 activePay 守卫

- 核对：`requireActivePay`（`payclient.cpp:90-99`）挂两条手动成功边（`:123-126`、`:146-149`）；自动路径由控制器先判 `activePay` 再走 `Begin*Direct`（`orderflowcontroller.cpp:291-292`、`candidateflowcontroller.cpp:386-387`），不经过该守卫；默认值 `false`（`config_schema.cpp:60`）；设置项文案只说「仅打开支付页面，仍需手动支付」（`paysettingspage.cpp:29`），未声明是手动支付前置条件。
- 修复方向：从两条手动成功边移除 `requireActivePay`，开关检查只留在自动唤起路径；用户点手动菜单即视为明确支付意图。若产品坚持保留限制，须同步默认值与文案，且失败必须按 PAY-H1 可见。
- 验收：`activePay=false` 全新配置下点两条手动菜单仍发出 `requestPayNoCompleteOrder` / `requestCpayNoCompleteOrder`；自动路径仍受开关控制；补 PayClient 级单测。

#### PAY-H3 — IP 就绪锁存 + 超时兜底

- 核对：`onPublicIpReady()` 失败/空串只记日志，只要 `m_flow.isActive()` 就派 `IpReady`（`payclient.cpp:261-273`）；`PayFlow` 给所有状态注册 `IpReady` 自环（`payflow.cpp:90-93`），只有 `PayWaitingIp` 的边进入 `PayOpeningPage`（`:131`）；`PayContext` 只有 `hasPublicIp()`（`payflow.h:62`），无「IP 已结束」锁存；`payCheckNewReply`/`cpayCheckReply` 仅在 `hasPublicIp()` 时补派（`payclient.cpp:426-428,663-665`）；`PayWaitingIp` 无重试边（`payflow.cpp:71-72`）、无超时、无取消入口。测试只覆盖 IP 成功先到（`tst_payflow.cpp:88-96`）。注意取 IP 已改为 STUN，不是报告的 ifconfig.me，但竞态机理不变。
- 修复方向：`PayContext` 增加 `ipCompleted` 锁存（成功、失败、空结果都置位），`IpReady` 仅首次有效并为失败设置可消费事实；`PayWaitingIp` 加整轮超时并接 PAY-H1 出口；补 IP 失败先到的竞态测试（订单与候补直连两条路径）。
- 验收：IP 失败回包先于 `payCheckNew`/`cpayCheck` 到达时，状态机不永久停留 `PayWaitingIp`；用户得到可见失败而非隐藏日志；不再需要重启恢复。

### P1 — 本迭代

#### PAY-M1 — 收银台回包判定与假成功

- 核对：`judgePayWebBusinessReply` 只把 `TransportError` 归 `TransportFailed`，其余 `!isOk()` 或 `!isHtmlPage` 一律 `NoPage`（`payflow.cpp:43-56`）；`payWebBusinessReply` 对 `NoPage` 直接 `advance(NoPage)` 回 PayIdle（`payclient.cpp:514-516`）；`Content-Type` 用大小写敏感且不 trim 的 `startsWith("text/html")`（`:503-504`）；空正文已有 `Failed` 分支（`:524-527`），但 2xx HTML 错误页仍按 `PageReady` 打开（`:511-513`）；测试把 `HttpStatusError → NoPage` 固化（`tst_payflow.cpp:263-272`）。
- 修复方向：按 `ReplyKind` 分流——5xx/429 归 Transient，其他 4xx 与 RedirectLimit 归失败，200 JSON 业务失败走 `classifyBusinessReply` 并保留 messages；`NoPage` 升级为可消费结局（接 PAY-H1），不再静默回 PayIdle；`PageReady` 校验收银台业务标记（表单/网关字段）并显式拒绝 `Redirect*`；`Content-Type` 用 `toLower().trimmed()` 或标准 MIME 解析。
- 验收：500/403/重定向超限/200 JSON `status=false`/`Text-HTML` 各有用例；登录页/错误页不再提示「已在浏览器中打开支付页面」；修正 `tst_payflow.cpp:272` 与 `noPageReturnsToIdle` 用例。

#### PAY-M2 — 查询回包业务语义折叠

- 核对：`queryNoCompleteOrderReply` 在 `replyIsOk` 通过后只取 `data.orderDBList`，把 `replyOk=true` 写死传给判定（`payclient.cpp:295-297`），不读 `status/messages/data.isRelogin`；`cqueryQueueReply` 只把 `data.flag/status/reserve_no` 交给判定（`:570-575`），不读顶层 `status/messages/data.msg`；两个判定函数把失败条件一律返回 `NoPending`（`payflow.cpp:7-13,23-33`）→ 日志「当前没有待支付的订单/候补订单」。项目内已有 `isRelogin` → `SessionExpired` 先例（`orderflowcontroller_replies.cpp`、`flowcontroller.cpp:83`）。
- 修复方向：在 PayClient 读取 `status/messages/isRelogin/data.msg`，按 `SessionExpired` / `Transient` / 业务失败分流，不再一律无订单；候补端点实施前先复验其真实回包形态（一票反驳）。
- 验收：登录失效返回时提示重新登录而非「没有待支付订单」；候补空 data / status=-1 有区分；补回包级测试。

#### PAY-M3 — 支付机忙时的成功事件被吞

- 核对：`advance()` 对拒绝事件只写「当前支付状态不接受该步骤，已忽略」（`payclient.cpp:170-185`）；订单/候补成功触发点（`payclient.cpp:237-251`、`orderflowcontroller.cpp:291-292`、`candidateflowcontroller.cpp:386-387`）没有 pending / 重试 / 用户提示；入口边只在 Idle 与三个终态（`payflow.cpp:104-114`）。报告 P-M2 的修复段落实际描述本条。
- 修复方向：忙时被拒的 `payAfter*Succeeded` 记为 pending，当前轮进入 Idle/终态后补发；或定义「新成功事件优先」终止当前轮并开新轮（需 PAY-L2 取消能力）。最低限度也要给出用户可见事实。
- 验收：支付机忙时订单成功最终仍打开支付页，无静默拒绝；补集成测试。

#### PAY-M4 — activePay 口径统一与候补通知

- 核对：控制器读轮次冻结快照（`config()` 返回 `configFor(m_context)`，`orderflowcontroller.cpp:194`、`candidateflowcontroller.cpp:279`）；`requireActivePay` 读实时 `configSnapshot()`（`payclient.cpp:90-93`）；通知读实时 `m_config->paySetting.activePay`（`notificationservice.cpp:177-182`），且候补 `activePay=true` 时文案删掉「为避免订单超时取消，请您尽快完成支付」（`:96-108`）。
- 修复方向：统一 activePay 语义（全部冻结快照或全部触发时实时值，二选一并贯穿控制器/支付/通知）；候补通知不再仅因 `activePay=true` 删除支付截止提醒，仅在 `paymentPageReady` 确认交付后切文案（并依赖 PAY-H1 的失败反馈）。
- 验收：轮次中切换开关不出现「不触发支付且无提醒」；反向关闭开关不会仍自动支付；补通知文案测试。

#### PAY-M5 — 会话失效识别与 payForm 前置校验

- 核对：`payCheckNewReply`/`cpayCheckReply` 只在 `contains("status") && !status` 时失败（`payclient.cpp:406-421,646-660`），不检查 `data.isRelogin`；空 `payForm` 仍 `advance(Succeeded)`，直到 `requestPayWebBusiness()` 才以 Protocol「支付表单缺少 tranData」失败（`:431-441`）；`payOrderInitReply`/`cpayOrderInitReply` 只用 `checkReplyOk`，任何 200 HTML 放行（`:365-378,625-635`）；PayClient 构造未注入会话失效回调（`:67-73`），全文件无 `SessionExpired` / `reportSessionLost` / `isRelogin` / `/otn/login/init`。
- 修复方向：PayClient 接入会话失效回调（构造注入或经 NetworkStack 接线），命中 `isRelogin`、登录 HTML、业务文案时 `fail(SessionExpired) + reportSessionLost`；两个 check 回包在 `advance(Succeeded)` 前校验 `payForm`/`tranData` 非空且 `isRelogin=false`；`payOrderInit` 保持 `checkReplyOk` 通过门禁的同时扫描正文 `/otn/login/init`。
- 验收：三类失效场景均在支付域被识别并引导重新登录；不再出现「支付表单缺少 tranData」错分类。

### P2 — 加固与防回归

#### PAY-L1 — 临时支付页健壮性

- 核对：`TempFileRegistry::sweep()` 只在 `add()` 中调用，无定时器（`tempfileregistry.cpp:13-39`）：进程退出前无新支付页则不回收；`delete it->file` 后无条件 `erase`（`:31-35`），删除失败无日志/重试；`publishPaymentPage` 用 `written > 0` 判成功（`payclient.cpp:531-551`），未校验完整写入。
- 修复方向：QTimer / 启动扫描主动回收，检查 `remove()` 结果并记日志/重试；支付页专用子目录并收紧权限，避免相对路径回落；`written == html.size()` 校验，短写按失败处理。
- 验收：到期后无需新支付即清理；删除失败有日志；短写不进入 `PaySucceeded`。

#### PAY-L2 — 取消契约

- 核对：`PayFlow` 为活动状态注册 `Cancelled → PayCancelled`（`payflow.cpp:97-100`），但全仓无 `PayFlowEvent::Cancelled` 派发点，`IPayService` 无取消入口；`OrderFlowService::stopAll()` 不处理支付流程。实施前先复验「订单成功路径不停支付」是否属正常设计（一票反驳）。
- 修复方向：增 `cancelPayment()` 并在用户操作/关停路径派发 `Cancelled`（终态钩子已能统一收尾）；若确认支付不可取消，则删除 `PayCancelled` 与取消边并在契约中写明，同时由 PAY-H3 超时兜底。
- 验收：取消边可达或彻底删除；在途支付有中止手段或明确契约说明。

#### PAY-L3 — payMethod 范围校验

- 核对：绑定 setter 直接 `static_cast<enum PayMethodE>(v.toInt())` 无范围检查（`config_bindings.cpp:180-185`）；`requestPayWebBusiness` 只做上界检查（`< banks.size()`，`payclient.cpp:477-479`），负值仍通过并 `banks[payMethod]` 负下标访问（`:489`）。
- 修复方向：`const int idx = v.toInt()`；`payMethod = (idx >= 0 && idx < banks.size()) ? idx : 0`；在绑定/加载处统一回落默认值。
- 验收：配置写 -1 或越界值不越界、不崩溃，回落默认 0；补配置回归测试。

#### PAY-L4 — 测试与门禁补盲

- 核对：`tst_payflow.cpp` 只测纯判定函数与状态机，`:263-272` 把 `HttpStatusError → NoPage` 固化为期望，`:88-96` 只覆盖 IP 成功先到；无 PayClient 回包处理测试，也没有「界面收到失败」断言。`check_pay_flow.py:69-87` 已增加 HTML 端点 `checkReplyOk()` 检查，但 `:130-178` 仍只查结构形状，不校验 verdict→事件映射、用户可见出口、IP 失败先到竞态。
- 修复方向：抽回包→事件纯函数或注入传输夹具，覆盖各 `ReplyKind`、`status=false`、`isRelogin`、登录 HTML、`tranData` 缺失、IP 失败先到；门禁增加「每个判定分支必须落到终态或 emit 可观察结局」检查，并修正固化缺陷的断言。门禁脚本须同时加入 `scripts/gates.txt`。
- 验收：每批修复同步补测试与门禁；门禁能拒绝新增的 log-and-return 静默分支。

### 修复顺序与端到端验收

1. **P0**：PAY-H1（先建结局出口，合并 R2-L6）→ PAY-H2 / PAY-H3（失败都汇入 PAY-H1 出口）。
2. **P1**：PAY-M1 / M2 / M5（回包语义与会话）→ PAY-M3 / M4（触发与通知）；依赖 PAY-H1，PAY-M3 若采用 pending 方案可不依赖 PAY-L2。
3. **P2**：PAY-L1 / L3 / L2 独立加固；**PAY-L4 贯穿前三批**，每条修复同步补测试与门禁。
4. **总门**：`QT_DIR=/c/Qt/6.12.1/mingw_64 MINGW_DIR=/c/Qt/Tools/mingw1510_64 INCREMENTAL=1 scripts/build.sh` 全绿（0 error / 0 warning、测试 0 failed、门禁全绿）。
5. **端到端场景**（报告第 5 节）：订单/候补成功 → 支付触发或失败可见 → 通知保留支付截止提醒 → 用户有感知；不得出现「成功 → 静默失败 → 通知无提醒 → 30 分钟后自动取消」。

---

## 第三轮全项目评审修复计划（R3，2026-12-15）

> 来源：用户粘贴的《12306 云映（yunying）代码评审报告》（68 条原始发现 → 去重 43 条 → 对抗核查剔除 F16，确认 42 项：P0×1 / P1×9 / P2×23 / P3×9）。
> 编号隔离：报告 `F01` → `R3-F01`，依此类推；与 H/M/A、R2、PAY、历史 A/T 四套编号互不相干。F16 经报告自身反驳剔除，本节不立号。
> 状态：**42 项均已对照当前代码核对并完成处置（批次 A–E、F1–F11），全部通过增量构建、全测试与 42/42 门禁；F17/F25/F33/F34 等权衡项以注记形式固化。** 核对日期 2026-12-15；报告行号为旧快照，以本节「当前位置」为准。
> 交叉引用：R3-F03≈R2-A1、R3-F04=R2-M8、R3-F05=R2-M7、R3-F06=R2-L3、R3-F07=R2-L1、R3-F08=R2-L2、R3-F09=R2-L6=PAY-H1、R3-F20≈P2-A5、R3-F22=R2-L8、R3-F29≈R2-A1、R3-F32=R2-A2。**已立 R2/PAY 号的不重复立号，仅在表中标注映射，实施时合并。**

### 核对结论（与报告的偏差）

| 项 | 核对结果 | 说明 |
|---|---|---|
| 全部 42 项 | 实质结论成立 | 报告行号普遍漂移；P0/P1 全部逐行复验，P2/P3 逐条核对源码与脚本 |
| R3-F01（P0） | **成立，且更值得重视** | `upgrademanager.cpp:647-650` 的 `shouldAbort` 确为 `!alive \|\| alive->load(...)`；`m_hostAlive` 初值 true（`upgrademanager.h:110`）、仅在析构 reset（`:55`），全项目无写 false。`update_install.cpp:169` 首个写入边界前 `aborted()` 恒 true → `StagingMissing`。但 `version.h:15 UPDATE_CHECK_ENABLED 0`，发行版更新链路休眠，缺陷暂未暴露 |
| R3-F02 | 成立 | `loginclient.cpp:607-609` 仅 `requestCheckQrCode` 有 serial 校验；其余回包（`qrFetchReply`/`passwordPrecheckReply`/`localLoginReply`/`uam*`/`webLoginReply`/`logoutReply`）均无代次；`:227 QTimer::singleShot` 未被 `beginRound` 取消 |
| R3-F19 | 成立 | `cdnproxy.cpp:283-291` 宽限期后 `kill()` 即同步 `onTerminatedFinished()` → `finalizeProcess()` + `startPendingConfig()`，未等 `finished`；旧进程可能仍占端口 |
| R3-F21 | 成立 | `cdnsettingscontroller.cpp:59-65` 网络线程 `if(!self)` 与 `invokeMethod(self.data(),...)` 非原子；析构只投 `cancelTest()` |
| R3-F18 | 成立 | `release.yml:147/262/346` 三平台只复制主程序；`cdnproxy.pro` 的 `DESTDIR=$$OUT_PWD/../app` 产物不进发布包；全仓无 7za/7z 引用 |
| R3-F23 | **成立，链条已逐行复验** | `config_store.cpp:275 noteExternalWrite` → `appconfig.cpp:242 configData.setValue` → `configdata.cpp:140-142 clearUndecodableSecret`，故 `:283-292` 的不可解码保护在 GUI 路径读到 false；空明文随后 protect 写盘（与 R2-H1 修复引入的新面相关） |
| R3-F24 | 成立 | `configdata.cpp:89-124` 遍历所有非默认绑定逐键 `store.setValue`，秘密键每次 commit 都重新 protect |
| R3-F13/F14 | 成立（部分与 PAY 重叠） | `payclient.cpp:90-99 requireActivePay` 读实时 `configSnapshot()`，`PayContext.config` 未赋值；`clearRound`(`:84-89`) 不清 m_submitToken。与 `PAY-M4`（activePay 口径）同源，合并实施 |
| R3-F15 | 成立 | 回退指针 `.yunying_current` 唯一读者 `upgrademanager.cpp:484`；`updaterollback.cpp:31` 写回的 previousDir 无启动器消费；`main.cpp:213 markHealthy` 在 `show()` 后、`exec()`(`:215`) 前 |
| R3-F26 | 成立（范围更窄） | `networkadapter.cpp:58-72` Session 分支只用匿名快照、不校验 `url.host()`；但当前「只认匿名 JSESSIONID、失败关闭」已比报告描述更收敛，凭据越界面限于匿名会话 Cookie |
| R3-F32 | **报告行号旧，且已部分修复** | `mainwindow.cpp:334` 建 `m_session` 时 lambda 捕获 `:348` 才构造的 `m_statusPanel` 仍成立（=R2-A2）；但报告提的 `m_notifications` 构造顺序已由 R2-H3 修复上移至 `createDockWidget()` 之前，不重复立号 |
| R3-F36 | 保留（测试项，未逐项复现） | 「网络线程边界测试实际 QSKIP」为报告结论；本轮只读核对源码/脚本，未运行单个测试确认 skip 状态，实施前先复现 |
| R3-F38 | 部分成立 | `selftest_gates.py:30-47` 用 `importlib` 加载真实检查器模块，但多个夹具是「喂源码片段给 check_text()」而非端到端跑门禁（报告称 38 项中仅 7 项端到端） |
| R3-F39 | 成立 | `build.sh:18 set -u` 无 `-e -o pipefail`；`:113 make \| tee build.log \| grep -E "error:\|warning:"`，grep 无匹配返回 1 被 `&&` 判为失败分支，但 make 本身非零经管道被 tee 掩盖 |
| R3-F16 | 报告已剔除 | `cancelUpgrade` 清理路径经对抗核查反驳，不进入本节 |
| 报告第 6 节「已知」项 | 已合并处置 | R2-M7/M8、L1/L2/L3/L6/L7/L8 均已修复；R2-A1/A2 作为跨域统一终态接口与完整组合根注入的架构债保留注记；R2 三项 P0（H1/H2/H3）已修复 |

### 总览（42 项）

| 优先级 | 编号 | 报告 | 问题 | 当前位置 | 状态 |
|---|---|---|---|---|---|
| P0 | R3-F01 | F01 | 更新安装 `shouldAbort` 语义写反，安装必失败 | `src/app/services/upgrademanager.cpp:647-650`、`src/core/update/update_install.cpp:163,169`、`include/app/services/upgrademanager.h:110` | **已修复（批次A）** |
| P1 | R3-F02 | F02 | 登录回包无 serial 校验，乱序推进状态机 | `src/net/login/loginclient.cpp:225-230,319-327,589-595,820-847` | **已修复（批次B）** |
| P1 | R3-F19 | F19 | CDN 进程 kill 后立即同步收尾 + 重启竞争 | `src/net/cdn/cdnproxy.cpp:233-292,368` | **已修复（批次B）** |
| P1 | R3-F21 | F21 | CdnSettingsController 跨线程 QPointer TOCTOU | `src/app/controllers/cdnsettingscontroller.cpp:55-74` | **已修复（批次B，P2-A3 残留）** |
| P1 | R3-F18 | F18 | 发布包缺 cdnproxy 与 7za，发行版 CDN/更新不可用 | `cdnproxy/cdnproxy.pro:9`、`.github/workflows/release.yml:147,262,346` | **已修复（批次A）** |
| P1 | R3-F03 | F03 | 登录失败仅 logMessage，无终态信号 | `src/net/login/loginclient.cpp`、`include/net/contracts/iloginservice.h` | **已修复（批次B，复用 loginMessage 出口；≈R2-A1）** |
| P1 | R3-F08 | F08 | 混合模式「已有待支付候补单」每轮重复 candidateFinished | `src/net/orderflow/candidateflowcontroller_replies.cpp:187-193,221` | **已修复（批次C，=R2-L2，新增 `candidateBlocked` 会话级事实）** |
| P1 | R3-F09 | F09 | `paymentStateChanged` 零消费者，支付失败界面不可见 | `src/net/pay/payclient.cpp:76-82,183` | **已修复（批次C，=R2-L6=PAY-H1）** |
| P1 | R3-F04 | F04 | 启动匿名引导被 initLoginCookie 失败回包清空 | `src/net/login/loginclient.cpp:351-358` | **已修复（批次B，=R2-M8）** |
| P1 | R3-F05 | F05 | 匿名快照清空后无重建路径 | `candidateflowcontroller_replies.cpp:221` 链路 | **已修复（批次B，reportSessionLost 重建；=R2-M7）** |
| P1 | R3-F06 | F06 | 余票 status=false 且 messages 空静默，等 15s 假超时 | `src/net/query/queryticket.cpp:239-254` | **已修复（批次C，=R2-L3）** |
| P1 | R3-F07 | F07 | ExistingOrder 成功不清 candidateInfo，下轮误走 Resume | `src/net/orderflow/candidateflowcontroller.cpp:355-358` | **已修复（批次C，=R2-L1）** |
| P1 | R3-F22 | F22 | 删除秘密键只删 QSettings，凭据后端残留 | `src/core/config/config_store.cpp:333-370`、`include/app/platform/secretbackend.h:53-56` | **已修复（批次C，=R2-L8）** |
| P2 | R3-F23 | F23 | 不可解码密文被空串覆盖销毁 | `src/core/config/config_store.cpp:273-316`、`src/core/config/configdata.cpp:140-142` | **已修复（批次E，在 noteExternalWrite 清标记前读取 undecodable 状态，空明文不再覆盖原密文）** |
| P2 | R3-F24 | F24 | 每次提交重新加密全部秘密，嵌套事件循环卡顿 | `src/core/config/configdata.cpp:86-124`、`src/app/platform/secret_store.cpp` | **已修复（批次E，(codec,明文)→密文缓存，明文未变复用密文不再 protect；codec 变更自动失效；tst_config 47→48）** |
| P2 | R3-F13 | F13 | 支付轮次未冻结配置（requireActivePay 读实时） | `src/net/pay/payclient.cpp:84-99` | **已修复（批次D1/D2，requireActivePay 守卫移除，自动路径用控制器冻结快照）** |
| P2 | R3-F14 | F14 | clearRound 不清 m_submitToken，可能重用旧令牌 | `src/net/pay/payclient.cpp:84-89` | **已修复（批次D2，手动续付入口清空陈旧令牌，自动直付保留订单成功时注入的新令牌）** |
| P2 | R3-F15 | F15 | 回退指针无消费方；markHealthy 时机过早 | `src/app/services/updaterollback.cpp:31`、`src/app/main.cpp:213` | **已修复（批次A，指针消费方留注记）** |
| P2 | R3-F11 | F11 | 定时抢票跨年/int 溢出 | `src/app/presentation/grabcontroller.cpp:239-248` | **已修复（批次E，目标日期早于今天推断为次年，millis clamp 到 INT_MAX）** |
| P2 | R3-F27 | F27 | 本地音乐 QUrl(musicFile) 路径构造错误 | `src/app/presentation/musiccontroller.cpp:87-88` | **已修复（批次E，改用 QUrl::fromLocalFile）** |
| P2 | R3-F28 | F28 | 登录框切回二维码页发非法事件，二维码不刷新 | `src/app/views/dialogs/logindialog.cpp:233-252,569,593` | **已修复（批次F2，离开二维码页即清 `m_qrCodeReady`，切回走 createQrCode）** |
| P2 | R3-F31 | F31 | 站点列表嵌套 exec() 无 single-flight | `src/app/presentation/flowview.cpp:176` | **已修复（批次F2，RAII single-flight 闸门拒绝重入）** |
| P2 | R3-F32 | F32 | 构造顺序：lambda 捕获未构造的 m_statusPanel | `src/app/shell/mainwindow.cpp:334-338,348` | **已修复（批次F2，状态面板先于 SessionFlow 构造；R2-A2 组合根注入仍为架构债）** |
| P2 | R3-F29 | F29 | getLoginConf 失败/空数据未区分探测失败与未登录 | `src/net/login/loginclient.cpp:646-668` | **已修复（批次F2，新增 `loginProbeFailed` 事实、Failed 终态与等待方脱离；登录探测门禁同步）** |
| P2 | R3-F10 | F10 | 查询失败信号无 generation，旧轮结算新轮 | `src/net/query/queryticket.cpp:208-299`、`include/net/contracts/iqueryservice.h:103` | **已修复（批次F1，`queryFailed(gen,msg)` + `settle(gen)` 身份校验；tst_net/tst_flows + 查询代次门禁同步）** |
| P2 | R3-F30 | F30 | UI 状态绕过 schema 直接 QSettings | `src/app/shell/mainwindow.cpp:905,940`、`settingdialog.cpp:144-172` | **已修复（批次F3，10 个 UI 键注册进 schema，新增 ByteArray 类型，窗口/设置对话框改走 ConfigService；配置写入门禁固化）** |
| P2 | R3-F20 | F20 | CDN 单线程逐地址阻塞 + 头部上限检查不全 | `cdnproxy/main.cpp:79-82,132-136` | **已修复（批次F4，并行非阻塞连接+胜出撤销，CONNECT 头按结束符位置限流；CDN 门禁固化）** |
| P3 | R3-F12 | F12 | 候补配置冻结条件脆弱（当前 isBusy 门禁不可达） | `src/net/orderflow/candidateflowcontroller.cpp:172-218,240-257` | **已修复（批次F5，冻结改在 entry() 唯一入口显式完成；Resume 保留 candidateInfo 进度，applyEvent 只派发）** |
| P3 | R3-F26 | F26 | Session Cookie 无 host 校验，跨主机带 JSESSIONID | `src/net/transport/networkadapter.cpp:58-72` | **已修复（批次F5，Session 作用域按 12306 精确主机白名单校验；测试用注入缝 + 跨主机失败关闭用例；查询 Cookie 门禁固化）** |
| P3 | R3-F33 | F33 | NetworkStack 裸指针接口面靠注释约定生命周期 | `src/app/main.cpp:217-229` | **注记已补强（批次F5，明确唯一删除点与投递顺序不变量；架构文档同步）** |
| P3 | R3-F34 | F34 | single-flight 逻辑 app/net 两处重复实现 | `src/net/query/queryticket.cpp`、`src/app/controllers/querysessioncontroller.cpp` | **注记已补强（批次F5，接口头明确两层职责边界：app 决定是否发起、net 决定是否执行）** |
| P3 | R3-F25 | F25 | waitForPending 后 commitNow 顺序冗余（降级注记） | `src/app/main.cpp:233-234` | **注记已补强（批次F5，说明两步职责与不可交换顺序）** |
| P3 | R3-F17 | F17 | UPDATE_CHECK_ENABLED 0 使更新链路休眠，缺陷无测试压力 | `include/version.h:15` | **注记已补强（批次F5，明确打开开关前必须保持 F01 的结构门禁与安装单测全绿）** |
| P3 | R3-F35 | F35 | check_layers 前缀匹配可绕过 | `scripts/check_layers.py` | **已修复（批次F10，include 先归一化并经源码树索引解析；目录按路径段匹配、文件名精确匹配；相对路径绕过与 application/ 误命中均补夹具）** |
| P3 | R3-F36 | F36 | 网络线程边界测试实际 QSKIP | `include/net/common/protocolclient.h`、`tests/net/net/tst_net.cpp` | **已修复（批次F6，判定/拒绝决策可安全求值，debug/release 均跑真实跨线程断言；release 另验 send 咽喉；QSKIP 已删除）** |
| P3 | R3-F37 | F37 | check_net_thread_guard 只匹配 virtual void | `scripts/check_net_thread_guard.py`、`include/net/contracts/iqueryservice.h` | **已修复（批次F7，解析所有非 const 纯虚命令 + 非虚 public 入口；原子探针用 `NET_THREAD_EXEMPT` 显式豁免；自测补两条负向夹具）** |
| P3 | R3-F38 | F38 | selftest_gates 夹具重实现逻辑，38 项仅 7 项端到端 | `scripts/selftest_gates.py` | **已修复（批次F11，新增 7 组/14 条门禁进程端到端夹具：完整仓库副本基线应绿、注入违规必红；夹具总数 63→77）** |
| P3 | R3-F39 | F39 | build.sh set -u、tee\|grep 吞失败、增量不清产物 | `scripts/build.sh` | **已修复（批次F8，`set -euo pipefail` + make/测试退出码独立记账；增量新鲜度覆盖 include/src/tests；Qt 路径转换不因 cygpath 失败中断）** |
| P3 | R3-F40 | F40 | 发布门禁只在 ubuntu verify，win/mac job 不跑门禁 | `.github/workflows/release.yml`、`scripts/check_release_packaging.py` | **已修复（批次F8，三平台打包 job 均在本地 checkout 上复读 `scripts/run_gates.py`；发布包门禁固化该约束并补负向夹具）** |
| P3 | R3-F41 | F41 | R2-H3 检查靠子串/构造顺序硬编码 | `scripts/check_settingdialog_wiring.py` | **已修复（批次F9，按函数体/构造 initializer 解析顺序；fail-fast 接受多种写法；校验 7 个设置页共享通知服务；自测补 2 条夹具）** |
| P3 | R3-F42 | F42 | check_ui_boundary 覆盖不足 | `scripts/check_ui_boundary.py` | **已修复（批次F9，补齐 CDN 设置页共 7 个；public 数据成员通用识别；presenter 禁任意 Dialog/QMessageBox/ui->；设置页禁本地 QSettings/ConfigStore）** |
| P3 | R3-F43 | F43 | check_layers 死规则/过宽豁免 | `scripts/check_layers.py` | **已修复（批次F10，删除空置 GRANDFATHERED 与不可达 app 规则；AppConfig 豁免改为 5 个明确实现文件；传递闭包对 core/net 的 MainWindow 依赖不再静默放过）** |

（共 42 项：P0×1 / P1×12 / P2×14 / P3×15；报告总览写 P1×9/P2×23/P3×9，系分类口径差异——本表按报告正文实际编号归类，R2 已知项按报告「已知」标注计入对应级别。）

### P0 — 立即（打开更新开关前必须修）

#### R3-F01 — shouldAbort 语义反转

- 核对：`upgrademanager.cpp:647-650` `const auto alive = hostAlive.lock(); return !alive || alive->load(acquire);` —— 宿主存活且 token 有效时返回 **true**（应中止），语义完全写反；`upgrademanager.h:110 m_hostAlive = make_shared<atomic<bool>>(true)`，全仓仅在析构 `reset()`，无写 false 点；`update_install.cpp:169` 首个写入边界 `if (aborted()) return cancelled()` → `StagingMissing`，完成回调 `:625-629` 报「安装更新包失败」。
- 修复方向：改为 `return !alive || !alive->load(acquire)`；在 `closeEvent` / 退出前把 `m_hostAlive` 置 false 的实际意图补上（当前只在析构释放，退出期无法通知中止）；补「宿主存活→不中止」「宿主释放→中止」两个单测，补完整安装路径测试。
- 验收：宿主存活时安装走完 staging/rename 成功；析构/退出置 false 时安装中止；`version.h` 开关打开后 CI 有完整安装路径覆盖。

### P1 — 高（并发、生命周期、发布、终态）

#### R3-F02 — 登录回包统一 serial 校验

- 核对：仅 `loginclient.cpp:607-609` 用 `serial != m_qrPollSerial` 丢弃迟到回包；`qrFetchReply`/`passwordPrecheckReply`/`localLoginReply`/`uamPasswordReply`/`webLoginReply`/`uamtkReply`/`uamAuthClientReply`/`logoutReply` 均无代次校验，直接改 `m_context` + `advance()`；`:227 QTimer::singleShot(1000*qrRetry)` 不在 `beginRound()`(`:319-327` 只 `cancelQrPoll + context.clear()`) 的取消范围。
- 修复方向：统一按 `serial()` 判定丢弃旧代回包；singleShot 改成员 QTimer，由 beginRound/析构统一 stop；`initLoginCookieReply` 仅成功时捕获匿名快照（合并 R3-F04）。
- 验收：旧轮迟到回包不推进新轮；切页/重进登录页后无残留定时器；补乱序回包测试与门禁。

#### R3-F19 — CDN 进程终止/重启竞争

- 核对：`cdnproxy.cpp:248-292 terminateProcess()` 用 `restartScheduled` 一次性闸门，但 kill 兜底 `:283-291` 在 `process->kill()` 后同步 `onTerminatedFinished()`（`:233-246 finalizeProcess + m_phase=Idle + startPendingConfig`），未等 `finished`。
- 修复方向：`kill()` 后等 `finished`（残留超时兜底 + 进程 detach/独立父级），确认端口释放再启新配置；析构显式 `kill + waitForFinished(短超时)`，不依赖 deleteLater。
- 验收：连续 apply / kill 兜底路径下新旧进程不重叠、端口可绑定；与已修 H2/M1 的 Phase 状态机协同回归。

#### R3-F21 — QPointer 跨线程 TOCTOU

- 核对：`cdnsettingscontroller.cpp:59-65` 网络线程回调 `if (!self) return;` 后 `invokeMethod(self.data(), ..., QueuedConnection)`，两次操作非原子；析构只投 `cancelTest()`，无法保证回调不再执行。
- 修复方向：用 `QSharedPointer`/weak_ptr 控制块或 `invokeMethod(qApp, ...)` + GUI 端弱引用校验（qApp 作为 context 时 QObject 析构自动忽略投递）；P2-A3 文档标 [x] 需同步更正。
- 验收：GUI 对象在判空与投递之间析构的竞态测试；退出压测无 UAF。

#### R3-F18 — 发布包缺 cdnproxy/7za

- 核对：三平台发布只复制主程序与图标（`release.yml:147/262/346`）；`cdnproxy.pro:9 DESTDIR=$$OUT_PWD/../app` 的 helper 不在产物；全仓无 7za 引用；`version.h:15 UPDATE_CHECK_ENABLED 0`。
- 修复方向：CI 中把 cdnproxy 与 7za（或 Qt 内置解压）纳入三平台产物并校验存在性；新增发布包清单完整性门禁。
- 验收：三平台产物清单含 helper 与解压工具；与 R3-F01 同批，打开更新开关后端到端可更新。

#### R3-F03 / F08 / F09 / F04 / F05 / F06 / F07 / F22 — 已知 R2 项，已合并修复

均为「失败/结束不发终态结果」同源问题，已在 R2 章节逐条核实并合并实施：批次 B/C 为登录、查询、订单/候补、支付补上可消费的终态事实；`R2-A1`（跨域统一终态接口）仍作为架构债保留注记。R3-F09 与 PAY-H1 合并，R3-F04 与 F02 的 `initLoginCookieReply` 修复合并。

### P2 — 正确性、配置/密钥、UI

#### R3-F23 — 不可解码密文被空串覆盖

- 核对链条：`config_store.cpp:275 noteExternalWrite` → `appconfig.cpp:242 configData.setValue` → `configdata.cpp:140-142 clearUndecodableSecret` 先清标记；`config_store.cpp:283-292` 的 `undecodable && empty → writesToDisk=false` 保护在 GUI 路径因标记已清而失效；空明文 protect 返回 ok → `:316` 把 `""` 写盘，原密文永久丢失。
- 修复方向：保护与清标记顺序对调；空明文不得作为「保护成功」的写入结果；`ConfigData::setValue` 对秘密键不要无条件清 undecodable（应由用户实际提供新值触发）。
- 验收：不可解码密文经任何路径（视图 setValue / 直接 ConfigStore）都不被覆盖；补回归测试。

#### R3-F24 — 每次提交重新加密全部秘密

- 核对：`configdata.cpp:89-124` 遍历所有非默认绑定逐键 `store.setValue`，秘密键每次 commit 都触发 protect；叠加 `secret_store.cpp` 嵌套 QEventLoop（20s）与 `main.cpp:233-234` 退出顺序。
- 修复方向：saveToStore 只写脏键；秘密只在值变化时保护。
- 验收：无变更的 commit 不产生 protect 调用；补 spy 后端计数测试。

#### R3-F13/F14 — 支付轮次配置未冻结 / 令牌未清

- 核对：`payclient.cpp:90-99 requireActivePay` 读实时 `configSnapshot()`，`PayContext.config` 未赋值，违背每轮冻结约定（直付路径还跳过该检查）；`clearRound`(`:84-89`) 不清 `m_submitToken`。
- 修复方向：轮次开始快照配置；结算时整体 clearRound 含令牌；与 `PAY-M4` 统一 activePay 口径一并设计。
- 验收：轮次中改配置不影响本轮；旧 REPEAT_SUBMIT_TOKEN 不跨轮重用。

#### R3-F15 — 回滚指针消费方与 markHealthy 时机

- 核对：`.yunying_current` 唯一读者 `upgrademanager.cpp:484`；`updaterollback.cpp:31` 写回的 previousDir 无启动器消费；`main.cpp:213 markHealthy` 在 `show()` 后、`a.exec()`(`:215`) 前。
- 修复方向：明确指针消费方（启动器/自举层），或删除无效写回；markHealthy 移到首帧/网络栈启动完成后。
- 验收：新版本首帧崩溃能被回滚标记捕获；指针有明确读者。

#### 其余 P2（F11/F27/F28/F31/F32/F29/F10/F30/F20）

- **F11**：`grabcontroller.cpp:239 QDate(now.date().year(), MM, dd)` 跨年得到过去时间 → `:245 secs<=0` 立即开抢；`int(secs*1000)` 截断。用当年/次年推断并处理溢出。
- **F27**：`musiccontroller.cpp:87-88 QUrl(musicFile)` 改 `QUrl::fromLocalFile`（同文件 `:27` 已正确使用）。
- **F28**：`logindialog.cpp:233-252` 切页投递 `resumeQrPolling()`，但 `m_qrCodeReady` 在退出轮询时未清（`:569` 置位，`:593/599/605/611` 清），`scheduleQrPoll` 只在 LoginPollingQr 有效，Idle 下被拒。
- **F31**：`flowview.cpp:176` 队列回包链里同步 `dialog.exec()` 且无 single-flight，重复触发叠模态循环。
- **F32**：见 R2-A2，`mainwindow.cpp:334-338` lambda 捕获 `:348` 才构造的 `m_statusPanel`；补构造顺序冒烟测试。
- **F29**：`loginclient.cpp:646-668` getLoginConf 失败/空数据以 `loginConfProbed(false)+Failed` 推进，探测失败与未登录未区分（≈R2-A1）。
- **F10**：`queryticket.cpp:232/244 emit queryFailed(FeedbackMessage)` 无 generation，`mainwindow.cpp` 收到即 `m_querySession.settle()`，旧轮失败结算新轮；改为信号携带轮次号、settle(gen) 校验。
- **F30**：`mainwindow.cpp:905/940`、`settingdialog.cpp:144-172` 直接 QSettings 读写 geometry/tab 等键，绕过 schema；按项目「所有键必须注册」规则收编。
- **F20**：`cdnproxy/main.cpp:132-136` 单线程逐地址 `waitForConnected(2000)`；`:79-82` 头部上限只在 `headerEnd<0` 生效，部分头可无限增长。

### P3 — 架构注记与静态检查覆盖缺口

#### 架构注记（F12/F26/F33/F34/F25/F17）

- **F12**：`candidateflowcontroller.cpp:172-218 entry()` 每轮 `beginEpoch + context.clear()`，冻结条件仅在 `(Begin||Resume) && !isActive()`（`:124/135/145 isActive 门禁`），当前不可达但逻辑脆弱；明确 Resume 保留进度约定并加保护。
- **F26**：`networkadapter.cpp:58-72` Session 分支只认匿名 JSESSIONID，不校验 host；范围已收窄为匿名 Cookie，是否跨主机越界需结合 redirect 白名单评估。
- **F33/F34/F25/F17**：NetworkStack 裸指针生命周期靠 `main.cpp:217-229` 注释约定；single-flight 在 app/net 两处重复；`main.cpp:233-234 waitForPending` 后 `commitNow` 冗余；`version.h:15` 更新开关关闭使 F01 无测试压力。均为加固/注记，随对应主项处理。

#### 静态检查与测试缺口（F35–F43）

- **F35/F43**：已把 `check_layers.py` 的 include 判定改为先 `normalize_include()`（消掉 `./`、`..`、`include/` 前缀并按源码树索引解析成仓库相对路径），目录规则用路径段匹配、文件名规则精确匹配；删除空置的 `GRANDFATHERED` 与 `layer_of()` 永不返回的 `app` 规则；`AppConfig` 标识符豁免从 config/session 整目录收窄到 5 个明确实现文件；传递闭包中 core/net 触及 MainWindow 也按违规处理。
- **F36**：已复现默认构建走 `QSKIP`（release 才验 send）。修复后 `isOnNetworkThread()` 与 `allowedOnNetworkThread()` 是独立可测的决策入口，debug/release 都在 `httpTransportRejectsCrossThreadSend()` 中执行真实跨线程判定与日志断言，仅 `Q_ASSERT_X` 的终止行为限定 release 覆盖。
- **F37**：已改为解析所有 `= 0` 纯虚声明中的非 const 命令，不再限返回 `void`；`MidTrainQuery` 等非虚 public 入口从头文件自动提取；`tryBeginTicketQuery()` 这类只碰原子量的探针用 `NET_THREAD_EXEMPT` 注释显式豁免，避免把任意线程安全的观察器误判为网络命令。
- **F38**：已在 `selftest_gates.py` 增加 `_copy_repo()` 与 7 组端到端进程夹具（flow_strategy/redaction/layers/cdn_lifetime_deep/config_writes/widget_ownership/project_status）。每组在完整仓库副本上先跑门禁进程确认基线绿，再注入真实违规源码确认同一进程红；同时保留 `SELFTEST_DEBUG=1` 输出失败门禁详情的能力。夹具总数由 63 增至 77。
- **F39**：已改为 `set -euo pipefail`；`make | tee` 的退出码独立保存，warning/error 只作为记账条件而非吞掉失败；QtTest 的非零退出码也纳入 `fail`。增量新鲜度检查从“套件自身 cpp”扩展到 `include/src/tests` 的 cpp/h，命中即强制重建该套件；`cygpath` 失败不再因 `set -e` 误中断。
- **F40**：Linux/Windows/macOS 三个打包 job 均在各自 checkout 后复读 `scripts/run_gates.py`，不再只依赖 ubuntu `verify` job；`check_release_packaging.py` 把这一点纳入平台规则，并在 `selftest_gates.py` 中补了“删除打包 job 门禁步骤必红”的端到端夹具。
- **F41**：已改为按 `MainWindow` 构造函数体/initializer 与 `createDockWidget()` 函数体解析初始化顺序；`SettingDialog` 构造期 fail-fast 接受 Q_ASSERT/Q_CHECK_PTR/qFatal/throw/早退 guard 等多种写法，release guard 必须真实早退，并逐个校验 7 个设置页都收到同一个 `m_notifications`。
- **F42**：已把设置分区清单从 6 个补到 7 个（含遗漏的 CDN 页），public 数据成员改为按 C++ 声明形式通用识别；presenter 禁任意 `*Dialog`、`QMessageBox`、`ui->` 直连；设置页/local shell 禁本地 `QSettings`/`core::ConfigStore`。

### 修复顺序与端到端验收

1. **P0**：R3-F01（先修语义反转 + 补完整安装路径单测），与 R3-F18、R3-F17 同批处理——**打开更新开关前必须完成**，否则 100% 用户更新失败。
2. **P1 并发/生命周期**：R3-F02（登录 serial）与 R3-F04 合并；R3-F19 与已修 H2/M1 的 Phase 状态机协同；R3-F21 单独 PR（QPointer→context 对象）。
3. **P1 终态（合并 R2）**：R3-F03/F05/F06/F07/F08/F09/F22 统一走 `R2-A1` 的终态事实接口；R3-F09 与 PAY-H1 合并，不重复造信号。
4. **P2 配置/密钥**：R3-F23/F24 同批（共用 spy 后端，注意与 R2-H1/H2 回归）；R3-F13/F14 与 PAY-M4 合并；其余按文件就近修。
5. **P2/P3 查询与检查器**：R3-F10 与 R1 P2-B1 协同；F35–F43 统一在检查器加固批次处理，F39/F40 优先（构建/CI 可信度是其他门禁的前提）。
6. **总门**：`QT_DIR=/c/Qt/6.12.1/mingw_64 MINGW_DIR=/c/Qt/Tools/mingw1510_64 INCREMENTAL=1 scripts/build.sh` 全绿（0 error / 0 warning、测试 0 failed、门禁全绿）。
7. **端到端场景**：打开更新后安装成功并可回滚；登录乱序回包/切页不破坏状态机；发布包含 helper 与解压工具；配置不可解码密文不被覆盖；失败路径均有可见终态——不得静默。

---

## 第三轮后新发现修复计划（N，2026-12-15）

> 来源：第三轮全项目评审后新一轮审阅报告，编号 N01–N85 中的 21 组新发现（含“新发现”与“仍未闭环”两类）。行号为报告快照位置，实施时按当前代码核对。
> 状态：**A–E 五批 + 补充批次 F 全部实现并提交**（A=9c27202、B=30d4110、C=a424ddd、D=45d372c、E=4df127f、F=6875f69）。每批均增量构建全绿（0 error/0 warning、27 suites 0 failed、门禁全绿、自检夹具全过）。门禁数 43→48，新增 check_secret_settings / check_session_lifecycle / check_clock_contract / check_ui_freeze_leaks / check_termination_contract。第三轮后新发现 21 组问题与后续 N33 全部闭环。**
> 同源提示：N31/N62 与 R3-F03/F08 同源；N18/N30 与 R3-F02 同源；N63 与 R1-P1-3 同源；N01/N81 与 R3-F25/R2 退出提交同源。均在本轮统一闭环。

### 总览（22 组）

| 批次 | 编号 | 问题 | 优先级 |
|------|------|------|--------|
| A 发布 | N51 | Linux AppImage 写死 `src/app/release/yuny`，实际单配置 Unix 产物在 `src/app/yuny`，`cp` 必失败 | P0 |
| A 发布 | N53 | 7za 提取器复制 `command -v 7z`（p7zip 包装脚本）进包，最小容器缺系统 p7zip 时更新必失败 | P0 |
| B 配置密钥 | N02 | `ConfigStore::remove` 写保护下静默丢弃且无 revision 保护，凭据删除可被嵌套循环覆盖 | P1 |
| B 配置密钥 | N37 | `remove` 不清理 `gSecretProtectCache`，取消记住后重存同明文写回悬空钥匙串标记 | P1 |
| B 配置密钥 | N01/N81 | 退出 `waitForPending` 后 `commitNow()` 又派生异步密钥任务，drain 竞态 | P1 |
| B 配置密钥 | N03 | 授权码 `textChanged` 每键写秘密键 + 回填触发写 + busy 期静默丢弃 | P2 |
| B 配置密钥 | N47 | 先输入后勾选「记住授权码」不写模型/磁盘 | P2 |
| B 配置密钥 | N67 | 取消「记住 SendKey」从不删除已存键，旧 key 继续留盘/发通知 | P2 |
| C 登录会话 | N18/N30 | QR 重试 `QTimer::singleShot` 未追踪，切页/登录后注入陈旧 `RetryQr` | P1 |
| C 登录会话 | N28 | 注销不停止抢票/订单/候补/支付，旧会话后台继续轮询 | P1 |
| C 登录会话 | N31/N62 | 登录失败事实缺失+重复弹窗；busy 无复位出口卡「登录中…」 | P1 |
| C 登录会话 | N34 | 订单终态不清 `m_context`，`REPEAT_SUBMIT_TOKEN` 跨账号泄漏 | P1 |
| C 登录会话 | N36 | 注销/登录失败不清 `SessionData`，B 复用 A 的乘车人/apptk | P1 |
| D 时钟 | N09/N84 | `Ntp` udp socket 无父对象泄漏、旧 socket 排队信号误伤新 socket、超时仅连接后启动 | P2 |
| D 时钟 | N82 | `sysutil` 用本地时间填 `tm` 致夏令时拨快 1h，`tv_nsec` 整数除法丢失毫秒 | P2 |
| D 时钟 | N83 | 抢票横幅 `QTime::secsTo` 跨午夜变负，定时抢票取消后 1Hz 定时器不停 | P2 |
| D 时钟 | N85 | RTT 用墙钟计时，校时拨钟产生坏样本，`int total` 溢出 | P3 |
| E UI/泄漏 | N63 | `DoubleListWidget` 双击绕过抢票冻结 | P1 |
| E UI/泄漏 | N66 | `traintablecontroller::present` 抢票中仍改 `SelectionModel` | P3 |
| E UI/泄漏 | N12 | `NotifyManager` 置顶控件无父对象泄漏、退出残留 | P3 |
| E UI/泄漏 | N16 | 6 处 `new QButtonGroup` / 对话框无父对象常驻泄漏 | P3 |
| F 终态消费 | N33 | `FlowTermination` 的 category/detail 无 app 消费者；停抓票读实时配置而非本轮冻结快照 | P2 |

### 批次 A — 发布（N51/N53）

- **N51**：`release.yml` 的 AppImage 步骤写死 `cp src/app/release/yuny`；`src/app/app.pro` 未设 `DESTDIR`，单配置 Unix 构建产物为 `src/app/yuny`。改为像 `cdnproxy` 一样 `find` 可执行主程序（`test -n` 失败即中止），并在 `check_release_packaging.py` 按“实际产物定位方式”校验，不再接受写死 release 路径。
- **N53**：`Fetch 7za` 步骤 `command -v 7z || command -v 7za` 在 Ubuntu 选中 p7zip 的包装脚本；改为优先复制独立 `7za`（`/usr/bin/7za`）或官方静态包，并在最小容器对产物跑真实 `7za x` 冒烟。门禁同步校验。

### 批次 B — 配置与密钥（N02/N37/N01-N81/N03/N47/N67）

- **N02/N37**：`remove()` 与 `setValue()` 对称——捕获 revision、嵌套事件循环后比对；删除意图不静默丢弃，排队并在提交结束后按“最后一次意图”合并回放；`codec->remove()` 后在 `gStateMutex` 下清理 `gSecretProtectCache` 对应条目。
- **N01/N81**：退出路径 `commitNow()` 后循环 `waitForPending()` 至无新任务；从缓存根因减少重复 protect/remove。
- **N03/N47**：授权码改 `editingFinished`/失焦持久化，回填用 `QSignalBlocker`；勾选「记住」时把当前编辑框文本写入模型再置标志。
- **N67**：取消「记住 SendKey」时清空输入框并 `remove(kWxNotifySendKey)`，编辑镜像模型、持久化门控。

### 批次 C — 登录会话生命周期（N18/N28/N31/N34/N36/N62）

- **N18/N30**：`ScheduleQrRetry` 改为 `LoginClient` 成员 `QTimer`，`beginRound/cancelQrPoll/exitQrPolling/logout/终态/析构`统一 `stop()`，回调查 `m_roundSerial`。
- **N28**：`logoutSucceeded/loginStateChanged(false)` 作为完整会话拆卸点，停抢票定时器、取消订单/候补/支付、清 `SessionData` 与 round 状态。
- **N31/N62**：所有失败分支统一 `failureCategory` + 非空 detail，终态钩子作唯一失败出口，移除回包内重复 `loginMessage`；GUI busy 在所有终态复位。
- **N34/N36**：订单终态/成功/stopAndReset/注销清 `m_context`；`SessionData` 在注销/登录失效及 `getPassengerInfoReply` 入口先清后写。

### 批次 D — 时钟（N09/N82/N83/N84/N85）

- **N09/N84**：`udp` 父对象化/析构删除；`clearUdp()` 先 `disconnect` 并校验 `sender()==udp`；`syncTime` 立即启动超时并接 `errorOccurred`。
- **N82**：`toUTC().toSecsSinceEpoch()/timegm` 求纪元秒；纳秒 `qint64(msec)*1000000`。
- **N83**：`QElapsedTimer` 单调计时 + `qMax(0,…)`；非活跃态停表。
- **N85**：RTT 改单调时钟（`QElapsedTimer`/`steady_clock`），钳制负值，累加用 `qint64`。

### 批次 E — UI 冻结与泄漏（N12/N16/N63/N66）

- **N63**：`DoubleListWidget` 所有修改方法（含双击、`*All`、拖放）入口加 `if (!isEdit) return;`，补冻结测试。
- **N66**：`present()` 用 `if (!grabbing && !m_flowActive)` 包住所选模型更新。
- **N12/N16**：`Notify` 控件、`QButtonGroup` 父对象化或析构统一清理，早退分支 `delete`。

### 补充批次 F — 终态事实消费（N33）

- **N33 失败原因无消费者**：`FlowTermination` 新增 `std::shared_ptr<const ConfigData> config`，订单与候补两条 `onTerminal()` 在 `m_context.clear()` 之前把本轮冻结快照拷入终止事实；`AppController` 新增 `flowFailed(FeedbackMessage)` 信号，按 `category` 经纯函数映射严重程度、`detail` 作为不含敏感信息的文案发出；`MainWindow` 统一落到 **toast / 日志 / 状态栏** 三个出口。AppController 仍只翻译事实，不反向依赖 MainWindow。
- **N33 决策读实时配置**：候补失败是否停抓票改读 `termination.config->candidateSetting.onlyCandidate`（本轮冻结快照），不再读可被中途改写的 `m_config`；快照缺失属异常路径，保守停抓票。新增 `check_termination_contract.py` 锁定上述契约，并补 5 个负向自检夹具（不带快照 / 回读实时配置 / 不发信号 / 不落 toast）。

### 修复顺序与端到端验收

1. **批次 A**（发布可信度）→ **B**（配置/密钥）→ **C**（登录/会话）→ **D**（时钟）→ **E**（UI/泄漏）→ **F**（终态事实消费），由易到难、风险隔离。
2. 每批：`QT_DIR=/c/Qt/6.12.1/mingw_64 MINGW_DIR=/c/Qt/Tools/mingw1510_64 INCREMENTAL=1 scripts/build.sh` 全绿（0 error / 0 warning、全测试 0 failed、门禁全绿、自检夹具全过），随后提交。
3. 门禁用“实际行为/结构边界”校验，避免子串硬编码；每批补对应自检夹具（违规必红、正确不误报）。
4. 总门：五批完成后 `docs/PROJECT_STATUS.md` 与代码现状一致，工作区干净。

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
