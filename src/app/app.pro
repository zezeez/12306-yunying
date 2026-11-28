# Desktop client: all app-layer code (UI, network, order flow implementations
# and the bundled helper libraries). Links against corelib.
QT += core gui network multimedia charts xml
greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

TEMPLATE = app
TARGET = yuny
CONFIG += c++11
DEFINES += QT_DEPRECATED_WARNINGS
#DEFINES += HAS_CDN

INCLUDEPATH += $$PWD/../../include $$PWD/../..

CONFIG(debug, debug|release) {
    CORE_LIBDIR = $$OUT_PWD/../core/debug
} else {
    CORE_LIBDIR = $$OUT_PWD/../core/release
}
win32-msvc* {
    LIBS += $$CORE_LIBDIR/corelib.lib
    PRE_TARGETDEPS += $$CORE_LIBDIR/corelib.lib
} else {
    LIBS += -L$$CORE_LIBDIR -lcorelib
    PRE_TARGETDEPS += $$CORE_LIBDIR/libcorelib.a
}

SOURCES += \
    orderflow/impl/orderflowimpl.cpp \
    login/login.cpp \
    pay/paymethod.cpp \
    query/queryticket.cpp \
    data/configdata.cpp \
    data/data_paths.cpp \
    data/sessiondata.cpp \
    data/cookieapi.cpp \
    ../net/networkAdapter.cpp \
    ../nethelper_cdn.cpp \
    ../nethelper_update.cpp \
    ../../lib/base64/src/base64.cpp \
    ../../lib/dns/src/buffer.cpp \
    ../../lib/dns/src/message.cpp \
    ../../lib/dns/src/qs.cpp \
    ../../lib/dns/src/rr.cpp \
    ../../lib/ntp/src/ntp.cpp \
    ../bedwidget.cpp \
    ../cdn.cpp \
    ../chart/barchart.cpp \
    ../chart/linechart.cpp \
    ui/widget/customlabel.cpp \
    ui/widget/doublelistwidget.cpp \
    ../frozentrain.cpp \
    ../loginconf.cpp \
    ui/dialog/logindialog.cpp \
    ../main.cpp \
    ui/mainwindow.cpp \
    ../midstation.cpp \
    ui/dialog/passengerdialog.cpp \
    ui/dialog/seatdialog.cpp \
    ui/dialog/seattypedialog.cpp \
    ui/dialog/selltimequerydialog.cpp \
    ../serverip.cpp \
    ui/dialog/settingdialog.cpp \
    ../sysutil.cpp \
    ui/dialog/trainnodialog.cpp \
    ../upgrademanager.cpp \
    ../nethelper.cpp \
    ui/widget/completeredit.cpp \
    ../../lib/smtp/src/smtp.cpp \
    ../../lib/sm4/src/sm4.cpp

HEADERS += \
    ../../include/app/data/appconfig.h \
    ../../include/app/data/appdata.h \
    ../../include/app/data/configdata.h \
    ../../include/app/data/data_types.h \
    ../../include/app/data/sessiondata.h \
    ../../include/app/orderflow/impl/orderflowimpl.h \
    ../../include/app/query/queryticket.h \
    ../../include/net/networkadapter.h \
    ../../include/12306.h \
    ../../include/bedwidget.h \
    ../../include/cdn.h \
    ../../include/chart/barchart.h \
    ../../include/chart/linechart.h \
    ../../include/cookieapi.h \
    ../../include/customlabel.h \
    ../../include/doublelistwidget.h \
    ../../include/frozentrain.h \
    ../../include/icondelegate.h \
    ../../include/loginconf.h \
    ../../include/logindialog.h \
    ../../include/mainwindow.h \
    ../../include/midstation.h \
    ../../include/nethelper.h \
    ../../include/passengerdialog.h \
    ../../include/seatdialog.h \
    ../../include/seattypedialog.h \
    ../../include/selltimequerydialog.h \
    ../../include/serverip.h \
    ../../include/settingdialog.h \
    ../../include/sysutil.h \
    ../../include/trainnodialog.h \
    ../../include/upgrademanager.h \
    ../../include/completeedit.h \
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
