#!/usr/bin/env python3
"""L73：ARCHITECTURE.md 第 3 节测试数量与套件清单须引用权威源，不写死数量/旧路径。

事实来源：
- 套件清单与套件数：tests/tests.pro 的 SUBDIRS（汇总在 docs/PROJECT_STATUS.md）；
- 单套用例数：各测试源码的 QtTest 槽声明。

第 3 节之外的“批次验证记录”属于历史日志（如文档头的数字声明所述），不在本门禁扫描范围内。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

FIXED_COUNT_RE = re.compile(r"(?:\d+|[一二三四五六七八九十]+)\s*套(?:测试|件)")


def section3(text: str) -> str:
    m = re.search(r"^##\s*3\.\s*测试\s*$([\s\S]*?)(?=^##\s)", text, re.MULTILINE)
    return m.group(1) if m else ""


def check_text(text: str) -> list[str]:
    sec = section3(text)
    if not sec:
        return ["docs/ARCHITECTURE.md: 找不到 ## 3. 测试 小节"]
    problems: list[str] = []
    if FIXED_COUNT_RE.search(sec):
        problems.append("ARCHITECTURE.md §3: 不得写死测试套件套数（应引用 tests/tests.pro SUBDIRS）")
    if "八套" in sec:
        problems.append("ARCHITECTURE.md §3: 残留“八套测试”旧表述")
    for token in ("tests/tests.pro", "SUBDIRS", "docs/PROJECT_STATUS.md"):
        if token not in sec:
            problems.append(f"ARCHITECTURE.md §3: 缺少权威源引用 {token}（L73）")
    # 旧的分层前测试路径（tests/parser 等已迁到 tests/core/ 或 tests/app/），
    # 手写目录清单一旦与目录迁移脱节就会误导读者。
    for stale in ("`tests/parser`", "`tests/orderflow`", "`tests/description`",
                  "`tests/config`", "`tests/analysis`"):
        if stale in sec:
            problems.append(f"ARCHITECTURE.md §3: 残留旧测试路径 {stale}，请改引用 tests/tests.pro")
    return problems


def selftest() -> bool:
    ok = True
    good = (
        "# 架构\n\n## 3. 测试\n\n运行 tests/tests.pro 的 SUBDIRS 声明套件，"
        "当前数量见 docs/PROJECT_STATUS.md。\n\n## 4. 线程模型\n"
    )
    if check_text(good):
        print("SELFTEST: good docs flagged")
        ok = False
    cases = [
        good.replace("SUBDIRS 声明套件", "SUBDIRS 声明套件，会依次构建八套测试"),
        good.replace("tests/tests.pro", "tests/").replace("SUBDIRS", "清单"),
        good.replace("运行 ", "运行 `tests/parser`："),
    ]
    for i, bad in enumerate(cases):
        if not check_text(bad):
            print(f"SELFTEST: bad case {i} not caught")
            ok = False
    return ok


def main() -> int:
    parser = argparse.ArgumentParser(description="检查 ARCHITECTURE.md 测试清单引用")
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent),
                        help="仓库根目录（fixture/异根模式必填）")
    parser.add_argument("--selftest", action="store_true", help="仅运行负向自检")
    args = parser.parse_args()
    if args.selftest:
        return 0 if selftest() else 1
    if not selftest():
        return 1
    root = Path(args.root).resolve()
    problems = check_text((root / "docs" / "ARCHITECTURE.md").read_text(encoding="utf-8"))
    if problems:
        for p in problems:
            print("FAIL:", p)
        return 1
    print("OK: ARCHITECTURE.md §3 测试清单引用权威源，无写死套数或旧路径")
    return 0


if __name__ == "__main__":
    sys.exit(main())
