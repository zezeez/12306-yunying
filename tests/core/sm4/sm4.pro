# QtTest suite; SM4/base64 are compiled once into corelib, so this suite
# must not duplicate those objects (tests/testcase.pri links corelib).
TARGET = tst_sm4

# 测试源码按仓库根路径 include lib/*/include，repo 根需进搜索路径。
INCLUDEPATH += $$PWD/../../..

SOURCES += \
    tst_sm4.cpp

include(../../testcase.pri)
