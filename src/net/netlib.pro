# transport + protocol layer: HTTP plumbing, cookies, 12306 request/response
# handling. Depends on corelib only; nothing in here may touch UI classes.
QT += core network xml

TEMPLATE = lib
CONFIG += staticlib c++17

# Single-config builds (Linux/macOS and official Qt mkspecs) do not split
# debug/release automatically, so put the library under $(OUT_PWD)/debug|release
# to match the core/debug|release lookup paths used by netlib/app/tests.
# Windows debug_and_release keeps qmake's own layout.
!contains(CONFIG, debug_and_release) {
    CONFIG(debug, debug|release): DESTDIR = $$OUT_PWD/debug
    else: DESTDIR = $$OUT_PWD/release
}
TARGET = netlib
DEFINES += QT_DEPRECATED_WARNINGS

INCLUDEPATH += $$PWD/../../include $$PWD/../.. \
               $$PWD/../../lib/base64/include $$PWD/../../lib/sm4/include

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
    ../../lib/base64/src/base64.cpp \
    ../../lib/sm4/src/sm4.cpp \
    httptransport.cpp \
    netmetrics.cpp \
    networkexecutor.cpp \
    networkstack.cpp \
    tempfileregistry.cpp \
    supportclient_update.cpp \
    supportclient_misc.cpp \
    networkadapter.cpp \
    cookieapi.cpp \
    midstation.cpp \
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
    ../../include/net/netmetrics.h \
    ../../include/net/networkexecutor.h \
    ../../include/net/networkstack.h \
    ../../include/net/protocolclient.h \
    ../../include/net/queryprotocolstate.h \
    ../../include/net/tempfileregistry.h \
    ../../include/net/loginclient.h \
    ../../include/net/payclient.h \
    ../../include/net/isupportservice.h \
    ../../include/net/iloginservice.h \
    ../../include/net/iqueryservice.h \
    ../../include/net/ipayservice.h \
    ../../include/net/supportclient.h \
    ../../include/net/networkadapter.h \
    ../../include/net/cookieapi.h \
    ../../include/net/midstation.h \
    ../../include/net/query/queryticket.h \
    ../../include/net/orderflow/iorderflowservice.h \
    ../../include/net/orderflow/orderflowimpl.h

include(../../common.pri)
