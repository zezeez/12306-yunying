# applib: app 层业务与界面静态库（除组合根 main/appruntime/cdnfacade 外的全部
# src/app 源文件，外加 lib/smtp、lib/ntp、lib/qt-notify）。
# 主程序 yuny 与所有引用 app 层类的测试套件统一链接本库，避免同一源文件被
# 多个目标各自重复编译；.qrc 资源由使用方 exe 各自持有以保证静态初始化注册。
QT += core gui network multimedia charts xml concurrent
greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

TEMPLATE = lib
CONFIG += staticlib c++17
CONFIG -= app_bundle

# 与 corelib/netlib 保持一致的产物目录约定：单配置放 debug|release 子目录，
# Windows debug_and_release 默认也在 debug|release 子目录。
!contains(CONFIG, debug_and_release) {
    CONFIG(debug, debug|release): DESTDIR = $$OUT_PWD/debug
    else: DESTDIR = $$OUT_PWD/release
}
TARGET = applib
DEFINES += QT_DEPRECATED_WARNINGS

INCLUDEPATH += $$PWD/../../include $$PWD/../..

CONFIG(debug, debug|release) {
    CORE_LIBDIR = $$OUT_PWD/../core/debug
    NET_LIBDIR = $$OUT_PWD/../net/debug
} else {
    CORE_LIBDIR = $$OUT_PWD/../core/release
    NET_LIBDIR = $$OUT_PWD/../net/release
}
win32-msvc* {
    LIBS += $$NET_LIBDIR/netlib.lib $$CORE_LIBDIR/corelib.lib
    PRE_TARGETDEPS += $$NET_LIBDIR/netlib.lib $$CORE_LIBDIR/corelib.lib
} else {
    LIBS += -L$$NET_LIBDIR -lnetlib -L$$CORE_LIBDIR -lcorelib
    PRE_TARGETDEPS += $$NET_LIBDIR/libnetlib.a $$CORE_LIBDIR/libcorelib.a
}

SOURCES += \
    ../app/controllers/queryrequestbuilder.cpp \
    ../app/controllers/querysessioncontroller.cpp \
    ../app/controllers/cdnsettingscontroller.cpp \
    ../app/services/upgradelauncher.cpp \
    ../app/platform/secret_store.cpp \
    ../app/platform/secretbackend.cpp \
    ../../lib/ntp/src/ntp.cpp \
    ../app/charts/barchart.cpp \
    ../app/charts/linechart.cpp \
    ../app/shell/appcontroller.cpp \
    ../app/services/notificationservice.cpp \
    ../app/services/qti18n.cpp \
    ../app/services/systemclock.cpp \
    ../app/services/theme.cpp \
    ../app/views/widgets/bedwidget.cpp \
    ../app/views/delegates/buttondelegate.cpp \
    ../app/views/widgets/customlabel.cpp \
    ../app/views/widgets/doublelistwidget.cpp \
    ../app/views/delegates/icondelegate.cpp \
    ../app/views/widgets/logdock.cpp \
    ../app/views/widgets/querypanel.cpp \
    ../app/presentation/querypresenter.cpp \
    ../app/presentation/analysismessages.cpp \
    ../app/presentation/grabcontroller.cpp \
    ../app/presentation/musiccontroller.cpp \
    ../app/views/widgets/selectionpanel.cpp \
    ../app/views/widgets/statusbarpanel.cpp \
    ../app/views/widgets/traintablewidget.cpp \
    ../app/views/traintablecolumn.cpp \
    ../app/presentation/traintablecontroller.cpp \
    ../app/flows/updateflow.cpp \
    ../app/flows/stopstationflow.cpp \
    ../app/flows/sessionflow.cpp \
    ../app/views/flowview.cpp \
    ../app/views/dialogs/logindialog.cpp \
    ../app/shell/mainwindow.cpp \
    ../app/state/first_query_rtt.cpp \
    ../app/state/selectionmodel.cpp \
    ../app/state/upgradestatemachine.cpp \
    ../app/views/dialogs/passengerdialog.cpp \
    ../app/views/dialogs/seatdialog.cpp \
    ../app/views/dialogs/seattypedialog.cpp \
    ../app/views/dialogs/selltimequerydialog.cpp \
    ../app/views/dialogs/frozentraindialog.cpp \
    ../app/views/dialogs/filterdialog.cpp \
    ../app/views/dialogs/settingdialog.cpp \
    ../app/views/dialogs/settings/settingspage.cpp \
    ../app/views/dialogs/settings/generalsettingspage.cpp \
    ../app/views/dialogs/settings/appearancesettingspage.cpp \
    ../app/views/dialogs/settings/grabsettingspage.cpp \
    ../app/views/dialogs/settings/candidatesettingspage.cpp \
    ../app/views/dialogs/settings/cdnsettingspage.cpp \
    ../app/views/dialogs/settings/notifysettingspage.cpp \
    ../app/views/dialogs/settings/wxnotifysettingspage.cpp \
    ../app/views/dialogs/settings/webhooknotifysettingspage.cpp \
    ../app/views/dialogs/settings/paysettingspage.cpp \
    ../app/platform/sysutil.cpp \
    ../app/views/dialogs/trainnodialog.cpp \
    ../app/services/upgrademanager.cpp \
    ../app/services/updaterollback.cpp \
    ../app/services/mailrequestregistry.cpp \
    ../app/views/widgets/completeredit.cpp \
    ../app/presentation/station_completion_index.cpp \
    ../app/presentation/station_hot_weights.cpp \
    ../app/presentation/station_usage_store.cpp \
    ../app/shell/mainwindow_parts.cpp \
    ../app/shell/networkfacade.cpp \
    ../app/shell/result_noticecenter.cpp \
    ../../lib/smtp/src/smtp.cpp \
    ../../lib/qt-notify/notify.cpp \
    ../../lib/qt-notify/notifymanager.cpp

HEADERS += \
    ../../include/app/controllers/queryrequestbuilder.h \
    ../../include/app/controllers/querysessioncontroller.h \
    ../../include/app/controllers/cdnsettingscontroller.h \
    ../../include/app/platform/secret_store.h \
    ../../include/app/platform/secretbackend.h \
    ../../include/app/shell/appcontroller.h \
    ../../include/app/shell/mainwindow_parts.h \
    ../../include/app/shell/networkfacade.h \
    ../../include/app/shell/result_noticecenter.h \
    ../../include/app/services/upgradelauncher.h \
    ../../include/app/services/notificationservice.h \
    ../../include/app/services/qti18n.h \
    ../../include/app/services/systemclock.h \
    ../../include/app/services/theme.h \
    ../../include/app/services/layout_metrics.h \
    ../../include/app/services/iupgradecontroller.h \
    ../../include/app/services/updaterollback.h \
    ../../include/app/services/mailrequestregistry.h \
    ../../include/app/views/widgets/bedwidget.h \
    ../../include/app/charts/barchart.h \
    ../../include/app/charts/linechart.h \
    ../../include/app/views/delegates/buttondelegate.h \
    ../../include/app/views/widgets/customlabel.h \
    ../../include/app/views/widgets/doublelistwidget.h \
    ../../include/app/views/delegates/icondelegate.h \
    ../../include/app/views/widgets/logdock.h \
    ../../include/app/views/widgets/querypanel.h \
    ../../include/app/presentation/querypresenter.h \
    ../../include/app/presentation/analysismessages.h \
    ../../include/app/presentation/grabcontroller.h \
    ../../include/app/presentation/musiccontroller.h \
    ../../include/app/views/widgets/selectionpanel.h \
    ../../include/app/views/widgets/statusbarpanel.h \
    ../../include/app/views/widgets/traintablewidget.h \
    ../../include/app/views/traintablecolumn.h \
    ../../include/app/presentation/traintablecontroller.h \
    ../../include/app/flows/flow_signals.h \
    ../../include/app/flows/updateflow.h \
    ../../include/app/flows/stopstationflow.h \
    ../../include/app/flows/sessionflow.h \
    ../../include/app/views/flowview.h \
    ../../include/app/views/dialogs/logindialog.h \
    ../../include/app/shell/mainwindow.h \
    ../../include/app/state/first_query_rtt.h \
    ../../include/app/state/selectionmodel.h \
    ../../include/app/state/upgradestatemachine.h \
    ../../include/app/state/selection_io.h \
    ../../include/app/views/dialogs/passengerdialog.h \
    ../../include/app/views/dialogs/seatdialog.h \
    ../../include/app/views/dialogs/seattypedialog.h \
    ../../include/app/views/dialogs/selltimequerydialog.h \
    ../../include/app/views/dialogs/frozentraindialog.h \
    ../../include/app/views/dialogs/filterdialog.h \
    ../../include/app/views/dialogs/settingdialog.h \
    ../../include/app/views/dialogs/settings/settingspage.h \
    ../../include/app/views/dialogs/settings/generalsettingspage.h \
    ../../include/app/views/dialogs/settings/appearancesettingspage.h \
    ../../include/app/views/dialogs/settings/grabsettingspage.h \
    ../../include/app/views/dialogs/settings/candidatesettingspage.h \
    ../../include/app/views/dialogs/settings/cdnsettingspage.h \
    ../../include/app/views/dialogs/settings/notifysettingspage.h \
    ../../include/app/views/dialogs/settings/wxnotifysettingspage.h \
    ../../include/app/views/dialogs/settings/webhooknotifysettingspage.h \
    ../../include/app/views/dialogs/settings/paysettingspage.h \
    ../../include/app/platform/sysutil.h \
    ../../include/app/views/dialogs/trainnodialog.h \
    ../../include/app/services/upgrademanager.h \
    ../../include/app/views/widgets/completeredit.h \
    ../../include/app/presentation/station_completion_index.h \
    ../../include/app/presentation/station_hot_weights.h \
    ../../include/app/presentation/station_usage_store.h \
    ../../include/version.h \
    ../../lib/base64/include/base64.h \
    ../../lib/ntp/include/ntp.h \
    ../../lib/smtp/include/smtp.h \
    ../../lib/sm4/include/sm4.h \
    ../../lib/qt-notify/notify.h \
    ../../lib/qt-notify/notifymanager.h

FORMS += \

include(../../common.pri)

win32: LIBS += -lws2_32 -lcrypt32
macx: LIBS += -framework Security -framework CoreFoundation
