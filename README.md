<div align="center">
  <h1>云映 12306 客户端</h1>
  <p>基于 Qt 6 与 C++17 的 12306 桌面客户端，以分层架构和状态机驱动购票、候补与支付流程</p>
  <p>
    <a href="https://github.com/zezeez/12306-yunying/actions/workflows/build.yml"><img src="https://github.com/zezeez/12306-yunying/actions/workflows/build.yml/badge.svg" alt="CI"></a>
    <a href="https://github.com/zezeez/12306-yunying/releases"><img src="https://img.shields.io/github/v/release/zezeez/12306-yunying" alt="Release"></a>
    <img src="https://img.shields.io/badge/Qt-6-008080" alt="Qt 6">
    <img src="https://img.shields.io/badge/C%2B%2B-17-00599C" alt="C++17">
    <img src="https://img.shields.io/badge/license-GPL--3.0-blue" alt="GPL-3.0">
    <img src="https://img.shields.io/badge/platform-Windows%20%7C%20macOS%20%7C%20Linux-lightgrey" alt="Windows macOS Linux">
  </p>
</div>

> **免责声明**：本项目仅用于学习与技术交流，非 12306 官方客户端。禁止用于任何商业行为，包括但不限于车票代购、倒卖、囤票、加价等。请遵守 12306 服务条款及相关法律法规，因违规使用产生的后果由使用者自行承担。

## 目录

- [能力概览](#能力概览)
- [快速开始](#快速开始)
  - [获取预编译包](#获取预编译包)
  - [从源码构建](#从源码构建)
  - [验证构建](#验证构建)
- [代码结构](#代码结构)
- [架构与约束](#架构与约束)
- [文档](#文档)
- [参与贡献](#参与贡献)
- [许可证](#许可证)

## 能力概览

- **登录**：账密、UAM、短信与扫码入口统一收敛为状态机；扫码轮询、退避与迟到回包由状态机处理。
- **查票与选座**：余票查询、经停站、乘车人、起售时间；席别目录提供常量时间查询，支持车次/席别优先规则与选座。站名补全按简拼/全拼/汉字前缀匹配，热门车站与常用车站优先展示。
- **购票与候补**：订单与候补各自独立的状态机、策略与轮次上下文；定时触发、捡漏与学生票等策略。
- **支付**：普通订单、候补与直接唤起支付三条路径在等待 IP 状态合流。
- **通知**：邮件与 Server 酱通知；应用内升级包下载、校验与回滚对账。

## 快速开始

### 获取预编译包

[GitHub Releases](https://github.com/zezeez/12306-yunying/releases) 提供由发布流水线自动构建的产物：

| 平台 | 产物 |
| --- | --- |
| Windows | `yuny-<version>-win64.zip` |
| macOS | `yuny.dmg` |
| Linux | `yuny-x86_64.AppImage`（附 `.sha256sum`） |

发布流水线在打包前会执行全部测试与静态门禁，未通过的提交不会产生发布产物。

### 从源码构建

**环境要求**

| 依赖 | 说明 |
| --- | --- |
| Qt | Qt 6.12.1，需 `qtcharts`、`qtmultimedia` 模块；CI 与本地一致（详见 `docs/qt-toolchain.md`） |
| 编译器 | MSVC 2019 / MinGW 15 / GCC / Clang，需支持 C++17 |
| Python | 3.x，运行静态门禁时使用 |

顶层 `yunying.pro` 是 `SUBDIRS` 工程，构建顺序固定为 `corelib → netlib → app → tests`：

```bash
git clone https://github.com/zezeez/12306-yunying.git
cd 12306-yunying

qmake yunying.pro CONFIG+=release CONFIG-=debug_and_release
make -j8          # Windows (MSVC): nmake；Windows (MinGW): mingw32-make
# 可执行文件：src/app/release/yuny（或 yuny.exe）
```

Windows + MinGW 可使用一键脚本：重新生成 Makefile、编译、执行测试并运行全部静态门禁。

```bash
scripts/build.sh
QT_DIR=/path/to/qt MINGW_DIR=/path/to/mingw scripts/build.sh
CONFIG=debug scripts/build.sh    # 启用 Q_ASSERT 的调试构建
SKIP_BUILD=1 scripts/build.sh    # 跳过编译，只运行测试与门禁
```

可用 `JOBS` 控制并行度、`PYTHON` 指定解释器。该脚本对编译告警按失败处理，当前基线为零告警。新增或删除源文件后，若顶层 Makefile 未自动更新，请重新执行 `qmake yunying.pro`。

### 验证构建

```bash
make check                       # Windows (MSVC): nmake check
python scripts/run_gates.py      # 部分 Windows 环境需使用 python3
```

- 测试：套件数以 [`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md) 为准（权威源 `tests/tests.pro` 的 SUBDIRS），用例数由 `scripts/build.sh` 的全量测试环节输出，不在 README 固化历史值。
- 门禁：数量以 [`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md) 为准；清单唯一维护在 [`scripts/gates.txt`](scripts/gates.txt)，本地脚本、CI 与发布流水线读取同一份文件。
- 门禁覆盖分层依赖、契约载荷、凭据与日志脱敏、配置写入口与类型转换、登录/订单/支付状态机形状、席别查询复杂度、站名补全结构、运行日志诊断契约、Qt 控件所有权与余票查询 Cookie 三态等约束。

## 代码结构

```text
.
├── include/                # core/、net/、app/ 的公共头文件
├── src/
│   ├── core/               # corelib：领域模型、配置、协议、选择算法、状态机（静态库）
│   ├── net/                # netlib：HTTP 传输、12306 协议域、对 app 的契约面（静态库）
│   └── app/                # yuny：界面、应用编排、通知与升级（可执行文件）
├── lib/                    # 内置库：SM4、base64、SMTP、NTP、DNS 等
├── tests/                  # 按 core/、net/、app/ 分组的 QtTest 套件
├── scripts/                # 一键构建、静态门禁、工程现状清单生成
├── docs/                   # 架构说明、重构计划、工程现状
├── resources/              # 图标、QSS 与 UI 资源
└── yunying.pro             # 顶层 SUBDIRS 工程
```

## 架构与约束

依赖方向单向不可逆：

```text
app  ──▶  net  ──▶  core
```

- `core`：纯逻辑，仅依赖 QtCore；承载配置、会话、报文解析、选车算法与流程状态机，不得出现界面或网络类型。
- `net`：HTTP 传输、12306 协议域与并发；只依赖 core 与 QtNetwork/QtXml，对 app 暴露类型化的事实信号，不传递 UI 命令。
- `app`：界面与应用级编排；`src/app/main.cpp` 是唯一组合根，负责装配各层。

这些约束由 `scripts/check_layers.py`、`scripts/check_net_contract.py` 等门禁在 CI 中强制执行。

## 文档

- [架构说明](docs/ARCHITECTURE.md) — 分层规则、线程模型、关键决策与已知债务
- [重构执行计划](docs/REFACTOR_PLAN.md) — 逐批次的改造清单
- [工程现状清单](docs/PROJECT_STATUS.md) — 套件数、门禁数等可生成指标的事实来源

## 参与贡献

1. Fork 仓库，从当前开发分支建立特性分支。
2. 修改后本地验证：`make check`（或 `nmake check`）与 `python scripts/run_gates.py`。
3. 代码格式参考仓库中的 [`.clang-format`](.clang-format) 与 [`.clang-tidy`](.clang-tidy)。
4. 提交信息使用 `feat:` / `fix:` / `refactor:` / `docs:` / `test:` / `ci:` 前缀，并说明改动动机。
5. PR 中写明 Qt 版本、编译器、验证命令与结果。

报告问题时请附复现步骤与环境信息（操作系统、Qt/编译器版本）；不要粘贴真实账号、密码、Cookie 或完整抓包内容。

## 许可证

本项目以 [GNU General Public License v3.0](LICENSE) 发布。若自行发布、分发修改版，或在其他软件中包含本项目组件，请确保采用与 GPLv3 兼容的许可证。
