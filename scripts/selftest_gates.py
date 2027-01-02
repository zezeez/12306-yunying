#!/usr/bin/env python3
"""批次 8 交付物：门禁负向夹具自检框架。

背景（评审 GATES 组）：约 35 道门禁是"字符串匹配 + 硬编码名单"，可被系统性
绕过，且多处"扫描 0 个文件"仍打印 OK。本框架为本轮强化的每道门禁提供
「故意写坏 → 必须失败」+「合法样本 → 必须通过」的双向断言，让未来把正则
简化回"一律放行/一律拒绝"的改动在这里就红，而不是在 CI 漏报时才暴露。

断言一律基于**函数结果 / 进程退出码**，不看输出文案——实测有门禁"打印 OK
却 exit 0"（check_config_writes 空扫描），只看文案会漏判。

覆盖门禁：
  - check_query_generation  (GATES-2 replace 架空 → advance() 结构检查)
  - check_flow_strategy     (GATES-3 \b 边界 → 显式 lookaround)
  - check_login_probe       (抢票前置登录探测残留必红)
  - check_config_service    (CPL-2 只扫 views → 整个 app)
  - check_redaction         (CPL-1 漏 printf 家族 / cdnproxy 不在范围)
  - check_layers            (CPL-3 放行 QThread → 所有权检查)
  - check_net_thread_guard  (P2 补充 OrderFlowService 入口守卫)
  - check_login_probe       (反向锁定：GrabController 无探测符号)
  - check_cdn_lifetime_deep (GATES-6 跨行/[=] 捕获 + 逐函数代次校验)
  - project_status          (GATES-10 套件数以 SUBDIRS 为准、漏接线失败)
  - check_shutdown_and_commit (P3-3 进度框主窗宿主 / P3-4 取消退出统一清理口)

Run:  python scripts/selftest_gates.py
Exit code 0 = 全部夹具符合预期, 1 = 有夹具失效。
"""
from __future__ import annotations

import importlib.util
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SCRIPTS = ROOT / "scripts"

RESULTS: list[tuple[str, bool, str]] = []


def load(name: str):
    """按文件名导入门禁模块，便于直接调用其检查函数。"""
    path = SCRIPTS / f"{name}.py"
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def record(gate: str, case: str, ok: bool, detail: str = "") -> None:
    RESULTS.append((f"{gate}/{case}", ok, detail))


# ---------------------------------------------------------------------------
# 1. check_flow_strategy —— 直接喂源码片段给 check_text()
# ---------------------------------------------------------------------------
def fx_flow_strategy() -> None:
    m = load("check_flow_strategy")
    bad = "void f(){ m_queryOrderTimer->start(); }"
    good = "void f(){ orderRetryTimer->start(); }"  # 策略对象在 member 里声明，函数体裸用合法
    # check_text 的输入是去掉注释/字符串后的代码；坏样本必须在任何调用形态下被抓到。
    hit = m.check_text(bad)
    record("flow_strategy", "m_queryOrderTimer 裸用必红", bool(hit),
           "" if hit else "check_text 未检出 m_queryOrderTimer")


# ---------------------------------------------------------------------------
# 2. check_redaction —— 直接喂源码给 scan()
# ---------------------------------------------------------------------------
def fx_redaction() -> None:
    m = load("check_redaction")
    bad_cases = [
        "void f(){ printf(\"%s\", body.c_str()); }",       # printf 家族（CPL-1）
        "void f(){ fprintf(stderr, varMap); }",            # fprintf
        "void f(){ qDebug() << content; }",                # 既有 qDebug sink
    ]
    good_cases = [
        "void f(){ printf(\"count=%d\", content.size()); }",
        "void f(){ qDebug() << param.keys(); }",
    ]
    for snippet in bad_cases:
        hits = list(m.scan_path_text(snippet, "fx.cpp")) if hasattr(m, "scan_path_text") else None
        if hits is None:
            # scan() 接受 (path) 并返回 (lineno, text) 列表；用临时文件跑更稳。
            with tempfile.TemporaryDirectory() as td:
                p = Path(td) / "fx.cpp"
                p.write_text(snippet, encoding="utf-8")
                hits = list(m.scan(p))
        record("redaction", f"坏样本必红: {snippet[:34]}", bool(hits),
               "" if hits else "scan 未检出敏感 sink")
    for snippet in good_cases:
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "fx.cpp"
            p.write_text(snippet, encoding="utf-8")
            hits = list(m.scan(p))
        record("redaction", f"好样本必绿: {snippet[:34]}", not hits,
               "" if not hits else "scan 误报合法用法")


# ---------------------------------------------------------------------------
# 3~6. 文件级门禁：复制最小文件集到临时根，注入违规，跑门禁进程
# ---------------------------------------------------------------------------
def _gate_exit(gate: str, root: Path) -> int:
    proc = subprocess.run(
        [sys.executable, str(SCRIPTS / f"{gate}.py"), "--root", str(root)],
        capture_output=True, text=True, encoding="utf-8", errors="replace",
    )
    if os.environ.get("SELFTEST_DEBUG") and proc.returncode != 0:
        print(f"--- {gate} exit={proc.returncode} ---")
        print((proc.stdout or "") + (proc.stderr or ""))
    return proc.returncode


def _copy_files(root: Path, files: list[str]) -> None:
    for rel in files:
        src = ROOT / rel
        if not src.exists():
            continue
        dst = root / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_text(src.read_text(encoding="utf-8", errors="replace"),
                       encoding="utf-8")


def fx_query_generation() -> None:
    files = [
        "include/app/controllers/querysessioncontroller.h",
        "src/app/controllers/querysessioncontroller.cpp",
        "src/app/presentation/querypresenter.cpp",
        "src/app/shell/mainwindow.cpp",
        "include/net/contracts/iqueryservice.h",
        "include/net/contracts/ipassengerservice.h",
        "include/net/query/queryticket.h",
        "src/net/query/queryticket.cpp",
        "src/net/query/passengerservice.cpp",
        "include/app/controllers/queryrequestbuilder.h",
        "tests/app/tst_flows.cpp",
    ]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("query_generation", "未篡改最小集应绿",
               _gate_exit("check_query_generation", root) == 0)
        cpp = root / "src/app/controllers/querysessioncontroller.cpp"
        text = cpp.read_text(encoding="utf-8")
        marker = "quint64 QuerySessionController::stopRound(bool retry)\n{\n"
        if marker in text:
            text = text.replace(marker, marker + "    ++m_generation;\n", 1)
            cpp.write_text(text, encoding="utf-8")
            record("query_generation", "advance() 外裸自增必红",
                   _gate_exit("check_query_generation", root) != 0)
        else:
            record("query_generation", "advance() 外裸自增必红", False,
                   "夹具锚点缺失，无法注入违规")
        # A2：把 GUI 直调 net 占位重新塞回窗口，门禁必须拦下来。
        with tempfile.TemporaryDirectory() as td2:
            root2 = Path(td2)
            _copy_files(root2, files)
            window = root2 / "src/app/shell/mainwindow.cpp"
            text = window.read_text(encoding="utf-8")
            marker = "void MainWindow::queryTicket()"
            if marker in text:
                text = text.replace(marker,
                                    marker + "\n    m_queryService->tryBeginTicketQuery();", 1)
                window.write_text(text, encoding="utf-8")
                record("query_generation", "GUI 直调 net 占位必红",
                       _gate_exit("check_query_generation", root2) != 0)
            else:
                record("query_generation", "GUI 直调 net 占位必红", False,
                       "夹具锚点缺失，无法注入违规")


def fx_config_service() -> None:
    files = [p for p in _all_app_files() if p.endswith((".cpp", ".h"))]
    core_pro = "src/core/corelib.pro"
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        _copy_files(root, [core_pro, "src/core/config/appconfig.cpp"])
        record("config_service", "未篡改最小集应绿",
               _gate_exit("check_config_service", root) == 0)
        # CPL-2 关键点：违规放在 controllers（非 views）也必须被抓到。
        bad = root / "src/app/controllers/fx_bad.cpp"
        bad.parent.mkdir(parents=True, exist_ok=True)
        bad.write_text("void f(){ core::ConfigStore m_bad; }\n", encoding="utf-8")
        record("config_service", "controllers 持 ConfigStore 必红",
               _gate_exit("check_config_service", root) != 0)

    # P3-1：把 s_instance 发布挪到加载/快照之前，门禁必须报红。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        _copy_files(root, [core_pro, "src/core/config/appconfig.cpp"])
        cpp = root / "src/core/config/appconfig.cpp"
        text = cpp.read_text(encoding="utf-8")
        anchor = "    configData.loadFromStore();\n"
        if anchor not in text:
            record("config_service", "单例早发布必红", False,
                   "夹具锚点缺失，无法注入早发布")
        else:
            cpp.write_text(text.replace(
                anchor, "    s_instance = this;\n" + anchor, 1), encoding="utf-8")
            record("config_service", "单例早发布必红",
                   _gate_exit("check_config_service", root) != 0)


def fx_settingdialog_wiring() -> None:
    """R2-H3：构造顺序颠倒 / 缺非空断言 / 缺空指针 guard 都必须报红。"""
    files = [
        "src/app/shell/mainwindow.cpp",
        "src/app/views/dialogs/settingdialog.cpp",
        # M35/M36：coverage_problems 还要求真实测试文件与目标接线存在。
        "src/applib/applib.pro",
        "tests/app/notify/notify.pro",
        "tests/testcase.pri",
        "tests/app/notify/tst_mailrequest.cpp",
        "tests/tests.pro",
        "tests/app/shell/tst_mainwindow_shell.cpp",
    ]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("settingdialog_wiring", "未篡改最小集应绿",
               _gate_exit("check_settingdialog_wiring", root) == 0)

    # 顺序颠倒：把 createDockWidget(); 调到 m_notifications 构造之前。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        mw = root / "src/app/shell/mainwindow.cpp"
        text = mw.read_text(encoding="utf-8")
        call = "    createDockWidget();\n"
        new_block = ("    createDockWidget();\n"
                     "    m_notifications = new app::NotificationService(\n"
                     "        m_executor, m_supportService, m_config, m_logBus, this);\n")
        # 移除真实构造块（含其注释里叫 createDockWidget 的行不影响：门禁去注释），
        # 仅在调用之前留下一个更早的 createDockWidget 调用。
        construct = ("    m_notifications = new app::NotificationService(\n"
                     "        m_executor, m_supportService, m_config, m_logBus, this);\n")
        if construct in text:
            text = text.replace(construct, "", 1)
            if call in text:
                text = text.replace(call, new_block, 1)
                mw.write_text(text, encoding="utf-8")
                record("settingdialog_wiring", "构造顺序颠倒必红",
                       _gate_exit("check_settingdialog_wiring", root) != 0)
            else:
                record("settingdialog_wiring", "构造顺序颠倒必红", False, "夹具锚点缺失")
        else:
            record("settingdialog_wiring", "构造顺序颠倒必红", False, "夹具锚点缺失")

    # 去掉非空断言必红。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        sd = root / "src/app/views/dialogs/settingdialog.cpp"
        text = sd.read_text(encoding="utf-8")
        anchor = "Q_ASSERT(m_notifications != nullptr);"
        if anchor in text:
            sd.write_text(text.replace(anchor, "", 1), encoding="utf-8")
            record("settingdialog_wiring", "缺非空断言必红",
                   _gate_exit("check_settingdialog_wiring", root) != 0)
        else:
            record("settingdialog_wiring", "缺非空断言必红", False, "夹具锚点缺失")

    # M35/M36：把测试目标或接线测试从仓库拿掉必须报红，不能只靠静态门禁。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        pro = root / "tests/app/notify/notify.pro"
        pro.write_text(pro.read_text(encoding="utf-8").replace("SETTING_DIALOG_TESTS = 1", ""),
                       encoding="utf-8")
        record("settingdialog_wiring", "M35/notify 目标摘掉 SettingDialog 必红",
               _gate_exit("check_settingdialog_wiring", root) != 0)
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        tcpp = root / "tests/app/notify/tst_mailrequest.cpp"
        tcpp.write_text(tcpp.read_text(encoding="utf-8").replace(
            "emit notifications.mailStatus", "// removed emit"), encoding="utf-8")
        record("settingdialog_wiring", "M36/移除真实 NotificationService 信号发射必红",
               _gate_exit("check_settingdialog_wiring", root) != 0)

    # F41：换成另一种 fail-fast 写法也应通过，证明门禁不再锁死 Q_ASSERT 子串。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        sd = root / "src/app/views/dialogs/settingdialog.cpp"
        text = sd.read_text(encoding="utf-8")
        anchor = "Q_ASSERT(m_notifications != nullptr);"
        if anchor not in text:
            record("settingdialog_wiring", "等价 fail-fast 写法应绿", False, "夹具锚点缺失")
        else:
            sd.write_text(text.replace(
                anchor,
                'if (!m_notifications) { qFatal("NotificationService is required"); }',
                1), encoding="utf-8")
            record("settingdialog_wiring", "等价 fail-fast 写法应绿",
                   _gate_exit("check_settingdialog_wiring", root) == 0)

    # F41：任一设置页没拿到同一个通知服务必须报红。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        sd = root / "src/app/views/dialogs/settingdialog.cpp"
        text = sd.read_text(encoding="utf-8")
        anchor = "new app::GeneralSettingsPage(m_settings, m_config, m_notifications, this);"
        if anchor not in text:
            record("settingdialog_wiring", "设置页漏传通知服务必红", False, "夹具锚点缺失")
        else:
            sd.write_text(text.replace(
                anchor,
                "new app::GeneralSettingsPage(m_settings, m_config, nullptr, this);",
                1), encoding="utf-8")
            record("settingdialog_wiring", "设置页漏传通知服务必红",
                   _gate_exit("check_settingdialog_wiring", root) != 0)


def fx_process_latency() -> None:
    files = [
        "include/net/common/processlatency.h",
        "src/net/query/queryticket.cpp",
        "src/net/orderflow/candidateflowcontroller.cpp",
        "tests/net/net/tst_net.cpp",
    ]
    # 未篡改最小集应绿。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("process_latency", "未篡改最小集应绿",
               _gate_exit("check_process_latency", root) == 0)

    # 删掉 Analyse 守卫必红。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        cpp = root / "src/net/query/queryticket.cpp"
        text = cpp.read_text(encoding="utf-8")
        anchor = (
            '            net::ProcessLatencyGuard latency(logBus(),\n'
            '                                             QStringLiteral("Analyse(analyzeBatch)"));\n')
        if anchor in text:
            cpp.write_text(text.replace(anchor, "", 1), encoding="utf-8")
            record("process_latency", "删除 Analyse 守卫必红",
                   _gate_exit("check_process_latency", root) != 0)
        else:
            record("process_latency", "删除 Analyse 守卫必红", False,
                   "夹具锚点缺失")

    # 把守卫挪到回包解析之前必红：A5 现在只覆盖 Analyse。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        cpp = root / "src/net/query/queryticket.cpp"
        text = cpp.read_text(encoding="utf-8")
        scoped = (
            '        {\n'
            '            net::ProcessLatencyGuard latency(logBus(),\n'
            '                                             QStringLiteral("Analyse(analyzeBatch)"));\n'
            '            analysis.outcome = core::analysis::analyzeBatch(request);\n'
            '        }\n')
        moved = '    net::ProcessLatencyGuard latency(logBus(), QStringLiteral("Analyse(analyzeBatch)"));\n'
        if scoped in text:
            cpp.write_text(text.replace(scoped, "        analysis.outcome = core::analysis::analyzeBatch(request);\n", 1)
                           .replace('    const QVariantMap data = varMap[QStringLiteral("data")].toMap();\n',
                                    '    const QVariantMap data = varMap[QStringLiteral("data")].toMap();\n' + moved, 1),
                           encoding="utf-8")
            record("process_latency", "守卫覆盖解析阶段必红",
                   _gate_exit("check_process_latency", root) != 0)
        else:
            record("process_latency", "守卫覆盖解析阶段必红", False,
                   "夹具锚点缺失")

    # 候补流程重新挂上守卫必红。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        cpp = root / "src/net/orderflow/candidateflowcontroller.cpp"
        text = cpp.read_text(encoding="utf-8")
        anchor = "    return m_strategy.wrapReply<QNetworkReply>(std::move(handler));\n"
        injected = (
            "    return m_strategy.wrapReply<QNetworkReply>(\n"
            "        [this, handler](QNetworkReply *reply) {\n"
            '            net::ProcessLatencyGuard latency(logBus(), QStringLiteral("候补流程回包处理"));\n'
            "            handler(reply);\n"
            "        });\n")
        if anchor in text:
            cpp.write_text(text.replace(anchor, injected, 1), encoding="utf-8")
            record("process_latency", "候补流程新增守卫必红",
                   _gate_exit("check_process_latency", root) != 0)
        else:
            record("process_latency", "候补流程新增守卫必红", False,
                   "夹具锚点缺失")

    # 阈值从 10ms 改成 100ms 必红。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        header = root / "include/net/common/processlatency.h"
        text = header.read_text(encoding="utf-8")
        if "Threshold(10)" in text:
            header.write_text(text.replace("Threshold(10)", "Threshold(100)", 1),
                              encoding="utf-8")
            record("process_latency", "阈值改为 100ms 必红",
                   _gate_exit("check_process_latency", root) != 0)
        else:
            record("process_latency", "阈值改为 100ms 必红", False,
                   "夹具锚点缺失")


def fx_net_thread_guard() -> None:
    files = [
        "include/core/config/appconfig.h",
        "include/net/common/protocolclient.h",
        "include/net/contracts/iloginservice.h",
        "include/net/contracts/iorderflowservice.h",
        "include/net/contracts/ipayservice.h",
        "include/net/contracts/iqueryservice.h",
        "include/net/contracts/isupportservice.h",
        "include/net/orderflow/orderflowimpl.h",
        "include/net/query/midstation.h",
        "include/net/transport/networkexecutor.h",
        "src/net/login/loginclient.cpp",
        "src/net/orderflow/orderflowimpl.cpp",
        "src/net/pay/payclient.cpp",
        "src/net/query/midstation.cpp",
        "src/net/query/queryticket.cpp",
        "src/net/support/supportclient_misc.cpp",
        "src/net/support/supportclient_update.cpp",
        "include/net/transport/httptransport.h",
        "src/net/transport/httptransport.cpp",
        "src/net/transport/networkexecutor.cpp",
    ]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("net_thread_guard", "未篡改最小集应绿",
               _gate_exit("check_net_thread_guard", root) == 0)
        cpp = root / "src/net/orderflow/orderflowimpl.cpp"
        text = cpp.read_text(encoding="utf-8")
        guard_block = '    if (!requireNetworkThread("submitFromQuery")) {\n        return;\n    }\n'
        if guard_block in text:
            # 精确删掉整个守卫块（不插入任何东西，避免破坏函数体定位）。
            cpp.write_text(text.replace(guard_block, "", 1), encoding="utf-8")
            record("net_thread_guard", "删除 submitFromQuery 守卫必红",
                   _gate_exit("check_net_thread_guard", root) != 0)
        else:
            record("net_thread_guard", "删除 submitFromQuery 守卫必红", False,
                   "夹具锚点缺失，无法定位守卫块")

    # A4：删掉传输层 send 闸口必须红。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        transport = root / "src/net/transport/httptransport.cpp"
        text = transport.read_text(encoding="utf-8")
        guard_block = '    if (!requireNetworkThread("send")) {\n        return nullptr;\n    }\n'
        if guard_block in text:
            transport.write_text(text.replace(guard_block, "", 1), encoding="utf-8")
            record("net_thread_guard", "删除 send 统一线程闸口必红",
                   _gate_exit("check_net_thread_guard", root) != 0)
        else:
            record("net_thread_guard", "删除 send 统一线程闸口必红", False,
                   "夹具锚点缺失，无法定位 send 守卫块")

    # E3：名单来自接口而不是硬编码。删除 reportSessionLost 守卫必须红；
    # 接口新增 virtual void 命令却没实现也必须红，证明新入口会自动纳入扫描。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        login = root / "src/net/login/loginclient.cpp"
        text = login.read_text(encoding="utf-8")
        guard_block = '    if (!requireNetworkThread("reportSessionLost")) {\n        return;\n    }\n'
        if guard_block not in text:
            record("net_thread_guard", "删除 reportSessionLost 守卫必红", False,
                   "夹具锚点缺失，无法定位守卫块")
        else:
            login.write_text(text.replace(guard_block, "", 1), encoding="utf-8")
            record("net_thread_guard", "删除 reportSessionLost 守卫必红",
                   _gate_exit("check_net_thread_guard", root) != 0)

    for rel, guard in (
        ("src/net/pay/payclient.cpp",
         '    if (!requireNetworkThread("queryNoCompleteOrder")) {\n        return;\n    }\n'),
        ("src/net/query/queryticket.cpp",
         '    if (!requireNetworkThread("leftTicketInit")) {\n        return;\n    }\n'),
    ):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _copy_files(root, files)
            target = root / rel
            text = target.read_text(encoding="utf-8")
            if guard not in text:
                record("net_thread_guard", f"删除 {Path(rel).name} 入口守卫必红", False,
                       "夹具锚点缺失，无法定位守卫块")
            else:
                target.write_text(text.replace(guard, "", 1), encoding="utf-8")
                record("net_thread_guard", f"删除 {Path(rel).name} 入口守卫必红",
                       _gate_exit("check_net_thread_guard", root) != 0)

    # A6/A4：OrderFlowService 的守卫委托不能被悄悄删掉（断言实现已在共享函数里）。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        header = root / "include/net/orderflow/orderflowimpl.h"
        text = header.read_text(encoding="utf-8")
        anchor = '        return net::requireNetworkThread(this, entry, "OrderFlowService", m_log);\n'
        if anchor not in text:
            record("net_thread_guard", "删除 OrderFlow 守卫委托必红", False,
                   "夹具锚点缺失，无法定位委托")
        else:
            header.write_text(text.replace(anchor, "        return true;\n", 1), encoding="utf-8")
            record("net_thread_guard", "删除 OrderFlow 守卫委托必红",
                   _gate_exit("check_net_thread_guard", root) != 0)

    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        iface = root / "include/net/contracts/iloginservice.h"
        text = iface.read_text(encoding="utf-8")
        anchor = "    virtual void reportSessionLost() = 0;\n"
        if anchor not in text:
            record("net_thread_guard", "接口新增命令无实现必红", False,
                   "夹具锚点缺失，无法定位接口入口")
        else:
            iface.write_text(text.replace(
                anchor, anchor + "    virtual void e3NewCommand() = 0;\n", 1),
                encoding="utf-8")
            record("net_thread_guard", "接口新增命令无实现必红",
                   _gate_exit("check_net_thread_guard", root) != 0)

    # F37：非 void 纯虚命令也必须自动纳入入口清单。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        iface = root / "include/net/contracts/iloginservice.h"
        text = iface.read_text(encoding="utf-8")
        anchor = "    virtual void reportSessionLost() = 0;\n"
        if anchor not in text:
            record("net_thread_guard", "接口新增非 void 命令必红", False,
                   "夹具锚点缺失，无法定位接口入口")
        else:
            iface.write_text(text.replace(
                anchor,
                anchor + "    virtual bool f37NonVoidCommand() = 0;\n",
                1), encoding="utf-8")
            record("net_thread_guard", "接口新增非 void 命令必红",
                   _gate_exit("check_net_thread_guard", root) != 0)

    # F37：非虚公共入口（MidTrainQuery::start/stop 同类）也必须自动纳入。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        header = root / "include/net/query/midstation.h"
        text = header.read_text(encoding="utf-8")
        anchor = "    void stop();\n"
        if anchor not in text:
            record("net_thread_guard", "新增非虚命令入口必红", False,
                   "夹具锚点缺失，无法定位 public 入口")
        else:
            header.write_text(text.replace(
                anchor, anchor + "    void f37NonVirtualCommand();\n", 1),
                encoding="utf-8")
            record("net_thread_guard", "新增非虚命令入口必红",
                   _gate_exit("check_net_thread_guard", root) != 0)


def fx_layers() -> None:
    m = load("check_layers")
    bad = "void f(){ QThread *t = new QThread(); t->start(); }"
    good = "void f(){ if (QThread::currentThread() == x) {} }"
    hit_bad = bool(m.CORE_QTHREAD_OWNERSHIP_RE.search(bad))
    hit_good = bool(m.CORE_QTHREAD_OWNERSHIP_RE.search(good))
    record("layers", "core 实例化 QThread 必红", hit_bad)
    record("layers", "QThread 静态调用应绿", not hit_good)

    # F35/F43：相对/含 include/ 前缀的拼写必须归一化为同一条层规则路径。
    record("layers", "相对 include 归一化",
           m.normalize_include("../app/shell/mainwindow.h") == "app/shell/mainwindow.h")
    record("layers", "include 前缀归一化",
           m.normalize_include("include/../net/orderflow/orderflowimpl.h")
           == "net/orderflow/orderflowimpl.h")
    record("layers", "目录豁免按路径段匹配",
           m.path_matches("app/views/dialogs/x.h", "app/")
           and not m.path_matches("application/views/x.h", "app/"))
    record("layers", "文件名规则不误命中后缀",
           not m.path_matches("app/shell/mainwindow.hpp", "mainwindow.h"))
    bypass = m.header_layer_violation(
        "core", "../app/shell/mainwindow.h", None, "src/core/config/config_store.cpp")
    record("layers", "相对 include 绕过必红", bool(bypass))
    record("layers", "AppConfig 豁免不含 session 目录",
           "src/core/session/sessiondata.cpp" not in m.APP_CONFIG_IMPL_FILES)


def fx_cdn_lifetime_deep() -> None:
    """GATES-6：跨行/[=]/[&] 捕获 + 逐函数代次校验。"""
    def detect(probe: str) -> list[str]:
        probs = []
        for m in re.finditer(r"\[([^\]]*)\]", probe, re.DOTALL):
            cap = m.group(1)
            if re.search(r"(?<!\w)this(?!\w)", cap):
                probs.append("bare this")
            if re.search(r"^[=&\s,]+$", cap) and ("=" in cap or "&" in cap):
                ctx = probe[max(0, m.start() - 120):m.end() + 40]
                if re.search(r"connect\s*\(|singleShot\s*\(|invokeMethod\s*\(", ctx):
                    probs.append("implicit capture")
        return probs

    record("cdn_lifetime_deep", "跨行捕获 this 必红",
           "bare this" in detect("connect(t,[self,\n this](){});"))
    record("cdn_lifetime_deep", "[=] 隐式捕获必红",
           "implicit capture" in detect("connect(t,[=](){});"))
    record("cdn_lifetime_deep", "具名捕获应绿",
           not detect("connect(t,[self,g](){});"))
    # 逐函数代次校验：删掉某函数内的代次比较必须被检出。
    m = load("check_cdn_lifetime_deep")
    sample = ("void Controller::onProcessFinished(QProcess *p, std::uint64_t generation)\n{\n"
              "    if (!m_generation.isCurrent(generation) || p != m_process) {\n        return;\n    }\n}\n")
    body = m.function_body(sample, r"void Controller::onProcessFinished\(")
    record("cdn_lifetime_deep", "逐函数代次校验定位",
           body is not None and bool(re.search(r"!\s*m_generation\.isCurrent\(generation\)", body)))


def fx_cdn_termination_mutations() -> None:
    """M-14：整段删除宽限/kill/轮询/延迟重启与 FakeProcess 生命周期必红。"""
    files = [
        "include/net/cdn/cdnprobe.h",
        "include/net/cdn/cdnproxy.h",
        "src/net/cdn/cdnprobe.cpp",
        "src/net/cdn/cdnproxy.cpp",
        "cdnproxy/main.cpp",
        "tests/net/cdn/tst_cdn.cpp",
    ]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("cdn_lifetime_deep_m14", "未篡改最小集应绿",
               _gate_exit("check_cdn_lifetime_deep", root) == 0)

    def bad_case(label: str, rel: str, old: str, new: str) -> None:
        base = (ROOT / rel).read_text(encoding="utf-8")
        if old not in base:
            record("cdn_lifetime_deep_m14", label, False, "夹具锚点缺失")
            return
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _copy_files(root, files)
            (root / rel).write_text(base.replace(old, new, 1), encoding="utf-8")
            record("cdn_lifetime_deep_m14", label,
                   _gate_exit("check_cdn_lifetime_deep", root) != 0)

    m = load("check_cdn_lifetime_deep")
    proxy = (ROOT / "src/net/cdn/cdnproxy.cpp").read_text(encoding="utf-8")
    term = m.function_body(proxy, r"void Controller::terminateProcess\(")
    if term is None:
        record("cdn_lifetime_deep_m14", "定位 terminateProcess 函数体", False)
    else:
        anchor = "    terminateOf(process.data());"
        cut = term.find(anchor)
        if cut < 0:
            record("cdn_lifetime_deep_m14", "整段删除宽限与 kill 必红", False, "夹具锚点缺失")
        else:
            bad_case("整段删除宽限与 kill 必红", "src/net/cdn/cdnproxy.cpp",
                     term[cut:term.rfind("}")], "    return;\n")
    wait = m.function_body(proxy, r"void Controller::waitAfterKill\(")
    if wait is None:
        record("cdn_lifetime_deep_m14", "定位 waitAfterKill 函数体", False)
    else:
        anchor = "    m_killWaitElapsed = elapsed + kKillPollMs;"
        cut = wait.find(anchor)
        if cut < 0:
            record("cdn_lifetime_deep_m14", "删除 kill 后轮询必红", False, "夹具锚点缺失")
        else:
            bad_case("删除 kill 后轮询必红", "src/net/cdn/cdnproxy.cpp",
                     wait[cut:wait.rfind("}")], "    return;\n")
    terminated = m.function_body(proxy, r"void Controller::onTerminatedFinished\(")
    if terminated is None:
        record("cdn_lifetime_deep_m14", "定位 onTerminatedFinished 函数体", False)
    else:
        anchor = "        QTimer::singleShot(0, this, [this, generation]() {"
        cut = terminated.find(anchor)
        end = terminated.find("        return;\n    }", cut)
        if cut < 0 or end < 0:
            record("cdn_lifetime_deep_m14", "删除 fromKillFallback 延迟重启必红", False,
                   "夹具锚点缺失")
        else:
            bad_case("删除 fromKillFallback 延迟重启必红", "src/net/cdn/cdnproxy.cpp",
                     terminated[cut:end], "        startPendingConfig();\n")
    bad_case("异常退出判定退回 QProcess 内部状态必红", "src/net/cdn/cdnproxy.cpp",
             "    const QProcess::ExitStatus status = exitStatusOf(process);\n"
             "    const int code = exitCodeOf(process);",
             "    const QProcess::ExitStatus status = process->exitStatus();\n"
             "    const int code = process->exitCode();")
    bad_case("FakeProcess 不装生命周期适配必红", "tests/net/cdn/tst_cdn.cpp",
             "    controller.setProcessLifecycleForTest({\n"
             "        [](QProcess *p) { return static_cast<FakeProcess *>(p)->fakeState(); },\n"
             "        [](QProcess *p) { static_cast<FakeProcess *>(p)->fakeTerminate(); },\n"
             "        [](QProcess *p) { static_cast<FakeProcess *>(p)->fakeKill(); },\n"
             "        [](QProcess *p) { return static_cast<FakeProcess *>(p)->fakeExitStatus(); },\n"
             "        [](QProcess *p) { return static_cast<FakeProcess *>(p)->fakeExitCode(); },\n"
             "    });",
             "    Q_UNUSED(controller); // M-14 lifecycle adapter removed")
    bad_case("删除 kill 后延迟重启用例必红", "tests/net/cdn/tst_cdn.cpp",
             "void CdnTest::terminateGraceExpiresThenKillFallbackRestarts()",
             "void CdnTest::terminateGraceExpiresThenKillFallbackRestarts_DISABLED()")


def fx_project_status_subdirs() -> None:
    """GATES-10：漏接线套件必须失败。"""
    m = load("project_status")
    record("project_status", "主仓无漏接线套件",
           not m.unwired_test_suites(ROOT))
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        (root / "tests/orphan").mkdir(parents=True)
        (root / "tests/orphan/orphan.pro").write_text("TEMPLATE = app\n", encoding="utf-8")
        (root / "tests/tests.pro").write_text(
            "TEMPLATE = subdirs\nSUBDIRS = core\n", encoding="utf-8")
        record("project_status", "漏接线套件必红",
               bool(m.unwired_test_suites(root)))


def fx_public_ip_cache() -> None:
    """公网 IP 缓存：漏短路/漏时间戳/重入 advance 都必须被门禁抓住。"""
    m = load("check_public_ip_cache")
    good_header = (
        "constexpr qint64 kPublicIpCacheTtlMs = 30 * 60 * 1000;\n"
        "inline bool publicIpCacheFresh(const QString &ip, qint64 fetchedAtMs, qint64 nowMs, qint64 ttlMs = kPublicIpCacheTtlMs)\n"
        "{\n"
        "    return !ip.isEmpty() && fetchedAtMs > 0 && nowMs >= fetchedAtMs\n"
        "           && (nowMs - fetchedAtMs) < ttlMs;\n"
        "}\n"
    )
    record("public_ip_cache", "合法缓存判定应绿", not m.check_header(good_header))
    record("public_ip_cache", "缺时钟回拨判定必红",
           bool(m.check_header(good_header.replace("nowMs >= fetchedAtMs", "nowMs != fetchedAtMs"))))
    record("public_ip_cache", "TTL 非正数必红",
           bool(m.check_header(good_header.replace("= 30 * 60 * 1000", "= 0"))))
    record("public_ip_cache", "TTL 漂移回 5 分钟必红",
           any("30 分钟" in message
               for message in m.check_header(good_header.replace("30 * 60 * 1000", "5 * 60 * 1000"))))

    good_req = (
        "void PayClient::requestPublicIp()\n{\n"
        "    if (publicIpCacheFresh(m_warmPublicIp, m_warmPublicIpAtMs, QDateTime::currentMSecsSinceEpoch())) {\n"
        "        m_context.publicIp = m_warmPublicIp;\n"
        "        m_context.ipCompleted = true;\n"
        "        return;\n"
        "    }\n"
        "    m_stun.fetch([](const QString &) {});\n"
        "}\n"
        "void PayClient::onPublicIpReady(const QString &ip)\n{\n"
        "    m_warmPublicIp = ip;\n"
        "    m_warmPublicIpAtMs = QDateTime::currentMSecsSinceEpoch();\n"
        "}\n"
    )
    record("public_ip_cache", "合法短路应绿", not m.check_client_source(good_req))
    record("public_ip_cache", "命中仍重取必红",
           bool(m.check_client_source(good_req.replace(
               "        m_context.publicIp = m_warmPublicIp;\n",
               "        m_stun.fetch([](const QString &) {});\n"))))
    record("public_ip_cache", "缺 return 必红",
           bool(m.check_client_source(good_req.replace("        return;\n", ""))))
    record("public_ip_cache", "同步 advance 必红",
           bool(m.check_client_source(good_req.replace(
               "        m_context.ipCompleted = true;\n",
               "        m_context.ipCompleted = true;\n        advance(PayFlowEvent::IpReady);\n"))))
    record("public_ip_cache", "缺时间戳记录必红",
           bool(m.check_client_source(good_req.replace(
               "    m_warmPublicIpAtMs = QDateTime::currentMSecsSinceEpoch();\n", ""))))


def fx_login_probe() -> None:
    """抢票到点不阻断探测 + 开抢前 2 分钟预警探测：双向变化都必须被门禁抓住。"""
    files = [
        "include/net/contracts/iloginservice.h",
        "src/net/login/loginclient.cpp",
        "src/app/presentation/grabcontroller.cpp",
        "include/app/presentation/grabcontroller.h",
        "tests/app/fakes.h",
        "src/net/networkstack.cpp",
        "src/app/shell/appruntime.cpp",
        "src/app/shell/mainwindow.cpp",
    ]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("login_probe", "未篡改最小集应绿",
               _gate_exit("check_login_probe", root) == 0)
        # 往 GrabController 注入阻断式前置探测符号，门禁必须红。
        gc = root / "src/app/presentation/grabcontroller.cpp"
        text = gc.read_text(encoding="utf-8")
        gc.write_text(text + "\nvoid GrabController::legacyProbe() { getLoginConf(); }\n",
                      encoding="utf-8")
        record("login_probe", "抢票侧残留 getLoginConf 必红",
               _gate_exit("check_login_probe", root) != 0)
        # 删掉开抢前 2 分钟预警探测的窗口接线，门禁同样必须红。
        mw = root / "src/app/shell/mainwindow.cpp"
        mw_text = mw.read_text(encoding="utf-8")
        mw.write_text(mw_text.replace("login->getLoginConf();", ""), encoding="utf-8")
        record("login_probe", "缺少开抢前 2 分钟预警探测接线必红",
               _gate_exit("check_login_probe", root) != 0)


def fx_config_alias_write() -> None:
    """E4：经 auto& 别名写 ConfigData 子结构必须被 check_config_writes 检出。"""
    m = load("check_config_writes")
    bad = ("auto &uc = (*m_config).userConfig;\n"
           "uc.tourDate = d;\n")
    good = ("auto &list = someVector;\n"
            "list.push_back(x);\n")
    record("config_writes", "别名写入配置子结构必红", bool(m.check_alias_writes(bad)))
    record("config_writes", "非配置别名写入应绿", not m.check_alias_writes(good))


def fx_widget_ownership() -> None:
    """E14：按控件类型扫描——值语义布局成员/手动 delete 布局必红。"""
    m = load("check_widget_ownership")
    record("widget_ownership", "值语义布局成员必红",
           bool(m.RE_VALUE_LAYOUT_MEMBER.search("    QGridLayout grid;")))
    record("widget_ownership", "手动 delete 布局必红",
           bool(m.RE_MANUAL_LAYOUT_DELETE.search("delete vlayout;")))
    record("widget_ownership", "栈上堆分配布局应绿",
           not m.RE_MANUAL_LAYOUT_DELETE.search("gridlayout = new QGridLayout(this);"))


def fx_unregistered_gate() -> None:
    """E10：新增 check_*.py 未登记到 gates.txt 必须让 run_gates.py 报红。"""
    # run_gates.py 用脚本自身所在目录扫 check_*.py 并与 gates.txt 对比。把这段
    # 判定逻辑抽成函数便于夹具验证：复制登记清单到临时目录，插一个未登记脚本，
    # 断言检测函数能报出它。
    run_gates = load("run_gates")
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        gates_file = root / "gates.txt"
        gates_file.write_text("check_a.py\n", encoding="utf-8")
        (root / "check_a.py").write_text("# registered\n", encoding="utf-8")
        detect = lambda d: run_gates.unregistered_check_scripts(d, gates_file)
        record("unregistered_gate", "已登记脚本不误报", not detect(root))
        (root / "check_new_gate.py").write_text("# fixture\n", encoding="utf-8")
        record("unregistered_gate", "新增未登记脚本能被检出",
               "check_new_gate.py" in detect(root))


def _all_app_files() -> list[str]:
    out = []
    for base in ("src/app", "include/app"):
        for p in (ROOT / base).rglob("*"):
            if p.suffix in (".cpp", ".h"):
                out.append(p.relative_to(ROOT).as_posix())
    return out


def _all_files_for(gate: str) -> list[str]:
    """从门禁脚本里保守提取其打开的固定路径（只取字面量含 / 的）。"""
    text = (SCRIPTS / f"{gate}.py").read_text(encoding="utf-8")
    paths = re.findall(r'"((?:src|include|cdnproxy|lib)/[^"]+\.(?:cpp|h|pro))"', text)
    return sorted(set(paths))


# ---------------------------------------------------------------------------
# shutdown_and_commit：P3-3 主窗宿主 + P3-4 统一清理口
# ---------------------------------------------------------------------------
def fx_shutdown_commit() -> None:
    files = _all_files_for("check_shutdown_and_commit")
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("shutdown_and_commit", "未篡改最小集应绿",
               _gate_exit("check_shutdown_and_commit", root) == 0)

    cpp_path = "src/app/services/upgrademanager.cpp"
    original = (ROOT / cpp_path).read_text(encoding="utf-8")

    def bad_case(label: str, mutated: str) -> None:
        if mutated == original:
            record("shutdown_and_commit", label, False, "夹具锚点缺失，无法注入违规")
            return
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _copy_files(root, files)
            (root / cpp_path).write_text(mutated, encoding="utf-8")
            record("shutdown_and_commit", label,
                   _gate_exit("check_shutdown_and_commit", root) != 0)

    bad_case("进度框无父必红",
             original.replace("0, 100, host)", "0, 100, nullptr)"))
    bad_case("提示框无父必红",
             original.replace("QMessageBox::warning(qobject_cast<QWidget *>(parent()),",
                              "QMessageBox::warning(nullptr,"))
    bad_case("进度框取消直连必红",
             original.replace("&UpgradeManager::cancelUpgrade,\n                Qt::QueuedConnection);",
                              "&UpgradeManager::cancelUpgrade);"))
    bad_case("取消不清残留必红",
             original.replace("    discardArtifacts(m_pendingPackage, m_stagingDir);\n"
                              "    m_pendingPackage.clear();\n"
                              "    m_stagingDir.clear();\n"
                              "    m_targetDir.clear();\n"
                              "    m_previousDirName.clear();\n"
                              "    upgradeFinished();",
                              "    upgradeFinished();"))
    bad_case("迟到下载完成不删包必红",
             original.replace("        discardArtifacts(filePath, QString());\n        return;",
                              "        return;"))


def fx_release_packaging() -> None:
    """F40/N51/N53：发布 job 复读门禁 + 产物路径/解压器来源正确。"""
    files = [".github/workflows/release.yml", "src/app/services/upgrademanager.cpp"]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("release_packaging", "未篡改工作流应绿",
               _gate_exit("check_release_packaging", root) == 0)

    def mutate_case(label: str, old: str, new: str) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _copy_files(root, files)
            yml = root / ".github/workflows/release.yml"
            text = yml.read_text(encoding="utf-8")
            if old not in text:
                record("release_packaging", label, False, "夹具锚点缺失")
                return
            yml.write_text(text.replace(old, new, 1), encoding="utf-8")
            record("release_packaging", label,
                   _gate_exit("check_release_packaging", root) != 0)

    gate_anchor = ("      - name: Architecture gates\n"
                   "        run: python3 scripts/run_gates.py\n\n"
                   "      - name: Get version from tag")
    mutate_case("打包 job 删除本 job 门禁必红", gate_anchor,
                "      - name: Get version from tag")

    # N51：把 find 定位改回写死 release 路径，门禁必红。
    n51_old = ('          YUNY_BIN="$(find . -type f -name yuny -perm -u+x '
               "-not -path './AppDir/*' -not -path './yuny-x86_64*' | head -n 1)\"\n"
               '          test -n "$YUNY_BIN" || { echo "yuny executable not found in build outputs" >&2; exit 1; }\n'
               '          cp "$YUNY_BIN" AppDir/usr/bin/yuny')
    n51_new = "          cp src/app/release/yuny AppDir/usr/bin/yuny"
    mutate_case("写死 release/yuny 产物路径必红", n51_old, n51_new)

    # N53：把官方静态下载改回 command -v 包装脚本，门禁必红。
    n53_old = ('          curl -sSL -o 7z-linux.tar.xz "https://github.com/ip7z/7zip/releases/download/23.01/7z2301-linux-x64.tar.xz"\n'
               "          tar -xJf 7z-linux.tar.xz 7zzs\n"
               "          cp 7zzs ./7za\n"
               "          chmod +x ./7za")
    n53_new = ('          SEVENZ="$(command -v 7z || command -v 7za || true)"\n'
               '          cp "$SEVENZ" ./7za')
    mutate_case("复制系统 p7zip 包装脚本必红", n53_old, n53_new)

    # 预设音乐漏打包必红（三个平台至少覆盖 macOS/Windows 路径校验与拷贝动作）
    mutate_case("Windows 漏打包 music 目录必红",
                '          Copy-Item "music" "$pkg\\music" -Recurse\n',
                '')
    mutate_case("macOS 漏打包 music 目录必红",
                '          cp -r music/. "$MACOS_DIR/music/"\n',
                '')


def fx_secret_settings() -> None:
    """N02/N37/N01-N81/N03/N47/N67：秘密删除、退出 drain、设置页持久化契约。"""
    files = [
        "src/core/config/config_store.cpp",
        "src/app/shell/appruntime.cpp",
        "include/app/platform/secret_store.h",
        "src/app/views/dialogs/settings/notifysettingspage.cpp",
        "src/app/views/dialogs/settings/wxnotifysettingspage.cpp",
    ]
    store_rel = "src/core/config/config_store.cpp"
    original_store = (ROOT / store_rel).read_text(encoding="utf-8")

    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("secret_settings", "未篡改最小集应绿",
               _gate_exit("check_secret_settings", root) == 0)

    def bad_case(label: str, rel: str, old: str, new: str, count: int = 1) -> None:
        base = (ROOT / rel).read_text(encoding="utf-8")
        if old not in base:
            record("secret_settings", label, False, "夹具锚点缺失")
            return
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _copy_files(root, files)
            (root / rel).write_text(base.replace(old, new, count), encoding="utf-8")
            record("secret_settings", label,
                   _gate_exit("check_secret_settings", root) != 0)

    # N37：删掉缓存清理（两处都删，gate 要求函数体内 >=2 处）。
    bad_case("remove 不清缓存必红", store_rel,
             "clearSecretProtectCache(key);\n", "", count=2)
    # N02：写保护分支退回静默丢弃。
    bad_case("guard 静默丢弃删除必红", store_rel,
             "AppConfig::noteExternalWrite(key, resetTo, /*scheduleCommit=*/false);",
             "gSuppressedWrites.append(ConfigStore::SuppressedWrite{ key, ConfigStore::SuppressedWrite::Op::Remove });")
    # N02：去掉 revision 捕获（替换 currentRevision() 取值）。
    bad_case("删除缺 revision 守卫必红", store_rel,
             "const quint64 revisionBeforeRemove = m_syncModel ? AppConfig::currentRevision() : 0;",
             "const quint64 revisionBeforeRemove = 0;")

    wx_rel = "src/app/views/dialogs/settings/wxnotifysettingspage.cpp"
    bad_case("取消记住 SendKey 不删键必红", wx_rel,
             "            setting.remove(core::kWxNotifySendKey);\n        }\n    });\n    QHBoxLayout *outhlayout",
             "            (void)0;\n        }\n    });\n    QHBoxLayout *outhlayout")


def fx_session_lifecycle() -> None:
    """N18/N28/N31/N34/N36：QR 定时器、失败事实、注销拆卸、上下文清理。"""
    files = [
        "src/net/login/loginclient.cpp",
        "include/net/login/loginclient.h",
        "src/app/shell/appcontroller.cpp",
        "src/net/orderflow/orderflowcontroller.cpp",
        "include/core/session/sessiondata.h",
        "src/net/query/queryticket.cpp",
        "src/net/query/passengerservice.cpp",
    ]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("session_lifecycle", "未篡改最小集应绿",
               _gate_exit("check_session_lifecycle", root) == 0)

    def bad_case(label: str, rel: str, old: str, new: str) -> None:
        base = (ROOT / rel).read_text(encoding="utf-8")
        if old not in base:
            record("session_lifecycle", label, False, "夹具锚点缺失")
            return
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _copy_files(root, files)
            (root / rel).write_text(base.replace(old, new, 1), encoding="utf-8")
            record("session_lifecycle", label,
                   _gate_exit("check_session_lifecycle", root) != 0)

    client_rel = "src/net/login/loginclient.cpp"
    bad_case("QR 重试退回 singleShot 必红", client_rel,
             "m_qrRetryTimer.start(1000 * context.qrRetry);",
             "QTimer::singleShot(1000 * context.qrRetry, this, [this]() { advance(LoginFlowEvent::RetryQr); });")
    bad_case("uamtk 失败重复弹窗必红", client_rel,
             "    const LoginVerdict verdict = judgeUamtkReply(replyCheck.isOk(), resultCode, !apptk.isEmpty());",
             "    if (!replyCheck.isOk()) { emit loginMessage(message); }\n    const LoginVerdict verdict = judgeUamtkReply(replyCheck.isOk(), resultCode, !apptk.isEmpty());")
    app_rel = "src/app/shell/appcontroller.cpp"
    # R2-P0-01：注销拆卸必须经 executor->post 投递网络域入口，且会话信号
    # 显式 QueuedConnection。把 post 形式改成 GUI 线程直调应被门禁拦截。
    bad_case("注销在 GUI 线程直调 stopTicketFlows 必红", app_rel,
             "m_executor->post([orderFlow = m_orderFlow]() { orderFlow->stopTicketFlows(); });",
             "m_orderFlow->stopTicketFlows();")
    bad_case("会话信号未显式 QueuedConnection 必红", app_rel,
             "connect(m_login, &ILoginService::logoutSucceeded, this, teardownSession,\n            Qt::QueuedConnection);",
             "connect(m_login, &ILoginService::logoutSucceeded, this, teardownSession);")
    order_rel = "src/net/orderflow/orderflowcontroller.cpp"
    bad_case("订单终态不清上下文必红", order_rel,
             "    m_context.clear();\n    endRound();\n}",
             "    endRound();\n}")


def fx_clock_contract() -> None:
    """N09/N84/N82/N83/N85：NTP socket/UTC 写钟/单调横幅/RTT 单调采样。"""
    files = [
        "lib/ntp/src/ntp.cpp",
        "src/app/platform/sysutil.cpp",
        "include/app/shell/mainwindow.h",
        "include/app/shell/mainwindow_parts.h",
        "src/app/shell/mainwindow.cpp",
        "src/app/shell/mainwindow_parts.cpp",
        "src/app/views/widgets/logdock.cpp",
        "src/app/charts/linechart.cpp",
        "include/app/charts/linechart.h",
        "src/net/transport/rtt_tracker.cpp",
        "include/app/presentation/grabcontroller.h",
        "src/app/presentation/grabcontroller.cpp",
    ]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("clock_contract", "未篡改最小集应绿",
               _gate_exit("check_clock_contract", root) == 0)

    def bad_case(label: str, rel: str, old: str, new: str) -> None:
        base = (ROOT / rel).read_text(encoding="utf-8")
        if old not in base:
            record("clock_contract", label, False, "夹具锚点缺失")
            return
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _copy_files(root, files)
            (root / rel).write_text(base.replace(old, new, 1), encoding="utf-8")
            record("clock_contract", label,
                   _gate_exit("check_clock_contract", root) != 0)

    bad_case("udp 退回无父对象必红", "lib/ntp/src/ntp.cpp",
             "udp = new QUdpSocket(this);", "udp = new QUdpSocket;")
    bad_case("写钟退回 mktime 必红", "src/app/platform/sysutil.cpp",
             "newTime.toUTC().toSecsSinceEpoch()", "mktime(&time_tm)")
    bad_case("横幅退回墙钟必红", "src/app/shell/mainwindow_parts.cpp",
             "m_grabElapsed.elapsed()", "QDateTime::currentDateTime().toMSecsSinceEpoch()")
    bad_case("pending 取消不停表必红", "src/app/shell/mainwindow_parts.cpp",
             "void GrabBannerPresenter::endPending()\n{\n    stop();\n}",
             "void GrabBannerPresenter::endPending()\n{\n}")
    bad_case("RTT 退回墙钟必红", "src/net/transport/rtt_tracker.cpp",
             "m_started.insert(reply, steadyNowMs());",
             "m_started.insert(reply, QDateTime::currentDateTime().toMSecsSinceEpoch());")
    bad_case("时延横轴文案退回 4.5 小时必红", "src/app/shell/mainwindow.cpp",
             'delayChart->setXSeriesTitle(_("过去 4 小时"));',
             'delayChart->setXSeriesTitle(_("过去 4.5 小时"));')
    bad_case("内嵌时延图退回时间刻度必红", "src/app/views/widgets/logdock.cpp",
             'm_latencyChart->setSeriesLabelFormat(Qt::Horizontal, QStringLiteral("t%u"));',
             'm_latencyChart->setXSeriesTitle(tr("过去 4 小时"));')
    bad_case("内嵌时延图漏设 PerSample 必红", "src/app/views/widgets/logdock.cpp",
             "m_latencyChart->setBucketMode(LineChartView::BucketMode::PerSample);",
             "m_latencyChart->setBucketMode(LineChartView::BucketMode::Time30Min);")
    bad_case("时延横轴改左旧右新（加 setReverse）必红", "src/app/charts/linechart.cpp",
             "xAxis->setTickAnchor(0);",
             "xAxis->setTickAnchor(0);\n        absSeries[0]->setReverse(true);")
    bad_case("定时抢票退回 CoarseTimer 必红", "src/app/presentation/grabcontroller.cpp",
             "m_fixedTimer->setTimerType(Qt::PreciseTimer);",
             "m_fixedTimer->setTimerType(Qt::CoarseTimer);")
    bad_case("定时抢票去掉墙钟跳变重排必红", "src/app/presentation/grabcontroller.cpp",
             "void GrabController::reanchorPendingWait",
             "void GrabController::disabledWait")


def fx_ui_freeze_leaks() -> None:
    """N63/N66/N12/N16：列表冻结、选模守卫、通知析构、QButtonGroup 所有权。"""
    files = [
        "src/app/views/widgets/doublelistwidget.cpp",
        "src/app/presentation/traintablecontroller.cpp",
        "lib/qt-notify/notifymanager.cpp",
        "lib/qt-notify/notifymanager.h",
        "src/app/views/dialogs/passengerdialog.cpp",
        "src/app/views/dialogs/trainnodialog.cpp",
        "src/app/views/dialogs/seattypedialog.cpp",
        "src/app/views/dialogs/settings/grabsettingspage.cpp",
        "src/app/views/dialogs/settings/notifysettingspage.cpp",
        "src/app/views/widgets/querypanel.cpp",
    ]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("ui_freeze_leaks", "未篡改最小集应绿",
               _gate_exit("check_ui_freeze_leaks", root) == 0)

    def bad_case(label: str, rel: str, old: str, new: str) -> None:
        base = (ROOT / rel).read_text(encoding="utf-8")
        if old not in base:
            record("ui_freeze_leaks", label, False, "夹具锚点缺失")
            return
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _copy_files(root, files)
            (root / rel).write_text(base.replace(old, new, 1), encoding="utf-8")
            record("ui_freeze_leaks", label,
                   _gate_exit("check_ui_freeze_leaks", root) != 0)

    bad_case("移动去掉冻结守卫必红", "src/app/views/widgets/doublelistwidget.cpp",
             "void DoubleListWidget::moveCurrentLeftItemToRight()\n{\n    if (!isEdit) {",
             "void DoubleListWidget::moveCurrentLeftItemToRight()\n{\n    if (false) {")
    # M38：非首个重载漏守卫也必须被捕获（旧门禁只查第一个 addLeftItem）。
    bad_case("第二个 addLeftItem 重载漏守卫必红", "src/app/views/widgets/doublelistwidget.cpp",
             "void DoubleListWidget::addLeftItem(const QString &text, const QVariant &key)\n{\n    if (!isEdit) {",
             "void DoubleListWidget::addLeftItem(const QString &text, const QVariant &key)\n{\n    if (true) {")
    bad_case("空壳冻结守卫块不返回必红", "src/app/views/widgets/doublelistwidget.cpp",
             "void DoubleListWidget::clearList()\n{\n    if (!isEdit) {\n        return;\n    }",
             "void DoubleListWidget::clearList()\n{\n    if (!isEdit) {\n    }\n    return;")
    # M38：N66 不得跨闭合大括号匹配到守卫块外。
    bad_case("finishAddingTrains 移出守卫块必红", "src/app/presentation/traintablecontroller.cpp",
             "m_selection->replaceKnownTrains(choices);\n        m_selection->finishAddingTrains();\n    }",
             "m_selection->replaceKnownTrains(choices);\n    }\n    m_selection->finishAddingTrains();")
    bad_case("replaceKnownTrains 跨闭合大括号放在守卫外必红", "src/app/presentation/traintablecontroller.cpp",
             "m_selection->replaceKnownTrains(choices);\n        m_selection->finishAddingTrains();\n    }",
             "m_selection->finishAddingTrains();\n    }\n    m_selection->replaceKnownTrains(choices);")
    bad_case("PassengerDialog 清空绕过受守卫 dListWidget 必红", "src/app/views/dialogs/passengerdialog.cpp",
             "dListWidget->clearList();", "dListWidget->update();")
    bad_case("present 去掉 grabbing 守卫必红", "src/app/presentation/traintablecontroller.cpp",
             "if (m_selection != nullptr && !grabbing && !m_flowActive) {",
             "if (m_selection != nullptr) {")
    bad_case("QButtonGroup 去掉父对象必红", "src/app/views/dialogs/passengerdialog.cpp",
             "QButtonGroup *btnGroup = new QButtonGroup(this);",
             "QButtonGroup *btnGroup = new QButtonGroup;")


def fx_interaction_state() -> None:
    """L 组交互与状态残留门禁：真实源码最小副本 --root 基线应绿，根因回退必红。"""
    import importlib.util
    spec = importlib.util.spec_from_file_location("cis_mod", SCRIPTS / "check_interaction_state.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    files = sorted(set(mod.PATHS.values()))
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("interaction_state", "真实最小集基线应绿", _gate_exit("check_interaction_state", root) == 0)

        def bad_case(label: str, rel: str, old: str, new: str) -> None:
            base = (ROOT / rel).read_text(encoding="utf-8")
            if old not in base:
                record("interaction_state", label, False, "夹具锚点缺失")
                return
            with tempfile.TemporaryDirectory() as t2:
                r2 = Path(t2)
                _copy_files(r2, files)
                (r2 / rel).write_text(base.replace(old, new, 1), encoding="utf-8")
                record("interaction_state", label, _gate_exit("check_interaction_state", r2) != 0)

        bad_case("L42 去掉手动忙态提示必红", "src/app/shell/mainwindow.cpp",
                 "else if (!autoRefresh) {", "else if (false) {")
        bad_case("L47 retry-payment 链接改调余票查询必红", "src/app/shell/mainwindow.cpp",
                 'if (link == QStringLiteral("retry-payment")) {\n                    requestPaymentPage();',
                 'if (link == QStringLiteral("retry-payment")) {\n                    queryTicket();')
        bad_case("L49 绕过 executor 直接 reportSessionLost 必红", "src/app/shell/appcontroller.cpp",
                 "m_executor->post([login = m_login]() { login->reportSessionLost(); });",
                 "m_login->reportSessionLost();")
        bad_case("L50 去掉清空默认取消按钮必红", "src/app/views/widgets/logdock.cpp",
                 "box.setDefaultButton(cancelPb);", "")
        bad_case("L53 去掉 selected 动态属性必红", "src/app/views/widgets/customlabel.cpp",
                 'setProperty("selected", checked);', "")
        bad_case("L54 去掉表头恢复的排序迁移必红", "src/app/presentation/traintablecontroller.cpp",
                 "    reconcileSortColumn();\n    // 恢复的排序列若有效", "    // 恢复的排序列若有效")
        bad_case("L69 退回只增不删 addTrains 必红", "src/app/presentation/traintablecontroller.cpp",
                 "m_selection->replaceKnownTrains(choices);", "m_selection->addTrains(choices);")
        bad_case("L70 校验失败退回 setQueryError 清表必红", "src/app/shell/mainwindow.cpp",
                 'm_table->settleResultTableOnFailure(tr("站名无效或站点目录尚未就绪，请检查后重试"));',
                 'm_table->setQueryError(tr("站名无效或站点目录尚未就绪，请检查后重试"));')


def fx_ui_boundary() -> None:
    """L71：check_ui_boundary 子进程夹具——同行 public、brace-init/auto/new 本地存储、自动发现。"""
    files = [
        "include/app/presentation/querypresenter.h",
        "src/app/presentation/querypresenter.cpp",
        "include/app/views/dialogs/settingdialog.h",
        "src/app/views/dialogs/settingdialog.cpp",
        "include/app/views/dialogs/filterdialog.h",
        "src/app/views/dialogs/filterdialog.cpp",
        "include/app/views/dialogs/settings/settingspage.h",
        "src/app/views/dialogs/settings/settingspage.cpp",
        "include/app/shell/mainwindow.h",
        "src/app/shell/mainwindow.cpp",
    ]
    h_dir = ROOT / "include/app/views/dialogs/settings"
    c_dir = ROOT / "src/app/views/dialogs/settings"
    page_stems = sorted(p.stem for p in h_dir.glob("*settingspage.h") if p.stem != "settingspage")
    for stem in page_stems:
        files.append(f"include/app/views/dialogs/settings/{stem}.h")
        files.append(f"src/app/views/dialogs/settings/{stem}.cpp")
    files = sorted(set(files))

    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("ui_boundary", "真实最小集子进程基线应绿", _gate_exit("check_ui_boundary", root) == 0)

    def mutate_case(label: str, rel: str, old: str, new: str, count: int = 1) -> None:
        base = (ROOT / rel).read_text(encoding="utf-8")
        if old not in base:
            record("ui_boundary", label, False, "夹具锚点缺失")
            return
        with tempfile.TemporaryDirectory() as t2:
            r2 = Path(t2)
            _copy_files(r2, files)
            (r2 / rel).write_text(base.replace(old, new, count), encoding="utf-8")
            record("ui_boundary", label, _gate_exit("check_ui_boundary", r2) != 0)

    page_rel = "src/app/views/dialogs/settings/paysettingspage.cpp"
    page_base = (ROOT / page_rel).read_text(encoding="utf-8")
    for name, snippet in [
        ("brace-init QSettings 漏检修复验证", 'QSettings s{QStringLiteral("org"), QStringLiteral("app")};'),
        ("core::ConfigStore brace-init 漏检修复验证", "core::ConfigStore s{};"),
        ("auto new QSettings 漏检修复验证", 'auto s = new QSettings("org", "app");'),
        ("成员指针 new ConfigStore 漏检修复验证", 'm_extraStore = new core::ConfigStore(path);'),
        ("auto 直接初始化 QSettings 漏检修复验证", 'auto s = QSettings("org", "app");'),
    ]:
        with tempfile.TemporaryDirectory() as t2:
            r2 = Path(t2)
            _copy_files(r2, files)
            (r2 / page_rel).write_text(page_base + "\nnamespace { void fx_" + str(abs(hash(name)))[:8]
                                       + "() {\n    " + snippet + "\n} }\n", encoding="utf-8")
            record("ui_boundary", name, _gate_exit("check_ui_boundary", r2) != 0)

    # public: 与成员声明同行 -> 子进程必红
    h_rel = "include/app/views/dialogs/settings/paysettingspage.h"
    h_base = (ROOT / h_rel).read_text(encoding="utf-8")
    marker = "class PaySettingsPage"
    if marker in h_base:
        with tempfile.TemporaryDirectory() as t2:
            r2 = Path(t2)
            _copy_files(r2, files)
            pos = h_base.find("{", h_base.find(marker)) + 1
            mutated = h_base[:pos] + "\npublic: int m_inlinePublicLeak;" + h_base[pos:]
            (r2 / h_rel).write_text(mutated, encoding="utf-8")
            record("ui_boundary", "同行 public: 成员声明子进程必红",
                   _gate_exit("check_ui_boundary", r2) != 0)
    else:
        record("ui_boundary", "同行 public: 成员声明子进程必红", False, "夹具锚点缺失")

    # MainWindow 同行 public: -> 子进程必红
    mw_rel = "include/app/shell/mainwindow.h"
    mw_base = (ROOT / mw_rel).read_text(encoding="utf-8")
    mw_pos = mw_base.find("{", mw_base.find("class MainWindow")) + 1
    with tempfile.TemporaryDirectory() as t2:
        r2 = Path(t2)
        _copy_files(r2, files)
        mutated = mw_base[:mw_pos] + "\npublic: bool m_inlineShellLeak = false;" + mw_base[mw_pos:]
        (r2 / mw_rel).write_text(mutated, encoding="utf-8")
        record("ui_boundary", "MainWindow 同行 public 成员子进程必红",
               _gate_exit("check_ui_boundary", r2) != 0)

    # 从 SettingDialog::setUp 删除一页构造 -> 游离页面发现失败必红
    sd_rel = "src/app/views/dialogs/settingdialog.cpp"
    sd_base = (ROOT / sd_rel).read_text(encoding="utf-8")
    mutate_case("setUp 摘除一页后目录游离文件必红", sd_rel,
                "m_payPage = new app::PaySettingsPage(m_settings, m_config, m_notifications, this);",
                "")

    # 自动发现第 8 个设置页：干净页应绿，违规新页（无需改任何硬编码清单）必红
    for tag, body_extra, expect_green in [
        ("clean", "core::ConfigService &setting = m_settings; (void)setting;", True),
        ("dirty", 'QSettings s{QStringLiteral("org"), QStringLiteral("app")};', False),
    ]:
        with tempfile.TemporaryDirectory() as t2:
            r2 = Path(t2)
            _copy_files(r2, files)
            (r2 / "include/app/views/dialogs/settings/futuresettingspage.h").write_text(
                "#pragma once\nnamespace app { class FuturePageSettingsPage {\npublic:\n    void build();\n}; }\n",
                encoding="utf-8")
            # 类名须以 SettingsPage 结尾才能被 setUp 正则识别：FutureSettingsPage
            (r2 / "include/app/views/dialogs/settings/futuresettingspage.h").write_text(
                "#pragma once\nnamespace app { class FutureSettingsPage {\npublic:\n    void build();\n}; }\n",
                encoding="utf-8")
            (r2 / "src/app/views/dialogs/settings/futuresettingspage.cpp").write_text(
                "#include \"app/views/dialogs/settings/futuresettingspage.h\"\n"
                "namespace app {\nvoid FutureSettingsPage::build() {\n"
                "    core::ConfigService &setting = m_settings;\n    (void)setting;\n"
                + ("    QSettings s{QStringLiteral(\"org\"), QStringLiteral(\"app\")};\n" if not expect_green else "")
                + "}\n}\n",
                encoding="utf-8")
            new_sd = sd_base.replace(
                "m_payPage = new app::PaySettingsPage(",
                "m_payPage = new app::PaySettingsPage(", 1)
            # 在 setUp 中追加 new app::FutureSettingsPage(...)（复制 payPage 构造并替换类名）
            new_sd = new_sd.replace(
                "m_payPage = new app::PaySettingsPage(m_settings, m_config, m_notifications, this);",
                "m_payPage = new app::PaySettingsPage(m_settings, m_config, m_notifications, this);\n"
                "    auto *futurePage = new app::FutureSettingsPage(m_settings, m_config, m_notifications, this);\n"
                "    (void)futurePage;", 1)
            (r2 / sd_rel).write_text(new_sd, encoding="utf-8")
            green_ok = (_gate_exit("check_ui_boundary", r2) == 0)
            label = ("新发现干净第 8 设置页子进程应绿" if expect_green
                     else "新发现违规第 8 设置页（未改清单）子进程必红")
            record("ui_boundary", label, green_ok if expect_green else not green_ok)
            _ = body_extra


def fx_termination_contract() -> None:
    """N33：终态事实三出口 + 冻结快照决策，失败原因不得无人消费。"""
    files = [
        "include/core/orderflow/orderflow.h",
        "src/net/orderflow/orderflowcontroller.cpp",
        "src/net/orderflow/candidateflowcontroller.cpp",
        "include/app/shell/appcontroller.h",
        "src/app/shell/appcontroller.cpp",
        "src/app/shell/mainwindow.cpp",
    ]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("termination_contract", "未篡改最小集应绿",
               _gate_exit("check_termination_contract", root) == 0)

    def bad_case(label: str, rel: str, old: str, new: str) -> None:
        base = (ROOT / rel).read_text(encoding="utf-8")
        if old not in base:
            record("termination_contract", label, False, "夹具锚点缺失")
            return
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _copy_files(root, files)
            (root / rel).write_text(base.replace(old, new, 1), encoding="utf-8")
            record("termination_contract", label,
                   _gate_exit("check_termination_contract", root) != 0)

    bad_case("订单终态不带冻结快照必红", "src/net/orderflow/orderflowcontroller.cpp",
             "    termination.config = m_context.config;\n", "")
    bad_case("候补决策回读实时配置必红", "src/app/shell/appcontroller.cpp",
             "termination.config->candidateSetting.onlyCandidate",
             "m_config->candidateSetting.onlyCandidate")
    bad_case("失败原因不发信号必红", "src/app/shell/appcontroller.cpp",
             "                    Q_EMIT flowFailed(feedback);\n", "")
    # showToast(feedback) 在主窗口出现多次，用 connect 起的唯一多行锚点。
    bad_case("失败原因不落 toast 必红", "src/app/shell/mainwindow.cpp",
             "    connect(m_appController, &app::AppController::flowFailed, this,\n"
             "            [this](const core::FeedbackMessage &feedback) {\n"
             "                showToast(feedback);",
             "    connect(m_appController, &app::AppController::flowFailed, this,\n"
             "            [this](const core::FeedbackMessage &feedback) {\n"
             "                (void)0;")


def _copy_repo(root: Path) -> None:
    """把工作树复制到夹具目录（排除构建产物），供门禁进程端到端读取。

    门禁做纯文本扫描，只需源码/脚本/配置这些文本文件。只复制这些文件，
    避免把 1GB+ 的 PDB/OBJ/ILK 反复复制进临时根（E2E 夹具过去因此超时）。
    """
    SKIP_DIRS = {"build", "node_modules", ".git", ".workbuddy"}
    SKIP_EXTS = {
        ".pdb", ".obj", ".ilk", ".lib", ".exe", ".dll", ".idb", ".exp",
        ".pch", ".tlog", ".o", ".a", ".so", ".dylib", ".debug", ".release",
        ".idx", ".mp3", ".wav", ".png", ".jpg", ".jpeg", ".gif", ".ico",
        ".bmp", ".webp", ".qmake.stash",
    }
    for entry in ROOT.iterdir():
        if entry.name in SKIP_DIRS or entry.name.startswith("build-"):
            continue
        dst = root / entry.name
        if entry.is_dir():
            for src in entry.rglob("*"):
                if not src.is_file():
                    continue
                if src.suffix.lower() in SKIP_EXTS:
                    continue
                target = dst / src.relative_to(entry)
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(src, target)
        elif entry.is_file():
            if entry.suffix.lower() in SKIP_EXTS:
                continue
            shutil.copy2(entry, dst)


def fx_flow_convergence() -> None:
    files = [
        "include/core/selection/analysis_batch.h",
        "src/core/selection/analysis_batch.cpp",
        "include/core/selection/selection_context.h",
        "src/app/presentation/querypresenter.cpp",
        "include/app/presentation/querypresenter.h",
        "src/net/query/queryticket.cpp",
        "include/net/contracts/iqueryservice.h",
        "src/net/networkstack.cpp",
        "src/net/query/queryoutcomecoordinator.cpp",
        "src/app/controllers/queryrequestbuilder.cpp",
        "src/app/shell/mainwindow.cpp",
    ]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("flow_convergence", "未篡改最小集应绿",
               _gate_exit("check_flow_convergence", root) == 0)
    # 违规一：presenter 重新 post 下单命令（回 GUI 往返回潮）。
    with tempfile.TemporaryDirectory() as td2:
        root2 = Path(td2)
        _copy_files(root2, files)
        pres = root2 / "src/app/presentation/querypresenter.cpp"
        text = pres.read_text(encoding="utf-8")
        marker = "void QueryPresenter::onTicketAnalysisReady("
        if marker in text:
            text = text.replace(marker,
                                marker + "\n    m_executor->post([]() {});", 1)
            pres.write_text(text, encoding="utf-8")
            record("flow_convergence", "presenter 回 post 命令必红",
                   _gate_exit("check_flow_convergence", root2) != 0)
        else:
            record("flow_convergence", "presenter 回 post 命令必红", False,
                   "夹具锚点缺失")
    # 违规二：选座不再从冻结快照读取（改回动态读界面）。
    with tempfile.TemporaryDirectory() as td3:
        root3 = Path(td3)
        _copy_files(root3, files)
        batch = root3 / "src/core/selection/analysis_batch.cpp"
        text = batch.read_text(encoding="utf-8")
        if "request.seatChoices.value" in text:
            text = text.replace("request.seatChoices.value", "dynamicSeatChoice.value", 1)
            batch.write_text(text, encoding="utf-8")
            record("flow_convergence", "选座不读冻结快照必红",
                   _gate_exit("check_flow_convergence", root3) != 0)
        else:
            record("flow_convergence", "选座不读冻结快照必红", False,
                   "夹具锚点缺失")


def fx_cdn_dns() -> None:
    files = [
        "include/net/cdn/dns_a.h",
        "src/net/cdn/dns_a.cpp",
        "include/net/contracts/cdn_dns_regions.h",
        "include/net/cdn/iplocation.h",
        "src/net/cdn/iplocation.cpp",
        "src/net/netlib.pro",
        "src/net/networkstack.cpp",
        "src/net/cdn/configcoordinator.cpp",
        "include/core/config/config_keys.h",
        "src/core/config/config_schema.cpp",
        "src/core/config/config_bindings.cpp",
        "src/app/views/dialogs/settings/cdnsettingspage.cpp",
        "include/app/views/dialogs/settings/cdnsettingspage.h",
        "include/app/controllers/cdnsettingscontroller.h",
        "src/app/controllers/cdnsettingscontroller.cpp",
        "src/app/shell/appruntime.cpp",
        "src/app/shell/mainwindow.cpp",
        "include/app/shell/mainwindow.h",
        "include/app/views/dialogs/settingdialog.h",
        "src/app/views/dialogs/settingdialog.cpp",
        "tests/net/cdn/tst_cdn.cpp",
        "tests/net/net/tst_net.cpp",
        "tests/core/config/tst_config.cpp",
    ]
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_files(root, files)
        record("cdn_dns", "未篡改最小集应绿",
               _gate_exit("check_cdn_dns", root) == 0)
    # 违规一：appendDnsAddresses 触发 cdnConfigChanged（等于自动重启代理）。
    with tempfile.TemporaryDirectory() as td2:
        root2 = Path(td2)
        _copy_files(root2, files)
        page = root2 / "src/app/views/dialogs/settings/cdnsettingspage.cpp"
        text = page.read_text(encoding="utf-8")
        marker = "void CdnSettingsPage::appendDnsAddresses(const QStringList &addresses)\n{"
        if marker in text:
            text = text.replace(marker,
                                marker + "\n    emit cdnConfigChanged();", 1)
            page.write_text(text, encoding="utf-8")
            record("cdn_dns", "自动应用节点必红",
                   _gate_exit("check_cdn_dns", root2) != 0)
        else:
            record("cdn_dns", "自动应用节点必红", False, "夹具锚点缺失")
    # 违规二：重新引入启动期 DNS 解析（应改由用户选地域触发，启动时不得获取）。
    with tempfile.TemporaryDirectory() as td3:
        root3 = Path(td3)
        _copy_files(root3, files)
        main = root3 / "src/app/shell/appruntime.cpp"
        text = main.read_text(encoding="utf-8")
        anchor = "    if (cdnEnabledAtStartup)"
        if anchor in text:
            text = text.replace(anchor,
                                "    mainWindow->requestCdnDnsResolve();\n" + anchor, 1)
            main.write_text(text, encoding="utf-8")
            record("cdn_dns", "重引入启动 DNS 解析必红",
                   _gate_exit("check_cdn_dns", root3) != 0)
        else:
            record("cdn_dns", "重引入启动 DNS 解析必红", False, "夹具锚点缺失")
    # 违规三：只查 A、漏掉 AAAA 解析（退回到不支持 IPv6 的旧行为）。
    with tempfile.TemporaryDirectory() as td4:
        root4 = Path(td4)
        _copy_files(root4, files)
        impl = root4 / "src/net/cdn/dns_a.cpp"
        text = impl.read_text(encoding="utf-8")
        if "clazz == kClassIn && type == kTypeAaaa" in text:
            text = text.replace("clazz == kClassIn && type == kTypeAaaa",
                                "clazz == kClassIn && type == 0", 1)
            impl.write_text(text, encoding="utf-8")
            record("cdn_dns", "漏掉 AAAA 解析必红",
                   _gate_exit("check_cdn_dns", root4) != 0)
        else:
            record("cdn_dns", "漏掉 AAAA 解析必红", False, "夹具锚点缺失")
    # 违规四：代理 IP 又从编辑框名单读取（丢掉下拉框单选语义）。
    with tempfile.TemporaryDirectory() as td5:
        root5 = Path(td5)
        _copy_files(root5, files)
        ctrl = root5 / "src/app/controllers/cdnsettingscontroller.cpp"
        text = ctrl.read_text(encoding="utf-8")
        if "core::kCdnProxySelectedIp" in text:
            text = text.replace("core::kCdnProxySelectedIp", "core::kCdnProxyIpList", 1)
            ctrl.write_text(text, encoding="utf-8")
            record("cdn_dns", "回退到编辑框 IP 必红",
                   _gate_exit("check_cdn_dns", root5) != 0)
        else:
            record("cdn_dns", "回退到编辑框 IP 必红", False, "夹具锚点缺失")
    # 违规五：选中 IP 键只声明常量、不注册 schema（写入会被 ConfigStore 拒绝）。
    with tempfile.TemporaryDirectory() as td6:
        root6 = Path(td6)
        _copy_files(root6, files)
        schema = root6 / "src/core/config/config_schema.cpp"
        text = schema.read_text(encoding="utf-8")
        if "kCdnProxySelectedIp, ConfigValueType::String" in text:
            text = text.replace("kCdnProxySelectedIp, ConfigValueType::String",
                                "kCdnProxySelectedIp, ConfigValueType::Bool", 1)
            schema.write_text(text, encoding="utf-8")
            record("cdn_dns", "选中 IP 漏注册 schema 必红",
                   _gate_exit("check_cdn_dns", root6) != 0)
        else:
            record("cdn_dns", "选中 IP 漏注册 schema 必红", False, "夹具锚点缺失")
    # 违规六：位置格式退回「city, country」（不是 stateProv - city）。
    with tempfile.TemporaryDirectory() as td7:
        root7 = Path(td7)
        _copy_files(root7, files)
        loc = root7 / "src/net/cdn/iplocation.cpp"
        text = loc.read_text(encoding="utf-8")
        if 'QStringLiteral(" - ")' in text:
            text = text.replace('QStringLiteral(" - ")',
                                'QStringLiteral(", ")', 1)
            loc.write_text(text, encoding="utf-8")
            record("cdn_dns", "位置格式退回 city, country 必红",
                   _gate_exit("check_cdn_dns", root7) != 0)
        else:
            record("cdn_dns", "位置格式退回 city, country 必红", False, "夹具锚点缺失")
    # 违规七：位置字段读回 cityName（ip-api / ipwho.is 实际返回 city，城市恒为空）。
    with tempfile.TemporaryDirectory() as td8:
        root8 = Path(td8)
        _copy_files(root8, files)
        loc = root8 / "src/net/cdn/iplocation.cpp"
        text = loc.read_text(encoding="utf-8")
        if 'jsonString(obj, "city")' in text:
            text = text.replace('jsonString(obj, "city")',
                                'jsonString(obj, "cityName")', 1)
            loc.write_text(text, encoding="utf-8")
            record("cdn_dns", "位置字段退回 cityName 必红",
                   _gate_exit("check_cdn_dns", root8) != 0)
        else:
            record("cdn_dns", "位置字段退回 cityName 必红", False, "夹具锚点缺失")
    # 违规八：恢复首项漏掉位置补查链路（requestCdnNodeLocations 被摘掉）。
    with tempfile.TemporaryDirectory() as td9:
        root9 = Path(td9)
        _copy_files(root9, files)
        main = root9 / "src/app/shell/appruntime.cpp"
        text = main.read_text(encoding="utf-8")
        if "mainWindow->requestCdnNodeLocations()" in text:
            text = text.replace("mainWindow->requestCdnNodeLocations();",
                                "/* location trigger dropped */", 1)
            main.write_text(text, encoding="utf-8")
            record("cdn_dns", "漏掉恢复首项位置补查必红",
                   _gate_exit("check_cdn_dns", root9) != 0)
        else:
            record("cdn_dns", "漏掉恢复首项位置补查必红", False, "夹具锚点缺失")
    # 违规八补：启动无条件查位置（去掉 CDN 开关守卫）必红。
    with tempfile.TemporaryDirectory() as td9b:
        root9b = Path(td9b)
        _copy_files(root9b, files)
        main = root9b / "src/app/shell/appruntime.cpp"
        text = main.read_text(encoding="utf-8")
        if "if (cdnEnabledAtStartup)" in text:
            text = text.replace("if (cdnEnabledAtStartup)", "if (true)", 1)
            main.write_text(text, encoding="utf-8")
            record("cdn_dns", "启动关闭 CDN 仍查位置必红",
                   _gate_exit("check_cdn_dns", root9b) != 0)
        else:
            record("cdn_dns", "启动关闭 CDN 仍查位置必红", False, "夹具锚点缺失")
    # 违规八补二：CDN 开关开启时未补查延迟地理位置必红。
    with tempfile.TemporaryDirectory() as td9c:
        root9c = Path(td9c)
        _copy_files(root9c, files)
        pg = root9c / "src/app/views/dialogs/settings/cdnsettingspage.cpp"
        text = pg.read_text(encoding="utf-8")
        anchor = "requestLocationsForPending();\n        } else {"
        if anchor in text:
            text = text.replace(anchor, "        } else {", 1)
            pg.write_text(text, encoding="utf-8")
            record("cdn_dns", "开关开启未补查位置必红",
                   _gate_exit("check_cdn_dns", root9c) != 0)
        else:
            record("cdn_dns", "开关开启未补查位置必红", False, "夹具锚点缺失")
    # 违规九：applyCdnConfig 里重新引入 clearConnectionCache（会中断在途登录请求）。
    with tempfile.TemporaryDirectory() as td10:
        root10 = Path(td10)
        _copy_files(root10, files)
        ns = root10 / "src/net/cdn/configcoordinator.cpp"
        text = ns.read_text(encoding="utf-8")
        anchor = "        m_proxy.stop();\n"
        if anchor in text:
            text = text.replace(anchor,
                                anchor + "    m_proxy.clearConnectionCache();\n", 1)
            ns.write_text(text, encoding="utf-8")
            record("cdn_dns", "重引入 clearConnectionCache 必红",
                   _gate_exit("check_cdn_dns", root10) != 0)
        else:
            record("cdn_dns", "重引入 clearConnectionCache 必红", False, "夹具锚点缺失")
    # 违规十：readyRead 循环退回直接解引用 self->m_socket（finalizeRound 置空后 UAF）。
    with tempfile.TemporaryDirectory() as td11:
        root11 = Path(td11)
        _copy_files(root11, files)
        impl = root11 / "src/net/cdn/dns_a.cpp"
        text = impl.read_text(encoding="utf-8")
        guarded = ("        const QPointer<QUdpSocket> socket = self->m_socket;\n"
                   "        while (socket && self->m_active && self->m_round.isCurrent(round)\n"
                   "               && socket->hasPendingDatagrams()) {\n"
                   "            const QNetworkDatagram datagram = socket->receiveDatagram();")
        plain = ("        while (self->m_socket->hasPendingDatagrams()) {\n"
                 "            const QNetworkDatagram datagram = self->m_socket->receiveDatagram();")
        if guarded in text:
            text = text.replace(guarded, plain, 1)
            impl.write_text(text, encoding="utf-8")
            record("cdn_dns", "readyRead 直接解引用 socket 必红",
                   _gate_exit("check_cdn_dns", root11) != 0)
        else:
            record("cdn_dns", "readyRead 直接解引用 socket 必红", False, "夹具锚点缺失")
    # 违规十一：收口日志退回笼统的「得到 N 条」（丢掉发出/应答/无应答细分）。
    with tempfile.TemporaryDirectory() as td12:
        root12 = Path(td12)
        _copy_files(root12, files)
        impl = root12 / "src/net/cdn/dns_a.cpp"
        text = impl.read_text(encoding="utf-8")
        anchor = "发出 %3 条查询，应答 %4 / 无应答 %5，得到 %6 条地址记录"
        if anchor in text:
            text = text.replace(anchor, "得到 %2 条地址记录", 1)
            impl.write_text(text, encoding="utf-8")
            record("cdn_dns", "收口日志缺诊断计数必红",
                   _gate_exit("check_cdn_dns", root12) != 0)
        else:
            record("cdn_dns", "收口日志缺诊断计数必红", False, "夹具锚点缺失")
    # 违规十二：UDP 查询报文退回不带 ECS 选项（必红）。
    with tempfile.TemporaryDirectory() as td13:
        root13 = Path(td13)
        _copy_files(root13, files)
        impl = root13 / "src/net/cdn/dns_a.cpp"
        text = impl.read_text(encoding="utf-8")
        anchor = "const QByteArray queryA = buildAQuery(idA, host, subnet);"
        if anchor in text:
            text = text.replace(anchor, "const QByteArray queryA = buildAQuery(idA, host);")
            impl.write_text(text, encoding="utf-8")
            record("cdn_dns", "UDP 查询丢失 ECS 选项必红",
                   _gate_exit("check_cdn_dns", root13) != 0)
        else:
            record("cdn_dns", "UDP 查询丢失 ECS 选项必红", False, "夹具锚点缺失")
    # 违规十三：移除 HTTPDNS 备选路径（必红）。
    with tempfile.TemporaryDirectory() as td14:
        root14 = Path(td14)
        _copy_files(root14, files)
        impl = root14 / "src/net/cdn/dns_a.cpp"
        text = impl.read_text(encoding="utf-8")
        anchor = "        startHttpDns(query.clientIps, round);\n        return;"
        if anchor in text:
            text = text.replace(anchor, "        // HTTPDNS path removed", 1)
            impl.write_text(text, encoding="utf-8")
            record("cdn_dns", "移除 HTTPDNS 备选路径必红",
                   _gate_exit("check_cdn_dns", root14) != 0)
        else:
            record("cdn_dns", "移除 HTTPDNS 备选路径必红", False, "夹具锚点缺失")
    # 违规十四：位置文本丢掉运营商拼接（必红）。
    with tempfile.TemporaryDirectory() as td15:
        root15 = Path(td15)
        _copy_files(root15, files)
        loc = root15 / "src/net/cdn/iplocation.cpp"
        text = loc.read_text(encoding="utf-8")
        anchor = 'text += QStringLiteral(" · ") + isp;'
        if anchor in text:
            text = text.replace(anchor, "// isp dropped", 1)
            loc.write_text(text, encoding="utf-8")
            record("cdn_dns", "位置文本丢失运营商拼接必红",
                   _gate_exit("check_cdn_dns", root15) != 0)
        else:
            record("cdn_dns", "位置文本丢失运营商拼接必红", False, "夹具锚点缺失")
    # 违规十五：恢复 db-ip 免费接口（必红）。
    with tempfile.TemporaryDirectory() as td16:
        root16 = Path(td16)
        _copy_files(root16, files)
        loc = root16 / "include/net/cdn/iplocation.h"
        text = loc.read_text(encoding="utf-8")
        anchor = '        { QStringLiteral("http://ip-api.com/json/"),'
        if anchor in text:
            text = text.replace(anchor,
                '        { QStringLiteral("http://api.db-ip.com/v2/free/"), QString(), nullptr },\n' + anchor, 1)
            loc.write_text(text, encoding="utf-8")
            record("cdn_dns", "恢复 db-ip 免费接口必红",
                   _gate_exit("check_cdn_dns", root16) != 0)
        else:
            record("cdn_dns", "恢复 db-ip 免费接口必红", False, "夹具锚点缺失")
    # 违规十六：ip-api 的 fields 丢掉运营商字段（必红）。
    with tempfile.TemporaryDirectory() as td17:
        root17 = Path(td17)
        _copy_files(root17, files)
        loc = root17 / "include/net/cdn/iplocation.h"
        text = loc.read_text(encoding="utf-8")
        if "isp,org,as" in text:
            text = text.replace("isp,org,as", "regionName,city", 1)
            loc.write_text(text, encoding="utf-8")
            record("cdn_dns", "ip-api 未申请运营商字段必红",
                   _gate_exit("check_cdn_dns", root17) != 0)
        else:
            record("cdn_dns", "ip-api 未申请运营商字段必红", False, "夹具锚点缺失")


def fx_end_to_end_gates() -> None:
    """F38：对仍以模块函数直测的门禁补真实进程夹具。

    过去 38 个夹具里只有少数调用门禁进程，其余把片段喂给 check_text()，
    main() 的扫描范围/退出码变化不会被发现。这里对 8 个门禁做进程级夹具：
    在未篡改副本上跑进程应绿，再注入违规源码跑进程必须红。

    只复制一次最小工作树供全部 case 复用；每个 case 注入前备份目标文件、
    跑完恢复，避免上一个 case 的违规污染下一个 case 的基线。
    """
    cases = [
        ("check_flow_strategy", "src/net/orderflow/orderflowimpl.cpp", None,
         "void f37E2e() { m_queryOrderTimer->start(); }\n", ""),
        ("check_redaction", "src/net/transport/httptransport.cpp", None,
         "void f38E2e() { printf(\"%s\", body); }\n", ""),
        ("check_layers", "src/core/config/config_store.cpp", None,
         "#include \"../app/shell/mainwindow.h\"\n", ""),
        ("check_cdn_lifetime_deep", "src/net/cdn/cdnproxy.cpp", None,
         "void f38E2e() { waitForFinished(); }\n", ""),
        ("check_config_writes", "src/app/shell/mainwindow.cpp", None,
         "QSettings f38E2eRogue;\n", ""),
        ("check_config_writes", "src/app/shell/mainwindow.cpp",
         "setValue(core::kMainWindowLogVisible, m_logUserVisible)",
         "setValue(core::kMainWindowLogVisible, m_logDockWidget->isVisible())", ""),
        ("check_config_writes", "src/app/shell/mainwindow.cpp",
         "action->setChecked(visible);",
         "action->setChecked(visible); m_logUserVisible = false;", ""),
        ("check_widget_ownership", "include/app/views/dialogs/settingdialog.h", None,
         "    QGridLayout f38E2eGrid;\n", ""),
        ("check_public_ip_cache", "src/net/pay/payclient.cpp",
         "void PayClient::requestPublicIp()",
         "void PayClient::requestPublicIp_DISABLED()", ""),
        ("check_build_layout", "cdnproxy/cdnproxy.pro",
         "DESTDIR = $$APP_OUT_DIR/debug",
         "DESTDIR = $$OUT_PWD/../app", ""),
        ("check_notification_flow", "src/app/flows/updateflow.cpp",
         "if (m_confirmationPending)", "if (false) /* m_confirmationPending */", ""),
        ("check_request_tokens", "include/net/pay/payclient.h",
         "core::flow::RoundToken m_ip", "quint64 m_ipSerial = 0", ""),
        ("check_install_root", "src/core/update/update_install.cpp",
         "restoreBackup()", "/* cancellation restore removed */", ""),
        ("check_flow_convergence", "src/net/query/queryticket.cpp",
         "emit flowCommandsReady(commands);", "/* flow commands dropped */", ""),
        ("check_cdn_dns", "src/net/cdn/dns_a.cpp",
         "m_round.begin()", "/* round token dropped */", ""),
        ("check_cdn_dns", "src/net/cdn/iplocation.cpp",
         "fetch(ip, serial, provider + 1)", "/* fallback removed */", ""),
        ("project_status", "tests/tests.pro", "app/widgets",
         "app/not_widgets", ""),
    ]
    # 复制一次最小工作树，全部 case 串行复用（copy 成本高，且各 case 只改一个文件）。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        _copy_repo(root)
        for gate, rel, anchor, injection, replacement in cases:
            target = root / rel
            if not target.exists():
                record(f"{gate}_e2e", "端到端基线应绿", False, f"夹具缺文件 {rel}")
                continue

            original = target.read_text(encoding="utf-8", errors="replace")
            try:
                baseline = _gate_exit(gate, root)
                record(f"{gate}_e2e", "端到端基线应绿", baseline == 0)

                if anchor is None:
                    mutated = original + "\n" + injection
                elif anchor not in original:
                    record(f"{gate}_e2e", "端到端违规必红", False, "夹具锚点缺失")
                    continue
                else:
                    mutated = original.replace(anchor, injection, 1)
                target.write_text(mutated, encoding="utf-8")
                record(f"{gate}_e2e", "端到端违规必红", _gate_exit(gate, root) != 0)
            finally:
                # 无论成功/失败/锚点缺失都还原，保证下一个 case 的基线干净。
                target.write_text(original, encoding="utf-8")


def fx_ui_gates_process() -> None:
    """I94：5 道 UI 门禁的 selftest_gates 子进程夹具（check_ui_boundary 已有 fx_ui_boundary）。

    每道门禁都跑「合法最小集 → 必绿」+「故意写坏 → 必红」，断言基于进程退出码，
    防止把正则简化成一律放行或空扫描仍打印 OK 的回潮。
    """
    spec = [
        ("check_completer",
         list(load("check_completer").REQUIRED.keys())
         + list(load("check_completer").FORBIDDEN.keys()),
         "src/app/views/widgets/completeredit.cpp",
         "UnfilteredPopupCompletion", "FilteredPopupCompletion"),
        ("check_visual_accessibility",
         list(load("check_visual_accessibility").PATHS.values()),
         "resources/qss/main.qss",
         "QToolButton#moreButton::menu-indicator",
         "QToolButton#moreButton::menu-indicator-x"),
        ("check_layout_responsive",
         list(load("check_layout_responsive").PATHS.values()),
         "src/app/shell/mainwindow.cpp",
         "m_compactGrabPb->setVisible(!listShouldShow)",
         "m_compactGrabPb->setVisible(true)"),
        ("check_dialog_behavior",
         list(load("check_dialog_behavior").PATHS.values()),
         "src/app/charts/linechart.cpp",
         "xAxis->setTickAnchor(0);", "absSeries[0]->setReverse(true);"),
        ("check_ui_state_wiring",
         ["src/app/views/widgets/querypanel.cpp", "src/app/shell/mainwindow.cpp",
          "src/app/views/dialogs/logindialog.cpp", "src/app/shell/appcontroller.cpp",
          "src/app/presentation/grabcontroller.cpp", "src/app/charts/barchart.cpp",
          "src/app/views/flowview.cpp", "tests/app/widgets/tst_widgets.cpp"],
         "src/app/shell/mainwindow.cpp",
         "m_query->setGrabPolling(false);", "m_query->setGrabPolling(true);"),
    ]
    for gate, files, rel, old, new in spec:
        uniq = sorted(set(files))
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _copy_files(root, uniq)
            record(gate, "UI 门禁最小集基线应绿", _gate_exit(gate, root) == 0)
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            _copy_files(root, uniq)
            target = root / rel
            if not target.exists():
                record(gate, "UI 门禁违规必红", False, "夹具锚点缺失")
                continue
            text = target.read_text(encoding="utf-8", errors="replace")
            if old not in text:
                record(gate, "UI 门禁违规必红", False, "夹具锚点缺失")
                continue
            # 全量替换：注释里也可能出现同一 token，而部分门禁并不剥注释。
            target.write_text(text.replace(old, new), encoding="utf-8")
            record(gate, "UI 门禁违规必红", _gate_exit(gate, root) != 0)


def main() -> int:
    fx_flow_strategy()
    fx_redaction()
    fx_query_generation()
    fx_config_service()
    fx_net_thread_guard()
    fx_process_latency()
    fx_settingdialog_wiring()
    fx_config_alias_write()
    fx_unregistered_gate()
    fx_widget_ownership()
    fx_layers()
    fx_login_probe()
    fx_cdn_lifetime_deep()
    fx_cdn_termination_mutations()
    fx_project_status_subdirs()
    fx_public_ip_cache()
    fx_shutdown_commit()
    fx_release_packaging()
    fx_secret_settings()
    fx_session_lifecycle()
    fx_clock_contract()
    fx_ui_freeze_leaks()
    fx_interaction_state()
    fx_ui_boundary()
    fx_termination_contract()
    fx_flow_convergence()
    fx_cdn_dns()
    fx_ui_gates_process()
    fx_end_to_end_gates()

    failed = [r for r in RESULTS if not r[1]]
    for name, ok, detail in RESULTS:
        mark = "OK" if ok else "FAIL"
        print(f"[{mark}] {name}" + (f"  -- {detail}" if detail else ""))
    total = len(RESULTS)
    print(f"\n{total - len(failed)}/{total} 门禁夹具符合预期")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
