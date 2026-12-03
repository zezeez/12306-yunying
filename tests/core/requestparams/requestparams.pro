# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
TARGET = tst_request_params

SOURCES += \
    tst_request_params.cpp

include(../../testcase.pri)
