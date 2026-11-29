# transport + protocol layer: HTTP plumbing, cookies, 12306 request/response
# handling. Depends on corelib only; nothing in here may touch UI classes.
QT += core network xml

TEMPLATE = lib
CONFIG += staticlib c++17
TARGET = netlib
DEFINES += QT_DEPRECATED_WARNINGS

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
    httptransport.cpp \
    netevents.cpp \
    nethelper.cpp \
    supportclient_update.cpp \
    supportclient_cdn.cpp \
    supportclient_misc.cpp \
    networkAdapter.cpp \
    cookieapi.cpp \
    midstation.cpp \
    cdn.cpp \
    loginclient.cpp \
    payclient.cpp \
    query/queryticket.cpp \
    orderflow/orderflowimpl.cpp \
    orderflow/orderflow_requests.cpp \
    orderflow/orderflow_replies.cpp \
    orderflow/orderflow_notify.cpp

HEADERS += \
    ../../include/net/httptransport.h \
    ../../include/net/querytype.h \
    ../../include/net/nettypes.h \
    ../../include/net/netevents.h \
    ../../include/net/nethelper.h \
    ../../include/net/loginclient.h \
    ../../include/net/payclient.h \
    ../../include/net/supportclient.h \
    ../../include/net/networkadapter.h \
    ../../include/net/cookieapi.h \
    ../../include/net/midstation.h \
    ../../include/net/cdn.h \
    ../../include/net/query/queryticket.h \
    ../../include/net/orderflow/orderflowimpl.h

include(../../common.pri)
