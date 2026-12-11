#!/usr/bin/env python3
"""守住「日志只有一个出口：core::LogBus」这条不变量。

评审第 11 条的实测结论：

* net 层有 45 处 qDebug/qWarning 绕过 LogBus——payclient 直接打印公网 IP，
  loginclient 打印查询 URL；
* app 的四个组件各自声明 logMessage 信号（grabcontroller.h / querypresenter.h /
  traintablecontroller.h / querypanel.h），日志因此散成多条通道，顺序与目的地
  都不可控；
* release 构建里 common.pri:27 定义了 QT_NO_DEBUG_OUTPUT，qDebug 被整个编译掉，
  真正该被看见的诊断（Cookie 落盘失败、动作注册失败）反而只进 stderr，
  用户在界面上什么都看不到。

修复后的口径：

* 生产代码里的日志出口只有 core::LogBus::post()；
* app 层不再声明自己的 logMessage 信号，提示统一经注入的总线上报；
* core 层保留少量 qWarning：core 不持有 QApplication，也不该知道界面长什么样，
  它的告警是编程错误级别的断言，走 stderr 是合适的——但这一层必须显式列出，
  否则"允许 core 用 qWarning"就会变成"哪里都能用"。

Run:  python scripts/check_log_sinks.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

# 野生日志出口：Qt 的调试函数与标准流。
# std::cerr/cout 同样算出口——它们绕过总线，日志栏看不见。
WILD_SINKS = re.compile(
    r"\b(?:qDebug|qInfo|qWarning|qCritical|qFatal)\s*\("
    r"|\bstd::(?:cerr|cout|clog)\b"
    r"|\bQTextStream\s*\(\s*stderr\s*\)"
)

# app 层自己声明的日志信号：日志会散成多条通道。
#
# 只认 signals: 块里的声明。net 层的 EventClient::logMessage() 与
# OrderFlowImpl::logMessage() 是 private 方法——它们是 LogBus 的封装，
# 恰好是"日志只有一个出口"的实现方式，不是违规。
LOG_MESSAGE_SIGNAL = re.compile(
    r"^\s*void\s+logMessage\s*\(\s*const\s+QString\s*&", re.MULTILINE
)

# core 层允许的告警点：显式列出，不允许"整层豁免"。
#
# 这些都是编程错误级别的断言（配置键拼错、跨线程写配置、状态机拒绝非法事件、
# 表格字段越界）。core 不持有 QApplication，也不知道界面长什么样，
# 它的告警走 stderr 是合适的——但必须是白名单，不是默认放行。
CORE_ALLOWED = {
    # 配置：键名拼错、类型不符、跨线程读写、未声明的键。
    "src/core/config/appconfig.cpp": (
        "AppConfig::publish() refused from a non-GUI thread",
        "AppConfig::ensureFresh() refused from a non-GUI thread",
        "AppConfig::touch() refused from a non-GUI thread",
        "AppConfig::commitNow() refused from a non-GUI thread",
        "config key",
    ),
    "include/core/config/appconfig.h": (
        "AppConfig::data() called from a non-GUI thread",
    ),
    "src/core/config/config_store.cpp": ("config",),
    "src/core/config/data_paths.cpp": ("Could not create data directory",),
    # 状态机：拒绝非法事件与非法边。
    "src/core/orderflow/flow_strategy.cpp": ("忽略回调", "drop stale reply from"),
    "include/core/orderflow/flow_machine.h": (
        "Ignored", "Rejected", "flow action failed",
    ),
    # 表格字段与选座分析。
    "include/core/protocol/train_row_fields.h": ("train row field access out of range",),
    "src/core/selection/analysis.cpp": ("skip candidate row",),
    # 冻结车次集合：条目超时被移除。
    "src/core/domain/frozentrain.cpp": ("because timeout",),
}

# lib 目录：独立的三方/自研算法库，不依赖 core，因此没有 LogBus 可用。
# 它们必须自己管好出口——sm4 的 base64 解析失败属于编程错误级别的断言。
LIB_ALLOWED = {
    "lib/sm4/src/sm4.cpp": ("sm4:",),
}

# net 层显式白名单：不是日志出口，而是评审第 10 条加的 fail-fast 断言。
# NetworkStack 持有 QTimer/QNAM，构造/析构必须发生在所属线程，否则 Qt 行为未定义；
# release 下 Q_ASSERT 被裁掉，所以用 qFatal 让违规真正生效。qFatal 会终止进程，
# 不可能成为"用户看不到的日志"，逐条列出理由以免变成整层豁免。
NET_ALLOWED = {
    "src/net/networkstack.cpp": (
        "NetworkStack must be constructed in the thread that will own it",
        "NetworkStack must be destroyed in its owning thread",
        # 评审 7：组合根漏注入配置 provider 是装配错误，必须当场 fail-fast，
        # 不能静默用空配置发请求。release 下 Q_ASSERT 会被裁掉，故用 qFatal。
        "NetworkStack: no config provider injected by the composition root",
    ),
    "include/net/common/protocolclient.h": (
        # 评审 7：configSnapshot() 的两条 fail-fast，防静默回落默认 ConfigData。
        "ProtocolClient::configSnapshot(): no config provider injected",
        "ProtocolClient::configSnapshot(): config provider returned a null snapshot",
    ),
}

SKIP_DIRS = {"build", ".git", "tests", "fixtures", "output"}
SCAN_SUFFIXES = {".cpp", ".h"}


def strip_comments(text: str) -> str:
    """去掉 // 与 /* */ 注释，保留字符串字面量。"""
    out = []
    i = 0
    size = len(text)
    while i < size:
        ch = text[i]
        if ch in "\"'":
            quote = ch
            out.append(ch)
            i += 1
            while i < size:
                out.append(text[i])
                if text[i] == "\\":
                    if i + 1 < size:
                        out.append(text[i + 1])
                        i += 2
                        continue
                elif text[i] == quote:
                    i += 1
                    break
                i += 1
            continue
        if text.startswith("//", i):
            end = text.find("\n", i)
            i = size if end < 0 else end
            continue
        if text.startswith("/*", i):
            end = text.find("*/", i + 2)
            i = size if end < 0 else end + 2
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def blank_strings(text: str) -> str:
    """把字符串字面量替换成等长空格。

    字符串里的 "qDebug() << x" 不是一次日志调用，只是文本；不抹掉它，
    门禁就会对着一句提示语报违规。
    """
    out = []
    i = 0
    size = len(text)
    while i < size:
        ch = text[i]
        if ch in "\"'":
            quote = ch
            out.append(ch)
            i += 1
            while i < size:
                if text[i] == "\\":
                    out.append("  ")
                    i += 2
                    continue
                if text[i] == quote:
                    out.append(quote)
                    i += 1
                    break
                out.append(" ")
                i += 1
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def line_of(code: str, offset: int) -> int:
    return code.count("\n", 0, offset) + 1


def allowed_for(rel: str) -> tuple[str, ...]:
    if rel in CORE_ALLOWED:
        return CORE_ALLOWED[rel]
    if rel in LIB_ALLOWED:
        return LIB_ALLOWED[rel]
    if rel in NET_ALLOWED:
        return NET_ALLOWED[rel]
    return ()


def signal_blocks(code: str):
    """Yield (offset, text) for each `signals:` section of a class body."""
    for match in re.finditer(r"^[ \t]*(?:signals|Q_SIGNALS)\s*:\s*$", code, re.MULTILINE):
        start = match.end()
        # 信号段到下一个访问说明符为止。
        end_match = re.search(r"^[ \t]*(?:public|private|protected|public\s+slots|"
                              r"private\s+slots|protected\s+slots|signals|Q_SIGNALS)\s*:\s*$",
                              code[start:], re.MULTILINE)
        end = start + end_match.start() if end_match else len(code)
        yield start, code[start:end]


def statement_at(code: str, offset: int) -> str:
    """Text of the whole statement containing `offset` (up to the next `;`)."""
    end = code.find(";", offset)
    if end < 0:
        end = len(code)
    start = code.rfind(";", 0, offset)
    start = 0 if start < 0 else start + 1
    return code[start:end]


def scan_file(path: Path, root: Path):
    raw = path.read_text(encoding="utf-8", errors="replace")
    # 去掉注释：注释里的 qDebug 不是日志调用。
    code = strip_comments(raw)
    # 抹掉字符串字面量：文案里的 "qDebug() << x" 也不是日志调用。
    # 白名单标记恰好写在字符串里，所以白名单匹配要用抹之前的版本。
    scan_code = blank_strings(code)
    rel = path.relative_to(root).as_posix()
    allowed = allowed_for(rel)
    hits = []

    lines = code.splitlines()
    for match in WILD_SINKS.finditer(scan_code):
        line = line_of(code, match.start())
        # 白名单按整条语句匹配：允许的告警经常跨行（qWarning() << x << "y"），
        # 只看首行会漏掉后半句里的关键标记。匹配用未抹字符串的原文。
        statement = statement_at(code, match.start())
        if any(token in statement for token in allowed):
            continue
        line_text = lines[line - 1] if line - 1 < len(lines) else ""
        hits.append((rel, line, " ".join(line_text.split())[:140]))

    for start, block in signal_blocks(code):
        for match in LOG_MESSAGE_SIGNAL.finditer(block):
            line = line_of(code, start + match.start())
            hits.append((rel, line, "自己声明 logMessage 信号：日志必须走 core::LogBus"))

    return hits


def main(argv) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = parser.parse_args(argv[1:])
    root = Path(args.root)

    targets = []
    for base in ("src", "include", "lib"):
        for path in (root / base).rglob("*"):
            if path.suffix not in SCAN_SUFFIXES:
                continue
            if set(path.parts) & SKIP_DIRS:
                continue
            targets.append(path)

    violations = []
    for path in sorted(targets):
        violations.extend(scan_file(path, root))

    if violations:
        print("日志出口越界：生产代码只允许 core::LogBus::post() 一个出口。")
        for rel, line, text in violations:
            print(f"  {rel}:{line}: {text}")
        print("\ncore 层需要告警时，把它加进 check_log_sinks.py 的 CORE_ALLOWED 白名单")
        print("（逐条写明是哪条告警），不要整层豁免。")
        return 1

    if not targets:
        print(f"FAIL: 扫描范围为空（{root} 下无 src/include/lib 源文件）")
        return 1
    print(f"OK: 日志只有一个出口（core::LogBus），未发现野生 sink（{len(targets)} 文件）")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
