# Shared boilerplate for the QtTest suites.
#
# Before this file each suite copied the same 25 lines (Qt modules, C++17,
# debug/release corelib path, linker spelling for MSVC vs GCC).  Eight copies
# meant eight chances to drift — and they already had: seven suites included
# ../../../common.pri (one directory too high), so their compiler flags silently
# never applied.
#
# A suite's .pro now only sets TARGET, SOURCES (and any extra INCLUDEPATH/LIBS),
# then ends with `include(../testcase.pri)`.

QT += core testlib
QT -= gui

CONFIG += console c++17 testcase
CONFIG -= app_bundle

TEMPLATE = app

INCLUDEPATH += $$PWD/../include

# 需要测 net 层的套件在 include 本文件之前写 `NET_TESTS = 1`。
# sm4/base64 现在只编进 corelib，所以任何套件都不再需要自带这两个对象。
# 注意用 contains()：qmake 6.8 里裸 `NET_TESTS {` 形式的条件作用域会被
# 静默跳过（变量存在但块不执行），踩过一次。
contains(NET_TESTS, 1) {
    QT += network xml concurrent
    # tests/net/net 在两层子目录，tests/app 在一层；库路径按套件深度算。
    contains(APP_TESTS, 1) {
        TESTS_SRC_PREFIX = ../..
    } else {
        TESTS_SRC_PREFIX = ../../..
    }
    CONFIG(debug, debug|release) {
        NET_LIBDIR = $$OUT_PWD/$$TESTS_SRC_PREFIX/src/net/debug
    } else {
        NET_LIBDIR = $$OUT_PWD/$$TESTS_SRC_PREFIX/src/net/release
    }
    win32-msvc* {
        LIBS += $$NET_LIBDIR/netlib.lib
        PRE_TARGETDEPS += $$NET_LIBDIR/netlib.lib
    } else {
        LIBS += -L$$NET_LIBDIR -lnetlib
        PRE_TARGETDEPS += $$NET_LIBDIR/libnetlib.a
    }
}

# app 层 flow 单测：把不依赖控件的几个 .cpp 直接编进套件。
# 刻意不编 views/ 与 UpgradeManager——它们持有 QWidget，flow 只通过接口和信号交互。
contains(APP_TESTS, 1) {
    INCLUDEPATH += $$PWD/../include $$PWD/..
    HEADERS += \
        $$PWD/../include/app/controllers/queryrequestbuilder.h \
        $$PWD/../include/app/controllers/querysessioncontroller.h \
        $$PWD/../include/app/flows/sessionflow.h \
        $$PWD/../include/app/flows/stopstationflow.h \
        $$PWD/../include/app/flows/updateflow.h \
        $$PWD/../include/app/presentation/analysismessages.h \
        $$PWD/../include/app/presentation/grabcontroller.h \
        $$PWD/../include/app/presentation/querypresenter.h \
        $$PWD/../include/app/services/upgradelauncher.h \
        $$PWD/../include/app/state/selectionmodel.h \
        $$PWD/../include/app/state/upgradestatemachine.h
    SOURCES += \
        $$PWD/../src/app/controllers/queryrequestbuilder.cpp \
        $$PWD/../src/app/controllers/querysessioncontroller.cpp \
        $$PWD/../src/app/flows/sessionflow.cpp \
        $$PWD/../src/app/flows/stopstationflow.cpp \
        $$PWD/../src/app/flows/updateflow.cpp \
        $$PWD/../src/app/presentation/analysismessages.cpp \
        $$PWD/../src/app/presentation/grabcontroller.cpp \
        $$PWD/../src/app/presentation/querypresenter.cpp \
        $$PWD/../src/app/services/upgradelauncher.cpp \
        $$PWD/../src/app/state/selectionmodel.cpp \
        $$PWD/../src/app/state/upgradestatemachine.cpp
}

# 控件级测试：编译 views/ 里真正持有 QWidget 的类（车次对话框、双列列表）。
# 套件自己在 main() 里把 QT_QPA_PLATFORM 设成 offscreen，CI 无显示服务器也能跑。
contains(APP_WIDGET_TESTS, 1) {
    QT += widgets charts
    INCLUDEPATH += $$PWD/../include $$PWD/..
    HEADERS += \
        $$PWD/../include/app/views/widgets/doublelistwidget.h \
        $$PWD/../include/app/views/widgets/customlabel.h \
        $$PWD/../include/app/views/widgets/completeredit.h \
        $$PWD/../include/app/views/widgets/querypanel.h \
        $$PWD/../include/app/views/dialogs/logindialog.h \
        $$PWD/../include/app/views/dialogs/selltimequerydialog.h \
        $$PWD/../include/app/views/dialogs/frozentraindialog.h \
        $$PWD/../include/app/views/dialogs/trainnodialog.h \
        $$PWD/../include/app/views/dialogs/passengerdialog.h \
        $$PWD/../include/app/views/dialogs/seattypedialog.h \
        $$PWD/../include/app/views/dialogs/settings/grabsettingspage.h \
        $$PWD/../include/app/views/dialogs/settings/settingspage.h \
        $$PWD/../include/app/views/dialogs/settings/paysettingspage.h \
        $$PWD/../include/app/views/dialogs/settings/cdnsettingspage.h \
        $$PWD/../include/app/presentation/station_completion_index.h \
        $$PWD/../include/app/presentation/station_hot_weights.h \
        $$PWD/../include/app/presentation/station_usage_store.h \
        $$PWD/../include/app/state/selectionmodel.h \
        $$PWD/../include/app/services/theme.h \
        $$PWD/../include/net/contracts/iloginservice.h \
        $$PWD/../include/net/contracts/iqueryservice.h \
        $$PWD/../include/net/contracts/iorderflowservice.h \
        $$PWD/../include/net/transport/networkexecutor.h \
        $$PWD/../include/app/views/traintablecolumn.h \
        $$PWD/../include/app/views/widgets/traintablewidget.h \
        $$PWD/../include/app/presentation/traintablecontroller.h \
        $$PWD/../include/app/views/delegates/icondelegate.h \
        $$PWD/../include/app/views/delegates/buttondelegate.h \
        $$PWD/../include/app/views/widgets/selectionpanel.h \
        $$PWD/../include/app/views/dialogs/seatdialog.h \
        $$PWD/../include/app/views/widgets/bedwidget.h \
        $$PWD/../include/app/charts/linechart.h
    SOURCES += \
        $$PWD/../src/app/views/widgets/doublelistwidget.cpp \
        $$PWD/../src/app/views/widgets/customlabel.cpp \
        $$PWD/../src/app/views/widgets/completeredit.cpp \
        $$PWD/../src/app/views/widgets/querypanel.cpp \
        $$PWD/../src/app/views/dialogs/logindialog.cpp \
        $$PWD/../src/app/views/dialogs/selltimequerydialog.cpp \
        $$PWD/../src/app/views/dialogs/frozentraindialog.cpp \
        $$PWD/../src/app/views/dialogs/trainnodialog.cpp \
        $$PWD/../src/app/views/dialogs/passengerdialog.cpp \
        $$PWD/../src/app/views/dialogs/seattypedialog.cpp \
        $$PWD/../src/app/views/dialogs/settings/grabsettingspage.cpp \
        $$PWD/../src/app/views/dialogs/settings/settingspage.cpp \
        $$PWD/../src/app/views/dialogs/settings/paysettingspage.cpp \
        $$PWD/../src/app/services/qti18n.cpp \
        $$PWD/../src/app/services/theme.cpp \
        $$PWD/../src/app/views/dialogs/settings/cdnsettingspage.cpp \
        $$PWD/../src/app/presentation/station_completion_index.cpp \
        $$PWD/../src/app/presentation/station_hot_weights.cpp \
        $$PWD/../src/app/presentation/station_usage_store.cpp \
        $$PWD/../src/app/state/selectionmodel.cpp \
        $$PWD/../src/net/transport/networkexecutor.cpp \
        $$PWD/../src/app/views/traintablecolumn.cpp \
        $$PWD/../src/app/views/widgets/traintablewidget.cpp \
        $$PWD/../src/app/presentation/traintablecontroller.cpp \
        $$PWD/../src/app/views/delegates/icondelegate.cpp \
        $$PWD/../src/app/views/delegates/buttondelegate.cpp \
        $$PWD/../src/app/views/widgets/selectionpanel.cpp \
        $$PWD/../src/app/views/dialogs/seatdialog.cpp \
        $$PWD/../src/app/views/widgets/bedwidget.cpp \
        $$PWD/../src/app/charts/linechart.cpp
}

# SettingDialog 全量设置页（M35/M36）：供带真实 NotificationService 的接线测试复用。
# 单独开关而不直接展开 APP_WIDGET_TESTS，避免通知测试重复编译二十余个无关控件源文件。
contains(SETTING_DIALOG_TESTS, 1) {
    QT += widgets
    INCLUDEPATH += $$PWD/../include $$PWD/..
    HEADERS += \
        $$PWD/../include/app/views/widgets/customlabel.h \
        $$PWD/../include/app/views/dialogs/settingdialog.h \
        $$PWD/../include/app/views/dialogs/settings/settingspage.h \
        $$PWD/../include/app/views/dialogs/settings/generalsettingspage.h \
        $$PWD/../include/app/services/theme.h \
        $$PWD/../include/app/views/dialogs/settings/grabsettingspage.h \
        $$PWD/../include/app/views/dialogs/settings/candidatesettingspage.h \
        $$PWD/../include/app/views/dialogs/settings/cdnsettingspage.h \
        $$PWD/../include/app/views/dialogs/settings/notifysettingspage.h \
        $$PWD/../include/app/views/dialogs/settings/wxnotifysettingspage.h \
        $$PWD/../include/app/views/dialogs/settings/paysettingspage.h
    SOURCES += \
        $$PWD/../src/app/views/widgets/customlabel.cpp \
        $$PWD/../src/app/views/dialogs/settingdialog.cpp \
        $$PWD/../src/app/views/dialogs/settings/settingspage.cpp \
        $$PWD/../src/app/views/dialogs/settings/generalsettingspage.cpp \
        $$PWD/../src/app/services/theme.cpp \
        $$PWD/../src/app/views/dialogs/settings/grabsettingspage.cpp \
        $$PWD/../src/app/views/dialogs/settings/candidatesettingspage.cpp \
        $$PWD/../src/app/views/dialogs/settings/cdnsettingspage.cpp \
        $$PWD/../src/app/views/dialogs/settings/notifysettingspage.cpp \
        $$PWD/../src/app/views/dialogs/settings/wxnotifysettingspage.cpp \
        $$PWD/../src/app/views/dialogs/settings/paysettingspage.cpp
}

!contains(APP_TESTS, 1) {
    TESTS_SRC_PREFIX = ../../..
}
CONFIG(debug, debug|release) {
    CORE_LIBDIR = $$OUT_PWD/$$TESTS_SRC_PREFIX/src/core/debug
} else {
    CORE_LIBDIR = $$OUT_PWD/$$TESTS_SRC_PREFIX/src/core/release
}
win32-msvc* {
    LIBS += $$CORE_LIBDIR/corelib.lib
    PRE_TARGETDEPS += $$CORE_LIBDIR/corelib.lib
} else {
    LIBS += -L$$CORE_LIBDIR -lcorelib
    PRE_TARGETDEPS += $$CORE_LIBDIR/libcorelib.a
}

include($$PWD/../common.pri)
