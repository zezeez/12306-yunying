#!/usr/bin/env python3
"""把浏览器抓到的 12306 登录 JS 约定固定下来。

在 kyfw.12306.cn/otn/login/init 用浏览器实际加载的 `login_kf_js.js`
（不是 HTML 里那个会被重定向的 login_new_v*.js）走一遍登录可以看到：

  * 本地登录 POST /otn/login/loginAysnSuggestKF，密码是 '@' + SM4-ECB 后
    再做表单编码；
  * 统一认证登录 POST /passport/web/login，密码是原文（HTTPS 传输）；
  * web/login 成功后先 POST /otn/login/userLogin（_json_att=）建立 /otn 会话，
    再由 checkUAM 取 uamtk/tk；
  * 本地回包按 status / data.loginCheck / data.otherMsg / data.message /
    data.uamflag 分流，uamflag=1 时切到统一认证。

本门禁只守这些跨层容易回潮的点，避免"本地写法又漏进 UAM 链路"。

Run:  python scripts/check_login_flow.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

FILES = {
    "endpoints": "include/net/common/endpoints.h",
    "client": "src/net/login/loginclient.cpp",
    "contract": "include/net/contracts/iloginservice.h",
    "dialog": "src/app/views/dialogs/logindialog.cpp",
    "fake": "tests/app/fakes.h",
    "flow": "include/core/login/login_flow.h",
}

# 文件 -> 必须出现 / 必须不出现的模式
MUST_HAVE = {
    "endpoints": [r"loginAysnSuggestKF"],
    "client": [
        r"core::loginflow::fillLocalLoginParams",
        r"core::loginflow::fillUamLoginParams",
        r"core::loginflow::fillWebLoginParams",
        r"core::loginflow::parseLocalLoginReply",
        r"case 0:.*?userLogin\(\);",
        r"void LoginClient::userLoginReply",
        r"userLoginReply.*?passportUamtk\(\);",
    ],
    "contract": [r"virtual void userLogin\(\) = 0"],
    "dialog": [r"login->userLogin\(\)"],
    "fake": [r"void userLogin\(\) override"],
    "flow": [r"fillUamLoginParams", r"parseLocalLoginReply"],
}

MUST_NOT_HAVE = {
    "client": [
        r"sm4_encrypt_ecb",
        r"HttpRequest::get\s*\(\s*url\s*\)[\s\S]{0,80}USERLOGIN",
        r"loginIndex",
    ],
    "contract": [r"loginIndex"],
    "dialog": [r"loginIndex"],
    "fake": [r"loginIndex"],
}


def check_texts(texts: dict[str, str]) -> list[str]:
    findings: list[str] = []
    for key, patterns in MUST_HAVE.items():
        text = texts.get(key, "")
        for pattern in patterns:
            if re.search(pattern, text, re.DOTALL) is None:
                findings.append(f"{FILES[key]}: missing required pattern {pattern}")
    for key, patterns in MUST_NOT_HAVE.items():
        text = texts.get(key, "")
        for pattern in patterns:
            if re.search(pattern, text, re.DOTALL) is not None:
                findings.append(f"{FILES[key]}: forbidden pattern {pattern}")
    return findings


def selftest() -> bool:
    good = {
        "endpoints": "#define LOGINAYSNSUGGEST BASEURL PUBLICNAME \"/login/loginAysnSuggestKF\"",
        "client": """
            core::loginflow::fillLocalLoginParams(params, user, pass);
            core::loginflow::fillUamLoginParams(params, user, pass);
            core::loginflow::fillWebLoginParams(params);
            core::loginflow::parseLocalLoginReply(reply);
            switch (code) { case 0: userLogin(); break; }
            void LoginClient::userLoginReply(QNetworkReply *reply) { passportUamtk(); }
        """,
        "contract": "virtual void userLogin() = 0;",
        "dialog": "login->userLogin();",
        "fake": "void userLogin() override {}",
        "flow": "void fillUamLoginParams(...); LocalLoginReply parseLocalLoginReply(...);",
    }
    if check_texts(good):
        print(f"SELFTEST: false positive on clean sources: {check_texts(good)}")
        return False
    bad = dict(good)
    bad["client"] += "\nsm4_encrypt_ecb(passwd, key);\n"
    if not check_texts(bad):
        print("SELFTEST: missed SM4 wrapper leaking back into LoginClient")
        return False
    bad = dict(good)
    bad["endpoints"] = "loginAysnSuggest"
    if not check_texts(bad):
        print("SELFTEST: missed stale local-login endpoint")
        return False
    bad = dict(good)
    bad["client"] += "\nvoid LoginClient::loginIndex() {}\n"
    if not check_texts(bad):
        print("SELFTEST: missed GET-based userLogin shim")
        return False
    return True


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = Path(args.root).resolve()

    if not selftest():
        return 1

    texts: dict[str, str] = {}
    missing: list[str] = []
    for key, rel in FILES.items():
        path = root / rel
        if not path.is_file():
            missing.append(rel)
            continue
        texts[key] = path.read_text(encoding="utf-8", errors="replace")
    if missing:
        for rel in missing:
            print(f"MISSING: {rel}")
        return 1

    violations = check_texts(texts)
    if violations:
        print(f"LOGIN FLOW VIOLATIONS ({len(violations)})\n")
        for reason in violations:
            print(f"  {reason}")
        return 1
    print("OK: login flow follows the browser-captured 12306 JS contract")
    return 0


if __name__ == "__main__":
    sys.exit(main())
