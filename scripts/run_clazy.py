#!/usr/bin/env python3
"""全项目跑 clazy（Qt 专用静态检查）并汇总告警。

机制与 run_clang_tidy.py 一致：qmake 工程没有 compile_commands.json，
从各子项目 Makefile.Debug 里解析 SOURCES / DEFINES / INCPATH，生成
clazy-standalone 能读的编译数据库。

clazy 本体装在便携版 MSYS2 里（.workbuddy/tools/msys64，clang64 环境），
不依赖系统 PATH。Qt 头是 MSVC 版，所以给 clang 显式加
--target=x86_64-pc-windows-msvc、MSVC STL 和 Windows SDK 头文件路径。

用法：
    python scripts/run_clazy.py                       # 全项目，level1
    python scripts/run_clazy.py --checks level2       # 指定检查级别
    python scripts/run_clazy.py --only src/net        # 只跑某个子目录
"""

import argparse
import json
import os
import re
import subprocess
import sys
from collections import Counter
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from run_clang_tidy import BUILD, ROOT, parse_makefile  # noqa: E402

MSYS_ROOT = ROOT / ".workbuddy" / "tools" / "msys64"
BASH = MSYS_ROOT / "usr" / "bin" / "bash.exe"
WORK = ROOT / ".workbuddy" / "clazy"
CC_PATH = WORK / "compile_commands.json"
DEFAULT_REPORT = ROOT / ".workbuddy" / "clazy_report.md"
RAW_LOG = WORK / "clazy_raw.log"

MSVC_INCLUDE = (
    r"C:\Program Files\Microsoft Visual Studio\18\Community"
    r"\VC\Tools\MSVC\14.52.37025\include"
)
SDK_ROOT = r"C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0"
SDK_INCLUDES = [MSVC_INCLUDE] + [os.path.join(SDK_ROOT, d) for d in ("ucrt", "um", "shared", "winrt")]

# 典型告警行：
#   D:\code\xxx\src\a.cpp:12:5: warning: msg [-Wclazy-qstring-arg]
DIAG_RE = re.compile(
    r"^(?P<file>.+?):(?P<line>\d+):(?P<col>\d+):\s*"
    r"(?P<severity>warning|error):\s*(?P<msg>.*?)\s*"
    r"\[-Wclazy-(?P<check>[a-zA-Z0-9_.\-]+)\]\s*$"
)


def collect_sources(only=None):
    """从 Makefile 里收集去重后的项目源文件。"""
    makefiles = sorted(set(BUILD.rglob("Makefile.Debug")) | set(BUILD.rglob("Makefile.*.Debug")))
    seen = set()
    jobs = []
    for mf in makefiles:
        sources, compile_args = parse_makefile(mf)
        for src in sources:
            norm = src.replace("\\", "/")
            if src in seen or "/build/" in norm or "/lib/" in norm:
                continue
            if only and only not in norm:
                continue
            seen.add(src)
            jobs.append((src, compile_args, mf))
    return jobs


def gen_compile_commands(jobs):
    entries = []
    for src, cargs, mf in jobs:
        # cargs 前 4 个是 run_clang_tidy.py 统一加的公共参数，这里重建顺序
        user_args = [a for a in cargs if a.startswith("-D") or a.startswith("-I")]
        arguments = [
            "clang++",
            "--target=x86_64-pc-windows-msvc",
            "-std=c++17",
            "-fsyntax-only",
            "-fms-compatibility",
            "-fms-compatibility-version=19.52",
            "-fms-extensions",
            "-Wno-unknown-warning-option",
        ]
        arguments += user_args
        for inc in SDK_INCLUDES:
            arguments += ["-isystem", inc.replace("\\", "/")]
        arguments.append(src)
        entries.append(
            {
                "directory": str(mf.parent),
                "file": src,
                "arguments": arguments,
                "output": "",
            }
        )
    WORK.mkdir(parents=True, exist_ok=True)
    CC_PATH.write_text(json.dumps(entries, ensure_ascii=False, indent=1), encoding="utf-8")
    return entries


def msys_path(path):
    """把 Windows 路径转成 MSYS bash 能 cd 进去的 /d/... 形式。"""
    p = str(path).replace("\\", "/")
    if len(p) > 1 and p[1] == ":":
        return "/" + p[0].lower() + p[2:]
    return p


def run_batch(batch, checks, idx):
    """调用 clazy-standalone 处理一批源文件，返回原始输出。"""
    rel_files = " ".join(
        '"' + os.path.relpath(s, str(ROOT)).replace("\\", "/") + '"' for s in batch
    )
    cmd = (
        f'clazy-standalone -p .workbuddy/clazy --checks={checks} '
        f'--ignore-dirs="C:\\\\Qt|Windows Kits" {rel_files}'
    )
    env = dict(os.environ, MSYSTEM="CLANG64")
    try:
        proc = subprocess.run(
            [str(BASH), "-lc", f'cd {msys_path(ROOT)} && {cmd}'],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            env=env,
            timeout=900,
        )
        return idx, proc.stdout + proc.stderr, ""
    except subprocess.TimeoutExpired:
        return idx, "", "TIMEOUT"


def rel(path):
    try:
        return os.path.relpath(path, str(ROOT)).replace("\\", "/")
    except ValueError:
        return path.replace("\\", "/")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--checks", default="level1", help="clazy 检查级别，默认 level1")
    ap.add_argument("--only", default=None, help="只跑路径里含该子串的子目录")
    ap.add_argument("--jobs", type=int, default=4, help="并发批次数")
    ap.add_argument("--batch", type=int, default=20, help="每批源文件数")
    ap.add_argument("--report", default=str(DEFAULT_REPORT), help="报告输出路径")
    args = ap.parse_args()

    if not BASH.exists():
        print(f"MSYS2 不存在: {BASH}", file=sys.stderr)
        return 1

    jobs = collect_sources(args.only)
    print(f"待检查源文件: {len(jobs)} 个（checks={args.checks}）", flush=True)
    gen_compile_commands(jobs)

    batches = [jobs[i : i + args.batch] for i in range(0, len(jobs), args.batch)]
    outputs = []
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = [
            pool.submit(run_batch, [s for s, _, _ in b], args.checks, i)
            for i, b in enumerate(batches)
        ]
        for i, fut in enumerate(as_completed(futures), 1):
            idx, out, err = fut.result()
            outputs.append((idx, out, err))
            print(f"  已完成 {i}/{len(batches)} 批", flush=True)

    outputs.sort(key=lambda x: x[0])
    raw = "\n".join(out for _, out, _ in outputs)
    RAW_LOG.write_text(raw, encoding="utf-8", newline="\n")
    errors = [(i, err) for i, _, err in outputs if err]

    root_str = str(ROOT).lower().replace("\\", "/")
    seen = set()
    diags = []
    external_count = 0
    for line in raw.splitlines():
        m = DIAG_RE.match(line.strip())
        if not m:
            continue
        path = m.group("file").replace("\\", "/")
        if not path.lower().startswith(root_str):
            external_count += 1
            continue
        key = (path, m.group("line"), m.group("col"), m.group("check"), m.group("msg"))
        if key in seen:
            continue
        seen.add(key)
        diags.append(
            {
                "file": path,
                "line": int(m.group("line")),
                "col": int(m.group("col")),
                "severity": m.group("severity"),
                "msg": m.group("msg"),
                "check": m.group("check"),
            }
        )
    diags.sort(key=lambda d: (d["file"], d["line"]))

    by_check = Counter(d["check"] for d in diags)
    by_file = Counter(d["file"] for d in diags)
    report = Path(args.report)
    report.parent.mkdir(parents=True, exist_ok=True)
    lines = [
        "# clazy 全项目告警清单",
        "",
        f"- 检查源文件：**{len(jobs)}** 个（clazy 1.17，`--checks={args.checks}`）",
        f"- 项目告警：**{len(diags)}** 条",
        f"- 第三方头文件告警：{external_count} 条（Qt/MSVC，未计入）",
        f"- 批次异常：{len(errors)} 个",
        "",
        "## 按检查项统计",
        "",
        "| 检查项 | 条数 |",
        "|---|---:|",
    ]
    for check, n in by_check.most_common():
        lines.append(f"| `clazy-{check}` | {n} |")
    lines += ["", "## 按文件统计", "", "| 文件 | 条数 |", "|---|---:|"]
    for f, n in by_file.most_common():
        lines.append(f"| `{rel(f)}` | {n} |")
    lines += ["", "## 告警明细", ""]
    for d in diags:
        lines.append(
            f"- `{rel(d['file'])}:{d['line']}:{d['col']}` **{d['severity']}** "
            f"`clazy-{d['check']}` — {d['msg']}"
        )
    if errors:
        lines += ["", "## 批次异常", ""]
        for idx, err in errors:
            lines.append(f"- 第 {idx + 1} 批 — {err}")

    report.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"\n报告已写入: {report}", flush=True)
    print(f"项目告警 {len(diags)} 条，涉及 {len(by_check)} 类检查、{len(by_file)} 个文件", flush=True)
    for check, n in by_check.most_common(15):
        print(f"  {n:4d}  clazy-{check}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
