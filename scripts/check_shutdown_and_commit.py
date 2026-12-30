#!/usr/bin/env python3
"""关停与提交路径门禁：锁定评审 finding 3/4 的修复契约。

finding 3（UpgradeManager GUI 线程忙等）：
  * 析构与 abortInstall 不得在 GUI 线程自旋（QThread::msleep）或阻塞等待
    （waitForFinished）；事件循环 deleteLater 负责回收子进程。
  * 线程池里的校验/安装任务必须携带取消令牌并在动手前检查——取消/析构
    只置位令牌，排队任务跳过，且 lambda 不得捕获 this。

finding 4 / 族A（秘密编解码：去嵌套事件循环 → 串行单写者 + 条件变量）：
  * secret_store.cpp 不得再出现嵌套 QEventLoop 或 per-call QtConcurrent::run：offload
    凭据任务改由一条专用串行工作线程执行，调用线程用条件变量（QWaitCondition /
    std::condition_variable）有界等待。等待期间不派发事件 → 重入的 setValue 无从发生，
    这正是评审族A指出的并发缺陷源头的消除。
  * 串行 worker 必须有界超时（kOffloadTimeoutMs），退出 drain 有界（QElapsedTimer + kMaxWaitMs）；
    appruntime.cpp 退出前先 SecretStore::waitForPending() 再 commitNow()。
  * commitNow() 仍保留 saveToStore() 期间的 ConfigWriteGuard（写挂起收口）。
  * noteExternalWrite() 在 m_committing 时标记 m_commitPending，保证提交期间的改动补落盘。

用法：
    python scripts/check_shutdown_and_commit.py [--root DIR]
退出码 0 = 通过；1 = 违规。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def strip_comments(text: str) -> str:
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*[\s\S]*?\*/", "", text)
    return text


def main() -> int:
    ap = argparse.ArgumentParser(description="检查关停与提交路径契约")
    ap.add_argument("--root", default=str(ROOT))
    args = ap.parse_args()
    root = Path(args.root).resolve()

    upgrade = strip_comments((root / "src/app/services/upgrademanager.cpp").read_text(encoding="utf-8"))
    upgrade_h = strip_comments((root / "include/app/services/upgrademanager.h").read_text(encoding="utf-8"))
    appconfig = strip_comments((root / "src/core/config/appconfig.cpp").read_text(encoding="utf-8"))
    secret = strip_comments((root / "src/app/platform/secret_store.cpp").read_text(encoding="utf-8"))
    secret_h = strip_comments((root / "include/app/platform/secret_store.h").read_text(encoding="utf-8"))
    install_h = strip_comments((root / "include/core/update/update_install.h").read_text(encoding="utf-8"))
    install_cpp = strip_comments((root / "src/core/update/update_install.cpp").read_text(encoding="utf-8"))
    main_cpp = strip_comments((root / "src/app/shell/appruntime.cpp").read_text(encoding="utf-8"))
    http = strip_comments((root / "src/net/transport/httptransport.cpp").read_text(encoding="utf-8"))
    install = strip_comments((root / "src/core/update/update_install.cpp").read_text(encoding="utf-8"))

    problems: list[str] = []

    # --- 族A：秘密编解码去嵌套事件循环 → 串行单写者 + 条件变量 ---
    # 根因消除断言：绝不能再出现嵌套 QEventLoop，也不再用 per-call QtConcurrent::run；
    # offload 任务改由一条串行 worker 线程 + 条件变量有界等待执行。
    if "QEventLoop" in secret or "loop.exec" in secret:
        problems.append("secret_store.cpp: 不得再使用嵌套 QEventLoop（族A 并发缺陷源头）")
    if "QtConcurrent::run" in secret:
        problems.append("secret_store.cpp: 不得再用 per-call QtConcurrent::run offload 凭据任务")
    if "class SecretWorker" not in secret:
        problems.append("secret_store.cpp: 缺少串行单写者 SecretWorker")
    if "QWaitCondition" not in secret or "QThread" not in secret:
        problems.append("secret_store.cpp: worker 须用 QThread + QWaitCondition 有界等待结果")
    # worker 取任务与调用方等待结果都由同一把锁保护，done 标志在锁内翻转、并递减在途计数。
    if "job->done = true" not in secret or "--m_pending" not in secret:
        problems.append("secret_store.cpp: worker 完成须置 done 并递减在途计数（供 drain）")
    # offload 有界超时上限，避免后端卡死时无限拖住调用线程。
    if "kOffloadTimeoutMs" not in secret:
        problems.append("secret_store.cpp: 凭据 offload 缺少有界超时上限（kOffloadTimeoutMs）")
    if "waitForPending" not in secret_h or "hasPendingTasks" not in secret_h:
        problems.append("secret_store.h: 缺少 waitForPending()/hasPendingTasks() 声明")
    if "kMaxWaitMs" not in secret or "QElapsedTimer" not in secret:
        problems.append("secret_store.cpp: waitForPending 必须有界等待（QElapsedTimer + kMaxWaitMs）")
    if "shutdownInstance" not in secret or "SecretStore::shutdown()" not in secret:
        problems.append("secret_store.cpp: 退出时须停止并 join SecretWorker（不得常驻）")
    if "app::SecretStore::shutdown()" not in main_cpp:
        problems.append("appruntime.cpp: 退出前须调用 SecretStore::shutdown() 回收工作线程")
    if "protectAsync" not in secret_h or "unprotectAsync" not in secret_h:
        problems.append("secret_store.h: 须提供非阻塞的异步凭据操作入口")
    drain_at = main_cpp.find("SecretStore::waitForPending(")
    commit_at = main_cpp.find("commitNow()")
    if drain_at < 0 or commit_at < 0 or drain_at > commit_at:
        problems.append("appruntime.cpp: 退出前须先 SecretStore::waitForPending() 再 commitNow()")

    # --- A3：安装任务不得在宿主析构后继续写目录 ---
    if "m_hostAlive" not in upgrade_h:
        problems.append("upgrademanager.h: 缺少宿主存活令牌 m_hostAlive")
    destructor = re.search(r"UpgradeManager::~UpgradeManager\(\)\s*\{([\s\S]*?)\n\}", upgrade)
    if destructor is None or "m_hostAlive.reset()" not in destructor.group(1):
        problems.append("upgrademanager.cpp: 析构时必须让宿主存活令牌失效")
    if "std::weak_ptr<std::atomic<bool>> hostAlive" not in upgrade:
        problems.append("upgrademanager.cpp: 安装任务只可弱捕获宿主存活令牌")
    if "shouldAbort" not in install_h or "const std::function<bool()> &shouldAbort" not in install_h:
        problems.append("update_install.h: publishStagedDirectoryWithOps 缺少 shouldAbort 写入边界检查")
    if install_cpp.count("if (aborted())") < 3:
        problems.append("update_install.cpp: 写入边界须逐处检查 aborted()")
    if "publishStagedDirectoryWithOps(staging, targetDir," not in upgrade:
        problems.append("upgrademanager.cpp: 安装任务须经带取消检查的 publishStagedDirectoryWithOps 落地")

    # --- P3-5：下载文件必须在业务 handler 前关闭 ---
    if "withFileFinalizer(m_redirect.wrap(request, business)" not in http:
        problems.append("httptransport.cpp: 业务 handler 必须先经 withFileFinalizer 包装")
    attach_at = http.find("void HttpTransport::attachFileWriter")
    if attach_at >= 0:
        attach_body = http[attach_at:]
        if "QNetworkReply::finished" in attach_body and "closeFile" in attach_body:
            problems.append(
                "httptransport.cpp: 不得把 closeFile 挂在 reply::finished（晚于业务 handler）")

    # --- P3-6：落地/回滚返回值必须有独立终态 ---
    for verdict in ("RestoreFailed", "CleanupFailed"):
        if verdict not in install:
            problems.append(f"update_install.cpp: 缺少 {verdict} 失败终态")
    for line in install.splitlines():
        if re.search(r"^\s*QDir\([^\n]*\)\.removeRecursively\s*\(\s*\)\s*;", line):
            problems.append("update_install.cpp: removeRecursively 返回值不得忽略")
        if re.search(r"^\s*QDir\(\)\.rename\s*\([^;]*\)\s*;", line):
            problems.append("update_install.cpp: rename 返回值不得忽略")

    # --- P3-3：进度框/提示框必须挂到主窗，不能是无父顶层窗 ---
    if "qobject_cast<QWidget *>(parent())" not in upgrade:
        problems.append("upgrademanager.cpp: 未从 QObject parent 取主窗 QWidget 宿主")
    if not re.search(r"new\s+QProgressDialog\s*\([^;]*,\s*host\s*\)", upgrade):
        problems.append("upgrademanager.cpp: QProgressDialog 必须挂到主窗宿主")
    if "QMessageBox::warning(nullptr" in upgrade:
        problems.append("upgrademanager.cpp: 提示框不得再使用无父顶层窗")
    # P2-A2：X 按钮的 closeEvent 内同步 emit canceled；直连会在 closeEvent
    # 还没返回时就 delete 对话框，随后 Qt 继续访问已释放对象。
    if not re.search(r"connect\s*\(\s*updatePd\s*,\s*&QProgressDialog::canceled[^;]*QueuedConnection",
                     upgrade, re.S):
        problems.append("upgrademanager.cpp: 进度框取消必须 QueuedConnection，防止 closeEvent 内 UAF")

    # --- P3-4：取消/退出/迟到回调的临时包与暂存目录必须走统一清理口 ---
    def body_of(signature: str) -> str:
        match = re.search(re.escape(signature) + r"\s*\([^)]*\)\s*\{([\s\S]*?)\n\}", upgrade)
        return match.group(1) if match else ""

    for signature in (
        "UpgradeManager::~UpgradeManager",
        "UpgradeManager::cancelUpgrade",
        "UpgradeManager::downloadFinished",
        "UpgradeManager::doUpgrade",
        "UpgradeManager::extractFinished",
    ):
        body = body_of(signature)
        if "discardArtifacts(" not in body and "discardUpgradeArtifacts(" not in body:
            problems.append(f"upgrademanager.cpp: {signature} 未清理临时文件")
    verify_at = upgrade.find("if (!m_state.beginVerifying())")
    if verify_at >= 0 and "discardArtifacts(" not in upgrade[verify_at:verify_at + 240]:
        problems.append("upgrademanager.cpp: 迟到的 downloadFinished 未删除落盘包")
    # UI 层不得裸删：返回值不可见、暂存与包容易只清一半。
    if re.search(r"^\s*QFile::remove\s*\(", upgrade, re.M):
        problems.append("upgrademanager.cpp: 禁止裸调 QFile::remove，须走 discardArtifacts")
    if re.search(r"^\s*QDir\([^\n]*\)\.removeRecursively\s*\(\s*\)\s*;", upgrade, re.M):
        problems.append("upgrademanager.cpp: 禁止裸调 removeRecursively")

    # --- finding 3 ---
    for banned in ("QThread::msleep", "waitForFinished"):
        if banned in upgrade:
            problems.append(f"upgrademanager.cpp: GUI 线程禁止 {banned}（须事件化收尾）")

    # 取消令牌：声明、重置、在 cancel/析构/失败时置位。
    if "m_cancelToken" not in upgrade_h:
        problems.append("upgrademanager.h: 缺少取消令牌 m_cancelToken 成员")
    if "void UpgradeManager::resetCancelToken()" not in upgrade:
        problems.append("upgrademanager.cpp: 缺少 resetCancelToken() 实现")
    # 令牌置位至少出现在 cancel、析构、abortInstall 三处。
    stores = len(re.findall(r"m_cancelToken->store\s*\(", upgrade))
    if stores < 2:
        problems.append(
            f"upgrademanager.cpp: 取消令牌需在 cancel/析构/失败路径置位，实际 {stores} 处")

    # 两个 QtConcurrent 任务都要按值捕获令牌并动手前检查。
    token_checks = len(re.findall(r"(?:digestToken|installToken)->load\s*\(", upgrade))
    if token_checks < 2:
        problems.append(
            f"upgrademanager.cpp: 校验与安装任务都要检查取消令牌，实际 {token_checks} 处")
    # QtConcurrent lambda 不得捕获 this（否则析构后排队任务解引用悬空对象）。
    for m in re.finditer(r"QtConcurrent::run\(\[([^\]]*)\]", upgrade):
        if re.search(r"(?<!\w)this(?!\w)", m.group(1)):
            problems.append("upgrademanager.cpp: QtConcurrent 任务不得捕获 this")

    # --- finding 4 ---
    m = re.search(r"void AppConfig::commitNow\(\)\s*\{([\s\S]{0,1400}?)\n\}", appconfig)
    if m is None:
        problems.append("appconfig.cpp: 找不到 commitNow() 实现")
    else:
        body = m.group(1)
        guard_at = body.find("ConfigWriteGuard")
        save_at = body.find("saveToStore()")
        if guard_at < 0:
            problems.append("appconfig.cpp: commitNow 必须在 saveToStore 期间持有 ConfigWriteGuard")
        elif save_at < 0 or guard_at > save_at:
            problems.append("appconfig.cpp: ConfigWriteGuard 必须在 saveToStore() 之前构造")

    m = re.search(r"noteExternalWrite\([^)]*\)\s*\{([\s\S]{0,1200}?)\n\}", appconfig)
    if m is None:
        problems.append("appconfig.cpp: 找不到 noteExternalWrite() 实现")
    elif not re.search(r"m_committing\s*\)\s*\{[\s\S]{0,120}?m_commitPending\s*=\s*true", m.group(1)):
        problems.append(
            "appconfig.cpp: noteExternalWrite 须在 m_committing 时标记 m_commitPending 补提交")

    if problems:
        print("SHUTDOWN_AND_COMMIT VIOLATIONS:")
        for item in problems:
            print("  " + item)
        return 1
    print("OK: UpgradeManager 关停事件化 + commitNow 写挂起 + 凭据退出落盘契约完整")
    return 0


if __name__ == "__main__":
    sys.exit(main())
