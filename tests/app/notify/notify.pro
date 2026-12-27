# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
# 测的是 app 层的邮件发送与 SettingDialog 真实接线（M35/M36）：NotificationService、
# mailrequestregistry、smtp 与全量设置页均由 applib.lib 提供，本套件只编测试用例本身。
TARGET = tst_mailrequest
NET_TESTS = 1
SETTING_DIALOG_TESTS = 1

INCLUDEPATH += $$PWD/../../../include $$PWD/../../..

SOURCES += tst_mailrequest.cpp

include(../../testcase.pri)
