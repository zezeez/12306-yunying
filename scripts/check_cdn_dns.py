#!/usr/bin/env python3
"""守住 CDN ECS DNS / 节点下拉框 / IP 地理位置回填契约。

检查项：
  1. dns_a.h/.cpp：kyfw.12306.cn、EDNS Client Subnet（RFC 7871）UDP 查询报文（默认）、
     HTTPDNS 备选路径、A/AAAA（宏可选）解析边界与代次；
  2. iplocation.h/.cpp：ip-api/ipwho.is/ipinfo.io 回退链（不使用 db-ip）、JSON 位置与
     运营商解析、可注入 Fetcher、代次与超时；
  3. NetworkStack：DNS 与位置查询的网络线程入口/取消入口齐全；applyCdnConfig
     不得调用 clearConnectionCache（会中断在途登录请求，见 9.11 节）；
  4. CdnSettingsPage：DNS 与测试通过 IP 只进下拉框，编辑框不再接收自动结果；
     选中 IP 持久化到 kCdnProxySelectedIp，且真正投递给 cdnproxy；未带位置文字
     的条目（含 kCdnProxySelectedIp 恢复的首项）统一走 requestLocationsForPending；
  5. 信号链：页面 → SettingDialog → MainWindow → CdnSettingsController 双向打通；
     恢复首项的位置补查按需触发：启动时仅 CDN 开关开启才补查，关闭时延迟到开关开启再查；
  6. tst_cdn 含 ECS DNS 与位置查询的运行时用例。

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
                  "RoundToken", "NET_CDN_DNS_IPV6",
                  "kCdnDnsQueriesPerServer", "kEcsUdpPayloadSize",
                  "kEcsOptionCode"):
        if token not in header:
            problems.append(f"dns_a.h 缺少 {token}")
    if "kCdnDnsQueriesPerServer = 1" not in header:
        problems.append("dns_a.h 必须默认关闭 IPv6（每服务器 1 条查询）")
    # 历史 12 台公共 DNS 清单已移除：dns_a.h 不得再内置公共 DNS 地址。
    if "dnsServers()" in header or "inline const QStringList &dnsServers" in header:
        problems.append("dns_a.h 不得再内置 dnsServers() 公共 DNS 清单（改由地域表提供）")
    for token in ("skipName", "maxJumps", "readU16", "rdlength", "kMaxPacketBytes",
                  "m_round.begin()", "m_ids.contains"):
        if token not in impl:
            problems.append(f"dns_a.cpp 缺少边界/代次契约 {token}")
    for token in ("NET_CDN_DNS_IPV6", "kCdnDnsQueriesPerServer",
                  "kTypeAaaa", "clazz == kClassIn && type == kTypeAaaa", "rdlength == 16",
                  "QStringList parseAddressRecords(const QByteArray &packet"):
        if token not in impl:
            problems.append(f"dns_a.cpp 缺少 A/AAAA 双栈契约 {token}")
    # ECS UDP 查询：start 接受 CdnDnsQuery，在 OPT 记录里带 EDNS Client Subnet。
    if "void DnsResolver::start(Result done, const net::CdnDnsQuery &query)" not in impl:
        problems.append("dns_a.cpp 的 DnsResolver::start 必须接受 CdnDnsQuery 参数")
    if "dnsServers()" in impl:
        problems.append("dns_a.cpp 不得回退到 dnsServers()（公共 DNS 清单已移除）")
    if "if (query.servers.isEmpty())" not in impl:
        problems.append("dns_a.cpp 空服务器列表必须直接收口回调空结果")
    for token in ("kTypeOpt", "parseEcsSubnet", "appendEcsOpt", "kEcsOptionCode",
                  "buildAQuery(idA, host, subnet)", "startUdp(query, round)",
                  "m_usedEcs", "失败 %7"):
        if token not in impl:
            problems.append(f"dns_a.cpp 缺少 ECS UDP 查询契约 {token}")
    # HTTPDNS 为备选方案：两条查询路径必须并存。
    for token in ("kHttpDnsHost", "kHttpDnsPort", "buildHttpDnsRequest",
                  "parseHttpDnsAddresses", "parseHttpDnsResponse",
                  "startHttpDns", "cleanupHttpSockets", "onHttpReply",
                  "QTcpSocket"):
        if token not in header or token not in impl:
            problems.append(f"dns_a.h/.cpp 缺少 HTTPDNS 备选契约 {token}")
    if "setHttpDnsEndpointForTest" not in header:
        problems.append("dns_a.h 缺少 setHttpDnsEndpointForTest（HTTPDNS 单测注入缝）")
    for token in ("kMaxHttpResponseBytes", "kCdnDnsModeHttpDns"):
        if token not in impl:
            problems.append(f"dns_a.cpp 缺少 HTTPDNS 备选契约 {token}")
    start_body = function_body(impl, r"void DnsResolver::start\s*\(")
    if start_body is None:
        problems.append("dns_a.cpp 缺少 DnsResolver::start 实现")
    elif ("startUdp(query, round)" not in start_body
          or "startHttpDns(query.clientIps, round)" not in start_body):
        problems.append("DnsResolver::start 必须分发到 ECS UDP 与 HTTPDNS 两条查询路径")
    # readyRead 的 UAF 回归：onReply 可能在循环中触发 finalizeRound() 把 m_socket
    # 置空并 deleteLater()。循环不得再直接解引用 self->m_socket，必须用局部
    # QPointer 持有 + 每轮校验 active/round，否则空指针上调用 hasPendingDatagrams
    # 会崩在 d_func()（实测堆栈）。
    # M-01/M-02：UDP 生产路径防伪造/防垃圾包契约。
    for token in ("QRandomGenerator", "checkQuestion", "m_expected",
                  "datagram.senderAddress()", "datagram.senderPort()",
                  "normalizeAddress", "readU16(datagram.data(), 0, id)", "if (!valid)",
                  "parseRecords(packet, id"):
        if token not in impl:
            problems.append(f"dns_a.cpp 缺少 UDP 安全校验契约 {token}")
    if "onReply(-1, 0," in impl:
        problems.append("dns_a.cpp 生产回包不得从报文头自证事务号")
    if "self->m_socket->hasPendingDatagrams()" in impl:
        problems.append("dns_a.cpp readyRead 循环不得直接解引用 self->m_socket（UAF/空指针崩溃）")
    for token in ("const QPointer<QUdpSocket> socket = self->m_socket;",
                  "while (socket && self->m_active && self->m_round.isCurrent(round)",
                  "socket->hasPendingDatagrams()",
                  "[self, round]()"):
        if token not in impl:
            problems.append(f"dns_a.cpp readyRead 缺少 UAF 守卫 {token}")
    # 收口日志必须区分「发出/应答/无应答/得到地址」，否则「0 条」分不清是
    # DNS 服务器不可达（全部无应答）还是解析出的报文没有 A/AAAA 记录。
    if "m_queriesIssued" not in header:
        problems.append("dns_a.h 缺少 m_queriesIssued（收口日志计数）")
    for token in ("m_queriesIssued = 0", "++m_queriesIssued",
                  "const int unanswered = m_ids.size()",
                  "const int answered = m_queriesIssued - unanswered",
                  "发出 %3", "应答 %4", "无应答 %5", "得到 %6"):
        if token not in impl:
            problems.append(f"dns_a.cpp 收口日志缺少诊断计数 {token}")

    # ---------- 1b. 地域 ECS 代表网段表 ----------
    regions_h = root / "include/net/contracts/cdn_dns_regions.h"
    if not regions_h.exists():
        problems.append("缺少 include/net/contracts/cdn_dns_regions.h（地域 ECS 代表网段表）")
    else:
        rh = regions_h.read_text(encoding="utf-8")
        rcode = strip_comments(rh)
        for token in ("CdnDnsRegion", "CdnDnsIspSubnet", "CdnDnsQuery",
                      "cdnDnsRegions", "cdnDnsServers", "dnsIspSubnetsForRegion",
                      "ecsSubnetsForRegion", "cdnDnsQueryForRegion",
                      "kCdnDnsModeEcs", "kCdnDnsModeHttpDns",
                      "httpDnsClientIpForSubnet", "httpDnsClientIpsForRegion"):
            if token not in rcode:
                problems.append(f"cdn_dns_regions.h 缺少 {token}")
        # 31 省，无海外组，无「全国通用」公共 DNS 清单。
        keys = re.findall(r'QStringLiteral\("([a-z]+)"\),\s*QStringLiteral', rh)
        if len(keys) != 31:
            problems.append(f"地域清单应为 31 项（实际 {len(keys)}，31 省）")
        for must in ("beijing", "guangdong", "xinjiang"):
            if must not in keys:
                problems.append(f"地域清单缺少 {must}")
        if "overseas" in keys or "海外" in rh:
            problems.append("地域清单不得保留海外组")
        if "全国通用" in rh or "全部公共 DNS" in rh:
            problems.append("地域清单不得保留「全国通用」公共 DNS 兜底项")
        # 每省每运营商一个 /24 代表网段，共 93 条，互不重复；只扫代码段避免注释误计。
        subnets = re.findall(r'QStringLiteral\("(\d{1,3}(?:\.\d{1,3}){3}/24)"\)', rcode)
        if len(subnets) != 93 or len(set(subnets)) != 93:
            problems.append(f"代表网段应为 93 条且互不重复（31 省 × 3 运营商），实际 {len(subnets)} / 去重 {len(set(subnets))}")
        # 归属回归（以 ipcn.chacuo.net 运营商分省表为准）：
        # 218.30.19.0/24 与 111.18.104.0/24 实际归属北京，不得作为陕西代表网段；
        # 移动运营商不再使用 111.* 段（广西/海南已换为 ipcn 本省 39.* 段）。
        required = ("113.132.0.0/24", "39.137.10.0/24",
                    "36.138.246.0/24", "123.150.0.0/24",
                    "39.137.138.0/24", "39.134.136.0/24")
        if ("218.30.19.0/24" in rcode or "111.18.104.0/24" in rcode
                or "111.58.138.0/24" in rcode or "111.29.108.0/24" in rcode
                or re.search(r'QStringLiteral\("移动"\),\s*QStringLiteral\("111\.', rcode)
                or any(sub not in rcode for sub in required)):
            problems.append("陕西电信须为 113.132.0.0/24、陕西移动 39.137.10.0/24、"
                            "甘肃移动 36.138.246.0/24、天津电信 123.150.0.0/24，"
                            "不得再误用归属北京的 218.30.19.0/24 与 111.18.104.0/24")
        # 三家运营商 + ECS 公共递归 DNS。
        for isp in ("电信", "联通", "移动"):
            if f'QStringLiteral("{isp}")' not in rh:
                problems.append(f"地域清单缺少运营商 {isp}")
        for ip in ("119.29.29.29", "223.5.5.5"):
            if ip not in rh:
                problems.append(f"ECS 公共递归 DNS 缺少 {ip}")

    # 地域表必须注册进 netlib.pro 的 HEADERS。
    net_pro = (root / "src/net/netlib.pro").read_text(encoding="utf-8")
    if "cdn_dns_regions.h" not in net_pro:
        problems.append("netlib.pro 未声明 cdn_dns_regions.h")

    # ---------- 2. IP 地理位置查询 ----------
    loc_h = root / "include/net/cdn/iplocation.h"
    loc_cpp = root / "src/net/cdn/iplocation.cpp"
    if not loc_h.exists() or not loc_cpp.exists():
        problems.append("iplocation.h / iplocation.cpp 不存在")
    else:
        loc_raw = loc_h.read_text(encoding="utf-8")
        lh = strip_comments(loc_raw)
        li = strip_comments(loc_cpp.read_text(encoding="utf-8"))
        for token in ("parseIpApiLocation", "parseIpWhoIsLocation",
                      "parseIpInfoLocation", "IpLocationEndpoint",
                      "ipLocationEndpoints", "class IpLocationResolver",
                      "Fetcher", "RoundToken", "cancel()"):
            if token not in lh:
                problems.append(f"iplocation.h 缺少 {token}")
        if "api.db-ip.com" in loc_raw or "api.db-ip.com" in li:
            problems.append("iplocation.h/.cpp 不得再使用 db-ip 免费接口")
        if "parseIpLocation" in lh or "parseIpLocation" in li:
            problems.append("iplocation.h/.cpp 不得保留 db-ip 解析器 parseIpLocation")
        for endpoint in ("http://ip-api.com/json/", "https://ipwho.is/",
                         "https://ipinfo.io/"):
            if endpoint not in loc_raw:
                problems.append(f"iplocation.h 缺少地理位置接口 {endpoint}")
        if "isp,org,as" not in loc_raw:
            problems.append("iplocation.h 的 ip-api fields 未申请 isp,org,as 运营商字段")
        for token in ("QJsonDocument", "QJsonObject", "QNetworkAccessManager",
                      "m_round.begin()", "m_round.isCurrent", "onFetched",
                      "fetch(ip, serial, provider + 1)", "kFallbackTimeoutMs"):
            if token not in li:
                problems.append(f"iplocation.cpp 缺少位置查询契约 {token}")
        if 'QStringLiteral(" - ")' not in li:
            problems.append("iplocation.cpp 位置格式不是「区域 - 城市」")
        if 'QStringLiteral(" · ")' not in li or "pickIsp" not in li:
            problems.append("iplocation.cpp 未把运营商直接拼在位置文本后面")
        for token in ('jsonString(obj, "regionName")', 'jsonString(obj, "status")',
                      'jsonString(obj, "city")', 'jsonString(obj, "isp")',
                      'jsonString(obj, "org")', 'jsonString(conn, "isp")',
                      '"connection"', '"success"'):
            if token not in li:
                problems.append(f"iplocation.cpp 缺少位置/运营商解析契约 {token}")
        api_body = function_body(li, r"QString parseIpApiLocation\s*\(")
        if api_body is None or 'jsonString(obj, "city")' not in api_body:
            problems.append("iplocation.cpp 未读取 ip-api 的 city 字段")

    net_pro = (root / "src/net/netlib.pro").read_text(encoding="utf-8")
    for token in ("cdn/dns_a.cpp", "cdn/iplocation.cpp",
                  "../../include/net/cdn/dns_a.h",
                  "../../include/net/cdn/iplocation.h"):
        if token not in net_pro:
            problems.append(f"netlib.pro 未编译/声明 {token}")

    # ---------- 3. NetworkStack 入口 + ConfigCoordinator 状态机 ----------
    stack = (root / "src/net/networkstack.cpp").read_text(encoding="utf-8")
    for token in ("resolveCdnAddresses", "cancelCdnDnsResolve",
                  "resolveIpLocations", "cancelIpLocationResolve",
                  "ConfigCoordinator"):
        if token not in stack:
            problems.append(f"networkstack.cpp 缺少 {token}")
    coord = (root / "src/net/cdn/configcoordinator.cpp").read_text(encoding="utf-8")
    for token in ("m_dns", "m_ipLocation"):
        if token not in coord:
            problems.append(f"configcoordinator.cpp 缺少 {token}")
    # R2-9.11：applyConfig 里任何 clearConnectionCache() 都会销毁 QNAM 内部
    # 网络线程，把启动期在途的登录初始化请求以 OperationCanceledError(5) 中断。
    # 两条路径（探测前直连、探测完成回调）都禁止再出现该调用。
    apply_cdn = function_body(strip_comments(coord),
                              r"void ConfigCoordinator::applyConfig\s*\(")
    if apply_cdn is None:
        problems.append("configcoordinator.cpp 缺少 applyConfig 实现")
    elif "clearConnectionCache" in apply_cdn:
        problems.append("applyConfig 不得调用 clearConnectionCache（会中断在途登录请求）")
    # M-05：缓存只记已生效配置，短路前必须确认代理仍在生效，失败探测须清缓存。
    for token in ("proxyActive", "m_proxy.isRunning()", "m_runtime.enabled()",
                  "m_configInitialized = false", "m_configInitialized = true"):
        if token not in apply_cdn:
            problems.append(f"applyConfig 缺少已生效配置缓存契约 {token}")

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
    # 地域 DNS 选择键同样必须三处齐全。
    if "kCdnDnsRegion" not in keys:
        problems.append("config_keys.h 缺少 kCdnDnsRegion")
    if "kCdnDnsRegion, ConfigValueType::String" not in schema:
        problems.append("config_schema.cpp 缺少 kCdnDnsRegion 的 String 条目")
    if "{ kCdnDnsRegion, nullptr, nullptr, false }" not in bindings:
        problems.append("config_bindings.cpp 缺少 kCdnDnsRegion 的 UI 自管绑定")
    # tst_config 的 schemaKeysMatchDeclaredConstants 用硬编码清单双向钉死漂移，
    # 新增键必须同步进去，否则数量比对会失败。
    cfg_test = (root / "tests/core/config/tst_config.cpp").read_text(encoding="utf-8")
    if "core::kCdnDnsRegion" not in cfg_test:
        problems.append("tst_config.cpp 的 declared 清单缺少 core::kCdnDnsRegion")
    # 解析模式：DNS ECS 默认 + HTTP DNS 备选，必须三处齐全。
    if "kCdnDnsMode" not in keys:
        problems.append("config_keys.h 缺少 kCdnDnsMode")
    if "kCdnDnsMode, ConfigValueType::String" not in schema:
        problems.append("config_schema.cpp 缺少 kCdnDnsMode 的 String 条目")
    if "{ kCdnDnsMode, nullptr, nullptr, false }" not in bindings:
        problems.append("config_bindings.cpp 缺少 kCdnDnsMode 的 UI 自管绑定")
    if "core::kCdnDnsMode" not in cfg_test:
        problems.append("tst_config.cpp 的 declared 清单缺少 core::kCdnDnsMode")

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
        for token in ("addAddressesToCombo", "requestLocationsForPending",
                      "addresses.isEmpty()", "added.isEmpty()", "DNS 解析完成"):
            if token not in append:
                problems.append(f"appendDnsAddresses 缺少 {token}")
        for token in ("m_ipEdit", "kCdnProxyIpList", "cdnConfigChanged"):
            if token in append:
                problems.append(f"appendDnsAddresses 不得触碰 {token}")
    # M-11/M-12：空结果/全部重复都要写终态；取消与重开窗口清理「正在获取…」。
    sd_cpp_text = (root / "src/app/views/dialogs/settingdialog.cpp").read_text(encoding="utf-8")
    if "clearStaleProgress" not in page_h or "clearStaleProgress" not in sd_cpp_text:
        problems.append("设置页/对话框缺少 clearStaleProgress（重开时清理残留进度文案）")
    ctrl_h = (root / "include/app/controllers/cdnsettingscontroller.h").read_text(encoding="utf-8")
    ctrl_cpp = (root / "src/app/controllers/cdnsettingscontroller.cpp").read_text(encoding="utf-8")
    if "dnsCancelled" not in ctrl_h or "emit dnsCancelled()" not in ctrl_cpp:
        problems.append("cdnsettingscontroller 缺少 dnsCancelled 信号（取消 DNS 须给终态）")
    # M-13：关闭态仍可编辑、测试；缺节点时勾选启用必须回滚；按钮纳入成员管理。
    enabled_body = function_body(page, r"void CdnSettingsPage::refreshControlsEnabled\s*\(")
    if enabled_body is None or ("m_testPb->setEnabled(true)" not in enabled_body
                                or "m_applyPb->setEnabled(true)" not in enabled_body):
        problems.append("cdnsettingspage.cpp 关闭态须保持测试/应用按钮与配置控件可用")
    if "m_enableCb->setChecked(false)" not in page:
        problems.append("cdnsettingspage.cpp 缺节点时勾选启用须回滚复选框")
    # 第 11 条：新节点自动选中首条新增并同步 selected_ip，切换与应用收敛为按钮生效。
    if "m_ipCombo->findData(added.first())" not in page:
        problems.append("addAddressesToCombo 须自动选中首条新增节点并同步 selected_ip")
    if "setting.setValue(core::kCdnProxySelectedIp, ip);" not in page:
        problems.append("下拉框切换节点须同步 selected_ip 且不自动触发 cdnConfigChanged")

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

    # 地域选择：页面须有下拉框成员与请求信号，build 时填充并恢复配置。
    if "QComboBox *m_regionCombo" not in page_h:
        problems.append("cdnsettingspage.h 缺少 QComboBox 成员 m_regionCombo")
    if "QComboBox *m_modeCombo" not in page_h:
        problems.append("cdnsettingspage.h 缺少 QComboBox 成员 m_modeCombo")
    if "cdnRegionDnsRequested" not in page_h:
        problems.append("cdnsettingspage.h 缺少 cdnRegionDnsRequested 信号")
    build = function_body(page, r"void CdnSettingsPage::build\s*\(")
    if build is None:
        problems.append("cdnsettingspage.cpp 缺少 build 实现")
    else:
        for token in ("cdnDnsRegions", "kCdnDnsRegion", "m_regionCombo->addItem"):
            if token not in build:
                problems.append(f"build 未填充地域下拉框或恢复配置 {token}")
        for token in ("cdnModeCombo", "kCdnDnsModeEcs", "kCdnDnsModeHttpDns",
                      "DNS ECS", "HTTP DNS", "kCdnDnsMode"):
            if token not in build:
                problems.append(f"build 未填充解析方式下拉框（DNS ECS / HTTP DNS）{token}")
        if build.count("地域仅为建议值，CDN 节点以实际获取的为准") < 2:
            problems.append("地域与节点下拉框 tooltip 均须说明「地域仅为建议值，CDN 节点以实际获取的为准」")
        for name in ("m_modeCombo", "m_regionCombo", "m_ipCombo"):
            pos = build.find(name + "->setToolTip(")
            if pos >= 0 and "\\n" not in build[pos:pos + 400]:
                problems.append(f"{name} 的长 tooltip 未换行")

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
    # ECS 解析：resolver 签名带 CdnDnsQuery，requestDnsAddresses 读地域换算。
    if "const net::CdnDnsQuery &" not in ctrl_h:
        problems.append("cdnsettingscontroller.h 的 DnsResolver 必须接受 CdnDnsQuery 参数")
    reqdns = function_body(ctrl_cpp, r"void CdnSettingsController::requestDnsAddresses\s*\(")
    if reqdns is None:
        problems.append("controller 缺少 requestDnsAddresses 实现")
    else:
        for token in ("kCdnDnsRegion", "kCdnDnsMode", "cdnDnsQueryForRegion",
                      "m_dnsResolver(query"):
            if token not in reqdns:
                problems.append(f"requestDnsAddresses 缺少 {token}")

    # ---------- 7. 信号链与组合根 ----------
    main_cpp = strip_comments((root / "src/app/shell/appruntime.cpp").read_text(encoding="utf-8"))
    # 启动时不主动获取 CDN：地域 DNS 解析只由用户选地域触发，appruntime 不得再调
    # requestCdnDnsResolve()。恢复 caches 的 applyCdn 调用里仍有 kCdnProxyEnabled 判定，
    # 故不再单独断言它。
    if "requestCdnDnsResolve()" in main_cpp:
        problems.append("appruntime.cpp 启动完成处不得触发 DNS 解析（改由用户选地域触发）")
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
    # 启动完成后位置补查按需触发：CDN 开启时才补查恢复首项；CDN 关闭时不发位置请求，
    # 延迟到 CDN 开关从关到开时再补查。
    loc_idx = main_cpp.find("mainWindow->requestCdnNodeLocations()")
    guard_slice = main_cpp[max(0, loc_idx - 500):loc_idx] if loc_idx >= 0 else ""
    if loc_idx < 0 or "if (cdnEnabledAtStartup)" not in guard_slice \
            or "kCdnProxyEnabled" not in guard_slice:
        problems.append("appruntime.cpp 启动位置补查须受 kCdnProxyEnabled（cdnEnabledAtStartup）开关保护")
    toggle_idx = page.find("&QCheckBox::toggled")
    port_idx = page.find("m_portSb, qOverload<int>")
    toggle_body = page[toggle_idx:port_idx] if 0 <= toggle_idx < port_idx else ""
    checked_tail = toggle_body[toggle_body.rfind("if (checked)"):] \
        if "if (checked)" in toggle_body else ""
    if "requestLocationsForPending()" not in checked_tail:
        problems.append("cdnsettingspage.cpp CDN 开关从关到开时须补查延迟的地理位置")
    # 地域信号链：页面 → SettingDialog → MainWindow → 控制器。
    if "cdnRegionDnsRequested" not in sd_h or "cdnRegionDnsRequested" not in sd_cpp:
        problems.append("SettingDialog 未接通 cdnRegionDnsRequested")
    if "cdnRegionDnsRequested" not in mw:
        problems.append("MainWindow 未接通 cdnRegionDnsRequested")
    if "requestDnsAddresses()" not in mw:
        problems.append("MainWindow 未在地域选定后触发 requestDnsAddresses()")
    if "resolveCdnDns(std::move(done), query)" not in main_cpp:
        problems.append("appruntime.cpp 注入的 DNS resolver 未透传 query")

    # ---------- 8. 运行时用例 ----------
    test = (root / "tests/net/cdn/tst_cdn.cpp").read_text(encoding="utf-8")
    for case in ("dnsQueryEncodesNameAndType", "dnsParseARecordsAndBoundaries",
                 "dnsAaaaFormatCompressesZeroRun", "dnsResolverAggregatesAndDeduplicates",
                 "dnsParseIpLocation", "dnsIpLocationResolverAggregates",
                 "dnsIpLocationFallbackChain",
                 "dnsResolverUsesOnlyProvidedServers", "dnsUdpRejectsSpoofedSourceAndQuestion",
                 "dnsRegionTableHasAllProvincesAndIsp", "ecsSubnetsDerivedFromProvincialIsp",
                 "ecsDnsQueryEncodesEdnsClientSubnet",
                 "cdnDnsQueryForRegionUsesEcsAndPublicServers",
                 "dnsResolverSendsEcsQueriesToServers",
                 "httpDnsClientIpsDerivedFromProvincialSubnets",
                 "httpDnsRequestAndResponseParsing",
                 "httpDnsResponseCompleteness",
                 "cdnDnsQueryForRegionSwitchesMode"):
        if case not in test:
            problems.append(f"tst_cdn.cpp 缺少用例 {case}")
    net_test = (root / "tests/net/net/tst_net.cpp").read_text(encoding="utf-8")
    if "networkStackRetriesSameCdnConfigAfterProbeFailure" not in net_test:
        problems.append("tst_net.cpp 缺少 M-05 用例 networkStackRetriesSameCdnConfigAfterProbeFailure")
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
