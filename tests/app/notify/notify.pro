# QtTest suite; all shared qmake boilerplate lives in tests/testcase.pri.
#
# 测的是 app 层的邮件发送：每次发送一个独立的 SMTP 会话、请求号把完成与超时
# 对到同一次发送上、终止只生效一次。
#
# app/services 与 lib/smtp 编进套件；M35/M36 起同时编入 SettingDialog 全量设置页，
# 验证真实 NotificationService 回执信号经 wireServiceEvents 到达页面控件。
# lib/smtp 需要 QtNetwork（QSslSocket），SettingDialog 需要 QtWidgets。
TARGET = tst_mailrequest
NET_TESTS = 1
SETTING_DIALOG_TESTS = 1

INCLUDEPATH += $$PWD/../../../include $$PWD/../../..

SOURCES += \
    tst_mailrequest.cpp \
    ../../../src/app/services/mailrequestregistry.cpp \
    ../../../src/app/services/notificationservice.cpp \
    ../../../lib/smtp/src/smtp.cpp

# Q_OBJECT 的头文件必须登记，qmake 才会生成 moc 并链进来。
# smtp.h 同样必须登记：SmtpEmail/SmtpBase 都有 Q_OBJECT，
# 漏了它 qmake 不会生成 moc_smtp.cpp，链接期就会缺 staticMetaObject。
HEADERS += \
    ../../../include/app/services/mailrequestregistry.h \
    ../../../include/app/services/notificationservice.h \
    ../../../lib/smtp/include/smtp.h

include(../../testcase.pri)
