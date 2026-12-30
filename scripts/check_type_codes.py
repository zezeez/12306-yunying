#!/usr/bin/env python3
"""把乘客票种码与席别提交码收敛到 core 的领域类型。

历史上提交格式化、候补生成、订单请求和选座界面各自写过协议码：
票种的 "3"/"1"，席别的 QChar('W')/QChar('1')/QChar('O')/'I'/'J'……
同一条规则散在多个文件，改一处就漏一处（学生票降级、卧铺计数、
可在线选座名单都出过漂移）。

现在这些语义只在 core 定义：
  - core/domain/passenger_type.h 的 effectivePassengerTypeCode() /
    isStudentPassengerType() / queryPurposeCodes()
    （学生票查询 0X00 下 initDc 只给学生票票种，非学生身份不可提交）
  - core/domain/seat_type_catalog.h 的 unsupportedCode() /
    isBerthSubmitCode() / reservableSubmitCodes() 与席别事实表

本门禁盯住已知调用点：不许再出现裸协议码字面量，并且必须调用 core 入口。
core 自己的定义文件与测试里保留字面量（协议期望值必须由测试钉住）。

Run:  python scripts/check_type_codes.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

# 路径 -> [(正则, 说明)]。只列调用点；定义文件的字面量是单一事实源。
FORBID: dict[str, list[tuple[str, str]]] = {
    "src/core/selection/submit_formatter.cpp": [
        (r'QStringLiteral\("[13]"\)', "票种码必须走 core::effectivePassengerTypeCode()"),
        (r'_[ \t]*\([ \t]*"[13]"[ \t]*\)', "票种码必须走 core::effectivePassengerTypeCode()"),
        (r'(?<![\w%])"[13]"(?!\w)', "票种码必须走 core::effectivePassengerTypeCode()"),
        (r"(?:QChar|QLatin1Char)\('[W01O]'\)", "席别码必须走 SeatTypeCatalog"),
    ],
    "src/net/orderflow/candidateflowcontroller_requests.cpp": [
        (r'QStringLiteral\("[13]"\)', "票种码必须走 core::effectivePassengerTypeCode()"),
        (r'_[ \t]*\([ \t]*"[13]"[ \t]*\)', "票种码必须走 core::effectivePassengerTypeCode()"),
    ],
    "src/net/orderflow/orderflowcontroller_requests.cpp": [
        (r"'[346FIJ]'", "卧铺席别码必须走 SeatTypeCatalog::isBerthSubmitCode()"),
    ],
    "src/core/selection/analysis.cpp": [
        (r"(?:QChar|QLatin1Char)\('0'\)", "不支持码必须走 SeatTypeCatalog::unsupportedCode()"),
    ],
    "src/core/selection/train_row.cpp": [
        (r"(?:QChar|QLatin1Char)\('0'\)", "不支持码必须走 SeatTypeCatalog::unsupportedCode()"),
    ],
    "src/net/orderflow/orderflowcontroller_replies.cpp": [
        (r"(?:QChar|QLatin1Char)\('0'\)", "不支持码必须走 SeatTypeCatalog::unsupportedCode()"),
    ],
    "src/app/views/widgets/selectionpanel.cpp": [
        (r"QLatin1Char\('[MOP9D]'\)", "选座席别码必须走 SeatTypeCatalog::reservableSubmitCodes()"),
    ],
    "src/app/views/dialogs/seatdialog.cpp": [
        (r"case '[MOP9D]':", "选座席别码必须由席别表按名字取"),
    ],
    "src/net/query/queryticket.cpp": [
        (r"purpose_codes=ADULT", "查询 purpose_codes 必须走 core::queryPurposeCodes()"),
        (r'"0X00"', "查询 purpose_codes 必须走 core::queryPurposeCodes()"),
    ],
    "src/net/query/midstation.cpp": [
        (r"purpose_codes=ADULT", "查询 purpose_codes 必须走 core::queryPurposeCodes()"),
        (r'"0X00"', "查询 purpose_codes 必须走 core::queryPurposeCodes()"),
    ],
    "src/net/orderflow/candidateflowcontroller_requests.cpp": [
        (r"purpose_codes=ADULT", "查询 purpose_codes 必须走 core::queryPurposeCodes()"),
        (r'"0X00"', "查询 purpose_codes 必须走 core::queryPurposeCodes()"),
    ],
    "src/net/orderflow/orderflowcontroller_requests.cpp": [
        (r'\b_\("ADULT"\)', "下单 purpose_codes 必须走 core::queryPurposeCodes()"),
        (r'"0X00"', "下单 purpose_codes 必须走 core::queryPurposeCodes()"),
    ],
}

# 路径 -> 必须出现的 core 入口。少一个就说明调用点又留了一份本地码表。
REQUIRE: dict[str, list[str]] = {
    "src/core/selection/submit_formatter.cpp": [
        "effectivePassengerTypeCode", "SeatTypeCatalog::unsupportedCode",
        "SeatTypeCatalog::submitCodeOfField", "SeatTypeCatalog::isStudentTicketSubmitCode",
        "kMaxPassengersPerOrder", "studentTicketEnabled",
    ],
    "src/net/orderflow/candidateflowcontroller_requests.cpp": [
        "effectivePassengerTypeCode",
    ],
    "src/net/orderflow/orderflowcontroller_requests.cpp": [
        "SeatTypeCatalog::isBerthSubmitCode",
    ],
    "src/core/selection/analysis.cpp": [
        "SeatTypeCatalog::unsupportedCode", "SeatTypeCatalog::isStudentTicketSeatName",
        "kMaxPassengersPerOrder",
    ],
    "src/core/selection/train_row.cpp": ["SeatTypeCatalog::unsupportedCode"],
    "src/net/orderflow/orderflowcontroller_replies.cpp": [
        "SeatTypeCatalog::unsupportedCode",
    ],
    "src/app/views/widgets/selectionpanel.cpp": [
        "SeatTypeCatalog::reservableSubmitCodes",
    ],
    "src/app/views/dialogs/seatdialog.cpp": ["SeatTypeCatalog::submitCodeOfName"],
    "src/net/query/queryticket.cpp": ["queryPurposeCodes", "studentTicketEnabled"],
    "src/net/query/midstation.cpp": ["queryPurposeCodes", "studentTicketEnabled"],
    "src/net/orderflow/candidateflowcontroller_requests.cpp": [
        "queryPurposeCodes", "studentTicketEnabled",
    ],
    "src/net/orderflow/orderflowcontroller_requests.cpp": [
        "queryPurposeCodes", "studentTicketEnabled",
    ],
}

CORE_REQUIRE: dict[str, list[str]] = {
    "include/core/domain/passenger_type.h": [
        "effectivePassengerTypeCode", "isStudentPassengerType", "queryPurposeCodes",
    ],
    "include/core/domain/query_date.h": [
        "isStudentTicketDate", "studentTicketEnabled",
    ],
    "include/core/domain/order_limits.h": ["kMaxPassengersPerOrder"],
    "include/core/domain/seat_type_catalog.h": [
        "unsupportedCode", "isBerthSubmitCode", "reservableSubmitCodes",
        "isStudentTicketSeatName", "isStudentTicketSubmitCode",
        "studentTicketSelectableSeatNames",
    ],
    "src/core/domain/seat_type_catalog.cpp": [
        "SeatTypeCatalog::isBerthSubmitCode", "SeatTypeCatalog::reservableSubmitCodes",
        "SeatTypeCatalog::isStudentTicketSubmitCode",
        "SeatTypeCatalog::studentTicketSelectableSeatNames",
    ],
}


def strip_comments(text: str) -> str:
    """把注释刷成空格，保留字符串/字符字面量与行号。"""
    out = list(text)
    i, n = 0, len(text)
    in_line = in_block = False
    quote = ""
    while i < n:
        c = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if in_line:
            if c == "\n":
                in_line = False
            else:
                out[i] = " "
            i += 1
            continue
        if in_block:
            if c == "*" and nxt == "/":
                out[i] = out[i + 1] = " "
                in_block = False
                i += 2
                continue
            if c != "\n":
                out[i] = " "
            i += 1
            continue
        if quote:
            if c == "\\":
                i += 2
                continue
            if c == quote:
                quote = ""
            i += 1
            continue
        if c == "/" and nxt == "/":
            out[i] = out[i + 1] = " "
            in_line = True
            i += 2
            continue
        if c == "/" and nxt == "*":
            out[i] = out[i + 1] = " "
            in_block = True
            i += 2
            continue
        if c in ('"', "'"):
            quote = c
        i += 1
    return "".join(out)


def check_file(rel: str, text: str) -> list[tuple[int, str]]:
    """按路径的规则检查源码，返回 (行号, 原因)。"""
    code = strip_comments(text)
    findings: list[tuple[int, str]] = []
    for pattern, reason in FORBID.get(rel, []):
        for match in re.finditer(pattern, code, re.MULTILINE):
            lineno = code[: match.start()].count("\n") + 1
            findings.append((lineno, f"{rel}:{lineno} {reason}: {match.group(0)}"))
    for token in REQUIRE.get(rel, []):
        if token not in code:
            findings.append((1, f"{rel}:1 must call core::{token}"))
    return findings


def selftest() -> bool:
    ok = True
    path = "src/core/selection/submit_formatter.cpp"
    good = (
        "const bool studentTicket = core::studentTicketEnabled(student, date);\n"
        "const QString passType = core::effectivePassengerTypeCode(code, studentTicket);\n"
        "if (code == core::SeatTypeCatalog::unsupportedCode()) {}\n"
        "QChar c = core::SeatTypeCatalog::submitCodeOfField(EWZNUM);\n"
        "if (passengers.size() > core::kMaxPassengersPerOrder) {}\n"
        "if (studentTicket && !core::SeatTypeCatalog::isStudentTicketSubmitCode(c)) {}\n"
    )
    bad = 'const QString passType = QStringLiteral("3");\nQChar c(\'W\');\n'
    if check_file(path, good):
        print("SELFTEST: false positive on core type-code helpers")
        ok = False
    if not check_file(path, bad):
        print("SELFTEST: missed hardcoded passenger/seat code")
        ok = False
    berth = "src/net/orderflow/orderflowcontroller_requests.cpp"
    berth_good = (
        "const bool studentTicket = core::studentTicketEnabled(on, date);\n"
        "param.put(\"purpose_codes\", core::queryPurposeCodes(studentTicket));\n"
        "if (core::SeatTypeCatalog::isBerthSubmitCode(c)) {}\n"
    )
    if check_file(berth, berth_good):
        print("SELFTEST: false positive on isBerthSubmitCode")
        ok = False
    if not check_file(berth, "if (c == '3' || c == 'I') {}"):
        print("SELFTEST: missed hardcoded berth code")
        ok = False
    # 注释里提到协议码不算违规。
    if check_file(path, '// 旧代码写 QStringLiteral("3") 和 QChar(\'W\')\n' + good):
        print("SELFTEST: comment triggered a false positive")
        ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    violations: list[tuple[int, str]] = []
    files = sorted(set(FORBID) | set(REQUIRE) | set(CORE_REQUIRE))
    for rel in files:
        path = root / rel
        if not path.is_file():
            violations.append((1, f"MISSING: {rel}"))
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        violations.extend(check_file(rel, text))
        code = strip_comments(text)
        for token in CORE_REQUIRE.get(rel, []):
            if token not in code:
                violations.append((1, f"{rel}:1 must define core::{token}"))

    if violations:
        print(f"TYPE CODE VIOLATIONS ({len(violations)})\n")
        for _, reason in violations:
            print(f"  {reason}")
        return 1
    print("OK: passenger/seat protocol codes are defined in core, not at call sites")
    return 0


if __name__ == "__main__":
    sys.exit(main())
