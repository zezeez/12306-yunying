# 主窗口壳层 smoke 测试（M35）：真实构造 MainWindow，验证关键 objectName /
# accessibleName / Ctrl+F 快捷键与焦点、屏幕/DPI 几何钳制与关闭持久化。
# MainWindow 及其依赖的 app 控件/流程实现统一由 applib 提供，本套件只编测试用例。
TARGET = tst_shell

NET_TESTS = 1
APP_WIDGET_TESTS = 1

QT += multimedia

INCLUDEPATH += $$PWD/../../.. $$PWD/../../../include

RESOURCES += \
    ../../../resources/resources.qrc \
    ../../../lib/qt-notify/res.qrc

SOURCES += tst_mainwindow_shell.cpp

win32: LIBS += -lws2_32 -lcrypt32
macx: LIBS += -framework Security -framework CoreFoundation

include(../../testcase.pri)
