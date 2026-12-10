#!/usr/bin/env python3
"""CDN 生命周期深层门禁：覆盖 Prober 内部与 Controller 的事件驱动契约。

check_cdn_callback_lifetime.py 只守 MainWindow 接收端与 cancelCdnTests() 调用
（评审第 12 条要求在两份脚本里写明边界，避免误以为一份门禁就覆盖了全部），
覆盖不到评审发现的两处深层缺陷：

  * Prober::probeTls 的 QSslSocket 曾无父对象、cancel 不撤销在途 socket，
    doneOne 捕获裸 this —— Prober 析构后 socket 事件仍会解引用已释放对象；
  * Controller 曾在 apply/terminateProcess 里 waitForStarted/waitForFinished，
    阻塞整条网络流水线，且 finished 回调不校验进程代次。

修复后的契约：
  1. socket 必须挂 Prober 父树（new QSslSocket(this)）；
  2. cancel/析构都调用 abortInFlight()；abortInFlight 内 disconnect + abort；
  3. doneOne / finish / finalize 的时间回调不得裸捕获 this，须用 QPointer self；
  4. Controller 源码（除注释外）不得出现 waitForStarted / waitForFinished；
  5. Controller 持有代次 m_generation，finished/error 回调必须校验代次与进程身份。

用法：
    python scripts/check_cdn_lifetime_deep.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def strip_comments(text: str) -> str:
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    return text


def main() -> int:
    ap = argparse.ArgumentParser(description="检查 CDN 深层生命周期契约")
    ap.add_argument("--root", default=str(ROOT))
    args = ap.parse_args()
    root = Path(args.root).resolve()

    probe = strip_comments((root / "src/net/cdn/cdnprobe.cpp").read_text(encoding="utf-8"))
    probe_h = strip_comments((root / "include/net/cdn/cdnprobe.h").read_text(encoding="utf-8"))
    proxy = strip_comments((root / "src/net/cdn/cdnproxy.cpp").read_text(encoding="utf-8"))
    proxy_h = strip_comments((root / "include/net/cdn/cdnproxy.h").read_text(encoding="utf-8"))

    problems: list[str] = []

    # 1. socket 必须挂 Prober 父树：同线程析构时自动回收，杜绝悬空事件。
    if not re.search(r"new\s+QSslSocket\s*\(\s*this\s*\)", probe):
        problems.append("cdnprobe.cpp: QSslSocket 必须以 Prober(this) 为父对象")

    # 2. cancel 与析构都要撤销在途 socket。
    for fn in ("Prober::cancel", "Prober::~Prober"):
        m = re.search(re.escape(fn) + r"\([^)]*\)\s*\{([\s\S]{0,600}?)\n\}", probe)
        if m is None:
            problems.append(f"cdnprobe.cpp: 找不到 {fn} 实现")
        elif "abortInFlight()" not in m.group(1):
            problems.append(f"cdnprobe.cpp: {fn} 必须调用 abortInFlight() 撤销在途 socket")

    m = re.search(r"void Prober::abortInFlight\(\)\s*\{([\s\S]{0,800}?)\n\}", probe)
    if m is None:
        problems.append("cdnprobe.cpp: 缺少 abortInFlight() 实现")
    else:
        body = m.group(1)
        if "disconnect(" not in body:
            problems.append("cdnprobe.cpp: abortInFlight 必须 disconnect 在途 socket 回调")
        if "abort()" not in body:
            problems.append("cdnprobe.cpp: abortInFlight 必须 abort 在途 socket")

    # 3. 所有延迟回调不得裸捕获 this。逐行扫描 lambda 捕获列表。
    for lineno, line in enumerate(probe.splitlines(), 1):
        for m in re.finditer(r"\[([^\]]*)\]", line):
            cap = m.group(1)
            # QPointer self 捕获是允许的；捕获列表里出现独立 this 即违规。
            if re.search(r"(?<!\w)this(?!\w)", cap):
                problems.append(
                    f"cdnprobe.cpp:{lineno}: 延迟回调不得裸捕获 this（须用 QPointer self）: {line.strip()}")

    # 4. Controller 网络线程禁止 waitFor*（注释已剔除）。
    for name in ("waitForStarted", "waitForFinished"):
        if name in proxy:
            problems.append(f"cdnproxy.cpp: 网络线程禁止 {name}")

    # 5. 代次与进程身份双重校验。
    if "m_generation" not in proxy_h:
        problems.append("cdnproxy.h: Controller 缺少进程代次 m_generation")
    for fn in ("onProcessFinished", "scheduleStartTimeout"):
        if fn not in proxy_h or fn not in proxy:
            problems.append(f"cdnproxy: 缺少 {fn} 声明或实现")
    # finished/error/started 回调必须出现 generation 校验与进程身份比较。
    gen_checks = len(re.findall(r"generation\s*!=\s*m_generation", proxy))
    if gen_checks < 3:
        problems.append(
            f"cdnproxy.cpp: finished/error/started 回调都需校验代次，实际 {gen_checks} 处")
    identity_checks = len(re.findall(r"(?:weak|process)\s*!=\s*m_process", proxy))
    if identity_checks < 3:
        problems.append(
            f"cdnproxy.cpp: 回调需校验进程身份 process == m_process，实际 {identity_checks} 处")

    if problems:
        print("CDN_LIFETIME_DEEP VIOLATIONS:")
        for item in problems:
            print("  " + item)
        return 1
    print("OK: CDN Prober 生命周期 + Controller 事件驱动状态机契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
