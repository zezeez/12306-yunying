# 工程现状清单

> 本文件由 `python scripts/project_status.py --write` 生成，请勿手工编辑。
>
> 架构文档（`docs/ARCHITECTURE.md`）里的量化断言以本文件为准。
> 这份清单存在的理由：评审 finding 14 指出文档里的数字没有生成机制，
> 正在退化成不可信的「历史快照」。

生成时的提交：`ba50d32`

## 测试

- 测试套件数：**28**（权威源 `tests/tests.pro` 的 SUBDIRS）
  - `app`
  - `app/completer`
  - `app/notify`
  - `app/rollback`
  - `app/secret`
  - `app/shell`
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

- 门禁数量：**60**（清单唯一来源：`scripts/gates.txt`）

