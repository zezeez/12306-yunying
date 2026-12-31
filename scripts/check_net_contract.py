#!/usr/bin/env python3
"""守住 net 契约的形状：只发事实，不发 UI 命令（评审 finding 15）。

以前 `include/net/contracts/*.h` 上有 11 个 `*Requested` 信号直接指挥界面
（`hideQrCodeTabRequested`、`showSmsVerificationRequested`、
`paymentPageOpenRequested`、`passengerDialogHideRequested` …）：网络线程在替
界面决定长什么样，这与 ARCHITECTURE.md 第 4 节「网络线程不发 UI 命令」冲突。
同一批里还有 8 个 `QVariantMap` 载荷，界面与流程对象自己摸 `"image"`、
`"station_no"`、`"errno"` 这类字符串键。

现在契约上只剩事实信号（事实怎么呈现由 app 层决定），载荷一律是 core 的
值类型。这一门禁守着两件事：

  1. 契约信号名不得是 UI 动作动词（show/hide/open/…），也不得再出现
     `*Requested`；
  2. 契约信号不得再以 `QVariantMap` 作为载荷；
  3. 车站目录不再以原始 `QByteArray` 发布——否则 app 解析完还得把码表回灌 net。

哪一条回潮，界面层就会重新长出"网络指挥界面"的那套东西。

用法：
    python scripts/check_net_contract.py
"""

from __future__ import annotations

import argparse
import re
import sys
import tempfile
from pathlib import Path

# UI 动作动词：这些词开头 = "请界面做某事"，不是事实。
UI_VERBS = (
    "show", "hide", "open", "close", "toggle", "focus", "scroll",
    "select", "switch", "display", "render", "draw", "resize", "move",
)

# 信号声明：void 名字(参数);
# 契约里的入口方法都写成 `= 0`，不会落进这个正则。
SIGNAL_RE = re.compile(r"^\s*void\s+(\w+)\s*\(([^;]*)\)\s*;", re.MULTILINE)

# B10：这些字段名意味着 net 在替界面决定"长什么样"，只能留在 app 层。
DISPLAY_FIELD_RE = re.compile(
    r"\b(?:title|icon|iconPath|html|styleSheet|tooltip|caption|windowTitle|displayText)\b",
    re.IGNORECASE,
)
# 资源路径 / 颜色字面量也不该由 net 拼进契约载荷。
RESOURCE_LITERAL_RE = re.compile(
    r"[\"'](?:\:\/\/|qrc:|[^\"']*\.(?:png|svg|ico)|#[0-9a-fA-F]{3,8})"
)

# 每个信号允许的值类型白名单；只列需要结构约束的信号，其余沿用 UI 动词/QVariantMap 检查。
SIGNAL_TYPE_WHITELIST = {
    "midStationNotificationReady": ("net::MidStationNotice", "QUrl"),
}

# P3-8：ARCHITECTURE.md 的逐条清单必须与契约头完全一致。
SERVICE_HEADER = {
    "ILoginService": "iloginservice.h",
    "IQueryService": "iqueryservice.h",
    "IFrozenTrainService": "ifrozentrainservice.h",
    "ISaleTimeService": "isaletimeservice.h",
    "IPassengerService": "ipassengerservice.h",
    "IOrderFlowService": "iorderflowservice.h",
    "IPayService": "ipayservice.h",
    "ISupportService": "isupportservice.h",
}
DOC_ROW_RE = re.compile(r"^\|\s*`(\w+Service)`\s*\|\s*(.*?)\s*\|\s*$", re.M)
DOC_SIGNAL_RE = re.compile(r"`([^`]+)`")


def strip_comments(text: str) -> str:
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    return text


def contract_headers(root: Path) -> list[Path]:
    contracts = root / "include" / "net" / "contracts"
    if not contracts.is_dir():
        return []
    return sorted(contracts.glob("*.h"))


def findings_for(root: Path) -> list[tuple[str, str]]:
    findings: list[tuple[str, str]] = []
    for header in contract_headers(root):
        rel = header.relative_to(root).as_posix()
        text = header.read_text(encoding="utf-8", errors="replace")
        for name, args in SIGNAL_RE.findall(text):
            if name.lower().endswith("requested"):
                findings.append(
                    (rel, f"contract signal '{name}' is a UI command; net must publish facts only")
                )
            if name.lower().startswith(UI_VERBS):
                findings.append(
                    (rel, f"contract signal '{name}' starts with a UI verb; net must publish facts only")
                )
            if "QVariantMap" in args:
                findings.append(
                    (rel, f"contract signal '{name}' carries a QVariantMap; use a typed core value")
                )
            if name == "stationNamesReceived" and "QByteArray" in args:
                findings.append(
                    (rel, "stationNamesReceived carries raw station text; net must parse it into "
                          "StationDirectory so app does not write the code table back")
                )
            if DISPLAY_FIELD_RE.search(args):
                findings.append(
                    (rel, f"contract signal '{name}' carries presentation field; "
                          "net must publish values, not title/icon/html")
                )
            if RESOURCE_LITERAL_RE.search(args):
                findings.append(
                    (rel, f"contract signal '{name}' carries a resource/color literal; "
                          "presentation assets belong to app")
                )
            allowed = SIGNAL_TYPE_WHITELIST.get(name)
            if allowed is not None:
                for required in allowed:
                    if required not in args:
                        findings.append(
                            (rel, f"contract signal '{name}' must carry {required}; "
                                  "value object is required instead of display strings")
                        )
    # H5：dj_passengers 只留存 sessionData，不进可选乘车人列表；下单/候补
    # 提交串与分析快照 allPassengers 只支持普通名册，放行会在 SubmitFormatter
    # 里被静默跳过并造成少买。
    qt = root / "src/net/query/queryticket.cpp"
    if qt.is_file():
        text = qt.read_text(encoding="utf-8", errors="replace")
        dj_block = re.search(
            r"mutableDjPassengers\(\)\.clear\(\);([\s\S]*?)emit passengerListsUpdated", text)
        if dj_block and re.search(
                r"(?:selected|unselected)PassengerItems\.append\(pinfo\)", dj_block.group(1)):
            findings.append(
                ("src/net/query/queryticket.cpp",
                 "H5: dj_passengers must not enter the selectable passenger list")
            )
    return findings


def signature_params(decl: str) -> tuple[str, ...]:
    """归一化信号参数表：只保留类型，忽略参数名与文档里的中文注解。"""
    start = decl.find("(")
    end = decl.rfind(")")
    if start >= 0 and end > start:
        inner = decl[start + 1:end].strip()
    else:
        inner = decl.strip()
    if not inner:
        return ()
    parts: list[str] = []
    depth = 0
    cur = ""
    for ch in inner:
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth -= 1
        if ch == "," and depth == 0:
            parts.append(cur)
            cur = ""
        else:
            cur += ch
    parts.append(cur)
    result: list[str] = []
    for part in parts:
        p = re.sub(r"[\u4e00-\u9fff]+", " ", part)
        p = re.sub(r"\b(?:const|volatile)\b", " ", p)
        p = p.replace("&", " ").replace("*", " ")
        p = re.sub(r"\s+", " ", p).strip()
        # 去掉尾部参数名（例如 `quint64 generation` → `quint64`）
        m = re.match(r"^(.*[\s>])([A-Za-z_]\w*)$", p)
        if m:
            p = m.group(1).strip()
        result.append(p.replace(" ", ""))
    return tuple(result)


def doc_signal_findings(root: Path) -> list[str]:
    """P3-8/G3：文档里的信号名与参数签名都必须与 include/net/contracts 一致。"""
    doc = root / "docs/ARCHITECTURE.md"
    if not doc.exists():
        return [f"{doc.as_posix()}: 缺少接口面清单"]
    text = strip_comments(doc.read_text(encoding="utf-8", errors="replace"))
    rows = DOC_ROW_RE.findall(text)
    documented: dict[str, dict[str, tuple[str, ...]]] = {}
    for service, cell in rows:
        sigs: dict[str, tuple[str, ...]] = {}
        for token in DOC_SIGNAL_RE.findall(cell):
            m = re.match(r"([A-Za-z_]\w*)\s*(?:\(([^)]*)\))?", token.strip())
            if m:
                sigs[m.group(1)] = signature_params(m.group(2) or "")
        documented[service] = sigs

    findings: list[str] = []
    for service, header_name in SERVICE_HEADER.items():
        header = root / "include/net/contracts" / header_name
        if not header.exists():
            findings.append(f"{header.as_posix()}: P3-8 契约头缺失")
            continue
        code_sigs = {name: signature_params(params) for name, params in SIGNAL_RE.findall(
            strip_comments(header.read_text(encoding="utf-8", errors="replace")))}
        doc_sigs = documented.get(service)
        if doc_sigs is None:
            findings.append(f"{doc.as_posix()}: 缺少 {service} 接口面清单行")
            continue
        missing = sorted(set(code_sigs) - set(doc_sigs))
        stale = sorted(set(doc_sigs) - set(code_sigs))
        if missing:
            findings.append(f"{doc.as_posix()}: {service} 漏列 " + " / ".join(missing))
        if stale:
            findings.append(f"{doc.as_posix()}: {service} 仍列已删除信号 " + " / ".join(stale))
        for name in sorted(set(code_sigs) & set(doc_sigs)):
            if code_sigs[name] != doc_sigs[name]:
                findings.append(f"{doc.as_posix()}: {service}.{name} 参数签名漂移 "
                                f"(文档 {doc_sigs[name]} / 契约 {code_sigs[name]})")
    return findings


def selftest() -> bool:
    """B10/E6：展示字段与展示资源回潮必须报红，值对象载荷必须报绿。"""
    good = """
signals:
    void midStationNotificationReady(const net::MidStationNotice &notice, const QUrl &url);
    void loginMessage(const QString &message);
    void downloadFinished(const QUrl &url, const QString &filePath, quint64 roundId);
"""
    bad = good.replace(
        "void midStationNotificationReady(const net::MidStationNotice &notice, const QUrl &url);",
        "void midStationNotificationReady(const QString &title, const QString &message, "
        "const QString &icon, const QString &url);",
    )
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        contracts = root / "include" / "net" / "contracts"
        contracts.mkdir(parents=True)
        target = contracts / "iselftest.h"
        target.write_text(good, encoding="utf-8")
        if findings_for(root):
            print("SELFTEST: false positive on typed notification payload")
            return False
        target.write_text(bad, encoding="utf-8")
        if not findings_for(root):
            print("SELFTEST: missed presentation fields in contract payload")
            return False

    # P3-8：文档少列/多列信号都必须报红。
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        contracts = root / "include/net/contracts"
        contracts.mkdir(parents=True)
        (contracts / "iloginservice.h").write_text(
            "signals:\n    void loginSucceeded();\n    void loginMessage(const QString &message);\n",
            encoding="utf-8")
        docs = root / "docs"
        docs.mkdir()
        arch = docs / "ARCHITECTURE.md"
        other = []
        for service in SERVICE_HEADER:
            if service == "ILoginService":
                continue
            (contracts / SERVICE_HEADER[service]).write_text("signals:\n", encoding="utf-8")
            other.append(f"| `{service}` |  |")
        arch.write_text("| 契约 | 事实信号 |\n| --- | --- |\n"
                        "| `ILoginService` | `loginSucceeded()` / `loginMessage(QString)` |\n"
                        + "\n".join(other) + "\n", encoding="utf-8")
        if doc_signal_findings(root):
            print("SELFTEST: false positive on matching interface surface")
            return False
        arch.write_text("| 契约 | 事实信号 |\n| --- | --- |\n"
                        "| `ILoginService` | `loginSucceeded` / `goneSignal` |\n"
                        + "\n".join(other) + "\n", encoding="utf-8")
        if not doc_signal_findings(root):
            print("SELFTEST: missed stale/missing signals in ARCHITECTURE.md")
            return False
        # G3：只比名字不比参数签名会漏掉 generation 等参数漂移。
        arch.write_text("| 契约 | 事实信号 |\n| --- | --- |\n"
                        "| `ILoginService` | `loginSucceeded()` / `loginMessage()` |\n"
                        + "\n".join(other) + "\n", encoding="utf-8")
        if not doc_signal_findings(root):
            print("SELFTEST: missed parameter signature drift in ARCHITECTURE.md")
            return False
    return True


def main() -> int:
    script_dir = Path(__file__).resolve().parent
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=str(script_dir.parent))
    args = ap.parse_args()
    root = Path(args.root).resolve()
    if not selftest():
        return 1
    findings = findings_for(root)
    findings.extend(("docs/ARCHITECTURE.md", msg) for msg in doc_signal_findings(root))
    if findings:
        print("net 契约形状门禁不过：")
        for rel, message in findings:
            print(f"  {rel}: {message}")
        print()
        print("契约上只放事实信号；载荷用 core 的值类型（见 docs/ARCHITECTURE.md 第 4 节）。")
        return 1

    headers = contract_headers(root)
    # 扫描 0 个契约头视为失败（TC-5 统一约定：空范围不能假绿）。
    if not headers:
        print(f"FAIL: 扫描范围为空（{root} 下无 include/net/contracts/*.h）")
        return 1
    print(f"OK: {len(headers)} 个 net 契约头只发事实信号，载荷不是 QVariantMap")
    return 0


if __name__ == "__main__":
    sys.exit(main())
