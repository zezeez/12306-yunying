#!/usr/bin/env python3
"""守住 CDN DNS / 节点下拉框 / IP 地理位置回填契约。

检查项：
  1. dns_a.h/.cpp：12 台公共 DNS、kyfw.12306.cn、A/AAAA（宏可选）解析边界与代次；
  2. iplocation.h/.cpp：db-ip 端点、JSON 位置解析、可注入 Fetcher、代次与超时；
  3. NetworkStack：DNS 与位置查询的网络线程入口/取消入口齐全；applyCdnConfig
     不得调用 clearConnectionCache（会中断在途登录请求，见 9.11 节）；
  4. CdnSettingsPage：DNS 与测试通过 IP 只进下拉框，编辑框不再接收自动结果；
     选中 IP 持久化到 kCdnProxySelectedIp，且真正投递给 cdnproxy；未带位置文字
     的条目（含 kCdnProxySelectedIp 恢复的首项）统一走 requestLocationsForPending；
  5. 信号链：页面 → SettingDialog → MainWindow → CdnSettingsController 双向打通；
     启动完成后触发一次恢复首项的位置补查；
  6. tst_cdn 含 DNS 与位置查询的运行时用例。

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


def function_body(text: str, header_re: str) -> str | None:
    m = re.search(header_re, text)
    if m is None:
        return None
    brace = text.find("{", m.end())
    if brace < 0:
        return None
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[brace + 1:i]
    return None


def findings(root: Path) -> list[str]:
    problems: list[str] = []

    # ---------- 1. DNS 解析器 ----------
    h = root / "include/net/cdn/dns_a.h"
    cpp = root / "src/net/cdn/dns_a.cpp"
    if not h.exists() or not cpp.exists():
        problems.append("dns_a.h / dns_a.cpp 不存在")
        return problems
    header = strip_comments(h.read_text(encoding="utf-8"))
    impl = strip_comments(cpp.read_text(encoding="utf-8"))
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
    server_block = header[header.find("dnsServers"):]
    server_block = server_block[:server_block.find("}")]
    ips = re.findall(r'QStringLiteral\("(\d+\.\d+\.\d+\.\d+)"\)', server_block)
    if len(ips) < 12:
        problems.append(f"dnsServers 清单不足 12 台（实际 {len(ips)}）")
    if len(set(ips)) != len(ips):
        problems.append("dnsServers 清单存在重复地址（同一台服务器会被查两次，浪费预算）")
    for must in ("8.8.8.8", "114.114.114.114", "223.6.6.6", "1.2.4.8", "210.2.4.8"):
        if must not in ips:
            problems.append(f"dnsServers 缺少历史地址 {must}")
    for token in ("skipName", "maxJumps", "readU16", "rdlength", "kMaxPacketBytes",
                  "m_round.begin()", "m_ids.contains"):
        if token not in impl:
            problems.append(f"dns_a.cpp 缺少边界/代次契约 {token}")
    for token in ("NET_CDN_DNS_IPV6", "kCdnDnsQueriesPerServer",
                  "kTypeAaaa", "type == kTypeAaaa", "rdlength == 16",
                  "parseAddressRecords(packet"):
        if token not in impl:
            problems.append(f"dns_a.cpp 缺少 A/AAAA 双栈契约 {token}")

    # ---------- 2. IP 地理位置查询 ----------
    loc_h = root / "include/net/cdn/iplocation.h"
    loc_cpp = root / "src/net/cdn/iplocation.cpp"
    if not loc_h.exists() or not loc_cpp.exists():
        problems.append("iplocation.h / iplocation.cpp 不存在")
    else:
        loc_raw = loc_h.read_text(encoding="utf-8")
        lh = strip_comments(loc_raw)
        li = strip_comments(loc_cpp.read_text(encoding="utf-8"))
        for token in ("kIpLocationEndpoint", "parseIpLocation",
                      "class IpLocationResolver", "Fetcher", "RoundToken",
                      "cancel()"):
            if token not in lh:
                problems.append(f"iplocation.h 缺少 {token}")
        if "http://api.db-ip.com/v2/free/" not in loc_raw:
            problems.append("iplocation.h 端点不是 db-ip free API")
        for token in ("QJsonDocument", "QJsonObject", "QNetworkAccessManager",
                      "m_round.begin()", "m_round.isCurrent", "onFetched"):
            if token not in li:
                problems.append(f"iplocation.cpp 缺少位置查询契约 {token}")
        if 'jsonString(obj, "stateProv")' not in li:
            problems.append("iplocation.cpp 未读取 db-ip 的 stateProv 字段")
        # db-ip 免费接口字段是 city；读 cityName会让城市恒为空。
        if 'jsonString(obj, "city")' not in li:
            problems.append("iplocation.cpp 未读取 db-ip 的 city 字段（cityName 是错的）")
        if 'QStringLiteral(" - ")' not in li:
            problems.append("iplocation.cpp 位置格式不是 stateProv - city")

    net_pro = (root / "src/net/netlib.pro").read_text(encoding="utf-8")
    for token in ("cdn/dns_a.cpp", "cdn/iplocation.cpp",
                  "../../include/net/cdn/dns_a.h",
                  "../../include/net/cdn/iplocation.h"):
        if token not in net_pro:
            problems.append(f"netlib.pro 未编译/声明 {token}")

    # ---------- 3. NetworkStack 入口 ----------
    stack = (root / "src/net/networkstack.cpp").read_text(encoding="utf-8")
    for token in ("resolveCdnAddresses", "cancelCdnDnsResolve", "m_cdnDns",
                  "resolveIpLocations", "cancelIpLocationResolve", "m_ipLocation"):
        if token not in stack:
            problems.append(f"networkstack.cpp 缺少 {token}")
    # R2-9.11：applyCdnConfig 里任何 clearConnectionCache() 都会销毁 QNAM 内部
    # 网络线程，把启动期在途的登录初始化请求以 OperationCanceledError(5) 中断。
    # 两条路径（探测前直连、探测完成回调）都禁止再出现该调用。
    apply_cdn = function_body(strip_comments(stack),
                              r"void NetworkStack::applyCdnConfig\s*\(")
    if apply_cdn is None:
        problems.append("networkstack.cpp 缺少 applyCdnConfig 实现")
    elif "clearConnectionCache" in apply_cdn:
        problems.append("applyCdnConfig 不得调用 clearConnectionCache（会中断在途登录请求）")

    # ---------- 4. 配置键 ----------
    keys = (root / "include/core/config/config_keys.h").read_text(encoding="utf-8")
    if "kCdnProxySelectedIp" not in keys:
        problems.append("config_keys.h 缺少 kCdnProxySelectedIp")
    # 只有常量还不够：ConfigStore::setValue() 对未注册键直接拒绝写入。
    schema = (root / "src/core/config/config_schema.cpp").read_text(encoding="utf-8")
    bindings = (root / "src/core/config/config_bindings.cpp").read_text(encoding="utf-8")
    if "kCdnProxySelectedIp, ConfigValueType::String" not in schema:
        problems.append("config_schema.cpp 缺少 kCdnProxySelectedIp 的 String 条目")
    if "{ kCdnProxySelectedIp, nullptr, nullptr, false }" not in bindings:
        problems.append("config_bindings.cpp 缺少 kCdnProxySelectedIp 的 UI 自管绑定")

    # ---------- 5. 设置页：DNS / 测试通过只进下拉框 ----------
    page = strip_comments((root / "src/app/views/dialogs/settings/cdnsettingspage.cpp")
                          .read_text(encoding="utf-8"))
    page_h = (root / "include/app/views/dialogs/settings/cdnsettingspage.h").read_text(encoding="utf-8")
    if "QComboBox *m_ipCombo" not in page_h:
        problems.append("cdnsettingspage.h 缺少 QComboBox 成员 m_ipCombo")
    if "cdnLocationRequested" not in page_h:
        problems.append("cdnsettingspage.h 缺少 cdnLocationRequested 信号")
    for token in ("requestLocationsForPending", "pendingLocationIps"):
        if token not in page_h:
            problems.append(f"cdnsettingspage.h 缺少 {token}（恢复首项补查位置契约）")

    append = function_body(page, r"void CdnSettingsPage::appendDnsAddresses\s*\(")
    if append is None:
        problems.append("cdnsettingspage.cpp 缺少 appendDnsAddresses 实现")
    else:
        for token in ("addAddressesToCombo", "requestLocationsForPending"):
            if token not in append:
                problems.append(f"appendDnsAddresses 缺少 {token}")
        for token in ("m_ipEdit", "kCdnProxyIpList", "cdnConfigChanged"):
            if token in append:
                problems.append(f"appendDnsAddresses 不得触碰 {token}")

    tested = function_body(page, r"void CdnSettingsPage::showTestResult\s*\(")
    if tested is None:
        problems.append("cdnsettingspage.cpp 缺少 showTestResult 实现")
    else:
        if "addAddressesToCombo(available)" not in tested:
            problems.append("showTestResult 未把测试通过 IP 加入下拉框")
        if "requestLocationsForPending" not in tested:
            problems.append("showTestResult 未请求位置查询")

    pending = function_body(page, r"QStringList CdnSettingsPage::pendingLocationIps\s*\(")
    if pending is None:
        problems.append("cdnsettingspage.cpp 缺少 pendingLocationIps 实现")
    else:
        if "itemText" not in pending or "itemData" not in pending:
            problems.append("pendingLocationIps 必须以 itemText==itemData 判定未带位置")

    reqpending = function_body(page, r"void CdnSettingsPage::requestLocationsForPending\s*\(")
    if reqpending is None:
        problems.append("cdnsettingspage.cpp 缺少 requestLocationsForPending 实现")
    elif "cdnLocationRequested" not in reqpending:
        problems.append("requestLocationsForPending 未发 cdnLocationRequested")

    addfn = function_body(page, r"QStringList CdnSettingsPage::addAddressesToCombo\s*\(")
    if addfn is None:
        problems.append("cdnsettingspage.cpp 缺少 addAddressesToCombo 实现")
    else:
        for token in ("seen.contains", "addItem", "QSignalBlocker",
                      "kCdnProxySelectedIp"):
            if token not in addfn:
                problems.append(f"addAddressesToCombo 缺少 {token}")
        if "cdnConfigChanged" in addfn:
            problems.append("addAddressesToCombo 不得自动重启代理")

    locfn = function_body(page, r"void CdnSettingsPage::updateDnsAddressLocation\s*\(")
    if locfn is None:
        problems.append("cdnsettingspage.cpp 缺少 updateDnsAddressLocation 实现")
    else:
        for token in ("itemData", "setItemText"):
            if token not in locfn:
                problems.append(f"updateDnsAddressLocation 缺少 {token}")

    # ---------- 6. 控制器：选中 IP 与位置信号 ----------
    ctrl_h = (root / "include/app/controllers/cdnsettingscontroller.h").read_text(encoding="utf-8")
    ctrl_cpp = strip_comments((root / "src/app/controllers/cdnsettingscontroller.cpp")
                              .read_text(encoding="utf-8"))
    for token in ("dnsAddressesReady", "requestDnsAddresses", "cancelDns",
                  "DnsResolver", "ipLocationReady", "requestIpLocations",
                  "setIpLocationResolver", "setIpLocationCanceller"):
        if token not in ctrl_h:
            problems.append(f"cdnsettingscontroller.h 缺少 {token}")
    for token in ("std::shared_ptr<std::atomic<bool>>", "->load(", "m_dns.begin()",
                  "m_dns.isCurrent(serial)", "m_location.begin()",
                  "m_location.isCurrent(serial)", "qApp"):
        if token not in ctrl_cpp:
            problems.append(f"cdnsettingscontroller.cpp 缺少跨线程/代次守卫 {token}")
    if "QPointer<CdnSettingsController>" in ctrl_cpp:
        problems.append("cdnsettingscontroller.cpp: 禁用 QPointer 跨线程守卫，改用存活令牌 std::shared_ptr<std::atomic<bool>>")
    apply = function_body(ctrl_cpp, r"void CdnSettingsController::applyConfig\s*\(")
    if apply is None:
        problems.append("controller 缺少 applyConfig 实现")
    else:
        if "kCdnProxySelectedIp" not in apply:
            problems.append("applyConfig 必须从 kCdnProxySelectedIp 读取代理 IP")
        if "kCdnProxyIpList" in apply:
            problems.append("applyConfig 不得再从编辑框 kCdnProxyIpList 读取代理 IP")

    # ---------- 7. 信号链与组合根 ----------
    main_cpp = strip_comments((root / "src/app/shell/appruntime.cpp").read_text(encoding="utf-8"))
    if "requestCdnDnsResolve()" not in main_cpp:
        problems.append("appruntime.cpp 启动完成处未触发 DNS 解析")
    if "kCdnProxyEnabled, false).toBool()" not in main_cpp:
        problems.append("appruntime.cpp 启动 DNS 解析未按 CDN 开启状态判定")
    for token in ("setCdnIpLocationResolver", "cancelIpLocations()",
                  "kCdnProxySelectedIp, QString()).toString()"):
        if token not in main_cpp:
            problems.append(f"appruntime.cpp 缺少位置查询/选中 IP 注入 {token}")
    mw = (root / "src/app/shell/mainwindow.cpp").read_text(encoding="utf-8")
    for token in ("cdnEnabledFromOff", "cdnLocationRequested", "ipLocationReady",
                  "MainWindow::requestCdnNodeLocations"):
        if token not in mw:
            problems.append(f"MainWindow 未接通 {token}")
    mw_h = (root / "include/app/shell/mainwindow.h").read_text(encoding="utf-8")
    if "requestCdnNodeLocations" not in mw_h:
        problems.append("MainWindow 未声明 requestCdnNodeLocations")
    sd_h = (root / "include/app/views/dialogs/settingdialog.h").read_text(encoding="utf-8")
    sd_cpp = (root / "src/app/views/dialogs/settingdialog.cpp").read_text(encoding="utf-8")
    for token in ("cdnLocationRequested", "updateCdnIpLocation"):
        if token not in sd_h or token not in sd_cpp:
            problems.append(f"SettingDialog 未接通 {token}")
    if "requestCdnNodeLocations" not in sd_h or "requestCdnNodeLocations" not in sd_cpp:
        problems.append("SettingDialog 未接通 requestCdnNodeLocations（恢复首项补查位置链路）")
    if "m_cdnPage->requestLocationsForPending()" not in sd_cpp:
        problems.append("SettingDialog 未调用 m_cdnPage->requestLocationsForPending()")
    # 启动完成后必须无条件触发一次补查（恢复首项在 CDN 关闭时也要有位置文字）。
    if "mainWindow->requestCdnNodeLocations()" not in main_cpp:
        problems.append("appruntime.cpp 启动完成处未触发恢复首项的位置补查")

    # ---------- 8. 运行时用例 ----------
    test = (root / "tests/net/cdn/tst_cdn.cpp").read_text(encoding="utf-8")
    for case in ("dnsQueryEncodesNameAndType", "dnsParseARecordsAndBoundaries",
                 "dnsAaaaFormatCompressesZeroRun", "dnsResolverAggregatesAndDeduplicates",
                 "dnsParseIpLocation", "dnsIpLocationResolverAggregates"):
        if case not in test:
            problems.append(f"tst_cdn.cpp 缺少用例 {case}")
    return problems


def main() -> int:
    ap = argparse.ArgumentParser(description="检查 CDN DNS/节点下拉框/位置回填契约")
    ap.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = ap.parse_args()
    problems = findings(Path(args.root).resolve())
    if problems:
        print("CDN_DNS VIOLATIONS:")
        for item in problems:
            print("  " + item)
        return 1
    print("OK: CDN DNS/节点下拉框/位置回填契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
