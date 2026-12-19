#!/usr/bin/env python3
"""守住 CDN DNS A/AAAA 地址回填契约（启动完成 / CDN 由关到开各解析一次）。

检查项：
  1. dns_a.h 提供 12 台公共 DNS 清单、kyfw.12306.cn 查询目标、纯函数
     buildAQuery/buildAaaaQuery/parseARecords/parseAddressRecords 与可注入
     Querier 的 DnsResolver；
  2. dns_a.cpp 在 NET_CDN_DNS_IPV6 宏下解析 A(1) 与 AAAA(28)，默认只收 A；
     做边界校验（skipName 限跳 / RDLENGTH 4 与 16 字节校验 / 事务号匹配），
     用 RoundToken 代次过滤迟到回包；
  3. CdnSettingsPage 追加去重（只填编辑框+配置，不触发 cdnConfigChanged）；
  4. 两个触发点：启动完成（main.cpp 双 timer 后，仅 CDN 开启）与 CDN 从关到开
     （cdnEnabledFromOff 信号链）；
  5. tst_cdn 含解析边界与汇总去重的运行时用例。

用法：python scripts/check_cdn_dns.py [--root DIR]
退出码 0 = 通过；1 = 违规。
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


def findings(root: Path) -> list[str]:
    problems: list[str] = []

    h = root / "include/net/cdn/dns_a.h"
    cpp = root / "src/net/cdn/dns_a.cpp"
    if not h.exists():
        problems.append("include/net/cdn/dns_a.h 不存在")
    if not cpp.exists():
        problems.append("src/net/cdn/dns_a.cpp 不存在")
    if problems:
        return problems

    header = strip_comments(h.read_text(encoding="utf-8"))
    impl = strip_comments(cpp.read_text(encoding="utf-8"))

    # 1. 查询目标与 12 台服务器清单
    if '"kyfw.12306.cn"' not in header:
        problems.append("dns_a.h 查询目标必须是 kyfw.12306.cn")
    for token in ("buildAQuery", "buildAaaaQuery", "parseARecords",
                  "parseAddressRecords", "class DnsResolver", "Querier",
                  "RoundToken", "dnsServers", "NET_CDN_DNS_IPV6",
                  "kCdnDnsQueriesPerServer"):
        if token not in header:
            problems.append(f"dns_a.h 缺少 {token}")
    if "kCdnDnsQueriesPerServer = 1" not in header:
        problems.append("dns_a.h 必须默认关闭 IPv6（每服务器 1 条查询）")
    # 服务器清单至少 12 个字面量地址
    server_block = header[header.find("dnsServers"):]
    server_block = server_block[:server_block.find("}")]
    ips = re.findall(r'QStringLiteral\("(\d+\.\d+\.\d+\.\d+)"\)', server_block)
    if len(ips) < 12:
        problems.append(f"dnsServers 清单不足 12 台（实际 {len(ips)}）")
    for must in ("8.8.8.8", "114.114.114.114", "223.6.6.6", "1.2.4.8", "210.2.4.8"):
        if must not in ips:
            problems.append(f"dnsServers 缺少历史地址 {must}")

    # 2. 解析边界与代次
    for token in ("skipName", "maxJumps", "readU16", "rdlength", "kMaxPacketBytes",
                  "m_round.begin()", "m_ids.contains"):
        if token not in impl:
            problems.append(f"dns_a.cpp 缺少边界/代次契约 {token}")
    for token in ("NET_CDN_DNS_IPV6", "kCdnDnsQueriesPerServer",
                  "kTypeAaaa", "type == kTypeAaaa", "rdlength == 16",
                  "parseAddressRecords(packet"):
        if token not in impl:
            problems.append(f"dns_a.cpp 缺少 A/AAAA 双栈契约 {token}")

    # netlib 必须编译 dns_a.cpp
    net_pro = (root / "src/net/netlib.pro").read_text(encoding="utf-8")
    if "cdn/dns_a.cpp" not in net_pro:
        problems.append("netlib.pro 未编译 cdn/dns_a.cpp")

    # 3. NetworkStack 暴露投递入口
    stack = (root / "src/net/networkstack.cpp").read_text(encoding="utf-8")
    for token in ("resolveCdnAddresses", "cancelCdnDnsResolve", "m_cdnDns"):
        if token not in stack:
            problems.append(f"networkstack.cpp 缺少 {token}")

    # 4. 追加去重：只改编辑框 + 显式写配置，不触发 cdnConfigChanged
    page = strip_comments((root / "src/app/views/dialogs/settings/cdnsettingspage.cpp")
                          .read_text(encoding="utf-8"))
    m = re.search(r"void CdnSettingsPage::appendDnsAddresses\([^)]*\)\s*\{([\s\S]*?)\n\}", page)
    if m is None:
        problems.append("cdnsettingspage.cpp 缺少 appendDnsAddresses 实现")
    else:
        body = m.group(1)
        if "seen.contains" not in body or "lines.append" not in body:
            problems.append("appendDnsAddresses 未做追加去重")
        if "QSignalBlocker" not in body:
            problems.append("appendDnsAddresses 必须用 QSignalBlocker 抑制 textChanged")
        if "cdnConfigChanged" in body:
            problems.append("appendDnsAddresses 不得触发 cdnConfigChanged（不能自动重启代理）")

    # 5. controller 的信号/代次/QPointer 保护
    ctrl_h = (root / "include/app/controllers/cdnsettingscontroller.h").read_text(encoding="utf-8")
    ctrl_cpp = strip_comments((root / "src/app/controllers/cdnsettingscontroller.cpp")
                              .read_text(encoding="utf-8"))
    for token in ("dnsAddressesReady", "requestDnsAddresses", "cancelDns", "DnsResolver"):
        if token not in ctrl_h:
            problems.append(f"cdnsettingscontroller.h 缺少 {token}")
    for token in ("QPointer<CdnSettingsController>", "m_dns.begin()",
                  "m_dns.isCurrent(serial)", "qApp"):
        if token not in ctrl_cpp:
            problems.append(f"cdnsettingscontroller.cpp 缺少跨线程/代次守卫 {token}")

    # 6. 两个触发点
    main_cpp = strip_comments((root / "src/app/main.cpp").read_text(encoding="utf-8"))
    if "requestCdnDnsResolve()" not in main_cpp:
        problems.append("main.cpp 启动完成处未触发 DNS 解析")
    if "kCdnProxyEnabled, false).toBool()" not in main_cpp:
        problems.append("main.cpp 启动 DNS 解析未按 CDN 开启状态判定")
    mw = (root / "src/app/shell/mainwindow.cpp").read_text(encoding="utf-8")
    if "cdnEnabledFromOff" not in mw:
        problems.append("MainWindow 未接 CDN 从关到开的 DNS 触发")
    page_h = (root / "include/app/views/dialogs/settings/cdnsettingspage.h").read_text(encoding="utf-8")
    if "cdnEnabledFromOff" not in page_h:
        problems.append("CdnSettingsPage 缺少 cdnEnabledFromOff 信号")

    # 7. 运行时用例
    test = (root / "tests/net/cdn/tst_cdn.cpp").read_text(encoding="utf-8")
    for case in ("dnsQueryEncodesNameAndType", "dnsParseARecordsAndBoundaries",
                 "dnsAaaaFormatCompressesZeroRun",
                 "dnsResolverAggregatesAndDeduplicates"):
        if case not in test:
            problems.append(f"tst_cdn.cpp 缺少 DNS 用例 {case}")
    return problems


def main() -> int:
    ap = argparse.ArgumentParser(description="检查 CDN DNS A/AAAA 地址回填契约")
    ap.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = ap.parse_args()
    problems = findings(Path(args.root).resolve())
    if problems:
        print("CDN_DNS VIOLATIONS:")
        for item in problems:
            print("  " + item)
        return 1
    print("OK: CDN DNS A/AAAA 地址查询/解析/回填/触发契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
