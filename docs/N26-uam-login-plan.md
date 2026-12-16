# N26 — UAM 密码登录修复：阶段 1 已完成，阶段 2 实施方案

> 参考实现：`login_new_v20260207.js`（本机 `C:\Users\Administrator\Downloads\login_new_v20260207.js`）
> 判定基准：`docs/qt-toolchain.md`、`scripts/build.sh`（0 error/warning + 27 套件 + 48 门禁）

## 0. 缺陷回顾（N26，P0）

UAM 密码登录（发布默认 `is_uam_login='Y'`）下，C++ 把 `web/checkLoginVerify` 的前置校验回包**直接当成登录成功**：密码从未提交 `web/login`，后续 `userLogin→uamtk→uamauthclient` 建会话链也从未执行，界面却进入"已登录"。任何依赖登录态的请求必然失败——主路径必现，P0。

## 1. 阶段 1（已完成并全量验证）

### 1.1 改动清单（7 个文件）

| 文件 | 改动 | 对应子结论 |
| --- | --- | --- |
| `include/core/login/login_fsm.h` | 新增 `LoginVerdict::UamPrechecked` | C2/C4 |
| `src/core/login/login_fsm.cpp` | `judgePasswordPrecheckReply`：`0→UamPrechecked`、`1/2→Failed`、`3→NeedSms`、其余 `Failed`；`eventOf` 增 `UamPrechecked→LoginFlowEvent::UamPrechecked` | C2/C3/C4 |
| `src/net/login/loginclient.cpp` | `passwordPrecheckReply` 对 1/2 失败给出"需滑块/图形验证"文案 | C2 |
| `src/core/login/login_flow.cpp` / `.h` | `fillUamLoginParams` 改 `'@'+SM4-ECB(明文)` 编码并补齐 `sessionId/sig/if_check_slide_passcode_token/scene/checkMode/randCode`；`fillSmsLoginParams` 去掉 `uam` 形参、两条链路统一加密；修正"UAM 用明文"的错误注释 | C6 |
| `tests/core/loginfsm/tst_loginfsm.cpp` | `verdictsFollowBrowserCapture` 更新为修复后断言，并加 `eventOf(UamPrechecked)==UamPrechecked` | C2 |
| `tests/core/protocol/tst_protocol.cpp` | 两个参数测试改名为加密语义并改结构化断言；`fillSmsLoginParams` 调用去掉第 5 参 | C6 |

### 1.2 为什么保留 `LoginSubmittingPassword + Succeeded → LoginSucceeded` 这条边

它是**本地非 UAM 密码登录**（`loginAysnSuggestKF → localLoginReply → judgeLocalLoginReply=Proceed`）正常成功的出口，删掉会同时废掉本地登录并破坏现有测试。N26 的错误只在"UAM 前置校验错走了 Succeeded"——通过让 `judgePasswordPrecheckReply` 不再对 UAM 回 `Proceed` 即完成分流，无需删边。

### 1.3 修复后的 UAM 链路（与 JS 对齐）

`checkLoginVerify=0 → UamPrechecked → requestUamPassword()（POST web/login，加密密码）→ uamPasswordReply=0 → Succeeded → LoginEstablishingSession(userLogin) → uamtk → uamauthclient → conf → LoginSucceeded`。
`requestUamPassword()` 从原先的死路径（`UamPrechecked` 生产端永不触发）变为真正可达。

### 1.4 验证结果（增量构建）

- `build-release/build.log`：**0 error / 0 warning**
- 27 套件全部 `0 failed`（`tst_protocol` 26 passed、`tst_loginfsm` 22 passed）
- 静态门禁 **48/48 全部通过**、工程现状清单一致
- 判定：**全部通过（BUILD_EXIT=0）**

---

## 2. 阶段 2（本方案，未实现）——滑块 + 91/92/94/95/97 控制流

### 2.1 核心结论：真正的滑块**无法在本工程离线忠实实现/验证**

12306 的滑块不是普通接口，而是**阿里云 NoCaptcha（AWSC）交互控件**：

- JS `getSlidePasscode`（`login_new_v20260207.js:1242-1289`）用 `new noCaptcha({renderTo, appkey, scene, token, ...})` 在 DOM 里渲染滑动条，由阿里 JS SDK 完成人机校验，`callback` 才返回 `csessionid`/`sig`。
- 滑块结果再拼进 `web/login`：`sessionId=csessionid、sig、if_check_slide_passcode_token=nc_token、scene、checkMode='1'、tk=apptk_tmp_control、password='@'+encrypt_ecb(...)`（JS `1263-1276`）。

本工程现状（已核实）：

- 全项目**无 QtWebEngine**（源码与 `.pro` 均无；本机 Qt 6.12.1 安装组件为 charts/multimedia/5compat/imageformats/serialport，不含 webengine）。
- `APPKEY`（`include/net/common/endpoints.h:17`）定义了但**全仓无引用**，无任何 NC/AWSC 集成点。

因此"能真正通过 12306 校验的滑块"= 引入 QtWebEngine + 阿里 NC SDK 这一**重量级新依赖 + 新子系统**，且必须连**线上 12306** 才能验证有效性。这不属于"增量修复"，也无法在本环境离线验证正确性。硬做脚手架只会给出假的可信度，违背"忠实对齐 JS + 48 门禁 + 0-warning"的标准，故本方案将其**显式列为需另行决策/立项目**。

### 2.2 可离线、可门禁验证的部分（阶段 2A，建议先做）

把 91/92/94/95/97 从当前的 `Ignore`（`judgeUamPasswordReply`，`login_fsm.cpp:38-58`）改掉。现状问题：`Ignore → eventOf → None`，`LoginSubmittingUam` 无终态事实，界面可能卡在"登录中…"且不收敛。

对照 JS：`web/login` 返回 91/92/94/95/97 → `popup_loginCallBack('control')` → POST `web/auth/uamtk`（JS `93-156`），再按 uamtk 结果分流：

| uamtk result_code | JS 行为 | 可否离线自动完成 |
| --- | --- | --- |
| 0 | `popup_login_control(apptk)` → POST `/otnyt/uamauthclient`，`tk=apptk`，`result_code==0` 完成（JS `290-312`） | 是（纯链式，C++ 已有 `requestUamtk`/`requestUamAuthClient`） |
| 91 | 提示"用尾号手机号发短信 666 到 12306"（JS `117-126`） | 否（用户设备动作） |
| 92 | 下行短信验证 `#mobile_down`（JS `127-135`） | 否（用户动作） |
| 94 | 离线提示（JS `142-147`） | 否 |
| 95 | App 端确认/下载（JS `136-141`） | 否 |
| 97 | 走 `slide_passport`（JS `148-152`）→ 依赖 §2.1 的 NC 滑块 | 否 |

阶段 2A 落地内容（全部不依赖 WebEngine）：

1. 新增 `LoginVerdict::NeedUamControl` → `eventOf` → 新事件 `LoginFlowEvent::NeedUamControl` → 新状态 `LoginCheckingControl`（挂边动作 `requestUamtk()`，复用现有 uamtk 链）。
2. `uamPasswordReply` 对 91/92/94/95/97 由 `Ignore` 改为 `NeedUamControl`；`judgeUamPasswordReply` 相应调整。
3. uamtk 回包（`uamtkReply` / `judgeUamtkReply`）分流：`result==0` → 复用 `LoginFetchingToken→LoginAuthorizingClient→…`（现有）；`91/92/94/95/97` → 发布一条"需在 12306 完成人工验证（滑块/短信/App）"的**事实信号**并收敛到可复位状态（不假成功、不卡死）。
4. 1/2 的前置滑块需求：阶段 1 已给"需滑块/图形验证"的明确失败，保持；待 §2.1 立项目落地后再升级为真正进入 `LoginCheckingControl→uamtk`（JS 2 分支语义）。

### 2.3 完整可交互滑块（阶段 2B，需先立项 + 批准新依赖）

前置条件（不满足则不做）：

- 决策：是否在桌面端引入 **QtWebEngine**（体积大、许可证、打包影响）+ 阿里 **NC/AWSC** JS 资源与 `APPKEY` 使用点；否则滑块只能"引导用户去网页完成"。
- 子系统：`LoginStage::SlideVerification`（`include/core/domain/login_stage.h` 现仅 `UserNamePassword/SmsVerification`）；`ILoginService` 增加 `submitSlideResult(sessionId, sig, token)` 入口（非 const 纯虚 → 必须 `requireNetworkThread` 守卫 + `LoginClient` 实现 + `tests/app/fakes.h` 补 override）；契约新增事实信号 `slideVerificationRequired(token)`（非 UI 动词命名、非 `QVariantMap`/展示字段载荷）。
- 请求/回复：`requestSlidePasscode()`（POST `web/slide-passcode`，`slideMode=1/appid/username`）与 `slidePasscodeReply()`（只能派事实/事件，不得直接发请求——受 `check_login_flow.py shape_findings` 约束）；NC 回调得到的 `csessionid/sig` 经 `submitSlideResult` 注入 `fillUamLoginParams` 的 `sessionId/sig/checkMode=1`。

## 3. 门禁/契约影响清单（实现阶段 2A/2B 时必须同步）

- **`check_login_flow.py`**：新 `request*`/`*Reply` 只能由状态机边动作调用；`*Reply` 必须"发布事实或 advance"、不得含 `http().send(`；`fillUamLoginParams/fillLocalLoginParams/fillWebLoginParams/parseLocalLoginReply` 与 `eventOf(`、`m_flow.dispatch(event, m_context)` 等 MUST_HAVE 需保留；`loginclient.cpp` 内禁止出现 `sm4_encrypt_ecb`（SM4 只能在 core 层）。
- **`check_log_diagnostics.py`**：`loginFlowEventName/loginFlowStateName` 的 `case` 数须 ≥16；新事件/状态必须加名，否则 `tst_loginfsm.cpp::diagnosticNamesCoverAllStatesAndEvents` 与名字唯一性用例需同步补全枚举列表。
- **`check_net_contract.py`（P3-8）**：`ILoginService` 每新增一个信号，必须在 **`docs/ARCHITECTURE.md`** 的 `ILoginService` 行同步登记，否则门禁报"漏列/仍列已删除信号"；信号名不得以 UI 动词开头或以 `Requested` 结尾，载荷不得为 `QVariantMap`/展示字段/资源字面量。
- **`check_net_thread_guard.py`**：`ILoginService` 新增的非 const 纯虚命令会被自动纳入清单，`LoginClient` 对应实现体必须调用 `requireNetworkThread`。
- **`tests/app/fakes.h`**：`FakeLoginService` 需为新增的纯虚入口补 `override`，否则 app 套件编译失败。
- **`docs/PROJECT_STATUS.md` / `project_status.py --check`**：若新增测试目标或套件，需同步 `tests/tests.pro` 的 SUBDIRS（阶段 2A/2B 不新增套件则无影响）。

## 4. 测试计划

- **FSM 层（阶段 2A）**：`tst_loginfsm.cpp` 增用例：
  - `judgeUamPasswordReply(true, 91|92|94|95|97) == NeedUamControl`；
  - `eventOf(NeedUamControl) == NeedUamControl`；
  - `LoginSubmittingUam + NeedUamControl → LoginCheckingControl`；`LoginCheckingControl + Succeeded → LoginFetchingToken`；
  - `diagnosticNamesCoverAllStatesAndEvents` 列表补新事件/状态。
- **端到端 / 假服务（需新增）**：`tst_net.cpp` 已有本地 `QTcpServer` 假服务（`RedirectHttpServer`/`StubResponse`/`waitFor`），但登录端点是编译期宏、且 `NetworkStack` 只有 `setQueryBaseUrlForTest`、**无登录 base URL 覆写**。实现 e2e 需：
  1. 增加登录域 base-URL 重定向钩子（类比 `setQueryBaseUrlForTest`），或注入式端点；
  2. 断言：`checkLoginVerify → login_check_code=0` 时，下一请求为 `POST …/web/login`，且此阶段 `loginSucceeded` **未发出**；`web/login → result_code=0` 后才进入建会话链，链末才发 `loginSucceeded`；
  3. 91/97 等控制码路径断言进入 `LoginCheckingControl` 而非 `LoginSucceeded`。

## 5. 建议推进顺序

1. （已完成）阶段 1 —— 关闭 P0 假成功，UAM 真实提交 + SM4 + 建会话链可达。
2. 阶段 2A —— 91/92/94/95/97 → uamtk 控制链 + 明确"需人工验证"事实收敛（不依赖 WebEngine，可离线+门禁验证），含 FSM 用例与端到端假服务测试（需先加登录 base-URL 钩子）。
3. 阶段 2B —— 视立项决策引入 QtWebEngine + 阿里 NC，实现真正可交互滑块与短信/App 引导 UI。

> 说明：本文档只做方案与依据记录，未改动任何阶段 2 代码。阶段 1 的代码改动已随本次提交单独验证通过。
