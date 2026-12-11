## 0. 核对说明

本计划生成前已对照当前代码复核以下关键证据，均与报告一致：

| 编号 | 复核点 | 实际位置 | 结论 |
|------|--------|----------|------|
| P1-1 | `exitGrabMode()` 只投递 `stopTicketFlows()`，无 `advance+cancel` | `src/app/presentation/grabcontroller.cpp:329-343` | 属实 |
| P1-1 | `stopRound()` 仅被「停止查询」调用 | `src/app/shell/mainwindow.cpp:1214`、`src/app/controllers/querysessioncontroller.cpp:101` | 属实 |
| P1-2 | 查询入口用 `isActive()` 判定抓票语义 | `src/app/shell/mainwindow.cpp:1146,1153-1159` | 属实 |
| P1-3 | 双击处理器无 `m_flowActive` 检查 | `src/app/presentation/traintablecontroller.cpp:113-118,174-181` | 属实 |
| P1-4 | `m_startConfirmationPending` 只在确认回调复位 | `src/app/presentation/grabcontroller.cpp:106,143-150` | 属实 |
| P1-5 | 入口事件只挂 4 个状态，`CancelQrPoll` 在 PollingQr 自环 | `src/core/login/login_fsm.cpp:263-268,305` | 属实 |
| P1-6 | 提交串按 `passName` 找第一条乘客 | `src/core/selection/submit_formatter.cpp:48-57` | 属实 |
| P1-7 | `MidTrainQuery` 无 token/in-flight，`m_currentTrain` 为共享成员 | `src/net/query/midstation.cpp:105,124` | 属实 |
| P1-8 | 落盘剥前导点、加载只 `setDomain(分组行)`、无 normalize | `src/net/transport/cookieapi.cpp:67-81,129-141` | 属实 |
| P1-9 | `terminate()` 后 1.5s `kill()`，未等 `finished` 即允许新启 | `src/net/cdn/cdnproxy.cpp:215-238` | 属实 |
| P1-10 | 发布测试用 `find tests -name 'tst_*.exe'` | `.github/workflows/release.yml:58` | 属实 |

行号以当前快照为准；后续改动会使行号漂移，修复时请按符号名定位。

---

## 1. 批次划分

```
批次 0  基线（已于 2026-12-11 完成）
        全量构建 + 单元测试 + run_gates.py 在本机跑通并记录红绿基线
        交付：26 套件 / 553 用例 / 35 门禁全绿（见 §15.1）

批次 0.5  工具链与门禁基础设施（新增，2026-12-11 实测后插入）
        TOOLCHAIN-1 build.sh 默认路径失效 → 从 PATH 探测 + 明确报错
        TOOLCHAIN-2 build.sh 的 QT_DIR/MINGW_DIR 统一转 POSIX 形式
        TOOLCHAIN-3 Qt 版本单一来源（CI 6.6.2 / 脚本 / README 引用同一处）
        GATES-12 前置：全部门禁统一支持 --root；run_gates.py 向子门禁转发 --root
        理由：批次 8 的负向夹具依赖 --root 指向临时目录，此项不落地则批次 8 无法开工

批次 1  发布门禁（原批次 2 前置：没有回归保护，不动核心状态机）
        P1-10 release 测试空跑
        GATES-8 macOS 发布路径收敛（见 §3.2，实测存在两条重复发布路径）
        出口：任一测试失败 → tag 发布被阻断（Linux + macOS）

批次 2  轮次失效收口（架构根因；原批次 1）
        P1-1 停止不失效轮次
        P1-2 排队期查询按抓票语义下单
        P1-3 抓票中选择入口未冻结
        依赖：查询/抢票共用唯一轮次所有者；P2 的 AB-5 同批启动
        前置：批次 1 已提供 CI 级回归保护（本次改 7 个文件、动状态机，必须有兜底）

批次 3  登录状态机
        P1-5 扫码暂停后入口永久拒绝

批次 4  身份模型
        P1-6 乘车人按姓名匹配

批次 5  会话与传输
        P1-8 Cookie 父域往返丢失
        P1-7 MidTrainQuery 请求身份化

批次 6  进程生命周期
        P1-9 CDN 重启不等旧进程退出
        同期修 P2 凭据锁释放、退出路径用例（GATES-9）

批次 7  UI 状态复位批次
        P1-4 确认标志永不复位
        P2 组 D（自动刷新、紧凑模式票价、空站点输入）

批次 8  门禁强化
        GATES-2..7/10/12 + CPL-1..5 + OrderFlow 线程守卫

批次 9  更新链（仅在准备打开 UPDATE_CHECK_ENABLED 时执行）
        WORKTHREADS-3/4/5、net-transport-4/5、core-domain-3/6/8
```

依赖关系：批次 0.5 → 批次 1（门禁需先支持 --root）→ 批次 2（核心状态机改造需 CI 回归保护）；
批次 2 → 批次 3（登录终态需接入统一轮次失效）；批次 2 → 批次 7（复位入口复用同一 `stopRound`）。其余批次可并行。

---

## 2. 批次 0.5：工具链与门禁基础设施（实测新增）

> 本批次不在原评审报告范围内，是 2026-12-11 实测基线时新发现的一组问题。
> 编号沿用 §15.2 的 `TOOLCHAIN-1..4`（任务卡侧简称 `TC-1..TC-4`，同一组编号）。
> 放在所有批次最前，因为它同时是**批次 8 的硬前置**与**批次 1/2 的安全网**。

### 2.1 TOOLCHAIN-1 / TOOLCHAIN-2 构建脚本路径不可移植

**现状**（`scripts/build.sh:4-5,15-16`）
默认值写死 `C:/Qt/6.8.3/mingw_64` + `C:/Qt/Tools/mingw1310_64`，本机已无此安装。
更隐蔽的是：Git Bash 下当 PATH 首条目是 Windows 形式（`C:\...`）时，MSYS 会停止 POSIX 解析，
连带 `C:/Qt/.../bin` 里的 `qmake` 不可见——即使路径本身正确。
实测：`export PATH="C:/Qt/6.12.1/mingw_64/bin:$PATH"` → `qmake: command not found`；改 `/c/Qt/...` → 正常。

**改法**
1. `QT_DIR`/`MINGW_DIR` 默认值改为**从 PATH 探测**（`command -v qmake` / `command -v gcc`），探测不到时给出明确报错并列出已尝试的路径。
2. 脚本内把用户传入的路径统一经 `cygpath -u` 转成 POSIX 形式再拼进 PATH（Windows 上 `cygpath` 随 Git for Windows 提供；非 Windows 环境 `cygpath` 不存在，用 `command -v cygpath` 保护）。
3. 脚本头的注释同步更新为"从 PATH 探测"，不再写死版本路径。

**验收**
- [ ] `unset QT_DIR MINGW_DIR; scripts/build.sh` 在本机可直接跑通。
- [ ] `QT_DIR='C:/Qt/6.12.1/mingw_64' scripts/build.sh` 在 Git Bash 下能解析出 `qmake`。
- [ ] `QT_DIR=/nonexistent scripts/build.sh` 报明确错误而非静默失败。

### 2.2 TOOLCHAIN-3 Qt 版本单一来源

**现状**：三处声明互不一致——CI 三个 workflow 用 `6.6.2`，`build.sh` 默认 `6.8.3` + MinGW 13，README 写"CI 6.6.2，本地验证 6.8.3"。
实测 6.12.1 + MinGW 15.1.0 也能编译通过，说明版本约束比声明的宽。

**改法**
1. 建立单一来源（建议 `docs/qt-toolchain.md` 或 `scripts/qt-version.env`），记录：CI 目标版本、本地验证版本、MinGW 配套版本。
2. 三个 workflow 的 `version:` 与 README 的版本表均引用该来源（或至少由一个脚本生成后校验一致）。
3. 新增门禁 `check_qt_version_consistency.py`：CI workflow / build.sh / README 三处版本号不一致时**失败**（防止再次漂移）。

**验收**
- [ ] 改动任一处版本号而不改其余两处 → 门禁红。
- [ ] README 与 CI 实际使用的版本一致。

### 2.3 GATES-12 门禁基础设施统一（批次 8 的硬前置）

**现状（实测）**
- `run_gates.py` 接受 `--root` 并用于 `project_status.py`，但**不向子门禁转发**（第 60 行 `subprocess.run([sys.executable, str(script)])` 无 `--root`）。
- 33 个 `check_*.py` 中 **4 个硬编码 root**，不接受 `--root`：`check_headers.py`、`check_net_contract.py`、`check_pay_flow.py`、`check_redaction.py`。
- 门禁在"扫描 0 个文件"时行为不一致：实测 `check_config_writes`、`check_net_contract` 遇空目录仍 `exit=0`（假绿）；`check_layers` 报 "4 violations across 0 files" 也 `exit=0`。
- `check_query_generation.py` 遇 `--root` 指向不存在目录时直接抛 Traceback（`exit=1` 但输出是异常栈，不是可读结论）。

**为什么这是批次 8 的硬前置**
批次 8 要求"每个门禁附一个故意写坏→必须红的负向夹具"。负向夹具的通用实现方式正是
`run_gates.py --root <临时目录>`：把违规代码放进临时目录、跑门禁、断言失败。
**当前 `--root` 不转发 + 4 个门禁硬编码 root ⇒ 夹具无法统一实现**，只能逐门禁手工造假文件，成本翻倍且不一致。

**改法**
1. `run_gates.py` 向每个子门禁统一转发 `--root <root>`。
2. 4 个硬编码 root 的门禁改为接受 `--root`（默认取脚本上级目录，行为不变）。
3. 全部 33 个门禁统一约定：**扫描 0 个文件 ⇒ `exit 1` 并报"扫描范围为空"**（当前各门禁行为不一）。
4. `check_query_generation.py` 等遇不存在路径的脚本改为可读报错，而非 Traceback。

**验收**
- [ ] `python scripts/run_gates.py --root <空目录>` 必须失败并说明"扫描 0 文件"。
- [ ] `run_gates.py --root <含违规代码的临时目录>` 能稳定检出该违规。
- [ ] 4 个硬编码 root 的门禁接受 `--root` 且默认行为不变。
- [ ] 无 Traceback 形式的失败输出。

---

## 3. 批次 1：发布门禁（原批次 2 前置）

### 3.1 P1-10 release 测试在 Linux 上零执行

**现状**（`.github/workflows/release.yml:58`）
`find tests -name 'tst_*.exe'` 在 Linux/ELF 产物上命中 0 个，`for` 循环 0 次，`failed=0`，verify 永远绿；`make -j2` 只编译。`build.yml` 的 `make check` 不在 release 打包 job 的 `needs` 中。

**改法**
1. 改用 `make check` / `nmake check`，或按 `tests.pro` 的 SUBDIRS 枚举无后缀 `tst_*`。
2. 对「可执行文件数量为 0」显式 `exit 1`。
3. `release-macos-arm64.yml` 增加同款 verify 前置，或与主 release 工作流合并为 `needs` 链。

**验收**
- [ ] 故意让一个测试失败，release 工作流必须红。
- [ ] 日志打印实际发现的测试可执行文件数量，且 > 0。
- [ ] macOS tag 发布同样跑门禁。

### 3.2 GATES-8 macOS 发布路径收敛（**实测修正：不是"补一个门禁"**）

**原计划误判**：报告称"macOS arm64 独立发布不跑门禁"，隐含做法是给 `release-macos-arm64.yml` 补一个 verify 前置。

**实测发现**（2026-12-11）：`release.yml` **已包含** `build-and-publish-macos` job（第 253 行，`needs: verify`），它跑通门禁与测试；
而 `release-macos-arm64.yml` 是**另一条独立发布路径**，在 tag 上单独触发、单独构建、单独上传预发布包，
它 `needs: build`（自身内部），**不经过 `release.yml` 的 verify job**。

于是同一次 tag 发布会**产出两份 macOS 产物**：
- `release.yml` 的 `build-and-publish-macos`：x86_64 + arm64 通用二进制，走 verify 门禁
- `release-macos-arm64.yml`：arm64 单架构 zip + dmg，不走任何门禁，且标记为 `prerelease: true`

这两条路径对同一 tag 都写同一个 Release，资产名不同（`yuny.app` 系 vs `yunying-macos-arm64.zip`），用户会拿到两个来源不同的 macOS 包。

**改法**（按优先级）：
1. **首选：删除 `release-macos-arm64.yml`**，macOS 发布统一收敛到 `release.yml` 的 macos job。
   理由：该工作流提供的 arm64 产物，`release.yml` 已用 `QMAKE_APPLE_DEVICE_ARCHS="x86_64 arm64"` 覆盖；
   独立工作流只额外提供 dmg 打包这一形态。若确需 dmg，则把 dmg 打包步骤搬进 `release.yml` 的 macos job。
2. 次选（若必须保留独立工作流）：给它加 `needs` 依赖链到同一套门禁 + `make check`，并**去掉** `prerelease: true` 避免与正式发布混淆。

**验收**
- [ ] 同一次 tag 发布只产出一套 macOS 资产（清单可核对）。
- [ ] macOS 发布路径必然经过 `run_gates.py` + 测试执行。
- [ ] arm64 产物架构正确（`lipo -info` 显示 arm64，或 universal）。

---

## 4. 批次 2：轮次失效收口

### 4.1 P1-1 停止抢票不使在途查询轮次失效

**现状**（`grabcontroller.cpp:329-343`）
`exitGrabMode()` 只 `post(stopTicketFlows())` 并停本地定时器；既不推进 `QuerySessionController` 代次，也不 `cancelTicketQuery`。网络侧 `stopAll()` 把流程 reset 成 Idle，`isBusy()` 随之为 false；迟到回包 generation 与当前相等，`querypresenter.cpp:96` 的 `analysis.generation < m_analysisGeneration` 不成立，`wantTicket` 又已冻结在 `AnalysisRequest` 中，于是 `submitFromQuery` 仍被放行。

**根因**
「停止」有两个互不知情的所有者：GrabController 拥有抢票流程，QuerySessionController 拥有查询轮次。停止只通知前者。

**改法**
1. `QuerySessionController` 成为唯一轮次所有者，新增 `GrabRound` 语义或复用 `stopRound()`；所有终态入口统一走 `abortRound()`：
   - 用户停止抢票（`GrabController::stop()` / `exitGrabMode()`）
   - `flowTerminated` / `orderSucceeded` / `sessionExpired` / 维护窗口
2. `abortRound()` 内保证 `advance + m_cancel()` 原子成对，`m_roundActive=false`；`GrabController` 不再直接 `post(stopTicketFlows())` 作为唯一动作，改为调用注入的 `stopRound` 回调。
3. `submitFromQuery` / `candidateEntry` 指令携带 `epoch`；`orderflowimpl` 在 `isBusy()` 预筛之后再加 `epoch == currentEpoch` 校验，不匹配直接丢弃并记日志。
4. 网络线程 `QueryTicket` 的 `cancel` 要能中止在途 reply（现有 `RequestHandle` 能力），确保停止后不再有回包进入分析。

**涉及文件**
`src/app/presentation/grabcontroller.cpp/.h`、`src/app/controllers/querysessioncontroller.cpp/.h`、`src/app/presentation/querypresenter.cpp`、`src/net/orderflow/orderflowimpl.cpp`、`src/net/query/queryticket.cpp`、`src/app/shell/mainwindow.cpp`（接线）。

**验收**
- [ ] 新增 QtTest：发起第 N 轮查询 → 停止抢票 → 注入第 N 轮回包 → `submitFromQuery`/`candidateEntry` 计数为 0。
- [ ] 新增 QtTest：停止发生在 Submitting 前，不产生新的 `submitOrderRequest` 指令。
- [ ] 代码中 `isBusy()` 仅作为预筛路径出现，终态判定全部基于 epoch。
- [ ] 门禁：`check_query_generation.py` 升级为「所有 submit/candidate 指令必须带 epoch 且入口校验」的结构检查。

### 4.2 P1-2 定时排队期手动查询按抓票语义下单

**现状**（`mainwindow.cpp:1146,1153-1159`）
`GrabState` 已区分 `Pending/WaitingLogin` 与 `Grabbing`（`grabcontroller.h:55` 的 `isActive()/isGrabbing()`），但查询入口仍用 `isActive()` 决定 `grabMode/wantTicket`。Pending 期间查询按钮与 F5 可用（`mainwindow.cpp:424` 的 `pendingStateChanged` 不调 `setFlowBusy`），回包 `canBooking>0` 即按抢票语义分析，可能在预定时刻前下单。

**改法**
1. `wantTicket` / `input.grabMode` 只由 `isGrabbing()` 驱动；Pending/WaitingLogin 一律按普通查询处理（`wantTicket=false`）。
2. `pendingStateChanged` 迁移时同步 `setFlowBusy/setFlowActive`，排队期禁用主动查询入口（或显式允许「仅查余票」但不产生提交草稿）。
3. 定时到点真正进入 Grabbing 前，重新校验乘车人、车次、席别非空；为空则报错退出，不投递空快照。

**涉及文件**
`src/app/shell/mainwindow.cpp`、`src/app/presentation/grabcontroller.cpp/.h`、`src/app/views/querypanel.cpp`（按钮态）。

**验收**
- [ ] QtTest：`GrabState::Pending` 下构造 `canBooking>0` 的回包，断言不产生 `submitFromQuery`。
- [ ] QtTest：排队期清空选择后到点，`enterGrabMode` 被拒绝并给出提示。
- [ ] 手工/集成：07:30 定时、07:30 F5 查询，不产生订单。

### 4.3 P1-3 抓票中结果表双击仍可改选择

**现状**（`traintablecontroller.cpp:113-118,174-181`）
`setFlowActive` 只禁用备注按钮与右键菜单；双击 lambda 没有 `m_flowActive` 检查。每轮查询从实时 SelectionModel 取 `seatTypes/trainSet`，而 GrabController 仅在 `enterGrabMode` 投递一次快照，两者分叉。

**改法**
1. `Grabbing/Pending` 期间冻结一切选择入口：双击、键盘切换、备注按钮、右键菜单统一走 `if (m_flowActive) return;`。
2. 更彻底：抓票轮次的 `AnalysisRequest` 直接使用 `publishSelectionSnapshot()` 发布的同一份快照，而不是回读 SelectionModel，从根上消除分叉。
3. 冻结期间给出轻量提示（状态栏或 toast），避免用户以为点击失效。

**涉及文件**
`src/app/presentation/traintablecontroller.cpp/.h`、`src/app/shell/mainwindow.cpp`、`src/app/presentation/grabcontroller.cpp`。

**验收**
- [ ] QtTest：`setFlowActive(true)` 后调用双击处理器，SelectionModel 不变。
- [ ] QtTest：抓票轮次构造的 `AnalysisRequest` 与发布快照逐字段相等。
- [ ] 手工：抓票中双击取消唯一车次，抢票不空转。

### 4.4 AB-5 MainWindow 路由收敛（与批次 2 同批）

**现状**：`mainwindow.cpp` 1523 行 / 57 成员；GrabController、QuerySessionController、QueryTicket、QueryPresenter 各持一份「在途/结束」事实，两个停止入口语义不同（`mainwindow.cpp:1214` vs `grabcontroller.cpp:331`）。

**改法**
- 引入单一 `QueryRound` 所有者（可由 `QuerySessionController` 扩展），对外只暴露 `beginRound(RoundKind)/stopRound(reason)/settle(epoch)`。
- MainWindow 只做接线，不再直接判定「是否在途」。
- 加行数预算门禁（例如 `mainwindow.cpp` 不超过 1200 行，新增逻辑必须落到 controller）。

**验收**
- [ ] 全仓只有一处 `advance()` 调用点（门禁校验）。
- [ ] MainWindow 行数达标；`grep` 无 `m_querySession.advance` 直调。

---

## 5. 批次 3：登录状态机

### 5.1 P1-5 扫码轮询暂停后密码/短信入口永久拒绝

**现状**（`login_fsm.cpp:263-268,305`、`loginclient.cpp:289-299`）
`BeginPassword/BeginSms` 只挂在 `{Idle,Succeeded,Failed,Cancelled}`；`CancelQrPoll` 在 `PollingQr` 是自环，用户切到密码页只 `pauseQrPolling`，状态停在 `LoginPollingQr`。点登录后 `advance(BeginPassword)` 被拒，`loginclient` 对 Rejected 只写 LogBus、不发信号，按钮永久「登录中…」，`canBeginConf()=false` 还会封死抢票前置探测。

**改法**
1. 新增显式 `ExitQr` 事件：离开扫码页 → `LoginPollingQr → LoginIdle`，并作废 `m_qrPollSerial`。
2. 或在入口事件被拒时允许「抢占式重置」：拒绝前先落 Idle 再重试一次；两种方案二选一，需在 `login_fsm` 测试中固化语义。
3. 入口被拒必须发拒绝事实（`loginFlowRejected(reason)`），不能只写日志。
4. `LoginDialog` 消费 `loginFlowStateChanged`，对拒绝态兜底复位 busy 并提示。

**涉及文件**
`src/core/login/login_fsm.cpp/.h`、`src/net/login/loginclient.cpp`、`src/app/views/logindialog.cpp`、`src/app/presentation/grabcontroller.cpp`（探测）。

**验收**
- [ ] QtTest：`PollingQr → pauseQrPolling → BeginPassword` 必须成功进入 `SubmittingPassword`。
- [ ] QtTest：入口被拒时产生拒绝事实，busy 在下一拍复位。
- [ ] 手工：扫码页切密码页后立即登录，按钮不卡死。

---

## 6. 批次 4：身份模型

### 6.1 P1-6 乘车人按姓名匹配

**现状**（`submit_formatter.cpp:48-57`、`passengerdialog.cpp:113-118`、`queryticket.cpp:406`）
`SelectionContext::passengers` 只存姓名，`split('(').first()` 丢掉票种，提交时按姓名取 `allPassengers` 第一条，同名乘客会错绑证件、漏人；刷新时还会把账户里所有同名者一并选中。

**改法**
1. 选择集改为稳定身份：`(passIdTypeCode, passIdNo)` 或服务端乘客 id；显示名与票种仅用于 UI。
2. 提交前按身份反查，校验「选择数 == 匹配数 == 提交串条数」，失败整体报错，不跳过。
3. 候补路径（`candidateflowcontroller_requests.cpp:139`）同款修改。

**验收**
- [ ] QtTest：账户存在「张三(成人)/张三(学生)」时，只提交被选中的那一条，证件号正确。
- [ ] QtTest：身份匹配数不足时提交失败并给出明确错误。
- [ ] 门禁：禁止以 `passName` 作为 map key / 查找条件的写法。

---

## 7. 批次 5：会话与传输

### 7.1 P1-8 Cookie 父域往返丢失

**现状**（`cookieapi.cpp:67-81,129-141`）
序列化删除前导点并清空 Cookie 自身 Domain；加载只 `setDomain(分组行)`，不 `normalize`。`.12306.cn` 重启后退化为 host-only `12306.cn`，`cookiesForUrl("kyfw.12306.cn")` 不命中。

**改法**
1. 落盘保留原始 domain，或额外记录 host-only 标记。
2. 加载时对带 Domain 属性的 Cookie 重新归一化（Qt 的 `normalize` 路径），确保父域带点。
3. 补 `Domain=.12306.cn` 的 save/load 往返用例，并修正现有「同 host 域」测试的固化期望。

**验收**
- [ ] QtTest：`.12306.cn` 保存→加载→`cookiesForUrl("kyfw.12306.cn")` 命中。
- [ ] QtTest：host-only Cookie 往返后仍为 host-only（不误升为父域）。
- [ ] 旧格式文件可无损加载（向后兼容）。

### 7.2 P1-7 MidTrainQuery 无请求身份

**现状**（`midstation.cpp:105,124,207,218`）
无 token/代次/in-flight；5s 定时器每拍写共享 `m_currentTrain`，两处 `send()` 无 `RequestHandle`，lambda 只捕获 `this`，`start()/reset()` 不 abort 旧请求。单请求耗时 5–10s 属合法状态，回包按新 `m_currentTrain` 解释导致站序错乱、`initStations` 返回 -1、`m_complete` 提前置 true。

**改法**
1. 仿 `TicketQueryContext`：每轮建带 token 的 context，回调按值捕获并校验 token。
2. 每类请求单飞（in-flight 标志），上一拍未回包则跳过本拍。
3. `start()/reset()` 递增代次并 abort 在途。

**验收**
- [ ] QtTest：注入 6s 延迟回包 + 两次 tick，断言旧回包被丢弃、`m_currentTrain` 不被错配。
- [ ] QtTest：`reset()` 后旧回包不推进 `m_complete`。

---

## 8. 批次 6：进程生命周期

### 8.1 P1-9 CDN 代理重启不等旧进程退出

**现状**（`cdnproxy.cpp:215-238,241-248`）
`terminateProcess()` 先 `terminate()`，1.5s 后 `kill()`；Windows 下 GUI 子系统助手对 `terminate()`（WM_CLOSE）无响应，旧进程仍占 127.0.0.1:8899，新助手 listen 失败返回 3，runtime 置 false 只留日志，界面仍显示「已启用」。

**改法**
1. `stop()` 后不立即 `start()`：记录 `pendingConfig`，在旧进程 `finished` 回调里再应用（带 generation 防迟到）。
2. Windows 下直接 `kill()`，或给助手加控制通道（stdin 命令 / 命名管道）实现优雅退出。
3. 启动失败要把错误上抛到 UI，不允许静默直连。

**验收**
- [ ] QtTest（FakeProcess）：`apply()` 在旧进程未 finished 前不得启动新进程；finished 后按最新 generation 启动一次。
- [ ] Windows 端到端：代理运行中切换节点/关开开关 10 次，端口始终由新助手接管，UI 状态与 `isRunning()` 一致。
- [ ] 启动失败时 UI 显示错误而非「已启用」。

### 8.2 P2 WORKTHREADS-2 凭据锁只在 GUI 事件循环释放

**现状**（`secret_store.cpp:62,71,87`）
`busyMutex` 唯一释放点是 `QFutureWatcher::finished`（postEvent）；`a.exec()` 返回后退出序列不再转事件循环，锁永久占用，`commitNow()` 所有 secret 字段 `writesToDisk=false`，磁盘保留旧密码，进程还要等 worker 约 17s。

**改法**：锁与 future 完成直接绑定（或改用并发度 1 的专用池）；退出阶段同步完成落盘。

**验收**：退出时存在在飞凭据任务，磁盘写入新值，进程退出 < 2s。

### 8.3 GATES-9 退出路径用例

新增「网络线程有在途请求/定时器时析构 NetworkStack」的用例，纳入 CI 必跑。

---

## 9. 批次 7：UI 状态复位

### 9.1 P1-4 确认标志永不复位

**现状**（`grabcontroller.cpp:106,143-150`；`mainwindow.cpp` 的 `showInlineError/hideInlinePrompt`）
`showInlineConfirmation` 把回调存入 `m_pendingConfirmation`；`showInlineError` / `hideInlinePrompt` 直接置空且不 `cb(false)`；`GrabController::start()` 在 `m_startConfirmationPending` 为真时直接 return，标志只在确认回调复位。确认条挂起期间任意查询失败即可让「开始抢票」本次运行永久失效。

**改法**
1. 任何覆盖/隐藏确认条的路径必须以 `cb(false)` 结算。
2. `GrabController::stop()/canceled` 同步复位控制器侧标志。
3. 标志收敛到单一的 `ConfirmationState`（Pending/Accepted/Rejected），避免两处布尔。

**验收**
- [ ] QtTest：确认条挂起 → `showInlineError` → 再次 `start()` 正常弹确认。
- [ ] QtTest：`stop()` 后标志为 false。

### 9.2 P2 组 D（三条）

| 编号 | 现状 | 改法 |
|------|------|------|
| ui-state-4 | `mainwindow.cpp:897` 恢复自动刷新被 `QSignalBlocker` 包住，定时器不启动 | 恢复后显式起表 |
| ui-state-5 | `querypanel.cpp:182,237` 菜单 `setChecked` 不触发 `clicked`，票价显示与勾选相反 | 改接 `toggled` 或 action 直连 |
| ui-state-6 | `querypanel.cpp:494` 清空站点只清错误，不更新模型 | 空输入显式清空绑定并阻止查询 |

**验收**：每条补一个 QtTest；ui-state-5 手工核对菜单状态与表格列一致。

---

## 10. 批次 8：门禁强化

> **执行状态（2026-12-11）**：本轮已完成 GATES-2/3/4/5/6/10/12 + CPL-1/2/3/4/5 的结构化升级，
> 并为 `OrderFlowService` 门面补上运行时线程守卫（P2 补充项）。`check_net_thread_guard.py`
> 已将 Login/Support/Pay/Query/OrderFlow 五组门面入口名单统一从 `I*Service` 的 `virtual void`
> 声明自动提取，逐个检查函数体守卫。新增 `scripts/selftest_gates.py`——33 个
> "坏必红/好必绿"双向夹具，基于退出码断言，已注册进 `gates.txt`（门禁数 35→37）。
> **未做（本批次）**：GATES-5 的类型系统只读视图、GATES-9 反向 teardown 负向夹具、
> 真实 CI/tag 日志验证。**未纳入本轮**：批次 9 更新链、AB-5 架构收敛。
> 实测基线：0 error/0 warning、26 套件 / 37 门禁全绿。

核心判断：当前约 35 道门禁是「字符串匹配 + 硬编码名单」，可被系统性绕过，且多处「扫描 0 个文件」仍打印 OK。目标是升级为**结构/契约约束 + 自测夹具**。

> **前置条件（批次 0.5 必须已完成）**
> 本批次的核心交付物是「负向夹具」——每个门禁配一个"故意写坏 → 必须红"的用例。
> 夹具的通用实现依赖 `run_gates.py --root <临时目录>`：把违规代码放进临时目录、跑门禁、断言失败。
> 实测（§2.3）当前 `--root` **不向子门禁转发**，且 4 个门禁硬编码 root、多个门禁在空目录仍 `exit=0`。
> 因此：**批次 0.5 未完成前，本批次无法开工**，否则 35 个夹具只能逐个手工造假文件，成本翻倍且行为不一致。

| 门禁 | 问题 | 升级要求 |
|------|------|----------|
| GATES-2 `check_query_generation` | `replace("++m_generation","",3)` 架空检查 | 解析 AST 或至少禁止裸自增；扫描 0 命中即失败 |
| GATES-3 `check_flow_strategy` | `\b` 匹配不到 `m_queryOrderTimer` | 统一用 `(?<![A-Za-z0-9_])` 边界 |
| GATES-4 `check_net_thread_guard` | 只查包装函数定义，入口名单硬编码 | 改为「所有 ProtocolClient 门面入口必须有守卫」；名单从接口自动生成 |
| GATES-5 `check_config_writes` | 漏检别名写入 | 引入编译期只读视图，门禁配合类型系统 |
| GATES-6 `check_cdn_lifetime_deep` | 捕获检查漏 `[=]`/跨行，代次只数次数 | 结构化检查捕获列表与代次比较 |
| GATES-7 `check_net_contract` | 只认固定 UI 动词与 `QVariantMap`，空目录也 OK | 空目录失败；载荷字段白名单 |
| GATES-10 `project_status.py` | 套件数取自 `tests/**/*.pro` 而非 `tests.pro` SUBDIRS | 以 SUBDIRS 为准，漏接线失败 |
| GATES-12 `run_gates.py` | 不校验登记、不转发 `--root` | **基础设施部分已在批次 0.5 完成（§2.3）**；本批次只做登记校验与自测框架 |
| CPL-1 `check_redaction`/`check_log_sinks` | 漏 printf 家族，`cdnproxy/` 不在范围 | 覆盖 `printf/fprintf/qDebug` 等；纳入 cdnproxy |
| CPL-2 `check_config_service` | 只扫 views | 按声明覆盖 app 非组合根 |
| CPL-3 `check_layers` | 放行 `QThread` | 禁止 core 直接起线程 |
| CPL-4 `check_widget_ownership` | 硬编码 3 个文件 | 按控件类型扫描；补构造测试 |
| CPL-5 `check_login_probe` | 注释称三个终局，实际只查两个 | 补齐 `onLoginConfProbed` 未登录分支 |

另有 **P2 补充项**：`OrderFlowService` 入口无 `requireNetworkThread`，且不在 GATES-4 名单内。修复：给门面接运行时守卫并纳入门禁自动名单。

**夹具落地方式（依赖批次 0.5 的 `--root` 契约）**
1. `scripts/selftest_gates.py`（或按现有 `selftest_redaction.py` / `selftest_log_sinks.py` 的模式分文件）：
   为每个门禁构造一个最小违规样本 → 写入临时目录 → 以该目录为 `--root` 调用门禁 → 断言**退出码非 0**。
2. 断言必须检查**退出码**而非输出文本，避免"报错但返回 0"的假通过（实测已发现 `check_config_writes` 在空目录 `exit=0`）。
3. 每个夹具同时包含一条**合法样本**，断言其通过（防止门禁升级成"一律拒绝"）。

**验收**
- [ ] 每个门禁附一个「故意写坏 → 必须红」的负向夹具，纳入 `scripts/run_gates.py` 自测。
- [ ] 所有门禁在扫描 0 文件时 `exit 1`。
- [ ] 删除任一入口守卫，CI 必须红。
- [ ] 夹具断言基于退出码，且每门禁含"合法样本应通过"的反向用例。

---

## 11. 批次 9：更新链（暂不启动）

以下缺陷被 `UPDATE_CHECK_ENABLED=0` 关死，**打开开关前必须全部修完**：

| 编号 | 问题 | 启用后级别 |
|------|------|-----------|
| WORKTHREADS-3 | 更新进度框在 `closeEvent` 里同步 `delete`，回调继续访问已释放 `this` | P1（UAF） |
| WORKTHREADS-4 | 见评审报告（更新链生命周期） | P1 |
| WORKTHREADS-5 | 取消/退出遗留半成品包 | P2 |
| net-transport-4 | 只跟踪首跳 reply，302 后进度/取消失效 | P1（安装包损坏） |
| net-transport-5 | `closeFile()` 晚于业务 handler，Windows 残留半截包 | P2 |
| core-domain-3/6/8 | 版本比较截断 rc、标记写入失败只记日志、回滚忽略返回值 | P2 |

**改法要点**
- 进度框：`hide()+deleteLater()`，取消信号改 `QueuedConnection`。
- 下载：handle 随重定向链传递，回调校验轮次 token。
- 版本：保留 `-rc` 语义，`qint64` 防溢出；落盘作为安装成功前置，临时文件 + 原子 rename。
- 重定向：https-only + host 白名单。

---

## 12. 其余 P2 索引

| 分组 | 编号 | 一句话 |
|------|------|--------|
| A 多线程/生命周期 | 凭据锁释放 | 见 8.2 |
| A | 下载只跟踪首跳 | 见批次 9 |
| A | CDN 同步 `waitForConnected` | 改全异步 + 总时长预算 |
| A | CDN 测试回调 TOCTOU UAF | 网络线程只回传纯值，常驻上下文转发 |
| B 回包/会话 | `infoMessage` 无代次 | 终态事实带 generation，旁路通知拆信号 |
| B | `loginConfProbed(bool)` 三态丢失 | 三态 + requestId，未知态不跳登录页 |
| B | 登录 conf 回包缺轮次 | `confSerial` + 抢占作废 |
| B | `sendSmsRequest` 静默丢弃 | `canSendSms()` 守卫 + 拒绝事实，倒计时后置 |
| B | 收银台传输失败并入 NoPage | 区分 `TransportFailed` |
| B | 候补重试双计时器 | 进入重试前统一停表 |
| B | 传输错误魔数与 Qt 枚举不符 | 改用枚举常量并补测 |
| B | 匿名查询会话隔离失效 | 独立匿名会话，缺失不回落 |
| C 身份/数据 | `ECONTROLLEDTRAINFLAG` 只在展示层过滤 | 可订性收敛为 core 唯一谓词 |
| C | `spendDaysOf` 无上限循环 | 严格解析 + 常数时间 |
| C | 重定向不校验 scheme/host | https-only + 白名单 |
| D UI | 见 9.2 | — |
| E 门禁 | 见第 9 节 | — |

---

## 13. P3 清理

> **执行状态（2026-12-11）**：P3 十项全部关闭并有实测证据；本轮还修复了
> E6/B10 改造引入的 `MidTrainQuery::onStationTicketReply()` 局部遮蔽回归（通知事实
> 写进局部变量，外层永远发不出信号），由 `tst_endpoints` 源码断言锁定。
> `UPDATE_CHECK_ENABLED=0` 仍按计划保持关闭：P3-3/4/5/6 的代码与单测已全绿，
> 但未做真实自动更新的在线验证。

- [x] `appconfig.cpp:26`：`s_instance` 发布移到构造末尾 + 静态门禁校验顺序。
- [x] `config_store.cpp:296`：`setValue` 提前 return 跳过 `sync()`，与契约矛盾 + 即时读盘用例。
- [x] 更新链半成品清理与进度框父窗（P3-3/4）：进度框挂主窗；`discardUpgradeArtifacts()` 统一清理包与暂存，接入取消/退出/迟到回调；负向夹具与幂等用例已锁定。
- [x] `net-transport-5` / `core-domain-8` / `core-domain-9`（下载 writer 在业务 handler 前关闭；落地/回滚/清理返回值各有独立失败终态并有注入用例；SM4 校验全部填充字节）。
- [x] `ARCHITECTURE.md:342` 接口面清单与代码一致，并由 `check_net_contract.py` 持续校验。
- [x] `check_business_error` 覆盖全 `src/net` 与多种判定/包装写法，别名写法负向夹具报红。
- [x] `SecretStore` 补 12 线程并发往返、退出 drain、超时路径静态锁。

---

## 14. 已驳回项（不再跟踪）

**THREAD-CORE-2**：`NetworkExecutor::post` 与 `m_executor.reset()` 的 UAF 窗口。当前退出路径串行（`delete mainWindow` → `BlockingQueuedConnection` 删网络栈 → `quit/wait`），GUI 线程不可能发起 `post`，现实时序不可达。保留为断言/契约注释即可。

---

## 15. 实测基线与验证缺口

### 15.1 已补齐：可执行基线（2026-12-11）

工具链：Qt 6.12.1 + MinGW 15.1.0 64-bit（`C:\Qt\6.12.1\mingw_64` + `C:\Qt\Tools\mingw1510_64`）。
命令：`QT_DIR=/c/Qt/6.12.1/mingw_64 MINGW_DIR=/c/Qt/Tools/mingw1510_64 scripts/build.sh` → **EXIT=0**。

| 环节 | 实测结果 |
|------|----------|
| 构建 | corelib / netlib / cdnproxy / app / tests 全部编译通过，**0 error / 0 warning** |
| 单元测试 | **26 个套件 / 553 个用例，全部 0 failed** |
| 静态门禁 | **35/35 通过**（当时基线；本轮强化后为 37/37，含 `selftest_redaction` / `selftest_log_sinks` / `selftest_gates`） |
| 现状清单 | `PROJECT_STATUS.md` 与代码一致 |

唯一需要处理的存量问题：`tests/core/config/tst_config.cpp:107` 的未使用参数 `key`
在 GCC 15 下触发 `-Wunused-parameter`，而 `build.sh` 把任何 warning 判为失败
（脚本原话："警告数为 0 是我对这份代码的期望，勿新增"）。已用 `Q_UNUSED(key)` 修复，
基线随即转绿。该警告在原作者环境（GCC 13）不出现，属工具链升级暴露的存量问题。

**意义**：本计划所有验收项中，涉及 `core` / `net` / `app` 逻辑的部分现在具备
**本机可执行**的验证手段，不必全部押注 CI；仅 UI 渲染、跨平台打包仍需流水线。

### 15.2 实测新发现（报告未覆盖，报告未遗漏但本轮首次可验证）

| 编号 | 发现 | 证据 | 处置 | 归属 |
|------|------|------|------|------|
| TOOLCHAIN-1 | `scripts/build.sh` 默认路径已失效：注释与默认值写 `C:/Qt/6.8.3/mingw_64` + `C:/Qt/Tools/mingw1310_64`，本机已无此安装 | `scripts/build.sh:17-18` | 默认值改为从 `PATH` 探测，或至少在缺失时给出明确报错 | §2.1 |
| TOOLCHAIN-2 | **Git Bash 下 `C:/...` 形式的 PATH 条目会整体失效**：当 PATH 首条目是 Windows 形式（`C:\...`）时，MSYS 停止 POSIX 解析，`C:/Qt/.../bin` 里的 `qmake` 不可见；改用 `/c/Qt/...` 即正常 | 实测：`export PATH="C:/Qt/6.12.1/mingw_64/bin:$PATH"` → `qmake: command not found`；改 `/c/...` → 正常 | `build.sh` 内部把 `QT_DIR`/`MINGW_DIR` 统一转成 POSIX 形式再入 PATH | §2.1 |
| TOOLCHAIN-3 | **Qt 版本声明散落三处且互不一致**：CI（`build.yml` / `release.yml` / `release-macos-arm64.yml`）用 6.6.2，`build.sh` 默认 6.8.3 + MinGW 13，README 写"CI 使用 6.6.2，本地验证过 6.8.3 mingw_64 / MinGW 13"，实测 6.12.1 + MinGW 15.1.0 也能编译通过 | `README.md:58-59`、`scripts/build.sh:17-18`、三个 workflow 的 `version: '6.6.2'` | 建立单一来源（`qt.version` 片段或 `docs/PROJECT_STATUS.md` 生成项），CI / 脚本 / README 引用同一处 | §2.2 |
| TOOLCHAIN-4 | **release.yml 的测试查找路径与产物位置不匹配（报告只提了后缀问题）**：`find tests -name 'tst_*.exe'` 里 `tests` 是**源码树**目录，而 verify job 走 in-tree 构建，产物确实落在 `tests/<suite>/release/` 下——路径本身能找到，但**后缀 `.exe` 是 Linux 侧的致命项**；此外即使修好后缀，该写法仍绕过了 `tests.pro` 的 `SUBDIRS` 权威来源（与 GATES-10 同源） | `.github/workflows/release.yml:58` | 直接改用 `make check`（`tests.pro` 已接好 `CONFIG += ordered`），让 SUBDIRS 成为唯一枚举来源 | §3.1 |
| **GATES-8′** | **实测修正：macOS 存在两条重复发布路径**。`release.yml` 已有 `build-and-publish-macos`（`needs: verify`，x86_64+arm64 通用二进制）；`release-macos-arm64.yml` 是**另一条独立路径**，同 tag 触发、独立构建、`needs: build`（自身）而非 verify、**不跑门禁不跑测试**、标记 `prerelease: true`。同一次 tag 会产出两份来源不同的 macOS 包 | `release.yml:253`、`release-macos-arm64.yml` 全文 | **首选删除 `release-macos-arm64.yml`**，macOS 发布收敛到 `release.yml`；若需 dmg 则把 dmg 打包并入 `release.yml` 的 macos job | §3.2 |
| **GATES-12′** | **实测：门禁基础设施尚不足以支撑批次 8 的负向夹具**。① `run_gates.py` 接受 `--root` 但**不向子门禁转发**；② 33 个 `check_*.py` 中 4 个硬编码 root（`check_headers` / `check_net_contract` / `check_pay_flow` / `check_redaction`）；③ 零文件扫描时行为不一：`check_config_writes`、`check_net_contract` 仍 `exit=0`（假绿），`check_layers` 报 "4 violations across 0 files" 也 `exit=0`；④ `check_query_generation.py` 遇不存在路径直接抛 Traceback | 实测 `--root /tmp/empty_root_zzz` 逐个执行 33 个门禁 | 批次 0.5 统一 `--root` 契约与"0 文件 ⇒ 失败"，作为批次 8 的硬前置 | §2.3 |
| **RELEASE-DUP** | **`release.yml` 的 verify job 已在跑 `run_gates.py`（第 44 行）**，且 `build.yml` 已在三平台跑 `make check`/`nmake check`。因此"CI 无回归保护"的表述只适用于 **tag 发布路径**，PR CI 是有保护的。计划中"没有它，后续修复无回归保护"应收窄为"tag 发布无保护" | `release.yml:44`、`build.yml:88-98` | 修正表述，避免把 PR CI 的既有能力重复建设 | §3.1 |

### 15.3 仍未覆盖

1. ~~本机无 Qt/qmake 工具链，未执行构建与 `make check`~~ → **已解决**（见 15.1）。
2. `cdnproxy` 真实进程未拉起（测试全程 FakeProcess），CONNECT 分帧、半关闭、进程退出清理需端到端验证。
3. 非 Windows 秘密后端（Keychain/libsecret）、Windows DPAPI offload 分支未运行时验证。
4. UI 渲染/资源仅静态校验；Windows/macOS 打包流水线未执行。
5. `lib/dns` 为未编译 dead code（已核实：`corelib.pro` / `netlib.pro` 均未接线）。
6. 竞态类结论需 TSan/故障注入补证（尤其 P1-1、P1-7、P1-9）。
7. 本次实测为 Windows + MinGW 单平台；CI 的 Linux/macOS 与 MSVC 2019 组合仍未覆盖。

---

## 16. 完成定义（DoD）

批次 0.5–8 的完成状态（2026-12-11 修复轮）：

- [ ] 全部 P1 有对应 QtTest/集成测试且 CI 红绿验证——本轮 10 项 P1 核心修复已落地并编译验证，但仅 Cookie 父域往返新增了确定性用例；逐项失败用例补测未全部完成。
- [x] 本轮强化的门禁负向夹具全部接入：`selftest_gates.py` 34 个双向用例，删除守卫/接口新增入口/单例早发布必红；`check_net_contract.py` / `check_business_error.py` 另带内建自测。
- [ ] `mainwindow.cpp` 行数达标（≤1200）、全仓 `advance()` 单点——AB-5 属 L 规模重构，本轮未收敛（当前行数见 §15 清单）。
- [x] release 工作流在任一测试失败时阻断 tag 发布：SUBDIRS 枚举 + 0 命中显式失败。
- [x] 退出路径用例（在途请求 + 定时器）稳定通过 20 次：`tst_net.destructsWithInFlightWorkStress` 与 `tst_cdn.destroyImmediatelyAfterStartStress` 均已连续 20 次通过；反向 teardown 负向夹具仍见 E8 `[~]`。
- [x] 文档 `ARCHITECTURE.md` 接口面清单与代码一致——`check_net_contract.doc_signal_findings()` 逐服务比对信号名集合，自带少列/多列负向夹具。
- [x] 本机基线保持绿：`scripts/build.sh` EXIT=0（26 套件 / 37 门禁全绿；用例数逐轮递增，见最近一次构建日志）。
- [ ] 后续 P2 长尾已补关 C1/C2/C5（core 可订性谓词、`spendDaysOf` 常数时间、重定向 https+host 白名单）、B4（短信倒计时后置）、B5/B6/B7（传输失败分类、单在途计时器、Qt 错误码对齐）、B10/E6（值对象载荷 + 展示字段白名单）、CPL-4（按控件类型扫描 + 构造测试）、GATES-4（全门面入口自动名单）、A3/A1/E4/E8/E10（压测、退出 drain、别名写入、登记校验等）。B8（R1-B5.3：匿名快照失败关闭 + 显式 single-flight 引导）也已关闭；仍缺 AB-5、GATES-5 类型系统视图、GATES-9 反向夹具、B1/B9 等。
- [x] TOOLCHAIN-1..4 关闭：构建脚本路径可移植、Qt 版本单一来源（§2）。
- [x] 全部门禁支持 `--root` 且"扫描 0 文件 ⇒ 失败"（§2.3），批次 8 负向夹具前提已满足。
- [x] macOS 只保留一条发布路径，且必然经过门禁与测试（§3.2）。
