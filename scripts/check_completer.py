#!/usr/bin/env python3
"""守住站名补全器的结构不变量。

修复前的 InputCompleter 每实例持有三张 65536 项固定数组，并用按字节计数的
keyWordStack 做回退；同时 QCompleter 的默认二次过滤与自定义过滤叠加。
这里把"不要回潮"的几条硬约束固定下来：

  * 补全面不得再出现固定宽表与回退栈；
  * InputCompleter 必须禁用拷贝/移动，并显式使用 UnfilteredPopupCompletion；
  * 输入法预编辑必须经 preeditString 进入重算入口；
  * 使用次数统计不得在 record() 里整表落盘：只改内存 + 安排空闲提交，
    条目数有上限并按最久未用淘汰（L2）。

用法：
    python scripts/check_completer.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

FORBIDDEN: dict[str, list[tuple[str, str]]] = {
    "include/app/views/widgets/completeredit.h": [
        (r"\bInputCompleterData\b", "旧的补全数据类"),
        (r"\bstationData\b", "旧的 QSharedData 包装"),
        (r"\bQStack\b", "按字节计数的回退栈"),
        (r"\bMAX_ALPHA_NUM\b", "旧的常量宏"),
        (r"operator\s*=", "InputCompleter 的值语义赋值"),
    ],
    "src/app/views/widgets/completeredit.cpp": [
        (r"\bSTATIONL[12]COUNT\b", "固定宽表的下标宏"),
        (r"\b65536\b", "固定宽表容量"),
        (r"\bmetaFilter\b", "旧的重复候选生成器"),
    ],
    "src/app/presentation/station_completion_index.cpp": [
        (r"\b65536\b", "固定宽表容量"),
    ],
}

REQUIRED: dict[str, list[tuple[str, str]]] = {
    "include/app/views/widgets/completeredit.h": [
        (r"Q_DISABLE_COPY_MOVE\s*\(\s*InputCompleter\s*\)", "禁用拷贝/移动"),
        (r"stationActivated", "选中候选后的使用次数上报"),
    ],
    "src/app/views/widgets/completeredit.cpp": [
        (r"UnfilteredPopupCompletion", "关闭 QCompleter 二次过滤"),
        (r"preeditString", "输入法预编辑入口"),
        (r"noteActivated", "候选上报入口"),
    ],
    "include/app/presentation/station_completion_index.h": [
        (r"StationCompletionCandidate", "带权重的候选项类型"),
        (r"int weight\s*=", "候选权重字段"),
        (r"applyUsage", "使用次数刷新入口"),
    ],
    "src/app/presentation/station_completion_index.cpp": [
        (r"stationHotWeight", "热门站权重"),
        (r"lhs\.weight\s*!=\s*rhs\.weight", "按权重排序"),
        (r"lhs\.weight\s*>\s*rhs\.weight", "权重降序"),
        (r"usageWeight", "使用次数加成"),
    ],
    "include/app/presentation/station_usage_store.h": [
        (r"QSettings", "使用次数持久化"),
        (r"void record", "使用次数记录入口"),
        (r"void commitNow", "显式落盘入口"),
        (r"kMaxEntries", "条目数上限"),
        (r"QTimer", "空闲提交定时器"),
    ],
    "src/app/views/widgets/querypanel.cpp": [
        (r"recordStationUsage", "选中候选后刷新权重"),
        (r"m_usageStore->usage\(\)", "构建索引时载入使用次数"),
    ],
}


def function_body(text: str, signature: str) -> str:
    """取一个函数的大括号包围实现体（先剥注释，避免注释里的括号干扰）。"""
    code = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    code = re.sub(r"//[^\n]*", "", code)
    start = code.find(signature)
    if start < 0:
        return ""
    brace = code.find("{", start)
    if brace < 0:
        return ""
    depth = 0
    for i in range(brace, len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                return code[brace : i + 1]
    return code[brace:]


def usage_store_findings(root: Path) -> list[str]:
    """L2：record 不得同步落盘，必须有上限与 LRU 淘汰。"""
    problems: list[str] = []
    rel = "src/app/presentation/station_usage_store.cpp"
    path = root / rel
    if not path.exists():
        return problems
    text = path.read_text(encoding="utf-8", errors="replace")
    record = function_body(text, "void StationUsageStore::record(")
    commit = function_body(text, "void StationUsageStore::commitNow(")
    if not record or not commit:
        problems.append(f"{rel}: 缺少 record()/commitNow() 实现")
        return problems
    if ".sync(" in record or ".setValue(" in record:
        problems.append(f"{rel}: record() 不得整表序列化或同步落盘，只安排空闲提交")
    if ".sync(" not in commit:
        problems.append(f"{rel}: commitNow() 才是唯一的 sync() 入口")
    if "evictIfNeeded()" not in record:
        problems.append(f"{rel}: record() 必须做条目上限淘汰")
    if "m_commitTimer.start" not in record:
        problems.append(f"{rel}: record() 必须重启去抖定时器")
    if "kMaxEntries" not in text:
        problems.append(f"{rel}: 缺少条目上限常量")
    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description="检查站名补全器结构不变量")
    parser.add_argument("--root", default=str(ROOT), help="仓库根目录")
    args = parser.parse_args()
    root = Path(args.root).resolve()

    problems: list[str] = usage_store_findings(root)
    for rel, rules in FORBIDDEN.items():
        path = root / rel
        if not path.exists():
            problems.append(f"{rel}: 文件不存在")
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for pattern, label in rules:
            for match in re.finditer(pattern, text):
                line = text[: match.start()].count("\n") + 1
                problems.append(f"{rel}:{line}: 不应出现{label}")

    for rel, rules in REQUIRED.items():
        path = root / rel
        if not path.exists():
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for pattern, label in rules:
            if not re.search(pattern, text):
                problems.append(f"{rel}: 缺少{label}")

    if problems:
        print("FAIL: 站名补全器结构不变量被破坏")
        for item in problems:
            print("  " + item)
        return 1

    print("OK: 站名补全器使用共享前缀索引，无回退栈与二次过滤回潮")
    return 0


if __name__ == "__main__":
    sys.exit(main())
