#!/usr/bin/env python3
"""Layering gate for the yunying tree.

Enforces the dependency direction the refactor settled on:

    corelib  <--  netlib  <--  app

corelib must stay free of QtWidgets/QtNetwork (only the QtCore headers in
QT_CORE_HEADERS are allowed) and of app/net identifiers; netlib must not reach
into the UI; app/views must not include mainwindow.h nor the order-flow implementation header
(it talks to IOrderFlowService instead); tests may use core and net, never app.

Three blind spots called out by review #12 are closed here rather than left as
an unstated "guarantee":

  * QObject/QTimer are in QT_CORE_HEADERS, so core_thread_affinity_findings()
    narrows them to the documented exceptions in CORE_QT_AFFINITY_ALLOWED
    (log_bus, appconfig). Any other core object owning thread affinity fails.
  * DATA_LAYER used to skip the whole config/session tree from every identifier
    check; now only its own AppConfig definition symbol is exempt, and net is
    additionally barred from the AppConfig singleton (it uses injected snapshots).
  * The CDN Prober's in-flight socket lifetime is covered by the separate
    check_cdn_lifetime_deep.py gate, not by check_cdn_callback_lifetime.py.

F35/F43：include 先经 normalize_include() 归一化（去掉 ./、..、include/ 前缀并
按源码树解析成仓库相对路径）再判层；目录规则按路径段匹配，`application/x.h`
不再命中 `app/`，`mainwindow.h` 也不再命中 `mainwindow.hpp`。删除了空置的
GRANDFATHERED 白名单和 layer_of() 永不返回的 "app" 规则；AppConfig 标识符
豁免收窄到 5 个明确的实现协作文件。

注释和字符串字面量在扫描前会被剥掉，避免"注释里提了一句 MainWindow"就判违规。

Run:  python scripts/check_layers.py [--root DIR]
Exit code 0 = clean, 1 = violations found.
"""

from __future__ import annotations

import argparse
import os
import re
import sys

INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^">]+)[">]', re.MULTILINE)

# qmake 就地构建会在 src/ 下生成 moc_*.cpp / qrc_*.cpp / ui_*.h 等文件。
# 它们是构建产物（.gitignore 已忽略），不是手写源码；门禁只检查源码，
# 否则 CI 在 build 之后跑门禁时会把生成文件误判成分层/头文件违规。
def is_generated(name: str) -> bool:
    return name.startswith(("moc_", "qrc_", "ui_"))

# core 只允许这些 Qt 头（都在 QtCore 里）。不在表里的 Q*/Qt* 一律视为跨模块依赖，
# 这样 QWidget、QtNetwork、QtGui 都会被抓到，而不是只防字面量 "QWidget"。
QT_CORE_HEADERS = frozenset({
    "QAtomicInt", "QAtomicInteger", "QByteArray", "QChar", "QCoreApplication", "QDate", "QDateTime",
    "QCryptographicHash", "QDebug", "QDir", "QElapsedTimer", "QFile", "QFileInfo", "QSaveFile", "QHash",
    "QIODevice", "QJsonArray", "QJsonDocument", "QJsonObject", "QJsonValue",
    "QList", "QMap", "QMetaObject", "QMetaType", "QMutex", "QMutexLocker", "QMultiHash",
    "QObject", "QPair", "QPointer", "QRandomGenerator", "QReadLocker",
    "QReadWriteLock", "QRegularExpression", "QScopedPointer", "QSet",
    "QSettings", "QSharedPointer", "QStandardPaths", "QString", "QStringList", "QStringView",
    "QTextStream", "QThread", "QTime", "QTimer", "QUrl", "QUrlQuery",
    "QVariant", "QVariantList", "QVariantMap", "QVector", "QWriteLocker", "QtGlobal",
    "QXmlStreamReader", "QXmlStreamWriter",
})

STD_HEADERS = {
    "algorithm", "array", "atomic", "bitset", "cassert", "cctype", "cerrno",
    "chrono", "climits", "cmath", "cstddef", "cstdint", "cstdio", "cstdlib",
    "cstring", "ctime", "exception", "functional", "initializer_list",
    "iostream", "iterator", "limits", "list", "map", "memory", "mutex",
    "optional", "queue", "set", "sstream", "stack", "stdexcept", "string",
    "string_view", "tuple", "unordered_map", "unordered_set", "utility",
    "variant", "vector", "cstdarg", "cfloat", "clocale", "cwchar",
}

# Directories a layer must never reach into.
FORBIDDEN = {
    "core": ("app/", "net/", "mainwindow.h", "nethelper.h", "cookieapi.h"),
    "net": ("app/", "mainwindow.h"),
    # 界面与几个域都只经接口交互：实现头会把 NetHelper、QNetworkReply、支付表单
    # 与请求/回调细节带进界面层。
    "ui": ("app/shell/mainwindow.h", "net/orderflow/orderflowimpl.h",
           "net/support/supportclient.h", "net/pay/payclient.h", "net/login/loginclient.h",
           "net/query/queryticket.h"),
    # 工具箱只依赖 core：能用它的地方都应该能把它摘下来单独编。
    "utils": ("app/views/", "app/shell/", "net/", "mainwindow.h"),
    # tests 可以链接 netlib，也可以编译 app 的 flow / state（它们没有控件依赖，
    # tests/app 用假 service + 假 view 驱动状态迁移）；但 views/shell 仍不许碰，
    # 否则测试会退化成"启动真实窗口"。
    "tests": ("app/views/", "app/shell/", "mainwindow.h"),
}

# 控件级测试必须真正构造视图，才能验证信号接线、焦点与顺序写回；以下目录
# 豁免 "tests 不得 include app/views"（notify 测 SettingDialog 接线，shell 测主窗口壳层），
# 其余 suites 维持原约束。
WIDGET_TEST_DIRS = ("tests/app/widgets/", "tests/app/notify/", "tests/app/shell/")

# M35：主窗口壳层 smoke 测试的唯一职责就是构造 MainWindow；仅豁免 tests/app/shell/
# 引用 app/shell/ 与 mainwindow.h，普通测试与其他层照旧禁止耦合 MainWindow。
SHELL_TEST_DIRS = ("tests/app/shell/",)


def is_shell_test(rel: str) -> bool:
    return any(path_matches(rel, d) for d in SHELL_TEST_DIRS)


def forbidden_for(layer: str, rel: str) -> tuple[str, ...]:
    rules = FORBIDDEN.get(layer, ())
    if layer == "tests" and any(path_matches(rel, d) for d in WIDGET_TEST_DIRS):
        rules = tuple(item for item in rules if item != "app/views/")
    if layer == "tests" and is_shell_test(rel):
        rules = tuple(item for item in rules if item not in ("app/shell/", "mainwindow.h"))
    return rules

# Identifiers that must not leak into the pure core.
CORE_FORBIDDEN_IDENTS = ("NetHelper", "MainWindow", "AppConfig", "QWidget",
                         "QMessageBox")

# net 不许碰 AppConfig 单例：配置经 NetworkStack 注入的 ConfigSnapshot 值类型获取，
# 这样才能脱离单例单测，也不会把 core/config 的具体类型绑进网络层（评审第 6/12 条）。
# core/config/configdata.h 这类纯值类型头仍可包含，只有单例本身被挡在门外。
NET_FORBIDDEN_IDENTS = ("AppConfig",)
NET_FORBIDDEN_HEADERS = ("core/config/appconfig.h",)

# core/config + core/session 定义 AppConfig/SessionData，所以这两个目录里
# "AppConfig" 这个标识符本身合法——但仅限定义处。评审第 12 条指出过去的写法
# 会把整个 DATA_LAYER 从**所有**标识符检查里摘出去（连 QWidget/MainWindow 都不查），
# 于是形成"已保证 core 纯净"的错觉。现在豁免收窄到单个标识符，其余照常扫。
# F43：目录级豁免太宽（config/ 与 session/ 整个目录都免检 AppConfig）。
# 现在只豁免 AppConfig 的定义点与三个明确的实现协作文件；session 目录与其它
# core 文件照常检查所有标识符。
APP_CONFIG_IMPL_FILES = frozenset({
    "include/core/config/appconfig.h",
    "src/core/config/appconfig.cpp",
    "src/core/config/config_service.cpp",
    "src/core/config/config_store.cpp",
    "src/core/config/configdata.cpp",
})
DATA_LAYER_EXEMPT_IDENTS = frozenset({"AppConfig"})

# QT_CORE_HEADERS 之所以仍留着 QObject/QTimer，是因为 core 有两处已接受的例外，
# 每处都写清理由（评审第 12 条：要么收紧，要么把例外写明，避免误判）：
#   - core/log/log_bus.*  : 日志总线本身必须是 QObject 才能跨线程 emit 日志；它无可变
#                           状态、只由 GUI 线程构造与析构，线程亲和性不构成隐患；
#   - core/config/appconfig.* : 去抖落盘的 QTimer 归 AppConfig 所有，AppConfig 只在 GUI
#                           线程构造且 data()/commitNow() 已有线程断言（见 appconfig.h）。
# 除此之外，core 里任何 QObject/QTimer/Q_OBJECT 都被视为"又把带线程亲和性的对象塞进
# core"（FrozenTrain 曾经就是这样），由 core_thread_affinity_findings 逐文件拦下。
CORE_QT_AFFINITY_ALLOWED = frozenset({
    "include/core/log/log_bus.h",
    "src/core/log/log_bus.cpp",
    "include/core/config/appconfig.h",
    "src/core/config/appconfig.cpp",
})
QT_AFFINITY_RE = re.compile(r"\b(?:QObject|QTimer|Q_OBJECT)\b")
# CPL-3：QThread 是 QObject 子类，私起第三个线程是"core 塞线程亲和性对象"的
# 另一种形态。但 QThread::currentThread()/QThread::msleep() 等静态调用不涉及所有权，
# 白名单内的 log_bus/appconfig 就有这种合法调用。故用独立正则只匹配"实例化/继承/
# 持有 QThread 成员"，不碰静态调用；并复用 CORE_QT_AFFINITY_ALLOWED 白名单豁免。
CORE_QTHREAD_OWNERSHIP_RE = re.compile(
    r"\bnew\s+QThread\b|"                       # new QThread
    r"\bQThread\s+[A-Za-z_]\w*\s*[;={)]|"       # QThread worker; / QThread w(...)
    r":\s*public\s+QThread\b|"                  # class X : public QThread
    r"\bQ_OBJECT\b[\s\S]{0,80}?:\s*public\s+QThread"  # 组合声明
)

# 界面层能从 net 包含的头只有这些：线程调度器、指标快照与五个域契约。任何实现头都要
# 先抽接口再加进这里，不能靠"反正编得过"绕过。
UI_NET_ALLOWED = frozenset({
    # 线程调度器：界面只用到 post()/markShutdown()，它是"界面 → 网络"的唯一通道，
    # 必须允许界面包含。
    "net/transport/networkexecutor.h",
    "net/common/netmetrics.h",
    # CDN 窄接口：CdnFacade 用它替代裸 NetworkStack*，只有 8 个纯虚方法。
    "net/contracts/icdnoperations.h",
    # CDN 地域 DNS 预设表：纯数据 + 纯函数，无实现或可变状态。
    "net/contracts/cdn_dns_regions.h",
    # M-7：CDN 配置应用的真实终态（枚举 + 值结构体），无实现或可变状态。
    "net/contracts/cdn_apply_result.h",
    "net/contracts/iorderflowservice.h",
    "net/contracts/isupportservice.h",
    "net/contracts/ipayservice.h",
    "net/contracts/iloginservice.h",
    "net/contracts/iqueryservice.h",
    "net/contracts/ifrozentrainservice.h",
    "net/contracts/istationdirectoryservice.h",
    "net/contracts/isaletimeservice.h",
    "net/contracts/ipassengerservice.h",
    # 纯枚举/值类型头：不含任何实现或可变状态，
    # 传递包含是安全的。
    "net/common/querytype.h",
    "net/common/nettypes.h",
    # 展示层文案的注入契约：只有两个 std::function 与一个纯数据载荷，
    # 不含任何实现或可变状态。措辞由 app 层提供（见 app/shell/appruntime.cpp 组合根）。
    "net/common/presentationmessages.h",
})

# 组合根：整个程序里只有它认识 net 的全部具体类型（NetworkStack 与六个域客户端），
# 也只有它负责按依赖顺序构造网络线程里的对象图。允许它包含任何 net 头。
# A-1：main.cpp 退化为纯装配，启动/停机顺序迁到 appruntime.cpp；两者都是组合根。
COMPOSITION_ROOT = frozenset({"src/app/main.cpp", "src/app/shell/appruntime.cpp"})

# mainwindow.h 只能被它自己的实现和程序入口包含：其它 UI 文件要拿数据就走信号/注入。
MAINWINDOW_HEADER = "app/shell/mainwindow.h"
MAINWINDOW_INCLUDERS = {"src/app/shell/mainwindow.cpp", "src/app/main.cpp",
                        "src/app/shell/appruntime.cpp"}

# 架构契约护栏：不是"禁止跨层 include"，而是"别把已经拆开的东西再粘回去"。
# 调度器是纯投递设施，配置刷新必须由组合根通过 beforePost 钩子注入；
# 活模型的每个写入口都必须标记版本号，否则 COW 快照会静默停在旧值。
EXECUTOR_FILES = frozenset({
    "include/net/transport/networkexecutor.h",
    "src/net/transport/networkexecutor.cpp",
})
EXECUTOR_FORBIDDEN_IDENTS = ("AppConfig", "ConfigData", "ensureFresh", "publish")

# core 不得知道自己的数据在表格里排第几列，也不得知道界面此刻在不在抢票。
#
# 过去 core/domain/data_types.h 里住着 TrainTableColumnEnum，core/selection/train_row.h
# 的 TrainSeatCell 直接带 int column，TrainFilter 还带着 grabMode/flowBusy 两个界面
# 瞬时状态。编译器当然拦不住"core 里出现一个列号"，但它会让 core 的解析与选择
# 逻辑绑死在一张表格布局上：表格增删一列就要动 core，改 core 就要动表格。
#
# 现在 core 只说"这一格是哪个价格档位"（core::PriceBucket），表格列由 app 层翻译。
CORE_TABLE_LAYOUT_RE = re.compile(r"\b(?:TrainTableColumnEnum|ETRAINTABLECOLUMNENDTOTAL)\b"
                                  r"|\bE[A-Z]+COL\b")
# flowBusy / computeExtras 是界面策略的残留名；grabMode 不在此列——
# 轮询节奏是抢票策略（GRABTICKETMODEE），本来就属于 core 的领域概念。
CORE_UI_STATE_RE = re.compile(r"\b(?:flowBusy|computeExtras)\b")

# 这些头曾经存在过，现在被拆掉了；复活就意味着 god header 又回来了。
RETIRED_HEADERS = (
    "include/core/domain/data_types.h",
    "include/core/domain/app_constants.h",
)

# core 层允许出现的中文：只有协议数据本身。
#
# 席别名、余票状态标记、订票状态词都是 12306 接口里的取值，不是给用户看的
# 句子；调试日志里的字段名（"忽略回调"之类）也是给开发者看的。除此之外，
# core 里出现中文就意味着界面文案漏到了算法层——措辞属于 app 层。
CORE_CJK_ALLOWED = frozenset({
    # 席别名
    "商务座", "特等座", "优选一等座", "一等座", "二等座", "高级软卧", "软卧", "硬卧",
    "软座", "硬座", "无座", "动卧", "其他", "未知",
    # 余票状态
    "有", "无",
    # 订票状态
    "候补", "预订", "起售",
    # 调试日志的字段名
    "忽略回调", "当前状态", "期望",
})

# 全局作用域的 class Analysis 与它那批自由函数是旧实现的形状：算法结果散在
# 出参和类成员里，措辞写死在 core 里。现在算法在 core::analysis 命名空间下，
# 输入是不可变快照、输出是显式结果对象；这些名字复活就意味着又退回去了。
GLOBAL_ANALYSIS_CLASS_RE = re.compile(r"^\s*(?:class|struct)\s+Analysis\s*[:{;]", re.MULTILINE)
RETIRED_GLOBAL_SYMBOLS = (
    "analysisTrain", "analysisOneTrain", "mayCandidate", "trainSelectSeatType",
    "generateSubmitTicketInfo", "seatTypeNameToTicketIndex", "ticketIndexToSeatTypeName",
    "seatTypeNoToCode", "seatTypeNameToCode", "seatTypeCodeToName",
)

# core 里的 goto：旧的车次挑选用 goto again 回跳重跑一轮（条件太紧时去掉条件
# 再来一次）。跳转会打断作用域规则，编译器也管不住变量状态；同样的语义用
# 两轮循环写清楚。
CORE_GOTO_RE = re.compile(r"^\s*goto\s+\w+\s*;", re.MULTILINE)

# 请求值类型头只需要 User-Agent 一个常量，不该把整张端点表拖进来
# （那会让"构造一个 GET 请求"依赖上全部协议地址与密钥）。
NARROW_INCLUDE_RULES = {
    "include/net/transport/http_request.h": ("net/common/endpoints.h",),
}


def retired_header_findings(root: str) -> list[tuple[str, str]]:
    findings: list[tuple[str, str]] = []
    for rel in RETIRED_HEADERS:
        if os.path.exists(os.path.join(root, rel)):
            findings.append((rel, "retired god header must not come back"))
    for rel, forbidden in NARROW_INCLUDE_RULES.items():
        full = os.path.join(root, rel)
        if not os.path.isfile(full):
            findings.append((rel, "missing source"))
            continue
        with open(full, encoding="utf-8", errors="replace") as fh:
            code = strip_code(fh.read(), drop_literals=False)
        for header in INCLUDE_RE.findall(code):
            if header in forbidden:
                findings.append((rel, f"must not include '{header}'"))
    return findings


def core_layout_findings(root: str) -> list[tuple[str, str]]:
    """core 层不得出现表格列布局或界面瞬时状态。"""
    findings: list[tuple[str, str]] = []
    for base in ("include/core", "src/core"):
        top = os.path.join(root, base)
        for dirpath, dirnames, filenames in os.walk(top):
            dirnames[:] = [d for d in dirnames if d not in (".git", "build")]
            for name in sorted(filenames):
                if not name.endswith((".cpp", ".h", ".hpp")) or is_generated(name):
                    continue
                full = os.path.join(dirpath, name)
                rel = os.path.relpath(full, root).replace("\\", "/")
                with open(full, encoding="utf-8", errors="replace") as fh:
                    code = strip_code(fh.read(), drop_literals=True)
                if CORE_TABLE_LAYOUT_RE.search(code):
                    findings.append((rel, "core must not know table columns; use core::PriceBucket"))
                if CORE_UI_STATE_RE.search(code):
                    findings.append((rel, "core must not know interface state; use TrainRowRequest flags"))
    return findings


def core_thread_affinity_findings(root: str) -> list[tuple[str, str]]:
    """core 里带线程亲和性的 Qt 类型只允许出现在 CORE_QT_AFFINITY_ALLOWED 白名单中。

    QT_CORE_HEADERS 放行 QObject/QTimer 是因为 log_bus 与 appconfig 两处既有例外；
    白名单之外若再出现，就是 FrozenTrain 式"core 对象绑定线程"的回流，这正是过去
    层门禁的盲区（评审第 12 条）。注释与字符串已剥掉，说明文字不会误报。
    """
    findings: list[tuple[str, str]] = []
    for base in ("include/core", "src/core"):
        top = os.path.join(root, base)
        for dirpath, dirnames, filenames in os.walk(top):
            dirnames[:] = [d for d in dirnames if d not in (".git", "build")]
            for name in sorted(filenames):
                if not name.endswith((".cpp", ".h", ".hpp")) or is_generated(name):
                    continue
                full = os.path.join(dirpath, name)
                rel = os.path.relpath(full, root).replace("\\", "/")
                if rel in CORE_QT_AFFINITY_ALLOWED:
                    continue
                with open(full, encoding="utf-8", errors="replace") as fh:
                    code = strip_code(fh.read(), drop_literals=True)
                if QT_AFFINITY_RE.search(code):
                    findings.append((rel, "core must not own QObject/QTimer (thread affinity); "
                                          "move the timer to net and drive core via a value type"))
                # CPL-3：core 不得私起线程（实例化/继承/持有 QThread）。
                # 静态调用 QThread::currentThread() 不算所有权，不会被此正则命中。
                if CORE_QTHREAD_OWNERSHIP_RE.search(code):
                    findings.append((rel, "core must not create/own QThread (third thread); "
                                          "drive async work through net's NetworkExecutor"))
    return findings


CJK_RE = re.compile(r"[㐀-鿿]")
STRING_LITERAL_RE = re.compile(r'"((?:[^"\\]|\\.)*)"')


def core_wording_findings(root: str) -> list[tuple[str, str]]:
    """core 层不得产出面向用户的中文文案。

    core 里剩下的中文只能是协议取值（席别名、余票状态、订票状态）与调试
    日志的字段名；句子级别的措辞属于 app 层——算法只给事实，措辞由
    app::analysisMessages / app::candidateMessages 翻译。
    """
    findings: list[tuple[str, str]] = []
    for base in ("include/core", "src/core"):
        top = os.path.join(root, base)
        for dirpath, dirnames, filenames in os.walk(top):
            dirnames[:] = [d for d in dirnames if d not in (".git", "build")]
            for name in sorted(filenames):
                if not name.endswith((".cpp", ".h", ".hpp")) or is_generated(name):
                    continue
                full = os.path.join(dirpath, name)
                rel = os.path.relpath(full, root).replace("\\", "/")
                with open(full, encoding="utf-8", errors="replace") as fh:
                    text = fh.read()
                code = strip_code(text, drop_literals=False)
                for literal in STRING_LITERAL_RE.findall(code):
                    if not CJK_RE.search(literal):
                        continue
                    if literal in CORE_CJK_ALLOWED:
                        continue
                    findings.append((rel, f"core must not carry user-facing wording: \"{literal[:40]}\""))
    return findings


def analysis_shape_findings(root: str) -> list[tuple[str, str]]:
    """守住 core::analysis 的新形状：不许复活全局 Analysis 类与它的自由函数，
    也不许在 core 里用 goto 表达控制流。"""
    findings: list[tuple[str, str]] = []
    for base in ("include/core", "src/core"):
        top = os.path.join(root, base)
        for dirpath, dirnames, filenames in os.walk(top):
            dirnames[:] = [d for d in dirnames if d not in (".git", "build")]
            for name in sorted(filenames):
                if not name.endswith((".cpp", ".h", ".hpp")) or is_generated(name):
                    continue
                full = os.path.join(dirpath, name)
                rel = os.path.relpath(full, root).replace("\\", "/")
                with open(full, encoding="utf-8", errors="replace") as fh:
                    code = strip_code(fh.read(), drop_literals=True)
                if GLOBAL_ANALYSIS_CLASS_RE.search(code):
                    findings.append((rel, "global class Analysis is retired; use core::analysis "
                                          "free functions over SelectionSnapshot"))
                for symbol in RETIRED_GLOBAL_SYMBOLS:
                    if re.search(r"\b" + re.escape(symbol) + r"\s*\(", code):
                        findings.append((rel, f"'{symbol}' is retired; use the core::analysis API"))
                if CORE_GOTO_RE.search(code):
                    findings.append((rel, "core must not use goto; express the retry as a loop"))
    return findings


def layer_of(path: str) -> str | None:
    p = path.replace("\\", "/")
    if p.startswith("src/core/") or p.startswith("include/core/"):
        return "core"
    if p.startswith("src/net/") or p.startswith("include/net/"):
        return "net"
    # platform/ 只依赖 core：不许回头依赖界面或网络。
    if p.startswith("src/app/platform/") or p.startswith("include/app/platform/"):
        return "utils"
    # app 的其余部分（shell/state/presentation/flows/views/services/charts）
    # 都编进同一个可执行目标，统一按界面层约束。
    if p.startswith("src/app/") or p.startswith("include/app/"):
        return "ui"
    if p.startswith("tests/"):
        return "tests"
    return None


def strip_code(text: str, drop_literals: bool) -> str:
    """去掉注释；drop_literals 为真时连字符串/字符字面量一起丢掉。

    保留换行，保证 INCLUDE_RE 仍按行工作。
    """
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
                if not drop_literals:
                    out.append(text[i:i + 2])
                i += 2
                continue
            if c == quote:
                quote = ""
                if not drop_literals:
                    out.append(c)
                i += 1
                continue
            if not drop_literals:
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
            if not drop_literals:
                out.append(c)
            i += 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


def is_qt(header: str) -> bool:
    head = header.split("/")[0]
    return head.startswith("Q") or header.startswith("Qt")


def normalize_include(header: str, index: dict[str, str] | None = None) -> str:
    """把 include 拼写归一化为仓库相对路径。

    F35：过去直接拿 `#include` 原文做 startswith 判定，`../app/...`、`./net/...`
    甚至 `include/../app/...` 都能绕过目录规则。这里先消掉 ./ 与 ..，再按源码树
    索引解析；`include/net/x.h` 统一收敛到 `net/x.h`。无法解析的第三方头保持
    规范化后的拼写，继续按 Qt/标准库白名单处理。
    """
    h = header.replace("\\", "/").strip()
    parts: list[str] = []
    for seg in h.split("/"):
        if not seg or seg == ".":
            continue
        if seg == "..":
            if parts:
                parts.pop()
            continue
        parts.append(seg)
    h = "/".join(parts)
    if index is not None:
        h = index.get(h, h)
    if h.startswith("include/"):
        h = h[len("include/"):]
    return h


def path_matches(path: str, rule: str) -> bool:
    """目录规则按路径段匹配，文件名规则按文件名精确匹配（F35/F43）。"""
    p = path.replace("\\", "/")
    r = rule.replace("\\", "/")
    if r.endswith("/"):
        r = r.rstrip("/")
        return p == r or p.startswith(r + "/")
    return p == r or p.endswith("/" + r)


def resolve_index(root: str) -> dict[str, str]:
    """Map an #include spelling to the repo-relative header it resolves to."""
    index: dict[str, str] = {}
    for base in ("include", "lib", "src"):
        for dirpath, dirnames, filenames in os.walk(os.path.join(root, base)):
            dirnames[:] = [d for d in dirnames if d not in (".git", "build")]
            for name in filenames:
                if not name.endswith((".h", ".hpp")) or is_generated(name):
                    continue
                rel = os.path.relpath(os.path.join(dirpath, name), root).replace("\\", "/")
                index[rel] = rel
                if rel.startswith("include/"):
                    index[rel[len("include/"):]] = rel
    return index


def header_layer_violation(layer: str, header: str, resolved: str | None,
                           rel: str) -> str | None:
    """Same rules as the direct-include scan, reused for transitive edges."""
    header = normalize_include(header)
    if header == MAINWINDOW_HEADER:
        # ui/app 的直接使用由直接扫描单独判；core/net/tests 经传递闭包碰到它
        # 同样是跨层耦合，不能在传递检查里静默放过。
        if layer in ("ui", "app") or (layer == "tests" and is_shell_test(rel)):
            return None
        return f"reaches '{header}': layer must not reach MainWindow"
    if layer in ("ui", "app") and path_matches(header, "net/") and header not in UI_NET_ALLOWED:
        return f"reaches '{header}': ui may only use net interfaces"
    if layer == "net" and header in NET_FORBIDDEN_HEADERS:
        return f"reaches '{header}': net must not reach the AppConfig singleton"
    if any(path_matches(header, rule) for rule in forbidden_for(layer, rel)):
        return f"reaches '{header}' across the layer boundary"
    if layer == "core" and is_qt(header) and header not in QT_CORE_HEADERS:
        return f"reaches '{header}', which is not a QtCore header"
    return None


def transitive_violations(root: str, includes: dict[str, list[str]]) -> list[tuple[str, str]]:
    """Follow includes through the tree: a header that leaks app/net types into a
    lower layer is a violation even when the direct include looks innocent."""
    index = resolve_index(root)
    findings: list[tuple[str, str]] = []
    for rel, headers in sorted(includes.items()):
        layer = layer_of(rel)
        if layer is None or rel in COMPOSITION_ROOT:
            continue
        # (header spelling, resolved path, chain so far)
        stack = [(normalize_include(h), index.get(normalize_include(h)), [normalize_include(h)])
                 for h in headers]
        seen: set[str] = set()
        while stack:
            header, resolved, chain = stack.pop()
            if resolved is None or header.startswith("Q") or header.startswith("Qt"):
                continue
            if resolved in seen:
                continue
            seen.add(resolved)
            # Only judge headers in a layer above the includer; Qt/std/core headers
            # reached from app are fine, so the rule set handles it.
            problem = header_layer_violation(layer, header, resolved, rel)
            if problem:
                findings.append((rel, " -> ".join(chain) + f" ({problem})"))
                continue
            if len(chain) >= 12:
                continue
            for sub in includes.get(resolved, []):
                stack.append((sub, index.get(sub), chain + [sub]))
    return findings


def contract_guards(root: str) -> list[tuple[str, str]]:
    """防止三条已建立的边界回流：调度器不认配置、活模型改写必标版本、
    组合根不在回调里删除自己的接收者。"""
    findings: list[tuple[str, str]] = []
    for rel in sorted(EXECUTOR_FILES):
        full = os.path.join(root, rel)
        if not os.path.isfile(full):
            findings.append((rel, "scheduler source missing"))
            continue
        with open(full, encoding="utf-8", errors="replace") as fh:
            code = strip_code(fh.read(), drop_literals=True)
        for ident in EXECUTOR_FORBIDDEN_IDENTS:
            if re.search(r"\b" + re.escape(ident) + r"\b", code):
                findings.append((rel, f"references '{ident}': config refresh belongs to "
                                      "the composition-root beforePost hook"))

    derived = "src/core/config/configdata.cpp"
    full = os.path.join(root, derived)
    if os.path.isfile(full):
        with open(full, encoding="utf-8", errors="replace") as fh:
            code = strip_code(fh.read(), drop_literals=True)
        if "noteModelMutation" not in code:
            findings.append((derived, "setStationCodes() must bump the AppConfig revision"))

    # 组合根的收尾顺序：netContext 是 invokeMethod 的接收者，不能在以它为接收者
    # 的回调里 delete 自己；统一交给 QThread::finished → deleteLater。
    main_cpp = "src/app/shell/appruntime.cpp"
    full = os.path.join(root, main_cpp)
    if os.path.isfile(full):
        with open(full, encoding="utf-8", errors="replace") as fh:
            code = strip_code(fh.read(), drop_literals=True)
        if re.search(r"\bdelete\s+(?:netContext|this)\b", code):
            findings.append((main_cpp, "never delete the invokeMethod receiver inside its own "
                                      "callback; use QThread::finished -> deleteLater"))
        if "&QThread::finished" not in code or "deleteLater" not in code:
            findings.append((main_cpp, "network-thread context must be freed via "
                                      "QThread::finished -> deleteLater"))
    return findings


def pro_shape_findings(root: str) -> list[tuple[str, str]]:
    """qmake 工程形状：链接方向与共享 lib/ 的唯一编译归属。

    include/ 是三个子工程共用的根，编译期并不能阻止跨层 include——真正的
    链接期约束由这里检查 .pro 的 LIBS/SUBDIRS 形状保证（见 ARCHITECTURE.md）。
    """
    findings: list[tuple[str, str]] = []
    pro_files = {
        "core": os.path.join(root, "src/core/corelib.pro"),
        "net": os.path.join(root, "src/net/netlib.pro"),
        "app": os.path.join(root, "src/app/app.pro"),
        "applib": os.path.join(root, "src/applib/applib.pro"),
    }
    for layer, path in pro_files.items():
        if not os.path.isfile(path):
            findings.append((os.path.relpath(path, root).replace("\\", "/"), "missing qmake project"))
            return findings

    def text_of(layer: str) -> str:
        with open(pro_files[layer], encoding="utf-8", errors="replace") as fh:
            return fh.read()

    core_pro = text_of("core")
    net_pro = text_of("net")
    app_pro = text_of("app")

    if "lib/sm4/src/sm4.cpp" not in core_pro or "lib/base64/src/base64.cpp" not in core_pro:
        findings.append(("src/core/corelib.pro",
                         "sm4/base64 must be compiled once into corelib so netlib and app "
                         "share the same symbols"))
    for layer in ("net", "app", "applib"):
        body = text_of(layer)
        for symbol in ("lib/sm4/src/sm4.cpp", "lib/base64/src/base64.cpp"):
            if symbol in body:
                label = {"net": "src/net/netlib.pro", "app": "src/app/app.pro",
                         "applib": "src/applib/applib.pro"}[layer]
                findings.append((label, f"'{symbol}' belongs to corelib only"))

    if re.search(r"(?m)^\s*LIBS\s*\+=", core_pro):
        findings.append(("src/core/corelib.pro", "corelib must not link any other project library"))
    if not ("-lcorelib" in net_pro or "corelib.lib" in net_pro):
        findings.append(("src/net/netlib.pro", "netlib must link corelib only"))
    if not (("-lnetlib" in app_pro or "netlib.lib" in app_pro)
            and ("-lcorelib" in app_pro or "corelib.lib" in app_pro)):
        findings.append(("src/app/app.pro", "app must link netlib and corelib"))
    applib_pro = text_of("applib")
    if not (("-lnetlib" in applib_pro or "netlib.lib" in applib_pro)
            and ("-lcorelib" in applib_pro or "corelib.lib" in applib_pro)):
        findings.append(("src/applib/applib.pro", "applib must link netlib and corelib"))
    return findings


def thread_guard_findings(root: str) -> list[tuple[str, str]]:
    """release 下 Q_ASSERT 会被裁掉：跨线程入口必须有运行时判定。"""
    findings: list[tuple[str, str]] = []
    rel = "src/net/networkstack.cpp"
    path = os.path.join(root, rel)
    if not os.path.isfile(path):
        return findings
    with open(path, encoding="utf-8", errors="replace") as fh:
        code = fh.read()
    start = code.find("void NetworkStack::restartMidStationQuery")
    if start < 0:
        findings.append((rel, "restartMidStationQuery entry is missing"))
        return findings
    segment = code[start:start + 900]
    # 接口模型已统一：所有 net 命令入口都必须由 NetworkExecutor::post() 投递，
    # 实现只做运行时拒绝，不再自我 invokeMethod 切线程（那会让同一接口同时存在
    # "可直接调"与"必须投递"两种理解，见 IQueryService 的线程契约）。
    if "Q_ASSERT(QThread::currentThread()" in segment:
        findings.append((rel, "Q_ASSERT thread guard disappears in release; reject "
                              "cross-thread calls with a runtime check instead"))
    guard_present = ("QThread::currentThread() != thread()" in segment
                     or "requireStackThread(" in segment)
    if not guard_present:
        findings.append((rel, "restartMidStationQuery must reject cross-thread calls at runtime"))
    if "QMetaObject::invokeMethod" in segment:
        findings.append((rel, "restartMidStationQuery must not marshal threads itself; "
                              "callers post via NetworkExecutor"))
    # 评审 9：MidTrainQuery 的 start/stop 入口守卫由专门的 check_net_thread_guard.py
    # 覆盖（它用花括号配平精确切分函数体，且集中维护"每个域类入口都要守卫"的契约）。
    # 这里只保留 NetworkStack 装配入口的检查，避免两处重复维护同一条规则。
    return findings


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=".")
    args = ap.parse_args()
    root = os.path.abspath(args.root)

    violations: list[tuple[str, str]] = []
    includes: dict[str, list[str]] = {}
    index = resolve_index(root)
    scanned = 0

    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if d not in (".git", "build", "node_modules")]
        for name in filenames:
            if not name.endswith((".cpp", ".h", ".hpp")) or is_generated(name):
                continue
            full = os.path.join(dirpath, name)
            rel = os.path.relpath(full, root).replace("\\", "/")
            layer = layer_of(rel)
            if layer is None:
                continue
            scanned += 1
            try:
                text = open(full, encoding="utf-8", errors="replace").read()
            except OSError as exc:  # pragma: no cover
                violations.append((rel, f"unreadable: {exc}"))
                continue

            # include 行去掉注释后再读；字符串里出现的 #include 不算。
            # F35：先归一化拼写，后续所有规则都只看仓库相对路径。
            no_comments = strip_code(text, drop_literals=False)
            found_headers = [normalize_include(h, index)
                             for h in INCLUDE_RE.findall(no_comments)]
            includes[rel] = found_headers
            for header in (() if rel in COMPOSITION_ROOT else found_headers):
                if header == MAINWINDOW_HEADER:
                    if rel not in MAINWINDOW_INCLUDERS and not (layer == "tests" and is_shell_test(rel)):
                        violations.append(
                            (rel, f"include '{header}' couples a widget to MainWindow"))
                    continue
                if (layer in ("ui", "app") and path_matches(header, "net/")
                        and header not in UI_NET_ALLOWED):
                    violations.append(
                        (rel, f"include '{header}': ui may only use net interfaces"))
                    continue
                if layer == "net" and header in NET_FORBIDDEN_HEADERS:
                    violations.append(
                        (rel, f"include '{header}': net uses the injected ConfigSnapshot, "
                              "not the AppConfig singleton"))
                    continue
                if any(path_matches(header, rule)
                       for rule in forbidden_for(layer, rel)):
                    violations.append((rel, f"include '{header}' crosses layer boundary"))
                    continue
                if layer == "core" and is_qt(header) and header not in QT_CORE_HEADERS:
                    violations.append((rel, f"include '{header}' is not a QtCore header"))
                    continue
                if layer == "core":
                    if header in QT_CORE_HEADERS or header in STD_HEADERS:
                        continue
                    if path_matches(header, "core/") or path_matches(header, "lib/"):
                        continue
                    if any(path_matches(header, rule)
                           for rule in ("app/", "net/", "12306.h")):
                        violations.append((rel, f"include '{header}' not available to core"))
                    continue

            if layer == "core":
                code = strip_code(text, drop_literals=True)
                for ident in CORE_FORBIDDEN_IDENTS:
                    # F43：只豁免 5 个明确的 AppConfig 定义/协作文件，不再整目录免检。
                    if ident in DATA_LAYER_EXEMPT_IDENTS and rel in APP_CONFIG_IMPL_FILES:
                        continue
                    if re.search(r"\b" + re.escape(ident) + r"\b", code):
                        violations.append((rel, f"references '{ident}'"))
            if layer == "net":
                code = strip_code(text, drop_literals=True)
                for ident in NET_FORBIDDEN_IDENTS:
                    if re.search(r"\b" + re.escape(ident) + r"\b", code):
                        violations.append((rel, f"references '{ident}': "
                                                "config must arrive as an injected snapshot"))

    # 传递闭包：直接 include 看起来合规，但门面头把实现头一起带进来时，
    # 界面层实际上仍然拿得到 net 的实现类型（评审第 4 条）。
    violations.extend(transitive_violations(root, includes))
    violations.extend(contract_guards(root))
    violations.extend(retired_header_findings(root))
    violations.extend(core_layout_findings(root))
    violations.extend(core_thread_affinity_findings(root))
    violations.extend(core_wording_findings(root))
    violations.extend(analysis_shape_findings(root))
    violations.extend(pro_shape_findings(root))
    violations.extend(thread_guard_findings(root))

    if violations:
        print(f"LAYER VIOLATIONS ({len(violations)}) across {scanned} files\n")
        by_file: dict[str, list[str]] = {}
        for rel, msg in violations:
            by_file.setdefault(rel, []).append(msg)
        for rel in sorted(by_file):
            print(f"  {rel}")
            for msg in sorted(set(by_file[rel])):
                print(f"      - {msg}")
        return 1

    print(f"OK: {scanned} files respect the corelib <- netlib <- app layering")
    return 0


if __name__ == "__main__":
    sys.exit(main())
