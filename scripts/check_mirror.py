#!/usr/bin/env python3
"""镜像门禁：include/ 与 src/ 按层 + 子域同构。

规则：每个 src/<layer>/<子域>/x.cpp 必须在 include/<layer>/<子域>/x.h 有同名头。
反向不检查——纯头类型（值对象、DTO、契约）允许没有对应 .cpp。

白名单只有两类：
  * main.cpp —— 纯装配入口，没有头；启动/停机顺序在 appruntime.cpp（有头）；
  * 一个类按职责拆成多个 .cpp 的实现文件（supportclient_*、orderflow_*）。
新增拆分实现时要么补同名私有头，要么显式加进 ALLOWED，避免目录再次漂移。

Run:  python scripts/check_mirror.py [--root DIR]
"""
from __future__ import annotations

import argparse
from pathlib import Path

LAYERS = ("core", "net", "app")
ALLOWED = frozenset({
    "app/main.cpp",
    "net/support/supportclient_update.cpp",
    "net/support/supportclient_misc.cpp",
    # 一个控制器按职责拆成多个 .cpp：订单与候补各一份「发请求」与「收回包」。
    "net/orderflow/orderflowcontroller_requests.cpp",
    "net/orderflow/orderflowcontroller_replies.cpp",
    "net/orderflow/candidateflowcontroller_requests.cpp",
    "net/orderflow/candidateflowcontroller_replies.cpp",
})


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    root = Path(ap.parse_args().root).resolve()

    problems = []
    checked = 0
    # qmake 就地构建会在 src/ 下生成 moc_*.cpp / qrc_*.cpp，它们是构建产物
    # （.gitignore 已忽略），没有也不该有同名头；镜像门禁只检查手写源码。
    generated = ("moc_", "qrc_", "ui_")
    for layer in LAYERS:
        for cpp in sorted((root / "src" / layer).rglob("*.cpp")):
            if cpp.name.startswith(generated):
                continue
            rel = cpp.relative_to(root / "src" / layer).as_posix()
            checked += 1
            if f"{layer}/{rel}" in ALLOWED:
                continue
            head = root / "include" / layer / (rel[:-4] + ".h")
            if not head.exists():
                problems.append(f"  src/{layer}/{rel} -> 缺少 include/{layer}/{rel[:-4]}.h")

    if problems:
        print(f"MIRROR VIOLATIONS ({len(problems)}):")
        print("\n".join(problems))
        return 1
    if checked == 0:
        print(f"FAIL: 扫描范围为空（{root} 下无 src/*/*.cpp）")
        return 1
    print(f"OK: {checked} 个源文件与 include/ 同名头镜像一致（{len(ALLOWED)} 个白名单）")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
