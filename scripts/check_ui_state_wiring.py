#!/usr/bin/env python3
"""守住状态机、忙碌态与流程状态的 UI 接线契约（H1/H2/H3、M13/M14/M15/M29/M34）。

H1/H3：抢票终止后主查询按钮不得永久停在“抢票轮询中”且禁用。
  - MainWindow::grabStateChanged(false) 显式调用 m_query->setGrabPolling(false)；
  - QueryPanel::setFlowBusy(false) 自己也清 m_grabPolling；
  - QueryPanel::setQueryBusy(false) 不得无条件清 m_grabPolling
    （抢票轮间隙依赖它保留“抢票轮询中”文案）。

H2：短信倒计时中途返回/复位后，按钮必须恢复“获取验证码”且启用态由证件号决定。
  - LoginDialog::resetSmsUi() 停计时器、恢复文案、复位启用态、清错误提示；
  - smsBackPb / reset() / hideSmsVerification() / showSmsVerification() 均调用它；
  - showSmsVerification() 不再无条件 setDisabled(true) 覆盖启用态复位。

M13：终态失败（含业务拒绝/会话失效）映射 Error 并落常驻失败横幅 + “抢票失败”状态。
M14：维护窗口内 enterGrabMode() 早退，不发 grabStateChanged(true)。
M15：状态栏流程状态只由 deriveFlowState()/refreshFlowState() 派生，禁止多点直写。
M29：异常统计按时间段逐行显示（不做跨桶合计），读数来自当前显示的桶。
M34：版本确认对话框用 exec() 返回值结算 onYes，Esc/X 关闭也算“否”。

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
    ac = texts.get("appcontroller", "")
    gc = texts.get("grabcontroller", "")
    bc = texts.get("barchart", "")
    fv = texts.get("flowview", "")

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

    # M13：终态失败严重程度与常驻失败横幅。
    sev = function_body(ac, "core::FeedbackSeverity severityOf")
    if not sev:
        problems.append("appcontroller.cpp: 找不到 severityOf()（M13）")
    else:
        err_start = sev.find("return core::FeedbackSeverity::Error;")
        for cat in ("SessionExpired", "BusinessRejected"):
            pos = sev.find(f"case core::FailureCategory::{cat}:")
            if pos < 0 or err_start < 0 or pos > err_start:
                problems.append(f"appcontroller.cpp severityOf(): {cat} 必须映射为 Error（M13）")
        if "FeedbackSeverity::Warning" in sev:
            problems.append("appcontroller.cpp severityOf(): 终态失败不得再降级为 Warning（M13）")
    fail_wiring = between(mw, "connect(m_appController, &app::AppController::flowFailed",
                          "connect(m_appController, &app::AppController::ticketedReady")
    if "showInlineError(tr(\"抢票失败\"), feedback.text, true)" not in fail_wiring:
        problems.append("mainwindow.cpp flowFailed: 缺少常驻失败横幅与重试动作（M13）")
    if "m_flowFailure = true" not in fail_wiring:
        problems.append("mainwindow.cpp flowFailed: 未置终态失败标记（M13）")

    # M14：维护窗口启动抢票早退。
    enter = function_body(gc, "void GrabController::enterGrabMode")
    guard = function_body(gc, "bool GrabController::scheduleMaintenanceGuard")
    state_guard = function_body(gc, "void GrabController::startAfterConfirmation")
    if not guard or "return false;" not in guard:
        problems.append("grabcontroller.cpp scheduleMaintenanceGuard(): 维护窗口须返回 false（M14）")
    if not enter or "if (!scheduleMaintenanceGuard()" not in enter:
        problems.append("grabcontroller.cpp enterGrabMode(): 维护窗口未早退（M14）")
    if "enterGrabMode();" not in state_guard:
        problems.append("grabcontroller.cpp startAfterConfirmation(): 缺少进入抓票路径（M14）")

    # M15：状态栏唯一派生入口。
    if "MainWindow::FlowState MainWindow::deriveFlowState() const" not in mw:
        problems.append("mainwindow.cpp: 缺少 deriveFlowState()（M15）")
    if "void MainWindow::refreshFlowState()" not in mw:
        problems.append("mainwindow.cpp: 缺少 refreshFlowState()（M15）")
    if mw.count("m_statusPanel->setFlowState(") != 1:
        problems.append(
            f"mainwindow.cpp: setFlowState 只能出现在 refreshFlowState() 中（M15，实际 {mw.count('m_statusPanel->setFlowState(')} 处）")

    # M29：统计按时间段逐行显示，不做跨桶合计。
    summary = function_body(bc, "void BarChartView::refreshSummary")
    if not summary or "dataSet[" not in summary or "hourBucketFullText(j)" not in summary:
        problems.append("barchart.cpp refreshSummary(): 必须按时间段逐行显示（M29）")
    if "observedHours" in summary or "totals[" in summary:
        problems.append("barchart.cpp refreshSummary(): 不得做跨桶合计（M29）")
    if "近 12 小时" in bc:
        problems.append("barchart.cpp: 不得再声称固定“近 12 小时”（M29）")

    # M34：对话框 exec() 返回值结算。
    confirm = function_body(fv, "void FlowView::showVersionDialog")
    if not confirm or "const int rc = dialog.exec();" not in confirm:
        problems.append("flowview.cpp showVersionDialog(): 必须消费 dialog.exec() 返回值（M34）")
    if "onYes(rc == QDialog::Accepted)" not in confirm:
        problems.append("flowview.cpp showVersionDialog(): Esc/X 关闭须结算 onYes(false)（M34）")
    if "no.setDefault(true)" not in confirm:
        problems.append("flowview.cpp showVersionDialog(): “否”应设为默认按钮（M34）")

    # 回归测试必须留在套件里。
    for case in ("grabPollingClearedWhenGrabStops",
                 "smsBackDuringCountdownRestoresButtonOnReentry",
                 "autoRefreshSkipsStationEditingAndKeepsCommittedCondition",
                 "saleTimeQueryGenerationGuardsLateReplies",
                 "qrPanelFourStatesAndBusyTabSwitch"):
        if case not in tests:
            problems.append(f"tst_widgets.cpp: 缺少回归用例 {case}()")
    return problems


def findings(root: Path) -> list[str]:
    paths = {
        "querypanel": "src/app/views/widgets/querypanel.cpp",
        "mainwindow": "src/app/shell/mainwindow.cpp",
        "logindialog": "src/app/views/dialogs/logindialog.cpp",
        "appcontroller": "src/app/shell/appcontroller.cpp",
        "grabcontroller": "src/app/presentation/grabcontroller.cpp",
        "barchart": "src/app/charts/barchart.cpp",
        "flowview": "src/app/views/flowview.cpp",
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
            connect(m_appController, &app::AppController::flowFailed, this, [](const FeedbackMessage &) {
                showInlineError(tr("抢票失败"), feedback.text, true);
                m_flowFailure = true;
            });
            connect(m_appController, &app::AppController::ticketedReady, this, [](const TicketedNotice &) {});
            MainWindow::FlowState MainWindow::deriveFlowState() const { return tr("空闲"); }
            void MainWindow::refreshFlowState() {
                m_statusPanel->setFlowState(deriveFlowState());
            }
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
        "appcontroller": """
            core::FeedbackSeverity severityOf(core::FailureCategory category) {
                switch (category) {
                case core::FailureCategory::SessionExpired:
                case core::FailureCategory::BusinessRejected:
                case core::FailureCategory::Transient:
                    return core::FeedbackSeverity::Error;
                default: return core::FeedbackSeverity::Info;
                }
            }
        """,
        "grabcontroller": """
            void GrabController::startAfterConfirmation() { enterGrabMode(); }
            void GrabController::enterGrabMode() {
                if (!scheduleMaintenanceGuard() || m_state != GrabState::Grabbing) { return; }
                emit grabStateChanged(true);
            }
            bool GrabController::scheduleMaintenanceGuard() {
                if (interval <= 0) { stop(); return false; }
                return true;
            }
        """,
        "barchart": """
            void BarChartView::refreshSummary() {
                const QStringList hours = axisX != nullptr ? axisX->categories() : QStringList();
                for (int j = 0; j < buckets; ++j) {
                    const int submitted = static_cast<int>(dataSet[0]->at(j));
                    lines << tr("%1：提交 %2 次、失败合计 %3 次")
                                 .arg(hourBucketFullText(j)).arg(submitted).arg(failures);
                }
                m_summaryLabel->setText(lines.join(QLatin1Char('\\n')));
            }
        """,
        "flowview": """
            void FlowView::showVersionDialog(...) {
                no.setDefault(true);
                const int rc = dialog.exec();
                if (onYes) { onYes(rc == QDialog::Accepted); }
            }
        """,
        "tests": (
            "void grabPollingClearedWhenGrabStops() {} "
            "void smsBackDuringCountdownRestoresButtonOnReentry() {} "
            "void autoRefreshSkipsStationEditingAndKeepsCommittedCondition() {} "
            "void saleTimeQueryGenerationGuardsLateReplies() {} "
            "void qrPanelFourStatesAndBusyTabSwitch() {}"
        ),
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

    bad_ac = dict(good)
    bad_ac["appcontroller"] = bad_ac["appcontroller"].replace(
        "case core::FailureCategory::BusinessRejected:\n", "")
    if not any("BusinessRejected" in p for p in findings_from_texts(bad_ac)):
        print("SELFTEST: 漏检业务拒绝降级为 Warning")
        return False

    bad_gc = dict(good)
    bad_gc["grabcontroller"] = bad_gc["grabcontroller"].replace(
        "if (!scheduleMaintenanceGuard() || m_state != GrabState::Grabbing) { return; }", "")
    if not any("enterGrabMode()" in p for p in findings_from_texts(bad_gc)):
        print("SELFTEST: 漏检维护窗口未早退")
        return False

    bad_m15 = dict(good)
    bad_m15["mainwindow"] = bad_m15["mainwindow"].replace(
        "m_statusPanel->setFlowState(deriveFlowState());",
        "m_statusPanel->setFlowState(tr(\"空闲\"));\n    m_statusPanel->setFlowState(tr(\"抢票中\"));")
    if not any("setFlowState 只能出现" in p for p in findings_from_texts(bad_m15)):
        print("SELFTEST: 漏检状态栏多点直写")
        return False

    bad_bc = dict(good)
    # 回退形态：改回对本拍小时增量 data 求合计（没有 dataSet[ 与 hourBucketFullText(j)）。
    bad_bc["barchart"] = bad_bc["barchart"].replace(
        "const int submitted = static_cast<int>(dataSet[0]->at(j));",
        "const int submitted = d[i];").replace("hourBucketFullText(j)", "QString::number(j)")
    if not any("refreshSummary()" in p for p in findings_from_texts(bad_bc)):
        print("SELFTEST: 漏检统计口径回退（未按时间段逐行显示）")
        return False

    bad_bc2 = dict(good)
    # 回退形态：跨桶合计（出现 totals[ 求和）。
    bad_bc2["barchart"] = bad_bc2["barchart"].replace(
        "lines << tr(", "int failures = totals[1] + totals[3]; lines << tr(")
    if not any("不得做跨桶合计" in p for p in findings_from_texts(bad_bc2)):
        print("SELFTEST: 漏检跨桶合计回退")
        return False

    bad_fv = dict(good)
    bad_fv["flowview"] = bad_fv["flowview"].replace(
        "const int rc = dialog.exec();\n                if (onYes) { onYes(rc == QDialog::Accepted); }",
        "dialog.exec();")
    if not any("exec()" in p for p in findings_from_texts(bad_fv)):
        print("SELFTEST: 漏检对话框 exec 返回值未消费")
        return False
    bad_fv2 = dict(good)
    bad_fv2["flowview"] = bad_fv2["flowview"].replace("no.setDefault(true);", "")
    if not any("默认按钮" in p for p in findings_from_texts(bad_fv2)):
        print("SELFTEST: 漏检默认按钮设置")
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
    print("OK: 状态机/忙碌态/流程状态接线契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
