# 代码评审修复计划

> **最新状态（2026-12-14）**：来源《云映（12306 客户端）代码评审报告》，问题编号 H1–H2 / M1–M4 / A1–A6，共 12 项；**12 项全部实施并通过测试/门禁**。其中 A5 经两次需求收敛后定为「只记录 Analyse（analyzeBatch）耗时，超 10ms 告警」并完成。见下方「2026-12-14 新一轮评审修复计划」与「实施记录」。
> 历史计划（2026-12-09）：来源 A1–A11、T1–T11，见本文件第 0–9 节。
> 追加计划（2026-12-14 第二轮）：R2-H1–H3 / R2-M7–M8 / R2-L1–L3 / R2-L6–L8 / R2-A1–A2，共 13 项；**P0 三项（R2-H1/H2/H3）已修复并提交（`d7239fa`），其余 10 项待修复**；编号与上一轮 H/M/A 隔离，见「第二轮评审修复计划（R2）」章节。**三套编号相互独立，请勿混用。**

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
> 状态：13 项均已对照当前代码核实；**P0 三项（R2-H1/H2/H3）已修复并通过增量构建、全部单测与门禁**，其余 10 项待修复。其中 R2-A1 含报告表述需修正之处，见该项「核实」。
> 核对日期：2026-12-14；下列位置为核实时的当前代码位置，实施时须再次按实际代码确认。

### 总览

| 优先级 | 编号 | 问题 | 状态 |
|--------|------|------|------|
| P0 | R2-H1 | 未勾选“记住密码”仍调用 `protectSecret`，明文进系统钥匙串 | 已修复 |
| P0 | R2-H2 | 凭据保护期间嵌套事件循环重入，旧 `coerced` 覆盖新输入 | 已修复 |
| P0 | R2-H3 | `SettingDialog` 早于 `NotificationService` 构造，7 个页面持有 `nullptr` | 已修复 |
| P1 | R2-M7 | `reportSessionLost` 清空匿名快照后无重建路径 | 待修复 |
| P1 | R2-M8 | 启动匿名引导快照被并发的 `initLoginCookie` 失败回包清空 | 待修复 |
| P1 | R2-L1 | ExistingOrder 成功路径漏清 `candidateInfo`，下一轮误走 Resume | 待修复 |
| P1 | R2-L2 | 混合模式“已有待支付候补订单”每轮重复 `checkFace` | 待修复 |
| P1 | R2-L3 | 余票 `status=false` 且 `messages` 为空时无终态事实，等 15s 假超时 | 待修复 |
| P1 | R2-L6 | `paymentStateChanged` 无消费者，支付失败在界面无可见结果 | 待修复 |
| P1 | R2-L7 | `keepAuthCode=true` 时清空授权码无效，旧码仍发信 | 待修复 |
| P1 | R2-L8 | 取消记住/删除秘密键只删 QSettings，钥匙串条目永久残留 | 待修复 |
| P2 | R2-A1 | “无终态/静默失败”跨多域系统性缺失，缺统一终态事实 | 待修复 |
| P2 | R2-A2 | MainWindow 隐式组装二十余组件，构造顺序缺陷且缺接线测试 | 待修复 |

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
