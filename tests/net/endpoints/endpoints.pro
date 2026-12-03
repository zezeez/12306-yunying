# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
TARGET = tst_endpoints

SOURCES += \
    tst_endpoints.cpp

include(../../testcase.pri)
