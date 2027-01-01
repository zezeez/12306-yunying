# Desktop client executable: 只保留程序入口与组合根（main/appruntime/cdnfacade），
# 其余 app 层实现统一由 ../applib 静态库提供。
QT += core gui network multimedia charts xml concurrent
greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

TEMPLATE = app
TARGET = yuny
CONFIG += c++17 rtc_runnable
DEFINES += QT_DEPRECATED_WARNINGS

INCLUDEPATH += $$PWD/../../include $$PWD/../..

CONFIG(debug, debug|release) {
    APPLIB_DIR = $$OUT_PWD/../applib/debug
    CORE_LIBDIR = $$OUT_PWD/../core/debug
    NET_LIBDIR = $$OUT_PWD/../net/debug
} else {
    APPLIB_DIR = $$OUT_PWD/../applib/release
    CORE_LIBDIR = $$OUT_PWD/../core/release
    NET_LIBDIR = $$OUT_PWD/../net/release
}
win32-msvc* {
    LIBS += $$APPLIB_DIR/applib.lib $$NET_LIBDIR/netlib.lib $$CORE_LIBDIR/corelib.lib
    PRE_TARGETDEPS += $$APPLIB_DIR/applib.lib $$NET_LIBDIR/netlib.lib $$CORE_LIBDIR/corelib.lib
} else {
    LIBS += -L$$APPLIB_DIR -lapplib -L$$NET_LIBDIR -lnetlib -L$$CORE_LIBDIR -lcorelib
    PRE_TARGETDEPS += $$APPLIB_DIR/libapplib.a $$NET_LIBDIR/libnetlib.a $$CORE_LIBDIR/libcorelib.a
}

SOURCES += \
    main.cpp \
    shell/appruntime.cpp \
    shell/cdnfacade.cpp

HEADERS += \
    ../../include/app/shell/appruntime.h \
    ../../include/app/shell/cdnfacade.h

RESOURCES += \
    ../../resources/resources.qrc \
    ../../lib/qt-notify/res.qrc

DISTFILES += \
    ../../LICENSE \
    ../../README.md \
    ../../resources/qss/main.qss

RC_ICONS = ../../resources/images/ticket.ico

win32 {
    LIBS += -lws2_32
}

unix:!macx {
    qml_debug {
        QMAKE_CXXFLAGS += -fsanitize=address -fno-omit-frame-pointer -fsanitize-recover=address
        LIBS += -lasan
    }
}

include(../../common.pri)

# SecretStore 用 DPAPI 保护本地密码/授权码（Windows 上需要 crypt32）
win32: LIBS += -lcrypt32

# macOS 钥匙串后端改用原生 SecItem API（R2-P0-02），需链接 Security/CoreFoundation。
macx: LIBS += -framework Security -framework CoreFoundation
