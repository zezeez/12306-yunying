# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
#
# 测的是 app 层的凭据保管：平台后端协商、落盘格式、前缀分派。
# app/platform 只依赖 core 与 lib/，不碰任何控件，因此可以直接编进套件。
TARGET = tst_secret

INCLUDEPATH += $$PWD/../../../include $$PWD/../../..

SOURCES += \
    tst_secret.cpp \
    ../../../src/app/platform/secretbackend.cpp \
    ../../../src/app/platform/secret_store.cpp \
    ../../../lib/sm4/src/sm4.cpp \
    ../../../lib/base64/src/base64.cpp

# DPAPI（CryptProtectData/CryptUnprotectData）在 crypt32 里。
win32: LIBS += -lcrypt32

include(../../testcase.pri)
