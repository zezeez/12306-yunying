# S2 增量2 设计：写后缓存化（QSettings 单 actor 串行回写）

> 关联：docs/architecture-hardening-plan.md（族 A）、docs/round4-architecture-fix-backlog.md §1。
> 前置：增量1（commit 26d5031）已落地——`SecretStore` 去掉了嵌套 `QEventLoop`，改为 `QThread` 串行单写者 + `QWaitCondition` 有界等待。
> 本增量目标：让秘密的**读**与**写**都不再阻塞界面线程，且正确处理"换机器后磁盘密文解不开"（F23）。
> 状态：设计，未实施。落地需在 macOS/Linux 真机验证 offload 路径。

---

## 1. 为什么"读时返回模型明文"不成立（增量1 后的实测教训）

`tst_config::failedSecretDecodeReportsExplicitError` 与 `undecodableSecretCiphertextSurvivesFullCommit` 刻意这样测：

1. `setValue(login/passwd, "will-not-decode")` → 明文进活模型 + 密文进磁盘；
2. 把 codec 换成"解不开"的实现（模拟换机器/DPAPI 主体变/数据损坏）；
3. 再 `value(login/passwd)` → 期望**在读取时**重新解码磁盘、发现解不开 → 返回空、发
   `config secret login/passwd failed to decode - kept on disk, not overwritten` 告警、置 `isUndecodableSecret`。

"有活模型就直接返回模型明文"会**绕过磁盘解码**：返回模型里的旧明文（非空）、不发告警、不置标记 → 上面两条用例失败（实测 `tst_config` 48 passed / 2 failed）。

**根因结论**：`value()` 的"磁盘是否解得开"是一个**读时副作用信号**（写盘保护、界面提示、`saveToStore` 跳过都依赖它）。要让它非阻塞，必须把这个**解码/检测从读时前移到装载/显式重算时**，并让读只消费已算好的事实。这正是"简单读侧改造"做不到、需要增量2 的原因。

---

## 2. 设计目标与不变量

**不变量（落地后必须由代码 + 门禁 + 测试共同守住）**

- I1 界面线程**永不**进入嵌套事件循环，也**永不**因读/写秘密而阻塞（最长只等退出/提交的队列清空，有界）。
- I2 全进程对配置文件 `QSettings` 的**唯一写者**是持久化 actor 线程；界面线程不直接写 `QSettings`（装载除外）。消除"界面写 + worker 写同一 ini"的数据竞争。
- I3 界面侧的**读事实源是内存镜像**（活模型 + 非模型键的镜像），装载时建立、之后由镜像读；磁盘只在装载时同步读一次、之后由 actor 写。
- I4 秘密的"解码 / 不可解码检测"只发生在：装载（一次性）、actor 写后回读校验（可选）、显式 `recheck`。读路径不再解码。
- I5 每个"期望状态"（明文或删除）按 key 合并去重，最后意图胜出；提交/退出等待队列清空后整份状态等于镜像。

---

## 3. 架构：写后缓存（write-behind cache）

```
┌──────────────── 界面线程 ────────────────┐        ┌────── 持久化 actor 线程（单写者）──────┐
│ ConfigStore::value()  → 读内存镜像（无 I/O） │        │  拥有唯一 QSettings(app/org)            │
│ ConfigStore::setValue()/remove()            │        │  串行处理期望状态队列：                   │
│   ├─ 同步更新活模型/镜像（明文，立即生效）     │ post   │   ├─ 秘密键：SecretWorker.protect/remove │
│   └─ 把 {key → 期望状态} 投递给 actor ───────┼───────►│   ├─ 回写 QSettings.setValue/remove      │
│ commitNow()/exit：等待队列清空（有界）         │◄───────┤   └─ 更新磁盘镜像 + 通知可发布快照        │
└─────────────────────────────────────────────┘  notify└──────────────────────────────────────┘
```

要点：
- **读**：`value()` 只读内存镜像，命中即返回；不碰磁盘、不调后端 → 永不阻塞（满足 I1/I3/I4）。
- **写**：`setValue/remove` 立即更新镜像与活模型（界面要马上看到明文），再投递"期望状态"给 actor；GUI 不等后端（满足 I1/I2）。
- **QSettings 唯一归 actor**：避免界面/后台并发写同一 ini（QSettings 非线程安全且整份重写）。
- **不可解码检测前移**：装载时解码并把解不开的键写进 `gUndecodableSecrets`；读路径据该集合直接返回空（不再现场解码）。F23 的"原密文保留"仍由 `saveToStore` 对 `isUndecodableSecret` 的跳过保证（语义不变，只是检测时机从读时改为装载时）。
- **合并去重**：同一 key 多次"期望状态"在队列里只保留最后一条；actor 串行落盘 → 最后意图即磁盘值（满足 I5）。

---

## 4. 关键时序

### 4.1 装载（一次性，允许同步）
`main.cpp` 启动：`SecretStore::install()` → 构造 `AppConfig::instance()` → `ConfigData::loadFromStore()`。
- 在此处**同步**读 `QSettings` + 对所有秘密键 `unprotect`，填充活模型明文；解不开的键：发一次告警 + 置 `gUndecodableSecrets`（把现在 `value()` 里的解码/告警/标记逻辑搬到 `loadFromStore` 的秘密装载分支）。
- 可选优化：把这次初始解码也交给 actor 线程 + 一个启动等待（最多后端超时），避免首帧前 GUI 同步等钥匙串；作为 2b。

### 4.2 界面写秘密
`setValue(kLoginPasswd, plain)`：
1. 镜像/活模型置明文（`noteExternalWrite`）+ `clearUndecodableSecret(key)`（用户重新给了凭据）；
2. 投递 `{kLoginPasswd, Set(plain)}` 给 actor；
3. 安排一次去抖提交（语义保留：合并"整份 flush"或按键 delta，二选一，见 §5）。
   - 若 `isPersistableKey(key)==false`（取消记住密码）：投递 `{key, Delete}` 且立即要求 actor 落盘（不等去抖），缩小"取消后窗口残留密文"的时间。

`remove(key)`：镜像退回默认值 + 投递 `{key, Delete}` + 清 `gSecretProtectCache`（N37）。

### 4.3 actor 处理
串行取队列：秘密 Set → `SecretWorker.protect(plain)` 得密文 → `QSettings.setValue(key, cipher)`；Delete → `SecretWorker.removeSecret(key)` + `QSettings.remove(key)`；非秘密直接写。每轮结束 `QSettings.sync()` 一次并递减在途计数。

### 4.4 提交 / 退出（drain）
- `commitNow()`：投递"整份 flush（当前全模型）"给 actor，界面**不再**进 `saveToStore` 的同步编码。是否同步等待？——提交语义要求"点过的每一项都等于磁盘"，故 `commitNow` 等待这次 flush 完成（有界）；普通 `touch()` 去抖可不等（异步）。
- 退出（`main.cpp`）：`SecretStore::waitForPending()` 之后，actor 队列 drain 到空（条件变量有界），再 `commitNow()` 投递最后整份 flush 并等待，循环到无新任务（保留 N01/N81 的三轮上限）。
- 移除 `ConfigWriteGuard`：界面既不写 `QSettings` 也不进嵌套循环，guard 的"收重入写"职责消失（见 §5、§6）。

---

## 5. 文件级改动清单

- **`src/app/platform/secret_store.cpp/.h`**：`SecretWorker` 从"只跑 protect/unprotect/remove"扩为**持久化 actor**——持队列 + 唯一 `QSettings`；新增 `submit(expectedState)` 与 `drainAll(boundedMs)`。（或新建 `src/app/platform/config_writer.*` 承载 actor，SecretStore 仍只做编解码——推荐后者，职责更清晰。）
- **`src/core/config/config_store.cpp`**
  - `value()`：秘密键改为读内存镜像（活模型/非模型镜像）；删除"读时 `decodeSecret` + 告警 + 置标记"（迁到 `loadFromStore`）。非秘密读镜像命中即返回，未命中回退磁盘（非秘密磁盘读无后端、不阻塞）。
  - `setValue()` / `remove()`：更新镜像/活模型后，投递期望状态给 actor；删除 `revisionAfterModelWrite` / `modelRewrittenInNestedLoop` / `undecodable` 现场判定 / `gSecretProtectCache`（缓存并入 actor 的合并队列）。
  - `gSecretProtectCache`、`isUndecodableSecret` 的**写点**从 `value()/setValue()` 移到装载与 actor。
- **`src/core/config/configdata.cpp`**：`loadFromStore()` 增加"秘密键一次性解码 + 不可解码标记"；`saveToStore()` 改为向 actor 投递整份 flush（不再在界面逐键 setValue 编码）。
- **`src/core/config/appconfig.cpp/.h`**：`commitNow()` 改为投递 + 有界等待 actor；`ConfigWriteGuard` 视 §6 取舍；`noteExternalWrite/ensureFresh/publish` 的"界面线程独占活模型"前提不变。
- **`src/app/main.cpp`**：退出序列按 §4.4（先 `waitForPending`→drain→flush→再 drain）。

> 依赖方向不变：core 仍只认 `core::SecretCodec` 接口，actor 在 app 层，经 `setSecretCodec` 注入（`check_layers.py` 不破）。

---

## 6. `ConfigWriteGuard` / 重入守卫的去留

- 旧 `ConfigWriteGuard` + `modelRewrittenInNestedLoop` + `m_committing/m_commitPending` 存在的唯一理由，是"编码在界面线程跑嵌套事件循环、期间重入写活模型"。增量1 去嵌套循环后重入已不可能；增量2 界面连 `QSettings` 都不写 → 这套守卫成为死代码。
- 建议：**删除** `ConfigWriteGuard` 的"收重入写"语义与 `modelRewrittenInNestedLoop`；`m_committing/m_commitPending` 若 actor 队列本身保证顺序则可一并简化为"投递 flush"。
- 连带：`check_shutdown_and_commit.py` finding-4 改为断言"界面不直接写 QSettings / actor 单写者 / 队列有界 drain"，删除对 `ConfigWriteGuard`/`revisionBeforeRemove`/`modelRewrittenInNestedLoop` 的字符串锚定；`check_secret_settings.py` 的 N02/N03 锚点相应迁移到"投递期望状态 + 装载解码"。

---

## 7. 受影响测试与改法

- **`tst_config`**：
  - `failedSecretDecodeReportsExplicitError` / `undecodableSecretCiphertextSurvivesFullCommit`：把"读时检测解不开"改为"**装载时**检测"——构造时先用失败 codec 触发 `loadFromStore` 的解码失败路径（告警+标记），再 `value()` 返回空。需新增"显式 recheck/重装载"入口供测试触发。
  - `g_failingSecretCodec` 的注入点从"读前换"改到"装载前换"。
  - 其余 `value(kLoginPasswd)` 断言：镜像读，明文一致，预期仍过（无活模型用例回退磁盘解码，行为不变）。
- **`tst_secret`**：actor 化后仍需"连续/并发/退出 drain 不卡死"，保留并增补"队列合并去重：同键多次 Set 只落最后一次"。
- **`tst_config_rules` / `tst_mailrequest`**：跟随 codec 注入与告警时机调整断言。
- **`selftest_gates.py`**：`fx_shutdown_commit`、`fx_secret_settings` 的夹具锚点随新代码形状重写（否则 selftest 误报/漏报）。

---

## 8. 受影响门禁与新增不变量断言

| 门禁 | 改动 |
| --- | --- |
| `check_shutdown_and_commit.py` | finding-4 段：断言 actor 单写者 + 队列有界 drain + 界面不直接写 QSettings；去掉 `ConfigWriteGuard`/`TaskGuard`/嵌套循环相关锚点 |
| `check_secret_settings.py` | N02/N03/N47 锚点迁到"投递期望状态 + 装载解码 + editingFinished/QSignalBlocker（保留）" |
| `check_config_writes.py` | 若锚定 `noteExternalWrite`/guard 文本，随之更新；新增"界面线程函数体内不得出现 `QSettings` 写/setValue-to-disk" |
| `check_config_service.py` | 确认 `ConfigService::password()` 走镜像读，无回归 |
| `check_session_lifecycle.py` | 确认 logout/cancel 的 drain 语义 |

---

## 9. 风险与缓解

- **R-A QSettings 线程模型**：actor 独占写、界面只读镜像 → 必须确保界面侧**任何**路径不再构造写盘 `QSettings`。缓解：`check_config_writes` 静态禁止 + 单测。
- **R-B 崩溃窗口**：异步落盘期间崩溃 → 界面已改但未落盘。缓解：`commitNow` 同步等待 flush；"取消记住密码"用即时（非去抖）删除投递；退出三轮 drain。
- **R-C 不可解码时序变更**：检测从读时移到装载时，若运行中途才"变解不开"将不再被读发现（实际场景仅换机器/损坏，均在装载时显现，语义足够）。缓解：提供显式 `recheckSecret(key)` 供必要处调用。
- **R-D 快照发布 vs 持久化解耦**：活模型同步更新，`ensureFresh/publish` 不受 actor 异步影响；但 actor 写盘失败要能反馈（日志，保留 `secretDisplayName` 文案）。
- **R-E 去抖语义变化**：原"300ms 一次整份提交"变为"投递合并"，`docs/ARCHITECTURE.md` 写入契约说明要同步更新。

---

## 10. 分期与构建验证

- **2a（推荐先做）**：actor 化写 + 界面读镜像 + 装载时解码/不可解码检测 + 删重入守卫；改齐 §7/§8。每改完一批：
  1. `PYTHONIOENCODING=utf-8 python scripts/run_gates.py`（秒级，先过门禁与 selftest）；
  2. `INCREMENTAL=1 bash scripts/build.sh`（`QT_DIR/MINGW_DIR` 指向 `C:\Qt`）验证 0 error/warning + 27 套件 + 48 门禁。
- **2b（可选）**：装载解码也交给 actor（首帧不卡）；protect 结果缓存合并。

## 11. 实机验证清单（offload 路径必须真机跑）

- macOS（Keychain，`security` 外部命令）/ Linux（`secret-tool`，`blocksOnExternalProcess()==true`）：
  1. 慢/卡钥匙串时**持续在密码框输入** → 界面不冻、最终落盘值 = 最后意图（验 I1/I5，回归旧 N03/N47 场景）。
  2. 勾选"记住密码"→取消→立即退出 → 磁盘无残留密文、钥匙串条目被删（验 R-B + F22）。
  3. 换 DPAPI 主体/删钥匙串条目后启动 → 装载报"解不开"、原密文保留、不覆盖（验 F23 新时机）。
  4. 写盘过程中 `QSettings` 仅一处写者、无并发写坏 ini（验 I2）。
- Windows（DPAPI）：同步后端不经 actor offload，回归常规读写。

## 12. 验收标准

1. I1–I5 全部成立且有可执行测试/门禁固定；
2. `tst_config` 两条不可解码用例在新检测时机下转绿、`tst_secret` 增补合并用例；
3. 真机（mac/linux）§11 全过；
4. 全量构建 0 error/warning、27 套件 0 failed、48/48 门禁通过；
5. `docs/ARCHITECTURE.md` 写入契约、`check_config_writes` 不变量、`selftest_gates` 夹具三者同步。
