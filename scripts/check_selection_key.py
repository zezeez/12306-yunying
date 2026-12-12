#!/usr/bin/env python3
"""把「已选车次 = 结构化车次身份 core::TrainIdentifyKey」这条约定固定下来。

评审结论（High）：界面把车次列表的展示文本按空格切开再拼键，右括号被吃掉，
拼出来的 "G1 (北京南 上海虹桥" 与算法用的 "G1 (北京南 上海虹桥)" 永远不相等，
用户勾选的车次对选车算法完全不可见；界面同时还并行维护了两份影子 QStringList，
文本型移动会在源侧留下陈旧项。

修复后：

  * 车次身份是结构化值对象 core::TrainIdentifyKey（车次号 + 出发站 + 到达站），
    相等性由字段比较得出，不再拼接、也不再反解析；
  * 展示文本（core::trainLabelWithTime / core::trainKeyText）只是给人看的，
    改它不会影响键；
  * 列表项用 Qt::UserRole 携带键，移动与读取都按键走；
  * DoubleListWidget 只有控件里的一份状态，没有影子表。

本门禁扫描 src/include，禁止这些旧形态回潮；注释与字符串字面量先剥掉，
避免说明文字触发误报。

Run:  python scripts/check_selection_key.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

# 已经退役的名字：一旦复活就说明有人又在手工拼车次串。
RETIRED = (
    "trainLabelMatchPrefix",  # 反解析展示文本用的补丁函数
    "leftListString",         # 影子表
    "rightListString",        # 影子表
)

# 对话框里不许出现的写法：拼串、切文本、反解析。
TRAINNO_DIALOG_FORBIDDEN = (
    (re.compile(r"\btrainLabel\s*\("), "must not build the selection key itself; "
                                          "use core::TrainChoice / core::trainLabel"),
    (re.compile(r"\btrainLabelWithTime\s*\("), "must not build the display text itself; "
                                                 "use core::TrainChoice::displayLabel()"),
    (re.compile(r"\.split\s*\("), "must not reverse-parse the display text"),
    (re.compile(r"\brightListContent\s*\("), "must read the selection by key "
                                               "(rightListKeys(...)), not by display text"),
)

# 车次身份只能以结构化类型出现。这些集合名一旦又变回 QString 容器，
# 就说明有人把键退回到了字符串。
KEY_COLLECTIONS = (
    "selectedTrainSet", "selectedTrainList", "candidateTrains",
    "trainSet", "trainList", "frozenTrain",
    "m_trainList", "m_trainSet", "m_frozenTrains", "lastTrains",
)
STRING_KEY_RE = re.compile(
    r"\bQ(?:Set|List|Map)\s*<\s*QString\b[^<>;{}()]*>\s*[*&\s]*\b(?:%s)\b"
    % "|".join(KEY_COLLECTIONS))

# 键存在 QVariant 里，取出来必须还是结构化值；转成字符串就等于退回去了。
KEY_ROLE_STRINGIFY_RE = re.compile(
    r"data\([^)]*KeyRole[^)]*\)\s*\.\s*to(?:String|StdString)\s*\(")

# trainLabelBody 是展示文本的前缀（"G1 (北京南 上海虹桥"），不是键。
# 拿着它的地方必须只有定义它的两处与对应测试。
BODY_RE = re.compile(r"\btrainLabelBody\s*\(")
BODY_ALLOWED = {
    "include/core/domain/train_description.h",
    "src/core/domain/train_description.cpp",
    "tests/core/description/tst_train_description.cpp",
}

# 通用列表控件不得认识业务类型：身份语义统一走 DoubleListKeyAdapter<T>。
GENERIC_WIDGET_FILES = (
    "include/app/views/widgets/doublelistwidget.h",
    "src/app/views/widgets/doublelistwidget.cpp",
)
BUSINESS_TYPE_NAMES = ("TrainIdentifyKey", "Passenger", "core/domain/")


def strip_code(text: str) -> str:
    out: list[str] = []
    i, n = 0, len(text)
    in_line = in_block = False
    quote = ""
    while i < n:
        c = text[i]
        nxt = text[i + 1] if i + 1 < n else ""
        if in_line:
            if c == "\n":
                in_line = False
                out.append(c)
            i += 1
            continue
        if in_block:
            if c == "*" and nxt == "/":
                in_block = False
                out.append(nxt)
                i += 2
                continue
            if c == "\n":
                out.append(c)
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
            in_line = True
            i += 2
            continue
        if c == "/" and nxt == "*":
            in_block = True
            i += 2
            continue
        if c in ('"', "'"):
            quote = c
            i += 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


def check_retired(text: str) -> list[tuple[int, str]]:
    findings: list[tuple[int, str]] = []
    code = strip_code(text)
    for name in RETIRED:
        for match in re.finditer(r"\b" + re.escape(name) + r"\b", code):
            lineno = code[: match.start()].count("\n") + 1
            findings.append((lineno, f"'{name}' is retired; the selection key is a "
                                     "core::TrainIdentifyKey"))
    return findings


def check_trainno_dialog(text: str) -> list[tuple[int, str]]:
    findings: list[tuple[int, str]] = []
    code = strip_code(text)
    for pattern, reason in TRAINNO_DIALOG_FORBIDDEN:
        for match in pattern.finditer(code):
            lineno = code[: match.start()].count("\n") + 1
            findings.append((lineno, f"train selection dialog {reason}"))
    return findings


def check_dialog_reads_keys(text: str) -> list[str]:
    """正向检查：写回选择模型时必须按键读列表。"""
    code = strip_code(text)
    if "rightListKeys(" not in code:
        return ["train selection dialog must read the selected trains by key "
                "(rightListKeys(...))"]
    return []


def check_string_key_collections(text: str) -> list[tuple[int, str]]:
    """车次身份集合不得退回字符串容器。"""
    findings: list[tuple[int, str]] = []
    code = strip_code(text)
    for match in STRING_KEY_RE.finditer(code):
        lineno = code[: match.start()].count("\n") + 1
        findings.append((lineno, "the selected-train key is a core::TrainIdentifyKey; "
                                 "this collection must not be a string container"))
    return findings


def check_key_role_not_stringified(text: str) -> list[tuple[int, str]]:
    """KeyRole 里的键不许转成字符串再比。"""
    findings: list[tuple[int, str]] = []
    code = strip_code(text)
    for match in KEY_ROLE_STRINGIFY_RE.finditer(code):
        lineno = code[: match.start()].count("\n") + 1
        findings.append((lineno, "the list item key is a core::TrainIdentifyKey; "
                                 "read it with value<core::TrainIdentifyKey>(), not toString()"))
    return findings


def check_widget_is_business_free(text: str) -> list[tuple[int, str]]:
    """通用控件只允许操作 QVariant 键，不得 include 或直接提及业务类型。"""
    findings: list[tuple[int, str]] = []
    code = strip_code(text)
    for name in BUSINESS_TYPE_NAMES:
        for match in re.finditer(re.escape(name), code):
            lineno = code[: match.start()].count("\n") + 1
            findings.append((lineno, f"DoubleListWidget must stay business-type-free; "
                                     f"put {name} behind DoubleListKeyAdapter<T>"))
    return findings


def check_body_usage(rel: str, text: str) -> list[tuple[int, str]]:
    """trainLabelBody 只在定义处与对应测试里出现。"""
    if rel in BODY_ALLOWED:
        return []
    findings: list[tuple[int, str]] = []
    code = strip_code(text)
    for match in BODY_RE.finditer(code):
        lineno = code[: match.start()].count("\n") + 1
        findings.append((lineno, "core::trainLabelBody is display text only; "
                                 "build the key with core::trainLabel / core::TrainChoice"))
    return findings


def check_key_type_exists(root: Path) -> list[tuple[str, str]]:
    """结构化车次身份类型必须还在，而且 trainLabel 必须返回它。"""
    findings: list[tuple[str, str]] = []
    header = root / "include/core/domain/train_identify_key.h"
    if not header.is_file():
        findings.append(("include/core/domain/train_identify_key.h",
                         "the structured train identity type is missing"))
        return findings
    description = root / "include/core/domain/train_description.h"
    if description.is_file():
        text = strip_code(description.read_text(encoding="utf-8", errors="replace"))
        if not re.search(r"TrainIdentifyKey\s+trainLabel\s*\(", text):
            findings.append(("include/core/domain/train_description.h",
                             "core::trainLabel must return a core::TrainIdentifyKey"))
    return findings


def selftest() -> bool:
    bad_dialog = [
        'const QStringList part = item.split(" ");',
        'const QString label = core::trainLabel(item->text(), item1->text(), item2->text());',
        'const QString text = core::trainLabelWithTime(a, b, c, d, e, f);',
        'for (const QString &item : dListWidget->rightListContent()) {',
    ]
    good_dialog = [
        'const QList<core::TrainIdentifyKey> keys = dListWidget->rightListKeys();',
        'dListWidget->moveLeftItemToRightByKey(trainKey);',
        'const core::TrainIdentifyKey label = choice.label();',
        'const QString display = choice.displayLabel();',
    ]
    ok = True
    for snippet in bad_dialog:
        if not check_trainno_dialog(snippet):
            print(f"SELFTEST: missed reverse-parse pattern: {snippet}")
            ok = False
    for snippet in good_dialog:
        found = check_trainno_dialog(snippet)
        if found:
            print(f"SELFTEST: false positive: {snippet} -> {found}")
            ok = False
    if not check_retired("QStringList rightListString;"):
        print("SELFTEST: missed retired shadow list")
        ok = False
    if not check_retired("core::trainLabelMatchPrefix(trainInfo);"):
        print("SELFTEST: missed retired prefix helper")
        ok = False
    if check_retired("const core::TrainIdentifyKey key = choice.label();"):
        print("SELFTEST: false positive on retired symbol")
        ok = False
    if not check_dialog_reads_keys("void syncSelection() { m_selection->setTrains(list, set); }"):
        print("SELFTEST: missed missing rightListKeys()")
        ok = False
    if check_dialog_reads_keys("const QList<core::TrainIdentifyKey> keys = dListWidget->rightListKeys();"):
        print("SELFTEST: false positive on rightListKeys()")
        ok = False

    # 键退回到字符串容器必须被抓到。
    for snippet in [
        'QSet<QString> selectedTrainSet;',
        'QList<QString> m_trainList;',
        'QMap<QString, int> frozenTrain;',
        'QSet<QString> candidateTrains;',
    ]:
        if not check_string_key_collections(snippet):
            print(f"SELFTEST: missed string key container: {snippet}")
            ok = False
    for snippet in [
        'QSet<core::TrainIdentifyKey> selectedTrainSet;',
        'QList<core::TrainIdentifyKey> m_trainList;',
        'QMap<core::TrainIdentifyKey, int> frozenTrain;',
        'QMap<QString, QString> trainNoMap;',
        'QList<QString> candidateSeatTypes;',
    ]:
        found = check_string_key_collections(snippet)
        if found:
            print(f"SELFTEST: false positive on key container: {snippet} -> {found}")
            ok = False

    # 键不许经过字符串往返。
    if not check_key_role_not_stringified(
            'if (item->data(DoubleListWidget::KeyRole).toString() == key) {'):
        print("SELFTEST: missed key stringification")
        ok = False
    if check_key_role_not_stringified(
            'const core::TrainIdentifyKey key = item->data(KeyRole).value<core::TrainIdentifyKey>();'):
        print("SELFTEST: false positive on typed key read")
        ok = False

    if not check_widget_is_business_free(
            'void addLeftItem(const QString &t, const core::Passenger &p);'):
        print("SELFTEST: missed business type in the generic widget")
        ok = False
    if check_widget_is_business_free(
            'void addLeftItem(const QString &t, const QVariant &key);'):
        print("SELFTEST: false positive on generic QVariant key")
        ok = False

    # trainLabelBody 只允许出现在定义处与测试里。
    if not check_body_usage("src/app/views/dialogs/trainnodialog.cpp",
                            'const QString body = core::trainLabelBody(a, b, c);'):
        print("SELFTEST: missed trainLabelBody misuse")
        ok = False
    if check_body_usage("src/core/domain/train_description.cpp",
                        'QString trainLabelBody(const QString &a, const QString &b, const QString &c)'):
        print("SELFTEST: false positive on trainLabelBody definition")
        ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    violations: list[tuple[str, int, str]] = []
    for rel, reason in check_key_type_exists(root):
        violations.append((rel, 1, reason))

    for base in ("src", "include"):
        for path in sorted((root / base).rglob("*")):
            if path.suffix not in (".cpp", ".h", ".hpp"):
                continue
            rel = path.relative_to(root).as_posix()
            text = path.read_text(encoding="utf-8", errors="replace")
            for lineno, reason in check_retired(text):
                violations.append((rel, lineno, reason))
            for lineno, reason in check_string_key_collections(text):
                violations.append((rel, lineno, reason))
            for lineno, reason in check_key_role_not_stringified(text):
                violations.append((rel, lineno, reason))
            for lineno, reason in check_body_usage(rel, text):
                violations.append((rel, lineno, reason))
            if rel in GENERIC_WIDGET_FILES:
                for lineno, reason in check_widget_is_business_free(text):
                    violations.append((rel, lineno, reason))
            if path.name == "trainnodialog.cpp":
                for lineno, reason in check_trainno_dialog(text):
                    violations.append((rel, lineno, reason))
                for reason in check_dialog_reads_keys(text):
                    violations.append((rel, 1, reason))

    if violations:
        print(f"SELECTION KEY VIOLATIONS ({len(violations)})\n")
        for rel, lineno, reason in violations:
            print(f"  {rel}:{lineno} {reason}")
        return 1

    print("OK: the selected-train key stays a structured core::TrainIdentifyKey "
          "and lists keep one source of truth")
    return 0


if __name__ == "__main__":
    sys.exit(main())
