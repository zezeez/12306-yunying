# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
# updaterollback.cpp 由 applib 统一编译并提供符号。
TARGET = tst_updaterollback

INCLUDEPATH += $$PWD/../../../include $$PWD/../../..

SOURCES += tst_updaterollback.cpp

include(../../testcase.pri)
