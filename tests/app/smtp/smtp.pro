TARGET = tst_smtp

# lib/smtp 的 smtp.cpp 已编入 applib，本套件直接链接验证 CR/LF 拒绝规则。
QT += network
INCLUDEPATH += $$PWD/../../../include $$PWD/../../..

SOURCES += tst_smtp.cpp

include(../../testcase.pri)
