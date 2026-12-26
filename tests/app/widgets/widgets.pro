TARGET = tst_widgets

# 控件级测试：直接编译 views/ 下的对话框与双列列表（APP_WIDGET_TESTS 在
# testcase.pri 里展开成 QT += widgets 和对应的 SOURCES）。
APP_WIDGET_TESTS = 1

SOURCES += tst_widgets.cpp

RESOURCES += ../../../resources/resources.qrc

include(../../testcase.pri)
