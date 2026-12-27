# Desktop client: all app-layer code (UI, order flow implementations and the
# bundled helper libraries). Links against netlib, which in turn links corelib.
QT += core gui network multimedia charts xml concurrent
greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

TEMPLATE = app
TARGET = yuny
CONFIG += c++17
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
    controllers/queryrequestbuilder.cpp \
    controllers/querysessioncontroller.cpp \
    controllers/cdnsettingscontroller.cpp \
    services/upgradelauncher.cpp \
    platform/secret_store.cpp \
    platform/secretbackend.cpp \
    ../../lib/ntp/src/ntp.cpp \
    charts/barchart.cpp \
    charts/linechart.cpp \
    shell/appcontroller.cpp \
    services/notificationservice.cpp \
    services/qti18n.cpp \
    services/systemclock.cpp \
    services/theme.cpp \
    views/widgets/bedwidget.cpp \
    views/delegates/buttondelegate.cpp \
    views/widgets/customlabel.cpp \
    views/widgets/doublelistwidget.cpp \
    views/delegates/icondelegate.cpp \
    views/widgets/logdock.cpp \
    views/widgets/querypanel.cpp \
    presentation/querypresenter.cpp \
    presentation/analysismessages.cpp \
    presentation/grabcontroller.cpp \
    presentation/musiccontroller.cpp \
    views/widgets/selectionpanel.cpp \
    views/widgets/statusbarpanel.cpp \
    views/widgets/traintablewidget.cpp \
    views/traintablecolumn.cpp \
    presentation/traintablecontroller.cpp \
    flows/updateflow.cpp \
    flows/stopstationflow.cpp \
    flows/sessionflow.cpp \
    views/flowview.cpp \
    views/dialogs/logindialog.cpp \
    main.cpp \
    shell/mainwindow.cpp \
    shell/appruntime.cpp \
    shell/cdnfacade.cpp \
    state/selectionmodel.cpp \
    state/upgradestatemachine.cpp \
    views/dialogs/passengerdialog.cpp \
    views/dialogs/seatdialog.cpp \
    views/dialogs/seattypedialog.cpp \
    views/dialogs/selltimequerydialog.cpp \
    views/dialogs/frozentraindialog.cpp \
    views/dialogs/settingdialog.cpp \
    views/dialogs/settings/settingspage.cpp \
    views/dialogs/settings/generalsettingspage.cpp \
    views/dialogs/settings/grabsettingspage.cpp \
    views/dialogs/settings/candidatesettingspage.cpp \
    views/dialogs/settings/cdnsettingspage.cpp \
    views/dialogs/settings/notifysettingspage.cpp \
    views/dialogs/settings/wxnotifysettingspage.cpp \
    views/dialogs/settings/paysettingspage.cpp \
    platform/sysutil.cpp \
    views/dialogs/trainnodialog.cpp \
    services/upgrademanager.cpp \
    services/updaterollback.cpp \
    services/mailrequestregistry.cpp \
    views/widgets/completeredit.cpp \
    presentation/station_completion_index.cpp \
    presentation/station_hot_weights.cpp \
    presentation/station_usage_store.cpp \
    shell/mainwindow_parts.cpp \
    ../../lib/smtp/src/smtp.cpp \

HEADERS += \
    ../../include/app/controllers/queryrequestbuilder.h \
    ../../include/app/controllers/querysessioncontroller.h \
    ../../include/app/controllers/cdnsettingscontroller.h \
    ../../include/app/platform/secret_store.h \
    ../../include/app/platform/secretbackend.h \
    ../../include/app/shell/appcontroller.h \
    ../../include/app/shell/mainwindow_parts.h \
    ../../include/app/services/upgradelauncher.h \
    ../../include/app/services/notificationservice.h \
    ../../include/app/services/qti18n.h \
    ../../include/app/services/systemclock.h \
    ../../include/app/services/theme.h \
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
    ../../include/app/shell/appruntime.h \
    ../../include/app/shell/cdnfacade.h \
    ../../include/app/state/selectionmodel.h \
    ../../include/app/state/upgradestatemachine.h \
    ../../include/app/state/selection_io.h \
    ../../include/app/views/dialogs/passengerdialog.h \
    ../../include/app/views/dialogs/seatdialog.h \
    ../../include/app/views/dialogs/seattypedialog.h \
    ../../include/app/views/dialogs/selltimequerydialog.h \
    ../../include/app/views/dialogs/frozentraindialog.h \
    ../../include/app/views/dialogs/settingdialog.h \
    ../../include/app/views/dialogs/settings/settingspage.h \
    ../../include/app/views/dialogs/settings/generalsettingspage.h \
    ../../include/app/views/dialogs/settings/grabsettingspage.h \
    ../../include/app/views/dialogs/settings/candidatesettingspage.h \
    ../../include/app/views/dialogs/settings/cdnsettingspage.h \
    ../../include/app/views/dialogs/settings/notifysettingspage.h \
    ../../include/app/views/dialogs/settings/wxnotifysettingspage.h \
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
    ../../lib/sm4/include/sm4.h

FORMS += \
    ../../resources/ui/mainwindow.ui

RESOURCES += \
    ../../resources/resources.qrc

DISTFILES += \
    ../../LICENSE \
    ../../README.md \
    ../../resources/qss/main.qss

RC_ICONS = ../../resources/images/ticket.ico

win32 {
    # lib/ntp and lib/dns use htonl/ntohl; MinGW needs winsock linked explicitly.
    LIBS += -lws2_32
}

unix:!macx {
    qml_debug {
        QMAKE_CXXFLAGS += -fsanitize=address -fno-omit-frame-pointer -fsanitize-recover=address
        LIBS += -lasan
    }
}

include(../../lib/qt-notify/qtnotify.pri)

include(../../common.pri)

# SecretStore 用 DPAPI 保护本地密码/授权码（Windows 上需要 crypt32）
win32: LIBS += -lcrypt32

# macOS 钥匙串后端改用原生 SecItem API（R2-P0-02），需链接 Security/CoreFoundation。
macx: LIBS += -framework Security -framework CoreFoundation
