#!/usr/bin/env python3
"""守住 P3-03：微信通知回执关联、single-flight 与首帧确认不再回潮。

检查项：
  1. WxNotifyReply / WxNotifyStatus 都带 requestId，跨线程回包可判身份；
  2. ISupportService 的发送/状态查询命令都接收 requestId；
  3. NotificationService 过滤过期回包，并用 shared_ptr<atomic<bool>> 存活令牌
     保护跨线程投递（禁止跨线程拷贝/析构 QPointer，guard 链表非线程安全）；
  4. UpdateFlow 的确认框有 single-flight，重复回包不改控制器字段；
  5. appruntime.cpp 用两级 zero timer 把 markHealthy 推到首帧之后。

用法：python scripts/check_notification_flow.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def findings(root: Path) -> list[str]:
    problems: list[str] = []

    wx = root / "include" / "core" / "protocol" / "wxnotify.h"
    if not wx.exists():
        problems.append("include/core/protocol/wxnotify.h 不存在")
    else:
        text = wx.read_text(encoding="utf-8")
        if text.count("quint64 requestId") < 2:
            problems.append("WxNotifyReply / WxNotifyStatus 未同时携带 requestId")

    contract = root / "include" / "net" / "contracts" / "isupportservice.h"
    if not contract.exists():
        problems.append("include/net/contracts/isupportservice.h 不存在")
    else:
        text = contract.read_text(encoding="utf-8")
        for method in ("sendWxNotify", "queryWxNotifyStatus"):
            match = re.search(rf"virtual\s+void\s+{method}\s*\([^;]*\)\s*(?:=\s*0)?\s*;",
                              text, re.S)
            if match is None:
                problems.append(f"ISupportService 缺少 {method} 声明")
                continue
            if "quint64 requestId" not in match.group(0):
                problems.append(f"ISupportService::{method} 未接收 requestId")

    service = root / "src" / "app" / "services" / "notificationservice.cpp"
    if not service.exists():
        problems.append("src/app/services/notificationservice.cpp 不存在")
    else:
        text = service.read_text(encoding="utf-8")
        for token in ("reply.requestId != m_wxRequestId",
                      "status.requestId != m_wxRequestId",
                      "net::AliveToken alive = m_supportAlive",
                      "alive->load(std::memory_order_acquire)"):
            if token not in text:
                problems.append(f"NotificationService 缺少 {token}")
        if "QPointer<ISupportService>" in text:
            problems.append("NotificationService 禁止跨线程 QPointer（改用存活令牌）")

    flow = root / "src" / "app" / "flows" / "updateflow.cpp"
    if not flow.exists():
        problems.append("src/app/flows/updateflow.cpp 不存在")
    else:
        text = flow.read_text(encoding="utf-8")
        if "if (m_confirmationPending)" not in text:
            problems.append("UpdateFlow 缺少确认框 single-flight 守卫")

    main = root / "src" / "app" / "shell" / "appruntime.cpp"
    if not main.exists():
        problems.append("src/app/shell/appruntime.cpp 不存在")
    else:
        text = main.read_text(encoding="utf-8")
        if "QTimer::singleShot(0, mainWindow" not in text:
            problems.append("appruntime.cpp 未把首轮确认推到 show 事件之后")
        if "QTimer::singleShot(0, &a" not in text:
            problems.append("appruntime.cpp 未把 markHealthy 推到首帧 paint 之后")

    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description="校验通知回执关联与更新确认流程")
    parser.add_argument("--root", default=None, help="仓库根目录（默认按本脚本位置推断）")
    args = parser.parse_args()
    script_dir = Path(__file__).resolve().parent
    root = Path(args.root).resolve() if args.root else script_dir.parent

    problems = findings(root)
    if problems:
        for p in problems:
            print(p, file=sys.stderr)
        return 1
    print("notification flow OK: request id / alive token / single-flight / first frame")
    return 0


if __name__ == "__main__":
    sys.exit(main())
