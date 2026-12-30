#!/usr/bin/env python3
"""禁止生产代码绕过 ConfigStore 直接写 ConfigData 模型。

H6 之后 ConfigStore::setValue() 是约定的唯一写入口，但"约定"挡不住
`UserConfig &uc = cfg->getUserConfig(); uc.staFromCode = ...` 这类直写：
模型被改了、磁盘和快照的时机却由调用方自己负责。本门禁把这件事变成机器
可检的违规：

  * src/core/config/ 与 src/core/session/ 是模型与绑定表的所在地，唯一允许直接写字段的地方；
  * tests/ 可以构造用于断言的 ConfigData 夹具，不参与扫描；
  * 其余生产代码必须走 ConfigStore::setValue()，真正没有配置键的运行期
    派生量走 ConfigData 上的显式方法（如 setStationCodes()）。

检测三类写法：
  1. 非 const 的 ConfigData 子结构引用/参数（拿到它就能随意写）；
  2. 经 getUserConfig()/getUserLoginInfo()/getGrabTicketSetting() 的写入；
  3. 经公开成员 userConfig/grabSetting/... 的写入。

Run:  python scripts/check_config_writes.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path

STRUCTS = (
    "UserConfig", "UserLoginInfo", "GrabTicketSetting",
    "GeneralSetting", "CandidateSetting", "NotifySetting", "PaySetting",
)
GETTERS = ("getUserConfig", "getUserLoginInfo", "getGrabTicketSetting")
MEMBERS = (
    "userConfig", "loginInfo", "grabSetting",
    "generalSetting", "candidateSetting", "notifySetting", "paySetting",
)

# 写操作：赋值（排除 ==/!=/<=/>=）与常见容器变更方法。
WRITE = r"(?:(?<![=!<>])=\s*(?!=)|\.(?:swap|append|clear|insert|remove|push_back|prepend|replace)\s*\()"

RE_REF = re.compile(
    r"\b(?:" + "|".join(STRUCTS) + r")\s*&\s*[A-Za-z_]\w*"
)
RE_GETTER_WRITE = re.compile(
    r"\b(?:" + "|".join(GETTERS) + r")\s*\(\s*\)\s*\.\s*[A-Za-z_]\w*.*?" + WRITE
)
RE_MEMBER_WRITE = re.compile(
    r"(?:->|\.)\s*(?:" + "|".join(MEMBERS) + r")\s*\.\s*[A-Za-z_]\w*.*?" + WRITE
)
# 站点三字码是运行期派生量，生产代码只允许经 setStationCodes() 修改。
RE_DERIVED_WRITE = re.compile(
    r"\.\s*(?:staFromCode|staToCode)\s*" + WRITE
)


def strip_code(text: str) -> str:
    """去掉注释与字符串/字符字面量，保留换行以维持行号。"""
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


# 网络线程只能读 AppConfig::snapshot() 发布的不可变快照；data() 返回的是
# 界面线程独占的活对象，跨线程读就是数据竞争。data() 已有 qFatal 运行时护栏，
# 这条门禁把"网络层不得调用 data()"变成编译前的静态检查。
RE_LIVE_CONFIG = re.compile(r"AppConfig::(?:instance\(\)\s*\.\s*data\s*\(|data\s*\()")


def check_net_live_config(text: str) -> list[int]:
    return [lineno for lineno, line in enumerate(strip_code(text).splitlines(), 1)
            if RE_LIVE_CONFIG.search(line)]


# P2-E4：拿到 ConfigData 子结构的非 const 别名后写其字段，例如
#   auto &uc = (*m_config).userConfig; uc.tourDate = d;
# 这两行单独看都合法（第一行 RHS 没有 getter() 写入，第二行没有成员前缀），
# 必须跨行把别名绑定到模型成员，再检出经别名的写入。
RE_ALIAS_DECL = re.compile(
    r"\bauto\s*&\s*([A-Za-z_]\w*)\s*=\s*([^;]+);"
)
RE_ALIAS_SOURCE = re.compile(
    r"(?:" + "|".join(GETTERS) + r"\s*\(\s*\)|(?:\.|->)\s*(?:" + "|".join(MEMBERS) + r"))"
)


def check_alias_writes(text: str) -> list[tuple[int, str, str]]:
    """跨行跟踪 auto& 别名：绑定到配置子结构后写字段即为违规。"""
    code = strip_code(text)
    findings: list[tuple[int, str, str]] = []
    aliases: dict[str, int] = {}
    for lineno, line in enumerate(code.splitlines(), 1):
        for decl in RE_ALIAS_DECL.finditer(line):
            name, source = decl.group(1), decl.group(2)
            if RE_ALIAS_SOURCE.search(source):
                aliases[name] = lineno
        if not aliases:
            continue
        for name in aliases:
            # 别名字段赋值 / 容器变更，排除比较运算。
            for m in re.finditer(
                r"\b" + re.escape(name) + r"\s*\.\s*[A-Za-z_]\w*\s*(?:(?<![=!<>])=\s*(?!=)|\.(?:swap|append|clear|insert|remove|push_back|prepend|replace)\s*\()",
                line,
            ):
                findings.append((lineno, "write through config struct alias", line.strip()))
                break
    return findings


def check_text(text: str) -> list[tuple[int, str, str]]:
    findings: list[tuple[int, str, str]] = []
    findings.extend(check_alias_writes(text))
    for lineno, line in enumerate(strip_code(text).splitlines(), 1):
        mutable_ref = any(
            not re.search(r"\bconst\s*$", line[:m.start()])
            for m in RE_REF.finditer(line)
        )
        if mutable_ref:
            findings.append((lineno, "non-const config struct reference", line.strip()))
            continue
        if RE_GETTER_WRITE.search(line):
            findings.append((lineno, "write through config getter", line.strip()))
            continue
        if RE_MEMBER_WRITE.search(line):
            findings.append((lineno, "write through public config member", line.strip()))
            continue
        if RE_DERIVED_WRITE.search(line):
            findings.append((lineno, "write to derived station code", line.strip()))
    return findings


def selftest() -> bool:
    bad = [
        "UserConfig &uc = cfg->getUserConfig();",
        "cfg->getUserConfig().staFromCode = code;",
        "(*m_config).grabSetting.frozenSeconds = 4;",
        "uc.staToCode.swap(uc.staFromCode);",
        # P2-E4：别名写入（单独两行，旧门禁都漏）。
        "auto &uc = (*m_config).userConfig;\nuc.tourDate = d;",
        "auto &gs = cfg->getGrabTicketSetting();\ngs.frozenSeconds = 4;",
    ]
    good = [
        "const UserConfig &uc = cfg->getUserConfig();",
        "cfg->setStationCodes(from, to);",
        "store.setValue(kGrabSettingFrozenSeconds, 4);",
        "if (uc.staFromCode.isEmpty()) { return; }",
        "// cfg->getUserConfig().staFromCode = legacy;",
        # 别名来自非配置结构：合法。
        "auto &list = someVector;\nlist.push_back(x);",
    ]
    ok = True
    for snippet in bad:
        if not check_text(snippet):
            print(f"SELFTEST: missed violation: {snippet}")
            ok = False
    for snippet in good:
        if check_text(snippet):
            print(f"SELFTEST: false positive: {snippet}")
            ok = False
    net_bad = [
        "const ConfigData &cfg = AppConfig::instance().data();",
        "auto cfg = AppConfig::data();",
    ]
    net_good = [
        "const auto cfg = AppConfig::instance().snapshot();",
        "// 不要用 AppConfig::data()，那是界面活对象",
    ]
    for snippet in net_bad:
        if not check_net_live_config(snippet):
            print(f"SELFTEST: missed live config read: {snippet}")
            ok = False
    for snippet in net_good:
        if check_net_live_config(snippet):
            print(f"SELFTEST: false positive on snapshot: {snippet}")
            ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    violations: list[tuple[str, int, str, str]] = []
    scanned = 0
    for base in ("src", "include"):
        for path in sorted((root / base).rglob("*")):
            if path.suffix not in (".cpp", ".h", ".hpp"):
                continue
            rel = path.relative_to(root).as_posix()
            if rel.startswith(("src/core/config/", "src/core/session/",
                               "include/core/config/", "include/core/session/")):
                continue  # 模型与绑定表本身
            scanned += 1
            text = path.read_text(encoding="utf-8", errors="replace")
            for lineno, kind, line in check_text(text):
                violations.append((rel, lineno, kind, line))
            if rel.startswith(("src/net/", "include/net/")):
                for lineno in check_net_live_config(text):
                    violations.append((rel, lineno, "net layer read live config via data()",
                                       "use AppConfig::snapshot() instead"))

    # A6：GUI 线程断言不得让无 QCoreApplication 的辅助线程绕过；
    # 抑制写入诊断必须进程级可见（原来 thread_local 只在写入线程可见）。
    app_cpp_raw = (root / "src/core/config/appconfig.cpp").read_text(encoding="utf-8")
    app_cpp = strip_code(app_cpp_raw)
    if "app == nullptr ||" in app_cpp:
        violations.append(("src/core/config/appconfig.cpp", 0,
                           "onGuiThread: 无 QCoreApplication 时任意线程都算 GUI",
                           "must pin the first calling thread instead"))
    # F30：UI 状态键也必须注册。主窗口/设置对话框不再各自构造 QSettings，
    # 全部经 ConfigService + config_keys.h 常量读写；这里把边界固定下来。
    ui_keys = {
        "src/app/shell/mainwindow.cpp": (
            "kMainWindowGeometry", "kMainWindowSplitter", "kMainWindowDetailColumns",
            "kMainWindowTableHeader", "kMainWindowLogVisible", "kMainWindowListVisible",
            "kMainWindowAutoRefresh", "kMainWindowAutoRefreshSeconds",
        ),
        "src/app/views/dialogs/settingdialog.cpp": (
            "kSettingsDialogGeometry", "kSettingsDialogTabIndex",
        ),
    }
    for rel, keys in ui_keys.items():
        ui_path = root / rel
        if not ui_path.exists():
            continue
        ui_code = strip_code(ui_path.read_text(encoding="utf-8", errors="replace"))
        if re.search(r"\bQSettings\b", ui_code):
            violations.append((rel, 0, "F30: UI 状态不得直连 QSettings",
                               "use ConfigService + registered k* key"))
        for key in keys:
            if key not in ui_code:
                violations.append((rel, 0, f"F30: 缺少注册键 {key} 的使用",
                                   "UI 状态键必须来自 config_keys.h"))

    # 运行日志显隐：落盘的是用户偏好，不是 dock 的瞬时 isVisible()。
    # 支付结局与"查看日志"链接会把 dock 临时展开；若存瞬时状态，用户主动
    # 关掉日志的偏好会在那次会话退出时被覆盖成"开启"。
    mw_rel = "src/app/shell/mainwindow.cpp"
    mw_path = root / mw_rel
    if mw_path.exists() and "kMainWindowLogVisible" in mw_path.read_text(encoding="utf-8"):
        mw_code = strip_code(mw_path.read_text(encoding="utf-8"))
        mw_h = root / "include/app/shell/mainwindow.h"
        if not mw_h.exists() or "m_logUserVisible" not in strip_code(
                mw_h.read_text(encoding="utf-8")):
            violations.append(("include/app/shell/mainwindow.h", 0,
                               "日志显隐须有独立的 m_logUserVisible 偏好成员",
                               "track user preference separately from isVisible()"))
        if "setValue(core::kMainWindowLogVisible, m_logUserVisible)" not in mw_code:
            violations.append((mw_rel, 0,
                               "kMainWindowLogVisible 必须写 m_logUserVisible",
                               "do not persist transient QDockWidget::isVisible()"))
        # 偏好只能由显式用户动作改写：visibilityChanged 回调只同步菜单勾选，
        # 不得写 m_logUserVisible（最小化主窗口、拖动/拆装 dock 都会发
        # visibilityChanged(false)，但都不是用户关闭意图）。
        vis_pos = mw_code.find("&QDockWidget::visibilityChanged")
        if vis_pos >= 0:
            vis_block = mw_code[vis_pos:vis_pos + 600]
            end = vis_block.find("});")
            if end >= 0:
                vis_block = vis_block[:end]
            if "m_logUserVisible" in vis_block:
                violations.append((mw_rel, 0,
                                   "visibilityChanged 不得反推 m_logUserVisible 偏好",
                                   "transient hide (minimize/dock drag) is not user intent"))
        for token, desc in (("QEvent::Close", "标题栏 X / 浮动窗显式关闭"),
                            ("toggleViewAction()", "dock 右键显隐切换")):
            if token not in mw_code:
                violations.append((mw_rel, 0,
                                   f"日志偏好缺少显式用户入口接线：{desc}",
                                   "preference may only change on explicit user actions"))

    # R2-P2-11：锚点可用 QThread* 裸指针，或更安全的 Qt::HANDLE 线程 id（值语义，
    # 线程退出后不悬空）。两者都满足"单一无 app 界面线程锚点"的语义。
    has_anchor = ("static QThread *const noAppGuiThread" in app_cpp or
                  "static const Qt::HANDLE noAppGuiThreadId" in app_cpp)
    if not has_anchor:
        violations.append(("src/core/config/appconfig.cpp", 0,
                           "onGuiThread: 缺少无 app 场景的界面线程锚点",
                           "A6 requires a single noAppGuiThread"))
    store_cpp = (root / "src/core/config/config_store.cpp").read_text(encoding="utf-8")
    if "thread_local QList<ConfigStore::SuppressedWrite>" in store_cpp:
        violations.append(("src/core/config/config_store.cpp", 0,
                           "takeSuppressedWrites: thread_local 诊断列表跨线程不可见",
                           "use process-wide list guarded by gStateMutex"))
    take = re.search(r"QList<ConfigStore::SuppressedWrite> ConfigStore::takeSuppressedWrites\(\)"
                     r"\s*\{([\s\S]{0,300}?)\n\}", store_cpp)
    if take is None or "QMutexLocker locker(&gStateMutex)" not in take.group(1):
        violations.append(("src/core/config/config_store.cpp", 0,
                           "takeSuppressedWrites: 读取未加 gStateMutex",
                           "guard the process-wide list"))

    if violations:
        print(f"CONFIG WRITE VIOLATIONS ({len(violations)}) across {scanned} files\n")
        for rel, lineno, kind, line in violations:
            print(f"  {rel}:{lineno}  {kind}")
            print(f"      {line}")
        print("\nUse ConfigStore::setValue() or an explicit ConfigData runtime setter.")
        return 1

    if scanned == 0:
        print("FAIL: 扫描范围为空（root 下无 src/ 或 include/ 源文件）")
        return 1
    print(f"OK: {scanned} files keep config writes behind ConfigStore")
    return 0


if __name__ == "__main__":
    sys.exit(main())
