<div align="center">
  <h1>云映 12306 客户端 🚄</h1>
  <p>基于 Qt 6 与 C++17 的 12306 桌面客户端 —— 查票、抢票、候补、支付，把能控制的部分尽量控制好</p>
  <p>
    <a href="https://github.com/zezeez/12306-yunying/actions/workflows/build.yml"><img src="https://github.com/zezeez/12306-yunying/actions/workflows/build.yml/badge.svg" alt="CI"></a>
    <a href="https://github.com/zezeez/12306-yunying/releases"><img src="https://img.shields.io/github/v/release/zezeez/12306-yunying" alt="Release"></a>
    <img src="https://img.shields.io/badge/Qt-6-008080" alt="Qt 6">
    <img src="https://img.shields.io/badge/C%2B%2B-17-00599C" alt="C++17">
    <img src="https://img.shields.io/badge/license-GPL--3.0-blue" alt="GPL-3.0">
    <img src="https://img.shields.io/badge/platform-Windows%20%7C%20macOS%20%7C%20Linux-lightgrey" alt="Windows macOS Linux">
  </p>
</div>

> ⚠️ **免责声明**：本项目完全开源，任何人都可以免费使用，非 12306 官方客户端，仅用于学习与技术交流。禁止用于任何商业行为，包括但不限于车票代购、倒卖、囤票、加价等。请遵守 12306 服务条款及相关法律法规，因违规使用产生的后果由使用者自行承担。

盯着开售倒计时，验证码输完，余票已经变成「候补」——抢票这事，多少带点玄学 🙃。云映想把能控制的部分尽量控制好：**Qt 6 + C++17**，Windows / macOS / Linux 三端可用，GPL-3.0 开源。

查票、选座、定时抢票、候补、支付、邮件与微信通知，再到 CDN 节点调度和 NTP 校时，能装进一个桌面窗口的都尽量装进来了。界面和网络分线程跑，登录、订单、候补、支付各由状态机驱动；仓库里还有一整套测试与静态门禁在 CI 上盯着，改起来心里有底 🛠️

## 目录

- [能力概览](#-能力概览)
- [快速开始](#-快速开始)
  - [获取预编译包](#-获取预编译包)
  - [从源码构建](#-从源码构建)
  - [验证构建](#-验证构建)
- [代码结构](#-代码结构)
- [架构与约束](#-架构与约束)
- [小提示](#-小提示)
- [文档](#-文档)
- [Wiki](#-wiki)
- [参与贡献](#-参与贡献)
- [许可证](#-许可证)

## 🚀 能力概览

- **🔐 登录**：账号密码、UAM、短信与扫码登录统一收进状态机；扫码轮询、退避与迟到回包都由状态机处理。
- **🔍 查票与选座**：余票查询、经停站、乘车人、起售时间、自动刷新；站名支持汉字 / 全拼 / 简拼前缀补全，热门站和常用站优先展示；可按车型（复兴、智能、动感、G/D/C/Z/T/K 等）、出发时段、同城站筛选，支持显示票价与匿名查余票；席别目录支持常量时间查询，提供车次 / 席别优先规则与在线选座。
- **⏰ 抢票**：定时抢票（等待起售）、捡漏、学生票；提交支持普通与**快速提交**（跳过检查用户/排队查询直接提交订单）；刷票间隔支持默认 3 秒、随机 2–6 秒、高频 1 秒（连续 15 次后回落默认）与自定义；提交失败的车次自动冻结，无票时自动查沿途车站并提示；右侧抢票清单、出票 / 候补成功横幅、历史提交记录。
- **🎫 候补**：订单与候补各自独立的状态机、策略与轮次上下文；支持普通 / 优先 / 强制候补、只候补不购票，可接受无座、增开列车，可选额外候补日期与截止兑现时间。
- **💳 支付**：普通订单、候补与直接唤起支付三条路径在等待公网 IP 状态合流，再进入收银台；公网 IP 经 STUN 预热并缓存 30 分钟。
- **🔔 通知与提醒**：邮件通知（简易 / 高级 SMTP、SSL）、Server酱微信通知（可发企业微信应用 / 手机）、自定义 Webhook 通知、提示音乐与出票成功横幅。
- **🌐 网络小工具**：CDN 节点调度（可选「DNS ECS」默认方案：按省份 + 运营商的代表网段发送带 EDNS Client Subnet 的 UDP DNS 查询，或「HTTP DNS」备选方案：按同网段代表客户端 IP 走 HTTP 80 接口；地域仅为建议值，实际分配到的节点以 CDN 调度结果为准；支持测速与证书校验，本地 CONNECT 代理仅监听 127.0.0.1、不改 Host/SNI）；NTP 校时；时延统计折线图、异常统计柱状图；运行日志与起售查询。
- **🎨 外观**：浅色 / 深色 / 跟随系统主题，顶栏可选多组渐变配色（设置 → 外观，小图预览点选）；清除配置入口集中在文件菜单，一键恢复默认。
- **🔄 更新链路**：升级包下载、校验与回滚对账已实现；更新服务尚未部署，客户端当前默认不发起更新检查。

## 📦 快速开始

### 📥 获取预编译包

[GitHub Releases](https://github.com/zezeez/12306-yunying/releases) 提供由发布流水线自动构建的产物：

| 平台 | 产物 | 说明 |
| --- | --- | --- |
| Windows | `yuny-<version>-win64.zip` | 含 `cdnproxy.exe`、`7za.exe`，解压即用 |
| macOS | `yuny.dmg` | Universal 二进制，Intel 与 Apple Silicon 都能跑 |
| Linux | `yuny-x86_64.AppImage` | 附 `.sha256sum` 校验文件 |

发布流水线会在打包前，于三个平台执行全部测试与静态门禁；未通过的提交不会产生发布产物。发布包里的 `cdnproxy` 与 `7za` 是运行期助手，请和主程序放在同一目录。

### 🔧 从源码构建
**环境要求**

| 依赖 | 说明 |
| --- | --- |
| Qt | `6.12.1`（CI 目标版本与本地已验证版本一致），需 `qtcharts`、`qtmultimedia` 模块；详见 [`docs/qt-toolchain.md`](docs/qt-toolchain.md) |
| 编译器 | MSVC 2022 / MinGW 15 / GCC / Clang，需支持 C++17 |
| Python | 3.x，运行静态门禁与现状清单脚本时使用 |

顶层 `yunying.pro` 是 `SUBDIRS` 工程，构建顺序固定为 `corelib → netlib → applib（与 cdnproxy）→ app → tests`（app 层实现统一编入静态库 `applib`，主程序与测试共享链接）：

```bash
git clone https://github.com/zezeez/12306-yunying.git
cd 12306-yunying

qmake yunying.pro CONFIG+=release CONFIG-=debug_and_release
make -j8          # Windows (MSVC): nmake；Windows (MinGW): mingw32-make
```

构建完成后，Windows（MSVC）的产物在 `src/app/release/yuny.exe`；Unix / MinGW 单配置构建在 `src/app/yuny`（MinGW 为 `yuny.exe`）。`cdnproxy` 会自动落在主程序同目录（MSVC 多配置在 `src/app/release/`，MinGW 单配置在 `src/app/`）。

一键脚本支持 Windows（MinGW / MSVC）、Linux 与 macOS，完成「qmake 配置 → 编译 → 全量测试 → 全部静态门禁」。默认自动检测工具链（Windows 上同时装有 MinGW/MSVC 两套 Qt 时优先 MinGW，也可指定）：

```bash
scripts/build.sh                                    # 自动检测工具链
TOOLCHAIN=msvc scripts/build.sh                     # 强制 MSVC（自动探测 VS / Windows SDK，无需 vcvars）
TOOLCHAIN=mingw QT_DIR=/path/to/qt MINGW_DIR=/path/to/mingw scripts/build.sh
CONFIG=debug scripts/build.sh                       # 启用 Q_ASSERT 的调试构建
INCREMENTAL=1 scripts/build.sh                      # 纯增量构建，不执行 qmake；配置过期会提示改用 QMAKE=1
QMAKE=1 scripts/build.sh                            # 保留 .obj 强制刷新全部 Makefile 后增量补编
SKIP_BUILD=1 scripts/build.sh                       # 跳过编译与测试，只跑静态门禁
scripts/build.sh -h                                 # 查看全部环境变量与用法说明（支持 --help）
```

可用 `BUILD_DIR` 指定构建目录（默认 `build-${CONFIG}`，混用 MinGW/MSVC 时脚本会拒绝复用旧目录）、`JOBS` 控制并行度（MSVC 下转为 `CL=/MP` 并行编译）、`PYTHON` 指定解释器。编译告警策略：MinGW 与 Unix 下零告警才通过（当前基线为零告警），MSVC 下因 `/W4` 历史告警尚未清零默认只统计不判失败（`ALLOW_WARNINGS=0` 可收紧）。

> 📌 **构建小贴士**：所有 `.pro` / `.pri` 文件必须是纯 ASCII——Windows 上 qmake 按本地代码页读取，中文注释会导致整份工程被解析为空。新增或删除源文件后记得重新执行 `qmake`；旧的构建目录如果残留了过期 Makefile，换一个干净的构建目录最省事。

### ✅ 验证构建

```bash
make check                       # Windows (MSVC): nmake check
python scripts/run_gates.py      # 部分 Windows 环境需使用 python3
```

- 🧪 **测试**：套件数以 [`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md) 为准（权威源 `tests/tests.pro` 的 `SUBDIRS`），用例数由 `scripts/build.sh` 的全量测试环节输出 `Totals:` 统计，不在 README 固化历史值。
- 🚧 **门禁**：数量以 [`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md) 为准，清单唯一维护在 [`scripts/gates.txt`](scripts/gates.txt)；本地脚本、CI 与发布流水线读取同一份文件。
- 🔎 **覆盖范围**：分层依赖、契约载荷、凭据与日志脱敏、配置写入口与类型转换、登录 / 订单 / 支付状态机形状、席别查询复杂度、站名补全结构、运行日志诊断契约、Qt 控件所有权与余票查询 Cookie 三态等约束。

## 🧱 代码结构

```text
.
├── include/                # core/、net/、app/ 的公共头文件
├── src/
│   ├── core/               # corelib：领域模型、配置、协议、选择算法、状态机（静态库）
│   ├── net/                # netlib：HTTP 传输、12306 协议域、对 app 的契约面（静态库）
│   └── app/                # yuny：界面、应用编排、通知与升级（可执行文件）
├── cdnproxy/               # CDN 节点调度用的本地 CONNECT 代理助手
├── tools/stun-test/        # 独立的 STUN 连通性验证工具
├── lib/                    # 内置库：SM4、base64、SMTP、NTP、DNS、qt-notify 等
├── music/                  # 内置提示音乐
├── tests/                  # 按 core/、net/、app/ 分组的 QtTest 套件
├── scripts/                # 一键构建、静态门禁、工程现状清单生成
├── docs/                   # 架构说明、重构计划、工程现状
├── resources/              # 图标、QSS 与 UI 资源
└── yunying.pro             # 顶层 SUBDIRS 工程
```
## 🧩 架构与约束

依赖方向单向不可逆：

```text
app  ──▶  net  ──▶  core
```

- **core**：纯逻辑，仅依赖 QtCore；承载配置、会话、报文解析、选车算法与流程状态机，不得出现界面或网络类型。
- **net**：HTTP 传输、12306 协议域与并发；只依赖 core 与 QtNetwork / QtXml，对 app 暴露类型化的事实信号，不传递 UI 命令。
- **app**：界面与应用级编排；`src/app/main.cpp` 是唯一组合根，负责装配各层。
- **线程边界**：界面线程与网络线程分离，跨线程只传不可变配置快照与「事实」信号。

这些约束由 `scripts/check_layers.py`、`scripts/check_net_contract.py` 等门禁在 CI 中强制执行。

## 🔐 隐私与数据说明

- **个人数据仅存本地**：账号、密码、Cookie、乘车人信息、订单记录与程序配置等个人数据只保存在本机（程序配置目录与本地运行日志），不会上传给项目作者，也不会在后台向任何第三方服务器或平台上报。项目作者不运营任何接收客户端数据的服务。
- **仅与 12306 服务器交互**：除下方由你主动开启的可选通知与网络辅助功能外，登录、查票、候补、下单与支付只访问 12306 官方服务器（`kyfw.12306.cn`、`epay.12306.cn` 等），不经过任何中转或代理服务器；CDN 调度用的本地 CONNECT 代理也仅监听 `127.0.0.1`。
- **由你主动开启的可选通知**：启用邮件通知后，出票通知内容（含车次、乘客姓名、订单号等）会经你配置的 SMTP 服务器发送给你填写的收件人；启用 Server酱微信通知后，通知内容会发送到 Server酱（`sctapi.ftqq.com`）。这些渠道需要你自行填写配置并开启，不开启就不会发送，也不会同步到项目作者处。
- **网络辅助功能**：CDN 节点调度默认通过 UDP 53 向公共 DNS（腾讯 DNSPod `119.29.29.29`、阿里 `223.5.5.5`）发送带 EDNS Client Subnet 的解析请求；若选择备选的 HTTP DNS，则向 `119.29.29.29:80` 发送带所选地域代表客户端 IP 的免鉴权解析请求。另有 IP 归属与运营商查询（按序回退 `ip-api.com` → `ipwho.is` → `ipinfo.io`，结果拼为「区域 - 城市 · 运营商」）；NTP 校时与支付前的 STUN 公网 IP 探测会访问你配置或内置的公共 NTP / STUN 服务器。这些请求只交换域名解析、IP 与时间等必要技术信息，不包含账号、密码、Cookie 或乘车人资料。
- **更新检查**：更新服务尚未部署，客户端当前默认不发起任何更新检查或联网上报。

## 💡 小提示

- ⏱️ 刷票间隔别拉得太激进，过短的查询间隔容易触发甚至封禁 IP。
- 🎫 抢票和候补可以同时进行，互不冲突；遇到区间限售时，优先考虑候补更稳妥。
- 💰 候补订单的生效时间以**支付时间**计算，不是下单时间，抢到候补后记得第一时间支付。
- 🌐 开售时如果本地 CDN 很卡，可以试试在「CDN 节点调度」里换个省份或运营商，让 CDN 重新调度；实际分配到的节点由调度结果决定，延迟也可能高一些。
- 🧭 更多抢票与候补的经验思考，见 [`docs/notes/LittleSummary.md`](docs/notes/LittleSummary.md)。

## 📚 文档

- 🧭 [架构说明](docs/ARCHITECTURE.md) — 分层规则、线程模型、关键决策与已知债务
- 🗺️ [重构执行计划](docs/REFACTOR_PLAN.md) — 逐批次的改造清单
- 📋 [工程现状清单](docs/PROJECT_STATUS.md) — 套件数、门禁数等可生成指标的事实来源
- 🛠️ [Qt 工具链版本](docs/qt-toolchain.md) — Qt / MinGW 版本的单一事实源
- 💡 [抢票与候补的一些思考](docs/notes/LittleSummary.md) — 开售、候补与 CDN 选择的经验笔记

## 📖 Wiki

更详细的使用说明、常见问题与操作指引见项目 [Wiki](https://github.com/zezeez/12306-yunying/wiki)（含用户手册）。使用中有新的经验或踩坑记录，也欢迎直接补充到 Wiki。

## 🤝 参与贡献

1. Fork 仓库，从当前开发分支建立特性分支。
2. 修改后本地验证：`make check`（或 `nmake check`）与 `python scripts/run_gates.py`。
3. 代码格式参考仓库中的 [`.clang-format`](.clang-format) 与 [`.clang-tidy`](.clang-tidy)。
4. 提交信息使用 `feat:` / `fix:` / `refactor:` / `docs:` / `test:` / `ci:` 前缀，并说明改动动机。
5. PR 中写明 Qt 版本、编译器、验证命令与结果。

报告问题时请附复现步骤与环境信息（操作系统、Qt / 编译器版本）；不要粘贴真实账号、密码、Cookie 或完整抓包内容 🛡️

## 📜 许可证

本项目以 [GNU General Public License v3.0](LICENSE) 发布 📖。若自行发布、分发修改版，或在其他软件中包含本项目组件，请确保采用与 GPLv3 兼容的许可证。
