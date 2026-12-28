#!/usr/bin/env python3
"""守住新一轮评审 N09/N84/N82/N83/N85 的时钟契约。

N09/N84：Ntp 的 udp socket 父对象化、析构/clearUdp 收口，旧 socket 排队信号用
         sender()==udp 隔离，超时从 syncTime 立即启动且接 errorOccurred。
N82：Linux 写系统时钟用 UTC epoch（不 mktime 本地时间），毫秒换纳秒用乘法。
N83：抢票横幅用 QElapsedTimer 单调计时，pending→false 停 1Hz 定时器。
N85：RTT 采样用单调时钟（steady_clock），负值钳制，样本累加用 qint64。
T3：定时抢票用 PreciseTimer + QElapsedTimer 单调计时，墙钟跳变时重排。

用法：python scripts/check_clock_contract.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
    out: list[str] = []
    i, n = 0, len(text)
    in_line = in_block = False
    quote = ""
    while i < n:
        c = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if in_line:
            if c == "\n":
                in_line = False
                out.append(c)
            i += 1
            continue
        if in_block:
            if c == "*" and nxt == "/":
                in_block = False
                i += 2
                continue
            if c == "\n":
                out.append(c)
            i += 1
            continue
        if quote:
            if c == "\\":
                i += 2
                continue
            if c == quote:
                quote = ""
            i += 1
            continue
        if c == "/" and nxt == "/":
            in_line = True
            i += 2
            continue
        if c == "/" and nxt == "*":
            in_block = True
            i += 2
            continue
        if c in ('"', "'"):
            quote = c
            i += 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


def function_body(text: str, signature: str) -> str:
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
    return text[start:i - 1]


def findings(root: Path) -> list[str]:
    problems: list[str] = []

    # N09/N84：Ntp udp 所有权与排队信号隔离。
    ntp = strip_comments((root / "lib/ntp/src/ntp.cpp").read_text(encoding="utf-8"))
    setup = function_body(ntp, "void Ntp::setupUdp")
    if "new QUdpSocket(this)" not in setup:
        problems.append("ntp.cpp setupUdp: udp 未父对象化（N09）")
    if "errorOccurred" not in setup:
        problems.append("ntp.cpp setupUdp: 未接 errorOccurred，连接失败无法收口（N84）")
    clear = function_body(ntp, "void Ntp::clearUdp")
    if "disconnect()" not in clear:
        problems.append("ntp.cpp clearUdp: 未断开旧 socket 信号（N84）")
    for sig in ("void Ntp::receive", "void Ntp::socketStateChanged"):
        body = function_body(ntp, sig)
        if "sender() != udp" not in body or "!udp" not in body:
            problems.append(f"ntp.cpp {sig}: 未隔离旧 socket 排队信号（N84）")
    sync = function_body(ntp, "void Ntp::syncTime")
    start_pos = sync.find("m_timeout->start")
    connect_pos = sync.find("connectToHost")
    if start_pos < 0 or (connect_pos >= 0 and start_pos > connect_pos):
        problems.append("ntp.cpp syncTime: 超时未在 connectToHost 前立即启动（N84）")

    # N82：Linux 写时钟用 UTC epoch + 毫秒乘 1e6。
    sysutil = strip_comments((root / "src/app/platform/sysutil.cpp").read_text(encoding="utf-8"))
    setbody = function_body(sysutil, "bool SysUtil::setSysTime")
    if "toUTC().toSecsSinceEpoch()" not in setbody or "mktime(" in setbody:
        problems.append("sysutil.cpp: 未用 UTC epoch（mktime 本地时间有 DST 偏移）（N82）")
    if "tv_nsec" not in setbody or "1000000" not in setbody or "/ 1e6" in setbody:
        problems.append("sysutil.cpp: 纳秒换算错误（未乘 1e6）（N82）")

    # N83：单调横幅计时 + pending 取消停表。计时状态已下沉到 GrabBannerPresenter。
    parts_h = (root / "include/app/shell/mainwindow_parts.h").read_text(encoding="utf-8")
    if "QElapsedTimer m_grabElapsed" not in parts_h or "m_grabStartedAt" in parts_h:
        problems.append("mainwindow_parts.h: 横幅计时未改用 QElapsedTimer（N83）")
    parts = strip_comments((root / "src/app/shell/mainwindow_parts.cpp").read_text(encoding="utf-8"))
    banner = function_body(parts, "void GrabBannerPresenter::refresh")
    if "m_grabElapsed.elapsed()" not in banner or "qMax(0" not in banner:
        problems.append("mainwindow_parts.cpp refresh: 未用单调计时/未钳负（N83）")
    begin = function_body(parts, "void GrabBannerPresenter::beginPending")
    if "m_grabElapsed.restart()" not in begin or "m_grabBannerTimer->start()" not in begin:
        problems.append("mainwindow_parts.cpp beginPending: pending 未重置单调计时（N83）")
    end = function_body(parts, "void GrabBannerPresenter::endPending")
    if "stop()" not in end:
        problems.append("mainwindow_parts.cpp endPending: 取消未停 1Hz 横幅定时器（N83）")
    # MainWindow 只负责把 pending 两个分支转交给 presenter。
    mw = strip_comments((root / "src/app/shell/mainwindow.cpp").read_text(encoding="utf-8"))
    pm = re.search(r"connect\(m_grab, &app::GrabController::pendingStateChanged,"
                   r"[\s\S]{0,1200}?\n    \}\);", mw)
    if pm is None:
        problems.append("mainwindow.cpp: 找不到 pendingStateChanged 连接（N83）")
    else:
        pending_block = pm.group(0)
        if "->beginPending()" not in pending_block:
            problems.append("mainwindow.cpp pendingStateChanged: pending 未转交 beginPending（N83）")
        if "->endPending()" not in pending_block:
            problems.append("mainwindow.cpp pendingStateChanged: 取消未转交 endPending（N83）")

    # T3/P0：定时抢票用 PreciseTimer + 单调计时，并在墙钟跳变时重排。
    grab_h = (root / "include/app/presentation/grabcontroller.h").read_text(encoding="utf-8")
    grab_cpp = strip_comments(
        (root / "src/app/presentation/grabcontroller.cpp").read_text(encoding="utf-8"))
    if "QElapsedTimer m_pendingClock" not in grab_h:
        problems.append("grabcontroller.h: 定时排队缺少 QElapsedTimer 单调计时状态（T3）")
    if "m_fixedTimer->setTimerType(Qt::PreciseTimer)" not in grab_cpp:
        problems.append("grabcontroller.cpp: m_fixedTimer 未设 Qt::PreciseTimer（T3）")
    if ("m_pendingClock.elapsed()" not in grab_cpp
            or "void GrabController::reanchorPendingWait" not in grab_cpp):
        problems.append("grabcontroller.cpp: 定时排队未按单调时钟计时/处理墙钟跳变（T3）")
    if "QDateTime::currentDateTime().msecsTo(m_pendingTarget)" in grab_cpp:
        problems.append("grabcontroller.cpp: 定时排队仍在超时回调里直接按墙钟重算剩余（T3）")

    # N85：RTT 单调时钟 + qint64 累加 + 负值钳制。
    rtt = strip_comments((root / "src/net/transport/rtt_tracker.cpp").read_text(encoding="utf-8"))
    if "steady_clock" not in rtt:
        problems.append("rtt_tracker.cpp: RTT 未用 steady_clock 单调时钟（N85）")
    if "QDateTime::currentDateTime" in rtt:
        problems.append("rtt_tracker.cpp: RTT 仍用墙钟计时（N85）")
    if re.search(r"\bint\s+total\s*=", rtt):
        problems.append("rtt_tracker.cpp: 样本累加仍用 int（N85）")
    finish = function_body(rtt, "int RttTracker::finish")
    if "qMax<qint64>(0" not in finish:
        problems.append("rtt_tracker.cpp finish: 负 RTT 未钳制（N85）")

    # 时延统计横轴：两条数据源节拍不同，LineChartView 必须按 BucketMode 区分。
    #   Time30Min：delayUpdated 由 rtt_tracker 每 30 分钟聚合一次，9 槽 = 4 小时；
    #   PerSample：networkQualityUpdated 每请求一次，9 槽 = 最近 9 次采样。
    if "30 * 60 * 1000" not in rtt:
        problems.append("rtt_tracker.cpp: 时延采样间隔不是 30 分钟")
    chart_raw = (root / "src/app/charts/linechart.cpp").read_text(encoding="utf-8")
    chart = strip_comments(chart_raw)
    # 横轴左 0（最新）→ 右 8（旧），不得 setReverse；刻度锚点固定 0、间隔 2，避免刻度叠字。
    for token in ("setTickAnchor(0)", "setTickInterval(2)",
                  "BucketMode::Time30Min", "setBucketMode", "refreshBucketLabels"):
        if token not in chart:
            problems.append(f"linechart.cpp: 时延横轴契约缺失 {token}")
    if "setReverse(" in chart:
        problems.append("linechart.cpp: 时延横轴不得 setReverse（应保持左 0 最新 → 右 8 旧）")
    chart_h = (root / "include/app/charts/linechart.h").read_text(encoding="utf-8")
    if "enum class BucketMode { Time30Min, PerSample }" not in chart_h:
        problems.append("linechart.h: 缺少 Time30Min / PerSample 双横轴口径枚举")
    for token in ('setLabelFormat("%u")', "（每格 30 分钟）", "分钟前",
                  "t%1次采样", "每次 12306 请求记录一次"):
        if token not in chart_raw:
            problems.append(f"linechart.cpp: 时延横轴文案/刻度缺失 {token}")

    mw_text = (root / "src/app/shell/mainwindow.cpp").read_text(encoding="utf-8")
    if "setBucketMode(LineChartView::BucketMode::Time30Min)" not in mw_text:
        problems.append("mainwindow.cpp: delayChart 未设置 Time30Min 横轴口径")
    if 'setXSeriesTitle(_("过去 4 小时"))' not in mw_text:
        problems.append("mainwindow.cpp: delayChart 横轴标题应为「过去 4 小时」")
    if "过去 4.5 小时" in mw_text:
        problems.append("mainwindow.cpp: delayChart 不得写「过去 4.5 小时」")

    dock_text = (root / "src/app/views/widgets/logdock.cpp").read_text(encoding="utf-8")
    if "setBucketMode(LineChartView::BucketMode::PerSample)" not in dock_text:
        problems.append("logdock.cpp: 内嵌时延图未设置 PerSample 横轴口径")
    if 'setSeriesLabelFormat(Qt::Horizontal, QStringLiteral("t%u"))' not in dock_text:
        problems.append("logdock.cpp: 内嵌时延图横轴刻度格式应为 t%u（每次采样序号）")
    for forbidden in ("过去 4 小时", "过去 4.5 小时"):
        if forbidden in dock_text:
            problems.append(f"logdock.cpp: 内嵌时延图不是时间刻度，不得写「{forbidden}」")

    return problems


def selftest() -> bool:
    probe = "void f() { int x = 1; }"
    return "int x = 1;" in function_body(probe, "void f")


def main() -> int:
    ap = argparse.ArgumentParser(description="校验时钟契约")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    problems = findings(root)
    if problems:
        print(f"CLOCK CONTRACT VIOLATIONS ({len(problems)}):")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: NTP socket/UTC 写钟/单调横幅/RTT 单调采样契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
