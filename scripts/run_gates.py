#!/usr/bin/env python3
"""按 scripts/gates.txt 的清单跑全部静态门禁。

清单只有一份（scripts/gates.txt），因此"本地跑了什么"与"CI 跑了什么"
不可能再漂移 —— 这正是评审 finding 13 指出的问题。

用法：
    python scripts/run_gates.py              # 跑全部门禁
    python scripts/run_gates.py --list       # 只打印清单
    python scripts/run_gates.py --root DIR   # 指定仓库根（自测用）

退出码 0 = 全过；1 = 有门禁失败。
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path


def read_gates(gates_file: Path) -> list[str]:
    """读门禁清单：空行与 # 注释忽略。"""
    gates: list[str] = []
    for raw in gates_file.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        gates.append(line)
    return gates


def unregistered_check_scripts(script_dir: Path, gates_file: Path) -> list[str]:
    """返回 scripts/ 下存在但未登记到 gates.txt 的 check_*.py 文件名。"""
    registered = {Path(gate).name for gate in read_gates(gates_file)}
    return sorted(
        p.name for p in script_dir.glob("check_*.py")
        if p.name not in registered
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="跑全部静态门禁")
    parser.add_argument("--root", default=None, help="仓库根目录（默认按本脚本位置推断）")
    parser.add_argument("--list", action="store_true", help="只打印门禁清单")
    args = parser.parse_args()

    script_dir = Path(__file__).resolve().parent
    root = Path(args.root).resolve() if args.root else script_dir.parent
    gates_file = script_dir / "gates.txt"

    if not gates_file.exists():
        print(f"找不到门禁清单：{gates_file}", file=sys.stderr)
        return 1

    gates = read_gates(gates_file)
    if not gates:
        print(f"门禁清单是空的：{gates_file}", file=sys.stderr)
        return 1

    # P2-E10：清单必须覆盖 scripts/ 下所有 check_*.py。新增门禁却忘记登记，
    # 本地与 CI 都会静默漏跑它——这比"清单漂移"更隐蔽，故在开跑前先校验。
    # selftest_*.py 是有意不进清单的自检夹具，不计入。
    unregistered = unregistered_check_scripts(script_dir, gates_file)
    if unregistered:
        print("以下门禁脚本未登记到 gates.txt（新增门禁必须登记）：", file=sys.stderr)
        for name in unregistered:
            print(f"  {name}", file=sys.stderr)
        return 1

    if args.list:
        for gate in gates:
            print(gate)
        return 0

    # 门禁必须支持 --root（TC-5）：未登记或不支持 root 的脚本会在下面报红。
    # 用 --root 显式指向同一仓库根，负向夹具才能把违规代码放进临时目录后
    # 通过 run_gates.py --root <fixture> 统一验证（批次 8 的前置）。
    failed: list[str] = []
    for gate in gates:
        script = script_dir / gate
        if not script.exists():
            print(f"[FAIL] {gate}: 文件不存在")
            failed.append(gate)
            continue
        # 每个门禁单独跑：一份门禁崩溃不该让后面的门禁被跳过。
        # 统一转发 --root：子门禁据此决定扫描范围。
        try:
            proc = subprocess.run(
                [sys.executable, str(script), "--root", str(root)],
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=120,  # 单个门禁卡死不能拖住整套门禁（评审 P3.2）
            )
        except subprocess.TimeoutExpired:
            print(f"[FAIL] {gate}: 超时（>120s）")
            failed.append(gate)
            continue
        if proc.returncode == 0:
            print(f"[ OK ] {gate}")
        else:
            print(f"[FAIL] {gate} (exit {proc.returncode})")
            out = (proc.stdout or "") + (proc.stderr or "")
            for line in out.splitlines():
                print(f"       {line}")
            failed.append(gate)

    print()
    if failed:
        print(f"{len(failed)}/{len(gates)} 项门禁失败：{', '.join(failed)}")
        return 1
    print(f"{len(gates)}/{len(gates)} 项门禁全部通过")

    # 现状清单是否与代码一致：架构文档的量化断言以 docs/PROJECT_STATUS.md
    # 为准，清单过期说明有人改了代码却没更新它（评审 finding 14）。
    try:
        status = subprocess.run(
            [sys.executable, str(script_dir / "project_status.py"), "--root", str(root), "--check"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=120,
        )
    except subprocess.TimeoutExpired:
        print("[FAIL] 工程现状清单检查超时（>120s）")
        return 1
    if status.returncode != 0:
        print()
        print("[FAIL] 工程现状清单已过期")
        for line in ((status.stdout or "") + (status.stderr or "")).splitlines():
            print(f"       {line}")
        return 1
    print("[ OK ] 工程现状清单与代码一致")
    return 0


if __name__ == "__main__":
    sys.exit(main())
