# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
# 这一套测的是「协议回包 → core 值类型」的解包：这些键名以前散在界面里，
# 现在集中到 core，门禁靠这一套守住。
TARGET = tst_protocol

SOURCES += \
    tst_protocol.cpp

include(../../testcase.pri)
