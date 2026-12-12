#!/usr/bin/env python3
"""守住查询结果表格的刷新契约，防止"日志查到 N 趟、表格却空着"回潮。

2026-12-05 的现象：日志打出"共查询到 13 趟车次, 可预订 11 趟车次"，
QStandardItemModel 里也确有 13 行，但 QTableView 一行都不显示。

根因（已用最小 Qt 程序复现）：早期优化把 setRowCount 放在 blockSignals 之前，
重构拆出 TrainTableWidget 时顺序被颠倒成"先 blockSignals 再 setRowCount"。
QAbstractItemView 依赖模型的 rowsInserted 信号建立内部行缓存；行插入被屏蔽后
视图认为行数始终为 0（实测 indexAt 全部落在无效区、visualRect 高度为 -1），
即便 setUpdatesEnabled(true) 触发重绘也只是重画一个空视图。

修复后的契约（保留批量刷新性能，只要求顺序正确）：

  * setRowCount 必须出现在 blockSignals(true) 之前，让视图先收到 rowsInserted；
  * blockSignals(true/false) 必须成对出现；
  * setUpdatesEnabled(false/true) 必须成对出现。

第二道契约（2026-12-12）：刷新后车次列选中的"勾"必须还在。
showRows 无条件 setItem(new SortableTrainItem) 重建所有单元格，旧 item 上的
DecorationRole（勾）/ BackgroundRole（浅蓝底）随之丢失；刷新只改 knownTrains，
选中集合 trainSet 没变、不会再 emit trainsChanged，所以 controller 的 showRows
写完行后必须显式调一次 refreshSelectedRows()。

用法：
    python scripts/check_table_refresh.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
IMPL = "src/app/views/widgets/traintablewidget.cpp"
CONTROLLER = "src/app/presentation/traintablecontroller.cpp"


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return text


def show_rows_body(text: str, symbol: str = "TrainTableWidget::showRows") -> str:
    """截取 showRows 函数体（按大括号配对），避免误伤文件里其它位置。"""
    start = text.find(symbol)
    if start < 0:
        return ""
    brace = text.find("{", start)
    if brace < 0:
        return ""
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace + 1 : i]
    return text[brace + 1 :]


def main() -> int:
    parser = argparse.ArgumentParser(description="检查查询结果表格刷新契约")
    parser.add_argument("--root", default=str(ROOT), help="仓库根目录")
    args = parser.parse_args()
    root = Path(args.root).resolve()

    path = root / IMPL
    if not path.exists():
        print(f"FAIL: {IMPL}: 文件不存在")
        return 1

    body = show_rows_body(strip_comments(path.read_text(encoding="utf-8", errors="replace")))
    problems: list[str] = []

    if not body:
        problems.append(f"{IMPL}: 找不到 TrainTableWidget::showRows 函数体")

    row_count = re.search(r"setRowCount\s*\(", body)
    block_on = re.search(r"blockSignals\s*\(\s*true\s*\)", body)
    block_off = re.search(r"blockSignals\s*\(\s*false\s*\)", body)
    updates_off = re.search(r"setUpdatesEnabled\s*\(\s*false\s*\)", body)
    updates_on = re.search(r"setUpdatesEnabled\s*\(\s*true\s*\)", body)

    if not row_count:
        problems.append(f"{IMPL}: showRows 应写入 setRowCount")
    if not updates_off or not updates_on:
        problems.append(f"{IMPL}: showRows 应成对调用 setUpdatesEnabled(false/true)")

    if bool(block_on) != bool(block_off):
        problems.append(f"{IMPL}: blockSignals(true/false) 必须成对出现")
    if block_on and row_count:
        if row_count.start() > block_on.start():
            problems.append(
                f"{IMPL}: setRowCount 必须在 blockSignals(true) 之前，"
                "否则 rowsInserted 被吞掉，表格空白"
            )
        if block_off and block_off.start() < row_count.start():
            problems.append(f"{IMPL}: blockSignals(false) 不得出现在 setRowCount 之前")

    # 第二道契约：表格行被整体重建后，必须重刷选中行的"勾"。
    # 写入角色在 QStandardItem 上，showRows 的 setItem(new) 会把它们清掉；
    # 刷新只动 knownTrains 不动 trainSet，不会再发 trainsChanged 触发重刷。
    controller = root / CONTROLLER
    if not controller.exists():
        problems.append(f"{CONTROLLER}: 文件不存在")
    else:
        controller_body = show_rows_body(
            strip_comments(controller.read_text(encoding="utf-8", errors="replace")),
            "TrainTableController::showRows",
        )
        if not controller_body:
            problems.append(f"{CONTROLLER}: 找不到 TrainTableController::showRows 函数体")
        if "m_writer->showRows" not in controller_body:
            problems.append(f"{CONTROLLER}: showRows 应调用 m_writer->showRows")
        if "refreshSelectedRows" not in controller_body:
            problems.append(
                f"{CONTROLLER}: showRows 写行后必须调用 refreshSelectedRows，"
                "否则刷新后车次列的勾丢失"
            )

    if problems:
        print("FAIL: 查询结果表格刷新契约被破坏")
        for item in problems:
            print("  " + item)
        return 1

    print("OK: showRows 先插入行再屏蔽信号，且刷新后重刷选中标记，表格可正常渲染")
    return 0


if __name__ == "__main__":
    sys.exit(main())
