# 独立的 STUN 连通性验证工具（RFC 5389 / RFC 8489）。
#
# 刻意不接入 tests/tests.pro：本工具需要访问公网 STUN 服务器，
# CI 沙箱里 UDP 出口不一定放通，因此它人工运行、按需编译。
QT += core network
CONFIG += console c++17
CONFIG -= app_bundle
TEMPLATE = app
TARGET = stun-test

QMAKE_CXXFLAGS += -Wall -Wextra

# 复用项目里的 STUN 协议共享头（header-only，无需链接 netlib）。
INCLUDEPATH += $$PWD/../../include

SOURCES += main.cpp
