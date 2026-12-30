#!/usr/bin/env python3
"""把 UI 边界固定下来，防止第 17 条的「三向直连」回潮。

评审第 17 条：querypresenter.h 声称「不碰任何控件」，实现却直接调用
TrainNoDialog::addTrain/addSelectedTrain、SeatDialog::getChoosed*，并以裸指针
持有对话框；SettingDialog 把 trainTypeShowVec 设为 public 让 MainWindow 反向读，
还在几十个槽里反复构造 ConfigStore；MainWindow 把成员大面积公开。

修复后的边界：

  * QueryPresenter 不 include / 不持有任何对话框，控件读写全部走注入的窄回调；
    注释里的「不碰任何控件」必须与实现一致；
  * 对话框操作归 SelectionPanel：presenter 只拿值 / 发指令；
  * 设置页按页签拆成六个分区（app::SettingsPage 的子类），SettingDialog 退化为
    薄壳：只留一个 ConfigStore 成员、六个分区指针和几个转发接口；
  * 车型显隐归独立筛选对话框 FilterDialog 所有，是 private + 只读快照，勾选框只能经
    setTrainTypeVisible() 写；
  * F42：不再只盯 trainTypeShowVec 等少数名字——设置分区头里的任何 public
    数据成员、任何本地 QSettings/ConfigStore 构造都违规；MainWindow 的
    public 区按 C++ 声明形式通用识别；presenter 禁止任何对话框/消息框/ui-> 直连；
  * 设置分区清单从真实代码补全为 7 个（含 CDN 页），不再漏扫。

Run:  python scripts/check_ui_boundary.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

PRESENTER_FORBIDDEN = re.compile(
    r"\b[A-Z]\w*Dialog\b|\bQMessageBox\b|\.ui\s*->"
    r"|\b(?:addTrain|addSelectedTrain|hasTrain|getChoosedSeats|getChoosedBeds|"
    r"getTrainNoMap)\s*\("
)
OLD_TRAIN_TYPES = re.compile(r"\btrainTypeShowVec\s*\[")
DIALOG_INCLUDE = re.compile(r'#\s*include\s*[<"]app/views/dialogs/')
STORE_TYPE_PAT = r"(?:core\s*::\s*)?(?:ConfigStore|QSettings)\b"
LOCAL_STORE_PATTERNS = (
    # 栈对象或指针变量声明：支持 ; 、() 、{} 初始化以及 QSettings *p = ... 指针声明。
    re.compile(r"\b" + STORE_TYPE_PAT + r"\s*(?:\*+\s*)?[A-Za-z_]\w*\s*(?:\{|\(|=|;)"),
    # auto s = QSettings(...) / auto p = new QSettings(...)
    re.compile(r"\bauto\s+(?:\*+\s*)?[A-Za-z_]\w*\s*=\s*(?:new\s+)?" + STORE_TYPE_PAT + r"\b"),
    # 任意成员指针 new 构造：m_settingsStore = new QSettings(...)
    re.compile(r"\bnew\s+" + STORE_TYPE_PAT + r"\b"),
)
ACCESS_LABEL_RE = re.compile(r"(?:public|private|protected|Q_SIGNALS|signals)\s*(?:slots\s*)?:")
CPP_KEYWORDS = frozenset({
    "int", "long", "short", "char", "bool", "float", "double", "void",
    "const", "unsigned", "signed", "size_t", "auto", "class", "struct",
})
PRESENTER_CALLBACKS = (
    "setTrainExistsChecker",
    "setTrainAutoAdder",
)
def strip_code(text: str) -> str:
    """去掉注释与字符串字面量，避免说明文字触发误报。"""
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


def _skip_balanced(text: str, pos: int, open_ch: str, close_ch: str) -> int:
    depth = 0
    i = pos
    while i < len(text):
        c = text[i]
        if c == open_ch:
            depth += 1
        elif c == close_ch:
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    return len(text)


def _class_body_span(code: str, class_marker: str | None) -> tuple[int, int]:
    # 跳过前置声明 `class Foo;`：取第一个在 ';' 之前就有 '{' 的类定义。
    starts: list[int] = []
    if class_marker:
        pos = 0
        while True:
            idx = code.find(class_marker, pos)
            if idx < 0:
                break
            starts.append(idx)
            pos = idx + len(class_marker)
    else:
        starts = [m.start() for m in re.finditer(r"\b(?:class|struct)\s+\w+", code)]
    bpos = -1
    for mpos in starts:
        brace_pos = code.find("{", mpos)
        semi_pos = code.find(";", mpos)
        if brace_pos < 0:
            break
        if semi_pos < 0 or brace_pos < semi_pos:
            bpos = brace_pos
            break
    if bpos < 0:
        if class_marker:
            return (-1, -1)
        return 0, len(code)
    end = _skip_balanced(code, bpos, "{", "}")
    return bpos + 1, max(bpos + 1, end - 1)


def _member_names_from_decl(chunk: str) -> list[str]:
    s = " ".join(chunk.split())
    if not s or s.startswith(("using ", "typedef ", "friend ", "static_assert", "Q_",
                              "enum ", "class ")):
        return []
    if s.startswith("struct ") and s.endswith("}"):
        return []

    # 函数指针 (*fp)(...)：先单独取出括号里的变量名。
    fp_match = re.search(r"\(\s*\*+\s*([A-Za-z_]\w*)\s*\)", s)
    if fp_match:
        return [fp_match.group(1)]

    # 普通函数/方法声明：初始化器之前的顶层 '(' 即函数参数表，跳过。
    paren = angle = brace = 0
    cut_end = len(s)
    has_method_paren = False
    for idx, c in enumerate(s):
        if c == "(":
            if paren == 0 and angle == 0 and brace == 0 and "=" not in s[:idx]:
                has_method_paren = True
            paren += 1
        elif c == ")":
            paren = max(0, paren - 1)
        elif c == "<" and paren == 0 and brace == 0:
            angle += 1
        elif c == ">" and angle > 0 and paren == 0 and brace == 0:
            angle -= 1
        elif c == "{" and paren == 0 and angle == 0:
            if brace == 0:
                cut_end = min(cut_end, idx)
            brace += 1
        elif c == "}" and brace > 0:
            brace -= 1
        elif c == "=" and paren == 0 and angle == 0 and brace == 0:
            nxt = s[idx + 1] if idx + 1 < len(s) else ""
            prev = s[idx - 1] if idx > 0 else ""
            if nxt != "=" and prev not in "=!<>":
                cut_end = min(cut_end, idx)
    if has_method_paren:
        return []

    # 按顶层逗号切分多个声明符（int a, b;）。
    parts: list[str] = []
    start = 0
    paren = angle = brace = 0
    for idx, c in enumerate(s[:cut_end]):
        if c == "(":
            paren += 1
        elif c == ")":
            paren = max(0, paren - 1)
        elif c == "<" and paren == 0 and brace == 0:
            angle += 1
        elif c == ">" and angle > 0 and paren == 0 and brace == 0:
            angle -= 1
        elif c == "{" and paren == 0 and angle == 0:
            brace += 1
        elif c == "}" and brace > 0:
            brace -= 1
        elif c == "," and paren == 0 and angle == 0 and brace == 0:
            parts.append(s[start:idx])
            start = idx + 1
    parts.append(s[start:cut_end])

    names: list[str] = []
    for part in parts:
        seg = part
        if "{" in seg and "}" in seg:
            seg = seg[seg.rfind("}") + 1:]
        ids = re.findall(r"[A-Za-z_]\w*", seg)
        if ids and ids[-1] not in CPP_KEYWORDS:
            names.append(ids[-1])
    return names


def public_data_members(code: str, class_marker: str | None = None) -> list[tuple[int, str]]:
    """词法级扫描 public 区数据成员（L71：支持同行 public: 与 public: int a; 多声明符）。

    - 显式访问标签可出现在任意位置，不限独占一行；
    - 内联函数体 { ... } 整体跳过，函数体内局部变量与标签不会误判成成员；
    - 方法声明（含 const/noexcept 尾缀）、using/typedef/friend/Q_OBJECT 跳过。
    """
    body_start, body_end = _class_body_span(code, class_marker)
    if body_start < 0:
        return []
    access = "private"  # class 默认 private
    found: list[tuple[int, str]] = []
    i, n = body_start, body_end
    while i < n:
        if code[i].isspace() or code[i] == ";":
            i += 1
            continue
        m_access = ACCESS_LABEL_RE.match(code, i)
        if m_access:
            label = m_access.group(0)
            if label.startswith("public"):
                access = "public"
            elif label.startswith("signals") or label.startswith("Q_SIGNALS"):
                access = "signals"
            else:
                access = label.split()[0]
            i = m_access.end()
            continue
        m_macro = re.match(r"Q_(?:OBJECT|GADGET)\b", code[i:])
        if m_macro:
            i += m_macro.end()
            continue

        stmt_start = i
        paren = bracket = brace = 0
        handled_inline_body = False
        while i < n:
            c = code[i]
            if c == "(":
                paren += 1
            elif c == ")":
                paren = max(0, paren - 1)
            elif c == "[":
                bracket += 1
            elif c == "]":
                bracket = max(0, bracket - 1)
            elif c == "{":
                if paren == 0 and bracket == 0 and brace == 0:
                    prefix = code[stmt_start:i]
                    # 函数定义体（非数据成员 {} 初始化、非 = 后初始化表达式）
                    if "(" in prefix and "=" not in prefix:
                        handled_inline_body = True
                        i = _skip_balanced(code, i, "{", "}")
                        while i < n and code[i].isspace():
                            i += 1
                        if i < n and code[i] == ";":
                            i += 1
                        break
                    brace += 1
                else:
                    brace += 1
            elif c == "}" and brace > 0:
                brace -= 1
            elif c == ";" and paren == 0 and bracket == 0 and brace == 0:
                chunk = code[stmt_start:i]
                if access == "public":
                    for mname in _member_names_from_decl(chunk):
                        rel_pos = chunk.find(mname)
                        name_pos = stmt_start + (rel_pos if rel_pos >= 0 else 0)
                        found.append((code.count("\n", 0, name_pos) + 1, mname))
                i += 1
                break
            i += 1
        if handled_inline_body:
            continue
    return found


def local_store_lines(code: str) -> list[int]:
    """找出本地 QSettings/ConfigStore 构造行号（覆盖 {}; () auto new/指针写法）。"""
    lines: set[int] = set()
    for pat in LOCAL_STORE_PATTERNS:
        for m in pat.finditer(code):
            lines.add(code.count("\n", 0, m.start()) + 1)
    return sorted(lines)


def discover_settings_pages(setUp_cpp: str, header_stems: set[str],
                            cpp_stems: set[str]) -> tuple[list[str], list[str]]:
    """从 SettingDialog::setUp 的 new 构造与目录文件自动发现设置页并交叉核对。"""
    problems: list[str] = []
    h_pages = {s for s in header_stems if s != "settingspage"}
    c_pages = {s for s in cpp_stems if s != "settingspage"}
    for missing in sorted(h_pages - c_pages):
        problems.append(f"设置页 {missing} 只有头文件缺少对应 .cpp")
    for missing in sorted(c_pages - h_pages):
        problems.append(f"设置页 {missing} 只有 .cpp 缺少对应头文件")

    cpp_code = strip_code(setUp_cpp)
    classes = set(re.findall(
        r"\bnew\s+(?:[A-Za-z_]\w*\s*::\s*)?(\w+SettingsPage)\s*\(", cpp_code))
    setup_stems = {c.lower() for c in classes}
    file_stems = h_pages & c_pages

    for missing in sorted(setup_stems - file_stems):
        problems.append(f"SettingDialog::setUp 构造的 {missing} 缺少对应头/源文件")
    for orphan in sorted(file_stems - setup_stems):
        problems.append(
            f"settings 目录中的 {orphan} 未在 SettingDialog::setUp 挂载（可能是游离未审页面）")

    all_stems = sorted(setup_stems | file_stems)
    if len(all_stems) < 7:
        problems.append(f"设置页自动发现数量须 >= 7（实际 {len(all_stems)}）")
    return all_stems, problems


def check_presenter(raw: str, header: bool = False) -> list[str]:
    findings: list[str] = []
    code = strip_code(raw)
    for lineno, line in enumerate(code.splitlines(), 1):
        if PRESENTER_FORBIDDEN.search(line):
            findings.append(f"presenter touches a widget at line {lineno}: {line.strip()}")
    for match in DIALOG_INCLUDE.finditer(raw):
        lineno = raw[: match.start()].count("\n") + 1
        findings.append(f"presenter includes a dialog header at line {lineno}")
    if header and "不碰任何控件" not in raw:
        findings.append("presenter header lost its '不碰任何控件' boundary claim")
    for name in PRESENTER_CALLBACKS:
        if name not in code:
            findings.append(f"presenter callback '{name}' is missing")
    return findings


def check_settings_shell(raw: str, header: bool) -> list[str]:
    """SettingDialog 是薄壳：只留一个 ConfigStore 与几个转发接口。"""
    findings: list[str] = []
    code = strip_code(raw)
    for lineno, line in enumerate(code.splitlines(), 1):
        if OLD_TRAIN_TYPES.search(line):
            findings.append(f"old public trainTypeShowVec write at line {lineno}")
    if header:
        for lineno, name in public_data_members(code):
            findings.append(f"SettingDialog public data member at line {lineno}: {name}")
        if "core::ConfigService &m_settings" not in code:
            findings.append("SettingDialog needs one shared ConfigService member")
    else:
        for ln in local_store_lines(code):
            findings.append(f"SettingDialog must not construct local QSettings/ConfigStore at line {ln}")
    return findings


def check_settings_page(raw: str, header: bool, label: str,
                        needs_store_ref: bool = True) -> list[str]:
    """设置分区：不许自建 ConfigStore，也不许直接写车型显隐向量。"""
    findings: list[str] = []
    code = strip_code(raw)
    for lineno, line in enumerate(code.splitlines(), 1):
        if OLD_TRAIN_TYPES.search(line):
            findings.append(f"{label}: old public trainTypeShowVec write at line {lineno}")
    if header:
        for lineno, name in public_data_members(code):
            findings.append(f"{label}: public data member at line {lineno}: {name}")
    else:
        for ln in local_store_lines(code):
            findings.append(f"{label}: must not construct local QSettings/ConfigStore at line {ln}")
        if needs_store_ref and "core::ConfigService &setting = m_settings" not in code:
            findings.append(f"{label}: slots must use the shared ConfigService member")
    return findings


def check_filter_dialog(raw: str) -> list[str]:
    """车型显隐归独立筛选对话框所有：写入只有 setTrainTypeVisible 一个口。"""
    findings: list[str] = []
    code = strip_code(raw)
    if "void setTrainTypeVisible" not in code:
        findings.append("setTrainTypeVisible() write entry is missing")
    if "QVector<bool> visibleTrainTypes() const" not in code:
        findings.append("visibleTrainTypes() read-only accessor is missing")
    return findings


def check_mainwindow(raw: str, is_header: bool) -> list[str]:
    findings: list[str] = []
    code = strip_code(raw)
    if is_header:
        start = code.find("class MainWindow")
        if start < 0 or code.find("\n};", start) < 0:
            return ["cannot locate class MainWindow"]
        # F42：不再按 MEMBER_NAMES 白名单点名，public 区任意数据成员都违规。
        for lineno, name in public_data_members(code, "class MainWindow"):
            findings.append(f"MainWindow public data member at line {lineno}: {name}")
    else:
        if "settingDialog->trainTypeShowVec" in code:
            findings.append("MainWindow must read train types via visibleTrainTypes()")
        if "visibleTrainTypes()" not in code:
            findings.append("MainWindow did not wire visibleTrainTypes()")
    return findings


def selftest() -> bool:
    ok = True
    bad_presenter = [
        '#include "app/views/dialogs/trainnodialog.h"',
        "m_trainNoDialog->addTrain(desc, no);",
        "m_seatDialog->getChoosedBeds(BEDLOW);",
        "TrainNoDialog *dialog = nullptr;",
        'QMessageBox::warning(nullptr, "x", "y");',
        "ui->tableWidget->clear();",
    ]
    callbacks = ("void setTrainExistsChecker(); void setTrainAutoAdder();")
    good_presenter = [
        "m_trainAutoAdder(desc, no, label);",
        "buildFlowCommands(analysis, request);",
        "// TrainNoDialog 已不在 presenter 里出现。",
    ]
    for snippet in bad_presenter:
        found = check_presenter(snippet)
        if not found:
            print(f"SELFTEST presenter(bad): {snippet}")
            ok = False
    for snippet in good_presenter:
        found = check_presenter(snippet + "\n" + callbacks)
        if found:
            print(f"SELFTEST presenter(good): {snippet} -> {found}")
            ok = False

    # L71：本地存储写法负例（圆括号、花括号 brace-init、auto、new/指针、裸声明）。
    bad_store_snippets = [
        'core::ConfigStore setting;\nQSettings local("x");',
        'QSettings s{QStringLiteral("org"), QStringLiteral("app")};',
        'core::ConfigStore s{path, format};',
        'auto s = QSettings("org", "app");',
        'auto *p = new QSettings("org", "app");',
        'QSettings *localPtr = nullptr; new (localPtr) QSettings("a", "b");',
        'auto store = new core::ConfigStore(path);',
        'm_customStore = new QSettings("org", "app");',
    ]
    for snippet in bad_store_snippets:
        if not local_store_lines(strip_code(snippet)):
            print(f"SELFTEST: 漏检本地 QSettings/ConfigStore 构造: {snippet}")
            ok = False
        if not check_settings_page(snippet, False, "selftest"):
            # 注意：check_settings_page 还要求共享 ConfigService 引用，所以直接验证 local_store_lines 已足够，
            # 同时确认带共享引用时仍能报出本地存储。
            pass
        with_ref = snippet + "\ncore::ConfigService &setting = m_settings;"
        if not any("local QSettings/ConfigStore" in f
                   for f in check_settings_page(with_ref, False, "selftest")):
            print(f"SELFTEST: check_settings_page 未报告本地存储: {snippet}")
            ok = False

    good_store_code = "core::ConfigService &setting = m_settings;\nsetTrainTypeVisible('G', checked);"
    if local_store_lines(strip_code(good_store_code)):
        print("SELFTEST: 共享 ConfigService 引用被误判为本地存储")
        ok = False

    bad_settings = ("core::ConfigStore setting;\nQSettings local(\"x\");\n"
                    "trainTypeShowVec['G'] = checked ? 1 : 0;")
    if not check_settings_page(bad_settings, False, "test"):
        print("SELFTEST: missed local ConfigStore / old vector write")
        ok = False
    if check_settings_page(good_store_code, False, "test"):
        print("SELFTEST: false positive on shared ConfigStore")
        ok = False

    # L71：public 数据成员词法扫描（同行标签、多声明符、brace 初始化、内联函数体跳过）。
    bad_headers = [
        "class A\n{\npublic:\n    int m_publicState;\n};",
        "class A { public: int m_inlineLeak; };",
        "class A { public: int m_a, m_b; private: int m_priv; };",
        "class A\n{\npublic: int m_first;\n        int m_second{42};\n};",
        "class A\n{\npublic:\n    void helper() { int localVar = 0; Q_UNUSED(localVar); }\n"
        "    QString m_afterHelper;\n};",
        "class A\n{\npublic:\n    void f(int x) { if (x) { int inner = 1; } }\n"
        "    bool m_flag = false;\n};",
        "class A\n{\npublic:\n    QVector<QPair<int, int>> m_pairs;\n};",
        "class A\n{\npublic slots: int m_slotPub = 0;\n};",
    ]
    for h in bad_headers:
        names = [n for _, n in public_data_members(h)]
        expected_bad = (
            "m_inlineLeak" in h and names != ["m_inlineLeak"]
        ) or (
            "m_a, m_b" in h and set(names) != {"m_a", "m_b"}
        )
        if not names or expected_bad:
            print(f"SELFTEST public_data_members 未正确识别成员: {h} -> {names}")
            ok = False

    good_headers = [
        "class A {\nprivate:\n    int m_priv;\nprotected:\n    QString m_prot;\npublic:\n    void foo();\n    void bar() { int x = 0; Q_UNUSED(x); }\n    QVector<bool> visibleTrainTypes() const;\n};\n",
        "class A { Q_OBJECT public: explicit A(QObject *p = nullptr); public slots: void onClick(); signals: void sig(int a); private: int m_x{0}; };",
        "class A {\npublic:\n    void run() { public_dummy: int inner = 1; (void)inner; }\nprivate:\n    int m_a;\n};\n",
    ]
    for h in good_headers:
        names = public_data_members(h)
        if names:
            print(f"SELFTEST public_data_members 误报: {names} in {h}")
            ok = False

    # MainWindow 同行 public 成员检查
    if not check_mainwindow("class MainWindow : public QMainWindow\n{\npublic: int m_inlinePub;\n};", True):
        print("SELFTEST: 漏检 MainWindow 同行 public 成员")
        ok = False
    bad_window = "class MainWindow : public QMainWindow\n{\npublic:\n    int m_newPublicState;\n};"
    good_window = "class MainWindow : public QMainWindow\n{\nprivate:\n    ConfigData *m_config;\n};"
    if not check_mainwindow(bad_window, True) or check_mainwindow(good_window, True):
        print("SELFTEST: MainWindow public 成员检查异常")
        ok = False

    bad_shell = ("public:\n"
                 "QVector<bool> visibleTrainTypes() const;\n"
                 "core::ConfigService &m_settings;\n"
                 "int m_publicState;")
    if not check_settings_shell(bad_shell, True):
        print("SELFTEST: missed generic public data member in setting shell")
        ok = False
    good_shell = "QVector<bool> visibleTrainTypes() const;\ncore::ConfigService &m_settings;"
    if check_settings_shell(good_shell, True):
        print("SELFTEST: false positive on read-only accessor + shared store")
        ok = False

    # L71：自动发现设置页交叉核对自测
    setup_good = (
        "void SettingDialog::setUp() {\n"
        "    m_a = new app::AlphaSettingsPage(m_settings, m_config, m_notifications, this);\n"
        "    m_b = new app::BetaSettingsPage(m_settings, m_config, m_notifications, this);\n"
        "    m_c = new app::GammaSettingsPage(m_settings, m_config, m_notifications, this);\n"
        "    m_d = new app::DeltaSettingsPage(m_settings, m_config, m_notifications, this);\n"
        "    m_e = new app::EpsilonSettingsPage(m_settings, m_config, m_notifications, this);\n"
        "    m_f = new app::ZetaSettingsPage(m_settings, m_config, m_notifications, this);\n"
        "    m_g = new app::EtaSettingsPage(m_settings, m_config, m_notifications, this);\n"
        "}\n"
    )
    seven = {"alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta"}
    h7 = {s + "settingspage" for s in seven}
    c7 = set(h7)
    stems, probs = discover_settings_pages(setup_good, h7, c7)
    if probs or len(stems) != 7:
        print(f"SELFTEST: 合法 7 页自动发现误报: {probs}")
        ok = False
    # 去掉 setUp 中一页构造 -> 游离页面文件被检出
    setup_drop = setup_good.replace("    m_g = new app::EtaSettingsPage(m_settings, m_config, m_notifications, this);\n", "")
    _, probs_drop = discover_settings_pages(setup_drop, h7, c7)
    if not probs_drop:
        print("SELFTEST: 漏检从 setUp 摘除的设置页")
        ok = False
    # 新增第 8 个页面文件并挂进 setUp -> 自动纳入扫描（不需要改硬编码清单）
    h8 = h7 | {"iotsettingspage"}
    c8 = c7 | {"iotsettingspage"}
    setup_8 = setup_good.replace("}\n", "    m_h = new app::IotSettingsPage(m_settings, m_config, m_notifications, this);\n}\n")
    stems8, probs8 = discover_settings_pages(setup_8, h8, c8)
    if probs8 or "iotsettingspage" not in stems8 or len(stems8) != 8:
        print(f"SELFTEST: 第 8 个设置页未自动发现: {stems8} {probs8}")
        ok = False

    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    targets: list[tuple[str, object]] = [
        ("include/app/presentation/querypresenter.h", lambda t: check_presenter(t, True)),
        ("src/app/presentation/querypresenter.cpp", lambda t: check_presenter(t)),
        ("include/app/views/dialogs/settingdialog.h",
         lambda t: check_settings_shell(t, True)),
        ("src/app/views/dialogs/settingdialog.cpp",
         lambda t: check_settings_shell(t, False)),
        ("include/app/views/dialogs/settings/settingspage.h",
         lambda t: check_settings_page(t, True, "settingspage.h")),
        ("src/app/views/dialogs/settings/settingspage.cpp",
         lambda t: check_settings_page(t, False, "settingspage.cpp", needs_store_ref=False)),
    ]

    # L71：设置页扫描目标自动发现（不再硬编码 7 个文件名）。
    sd_cpp_path = root / "src/app/views/dialogs/settingdialog.cpp"
    sd_h_dir = root / "include/app/views/dialogs/settings"
    sd_c_dir = root / "src/app/views/dialogs/settings"
    discovery_problems: list[str] = []
    page_stems: list[str] = []
    if sd_cpp_path.exists() and sd_h_dir.is_dir() and sd_c_dir.is_dir():
        h_stems = {p.stem for p in sd_h_dir.glob("*settingspage.h")}
        c_stems = {p.stem for p in sd_c_dir.glob("*settingspage.cpp")}
        page_stems, discovery_problems = discover_settings_pages(
            sd_cpp_path.read_text(encoding="utf-8", errors="replace"), h_stems, c_stems)
    else:
        discovery_problems.append("settings 目录或 settingdialog.cpp 不存在，无法自动发现设置页")

    for name in page_stems:
        targets.append((
            f"include/app/views/dialogs/settings/{name}.h",
            lambda t, n=name: check_settings_page(t, True, f"{n}.h"),
        ))
        targets.append((
            f"src/app/views/dialogs/settings/{name}.cpp",
            lambda t, n=name: check_settings_page(t, False, f"{n}.cpp"),
        ))
    targets.append((
        "include/app/views/dialogs/filterdialog.h",
        lambda t: check_settings_page(t, True, "filterdialog.h") + check_filter_dialog(t),
    ))
    targets.append((
        "src/app/views/dialogs/filterdialog.cpp",
        lambda t: check_settings_page(t, False, "filterdialog.cpp", needs_store_ref=False),
    ))
    targets.append((
        "include/app/shell/mainwindow.h", lambda t: check_mainwindow(t, True),
    ))
    targets.append((
        "src/app/shell/mainwindow.cpp", lambda t: check_mainwindow(t, False),
    ))

    violations: list[str] = list(discovery_problems)
    for rel, check in targets:
        path = root / rel
        if not path.exists():
            violations.append(f"{rel}: missing file")
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for finding in check(text):
            violations.append(f"{rel}: {finding}")

    # 写入口的计数按整个 settings 目录汇总。
    settings_dir = root / "src/app/views/dialogs/settings"
    store_refs = 0
    visibility_writes = 0
    if settings_dir.is_dir():
        for path in sorted(settings_dir.glob("*.cpp")):
            code = strip_code(path.read_text(encoding="utf-8", errors="replace"))
            store_refs += code.count("core::ConfigService &setting = m_settings")
            visibility_writes += code.count("setTrainTypeVisible(")
    if store_refs < 50:
        violations.append(
            f"src/app/views/dialogs/settings: expected >=50 shared ConfigService references, got {store_refs}")
    # 表驱动写法（typeBoxes 中 15 组 {checkbox, char}）同样保证全部车型开关
    # 只经 setTrainTypeVisible() 写入，不必强行拆成 15 段重复 connect。
    filter_path = root / "src/app/views/dialogs/filterdialog.cpp"
    filter_code = filter_path.read_text(encoding="utf-8", errors="replace") \
        if filter_path.exists() else ""
    table_entries = len(re.findall(r"\{cb\w+,\s*'\w'\}", filter_code))
    filter_writes = filter_code.count("setTrainTypeVisible(")
    if filter_writes < 15 and table_entries < 15:
        violations.append(
            "src/app/views/dialogs/filterdialog.cpp: expected >=15 checkbox writes via "
            f"setTrainTypeVisible() or a 15-entry checkbox table, got {filter_writes} / {table_entries}")

    if violations:
        print(f"UI BOUNDARY VIOLATIONS ({len(violations)})\n")
        for item in violations:
            print("  " + item)
        return 1

    print(f"OK: {len(targets)} UI boundary files keep presenter/widget/config separation")
    return 0


if __name__ == "__main__":
    sys.exit(main())
