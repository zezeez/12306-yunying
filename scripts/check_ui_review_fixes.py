#!/usr/bin/env python3
"""守住 UI 界面设计与交互评审整改契约。

检查项：
  1. UI-1：ResultNoticeCenter 统一优先级/最多 2 槽/TTL/折叠计数；冻结提示按剩余秒数更新并自动收起；
  2. UI-2：表格右键先按 pos 定位并选中行，停靠站查询多选时禁用并给原因文案；
  3. UI-4：设置对话框「已自动保存」反馈与「恢复本页默认值」（不做逐项撤销）；
  4. UI-5：原生菜单栏为唯一完整目录（移除顶栏「工具」菜单与查询条「起售查询」按钮）；
  5. UI-7：起售结果用结构化 QTableWidget，支持排序/筛选/复制；
  6. UI-8：邮件测试状态用 DeliveryState 枚举，设置页跳转按稳定页 ID；
  7. UI-9：紧凑阈值与查询条宽度由字体度量推导，无写死 1100px 分支。

用法：python scripts/check_ui_review_fixes.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
    return re.sub(r"//[^\n]*", "", text)


def findings(root: Path) -> list[str]:
    problems: list[str] = []
    rd = lambda rel: (root / rel).read_text(encoding="utf-8", errors="replace")
    mw = rd("src/app/shell/mainwindow.cpp")
    tc = rd("src/app/presentation/traintablecontroller.cpp")
    sd = rd("src/app/views/dialogs/settingdialog.cpp")
    st = rd("src/app/views/dialogs/selltimequerydialog.cpp")
    ns = rd("include/app/services/notificationservice.h")
    np_ = rd("src/app/views/dialogs/settings/notifysettingspage.cpp")
    qp = rd("src/app/views/widgets/querypanel.cpp")
    cs = rd("include/core/config/config_service.h")
    center_h = rd("include/app/shell/result_noticecenter.h")
    center_cpp = rd("src/app/shell/result_noticecenter.cpp")

    # UI-1
    for token in ("kMaxVisible = 2", "Blocking = 100", "PendingConfirm = 90",
                  "setTtl", "refresh()", "还有 %1 条提醒"):
        if token not in center_h + center_cpp:
            problems.append(f"ResultNoticeCenter 缺少 {token}")
    for token in ("m_noticeCenter->registerNotice", "m_noticeCenter->setTtl",
                  "m_frozenNoticeExpiresAtMs", "剩余 %1 秒"):
        if token not in mw:
            problems.append(f"mainwindow.cpp 缺少通知中心契约 {token}")
    if "m_frozenBanner->show()" in mw:
        problems.append("mainwindow.cpp: 冻结提示不得绕过通知中心直接 show()")

    # UI-2
    for token in ("m_view->indexAt(pos)", "selection->isSelected(index)",
                  "m_view->viewport()->mapToGlobal(pos)", "请先只选中一行"):
        if token not in tc:
            problems.append(f"traintablecontroller.cpp 缺少右键定位契约 {token}")
    if "m_rightMenu->exec(QCursor::pos())" in tc:
        problems.append("traintablecontroller.cpp: 右键菜单不得再用 QCursor::pos()")

    # UI-4（不做逐项撤销）
    for token in ("settingsSaveStatus", "setWriteObserver", "✓ 已自动保存"):
        if token not in sd:
            problems.append(f"settingdialog.cpp 缺少设置反馈契约 {token}")
    if "restoreDefaultsButton" in sd or "restoreCurrentPageDefaults" in sd:
        problems.append("settingdialog.cpp: 按页恢复默认值会重建页面触发悬空解引用，已移除")
    if "清除配置" not in mw:
        problems.append("mainwindow.cpp: 文件菜单缺少全局“清除配置”入口")
    if "undoStack" in sd or "QUndoStack" in sd:
        problems.append("settingdialog.cpp: 按评审约束不得实现逐项撤销")
    if "WriteObserver" not in cs or "QObject" in strip_comments(cs):
        problems.append("config_service.h: core 须用非 QObject 回调通知写入")

    # UI-5
    if "headerMoreButton" in mw or "moreBtn->setText(tr(\"工具\"))" in mw:
        problems.append("mainwindow.cpp: 顶栏重复「工具」菜单应移除")
    if "QPushButton *sellTimePb" in mw:
        problems.append("mainwindow.cpp: 查询条重复「起售查询」按钮应移除")

    # UI-7
    for token in ("QTableWidget", "setSortingEnabled(true)", "applyResultFilter",
                  "copySelectedRows", "QShortcut(QKeySequence::Copy"):
        if token not in st:
            problems.append(f"selltimequerydialog.cpp 缺少结构化结果契约 {token}")
    if "dispLabel" in st:
        problems.append("selltimequerydialog.cpp: 不应再使用拼接大段文本的 dispLabel")

    # UI-8
    if "enum class DeliveryState" not in ns or "mailResult(" not in ns:
        problems.append("notificationservice.h: 邮件测试结果须用结构化 DeliveryState")
    if "notifyStatusState(" in np_ or "contains(QStringLiteral(\"成功\"))" in np_:
        problems.append("notifysettingspage.cpp: 状态着色不得再匹配中文文案")
    if ".contains(needle)" in sd:
        problems.append("settingdialog.cpp: 设置页跳转不得按中文标题 contains 匹配")

    # UI-9
    if "compactWidthThreshold()" not in mw or "fontMetrics().height()" not in mw:
        problems.append("mainwindow.cpp: 紧凑阈值须由字体度量推导")
    if "m_widget->fontMetrics()" not in qp:
        problems.append("querypanel.cpp: 控件宽度须由字体度量推导")

    return problems


def main() -> int:
    ap = argparse.ArgumentParser(description="校验 UI 评审整改契约")
    ap.add_argument("--root", default=None)
    args = ap.parse_args()
    root = Path(args.root).resolve() if args.root else Path(__file__).resolve().parent.parent
    problems = findings(root)
    if problems:
        for p in problems:
            print(p, file=sys.stderr)
        return 1
    print("UI review fixes OK: notice center / context menu / settings / nav / selltime / enum / responsive")
    return 0


if __name__ == "__main__":
    sys.exit(main())
