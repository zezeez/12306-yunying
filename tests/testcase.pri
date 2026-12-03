# Shared boilerplate for the QtTest suites.
#
# Before this file each suite copied the same 25 lines (Qt modules, C++17,
# debug/release corelib path, linker spelling for MSVC vs GCC).  Eight copies
# meant eight chances to drift — and they already had: seven suites included
# ../../../common.pri (one directory too high), so their compiler flags silently
# never applied.
#
# A suite's .pro now only sets TARGET, SOURCES (and any extra INCLUDEPATH/LIBS),
# then ends with `include(../testcase.pri)`.

QT += core testlib
QT -= gui

CONFIG += console c++17 testcase
CONFIG -= app_bundle

TEMPLATE = app

INCLUDEPATH += $$PWD/../include

# 需要测 net 层的套件在 include 本文件之前写 `NET_TESTS = 1`。
# netlib 自身携带 sm4/base64，所以单独链接它不再需要 app 补对象。
# 注意用 contains()：qmake 6.8 里裸 `NET_TESTS {` 形式的条件作用域会被
# 静默跳过（变量存在但块不执行），踩过一次。
contains(NET_TESTS, 1) {
    QT += network xml
    CONFIG(debug, debug|release) {
        NET_LIBDIR = $$OUT_PWD/../../../src/net/debug
    } else {
        NET_LIBDIR = $$OUT_PWD/../../../src/net/release
    }
    win32-msvc* {
        LIBS += $$NET_LIBDIR/netlib.lib
        PRE_TARGETDEPS += $$NET_LIBDIR/netlib.lib
    } else {
        LIBS += -L$$NET_LIBDIR -lnetlib
        PRE_TARGETDEPS += $$NET_LIBDIR/libnetlib.a
    }
}

CONFIG(debug, debug|release) {
    CORE_LIBDIR = $$OUT_PWD/../../../src/core/debug
} else {
    CORE_LIBDIR = $$OUT_PWD/../../../src/core/release
}
win32-msvc* {
    LIBS += $$CORE_LIBDIR/corelib.lib
    PRE_TARGETDEPS += $$CORE_LIBDIR/corelib.lib
} else {
    LIBS += -L$$CORE_LIBDIR -lcorelib
    PRE_TARGETDEPS += $$CORE_LIBDIR/libcorelib.a
}

include($$PWD/../common.pri)
