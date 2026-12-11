#!/usr/bin/env python3
"""守住 net 契约的形状：只发事实，不发 UI 命令（评审 finding 15）。

以前 `include/net/contracts/*.h` 上有 11 个 `*Requested` 信号直接指挥界面
（`hideQrCodeTabRequested`、`showSmsVerificationRequested`、
`paymentPageOpenRequested`、`passengerDialogHideRequested` …）：网络线程在替
界面决定长什么样，这与 ARCHITECTURE.md 第 4 节「网络线程不发 UI 命令」冲突。
同一批里还有 8 个 `QVariantMap` 载荷，界面与流程对象自己摸 `"image"`、
`"station_no"`、`"errno"` 这类字符串键。

现在契约上只剩事实信号（事实怎么呈现由 app 层决定），载荷一律是 core 的
值类型。这一门禁守着两件事：

  1. 契约信号名不得是 UI 动作动词（show/hide/open/…），也不得再出现
     `*Requested`；
  2. 契约信号不得再以 `QVariantMap` 作为载荷；
  3. 车站目录不再以原始 `QByteArray` 发布——否则 app 解析完还得把码表回灌 net。

哪一条回潮，界面层就会重新长出"网络指挥界面"的那套东西。

用法：
    python scripts/check_net_contract.py
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

# UI 动作动词：这些词开头 = "请界面做某事"，不是事实。
UI_VERBS = (
    "show", "hide", "open", "close", "toggle", "focus", "scroll",
    "select", "switch", "display", "render", "draw", "resize", "move",
)

# 信号声明：void 名字(参数);
# 契约里的入口方法都写成 `= 0`，不会落进这个正则。
SIGNAL_RE = re.compile(r"^\s*void\s+(\w+)\s*\(([^;]*)\)\s*;", re.MULTILINE)


def contract_headers(root: Path) -> list[Path]:
    contracts = root / "include" / "net" / "contracts"
    if not contracts.is_dir():
        return []
    return sorted(contracts.glob("*.h"))


def findings_for(root: Path) -> list[tuple[str, str]]:
    findings: list[tuple[str, str]] = []
    for header in contract_headers(root):
        rel = header.relative_to(root).as_posix()
        text = header.read_text(encoding="utf-8", errors="replace")
        for name, args in SIGNAL_RE.findall(text):
            if name.lower().endswith("requested"):
                findings.append(
                    (rel, f"contract signal '{name}' is a UI command; net must publish facts only")
                )
            if name.lower().startswith(UI_VERBS):
                findings.append(
                    (rel, f"contract signal '{name}' starts with a UI verb; net must publish facts only")
                )
            if "QVariantMap" in args:
                findings.append(
                    (rel, f"contract signal '{name}' carries a QVariantMap; use a typed core value")
                )
            if name == "stationNamesReceived" and "QByteArray" in args:
                findings.append(
                    (rel, "stationNamesReceived carries raw station text; net must parse it into "
                          "StationDirectory so app does not write the code table back")
                )
    return findings


def main() -> int:
    script_dir = Path(__file__).resolve().parent
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=str(script_dir.parent))
    args = ap.parse_args()
    root = Path(args.root).resolve()
    findings = findings_for(root)
    if findings:
        print("net 契约形状门禁不过：")
        for rel, message in findings:
            print(f"  {rel}: {message}")
        print()
        print("契约上只放事实信号；载荷用 core 的值类型（见 docs/ARCHITECTURE.md 第 4 节）。")
        return 1

    headers = contract_headers(root)
    # 扫描 0 个契约头视为失败（TC-5 统一约定：空范围不能假绿）。
    if not headers:
        print(f"FAIL: 扫描范围为空（{root} 下无 include/net/contracts/*.h）")
        return 1
    print(f"OK: {len(headers)} 个 net 契约头只发事实信号，载荷不是 QVariantMap")
    return 0


if __name__ == "__main__":
    sys.exit(main())
