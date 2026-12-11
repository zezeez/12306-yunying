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


# E14：原来的门禁只盯死 3 个文件，新增控件里的值语义 QLayout 成员与手动
# delete 父树管理的布局是盲区。规则改为按"控件类型"覆盖 include/app/views/
# 与 src/app/views/ 下的全部头文件/实现：任何控件类都不许持有值语义布局
# 成员，也不许手动 delete 一个布局对象。
RE_VALUE_LAYOUT_MEMBER = re.compile(
    r"^\s*Q(?:Grid|VBox|HBox|Form|Box|Stacked)?Layout\s+[A-Za-z_]\w*\s*;",
    re.MULTILINE,
)
# 显式 delete 一个布局指针（含 deleteLater 之外的手动释放）；栈上值语义
# 布局不需要 delete，故命中即是误用。
RE_MANUAL_LAYOUT_DELETE = re.compile(
    r"\bdelete\s+[A-Za-z_]\w*(?:layout|Layout)\w*\s*;"
)


def scan_all_views(root: Path) -> list[str]:
    """按控件类型扫描 views/ 下所有头/实现，返回违规描述。"""
    problems: list[str] = []
    roots = (root / "include/app/views", root / "src/app/views")
    for base in roots:
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            if path.suffix not in (".h", ".hpp", ".cpp"):
                continue
            rel = path.relative_to(root).as_posix()
            text = strip_comments(path.read_text(encoding="utf-8", errors="replace"))
            # 值语义成员只在头文件里声明；.cpp 里的栈上值语义布局（如局部
            # QHBoxLayout）由栈回收，不是成员，不应误报。
            if path.suffix in (".h", ".hpp"):
                for m in RE_VALUE_LAYOUT_MEMBER.finditer(text):
                    line = text[:m.start()].count("\n") + 1
                    problems.append(f"{rel}:{line}: 控件持有值语义的 QLayout 成员")
            for m in RE_MANUAL_LAYOUT_DELETE.finditer(text):
                line = text[:m.start()].count("\n") + 1
                problems.append(f"{rel}:{line}: 手动 delete 由父树管理的布局")
    return problems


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

    # E14：按控件类型覆盖全部 views 文件。
    problems.extend(scan_all_views(root))

    if problems:
        print("FAIL: Qt widget 所有权契约被破坏（堆损坏风险）")
        for item in problems:
            print("  " + item)
        return 1

    print("OK: MultiAreaLabel 布局由 Qt 父树管理，无值成员布局外泄")
    return 0


if __name__ == "__main__":
    sys.exit(main())
