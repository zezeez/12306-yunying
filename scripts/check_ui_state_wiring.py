#!/usr/bin/env python3
"""守住抢票轮询态与短信倒计时态的 UI 接线契约（H1/H2/H3）。

H1/H3：抢票终止后主查询按钮不得永久停在“抢票轮询中”且禁用。
  - MainWindow::grabStateChanged(false) 显式调用 m_query->setGrabPolling(false)；
  - QueryPanel::setFlowBusy(false) 自己也清 m_grabPolling；
  - QueryPanel::setQueryBusy(false) 不得无条件清 m_grabPolling
    （抢票轮间隙依赖它保留“抢票轮询中”文案）。

H2：短信倒计时中途返回/复位后，按钮必须恢复“获取验证码”且启用态由证件号决定。
  - LoginDialog::resetSmsUi() 停计时器、恢复文案、复位启用态、清错误提示；
  - smsBackPb / reset() / hideSmsVerification() / showSmsVerification() 均调用它；
  - showSmsVerification() 不再无条件 setDisabled(true) 覆盖启用态复位。

用法：python scripts/check_ui_state_wiring.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def function_body(text: str, signature: str) -> str:
    """按花括号配对取函数体（不依赖缩进与换行格式）。"""
    m = re.search(re.escape(signature) + r"\s*\([^)]*\)\s*(?:const\s*)?\{", text)
    if m is None:
        return ""
    start = m.end()
    depth = 1
    i = start
    while i < len(text) and depth > 0:
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
        i += 1
    return text[start:i - 1] if depth == 0 else ""


def between(text: str, start_marker: str, end_marker: str) -> str:
    start = text.find(start_marker)
    if start < 0:
        return ""
    end = text.find(end_marker, start + len(start_marker))
    return text[start:end if end >= 0 else len(text)]


def findings_from_texts(texts: dict[str, str]) -> list[str]:
    problems: list[str] = []
    qp = texts.get("querypanel", "")
    mw = texts.get("mainwindow", "")
    ld = texts.get("logindialog", "")
    tests = texts.get("tests", "")

    # H1/H3：QueryPanel 侧双向收口。
    flow = function_body(qp, "void QueryPanel::setFlowBusy")
    if not flow:
        problems.append("querypanel.cpp: 找不到 QueryPanel::setFlowBusy()")
    elif "m_grabPolling = false" not in flow:
        problems.append("querypanel.cpp setFlowBusy(): 退出流程时未清 m_grabPolling（H3）")

    busy = function_body(qp, "void QueryPanel::setQueryBusy")
    if not busy:
        problems.append("querypanel.cpp: 找不到 QueryPanel::setQueryBusy()")
    else:
        # 只允许在 busy 分支或 !m_flowBusy 保护下清轮询态，禁止 else 无条件清。
        else_match = re.search(r"\belse\b\s*(?:if\s*\(([^)]*)\)\s*)?\{", busy)
        if else_match:
            guard = else_match.group(1) or ""
            start = else_match.end()
            depth = 1
            i = start
            while i < len(busy) and depth > 0:
                if busy[i] == "{":
                    depth += 1
                elif busy[i] == "}":
                    depth -= 1
                i += 1
            else_body = busy[start:i - 1]
            if "m_grabPolling" in else_body and "!m_flowBusy" not in guard:
                problems.append(
                    "querypanel.cpp setQueryBusy(): 不得无条件清 m_grabPolling（破坏抢票轮间隙文案）")

    # H1/H3：MainWindow 接线显式解除轮询态。
    grab_wiring = between(
        mw,
        "connect(m_grab, &app::GrabController::grabStateChanged",
        "connect(m_grab, &app::GrabController::pendingStateChanged",
    )
    if not grab_wiring:
        problems.append("mainwindow.cpp: 找不到 grabStateChanged 接线")
    elif "m_query->setGrabPolling(false)" not in grab_wiring:
        problems.append("mainwindow.cpp grabStateChanged: 缺少 setGrabPolling(false) 收口（H1/H3）")
    if "m_query->setGrabPolling(true)" not in mw:
        problems.append("mainwindow.cpp: 缺少 setGrabPolling(true) 入口")

    # H2：LoginDialog 统一复位函数与四个入口。
    reset_ui = function_body(ld, "void LoginDialog::resetSmsUi")
    if not reset_ui:
        problems.append("logindialog.cpp: 找不到 LoginDialog::resetSmsUi()（H2）")
    else:
        for need, desc in (
            ("smsCountdownTimer->stop()", "停倒计时"),
            ('smsPb->setText(tr("获取验证码"))', "恢复按钮文案"),
            ("smsPb->setEnabled(", "复位按钮启用态"),
            ("remindLabel2->clear()", "清错误文案"),
        ):
            if need not in reset_ui:
                problems.append(f"logindialog.cpp resetSmsUi(): 缺少{desc}")

    back = between(ld, "connect(smsBackPb,", "hLayout->addWidget(smsLe)")
    if not back:
        problems.append("logindialog.cpp: 找不到 smsBackPb 接线")
    elif "resetSmsUi()" not in back:
        problems.append("logindialog.cpp smsBackPb: 未调用 resetSmsUi()（H2）")

    for sig in ("void LoginDialog::showSmsVerification",
                "void LoginDialog::hideSmsVerification",
                "void LoginDialog::reset"):
        body = function_body(ld, sig)
        if not body:
            problems.append(f"logindialog.cpp: 找不到 {sig}()")
        elif "resetSmsUi()" not in body:
            problems.append(f"logindialog.cpp {sig}(): 未调用 resetSmsUi()（H2）")

    show = function_body(ld, "void LoginDialog::showSmsVerification")
    if "smsPb->setDisabled(true)" in show:
        problems.append(
            "logindialog.cpp showSmsVerification(): 不应再无条件禁用 smsPb（覆盖 resetSmsUi 启用态）")

    # 回归测试必须留在套件里。
    for case in ("grabPollingClearedWhenGrabStops",
                 "smsBackDuringCountdownRestoresButtonOnReentry"):
        if case not in tests:
            problems.append(f"tst_widgets.cpp: 缺少回归用例 {case}()")
    return problems


def findings(root: Path) -> list[str]:
    paths = {
        "querypanel": "src/app/views/widgets/querypanel.cpp",
        "mainwindow": "src/app/shell/mainwindow.cpp",
        "logindialog": "src/app/views/dialogs/logindialog.cpp",
        "tests": "tests/app/widgets/tst_widgets.cpp",
    }
    texts = {key: (root / rel).read_text(encoding="utf-8") for key, rel in paths.items()}
    return findings_from_texts(texts)


def selftest() -> bool:
    good = {
        "querypanel": """
            void QueryPanel::setFlowBusy(bool busy) {
                m_flowBusy = busy;
                if (!busy && m_grabPolling) { m_grabPolling = false; refreshQueryButtonAppearance(); }
                updateControlEnabled();
            }
            void QueryPanel::setQueryBusy(bool busy) {
                m_queryBusy = busy;
                if (busy) { m_queryRetry = false; m_grabPolling = false; }
                else if (!m_flowBusy && m_grabPolling) { m_grabPolling = false; }
                refreshQueryButtonAppearance();
            }
        """,
        "mainwindow": """
            m_query->setGrabPolling(true);
            connect(m_grab, &app::GrabController::grabStateChanged, this, [this](bool active) {
                m_query->setFlowBusy(active);
                if (!active) { m_query->setGrabPolling(false); }
            });
            connect(m_grab, &app::GrabController::pendingStateChanged, this, [](bool) {});
        """,
        "logindialog": """
            void LoginDialog::resetSmsUi() {
                if (smsCountdownTimer) { smsCountdownTimer->stop(); smsCountdownTimer->deleteLater(); }
                smsPb->setText(tr("获取验证码"));
                smsPb->setEnabled(idCardNumLe->text().length() == 4);
                remindLabel2->clear();
            }
            void LoginDialog::showSmsVerification() { resetSmsUi(); m_smsStage = true; }
            void LoginDialog::hideSmsVerification() { resetSmsUi(); m_smsStage = false; }
            void LoginDialog::reset() { resetSmsUi(); setLoginBusy(false); }
            connect(smsBackPb, &QPushButton::clicked, this, [this]() { resetSmsUi(); });
            hLayout->addWidget(smsLe);
        """,
        "tests": "void grabPollingClearedWhenGrabStops() {} void smsBackDuringCountdownRestoresButtonOnReentry() {}",
    }
    if findings_from_texts(good):
        print("SELFTEST: 干净夹具被误报:", findings_from_texts(good))
        return False

    bad_flow = dict(good)
    bad_flow["querypanel"] = bad_flow["querypanel"].replace(
        "if (!busy && m_grabPolling) { m_grabPolling = false; refreshQueryButtonAppearance(); }", "")
    if not any("setFlowBusy()" in p for p in findings_from_texts(bad_flow)):
        print("SELFTEST: 漏检 setFlowBusy 未复位")
        return False

    bad_mw = dict(good)
    bad_mw["mainwindow"] = bad_mw["mainwindow"].replace("m_query->setGrabPolling(false);", "")
    if not any("grabStateChanged" in p for p in findings_from_texts(bad_mw)):
        print("SELFTEST: 漏检 MainWindow 缺收口")
        return False

    bad_busy = dict(good)
    bad_busy["querypanel"] = bad_busy["querypanel"].replace(
        "else if (!m_flowBusy && m_grabPolling) { m_grabPolling = false; }",
        "else { m_grabPolling = false; }")
    if not any("无条件清" in p for p in findings_from_texts(bad_busy)):
        print("SELFTEST: 漏检 setQueryBusy 无条件清轮询态")
        return False

    bad_ld = dict(good)
    bad_ld["logindialog"] = bad_ld["logindialog"].replace(
        "void LoginDialog::showSmsVerification() { resetSmsUi(); m_smsStage = true; }",
        "void LoginDialog::showSmsVerification() { smsPb->setDisabled(true); m_smsStage = true; }")
    if not any("showSmsVerification()" in p for p in findings_from_texts(bad_ld)):
        print("SELFTEST: 漏检短信阶段入口未复位")
        return False
    return True


def main() -> int:
    ap = argparse.ArgumentParser(description="校验抢票轮询态与短信倒计时态 UI 接线")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    problems = findings(root)
    if problems:
        print(f"UI STATE WIRING VIOLATIONS ({len(problems)}):")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 抢票轮询态复位与短信倒计时复位接线完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
