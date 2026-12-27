# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
# secret_store.cpp / secretbackend.cpp 由 applib 统一编译并提供符号。
TARGET = tst_secret

QT += concurrent

INCLUDEPATH += $$PWD/../../../include $$PWD/../../..

SOURCES += tst_secret.cpp

win32: LIBS += -lcrypt32

include(../../testcase.pri)
