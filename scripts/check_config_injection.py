#!/usr/bin/env python3
"""配置注入边界门禁：锁定评审 finding 6 的修复契约。

- net 层不 include core/config/appconfig.h，代码里也不出现 AppConfig:: 符号；
  类型统一用 net::ProtocolClient::ConfigSnapshot。
- 投递前钩子与配置快照提供者由 app/shell/appruntime.cpp 组合根构造并注入 NetworkStack。
- NetworkExecutor 的 beforePostHook 返回 bool；拒绝刷新快照时写 LogBus 诊断。
- 评审 7：ProtocolClient::configSnapshot() 缺 provider / 空快照必须 qFatal 当场
  失败（release 生效），不得静默回落到默认 ConfigData；单测显式注入 provider。

用法：
    python scripts/check_config_injection.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
APP_CONFIG_HEADER = "core/config/appconfig.h"


def strip_comments(text: str) -> str:
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    return text


def main() -> int:
    ap = argparse.ArgumentParser(description="检查配置注入边界与钩子诊断契约")
    ap.add_argument("--root", default=str(ROOT))
    args = ap.parse_args()
    root = Path(args.root).resolve()

    problems: list[str] = []
    snapshot_uses = 0
    for base in ("include/net", "src/net"):
        for path in sorted((root / base).rglob("*")):
            if path.suffix not in (".h", ".cpp"):
                continue
            raw = path.read_text(encoding="utf-8")
            rel = path.relative_to(root).as_posix()
            if APP_CONFIG_HEADER in raw:
                problems.append(f"{rel}: net 层不得包含 {APP_CONFIG_HEADER}")
            code = strip_comments(raw)
            if "AppConfig::" in code:
                problems.append(f"{rel}: net 层代码不得出现 AppConfig:: 符号")
            snapshot_uses += code.count("ProtocolClient::ConfigSnapshot")
    if snapshot_uses < 10:
        problems.append(f"net 层统一 ConfigSnapshot 类型的使用点过少（{snapshot_uses}）")

    main_cpp = strip_comments((root / "src/app/shell/appruntime.cpp").read_text(encoding="utf-8"))
    for required in ("AppConfig::instance().ensureFresh()",
                     "AppConfig::instance().snapshot()",
                     "net::ProtocolClient::ConfigSnapshot"):
        if required not in main_cpp:
            problems.append(f"appruntime.cpp: 组合根缺少 {required} 装配")
    m = re.search(r"new net::NetworkStack\(([^;]*)\);", main_cpp)
    if m is None:
        problems.append("appruntime.cpp: 找不到 NetworkStack 构造装配")
    else:
        for required in ("configProvider", "beforePostHook"):
            if required not in m.group(1):
                problems.append(f"appruntime.cpp: NetworkStack 构造未注入 {required}")

    executor_h = strip_comments((root / "include/net/transport/networkexecutor.h").read_text(encoding="utf-8"))
    executor_cpp = strip_comments((root / "src/net/transport/networkexecutor.cpp").read_text(encoding="utf-8"))
    if "std::function<bool()> beforePostHook" not in executor_h:
        problems.append("networkexecutor.h: beforePostHook 必须返回 bool 表达拒绝")
    if "!m_beforePostHook()" not in executor_cpp or "m_log->post(" not in executor_cpp:
        problems.append("networkexecutor.cpp: 钩子拒绝时必须写 LogBus 可诊断日志")

    stack_h = strip_comments((root / "include/net/networkstack.h").read_text(encoding="utf-8"))
    stack_cpp = strip_comments((root / "src/net/networkstack.cpp").read_text(encoding="utf-8"))
    if "ConfigProvider" not in stack_h or "beforePostHook" not in stack_h:
        problems.append("networkstack.h: 构造签名缺少配置装配注入点")
    if "AppConfig::instance()" in stack_cpp:
        problems.append("networkstack.cpp: 不得再直读 AppConfig 单例")
    # 评审 7：构造时也要 fail-fast，装配遗漏不能拖到命令读配置时才暴露。
    if "if (!configProvider)" not in stack_cpp or "NetworkStack: no config provider" not in stack_cpp:
        problems.append("networkstack.cpp: 构造函数缺少 provider 缺失的 fail-fast（评审 7）")

    # 评审 7：configSnapshot() 不得静默回落默认 ConfigData。缺 provider / 空快照
    # 必须 qFatal（release 生效），否则生产装配遗漏会用空配置发请求且极难排查。
    protocol_h = strip_comments(
        (root / "include/net/common/protocolclient.h").read_text(encoding="utf-8"))
    snap_start = protocol_h.find("ConfigSnapshot configSnapshot() const")
    if snap_start < 0:
        problems.append("protocolclient.h: 找不到 configSnapshot()")
    else:
        snap_body = protocol_h[snap_start:protocol_h.find("\n    }", snap_start)]
        if "make_shared<const ConfigData>" in snap_body:
            problems.append("configSnapshot(): 不得静默回落默认 ConfigData（评审 7）")
        if snap_body.count("qFatal") < 2:
            problems.append(
                "configSnapshot(): 缺 provider 与空快照两条路径都必须 qFatal（评审 7）")
        if "if (!m_configProvider)" not in snap_body or "if (!snapshot)" not in snap_body:
            problems.append("configSnapshot(): 必须分别判空 provider 与快照（评审 7）")

    # 单测必须显式注入 provider，否则 fail-fast 会让 tst_net 直接 abort。
    tests_cpp = strip_comments(
        (root / "tests/net/net/tst_net.cpp").read_text(encoding="utf-8"))
    if "testConfigProvider" not in tests_cpp:
        problems.append("tst_net.cpp: 缺少显式注入 provider 的测试夹具（评审 7）")
    if "configSnapshotUsesInjectedProvider" not in tests_cpp:
        problems.append("tst_net.cpp: 缺少验证注入配置被真正使用的用例（评审 7）")
    if "net::NetworkStack stack(bus)" in tests_cpp:
        problems.append("tst_net.cpp: 仍有无 provider 的 NetworkStack 构造（评审 7）")

    if problems:
        print("CONFIG_INJECTION VIOLATIONS:")
        for item in problems:
            print("  " + item)
        return 1
    print("OK: 配置装配在组合根，net 不依赖 AppConfig，钩子拒绝可诊断")
    return 0


if __name__ == "__main__":
    sys.exit(main())
