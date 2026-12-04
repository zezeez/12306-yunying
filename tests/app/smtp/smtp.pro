TARGET = tst_smtp

# lib/smtp 是可复用组件：地址里的 CR/LF 必须在库入口就被拒绝。
QT += network
INCLUDEPATH += $$PWD/../../../include $$PWD/../../..

SOURCES += \
    tst_smtp.cpp \
    ../../../lib/smtp/src/smtp.cpp

HEADERS += \
    ../../../lib/smtp/include/smtp.h

include(../../testcase.pri)
