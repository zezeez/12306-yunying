#!/usr/bin/env python3
"""全项目跑 clang-tidy 并汇总告警。

项目是 qmake 工程，没有 compile_commands.json。本脚本从各子项目的
Makefile.Debug 里解析 SOURCES / DEFINES / INCPATH，转成 clang-tidy
能用的 GCC 风格参数，逐文件运行后按检查项与文件汇总告警。

用法：
    python scripts/run_clang_tidy.py                 # 全项目
    python scripts/run_clang_tidy.py --only src/net  # 只跑某个子目录
    python scripts/run_clang_tidy.py --report out.md # 指定报告路径
"""

import argparse
import os
import re
import shlex
import subprocess
import sys
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build" / "Desktop_Qt_6_12_1_MSVC2022_64bit_Debug"
CLANG_TIDY = Path(
    r"C:\Program Files\Microsoft Visual Studio\18\Community"
    r"\VC\Tools\LLVM\x64\bin\clang-tidy.exe"
)
DEFAULT_REPORT = ROOT / ".workbuddy" / "clang_tidy_report.md"

# 告警行： file:line:col: warning: msg [check-name]
DIAG_RE = re.compile(
    r"^(.+?):(\d+):(\d+):\s*(warning|error):\s*(.*?)\s*\[([a-zA-Z0-9_.\-]+)\]\s*$"
)


def make_var(lines, name):
    """取 Makefile 里某个变量的值，拼接反斜杠续行。"""
    pattern = re.compile(r"^" + re.escape(name) + r"\s*=")
    for i, line in enumerate(lines):
        if pattern.match(line):
            buf = line.split("=", 1)[1].strip()
            j = i + 1
            while buf.endswith("\\"):
                buf = buf[:-1].rstrip() + " " + (lines[j].strip() if j < len(lines) else "")
                j += 1
            return buf
    return ""


def abs_path(p, base):
    p = p.strip().replace("\\", "/")
    if not p:
        return None
    path = Path(p)
    if not path.is_absolute():
        path = base / path
    return str(path.resolve())


def parse_makefile(mf):
    """解析一个 Makefile.Debug，返回 (源文件列表, 编译参数列表)。"""
    lines = mf.read_text(encoding="utf-8", errors="replace").splitlines()
    base = mf.parent

    sources = [abs_path(s, base) for s in make_var(lines, "SOURCES").split()]
    sources = [s for s in sources if s and s.endswith(".cpp") and Path(s).exists()]

    # DEFINES 里带引号的宏（QT_TESTCASE_BUILDDIR）用 shlex 处理
    defines = shlex.split(make_var(lines, "DEFINES"))

    # INCPATH / SOURCES 里的反斜杠是路径分隔符，不能交给 shlex（会吃掉）
    incpath = []
    for token in make_var(lines, "INCPATH").split():
        if token.startswith("-I"):
            incpath.append("-I" + abs_path(token[2:], base))
        else:
            incpath.append(token)

    args = ["-std=c++17", "-fsyntax-only", "-fms-compatibility", "-Wno-unknown-warning-option"]
    args += defines + incpath
    return sources, args


# --fix 模式下只让 clang-tidy 自动修这些有稳定 FixIt 的检查项。
# 其余（easily-swappable / throwing-static-init / clang-analyzer 等）无 FixIt 或需人工判断。
FIX_CHECKS = ",".join([
    "readability-braces-around-statements",
    "readability-const-return-type",
    "readability-container-size-empty",
    "bugprone-narrowing-conversions",
    "bugprone-implicit-widening-of-multiplication-result",
    "bugprone-macro-parentheses",
    "modernize-use-nullptr",
    "modernize-use-override",
    "performance-unnecessary-value-param",
    "performance-unnecessary-copy-initialization",
    "performance-no-automatic-move",
    "performance-enum-size",
])


def tidy_one(src, args, fix=False):
    """对单个源文件跑 clang-tidy，返回 (源文件, 诊断列表, 错误文本)。"""
    cmd = [str(CLANG_TIDY), src, "--quiet"]
    if fix:
        cmd += ["--fix", f"--checks={FIX_CHECKS}"]
    cmd += ["--"] + args
    try:
        proc = subprocess.run(
            cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=180
        )
    except subprocess.TimeoutExpired:
        return src, [], "TIMEOUT"
    diags = []
    for line in proc.stdout.splitlines() + proc.stderr.splitlines():
        m = DIAG_RE.match(line.strip())
        if m:
            diags.append(
                {
                    "file": m.group(1),
                    "line": int(m.group(2)),
                    "col": int(m.group(3)),
                    "severity": m.group(4),
                    "msg": m.group(5),
                    "check": m.group(6),
                }
            )
    err = ""
    for line in proc.stdout.splitlines() + proc.stderr.splitlines():
        if "Error while processing" in line or "fatal error:" in line:
            err = line.strip()
            break
    return src, diags, err


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", default=None, help="只跑路径里含该子串的子项目")
    ap.add_argument("--report", default=str(DEFAULT_REPORT), help="报告输出路径")
    ap.add_argument("--jobs", type=int, default=4, help="并发数")
    ap.add_argument("--cache", default=None, help="诊断原始 JSON 缓存路径")
    ap.add_argument("--from-cache", action="store_true", help="从缓存重新生成报告，不重跑")
    ap.add_argument("--fix", action="store_true", help="自动应用有 FixIt 的修复（顺序执行）")
    args = ap.parse_args()

    if not CLANG_TIDY.exists():
        print(f"clang-tidy 不存在: {CLANG_TIDY}", file=sys.stderr)
        return 1

    # 主项目是 Makefile.<target>.Debug，测试项目是 Makefile.Debug
    makefiles = sorted(set(BUILD.rglob("Makefile.Debug")) | set(BUILD.rglob("Makefile.*.Debug")))
    jobs = []
    for mf in makefiles:
        sources, compile_args = parse_makefile(mf)
        for src in sources:
            norm = src.replace("\\", "/")
            # 跳过 moc/qrc 生成文件与 lib/ 第三方库
            if "/build/" in norm or "/lib/" in norm:
                continue
            if args.only and args.only not in norm:
                continue
            jobs.append((src, compile_args, mf))

    print(f"子项目 Makefile: {len(makefiles)} 个，待检查源文件: {len(jobs)} 个", flush=True)

    if args.fix:
        # 同一源文件可能出现在多个子项目的 Makefile 里，按路径去重；
        # --fix 会改写源文件，必须顺序执行避免并发写冲突。
        seen_src = set()
        fix_jobs = []
        for src, cargs, _mf in jobs:
            if src in seen_src:
                continue
            seen_src.add(src)
            fix_jobs.append((src, cargs))
        print(f"自动修复模式：{len(fix_jobs)} 个源文件（顺序执行）", flush=True)
        errs = []
        for i, (src, cargs) in enumerate(fix_jobs, 1):
            _, _, err = tidy_one(src, cargs, fix=True)
            if err:
                errs.append((src, err))
            if i % 20 == 0:
                print(f"  已处理 {i}/{len(fix_jobs)}", flush=True)
        print(f"\n自动修复完成：{len(fix_jobs)} 个文件，异常 {len(errs)} 个", flush=True)
        for src, err in errs:
            print(f"  {src} — {err}", flush=True)
        print("请重新运行（不带 --fix）生成修复后的报告。", flush=True)
        return 0

    report = Path(args.report)
    cache_path = Path(args.cache) if args.cache else report.parent / "clang_tidy_raw.json"
    if args.from_cache:
        import json

        cached = json.loads(cache_path.read_text(encoding="utf-8"))
        all_diags = cached["diags"]
        errors = [tuple(e) for e in cached["errors"]]
        print(f"从缓存读取 {len(all_diags)} 条诊断（{len(jobs)} 个源文件）", flush=True)
    else:
        all_diags = []
        errors = []
        done = 0
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            futures = {pool.submit(tidy_one, s, a): (s, mf) for s, a, mf in jobs}
            for fut in as_completed(futures):
                src, mf = futures[fut]
                try:
                    _, diags, err = fut.result()
                except Exception as exc:  # noqa: BLE001
                    err = f"EXCEPTION: {exc}"
                    diags = []
                all_diags.extend(diags)
                if err:
                    errors.append((src, err))
                done += 1
                if done % 20 == 0:
                    print(f"  已处理 {done}/{len(jobs)}", flush=True)
        import json

        cache_path.parent.mkdir(parents=True, exist_ok=True)
        cache_path.write_text(
            json.dumps({"diags": all_diags, "errors": errors}, ensure_ascii=False), encoding="utf-8"
        )

    # 去重（同一行可能在不同子项目里被重复分析）
    seen = set()
    unique = []
    external = []
    root_str = str(ROOT).lower()
    for d in all_diags:
        key = (d["file"], d["line"], d["col"], d["check"], d["msg"])
        if key in seen:
            continue
        seen.add(key)
        # 项目外的告警（Qt/MSVC 头文件等第三方）单列，不混入项目清单
        if not d["file"].lower().startswith(root_str):
            external.append(d)
        else:
            unique.append(d)
    unique.sort(key=lambda d: (d["file"], d["line"]))
    external.sort(key=lambda d: (d["file"], d["line"]))

    def rel(path):
        # 跨盘时 relpath 会抛异常，直接返回原路径
        try:
            return os.path.relpath(path, str(ROOT)).replace("\\", "/")
        except ValueError:
            return path.replace("\\", "/")

    by_check = Counter(d["check"] for d in unique)
    by_file = Counter(d["file"] for d in unique)

    report.parent.mkdir(parents=True, exist_ok=True)
    lines = [
        "# clang-tidy 全项目告警清单",
        "",
        f"- 检查源文件：**{len(jobs)}** 个（项目配置 `.clang-tidy`）",
        f"- 项目告警：**{len(unique)}** 条（warning {sum(1 for d in unique if d['severity']=='warning')} / "
        f"error {sum(1 for d in unique if d['severity']=='error')}）",
        f"- 第三方头文件告警：{len(external)} 条（Qt/MSVC 头文件，非项目代码，未列入清单）",
        f"- 处理异常：**{len(errors)}** 个",
        "",
        "## 按检查项统计",
        "",
        "| 检查项 | 条数 |",
        "|---|---:|",
    ]
    for check, n in by_check.most_common():
        lines.append(f"| `{check}` | {n} |")

    lines += ["", "## 按文件统计", "", "| 文件 | 条数 |", "|---|---:|"]
    for f, n in by_file.most_common():
        lines.append(f"| `{rel(f)}` | {n} |")

    lines += ["", "## 告警明细", ""]
    for d in unique:
        lines.append(
            f"- `{rel(d['file'])}:{d['line']}:{d['col']}` **{d['severity']}** "
            f"`{d['check']}` — {d['msg']}"
        )

    if external:
        ext_by_check = Counter(d["check"] for d in external)
        lines += ["", "## 第三方头文件告警（未计入）", ""]
        lines.append(f"共 {len(external)} 条，按检查项：")
        for check, n in ext_by_check.most_common():
            lines.append(f"- `{check}` — {n} 条")

    if errors:
        lines += ["", "## 处理异常", ""]
        for src, err in errors:
            lines.append(f"- `{rel(src)}` — {err}")

    report.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"\n报告已写入: {report}", flush=True)
    print(f"告警 {len(unique)} 条，涉及 {len(by_check)} 类检查、{len(by_file)} 个文件", flush=True)
    print("\n按检查项 TOP 10:")
    for check, n in by_check.most_common(10):
        print(f"  {n:4d}  {check}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
