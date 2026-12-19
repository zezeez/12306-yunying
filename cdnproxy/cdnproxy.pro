# Local CONNECT proxy helper. It is launched by net::cdn::Controller and placed
# next to yuny.exe so QCoreApplication::applicationDirPath() can find it.
QT += core network

TEMPLATE = app
TARGET = cdnproxy
CONFIG += c++17

INCLUDEPATH += $$PWD/../include $$PWD/..

# 产物必须和主程序同目录：源内构建落在 src/app，影子构建落在对应的
# shadowed(src/app)。Windows 的 debug_and_release 还要再进 debug/release 子目录，
# 否则 cdnproxy 会落到 build/<shadow>/app 污染构建根，运行时又找不到助手。
APP_OUT_DIR = $$shadowed($$PWD/../src/app)
win32 {
    CONFIG(debug, debug|release): DESTDIR = $$APP_OUT_DIR/debug
    else: DESTDIR = $$APP_OUT_DIR/release
} else {
    DESTDIR = $$APP_OUT_DIR
}

# GUI subsystem on Windows: starting the helper must not flash a console window.
win32: CONFIG -= console
win32: CONFIG += windows

SOURCES += \
    main.cpp

include(../common.pri)
