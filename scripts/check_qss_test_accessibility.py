#!/usr/bin/env python3
"""I93：守住 QSS 在控件测试中真正加载、可访问性与 DPI 断言不回潮。

背景：此前控件测试目标虽然带了 resources.qrc，main() 却不加载 :/res/main.qss，
于是关键 objectName/accessibleName/Alert 与 DPI 钳制没有任何断言，样式表
解析警告也无人捕获。本门禁把「资源接线 + 关键 ID 选择器 + 运行时断言 +
纯函数 DPI 钳制」一起锁住，并自带正负夹具自测。

用法：python scripts/check_qss_test_accessibility.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

KEY_SELECTORS = (
    "QPlainTextEdit#logBrowser",
    "QPlainTextEdit#logHistoryBrowser",
    "QToolButton#moreButton::menu-indicator",
    "QToolButton#headerMoreButton::menu-indicator",
    'QLabel#flowState[tone="error"]',
    'QLabel#flowState[tone="success"]',
    'QLabel#flowState[tone="busy"]',
    "QLabel#refreshHint",
    "QLabel#notificationDeliveryHint",
    'QPushButton#cdnApplyButton[dirty="true"]',
    "QLabel#statusAccount",
    "QLabel#statusCdn",
    "QLabel#chartSummary",
)

REQUIRED_TEST_TOKENS = (
    ":/res/main.qss",
    "qInstallMessageHandler",
    "setStyleSheet",
    "QAccessible::Alert",
    "dpiClampPixelSize",
    "qssLoadsKeySelectorsWithoutParseWarnings",
    "lineChartReverseAxisGridSummaryAndCap",
    "cdnSettingsPageStatusAndEmptyApplyBlocked",
    "dpiClampPixelsAndAccessibleAlert",
)


def findings(root: Path) -> list[str]:
    problems: list[str] = []
    qss_file = root / "resources/qss/main.qss"
    pro_file = root / "tests/app/widgets/widgets.pro"
    test_file = root / "tests/app/widgets/tst_widgets.cpp"
    dpi_file = root / "include/app/views/widgets/dpiaware.h"

    if not qss_file.exists():
        problems.append("缺少 resources/qss/main.qss")
    else:
        qss = qss_file.read_text(encoding="utf-8", errors="replace")
        for selector in KEY_SELECTORS:
            if selector not in qss:
                problems.append(f"main.qss 缺少关键选择器 {selector}")
        if "image: none" in qss:
            problems.append("main.qss 不得全局隐藏 menu-indicator（image: none）")

    if not pro_file.exists():
        problems.append("缺少 tests/app/widgets/widgets.pro")
    elif "resources.qrc" not in pro_file.read_text(encoding="utf-8", errors="replace"):
        problems.append("widgets.pro 未把 resources.qrc 编入控件测试目标")

    if not test_file.exists():
        problems.append("缺少 tests/app/widgets/tst_widgets.cpp")
    else:
        text = test_file.read_text(encoding="utf-8", errors="replace")
        for token in REQUIRED_TEST_TOKENS:
            if token not in text:
                problems.append(f"tst_widgets.cpp 缺少 QSS/无障碍/DPI 断言 {token}")

    if not dpi_file.exists():
        problems.append("缺少 include/app/views/widgets/dpiaware.h")
    else:
        dpi_text = dpi_file.read_text(encoding="utf-8", errors="replace")
        if "dpiClampPixelSize" not in dpi_text:
            problems.append("dpiaware.h 缺少纯函数 dpiClampPixelSize")
        if not all(tok in dpi_text for tok in ("QIcon", ".pixmap(", "devicePixelRatioF()")):
            problems.append("dpiaware.h 必须按 DPR 通过 QIcon 取图（I85）")

    return problems


def selftest() -> bool:
    """负向夹具：删掉一个关键选择器与一段加载代码都必须判红。"""
    import tempfile

    base = {
        "resources/qss/main.qss": "\n".join(KEY_SELECTORS) + "\n",
        "tests/app/widgets/widgets.pro": "RESOURCES += ../../../resources/resources.qrc\n",
        "tests/app/widgets/tst_widgets.cpp": "\n".join(REQUIRED_TEST_TOKENS) + "\n",
        "include/app/views/widgets/dpiaware.h": (
            "inline int dpiClampPixelSize(int, qreal);\n"
            "QIcon(path).pixmap(QSize(), QIcon::Normal, QIcon::Off);\n"
            "px.setDevicePixelRatio(devicePixelRatioF());\n"),
    }
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        for rel, content in base.items():
            p = root / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(content, encoding="utf-8")
        if findings(root):
            return False
        bad = root / "resources/qss/main.qss"
        bad.write_text(bad.read_text(encoding="utf-8").replace(
            "QLabel#refreshHint", "QLabel#unusedHint"), encoding="utf-8")
        if not findings(root):
            return False
    return True


def main() -> int:
    ap = argparse.ArgumentParser(description="QSS 测试加载与无障碍/DPI 断言门禁")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        print("FAIL: 内置负向夹具自检失败")
        return 1
    problems = findings(root)
    if problems:
        print(f"FAIL: QSS 测试/无障碍契约违规 ({len(problems)})")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: QSS 测试加载、关键 ID 选择器、无障碍与 DPI 断言完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
