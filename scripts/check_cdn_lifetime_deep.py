#!/usr/bin/env python3
"""CDN 生命周期深层门禁：覆盖 Prober 内部与 Controller 的事件驱动契约。

check_cdn_callback_lifetime.py 只守 MainWindow 接收端与 cancelCdnTests() 调用
（评审第 12 条要求在两份脚本里写明边界，避免误以为一份门禁就覆盖了全部），
覆盖不到评审发现的两处深层缺陷：

  * Prober::probeTls 的 QSslSocket 曾无父对象、cancel 不撤销在途 socket，
    doneOne 捕获裸 this —— Prober 析构后 socket 事件仍会解引用已释放对象；
  * Controller 曾在 apply/terminateProcess 里 waitForStarted/waitForFinished，
    阻塞整条网络流水线，且 finished 回调不校验进程代次。

修复后的契约：
  1. socket 必须挂 Prober 父树（new QSslSocket(this)）；
  2. cancel/析构都调用 abortInFlight()；abortInFlight 内 disconnect + abort；
  3. doneOne / finish / finalize 的时间回调不得裸捕获 this，须用 QPointer self；
  4. Controller 源码（除注释外）不得出现 waitForStarted / waitForFinished；
  5. Controller 持有代次 m_generation，finished/error 回调必须校验代次与进程身份；
  6. 评审 13：Controller 暴露假进程/假启动/短超时的注入缝，且在途 socket 析构、
     启动失败、进程挂起、旧代迟到退出四条运行时用例都存在（防测试被悄悄删掉）。

用法：
    python scripts/check_cdn_lifetime_deep.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def function_body(text: str, header: str) -> str | None:
    """取函数体（按花括号配平），用于逐函数检查而非全文件计数。"""
    m = re.search(header, text)
    if m is None:
        return None
    brace = text.find("{", m.end())
    if brace == -1:
        return None
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace:i + 1]
    return None


def strip_comments(text: str) -> str:
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    return text


def main() -> int:
    ap = argparse.ArgumentParser(description="检查 CDN 深层生命周期契约")
    ap.add_argument("--root", default=str(ROOT))
    args = ap.parse_args()
    root = Path(args.root).resolve()

    probe = strip_comments((root / "src/net/cdn/cdnprobe.cpp").read_text(encoding="utf-8"))
    probe_h = strip_comments((root / "include/net/cdn/cdnprobe.h").read_text(encoding="utf-8"))
    proxy = strip_comments((root / "src/net/cdn/cdnproxy.cpp").read_text(encoding="utf-8"))
    proxy_h = strip_comments((root / "include/net/cdn/cdnproxy.h").read_text(encoding="utf-8"))

    problems: list[str] = []

    # 1. socket 必须挂 Prober 父树：同线程析构时自动回收，杜绝悬空事件。
    if not re.search(r"new\s+QSslSocket\s*\(\s*this\s*\)", probe):
        problems.append("cdnprobe.cpp: QSslSocket 必须以 Prober(this) 为父对象")

    # 2. cancel 与析构都要撤销在途 socket。
    for fn in ("Prober::cancel", "Prober::~Prober"):
        m = re.search(re.escape(fn) + r"\([^)]*\)\s*\{([\s\S]{0,600}?)\n\}", probe)
        if m is None:
            problems.append(f"cdnprobe.cpp: 找不到 {fn} 实现")
        elif "abortInFlight()" not in m.group(1):
            problems.append(f"cdnprobe.cpp: {fn} 必须调用 abortInFlight() 撤销在途 socket")

    m = re.search(r"void Prober::abortInFlight\(\)\s*\{([\s\S]{0,800}?)\n\}", probe)
    if m is None:
        problems.append("cdnprobe.cpp: 缺少 abortInFlight() 实现")
    else:
        body = m.group(1)
        if "disconnect(" not in body:
            problems.append("cdnprobe.cpp: abortInFlight 必须 disconnect 在途 socket 回调")
        if "abort()" not in body:
            problems.append("cdnprobe.cpp: abortInFlight 必须 abort 在途 socket")

    # 3. 所有延迟回调不得裸捕获 this。
    # GATES-6：旧实现逐行 re.finditer(r"\[([^\]]*)\]", line)，跨行捕获列表
    # （[self,\n this]）会被切断成两个不完整片段而漏检；[=]/[&] 默认隐式捕获
    # this 也完全不被"出现 this 关键字"的判定命中。改为：
    #   - 用 DOTALL 在整个文件上匹配捕获列表，覆盖跨行；
    #   - 具名捕获里出现 this 违规；
    #   - 延迟回调（connect / singleShot / invokeMethod）里的 [=]/[&] 一律视为
    #     隐式捕获 this 而违规（须显式用 QPointer self 具名捕获）。
    for m in re.finditer(r"\[([^\]]*)\]", probe, re.DOTALL):
        cap = m.group(1)
        line_no = probe.count("\n", 0, m.start()) + 1
        if re.search(r"(?<!\w)this(?!\w)", cap):
            problems.append(
                f"cdnprobe.cpp:{line_no}: 延迟回调不得裸捕获 this（须用 QPointer self）")
        if re.search(r"^[=&\s,]+$", cap) and ("=" in cap or "&" in cap):
            # 只在延迟回调上下文里判违规；靠近 connect/singleShot/invokeMethod 的捕获。
            context = probe[max(0, m.start() - 120):m.end() + 40]
            if re.search(r"connect\s*\(|singleShot\s*\(|invokeMethod\s*\(", context):
                problems.append(
                    f"cdnprobe.cpp:{line_no}: 延迟回调不得用 [=]/[&] 隐式捕获 this，"
                    "须具名捕获 QPointer self")

    # 4. 事件循环路径禁止 waitFor*；仅析构期允许有界 waitForFinished（M-03）。
    #    析构期没有事件循环，QProcess::state() 不会随事件刷新，msleep 轮询
    #    state() 必然空转耗尽预算；kill() 后有界 waitForFinished 几十毫秒收口。
    dtor_body = function_body(proxy, r"Controller::~Controller\(")
    if dtor_body is None:
        problems.append("cdnproxy.cpp: 无法定位 Controller::~Controller() 实现")
    elif ("waitForFinished(kDestructKillWaitMs)" not in dtor_body
          or "QThread::msleep" in dtor_body):
        problems.append(
            "cdnproxy.cpp: 析构期须 kill() 后有界 waitForFinished(kDestructKillWaitMs)，"
            "不得 msleep 轮询 state()")
    event_loop_code = proxy.replace(dtor_body or "", "")
    for name in ("waitForStarted", "waitForFinished"):
        if name in event_loop_code:
            problems.append(f"cdnproxy.cpp: 网络线程事件循环路径禁止 {name}")

    # 5. 代次与进程身份双重校验。
    if "m_generation" not in proxy_h:
        problems.append("cdnproxy.h: Controller 缺少进程代次 m_generation")
    for fn in ("onProcessFinished", "scheduleStartTimeout"):
        if fn not in proxy_h or fn not in proxy:
            problems.append(f"cdnproxy: 缺少 {fn} 声明或实现")
    # GATES-6：旧实现只数全文件 `generation != m_generation` 出现次数 >=3，
    # 于是把 3 次校验塞进同一个回调、其他回调不校验也能过。改为逐函数检查：
    # 三个承载延迟回调的函数各自都必须校验代次 + 进程身份。
    for fn in ("scheduleStartTimeout", "onProcessFinished", "startProcess"):
        body = function_body(proxy, rf"void Controller::{fn}\(")
        if body is None:
            problems.append(f"cdnproxy.cpp: 无法定位 Controller::{fn}() 函数体")
            continue
        if not re.search(r"(?:generation\s*!=\s*m_generation|!\s*m_generation\.isCurrent\(generation\))",
                         body):
            problems.append(f"cdnproxy.cpp: {fn}() 回调缺少 generation != m_generation 代次校验")
        if not re.search(r"(?:weak|process)\s*!=\s*m_process", body):
            problems.append(f"cdnproxy.cpp: {fn}() 回调缺少 process != m_process 身份校验")
        # M-14：异常退出判定须走适配层，否则假进程恒为 NormalExit/0。
        if fn == "onProcessFinished":
            for token in ("exitStatusOf(process)", "exitCodeOf(process)"):
                if token not in body:
                    problems.append(f"cdnproxy.cpp: onProcessFinished 缺少适配层 {token}")

    # 6. 评审 13：启动失败/挂起两条路径此前只靠门禁、没有运行时用例。
    #    锁定Controller 的可注入缝（假进程 + 不启动 + 短超时），否则单测会静默失效。
    #    M-14：另锁定 state/terminate/kill 生命周期适配层，防止假进程恒为 NotRunning。
    for required in ("ProcessFactory", "setProcessFactory", "ProcessStarter",
                     "setProcessStarter", "setStartTimeoutMs", "ProcessLifecycle",
                     "setProcessLifecycleForTest", "terminateOf", "killOf",
                     "exitStatusOf", "exitCodeOf"):
        if required not in proxy_h:
            problems.append(f"cdnproxy.h: 缺少 {required}（启动失败/挂起与生命周期注入缝）")
    if "m_processFactory ? m_processFactory(this)" not in proxy:
        problems.append("cdnproxy.cpp: apply() 必须优先使用注入的进程工厂")
    if "m_processStarter" not in proxy or "m_processStarter(process" not in proxy:
        problems.append("cdnproxy.cpp: apply() 必须把启动动作让给注入的 starter")

    # 7. H2/M1：显式 Phase 状态机 + 统一进程回收。
    if "enum class Phase" not in proxy_h or "m_phase" not in proxy_h:
        problems.append("cdnproxy.h: Controller 缺少显式 Phase（Idle/Stopping/Running）")
    if "Phase::Stopping" not in proxy:
        problems.append("cdnproxy.cpp: 终止中的旧进程必须进入 Phase::Stopping")
    finalize_body = function_body(proxy, r"void Controller::finalizeProcess\(")
    if finalize_body is None or "deleteLater()" not in finalize_body:
        problems.append("cdnproxy.cpp: 缺少统一 finalizeProcess()，finished/kill 兜底都须回收 QProcess")
    if "void Controller::onTerminatedFinished" not in proxy:
        problems.append("cdnproxy.cpp: 缺少旧进程终止完成收口 onTerminatedFinished()")

    # M-04：kill 预算耗尽不得回收存活进程或启动新进程，须保持 Stopping 低频轮询。
    for required in ("setKillWaitBudgetMs", "setTerminateGraceMsForTest",
                     "setProcessStateProbeForTest", "m_killWaitWarned"):
        if required not in proxy_h:
            problems.append(f"cdnproxy.h: 缺少 {required}（M-04 注入/告警契约）")
    wait_body = function_body(proxy, r"void Controller::waitAfterKill\(")
    if wait_body is None:
        problems.append("cdnproxy.cpp: 无法定位 Controller::waitAfterKill() 实现")
    else:
        exhausted = wait_body.find("elapsed >= budget")
        if exhausted < 0:
            problems.append("cdnproxy.cpp: waitAfterKill 缺少预算耗尽判定")
        else:
            tail = wait_body[exhausted:]
            for banned in ("onTerminatedFinished", "finalizeProcess", "startPendingConfig"):
                if banned in tail:
                    problems.append(f"cdnproxy.cpp: waitAfterKill 预算耗尽分支禁止 {banned}")
            if "QTimer::singleShot(kKillPollExpiredMs" not in tail:
                problems.append("cdnproxy.cpp: 预算耗尽后须低频轮询等待进程真正退出")

    # F20：独立 cdnproxy helper 的 CONNECT 阶段同样不得阻塞事件循环；
    # 头长上限必须按 "\r\n\r\n" 位置判定，而不是等攒满才检查。
    # 转发逻辑已抽到 net::cdn::ConnectProxy（助手与单测共用），契约随之跟到新文件。
    helper = root / "src/net/cdn/connectproxy.cpp"
    if helper.exists():
        helper_code = strip_comments(helper.read_text(encoding="utf-8", errors="replace"))
        if "waitForConnected" in helper_code:
            problems.append("connectproxy.cpp: F20 禁止逐地址 waitForConnected 阻塞代理线程")
        if "headerBytes > kMaxHeaderBytes" not in helper_code:
            problems.append("connectproxy.cpp: F20 须按 CONNECT 头长度限流（非 pending 总长）")
        if "tunnel->attempts" not in helper_code:
            problems.append("connectproxy.cpp: F20 须并行连接候选地址并在胜出后撤销其余尝试")
        # M-07：CONNECT 头只解析一次，连接阶段额外 readyRead 不得重入建连；
        # reject 后立即摘除隧道，payload 缓存须有上限。
        for token in ("Tunnel::State::Connecting", "Tunnel::State::Connected",
                      "Tunnel::State::Rejected", "kMaxPendingPayloadBytes",
                      "tunnel->attempts.isEmpty()", "tunnel->state = Tunnel::State::Rejected"):
            if token not in helper_code:
                problems.append(f"connectproxy.cpp: M-07 缺少 CONNECT 重入防护 {token}")
        # H-1：对端正常关闭（FIN）必须走优雅收尾，不能 abort 丢弃写缓冲。
        if "RemoteHostClosedError" not in helper_code:
            problems.append("connectproxy.cpp: H-1 须区分对端正常关闭（RemoteHostClosedError）")
        if "flushAndHalfClose" not in helper_code:
            problems.append("connectproxy.cpp: H-1 须先 flush 写缓冲再半关闭，不能直接 abort/close")
        # 客户端→上游方向必须有转发分支（CONNECT 之后的请求体/TLS 握手）。
        if "forwardPendingToUpstream" not in helper_code:
            problems.append("connectproxy.cpp: 客户端方向须把 CONNECT 之后的 payload 转发给上游")
        on_client = function_body(helper_code, r"void onClientReadyRead\(")
        if on_client is None or not re.search(
                r"State::Connected[\s\S]{0,500}client->readAll\(\)", on_client):
            problems.append("connectproxy.cpp: #44 Connected 分支必须读取 client->readAll() 后再转发")
    term_body = function_body(proxy, r"void Controller::terminateProcess\(")
    if term_body is None:
        problems.append("cdnproxy.cpp: 无法定位 terminateProcess() 函数体")
    else:
        stop_guard = term_body.find("if (m_phase != Phase::Stopping)")
        start_at = term_body.find("startPendingConfig()")
        if stop_guard < 0 or start_at < 0 or stop_guard > start_at:
            problems.append(
                "cdnproxy.cpp: terminateProcess 只能在非 Stopping 时同步启动待应用配置")
        # M-14：整段删除宽限计时/kill 兜底（只剩 NotRunning 快捷分支）必须被检出。
        for token in ("terminateOf(process.data())", "QTimer::singleShot(graceMs",
                      "killOf(process.data())", "waitAfterKill(process, restartScheduled)"):
            if token not in term_body:
                problems.append(f"cdnproxy.cpp: terminateProcess 缺少终止逻辑 {token}")
    if "Q_ASSERT(m_process == nullptr)" not in proxy:
        problems.append("cdnproxy.cpp: startPendingConfig 缺少 m_process 为空的入口断言")

    # M-14：kill 后轮询确认与 fromKillFallback 延迟重启同样不得被整段删除。
    if wait_body is not None:
        for token in ("onTerminatedFinished(process, restartScheduled, true)",
                      "QTimer::singleShot(kKillPollMs"):
            if token not in wait_body:
                problems.append(f"cdnproxy.cpp: waitAfterKill 缺少 kill 轮询逻辑 {token}")
    terminated_body = function_body(proxy, r"void Controller::onTerminatedFinished\(")
    if terminated_body is None:
        problems.append("cdnproxy.cpp: 无法定位 onTerminatedFinished() 函数体")
    else:
        for token in ("fromKillFallback", "QTimer::singleShot(0"):
            if token not in terminated_body:
                problems.append(f"cdnproxy.cpp: onTerminatedFinished 缺少延迟重启逻辑 {token}")

    # 9. 评审 13：在途 socket 析构要用真实 TLS 路径验证，锁定测试存在。
    #    M-14：FakeProcess 必须维护真实状态机并挂入生命周期适配层，
    #    防止终止/强杀/延迟重启用例退化为恒 NotRunning 的假绿。
    tests = (root / "tests/net/cdn/tst_cdn.cpp").read_text(encoding="utf-8", errors="replace")
    for case in ("destroyWithInFlightSocketIsSafe", "controllerFailedToStartIsReported",
                 "fakeProcessNeverSignalsStartedTimesOut", "lateFinishedFromOldGenerationIsIgnored",
                 "oldProcessIsReclaimedAfterRestart",
                 "killBudgetExhaustionNeverStartsSecondProcess",
                 "terminateWithinGraceRestartsWithoutKill",
                 "terminateGraceExpiresThenKillFallbackRestarts",
                 "lateFinishedFromKilledProcessDoesNotDoubleRestart",
                 "naturalCrashReportsErrorAndResetsState"):
        # M-14：按用例定义签名匹配，避免把用例改名追加后缀仍被子串误判为存在。
        if not re.search(rf"void CdnTest::{re.escape(case)}\s*\(", tests):
            problems.append(f"tests/net/cdn/tst_cdn.cpp: 缺少评审 13 / M-14 用例 {case}")
    for token in ("installFakeLifecycle", "fakeState()", "fakeTerminate()", "fakeKill()",
                  "fakeExitStatus()", "fakeExitCode()", "setProcessLifecycleForTest({"):
        if token not in tests:
            problems.append(f"tests/net/cdn/tst_cdn.cpp: FakeProcess 生命周期适配缺失 {token}")

    # 10. 父子管道通信：配置变化通过 stdin 管道下发给常驻子进程，不再每次重启；
    #     父进程消失（stdin EOF）时助手自行退出，避免残留进程占着代理端口。
    helper_main = (root / "cdnproxy/main.cpp").read_text(encoding="utf-8", errors="replace")
    for token in ("StdinReader", "readStdin", "applyConfig", "kReadyToken"):
        if token not in helper_main:
            problems.append(f"cdnproxy/main.cpp: 管道配置通道缺少 {token}")
    if "qApp->quit()" not in helper_main:
        problems.append("cdnproxy/main.cpp: stdin EOF（父进程消失）必须让助手退出，不能残留占端口")
    for token in ("sendConfigToChild", "config.port == m_childPort", "SET "):
        if token not in proxy:
            problems.append(f"cdnproxy.cpp: 配置变化须走管道热更新（{token}），只有端口变化才重启")
    for case in ("controllerAppliesConfigOverPipeWithoutRestartingChild",
                 "connectProxyAppliesNewAddressesWithoutRestart",
                 "connectProxyForwardsAllBytesWhenUpstreamClosesImmediately",
                 "connectProxyForwardsClientPayloadBeforeClientClose",
                 "connectProxyForwardsClientDataAfterTunnelEstablished",
                 "connectProxyRejectsNonTargetAuthority"):
        if not re.search(rf"void CdnTest::{re.escape(case)}\s*\(", tests):
            problems.append(f"tests/net/cdn/tst_cdn.cpp: 缺少 CDN 代理用例 {case}")

    if problems:
        print("CDN_LIFETIME_DEEP VIOLATIONS:")
        for item in problems:
            print("  " + item)
        return 1
    print("OK: CDN Prober 生命周期 + Controller 事件驱动状态机契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
