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

CONFIG(debug, debug|release) {
    CORE_LIBDIR = $$OUT_PWD/../../src/core/debug
} else {
    CORE_LIBDIR = $$OUT_PWD/../../src/core/release
}
win32-msvc* {
    LIBS += $$CORE_LIBDIR/corelib.lib
    PRE_TARGETDEPS += $$CORE_LIBDIR/corelib.lib
} else {
    LIBS += -L$$CORE_LIBDIR -lcorelib
    PRE_TARGETDEPS += $$CORE_LIBDIR/libcorelib.a
}

include($$PWD/../common.pri)
