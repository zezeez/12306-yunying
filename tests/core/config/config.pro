# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
TARGET = tst_config

SOURCES += \
    tst_config.cpp

include(../../testcase.pri)
