# Local CONNECT proxy helper. It is launched by net::cdn::Controller and placed
# next to yuny.exe so QCoreApplication::applicationDirPath() can find it.
QT += core network

TEMPLATE = app
TARGET = cdnproxy
CONFIG += c++17

INCLUDEPATH += $$PWD/../include $$PWD/..

# 产物必须和主程序同目录：源内构建落在 src/app，影子构建落在对应的
# shadowed(src/app)。只有 Windows 的 debug_and_release 多配置才再进 debug/release
# 子目录；README/build.sh 的 MinGW 单配置（CONFIG-=debug_and_release）下 yuny.exe
# 直接在 APP_OUT_DIR，助手若进 release/ 子目录就会找不到。
APP_OUT_DIR = $$shadowed($$PWD/../src/app)
win32 {
    contains(CONFIG, debug_and_release) {
        CONFIG(debug, debug|release): DESTDIR = $$APP_OUT_DIR/debug
        else: DESTDIR = $$APP_OUT_DIR/release
    } else {
        DESTDIR = $$APP_OUT_DIR
    }
} else {
    DESTDIR = $$APP_OUT_DIR
}

# L-5：macOS 不打 app_bundle——bundle 会把产物放到 cdnproxy.app/Contents/MacOS，
# 与 Controller::programPath() 的 applicationDirPath()/cdnproxy 对不上。
macx: CONFIG -= app_bundle

# GUI subsystem on Windows: starting the helper must not flash a console window.
win32: CONFIG -= console
win32: CONFIG += windows

SOURCES += \
    main.cpp \
    ../src/net/cdn/connectproxy.cpp

# 头文件列入 HEADERS 才能生成 moc（ConnectProxy 带 listenFailed 信号）。
HEADERS += \
    ../include/net/cdn/connectproxy.h

include(../common.pri)
