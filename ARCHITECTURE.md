# 架构说明

本文记录 12306 云映客户端的模块划分、依赖规则与关键设计决策。改动代码前请先读一遍，
尤其是「依赖规则」与「不变量」两节，`scripts/check_layers.py` 会在 CI 里校验前者。

## 1. 分层

代码按依赖方向分三层，箭头不可逆：

```
corelib  (静态库)  ←  app (可执行文件)
     ↑
   tests
```

| 层 | 目录 | 内容 | 允许依赖 |
| --- | --- | --- | --- |
| core | `include/core/`、`src/core/` | 领域数据类型、协议解析、车次/席别选择算法、订单状态机 | 仅 QtCore 与 `include/core/`、`lib/` 中的纯 C++ 代码 |
| app | `include/app/`、`src/app/`、`src/net/`、`src/nethelper*.cpp` 等 | 界面、网络访问、NetHelper、订单流程实现、内置第三方库 | core + QtGui/QtWidgets/QtNetwork 等 |
| tests | `tests/` | 单元测试，链接 corelib | core + QtTest |

core 层严禁出现 `NetHelper`、`MainWindow`、`AppConfig`、`QWidget`、`QMessageBox` 或
`extern MainWindow *w` 这类符号，也不得 include `nethelper.h`、`mainwindow.h`、`cookieapi.h`。
违反时 `python scripts/check_layers.py` 会以非零状态码退出，CI 会失败。

### core 的内容

```
include/core/domain/     passenger.h        乘客数据结构
                         grabselection.h    抢票输入（席别/车次/乘客）的选择结果
                         data_types.h       车次信息字段与席位常量
                         train_fields.h     TrainInfoEnum 字段下标
                         seat_codes.h       席别代码常量（SEATYXYIDENG 等）
                         train_description.h 车次描述格式化
                         literals.h         `_()` 字面量宏
include/core/protocol/   traininfoparser.h  车次列表文本解析
include/core/analysis/   analysis.h         车次/席别选择算法
                         selection_context.h 选择算法需要的全部外部输入
include/core/net/        request_params.h   请求参数编码（纯字符串处理）
include/core/orderflow/  orderflow.h        购票/候补状态机
```

### app 的内容

```
src/app/ui/             主窗口与各对话框
src/app/data/           配置、会话数据、路径
src/app/login|pay|query/    登录、支付、余票查询（NetHelper 的实现体）
src/app/orderflow/impl/ 订单流程实现（NetHelper 的成员函数体）
src/net/, src/nethelper*.cpp  网络访问与 NetHelper 转发壳
lib/                    内置库（base64、dns、ntp、smtp、sm4、qt-notify）
```

`lib/` 与 NetHelper 都属于 app 层，原因见第 5 节。

## 2. 构建

顶层 `yunying.pro` 是 SUBDIRS 工程，构建顺序固定为 corelib → app → tests：

```
qmake          # 生成顶层 Makefile
make -j8       # 或 Windows 下的 nmake / mingw32-make
```

各子工程的入口：`src/core/corelib.pro`（静态库）、`src/app/app.pro`（主程序 `yuny`）、
`tests/tests.pro`（测试）。用 Qt Creator 打开顶层 `yunying.pro` 即可，不要单独打开子工程。

**注意：所有 `.pro`/`.pri` 文件必须是纯 ASCII。** qmake 在 Windows 上按本地代码页读取工程文件，
文件里出现中文注释会导致整份工程被解析为空（表现为 `undefined reference to qMain`、
TARGET 回退成 `yunying.exe`、stderr 出现 `MultiByteToWideChar: Cannot convert multibyte text`）。

## 3. 测试

```
make check
```

会依次构建并运行 `tests/parser`（车次信息解析）、`tests/orderflow`（状态机事件与转移）
与 `tests/description`（车次描述拼装）。
测试数据通过 `QFINDTESTDATA` 按源码位置查找，因此可在任意构建目录下运行。
CI（`.github/workflows/build.yml`）在构建后执行同样的 `make check` 与分层校验。

## 4. 不变量

- **车次描述只有一种拼法**：`core::trainLabel(code, from, to)` 与
  `core::trainLabelWithTime(code, from, to, start, arrive, spend)`，不要就地手拼。
  该字符串同时是「已选车次」配置、冻结车次表、车次索引表的 key，格式一改就会失配。
  历史格式 `"G1 (北京 上海"` 少了右括号，已统一为 `"G1 (北京 上海)"`；
  升级后用户本地保存的已选车次需要重新勾选一次。
- **状态机只认「事件」，不认「下一状态」**：实现函数（`OrderFlowImpl::processXxxReply`、
  `requestXxx` 等）返回 `app::OrderEvent`/`app::CandidateEvent` 或 `bool`，绝不自己决定状态；
  `core/orderflow` 用 `(from, event) -> to` 表算出下一状态，没有对应边就拒绝（`dispatch` 返回
  false 并 qWarning），动作（发请求/收尾）返回 false 时走 `(from, Failed)` 的 err 边。
  状态间数据只走 `app::FlowContext`（`orderContext`/`candidateContext`，`sessionId`/`token`/
  `values`），实现类不再为了传值新增成员变量。
- **core 不读全局单例**：`Analysis` 需要的一切都从 `core::SelectionContext` 传入，
  包括日志回调、冻结车次判定回调、候选席别记录回调。

## 5. 关键决策

1. **corelib 用 qmake SUBDIRS，不引入 CMake。** CI 已有 qmake 矩阵构建，换构建系统会同时
   失去本机与 CI 的可验证性。
2. **NetHelper 的实现留在 app 层，而不是给 core 造抽象接口。** `include/nethelper.h` 声明了
   约 160 个方法，实现分散在 6 个 .cpp（`nethelper.cpp`、`login.cpp`、`paymethod.cpp`、
   `queryticket.cpp`、`nethelper_update.cpp`、`nethelper_cdn.cpp`）。把它们拆成 core 接口再回注
   实现，成本高于收益；先让目录反映真实依赖，把纯逻辑（解析、选择、状态机）抽到 core。
3. **`OrderFlow`/`CandidateFlow` 状态机在 core，I/O 在 app。** 状态转移表在
   `include/core/orderflow/orderflow.h`/`src/core/orderflow/orderflow.cpp`，动作（真正的网络
   调用）由 app 层 `OrderFlowImpl::configureOrderMachines()` 用 `setAction(from, to, action)`
   注册；同一个 `to` 可有不同来源边（如 `CheckingOrder→Confirming` 是 `confirmSingle`，
   `CheckingQueue→Confirming` 是 `confirmSingleForQueue`），因此动作挂边而非挂状态。
4. **`Analysis` 去 UI 化。** 原先 `src/analysis.cpp` 里 `extern MainWindow *w` 直接操作界面与
   全局配置；现在输入是 `core::SelectionContext`（席别、已选车次、乘客、配置快照、回调），
   调用点只剩主窗口、中间站窗口与订单流程实现。
5. **`lib/` 归 app。** 内置的 ntp/dns/smtp 等库被就地改造成依赖 `mainwindow.h` 与
   `NetHelper`（例如 `lib/ntp/src/ntp.cpp` 调 `w->formatOutput`），不能进 core。

## 6. 已知债务

- 更新链路仍未修：`include/version.h` 用明文 HTTP + 硬编码地址，`src/upgrademanager.cpp`
  下载压缩包后不做签名校验直接解压执行（用户已确认暂缓）。
- `include/cookieapi.h` 明文保存全部 Cookie，且只在析构时落盘。
- 登录密码用 SM4/ECB 与 `SM4_KEY_SECRET` 加密后存本地。该密钥是 12306 登录协议内置的公开
  密钥（前端 js 里同样明文），因此本地存储只是混淆，等价于明文；改成安全存储需要迁移
  已有配置，暂缓。
- `NetHelper::instance()`/`AppConfig::instance()` 仍是全局单例，app 层到处引用；
  进一步拆分需要先引入显式依赖注入。
- `nethelper.cpp` 里仍保留大量纯转发函数（转发到 `OrderFlowImpl`）。

## 7. 历史

- `pre-layering-baseline`：分层改造前的基线。
- 之后依次完成：缺陷修复与 MinGW 可编译、按真实依赖重排目录、车次描述统一、
  主窗口状态成员化、`Analysis` 去 UI/单例、corelib/app/tests 拆分。
