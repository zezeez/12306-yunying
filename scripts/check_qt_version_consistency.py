#!/usr/bin/env python3
"""Qt 版本单一来源门禁（TC-3）。

docs/qt-toolchain.md 是 Qt / MinGW 版本的唯一事实源。本门禁校验：
  1. 两个 workflow（build.yml / release.yml）的 install-qt-action version
     与单一来源里的「CI 目标版本」一致；
  2. README 环境表同时列出 CI 目标版本与本地已验证版本；
  3. build.sh 不再硬编码 C:/Qt/<版本> 形式的默认路径。

任一处漂移即失败，防止 CI / 脚本 / README 三处版本再次分叉。

用法：
    python scripts/check_qt_version_consistency.py [--root DIR]
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE = "docs/qt-toolchain.md"

VERSION_RE = re.compile(r"\|\s*Qt（CI 目标版本）\s*\|\s*`([^`]+)`")
LOCAL_QT_RE = re.compile(r"\|\s*Qt（本地已验证版本）\s*\|\s*`([^`]+)`")
WORKFLOW_VERSION_RE = re.compile(r"version:\s*['\"]?([\d.]+)['\"]?")


def findings_for(root: Path) -> list[str]:
    out: list[str] = []
    source = root / SOURCE
    if not source.exists():
        return [f"缺少版本单一来源：{SOURCE}"]
    text = source.read_text(encoding="utf-8", errors="replace")
    m_ci = VERSION_RE.search(text)
    m_local = LOCAL_QT_RE.search(text)
    if not m_ci:
        return [f"{SOURCE} 未声明「Qt（CI 目标版本）」"]
    ci_version = m_ci.group(1)
    local_version = m_local.group(1) if m_local else ci_version

    # workflow 版本校验（只看 install-qt-action 的 version 行）。
    for wf in ("build.yml", "release.yml"):
        path = root / ".github" / "workflows" / wf
        if not path.exists():
            out.append(f"缺少 workflow：.github/workflows/{wf}")
            continue
        found = WORKFLOW_VERSION_RE.findall(path.read_text(encoding="utf-8", errors="replace"))
        # workflow 里可能有提取版本号脚本里的 version= 字样，只比对 install-qt 的数字版本。
        bad = [v for v in found if re.fullmatch(r"\d+\.\d+\.\d+", v) and v != ci_version]
        if bad:
            out.append(f".github/workflows/{wf} 版本 {bad} 与单一来源 {ci_version} 不一致")

    # README 版本表校验。
    readme = root / "README.md"
    if readme.exists():
        rtext = readme.read_text(encoding="utf-8", errors="replace")
        if ci_version not in rtext or local_version not in rtext:
            out.append(f"README.md 环境表未同时列出 CI 版本 {ci_version} 与本地版本 {local_version}")

    # build.sh 不得再硬编码版本路径默认值。
    build = root / "scripts" / "build.sh"
    if build.exists():
        btext = build.read_text(encoding="utf-8", errors="replace")
        hardcoded = re.findall(r"QT_DIR:-?=.*?C:/Qt/\d", btext)
        if hardcoded:
            out.append("scripts/build.sh 仍硬编码 Qt 版本路径默认值（应从 PATH 探测）")

    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=str(ROOT))
    args = ap.parse_args()
    root = Path(args.root).resolve()
    findings = findings_for(root)
    if findings:
        print("Qt 版本一致性门禁不过：")
        for item in findings:
            print(f"  {item}")
        return 1
    print(f"OK: Qt 版本单一来源一致（见 {SOURCE}）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
