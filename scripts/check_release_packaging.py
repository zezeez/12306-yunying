#!/usr/bin/env python3
"""守住 F18：发布包必须包含 cdnproxy 与 7za 两个助手二进制。

评审第三轮 F18：发布工作流只复制主程序（yuny / yuny.exe / yuny.app），
cdnproxy（本地 CONNECT 代理助手）与 7za（更新解压助手）都不进发布包。
两者都由代码按「主程序所在目录」查找（upgrademanager / cdn::Controller），
缺任何一个都会让发行版相应功能静默不可用。

本门禁静态校验 .github/workflows/release.yml 三个平台 job 段都：
  1. 拷贝 cdnproxy（Windows: cdnproxy.exe，Linux/macOS: cdnproxy）；
  2. 拷贝 7za（Windows: 7za.exe，Linux/macOS: 7za）；
  3. 对缺失产物做 fail-fast（test/throw），不允许静默漏包；
  4. F40：在本 job 的 checkout 上复读 scripts/run_gates.py，不能只靠
     verify job——手动重发旧 tag 时 verify 与打包 checkout 可能不同源。
同时校验 upgrademanager.cpp 确实按程序目录查找 7za——防止「打包了但
代码换个地方找」的新漂移。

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
     ["cdnproxy", "7za", "test -n", "exit 1", "python3 scripts/run_gates.py"]),
    ("Windows", "build-and-publish-windows:",
     ["cdnproxy.exe", "7za.exe", "throw", "python scripts/run_gates.py"]),
    ("macOS", "build-and-publish-macos:",
     ["cdnproxy", "7za", "test -n", "python3 scripts/run_gates.py"]),
]


def main() -> int:
    parser = argparse.ArgumentParser(description="校验发布包含 cdnproxy 与 7za")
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

    for name, job_marker, required in PLATFORM_RULES:
        start = text.find(job_marker)
        if start < 0:
            problems.append(f"release.yml: 找不到 {name} job ({job_marker})")
            continue
        # 段尾：下一个 job 定义或文件末尾。
        tail = text[start + len(job_marker):]
        nxt = tail.find("\n  build-and-publish-")
        segment = tail[:nxt] if nxt > 0 else tail
        for token in required:
            if token not in segment:
                problems.append(
                    f"release.yml {name} 打包段缺少 {token!r}（发布包会漏助手）"
                )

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

    print("release packaging OK: cdnproxy + 7za present in all 3 platforms")
    return 0


if __name__ == "__main__":
    sys.exit(main())
