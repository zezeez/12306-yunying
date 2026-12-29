# 评审 R1 修复任务清单

> 配套文档：`docs/REVIEW_R1_PLAN.md`（批次划分、根因与总体验收）
> 生成日期：2026-12-11 ｜ 代码基线：`c9d939b`
> 用途：把 10 项 P1、40 项 P2（39 + 1 项评审席补充）、10 项 P3 拆成可勾选、可验收的任务卡。
> 规模标记：S ≤ 0.5 人日，M ≈ 1–2 人日，L > 2 人日。
> 状态标记：`[ ]` 未开始 / `[~]` 进行中 / `[x]` 完成。

---

## 0. 总览

| 类别 | 数量 | 涉及批次 |
|------|------|----------|
| P1 | 10 | 1–7 |
| P2 | 40 | 2、4–9 |
| P3 | 10 | 7–9 |
| TOOLCHAIN 工具链补充 | 4（另含 3 项实测新增门禁基础设施） | 0.5 |
| 合计 | 65 | — |

### 0.1 批次与出口标准

| 批次 | 内容 | 出口标准 |
|------|------|----------|
| 0 基线 | ~~在 CI 跑一次全量 `make check` + `run_gates.py`，记录失败基线~~ **✅ 2026-12-11 已在本机完成** | 26 套件 / 553 用例 / 35 门禁全绿，`scripts/build.sh` EXIT=0（实测数据见 §0.3） |
| **0.5 工具链与门禁基建** | TOOLCHAIN-1..4 + 门禁 `--root` 契约统一 + macOS 发布路径收敛 | `build.sh` 零配置可跑；门禁全部支持 `--root` 且空目录必红；macOS 只留一条发布路径 |
| 1 发布门禁 | P1-10 + GATES-8 | 任一测试失败可阻断 tag 发布；Linux/macOS 均验证 |
| 2 轮次收口 | P1-1/2/3 + AB-5 | 停止后注入迟到回包不产生提交；抓票中双击不改选择；`advance()` 单点 |
| 3 登录状态机 | P1-5 + B2/B3/B4 | 扫码页切密码页可登录；探测三态；无静默拒绝 |
| 4 身份模型 | P1-6 | 同名乘客按证件绑定；数量不一致整体报错 |
| 5 会话传输 | P1-8/7 + B1/B7/B8 | Cookie 往返保真；MidTrain 回包不错配；错误分类用枚举 |
| 6 进程生命周期 | P1-9 + A1/A6 + GATES-9 | 代理重启由 finished 驱动；退出不丢秘密；退出用例进 CI |
| 7 UI 复位 | P1-4 + D1/D2/D3 + P3 清理 | 确认标志可复位；三条 UI 状态一致 |
| 8 门禁强化 | E1–E16 + CPL | 每道门禁有负向夹具；0 文件扫描必红 |
| 9 更新链 | A2/A4 + P3 更新链项 | `UPDATE_CHECK_ENABLED=1` 后无 UAF/包损坏 |

> **顺序说明（2026-12-11 复核调整）**
> 原计划把"轮次收口"排第 1、"发布门禁"排第 2，自相矛盾：批次 1 要改 7 个文件、动核心状态机，
> 却排在回归保护之前。已调整为 **0.5 → 1（门禁）→ 2（状态机）**。
> 另：批次 0.5 是批次 8 的**硬前置**——负向夹具依赖门禁支持 `--root` 指向临时目录，
> 实测当前 `run_gates.py` 不转发 `--root`、4 个门禁硬编码 root，故批次 8 在 0.5 完成前无法开工。

### 0.1.1 执行状态（2026-12-11 修复轮）

> 状态口径：✅ 完成（代码层）/ 🟡 部分完成（核心修复已落地，验收用例或长尾未闭合）/ ⏸ 跳过。
> 批次级汇总与下方任务卡勾选状态一致；真实 CI / tag 发布未在本机执行，相关验收项保留为未勾选。

| 批次 | 状态 | 本轮交付 |
|------|------|----------|
| 0.5 工具链与门禁基建 | 🟡 部分完成（代码层主体完成；TC-3/TC-6 验收未闭合） | TC-1/2/5 关闭；`build.sh` 路径探测+POSIX 归一化；`run_gates.py --root` 转发；4 门禁支持 root；全门禁空目录必红；Qt 版本单一来源；macOS 发布路径收敛 |
| 1 发布门禁 | 🟡 部分完成（代码层完成，CI 红绿未验证） | P1-10：release.yml 改用 SUBDIRS 枚举无后缀测试、0 命中显式失败 |
| 2 轮次收口 | 🟡 部分完成（核心） | P1-1 roundStopper 接线 + 代次过滤闭合（epoch 指令校验/确定性用例未做）；P1-2 `isGrabbing()`；P1-3 选择入口冻结；确认标志收敛为 ConfirmationState；AB-5 未收敛 |
| 3 登录状态机 | 🟡 部分完成 | P1-5 ExitQr 显式边 + 拒绝事实信号 + busy 兜底复位；B4 关闭（状态机守卫 + 接受后才倒计时）；B2/B3（三态/confSerial）未做 |
| 4 身份模型 | 🟡 部分完成 | P1-6 选择 key 保留票种、按 name+type 精确匹配 + 歧义拒绝；C1（不可订车次 core 谓词）、C2（spendDaysOf 常数时间）已关闭 |
| 5 会话传输 | 🟡 部分完成 | P1-8 Cookie 父域往返保真 + 新用例；P1-7 MidTrain 按值捕获+代次+单飞；B5（TransportFailed）、B6（单在途计时器）、B7（Qt 错误码）、B8（匿名快照失败关闭 + 显式引导）、C5（重定向白名单）已关闭；B1 未做 |
| 6 进程生命周期 | 🟡 部分完成 | P1-9 CDN 事件驱动重启 + generation 防迟到；P3-1/2/7/10（单例发布、setValue 落盘、SM4 全填充、SecretStore 并发/drain）已关闭；P3 10 项全部关闭（含 P3-3/4 进度框父窗与取消退出清理、P3-5/6 下载关闭顺序与落地失败终态）；中间站通知值对象局部遮蔽回归已修（非 P3-6）；A1/A3 关闭；A5/GATES-9 负向夹具未做 |
| 7 UI 状态复位 | 🟡 部分完成 | P1-4 确认回调全路径结算；D1/D2/D3 三处 UI 代码复位；P3-8（接口面清单门禁）/P3-9（业务错误门禁）关闭；D 组用例已补但 UI 状态覆盖面仍有长尾 |
| 8 门禁强化 | 🟡 部分完成 | E1/2/3/4/5/6/9/10/11/12/13/14/15 关闭；E8 部分（析构压测已补、反向夹具未补）；E7 部分（真实 CI/tag 日志未验证）；E16 未做；`selftest_gates.py` 39 个双向夹具 |
| 9 更新链 | 🟡 P3 清理已关闭，开关仍按计划关闭 | `UPDATE_CHECK_ENABLED=0` 保持不变；P3-3/4/5/6 的代码与验收已落地，但真实自动更新流程未在线上开关打开时跑过 |

> 未纳入本轮：AB-5 的 mainwindow 行数收敛（L 规模架构重构）、GATES-5 类型系统只读视图、
> GATES-9 反向 teardown 负向夹具。P3-8 文档同步已关闭。
> 已补关：CPL-4（按控件类型扫描）、GATES-4（四组门面入口名单从契约接口自动提取）、
> GATES-5 别名写入检测、GATES-9 退出路径压测。未闭环项仍以 `[~]`/`[ ]` 明确标注。

### 0.2 建议提交粒度

- 每个任务卡至少一个独立提交；P1 任务卡先提交「失败用例」，再提交实现。
- 提交信息格式：`fix(<域>): <任务ID> <一句话>`，例如 `fix(query): P1-1 停止时推进轮次并拒绝过期提交`。
- 同一提交不要混入门禁调整与业务修复，便于二分。

### 0.3 实测基线（2026-12-11，批次 0 交付物）

工具链：Qt 6.12.1 + MinGW 15.1.0 64-bit（`C:\Qt\6.12.1\mingw_64`、`C:\Qt\Tools\mingw1510_64`）。

```
QT_DIR=/c/Qt/6.12.1/mingw_64 MINGW_DIR=/c/Qt/Tools/mingw1510_64 scripts/build.sh
→ EXIT=0
```

| 环节 | 结果 |
|------|------|
| 构建 | corelib / netlib / cdnproxy / app / tests 全部通过，0 error / 0 warning |
| 单元测试 | 26 套件 / 553 用例，**全部 0 failed** |
| 静态门禁 | **35/35 通过** |
| 现状清单 | `PROJECT_STATUS.md` 与代码一致 |

修复的唯一存量问题：`tests/core/config/tst_config.cpp:107` 未使用参数 `key`
在 GCC 15 下触发 `-Wunused-parameter`（GCC 13 不报），已加 `Q_UNUSED(key)`。

**影响**：§5.1 的「有工具链时再跑 `make check`」现在在本机即可执行；
P1 的验收用例应优先在本地跑红→绿，再进 CI。

---

## 1. P1 任务卡（10 项）

### [~] P1-1 停止抢票不使在途查询轮次失效

- **批次** 1 ｜ **规模** L ｜ **依赖** 无 ｜ **报告位置** `grabcontroller.cpp:331`、`querypresenter.cpp:96`
- **现状**：`exitGrabMode()` 只 `post(stopTicketFlows())` + 停本地定时器；不推进 `QuerySessionController` 代次、不 `cancel`。`stopAll()` 把流程 reset 成 Idle，`isBusy()=false`；迟到回包 generation 相等，`wantTicket` 已冻结 → 仍提交订单/候补。
- **步骤**：
  1. 在 `QuerySessionController` 上确立唯一轮次所有权：`beginRound(RoundKind)` / `stopRound(reason)` / `settle(epoch)`；抓票流程通过注入回调调用它。
  2. `GrabController::stop()`、`exitGrabMode()`、`flowTerminated`、`orderSucceeded`、`sessionExpired`、维护窗口统一走 `stopRound()`（内部 `advance + cancel`）。
  3. `submitFromQuery` / `candidateEntry` 指令携带 `epoch`；`orderflowimpl` 在 `isBusy()` 预筛之后校验 `epoch == currentEpoch`，不匹配丢弃并记日志。
  4. 网络线程 `QueryTicket` 的 `cancel` 必须 abort 在途 reply（复用 `RequestHandle`）。
  5. 删除/收编 `mainwindow.cpp:1214` 的第二个停止入口语义。
- **涉及**：`grabcontroller.cpp/.h`、`querysessioncontroller.cpp/.h`、`querypresenter.cpp`、`orderflowimpl.cpp/.h`、`queryticket.cpp`、`mainwindow.cpp`
- **验收**：
  - [ ] 用例：第 N 轮在途 → 停止 → 注入第 N 轮回包 → `submitFromQuery`/`candidateEntry` 调用数为 0
  - [ ] 用例：Submitting 前停止，不产生新的下单指令
  - [ ] `advance()` 全仓单点；`isBusy()` 只出现在预筛分支
  - [ ] 门禁升级后的 `check_query_generation.py` 对「指令缺 epoch」报红
- **风险**：`settle()` 与 `stopRound()` 的时序；需保证正常终态不误判为停止（用 reason 区分）。

### [~] P1-2 定时排队期手动查询按抓票语义下单

- **批次** 1 ｜ **规模** M ｜ **依赖** P1-1 的 `RoundKind` ｜ **位置** `mainwindow.cpp:1146,1153-1159`
- **现状**：`isActive()`（含 Pending/WaitingLogin）决定 `grabMode/wantTicket`，Pending 期间 F5 可查，回包可直接下单。
- **步骤**：
  1. `grabMode` / `wantTicket` 仅由 `isGrabbing()` 驱动；Pending/WaitingLogin 按普通查询处理（`wantTicket=false`）。
  2. `pendingStateChanged` 迁移时同步 `setFlowBusy/setFlowActive`；排队期禁用主动查询或明确降级为「只看余票」。
  3. 进入 Grabbing 前重新校验乘车人/车次/席别非空，为空则报错退出，不投递空快照。
- **涉及**：`mainwindow.cpp`、`grabcontroller.cpp/.h`、`querypanel.cpp`
- **验收**：
  - [ ] 用例：Pending + `canBooking>0` 回包 → 不下单
  - [ ] 用例：排队期清空选择到点 → 拒绝进入 Grabbing 并提示
  - [ ] 手工：07:30 定时 + F5，不产生订单

### [~] P1-3 抓票中双击仍可改选择

- **批次** 1 ｜ **规模** S ｜ **依赖** 无 ｜ **位置** `traintablecontroller.cpp:113-118,174-181`
- **现状**：`setFlowActive` 只禁用备注按钮/右键菜单；双击 lambda 无 `m_flowActive` 检查。分析用实时选择，下单用冻结快照。
- **步骤**：
  1. 双击、键盘切换、备注按钮、右键菜单统一加 `if (m_flowActive) return;`。
  2. 抓票轮次的 `AnalysisRequest` 改用 `publishSelectionSnapshot()` 的同一份快照，而非回读 SelectionModel。
  3. 冻结时给轻量提示，避免用户误以为控件失效。
- **涉及**：`traintablecontroller.cpp/.h`、`mainwindow.cpp`、`grabcontroller.cpp`
- **验收**：
  - [ ] 用例：`setFlowActive(true)` 后双击，SelectionModel 不变
  - [ ] 用例：抓票轮次 `AnalysisRequest` 与发布快照逐字段相等
  - [ ] 手工：抓票中双击取消唯一车次，抢票不空转

### [~] P1-4 确认标志永不复位

- **批次** 7 ｜ **规模** S ｜ **依赖** P1-1（复位入口复用 `stopRound`） ｜ **位置** `grabcontroller.cpp:106,143-150`、`mainwindow.cpp:1371`
- **现状**：`showInlineError` / `hideInlinePrompt` 置空回调但不 `cb(false)`；`m_startConfirmationPending` 只在确认回调复位 → 本次运行「开始抢票」永久失效。
- **步骤**：
  1. 所有覆盖/隐藏确认条的路径必须以 `cb(false)` 结算。
  2. `GrabController::stop()/canceled` 同步复位控制器标志。
  3. 布尔收敛为 `ConfirmationState{Pending,Accepted,Rejected}`。
- **涉及**：`mainwindow.cpp`、`grabcontroller.cpp/.h`
- **验收**：
  - [ ] 用例：确认条挂起 → 查询失败 → 再次 `start()` 正常弹确认
  - [ ] 用例：`stop()` 后标志为 false

### [~] P1-5 扫码暂停后密码/短信入口永久拒绝

- **批次** 3 ｜ **规模** M ｜ **依赖** 无 ｜ **位置** `login_fsm.cpp:263,305`、`loginclient.cpp:289`
- **现状**：入口只挂 4 个状态；`CancelQrPoll` 在 `PollingQr` 自环；Rejected 只写 LogBus 不发信号 → 按钮永久「登录中…」，`canBeginConf()` 连带封死抢票探测。
- **步骤**：
  1. 新增 `ExitQr`：离开扫码页 `PollingQr → Idle`，作废 `m_qrPollSerial`。
  2. 或入口被拒时先落 Idle 再重试（二选一，用 FSM 测试固化）。
  3. 入口拒绝必须发 `loginFlowRejected(reason)` 事实。
  4. `LoginDialog` 消费状态变化，兜底复位 busy 并提示。
- **涉及**：`login_fsm.cpp/.h`、`loginclient.cpp`、`logindialog.cpp`、`grabcontroller.cpp`
- **验收**：
  - [ ] 用例：`PollingQr → pauseQrPolling → BeginPassword` 成功
  - [ ] 用例：拒绝产生事实，busy 下一拍复位
  - [ ] 手工：扫码切密码立即登录不卡死

### [x] P1-6 乘车人按姓名匹配

- **批次** 4 ｜ **规模** M ｜ **依赖** 无 ｜ **位置** `submit_formatter.cpp:48-57`、`passengerdialog.cpp:113-118`、`queryticket.cpp:406`
- **现状**：选择集只存姓名，`split('(').first()` 丢票种；提交按姓名取第一条，同名错绑/漏人；候补路径同款。
- **步骤**：
  1. 选择集改稳定身份 `(passIdTypeCode, passIdNo)` 或服务端乘客 id；显示名/票种仅用于 UI。
  2. 提交前按身份反查，校验「选择数 == 匹配数 == 提交串条数」，不一致整体报错。
  3. 候补路径 `candidateflowcontroller_requests.cpp:139` 同步修改。
  4. 表格/刷新不再按同名全选。
- **涉及**：`selection` 模型、`submit_formatter.cpp`、`passengerdialog.cpp`、`queryticket.cpp`、`candidateflowcontroller_requests.cpp`
- **验收**：
  - [ ] 用例：「张三(成人)/张三(学生)」只提交被选中者，证件号正确
  - [x] 用例：匹配数不足时提交失败且有明确错误（`AnalysisResult::failure/ok()` 唯一结论出口，`buildFlowCommands` 只在 `ok()` 时出草稿）
  - [ ] 门禁：禁止 `passName` 作为 map key / 查找条件

### [~] P1-7 MidTrainQuery 无请求身份

- **批次** 5 ｜ **规模** M ｜ **依赖** 无 ｜ **位置** `midstation.cpp:105,124,207,218`
- **现状**：无 token/代次/in-flight；5s 定时器每拍改共享 `m_currentTrain`；回包按新值解释 → 站序错乱、丢站表、`m_complete` 提前。
- **步骤**：
  1. 仿 `TicketQueryContext`：每轮带 token 的 context，回调按值捕获并校验。
  2. 每类请求单飞；上一拍未回包则跳过本拍。
  3. `start()/reset()` 递增代次并 abort 在途。
- **涉及**：`midstation.cpp/.h`
- **验收**：
  - [ ] 用例：6s 延迟回包 + 两次 tick，旧回包被丢弃
  - [ ] 用例：`reset()` 后旧回包不推进 `m_complete`

### [~] P1-8 Cookie 父域往返丢失

- **批次** 5 ｜ **规模** S ｜ **依赖** 无 ｜ **位置** `cookieapi.cpp:67-81,129-141`
- **现状**：落盘剥前导点、清空 Cookie 自身 Domain；加载只 `setDomain(分组行)`，不 normalize → `.12306.cn` 重启退化为 host-only。
- **步骤**：
  1. 落盘保留原始 domain，或额外记录 host-only 标记。
  2. 加载时对带 Domain 属性的 Cookie 重新归一化。
  3. 补 `.12306.cn` save/load 往返用例，修正现有固化期望。
- **涉及**：`cookieapi.cpp/.h`、`tests/net/net`（或对应套件）
- **验收**：
  - [x] 用例：`.12306.cn` 往返后 `cookiesForUrl("kyfw.12306.cn")` 命中
  - [x] 用例：host-only 往返后仍 host-only
  - [ ] 旧格式文件可无损加载

### [~] P1-9 CDN 重启不等旧进程退出

- **批次** 6 ｜ **规模** M ｜ **依赖** 无 ｜ **位置** `cdnproxy.cpp:215-248`
- **现状**：`terminate()` + 1.5s `kill()`；Windows 下 GUI 子系统助手对 `terminate()` 无响应，旧进程占端口，新助手 listen 失败，runtime 置 false 只留日志。
- **步骤**：
  1. `stop()` 后记录 `pendingConfig`，旧进程 `finished` 回调里再应用（带 generation 防迟到）。
  2. Windows 直接 `kill()`，或给助手加控制通道。
  3. 启动失败上抛 UI，不静默直连。
- **涉及**：`cdnproxy.cpp/.h`、`cdnsettingscontroller.cpp`、`cdnproxy/main.cpp`
- **验收**：
  - [ ] FakeProcess 用例：旧进程未 finished 前不启动新进程
  - [ ] 用例：finished 后按最新 generation 只启动一次
  - [ ] Windows 端到端：切换节点/开关 10 次，端口始终由新助手接管
  - [ ] 启动失败时 UI 显示错误

### [~] P1-10 release 测试零执行

- **批次** 2 ｜ **规模** S ｜ **依赖** 无 ｜ **位置** `.github/workflows/release.yml:58`
- **现状**：`find tests -name 'tst_*.exe'` 在 Linux 命中 0 个 → 循环 0 次 → `failed=0`；`make -j2` 只编译；`build.yml` 的 `make check` 不在 `needs`。
- **步骤**：
  1. 改用 `make check` / `nmake check`，或按 `tests.pro` SUBDIRS 枚举无后缀 `tst_*`。
  2. 「可执行文件数为 0」显式 `exit 1`。
  3. `release-macos-arm64.yml` 增加同款 verify，或合并 `needs` 链。
- **涉及**：`.github/workflows/release.yml`、`.github/workflows/release-macos-arm64.yml`
- **验收**：
  - [ ] 故意让一个测试失败，release 必须红
  - [x] 日志打印发现的测试数且 > 0
  - [ ] macOS tag 发布同样跑门禁

---

## 2. P2 任务卡（40 项）

### A. 多线程 / 进程与退出生命周期（6）

#### [~] P2-A1 凭据锁只由 GUI 事件循环释放

- **批次** 6 ｜ **规模** M ｜ **位置** `src/app/platform/secret_store.cpp:62,71,87`
- **问题**：`busyMutex` 唯一释放点是 `QFutureWatcher::finished`（postEvent）；`a.exec()` 返回后不再转事件循环 → 锁永久占用，`commitNow()` 所有 secret `writesToDisk=false`，磁盘留旧密码。
- **改法**：`TaskGuard` RAII 把 unlock 绑定到 worker lambda 结束（不经事件循环）+ 在途计数；`main()` 在 `commitNow()` 前调 `SecretStore::waitForPending()` 同步 drain。
- **验收**：
  - [x] 门禁：`check_shutdown_and_commit.py` 校验 TaskGuard 析构 unlock、禁止 postEvent 释放、main 中 drain 先于 commit。
  - [x] 用例：`tst_secret.repeatedProtectNeverLeavesGuardLocked`（连续 30 次 protect 不泄漏守卫 + drain 后立即返回 + 往返一致）。
  - [ ] 用例：退出时存在在飞凭据任务（非 DPAPI 后端）磁盘写入新值 + 退出耗时 < 2s——Windows 本机 DPAPI 同步路径不触发 offload，非 Windows 阻塞后端场景无法在本机实测。

#### [x] P2-A2 更新进度框 `closeEvent` 内同步 delete（UAF）

- **批次** 9 ｜ **规模** S ｜ **位置** `src/app/services/upgrademanager.cpp:161,663-665`
- **问题**：标题栏 X → `modal closeEvent` → emit canceled → 直连 `cancelUpgrade` → `upgradeFinished()` → `delete updatePd`；返回后继续在已释放 `this` 上 `isModal()`。当前被 `UPDATE_CHECK_ENABLED=0` 关死，启用即 P1。
- **改法**：canceled 改 `Qt::QueuedConnection`，删除发生在事件循环下一轮，`closeEvent` 已安全返回。
- **验收**：
  - [x] `check_shutdown_and_commit.py` 锁定 canceled 连接必须 `QueuedConnection`；负向夹具「改回直连必红」。
  - [ ] 真实 ASan / 关闭后回调只执行一次：本机未跑 ASan，且 `UPDATE_CHECK_ENABLED=0`，留待打开开关后的集成验证。

#### [x] P2-A3 CDN 测试节点回调跨线程 TOCTOU UAF

- **批次** 6 ｜ **规模** M ｜ **位置** `src/app/controllers/cdnsettingscontroller.cpp:59-65`、`src/net/cdn/cdnprobe.cpp:147`
- **问题**：done 闭包在网络线程执行；`QPointer` 判空与 `invokeMethod→postEvent` 解引用非原子，退出期可 UAF（仅退出窗口、需抢占，置信度中）。
- **改法**：沿用 P1 已落地的 `QPointer` 双重判空 + `invokeMethod` 回投 + 析构期取消；本轮把抢占窗口固化为确定性压测用例。
- **验收**：
  - [x] 用例：`tst_cdn.destroyImmediatelyAfterStartStress` 连续 20 次「start → 立即析构 → 触发迟到 done」，零派发、零 UAF
  - [x] 门禁：`check_cdn_callback_lifetime.py` 覆盖此路径（`QPointer` 双重判空 + 回投 + 析构取消）

#### [ ] P2-A4 下载只跟踪首跳 reply

- **批次** 9 ｜ **规模** M ｜ **位置** `src/net/support/supportclient_update.cpp:113`、`src/net/transport/redirect_replayer.cpp:33`
- **问题**：302 后进度与取消失效；跨轮共享 `m_downloadPath` 可让旧 hop 写坏安装包并误报完成。启用更新后为数据损坏级。
- **改法**：handle 随重定向链传递；回调校验轮次 token；临时文件按轮次命名。
- **验收**：
  - [ ] 用例：302 链中途取消，目标文件不被写坏
  - [ ] 用例：旧轮次迟到回调不覆盖新轮次进度

#### [ ] P2-A5 CDN 同步 `waitForConnected`

- **批次** 6 ｜ **规模** M ｜ **位置** `cdnproxy/main.cpp:136`（`kMaxAddresses=64`）
- **问题**：单个 CONNECT 最坏阻塞 2s×节点数，期间该代理所有隧道读写/断连/新接入排队；节点后续变黑洞即触发。
- **改法**：全异步 connect + 总时长预算；超时回 504 而非阻塞。
- **验收**：
  - [ ] 用例：黑洞节点下其它隧道延迟不受影响
  - [ ] 用例：总预算到达后统一失败

#### [x] P2-A6 OrderFlowService 入口无运行时线程守卫

- **批次** 6 ｜ **规模** S ｜ **位置** `include/net/orderflow/orderflowimpl.h:26`（`src/net/orderflow` 无 `requireNetworkThread`）
- **问题**：线程约束只在注释与契约里；登录/支付/查询/经停都有守卫。当前调用点都正确 post，属防线缺失。
- **改法**：门面每个入口加 `requireNetworkThread`；纳入 GATES-4 自动名单。
- **验收**：
  - [x] 门面自带 `requireNetworkThread` 守卫，7 个状态修改入口逐一调用；跨线程时 `Q_ASSERT_X` + 日志拒绝。
  - [x] `check_net_thread_guard.py` 从 `IOrderFlowService` 自动提取入口名单，新增命令无守卫即报红；另锁 `Q_ASSERT_X` 不得删除，负向夹具「删断言必红」。
  - [ ] 真实 GUI 线程直调的断言负路径未注入：release 构建下 `Q_ASSERT_X` 被 Qt 禁用，无法在同进程断言；由静态锁保证守护代码存在。

### B. 回包关联 / 会话 / 状态语义（10）

#### [ ] P2-B1 `infoMessage` 无代次且混装旁路通知

- **批次** 5 ｜ **规模** M ｜ **位置** `include/net/contracts/iqueryservice.h:94`、`mainwindow.cpp:520`、`queryticket.cpp:429`
- **问题**：乘车人刷新 `notify_for_gat` 与查询失败共用信号，界面无条件 `settle()+清忙`；`QueryTicket` 仍 InFlight，再查 claim 失败静默返回 0。
- **改法**：终态事实带 generation；旁路通知拆独立信号；claim 失败给提示与取消入口。
- **验收**：
  - [ ] 用例：乘车人刷新后查询仍可继续
  - [ ] 用例：claim 失败有可见提示

#### [ ] P2-B2 `loginConfProbed(bool)` 三态丢失

- **批次** 3 ｜ **规模** S ｜ **位置** `loginclient.cpp:623`、`grabcontroller.cpp:195`、`sessionflow.cpp:42`
- **问题**：未登录/请求失败/空包压成一个 bool；弱网超时会把有效 cookie 用户拉去登录并停抢票；无 requestId，启动自检与抢票探测混淆。
- **改法**：三态结果 + requestId；未知态不跳登录页、不停止抢票。
- **验收**：
  - [ ] 用例：超时返回 Unknown，不触发登录页
  - [ ] 用例：启动自检迟到回包不终结抢票探测

#### [ ] P2-B3 登录 conf 回包缺轮次关联

- **批次** 3 ｜ **规模** S ｜ **位置** `loginclient.cpp:625`、`login_fsm.cpp:275`
- **问题**：`BeginQr` 可从 `ProbingConf` 抢占且不作废旧请求，迟到旧探测失败回包会终结刚扫码成功的回合（置信度中）。
- **改法**：`confSerial`；抢占/`beginRound` 时作废；回包校验 serial。
- **验收**：
  - [ ] 用例：ProbingConf → BeginQr → 旧失败回包，扫码回合不被终结

#### [x] P2-B4 `sendSmsRequest` 非 WaitingSms 静默丢弃

- **批次** 3 ｜ **规模** S ｜ **位置** `src/net/login/loginclient.cpp`、`src/app/views/dialogs/logindialog.cpp`
- **问题**：界面先起 60s 倒计时再投递；失败后点「获取验证码」显示已发送但无短信、无日志、无回执。
- **改法**：`LoginClient::advance()` 返回是否被接受，`sendSmsRequest()` 只在接受后发 `smsRequestAccepted()`；`LoginDialog::smsRefreshLimit()` 只投递命令并禁用按钮，收到接受事实才调用 `startSmsCountdown()`；拒绝时恢复按钮且不启动倒计时。
- **验收**：
  - [x] 用例：`tst_loginfsm.canSendSmsOnlyInWaitingSms`——`canSendSms()` 只在 WaitingSms 为真，其余态 dispatch 返回 Rejected，保证拒绝事实 `loginFlowRejected` 可发。
  - [x] 门禁：`check_login_flow.py` 校验契约含 `smsRequestAccepted()`、`sendSmsRequest()` 只在该事实后发倒计时、`smsRefreshLimit()` 函数体不得出现 `smsCountdownTimer->start()`，并含"倒计时提前启动"坏样本自测。

#### [x] P2-B5 收银台传输失败并入 NoPage

- **批次** 5 ｜ **规模** S ｜ **位置** `src/core/payflow/payflow.cpp:48`、`src/net/pay/payclient.cpp:482`
- **问题**：超时/断连被当成「这轮没有收银台」，静默回 `PayIdle`，无失败终态。
- **改法**：区分 `TransportFailed`，走 `fail` 并保留底层错误。
- **验收**：
  - [x] 用例：注入超时，界面收到失败而非静默

#### [x] P2-B6 候补重试双计时器

- **批次** 5 ｜ **规模** S ｜ **位置** `src/net/orderflow/flowcontroller.cpp:50`、`src/core/orderflow/flow_strategy.cpp:42`
- **问题**：`data.isEmpty()` / `status==-1` 只 `scheduleRetry` 不停 `m_pollTimer`，两套表成对消耗预算、请求量翻倍。
- **改法**：失败分流 `classifyCheckFailure()` 在重试/终态前统一 `stopPollTimer()`；`FlowStrategy::scheduleRetry()` 每次重建重试表并撤销上一张，保证同阶段单在途。
- **验收**：
  - [x] 用例：`tst_orderflow.retrySchedulingKeepsSingleInFlightTimer`——重复排期只留最后一张重试表，停轮询后只剩重试在途（48 passed）。
  - [x] 门禁：`check_flow_strategy.py` 锁定 `classifyCheckFailure()` 中 `stopPollTimer()` 必须先于 `scheduleRetry()`，并含坏/好双向自测。

#### [x] P2-B7 传输错误魔数与 Qt 枚举不符

- **批次** 5 ｜ **规模** S ｜ **位置** `src/core/protocol/http_reply.cpp:5`、`tests/net/net/tst_net.cpp:166`
- **问题**：1/3/4 被判可重试，而 1 实为 `ConnectionRefusedError`；`RemoteHostClosed(2)`/`TemporaryNetworkFailure(7)` 等被判 Fatal；Wi-Fi 切换直接终止抢票；测试把 1/2 语义写反。
- **改法**：改用 `QNetworkReply::NetworkError` 枚举常量；遍历补测。
- **验收**：
  - [x] 用例：2/7/8/99 均按可重试处理
  - [x] 用例：1 不再被误判为可重试

#### [x] P2-B8 匿名查询会话隔离失效（R1-B5.3）

- **批次** 5 ｜ **规模** M ｜ **位置** `cookieapi.cpp`、`networkadapter.cpp`、`httptransport.cpp`、`main.cpp`
- **问题**：记住登录用户在 Jar 中有 `tk/uamtk`，`captureAnonymousSession()` 永远拒绝，Session 请求静默回落登录 `JSESSIONID`。
- **改法**：Session 快照为空时失败关闭；组合根按 `anonymous_query` 显式 single-flight 引导（零 Cookie 访问 `LEFTTICKETINIT`，从原始 `Set-Cookie` 写内存快照），设置从关切到开再触发一次；刷新时拒绝登录值回显。
- **验收**：
  - [x] 用例：`anonymousBootstrapAfterRememberedLoginRestart` 引导零 Cookie、首发 Session 带 ANONNEW
  - [x] 用例：`anonymousBootstrapSkippedWhenDisabledOrSnapshotPresent` 关闭/已有快照/在途只发一次
  - [x] 用例：`anonymousBootstrapFailureFailsClosed` 500 后不回退 LOGIN9
  - [x] 用例：`sessionScopeWithoutAnonymousSnapshotFailsClosed` 无快照 Session 一条 Cookie 都不发
  - [x] 门禁：`check_query_cookie.py` 锁定无回退循环、引导 None/Page/Skip、首行双条件、组合根配置判断、refresh 拒绝登录值，8 个新增负向夹具全红

#### [ ] P2-B9 停止/查询语义在契约上不可区分

- **批次** 1 ｜ **规模** M ｜ **依赖** P1-1 ｜ **位置** 架构（ARCH-BOUNDARY-2）
- **问题**：查询终态、旁路通知、忙态预筛三套事实各自发散，与 P1-1/2/3 同源。
- **改法**：随 P1-1 一次性定义 `QueryRound` 事实集；契约文档同步。
- **验收**：
  - [ ] 契约中终止原因可枚举（Stopped/Succeeded/Failed/Expired）
  - [ ] 三条事实链不再共享「忙」含义

#### [x] P2-B10 契约门禁无法阻止 net 生成展示内容

- **批次** 8 ｜ **规模** M ｜ **位置** `scripts/check_net_contract.py:37`、`src/net/query/midstation.cpp:291`、`src/app/shell/mainwindow.cpp:580`
- **问题**：net 生成时间戳标题/资源图标路径、拼 `name(type)` 展示串，门禁仍 OK（契约注释允许字段，属载荷设计问题）。
- **改法**：`midStationNotificationReady` 改为 `net::MidStationNotice` 值对象 + 原始 `QUrl`；标题、HTML 正文、图标路径移到 MainWindow 侧构造；`MidStationQuery` 不再持有 app 文案回调。门禁用展示字段白名单守住契约。
- **验收**：
  - [x] 门禁：契约信号出现 title/icon/html/style/tooltip 等展示字段或资源字面量报红；`midStationNotificationReady` 必须携带 `net::MidStationNotice` + `QUrl`。
  - [x] 载荷改造：net 不再生成 `QTime::currentTime()` 标题与 `://img/train_icon.png`；正文由 `app::midStationMessage()` 在界面线程拼装。

### C. 身份与数据正确性（5）

#### [x] P2-C1 `ECONTROLLEDTRAINFLAG` 只在展示层过滤

- **批次** 4 ｜ **规模** S ｜ **位置** `src/core/selection/train_row.cpp:274`、`analysis_batch.cpp:18`
- **问题**：表格标「不可订」的车次，`analyze/analyzeCandidate` 仍会选中并生成提交串（跨轮勾选尤其危险）。
- **改法**：可订性收敛为 core 唯一谓词，分析与展示共用。
- **验收**：
  - [x] 用例：不可订车次即使被勾选也不生成提交串

#### [x] P2-C2 `spendDaysOf` 无上限循环

- **批次** 4 ｜ **规模** S ｜ **位置** `src/core/selection/train_row.cpp:61-76`
- **问题**：`"2147483647:00"` 可在 GUI 线程触发约 8900 万次循环，两段相加有 int 溢出 UB；解析不校验格式。
- **改法**：严格解析 + 常数时间计算；非法格式返回错误。
- **验收**：
  - [x] 用例：极端输入在 O(1) 内返回
  - [ ] 用例：溢出边界无 UB（UBSan）——本轮用 qint64 严格解析消除了该路径，但未跑 UBSan 验证。

#### [x] P2-C3 版本比较截断 `-rc`

- **批次** 9 ｜ **规模** S ｜ **位置** `src/core/update/update_manifest.cpp:85`
- **问题**：`0.4.0-rc9` 与 `0.4.0` 比较相等，同号 RC 旧清单重放可绕过降级保护。
- **改法**：主版本相同后按 rc 次级键比较——无 rc 的正式版 > 任何 rc，rc 序号按数字比较；`qint64` 解析防溢出，无法解析按 0（判低不判高）。
- **验收**：`tst_update_manifest.versionCompareKeepsRcSemantics`——`0.4.0 > 0.4.0-rc9`、`rc10 > rc9`、同 rc 相等、超长 rc 序号不误判为更新，且 `isNewerVersion` 同步生效。

#### [ ] P2-C4 更新标记写入失败只记日志

- **批次** 9 ｜ **规模** S ｜ **位置** `src/app/services/upgrademanager.cpp:615`、`src/core/update/update_install.cpp:240`
- **问题**：版本指针/pending 写失败仍启动新版本，回退保护被静默关闭。
- **改法**：落盘作为安装成功前置；临时文件 + 原子 rename。
- **验收**：
  - [ ] 用例：模拟写失败，不切换到新版本
  - [ ] 用例：崩溃点后不残留半写文件

#### [x] P2-C5 重定向重放不校验 scheme/host

- **批次** 5 ｜ **规模** S ｜ **位置** `src/core/protocol/http_reply.cpp:42`、`src/net/transport/redirect_replayer.cpp:29`
- **问题**：登录/下单 POST body（证件号、手机号）可被 302 送到任意主机甚至明文 http。
- **改法**：https-only + host 白名单；跨 host 丢弃 body 与自定义头。
- **验收**：
  - [x] 用例：跨 host 302 不重放 POST
  - [x] 用例：http 目标被拒绝

### D. UI 状态一致性（3）

#### [x] P2-D1 重启后自动刷新显示开启但定时器不启动

- **批次** 7 ｜ **规模** S ｜ **位置** `mainwindow.cpp:897`、`src/app/views/widgets/querypanel.cpp:442`
- **问题**：恢复路径被 `QSignalBlocker` 包住，只有 `autoRefreshChanged` 处理器启动定时器。
- **改法**：`setAutoRefresh()` 在 blocker 结束后显式 `emit autoRefreshChanged()`，恢复后定时器必启动。
- **验收**：
  - [x] 用例：`tst_widgets.autoRefreshRestorePublishesFactEvenWhileBlocked`（被阻断的恢复仍发一次事实，含开关/间隔）
  - [ ] 手工：重启后勾选状态与定时器一致（需真机观察，非自动化）

#### [x] P2-D2 紧凑模式「更多→显示票价」只翻转勾选

- **批次** 7 ｜ **规模** S ｜ **位置** `querypanel.cpp:182,237`
- **问题**：菜单 `setChecked` 不产生 `clicked`，`switchTicketShowType` 永不执行，状态与真实显示相反。
- **改法**：按钮/菜单 action 双向接 `toggled`（`querypanel.cpp:240-241`），`setChecked` 也会产生事实信号。
- **验收**：
  - [x] 用例：`tst_widgets.showPriceToggledSignalFollowsMenuAction`（toggled 翻转各触发一次 `showTypeToggled`）
  - [ ] 手工：菜单状态与表格列一致（需真机观察，非自动化）

#### [x] P2-D3 清空站点输入框后仍用旧配置

- **批次** 7 ｜ **规模** S ｜ **位置** `querypanel.cpp:494`、`mainwindow.cpp:1111`
- **问题**：空文本只清校验错误，不更新模型；`queryTicket` 以旧 `staFromCode` 发查询。
- **改法**：`onFromEdited/onToEdited` 空分支显式 `setStationCodes("", ...)`、清站名、清 `m_lastFromCode`、`emit selectionChanged()`。
- **验收**：
  - [x] 用例：`tst_widgets.clearingStationInputClearsBoundCode`（清空输入后模型 `staFromCode` 归零并发事实）
  - [ ] 手工：清空后查询被阻止且提示（提示由 MainWindow 处理，非本套件自动化范围）

### E. 门禁与测试防线（16）

> 每道门禁都必须配一个「故意写坏 → 必须红」的负向夹具，并纳入 `scripts/run_gates.py` 自测。

#### [x] P2-E1 GATES-2 `check_query_generation` 可被 `replace` 架空

- **批次** 8 ｜ **规模** M ｜ **位置** `scripts/check_query_generation.py:82`
- **问题**：`replace("++m_generation","",3)` 后只数 1 处合法自增，再抄 2 处裸自增仍绿。
- **改法**：结构化检查自增点/指令 epoch；0 命中失败。
- **验收**：[x] 负向夹具（新增裸自增）报红。

#### [x] P2-E2 GATES-3 `\b` 匹配不到下划线成员

- **批次** 8 ｜ **规模** S ｜ **位置** `scripts/check_flow_strategy.py:37`
- **问题**：`\b` 对 `_` 不算边界，`m_queryOrderTimer` 逃过检查。
- **改法**：用 `(?<![A-Za-z0-9_])` / `(?![A-Za-z0-9_])`。
- **验收**：[x] 负向夹具（真实成员写法）报红。

#### [x] P2-E3 GATES-4 `check_net_thread_guard` 只查包装函数

- **批次** 8 ｜ **规模** M ｜ **位置** `scripts/check_net_thread_guard.py:70`
- **问题**：PayClient/QueryTicket 删光入口守卫仍绿；名单硬编码，新入口不检查。
- **改法**：Login/Support/Pay/Query/OrderFlow 五组门面的入口清单统一从 `I*Service` 的 `virtual void` 命令声明自动提取，逐个检查实现函数体是否调用 `requireNetworkThread`；const 查询、原子占位/观察器不纳入。
- **验收**：
  - [x] 负向夹具：删除 `submitFromQuery`、`reportSessionLost`、`payclient.cpp` 与 `queryticket.cpp` 任一入口守卫均报红。
  - [x] 负向夹具：接口新增 `virtual void` 命令但无实现报红（证明新入口自动纳入）。
  - [x] `reportSessionLost()` 作为 `ILoginService` 公开入口补上统一线程守卫，消除名单自动化的唯一漏网项。

#### [x] P2-E4 GATES-5 `check_config_writes` 漏别名写入

- **批次** 8 ｜ **规模** M ｜ **位置** `scripts/check_config_writes.py:44`
- **问题**：`auto &uc = (*m_config).userConfig; uc.tourDate = d;` 可编译且检查为空。
- **改法**：门禁 `check_alias_writes()` 跨行把 `auto &` 别名绑定到配置子结构（getter/公开成员），再检出经别名的字段写入；类型系统只读视图未做。
- **验收**：[x] 负向夹具（别名写入）报红、非配置别名写入报绿（`selftest_gates.fx_config_alias_write`）。

#### [x] P2-E5 GATES-6 `check_cdn_lifetime_deep` 捕获/代次检查弱

- **批次** 8 ｜ **规模** M ｜ **位置** `scripts/check_cdn_lifetime_deep.py:78`
- **问题**：漏 `[=]`/跨行捕获；代次只数全文件出现次数；测试锁定只查函数名。
- **改法**：解析捕获列表与代次比较表达式。
- **验收**：[x] 负向夹具（`[=]` 裸捕获）报红。

#### [x] P2-E6 GATES-7 `check_net_contract` 空目录也 OK

- **批次** 8 ｜ **规模** M ｜ **位置** `scripts/check_net_contract.py:42`
- **问题**：只认固定 UI 动词与 `QVariantMap`；契约目录空时打印 OK。
- **改法**：空目录失败；禁止契约载荷出现 title/icon/html/style/tooltip 等展示字段与资源/颜色字面量；`midStationNotificationReady` 锁定为值对象 + `QUrl` 白名单签名。
- **验收**：
  - [x] 负向夹具：空目录报红。
  - [x] 负向夹具：把值对象签名改回 `QString title/message/icon/url` 报红；合法值对象载荷报绿（门禁内置 `selftest()`）。

#### [~] P2-E7 GATES-8 macOS 发布不跑门禁

- **批次** 2 ｜ **规模** S ｜ **位置** `release-macos-arm64.yml:5`
- **改法**：增加与 P1-10 同款 verify 前置，或合并 `needs`。
- **验收**：[ ] macOS tag 工作流日志包含门禁与测试结果。
- **状态**：🟡 已删除独立工作流，发布收敛到 `release.yml` 的 macos job（`needs: verify`）；真实 tag 日志未验证。

#### [~] P2-E8 GATES-9 缺「在途请求/定时器时析构」用例

- **批次** 6 ｜ **规模** M ｜ **位置** `tests/net/net/tst_net.cpp:514`
- **改法**：新增退出顺序用例，纳入 CI 必跑。
- **验收**：[~] 用例 `tst_net.destructsWithInFlightWorkStress` 连续 20 次构造→投在途工作→shutdown→析构，CI 必跑且稳定通过；「反向改坏 teardown 顺序会红」未单独构造负向用例（快照的 qFatal 负路径无法同进程断言）。

#### [x] P2-E9 GATES-10 套件数取自 `tests/**/*.pro`

- **批次** 8 ｜ **规模** S ｜ **位置** `scripts/project_status.py:65`
- **问题**：以文件系统为准而非 `tests.pro` SUBDIRS，漏接线仍算覆盖。
- **改法**：以 SUBDIRS 为准；对比实际 `.pro`，不一致失败。
- **验收**：[x] 负向夹具（移除 SUBDIRS 项但保留目录）报红。

#### [x] P2-E10 GATES-12 `run_gates.py` 不校验登记/不转发 `--root`

- **批次** 8 ｜ **规模** S ｜ **位置** `scripts/run_gates.py:67`
- **问题**：未登记门禁可静默不跑；不向子门禁转发 `--root`；0 文件扫描可假绿。
- **改法**：登记表 + `--root` 透传 + 0 文件失败；`unregistered_check_scripts()` 在开跑前检出新增未登记脚本。
- **验收**：[x] 删除登记项/新增脚本未登记均报红（`selftest_gates.fx_unregistered_gate`）。

#### [x] P2-E11 CPL-1 日志/脱敏门禁漏 printf 家族与 cdnproxy

- **批次** 8 ｜ **规模** S ｜ **位置** `scripts/check_redaction.py:44`、`check_log_sinks.py:36`
- **改法**：覆盖 `printf/fprintf/qDebug` 等；纳入 `cdnproxy/`。
- **验收**：[x] 负向夹具在 cdnproxy 中写敏感日志报红。

#### [x] P2-E12 CPL-2 `check_config_service` 只扫 views

- **批次** 8 ｜ **规模** S ｜ **位置** `scripts/check_config_service.py:135`
- **问题**：声称管 app 非组合根代码，实际只扫 views。
- **改法**：按声明覆盖 app 全部非组合根。
- **验收**：[x] 负向夹具（controllers 中直取 config）报红。

#### [x] P2-E13 CPL-3 `check_layers` 放行 QThread

- **批次** 8 ｜ **规模** S ｜ **位置** `scripts/check_layers.py:50,126`
- **问题**：core 可私起第三个线程而全绿。
- **改法**：禁止 core 直接实例化 `QThread`；亲和性正则覆盖。
- **验收**：[x] 负向夹具报红。

#### [x] P2-E14 CPL-4 `check_widget_ownership` 硬编码 3 个文件

- **批次** 8 ｜ **规模** M ｜ **位置** `scripts/check_widget_ownership.py:32`
- **问题**：新控件的值语义 `QLayout`/手动 `delete` 是盲区；`APP_WIDGET_TESTS` 不构造 `MultiAreaLabel/PaySettingsPage`。
- **改法**：`scan_all_views()` 按控件类型扫描 views/ 全部头文件/实现（头文件值语义布局成员 + 手动 delete 布局）；`testcase.pri` 纳入 customlabel/paysettingspage 源文件。
- **验收**：[x] 负向夹具（值语义成员/手动 delete）报红（`selftest_gates.fx_widget_ownership`）；[x] 两个控件有构造用例（`tst_widgets.multiAreaLabelConstructsAndOwnsLayout` / `paySettingsPageBuildsIntoLayout`）。
- **附带修复**：构造用例暴露 `MultiAreaLabel::setAreaSelected()` 不同步 `areaSel`，已补上（否则 `areaSelected()` 返回过期索引）。

#### [x] P2-E15 CPL-5 `check_login_probe` 漏未登录分支

- **批次** 8 ｜ **规模** S ｜ **位置** `scripts/check_login_probe.py:87`
- **问题**：注释称三个终局都要 `stop+loginRequired`，循环只查两个；删掉 `onLoginConfProbed` 未登录分支的 `stop` 仍 OK。
- **改法**：补齐第三个分支。
- **验收**：[x] 负向夹具（删 stop）报红。

#### [ ] P2-E16 AB-5 MainWindow 仍是事实路由中心

- **批次** 1 ｜ **规模** L ｜ **依赖** P1-1 ｜ **位置** `src/app/shell/mainwindow.cpp`（1523 行/57 成员）
- **问题**：四个对象各持「在途/结束」事实，两个停止入口语义不同；P1-1/2/3 是其直接表现。
- **改法**：单一 `QueryRound` 所有者；事实路由下沉；行数预算门禁。
- **验收**：
  - [ ] `mainwindow.cpp` ≤ 1200 行
  - [ ] 全仓 `advance()` 单点
  - [ ] 新增逻辑不再进 MainWindow（门禁）

---

## 3. P3 任务卡（10 项）

#### [x] P3-1 `s_instance` 早于快照发布

- **批次** 7 ｜ **规模** S ｜ **位置** `src/core/config/appconfig.cpp:26`
- **问题**：`s_instance = this` 早于 `loadFromStore()/publishedSnapshot`；非 DPAPI 后端构造期嵌套事件循环存在理论重入窗口（当前不可达）。
- **改法**：发布移到构造末尾。
- **验收**：`check_config_service.py` 校验构造顺序（load → 快照 → 单例），负向夹具「单例早发布必红」接入 `selftest_gates.py`。
- **状态**：构造期观察者无法从单测注入，改用静态结构门禁锁定发布顺序；负向夹具已验证。

#### [x] P3-2 `setValue` 提前 return 跳过 `sync()`

- **批次** 7 ｜ **规模** S ｜ **位置** `src/core/config/config_store.cpp:296`
- **问题**：与头文件「每次 setValue 都落盘」契约矛盾；强杀可丢最后 300ms 写入。
- **改法**：保证所有路径最终 `sync()`，或修正契约注释并加显式批量模式。
- **验收**：`tst_config.setValueIsVisibleOnDiskImmediately`——不调用 `sync()/commitNow()`，另开 `QSettings` 立即读到新值。

#### [x] P3-3 更新进度框无父顶层窗口

- **批次** 9 ｜ **规模** S ｜ **位置** 更新链（WORKTHREADS-3 相关）
- **问题**：关闭主窗不退出、安装中关框则退出且版本指针不写（当前不可达）。
- **改法**：挂到主窗或显式管理生命周期。
- **验收**：进度框与全部提示框改挂 `qobject_cast<QWidget *>(parent())`（主窗），QPointer + `upgradeFinished()` 仍是正常结束出口；`check_shutdown_and_commit.py` 负向夹具验证「改回无父必红」。未做真实 GUI 交互测试（`UPDATE_CHECK_ENABLED=0`，按计划不开自动更新）。

#### [x] P3-4 取消/退出遗留更新半成品

- **批次** 9 ｜ **规模** S ｜ **位置** 更新链（WORKTHREADS-5）
- **问题**：迟到 `downloadFinished` 不删包；shutdown 分支跳过 handler 清理；析构不删暂存。
- **改法**：统一清理入口 + 轮次 token。
- **验收**：`core::update::discardUpgradeArtifacts()` 统一删包+暂存（显式传路径，幂等，失败给路径事实）；析构、取消、迟到 `downloadFinished`、digest/install watcher 迟到分支、失败/拒绝路径全部接入；UI 层禁止裸删；`tst_update_install.discardArtifactsRemovesPackageAndStaging` / `discardArtifactsIsIdempotent` + 四个负向夹具。`tst_update_install.exe Totals: 21 passed`。

#### [x] P3-5 `closeFile()` 晚于业务 handler

- **批次** 9 ｜ **规模** S ｜ **位置** net-transport-5
- **问题**：失败清理在文件仍打开时 `QFile::remove`，Windows 残留半截包。
- **改法**：先 close 再 remove；失败重试/延迟删除。
- **验收**：`tst_download.fileIsClosedBeforeBusinessHandler`——业务 handler 里直接 `QFile::remove(out)` 必须成功（Windows 上文件未关闭时删除会失败）；`check_shutdown_and_commit.py` 锁定「业务 handler 必须经 `withFileFinalizer` 包装」且禁止把 `closeFile` 挂到 `reply::finished`。

#### [x] P3-6 `publishStagedDirectory` 回滚忽略返回值

- **批次** 9 ｜ **规模** S ｜ **位置** core-domain-8
- **问题**：`removeRecursively/rename` 失败无独立 verdict，恢复失败不可见。
- **改法**：检查返回值并产生明确失败终态。
- **验收**：新增 `RestoreFailed` / `CleanupFailed` 终态；`InstallFsOps` 可注入 remove/rename/copy 失败；`tst_update_install` 四个失败终态用例（备份恢复失败、备份残留清理失败、rename 后备份清理失败、暂存清理失败）全部通过；`check_shutdown_and_commit.py` 静态锁住返回值检查。`tst_update_install.exe Totals: 19 passed`。

#### [x] P3-7 SM4 解填充只校验末字节

- **批次** 7 ｜ **规模** S ｜ **位置** `lib/sm4/src/sm4.cpp:152`
- **问题**：损坏密文约 6% 概率被当合法口令返回。
- **改法**：校验全部填充字节（PKCS#7）。
- **验收**：`tst_sm4.tamperedPaddingBytesAreRejected`——末字节=2、前一字节=1 的合法块密文必须解密为空。

#### [x] P3-8 `ARCHITECTURE.md` 接口面清单过期

- **批次** 7 ｜ **规模** S ｜ **位置** `docs/ARCHITECTURE.md:342`
- **问题**：仍列已删除信号，缺 `ticketAnalysisReady/ticketedNoticeReady`。
- **改法**：以代码为准重生成清单；加文档一致性门禁。
- **验收**：`check_net_contract.py` 的 `doc_signal_findings()` 逐服务比对 `include/net/contracts/*.h` 的 `void` 信号名集合；门禁自带少列/多列负向夹具。

#### [x] P3-9 `check_business_error` 覆盖窄

- **批次** 8 ｜ **规模** S ｜ **位置** `scripts/check_business_error.py`
- **问题**：只匹配 `contains(_("…"))` 一种拼写，只扫两个 replies 文件。
- **改法**：覆盖多种写法；扫描全部错误分类点。
- **验收**：全 `src/net` 30 个源文件扫描 `contains/startsWith/indexOf/compare/==` 等判定与 `_()/QStringLiteral/QLatin1String/tr()` 包装；门禁自带别名写法负向夹具。

#### [x] P3-10 `SecretStore` 重入/超时无测试

- **批次** 6 ｜ **规模** M ｜ **位置** `tests/app/secret`
- **问题**：QtConcurrent/20s 超时/重入路径无覆盖（T2 已登记未执行）。
- **改法**：补并发、超时、退出三组用例。
- **验收**：`tst_secret.concurrentProtectRoundTrips`（12 线程并发往返）+ `protectWorksAfterExitDrain`；`check_shutdown_and_commit.py` 锁定 20s 超时分支不得直接 unlock。未做真实 20s 等待的 CI 用例，避免拖慢流水线。

---

## 3.5 工具链与门禁基建（实测补充，批次 0.5）

> 本节由 2026-12-11 的实测基线产出，评审报告未覆盖。
> 独立成"批次 0.5"而非并入批次 8，原因有两个：
> ① TC-1/TC-2 是**构建脚本**问题，与门禁强化无关，且批次 1/2 立刻需要；
> ② TC-5/TC-6（门禁 `--root` 契约）是**批次 8 负向夹具的硬前置**，不先统一，35 个夹具只能逐个手工造假文件。
> 编号沿用 `TOOLCHAIN-n`；原文的 "TC-n" 写法在此统一，§6 同步修正。

#### [x] TC-0 存量编译警告（GCC 15 暴露）

- **批次** 0 ｜ **规模** S ｜ **位置** `tests/core/config/tst_config.cpp:107`
- **问题**：`NestedWriteSecretCodec::protect()` 的 `key` 参数未使用。GCC 13 不报，GCC 15 触发 `-Wunused-parameter`；`build.sh` 把任何 warning 判为失败（脚本期望"警告数为 0"）。
- **改法**：`Q_UNUSED(key);`。
- **状态**：✅ 已修复，基线由红转绿。

#### [x] TC-1 `build.sh` 默认路径已失效

- **批次** 0.5 ｜ **规模** S ｜ **位置** `scripts/build.sh:17-18`
- **问题**：默认值与注释写死 `C:/Qt/6.8.3/mingw_64` + `C:/Qt/Tools/mingw1310_64`，本机已无该安装；脚本不检查存在性，失败时只报 `qmake: command not found`。
- **改法**：默认值改为从 `PATH` 探测；缺失时给出明确报错（含已探测到的候选路径），而不是让 shell 报 command not found。
- **验收**：[x] 在未安装该版本的环境运行，报错信息可读且指明缺哪个组件。

#### [x] TC-2 Git Bash 下 `C:/...` 形式的 PATH 条目整体失效

- **批次** 0.5 ｜ **规模** S ｜ **位置** `scripts/build.sh:36`
- **问题**：`export PATH="${QT_DIR}/bin:${MINGW_DIR}/bin:${PATH}"`。当继承来的 PATH 首条目是 Windows 形式（`C:\...`）时，MSYS 停止 POSIX 解析，`C:/Qt/.../bin` 内的 `qmake` 不可见 → `command not found`。实测：`C:/Qt/6.12.1/mingw_64/bin` 不可用，`/c/Qt/6.12.1/mingw_64/bin` 正常。
- **改法**：脚本内把 `QT_DIR`/`MINGW_DIR` 统一归一化为 POSIX 形式再拼入 PATH（`cygpath -u` 或字符串替换）。
- **验收**：[x] 在 PATH 首条目为 Windows 形式的 Git Bash 中，`scripts/build.sh` 能完成构建。

#### [~] TC-3 Qt 版本声明散落三处且互不一致

- **批次** 0.5 ｜ **规模** S ｜ **位置** `README.md:58-59`、`scripts/build.sh:17-18`、`.github/workflows/{build,release,release-macos-arm64}.yml`
- **问题**：CI 用 6.6.2，`build.sh` 默认 6.8.3 + MinGW 13，README 写"CI 使用 6.6.2，本地验证过 6.8.3"，实测 6.12.1 + MinGW 15.1.0 亦可编译通过。三处无单一来源，升级时必然漂移。
- **改法**：建立单一来源（如 `qt.version` 片段或由 `project_status.py` 生成），CI / 脚本 / README 引用同一处；README 改为列出"已验证版本区间"。
- **验收**：[~] 改一处版本号，三处同步变化；`project_status.py --write` 产出的清单包含当前 Qt/MinGW 组合。
- **状态**：🟡 已建立 `docs/qt-toolchain.md` 单一来源并加版本一致性门禁（漂移会报红，非自动同步）；`project_status.py` 尚未输出 Qt/MinGW 组合。

#### [x] TC-4 release.yml 测试枚举方式应回归 SUBDIRS 权威源

- **批次** 1 ｜ **规模** S ｜ **位置** `.github/workflows/release.yml:58`
- **问题**：报告指出 `find tests -name 'tst_*.exe'` 在 Linux 命中 0 个。补充实测发现：该写法同时绕过了 `tests.pro` 的 `SUBDIRS` 权威来源（与 GATES-10 同源），即使修好后缀，套件清单仍是文件系统推导而非工程声明。
- **改法**：改用 `make check`（`tests.pro` 已接 `CONFIG += ordered`），或按 `SUBDIRS` 枚举并对 0 命中显式失败。
- **验收**：[~] 与 P1-10 合并验收——删掉某个 SUBDIRS 项时 verify 必须红（而非静默少跑一个套件）。
- **状态**：🟡 release.yml 已按 SUBDIRS 枚举并在 0 命中时失败；「删掉某个 SUBDIRS 项→红」未单独验证。

#### [x] TC-5 门禁 `--root` 契约不统一（批次 8 的硬前置）

- **批次** 0.5 ｜ **规模** M ｜ **位置** `scripts/run_gates.py:60`、`scripts/check_{headers,net_contract,pay_flow,redaction}.py`
- **问题**（实测三项）：
  1. `run_gates.py` 接受 `--root` 并用于 `project_status.py`，但**不向子门禁转发**（第 60 行 `subprocess.run([sys.executable, str(script)])` 无 `--root`）；
  2. 33 个 `check_*.py` 中 **4 个硬编码 root**，不接受 `--root`；
  3. 零文件扫描时行为不一：`check_config_writes`、`check_net_contract` 遇空目录仍 `exit=0`（假绿），`check_layers` 报 "4 violations across 0 files" 也 `exit=0`；`check_query_generation.py` 遇不存在路径直接抛 Traceback。
- **改法**：
  1. `run_gates.py` 向每个子门禁统一转发 `--root <root>`；
  2. 4 个硬编码 root 的门禁改为接受 `--root`（默认取脚本上级目录，行为不变）；
  3. 全部门禁统一约定：**扫描 0 个文件 ⇒ `exit 1` 并报"扫描范围为空"**；
  4. 路径不存在时输出可读错误而非 Traceback。
- **验收**：[x] `python scripts/run_gates.py --root <空目录>` 必须失败并说明"扫描 0 文件"；`run_gates.py --root <含违规代码的临时目录>` 能稳定检出该违规。

#### [~] TC-6 macOS 存在两条重复发布路径

- **批次** 0.5 ｜ **规模** S ｜ **位置** `.github/workflows/release.yml:253`、`.github/workflows/release-macos-arm64.yml`
- **问题**（实测）：`release.yml` 已含 `build-and-publish-macos`（`needs: verify`，跑门禁与测试，`QMAKE_APPLE_DEVICE_ARCHS="x86_64 arm64"` 通用二进制）；`release-macos-arm64.yml` 是**另一条独立路径**，同 tag 触发、独立构建、`needs: build`（自身内部）而非 verify、**不跑门禁不跑测试**、标记 `prerelease: true`。同一次 tag 产出两份来源不同的 macOS 包。
- **改法**：**首选删除 `release-macos-arm64.yml`**，macOS 发布收敛到 `release.yml` 的 macos job；若需 dmg 形态，把 dmg 打包步骤并入 `release.yml` 的 macos job。
- **验收**：[~] 同一次 tag 只产出一套 macOS 资产；macOS 发布必然经过 `run_gates.py` + 测试执行；arm64 产物架构正确（`lipo -info`）。
- **状态**：🟡 独立工作流已删除、发布路径已收敛；真实 tag 与 `lipo -info` 未验证。

---

## 4. 门禁负向夹具清单（批次 8 交付物）

每个夹具 = 一份最小坏代码 + 期望退出码，放在测试脚本可引用的临时目录，**不得**长期污染源码。

> **前置**：TC-5（批次 0.5）必须先完成——`run_gates.py` 需向子门禁转发 `--root`，
> 且全部门禁需接受 `--root` 且"扫描 0 文件 ⇒ 失败"。否则夹具无法通用化，只能逐个手工造假文件。

| 夹具 | 目标门禁 | 坏代码形态 |
|------|----------|-----------|
| FX-1 | `check_query_generation` | 新增裸 `++m_generation` |
| FX-2 | `check_flow_strategy` | `m_queryOrderTimer` 直接使用 |
| FX-3 | `check_net_thread_guard` | 删除入口 `requireNetworkThread` |
| FX-4 | `check_config_writes` | 引用别名写 `userConfig` |
| FX-5 | `check_cdn_lifetime_deep` | `[=]` 捕获裸 `this` |
| FX-6 | `check_net_contract` | 空契约目录 / 新增展示字段 |
| FX-7 | `project_status` | SUBDIRS 与目录不一致 |
| FX-8 | `run_gates` | 新增未登记脚本 |
| FX-9 | `check_redaction` | `cdnproxy` 中 `printf` 敏感信息 |
| FX-10 | `check_config_service` | controllers 直取 config |
| FX-11 | `check_layers` | core 实例化 `QThread` |
| FX-12 | `check_widget_ownership` | 手动 `delete` 布局 |
| FX-13 | `check_login_probe` | 删除未登录分支 `stop` |
| FX-14 | `check_business_error` | 别名写法绕过 |
| FX-15 | `check_headers` / `check_pay_flow` | 头文件分层违规 / 支付流分支缺失（这两个门禁当前硬编码 root，TC-5 后才可夹具化） |

**验收口径**：
1. `python scripts/run_gates.py --root <fixture>` 必须**非 0 退出码**（断言退出码，不断言输出文本——实测已发现 `check_config_writes` 在空目录 `exit=0` 的假绿形态）。
2. 每个夹具另配一条**合法样本**，断言其**退出 0**，防止门禁升级成"一律拒绝"。
3. 全部夹具通过后，主仓 `run_gates.py` 必须 0。

---

## 5. 验证与提交规范

### 5.1 每张任务卡的完成动作

1. 先写失败用例（P1 必须），确认在旧代码上红。
2. 实现修复，用例转绿。
3. 跑 `python scripts/run_gates.py`（有工具链时再跑 `make check`）。
4. 更新 `docs/ARCHITECTURE.md` 中受影响的契约/接口面描述。
5. 提交信息带任务 ID，PR 描述粘贴用例名与门禁结果。

### 5.2 无法本地验证时的替代

- ~~本机无 Qt/qmake~~ → **已具备**（Qt 6.12.1 + MinGW 15.1.0，见 §0.3）；本机无法验证时再以 CI `build.yml` 的 `nmake check` / `make check` 为准。
- 竞态类（P1-1/7/9）：至少提供确定性的注入点 + 单测；动态复现留给 TSan/故障注入任务。
- `cdnproxy` 真实进程：保留 FakeProcess 单测，另开手工端到端清单（Windows 必做）。

### 5.3 回归风险登记

| 任务 | 风险 | 缓解 |
|------|------|------|
| P1-1 | 正常终态被误判为停止 | `stopRound(reason)` 区分；用例覆盖 Succeeded/Failed/Expired |
| P1-2 | 排队期禁用查询影响体验 | 提供「只看余票」降级路径 |
| P1-5 | 抢占式重置破坏 FSM 不可变性 | 二选一方案先写 FSM 用例固化 |
| P1-6 | 选择集结构变更波及 UI/序列化 | 分两步：先加身份字段，再切换查找 |
| P1-9 | Windows kill 丢失助手日志 | 控制通道或日志落盘后再 kill |
| P2-E* | 门禁收紧导致大量存量报红 | 先加豁免注释清单，再逐项清零 |
| TC-5 | `--root` 转发后门禁行为变化 | 门禁默认行为保持不变（默认取脚本上级目录）；先在空目录与主仓双向验证 |
| TC-6 | 删除独立 macOS 工作流后丢失 dmg 形态 | 先把 dmg 打包并入 `release.yml` 的 macos job，再删除；用一次真实 tag 验证 |

---

## 6. 完成定义（整体）

> 2026-12-11 修复轮次收尾状态。✅ = 本轮已完成并有实测证据；🟡 = 部分完成（核心已落地、验收或长尾未闭合）；⬜ = 明确未做（原因见 §0.1.1）。

- [x] 10 项 P1 的核心修复全部落地（停止轮次失效、排队期语义、选择冻结、确认标志、扫码出口、同名乘客、MidTrain 身份、Cookie 往返、CDN 重启、release 测试）。
- [ ] 10 项 P1 全部有**确定性单测且在旧代码上复现红**——本轮新增了 Cookie 父域往返用例，其余多为"改动已编译 + 现有 553 用例全绿"，逐个失败用例补测未全部完成。
- [ ] 40 项 P2 全部关闭或有「不修 + 理由 + 守护测试」记录——本轮关闭了 GATES/B/CPL 的高价值项，并补关 C1（可订性谓词）、C2（spendDaysOf）、C5（重定向白名单）、B4（短信倒计时后置）、B5（TransportFailed）、B6（单在途计时器）、B7（Qt 错误码）、B10/E6（值对象载荷 + 展示字段白名单）、CPL-4（控件类型门禁）、GATES-4（入口名单全自动）、A1/A3/E4/E10（退出 drain、CDN 压测、别名写入、登记校验）；B8（匿名快照失败关闭 + 显式引导）也已关闭；剩余 AB-5 行数收敛、GATES-5 类型系统视图、GATES-9 反向夹具、B1/B9 等未做（见各 `[ ]` / `[~]` 任务卡）。
- [x] 10 项 P3 清理完成：P3-1/2/7/8/9/10（单例发布、setValue 落盘、SM4 全填充、接口面门禁、业务错误门禁、SecretStore 并发/drain）、P3-5/6（下载落盘先关后删、落地/回滚失败终态）、P3-3/4（进度框挂主窗、取消/退出统一清理口）；并修复中间站通知形参遮蔽回归。注：`UPDATE_CHECK_ENABLED=0` 仍保持关闭，真实自动更新未做在线验证。
- [~] TC-1..TC-6 工具链与门禁基建项（代码层）——Qt 统一 6.12.1、单一来源 `docs/qt-toolchain.md`、版本一致性门禁、`run_gates.py --root` 转发、全门禁空目录必红；TC-3 的 `project_status.py` 版本输出、TC-4 的删 SUBDIRS 报红、TC-6 的真实 tag/lipo 验证未闭合。
- [x] 本轮强化的每道门禁有负向夹具：`scripts/selftest_gates.py` 41 个双向用例（坏必红/好必绿），基于退出码断言；另有 `check_net_contract.py` / `check_business_error.py` 内建自测覆盖文档一致性与别名写法。
- [x] release 在任一测试失败时阻断 tag 发布：SUBDIRS 枚举 + 0 命中显式失败（代码层）。
- [~] macOS 收敛为单条发布路径（删除 `release-macos-arm64.yml`）；真实 tag 与 `lipo -info` 未验证。
- [x] `UPDATE_CHECK_ENABLED=0` 期间更新链未阻塞发布；批次 9 的代码与单测已全绿（P3-3/4/5/6），但开关仍按计划关闭，未做真实自动更新在线验证。
- [x] `docs/PROJECT_STATUS.md` 与代码一致（行数/套件数/门禁数动态生成，`--check` 通过）；`docs/ARCHITECTURE.md` 接口面清单已同步并由门禁持续校验。
- [x] 本机基线保持绿：`scripts/build.sh` EXIT=0（0 error/0 warning、26 套件 / 37 门禁全绿）。
