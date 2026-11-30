# Desktop client: all app-layer code (UI, order flow implementations and the
# bundled helper libraries). Links against netlib, which in turn links corelib.
QT += core gui network multimedia charts xml
greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

TEMPLATE = app
TARGET = yuny
CONFIG += c++17
DEFINES += QT_DEPRECATED_WARNINGS
#DEFINES += HAS_CDN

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
    ../../lib/base64/src/base64.cpp \
    ../../lib/dns/src/buffer.cpp \
    ../../lib/dns/src/message.cpp \
    ../../lib/dns/src/qs.cpp \
    ../../lib/dns/src/rr.cpp \
    ../../lib/ntp/src/ntp.cpp \
    ../chart/barchart.cpp \
    ../chart/linechart.cpp \
    ui/widget/bedwidget.cpp \
    ui/widget/buttondelegate.cpp \
    ui/widget/customlabel.cpp \
    ui/widget/doublelistwidget.cpp \
    ui/widget/icondelegate.cpp \
    ui/widget/logdock.cpp \
    ui/widget/querypanel.cpp \
    ui/widget/querypresenter.cpp \
    ui/widget/grabcontroller.cpp \
    ui/widget/musiccontroller.cpp \
    ui/widget/selectionpanel.cpp \
    ui/widget/statusbarpanel.cpp \
    ui/widget/traintablewidget.cpp \
    ui/widget/traintablecontroller.cpp \
    ui/widget/updateflow.cpp \
    ui/widget/stopstationflow.cpp \
    ui/widget/sessionflow.cpp \
    ui/dialog/logindialog.cpp \
    ui/main.cpp \
    ui/mainwindow.cpp \
    ui/selectionmodel.cpp \
    ui/dialog/passengerdialog.cpp \
    ui/dialog/seatdialog.cpp \
    ui/dialog/seattypedialog.cpp \
    ui/dialog/selltimequerydialog.cpp \
    serverip.cpp \
    ui/dialog/settingdialog.cpp \
    ui/sysutil.cpp \
    ui/dialog/trainnodialog.cpp \
    upgrademanager.cpp \
    ui/widget/completeredit.cpp \
    ../../lib/smtp/src/smtp.cpp \
    ../../lib/sm4/src/sm4.cpp

HEADERS += \
    ../../include/12306.h \
    ../../include/app/ui/widget/bedwidget.h \
    ../../include/chart/barchart.h \
    ../../include/chart/linechart.h \
    ../../include/app/ui/widget/buttondelegate.h \
    ../../include/app/ui/widget/customlabel.h \
    ../../include/app/ui/widget/doublelistwidget.h \
    ../../include/app/ui/widget/icondelegate.h \
    ../../include/app/ui/widget/logdock.h \
    ../../include/app/ui/widget/querypanel.h \
    ../../include/app/ui/widget/querypresenter.h \
    ../../include/app/ui/widget/grabcontroller.h \
    ../../include/app/ui/widget/musiccontroller.h \
    ../../include/app/ui/widget/selectionpanel.h \
    ../../include/app/ui/widget/statusbarpanel.h \
    ../../include/app/ui/widget/traintablewidget.h \
    ../../include/app/ui/widget/traintablecontroller.h \
    ../../include/app/ui/widget/updateflow.h \
    ../../include/app/ui/widget/stopstationflow.h \
    ../../include/app/ui/widget/sessionflow.h \
    ../../include/app/ui/dialog/logindialog.h \
    ../../include/app/ui/mainwindow.h \
    ../../include/app/ui/selectionmodel.h \
    ../../include/app/ui/dialog/passengerdialog.h \
    ../../include/app/ui/dialog/seatdialog.h \
    ../../include/app/ui/dialog/seattypedialog.h \
    ../../include/app/ui/dialog/selltimequerydialog.h \
    ../../include/app/serverip.h \
    ../../include/app/ui/dialog/settingdialog.h \
    ../../include/app/ui/sysutil.h \
    ../../include/app/ui/dialog/trainnodialog.h \
    ../../include/app/upgrademanager.h \
    ../../include/app/ui/widget/completeedit.h \
    ../../include/version.h \
    ../../lib/base64/include/base64.h \
    ../../lib/dns/include/buffer.h \
    ../../lib/dns/include/dns.h \
    ../../lib/dns/include/exception.h \
    ../../lib/dns/include/message.h \
    ../../lib/dns/include/qs.h \
    ../../lib/dns/include/rr.h \
    ../../lib/ntp/include/ntp.h \
    ../../lib/smtp/include/smtp.h \
    ../../lib/sm4/include/sm4.h

FORMS += \
    ../../mainwindow.ui

RESOURCES += \
    ../../resource.qrc

DISTFILES += \
    ../../LICENSE \
    ../../README.md \
    ../../main.qss

RC_ICONS = ../../images/ticket.ico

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
