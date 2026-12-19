#!/usr/bin/env python3
"""A6/T4/T5 门禁：线程契约从注释提升为代码。

1. net 域提供唯一的 requireNetworkThread(context, entry, className, log) 实现，
   ProtocolClient/OrderFlowService/HttpTransport 全部委托它，不留复制版本；
   PayClient/QueryTicket/LoginClient/SupportClient/MidTrainQuery 都经它守卫命令入口；
2. 各门面的命令入口清单从 I*Service 契约的**所有非 const 纯虚声明**自动提取
   （不再只认 virtual void；返回 bool/QString 等命令同样纳入），函数体内必须调用
   requireNetworkThread；只碰原子量的观察/占位入口用 NET_THREAD_EXEMPT 显式豁免。
   MidTrainQuery 等非虚入口从其 public 区声明自动提取，不再硬编码 start/stop；
3. NetworkExecutor 的 beforePostHook 是构造期常量（无 setBeforePostHook/CAS），
   返回 bool 表达"投递前准备是否被拒绝"，供调度器记录诊断；
4. AppConfig::s_instance 是 std::atomic（不是裸指针）。

Run:  python scripts/check_net_thread_guard.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    return text


def func_body(text: str, header_re: str) -> str | None:
    m = re.search(header_re, text)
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


DECL_NAME_RE = re.compile(
    r"\b(?:virtual\s+)?(?:[A-Za-z_][\w:<>,*&\s]*?\s+)?([A-Za-z_]\w*)\s*\([^()]*(?:\([^()]*\)[^()]*)*\)"
    r"\s*(const\s*)?$",
    re.S,
)


def command_entries(iface_text: str) -> list[str]:
    """从契约接口抽取所有非 const 纯虚命令。

    F37：旧实现只认 `virtual void`，返回 bool/QString 的命令会被漏掉。现在按
    `= 0` 结尾识别纯虚声明，const 观察器与显式标记 NET_THREAD_EXEMPT 的原子
    探针排除；注释必须原样传入，否则豁免标记会被提前剥掉。
    """
    entries: list[str] = []
    for chunk in iface_text.split(";"):
        if "NET_THREAD_EXEMPT" in chunk:
            continue
        decl = strip_comments(chunk).strip()
        # R2-P2-06：不再硬性要求 "virtual" 字面量。C++ 派生接口里省略 virtual
        # 的纯虚声明仍是虚函数（基类已 virtual），旧门禁会漏掉这些命令入口。
        # 纯虚的可靠特征是 `= 0` 结尾，const 观察器在下面单独排除。
        if not re.search(r"=\s*0\s*$", decl):
            continue
        m = re.search(
            r"\b(?:virtual\s+)?(?:[A-Za-z_][\w:<>,*&\s]*?\s+)?([A-Za-z_]\w*)\s*\(",
            decl,
            re.S,
        )
        if m is None:
            continue
        name = m.group(1)
        # `const = 0` 是只读观察器，不是命令入口。
        if re.search(r"\bconst\s*=\s*0\s*$", decl):
            continue
        if name not in entries:
            entries.append(name)
    return entries


def public_command_entries(header_text: str, class_name: str) -> list[str]:
    """从非接口头的 public 区抽取非虚命令（F37）。

    构造函数/析构函数、using、带函数体的内联 getter 以及 const 观察器排除。
    这样 MidTrainQuery::start/stop 这类非虚入口新增时会自动纳入门禁。
    """
    block = re.search(
        r"\bpublic\s*:([\s\S]*?)(?=\b(?:private|protected|signals)\s*:|$)", header_text
    )
    if block is None:
        return []
    entries: list[str] = []
    for chunk in block.group(1).split(";"):
        decl = strip_comments(chunk).strip()
        if not decl or decl.startswith("~") or "using" in decl or "typedef" in decl:
            continue
        if "{" in decl or "}" in decl:
            continue
        m = DECL_NAME_RE.search(decl)
        if m is None or m.group(1) == class_name:
            continue
        if m.group(2):
            continue
        name = m.group(1)
        if name not in entries:
            entries.append(name)
    return entries


def selftest() -> bool:
    """R2-P2-06：自检纯虚入口提取对省略 virtual 的声明同样生效。"""
    probe = (
        "class IFace {\n"
        "public:\n"
        "    virtual void withVirtual() = 0;\n"
        "    void withoutVirtual() = 0;\n"       # 派生接口省略 virtual，仍是纯虚
        "    virtual int observer() const = 0;\n"  # const 观察器，不是命令
        "    virtual void concrete() {}\n"          # 有函数体，非纯虚
        "};\n"
    )
    entries = command_entries(probe)
    return ("withVirtual" in entries and "withoutVirtual" in entries
            and "observer" not in entries and "concrete" not in entries)


def main() -> int:
    if not selftest():
        print("SELFTEST FAILED: command_entries missed pure-virtual entries")
        return 1
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    base = strip_comments((root / "include/net/common/protocolclient.h").read_text(encoding="utf-8"))
    transport_h = strip_comments((root / "include/net/transport/httptransport.h").read_text(encoding="utf-8"))
    transport_cpp = strip_comments((root / "src/net/transport/httptransport.cpp").read_text(encoding="utf-8"))
    exec_h = strip_comments((root / "include/net/transport/networkexecutor.h").read_text(encoding="utf-8"))
    exec_cpp = strip_comments((root / "src/net/transport/networkexecutor.cpp").read_text(encoding="utf-8"))
    app_h = strip_comments((root / "include/core/config/appconfig.h").read_text(encoding="utf-8"))
    login = strip_comments((root / "src/net/login/loginclient.cpp").read_text(encoding="utf-8"))
    support_misc = strip_comments((root / "src/net/support/supportclient_misc.cpp").read_text(encoding="utf-8"))
    support_update = strip_comments((root / "src/net/support/supportclient_update.cpp").read_text(encoding="utf-8"))
    pay = strip_comments((root / "src/net/pay/payclient.cpp").read_text(encoding="utf-8"))
    query = strip_comments((root / "src/net/query/queryticket.cpp").read_text(encoding="utf-8"))
    mid = strip_comments((root / "src/net/query/midstation.cpp").read_text(encoding="utf-8"))
    mid_h_raw = (root / "include/net/query/midstation.h").read_text(encoding="utf-8")
    mid_h = strip_comments(mid_h_raw)
    of_cpp = strip_comments((root / "src/net/orderflow/orderflowimpl.cpp").read_text(encoding="utf-8"))
    of_h = strip_comments((root / "include/net/orderflow/orderflowimpl.h").read_text(encoding="utf-8"))

    problems: list[str] = []

    # 1. 基类统一守卫 + 各派生类委托。
    if "inline bool requireNetworkThread(const QObject *context" not in base:
        problems.append("protocolclient.h: 缺少唯一的 net::requireNetworkThread 共享实现")
    if "net::requireNetworkThread(context, entry, className, logBus())" not in base:
        problems.append("protocolclient.h: ProtocolClient 须委托共享守卫，不得复制实现")
    for name, src in (("PayClient", pay), ("QueryTicket", query),
                      ("LoginClient", login), ("SupportClient", support_misc + support_update),
                      ("MidTrainQuery", mid)):
        if "ProtocolClient::requireNetworkThread(this, entry" not in src and \
           f'requireNetworkThread(this, entry, "{name}")' not in src:
            problems.append(f"{name}: 未委托 ProtocolClient 统一守卫")
    if "requireNetworkThread" not in mid_h:
        problems.append("midstation.h: MidTrainQuery 缺少 requireNetworkThread 声明")

    # 2. 各门面的命令入口守卫。
    # P2-E3/F37：入口清单全部从契约接口的非 const 纯虚声明自动提取（不再硬编码名单）——
    # 新增命令入口却忘加守卫时门禁自动覆盖；const 查询、原子占位/观察器不是命令，
    # 不纳入名单。Login/Support/Pay/Query 均为 ProtocolClient 门面，
    # OrderFlowService 见 2b（自带守卫）。
    def check_contract_entries(label: str, iface_path: str, impl_sources: list[tuple[str, str]]) -> None:
        # 传原文：NET_THREAD_EXEMPT 标记在注释里，先 strip 就看不见了。
        iface_text = (root / iface_path).read_text(encoding="utf-8")
        for entry in command_entries(iface_text):
            found = False
            for src_label, src in impl_sources:
                body = func_body(src, rf"void {label}::{entry}\(")
                if body is None:
                    continue
                found = True
                if "requireNetworkThread" not in body:
                    problems.append(f"{src_label}: {entry}() 缺少 requireNetworkThread 守卫")
                break
            if not found:
                problems.append(f"{label}: 找不到接口入口 {entry}()")

    check_contract_entries(
        "LoginClient", "include/net/contracts/iloginservice.h",
        [("loginclient.cpp", login)])
    check_contract_entries(
        "SupportClient", "include/net/contracts/isupportservice.h",
        [("supportclient_misc.cpp", support_misc),
         ("supportclient_update.cpp", support_update)])
    check_contract_entries(
        "PayClient", "include/net/contracts/ipayservice.h",
        [("payclient.cpp", pay)])
    check_contract_entries(
        "QueryTicket", "include/net/contracts/iqueryservice.h",
        [("queryticket.cpp", query)])
    # F37：非虚命令入口从头文件 public 区自动提取；新增 start/stop 同类入口
    # 时不再依赖这里的硬编码名单。
    for entry in public_command_entries(mid_h_raw, "MidTrainQuery"):
        body = func_body(mid, rf"void MidTrainQuery::{entry}\(")
        if body is None:
            problems.append(f"midstation.cpp: 找不到非虚命令入口 {entry}()")
        elif "requireNetworkThread" not in body:
            problems.append(f"midstation.cpp: MidTrainQuery::{entry}() 缺少守卫")
    if not public_command_entries(mid_h_raw, "MidTrainQuery"):
        problems.append("midstation.h: 未提取到 MidTrainQuery 的非虚命令入口（检查解析规则）")

    # 2b. P2 补充项：OrderFlowService 门面不是 ProtocolClient 子类，但同样只在
    # 网络线程改状态机。检查其自带 requireNetworkThread 守卫 + 各命令入口调用。
    # 入口清单从接口头 IOrderFlowService 的 virtual 声明自动提取（不硬编码名单），
    # 只取会改状态的 void 命令（排除 const 状态查询）。
    if "bool requireNetworkThread(const char *entry) const" not in of_h:
        problems.append("orderflowimpl.h: 缺少 OrderFlowService 运行时线程守卫")
    if "net::requireNetworkThread(this, entry, \"OrderFlowService\", m_log)" not in of_h:
        problems.append("orderflowimpl.h: 守卫须委托共享实现，不得复制比较/断言/日志")
    iface = strip_comments((root / "include/net/contracts/iorderflowservice.h").read_text(encoding="utf-8"))
    command_names = command_entries(iface)
    for name in command_names:
        body = func_body(of_cpp, rf"void OrderFlowService::{name}\(")
        if body is None:
            problems.append(f"orderflowimpl.cpp: 找不到门面入口 {name}()")
        elif "requireNetworkThread" not in body:
            problems.append(f"orderflowimpl.cpp: {name}() 缺少 requireNetworkThread 守卫")

    # 2c. A4：HttpTransport::send 是请求进入 QNAM 的唯一咽喉，必须有统一闸口。
    if "bool requireNetworkThread(const char *entry) const" not in transport_h:
        problems.append("httptransport.h: 缺少线程守卫声明")
    if "QObject m_threadAnchor" not in transport_h:
        problems.append("httptransport.h: 非 QObject 传输层需要线程锚点")
    send_body = func_body(transport_cpp, r"QNetworkReply \*HttpTransport::send\(")
    if send_body is None:
        problems.append("httptransport.cpp: 找不到 send() 实现")
    elif "requireNetworkThread(\"send\")" not in send_body:
        problems.append("httptransport.cpp: send() 缺少统一线程闸口")
    if "net::requireNetworkThread(&m_threadAnchor, entry, \"HttpTransport\", logBus())" not in transport_cpp:
        problems.append("httptransport.cpp: 传输层守卫须委托共享实现")

    # 3. hook 构造期常量。
    if "setBeforePostHook" in exec_h or "m_hookConfigured" in exec_h:
        problems.append("networkexecutor.h: 仍存在 setBeforePostHook / m_hookConfigured CAS")
    if "beforePostHook" not in exec_h or not re.search(
            r"const std::function<bool\(\)> m_beforePostHook", exec_h):
        problems.append("networkexecutor.h: beforePostHook 须为构造期 const bool() 成员")
    if "非界面线程投递且无投递前钩子" not in exec_cpp:
        problems.append("networkexecutor.cpp: 非 GUI 线程无 hook 时须显式记录日志")

    # 4. 原子单例。
    if "std::atomic<AppConfig *> s_instance" not in app_h:
        problems.append("appconfig.h: s_instance 须为 std::atomic<AppConfig *>")

    if problems:
        print("NET_THREAD_GUARD VIOLATIONS:")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 统一线程守卫 + 构造期 hook + 原子单例契约成立")
    return 0


if __name__ == "__main__":
    sys.exit(main())
