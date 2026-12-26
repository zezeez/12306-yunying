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

第三道契约（2026-12-20）：列拉伸必须与平台无关。精简模式拉伸余票摘要列，
完整模式摘要隐藏后才拉伸备注列；三处入口统一走 applyStretchColumn()，
不允许再把备注列写死为 Stretch。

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


def stretch_problems(controller_code: str) -> list[str]:
    """收紧列拉伸策略：精简模式拉伸余票摘要，完整模式才拉伸备注。

    历史上 applyColumnWidths()/setDetailMode()/restoreHeaderState() 都把
    EREMARKCOL 写死为 Stretch；表头状态恢复与平台字体度量又会让不同系统
    出现不同拉伸列。现在统一由 applyStretchColumn() 按显示模式收口。
    """
    problems: list[str] = []
    impl = show_rows_body(controller_code, "TrainTableController::applyStretchColumn")
    if not impl:
        return [f"{CONTROLLER}: 缺少 TrainTableController::applyStretchColumn() 函数体"]

    for fragment in ("sectionResizeMode", "QHeaderView::Interactive", "QHeaderView::Stretch",
                     "m_detailMode", "ESEATSUMMARYCOL", "EREMARKCOL", "isColumnHidden"):
        if fragment not in impl:
            problems.append(
                f"{CONTROLLER}: applyStretchColumn() 缺少 {fragment}，无法按显示模式选择拉伸列")

    for symbol in ("TrainTableController::setDetailMode",
                   "TrainTableController::restoreHeaderState",
                   "TrainTableController::applyColumnWidths"):
        body = show_rows_body(controller_code, symbol)
        if not body:
            problems.append(f"{CONTROLLER}: 找不到 {symbol} 函数体")
        elif "applyStretchColumn()" not in body:
            problems.append(f"{CONTROLLER}: {symbol} 必须调用 applyStretchColumn()")

    set_detail_body = show_rows_body(controller_code, "TrainTableController::setDetailMode")
    if set_detail_body and ("wasDetail" not in set_detail_body
                            or "previousStretchColumn" not in set_detail_body):
        problems.append(
            f"{CONTROLLER}: setDetailMode() 必须跳过上一模式被拉伸后的列宽，"
            "否则切回后备注列仍保留历史宽度")

    if "setSectionResizeMode(EREMARKCOL, QHeaderView::Stretch)" in controller_code:
        problems.append(f"{CONTROLLER}: 不得再把备注列写死为 Stretch")
    return problems


def selftest() -> bool:
    good = """
        void TrainTableController::applyStretchColumn() {
            for (int column = 0; column < ETRAINTABLECOLUMNENDTOTAL; ++column) {
                if (header->sectionResizeMode(column) == QHeaderView::Stretch) {
                    header->setSectionResizeMode(column, QHeaderView::Interactive);
                }
            }
            const int stretchColumn = (!m_detailMode && !m_view->isColumnHidden(ESEATSUMMARYCOL))
                                          ? ESEATSUMMARYCOL : EREMARKCOL;
            header->setSectionResizeMode(stretchColumn, QHeaderView::Stretch);
        }
        void TrainTableController::setDetailMode(bool detail) {
            const bool wasDetail = m_detailMode;
            const int previousStretchColumn = wasDetail ? EREMARKCOL : ESEATSUMMARYCOL;
            applyStretchColumn();
        }
        void TrainTableController::restoreHeaderState(const QByteArray &state) {
            applyStretchColumn();
        }
        void TrainTableController::applyColumnWidths() { applyStretchColumn(); }
    """
    if stretch_problems(good):
        print(f"SELFTEST: false positive on clean stretch policy: {stretch_problems(good)}")
        return False

    bad = good.replace(
        "applyStretchColumn();\n        }\n        void TrainTableController::restoreHeaderState",
        "header->setSectionResizeMode(EREMARKCOL, QHeaderView::Stretch);\n        }\n"
        "        void TrainTableController::restoreHeaderState")
    if not stretch_problems(bad):
        print("SELFTEST: missed hardcoded remark stretch in setDetailMode")
        return False

    good_pri = "contains(APP_WIDGET_TESTS, 1) {\n traintablewidget.cpp traintablecontroller.cpp\n}\n"
    good_tests = "void tableRefreshSelectionRemapAndSortStayConsistent() { RemarkSelectedRole sortByColumn setFlowActive(true) }"
    if coverage_problems(good_pri, good_tests):
        print("SELFTEST: false positive on clean runtime table test coverage")
        return False
    if not coverage_problems(good_pri.replace("traintablecontroller.cpp", ""), good_tests):
        print("SELFTEST: missed controller removed from APP_WIDGET_TESTS")
        return False
    if not coverage_problems(good_pri, good_tests.replace("RemarkSelectedRole", "")):
        print("SELFTEST: missed RemarkSelectedRole assertion removal")
        return False
    return True


def coverage_problems(pri_text: str, tests_text: str) -> list[str]:
    """M37：表格运行时刷新/选中重映射测试不得只停留在文档或静态子串门禁里。"""
    problems: list[str] = []
    start = pri_text.find("contains(APP_WIDGET_TESTS, 1)")
    end = pri_text.find("contains(SETTING_DIALOG_TESTS, 1)", start + 1) if start >= 0 else -1
    block = pri_text[start:end if end > 0 else None] if start >= 0 else ""
    for token in ("traintablewidget.cpp", "traintablecontroller.cpp"):
        if token not in block:
            problems.append(f"testcase.pri APP_WIDGET_TESTS 未编入 {token}（M37）")
    for token in ("tableRefreshSelectionRemapAndSortStayConsistent", "RemarkSelectedRole",
                  "sortByColumn", "setFlowActive(true)"):
        if token not in tests_text:
            problems.append(f"tst_widgets.cpp: 缺少表格运行时刷新回归要素 {token}（M37）")
    return problems


def main() -> int:
    if not selftest():
        return 1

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
        controller_code = strip_comments(controller.read_text(encoding="utf-8", errors="replace"))
        controller_body = show_rows_body(controller_code, "TrainTableController::showRows")
        if not controller_body:
            problems.append(f"{CONTROLLER}: 找不到 TrainTableController::showRows 函数体")
        if "m_writer->showRows" not in controller_body:
            problems.append(f"{CONTROLLER}: showRows 应调用 m_writer->showRows")
        if "refreshSelectedRows" not in controller_body:
            problems.append(
                f"{CONTROLLER}: showRows 写行后必须调用 refreshSelectedRows，"
                "否则刷新后车次列的勾丢失"
            )
        problems.extend(stretch_problems(controller_code))

    pri_path = root / "tests/testcase.pri"
    tests_path = root / "tests/app/widgets/tst_widgets.cpp"
    pri_text = pri_path.read_text(encoding="utf-8", errors="replace") if pri_path.exists() else ""
    tests_text = tests_path.read_text(encoding="utf-8", errors="replace") if tests_path.exists() else ""
    problems.extend(coverage_problems(pri_text, tests_text))

    if problems:
        print("FAIL: 查询结果表格刷新契约被破坏")
        for item in problems:
            print("  " + item)
        return 1

    print("OK: showRows 顺序、选中标记重刷与跨平台列拉伸策略均保持")
    return 0


if __name__ == "__main__":
    sys.exit(main())
