# 工程现状清单

> 本文件由 `python scripts/project_status.py --write` 生成，请勿手工编辑。
>
> 架构文档（`docs/ARCHITECTURE.md`）里的量化断言以本文件为准。
> 这份清单存在的理由：评审 finding 14 指出文档里的数字没有生成机制，
> 正在退化成不可信的「历史快照」。

生成时的提交：`2914c5b`

## 测试

- 测试套件数：**27**（权威源 `tests/tests.pro` 的 SUBDIRS）
  - `app`
  - `app/completer`
  - `app/notify`
  - `app/rollback`
  - `app/secret`
  - `app/smtp`
  - `app/widgets`
  - `core/analysis`
  - `core/clock`
  - `core/config`
  - `core/configrules`
  - `core/description`
  - `core/ed25519`
  - `core/loginfsm`
  - `core/orderflow`
  - `core/parser`
  - `core/payflow`
  - `core/protocol`
  - `core/requestparams`
  - `core/sm4`
  - `core/update`
  - `core/updateinstall`
  - `net/cdn`
  - `net/download`
  - `net/endpoints`
  - `net/net`
  - `net/stun`
- 未接线测试套件：**0**

> 用例数不写在这里：它需要真正跑一遍测试才有意义，
> 由 `scripts/build.sh` 的测试环节输出 `Totals:` 统计。

## 静态门禁

- 门禁数量：**42**（清单唯一来源：`scripts/gates.txt`）

## 体量被盯住的文件

| 文件 | 行数 |
| --- | ---: |
| `src/app/shell/mainwindow.cpp` | 1597 |
| `include/app/shell/mainwindow.h` | 269 |
| `src/app/views/dialogs/settingdialog.cpp` | 219 |
| `include/app/views/dialogs/settingdialog.h` | 100 |
| `src/app/views/dialogs/settings/settingspage.cpp` | 20 |
| `include/app/views/dialogs/settings/settingspage.h` | 54 |
| `src/app/views/dialogs/settings/generalsettingspage.cpp` | 366 |
| `include/app/views/dialogs/settings/generalsettingspage.h` | 47 |
| `src/app/views/dialogs/settings/grabsettingspage.cpp` | 291 |
| `include/app/views/dialogs/settings/grabsettingspage.h` | 35 |
| `src/app/views/dialogs/settings/candidatesettingspage.cpp` | 264 |
| `include/app/views/dialogs/settings/candidatesettingspage.h` | 39 |
| `src/app/views/dialogs/settings/notifysettingspage.cpp` | 375 |
| `include/app/views/dialogs/settings/notifysettingspage.h` | 38 |
| `src/app/views/dialogs/settings/wxnotifysettingspage.cpp` | 121 |
| `include/app/views/dialogs/settings/wxnotifysettingspage.h` | 33 |
| `src/app/views/dialogs/settings/paysettingspage.cpp` | 81 |
| `include/app/views/dialogs/settings/paysettingspage.h` | 31 |

## net 契约信号

- 契约头里的 `void ...(` 声明数（含信号与非信号方法）：**42**

> 事实信号与 UI 命令信号的逐条清单见 `docs/ARCHITECTURE.md` 的 net 契约一节。

