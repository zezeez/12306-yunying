# Local CONNECT proxy helper. It is launched by net::cdn::Controller and placed
# next to yuny.exe so QCoreApplication::applicationDirPath() can find it.
QT += core network

TEMPLATE = app
TARGET = cdnproxy
CONFIG += c++17

INCLUDEPATH += $$PWD/../include $$PWD/..

DESTDIR = $$OUT_PWD/../app

# GUI subsystem on Windows: starting the helper must not flash a console window.
win32: CONFIG -= console
win32: CONFIG += windows

SOURCES += \
    main.cpp

include(../common.pri)
