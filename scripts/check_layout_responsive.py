#!/usr/bin/env python3
"""守住布局与响应式契约（C 组 M4/M17/M19/M20/M21）。

  - M19：grabTicketPb 固定在结果区底部动作栏，不再放进可折叠的 listLayout；
    清单显隐由 syncListPanelVisibility() 按“宽度 + m_listUserVisible”统一推导，
    自动折叠不把“清单”偏好开关置为未勾选，并给一次性 Toast（提及 Ctrl+Enter）。
  - M17：摘要列角色/ToolTip/配色用 setDataIfChanged 写在文本守卫之外；
    applyShowType() 同步更新摘要 ToolTip；摘要默认列宽 280。
  - M20：DoubleListWidget 六箭头用 #iconButton 28×28、iconSize 20，并有键盘方向键与空列表提示。
  - M21：ElidedLabel 用 setHint() 合并完整文本与说明，不再被静态说明 setToolTip 覆盖。
  - M4：present() 区分区间真无车与筛选全隐藏（setFilteredEmptyPlaceholder 带“调整筛选”链接），
    查询失败走 setQueryError 错误占位。

用法：python scripts/check_layout_responsive.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def function_body(text: str, signature: str) -> str:
    pos = text.find(signature)
    if pos < 0:
        return ""
    start = text.find("{", pos)
    if start < 0:
        return ""
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
    return ""


def findings_from_texts(texts: dict[str, str]) -> list[str]:
    problems: list[str] = []
    mw = strip_comments(texts.get("mainwindow", ""))
    tw = strip_comments(texts.get("traintablewidget", ""))
    tc = strip_comments(texts.get("traintablecontroller", ""))
    dl = strip_comments(texts.get("doublelist", ""))
    sp = strip_comments(texts.get("selectionpanel", ""))
    qss = texts.get("qss", "")

    # M19
    if re.search(r"listLayout->addWidget\(\s*grabTicketPb", mw):
        problems.append("mainwindow.cpp: grabTicketPb 不得放进可折叠的 listLayout（M19）")
    if "grabActionBar" not in mw or not re.search(r"addWidget\(\s*grabTicketPb", mw):
        problems.append("mainwindow.cpp: grabTicketPb 未放入结果区固定动作栏 grabActionBar（M19）")
    sync = function_body(mw, "void MainWindow::syncListPanelVisibility")
    if not sync or "m_listPanel->setVisible(m_listUserVisible && !compact)" not in sync \
            or "m_listToggle->setChecked(m_listUserVisible)" not in sync \
            or "showToast" not in sync:
        problems.append("mainwindow.cpp syncListPanelVisibility(): 须按宽度+偏好统一推导并给提示（M19）")
    resize = function_body(mw, "void MainWindow::resizeEvent")
    if "syncListPanelVisibility(true)" not in resize or "m_listToggle->setChecked(false)" in resize:
        problems.append("mainwindow.cpp resizeEvent(): 必须走 syncListPanelVisibility 统一推导（M19）")
    restore = function_body(mw, "void MainWindow::restoreUiState")
    if "syncListPanelVisibility(" not in restore or "m_uiRestored = true" not in restore:
        problems.append("mainwindow.cpp restoreUiState(): 恢复后必须统一收敛清单显隐（M19）")

    # M17
    write_row = function_body(tw, "void TrainTableWidget::writeRow")
    if not write_row:
        problems.append("traintablewidget.cpp: 找不到 writeRow()")
    else:
        if "if (shownText(index) != summary)" in write_row:
            problems.append("traintablewidget.cpp writeRow(): 摘要角色写入不得包在文本守卫内（M17）")
        for role in ("ESEATSUMMARYPRICEROLE", "Qt::ToolTipRole", "Qt::WhatsThisRole"):
            if role not in write_row:
                problems.append(f"traintablewidget.cpp writeRow(): 摘要缺少角色 {role}（M17）")
    apply_show = function_body(tc, "void TrainTableController::applyShowType")
    if "j == ESEATSUMMARYCOL" not in apply_show or "ESEATSUMMARYPRICEROLE" not in apply_show:
        problems.append("traintablecontroller.cpp applyShowType(): 摘要分支未按独立角色切换（M17）")
    if not re.search(r"resizeSection\(ESEATSUMMARYCOL,\s*m_detailMode\s*\?\s*0\s*:\s*28\d\)", tc):
        problems.append("traintablecontroller.cpp applyColumnWidths(): 摘要默认列宽须约 280（M17）")

    # M20
    dl_ctor = function_body(dl, "DoubleListWidget::DoubleListWidget")
    for token in ('b->setObjectName(QStringLiteral("iconButton"))',
                  "b->setIconSize(QSize(20, 20))", "b->setFixedSize(28, 28)"):
        if token not in dl_ctor:
            problems.append(f"doublelistwidget.cpp: 箭头按钮缺少配置 {token}（M20）")
    if "Qt::Key_Right" not in function_body(dl, "bool DoubleListWidget::eventFilter"):
        problems.append("doublelistwidget.cpp: 缺少方向键移动支持（M20）")
    if "refreshEmptyHints" not in dl:
        problems.append("doublelistwidget.cpp: 缺少空列表占位刷新（M20）")
    if "QLabel#listEmptyHint" not in qss or "QFrame#grabActionBar" not in qss:
        problems.append("main.qss: 缺少 listEmptyHint 或 grabActionBar 样式（M19/M20）")

    # M21
    if "void ElidedLabel::setHint" not in sp or "m_candidateStatus->setToolTip(" in sp \
            or "m_payStatus->setToolTip(" in sp:
        problems.append("selectionpanel.cpp: 必须用 setHint 保留完整文本，不得静态 setToolTip 覆盖（M21）")

    # M4
    present = function_body(tc, "TrainTableController::present")
    if "setFilteredEmptyPlaceholder(" not in present or "setPlaceholder(tr(\"该区间暂无车次" not in present:
        problems.append("traintablecontroller.cpp present(): 未区分筛选全隐藏与区间真无车（M4）")
    set_qe = function_body(tc, "void TrainTableController::setQueryError")
    if "m_hasError = true;" not in set_qe:
        problems.append("traintablecontroller.cpp setQueryError(): 须设置错误态占位（M4）")
    ues = function_body(tc, "void TrainTableController::updateEmptyState")
    if "WA_TransparentForMouseEvents, !m_placeholderRich" not in ues:
        problems.append("traintablecontroller.cpp updateEmptyState(): 链接占位须可点击（M4）")

    # M40：Toast 首次弹出与队列切换后都必须定位到宿主底部居中，不得停在 (0,0)。
    parts = strip_comments(texts.get("parts", ""))
    reloc = function_body(parts, "void ToastPresenter::relocate")
    if "isVisible()" in reloc or "move(" not in reloc or "m_host->width()" not in reloc \
            or "m_host->height()" not in reloc:
        problems.append("mainwindow_parts.cpp relocate(): 不得按 isVisible 早退，须按宿主尺寸计算位置（M40）")
    sn = function_body(parts, "void ToastPresenter::showNow")
    show_at = sn.rfind("m_label->show()")
    rel_at = sn.rfind("relocate()")
    if show_at < 0 or rel_at < show_at:
        problems.append("mainwindow_parts.cpp showNow(): 须在 m_label->show() 之后调用 relocate()（M40）")

    # M41：applyShowType 跳过无效行（kInvalidRowSortKey）且读专用席别备份角色。
    ast = function_body(tc, "void TrainTableController::applyShowType")
    if "kInvalidRowSortKey" not in ast or "ETRAINTABLESORTROLE" not in ast or "continue;" not in ast:
        problems.append("traintablecontroller.cpp applyShowType(): 须跳过 kInvalidRowSortKey 无效行（M41）")
    if "ESEATPRICEBACKUPROLE" not in ast or "ESEATAVAILBACKUPROLE" not in ast \
            or "showPrice ? Qt::ToolTipRole" in ast:
        problems.append("traintablecontroller.cpp applyShowType(): 席别备份须用专用角色而非 ToolTipRole（M41）")
    tw = texts.get("traintablewidget", "")
    wr = function_body(tw, "void TrainTableWidget::writeRow")
    if "ESEATPRICEBACKUPROLE" not in wr or "ESEATAVAILBACKUPROLE" not in wr:
        problems.append("traintablewidget.cpp writeRow(): 须写入席别票价/余票备份角色（M41）")

    return problems


PATHS = {
    "mainwindow": "src/app/shell/mainwindow.cpp",
    "parts": "src/app/shell/mainwindow_parts.cpp",
    "traintablewidget": "src/app/views/widgets/traintablewidget.cpp",
    "traintablecontroller": "src/app/presentation/traintablecontroller.cpp",
    "doublelist": "src/app/views/widgets/doublelistwidget.cpp",
    "selectionpanel": "src/app/views/widgets/selectionpanel.cpp",
    "qss": "resources/qss/main.qss",
}


def findings(root: Path) -> list[str]:
    texts = {k: (root / rel).read_text(encoding="utf-8") for k, rel in PATHS.items()}
    return findings_from_texts(texts)


def selftest() -> bool:
    good = {
        "mainwindow": """
            void MainWindow::syncListPanelVisibility(bool allowToast) {
                m_listPanel->setVisible(m_listUserVisible && !compact);
                m_listToggle->setChecked(m_listUserVisible);
                showToast(m);
            }
            void MainWindow::resizeEvent(QResizeEvent *event) { syncListPanelVisibility(true); }
            void MainWindow::restoreUiState() { m_uiRestored = true; syncListPanelVisibility(false); }
            void f() { QHBoxLayout *l = new QHBoxLayout; l->addWidget(grabTicketPb); grabActionBar->setObjectName("grabActionBar"); }
        """,
        "parts": """
            void ToastPresenter::showNow(const S &m) { m_label->adjustSize(); m_label->show(); relocate(); m_label->raise(); }
            void ToastPresenter::relocate() { if (!m_label || !m_host) return; m_label->move(qMax(8, (m_host->width() - m_label->width()) / 2), qMax(8, m_host->height() - m_label->height() - 24)); }
        """,
        "traintablewidget": """
            void TrainTableWidget::writeRow() {
                setDataIfChanged(m_model, index, currentSummary, Qt::ToolTipRole);
                setDataIfChanged(m_model, index, summary, Qt::WhatsThisRole);
                setDataIfChanged(m_model, index, priceSummary, ESEATSUMMARYPRICEROLE);
                setDataIfChanged(m_model, index, p, ESEATPRICEBACKUPROLE);
                setDataIfChanged(m_model, index, a, ESEATAVAILBACKUPROLE);
            }
        """,
        "traintablecontroller": """
            TrainTablePresentInfo TrainTableController::present() {
                setFilteredEmptyPlaceholder(info.activeFilters);
                setPlaceholder(tr("该区间暂无车次，试试相邻日期或车站"));
            }
            void TrainTableController::setQueryError() { m_hasError = true; }
            void TrainTableController::updateEmptyState() { m_emptyLabel->setAttribute(Qt::WA_TransparentForMouseEvents, !m_placeholderRich); }
            void TrainTableController::applyShowType() { if (m_model->data(m_model->index(i, ETRAINNOCOL), ETRAINTABLESORTROLE).toLongLong() == kInvalidRowSortKey) continue; int role = showPrice ? ESEATPRICEBACKUPROLE : ESEATAVAILBACKUPROLE; if (j == ESEATSUMMARYCOL) { x(ESEATSUMMARYPRICEROLE); } }
            void TrainTableController::applyColumnWidths() { header->resizeSection(ESEATSUMMARYCOL, m_detailMode ? 0 : 280); }
        """,
        "doublelist": """
            DoubleListWidget::DoubleListWidget() {
                b->setObjectName(QStringLiteral("iconButton"));
                b->setIconSize(QSize(20, 20));
                b->setFixedSize(28, 28);
                refreshEmptyHints();
            }
            bool DoubleListWidget::eventFilter() { if (k == Qt::Key_Right) {} return false; }
        """,
        "selectionpanel": "void ElidedLabel::setHint(const QString &h) { m_hint = h; }",
        "qss": "QLabel#listEmptyHint { color: #5B6B7C; } QFrame#grabActionBar { background: transparent; }",
    }
    base = findings_from_texts(good)
    if base:
        print("SELFTEST: 合法样本未通过：", base)
        return False
    cases = [
        ("M19 抢票按钮放回折叠栏", "mainwindow", "l->addWidget(grabTicketPb);", "listLayout->addWidget(grabTicketPb); l->addWidget(grabTicketPb);"),
        ("M19 开关被改为未勾选", "mainwindow", "m_listToggle->setChecked(m_listUserVisible);", "m_listToggle->setChecked(false);"),
        ("M17 加回文本守卫", "traintablewidget", "setDataIfChanged(", "if (shownText(index) != summary) { setDataIfChanged("),
        ("M17 列宽退回", "traintablecontroller", ": 280)", ": 220)"),
        ("M20 漏 iconButton", "doublelist", 'b->setObjectName(QStringLiteral("iconButton"));', ""),
        ("M21 静态覆盖 tooltip", "selectionpanel", "m_hint = h;", "m_candidateStatus->setToolTip(h);"),
        ("M4 去掉筛选空态分支", "traintablecontroller", "setFilteredEmptyPlaceholder(info.activeFilters);", ""),
        ("M40 relocate 加回 isVisible 早退", "parts",
         "if (!m_label || !m_host) return;", "if (!m_label || !m_host || !m_label->isVisible()) return;"),
        ("M40 relocate 放回 show 之前", "parts",
         "m_label->show(); relocate();", "relocate(); m_label->show();"),
        ("M41 去掉无效行跳过", "traintablecontroller",
         "if (m_model->data(m_model->index(i, ETRAINNOCOL), ETRAINTABLESORTROLE).toLongLong() == kInvalidRowSortKey) continue;", ""),
        ("M41 席别读回 ToolTipRole", "traintablecontroller",
         "int role = showPrice ? ESEATPRICEBACKUPROLE : ESEATAVAILBACKUPROLE;",
         "int role = showPrice ? Qt::ToolTipRole : Qt::WhatsThisRole;"),
    ]
    for name, key, old, new in cases:
        if old not in good[key]:
            print(f"SELFTEST: 锚点失效 {name}")
            return False
        bad = dict(good)
        bad[key] = bad[key].replace(old, new, 1)
        if not findings_from_texts(bad):
            print(f"SELFTEST: 漏检 {name}")
            return False
    return True


def main() -> int:
    ap = argparse.ArgumentParser(description="校验布局与响应式契约（C 组）")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    problems = findings(root)
    if problems:
        print(f"LAYOUT RESPONSIVE VIOLATIONS ({len(problems)}):")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 窄窗抢票入口、摘要列、双列按钮、tooltip 与筛选空态契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
