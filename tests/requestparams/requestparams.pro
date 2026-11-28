QT += core testlib
QT -= gui

CONFIG += console c++11 testcase
CONFIG -= app_bundle

TEMPLATE = app
TARGET = tst_request_params

INCLUDEPATH += ../../include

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

SOURCES += \
    ../tst_request_params.cpp

include(../../../common.pri)
