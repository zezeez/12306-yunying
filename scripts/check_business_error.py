#!/usr/bin/env python3
"""P3-9 / A8 门禁：业务错误分类集中在单一函数，文案判定不得散落。

12306 回包目前只有 status=false + 中文 messages，没有稳定的数字错误码字段，
因此「优先错误码」暂不可实施。但必须保证文案判定集中在
FlowController::classifyBusinessReply() 一处：任何回包函数若散落
contains("重新登录"/"系统忙") 之类的判断，服务端改文案时就要改多处，
且无法统一记录命中日志。

本门禁相对旧版补上三件事（P3-9）：
  * 扫描范围从两个 replies 文件扩大到整个 src/net（.cpp/.h）；
  * 识别 contains/startsWith/endsWith/indexOf/lastIndexOf/compare/==/!=
    等多种判定写法，以及 _()/tr()/QStringLiteral/QLatin1String/fromUtf8/
    裸字面量等多种字符串包装；
  * 跟踪 `const QString token = _("系统忙"); msg.contains(token)` 这类别名写法。

用于「分类」的文案仍允许出现在日志与 businessReply(..., token) 的 message
参数里；只有把它当判定条件才报红。集中判定函数体本身从扫描中剔除。

Run:  python scripts/check_business_error.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

# 必须与 classifyBusinessReply() 里的判定词一致；新增分类词要同时改这里和该函数。
FORBIDDEN = (
    "重新登录", "登陆状态", "未登陆", "未登录",
    "系统忙", "稍后再试", "请重试", "未查询到订单结果",
)
TOKEN_ALT = "|".join(re.escape(token) for token in FORBIDDEN)

# 字符串的各种包装写法；重复的括号只消耗开头，命中字面量即可。
WRAP = (
    r"(?:_\s*\(\s*|QObject::tr\s*\(\s*|tr\s*\(\s*|QStringLiteral\s*\(\s*|"
    r"QLatin1String\s*\(\s*|QString::fromUtf8\s*\(\s*|QString::fromLatin1\s*\(\s*)*"
)
PREDICATE = r"(?:contains|startsWith|endsWith|indexOf|lastIndexOf|compare)"

# 直接判定：msg.contains(_("系统忙")) / msg.indexOf(QStringLiteral("...")) >= 0
RE_DIRECT = re.compile(
    r"\.\s*" + PREDICATE + r"\s*\(\s*" + WRAP + r"[\"'](" + TOKEN_ALT + r")[\"']"
)
# 等值判定：msg == _("系统忙") / kind != QStringLiteral("...")
RE_EQUAL = re.compile(
    r"(?:==|!=)\s*" + WRAP + r"[\"'](" + TOKEN_ALT + r")[\"']"
)
# 别名声明：const QString token = _("系统忙") / auto t = QStringLiteral("...")
RE_ALIAS_DECL = re.compile(
    r"\b(?:const\s+)?(?:QString|QStringView|QLatin1String|auto)\s+([A-Za-z_]\w*)"
    r"\s*=\s*" + WRAP + r"[\"'](" + TOKEN_ALT + r")[\"']"
)
RE_ALIAS_USE = re.compile(
    r"\.\s*" + PREDICATE + r"\s*\(\s*([A-Za-z_]\w*)\s*(?:,|\))"
)

CLASSIFIER_SIGNATURE = "FlowController::classifyBusinessReply"


def strip_comments(text: str) -> str:
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    return text


def function_body(text: str, signature: str) -> str | None:
    pos = text.find(signature)
    if pos < 0:
        return None
    brace = text.find("{", pos)
    if brace < 0:
        return None
    depth = 0
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return text[pos:i + 1]
    return None


def scan_text(text: str, rel: str) -> list[str]:
    """返回该文件里散落的文案判定；text 应已去掉注释。"""
    code = strip_comments(text)
    findings: list[str] = []

    aliases: dict[str, str] = {}
    for match in RE_ALIAS_DECL.finditer(code):
        aliases[match.group(1)] = match.group(2)

    for match in RE_DIRECT.finditer(code):
        lineno = code.count("\n", 0, match.start()) + 1
        findings.append(
            f"{rel}:{lineno}: 文案判定「{match.group(1)}」应收敛到 classifyBusinessReply()")
    for match in RE_EQUAL.finditer(code):
        lineno = code.count("\n", 0, match.start()) + 1
        findings.append(
            f"{rel}:{lineno}: 文案等值判定「{match.group(1)}」应收敛到 classifyBusinessReply()")
    for name, token in aliases.items():
        use = re.compile(
            r"\.\s*" + PREDICATE + r"\s*\(\s*" + re.escape(name) + r"\s*(?:,|\))")
        for match in use.finditer(code):
            lineno = code.count("\n", 0, match.start()) + 1
            findings.append(
                f"{rel}:{lineno}: 别名判定「{name}」→「{token}」应收敛到 classifyBusinessReply()")
    return findings


def classifier_findings(base: str) -> list[str]:
    """集中判定函数必须存在，且覆盖全部已知分类词。"""
    body = function_body(strip_comments(base), CLASSIFIER_SIGNATURE)
    if body is None:
        return ["src/net/orderflow/flowcontroller.cpp: 缺少 classifyBusinessReply() 实现"]
    findings: list[str] = []
    for marker in ("SessionExpired", "Transient", "BusinessRejected"):
        if marker not in body:
            findings.append(f"classifyBusinessReply: 缺少 {marker} 分类分支")
    for token in FORBIDDEN:
        if token not in body:
            findings.append(f"classifyBusinessReply: 缺少分类词「{token}」")
    return findings


def selftest() -> bool:
    bad = [
        'if (msg.contains(_("系统忙"))) return;',
        'if (msg.contains(QStringLiteral("系统忙"))) return;',
        'if (msg.contains("系统忙")) return;',
        'if (msg.startsWith(QLatin1String("重新登录"))) return;',
        'if (msg.indexOf(tr("稍后再试")) >= 0) return;',
        'if (msg == _("未查询到订单结果")) return;',
        'const QString token = QStringLiteral("系统忙"); if (msg.contains(token)) return;',
        'auto t = _("请重试"); if (detail.compare(t) == 0) return;',
    ]
    good = [
        'logMessage(_("系统忙，请稍后再试！"));',
        'businessReply(replyCheck, core::FailureCategory::Transient, _("系统忙"));',
        'if (msg.contains(otherKey)) return;',
        'const QString token = QStringLiteral("系统忙"); logMessage(token);',
        '// if (msg.contains(_("系统忙"))) return;',
    ]
    ok = True
    for snippet in bad:
        if not scan_text(snippet, "fx.cpp"):
            print(f"SELFTEST: missed scattered business classification: {snippet}")
            ok = False
    for snippet in good:
        if scan_text(snippet, "fx.cpp"):
            print(f"SELFTEST: false positive on business message: {snippet}")
            ok = False

    good_classifier = (
        "void FlowController::classifyBusinessReply() {\n"
        "  if (message.contains(_(\"重新登录\")) || message.contains(_(\"登陆状态\")) ||\n"
        "      message.contains(_(\"未登陆\")) || message.contains(_(\"未登录\"))) {\n"
        "    return base.withCategory(core::FailureCategory::SessionExpired, message);\n"
        "  }\n"
        "  if (message.contains(_(\"系统忙\")) || message.contains(_(\"稍后再试\")) ||\n"
        "      message.contains(_(\"请重试\")) || message.contains(_(\"未查询到订单结果\"))) {\n"
        "    return base.withCategory(core::FailureCategory::Transient, message);\n"
        "  }\n"
        "  return base.withCategory(core::FailureCategory::BusinessRejected, message);\n"
        "}\n"
    )
    bad_classifier = good_classifier.replace('message.contains(_("请重试")) || ', "")
    if classifier_findings(good_classifier):
        print("SELFTEST: false positive on central classifier")
        ok = False
    if not classifier_findings(bad_classifier):
        print("SELFTEST: missed missing classifier token")
        ok = False
    return ok


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1

    problems: list[str] = []
    base_path = root / "src/net/orderflow/flowcontroller.cpp"
    if not base_path.exists():
        problems.append(f"{base_path.as_posix()}: 缺少 flowcontroller.cpp")
        base = ""
    else:
        base = base_path.read_text(encoding="utf-8", errors="replace")
        problems.extend(classifier_findings(base))

    scanned = 0
    net_dir = root / "src/net"
    for path in sorted(net_dir.rglob("*")) if net_dir.is_dir() else []:
        if path.suffix not in (".cpp", ".h", ".hpp"):
            continue
        scanned += 1
        rel = path.relative_to(root).as_posix()
        text = path.read_text(encoding="utf-8", errors="replace")
        if rel.endswith("flowcontroller.cpp"):
            # 集中判定函数里的 contains 是允许的，其余部分照常扫描。
            body = function_body(text, CLASSIFIER_SIGNATURE)
            if body:
                text = text.replace(body, "", 1)
        problems.extend(scan_text(text, rel))

    if scanned == 0:
        problems.append(f"{net_dir.as_posix()}: 扫描范围为空（无 src/net 源文件）")

    if problems:
        print("BUSINESS_ERROR VIOLATIONS:")
        for item in problems:
            print("  " + item)
        return 1
    print(f"OK: 业务错误文案判定集中在 classifyBusinessReply()，扫描 {scanned} 个 net 源文件")
    return 0


if __name__ == "__main__":
    sys.exit(main())
