#!/usr/bin/env python3
"""守住 Qt widget 的所有权契约，防止 0xc0000374 堆损坏回潮。

2026-12-05 的崩溃根因：MultiAreaLabel 把值成员 QGridLayout 通过 layout()
暴露给 paysettingspage，后者用 addLayout() 把它交给 Qt 布局树。布局树析构
时 deleteAll() 对这个内嵌对象地址调用 operator delete，ucrtbased 的
CrtIsValidHeapPointer 校验失败，ntdll 上报 STATUS_HEAP_CORRUPTION。

修复后的契约：

  * MultiAreaLabel 不得再持有值语义的 QLayout（必须堆分配并由 widget 的
    setLayout 掌握所有权）；
  * 布局项 widget 一律 new 时挂 this 父树，析构函数不得再手动 delete；
  * paysettingspage 必须用 addWidget 把整个 MultiAreaLabel 加进布局，
    不得再 addLayout 它的内部布局；
  * show/hide 必须显式调用 QWidget 基类版本，避免 widget 在布局中留空位。

用法：
    python scripts/check_widget_ownership.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

FILES = {
    "header": "include/app/views/widgets/customlabel.h",
    "impl": "src/app/views/widgets/customlabel.cpp",
    "pay_page": "src/app/views/dialogs/settings/paysettingspage.cpp",
}

# 值语义布局成员：对象内嵌地址被交给 Qt 布局树 delete 就会堆损坏。
FORBIDDEN = {
    "header": [
        (r"\bQGridLayout\s+\w+\s*;", "值语义的 QGridLayout 成员"),
        (r"\bQ(?:V|H|Form|Box)?Layout\s+\w+\s*;", "值语义的 QLayout 成员"),
    ],
    "impl": [
        (r"delete\s+areaList\[", "对父树管理的 areaList 手动 delete"),
        (r"return\s*&\s*gridlayout", "把内嵌布局地址暴露出去"),
    ],
    "pay_page": [
        (r"addLayout\s*\(\s*\w*mlabel\w*->layout", "把 MultiAreaLabel 内部布局交给 addLayout"),
    ],
}

REQUIRED = {
    "header": [
        (r"QGridLayout\s*\*\s*gridlayout", "堆分配的布局成员"),
    ],
    "impl": [
        (r"gridlayout\s*=\s*new\s+QGridLayout\s*\(\s*this\s*\)", "布局挂到本 widget 父树"),
        (r"setLayout\s*\(\s*gridlayout\s*\)", "widget 掌握布局所有权"),
        (r"new\s+CheckedLabel\s*\(\s*this\s*\)", "格子 label 挂到本 widget 父树"),
        (r"QWidget::show\s*\(\s*\)", "显示整块 widget"),
        (r"QWidget::hide\s*\(\s*\)", "隐藏整块 widget"),
    ],
    "pay_page": [
        (r"addWidget\s*\(\s*mlabel\s*\)", "把整个 MultiAreaLabel 加进布局"),
    ],
}


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def main() -> int:
    parser = argparse.ArgumentParser(description="检查 Qt widget 所有权契约")
    parser.add_argument("--root", default=str(ROOT), help="仓库根目录")
    args = parser.parse_args()
    root = Path(args.root).resolve()

    texts: dict[str, str] = {}
    problems: list[str] = []
    for key, rel in FILES.items():
        path = root / rel
        if not path.exists():
            problems.append(f"{rel}: 文件不存在")
            texts[key] = ""
            continue
        texts[key] = strip_comments(path.read_text(encoding="utf-8", errors="replace"))

    for key, rules in FORBIDDEN.items():
        text = texts.get(key, "")
        for pattern, label in rules:
            for match in re.finditer(pattern, text):
                line = text[: match.start()].count("\n") + 1
                problems.append(f"{FILES[key]}:{line}: 不应出现{label}")

    for key, rules in REQUIRED.items():
        text = texts.get(key, "")
        for pattern, label in rules:
            if not re.search(pattern, text):
                problems.append(f"{FILES[key]}: 缺少{label}")

    if problems:
        print("FAIL: Qt widget 所有权契约被破坏（堆损坏风险）")
        for item in problems:
            print("  " + item)
        return 1

    print("OK: MultiAreaLabel 布局由 Qt 父树管理，无值成员布局外泄")
    return 0


if __name__ == "__main__":
    sys.exit(main())
