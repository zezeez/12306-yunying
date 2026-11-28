#-------------------------------------------------
#
# Project created by QtCreator 2019-02-14T23:09:40
#
#-------------------------------------------------

QT       += core gui network multimedia charts xml

greaterThan(QT_MAJOR_VERSION, 4): QT += widgets

TARGET = yuny
TEMPLATE = app

# The following define makes your compiler emit warnings if you use
# any feature of Qt which has been marked as deprecated (the exact warnings
# depend on your compiler). Please consult the documentation of the
# deprecated API in order to know how to port your code away from it.
DEFINES += QT_DEPRECATED_WARNINGS
#DEFINES += HAS_CDN #不支持注释掉

# You can also make your code fail to compile if you use deprecated APIs.
# In order to do so, uncomment the following line.
# You can also select to disable deprecated APIs only up to a certain version of Qt.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

CONFIG += c++11

INCLUDEPATH += include
# DEPENDPATH = .

SOURCES += \
    src/core/orderflow/orderflow.cpp \
    src/app/orderflow/impl/orderflowimpl.cpp \
    src/app/login/login.cpp \
    src/app/pay/paymethod.cpp \
    src/app/query/queryticket.cpp \
    src/app/data/configdata.cpp \
    src/app/data/data_paths.cpp \
    src/app/data/sessiondata.cpp \
    src/net/networkAdapter.cpp \
    src/core/net/request_params.cpp \
    src/core/domain/train_description.cpp \
    src/nethelper_cdn.cpp \
    src/nethelper_update.cpp \
    lib/base64/src/base64.cpp \
    lib/dns/src/buffer.cpp \
    lib/dns/src/message.cpp \
    lib/dns/src/qs.cpp \
    lib/dns/src/rr.cpp \
    lib/ntp/src/ntp.cpp \
    src/core/analysis/analysis.cpp \
    src/bedwidget.cpp \
    src/cdn.cpp \
    src/chart/barchart.cpp \
    src/chart/linechart.cpp \
    src/app/ui/widget/customlabel.cpp \
    src/app/ui/widget/doublelistwidget.cpp \
    src/frozentrain.cpp \
    src/loginconf.cpp \
    src/app/ui/dialog/logindialog.cpp \
        src/main.cpp \
        src/app/ui/mainwindow.cpp \
    src/midstation.cpp \
    src/app/ui/dialog/passengerdialog.cpp \
    src/app/ui/dialog/seatdialog.cpp \
    src/app/ui/dialog/seattypedialog.cpp \
    src/app/ui/dialog/selltimequerydialog.cpp \
    src/serverip.cpp \
    src/app/ui/dialog/settingdialog.cpp \
    src/sysutil.cpp \
    src/core/protocol/traininfoparser.cpp \
    src/app/ui/dialog/trainnodialog.cpp \
    src/upgrademanager.cpp \
    src/nethelper.cpp \
    src/app/ui/widget/completeredit.cpp \
    lib/smtp/src/smtp.cpp \
    lib/sm4/src/sm4.cpp

HEADERS += \
    include/core/orderflow/orderflow.h \
    include/core/domain/train_fields.h \
    include/core/domain/train_description.h \
    include/core/domain/literals.h \
    include/app/data/appconfig.h \
    include/app/data/appdata.h \
    include/app/data/configdata.h \
    include/app/data/data_types.h \
    include/core/domain/data_types.h \
    include/core/domain/seat_codes.h \
    include/core/analysis/selection_context.h \
    include/app/data/sessiondata.h \
    include/app/orderflow/impl/orderflowimpl.h \
    include/app/query/queryticket.h \
    include/net/networkadapter.h \
    include/core/domain/grabselection.h \
    include/core/net/request_params.h \
    include/core/domain/passenger.h \
    include/12306.h \
    include/core/analysis/analysis.h \
    include/bedwidget.h \
    include/cdn.h \
    include/chart/barchart.h \
    include/chart/linechart.h \
    include/cookieapi.h \
    include/customlabel.h \
    include/doublelistwidget.h \
    include/frozentrain.h \
    include/icondelegate.h \
    include/loginconf.h \
    include/logindialog.h \
        include/mainwindow.h \
    include/midstation.h \
    include/nethelper.h \
    include/passengerdialog.h \
    include/seatdialog.h \
    include/seattypedialog.h \
    include/selltimequerydialog.h \
    include/serverip.h \
    include/settingdialog.h \
    include/sysutil.h \
    include/trainnodialog.h \
    include/core/protocol/traininfoparser.h \
    include/upgrademanager.h \
    include/completeedit.h \
    include/version.h \
    lib/base64/include/base64.h \
    lib/dns/include/buffer.h \
    lib/dns/include/dns.h \
    lib/dns/include/exception.h \
    lib/dns/include/message.h \
    lib/dns/include/qs.h \
    lib/dns/include/rr.h \
    lib/ntp/include/ntp.h \
    lib/smtp/include/smtp.h \
    lib/sm4/include/sm4.h

FORMS += \
        mainwindow.ui

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target

RESOURCES += \
    resource.qrc

DISTFILES += \
    LICENSE \
    README.md \
    main.qss

RC_ICONS = images/ticket.ico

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

include(lib/qt-notify/qtnotify.pri)


