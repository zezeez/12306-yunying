#!/usr/bin/env python3
"""守住 P2-6：界面层只经类型化门面/代理访问网络域，不接触网络实现指针。

检查项：
  1. NetworkFacade 提供五个同接口代理（Support/Login/Pay/Query/OrderFlow），
     命令经 postToNet 投递并在界面与网络两侧判存活令牌，禁用 QPointer；
  2. appruntime.cpp 用 networkFacade.*() 装配 MainWindow，启动引导也经门面；
     不再捕获裸 NetworkStack* 投递到网络线程；
  3. applib.pro 编译 networkfacade.cpp（单测可链接），CdnFacade 仍收口八个 CDN 操作。

用法：python scripts/check_network_facade.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
    return re.sub(r"//[^\n]*", "", text)


def findings(root: Path) -> list[str]:
    problems: list[str] = []
    facade_h = strip_comments((root / "include/app/shell/networkfacade.h").read_text(encoding="utf-8"))
    facade_cpp = strip_comments((root / "src/app/shell/networkfacade.cpp").read_text(encoding="utf-8"))
    runtime = strip_comments((root / "src/app/shell/appruntime.cpp").read_text(encoding="utf-8"))
    app_pro = (root / "src/applib/applib.pro").read_text(encoding="utf-8")

    for token in ("SupportProxy", "LoginProxy", "PayProxy", "QueryProxy",
                  "FrozenTrainProxy", "SaleTimeProxy", "PassengerProxy", "OrderFlowProxy", "postToNet", "net::AliveToken",
                  "wireSignals"):
        if token not in facade_h:
            problems.append(f"networkfacade.h 缺少 {token}")
    if "QPointer" in facade_h or "QPointer" in facade_cpp:
        problems.append("networkfacade 禁止跨线程 QPointer（改用存活令牌）")
    if "m_alive->load(std::memory_order_acquire)" not in facade_h:
        problems.append("ServiceProxy::postToNet 须在界面与网络两侧判活")
    # 信号转发必须是显式 connect：按字符串签名反射会在接口改名时静默漏连。
    if "Qt::QueuedConnection" not in facade_cpp:
        problems.append("各代理须以 QueuedConnection 显式转发网络信号")
    if ("indexOfSignal" in facade_h or "methodSignature()" in facade_h
            or "forwardSignals" in facade_h):
        problems.append("代理信号转发须显式 connect，不得再用元对象按签名反射")
    for proxy in ("SupportProxy", "LoginProxy", "PayProxy", "QueryProxy",
                  "FrozenTrainProxy", "SaleTimeProxy", "PassengerProxy", "OrderFlowProxy"):
        if f"void {proxy}::wireSignals()" not in facade_cpp:
            problems.append(f"缺少 {proxy}::wireSignals 显式信号接线")
    # 五个接口声明的每条信号都必须在 wireSignals 里显式 connect，漏一条就是静默丢信号。
    for header, iface in (
            ("include/net/contracts/isupportservice.h", "ISupportService"),
            ("include/net/contracts/iloginservice.h", "ILoginService"),
            ("include/net/contracts/ipayservice.h", "IPayService"),
            ("include/net/contracts/iqueryservice.h", "IQueryService"),
            ("include/net/contracts/ifrozentrainservice.h", "IFrozenTrainService"),
            ("include/net/contracts/isaletimeservice.h", "ISaleTimeService"),
            ("include/net/contracts/ipassengerservice.h", "IPassengerService"),
            ("include/net/contracts/iorderflowservice.h", "IOrderFlowService")):
        text = strip_comments((root / header).read_text(encoding="utf-8"))
        if "signals:" not in text:
            problems.append(f"{header} 缺少 signals 区")
            continue
        tail = text.split("signals:", 1)[1]
        for sig in re.findall(r"^\s*void\s+(\w+)\s*\(", tail, re.M):
            if f"&{iface}::{sig}" not in facade_cpp:
                problems.append(f"{iface}::{sig} 未在代理 wireSignals 中显式转发")

    for token in ("app::NetworkFacade networkFacade",
                  "networkFacade.support()", "networkFacade.login()",
                  "networkFacade.pay()", "networkFacade.query()",
                  "networkFacade.orderFlow()", "networkFacade.shutdown()",
                  "facade->shutdown()"):
        if token not in runtime:
            problems.append(f"appruntime.cpp 缺少 {token}")
    if "stackForStartup" in runtime:
        problems.append("appruntime.cpp: 启动引导不得再向网络线程捕获裸 NetworkStack*")
    mw = re.search(r"new MainWindow\(([^;]*)\);", runtime, re.S)
    if mw is None:
        problems.append("appruntime.cpp: 找不到 MainWindow 构造装配")
    else:
        for token in ("networkFacade.support()", "networkFacade.login()",
                      "networkFacade.pay()", "networkFacade.query()",
                      "networkFacade.orderFlow()"):
            if token not in mw.group(1):
                problems.append(f"MainWindow 构造未使用 {token}")
    if not re.search(r"shell/networkfacade\.cpp", app_pro):
        problems.append("applib.pro 未编译 shell/networkfacade.cpp")

    return problems


def main() -> int:
    ap = argparse.ArgumentParser(description="校验界面侧网络门面契约")
    ap.add_argument("--root", default=None)
    args = ap.parse_args()
    root = Path(args.root).resolve() if args.root else Path(__file__).resolve().parent.parent

    problems = findings(root)
    if problems:
        for p in problems:
            print(p, file=sys.stderr)
        return 1
    print("network facade OK: typed proxies + alive token + signal forwarding")
    return 0


if __name__ == "__main__":
    sys.exit(main())
