#!/usr/bin/env python3
"""Negative test for scripts/check_redaction.py.

A gate that never fires proves nothing: the review found the old script matched
three exact spellings and silently passed everything else.  This test feeds the
gate snippets that MUST fail and snippets that must stay allowed, so a future
"simplification" of the regexes breaks here instead of in production logs.

Run:  python scripts/selftest_redaction.py
"""

import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GATE = ROOT / "scripts" / "check_redaction.py"

# (snippet, should_be_rejected)
CASES = [
    # The three leaks that actually happened.
    ("void f(){ qDebug() << param.get(); }", True),
    ("void f(){ qDebug() << content; }", True),
    ('void f(){ qDebug() << varMap; }', True),
    # Same payload, other sinks / decorations.
    ('void f(){ qDebug().noquote() << content; }', True),
    ('void f(){ qInfo() << reply->readAll(); }', True),
    ('void f(){ qWarning() << QString::fromUtf8(content); }', True),
    ("void f(){ std::cerr << body; }", True),
    ("void f(){ std::cout << requestBody; }", True),
    # Multi-line stream: the old line-by-line scanner could not see this.
    ("void f(){\n    qDebug() << \"resp:\"\n             << varMap;\n}", True),
    # The SMTP session dump (base64 AUTH PLAIN credentials).
    ("void f(){ qDebug() << data; }", True),
    # 唯一日志出口也是 sink：审查实测 `LogBus::post(content)` 曾能全绿通过。
    ("void f(){ logBus->post(content); }", True),
    ("void f(){ m_log->post(content); }", True),
    ("void f(){ LogBus::post(varMap); }", True),
    ("void f(){ log->post(reply->readAll()); }", True),
    ('void f(){ log->post(QString::fromUtf8(body)); }', True),
    # 载荷藏在拼好的文案里也算。
    ('void f(){ log->post(tr("failed").arg(content)); }', True),
    # Allowed: names, counts, sizes.
    ('void f(){ qDebug() << param.keys(); }', False),
    ('void f(){ qDebug() << "reply" << data.size() << "bytes"; }', False),
    ('void f(){ qDebug() << trainNo << fromStation << toStation; }', False),
    ('void f(){ qDebug() << "resp bytes" << content.size(); }', False),
    # 日志总线传一句普通文案是正常用法。
    ('void f(){ log->post(QStringLiteral("ticket list refreshed")); }', False),
    ('void f(){ log->post(tr("got %1 rows").arg(count)); }', False),
    # Escape hatch stays explicit.
    ("void f(){ qDebug() << data; // redaction-gate: allow - only the length is printed\n}", False),
    ("void f(){ log->post(content); // redaction-gate: allow - content is a count label\n}", False),
]


def run_case(source: str) -> bool:
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "case.cpp"
        path.write_text(source, encoding="utf-8")
        result = subprocess.run([sys.executable, str(GATE), str(path)],
                                capture_output=True, text=True)
        return result.returncode != 0


def main() -> int:
    failures = []
    for index, (source, must_reject) in enumerate(CASES, 1):
        rejected = run_case(source)
        if rejected != must_reject:
            failures.append((index, source, "was not rejected" if must_reject else "was rejected"))
    if failures:
        print("redaction gate self-test FAILED:")
        for index, source, problem in failures:
            print(f"  case {index}: {problem}: {source!r}")
        return 1
    print(f"OK: redaction gate self-test passed ({len(CASES)} cases)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
