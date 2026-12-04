# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
#
# 测的是 app 层的启动对账：版本指针与待确认标记怎么对账、回滚怎么发生。
# app/services/updaterollback 只依赖 core 与 QtCore，不碰任何控件，
# 因此可以直接编进套件。
TARGET = tst_updaterollback

INCLUDEPATH += $$PWD/../../../include $$PWD/../../..

SOURCES += \
    tst_updaterollback.cpp \
    ../../../src/app/services/updaterollback.cpp

include(../../testcase.pri)
