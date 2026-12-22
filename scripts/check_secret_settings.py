#!/usr/bin/env python3
"""守住新一轮评审 N02/N37/N01-N81/N03/N47/N67 的修复契约。

N02：ConfigStore::remove 不得在写保护下静默丢弃——模型持有的键必须退回默认值
     并交由外层 commit 回放删除；codec->remove() 的嵌套循环后必须用 revision
     比对，若用户重入写了新值则按"最后意图"作废本次删除。
N37：remove 删除秘密键后必须作废 (明文→密文) 缓存，避免重存同一明文写回悬空标记。
N01/N81：退出时 commitNow() 之后再循环 waitForPending() 到无新任务。
N03：邮箱授权码 / 微信 SendKey 不得用 textChanged 逐键写秘密键，改 editingFinished；
     回填用 QSignalBlocker。
N47：勾选"记住授权码"时把当前编辑框文本写入模型/磁盘。
N67：取消"记住 SendKey"时清空输入框并 remove(kWxNotifySendKey)。

用法：python scripts/check_secret_settings.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def strip_comments(text: str) -> str:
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


def func_body(text: str, signature: str) -> str:
    m = re.search(re.escape(signature) + r"\s*\([^)]*\)\s*(?:const\s*)?\{", text)
    if m is None:
        return ""
    start = m.end()
    depth = 1
    i = start
    while i < len(text) and depth > 0:
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
        i += 1
    return text[start:i - 1]


def gate_findings(root: Path) -> list[str]:
    problems: list[str] = []

    store_raw = (root / "src/core/config/config_store.cpp").read_text(encoding="utf-8")
    store = strip_comments(store_raw)
    remove_body = func_body(store, "void ConfigStore::remove")

    if not remove_body:
        problems.append("config_store.cpp: 找不到 ConfigStore::remove 函数体")
    else:
        # N37：秘密键删除路径（非 guard 分支）必须清缓存。函数体内至少两处调用。
        if remove_body.count("clearSecretProtectCache(key)") < 2:
            problems.append("config_store.cpp remove: 删除秘密键未清 (明文→密文) 缓存（N37）")
        # N02：写保护分支体内必须有把模型退回默认值的 noteExternalWrite。
        guard_at = remove_body.find("isWriteSuspended")
        guard_brace = remove_body.find("{", guard_at) if guard_at >= 0 else -1
        guard_inner = ""
        if guard_brace >= 0:
            depth = 0
            j = guard_brace
            while j < len(remove_body):
                if remove_body[j] == "{":
                    depth += 1
                elif remove_body[j] == "}":
                    depth -= 1
                    if depth == 0:
                        break
                j += 1
            guard_inner = remove_body[guard_brace:j]
        if guard_at < 0 or "noteExternalWrite(key, resetTo" not in guard_inner:
            problems.append(
                "config_store.cpp remove: 写保护下未把模型退回默认值交由 commit 回放（N02）")
        # N02：revision 必须取自 currentRevision，且有作废分支。
        if not re.search(r"revisionBeforeRemove\s*=[\s\S]{0,80}currentRevision\(\)", remove_body):
            problems.append("config_store.cpp remove: 未捕获 codec->remove 前的 revision（N02）")
        if not re.search(r"if\s*\(\s*modelRewrittenInNestedLoop\s*\)", remove_body):
            problems.append("config_store.cpp remove: 缺嵌套重写作废分支（N02）")

    # N01/N81：退出提交后再 drain 到无新任务。
    main_cpp = strip_comments((root / "src/app/shell/appruntime.cpp").read_text(encoding="utf-8"))
    commit_at = main_cpp.find("commitNow()")
    drain_at = main_cpp.find("hasPendingTasks", commit_at if commit_at >= 0 else 0)
    if commit_at < 0 or drain_at < 0:
        problems.append("appruntime.cpp: commitNow() 后未循环 drain 新派生的凭据任务（N01/N81）")
    secret_h = (root / "include/app/platform/secret_store.h").read_text(encoding="utf-8")
    if "hasPendingTasks" not in secret_h:
        problems.append("secret_store.h: 缺少 hasPendingTasks() 声明（N01/N81）")

    # N03/N47：邮箱授权码编辑结束才写；回填用 QSignalBlocker；勾选时落库。
    notify_raw = (root / "src/app/views/dialogs/settings/notifysettingspage.cpp").read_text(encoding="utf-8")
    notify = strip_comments(notify_raw)
    if "kEmailNotifyAuthCode" in notify:
        if re.search(r"kEmailNotifyAuthCode.\s*&\s*QLineEdit::textChanged", notify):
            problems.append("notifysettingspage.cpp: 授权码仍用 textChanged 逐键写秘密键（N03）")
        if "kEmailNotifyAuthCode" in notify and "QLineEdit::editingFinished" not in notify:
            problems.append("notifysettingspage.cpp: 授权码未改用 editingFinished（N03）")
        if "QSignalBlocker blocker(authCodeLe)" not in notify:
            problems.append("notifysettingspage.cpp: 授权码回填未用 QSignalBlocker（N03）")
        # 勾选回调里必须有写模型调用（ setValue(kEmailNotifyAuthCode, ...) ）。
        m = re.search(r"keepAuthCodeCB,[\s\S]{0,500}?\bchecked\b\)", notify)
        if m is not None:
            tail = notify[m.end():m.end() + 700]
            if "setValue(core::kEmailNotifyAuthCode" not in tail:
                problems.append("notifysettingspage.cpp: 勾选记住授权码未落库当前文本（N47）")

    # N67：微信 SendKey 取消记住时清输入框 + remove；编辑结束写、回填 blocker。
    wx = strip_comments((root / "src/app/views/dialogs/settings/wxnotifysettingspage.cpp").read_text(encoding="utf-8"))
    if re.search(r"kWxNotifySendKey.\s*&\s*QLineEdit::textChanged", wx):
        problems.append("wxnotifysettingspage.cpp: SendKey 仍用 textChanged 逐键写秘密键（N03）")
    if "QSignalBlocker blocker(sendKeyLe)" not in wx:
        problems.append("wxnotifysettingspage.cpp: SendKey 回填未用 QSignalBlocker（N03）")
    m = re.search(r"keepSendKeyCb,[\s\S]{0,500}?\bchecked\b\)", wx)
    if m is not None:
        tail = wx[m.end():m.end() + 700]
        if "remove(core::kWxNotifySendKey)" not in tail:
            problems.append("wxnotifysettingspage.cpp: 取消记住 SendKey 未 remove 存储键（N67）")
        if "sendKeyLe->clear()" not in tail:
            problems.append("wxnotifysettingspage.cpp: 取消记住 SendKey 未清空输入框（N67）")

    return problems


def selftest() -> bool:
    # 端到端夹具在 selftest_gates.py 的 fx_secret_settings 中；
    # 这里只保证 func_body 的括号配对解析对典型函数体成立。
    probe = "void f() { if (x) { g(); } h(); } int y = 0;"
    return "h();" in func_body(probe, "void f")


def main() -> int:
    ap = argparse.ArgumentParser(description="校验配置/秘密写入契约")
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    problems = gate_findings(root)
    if problems:
        print(f"SECRET SETTINGS VIOLATIONS ({len(problems)}):")
        for p in problems:
            print("  " + p)
        return 1
    print("OK: 秘密删除/退出 drain/设置页持久化契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
