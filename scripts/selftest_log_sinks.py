#!/usr/bin/env python3
"""check_log_sinks.py 的自测：门禁必须能抓住违规，也必须放过合规写法。

一个只会"全绿"的门禁没有价值。这里的每个用例都往临时目录里注入一小段
代码，然后跑真正的门禁脚本，看它是被判违规还是被判放行。

Run:  python scripts/selftest_log_sinks.py
Exit code 0 = all cases behave as expected.
"""

from __future__ import annotations

import io
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GATE = ROOT / "scripts" / "check_log_sinks.py"

# (说明, 相对路径, 文件内容, 是否应当被门禁判为违规)
CASES = [
    # 必须抓住：野生 sink
    ("app 层的 qDebug",
     "src/app/bad_debug.cpp", 'void f(){ qDebug() << "x"; }\n', True),
    ("app 层的 qWarning",
     "src/app/bad_warning.cpp", 'void f(){ qWarning() << "x"; }\n', True),
    ("app 层的 qCritical",
     "src/app/bad_critical.cpp", 'void f(){ qCritical() << "x"; }\n', True),
    ("app 层的 std::cerr",
     "src/app/bad_cerr.cpp", 'void f(){ std::cerr << "x"; }\n', True),
    ("net 层的 qInfo",
     "src/net/bad_info.cpp", 'void f(){ qInfo() << "x"; }\n', True),
    ("lib 层的 qFatal",
     "lib/x/bad_fatal.cpp", 'void f(){ qFatal() << "x"; }\n', True),
    ("core 层未列入白名单的 qDebug",
     "src/core/bad_core.cpp", 'void f(){ qDebug() << "x"; }\n', True),

    # 必须抓住：app 层自 declares 日志信号
    ("app 组件自 declares logMessage 信号",
     "include/app/views/widgets/bad_signal.h",
     'class A : public QObject {\n    Q_OBJECT\nsignals:\n'
     '    void logMessage(const QString &message);\n};\n', True),

    # 必须放过：唯一出口
    ("走 LogBus 的日志",
     "src/app/ok_post.cpp", 'void f(core::LogBus *bus){ bus->post("x"); }\n', False),
    ("走成员 LogBus 的日志",
     "src/app/ok_member.cpp", 'void f(Core *c){ c->m_log->post("x"); }\n', False),
    ("注释里的 qDebug",
     "src/app/ok_comment.cpp", '// qDebug() << "x";\nvoid f(){}\n', False),
    ("字符串里的 qDebug",
     "src/app/ok_string.cpp", 'void f(){ const char *s = "qDebug() << x"; (void)s; }\n', False),
    ("core 白名单里的 config 告警",
     "src/core/config/config_store.cpp",
     'void f(){ qWarning() << "config" << "key" << "not declared"; }\n', False),
    ("core 白名单里的状态机告警",
     "include/core/orderflow/flow_machine.h",
     'void f(){ qWarning() << "domain" << "flow action failed" << 1; }\n', False),
    ("lib 白名单里的 sm4 告警",
     "lib/sm4/src/sm4.cpp", 'void f(){ qDebug() << "sm4: invalid base64 text"; }\n', False),
]


def run_gate(root: str):
    proc = subprocess.run(
        [sys.executable, str(GATE), "--root", root],
        capture_output=True, text=True,
    )
    return proc.returncode, proc.stdout


def main() -> int:
    failures = []
    for name, rel, content, should_fail in CASES:
        tmp = tempfile.mkdtemp(prefix="logsink_")
        try:
            repo = Path(tmp) / "repo"
            target = repo / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            io.open(target, "w", encoding="utf-8", newline="").write(content)
            code, out = run_gate(str(repo))
            flagged = code != 0
            if flagged != should_fail:
                failures.append(
                    "%s: 期望 %s，实际 %s\n%s" % (
                        name,
                        "判为违规" if should_fail else "判为放行",
                        "判为违规" if flagged else "判为放行",
                        out,
                    )
                )
            else:
                print("  ok  %s" % name)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    if failures:
        print("\n门禁自测失败：")
        for line in failures:
            print("  " + line)
        return 1
    print(f"OK: log sink gate self-test passed ({len(CASES)} cases)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
