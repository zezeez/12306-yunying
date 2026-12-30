#!/usr/bin/env python3
"""守住 R2-P2-02：全仓代次/单飞统一走 core::flow，不再手写裸 serial。

检查项：
  1. core/flow/request_token.h 同时提供 RoundToken / Epoch / SingleFlight；
  2. 11 个曾有手写代次的头都引用统一抽象；
  3. 旧裸代次成员名（m_roundSerial / m_ipSerial / m_bootstrapInFlight 等）
     不再出现在 include/ 或 src/ 中。

用法：python scripts/check_request_tokens.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

USERS = [
    "include/net/login/loginclient.h",
    "include/net/pay/payclient.h",
    "include/net/query/queryticket.h",
    "include/net/support/supportclient.h",
    "include/net/cdn/configcoordinator.h",
    "include/net/cdn/cdnproxy.h",
    "include/net/transport/httptransport.h",
    "include/app/controllers/querysessioncontroller.h",
    "include/app/controllers/cdnsettingscontroller.h",
    "include/app/services/upgrademanager.h",
    "include/app/presentation/querypresenter.h",
    "include/core/session/sessiondata.h",
]

FORBIDDEN = [
    "m_roundSerial", "m_qrRetrySerial", "m_qrPollSerial",
    "m_ipSerial", "m_stopStationSerial", "m_saleTimeStationsSerial",
    "m_saleTimeCatalogSerial", "m_relayTimeSerial",
    "m_claimHeld", "m_bootstrapInFlight",
    "m_wxSendRequestId", "m_wxStatusRequestId",
]


def findings(root: Path) -> list[str]:
    problems: list[str] = []

    token_h = root / "include" / "core" / "flow" / "request_token.h"
    if not token_h.exists():
        problems.append("include/core/flow/request_token.h 不存在")
    else:
        text = token_h.read_text(encoding="utf-8")
        for name in ("class RoundToken", "using Epoch", "class SingleFlight"):
            if name not in text:
                problems.append(f"request_token.h 缺少 {name}")

    for rel in USERS:
        path = root / rel
        if not path.exists():
            problems.append(f"{rel} 不存在")
            continue
        text = path.read_text(encoding="utf-8")
        if "core/flow/request_token.h" not in text:
            problems.append(f"{rel} 未引用统一代次抽象")
        if "core::flow::RoundToken" not in text and "core::flow::Epoch" not in text \
                and "core::flow::SingleFlight" not in text:
            problems.append(f"{rel} 未使用 core::flow 代次/单飞类型")

    for base in ("include", "src"):
        directory = root / base
        if not directory.is_dir():
            continue
        for path in directory.rglob("*"):
            if not path.is_file() or path.suffix not in {".h", ".cpp"}:
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            for old in FORBIDDEN:
                if old in text:
                    problems.append(f"{path.relative_to(root).as_posix()} 仍写死裸代次 {old}")

    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description="校验统一代次抽象")
    parser.add_argument("--root", default=None, help="仓库根目录（默认按本脚本位置推断）")
    args = parser.parse_args()
    script_dir = Path(__file__).resolve().parent
    root = Path(args.root).resolve() if args.root else script_dir.parent

    problems = findings(root)
    if problems:
        for p in problems:
            print(p, file=sys.stderr)
        return 1
    print("request tokens OK: core::flow RoundToken/Epoch/SingleFlight")
    return 0


if __name__ == "__main__":
    sys.exit(main())
