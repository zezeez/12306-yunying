# 代码评审修复计划

> 来源：架构/设计问题与多线程问题评审报告（A1–A11、T1–T11）
> 生成日期：2026-12-09
> 性质：**只读规划文档**，未修改任何代码。所有证据已对照当前代码逐条核实。
> 基线分支：`refactor/architecture-and-ui-layout`（核对时工作区干净）

---

## 0. 核对结论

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
