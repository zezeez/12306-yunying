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
    # 保留字符串字面量中的 //（例如关于对话框里的 https:// 项目地址），只剥真实注释。
    token = re.compile(
        r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|/\*.*?\*/|//[^\n]*',
        flags=re.S)

    def replace(match: re.Match) -> str:
        lit = match.group(0)
        return "" if lit.startswith("/*") or lit.startswith("//") else lit

    return token.sub(replace, text)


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
    "filterdialog": "src/app/views/dialogs/filterdialog.cpp",
    "grabpage": "src/app/views/dialogs/settings/grabsettingspage.cpp",
        "candpage": "src/app/views/dialogs/settings/candidatesettingspage.cpp",
    "schema": "src/core/config/config_schema.cpp",
    "grabdomain": "include/core/domain/grab_setting.h",
    "qss": "resources/qss/main.qss",
    "tests": "tests/app/widgets/tst_widgets.cpp",
    "barchart": "src/app/charts/barchart.cpp",
    "paypage": "src/app/views/dialogs/settings/paysettingspage.cpp",
    "traintable": "src/app/views/widgets/traintablewidget.cpp",
    "settingdialog_h": "include/app/views/dialogs/settingdialog.h",
    "settingdialog": "src/app/views/dialogs/settingdialog.cpp",
    "cdnpage": "src/app/views/dialogs/settings/cdnsettingspage.cpp",
    "mw": "src/app/shell/mainwindow.cpp",
    "logindlg": "src/app/views/dialogs/logindialog.cpp",
    "grabctrl": "src/app/presentation/grabcontroller.cpp",
    "msgmap": "src/app/presentation/analysismessages.cpp",
    "bus_h": "include/core/log/log_bus.h",
    "logdock_h": "include/app/views/widgets/logdock.h",
    "tests_shell": "tests/app/shell/tst_mainwindow_shell.cpp",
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
    if "xAxis->setTickAnchor(0)" not in lc or "xAxis->setTickInterval(2)" not in lc \
            or "setReverse(" in lc or "setRange(0, 8)" in lc:
        problems.append("linechart.cpp: 横轴须刻度锚定 0、间隔 2 且不反转（左 0 最新 → 右 8 旧）")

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
                      "popup()->hide()", "returnPressed()"):
            if token not in cekp:
                problems.append(f"completeredit.cpp keyPressEvent(): 缺少 {token}（M18）")
        # 提交候选走 insertCompletion()（内部 emit editingFinished），或显式 emit。
        if "insertCompletion(" not in cekp and "editingFinished" not in cekp:
            problems.append("completeredit.cpp keyPressEvent(): Enter 提交候选须经 insertCompletion/editingFinished（M18）")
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
    for token in ("setPixmap(", '"selected"', "setAccessibleDescription("):
        if token not in sync:
            problems.append(f"seatdialog.cpp syncSeatVisual(): 缺少 {token}（M22）")
    if "repolish(" not in sync and not ("unpolish(" in sync and "polish(" in sync):
        problems.append("seatdialog.cpp syncSeatVisual(): 缺少样式刷新 repolish/unpolish+polish（M22）")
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


    # ---- L51：补全弹层最小宽度 260 与无匹配占位项 ----
    ce_t = texts["completer"]
    ce_upd2 = function_body(ce_t, "void InputCompleter::update")
    if "kPopupMinWidth = 260" not in ce_t or "setMinimumWidth(kPopupMinWidth)" not in ce_t:
        problems.append("completeredit.cpp: 补全弹层须设最小宽度 260（L51）")
    if "m_placeholder" not in ce_upd2 or "placeholderText()" not in ce_upd2:
        problems.append("completeredit.cpp update(): 无匹配时须显示占位项（L51）")

    # ---- L59 / L68 / L77 / UI-7：起售对话框标题/图标/buddy/结构化结果表/中性状态与换乘整除 ----
    st_t = texts["selltime"]
    for token in ('setWindowTitle(tr("起售时间查询"))', "setWindowIcon(", "setBuddy(queryStaLe)",
                  "QTableWidget", "setSortingEnabled(true)", "applyResultFilter",
                  "copySelectedRows", "setWordWrap(false)"):
        if token not in st_t:
            problems.append(f"selltimequerydialog.cpp: 缺少 {token}（L59/L68/UI-7）")
    if '"formError"' in st_t or "m_queryPb->click(" in st_t:
        problems.append("selltimequerydialog.cpp: 状态不得套用 formError，且不得叠加 query 按钮 click（L59/L68）")
    lt = function_body(st_t, "void SellTimeQueryDialog::queryLcTimeReply")
    if "entry.relayMinutes / 60" not in lt or "entry.relayMinutes > 60" in lt:
        problems.append("selltimequerydialog.cpp queryLcTimeReply(): 小时须用 relayMinutes / 60 整除（L77）")

    # ---- L68：历史提交对话框标题与浏览器 accessibleName ----
    ld_t = texts["logdock"]
    if 'm_historyDialog->setWindowTitle(tr("历史提交记录"))' not in ld_t \
            or "m_historyBrowser->setAccessibleName(" not in ld_t:
        problems.append("logdock.cpp: 历史提交对话框须有窗口标题与浏览器 accessibleName（L68）")

    # ---- L62：候补页额外日期命名、策略说明/互斥提示、分组标题与真实忽略规则 ----
    cd_t = texts["candpage"]
    if 'tr("额外候补日期 1：")' not in cd_t or 'tr("额外候补日期 2：")' not in cd_t \
            or "额外的候补日期：" in cd_t or "顺位" in cd_t:
        problems.append("candidatesettingspage.cpp: 两个额外日期须命名为额外候补日期 1/2，禁称顺位（L62）")
    if "QGroupBox(tr(\"候补策略\"))" not in cd_t or "outLayout->addLayout(hlayout)" in cd_t:
        problems.append("candidatesettingspage.cpp: 分组须有标题“候补策略”且截止时间移入分组内（L62）")
    if not all(tok in cd_t for tok in ("onlyCandidateCB->setToolTip", "prioCandidateCB->setToolTip",
                                     "forceCandidateCB->setToolTip", "candidateStrategyHint")):
        problems.append("candidatesettingspage.cpp: 三个策略复选框须各有说明与互斥关系提示（L62）")
    if "d1 == tourDate" not in cd_t or "d2 == d1" not in cd_t or "candidateDateDuplicateHint" not in cd_t:
        problems.append("candidatesettingspage.cpp: 重复日期提示须按 tourDate / 日期 1 真实规则校验（L62）")

    # ---- L63：筛选对话框车型 FlowLayout 紧凑换行与 Notify/CDN QFormLayout 右对齐 ----
    fd_t = texts["filterdialog"]
    gp_t = texts["generalpage"]
    if "class FlowLayout" not in fd_t or "typeFlow->addWidget(cbAll" not in fd_t:
        problems.append("filterdialog.cpp: 车型须用 FlowLayout 紧凑换行排列（L63）")
    if 'tr("时间同步")' not in gp_t:
        problems.append("generalsettingspage.cpp: 一般设置页须保留时间同步分组（L63）")
    if "trainTypeAllCb" in gp_t or "过滤同城站" in gp_t:
        problems.append("generalsettingspage.cpp: 筛选分组已迁出一般设置页，不得回潮（L63）")
    mp_t = texts["mailpage"]
    if "QFormLayout" not in mp_t or "setLabelAlignment(Qt::AlignRight" not in mp_t \
            or "label->setAlignment(Qt::AlignRight" not in mp_t \
            or "hlayout1->addWidget(testMail);\n    hlayout1->addStretch();" in mp_t:
        problems.append("notifysettingspage.cpp: 须用 QFormLayout 右对齐标签且测试按钮右对齐（L63）")
    cdn_t = texts["cdnpage"]
    if "QFormLayout" not in cdn_t or "setLabelAlignment(Qt::AlignRight" not in cdn_t \
            or "label->setBuddy(field)" not in cdn_t:
        problems.append("cdnsettingspage.cpp: 须用 QFormLayout 右对齐标签并绑定 buddy（L63）")

    # ---- L78：SettingDialog 在 done() 汇聚点保存窗口位置与页签 ----
    if "void done(int result) override;" not in texts["settingdialog_h"]:
        problems.append("settingdialog.h: 须声明 done(int) override（L78）")
    done_b = function_body(texts["settingdialog"], "void SettingDialog::done")
    if "kSettingsDialogGeometry" not in done_b or "kSettingsDialogTabIndex" not in done_b:
        problems.append("settingdialog.cpp done(): 须写入 kSettingsDialogGeometry 与 kSettingsDialogTabIndex（L78）")

    # ---- L67：支付/登录失败用户文案、快捷键与省略号/术语 ----
    mw_t = texts["mw"]
    pf_pos = mw_t.find("paymentFinished")
    pf_blk = mw_t[pf_pos:pf_pos + 1500] if pf_pos >= 0 else ""
    if "paymentFailureUserText" not in mw_t or "paymentFailureUserText" not in pf_blk:
        problems.append("mainwindow.cpp: paymentFinished 须经 paymentFailureUserText 映射中文（L67）")
    if 'tr("Ctrl+Q")' in mw_t or "QKeySequence(Qt::CTRL | Qt::Key_Q)" not in mw_t \
            or 'tr("...")' in mw_t or '..."' in "".join(
                line for line in mw_t.splitlines() if "new QAction(tr(" in line):
        problems.append("mainwindow.cpp: 快捷键须用 QKeySequence(Qt::CTRL|Qt::Key_Q) 且菜单省略号统一为 …（L67）")
    ldg = texts["logindlg"]
    if "当前登录状态暂不接受该操作" not in ldg or "不接受该操作（%1）" in ldg:
        problems.append("logindialog.cpp: loginFlowRejected 不得向用户拼内部 event token（L67）")
    mm = texts["msgmap"]
    if not all(tok in mm for tok in ("paymentFailureUserText", "session-expired", "transient",
                                    "business-rejected")):
        problems.append("analysismessages.cpp: paymentFailureUserText 须覆盖各 FailureCategory 中文文案（L67）")

    # ---- L74：开始抢票确认栏括号与富文本转义 ----
    gph = function_body(texts["grabctrl"], "QString GrabController::grabPromptHtml")
    if "core::trainKeyText(train[i])" not in gph or "remove(" in gph or "trainLabelBody" in gph:
        problems.append("grabcontroller.cpp grabPromptHtml(): 须直接用 trainKeyText 完整括号摘要且禁删括号（L74）")
    if ".toHtmlEscaped()" not in gph:
        problems.append("grabcontroller.cpp grabPromptHtml(): 所有插值字段须 toHtmlEscaped（L74）")

    # ---- L75：关于对话框新文案、可点击项目地址与旧文案清除 ----
    ab_b = function_body(mw_t, "void MainWindow::about")
    if not all(tok in ab_b for tok in (
            "https://github.com/zezeez/12306-yunying/", "项目地址",
            "非 12306 官方客户端", "GPL-3.0", "开源许可证")):
        problems.append("mainwindow.cpp about(): 须含项目地址、免责声明与许可证（L75）")
    if "&&" in ab_b or any(old in ab_b for old in (
            "gethelp@88.com", "op9.top", "THISVERSION", "仅限个人使用", "隐私信息",
            "云映客户端版本", "本程序基于 GPL-3.0 协议开源", "使用与分发请遵守开源许可证约定")):
        problems.append("mainwindow.cpp about(): 不得含字面 && 或任何旧版关于文案（L75）")

    # ---- L48：LogBus 结构化级别驱动只看错误过滤 ----
    if "LevelError" not in texts["bus_h"] or "int level" not in texts["bus_h"]:
        problems.append("log_bus.h: LogBus 须提供 LevelError 级别常量并在信号携带 level（L48）")
    lmf = function_body(ld_t, "bool LogDock::lineMatchesFilter")
    if "LevelError" not in lmf:
        problems.append("logdock.cpp lineMatchesFilter(): 只看错误须按 LogBus 级别过滤（L48）")

    for slot in ("completerPopupMinWidthAndNoMatchPlaceholder",
                 "sellTimeDialogPresentationAndRelayHourBoundary"):
        if slot not in texts["tests"]:
            problems.append(f"tst_widgets.cpp: 缺少 {slot} 回归用例")
    for slot in ("candidatePageLabelsHintsAndDuplicateRule",
                 "settingsPagesGridAndRightAlignedFormLayouts",
                 "paymentFailureUserTextChineseMapping"):
        if slot not in texts["tests_shell"]:
            problems.append(f"tst_mainwindow_shell.cpp: 缺少 {slot} 回归用例")

    return problems


def selftest() -> bool:
    good = {
        "linechart": """
            void LineChartView::reject() { if (!isWindow()) { return; } QDialog::reject(); }
            void LineChartView::keyPressEvent(QKeyEvent *e) { if (!isWindow() && e->key() == Qt::Key_Escape) { e->accept(); return; } QDialog::keyPressEvent(e); }
            void LineChartView::setup() { series->setPointsVisible(true); series->setMarkerSize(3); xAxis->setTickAnchor(0); xAxis->setTickInterval(2); }
            LineChartView::LineChartView(QWidget *p) { chart->legend()->hide(); }
        """,
        "linechart_h": "void reject() override; void keyPressEvent(QKeyEvent *event) override;",
        "logdock": """
            bool LogDock::lineMatchesFilter(const QString &line, int level) const { if (m_filterMode == "error") return level >= core::LogBus::LevelError; return true; }
            void setupHistory() { m_historyDialog->setWindowTitle(tr("历史提交记录")); m_historyBrowser->setAccessibleName(tr("历史提交记录列表")); }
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
            constexpr int kPopupMinWidth = 260; void InputCompleter::update(const QByteArray &w) { complete(); setCurrentRow(0); popup()->setCurrentIndex(first); popup()->setMinimumWidth(kPopupMinWidth); if (empty) { m_placeholder = true; items.append(placeholderText()); } }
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
        "selltime": """
            void setup() {
                queryStaLe->setCompleter(ic); connect(queryStaLe, &QLineEdit::returnPressed, this, &SellTimeQueryDialog::queryScName);
                setWindowTitle(tr("起售时间查询")); setWindowIcon(icn); la->setBuddy(queryStaLe);
                msgLabel->setObjectName("sellTimeStatusLabel"); msgLabel->setWordWrap(true);
                resultTable = new QTableWidget(0, 3, this); resultTable->setSortingEnabled(true); resultTable->setWordWrap(false);
                applyResultFilter(); copySelectedRows();
            }
            void SellTimeQueryDialog::queryLcTimeReply() { hours = entry.relayMinutes / 60; minutes = entry.relayMinutes % 60; }
        """,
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
            QFormLayout *f = new QFormLayout; f->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter); label->setAlignment(Qt::AlignRight);
            hlayout1->addStretch(); hlayout1->addWidget(testMail);
        """,
        "wxpage": 'wxNotifyLabel->setObjectName(QStringLiteral("notifyTestStatus")); m_testTimer->setInterval(20 * 1000); setText(tr("已提交，未能确认送达状态")); ConfigWriteGuard g;',
        "notifysvc": 'void NotificationService::onWxNotifyStatus(const S &status) { if (!status.hasStatus) { emit wxNotifyStatus(m); return; } }',
        "generalpage": """
            new QGroupBox(tr("时间同步"));
            QLineEdit *customLe = new QLineEdit;
            customLe->setReadOnly(true); customMusicClearButton; customHint; bool playMusic = true;
            QFileDialog::getOpenFileName(tab, tr("选择"), "./", tr("音频 (*.mp3 *.wav);;MP3 (*.mp3)"));
            if (fileName.isEmpty()) { return; }
        """,
        "filterdialog": """
            class FlowLayout : public QLayout {};
            FlowLayout *typeFlow = new FlowLayout; typeFlow->addWidget(cbAll);
        """,
        "grabpage": 'tr("接受增开列车（抢票）"); tr("抢票范围"); scopeLayout->addLayout(hlayout1); gbox->setLayout(vlayout1);',
        "candpage": '''tr("接受增开列车（候补）"); kCandidateSettingExtraEndHour, 24; const QSignalBlocker blockStart(sbox1); sbox1->setValue(a); sbox2->setValue(b);
            QGroupBox *gb = new QGroupBox(tr("候补策略")); extraCandidateDateCB = new QCheckBox(tr("额外候补日期 1：")); extraCandidateDateCB2 = new QCheckBox(tr("额外候补日期 2："));
            onlyCandidateCB->setToolTip(a); prioCandidateCB->setToolTip(b); forceCandidateCB->setToolTip(c); candidateStrategyHint->setText(d);
            refreshDuplicateHint = [&]() { if (d1 == tourDate || d2 == d1) candidateDateDuplicateHint->setText(msg); };
            vlayout->addLayout(hlayout); groupBox->setLayout(hlayout);
        ''',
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
            void completerPopupMinWidthAndNoMatchPlaceholder();
            void sellTimeDialogPresentationAndRelayHourBoundary();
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
        "settingdialog_h": "public slots: void done(int result) override;",
        "settingdialog": "void SettingDialog::done(int result) { m_settings.setValue(kSettingsDialogGeometry, saveGeometry()); m_settings.setValue(kSettingsDialogTabIndex, m_tabWidget->currentIndex()); }",
        "cdnpage": 'QFormLayout *form = new QFormLayout; form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter); label->setAlignment(Qt::AlignRight); label->setBuddy(field);',
        "mw": """
            void setupPay() {
                connect(m_payService, &IPayService::paymentFinished, this, [this](auto st, const QString &category, const QString &detail) {
                    const QString mapped = app::paymentFailureUserText(category); showToast(mapped); statusBar()->showMessage(mapped); m_logBus->post(mapped);
                }, Qt::QueuedConnection);
            }
            void menus() { action = new QAction(tr("&退出…"), this); action->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q)); }
            void MainWindow::about() {
                tr("<p>云映 12306 桌面客户端，非 12306 官方客户端，仅供学习与技术交流。</p>\n<p>开源许可证：GNU GPL-3.0。</p>\n<p>项目地址：<a href=\\"https://github.com/zezeez/12306-yunying/\\">https://github.com/zezeez/12306-yunying/</a></p>");
            }
        """,
        "logindlg": 'const QString reason = tr("当前登录状态暂不接受该操作，请稍后重试");',
        "grabctrl": """
            QString GrabController::grabPromptHtml() const {
                prompt += tr("日期：%1").arg(date.toHtmlEscaped());
                for (int i = 0; i < count; i++) { trainSummaries.append(core::trainKeyText(train[i])); }
            }
        """,
        "msgmap": 'QString paymentFailureUserText(const QString &c) { if (c == QLatin1String("transient")) return x; if (c == QLatin1String("session-expired")) return y; if (c == QLatin1String("business-rejected")) return z; }',
        "bus_h": "static constexpr int LevelError = 2; void messageLogged(const QDateTime &timestamp, const QString &message, int level);",
        "logdock_h": "",
        "tests_shell": "void candidatePageLabelsHintsAndDuplicateRule(); void settingsPagesGridAndRightAlignedFormLayouts(); void paymentFailureUserTextChineseMapping();",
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
        ("L63 筛选车型丢失FlowLayout", "filterdialog",
         "typeFlow->addWidget(cbAll);", ""),
        ("L63 筛选回潮一般设置页", "generalpage",
         'new QGroupBox(tr("时间同步"));', 'new QGroupBox(tr("时间同步")); trainTypeAllCb;'),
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
        ("L51 弹层最小宽度丢失", "completer", "kPopupMinWidth = 260", "kPopupMinWidth = 100"),
        ("L51 无匹配占位项删除", "completer", "items.append(placeholderText())", ""),
        ("L59 状态红样式回潮", "selltime", '"sellTimeStatusLabel"', '"formError"'),
        ("UI-7 结果表退回不可排序", "selltime", "setSortingEnabled(true)", "setSortingEnabled(false)"),
        ("L77 60分钟整除回退", "selltime", "entry.relayMinutes / 60", "entry.relayMinutes > 60 ? entry.relayMinutes / 60 : 0"),
        ("L62 日期命名重名回潮", "candpage", 'tr("额外候补日期 2：")', 'tr("额外候补日期 1：")'),
        ("L62 截止时间游离", "candpage", "vlayout->addLayout(hlayout); groupBox->setLayout(hlayout);", "groupBox->setLayout(hlayout); outLayout->addLayout(hlayout);"),
        ("L63 Notify标签不右对齐", "mailpage", "label->setAlignment(Qt::AlignRight)", "label->setAlignment(Qt::AlignLeft)"),
        ("L63 CDN改回HBox无表单", "cdnpage", "QFormLayout *form = new QFormLayout;", "QHBoxLayout *form = new QHBoxLayout;"),
        ("L78 done未存页签", "settingdialog", "kSettingsDialogTabIndex", "kOtherKey"),
        ("L67 支付token直出", "mw", "paymentFailureUserText(category)", "category"),
        ("L67 快捷键写死字符串", "mw", "QKeySequence(Qt::CTRL | Qt::Key_Q)", 'tr("Ctrl+Q")'),
        ("L67 登录拼event", "logindlg", "当前登录状态暂不接受该操作", "当前登录状态不接受该操作（%1）"),
        ("L74 恢复删左括号", "grabctrl", "trainSummaries.append(core::trainKeyText(train[i]));", "trainSummaries.append(core::trainKeyText(train[i]).remove('('));"),
        ("L74 去掉HTML转义", "grabctrl", "date.toHtmlEscaped()", "date"),
        ("L75 恢复旧帮助邮箱", "mw", "项目地址：", "获取帮助与问题反馈：<a href=\"mailto:gethelp@88.com\">gethelp@88.com"),
        ("L75 删掉许可证", "mw", "开源许可证：GNU GPL-3.0。", "仅限学习与交流。"),
        ("L48 改回中文词猜错误", "logdock", "return level >= core::LogBus::LevelError", "return line.contains(QStringLiteral(\"失败\"))"),
        ("回归用例被删必红2", "tests_shell", "paymentFailureUserTextChineseMapping", "removedAnotherRegressionTest"),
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
