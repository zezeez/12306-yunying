#!/usr/bin/env python3
"""守住 R2-P1-03：安装根目录避开只读程序目录，备份中止必须恢复。

检查项：
  1. update_install.h 提供 InstallRootLayout 与可注入 userDataRoot 的重载；
  2. update_install.cpp 按 Linux AppImage / macOS .app 选择用户可写目录，
     默认 Windows 仍保持版本目录父级；
  3. 备份建立后的中止路径调用 restoreBackup()；
  4. 单测覆盖三种布局与中止恢复。

用法：python scripts/check_install_root.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path


def findings(root: Path) -> list[str]:
    problems: list[str] = []
    header = root / "include" / "core" / "update" / "update_install.h"
    cpp = root / "src" / "core" / "update" / "update_install.cpp"
    test = root / "tests" / "core" / "updateinstall" / "tst_update_install.cpp"

    if not header.exists():
        problems.append("include/core/update/update_install.h 不存在")
    else:
        text = header.read_text(encoding="utf-8")
        for token in ("enum class InstallRootLayout", "VersionedSibling",
                      "AppImageUserData", "MacAppSupport", "userDataRoot"):
            if token not in text:
                problems.append(f"update_install.h 缺少 {token}")

    if not cpp.exists():
        problems.append("src/core/update/update_install.cpp 不存在")
    else:
        text = cpp.read_text(encoding="utf-8")
        for token in ("Q_OS_LINUX", "APPIMAGE", "Q_OS_MACOS",
                      ".app/Contents/MacOS", "QStandardPaths::writableLocation",
                      "restoreBackup"):
            if token not in text:
                problems.append(f"update_install.cpp 缺少 {token}")
        # 备份建立后的两个中止点都必须先恢复旧目录。
        for marker in ("同卷 rename 是原子的", "跨卷：退化成逐文件拷贝"):
            pos = text.find(marker)
            segment = text[pos:pos + 180] if pos >= 0 else ""
            if "restoreBackup()" not in segment:
                problems.append(f"update_install.cpp: {marker} 后的中止未恢复备份")

    if not test.exists():
        problems.append("tst_update_install.cpp 不存在")
    else:
        text = test.read_text(encoding="utf-8")
        for token in ("installRootLayoutsAvoidReadOnlyAppDirs",
                      "publishAbortAfterBackupRestoresOldVersion"):
            if token not in text:
                problems.append(f"tst_update_install.cpp 缺少用例 {token}")

    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description="校验安装根目录跨平台布局")
    parser.add_argument("--root", default=None, help="仓库根目录（默认按本脚本位置推断）")
    args = parser.parse_args()
    script_dir = Path(__file__).resolve().parent
    root = Path(args.root).resolve() if args.root else script_dir.parent

    problems = findings(root)
    if problems:
        for p in problems:
            print(p, file=sys.stderr)
        return 1
    print("install root OK: AppImage/macOS user data + abort restore")
    return 0


if __name__ == "__main__":
    sys.exit(main())
