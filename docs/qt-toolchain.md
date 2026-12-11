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
| C++ 标准 | C++17 | 所有子工程一致 |

## 一致性契约

- `.github/workflows/build.yml`、`release.yml` 的 `version:` 必须等于「CI 目标版本」。
- `README.md` 环境表须同时列出「CI 目标版本」与「本地已验证版本」。
- `scripts/build.sh` 不再硬编码版本路径，从 PATH 探测（见文件头注释）。

修改版本时：先改本文件，再同步上述引用，最后跑
`python scripts/check_qt_version_consistency.py` 确认无漂移。
