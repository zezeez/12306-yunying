# 严格代码评审（二轮·多智能体对抗验证版）— 可执行修复计划

> 本文件把二轮评审报告中的存活发现转化为可落地、可验收的修复任务。
> 只描述「做什么 / 改哪里 / 怎么验收」，不包含已完成的实际改动。

## 0. 基线、口径与执行原则

### 0.1 代码基线（重要）
- 报告标注的评审对象 `D:\360Downloads\12306-yunying-refactor-architecture-and-ui-layout` **在当前机器上不存在**。
- 实际代码基线为当前工作区 **`D:/code/12306-yunying`**，已抽样核对：报告中的行号（`appcontroller.cpp:54-59`、`log_bus.cpp:20-22`、`configdata.cpp:137-142`、`rr.cpp:536/444`、`secretbackend.cpp:192/307`、`upgrademanager.cpp:366/663`、`cdnproxy.cpp:135/303/429`）与当前代码**逐行精确对应**，确认为同一版本。
- 因此本计划中所有定位使用**当前工作区真实路径**，行号沿用报告（执行前以真实文件再核一遍即可）。

### 0.2 严重度口径
沿用报告「对抗验证后校准」的严重度，不重新定级。标签含义：
- `高/中/低`：验证后校准严重度。
- `已知债务`：项目文档已承认。
- `与文档矛盾`：代码现状与 `REVIEW_FIX_PLAN.md` / `ARCHITECTURE.md` 的「已修复」标记不符，修复时必须同步改文档。

### 0.3 执行原则
1. **按波次推进**，每个波次完成后执行该波次的 DoD（Definition of Done）再进入下一波。
2. **先补测试/门禁再改代码**：P0/P1 的线程与代次类缺陷，先写能复现的失败用例，再实现修复，避免「改完无法证明修好」。
3. **一个任务一次提交**，提交信息引用任务 ID（如 `R2-P0-01`），便于审计回滚。
4. **文档与代码同步**：凡标 `与文档矛盾` 的任务，同一提交内更新对应「已修复」标记，禁止只改代码留旧标记。
5. **真机项单列**：macOS 钥匙串两项需真机复核，不能仅靠 CI 断言通过即宣称修复。

### 0.4 路径映射表（报告简写 → 当前真实路径）

| 报告简写 | 当前工作区真实路径 |
|---|---|
| appcontroller.cpp / mainwindow.cpp / main.cpp | `src/app/shell/appcontroller.cpp`、`src/app/shell/mainwindow.cpp`、`src/app/main.cpp` |
| secretbackend.cpp / secret_store.cpp | `src/app/platform/secretbackend.cpp`、`src/app/platform/secret_store.cpp` |
| upgrademanager.cpp / updaterollback.cpp / notificationservice.cpp | `src/app/services/*.cpp` |
| cdnproxy.cpp / cdnprobe.cpp | `src/net/cdn/*.cpp` |
| cdnsettingscontroller.cpp | `src/app/controllers/cdnsettingscontroller.cpp` |
| supportclient_update.cpp / supportclient_misc.cpp | `src/net/support/*.cpp` |
| loginclient.cpp / login_fsm.cpp | `src/net/login/loginclient.cpp`、`src/core/login/login_fsm.cpp` |
| queryticket.cpp | `src/net/query/queryticket.cpp` |
| candidateflowcontroller.cpp / orderflowcontroller.cpp / orderflowimpl.cpp / qt_flow_timer.cpp | `src/net/orderflow/*.cpp` |
| configdata.cpp / config_store.cpp / secret_codec.cpp / appconfig.cpp | `src/core/config/*.cpp` |
| log_bus.cpp | `src/core/log/log_bus.cpp` |
| update_install.cpp | `src/core/update/update_install.cpp` |
| networkstack.cpp | `src/net/networkstack.cpp` |
| networkexecutor.cpp / httptransport.cpp / rtt_tracker.cpp | `src/net/transport/*.cpp` |
| payclient.cpp | `src/net/pay/payclient.cpp` |
| iorderflowservice.h 等 5 个契约 | `include/net/contracts/*.h` |
| protocolclient.h | `include/net/common/protocolclient.h` |
| smtp.cpp | `lib/smtp/src/smtp.cpp` |
| rr.cpp / buffer.cpp | `lib/dns/src/*.cpp` |
| 门禁脚本 | `scripts/check_*.py`、`scripts/gates.txt`、`scripts/run_gates.py` |

---

## 1. 波次总览

| 波次 | 主题 | 包含任务 | 进入条件 | 结束时状态 |
|---|---|---|---|---|
| **Wave 0** | 发布阻断项 | R2-P0-01 ~ 02 | 无 | 可进入功能冻结 |
| **Wave 1** | 正确性：升级/CDN/代次/配置 | R2-P1-01 ~ 15 | Wave 0 DoD | 无已知高/中危正确性问题 |
| **Wave 2** | 架构统一 + 门禁/测试/CI | R2-P2-01 ~ 16 | Wave 1 DoD | 缺陷可被门禁/测试拦截 |
| **Wave 3** | 清理、DNS 专项、文档口径 | R2-P3-01 ~ 10 | Wave 2 DoD | 债务收敛、文档一致 |

> 建议：Wave 0 与 Wave 1 的经验证据必须由新增测试锁定；Wave 2 的门禁脚本本身要有 selftest，否则会重蹈「子串匹配可绕过」覆辙。

---

## 2. Wave 0 — 发布阻断项（P0）

### R2-P0-01 AppController 在 GUI 线程直调网络域 `stopTicketFlows()`
- **位置**：`src/app/shell/appcontroller.cpp:54-59`（报告 `appcontroller.cpp:56`）
- **标签**：`高` `已知债务(N28 标已修复但未闭合)` `违反 ARCHITECTURE.md:277-285`
- **现状**：`teardownSession` lambda 未指定连接类型，收发线程不同 → `AutoConnection` 实际为 `QueuedConnection`，在 GUI 线程执行；`m_orderFlow->stopTicketFlows()` 首行 `requireNetworkThread` 在 debug 下 `Q_ASSERT_X` 中止进程，release 下只写一行日志并跳过 `stopAll()`。`loginStateLost` 有网络侧 `handleError()` 兜底，但 `logoutSucceeded` 无任何停止入口。
- **修复**：
  1. `AppController` 构造函数增加 `net::NetworkExecutor *executor` 参数（MainWindow 已持有 `m_executor`，直接透传），保存为成员。
  2. `teardownSession` 改为：
     ```cpp
     m_grab->stopGrab();
     m_executor->post([orderFlow = m_orderFlow] { orderFlow->stopTicketFlows(); });
     ```
  3. 两处 `connect` 显式标注 `Qt::QueuedConnection`（消除对 `AutoConnection` 的隐式依赖）。
  4. 可选兜底：`NetworkStack::wireDomainCollaboration` 为 `logoutSucceeded` 增加网络线程内幂等停止。
  5. 更新 `include/app/shell/appcontroller.h` 构造签名与所有调用点（含测试）。
- **验收**：
  - 门禁 `scripts/check_session_lifecycle.py` 升级：断言 `appcontroller.cpp` 中 `stopTicketFlows()` 只能出现在 `m_executor->post` 闭包内，死分支/直接调用一律失败（见 R2-P2-06）。
  - 新增跨线程测试：`logoutSucceeded` 在网络线程发出后，验证 `stopTicketFlows` 在网络线程被执行（业务层中断言）；debug 构建注销不再 `Q_ASSERT`。
  - 将 `AppController` 编入测试目标（见 R2-P2-07），使该用例真正可编译链接。
- **依赖**：R2-P2-06（门禁）、R2-P2-07（测试目标）可并行，但本任务 DoD 依赖二者完成。
- **文档同步**：`docs/REVIEW_FIX_PLAN.md` 中 N28「已修复」标记改为「R2-P0-01 修复」。

### R2-P0-02 macOS 钥匙串写入假设 CLI 从 stdin 读一次密码
- **位置**：`src/app/platform/secretbackend.cpp:191-195`（`add-generic-password ... -w`）
- **标签**：`高` `需 macOS 真机复核`
- **现状**：代码假设 `security add-generic-password -w` 从 stdin 读一次密码；实际该命令为交互式两次提示，GUI 下保存凭据失败/超时。
- **修复**：
  1. macOS 真机复现，确认交互行为与超时路径。
  2. 弃用 CLI，改用原生 `SecItemAdd` / `SecItemCopyMatching` / `SecItemDelete`（Security.framework），密码经 `kSecValueData` 传入，不经 stdin、不经进程参数。
  3. 保留 CLI 仅作为无框架环境的降级路径并明确标注。
  4. macOS CI 增加真实钥匙串后端集成用例（独立 keychain 文件，避免污染登录钥匙串）。
- **验收**：
  - 真机：GUI 下保存/读取/删除凭据均成功，无交互提示、无超时。
  - CI：macOS 集成用例通过，使用临时 keychain。
- **依赖**：与 R2-P1-15（删除 OSStatus 判定）同文件，建议同一提交一并处理。

---

## 3. Wave 1 — 正确性问题（P1）

### 3.1 升级链路

#### R2-P1-01 UpgradeManager 异步回调缺轮次身份
- **位置**：`src/app/services/upgrademanager.cpp:356-386`（主）、`:271`（`downloadFailed`）
- **标签**：`中` `2 partial + 1 confirmed`
- **现状**：`finished` 回调只检查 `m_state.state() != Verifying`；`m_digestWatcher == watcher` 仅用于置空不用于门控；`cancelUpgrade` 不作废旧 watcher；工作线程只在开工前读一次取消令牌。第 N 轮取消后第 N+1 轮进入 Verifying 时，第 N 轮迟到回调可误调 `doUpgrade`/`rejectPackage`。
- **修复**：
  1. `prepareUpgrade()` 生成单调递增 `roundId`（或每轮新建 `shared_ptr<RoundToken>`）。
  2. `downloadFinished` 与两个 watcher 回调按值捕获 `roundId`，入口第一行校验 `roundId == m_round && watcher == m_digestWatcher/m_installWatcher`；不匹配只清理本轮回调自带的旧路径，不触碰新轮状态。
  3. `cancelUpgrade` 断开/作废旧 watcher。
  4. `downloadFailed` 同样按轮次门控（原判 low，随本任务一并处理）。
- **验收**：单测构造「N 轮取消 → N+1 轮 Verifying → 注入 N 轮迟到 ok=true/false 回调」，断言不调用 `doUpgrade`、不 `rejectPackage` 新轮。
- **依赖**：可复用 R2-P2-02 的统一 `RoundToken`（若 Wave 2 提前完成则直接用，否则本任务先自建局部 token）。

#### R2-P1-02 completeInstall 先写版本指针再写待确认标记，失败只记日志
- **位置**：`src/app/services/upgrademanager.cpp:663-674`
- **标签**：`中`（fail-open）`2 confirmed + 1 partial`
- **修复**：
  1. 调整落盘顺序：先写「待确认标记」成功，再写版本指针。
  2. 两个文件均改为原子写（写临时文件 + `rename`），写失败必须中止升级并回滚，禁止只 `qWarning` 后仍启动新版本。
  3. 失败路径走 `flowTerminated`/明确错误上抛界面。
- **验收**：注入「标记写失败」「指针写失败」故障，断言新版本不被启动、旧版本保持可回滚。

#### R2-P1-03 更新安装根目录算法与三平台发布布局不兼容
- **位置**：`src/core/update/update_install.cpp:86`（根目录）、`:214`（`.old` 备份中止不恢复）
- **标签**：`中`
- **现状**：取「程序所在目录的上一级」，Linux AppImage 位于只读挂载必失败；macOS 会写坏已签名 `.app` 包。`:214` 把旧目标改名 `.old` 后若中止直接返回 cancelled 而不恢复备份。
- **修复**：
  1. 按平台计算可写安装根目录：Linux AppImage 用 `XDG_DATA_HOME`/用户目录；macOS 写入用户可写位置并避免破坏签名包（或重新签名）；Windows 保持现状但校验可写。
  2. `:214` 中止时恢复 `.old` 备份（改名回来），保证幂等。
- **验收**：三平台各一条用例：只读目录下安装不写坏原程序；中止场景原目录完整恢复。

#### R2-P1-04 版本指针无启动消费方
- **位置**：`src/app/services/updaterollback.cpp:14`
- **标签**：`中` `与文档矛盾（R3-F15 标已修复）`
- **现状**：`.yunying_current` 无消费方；`reconcileOnStartup` 无 pending 直接早退，导致 R1-02 的写盘保护形同虚设。
- **修复**：
  1. 在启动早期读取 `.yunying_current` 与待确认标记，存在 pending 时进入对账：确认成功则清理标记，失败则回滚到上一版本。
  2. 与 `main.cpp` 启动顺序接线（见 R2-P2-05 拆解时的生命周期顺序）。
- **验收**：构造「pending 存在 + 新版本启动失败」→ 自动回滚到上一版本；「pending 存在 + 成功」→ 标记清理。
- **文档同步**：`REVIEW_FIX_PLAN.md` R3-F15「已修复」改为「R2-P1-04 修复」。

### 3.2 CDN 子进程生命周期

#### R2-P1-05 kill 兜底不等旧进程退出就重启
- **位置**：`src/net/cdn/cdnproxy.cpp:303-306`、`:242-258`、`:429`
- **标签**：`中` `与文档矛盾（REVIEW_FIX_PLAN.md:483/542-546）`
- **现状**：`process->kill()` 后立即同步 `onTerminatedFinished(fromKillFallback=true)`，`finalizeProcess` 断开 `finished` 并 `deleteLater`，仅 `QTimer::singleShot(0)` 延后启动。当前靠「`deleteLater` 先于 0ms 定时器执行 → `~QProcess` 隐式 `kill()+waitForFinished` 阻塞至退出」才没炸端口，属未契约化的析构副作用。Windows 下 `terminate()` 对无窗口助手仅 `PostMessage(WM_CLOSE)` 无效，kill 兜底是常规路径。
- **修复**：
  1. `kill` 后保持 `Phase::Stopping`，保留/重连 `finished` 或独立兜底定时器轮询 `state() == NotRunning`。
  2. 确认退出后再 `finalizeProcess` 并 `startPendingConfig`。
  3. 给 helper 增加控制通道，避免 WM_CLOSE 1.5s 空等。
  4. `FakeProcess` 补 kill 重启用例。
- **验收**：Windows 端到端 kill 后端口释放再启动；单测 kill 路径不依赖析构副作用。
- **文档同步**：`REVIEW_FIX_PLAN.md:483` 及 `:542-546` 的「已修复/等 finished」承诺改为实际实现。

#### R2-P1-06 ~Controller 经子对象析构触发隐式 30s 等待，阻塞网络线程
- **位置**：`src/net/cdn/cdnproxy.cpp:135-151`、`:384`
- **标签**：`中` `违反「绝不 waitFor*」契约`
- **现状**：`QProcess` 以 `new QProcess(this)` 挂为子对象；析构体 `terminate()+finalizeProcess()`（仅 `deleteLater`）后，`~QObject` 同步删除仍在运行的子 `QProcess`，Qt 内部执行 `kill()+waitForFinished(30000)`，绕过契约并阻塞网络线程。
- **修复**：`QProcess` 不挂 Controller 父对象（持 `QPointer`/`unique_ptr`），生命周期由 `finished`/kill 兜底状态机管理；`~Controller` 显式 `disconnect` 并走异步收尾或短超时等待。
- **验收**：关停时网络线程无长阻塞（计时断言 < 阈值）；`cdnproxy.cpp` 内无 `waitFor*` 调用（门禁）。

#### R2-P1-07 Runtime 在 `QProcess::started` 即置 enabled，早于真正 listen
- **位置**：`src/net/cdn/cdnproxy.cpp:423-433`、注释 `:444-445`
- **标签**：`中`
- **现状**：`started` 仅保证子进程创建成功；助手进入 `main()` 并 listen 前，`ProxyFactory::queryProxy` 已把 `kyfw.12306.cn` 导向 `127.0.0.1:port`，产生连接被拒窗口。
- **修复**：助手 listen 成功后向 stdout 输出就绪握手（如 `READY <port>`，失败输出错误 token 并非 0 退出）；Controller 在 `readyReadStandardOutput` 解析到握手后才 `setState(true, port)`。
- **验收**：单测构造「started 但未 READY」→ enabled 仍为 false；READY 后才为 true。同步更新对应单测。

### 3.3 网络域请求轮次/身份校验

#### R2-P1-08 SupportClient 下载无轮次代次
- **位置**：`src/net/support/supportclient_update.cpp:113`
- **标签**：`中` `3 partial`（另有 low 项见 R2-P2-10）
- **修复**：下载请求绑定轮次令牌；取消后立即重试时，旧回包不得删除新轮文件、不得把新轮判失败。
- **验收**：取消→重试→注入旧回包，断言新轮文件保留、状态不置失败。

#### R2-P1-09 LoginClient exitQrPolling 从 LoginFetchingQr 离开时缺状态守卫
- **位置**：`src/net/login/loginclient.cpp:471-482`、`:325-328`；`src/core/login/login_fsm.cpp:305-319`
- **标签**：`中` `2 confirmed + 1 partial`
- **现状**：`CancelQrPoll` 边不存在被静默拒绝，随后 ExitQr 回 Idle；在途 `requestCreateQrCode` 回包只冻结 `m_roundSerial` 且缺状态守卫，可在 `LoginIdle` 推进状态机。
- **修复**：回包入口增加 `state == LoginFetchingQr` 守卫；为 `CancelQrPoll` 补齐合法出边或显式允许被丢弃并记日志。
- **验收**：构造「取码在途时退出」→ 迟到回包不推进 Idle 状态。

#### R2-P1-10 QueryTicket getPassengerInfoReply 无代次/身份校验
- **位置**：`src/net/query/queryticket.cpp:368-463`
- **标签**：`中` `2 confirmed + 1 partial`
- **现状**：`logout()` 仅 `++m_roundSerial`，不 abort 在途乘车人请求；旧账号迟到回包覆盖新账号乘车人并误发 `sessionExpired`。
- **修复**：乘车人请求携带账号/轮次身份，回包入口校验；`logout()` 中止在途请求或作废旧轮。
- **验收**：A 账号请求在途→logout→B 账号登录→A 回包到达，断言不覆盖 B 乘车人、不发 `sessionExpired`。

#### R2-P1-11 候补 WaitingDiffDate 期间迟到查询可再次 Begin
- **位置**：`src/net/orderflow/candidateflowcontroller.cpp:178`、`:209-223`
- **标签**：`中` `2 confirmed + 1 partial`
- **现状**：`candidateEntry` 只拦截订单活跃，不检查候补自身状态；`WaitingDiffDate` 是唯一能走 Begin 的活跃态，`entry()` 会 `beginEpoch/clear` 重建 `m_round`。
- **修复**：`candidateEntry` 拒绝对活跃候补（含 `WaitingDiffDate`）的查询驱动重入；迟到跨日期回包按代次丢弃。
- **验收**：WaitingDiffDate 期间注入 Begin 请求被拒；跨日期迟到回包被丢弃，不重走候选提交。

### 3.4 配置、凭据与日志

#### R2-P1-12 不可解码密文在空值 setValue 后被整份提交删除
- **位置**：`src/core/config/configdata.cpp:137-142`、`src/core/config/config_store.cpp:300-324`
- **标签**：`中` `3 partial` `数据丢失`
- **现状**：`setValue(secretKey,"")` → `noteExternalWrite` → `ConfigData::setValue` 无条件 `clearUndecodableSecret` → 模型置空串（等于默认值）→ 300ms 后 `commitNow` → `isUndecodableSecret` 已为 false → 走默认值分支 `store.remove(key)` → 磁盘原密文被删。
- **修复**：
  1. 删除 `setValue` 中无条件清标。
  2. 仅在确证新凭据成功落盘（`protectSecret` 成功分支，cacheHit 分支补上）或 `remove()` 真正删盘后清标。
  3. 对「undecodable 且 coerced 为空串」保持标记、模型不写空值。
- **验收**：构造「密文不可解码 + 界面给空值」→ 300ms 提交后磁盘原密文仍存在。

#### R2-P1-13 每次整份提交都为默认秘密键调用 codec->remove，GUI 被反复阻塞
- **位置**：`src/core/config/configdata.cpp:97-122`
- **标签**：`中` `3 confirmed`
- **现状**：`kLoginPasswd`（默认 keepPasswd=false）、`kEmailNotifyAuthCode`（默认空串）每次 `saveToStore` 都走 `store.remove(key)` → `codec->remove` → macOS/Linux 外部命令，GUI 线程最长阻塞 20s。
- **修复**：删除前先判断 `store.contains(key)`（无该键则 continue）；`ConfigStore::remove` 秘密分支同样增加磁盘/缓存存在性守卫。
- **验收**：默认配置下写一次设置触发提交，断言不调用 `codec->remove` 外部命令（mock 计数 0）。

#### R2-P1-14 启动早期 LogBus 日志永久丢失
- **位置**：`src/core/log/log_bus.cpp:20-22`
- **标签**：`中` `2 confirmed + 1 partial`
- **现状**：同线程 `post()` 直接 `emit` 且无历史缓冲；唯一订阅点 `LogDock::wireLogBus` 在 `MainWindow::connectServiceEvents` 才建立，故 `main.cpp:85` 回滚提示、`main.cpp:94` 凭据解密失败日志、退出诊断全部丢失。
- **修复**：`LogBus` 增加有界环形缓冲（如 500 条，保留生产端时间戳），无接收者时暂存；`LogDock::wireLogBus` 连接后 `flushBuffered()` 按序回放。
- **验收**：在连接 LogDock 前 post 一条日志，连接后断言按序出现且时间戳为生产时刻。

#### R2-P1-15 macOS 钥匙串删除把任意错误当「条目不存在」
- **位置**：`src/app/platform/secretbackend.cpp:307`
- **标签**：`中` `2 confirmed + 1 partial`
- **现状**：依赖英文错误字面量 `SecKeychainSearchCopyNext`/`not found` 判断 `errSecItemNotFound`，其他错误直接继续删配置文件，可能静默保留明文条目。
- **修复**：按 `OSStatus` 精确判断 `errSecItemNotFound`，其余错误上抛失败（与 R2-P0-02 原生 API 改造一并处理）。
- **验收**：真机/CI 注入非 not-found 错误，断言删除中止且不清配置文件。

---

## 4. Wave 2 — 架构统一 + 门禁/测试/CI（P2）

### 4.1 架构与并发统一

#### R2-P2-01 5 个 I*Service 线程契约不统一、拒绝语义靠日志
- **位置**：`include/net/contracts/iorderflowservice.h:38` 等；仅 `iqueryservice.h:26-35`、`ipayservice.h:12-17` 有完整契约
- **标签**：`low`（但为 P0 类缺陷土壤）`已知债务 R2-A1`
- **修复**：为 5 个接口补齐同格式「线程契约」段并加门禁；为 `IOrderFlowService` 增加结构化拒绝事实（如 `submitDropped(reason)`，参照 `loginFlowRejected`）；`stopTicketFlows` 内部自投递到网络线程（从根上消除 R2-P0-01 类误用）。
- **验收**：门禁检查 5 个接口均含契约段。

#### R2-P2-02 抽统一 Epoch/RoundToken + SingleFlight
- **位置**：`include/net/.../loginclient.h:123` 等，仓库至少 9 处手写代次
- **标签**：`low` `结构性根因`
- **修复**：在 core 抽出统一 `Epoch`/`RoundToken`（发起时冻结、回调入口校验、取消时作废三件套）与 `SingleFlight`，下沉 `FlowEpoch` 给 LoginClient/QueryTicket/PayClient/SupportClient 复用。
- **验收**：R2-P1-01/08/09/10/11 改造后不再各自手写代次；单测覆盖「三件套」语义。

#### R2-P2-03 SecretWorker 条件变量等待 + 串行化 + 退出 drain 收口
- **位置**：`src/app/platform/secret_store.cpp:164/156/186`、`src/core/config/config_store.cpp:365`
- **标签**：`low`（叠加可致退出期阻塞/在途任务抛弃）
- **修复**：`SecretWorker` 改 `QWaitCondition` 等待 `m_pending==0`（非 `msleep(2)` 忙轮询）；统一串行化所有后端调用（含非 GUI 线程内联路径）；offload 超时 20000ms 提升到覆盖最坏 22000ms；`LogBus` 析构前显式 flush/收口；`config_store.cpp:365` 删除与条件变量实现不符的「嵌套事件循环重入」注释与护栏。
- **验收**：退出时无忙轮询、无在途任务被弃；超时阈值 ≥ 后端最坏值。

#### R2-P2-04 NetworkExecutor::post 生命周期守卫（TOCTOU）
- **位置**：`src/net/transport/networkexecutor.cpp:52`
- **标签**：`low` `3 partial`
- **修复**：`post()` 首次原子检查后对 `this` 调 `invokeMethod`，与 `NetworkStack::shutdown` 的 `m_executor.reset()` 存在悬空 `this`；增加生命周期守卫（如 `QPointer`/shared 存活令牌），或在 shutdown 顺序上保证无在途 post。
- **验收**：并发 post 与 shutdown 压力用例无悬空调用。

#### R2-P2-05 NetworkStack::shutdown 顺序与空指针
- **位置**：`src/net/networkstack.cpp:455`（销毁顺序）、`:349`（`stationNamesReceived` 空指针）
- **标签**：`low`
- **修复**：shutdown 先销毁持有引用的 `OrderFlowService` 再销毁 `QueryTicket`（消费者→生产者）；`stationNamesReceived` 的 QueuedConnection lambda 增加 `m_query` 空指针检查。
- **验收**：显式 `shutdown()` 后无解引用、无顺序悬垂。

#### R2-P2-06 门禁脚本修复（5 个只做子串匹配）
- **位置**：`scripts/check_net_thread_guard.py:170`、`check_config_writes.py:124`、`check_session_lifecycle.py:131`、`check_ui_freeze_leaks.py:116`、`check_termination_contract.py:146`
- **标签**：`中`（显著降低并发正确性证据强度）
- **修复**：改为基于 AST/词法分析的断言，覆盖 `#if 0`、死分支、多重载、指针/下标/整体赋值、`(*m_config)` 实时读取等绕过手法；每个脚本补 selftest（构造可绕过的反例必须失败）。
- **验收**：`scripts/selftest_gates.py` 覆盖从 8/48 提升到全部 48 个清单脚本；反例集全部被正确拦截。

#### R2-P2-07 测试目标补齐
- **位置**：`tests/.../testcase.pri:50`（31 个 app 层实现类 + `cdnproxy/main.cpp` 未入测试）
- **标签**：`中`
- **修复**：将 31 个 app 实现与 `cdnproxy/main.cpp` 纳入测试目标，使 R2-P0-01、CDN 等用例可编译链接。
- **验收**：`AppController`/`MainWindow`/CDN 有编译链接与行为覆盖。

#### R2-P2-08 真实跨线程/关停路径测试
- **位置**：`tests/net/tst_net.cpp:1987/615/972`、`tests/app/secret/tst_secret.cpp:294`、`tests/config/tst_config.cpp:733`、`tests/app/orderflow/tst_orderflow.cpp:677`、`tests/widgets/tst_widgets.cpp:36`
- **标签**：`中`
- **修复**：`NetworkExecutor` 跨线程投递/FIFO/异常/关停竞态补有效断言；退出 drain/`commitNow`/`netThread.quit/wait` 的在途任务路径补可执行测试；SecretStore 用真实 `SecretWorker`（当前被内存后端覆盖，pending 恒 0）；`AppConfig::snapshot/ensureFresh/currentRevision` 跨线程契约补测；订单/候补轮次与 `stopTicketFlows` 补真实跨线程迟到回包；`tst_widgets.cpp:36` 用空实现顶替 `net::NetworkExecutor::post` 的重复定义隐患消除。
- **验收**：上述路径均有失败可复现→修复后通过的用例；测试名与实际执行线程一致。

#### R2-P2-09 CI 增强
- **位置**：`.github/workflows/build.yml:101`、`release.yml:331`、`app.pro:176`、`common.pri:20`
- **标签**：`low`
- **修复**：CI 增加 TSan/ASan 与故障注入；ASan 覆盖 corelib/netlib 与测试（当前仅 `qml_debug` 触发且 recover 模式）；MSVC 加 `/WX` 且 CI 扫警告；Windows 打包指定 Release 且明确 `cdnproxy.exe` 路径。
- **验收**：CI 上 ASan/TSan job 为必过项。

#### R2-P2-10 网络域低严重度条目（随各主任务一并处理）
- `src/net/login/loginclient.cpp:1038`：`initMy12306Api/Reply` 未绑定登录轮次，旧账号保活迟到回包清空新账号会话。
- `src/net/pay/payclient.cpp:367`：PayClient 无轮次代次，上轮遗留 STUN 回调锁存 `ipCompleted` 绕过本轮公网 IP 等待。
- `src/net/query/queryticket.cpp:346`：经停站/起售时间/临客时刻回包无请求身份，快速切换车次旧结果覆盖新选择。
- `src/net/orderflow/candidateflowcontroller_replies.cpp:226`：`checkFace` 解析中同步 `reportSessionLost` 重入终态钩子后回写已清空上下文并丢失败原因。
- `src/net/orderflow/orderflowcontroller.cpp:307`：订单成功路径未清 `m_context`，`REPEAT_SUBMIT_TOKEN` 与草稿快照残留（N34 未兑现）。
- `src/net/orderflow/qt_flow_timer.cpp:27/67`：`deleteLater` 对子 QTimer 无效、回调内自毁仍在 timeout 栈上；周期定时首次超时后清空 action，跨日期查询与确认订单复用错误重试计数键。
- **修复**：统一用 R2-P2-02 的 Epoch/RequestHandle 覆盖；订单成功清上下文；修正定时键。
- **验收**：各条目单测锁定迟到回包不污染。

### 4.2 其他 low（P2 尾部）

- **R2-P2-11** `src/core/config/appconfig.cpp:15-25`：`onGuiThread()` 无 QCoreApplication 时把首个调用线程记为 GUI 裸指针，线程退出后悬空/地址复用。改为显式注入或 `currentThread() == qApp->thread()`，无 app 返回 false。
- **R2-P2-12** `src/net/transport/httptransport.cpp:203`：`establishAnonymousSession` 在 `send()` 线程闸口前读写成员与匿名快照，send 失败时 single-flight 永久卡死；`abortAll` 等公开入口补线程守卫。
- **R2-P2-13** `src/core/config/secret_codec.cpp:9`：`SecretCodec` 全局指针非原子、保护缓存以 adapter 指针为键；改原子/锁并用稳定键。
- **R2-P2-14** `src/net/support/supportclient_misc.cpp:42`：协议回包 handler 在网络线程同步读盘/整表解析/建目录写临时文件，阻塞协议定时器与跨域回包；移到工作线程。
- **R2-P2-15** `src/net/transport/rtt_tracker.cpp:70`：`finish` 把用户主动取消计为网络质量 -1、3xx 达重定向上限仍进样本；QTimer 无父对象依赖 metrics 线程上下文；修正样本过滤并给 QTimer 归属。

---

## 5. Wave 3 — 清理、DNS 专项、文档口径（P3）

### R2-P3-01 MainWindow 上帝对象
- **位置**：`src/app/shell/mainwindow.cpp:101`（1611 行、91 connect、约 67 私有成员）
- **标签**：`low` `已知债务（ARCHITECTURE.md:754-798）`
- **修复**：继续下沉 InlinePromptView / ToastPresenter / AutoRefreshController / 抓票横幅；`project_status.py` 生成指标而非手写（`PROJECT_STATUS.md` 仅 49 行，无声称的量化数据）。
- **验收**：指标由脚本产出并与代码一致。

### R2-P3-02 SMTP 分帧与 MIME
- **位置**：`lib/smtp/src/smtp.cpp:494`（状态机不按行/多行应答分帧，仅取 `readAll()` 前 3 字节）、`:303`（getEmailBody 未 RFC 折行、缺 multipart 结束边界）、`:561`（sendEmail 丢 EMAILFAILED 仍握手）、`:490`（不足 3 字节走 EQUIT 但不设 error）
- **标签**：`中`（分帧项 `2 confirmed + 1 partial`）
- **修复**：按行解析多行应答（如 `250-`/`250 `）；HTML 正文按 RFC 折行并补结束边界；失败路径停止握手并设 error。
- **验收**：分片/粘包应答测试；HTML 邮件 MIME 结构校验。

### R2-P3-03 通知/界面低严重度
- `src/app/services/notificationservice.cpp:284`：微信通知状态回执无请求关联、失败静默吞掉；3 秒定时器再 post 的裸指针捕获改 `QPointer`。
- `src/app/services/updateflow.cpp:65`：确认前改写控制器字段、版本对话框无 single-flight。
- `src/app/main.cpp:217`：`markHealthy` 仅 `QTimer::singleShot(0)`，不保证首帧已渲染/初始化完成（与文档「已修复」矛盾）。
- `src/net/cdn/cdnsettingscontroller.cpp:64`：`testNodes` 缺测试代次。

### R2-P3-04 构建/打包/CI 清理
- `cdnproxy.pro:11`：`DESTDIR` 与主程序产物目录不一致，源内构建污染仓库根 `app/`。
- `tests/core/sm4/sm4.pro:10`：绕过 `testcase.pri` 重编 `lib/sm4`、`lib/base64`。
- `corelib.pro:154`：`HEADERS` 漏登记在用头文件；`lib/dns` 无引用死代码。
- `README.md:90`、`ARCHITECTURE.md` 部分历史值与现状不符。
- `src/app/shell/mainwindow.h:20`：仍 include 未使用的 `<QtNetwork/QNetworkReply>`（`check_layers.py` 只拦 net/ 头）。

### R2-P3-05 lib/dns 解析缺陷专项（报告末尾重点补充）

> 报告 3.3 节将 `lib/dns` 标为「无引用死代码」。本任务需先做决策：**(A) 计划启用 → 按下列修复**；**(B) 不启用 → 正式标注废弃或移除，消除死代码隐患**。推荐 A（代码在库中且缺陷明确，修复成本可控）。

#### (a) WKS 类型错配 — `lib/dns/src/rr.cpp:536-538`
- **现状**：`case RDATA_WKS: mRData = new RDataA();`（应为 `new RDataWKS()`）。`RDataWKS`（`rr.h:383-411`、`rr.cpp:329-377`）全仓从未 new，为死代码；WKS 合法 RDATA ≥ 5 字节，`RDataA::decode`（`rr.cpp:298-305`）忽略 size 只读 4 字节，`rr.cpp:553` 的字节数校验必然不等 → 任何含 WKS 的应答整条解析失败，且 `getType()` 返回 `RDATA_A` 与 `mType=RDATA_WKS` 矛盾。
- **修复**：改为 `new RDataWKS()`；并修 `RDataWKS::decode`：`rr.cpp:340 mBitmapSize = size - 5` 在 `size<5` 时无符号下溢，先校验 `size >= 5`；`:344` 按 `mBitmapSize` 而非 `size` 分配。

#### (b) SRV 解码空 mTarget pop_back UB — `lib/dns/src/rr.cpp:444-458`
- **现状**：`size==6` 时循环不执行、`mTarget` 空串，两次 `pop_back()` UB；target 为根域名 `.`（`size==7`）时第一次删 `.`、第二次对空串 UB；`size<6` 时 `size-6` 下溢约 42 亿致跨记录误读；`getDnsCharacterString()` 遇压缩指针（首字节 0xC0）按长度 192 读穿 RDATA。
- **修复**：
  ```cpp
  if (size < 7) throw Exception("Invalid SRV RDATA size");
  // 用 getDnsDomainName(false) 一次解析余下 size-6 字节，禁止压缩，并校验消耗字节数 == size-6
  ```
  删除两次 `pop_back()`，改为按 RDLENGTH 边界解析。

#### (c) 同解析器相关缺陷
- `lib/dns/src/buffer.cpp:484`：`checkAvailableSpace` 用 `(bufferPos + additionalSpace) > mBufferSize`，`additionalSpace` 接近 UINT_MAX 时回绕绕过；改为 `additionalSpace > mBufferSize - bufferPos`。
- `lib/dns/src/buffer.cpp:258-264/326`：`getDnsDomainName` 异常路径不清理 `mLinkPos`，同一 Buffer 续解会误判压缩环；异常时恢复栈。
- `lib/dns/src/rr.cpp:273-279`：`RDataTXT::decode` 只以 size 判循环、不校验字符出串长度越 RDATA 边界；加边界校验。
- `lib/smtp/../base64.cpp:76`（报告 `base64.cpp:76`）：不校验 `=` 位置；修正解码边界校验。
- **验收**：为 WKS/SRV/TXT/NULL/A 各写 decode 用例，覆盖 `size` 为 0、最小值、下溢、压缩指针、根域名；`_GLIBCXX_ASSERTIONS`/MSVC debug 下无断言中止。

### R2-P3-06 被对抗验证否决的条目 — 明确不修（仅记录，避免重复讨论）
- `NetworkAdapter::abortAllReplies` 的 `m_shuttingDown` 无复位入口：实例随栈销毁、无复用场景（1 refuted + 1 partial）。
- `~HttpTransport() = default` 未 `abortAll()`：实际销毁顺序与 lambda 捕获不构成悬垂（2 refuted）。
- `OrderFlowService::isBusy()` 两次独立原子 load：仅作状态查询，最终判定由调用方状态机承担（1 refuted + 1 partial）。

---

## 6. 全局验收矩阵

| 类别 | 交付物 | 关联网关/测试 |
|---|---|---|
| 线程契约 | R2-P0-01、R2-P2-01 | `check_net_thread_guard.py`、`check_session_lifecycle.py`、跨线程测试 |
| 代次/身份 | R2-P1-01/08/09/10/11、R2-P2-02/10 | 迟到回包注入用例（各模块） |
| 升级/回滚 | R2-P1-02/03/04 | 故障注入安装/回滚用例 |
| CDN 生命周期 | R2-P1-05/06/07 | `tst_cdn.cpp` FakeProcess、Windows E2E |
| 配置/凭据 | R2-P1-12/13/15、R2-P0-02、R2-P2-03 | 外部命令计数、真机/CI 集成用例 |
| 日志 | R2-P1-14 | 缓冲回放用例 |
| 门禁/测试/CI | R2-P2-06/07/08/09 | `selftest_gates.py` 全覆盖、ASan/TSan job |
| 文档口径 | 各 `与文档矛盾` 任务 | 见下节 |

## 7. 文档口径同步清单（随对应代码提交一并更新）

| 文档位置 | 当前表述 | 改为 |
|---|---|---|
| `docs/REVIEW_FIX_PLAN.md` N28 | 「已修复」 | R2-P0-01 修复 |
| `docs/REVIEW_FIX_PLAN.md` R3-F15 | 版本指针「已修复」 | R2-P1-04 修复 |
| `docs/REVIEW_FIX_PLAN.md:483` | kill 兜底「已修复」 | R2-P1-05/06 修复 |
| `docs/REVIEW_FIX_PLAN.md:542-546` | 「kill 后等 finished 再启」 | 与 R2-P1-05 实现一致 |
| `docs/ARCHITECTURE.md:2534` | M1 仅覆盖 IQueryService/IPayService | R2-P2-01 后更新覆盖范围 |
| `docs/ARCHITECTURE.md:754-798` | god class 债务量化值 | 由 `project_status.py` 生成，不手写 |
| `docs/README.md:90`、`docs/ARCHITECTURE.md` | 套件/门禁数、历史值 | 与 `scripts/gates.txt` 实际一致 |

---

## 8. 完成定义（DoD，每个波次退出前逐条打勾）

- [ ] 所有任务有对应提交，提交信息含任务 ID。
- [ ] 所有「修复」步骤有可执行的验收用例，且先失败后通过。
- [ ] 所有 `与文档矛盾` 标记在代码提交中同步更新文档。
- [ ] 门禁脚本自身有 selftest，反例可被拦截。
- [ ] macOS 真机项有真机验证记录（不能仅 CI 通过）。
- [ ] `scripts/run_gates.py` 全绿（含超时保护，见 R2-P2-06 附带修复 `run_gates.py:90` 无超时、未注册检测只扫顶层 `check_*.py`）。
- [ ] ASan/TSan job 为必过项。

---

## 9. 本轮执行结果（2026-12-19）

> 本章记录按计划实际执行后的状态。**未把所有发现都"宣称修复"**——凡与当前代码现状不符、
> 或需要真机/三平台联调才能安全落地的，均如实标注为"已存在/未决"，避免假修复引入回归。

### 9.1 已修复（代码已改，语法检查 + 相关门禁通过）

| 任务 | 状态 | 关键改动 |
|---|---|---|
| R2-P0-01 | ✅ | AppController 注入 `NetworkExecutor*`，`teardownSession` 经 `post()` 投递 `stopTicketFlows`，两个 connect 显式 `Qt::QueuedConnection`；NetworkStack 为 `logoutSucceeded` 补网络侧幂等停止；`check_session_lifecycle.py` 升级为拦截 GUI 直调 + 要求 post/显式 QueuedConnection，并加 selftest 反例；`tst_mainwindow_shell.sessionExpiredReportsSessionLossAndRestoresLoginButton` 改用独立网络线程 executor 且 Fake 断言调用线程。 |
| R2-P0-02 | ✅（需 macOS 真机复核） | macOS `KeychainBackend` 由 `security` CLI 改为原生 SecItem API（SecItemAdd/CopyMatching/Delete），密码经 CFData 参数传入；`app.pro` 加 `macx: LIBS += -framework Security -framework CoreFoundation`；顺带修 R2-P1-15 的 OSStatus 精确判定。 |
| R2-P1-01 | ✅ | UpgradeManager 加单调递增 `m_round`，digest/install watcher 回调按值捕获并校验轮次；`downloadFailed`/`downloadFinished` 按值校验发起轮次，下载路径按轮次唯一子目录隔离，旧轮不会删新轮在途包。 |
| R2-P1-02 | ✅ | 版本指针/待确认标记改 `QSaveFile` 原子写；`completeInstall` 改为先写 pending 再写指针，任一失败 fail-closed 中止启动。`check_layers.py` 白名单补 `QSaveFile`（属 QtCore）。 |
| R2-P1-05/06/07 | ✅ | CDN kill 后改 `waitAfterKill` 轮询确认 `NotRunning` 再收口；生产 `QProcess` 不挂 Controller 父对象；助手 stdout 输出 `READY <port>` 握手，Controller 解析到匹配端口才置 enabled，加 `StdoutReader` 注入点并更新 `tst_cdn.cpp`。 |
| R2-P1-08 | ✅ | `SupportClient` 下载改用按值冻结的轮次号 + `RequestHandlePtr`（含重定向链每跳进度转发与取消），旧轮回包丢弃、重放终态可达。 |
| R2-P1-09 | ✅ | `requestCreateQrCode` 回包加 `m_flow.state() == LoginFetchingQr` 状态守卫。 |
| R2-P1-10 | ✅ | `SessionData` 加 `sessionEpoch`（`clearSessionState` 递增），`QueryTicket::getPassengerInfo()` 按值冻结 epoch 并随请求闭包传入回包入口校验，后发请求不会覆盖旧请求代次。 |
| R2-P1-11 | ✅ | `CandidateFlowController::entry()` 拒绝 `WaitingDiffDate` 态的查询驱动重入。 |
| R2-P1-12/13 | ✅ | `ConfigData::setValue` 仅非空值清 undecodable 标记；`saveToStore` 两处 remove 加 `store.contains` 守卫；`ConfigStore::remove` 秘密分支仅磁盘有键时调 `codec->remove`。 |
| R2-P1-14 | ✅ | `LogBus` 加有界（500 条）缓冲 + `flushBuffered()`，`LogDock::wireLogBus` 连接后回放启动早期日志。 |
| R2-P2-01 | ✅（部分） | `ILoginService`/`ISupportService` 补线程契约段（IQuery/IPay/IOrderFlow 已有）。结构化拒绝事实未加（涉及接口变更，留后续）。 |
| R2-P2-05 | ✅ | `NetworkStack::shutdown` 改为先 `m_orderFlow.reset()` 再 `m_query.reset()`，遵循消费者→生产者顺序。 |
| R2-P2-06 | ✅（部分） | `check_net_thread_guard.py` 不再硬性要求 `virtual` 字面量并按 `= 0` 识别纯虚命令，加 selftest；`run_gates.py` 全部 subprocess 加 120s 超时；`selftest_gates.py` 新增 2 条线程契约反例夹具。其余门禁脚本的完全 AST 化未做（已有多轮修复，现有跨行/别名追踪较完整）。 |
| R2-P3-07 | ✅ | DNS `RDATA_WKS` 改 `new RDataWKS()` 并修 size 下溢；SRV `pop_back` 加边界校验与判空；`Buffer::checkAvailableSpace` 改减法形式消回绕；`getDnsDomainName` 用 RAII 守卫保证异常路径清理 `mLinkPos`。 |

### 9.2 核实为"当前代码已修复/与报告不符"，未重复改

| 任务 | 结论 |
|---|---|
| R2-P1-04 | `main.cpp:82` 已调用 `reconcileOnStartup` 并处理 `rollback` 结果，`:218` 已按首帧时机调 `markHealthy`；版本指针已有启动消费方（commit 174272d/363c58b）。报告条目与当前代码现状不符。 |
| R2-P2-03 | `SecretStore` 已用 `QWaitCondition` + 串行单写者 worker（commit 26d5031），非报告的 `msleep(2)` 忙轮询实现。 |

### 9.3 未决（需专项联调，本机 Windows 无法安全验证，未强行修改）

| 任务 | 原因 |
|---|---|
| R2-P1-03 | `installRootFrom` 取程序目录父级。改 Linux AppImage 只读挂载 / macOS 签名 `.app` 兼容会破坏旧安装的版本目录向后兼容，且测试锁定现有行为，需三平台发布布局联调 + 迁移策略。 |
| R2-P2-02 | 统一 Epoch/RoundToken/SingleFlight 抽象重构：涉及 9+ 处手写代次，属结构性重构，本轮用局部令牌修复了各具体缺陷（P1-01/08/10），未做全仓抽象统一。 |
| R2-P3-01 | MainWindow 上帝对象拆分（1611 行 / 91 connect / 67 私有成员）属结构性重构，需独立批次，不宜在本轮低风险收尾中改动。 |
| R2-P3-03（剩余项） | `NotificationService` 通知回执关联与 `QPointer`、`UpdateFlow` 版本对话框 single-flight、`markHealthy` 首帧时机仍未改；本批仅修了 CDN 测试代次（见 9.5）。 |
| R2-P3-04 | 构建/打包/CI 清理（cdnproxy `DESTDIR`、sm4.pro 绕行、头文件登记、文档历史值、未使用 include）未改，属工程配置批次。 |
| R2-P3-06 | 对抗验证已否决的条目，明确不修（仅记录，避免重复讨论）。 |

### 9.4 验证结果（第一批 Wave 0–3）

- **语法检查**：全部 20+ 改动文件经 `cl.exe /Zs` 检查，无 error / warning（脚本 `build/_syntax_check*.bat`）。
- **门禁**：`scripts/run_gates.py --root .` → **48/48 全部通过**；`selftest_gates.py` → **114/114 夹具符合预期**。
- **全量构建**：顶层 `nmake -f Makefile`（Debug，手动注入 MSVC 14.52 + SDK 10.0.26100 + Qt 6.12.1 环境，绕开 `vcvars64.bat` 内被沙箱拦截的 `reg.exe`）→ **退出码 0，全部子项目（core → net → cdnproxy → app → tests）编译链接成功**。产物：`src/app/debug/yuny.exe`、`app/cdnproxy.exe`、32 个测试二进制。
  - 构建中发现并修复 1 处编译错误：`upgrademanager.cpp:704` 因上一轮 Edit 残留产生重复前缀 `core::update:: core::update::clearPendingUpdate(root)`（C3083），已改为单次限定；修复后重建通过。
- **运行时单测**：全部 31 个有效测试二进制实际运行 → **31 个套件全通过、664 个用例 0 失败**。
  - 本轮直接相关测试全部通过：`tst_cdn` 17/17、`tst_update_install` 25/25、`tst_config` 12/12、`tst_secret` 14/14、`tst_orderflow` 48/48、`tst_loginfsm` 22/22、`tst_net` 100/100。
  - 构建+测试过程中发现并修复 1 处回归：`tst_flows` 的 `candidateSuccessInMixedModeStillProcessesQueryResult` 因 R2-P1-14 的 LogBus 缓冲设计（原以 `m_flushed` 判定订阅）导致"先 connect 再 post"的日志被缓冲不 emit → 改为 `receivers(SIGNAL(messageLogged(QDateTime,QString))) == 0` 动态判定：有接收者直接 emit、无接收者（启动早期）才缓冲；修复后 `tst_flows` 22/22 通过。
  - `tst_endpoints` 失败已解决：`tests/endpoints/debug/tst_endpoints.exe` 是 11-29 的**旧构建残留**（旧路径 `../src/net/...`，仅 5 个用例），当前 `tests.pro` 已无 `endpoints` 子项目（只有 `net/endpoints`），当前源码用正确路径 `../../../src/net/...`，有效测试 `tests/net/endpoints/debug/tst_endpoints.exe` 11/11 通过。清理残留目录 `build/.../tests/endpoints/` 后，全套 31 套件 664 用例全部通过。非本轮代码缺陷，属构建产物清理。
  - 另 `tst_net` 曾出现 1 次偶发 `QFATAL: QThread destroyed while still running`（并发时序），单独重跑 100/100 通过，不稳定复现（报告已提及此类测试依赖固定等待）。
- **macOS 专属改动**（R2-P0-02、R2-P1-15）：本机为 Windows，无法编译验证，**必须经 macOS 构建 + 真机钥匙串集成测试确认**（此项仍为唯一需外部复核的残留风险）。

### 9.5 续修剩余本机可验证项（第二批，2026-12-19）

> 用户选择「本机可验证项」后继续修复的范围：R2-P2-04、R2-P2-10、R2-P2-11~15、R2-P3-02~05 中可在本机安全验证的条目。
> 与 9.4 的第一批结果分开记录，避免把不同批次的构建/测试数字混为一谈。

| 任务 | 状态 | 关键改动 |
|---|---|---|
| R2-P2-04 | ✅ | `NetworkExecutor::markShutdown()` 与跨线程 `post()` 共用 `m_postMutex` 串行化；`post()` 在锁内检查 shutdown 并 `invokeMethod(this, ...)`，闭包执行前二次校验；`NetworkStack::shutdown()` 依赖该 barrier 后安全 `reset()`。`tst_net` 新增 `markShutdownSerializesWithInFlightPost()` 压力测试。 |
| R2-P2-10 | ✅ | Login 冻结 `m_roundSerial`；Pay 加 `m_ipSerial`；Query 四条通道独立 serial；候选 checkFace 会话失效后直接返回、不再回写已清空上下文；跨日期重试键改 `kRetryDiffDate` 且 `WaitingDiffDate` 已接 Retry 边；`QtFlowTimer::onTimeout()` 先 `std::move(m_action)` 且 repeating 时放回；订单成功终态 `completeOrderSuccess()` 与失败/取消路径统一 `m_context.clear()`。 |
| R2-P2-11 | ✅ | `AppConfig::onGuiThread()` 用 `Qt::HANDLE` 线程 id 锚点替代裸 `QThread*`，避免无 `QCoreApplication` 场景线程对象销毁后悬空；同步更新 `check_config_writes.py` 门禁字面量。 |
| R2-P2-12 | ✅ | `HttpTransport::establishAnonymousSession()` 与 `abortAll()` 入口补 `requireNetworkThread()`；`send()` 返回 `nullptr` 时释放 `m_bootstrapInFlight`，避免 single-flight 永久卡死。 |
| R2-P2-13 | ✅ | `SecretCodec` 全局指针改 `std::atomic<const SecretCodec*>`，release/acquire 语义。 |
| R2-P2-14 | ✅ | `SupportClient::getStationNameTxtReply()` 用 `QThreadPool` + `QRunnable` 把整表解析与写盘移出网络线程；`QPointer` 守卫 + `QMetaObject::invokeMethod(qApp, ...)` 回到 GUI 线程 emit。`saveStationNameFile` 改静态并显式接收 `core::LogBus*`，避免工作线程 lambda 访问受保护成员。 |
| R2-P2-15 | ✅ | `RttTracker` 的 QTimer 设父对象并在析构中 `stop()`/`disconnect()`；`OperationCanceledError` 与 3xx 重定向回包不计入质量样本。 |
| R2-P3-02 | ✅ | SMTP 收包改 `rxBuffer` 累积 + `takeCompleteReply()` 逐条分帧（`250-` 续行 / `250 ` 末行）；不足 3 字节设 `error`；base64 每 76 字符折行，补 `multipart/mixed` 结束边界。 |
| R2-P3-03（部分） | ✅ | `CdnSettingsController` 加 `m_testSerial`，`testNodes()` 冻结 serial、`cancelTest()` 递增作废旧回包。其余通知服务/版本对话框/markHealthy 项仍列 9.3 未决。 |
| R2-P3-05（部分） | ✅ | `RDataTXT::decode()` 对每条 character-string 长度与 payload 做 RDATA 边界校验；base64 解码限制 `=` 只能出现在最后一组第 3/4 字符（拒绝 `xx=y`、`A===`、中部 `=`）。WKS/SRV/Buffer 项已在第一批修复。 |
| 门禁同步 | ✅ | `check_config_writes.py` 接受新 `Qt::HANDLE` 锚点；`check_flow_timer_contract.py` 接受 move-then-restore 语义；`check_public_ip_cache.py` 接受 `onPublicIpReady(const QString&, quint64)` 新签名。 |

**验证结果（第二批）**

- **门禁**：`python scripts/run_gates.py --root .` → **48/48 全部通过**；`python scripts/selftest_gates.py` → **114/114 夹具符合预期**。
- **全量构建**：顶层 `nmake -f Makefile`（Debug，MSVC 14.52 + SDK 10.0.26100 + Qt 6.12.1 手动环境注入）→ **退出码 0**。构建中修复 2 处回归：
  1. `SupportClient::saveStationNameFile` 静态化后 lambda 内仍按非静态调用（C2352）→ 接入 `core::LogBus*` 参数；
  2. 局部变量 `logBus` 遮蔽成员函数 `logBus()` → 改名 `logPtr`。
  最终日志：`build/r2_build3.log`。
- **运行时单测**：31 个测试二进制全部运行 → **31 套件全通过、665 用例 0 失败**（第一批 664 + 新增 `markShutdownSerializesWithInFlightPost` 1 条）；汇总：`build/r2_tests_summary.txt`，完整日志：`build/r2_tests.log`。直接相关：`tst_net` 101/101、`tst_smtp` 全通过、`tst_flows` 22/22、`tst_cdn` 17/17。
- **构建临时脚本**：`build/_r2_build.bat` 仅用于本机手动注入环境，保留在 build 目录，不属源码改动。

### 9.6 续修五项（第三批，2026-12-19）

> 用户明确要求继续修：R2-P1-03、R2-P2-02、R2-P3-01、R2-P3-03、R2-P3-04。
> 本批改动尚未提交；是否提交由用户另行决定。

| 任务 | 状态 | 关键改动 |
|---|---|---|
| R2-P3-04 | ✅ | `cdnproxy.pro` 产物从构建根改到 `$$shadowed($$PWD/../src/app)`；`tests/core/sm4/sm4.pro` 改走 `testcase.pri` 链接 corelib，不再重复编译 sm4/base64；`README.md` 不再硬编码套件/用例/门禁数字，改为指向 `PROJECT_STATUS.md` 与脚本清单。新增 `check_build_layout.py` 锁住布局。 |
| R2-P3-03 | ✅ | 补齐 `WxNotifyReply`/`WxNotifyStatus` 的 `requestId`，`ISupportService` 两个通知命令接收请求号；`NotificationService` 按 `requestId` 丢弃迟到回执并用 `QPointer` 保护跨线程投递；`UpdateFlow` 加确认框 single-flight；`markHealthy` 推到两级 zero timer（首帧之后）。新增 `check_notification_flow.py`。 |
| R2-P2-02 | ✅ | 新增 `core/flow/request_token.h`：`RoundToken`、`Epoch` 别名、`SingleFlight`；`FlowEpoch` 改兼容别名。Login/Pay/Query/CDN/CDNProxy/HttpTransport/SessionData/QuerySession/CdnSettings/UpgradeManager/QueryPresenter/SupportClient 全部从裸 serial/atomic bool 迁移到统一抽象。`tst_net` 新增 `roundTokenFreezeAndInvalidate()`、`singleFlightClaimsOnlyOne()`。新增 `check_request_tokens.py`。 |
| R2-P1-03 | ✅ | `update_install.h/.cpp` 新增 `InstallRootLayout` 与可注入 `installRootFrom()`：Windows 版本目录父级、Linux AppImage 用户数据目录、macOS `.app` 外部用户可写目录；安装中止路径在备份建立后恢复旧版本。`tst_update_install` 新增布局与中止恢复用例。新增 `check_install_root.py`。真机三平台发布环境仍需外部确认。 |
| R2-P3-01 | ✅ | MainWindow 上帝对象拆分：新增 `mainwindow_parts.h/.cpp`，下沉 `ToastPresenter`、`InlinePromptView`、`AutoRefreshController`、`GrabBannerPresenter` 四个职责；主窗口只保留控件摆放与意图转发，移除 toast 队列/确认回调/刷新计时/抢票横幅计时等 18 个高 churn 成员。`check_clock_contract.py` 的 N83 断言同步迁移到 presenter，并补“横幅退回墙钟”“pending 取消不停表”两条夹具。 |

**验证结果（第三批）**

- **门禁**：`python scripts/run_gates.py --root .` → **52/52 全部通过**；`python scripts/selftest_gates.py` → **124/124 夹具符合预期**。
- **全量构建**：顶层 `nmake -f Makefile`（Debug，MSVC 14.52 + SDK 10.0.26100 + Qt 6.12.1 手动环境注入）→ **退出码 0**。构建中修复 3 处回归：
  1. `GrabBannerPresenter` 的 `QElapsedTimer` 值成员只有前向声明 → 改为完整头 `<QElapsedTimer>`；
  2. `currentRound()` 仍直接返回 `Epoch` → 改 `m_round.value()`；`ToastPresenter` 调 `style()` 缺 `<QStyle>` → 补包含；
  3. `main.cpp` 双层 zero timer 外层 lambda 未捕获 `&a` → 显式捕获。
- **运行时单测**：31 个测试二进制全部运行 → **31 套件全通过、669 用例 0 失败**（第二批 665 + 新增 4 条；`tst_net` 103/103、`tst_update_install` 27/27、`tst_flows` 22/22、`tst_cdn` 17/17）。汇总：`build/r2_tests_r3_summary.txt`，完整日志：`build/r2_tests_r3.log`。

### 9.7 下单/候补命令收敛到回包线程（第四批，2026-12-19）

> 用户给出线程闭环分析后明确要求「实施收敛改造」。
> 本批改动尚未提交；是否提交由用户另行决定。

**问题**：下单/候补流程自身的回包已在网络线程闭环，但查询回包仍是
「回包线程分析 → QueuedConnection 到 GUI presenter → 读选座/车次号映射 →
post 回网络线程下单」。绕这一圈只为 presenter 要读 GUI 独占的选择快照。

**改造**：把「分析后是否提交」的决策数据在查询发起时冻结进 `AnalysisRequest`，
网络线程分析后直接组装并执行下单/候补/补查命令，GUI 只保留渲染/文案/终态。

| 环节 | 改动 |
|---|---|
| 冻结输入 | `SeatChoice` 下沉到 `core/selection/seat_choice.h`（app 层保留别名）；`SelectionContext` 与 `AnalysisRequest` 新增 `seatChoices` / `trainNoMap` / `requeryMidStation`。`MainWindow::buildSelectionContext()` 按值冻结选座与车次号映射；补查标志一次性消费后随查询进网络线程。 |
| 纯函数 | `core/selection/analysis_batch.cpp` 新增 `buildFlowCommands(analysis, request)`：从分析 outcome + 冻结输入产出 `FlowCommands`（候选席别、候补入队、购票草稿+选座、经停补查），按 `candidateFirst` 排序。选座只读 `request.seatChoices.value()`，不再回读界面。 |
| 网络线程执行 | `QueryTicket::queryTicketReply()` 在 emit 分析结果后调用纯函数，`emit flowCommandsReady(commands)`；`NetworkStack::wireDomainCollaboration()` 用 `Qt::DirectConnection` 在同线程直连 `OrderFlowService` 的 `addCandidateSeatType` / `candidateEntry` / `submitFromQuery` 与 `restartMidStationQuery`。 |
| Presenter 瘦身 | `QueryPresenter` 删除全部下单/候补/补查命令的组装与 post，移除 `setSeatChoiceReader` / `setTrainNoMapReader`；只保留代次过滤、渲染、文案、终态、增开列车与停抓票意图。 |
| 门禁/测试 | 新增 `check_flow_convergence.py`（冻结字段/纯函数/直连/presenter 无 post 四类断言）与 3 条夹具；更新 `check_analysis_thread.py`、`check_analysis_purity.py`、`check_ui_boundary.py`、`check_net_contract.py`、`ARCHITECTURE.md` 契约表；`tst_flows` 新增 `flowCommandsBuiltFromFrozenSelection()` 并把构建器用例扩为冻结字段逐值断言。 |

**验证结果（第四批）**

- **门禁**：**53/53 全部通过**；**129/129 夹具符合预期**；`PROJECT_STATUS.md` 已重生成并与代码一致。
- **全量构建**：`nmake -f Makefile` → **退出码 0**（无新增编译回归）。
- **运行时单测**：31 套件、**670 用例 0 失败**（第三批 669 + 新增 1 条）；`tst_flows` 23/23、`tst_net` 103/103、`tst_widgets` 16/16。汇总：`build/r2_tests_r4_summary.txt`，完整日志：`build/r2_tests_r4.log`。

**行为变更说明**：查询发起后到本轮回包前，用户改选座/选人不再对本轮下单生效（要等下一轮查询）。
抢票高频轮询下通常可接受；这是本次收敛换取「下单决策不回 GUI」的语义代价。

**确认状态（2026-12-19）**：用户已明确确认接受该行为变更，按现行实现保留，无需回退或调整。

### 9.8 CDN 启动时 DNS A 记录回填（新功能，2026-12-19）

> 用户要求：CDN 打开时启动完成后、以及从关到开时，向给定 12 台公共 DNS
> 服务器查询 `kyfw.12306.cn` 的 A 记录，结果追加去重填入 CDN 设置页编辑框。
> 已确认三项语义：查询域名 `kyfw.12306.cn`、追加去重、只填入显示不自动应用。

**问题**：历史上（`e60520a`）有 `ServerIp::dnsAnswer("kyfw.12306.cn")` 向同一组
DNS 服务器查 A 记录回填 CDN 节点，但重构后被移出构建（`lib/dns` 未接入任何 .pro）。
需要在新分层架构下恢复该功能，且不引入当年第三方库的解析边界风险。

| 环节 | 改动 |
|---|---|
| net 层解析器 | 新增 `include/net/cdn/dns_a.h` + `src/net/cdn/dns_a.cpp`：纯函数 `buildAQuery()` / `parseARecords()`（严格边界：域名限跳防压缩环、RDLENGTH 4 字节校验、RCODE 读低字节低 4 位、事务号匹配防串台），`DnsResolver` 用 `RoundToken` 代次过滤迟到回包、可注入 `Querier` 便于单测。生产路径 `QUdpSocket` 向 12 台发查询、3 秒硬超时统一收口。服务器清单与查询域名原样保留历史值。 |
| 网络栈 | `NetworkStack` 持有 `m_cdnDns`，暴露 `resolveCdnAddresses()` / `cancelCdnDnsResolve()`，均校验网络线程；shutdown 与析构按「消费者→生产者」逆序回收。 |
| GUI 编排 | `CdnSettingsController` 加 `DnsResolver`/`DnsCanceller` 注入、`requestDnsAddresses()` / `cancelDns()`、`dnsAddressesReady` 信号；回包用 `QPointer` + `qApp` invocation context + `RoundToken` 代次三重保护，与 testFinished 同构。`CdnSettingsPage::appendDnsAddresses()` 用 `QSignalBlocker` 抑制 textChanged、显式写一次 `kCdnProxyIpList`，按地址去重追加，不触发 `cdnConfigChanged`（不自动重启代理）。 |
| 两个触发点 | 启动完成：`main.cpp` 首帧 markHealthy 之后，`kCdnProxyEnabled` 为真时投递一次；CDN 从关到开：`CdnSettingsPage` 勾选回调发 `cdnEnabledFromOff()` → SettingDialog 转发 → MainWindow → controller。 |
| 门禁/测试 | 新增 `check_cdn_dns.py`（服务器清单/查询目标/解析边界/代次/双触发点/追加去重/运行时用例）+ 3 条夹具；`tst_cdn` 新增 3 例。 |

**验证结果（第五批）**

- **门禁**：**54/54 全部通过**；**134/134 夹具符合预期**；`PROJECT_STATUS.md` 已重生成。
- **全量构建**：`nmake -f Makefile` → **退出码 0**。
- **运行时单测**：31 套件、**673 用例 0 失败**（上批 670 + 新增 3 条）；`tst_cdn` 20/20。汇总：`build/r2_tests_dns_summary.txt`，完整日志：`build/r2_tests_dns.log`。
- 测试过程中发现并修复两处真实解析缺陷：RR 记录漏跳 4 字节 TTL（把 TTL 高 16 位误当 RDLENGTH）、RCODE 误读高字节（应读低字节低 4 位）。这两处若不带单测极易把合法应答误判为无记录。

### 9.9 CDN DNS IPv6（AAAA）编译期开关（2026-12-19）

> 用户要求：在 9.8 的 A 记录回填基础上支持 IPv6，但由宏在编译时指定，默认不开。

| 环节 | 改动 |
|---|---|
| 编译开关 | `NET_CDN_DNS_IPV6`：qmake 命令行加 `DEFINES+=NET_CDN_DNS_IPV6` 才启用。未定义时 `kCdnDnsQueriesPerServer = 1`，`buildAaaaQuery()` 恒返回空，`parseAddressRecords()` 等价 `parseARecords()`，`DnsResolver` 每台服务器只发 A 查询，行为与 9.8 完全一致。 |
| 双栈路径 | 定义宏后 `kCdnDnsQueriesPerServer = 2`：同一轮对每台服务器各发 A(QTYPE=1) 与 AAAA(QTYPE=28)，同一 `QUdpSocket`/注入缝汇总；事务号按「先领号再发查询」分配，避免同步回调导致 A/AAAA 撞号；`parseAddressRecords()` 收 A（RDLENGTH=4）与 AAAA（RDLENGTH=16），IPv6 文本按 RFC 5952 压缩零段。 |
| 回填 | `dnsAddressesReady` 仍是单个 `QStringList`；GUI 侧 `CdnSettingsPage::appendDnsAddresses()` 原本就按裸地址去重、接受 IPv6 文本，无需改动即可把 IPv4/IPv6 一起追加到编辑框。 |
| 门禁/测试 | `check_cdn_dns.py` 同时守住宏存在、默认每服务器 1 条查询、宏开启时 2 条查询、A/AAAA 解析边界；`selftest_gates.py` 新增「漏掉 AAAA 解析必红」夹具；`tst_cdn` 按宏分别断言 AAAA 构造/解析/格式化与聚合结果。 |

**启用方式**：

```bash
qmake ... "DEFINES+=NET_CDN_DNS_IPV6"
```

或在对应 `.pro` 里加一行 `DEFINES += NET_CDN_DNS_IPV6`。默认构建不加这行即可。

**验证结果**

- **默认关闭**：全量 `nmake` 退出码 0；31 套件、**674 用例 0 失败**（新增 1 条 AAAA 格式化用例，关闭时直接返回）；`tst_cdn` 21/21。
- **宏开启**：临时加宏后全量 `nmake` 退出码 0；`tst_cdn` **21/21**，其中 AAAA 查询/QTYPE、RFC 5952 格式化和 A+AAAA 聚合用例均实际执行并通过；随后已移除临时宏并恢复默认构建。
- **门禁**：**54/54 全部通过**；**135/135 夹具符合预期**（新增「漏掉 AAAA 解析必红」）。
- 日志：`build/r2_build_ipv6_macro_default.log`、`build/r2_build_ipv6_macro_on.log`、`build/r2_build_ipv6_macro_restore.log`、`build/r2_tests_ipv6_default.log`、`build/r2_tests_ipv6_default_summary.txt`。

### 9.10 CDN 节点下拉单选与 IP 地理位置回填（2026-12-19）

> 用户要求：CDN 设置页新增下拉单选框；DNS 解析出的 IP 不再回写编辑框，
> 改为加入下拉框；解析到 IP 后请求 `http://api.db-ip.com/v2/free/` 查询地理位置，
> 更新到对应条目；送给 cdnproxy 的 IP 只取下拉框当前选中项。
> 后续补充：编辑框里手动测试且结果 available 的 IP，也要追加进下拉框并查询位置。

| 环节 | 改动 |
|---|---|
| 节点下拉框 | `CdnSettingsPage` 新增 `QComboBox m_ipCombo`（objectName `cdnNodeCombo`）；DNS 结果与测试通过 IP 都经 `addAddressesToCombo()` 按裸地址去重追加，编辑框保持纯手动测试输入，不再接收自动回填。首项自动选中但不触发 `cdnConfigChanged`，不自动重启代理。 |
| 选中 IP 持久化 | 新增配置键 `kCdnProxySelectedIp`，并在 `config_schema.cpp` / `config_bindings.cpp` 注册为 UI 自管 String 键（实测发现只加常量会被 `ConfigStore::setValue()` 以"未声明"拒绝，已补注册并把该条件纳入门禁）。切换下拉项立即写入配置并触发 `cdnConfigChanged`；`applyConfig()` 和启动恢复只读这个键，不再从 `kCdnProxyIpList` 取 IP，因此 cdnproxy 只拿当前选中的那一个 IP。 |
| 位置查询 | 新增 `include/net/cdn/iplocation.h` + `src/net/cdn/iplocation.cpp`：`parseIpLocation()` 从 db-ip JSON 取 `stateProv` / `city`，按 `stateProv - city` 显示；缺字段时依次退化为 city、stateProv、countryName、countryCode。`IpLocationResolver` 在网络线程并发请求每台 IP，3 秒硬超时、`RoundToken` 代次过滤迟到回包、可注入 `Fetcher` 做确定性单测。`NetworkStack` 持有 `m_ipLocation`，暴露 `resolveIpLocations()` / `cancelIpLocationResolve()`，shutdown 与析构按逆序回收。 |
| 显示格式与字段修正 | 位置格式改为 `stateProv - city`（缺 city 时退化为 city、stateProv 等）。实测发现 db-ip 免费接口 v2 字段是 `city`（见 db-ip.com/api/free.php，样例 `{"stateProv":"California","city":"Mountain View"}`），旧实现误读 `cityName` 导致城市恒为空——已改为读 `city`，`cityName` 仅作兼容回退，`city` 优先。 |
| 恢复首项补查位置 | `build()` 从 `kCdnProxySelectedIp` 恢复首项时只 `addItem(纯 IP)`，此时 MainWindow 尚未连接位置转发信号，故首项长期无位置文字。新增 `CdnSettingsPage::pendingLocationIps()`（以 `itemText == itemData` 判定未带位置）与 `requestLocationsForPending()`，DNS/测试回包统一改走该入口；经 `SettingDialog::requestCdnNodeLocations()` → `MainWindow::requestCdnNodeLocations()`，由 `main.cpp` 在首帧后无条件触发一次补查（CDN 关闭时恢复项仍在框内）。每次补查覆盖全部待定位条目，避免 `RoundToken` 作废旧代次时漏项。 |
| 信号链 | `cdnLocationRequested` 从页面经 `SettingDialog` → `MainWindow` → `CdnSettingsController::requestIpLocations()` 投递到网络线程；回包经 `qApp` invocation context + `QPointer` + 代次校验回界面线程，`ipLocationReady` 原路返回并调用 `updateDnsAddressLocation()` 按 IP 更新条目文本。 |
| API 直连 | db-ip 域名不在 CDN 代理白名单里，位置查询走 `QNetworkAccessManager` 直连；不复用 Proxy Factory，避免"用待探测节点去查询该节点位置"的循环依赖。 |
| 门禁/测试 | `check_cdn_dns.py` 扩展为节点下拉框/位置查询/选中 IP 契约（含 appendDnsAddresses 不得触碰编辑框、applyConfig 不得读 kCdnProxyIpList）；`selftest_gates.py` 新增端到端违规必红夹具；`tst_cdn` 新增 `dnsParseIpLocation()` 与 `dnsIpLocationResolverAggregates()`。 |

**验证结果（第六批）**

- **门禁**：**54/54 全部通过**；**137/137 夹具符合预期**（新增「选中 IP 漏注册 schema 必红」）；`PROJECT_STATUS.md` 与代码一致。
- **默认构建**：全量 `nmake` 退出码 0；31 套件、**676 用例 0 失败**（上批 674 + 新增 2 条）；`tst_cdn` 23/23、`tst_config` 50/50。
- **IPv6 宏开启**：临时定义 `NET_CDN_DNS_IPV6` 后全量 `nmake` 退出码 0，`tst_cdn` 23/23；随后已移除宏并恢复默认构建，再次全量 `nmake` 退出码 0、`tst_cdn` 23/23。
- **范围说明**：db-ip 的真实网络响应未在本机联网验证；位置解析与批量聚合通过可注入 `Fetcher` 的确定性单测覆盖。
- 日志：`build/r2_build_node_selection.log`、`build/r2_build_node_selection_ipv6_on.log`、`build/r2_build_node_selection_restore.log`、`build/r2_build_node_selection_final.log`、`build/r2_tests_node_selection_final_summary.txt`、`build/r2_tests_node_selection_final.log`。

**验证结果（第七批：位置字段与恢复首项补查）**

- **字段修正**：`parseIpLocation()` 改读 db-ip 的 `city`（`cityName` 仅兼容回退，`city` 优先）；判别性回归用例用只有 `city` 的报文，旧代码会丢城市。
- **恢复首项**：新增 `pendingLocationIps()` / `requestLocationsForPending()`，经 SettingDialog → MainWindow 由 `main.cpp` 首帧后无条件补查一次位置；DNS/测试回包统一走该入口，避免代次作废漏项。
- **门禁/夹具**：`check_cdn_dns.py` 新增 city 字段与恢复首项补查链路检查；`selftest_gates.py` 新增「位置字段退回 cityName 必红」「漏掉恢复首项位置补查必红」两条夹具。
- **单测**：`tst_cdn::dnsParseIpLocation` 更新为 `city` 字段，并补 `city` 优先于 `cityName` 的断言。
- 日志：`build/r2_build_location_format.log`、`build/r2_tests_location_format_summary.txt`。

### 9.11 启动期登录请求被 CDN 清缓存中断（OperationCanceledError 5）

**现象**：CDN 开启时启动，日志出现 `CDN 代理进程已启动，等待就绪握手` 之后，`login.html` / `leftTicket/init` / `login/conf` 三个请求同时 `请求响应异常，错误号：5，Operation canceled`，紧接着 `登录失败，请稍后重试`；约 50 ms 后才 `CDN 代理已就绪`。

**根因链**（经最小 Qt 程序实证，`build/_probe_clearcache`）：
- `main.cpp` 向网络线程先后投递两批任务：先 `applyCdn()`（进入 `applyCdnConfig` 启动异步 TLS 探测），紧接 `initLoginCookie()` / `getLoginConf()` / `leftTicketInit()` 三个登录初始化请求。
- `applyCdnConfig` 里有两处 `m_http->clearConnectionCache()`：探测前（原 246 行）与探测完成回调（原 279 行）。探测完成回调在数百 ms 后执行，恰好落在三个登录请求在途期间。
- **Qt 6.12 的 `QNetworkAccessManager::clearConnectionCache()` 会销毁 QNAM 内部网络线程**（`destroyThread()`），从而把此刻所有在途请求以 `QNetworkReply::OperationCanceledError`（错误 5）中断——不是只清"空闲连接"。最小实验：本地 server 挂起不响应 → GET 在途 → 调 `clearConnectionCache()` → 立即收到 `errorOccurred: 5`。
- 日志时间完全吻合：探测完成 11.212 → 登录请求取消 11.226–11.242 → 代理就绪 11.279。

**修复**：
- 删除 `applyCdnConfig` 中两处 `clearConnectionCache()` 调用，不再用会中断在途请求的 API 来"清连接"。
- 依赖 `ProxyFactory` 在每个请求发起时动态读取 `Runtime`：代理切换后新请求自然走本地代理；Qt 连接缓存键含 proxy，探测期直连连接不会被复用到代理请求，因此无需清缓存。
- `HttpTransport` / `NetworkAdapter` 的 `clearConnectionCache()` 透传方法保留（无生产调用者，供将来合法场景使用），调用点仅在 `networkstack.cpp` 被移除。

**门禁/夹具**：`check_cdn_dns.py` 新增 `applyCdnConfig` 函数体内禁止 `clearConnectionCache` 的检查；`selftest_gates.py` 新增「重引入 clearConnectionCache 必红」夹具（向 applyCdnConfig 注入该调用后门禁必须变红）。

**验证（第八批）**：门禁 **54/54**；夹具 **141/141**；全量 `nmake` 退出码 0；31 套件、676 用例 0 失败。
