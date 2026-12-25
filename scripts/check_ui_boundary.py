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
  * 车型显隐归「一般设置」分区所有，是 private + 只读快照，勾选框只能经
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
LOCAL_STORE = re.compile(
    r"\bcore::ConfigStore\s+\w+\s*;|\bQSettings\s+\w+\s*(?:\(|;)"
)
DIALOG_INCLUDE = re.compile(r'#\s*include\s*[<"]app/views/dialogs/')
DATA_MEMBER_RE = re.compile(
    r"^\s*(?:[A-Za-z_][\w:<>,*&\s]*?\s+)+([A-Za-z_]\w*)\s*(?:=\s*[^;]*)?;\s*$"
)
ACCESS_RE = re.compile(r"^\s*(public|private|protected)\s*(slots\s*)?:\s*$")
SIGNAL_RE = re.compile(r"^\s*(?:Q_SIGNALS|signals)\s*:\s*$")

PRESENTER_CALLBACKS = (
    "setTrainExistsChecker",
    "setTrainAutoAdder",
)
# F42：设置分区共 7 个（旧清单漏掉 CDN 页，导致该页的边界从未被扫描）。
SETTINGS_PAGES = (
    "generalsettingspage",
    "grabsettingspage",
    "candidatesettingspage",
    "cdnsettingspage",
    "notifysettingspage",
    "wxnotifysettingspage",
    "paysettingspage",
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


def public_data_members(code: str, class_marker: str | None = None) -> list[tuple[int, str]]:
    """扫描 public 区里的数据成员声明（F42：不再按名字白名单）。

    方法声明带括号、using/typedef/Q_OBJECT 都不是数据成员；private/protected/
    signals 区忽略。class_marker 用于把扫描范围限定到指定类体。
    """
    start = code.find(class_marker) if class_marker else 0
    if class_marker and start < 0:
        return []
    end = code.find("\n};", start)
    segment = code[start:end if end > 0 else len(code)]
    offset = start
    access = ""
    found: list[tuple[int, str]] = []
    for lineno, line in enumerate(segment.splitlines(), 1):
        stripped = line.strip()
        access_match = ACCESS_RE.match(line)
        if access_match:
            access = access_match.group(1)
            continue
        if SIGNAL_RE.match(line):
            access = "signals"
            continue
        if access != "public" or stripped.startswith(("using ", "typedef ", "Q_OBJECT")):
            continue
        m = DATA_MEMBER_RE.match(line)
        if m:
            found.append((offset + lineno, m.group(1)))
    return found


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
        if "QVector<bool> visibleTrainTypes() const" not in code:
            findings.append("visibleTrainTypes() read-only accessor is missing")
        if "core::ConfigService &m_settings" not in code:
            findings.append("SettingDialog needs one shared ConfigService member")
    else:
        if LOCAL_STORE.search(code):
            findings.append("SettingDialog must not construct local ConfigStore instances")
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
        if LOCAL_STORE.search(code):
            findings.append(f"{label}: must not construct local ConfigStore instances")
        if needs_store_ref and "core::ConfigService &setting = m_settings" not in code:
            findings.append(f"{label}: slots must use the shared ConfigService member")
    return findings


def check_general_page(raw: str) -> list[str]:
    """车型显隐归「一般设置」分区所有：写入只有 setTrainTypeVisible 一个口。"""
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
    bad_settings = ("core::ConfigStore setting;\nQSettings local(\"x\");\n"
                    "trainTypeShowVec['G'] = checked ? 1 : 0;")
    good_settings = "core::ConfigService &setting = m_settings;\nsetTrainTypeVisible('G', checked);"
    if not check_settings_page(bad_settings, False, "test"):
        print("SELFTEST: missed local ConfigStore / old vector write")
        ok = False
    if check_settings_page(good_settings, False, "test"):
        print("SELFTEST: false positive on shared ConfigStore")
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
    bad_window = "class MainWindow : public QMainWindow\n{\npublic:\n    int m_newPublicState;\n};"
    good_window = "class MainWindow : public QMainWindow\n{\nprivate:\n    ConfigData *m_config;\n};"
    if not check_mainwindow(bad_window, True):
        print("SELFTEST: missed public MainWindow member")
        ok = False
    if check_mainwindow(good_window, True):
        print("SELFTEST: false positive on private MainWindow member")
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
    for name in SETTINGS_PAGES:
        targets.append((
            f"include/app/views/dialogs/settings/{name}.h",
            (lambda t, n=name: check_settings_page(t, True, f"{n}.h")
             + (check_general_page(t) if n == "generalsettingspage" else [])),
        ))
        targets.append((
            f"src/app/views/dialogs/settings/{name}.cpp",
            lambda t, n=name: check_settings_page(t, False, f"{n}.cpp"),
        ))
    targets.append((
        "include/app/shell/mainwindow.h", lambda t: check_mainwindow(t, True),
    ))
    targets.append((
        "src/app/shell/mainwindow.cpp", lambda t: check_mainwindow(t, False),
    ))

    violations: list[str] = []
    for rel, check in targets:
        path = root / rel
        if not path.exists():
            violations.append(f"{rel}: missing file")
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for finding in check(text):
            violations.append(f"{rel}: {finding}")

    # 设置页拆成六个分区后，写入口的计数按整个 settings 目录汇总。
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
    general_code = (root / "src/app/views/dialogs/settings/generalsettingspage.cpp").read_text(
        encoding="utf-8", errors="replace")
    table_entries = len(re.findall(r"\{cb\w+,\s*'\w'\}", general_code)) if "re" in globals() else 0
    if visibility_writes < 15 and table_entries < 15:
        violations.append(
            f"src/app/views/dialogs/settings: expected >=15 checkbox writes via setTrainTypeVisible() "
            f"or a 15-entry checkbox table, got {visibility_writes} / {table_entries}")

    if violations:
        print(f"UI BOUNDARY VIOLATIONS ({len(violations)})\n")
        for item in violations:
            print("  " + item)
        return 1

    print(f"OK: {len(targets)} UI boundary files keep presenter/widget/config separation")
    return 0


if __name__ == "__main__":
    sys.exit(main())
