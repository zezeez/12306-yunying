# Qt 工具链版本（单一来源）

> 本文件是 Qt / MinGW 版本的**唯一事实源**。CI workflow、`build.sh`、README 引用的版本
> 必须与这里一致；`scripts/check_qt_version_consistency.py` 门禁负责校验，漂移即失败。

## 版本声明

| 项 | 值 | 说明 |
| --- | --- | --- |
| Qt（CI 目标版本） | `6.12.1` | build.yml / release.yml 统一使用 |
| Qt（本地已验证版本） | `6.12.1` | 实测可编译通过（2026-12-11），与 CI 一致 |
| MinGW（本地已验证版本） | `15.1.0` | 与 Qt 6.12.1 配套 |
| Qt 模块 | `qtcharts`、`qtmultimedia` | 全部构建路径必需 |
| CI 安装 action | `jurplel/install-qt-action@v4` | v3 内置 aqt 3.1.x 认不出 Qt 6.12 的 `qt6_6121_msvc2022_64` 新布局 |
| CI aqtinstall | git 源 `aqtinstall@f577008`（显式 `aqtsource`） | **PyPI 最新 3.3.0（2025-06）不支持 Qt 6.11+ 按架构拆分的新仓库布局**；修复在 2026-03/09 的 master commit，尚未发版，故固定到 commit 安装 |
| Windows MSVC | 2022（v143，`toolset: 14.4`） | Qt 6.12.1 官方只提供 msvc2022_64，无 msvc2019 |
| C++ 标准 | C++17 | 所有子工程一致 |

## 一致性契约

- `.github/workflows/build.yml`、`release.yml` 的 `version:` 必须等于「CI 目标版本」。
- `README.md` 环境表须同时列出「CI 目标版本」与「本地已验证版本」。
- `scripts/build.sh` 不硬编码 Qt 版本路径，从 `QT_DIR` / PATH / 常见安装根目录探测 qmake，
  并用 `qmake -query QMAKE_SPEC` 区分 MinGW（`win32-g++`）、MSVC（`win32-msvc`）与 Unix native；
  支持 `TOOLCHAIN=mingw|msvc|native` 显式指定。MSVC 侧直接探测 VS 目录（`VS_DIR` / `vswhere` /
  默认安装目录）与 Windows SDK 目录拼 `INCLUDE`/`LIB`，不依赖 `vcvars64.bat`。

修改版本时：先改本文件，再同步上述引用，最后跑
`python scripts/check_qt_version_consistency.py` 确认无漂移。
