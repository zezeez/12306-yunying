# Shared boilerplate for the QtTest suites.
#
# A suite's .pro only sets TARGET, its own tst_*.cpp SOURCES, optional UI flags
# (APP_WIDGET_TESTS / SETTING_DIALOG_TESTS) and extra INCLUDEPATH, then ends with
# `include(.../testcase.pri)`.
#
# 编译归属（不再由测试各自重编 app/net 源文件或接口 moc）：
#   - app 层实现与 moc 统一编进 applib（src/applib/applib.pro）；
#   - IQueryService/ILoginService/IOrderFlowService moc 与 NetworkExecutor 在 netlib；
#   - domain/config 等在 corelib；sm4/base64 只在 corelib。
# 每个测试统一链接 applib -> netlib -> corelib（静态库按需取 obj，纯 core 测试
# 不会拉入任何 UI 目标文件），三个库路径用 shadowed() 计算，与套件目录深度无关。

QT += core network xml testlib concurrent
QT -= gui

CONFIG += console c++17 testcase
CONFIG -= app_bundle

TEMPLATE = app

INCLUDEPATH += $$PWD/../include $$PWD/..

CORE_LIBROOT = $$shadowed($$PWD/../src/core)
NET_LIBROOT = $$shadowed($$PWD/../src/net)
APPLIB_ROOT = $$shadowed($$PWD/../src/applib)
CONFIG(debug, debug|release) {
    CORE_LIBDIR = $$CORE_LIBROOT/debug
    NET_LIBDIR = $$NET_LIBROOT/debug
    APPLIB_DIR = $$APPLIB_ROOT/debug
} else {
    CORE_LIBDIR = $$CORE_LIBROOT/release
    NET_LIBDIR = $$NET_LIBROOT/release
    APPLIB_DIR = $$APPLIB_ROOT/release
}
win32-msvc* {
    LIBS += $$APPLIB_DIR/applib.lib $$NET_LIBDIR/netlib.lib $$CORE_LIBDIR/corelib.lib
    PRE_TARGETDEPS += $$APPLIB_DIR/applib.lib $$NET_LIBDIR/netlib.lib $$CORE_LIBDIR/corelib.lib
} else {
    LIBS += -L$$APPLIB_DIR -lapplib -L$$NET_LIBDIR -lnetlib -L$$CORE_LIBDIR -lcorelib
    PRE_TARGETDEPS += $$APPLIB_DIR/libapplib.a $$NET_LIBDIR/libnetlib.a $$CORE_LIBDIR/libcorelib.a
}

# 控件/设置页测试：Widget/Chart/Multimedia 符号来自 applib.lib 与对应 Qt 模块。
# 套件自己在 main() 里把 QT_QPA_PLATFORM 设成 offscreen，CI 无显示服务器也能跑。
# 标志位保留在套件 .pro 中作为语义开关（接口本身保持纯 core/network 测试默认）。
contains(APP_WIDGET_TESTS, 1)|contains(SETTING_DIALOG_TESTS, 1) {
    QT += widgets gui charts multimedia
}

# applib 内 lib/smtp（ws2_32）与 SecretStore（DPAPI crypt32）的系统依赖。
win32: LIBS += -lws2_32 -lcrypt32
macx: LIBS += -framework Security -framework CoreFoundation

include($$PWD/../common.pri)
