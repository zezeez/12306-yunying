# 主窗口壳层 smoke 测试（M35）：真实构造 MainWindow，验证关键 objectName /
# accessibleName / Ctrl+F 快捷键与焦点、屏幕/DPI 几何钳制与关闭持久化。
#
# MainWindow 依赖的 app 控件/流程源文件直接编入本目标（与 app.pro 同源，仅排除
# 只由 AppRuntime 组合根使用的 main/appruntime/cdnfacade），并链接 netlib/corelib。
TARGET = tst_shell

NET_TESTS = 1
APP_WIDGET_TESTS = 1

QT += multimedia

INCLUDEPATH += $$PWD/../../.. $$PWD/../../../include $$PWD/../../../lib/ntp/include

FORMS += ../../../resources/ui/mainwindow.ui
RESOURCES += ../../../resources/resources.qrc

SOURCES += \
    tst_mainwindow_shell.cpp \
    ../../../src/app/controllers/queryrequestbuilder.cpp \
    ../../../src/app/controllers/querysessioncontroller.cpp \
    ../../../src/app/controllers/cdnsettingscontroller.cpp \
    ../../../src/app/services/upgradelauncher.cpp \
    ../../../src/app/platform/secret_store.cpp \
    ../../../src/app/platform/secretbackend.cpp \
    ../../../lib/ntp/src/ntp.cpp \
    ../../../src/app/charts/barchart.cpp \
    ../../../src/app/shell/appcontroller.cpp \
    ../../../src/app/services/notificationservice.cpp \
    ../../../src/app/services/systemclock.cpp \
    ../../../src/app/services/theme.cpp \
    ../../../src/app/views/widgets/logdock.cpp \
    ../../../src/app/presentation/querypresenter.cpp \
    ../../../src/app/presentation/analysismessages.cpp \
    ../../../src/app/presentation/grabcontroller.cpp \
    ../../../src/app/presentation/musiccontroller.cpp \
    ../../../src/app/views/widgets/statusbarpanel.cpp \
    ../../../src/app/flows/updateflow.cpp \
    ../../../src/app/flows/stopstationflow.cpp \
    ../../../src/app/flows/sessionflow.cpp \
    ../../../src/app/views/flowview.cpp \
    ../../../src/app/shell/mainwindow.cpp \
    ../../../src/app/shell/mainwindow_parts.cpp \
    ../../../src/app/state/upgradestatemachine.cpp \
    ../../../src/app/views/dialogs/settingdialog.cpp \
    ../../../src/app/views/dialogs/settings/generalsettingspage.cpp \
    ../../../src/app/views/dialogs/settings/candidatesettingspage.cpp \
    ../../../src/app/views/dialogs/settings/notifysettingspage.cpp \
    ../../../src/app/views/dialogs/settings/wxnotifysettingspage.cpp \
    ../../../src/app/platform/sysutil.cpp \
    ../../../src/app/services/upgrademanager.cpp \
    ../../../src/app/services/updaterollback.cpp \
    ../../../src/app/services/mailrequestregistry.cpp \
    ../../../lib/smtp/src/smtp.cpp

HEADERS += \
    ../../../include/app/controllers/queryrequestbuilder.h \
    ../../../include/app/controllers/querysessioncontroller.h \
    ../../../include/app/controllers/cdnsettingscontroller.h \
    ../../../include/app/services/upgradelauncher.h \
    ../../../include/app/services/notificationservice.h \
    ../../../include/app/services/systemclock.h \
    ../../../include/app/services/theme.h \
    ../../../include/app/services/upgrademanager.h \
    ../../../include/app/services/updaterollback.h \
    ../../../include/app/services/mailrequestregistry.h \
    ../../../include/app/platform/secret_store.h \
    ../../../include/app/platform/secretbackend.h \
    ../../../include/app/platform/sysutil.h \
    ../../../include/app/charts/barchart.h \
    ../../../include/app/shell/appcontroller.h \
    ../../../include/app/shell/mainwindow.h \
    ../../../include/app/shell/mainwindow_parts.h \
    ../../../include/app/presentation/querypresenter.h \
    ../../../include/app/presentation/analysismessages.h \
    ../../../include/app/presentation/grabcontroller.h \
    ../../../include/app/presentation/musiccontroller.h \
    ../../../include/app/views/widgets/logdock.h \
    ../../../include/app/views/widgets/statusbarpanel.h \
    ../../../include/app/flows/updateflow.h \
    ../../../include/app/flows/stopstationflow.h \
    ../../../include/app/flows/sessionflow.h \
    ../../../include/app/views/flowview.h \
    ../../../include/app/state/upgradestatemachine.h \
    ../../../include/app/views/dialogs/settingdialog.h \
    ../../../include/app/views/dialogs/settings/generalsettingspage.h \
    ../../../include/app/views/dialogs/settings/candidatesettingspage.h \
    ../../../include/app/views/dialogs/settings/notifysettingspage.h \
    ../../../include/app/views/dialogs/settings/wxnotifysettingspage.h \
    ../../../lib/ntp/include/ntp.h \
    ../../../lib/smtp/include/smtp.h

include(../../../lib/qt-notify/qtnotify.pri)

win32: LIBS += -lws2_32 -lcrypt32
macx: LIBS += -framework Security -framework CoreFoundation

include(../../testcase.pri)
