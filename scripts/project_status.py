#!/usr/bin/env python3
"""生成「工程现状清单」：docs/ARCHITECTURE.md 里引用的量化断言的事实来源。

评审 finding 14 指出：架构文档里的量化断言（"9 个测试套件、178 个用例"、
"MainWindow 665 行"）没有生成机制，正在变成不可信的"历史快照"。

这份清单把当前可机器核对的数字集中生成出来，与 ARCHITECTURE.md 并排放。
任何人改动代码后重跑本脚本即可更新，不需要手工数。

用法：
    python scripts/project_status.py            # 打印清单
    python scripts/project_status.py --write   # 写回 docs/PROJECT_STATUS.md
    python scripts/project_status.py --check   # CI 用：清单过期则非零退出
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

# 计入"主窗口体量"的文件：只看实现与头文件。
MAINWINDOW = ("src/app/shell/mainwindow.cpp", "include/app/shell/mainwindow.h")
SETTINGDIALOG = ("src/app/views/dialogs/settingdialog.cpp", "include/app/views/dialogs/settingdialog.h")
# 设置页已按页签拆成六个分区：壳之外，各分区单独盯行数。
SETTINGS_PAGES = (
    "src/app/views/dialogs/settings/settingspage.cpp",
    "include/app/views/dialogs/settings/settingspage.h",
    "src/app/views/dialogs/settings/generalsettingspage.cpp",
    "include/app/views/dialogs/settings/generalsettingspage.h",
    "src/app/views/dialogs/settings/grabsettingspage.cpp",
    "include/app/views/dialogs/settings/grabsettingspage.h",
    "src/app/views/dialogs/settings/candidatesettingspage.cpp",
    "include/app/views/dialogs/settings/candidatesettingspage.h",
    "src/app/views/dialogs/settings/notifysettingspage.cpp",
    "include/app/views/dialogs/settings/notifysettingspage.h",
    "src/app/views/dialogs/settings/wxnotifysettingspage.cpp",
    "include/app/views/dialogs/settings/wxnotifysettingspage.h",
    "src/app/views/dialogs/settings/paysettingspage.cpp",
    "include/app/views/dialogs/settings/paysettingspage.h",
)

# 文档里点名的"上帝类"，行数变化时应当被看见。
WATCHED_FILES = MAINWINDOW + SETTINGDIALOG + SETTINGS_PAGES


def count_lines(path: Path) -> int:
    if not path.exists():
        return -1
    with path.open(encoding="utf-8", errors="replace") as fh:
        return sum(1 for _ in fh)


def list_test_suites(root: Path) -> list[str]:
    """列出测试套件（以 tests/<层>/<套件>/x.pro 为准）。

    不按构建目录 glob —— 那里会残留旧结构的 exe。
    """
    tests_root = root / "tests"
    if not tests_root.is_dir():
        return []
    suites = []
    for pro in sorted(tests_root.rglob("*.pro")):
        rel = pro.relative_to(tests_root)
        if len(rel.parts) >= 2:
            suites.append(str(rel.parent).replace("\\", "/"))
    return sorted(set(suites))


def count_gates(root: Path) -> int:
    """静态门禁数量：清单只有一份（scripts/gates.txt）。"""
    gates_file = root / "scripts" / "gates.txt"
    if not gates_file.exists():
        return 0
    count = 0
    for raw in gates_file.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if line and not line.startswith("#"):
            count += 1
    return count


def count_qt_signals(root: Path) -> int:
    """net 契约里的信号总数（事实 vs UI 命令的对照见 finding 15）。"""
    contracts = root / "include" / "net" / "contracts"
    if not contracts.is_dir():
        return 0
    total = 0
    for header in sorted(contracts.glob("*.h")):
        text = header.read_text(encoding="utf-8", errors="replace")
        total += len(re.findall(r"^\s*void\s+\w+\s*\(", text, re.MULTILINE))
    return total


def git_revision(root: Path) -> str:
    try:
        out = subprocess.run(
            ["git", "rev-parse", "--short", "HEAD"],
            cwd=root, capture_output=True, text=True, encoding="utf-8", errors="replace",
        )
        return out.stdout.strip() or "未知"
    except Exception:
        return "未知"


# 「生成时的提交」这一行是溯源信息，不是代码现状。
#
# 它必须参与比对吗？不能——否则会死锁：清单里记着生成时的 HEAD，
# 把这份清单提交进去又改变了 HEAD，下一次校验必然判定"过期"，
# 于是永远提交不了一份能让门禁通过的清单。
#
# 代码现状（套件数、门禁数、被盯住文件的行数、契约声明数）才是
# 门禁要守的东西；提交号只是"这份清单是什么时候生成的"。
REVISION_LINE = re.compile(r"^生成时的提交：.*$", re.MULTILINE)


def comparable(text: str) -> str:
    """比对用的正文：去掉溯源行。"""
    return REVISION_LINE.sub("", text)


def build_status(root: Path) -> str:
    suites = list_test_suites(root)
    lines: list[str] = []
    lines.append("# 工程现状清单")
    lines.append("")
    lines.append("> 本文件由 `python scripts/project_status.py --write` 生成，请勿手工编辑。")
    lines.append(">")
    lines.append("> 架构文档（`docs/ARCHITECTURE.md`）里的量化断言以本文件为准。")
    lines.append("> 这份清单存在的理由：评审 finding 14 指出文档里的数字没有生成机制，")
    lines.append("> 正在退化成不可信的「历史快照」。")
    lines.append("")
    lines.append(f"生成时的提交：`{git_revision(root)}`")
    lines.append("")
    lines.append("## 测试")
    lines.append("")
    lines.append(f"- 测试套件数：**{len(suites)}**")
    for suite in suites:
        lines.append(f"  - `{suite}`")
    lines.append("")
    lines.append("> 用例数不写在这里：它需要真正跑一遍测试才有意义，")
    lines.append("> 由 `scripts/build.sh` 的测试环节输出 `Totals:` 统计。")
    lines.append("")

    lines.append("## 静态门禁")
    lines.append("")
    lines.append(f"- 门禁数量：**{count_gates(root)}**（清单唯一来源：`scripts/gates.txt`）")
    lines.append("")

    lines.append("## 体量被盯住的文件")
    lines.append("")
    lines.append("| 文件 | 行数 |")
    lines.append("| --- | ---: |")
    for rel in WATCHED_FILES:
        lines.append(f"| `{rel}` | {count_lines(root / rel)} |")
    lines.append("")

    lines.append("## net 契约信号")
    lines.append("")
    lines.append(f"- 契约头里的 `void ...(` 声明数（含信号与非信号方法）：**{count_qt_signals(root)}**")
    lines.append("")
    lines.append("> 事实信号与 UI 命令信号的逐条清单见 `docs/ARCHITECTURE.md` 的 net 契约一节。")
    lines.append("")

    return "\n".join(lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description="生成工程现状清单")
    parser.add_argument("--root", default=None)
    parser.add_argument("--write", action="store_true", help="写回 docs/PROJECT_STATUS.md")
    parser.add_argument("--check", action="store_true", help="清单过期则非零退出")
    args = parser.parse_args()

    script_dir = Path(__file__).resolve().parent
    root = Path(args.root).resolve() if args.root else script_dir.parent
    content = build_status(root)
    target = root / "docs" / "PROJECT_STATUS.md"

    if args.write:
        target.write_text(content, encoding="utf-8", newline="\n")
        print(f"已写入 {target}")
        return 0

    if args.check:
        if not target.exists():
            print(f"缺少 {target}：请运行 python scripts/project_status.py --write")
            return 1
        current = target.read_text(encoding="utf-8")
        if comparable(current) != comparable(content):
            print(f"{target} 与代码现状不符：")
            print("请运行 python scripts/project_status.py --write 更新它。")
            return 1
        print(f"{target} 与代码现状一致")
        return 0

    print(content)
    return 0


if __name__ == "__main__":
    sys.exit(main())
