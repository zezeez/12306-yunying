TARGET = tst_flows

# 无 GUI 测试：只编译 flow / 选择模型，service 全部由 fakes.h 顶替。
NET_TESTS = 1
APP_TESTS = 1

SOURCES += tst_flows.cpp
HEADERS += fakes.h

include(../testcase.pri)
