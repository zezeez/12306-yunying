#!/usr/bin/env python3
"""L 组交互与状态残留契约门禁（L42–L70，L43 与 M34 双重把关）。

静态检查各条根因修复仍在源码中，并自带正/负夹具自测（--selftest）；
运行时行为由 tst_widgets / tst_mailrequest / tst_shell 的真实控件测试覆盖。
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

PATHS = {
    "mainwindow": "src/app/shell/mainwindow.cpp",
    "parts": "src/app/shell/mainwindow_parts.cpp",
    "feedback": "include/core/protocol/feedback.h",
    "appcontroller": "src/app/shell/appcontroller.cpp",
    "flowview": "src/app/views/flowview.cpp",
    "logdock": "src/app/views/widgets/logdock.cpp",
    "buttondelegate": "src/app/views/delegates/buttondelegate.cpp",
    "buttondelegate_h": "include/app/views/delegates/buttondelegate.h",
    "customlabel": "src/app/views/widgets/customlabel.cpp",
    "tablecontroller": "src/app/presentation/traintablecontroller.cpp",
    "querypanel": "src/app/views/widgets/querypanel.cpp",
    "selectionpanel": "src/app/views/widgets/selectionpanel.cpp",
    "selectionmodel": "src/app/state/selectionmodel.cpp",
    "doublelist": "src/app/views/widgets/doublelistwidget.cpp",
    "passengerdialog": "src/app/views/dialogs/passengerdialog.cpp",
    "trainnodialog": "src/app/views/dialogs/trainnodialog.cpp",
    "seattypedialog": "src/app/views/dialogs/seattypedialog.cpp",
    "settingdialog": "src/app/views/dialogs/settingdialog.cpp",
    "cdnsettingspage": "src/app/views/dialogs/settings/cdnsettingspage.cpp",
    "qss": "resources/qss/main.qss",
}


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*[\s\S]*?\*/", lambda m: "\n" * m.group(0).count("\n"), text)
    out = []
    for line in text.splitlines():
        out.append(line.split("//", 1)[0] if '"' not in line.split("//", 1)[0] else _strip_line_comment(line))
    return "\n".join(out)


def _strip_line_comment(line: str) -> str:
    in_quote = False
    i = 0
    while i < len(line):
        ch = line[i]
        if ch == '"' and (i == 0 or line[i - 1] != "\\"):
            in_quote = not in_quote
        elif ch == "/" and not in_quote and i + 1 < len(line) and line[i + 1] == "/":
            return line[:i]
        i += 1
    return line


def brace_block(text: str, open_brace_index: int) -> str:
    depth = 0
    for i in range(open_brace_index, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[open_brace_index + 1:i]
    return ""


def function_body(text: str, qualified_name: str) -> str:
    m = re.search(r"\b" + re.escape(qualified_name) + r"\s*\([^)]*\)\s*(?:const\s*)?\{", text)
    if m is None:
        return ""
    return brace_block(text, m.end() - 1)


def slice_between(text: str, start_token: str, end_token: str, span: int = 2500) -> str:
    start = text.find(start_token)
    if start < 0:
        return ""
    end = text.find(end_token, start + len(start_token))
    if end < 0 or end - start > span:
        end = start + span
    return text[start:end]


def findings_from_texts(texts: dict[str, str]) -> list[str]:
    t = {k: strip_comments(v) for k, v in texts.items()}
    problems: list[str] = []

    def need(cond: bool, msg: str) -> None:
        if not cond:
            problems.append(msg)

    mw = t["mainwindow"]
    need("refreshPb->setMinimumSize(" in mw, "L42: 刷新按钮需显式最小热区")
    qt_body = function_body(mw, "MainWindow::queryTicket")
    need("else if (!autoRefresh)" in qt_body and "showToast(" in qt_body and "进行中" in qt_body,
         "L42: queryTicket 手动刷新被单飞挡下（generation==0）须给 Toast 提示且不误伤自动刷新")
    close_body = function_body(mw, "MainWindow::closeEvent")
    need('stay->setObjectName(QStringLiteral("secondaryButton"))' in close_body
         and 'quit->setObjectName(QStringLiteral("dangerButton"))' in close_body,
         "L45: 退出确认框 stay/quit 按钮须分别设 secondaryButton/dangerButton")
    # I92：菜单与横幅统一收敛到 launchPayQuery，requestPaymentPage 只转交入口。
    request_pay = function_body(mw, "MainWindow::launchPayQuery") \
        or function_body(mw, "MainWindow::requestPaymentPage")
    need("queryNoCompleteOrder" in request_pay and "queryTicket(" not in request_pay,
         "L47: 支付页入口必须走支付页查询而非余票查询")
    retry_pay_link = slice_between(mw, 'link == QStringLiteral("retry-payment")',
                                   'link == QStringLiteral("log")', 600)
    need("requestPaymentPage()" in retry_pay_link and "core::ToastAction::RetryPaymentPage" in mw,
         "L47: Toast retry-payment 链接必须调用 requestPaymentPage() 且反馈携带 RetryPaymentPage")
    tg_body = function_body(mw, "MainWindow::toggleGrabWithValidation")
    need("settleResultTableOnFailure(" in tg_body and "setQueryError(" not in tg_body,
         "L70: toggleGrabWithValidation 校验失败须保留非空表（settleResultTableOnFailure）")
    need("settleResultTableOnFailure(" in qt_body and "m_table->setQueryError(" not in qt_body,
         "L70: queryTicket 校验失败须用 settleResultTableOnFailure 而非 setQueryError")

    parts = t["parts"]
    sn = function_body(parts, "ToastPresenter::showNow")
    need('QStringLiteral("retry-payment")' in sn and "core::ToastAction::RetryPaymentPage" in sn,
         "L47: ToastPresenter 须按 RetryPaymentPage 输出 retry-payment 链接")

    fb = t["feedback"]
    need("enum class ToastAction" in fb and "RetryPaymentPage" in fb and "toastAction" in fb,
         "L47: FeedbackMessage 须携带 ToastAction 枚举")

    ac = t["appcontroller"]
    ses = slice_between(ac, "IPassengerService::sessionExpired", "\n    });", 1500)
    need("m_executor->post" in ses and "reportSessionLost" in ses,
         "L49: sessionExpired 须经由 executor 投递 reportSessionLost（网络线程守卫）")

    fv = function_body(t["flowview"], "FlowView::showVersionDialog")
    need("onYes(rc == QDialog::Accepted)" in fv and "no.setDefault(true)" in fv,
         "L43: 版本对话框须结算 exec 结果且默认按钮为“否”")

    logd = t["logdock"]
    clear_blk = slice_between(logd, "logHistoryClearButton", "hlayout->addStretch()", 3000)
    need("QMessageBox" in clear_blk and "setDefaultButton(cancelPb)" in clear_blk
         and "setAutoDefault(false)" in clear_blk and "m_pendingHistory.clear()" in clear_blk,
         "L50: 历史清空须二次确认、默认取消、autoDefault=false 且同步清数据源")
    main_clear_blk = slice_between(logd, "logClearButton", "logExportButton", 3000)
    need("QMessageBox" in main_clear_blk and "setDefaultButton(cancelPb)" in main_clear_blk
         and "setAutoDefault(false)" in main_clear_blk and "clearLog()" in main_clear_blk,
         "L58: 运行日志清空须二次确认、默认取消、autoDefault=false 并调用 clearLog()")
    sh = function_body(logd, "LogDock::showHistoryDialog")
    need("setPlainText(" in sh and "appendLogLine(" not in sh and "setWindowTitle" not in sh,
         "L50: 历史窗口须批量一次性回填（setPlainText）而非逐行 appendLogLine")
    need("setPlaceholderText(" in logd and "setWindowTitle(tr(\"历史提交记录" in logd,
         "L50: 历史窗口须有明确标题与占位文本")

    bd = t["buttondelegate"]
    paint_b = function_body(bd, "ButtonDelegate::paint")
    need("drawRoundedRect(" in paint_b and "pressed" in paint_b and "hovered" in paint_b,
         "L52: ButtonDelegate 须自绘按下/悬停/选中底色")
    sbe = function_body(bd, "ButtonDelegate::setButtonsEnabled")
    need("m_pressed = QPersistentModelIndex()" in sbe, "L52: setButtonsEnabled 切换须清空 m_pressed")
    ee = function_body(bd, "ButtonDelegate::editorEvent")
    need("leftRelease" in ee and "m_pressed = QPersistentModelIndex()" in ee, "L52: release 须无条件清 m_pressed")
    he = function_body(bd, "ButtonDelegate::helpEvent")
    need("QToolTip::showText" in he and "停止抢票" in he and "helpEvent" in t["buttondelegate_h"],
         "L52: ButtonDelegate 须实现按状态变化的 helpEvent 提示")

    cl = t["customlabel"]
    sc = function_body(cl, "CheckedLabel::setChecked")
    need('setProperty("selected", checked)' in sc and "setAccessibleDescription(" in sc
         and (("unpolish" in sc and "polish" in sc) or "repolish(" in sc),
         "L53: CheckedLabel::setChecked 须同步 selected 属性/无障碍描述/polish")
    sa = function_body(cl, "MultiAreaLabel::setAreaSelected")
    ssync = function_body(cl, "MultiAreaLabel::syncSelectionState")
    need("syncSelectionState()" in sa and "setChecked(" in (sa + ssync),
         "L53/L64: setAreaSelected 须经 syncSelectionState/setChecked 同步全部格子")
    saan = function_body(cl, "MultiAreaLabel::setAreaAccessibleName")
    need('areaList[area]->setAccessibleDescription(tr("未选"));' not in saan,
         "L53: setAreaAccessibleName 不得无条件把已选描述覆盖为未选")

    tc = t["tablecontroller"]
    need("reconcileSortColumn()" in function_body(tc, "TrainTableController::setDetailMode")
         and "reconcileSortColumn()" in function_body(tc, "TrainTableController::restoreHeaderState"),
         "L54: setDetailMode 与 restoreHeaderState 末尾须调用 reconcileSortColumn")
    rs = function_body(tc, "TrainTableController::reconcileSortColumn")
    need("isColumnHidden(sortColumn)" in rs and "ESTARTTIMECOL" in rs
         and "sortByColumn(ESEATSUMMARYCOL" not in rs,
         "L54/M12: reconcileSortColumn 须把隐藏排序列迁到可见出发时间列而非摘要列")
    sfa = function_body(tc, "TrainTableController::setFlowActive")
    need("m_hintLabel->setText(" in sfa, "L52: setFlowActive 须同步常驻操作提示文案")
    present_b = function_body(tc, "TrainTableController::present")
    g_idx = present_b.find("m_selection != nullptr && !grabbing && !m_flowActive")
    guard_blk = brace_block(present_b, present_b.find("{", g_idx)) if g_idx >= 0 else ""
    need("replaceKnownTrains" in guard_blk and "finishAddingTrains" in guard_blk
         and "m_selection->addTrains(" not in present_b,
         "L69: present 须在守卫块内整体替换 knownTrains（非只增不删的 addTrains）")

    qp = t["querypanel"]
    aw = function_body(qp, "QueryPanel::appendWidget")
    need("m_moreMenu->addAction(" in aw and "m_extraWidgetActions.insert" in aw
         and ("->click(" in aw or ".click(" in aw),
         "L55: appendWidget 须把扩展控件代理动作加入 m_moreMenu 并触发原控件 click")
    uce = function_body(qp, "QueryPanel::updateControlEnabled")
    need("m_extraWidgetActions" in uce and "setEnabled(" in uce, "L55: updateControlEnabled 须同步菜单代理动作启用态")

    rs_sum = function_body(t["selectionpanel"], "SelectionPanel::refreshSummaries")
    train_seg = slice_between(rs_sum, "QStringList trains;", "m_trainTips->setElidedText", 900)
    need("trainList()" in train_seg and "trainKeyText(key)" in train_seg
         and ".remove(" not in train_seg and ".sort(" not in train_seg,
         "L56: 车次摘要须按 trainList 原顺序原样输出 trainKeyText，禁删括号/字典序重排")

    rkt = function_body(t["selectionmodel"], "SelectionModel::replaceKnownTrains")
    need("m_knownTrains = nextKnown" in rkt and "markDirty(DirtyKnown)" in rkt and "m_trainSet.clear()" not in rkt,
         "L69: replaceKnownTrains 须整体替换 knownTrains 并广播 DirtyKnown 且保留已选")

    dl = t["doublelist"]
    need("WA_AlwaysShowToolTips" in function_body(dl, "DoubleListWidget::setDisableEdit")
         and "setToolTip" in function_body(dl, "DoubleListWidget::setEnableEdit"),
         "L60: DoubleListWidget 冻结/解冻须设置并恢复按钮提示")

    for key, label in (("passengerdialog", "PassengerDialog"), ("trainnodialog", "TrainNoDialog"),
                       ("seattypedialog", "SeatTypeDialog")):
        txt = t[key]
        en = function_body(txt, f"{label}::enterGrabTicketMode")
        ex = function_body(txt, f"{label}::exitGrabTicketMode")
        need("m_lockHint->show()" in en and "下一轮" in en and "setToolTip(" in en,
             f"L60: {label} 抢票中须显示 grabLockHint 并给策略下一轮生效提示")
        need("m_lockHint->hide()" in ex, f"L60: {label} 退出抢票须隐藏 grabLockHint")
        need("grabLockHint" in txt, f"L60: {label} 须创建 objectName=grabLockHint 的提示标签")

    sd = t["settingdialog"]
    need("各页修改即时保存；带“应用”按钮的项需点击后生效" in sd, "L61: 设置外壳顶部说明须区分显式应用项")
    ce = function_body(sd, "SettingDialog::closeEvent")
    need("confirmUnappliedCdn()" in ce and "event->ignore()" in ce,
         "L61/M27: closeEvent 须经共用确认函数拦截未应用 CDN 节点并支持取消关闭")
    cdn = t["cdnsettingspage"]
    ip_seg = slice_between(cdn, "connect(m_ipCombo", "connect(m_regionCombo", 2500)
    need("setApplyDirty(" in ip_seg, "L61: CDN 节点下拉切换须按已应用节点比较后 setApplyDirty")
    ap_seg = slice_between(cdn, "connect(m_applyPb", "CDN 未启用", 2000)
    need("setApplyDirty(false)" in ap_seg and 'QStringLiteral("cdnApplyButton")' in cdn,
         "L61: 应用按钮须有 objectName 并在点击后清除 dirty")

    qss = t["qss"]
    need("QPushButton:default" in qss, "L45: QSS 须补 QPushButton:default 规则")
    need('CheckedLabel[selected="true"]' in qss, "L53: QSS 须有 CheckedLabel[selected] 选中规则")
    need('cdnApplyButton[dirty="true"]' in qss, "L61: QSS 须有 CDN 应用按钮 dirty 高亮规则")
    link_seg = slice_between(qss, "QPushButton#linkButton {", "}", 400)
    need("min-height: 26px" in link_seg or "min-height: 24px" in link_seg, "L42: #linkButton QSS 须有放大后的最小热区")

    return problems


GOOD: dict[str, str] = {
    "mainwindow": """
        void f() {
            QPushButton *refreshPb = new QPushButton();
            refreshPb->setMinimumSize(56, 28);
        }
        void MainWindow::queryTicket() {
            if (generation != 0) { run(); } else if (!autoRefresh) {
                showToast({tr("查询进行中，请稍候…"), core::FeedbackSeverity::Info, false});
            }
            m_table->settleResultTableOnFailure(msg);
        }
        void MainWindow::toggleGrabWithValidation() { m_table->settleResultTableOnFailure(msg); }
        void MainWindow::closeEvent(QCloseEvent *e) {
            stay->setObjectName(QStringLiteral("secondaryButton"));
            quit->setObjectName(QStringLiteral("dangerButton"));
        }
        void MainWindow::requestPaymentPage() { pay->queryNoCompleteOrder(); }
        void wire() {
            if (link == QStringLiteral("retry-payment")) { requestPaymentPage(); }
            else if (link == QStringLiteral("log")) { showLogs(); }
            showToast({msg, core::FeedbackSeverity::Error, true, core::ToastAction::RetryPaymentPage});
        }
    """,
    "parts": """
        void ToastPresenter::showNow(const core::FeedbackMessage &message) {
            if (message.toastAction == core::ToastAction::RetryPaymentPage) action = QStringLiteral("retry-payment");
        }
    """,
    "feedback": """
        enum class ToastAction { RetryQuery, RetryPaymentPage };
        struct FeedbackMessage { bool retryable; ToastAction toastAction = ToastAction::RetryQuery; };
    """,
    "appcontroller": """
        void wire() {
            connect(m_passenger, &IPassengerService::sessionExpired, this, [this]() {
                m_executor->post([login = m_login]() { login->reportSessionLost(); });
            });
        }
    """,
    "flowview": """
        void FlowView::showVersionDialog() {
            no.setDefault(true);
            const int rc = dialog.exec();
            if (onYes) { onYes(rc == QDialog::Accepted); }
        }
    """,
    "logdock": """
        void ctor() {
            mainClearPb->setObjectName(QStringLiteral("logClearButton"));
            { QMessageBox box; box.setDefaultButton(cancelPb); cancelPb->setAutoDefault(false); clearLog(); }
            logExport->setObjectName(QStringLiteral("logExportButton"));
            m_historyDialog->setWindowTitle(tr("历史提交记录"));
            m_historyBrowser->setPlaceholderText(tr("暂无历史提交记录"));
            historyClearPb->setObjectName(QStringLiteral("logHistoryClearButton"));
            QMessageBox box; box.setDefaultButton(cancelPb);
            cancelPb->setAutoDefault(false); okPb->setAutoDefault(false);
            m_pendingHistory.clear();
            hlayout->addStretch();
        }
        void LogDock::showHistoryDialog() {
            m_historyBrowser->setPlainText(lines.join(QLatin1Char('\\n')));
        }
    """,
    "buttondelegate": """
        void ButtonDelegate::paint(QPainter *p, const QStyleOptionViewItem &, const QModelIndex &) const {
            bool pressed = false; bool hovered = false;
            if (pressed || hovered) { painter->drawRoundedRect(r, 4, 4); }
        }
        void ButtonDelegate::setButtonsEnabled(bool enabled) { m_pressed = QPersistentModelIndex(); }
        bool ButtonDelegate::editorEvent(QEvent *, QAbstractItemModel *, const QStyleOptionViewItem &, const QModelIndex &) {
            bool leftRelease = true;
            if (leftRelease) { m_pressed = QPersistentModelIndex(); }
        }
        bool ButtonDelegate::helpEvent(QHelpEvent *, QAbstractItemView *v, const QStyleOptionViewItem &, const QModelIndex &) {
            QToolTip::showText(p, tr("停止抢票后可修改"), v);
        }
    """,
    "buttondelegate_h": "class ButtonDelegate { bool helpEvent(QHelpEvent *, QAbstractItemView *, const QStyleOptionViewItem &, const QModelIndex &) override; };",
    "customlabel": """
        void CheckedLabel::setChecked(bool checked) {
            setProperty("selected", checked); setAccessibleDescription(checked ? a : b);
            style()->unpolish(this); style()->polish(this);
        }
        void MultiAreaLabel::setAreaSelected(int area) { areaSel = area; syncSelectionState(); }
        void MultiAreaLabel::syncSelectionState() { for (int i=0;i<count;i++) areaList[i]->setChecked(i == areaSel); }
        void MultiAreaLabel::setAreaAccessibleName(int area, const QString &name) {
            areaList[area]->setAccessibleDescription(areaList[area]->property("selected").toBool() ? a : b);
        }
    """,
    "tablecontroller": """
        void TrainTableController::setDetailMode(bool d) { applyColumnWidths(); reconcileSortColumn(); }
        void TrainTableController::restoreHeaderState(const QByteArray &) { applyStretchColumn(); reconcileSortColumn(); }
        void TrainTableController::reconcileSortColumn() {
            if (m_view->isColumnHidden(sortColumn)) { m_view->sortByColumn(ESTARTTIMECOL, o); }
        }
        void TrainTableController::setFlowActive(bool a) { m_hintLabel->setText(txt); }
        void TrainTableController::present() {
            if (m_selection != nullptr && !grabbing && !m_flowActive) {
                m_selection->replaceKnownTrains(choices);
                m_selection->finishAddingTrains();
            }
        }
    """,
    "querypanel": """
        void QueryPanel::appendWidget(QWidget *w) {
            QAction *a = m_moreMenu->addAction(w->toolTip());
            m_extraWidgetActions.insert(w, a);
            b->click();
        }
        void QueryPanel::updateControlEnabled() {
            if (QAction *action = m_extraWidgetActions.value(w, nullptr)) action->setEnabled(enabled);
        }
    """,
    "selectionpanel": """
        void SelectionPanel::refreshSummaries() {
            QStringList trains;
            for (const auto &key : m_selectionModel->trainList()) trains.append(core::trainKeyText(key));
            m_trainTips->setElidedText(trains.join(a));
        }
    """,
    "selectionmodel": """
        void SelectionModel::replaceKnownTrains(const QList<core::TrainChoice> &) {
            m_knownTrains = nextKnown; markDirty(DirtyKnown);
        }
    """,
    "doublelist": """
        void DoubleListWidget::setDisableEdit() { w->setAttribute(Qt::WA_AlwaysShowToolTips, true); b->setToolTip(t); }
        void DoubleListWidget::setEnableEdit() { w->setToolTip(orig); }
    """,
    "passengerdialog": """
        void f() { new QLabel; lab->setObjectName(QStringLiteral("grabLockHint")); }
        void PassengerDialog::enterGrabTicketMode() { m_lockHint->show(); rb->setToolTip(tr("下一轮生效")); }
        void PassengerDialog::exitGrabTicketMode() { m_lockHint->hide(); }
    """,
    "trainnodialog": """
        void f() { new QLabel; lab->setObjectName(QStringLiteral("grabLockHint")); }
        void TrainNoDialog::enterGrabTicketMode() { m_lockHint->show(); rb->setToolTip(tr("下一轮生效")); }
        void TrainNoDialog::exitGrabTicketMode() { m_lockHint->hide(); }
    """,
    "seattypedialog": """
        void f() { new QLabel; lab->setObjectName(QStringLiteral("grabLockHint")); }
        void SeatTypeDialog::enterGrabTicketMode() { m_lockHint->show(); rb->setToolTip(tr("下一轮生效")); }
        void SeatTypeDialog::exitGrabTicketMode() { m_lockHint->hide(); }
    """,
    "settingdialog": """
        QLabel *hint = new QLabel(tr("各页修改即时保存；带“应用”按钮的项需点击后生效"), this);
        void SettingDialog::closeEvent(QCloseEvent *event) {
            if (!confirmUnappliedCdn()) { event->ignore(); return; }
        }
    """,
    "cdnsettingspage": """
        void f() {
            m_applyPb->setObjectName(QStringLiteral("cdnApplyButton"));
            connect(m_ipCombo, sig, this, [this]() { setApplyDirty(true); });
            connect(m_regionCombo, sig, this, []() {});
            connect(m_applyPb, clicked, this, [this]() { setApplyDirty(false); });
            tr("CDN 未启用");
        }
    """,
    "qss": """
QPushButton:default { border: 2px solid #1F6FB2; }
CheckedLabel[selected="true"] { border-color: #1F6FB2; }
QPushButton#cdnApplyButton[dirty="true"] { background: #FEF3C7; }
QPushButton#linkButton { min-height: 26px; min-width: 52px; }
""",
}


def selftest() -> bool:
    base = findings_from_texts(GOOD)
    if base:
        print("SELFTEST: 基线正例未通过:", base)
        return False

    cases = [
        ("L42 静默吞掉手动刷新", "mainwindow", "else if (!autoRefresh)", "else if (false)"),
        ("L43 去掉默认否按钮", "flowview", "no.setDefault(true);", ""),
        ("L45 去掉危险按钮标识", "mainwindow", 'quit->setObjectName(QStringLiteral("dangerButton"));', ""),
        ("L47 支付重试回落查票", "mainwindow", "pay->queryNoCompleteOrder();", "pay->queryTicket(input);"),
        ("L47 retry-payment 链接调错函数", "mainwindow", 'link == QStringLiteral("retry-payment")]) { requestPaymentPage(); }'.replace('])', ')'),
         'link == QStringLiteral("retry-payment")) { queryTicket(); }'),
        ("L49 直接 GUI 线程调 reportSessionLost", "appcontroller", "m_executor->post([login = m_login]() { login->reportSessionLost(); });",
         "m_login->reportSessionLost();"),
        ("L50 去掉默认取消确认", "logdock", "box.setDefaultButton(cancelPb);", ""),
        ("L50 退回逐行重放", "logdock", "m_historyBrowser->setPlainText(lines.join(QLatin1Char('\\n')));",
         "for (auto &e : m_pendingHistory) appendLogLine(m_historyBrowser, e.first, e.second);"),
        ("L52 删掉禁用原因提示", "buttondelegate", 'tr("停止抢票后可修改")', 'QString()'),
        ("L53 去掉 selected 动态属性", "customlabel", 'setProperty("selected", checked);', ""),
        ("L54 静默改成摘要列排序", "tablecontroller", "m_view->sortByColumn(ESTARTTIMECOL, o);", "m_view->sortByColumn(ESEATSUMMARYCOL, o);"),
        ("L55 不把扩展按钮放进更多菜单", "querypanel", "m_moreMenu->addAction(w->toolTip());", "QAction *unused = nullptr; (void)unused;"),
        ("L56 恢复删左括号", "selectionpanel", "trains.append(core::trainKeyText(key));",
         "trains.append(core::trainKeyText(key).remove(QLatin1Char('(')));"),
        ("L60 乘车人弹窗不显示锁定提示", "passengerdialog", "m_lockHint->show();", ""),
        ("L61 去掉关窗未应用拦截", "settingdialog", "confirmUnappliedCdn()", "true"),
        ("L69 退回只增不删 addTrains", "tablecontroller", "m_selection->replaceKnownTrains(choices);", "m_selection->addTrains(choices);"),
        ("L70 校验失败重新清表", "mainwindow", "m_table->settleResultTableOnFailure(msg);", "m_table->setQueryError(msg);"),
    ]
    ok = True
    for label, key, old, new in cases:
        if old not in GOOD[key]:
            print("SELFTEST 夹具锚点缺失:", label)
            ok = False
            continue
        bad = dict(GOOD)
        bad[key] = GOOD[key].replace(old, new, 1)
        found = findings_from_texts(bad)
        if not found:
            print("SELFTEST 漏检负例:", label)
            ok = False
    print("SELFTEST 夹具数:", len(cases))
    return ok


def main() -> int:
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", default=str(ROOT), help="仓库根目录（自测临时副本用）")
    parser.add_argument("--selftest", action="store_true", help="运行内置正负夹具自测")
    args = parser.parse_args()
    if args.selftest:
        return 0 if selftest() else 1
    root = Path(args.root).resolve()
    texts = {key: (root / rel).read_text(encoding="utf-8-sig") for key, rel in PATHS.items()}
    problems = findings_from_texts(texts)
    if problems:
        print("FAIL: L 组交互与状态残留契约被破坏：")
        for p in problems:
            print("  -", p)
        return 1
    print("OK: L42-L70 交互、反馈、锁定、可选集合与历史窗口契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
