# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
TARGET = tst_loginfsm

SOURCES += \
    tst_loginfsm.cpp

include(../../testcase.pri)
