#!/usr/bin/env python3
"""固定 M4 的边界：配置规则在 core，视图只做控件 ↔ DTO 绑定。

禁止回潮的四种写法：
  1. 视图（或任何 app 非组合根代码）直接构造 / 持有 core::ConfigStore；
  2. 设置页视图里自己写域名 → SMTP 服务器映射表；
  3. 登录密码被 trimmed()；
  4. 时间区间在视图里用 hour()+1 / hour()-1 构造 QTime 并写 hour 键。

Run:  python scripts/check_config_service.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

LOCAL_STORE = re.compile(r"\bcore::ConfigStore\s+(?:[A-Za-z_]\w*\s*[&*]?\s*)?[A-Za-z_]\w*\s*[;=]")
STORE_TYPE = re.compile(r"\bcore::ConfigStore\b")
SMTP_LITERAL = re.compile(r'["\']smtp\.')
PASSWORD_TRIM = re.compile(r"\bpasswd\w*\s*(?:=|\.)\s*[^;\n]*\.trimmed\s*\(")
HOUR_ARITH = re.compile(r"\bhour\s*\(\s*\)\s*[+-]\s*1\b|QTime\s*\(\s*[^)]*hour\s*\(\s*\)\s*[+-]\s*1")
DATE_RULE = re.compile(r"QDate::fromString\s*\(\s*uc\.tourDate")


def strip_code(text: str) -> str:
    """去掉注释，保留字符串字面量（SMTP 字面量需要靠它抓到）。"""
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
            out.append(c)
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
        out.append(c)
        i += 1
    return "".join(out)


def check_singleton_publish(root: Path) -> list[str]:
    """P3-1：单例指针必须在配置加载与首份快照发布之后才可见。"""
    path = root / "src/core/config/appconfig.cpp"
    if not path.exists():
        return [f"{path.as_posix()}: 缺少 appconfig.cpp，无法校验单例发布时机"]
    code = strip_code(path.read_text(encoding="utf-8", errors="replace"))
    m = re.search(r"AppConfig::AppConfig\s*\([^)]*\)\s*:\s*[^{]*\{", code)
    if m is None:
        return [f"{path.as_posix()}: 找不到 AppConfig 构造函数"]
    brace = code.find("{", m.end() - 1)
    depth = 0
    end = brace
    for i in range(brace, len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                end = i + 1
                break
    body = code[brace:end]
    markers = {
        "loadFromStore": "configData.loadFromStore()",
        "publishSnapshot": "publishedSnapshot =",
        "publishSingleton": "s_instance = this",
    }
    pos = {name: body.find(marker) for name, marker in markers.items()}
    for name, where in pos.items():
        if where < 0:
            return [f"{path.as_posix()}: 构造函数缺少 {markers[name]}"]
    if not (pos["loadFromStore"] < pos["publishSnapshot"] < pos["publishSingleton"]):
        return [f"{path.as_posix()}: P3-1 s_instance 早于 loadFromStore/publishedSnapshot"]
    return []


def check_file(rel: str, text: str) -> list[str]:
    code = strip_code(text)
    findings: list[str] = []
    for lineno, line in enumerate(code.splitlines(), 1):
        if LOCAL_STORE.search(line) or STORE_TYPE.search(line):
            findings.append(f"{rel}:{lineno}: 视图不得直接构造/持有 ConfigStore")
        if PASSWORD_TRIM.search(line):
            findings.append(f"{rel}:{lineno}: 登录密码不得 trimmed()")
        if HOUR_ARITH.search(line):
            findings.append(f"{rel}:{lineno}: 时间区间小时不得在视图里 ±1")
        if rel.endswith("notifysettingspage.cpp") and SMTP_LITERAL.search(line):
            findings.append(f"{rel}:{lineno}: SMTP 映射不得写在设置页视图里")
        if rel.endswith("querypanel.cpp") and DATE_RULE.search(line):
            findings.append(f"{rel}:{lineno}: 查询日期规范化不得写在面板里")
    return findings


def selftest() -> bool:
    ok = True
    bad = [
        ("include/app/views/dialogs/x.h", "core::ConfigStore m_settings;"),
        ("src/app/views/dialogs/logindialog.cpp", "QString passwd = passwdLe->text().trimmed();"),
        ("src/app/views/dialogs/trainnodialog.cpp", "QTime(time.hour() + 1, 0);"),
        ("src/app/views/dialogs/settings/notifysettingspage.cpp", '"smtp.163.com"'),
        ("src/app/views/widgets/querypanel.cpp", "QDate::fromString(uc.tourDate, fmt);"),
    ]
    good = [
        ("include/app/views/dialogs/settings/settingspage.h", "core::ConfigService &m_settings;"),
        ("src/app/views/dialogs/logindialog.cpp",
         "core::LoginCredentials::fromRawInput(userNameLe->text(), passwdLe->text())"),
        ("src/app/views/dialogs/trainnodialog.cpp", "core::nextHour(time.hour())"),
        ("src/app/views/dialogs/settings/notifysettingspage.cpp", "m_settings.smtpServerForDomain(text)"),
        ("src/app/views/widgets/querypanel.cpp", "m_configService.normalizedQueryDate(curDate)"),
    ]
    for rel, snippet in bad:
        if not check_file(rel, snippet):
            print(f"SELFTEST missed: {snippet}")
            ok = False
    for rel, snippet in good:
        if check_file(rel, snippet):
            print(f"SELFTEST false positive: {snippet}")
            ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    violations: list[str] = []
    scanned = 0
    # CPL-2：门禁注释与契约声称管"任何 app 非组合根代码"，但原实现只扫
    # views 两个目录；controllers/presentation/services/state/shell 等目录
    # 里直接持有 ConfigStore、trim 密码、视图内 ±1 小时都能逃过。扩大到整个
    # app 树，让规则覆盖范围与声称的一致（实测各目录当前均零命中）。
    for base in ("src/app", "include/app"):
        for path in sorted((root / base).rglob("*")):
            if path.suffix not in (".cpp", ".h"):
                continue
            scanned += 1
            violations.extend(check_file(path.relative_to(root).as_posix(),
                                         path.read_text(encoding="utf-8", errors="replace")))
    if scanned == 0:
        violations.append(f"{root}: 扫描范围为空（无 src/app / include/app 源文件）")

    # P3-1：单例发布顺序属于配置服务的硬契约，不能只在代码注释里写。
    violations.extend(check_singleton_publish(root))

    # 规则本身必须留在 core，并被编进 corelib。
    pro = (root / "src/core/corelib.pro").read_text(encoding="utf-8")
    for token in ("config/config_service.cpp", "domain/login_credentials.cpp",
                  "domain/smtp_directory.cpp", "domain/time_window.cpp",
                  "domain/query_date.cpp"):
        if token not in pro:
            violations.append(f"src/core/corelib.pro: 缺少 {token}")

    if violations:
        print(f"CONFIG SERVICE VIOLATIONS ({len(violations)})\n")
        for item in violations:
            print("  " + item)
        return 1
    print(f"OK: {scanned} app files keep config rules in core")
    return 0


if __name__ == "__main__":
    sys.exit(main())
