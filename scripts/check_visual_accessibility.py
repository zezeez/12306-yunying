#!/usr/bin/env python3
"""守住视觉对比度与无障碍契约（B 组 M5/M8/M9/M10/M11/M12/M32/M33）。

要点：
  - 禁用态文字在各自背景色上对比度 >= 4.5:1（按 QSS 里的实际 hex 现算 WCAG 相对亮度，
    不是匹配硬编码色名，改坏成浅灰字浅灰底必红）。
  - 选中态（QTableView / QListView / settingsCategories / QMenu / 日历）白字对比度 >= 4.5:1，
    且不再用 4.16:1 的 #2F80C8；已选行分类色在 #E8F2FC 上 >= 4.5:1。
  - 输入控件/多行文本/工具提示边框与滚动条滑块非文本对比度 >= 3.0:1，占位符 >= 4.5:1，
    QLineEdit 显式 color，输入控件不用无效 outline。
  - chipButton / displayToggle / QToolButton 有 :disabled 规则；Toast 链接不使用
    color:inherit，且有 Link 调色板与 :focus 样式。
  - 单一浅色调色板（main.cpp QPalette + Fusion）、无重复 QTabWidget::pane / 死注释块、
    #refreshHint 有规则；M32 焦点迁移 + Alert + Toast + 链接键盘可达；M33 按 DPR 取图。

用法：python scripts/check_visual_accessibility.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def hex_luminance(hex_color: str) -> float:
    h = hex_color.lstrip("#")
    if len(h) != 6:
        raise ValueError(f"非法颜色值: {hex_color}")
    rgb = [int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]
    lin = [c / 12.92 if c <= 0.03928 else ((c + 0.055) / 1.055) ** 2.4 for c in rgb]
    return 0.2126 * lin[0] + 0.7152 * lin[1] + 0.0722 * lin[2]


def contrast_ratio(fg: str, bg: str) -> float:
    a, b = hex_luminance(fg), hex_luminance(bg)
    if a < b:
        a, b = b, a
    return (a + 0.05) / (b + 0.05)


def strip_comments(qss: str) -> str:
    return re.sub(r"/\*.*?\*/", "", qss, flags=re.S)


def strip_cpp_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def parse_rules(qss: str) -> list[tuple[list[str], str]]:
    clean = strip_comments(qss)
    rules = []
    for m in re.finditer(r"([^{}]+)\{([^{}]*)\}", clean):
        selectors = [s.strip() for s in m.group(1).split(",") if s.strip()]
        rules.append((selectors, m.group(2)))
    return rules


def rule_body_for(qss: str, selector: str) -> str:
    """返回所有精确包含该选择器的规则声明拼接（允许多条同选择器叠加）。"""
    bodies = [body for sels, body in parse_rules(qss) if selector in sels]
    return "\n".join(bodies)


def exact_selector_count(qss: str, selector: str) -> int:
    count = 0
    for sels, _ in parse_rules(qss):
        count += sum(1 for s in sels if s == selector)
    return count


def decl_hex(body: str, prop: str) -> str | None:
    # 前缀不能是字母数字或 '-'，防止 color 匹配到 background-color / border-color。
    m = re.search(rf"(?<![-\w]){re.escape(prop)}\s*:\s*([^;]+);", body)
    if not m:
        return None
    hm = re.search(r"#[0-9A-Fa-f]{6}", m.group(1))
    return hm.group(0) if hm else None


def rule_bg(body: str) -> str | None:
    return decl_hex(body, "background-color") or decl_hex(body, "background")


def decl_qcolor(text: str, name: str) -> str | None:
    m = re.search(rf"\b{name}\s*\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)", text)
    if not m:
        return None
    return "#{:02X}{:02X}{:02X}".format(int(m.group(1)), int(m.group(2)), int(m.group(3)))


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
    qss = texts.get("qss", "")
    main = texts.get("main", "")
    parts = texts.get("parts", "")
    qp = texts.get("querypanel", "")
    mw = texts.get("mainwindow", "")
    wx = texts.get("wxpage", "")
    icon = texts.get("icondelegate", "")
    seat = texts.get("seatdialog", "")
    line = texts.get("linechart", "")
    train = texts.get("traintable", "")

    # ---- M5：禁用态文字 >= 4.5:1 ----
    disabled_selectors = [
        "QPushButton:disabled",
        "QPushButton#primaryButton:disabled",
        "QPushButton#queryButton:disabled",
        "QPushButton#dangerButton:disabled",
        "QPushButton#secondaryButton:disabled",
        "QPushButton#linkButton:disabled",
        "QToolButton:disabled",
        "QLineEdit:disabled",
        "QDateEdit:disabled",
        "QComboBox:disabled",
        "QSpinBox:disabled",
        "QDateTimeEdit:disabled",
        # M8：chip / displayToggle 也有禁用态规则
        "QPushButton#chipButton:disabled",
        "QPushButton#displayToggle:disabled",
    ]
    for sel in disabled_selectors:
        body = rule_body_for(qss, sel)
        fg = decl_hex(body, "color")
        # linkButton 背景透明，落在白/浅色底上，按 #FFFFFF 核算对比度。
        bg = rule_bg(body) or ("#FFFFFF" if sel == "QPushButton#linkButton:disabled" else None)
        if not body or not fg or not bg:
            problems.append(f"main.qss: 缺少禁用态前景/背景声明 {sel}（M5/M8）")
            continue
        ratio = contrast_ratio(fg, bg)
        if ratio < 4.5:
            problems.append(
                f"main.qss {sel}: 禁用态对比度 {ratio:.2f}:1 < 4.5:1（{fg} on {bg}，M5/M8）")

    # checked:disabled 的底色也必须同步覆盖，否则蓝底配深字看不清。
    for sel in ("QPushButton#chipButton:checked:disabled",
                "QPushButton#displayToggle:checked:disabled"):
        body = rule_body_for(qss, sel)
        fg = decl_hex(body, "color")
        bg = rule_bg(body)
        if not body or not fg or not bg or contrast_ratio(fg, bg) < 4.5:
            ratio_txt = f"{contrast_ratio(fg, bg):.2f}" if (fg and bg) else "缺失"
            problems.append(f"main.qss {sel}: 勾选禁用态对比度须 >= 4.5:1（实际 {ratio_txt}，M8）")

    # ---- M10：选中态对比度 >= 4.5:1，不再用 #2F80C8 ----
    selection_selectors = [
        "QTableView",
        "QTableView::item:selected:hover",
        "QListView::item:selected:active",
        "QListWidget#settingsCategories::item:selected",
        "QMenu::item:selected",
        "QCalendarWidget QTableView",
        "QCalendarWidget QTableView::item:selected",
    ]
    for sel in selection_selectors:
        body = rule_body_for(qss, sel)
        bg = decl_hex(body, "selection-background-color") or rule_bg(body)
        fg = decl_hex(body, "color") or "#FFFFFF"
        if not bg:
            problems.append(f"main.qss: 缺少选中态背景声明 {sel}（M10）")
            continue
        ratio = contrast_ratio(fg, bg)
        if bg.upper() == "#2F80C8" or ratio < 4.5:
            problems.append(f"main.qss {sel}: 选中态对比度 {ratio:.2f}:1 < 4.5:1（{fg} on {bg}，M10）")

    # 分类色在“已选”浅蓝底 #E8F2FC 上 >= 4.5:1。
    # 颜色真相表已迁到 theme.cpp 的 ColorRole 表；旧写法 kGray/kOrange/kGreen 仍兼容。
    theme_text = texts.get("theme", "")

    def role_light_hex(role: str) -> str:
        m = re.search(r'\{\s*"(#[0-9A-Fa-f]{6})"\s*,\s*"#[0-9A-Fa-f]{6}"\s*\}\s*,\s*//\s*' + role + r'\b',
                      theme_text)
        return m.group(1) if m else ""

    for name, role in (("kGray", "StockNone"), ("kOrange", "StockWarning"),
                       ("kGreen", "StockAvailable")):
        hex_color = decl_qcolor(train, name)
        if not hex_color and role in train:
            hex_color = role_light_hex(role)
        if not hex_color:
            problems.append(f"traintablewidget.cpp: 找不到分类色 {name} / {role}（M10）")
        else:
            ratio = contrast_ratio(hex_color, "#E8F2FC")
            if ratio < 4.5:
                problems.append(
                    f"traintablewidget.cpp {name}: 在 #E8F2FC 上对比度 {ratio:.2f}:1 < 4.5:1（M10）")

    # ---- M11：边框 / 占位符 / 滚动条对比度 ----
    border_selectors = [
        "QLineEdit",
        "QDateEdit", "QComboBox", "QSpinBox", "QDateTimeEdit",
        "QComboBox QAbstractItemView",
        "QTextEdit", "QPlainTextEdit",
        "QToolTip",
        "QCalendarWidget QSpinBox",
    ]
    for sel in border_selectors:
        body = rule_body_for(qss, sel)
        border_val = decl_hex(body, "border") or decl_hex(body, "border-color")
        if not border_val or contrast_ratio(border_val, "#FFFFFF") < 3.0:
            ratio_txt = f"{contrast_ratio(border_val, '#FFFFFF'):.2f}" if border_val else "缺失"
            problems.append(f"main.qss {sel}: 边框对比度须 >= 3.0:1（实际 {ratio_txt}，M11）")

    placeholder = decl_hex(rule_body_for(qss, "QLineEdit"), "placeholder-text-color")
    if not placeholder or contrast_ratio(placeholder, "#FFFFFF") < 4.5:
        problems.append("main.qss QLineEdit: placeholder-text-color 须 >= 4.5:1（M11）")

    for handle, track in (("QScrollBar::handle:horizontal", "QScrollBar:horizontal"),
                          ("QScrollBar::handle:vertical", "QScrollBar:vertical")):
        hbg = decl_hex(rule_body_for(qss, handle), "background")
        tbg = decl_hex(rule_body_for(qss, track), "background") or "#EDF3F9"
        if not hbg or contrast_ratio(hbg, tbg) < 3.0:
            problems.append(f"main.qss {handle}: 滚动条滑块对比度须 >= 3.0:1（M11）")

    for input_sel in ("QLineEdit", "QDateEdit", "QComboBox", "QSpinBox",
                      "QDateTimeEdit", "QTextEdit", "QPlainTextEdit"):
        body = rule_body_for(qss, input_sel)
        if "outline" in body:
            problems.append(f"main.qss {input_sel}: 不支持 outline，焦点请改 border-color（M11）")
    if not decl_hex(rule_body_for(qss, "QLineEdit"), "color"):
        problems.append("main.qss QLineEdit: 必须显式指定 color（M12）")

    # ---- M12：单一主题与 QSS 清理 ----
    if exact_selector_count(qss, "QMainWindow::separator") != 1:
        problems.append("main.qss: QMainWindow::separator 基规则必须唯一（M12）")
    if exact_selector_count(qss, "QTabWidget::pane") != 1:
        problems.append("main.qss: QTabWidget::pane 重复定义（M12）")
    if "/*QTabBar::tab" in qss or "/* QTabBar::tab" in qss:
        problems.append("main.qss: 残留注释掉的 QTabBar 死代码块（M12）")
    if not rule_body_for(qss, "QLabel#refreshHint"):
        problems.append("main.qss: 缺少 #refreshHint 规则（M12）")
    if not decl_hex(rule_body_for(qss, "QLabel"), "color"):
        problems.append("main.qss: 裸 QLabel 缺少显式 color（M12）")
    # #12：调色板角色现在集中在主题模块 theme.cpp（浅色/深色两套），main.cpp 只负责装配。
    palette_source = texts.get("theme", "") + main
    for token in ("QPalette::Window", "QPalette::Base", "QPalette::Text", "QPalette::ButtonText",
                  "QPalette::PlaceholderText", "QPalette::Link", "QPalette::Highlight"):
        if token not in palette_source:
            problems.append(f"theme.cpp/main.cpp: 调色板未设置 {token}（M12）")
    if 'QStyleFactory::create(QStringLiteral("Fusion"))' not in main:
        problems.append("main.cpp: 未固定 Fusion 风格，原生深色样式可能穿透（M12）")
    if "buildDarkPalette" not in texts.get("theme", ""):
        problems.append("theme.cpp: 缺少暗色调色板 buildDarkPalette（#12）")
    if "m_emptyLabel->setStyleSheet" in line:
        problems.append("linechart.cpp: 空态标签仍有内联 setStyleSheet 覆盖 QSS（M12）")

    # ---- M9：Toast 链接可读性 ----
    toast_body = rule_body_for(qss, "QLabel#toast")
    toast_err_body = rule_body_for(qss, "QLabel#toast[error=\"true\"]")
    toast_bg = decl_hex(toast_body, "background") or "#1F2937"
    toast_err_bg = decl_hex(toast_err_body, "background") or "#B91C1C"
    if contrast_ratio("#8EBDE4", toast_bg) < 4.5:
        problems.append(f"main.qss QLabel#toast: 链接色 #8EBDE4 在 {toast_bg} 上不足 4.5:1（M9）")
    if contrast_ratio("#FFFFFF", toast_err_bg) < 4.5:
        problems.append(f"main.qss QLabel#toast[error=true]: 链接色 #FFFFFF 在 {toast_err_bg} 上不足 4.5:1（M9）")
    if not rule_body_for(qss, "QLabel#toast:focus"):
        problems.append("main.qss: 缺少 QLabel#toast:focus 规则（M9）")
    show_now = strip_cpp_comments(function_body(parts, "void ToastPresenter::showNow"))
    if "color:inherit" in show_now or "text-decoration:none" in show_now:
        problems.append("mainwindow_parts.cpp showNow(): Toast 链接不得使用 color:inherit / 去下划线（M9）")
    if "QPalette::Link" not in show_now or "underline" not in show_now:
        problems.append("mainwindow_parts.cpp showNow(): 须设置 QPalette::Link 并保留下划线（M9）")

    # ---- M32：校验反馈焦点 + Alert + Toast + 链接键盘可达 ----
    sve = function_body(qp, "void QueryPanel::showValidationError")
    if not sve or "QAccessible::Alert" not in sve or "validationToastRequested" not in sve \
            or "setBuddy" not in sve or "setFocus" not in sve or "if (focusField)" not in sve:
        problems.append("querypanel.cpp showValidationError(): 须有 setBuddy/Alert 与 focusField 焦点+Toast（M32）")
    if "validationToastRequested" not in mw or "showToast" not in mw:
        problems.append("mainwindow.cpp: validationToastRequested 未接 Toast（M32）")
    if "LinksAccessibleByKeyboard" not in mw or "m_filterAppliedLabel->setFocusPolicy" not in mw:
        problems.append("mainwindow.cpp: filterAppliedLabel 链接须键盘可达（M32）")
    if "LinksAccessibleByKeyboard" not in wx or "setBuddy" not in wx:
        problems.append("wxnotifysettingspage.cpp: 链接须键盘可达并配置 setBuddy（M32）")

    # ---- L44：键盘焦点可见（用 border-color/border，不依赖 Qt 对多数控件无效的 outline）----
    if "#2f80c8" in qss.lower():
        problems.append("main.qss: 仍残留 4.16:1 的 #2F80C8 焦点/选中色（L44/L57）")
    if re.search(r"(?<![-\w])outline\s*:\s*none\s*;", rule_body_for(qss, "QListView")):
        problems.append("main.qss QListView: 不得用 outline:none 隐藏焦点指示（L44）")

    light_focus_selectors = [
        "QPushButton#linkButton:focus",
        "QPushButton#secondaryButton:focus",
        "QPushButton#displayToggle:focus",
        "QToolButton:focus",
        "QListView:focus",
        "QTextEdit:focus",
        "QPlainTextEdit:focus",
        "QLineEdit:focus:enabled",
        "QTabBar::tab:focus",
    ]
    for sel in light_focus_selectors:
        body = rule_body_for(qss, sel)
        bcol = decl_hex(body, "border-color") or decl_hex(body, "border")
        bad_outline = re.search(r"(?<![-\w])outline\s*:\s*(?!\s*none\b)[^;]+", body)
        min_bg_ratio = min(contrast_ratio(bcol, bg) for bg in ("#FFFFFF", "#F4F9FF", "#EDF3F9")) \
            if bcol else 0.0
        if not bcol or min_bg_ratio < 3.0 or bad_outline:
            problems.append(
                f"main.qss {sel}: 须有可见边框焦点色（在浅底 >=3:1，不得只靠 outline）（L44）")

    for sel in ("ClickLabel:focus", "CheckedLabel:focus"):
        body = rule_body_for(qss, sel)
        bcol = decl_hex(body, "border") or decl_hex(body, "border-color")
        if not bcol or contrast_ratio(bcol, "#FFFFFF") < 3.0 \
                or contrast_ratio(bcol, "#D7EAFB") < 3.0:
            problems.append(f"main.qss {sel}: 焦点边框在选中浅蓝底上须 >=3:1（L44）")

    for sel in ("QPushButton#primaryButton:focus", "QPushButton#queryButton:focus",
                "QPushButton#displayToggle:checked:focus"):
        body = rule_body_for(qss, sel)
        bcol = decl_hex(body, "border") or decl_hex(body, "border-color")
        fbg = rule_bg(body) or "#1F6FB2"
        if not bcol or contrast_ratio(bcol, fbg) < 3.0 or contrast_ratio(bcol, "#FFFFFF") < 3.0:
            problems.append(f"main.qss {sel}: 深色按钮焦点边框在按钮面与页面底均须 >=3:1（L44）")

    toast_focus_border = decl_hex(rule_body_for(qss, "QLabel#toast:focus"), "border-color") \
        or decl_hex(rule_body_for(qss, "QLabel#toast:focus"), "border")
    if not toast_focus_border \
            or contrast_ratio(toast_focus_border, toast_bg) < 3.0 \
            or contrast_ratio(toast_focus_border, toast_err_bg) < 3.0:
        problems.append("main.qss QLabel#toast:focus: 焦点边框在普通/错误 Toast 底上均须 >=3:1（L44）")

    # ---- L46：下拉箭头 menu-indicator 不被全局隐藏，且各按钮单独有图标与尺寸 ----
    if "none" in rule_body_for(qss, "QToolButton::menu-indicator"):
        problems.append("main.qss: 不得全局隐藏 QToolButton::menu-indicator（L46）")
    for ind_sel in ("QToolButton#moreButton::menu-indicator",
                    "QCalendarWidget QToolButton#qt_calendar_monthbutton::menu-indicator"):
        ibody = rule_body_for(qss, ind_sel)
        im = re.search(r"(?<![-\w])image\s*:\s*([^;]+);", ibody)
        if not im or "url(" not in im.group(1) or "none" in im.group(1) \
                or not re.search(r"(?<![-\w])width\s*:\s*\d+", ibody) \
                or not re.search(r"(?<![-\w])height\s*:\s*\d+", ibody):
            problems.append(f"main.qss {ind_sel}: 须配置可见下拉箭头 image 与 width/height（L46）")
    if "更多 ▾" in qp:
        problems.append('querypanel.cpp: “更多”按钮不得写死 ▾ 文案（改用 menu-indicator）（L46）')
    # UI-5：顶栏重复的「工具」菜单已移除，原生菜单栏是唯一完整目录。

    # ---- M33：HiDPI 取图与缩放取整 ----
    policy_pos = main.find("setHighDpiScaleFactorRoundingPolicy")
    app_pos = main.find("QApplication a(")
    if policy_pos < 0 or "PassThrough" not in main[max(0, policy_pos - 20):policy_pos + 120] \
            or app_pos < 0 or policy_pos > app_pos:
        problems.append("main.cpp: 必须在 QApplication 构造前设置 PassThrough 缩放取整策略（M33）")
    if "loadScaledIcon" in icon or "opt.widget->devicePixelRatioF()" not in icon \
            or ".pixmap(" not in icon:
        problems.append("icondelegate.cpp: 必须按 opt.widget->devicePixelRatioF() 用 QIcon 取图（M33）")
    # I85：允许封装到 dpiaware.h 的 dpiAwarePixmap（内部仍按 DPR 用 QIcon 取图）。
    if ("QIcon(" not in seat or ".pixmap(" not in seat or "devicePixelRatioF()" not in seat) \
            and "app::dpiAwarePixmap" not in seat:
        problems.append("seatdialog.cpp: 座位图必须按 DPR 通过 QIcon 取图（M33/I85）")

    return problems


PATHS = {
    "qss": "resources/qss/main.qss",
    "main": "src/app/main.cpp",
    "theme": "src/app/services/theme.cpp",
    "parts": "src/app/shell/mainwindow_parts.cpp",
    "querypanel": "src/app/views/widgets/querypanel.cpp",
    "mainwindow": "src/app/shell/mainwindow.cpp",
    "wxpage": "src/app/views/dialogs/settings/wxnotifysettingspage.cpp",
    "icondelegate": "src/app/views/delegates/icondelegate.cpp",
    "seatdialog": "src/app/views/dialogs/seatdialog.cpp",
    "linechart": "src/app/charts/linechart.cpp",
    "traintable": "src/app/views/widgets/traintablewidget.cpp",
}


def findings(root: Path) -> list[str]:
    texts = {key: (root / rel).read_text(encoding="utf-8") for key, rel in PATHS.items()}
    return findings_from_texts(texts)


def selftest() -> bool:
    good_qss = """
QMainWindow { background: #F7F9FC; }
QMainWindow::separator { background: #B0E0E6; }
QLabel { color: #274B6D; }
QPushButton:disabled { background-color: #EEF1F4; color: #5B6B7C; }
QPushButton#primaryButton:disabled { background-color: #DCE5EE; color: #475569; }
QPushButton#queryButton:disabled { background-color: #DCE5EE; color: #475569; }
QPushButton#dangerButton:disabled { background-color: #EEB9B9; color: #7F1D1D; }
QPushButton#secondaryButton:disabled { background-color: #EEF1F4; color: #5B6B7C; }
QPushButton#linkButton:disabled { color: #5B6B7C; }
QToolButton:disabled { background-color: #EEF1F4; color: #5B6B7C; }
QLineEdit { border: 1px solid #748CA6; color: #16568C; placeholder-text-color: #5F6F80; }
QLineEdit:disabled { background-color: #EEF1F4; color: #5B6B7C; }
QDateEdit, QComboBox, QSpinBox, QDateTimeEdit { border: 1px solid #748CA6; }
QDateEdit:disabled, QComboBox:disabled, QSpinBox:disabled, QDateTimeEdit:disabled { background-color: #EEF1F4; color: #5B6B7C; }
QComboBox QAbstractItemView { border: 1px solid #748CA6; }
QTextEdit, QPlainTextEdit { border: 1px solid #748CA6; }
QToolTip { border: 1px solid #748CA6; }
QCalendarWidget QSpinBox { border: 1px solid #748CA6; }
QTableView { selection-background-color: #1F6FB2; selection-color: #FFFFFF; }
QTableView::item:selected:hover { background: #1F6FB2; color: #FFFFFF; }
QListView::item:selected:active { background: #1F6FB2; color: #FFFFFF; }
QListWidget#settingsCategories::item:selected { background: #1F6FB2; color: #FFFFFF; }
QMenu::item:selected { background-color: #1F6FB2; color: #FFFFFF; }
QCalendarWidget QTableView { selection-background-color: #1F6FB2; selection-color: #FFFFFF; }
QCalendarWidget QTableView::item:selected { background: #1F6FB2; color: #FFFFFF; }
QListView { border: 1px solid #C9D6E2; }
QListView:focus { border-color: #1F6FB2; }
QPushButton#linkButton:focus { border-color: #1F6FB2; }
QPushButton#secondaryButton:focus { border-color: #1F6FB2; }
QPushButton#displayToggle:focus { border-color: #1F6FB2; }
QToolButton:focus { border-color: #1F6FB2; }
QTextEdit:focus { border-color: #1F6FB2; }
QPlainTextEdit:focus { border-color: #1F6FB2; }
QLineEdit:focus:enabled { border-color: #1F6FB2; }
QTabBar::tab:focus { border: 2px solid #1F6FB2; }
ClickLabel:focus { border: 2px solid #0D3E68; }
CheckedLabel:focus { border: 2px solid #0D3E68; }
QPushButton#primaryButton:focus { background-color: #5B9BD5; border: 2px solid #0D3E68; }
QPushButton#queryButton:focus { background-color: #5B9BD5; border: 2px solid #0D3E68; }
QPushButton#displayToggle:checked:focus { background-color: #5B9BD5; border: 2px solid #0D3E68; }
QToolButton#moreButton::menu-indicator { width: 12px; height: 12px; image: url(":/icon/images/arrow_drop_down@14px.png"); }
QToolButton#headerMoreButton::menu-indicator { width: 12px; height: 12px; image: url(":/icon/images/arrow_drop_down@14px.png"); }
QCalendarWidget QToolButton#qt_calendar_monthbutton::menu-indicator { width: 12px; height: 12px; image: url(":/icon/images/arrow_drop_down@14px.png"); }
QScrollBar:horizontal { background: #EDF3F9; }
QScrollBar::handle:horizontal { background: #748CA6; }
QScrollBar:vertical { background: #EDF3F9; }
QScrollBar::handle:vertical { background: #748CA6; }
QPushButton#chipButton:disabled, QPushButton#chipButton:checked:disabled { background: #EEF1F4; color: #5A6B7C; }
QPushButton#displayToggle:disabled { background: #EEF1F4; color: #5A6B7C; }
QPushButton#displayToggle:checked:disabled { background: #EEF1F4; color: #52657C; }
QLabel#refreshHint { color: #5B6B7C; }
QLabel#toast { background: #1F2937; }
QLabel#toast[error="true"] { background: #B91C1C; }
QLabel#toast:focus { border-color: #8EBDE4; }
QTabWidget::pane { border: 1px solid #DCE6EF; }
"""
    good_main = """
int main(int argc, char *argv[]) {
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication a(argc, argv);
    QStyleFactory::create(QStringLiteral("Fusion"));
    pal.setColor(QPalette::Window, c); pal.setColor(QPalette::Base, c);
    pal.setColor(QPalette::Text, c); pal.setColor(QPalette::ButtonText, c);
    pal.setColor(QPalette::PlaceholderText, c); pal.setColor(QPalette::Link, c);
    pal.setColor(QPalette::Highlight, c);
}
"""
    good_parts = """
void ToastPresenter::showNow(const core::FeedbackMessage &m) {
    QString link = "<a href='log' style='color:#FFFFFF; text-decoration:underline;'>查看日志</a>";
    toastPalette.setColor(QPalette::Link, c);
}
"""
    good_qp = """
void QueryPanel::showValidationError(const QString &message, QWidget *field, bool focusField) {
    m_errorLabel->setBuddy(field);
    if (QAccessible::isActive()) { QAccessibleEvent event(m_errorLabel, QAccessible::Alert); }
    if (focusField) {
        m_errorField->setFocus(Qt::OtherFocusReason);
        emit validationToastRequested(message);
    }
}
"""
    good = {
        "qss": good_qss,
        "main": good_main,
        "theme": "QPalette buildLightPalette() { pal.setColor(QPalette::Window, w); pal.setColor(QPalette::Base, b); pal.setColor(QPalette::Text, t); pal.setColor(QPalette::ButtonText, bt); pal.setColor(QPalette::PlaceholderText, p); pal.setColor(QPalette::Link, l); pal.setColor(QPalette::Highlight, h); }\nQPalette buildDarkPalette() { return pal; }",
        "parts": good_parts,
        "querypanel": good_qp,
        "mainwindow": "connect(m_query, &app::QueryPanel::validationToastRequested, this, [this](auto m){ showToast(m); }); m_filterAppliedLabel->setTextInteractionFlags(Qt::LinksAccessibleByKeyboard); m_filterAppliedLabel->setFocusPolicy(Qt::TabFocus);",
        "wxpage": "linkla->setTextInteractionFlags(Qt::LinksAccessibleByKeyboard); wxNotifyLabel->setBuddy(sendKeyLe);",
        "icondelegate": "auto d = opt.widget->devicePixelRatioF(); auto pm = icon.pixmap(s);",
        "seatdialog": "QPixmap px = QIcon(path).pixmap(size); auto r = w->devicePixelRatioF();",
        "linechart": "",
        "traintable": "const QColor kGray(95, 107, 122); const QColor kOrange(161, 74, 8); const QColor kGreen(23, 114, 53);",
    }
    base = findings_from_texts(good)
    if base:
        print("SELFTEST: 合法样本未通过：", base)
        return False

    cases = [
        ("M5 禁用态低对比", ("qss", "color: #475569;", "color: #F2F6FA;")),
        ("M8 chip 禁用态缺失", ("qss", "QPushButton#chipButton:disabled", "QPushButton#chipButton:only-when-needed")),
        ("M10 选中态回退 #2F80C8", ("qss", "selection-background-color: #1F6FB2;", "selection-background-color: #2F80C8;")),
        ("L44 分类列表 outline none 隐藏焦点", ("qss", "QListView { border: 1px solid #C9D6E2; }", "QListView { outline: none; border: 1px solid #C9D6E2; }")),
        ("L44 输入框焦点只靠 outline", ("qss", "QLineEdit:focus:enabled { border-color: #1F6FB2; }", "QLineEdit:focus:enabled { outline: 2px solid #2F80C8; }")),
        ("L44 Toast 焦点边框在红底对比不足", ("qss", "QLabel#toast:focus { border-color: #8EBDE4; }", "QLabel#toast:focus { border-color: #FF0000; }")),
        ("L46 全局隐藏 menu-indicator 回潮", ("qss", "QToolButton#moreButton::menu-indicator {", "QToolButton::menu-indicator { image: none; } QToolButton#moreButton::menu-indicator {")),
        ("L46 日历月份箭头缺 image", ("qss", "QCalendarWidget QToolButton#qt_calendar_monthbutton::menu-indicator { width: 12px; height: 12px; image: url(\":/icon/images/arrow_drop_down@14px.png\"); }", "QCalendarWidget QToolButton#qt_calendar_monthbutton::menu-indicator { width: 12px; height: 12px; }")),
        ("M10 分类色回退", ("traintable", "const QColor kGray(95, 107, 122);", "const QColor kGray(107, 114, 128);")),
        ("M11 边框回退", ("qss", "QLineEdit { border: 1px solid #748CA6;", "QLineEdit { border: 1px solid #C7DCF0;")),
        ("M11 outline 无效属性", ("qss", "QLineEdit { border:", "QLineEdit { outline: 2px solid red; border:")),
        ("M9 color:inherit 回退", ("parts", "text-decoration:underline;", "color:inherit; text-decoration:none;")),
        ("M32 焦点守卫缺失", ("querypanel", "if (focusField) {", "if (true) {")),
        ("M33 缩放策略缺失", ("main", "QGuiApplication::setHighDpiScaleFactorRoundingPolicy(", "// removed: ")),
        ("#12 暗色调色板缺失", ("theme", "QPalette buildDarkPalette()", "// removed: ")),
        ("M33 退回 1x 预缩放", ("icondelegate", "opt.widget->devicePixelRatioF()", "pixmap.devicePixelRatioF()")),
    ]
    for name, (key, old, new) in cases:
        if old not in good[key]:
            print(f"SELFTEST: 夹具锚点失效（{name}）")
            return False
        bad = dict(good)
        bad[key] = bad[key].replace(old, new, 1)
        if not findings_from_texts(bad):
            print(f"SELFTEST: 漏检 {name}")
            return False
    return True


def main() -> int:
    ap = argparse.ArgumentParser(description="校验视觉对比度与无障碍契约（B 组）")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    problems = findings(root)
    if problems:
        print(f"VISUAL ACCESSIBILITY VIOLATIONS ({len(problems)}):")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 对比度、主题令牌与无障碍接线契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
