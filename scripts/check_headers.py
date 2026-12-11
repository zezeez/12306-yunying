#!/usr/bin/env python3
"""检查"头文件层面的架构不变量"。

check_layers.py 管的是"谁能 include 谁"；这里管的是三件编译器不报、评审却反复
踩的事：

1. core 里不得出现 `namespace app`——corelib 是被 net/app 依赖的最底层，
   命名空间写成 app 会让读者误判层次（评审 core 第 16 条）。
2. core/domain 是纯数据类型，不得 include QtWidgets / QtNetwork / QtSql 等
   重量级模块（domain 一旦拖进 GUI 类型，corelib 就不能离开 QtWidgets 使用）。
3. net 不得 include QtWidgets（网络层不碰界面）。

只做文本级检查，够用且不需要编译。
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SCAN_DIRS = ["include", "src"]

HEAVY_FOR_DOMAIN = re.compile(
    r"#\s*include\s*[<\"](QtWidgets|QtGui|QtNetwork|QtSql|QtPrintSupport|QtSvg)[/>\"]"
)
HEAVY_FOR_NET = re.compile(r"#\s*include\s*[<\"](QtWidgets|QtGui)[/>\"]")
NAMESPACE_APP = re.compile(r"^\s*namespace\s+app\s*\{?\s*$", re.MULTILINE)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=str(ROOT))
    args = ap.parse_args()
    root = Path(args.root).resolve()

    def rel(path: Path) -> str:
        return path.relative_to(root).as_posix()

    problems = []

    files = []
    for name in SCAN_DIRS:
        files.extend((root / name).rglob("*.h"))
        files.extend((root / name).rglob("*.cpp"))

    # 扫描 0 文件视为失败（TC-5 统一约定：空范围不能假绿）。
    if not files:
        print(f"FAIL: 扫描范围为空（{root} 下无 {'/'.join(SCAN_DIRS)} 源文件）")
        return 1

    for path in sorted(files):
        text = path.read_text(encoding="utf-8", errors="replace")
        name = rel(path)

        if name.startswith("include/core/") or name.startswith("src/core/"):
            for match in NAMESPACE_APP.finditer(text):
                line = text[: match.start()].count("\n") + 1
                problems.append(
                    f"{name}:{line}: core 里出现 'namespace app'（应使用 core / core::orderflow）"
                )

        if name.startswith("include/core/domain/") or name.startswith("src/core/domain/"):
            for match in HEAVY_FOR_DOMAIN.finditer(text):
                line = text[: match.start()].count("\n") + 1
                problems.append(
                    f"{name}:{line}: domain 不得 include {match.group(1)}（纯数据类型）"
                )

        if name.startswith("include/net/") or name.startswith("src/net/"):
            for match in HEAVY_FOR_NET.finditer(text):
                line = text[: match.start()].count("\n") + 1
                problems.append(f"{name}:{line}: net 不得 include {match.group(1)}")

    if problems:
        print("FAIL: header invariants violated")
        for item in problems:
            print("  " + item)
        return 1

    print(f"OK: {len(files)} files respect core/domain/net header invariants")
    return 0


if __name__ == "__main__":
    sys.exit(main())
