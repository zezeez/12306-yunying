#!/usr/bin/env python3
"""守住弹窗、对话框与控件行为契约（D 组 M7/M18/M22/M25/M26/M27/M28/M30）。

  - M7/M30：LineChartView 内嵌态（!isWindow()）吞 Esc 并覆写 reject() 防隐藏；
    折线开启 setPointsVisible(true)/setMarkerSize(5)，横轴两侧留半格（-0.5..8.5）。
  - M18：CompleteEdit 弹层打开显式选中第 0 行；Enter 提交并发 returnPressed/editingFinished，
    Esc 只关弹层（accept 不冒泡关外层对话框），Tab 提交并转焦点；不得在弹层分支 event->ignore()。
  - M22：SeatDialog 用 syncSeatVisual() 统一同步 10 格的图标/selected 属性/accessibleDescription/
    polish；死代码 clearSelectedSeats 已删除。
  - M25：Seat/SeatType/Passenger/TrainNo 四个即时生效弹窗不再用“确定”，按钮为“完成”并带
    settingsHint「更改即时生效，关闭即可」。
  - M26：通知测试状态标签用 notifyTestStatus[state=...]（非 formError）；sendTestMail 先 validateReceivers()；
    字段按启用复选框启停；超时 20s 且文案为「已提交，未能确认送达状态」；服务端无状态回包不静默返回。
  - M27：自定义提示音乐路径只读 + 选择/清除按钮，合法过滤器，取消选择空值守卫不清已存路径。
  - M28：抢票增开列车勾选框放在「抢票范围」分组而非「刷票模式」，标签为「接受增开列车（抢票）」，
    候补页为「接受增开列车（候补）」，默认截止小时统一 24 且初始回填屏蔽信号防互纠。

用法：python scripts/check_dialog_behavior.py [--root DIR]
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
    code = strip_comments(text)
    pos = code.find(signature)
    if pos < 0:
        return ""
    start = code.find("{", pos)
    if start < 0:
        return ""
    depth = 0
    for i in range(start, len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                return code[start:i + 1]
    return ""


PATHS = {
    "linechart": "src/app/charts/linechart.cpp",
    "linechart_h": "include/app/charts/linechart.h",
    "logdock": "src/app/views/widgets/logdock.cpp",
    "completer": "src/app/views/widgets/completeredit.cpp",
    "querypanel": "src/app/views/widgets/querypanel.cpp",
    "selltime": "src/app/views/dialogs/selltimequerydialog.cpp",
    "seat": "src/app/views/dialogs/seatdialog.cpp",
    "seat_h": "include/app/views/dialogs/seatdialog.h",
    "seattype": "src/app/views/dialogs/seattypedialog.cpp",
    "passenger": "src/app/views/dialogs/passengerdialog.cpp",
    "trainno": "src/app/views/dialogs/trainnodialog.cpp",
    "mailpage": "src/app/views/dialogs/settings/notifysettingspage.cpp",
    "wxpage": "src/app/views/dialogs/settings/wxnotifysettingspage.cpp",
    "notifysvc": "src/app/services/notificationservice.cpp",
    "generalpage": "src/app/views/dialogs/settings/generalsettingspage.cpp",
    "grabpage": "src/app/views/dialogs/settings/grabsettingspage.cpp",
    "candpage": "src/app/views/dialogs/settings/candidatesettingspage.cpp",
    "schema": "src/core/config/config_schema.cpp",
    "grabdomain": "include/core/domain/grab_setting.h",
    "qss": "resources/qss/main.qss",
    "tests": "tests/app/widgets/tst_widgets.cpp",
    "barchart": "src/app/charts/barchart.cpp",
    "paypage": "src/app/views/dialogs/settings/paysettingspage.cpp",
    "traintable": "src/app/views/widgets/traintablewidget.cpp",
}


def findings_from_texts(raw: dict[str, str]) -> list[str]:
    texts = {k: strip_comments(v) for k, v in raw.items()}
    problems: list[str] = []

    # ---- M7 / M30：时延图 Esc 与单点折线 ----
    lc, lch = texts["linechart"], texts["linechart_h"]
    if "void reject() override" not in lch or "void keyPressEvent(QKeyEvent *event) override" not in lch:
        problems.append("linechart.h: 缺少 reject()/keyPressEvent 覆写声明（M7）")
    reject = function_body(lc, "LineChartView::reject")
    if "!isWindow()" not in reject or "return;" not in reject:
        problems.append("linechart.cpp reject(): 内嵌态必须早退隐藏逻辑（M7）")
    kp = function_body(lc, "LineChartView::keyPressEvent")
    if "!isWindow()" not in kp or "Qt::Key_Escape" not in kp or "event->ignore()" in kp:
        problems.append("linechart.cpp keyPressEvent(): 内嵌态须吞掉 Esc 且不 ignore（M7）")
    if "m_latencyChart->setWindowFlags(Qt::Widget)" not in texts["logdock"]:
        problems.append("logdock.cpp: 内嵌时延图必须 setWindowFlags(Qt::Widget) 去掉 QDialog 窗口属性（M7）")
    if "setPointsVisible(true)" not in lc or "setMarkerSize(" not in lc:
        problems.append("linechart.cpp: 必须开启 pointsVisible 与 markerSize（M30）")
    if "setRange(-0.5, 8.5)" not in lc or "setRange(0, 8)" in lc:
        problems.append("linechart.cpp: 横轴范围须两侧留半格 setRange(-0.5, 8.5)（M30）")

    # ---- M18：站名补全弹层键盘行为 ----
    ce = texts["completer"]
    upd = function_body(ce, "void InputCompleter::update")
    if "setCurrentRow(0)" not in upd or "popup()->setCurrentIndex(" not in upd:
        problems.append("completeredit.cpp InputCompleter::update(): 弹层打开须显式选中第 0 行（M18）")
    ins = function_body(ce, "void CompleteEdit::insertCompletion")
    if "editingFinished" not in ins:
        problems.append("completeredit.cpp insertCompletion(): 提交候选须补发 editingFinished（M18）")
    cekp = function_body(ce, "void CompleteEdit::keyPressEvent")
    if not cekp:
        problems.append("completeredit.cpp: 找不到 CompleteEdit::keyPressEvent（M18）")
    else:
        if "event->ignore()" in cekp:
            problems.append("completeredit.cpp keyPressEvent(): 弹层按键不得再用 event->ignore() 空转（M18）")
        for token in ("Qt::Key_Return", "Qt::Key_Escape",
                      "popup()->hide()", "returnPressed()", "editingFinished"):
            if token not in cekp:
                problems.append(f"completeredit.cpp keyPressEvent(): 缺少 {token}（M18）")
    ceev = function_body(ce, "bool CompleteEdit::event")
    if "Qt::Key_Tab" not in ceev or "Qt::Key_Backtab" not in ceev or "popup()->hide()" not in ceev:
        problems.append("completeredit.cpp event(): 须在 QWidget::event 切焦点前处理弹层 Tab/Backtab（M18）")
    if "&CompleteEdit::returnPressed" not in texts["querypanel"]:
        problems.append("querypanel.cpp: 站名补全编辑器须连接 returnPressed（M18）")
    st = texts["selltime"]
    if "queryStaLe->setCompleter(ic)" not in st or "returnPressed" not in st:
        problems.append("selltimequerydialog.cpp: 起售查询须接 CompleteEdit 补全与 returnPressed（M18）")

    # ---- M22：选座视觉/无障碍同步 ----
    sd, sdh = texts["seat"], texts["seat_h"]
    sync = function_body(sd, "void SeatDialog::syncSeatVisual")
    for token in ("setPixmap(", '"selected"', "setAccessibleDescription(", "unpolish(", "polish("):
        if token not in sync:
            problems.append(f"seatdialog.cpp syncSeatVisual(): 缺少 {token}（M22）")
    if "syncSeatVisual()" not in function_body(sd, "void SeatDialog::showSeatType"):
        problems.append("seatdialog.cpp showSeatType(): 切席别必须经 syncSeatVisual() 同步视觉与无障碍（M22）")
    if "clearSelectedSeats" in sd or "clearSelectedSeats" in sdh:
        problems.append("seatdialog: 死代码 clearSelectedSeats 应删除或接入（M22）")

    # ---- M25：四个即时生效选择弹窗按钮语义 ----
    for key, label in (("seat", "seatdialog.cpp"), ("seattype", "seattypedialog.cpp"),
                       ("passenger", "passengerdialog.cpp"), ("trainno", "trainnodialog.cpp")):
        t = texts[key]
        if re.search(r'new\s+QPushButton\s*\(\s*(?:tr|_)\("确定"\)', t) or \
                re.search(r'setText\s*\(\s*_\("确定"\)', t):
            problems.append(f"{label}: 即时生效弹窗不得再用“确定”按钮文案（M25）")
        if 'tr("完成")' not in t:
            problems.append(f"{label}: 关闭主按钮应命名为“完成”（M25）")
        if 'tr("更改即时生效，关闭即可")' not in t or "settingsHint" not in t:
            problems.append(f"{label}: 缺少 settingsHint「更改即时生效，关闭即可」提示（M25）")

    # ---- M26：通知测试发送反馈 ----
    mp, wp = texts["mailpage"], texts["wxpage"]
    if 'emailTestMsgLa->setObjectName(QStringLiteral("notifyTestStatus"))' not in mp:
        problems.append("notifysettingspage.cpp: 邮件测试标签须用 notifyTestStatus 对象名（M26）")
    if 'wxNotifyLabel->setObjectName(QStringLiteral("notifyTestStatus"))' not in wp:
        problems.append("wxnotifysettingspage.cpp: 微信测试标签须用 notifyTestStatus 对象名（M26）")
    qss = raw["qss"]
    for sel in ("QLabel#notifyTestStatus", 'QLabel#notifyTestStatus[state="error"]',
                'QLabel#notifyTestStatus[state="success"]', 'QLabel#notifyTestStatus[state="pending"]'):
        if sel not in qss:
            problems.append(f"main.qss: 缺少 {sel} 状态色规则（M26）")
    stm = function_body(mp, "void NotifySettingsPage::sendTestMail")
    if "validateReceivers(true)" not in stm or "m_notifications->sendTestMail()" not in stm:
        problems.append("notifysettingspage.cpp sendTestMail(): 必须先 validateReceivers() 再投递（M26）")
    elif stm.find("validateReceivers(true)") > stm.find("m_notifications->sendTestMail()"):
        problems.append("notifysettingspage.cpp sendTestMail(): validateReceivers() 必须在投递之前（M26）")
    vr = function_body(mp, "bool NotifySettingsPage::validateReceivers")
    if not vr or "return false;" not in vr:
        problems.append("notifysettingspage.cpp: 缺少可返回失败的 validateReceivers() 实现（M26）")
    if "validateReceivers(true);" not in mp.replace("void NotifySettingsPage::sendTestMail()", ""):
        problems.append("notifysettingspage.cpp: editingFinished 须共用 validateReceivers 校验（M26）")
    if "setEnabled(enabled)" not in mp or "notifyEmailCB" not in mp:
        problems.append("notifysettingspage.cpp: 邮件字段须按启用复选框启停（M26）")
    if "setInterval(20 * 1000)" not in wp:
        problems.append("wxnotifysettingspage.cpp: 测试超时定时器须放宽到 20s（M26）")
    for key, label in (("mailpage", "邮件页"), ("wxpage", "微信页")):
        if 'tr("已提交，未能确认送达状态")' not in texts[key]:
            problems.append(f"{label}: 超时文案须为「已提交，未能确认送达状态」（M26）")
    if "ConfigWriteGuard" not in wp or "ConfigWriteGuard" not in mp:
        problems.append("notify/wx 设置页: 未持久化的秘密键测试前须用 ConfigWriteGuard 只同步内存模型（M26）")
    wxst = function_body(texts["notifysvc"], "void NotificationService::onWxNotifyStatus")
    m = re.search(r"if\s*\(\s*!status\.hasStatus\s*\)\s*\{([\s\S]*?)\}", wxst)
    if m is None or "emit wxNotifyStatus" not in m.group(1):
        problems.append("notificationservice.cpp: !status.hasStatus 时不得静默返回，须发 wxNotifyStatus（M26）")

    # ---- M27：自定义提示音乐 ----
    gp = texts["generalpage"]
    if "customLe->setReadOnly(true)" not in gp or "customMusicClearButton" not in gp:
        problems.append("generalsettingspage.cpp: 音乐路径须只读并提供显式“清除”按钮（M27）")
    if re.search(r"fileName\.isEmpty\(\)\s*\)\s*\{\s*return;", gp) is None:
        problems.append("generalsettingspage.cpp: 文件选择取消（空串）须直接 return（M27）")
    if "*.mp3 *.wav)" in gp and ";;" not in gp[gp.find("*.mp3 *.wav"):gp.find("*.mp3 *.wav") + 60]:
        problems.append("generalsettingspage.cpp: 文件过滤器仍用非法的 *.mp3 *.wav 写法（M27）")
    if ";;" not in gp[gp.find("QFileDialog::getOpenFileName") - 200:
                     gp.find("QFileDialog::getOpenFileName") + 400]:
        problems.append("generalsettingspage.cpp: 文件选择过滤器须用 ;; 分隔多个过滤器组（M27）")
    if "customHint" not in gp or "playMusic" not in gp:
        problems.append("generalsettingspage.cpp: 自定义音乐提示须随 playMusic/custom 状态区分（M27）")

    # ---- M28：增开列车分组、标签与默认截止小时 ----
    grp, cdp = texts["grabpage"], texts["candpage"]
    if 'tr("接受增开列车（抢票）")' not in grp or 'tr("抢票范围")' not in grp:
        problems.append("grabsettingspage.cpp: 缺少「接受增开列车（抢票）」或「抢票范围」分组（M28）")
    if "scopeLayout->addLayout(hlayout1)" not in grp or \
            re.search(r"vlayout1->addLayout\(hlayout1\)\s*;\s*gbox->setLayout", grp):
        problems.append("grabsettingspage.cpp: 增开列车行不得留在「刷票模式」vlayout1 分组（M28）")
    if 'tr("接受增开列车（候补）")' not in cdp:
        problems.append("candidatesettingspage.cpp: 标签须为「接受增开列车（候补）」（M28）")
    if "kCandidateSettingExtraEndHour, 24" not in cdp or \
            "kCandidateSettingExtraEndHour, ConfigValueType::Int, QVariant(24)" not in texts["schema"] or \
            "extraCandidateEndHour = 24" not in texts["grabdomain"]:
        problems.append("候补增开列车默认截止小时须统一为 24（页面/schema/模型一致，M28）")
    cand_init = cdp[cdp.find("const QSignalBlocker blockStart(sbox1)"):]
    if not cand_init or cand_init.find("sbox1->setValue") > cand_init.find("sbox2->setValue"):
        problems.append("candidatesettingspage.cpp: 回填须先 sbox1 后 sbox2 并加 QSignalBlocker（M28）")

    # ---- 回归测试留存 ----
    tests = raw["tests"]
    for case in ("lineChartEmbeddedEscDoesNotHideAndSinglePointVisible",
                 "completerPopupEnterEscTabBehave",
                 "seatVisualSyncAcrossTypeSwitchAndClear",
                 "selectionDialogsUseInstantEffectWording",
                 "grabAcceptNewTrainSeparatedIntoScopeGroup",
                 "paySettingsPageBankNamesAndCurrentTitleSync",
                 "seatCandidateFlipRefreshesColorInWriteRow",
                 "lineChartHidesEmptyLegendByDefault"):
        if case not in tests:
            problems.append(f"tst_widgets.cpp: 缺少回归用例 {case}()")

    # ---- L58：日志零命中覆盖层、placeholder、导出与历史窗口最小尺寸 ----
    ld = texts["logdock"]
    if "logFilterEmptyHint" not in ld or "positionFilterEmptyLabel()" not in ld \
            or 'setPlaceholderText(tr("暂无运行日志"))' not in ld:
        problems.append("logdock.cpp: 须有过滤零命中覆盖层与运行日志 placeholder（L58）")
    rff = function_body(ld, "void LogDock::refreshFilterFeedback")
    if "positionFilterEmptyLabel()" not in rff or "setText(" in rff and "m_browser->setText" in rff:
        problems.append("logdock.cpp refreshFilterFeedback(): 须刷新零命中覆盖层且不污染日志文档（L58）")
    if "logHistoryExportButton" not in ld or "QFileDialog::getSaveFileName" not in ld \
            or "setMinimumSize(720, 480)" not in ld:
        problems.append("logdock.cpp: 历史提交窗口须支持导出与合理默认/最小尺寸（L58）")

    # ---- L65：柱状图短标签、单位横轴标题与最小尺寸 ----
    bc = texts["barchart"]
    if "QStringLiteral(\"%1h\")" not in bc or 'axisX->setTitleText(_("小时前"))' not in bc \
            or "setMinimumSize(720, 420)" not in bc:
        problems.append("barchart.cpp: 横轴须用短标签“现在/%1h”、标题“小时前”并设最小尺寸（L65）")

    # ---- L66：时延图构造末尾隐藏空图例 ----
    lc_ctor = function_body(lc, "LineChartView::LineChartView")
    if "chart->legend()->hide();" not in lc_ctor:
        problems.append("linechart.cpp 构造函数: 末尾须调用 chart->legend()->hide()（L66）")

    # ---- L64 / L76：MultiAreaLabel 同步入口、可见当前方式标题与表驱动名称 ----
    pp = texts["paypage"]
    if "kPayBanks" not in pp or "QT_TR_NOOP(\"中铁银通\")" not in pp \
            or "QT_TR_NOOP(\"VISA 国际卡\")" not in pp or "中铁网络" in pp or "网银支付" in pp.replace("QT_TR_NOOP(\"网银支付\")", ""):
        problems.append("paysettingspage.cpp: 后两项须按 PayMethodE 表驱动命名为中铁银通/VISA 国际卡（L76）")
    if "payMethodTitle" not in pp or "支付方式（当前：%1）" not in pp:
        problems.append("paysettingspage.cpp: 支付方式栅格上方须有可见“当前”标题（L64）")

    tt = function_body(texts["traintable"], "TrainTableWidget::writeRow")
    if "CANCANDIDATE(previousType) != cell.candidateAllowed" not in tt or "applySeatColor" not in tt:
        problems.append("traintablewidget.cpp writeRow(): 文本不变但候补位翻转时须重刷前景色（L79）")

    return problems


def selftest() -> bool:
    good = {
        "linechart": """
            void LineChartView::reject() { if (!isWindow()) { return; } QDialog::reject(); }
            void LineChartView::keyPressEvent(QKeyEvent *e) { if (!isWindow() && e->key() == Qt::Key_Escape) { e->accept(); return; } QDialog::keyPressEvent(e); }
            void LineChartView::setup() { series->setPointsVisible(true); series->setMarkerSize(5); absSeries[0]->setRange(-0.5, 8.5); }
            LineChartView::LineChartView(QWidget *p) { chart->legend()->hide(); }
        """,
        "linechart_h": "void reject() override; void keyPressEvent(QKeyEvent *event) override;",
        "logdock": """
            void LogDock::setup() {
                m_latencyChart->setWindowFlags(Qt::Widget);
                const char *n = "logFilterEmptyHint"; (void)n;
                m_browser->setPlaceholderText(tr("暂无运行日志"));
                setMinimumSize(720, 480);
                historyExport->setObjectName(QStringLiteral("logHistoryExportButton"));
                QFileDialog::getSaveFileName();
            }
            void LogDock::positionFilterEmptyLabel() {}
            void LogDock::refreshFilterFeedback() { positionFilterEmptyLabel(); }
        """,
        "completer": """
            void InputCompleter::update(const QByteArray &w) { complete(); setCurrentRow(0); popup()->setCurrentIndex(first); }
            void CompleteEdit::insertCompletion(const QString &c) { setText(c); emit editingFinished(); }
            void CompleteEdit::keyPressEvent(QKeyEvent *e) {
                switch (e->key()) {
                case Qt::Key_Return: c->popup()->hide(); emit returnPressed(); emit editingFinished(); break;
                case Qt::Key_Escape: c->popup()->hide(); event->accept(); return;
                }
            }
            bool CompleteEdit::event(QEvent *e) { if (Qt::Key_Tab || Qt::Key_Backtab) { c->popup()->hide(); } return QLineEdit::event(e); }
        """,
        "querypanel": "connect(m_fromLe, &CompleteEdit::returnPressed, this, []() {});",
        "selltime": "queryStaLe->setCompleter(ic); connect(queryStaLe, &QLineEdit::returnPressed, this, &SellTimeQueryDialog::queryScName);",
        "seat": """
            void SeatDialog::syncSeatVisual() { seat->setPixmap(px); seat->setProperty("selected", chosen); seat->setAccessibleDescription(d); seat->style()->unpolish(seat); seat->style()->polish(seat); }
            void SeatDialog::showSeatType(int index) { syncSeatVisual(); }
            QPushButton *b = new QPushButton(tr("完成"));
            QLabel *h = new QLabel(tr("更改即时生效，关闭即可")); h->setObjectName("settingsHint");
        """,
        "seat_h": "void syncSeatVisual();",
        "seattype": 'QPushButton *b = new QPushButton(tr("完成")); QLabel *h = new QLabel(tr("更改即时生效，关闭即可")); h->setObjectName("settingsHint");',
        "passenger": 'QPushButton *b = new QPushButton(tr("完成")); QLabel *h = new QLabel(tr("更改即时生效，关闭即可")); h->setObjectName("settingsHint");',
        "trainno": 'QPushButton *b = new QPushButton(tr("完成")); QLabel *h = new QLabel(tr("更改即时生效，关闭即可")); h->setObjectName("settingsHint");',
        "mailpage": """
            bool NotifySettingsPage::validateReceivers(bool r) { if (bad) { return false; } return true; }
            void NotifySettingsPage::sendTestMail() { if (!validateReceivers(true)) return; m_notifications->sendTestMail(); }
            void build() { emailTestMsgLa->setObjectName(QStringLiteral("notifyTestStatus")); w->setEnabled(enabled); validateReceivers(true); ConfigWriteGuard g; notifyEmailCB; setText(tr("已提交，未能确认送达状态")); }
        """,
        "wxpage": 'wxNotifyLabel->setObjectName(QStringLiteral("notifyTestStatus")); m_testTimer->setInterval(20 * 1000); setText(tr("已提交，未能确认送达状态")); ConfigWriteGuard g;',
        "notifysvc": 'void NotificationService::onWxNotifyStatus(const S &status) { if (!status.hasStatus) { emit wxNotifyStatus(m); return; } }',
        "generalpage": """
            customLe->setReadOnly(true); customMusicClearButton; customHint; bool playMusic = true;
            QFileDialog::getOpenFileName(tab, tr("选择"), "./", tr("音频 (*.mp3 *.wav);;MP3 (*.mp3)"));
            if (fileName.isEmpty()) { return; }
        """,
        "grabpage": 'tr("接受增开列车（抢票）"); tr("抢票范围"); scopeLayout->addLayout(hlayout1); gbox->setLayout(vlayout1);',
        "candpage": 'tr("接受增开列车（候补）"); kCandidateSettingExtraEndHour, 24; const QSignalBlocker blockStart(sbox1); sbox1->setValue(a); sbox2->setValue(b);',
        "schema": "{ kCandidateSettingExtraEndHour, ConfigValueType::Int, QVariant(24) },",
        "grabdomain": "int extraCandidateEndHour = 24;",
        "qss": 'QLabel#notifyTestStatus {} QLabel#notifyTestStatus[state="error"] {} QLabel#notifyTestStatus[state="success"] {} QLabel#notifyTestStatus[state="pending"] {}',
        "tests": """
            void lineChartEmbeddedEscDoesNotHideAndSinglePointVisible();
            void completerPopupEnterEscTabBehave();
            void seatVisualSyncAcrossTypeSwitchAndClear();
            void selectionDialogsUseInstantEffectWording();
            void grabAcceptNewTrainSeparatedIntoScopeGroup();
            void paySettingsPageBankNamesAndCurrentTitleSync();
            void seatCandidateFlipRefreshesColorInWriteRow();
            void lineChartHidesEmptyLegendByDefault();
        """,
        "barchart": """
            QString barCategories() { return QStringLiteral("%1h"); }
            void BarChartView::setup() { axisX->setTitleText(_("小时前")); setMinimumSize(720, 420); }
        """,
        "paypage": """
            struct S { const char *n; };
            const S kPayBanks[] = { {"EZHONGTIEYTPAY"}, {"EVISAPAY"} };
            void f() { tr("支付方式（当前：%1）"); payMethodTitle; const char *a = QT_TR_NOOP("中铁银通"); const char *b = QT_TR_NOOP("VISA 国际卡"); (void)a; (void)b; }
        """,
        "traintable": """
            void TrainTableWidget::writeRow() {
                if (CANCANDIDATE(previousType) != cell.candidateAllowed) { applySeatColor(); }
            }
        """,
    }
    base = findings_from_texts(good)
    if base:
        print("SELFTEST: 合法样本未通过：", base)
        return False
    cases = [
        ("M7 内嵌不拦 reject", "linechart",
         "if (!isWindow()) { return; }", "if (false) { return; }"),
        ("M18 Enter 仍 ignore", "completer",
         "c->popup()->hide(); emit returnPressed();", "event->ignore(); return; c->popup()->hide();"),
        ("M22 切席别不同步", "seat", "syncSeatVisual(); }", "}"),
        ("M25 确定文案回潮", "seattype",
         'new QPushButton(tr("完成"))', 'new QPushButton(tr("确定"))'),
        ("M26 测试不校验收件人", "mailpage",
         "if (!validateReceivers(true)) return;", ""),
        ("M26 微信超时回 10s", "wxpage", "setInterval(20 * 1000)", "setInterval(10 * 1000)"),
        ("M26 无状态回包静默", "notifysvc",
         "if (!status.hasStatus) { emit wxNotifyStatus(m); return; }",
         "if (!status.hasStatus) { return; }"),
        ("M27 取消清空路径", "generalpage",
         "if (fileName.isEmpty()) { return; }", ""),
        ("M28 增开列车塞回刷票模式", "grabpage",
         "scopeLayout->addLayout(hlayout1); gbox->setLayout(vlayout1);",
         "vlayout1->addLayout(hlayout1); gbox->setLayout(vlayout1);"),
        ("M28 默认截止小时退回 1", "schema", "QVariant(24)", "QVariant(1)"),
        ("L66 图例未隐藏", "linechart", "chart->legend()->hide();", "chart->legend()->show();"),
        ("L58 覆盖层未刷新", "logdock", "void LogDock::refreshFilterFeedback() { positionFilterEmptyLabel(); }",
         "void LogDock::refreshFilterFeedback() {}"),
        ("L65 长标签回潮无最小宽", "barchart", "setMinimumSize(720, 420);", ""),
        ("L76 中铁银通名称回错", "paypage", 'QT_TR_NOOP("中铁银通")', 'QT_TR_NOOP("中铁网络")'),
        ("L64 可见当前标题缺失", "paypage", "支付方式（当前：%1）", "支付方式"),
        ("L79 候补翻转不重刷颜色", "traintable", "CANCANDIDATE(previousType) != cell.candidateAllowed", "false"),
        ("回归用例被删必红", "tests", "seatCandidateFlipRefreshesColorInWriteRow", "removedRegressionTest"),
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
    ap = argparse.ArgumentParser(description="校验弹窗、对话框与控件行为契约（D 组）")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    texts = {}
    for key, rel in PATHS.items():
        p = root / rel
        texts[key] = p.read_text(encoding="utf-8-sig", errors="replace") if p.exists() else ""
    problems = findings_from_texts(texts)
    if problems:
        print(f"DIALOG BEHAVIOR VIOLATIONS ({len(problems)}):")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 弹窗键盘/选座同步/即时生效文案/通知测试/音乐路径/增开列车/时延图契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
