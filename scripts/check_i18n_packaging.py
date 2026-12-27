#!/usr/bin/env python3
"""守住发布包 Qt 中文翻译与启动期日志契约（E 组 M31）。

  - release.yml Windows：windeployqt 不得带 --no-translations；发布包必须有
    translations/qtbase_zh_CN.qm 的兜底拷贝与 Test-Path + throw 校验。
  - release.yml macOS：必须保证 Contents/Resources/translations/qtbase_zh_CN.qm
    存在，并有 test -f fail-fast 校验。
  - qti18n.cpp：翻译搜索目录含 QLibraryInfo::paths(TranslationsPath)、
    <程序目录>/translations 以及 macOS bundle 的 Resources/translations 与 Translations；
    QTranslator::load 返回值受检；installQtChineseTranslator 成功/失败均写 LogBus。
  - main.cpp：经 installQtChineseTranslator 加载翻译；LogBus 只声明一次且早于翻译加载；
    QSS 打开失败 else 分支写 logBus.post(...)。
  - applib.pro 收录 qti18n.cpp/qti18n.h；控件测试含 M31 回归用例。

用法：python scripts/check_i18n_packaging.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def strip_yaml_comments(text: str) -> str:
    return re.sub(r"(?m)^\s*#.*$", "", text)


def function_body(text: str, signature: str) -> str:
    code = strip_comments(text)
    pos = code.find(signature)
    if pos < 0:
        return ""
    start = code.find("{", pos)
    if start < 0:
        return ""
    depth = 0
    for i in range(start, len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                return code[start:i + 1]
    return ""


def job_segment(text: str, job_marker: str) -> str:
    start = text.find(job_marker)
    if start < 0:
        return ""
    tail = text[start + len(job_marker):]
    nxt = tail.find("\n  build-and-publish-")
    return tail[:nxt] if nxt > 0 else tail


PATHS = {
    "release": ".github/workflows/release.yml",
    "qti18n": "src/app/services/qti18n.cpp",
    "theme": "src/app/services/theme.cpp",
    "main": "src/app/main.cpp",
    "app_pro": "src/applib/applib.pro",
    "tests": "tests/app/widgets/tst_widgets.cpp",
}


def findings_from_texts(raw: dict[str, str]) -> list[str]:
    problems: list[str] = []
    release = strip_yaml_comments(raw["release"])
    texts = {k: strip_comments(v) for k, v in raw.items() if k != "release"}

    # ---- release.yml 打包翻译 ----
    win = job_segment(release, "build-and-publish-windows:")
    if not win:
        problems.append("release.yml: 找不到 Windows 打包 job（M31）")
    else:
        if "--no-translations" in win:
            problems.append("release.yml Windows: windeployqt 仍带 --no-translations（M31）")
        for token in ("qtbase_zh_CN.qm", "translations", "Test-Path", "throw"):
            if token not in win:
                problems.append(f"release.yml Windows: 缺少 {token} 翻译打包/校验（M31）")
    mac = job_segment(release, "build-and-publish-macos:")
    if not mac:
        problems.append("release.yml: 找不到 macOS 打包 job（M31）")
    else:
        for token in ("qtbase_zh_CN.qm", "Resources/translations", "test -f"):
            if token not in mac:
                problems.append(f"release.yml macOS: 缺少 {token} 翻译打包/校验（M31）")

    # ---- qti18n.cpp 搜索目录与加载结果处理 ----
    qt = texts["qti18n"]
    search = function_body(qt, "QStringList qtTranslatorSearchDirs")
    if "QLibraryInfo::paths(QLibraryInfo::TranslationsPath)" not in search:
        problems.append("qti18n.cpp: 搜索目录缺少 QLibraryInfo::paths(TranslationsPath)（M31）")
    if "applicationDirPath()" not in search or "/translations" not in search:
        problems.append("qti18n.cpp: 搜索目录缺少 <程序目录>/translations 兜底（M31）")
    if "Resources/translations" not in search or "/../Translations" not in search:
        problems.append("qti18n.cpp: 搜索目录缺少 macOS bundle 翻译目录候选（M31）")
    load = function_body(qt, "std::unique_ptr<QTranslator> loadQtBaseTranslator")
    if not re.search(r"if\s*\(\s*translator->load\s*\(", load) or "return nullptr" not in load:
        problems.append("qti18n.cpp: loadQtBaseTranslator 须判断 load() 返回值并在失败时返回 nullptr（M31）")
    inst = function_body(qt, "bool installQtChineseTranslator")
    fail_branch = function_body(inst, "if (!translator)")
    if "logBus.post(" not in fail_branch or "return false" not in fail_branch:
        problems.append("qti18n.cpp installQtChineseTranslator: 失败分支必须写 LogBus 并返回 false（M31）")
    if "installTranslator(" not in inst or "logBus.post(" not in inst:
        problems.append("qti18n.cpp installQtChineseTranslator: 成功路径须安装翻译并写 LogBus（M31）")

    # ---- main.cpp 接线（主题模块承担 QSS 加载与失败日志） ----
    main = texts["main"]
    if "installQtChineseTranslator(a, logBus)" not in main:
        problems.append("main.cpp: 未调用 installQtChineseTranslator(a, logBus)（M31）")
    log_decl = main.find("core::LogBus logBus;")
    if main.count("core::LogBus logBus;") != 1 or log_decl < 0 or log_decl > main.find("installQtChineseTranslator("):
        problems.append("main.cpp: LogBus 须只声明一次且位于翻译加载之前（M31）")
    if "app::theme::applyTheme(" not in main or "modeSettingKey()" not in main:
        problems.append("main.cpp: 须经 app::theme::applyTheme 按配置应用主题（#12）")

    # ---- theme.cpp：QSS 变体加载失败写 LogBus（原 main.cpp QSS 失败日志契约移到这里） ----
    theme = texts["theme"]
    if "main-dark.qss" not in theme or "main.qss" not in theme:
        problems.append("theme.cpp: 须按主题加载 main.qss / main-dark.qss 变体（#12）")
    if "buildDarkPalette" not in theme or "buildLightPalette" not in theme:
        problems.append("theme.cpp: 须提供浅色/深色两套调色板（#12）")
    load_body = function_body(theme, "bool loadStylesheet")
    if "log->post(" not in load_body or "return false" not in load_body:
        problems.append("theme.cpp loadStylesheet: 打开失败必须写 LogBus 并回落浅色（M31）")

    # ---- 工程与测试接线 ----
    if "services/qti18n.cpp" not in raw["app_pro"] or "services/qti18n.h" not in raw["app_pro"]:
        problems.append("applib.pro: 未收录 services/qti18n.cpp 或 qti18n.h（M31）")
    if "qtTranslatorLoadFromDirAndMissingDirReturnsNull" not in raw["tests"]:
        problems.append("tst_widgets.cpp: 缺少 M31 Qt 翻译加载回归测试（M31）")

    return problems


def selftest() -> bool:
    good = {
        "release": """
build-and-publish-windows:
  run: |
    windeployqt --release "$pkg\\yuny.exe"
    if (-not (Test-Path "$pkg\\translations\\qtbase_zh_CN.qm")) { Copy-Item a qtbase_zh_CN.qm }
    if (-not (Test-Path "$pkg\\translations\\qtbase_zh_CN.qm")) { throw "missing" }
build-and-publish-macos:
  run: |
    macdeployqt app
    test -f "$APP_DIR/Contents/Resources/translations/qtbase_zh_CN.qm"
""",
        "qti18n": """
QStringList qtTranslatorSearchDirs() { QStringList d = QLibraryInfo::paths(QLibraryInfo::TranslationsPath); d << QCoreApplication::applicationDirPath() + "/translations" << a + "/../Resources/translations" << b + "/../Translations"; return d; }
std::unique_ptr<QTranslator> loadQtBaseTranslator(const QStringList &dirs, QString *f) { if (translator->load(l, "qtbase", "_", dir)) { return translator; } return nullptr; }
bool installQtChineseTranslator(QApplication &app, core::LogBus &logBus) { if (!translator) { logBus.post(msg); return false; } app.installTranslator(translator.get()); logBus.post(ok); return true; }
""",
        "theme": """
bool loadStylesheet(QApplication &app, bool dark, core::LogBus *log) { const QString path = dark ? QStringLiteral(":/res/main-dark.qss") : QStringLiteral(":/res/main.qss"); QFile qss(path); if (qss.open(QFile::ReadOnly)) { app.setStyleSheet(qss.readAll()); return true; } if (log != nullptr) { log->post(err); } return false; }
QString modeSettingKey() { return QStringLiteral("Appearance/Theme"); }
QPalette buildLightPalette() { return pal; }
QPalette buildDarkPalette() { return pal; }
void applyTheme(QApplication &app, Mode mode, core::LogBus *log) { app.setPalette(pal); loadStylesheet(app, true, log); }
""",
        "main": """
int main(int argc, char *argv[]) {
    QApplication a(argc, argv);
    core::LogBus logBus;
    app::installQtChineseTranslator(a, logBus);
    core::ConfigService configService;
    app::theme::applyTheme(a, app::theme::modeFromSetting(configService.value(app::theme::modeSettingKey(), _("light")).toString()), &logBus);
    core::AppRuntime r(a, logBus, cfg); return r.run();
}
""".replace("core::AppRuntime", "AppRuntime"),
        "app_pro": "SOURCES += services/qti18n.cpp\nHEADERS += services/qti18n.h\n",
        "tests": "void qtTranslatorLoadFromDirAndMissingDirReturnsNull();\n",
    }
    base = findings_from_texts(good)
    if base:
        print("SELFTEST: 合法样本未通过：", base)
        return False

    cases = [
        ("Windows 重新加回 --no-translations", "release",
         "windeployqt --release \"$pkg\\yuny.exe\"", "windeployqt --release --no-translations \"$pkg\\yuny.exe\""),
        ("Windows 缺 qtbase 兜底校验", "release", "Test-Path", "TestFileX"),
        ("macOS 缺 test -f 校验", "release", "test -f", "test -d"),
        ("qti18n 缺程序目录 translations 兜底", "qti18n", "/translations\"", "/i18n\""),
        ("qti18n 忽略 load 返回值", "qti18n",
         "if (translator->load(l, \"qtbase\", \"_\", dir))", "translator->load(l, \"qtbase\", \"_\", dir); if (true)"),
        ("qti18n 失败分支不写日志", "qti18n", "logBus.post(msg);", ""),
        ("theme 缺深色 QSS 变体", "theme", "main-dark.qss", "dark-styles.qss"),
        ("theme 加载失败不写日志", "theme", "log->post(err);", ""),
        ("main 漏主题应用入口", "main", "app::theme::applyTheme(", "app::applyLegacyTheme("),
        ("main LogBus 声明晚于翻译加载", "main",
         "core::LogBus logBus;\n    app::installQtChineseTranslator(a, logBus);",
         "app::installQtChineseTranslator(a, logBus);\n    core::LogBus logBus;"),
        ("applib.pro 漏编 qti18n.cpp", "app_pro", "services/qti18n.cpp", "services/other.cpp"),
        ("漏 M31 测试", "tests", "qtTranslatorLoadFromDirAndMissingDirReturnsNull", "removed"),
    ]
    for name, key, old, new in cases:
        if old not in good[key]:
            print(f"SELFTEST: 锚点失效 {name}")
            return False
        bad = dict(good)
        bad[key] = bad[key].replace(old, new)
        if not findings_from_texts(bad):
            print(f"SELFTEST: 漏检 {name}")
            return False
    return True


def main() -> int:
    ap = argparse.ArgumentParser(description="校验 Qt 中文翻译打包与启动期日志契约（M31）")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    texts = {}
    for key, rel in PATHS.items():
        p = root / rel
        texts[key] = p.read_text(encoding="utf-8-sig", errors="replace") if p.exists() else ""
    problems = findings_from_texts(texts)
    if problems:
        print(f"I18N PACKAGING VIOLATIONS ({len(problems)}):")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: Qt 中文翻译随包分发、多目录兜底加载与失败日志契约完整（M31）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
