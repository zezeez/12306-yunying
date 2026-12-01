# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
TARGET = tst_orderflow

SOURCES += \
    ../tst_orderflow.cpp

include(../testcase.pri)
