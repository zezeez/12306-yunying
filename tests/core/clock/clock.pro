# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
TARGET = tst_clock

SOURCES += \
    tst_clock.cpp

include(../../testcase.pri)
