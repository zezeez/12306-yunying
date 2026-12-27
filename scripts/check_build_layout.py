#!/usr/bin/env python3
"""守住 P3-04：构建产物布局不再污染仓库、测试不重复编译库、头登记完整。

检查项：
  1. cdnproxy 的 DESTDIR 跟随 shadowed(src/app)，不再写死 $$OUT_PWD/../app；
     Windows 的 debug_and_release 还要进 debug/release 子目录。
  2. tests/core/sm4/sm4.pro 复用 tests/testcase.pri，不再自带
     lib/sm4/src/sm4.cpp / lib/base64/src/base64.cpp（corelib 已只编一次）。
  3. src/core/corelib.pro 的 HEADERS 覆盖 include/core 下全部 .h。
  4. app/shell/mainwindow.h 不再 include 未使用的 <QtNetwork/QNetworkReply>。

用法：python scripts/check_build_layout.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def findings(root: Path) -> list[str]:
    problems: list[str] = []

    cdn = root / "cdnproxy" / "cdnproxy.pro"
    if not cdn.exists():
        problems.append("cdnproxy/cdnproxy.pro 不存在")
    else:
        text = cdn.read_text(encoding="utf-8")
        if "$$OUT_PWD/../app" in text:
            problems.append("cdnproxy.pro 仍写死 DESTDIR=$$OUT_PWD/../app（源内构建污染仓库 app/）")
        if "$$shadowed($$PWD/../src/app)" not in text:
            problems.append("cdnproxy.pro 未用 shadowed(src/app) 对齐主程序产物目录")
        if ("contains(CONFIG, debug_and_release)" not in text
                or "DESTDIR = $$APP_OUT_DIR/debug" not in text
                or "DESTDIR = $$APP_OUT_DIR/release" not in text):
            problems.append("cdnproxy.pro 缺少 Windows debug_and_release 的 DESTDIR 分流")
        if "else: DESTDIR = $$APP_OUT_DIR" not in text:
            problems.append("cdnproxy.pro 单配置构建须把 cdnproxy 放到 $$APP_OUT_DIR（与主程序同目录）")

    sm4 = root / "tests" / "core" / "sm4" / "sm4.pro"
    if not sm4.exists():
        problems.append("tests/core/sm4/sm4.pro 不存在")
    else:
        text = sm4.read_text(encoding="utf-8")
        if "include(../../testcase.pri)" not in text:
            problems.append("sm4.pro 未复用 tests/testcase.pri")
        for src in ("lib/sm4/src/sm4.cpp", "lib/base64/src/base64.cpp"):
            if src in text:
                problems.append(f"sm4.pro 重复编译 {src}（corelib 已统一编译）")

    corelib = root / "src" / "core" / "corelib.pro"
    if not corelib.exists():
        problems.append("src/core/corelib.pro 不存在")
    else:
        text = corelib.read_text(encoding="utf-8")
        listed = set(re.findall(r"\.\./\.\./include/(core/[\w/\-]+\.h)", text))
        include_root = root / "include"
        all_headers = {
            str(p.relative_to(include_root)).replace("\\", "/")
            for p in (include_root / "core").rglob("*.h")
        } if include_root.exists() else set()
        missing = sorted(all_headers - listed)
        if missing:
            problems.append("corelib.pro HEADERS 漏登记: " + ", ".join(missing))

    applib = root / "src" / "applib" / "applib.pro"
    if not applib.exists():
        problems.append("src/applib/applib.pro 不存在（app 层静态库唯一编译归属）")
    else:
        applib_text = applib.read_text(encoding="utf-8")
        for token in ("controllers/queryrequestbuilder.cpp", "shell/mainwindow.cpp",
                      "views/dialogs/settingdialog.cpp"):
            if token not in applib_text:
                problems.append(f"applib.pro 未收录 {token}")
        yunying_pro = (root / "yunying.pro").read_text(encoding="utf-8") if (root / "yunying.pro").exists() else ""
        if "applib" not in yunying_pro:
            problems.append("yunying.pro SUBDIRS 未接入 applib")
        # 测试目标与 testcase.pri 不得再直接编译 src/app 下的实现文件（组合根测试除外）
        test_files = [root / "tests/testcase.pri"] + list((root / "tests").rglob("*.pro"))
        for pro_file in test_files:
            text = pro_file.read_text(encoding="utf-8", errors="replace")
            for hit in re.findall(r"[\w./$-]*src/app/[\w./-]+\.cpp", text):
                problems.append(
                    f"{pro_file.relative_to(root)} 重复编译 {hit}（应由 applib 统一提供）")

    mainwindow_h = root / "include" / "app" / "shell" / "mainwindow.h"
    if mainwindow_h.exists():
        text = mainwindow_h.read_text(encoding="utf-8")
        if "QtNetwork/QNetworkReply" in text:
            problems.append("mainwindow.h 仍 include 未使用的 <QtNetwork/QNetworkReply>")

    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description="校验构建布局与头文件登记")
    parser.add_argument("--root", default=None, help="仓库根目录（默认按本脚本位置推断）")
    args = parser.parse_args()
    script_dir = Path(__file__).resolve().parent
    root = Path(args.root).resolve() if args.root else script_dir.parent

    problems = findings(root)
    if problems:
        for p in problems:
            print(p, file=sys.stderr)
        return 1
    print("build layout OK: cdnproxy/sm4/corelib/mainwindow")
    return 0


if __name__ == "__main__":
    sys.exit(main())
