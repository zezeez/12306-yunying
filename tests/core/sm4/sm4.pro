QT += core testlib
QT -= gui

CONFIG += console c++17 testcase
CONFIG -= app_bundle

TEMPLATE = app
TARGET = tst_sm4

# The SM4 helpers live in lib/, outside corelib, so the suite compiles them directly.
INCLUDEPATH += ../../..

SOURCES += \
    tst_sm4.cpp \
    ../../../lib/sm4/src/sm4.cpp \
    ../../../lib/base64/src/base64.cpp

include(../../../common.pri)
