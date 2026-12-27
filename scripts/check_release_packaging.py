#!/usr/bin/env python3
"""守住 F18 / N51 / N53：发布包助手齐全，且产物路径与解压器来源正确。

评审第三轮 F18：发布工作流只复制主程序（yuny / yuny.exe / yuny.app），
cdnproxy（本地 CONNECT 代理助手）与 7za（更新解压助手）都不进发布包。
两者都由代码按「主程序所在目录」查找（upgrademanager / cdn::Controller），
缺任何一个都会让发行版相应功能静默不可用。

N51：Linux AppImage 曾写死 `cp src/app/release/yuny`，但 app.pro 未设
DESTDIR，单配置 Unix 构建产物在 `src/app/yuny`，cp 必失败使流水线中止。
必须用 find 定位真实产物并 test -n 失败即退出，不接受写死 release 路径。

N53：Linux/macOS 曾用 `command -v 7z || command -v 7za` 选中系统 p7zip 的
包装脚本（内部 exec /usr/lib/p7zip/7z）复制进包；用户机器无系统 p7zip 时
更新解压必失败。必须下载官方静态二进制并跑真实 `7za x` 冒烟。

本门禁静态校验 .github/workflows/release.yml：
  1. 三个平台 job 段都拷贝 cdnproxy 与 7za，并对缺失产物 fail-fast（F18/F40）；
  2. 每个打包 job 在本 job checkout 上复读 scripts/run_gates.py（F40）；
  3. Linux 段用 find + test -n 定位 yuny，不出现写死的 release/yuny cp（N51）；
  4. Linux/macOS 解压器来自官方 7-Zip 归档下载，不出现 `command -v 7z...` 复制
     包装脚本，且含真实 `7za x` 冒烟（N53）；
  5. 三个平台均把 music/ 复制到 applicationDirPath() 对应的 music/ 目录并对缺失
     preset0.mp3 fail-fast（预设提示音乐在包里可用）。
同时校验 upgrademanager.cpp 确实按程序目录查找 7za。

用法：python scripts/check_release_packaging.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

# (显示名, job 起始标记, 该段必须出现的 token)
PLATFORM_RULES = [
    ("Linux", "build-and-publish-linux-appimage:",
     ["cdnproxy", "7za", "test -n", "exit 1", "python3 scripts/run_gates.py",
      "cp -r music/. AppDir/usr/bin/music/", "AppDir/usr/bin/music/preset0.mp3"]),
    ("Windows", "build-and-publish-windows:",
     ["cdnproxy.exe", "7za.exe", "throw", "python scripts/run_gates.py",
      'Copy-Item "music" "$pkg\\music" -Recurse', 'Test-Path "$pkg\\music\\preset0.mp3"']),
    ("macOS", "build-and-publish-macos:",
     ["cdnproxy", "7za", "test -n", "python3 scripts/run_gates.py",
      'cp -r music/. "$MACOS_DIR/music/"', 'test -f "$MACOS_DIR/music/preset0.mp3"']),
]


def _segment(text: str, job_marker: str) -> str:
    """取某个 job 从标记到下一个 job 定义之间的文本。"""
    start = text.find(job_marker)
    if start < 0:
        return ""
    tail = text[start + len(job_marker):]
    nxt = tail.find("\n  build-and-publish-")
    return tail[:nxt] if nxt > 0 else tail


def _findings(text: str) -> list[str]:
    problems: list[str] = []

    for name, job_marker, required in PLATFORM_RULES:
        seg = _segment(text, job_marker)
        if not seg:
            problems.append(f"release.yml: 找不到 {name} job ({job_marker})")
            continue
        for token in required:
            if token not in seg:
                problems.append(
                    f"release.yml {name} 打包段缺少 {token!r}（发布包会漏助手）"
                )

    # N51：Linux 主程序必须 find 定位、失败即退出，且不得写死 release/yuny。
    linux = _segment(text, "build-and-publish-linux-appimage:")
    if linux:
        if "src/app/release/yuny" in linux:
            problems.append(
                "release.yml Linux 段写死 src/app/release/yuny（实际产物在 src/app/yuny，cp 必失败，N51）"
            )
        if "-name yuny" not in linux or "-perm -u+x" not in linux:
            problems.append(
                "release.yml Linux 段未用 find + -name yuny/-perm -u+x 定位主程序（N51）"
            )
        if 'test -n "$YUNY_BIN"' not in linux:
            problems.append(
                "release.yml Linux 段缺少 test -n \"$YUNY_BIN\" fail-fast（N51）"
            )

    # N53：Linux/macOS 解压器必须来自官方静态归档下载 + 真实 7za x 冒烟，
    # 不得用 `command -v 7z`/`command -v 7za` 复制系统包装脚本。
    for name, job_marker in (("Linux", "build-and-publish-linux-appimage:"),
                             ("macOS", "build-and-publish-macos:")):
        seg = _segment(text, job_marker)
        if not seg:
            continue
        if "command -v 7z" in seg:
            problems.append(
                f"release.yml {name} 段用 command -v 7z 复制系统 p7zip 包装脚本（N53）"
            )
        if "github.com/ip7z/7zip/releases" not in seg:
            problems.append(
                f"release.yml {name} 段未下载官方独立 7-Zip 二进制（N53）"
            )
        if "7za x" not in seg or "N53-smoke" not in seg:
            problems.append(
                f"release.yml {name} 段缺少真实 7za x 解压冒烟（N53）"
            )

    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description="校验发布包助手与产物路径")
    parser.add_argument("--root", default=None, help="仓库根目录（默认按本脚本位置推断）")
    args = parser.parse_args()

    script_dir = Path(__file__).resolve().parent
    root = Path(args.root).resolve() if args.root else script_dir.parent
    release_yml = root / ".github" / "workflows" / "release.yml"
    upgrade_cpp = root / "src" / "app" / "services" / "upgrademanager.cpp"

    problems: list[str] = []

    if not release_yml.exists():
        print(f"找不到发布工作流：{release_yml}", file=sys.stderr)
        return 1
    text = release_yml.read_text(encoding="utf-8")
    problems.extend(_findings(text))

    if upgrade_cpp.exists():
        upgrade = upgrade_cpp.read_text(encoding="utf-8")
        if "7za" not in upgrade or "applicationDirPath" not in upgrade:
            problems.append("upgrademanager.cpp: 未发现按程序目录查找 7za 的逻辑")
    else:
        problems.append("upgrademanager.cpp 不存在，无法校验 7za 查找逻辑")

    if problems:
        for p in problems:
            print(p, file=sys.stderr)
        return 1

    print("release packaging OK: cdnproxy + 7za + music presets present, yuny/7za sources correct")
    return 0


if __name__ == "__main__":
    sys.exit(main())
