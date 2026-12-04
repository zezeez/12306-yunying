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
    transport/httptransport.cpp \
    transport/limitedfilewriter.cpp \
    transport/referer_policy.cpp \
    transport/rtt_tracker.cpp \
    transport/redirect_replayer.cpp \
    transport/reply_classifier.cpp \
    common/netmetrics.cpp \
    transport/networkexecutor.cpp \
    networkstack.cpp \
    transport/tempfileregistry.cpp \
    support/supportclient_update.cpp \
    support/supportclient_misc.cpp \
    transport/networkadapter.cpp \
    transport/cookieapi.cpp \
    query/midstation.cpp \
    login/loginclient.cpp \
    pay/payclient.cpp \
    query/queryticket.cpp \
    orderflow/flowcontroller.cpp \
    orderflow/orderflowcontroller.cpp \
    orderflow/orderflowcontroller_requests.cpp \
    orderflow/orderflowcontroller_replies.cpp \
    orderflow/candidateflowcontroller.cpp \
    orderflow/candidateflowcontroller_requests.cpp \
    orderflow/candidateflowcontroller_replies.cpp \
    orderflow/orderflowimpl.cpp

HEADERS += \
    ../../include/net/transport/httptransport.h \
    ../../include/net/transport/limitedfilewriter.h \
    ../../include/net/transport/http_request.h \
    ../../include/net/transport/referer_policy.h \
    ../../include/net/transport/rtt_tracker.h \
    ../../include/net/transport/redirect_replayer.h \
    ../../include/net/transport/reply_classifier.h \
    ../../include/net/common/querytype.h \
    ../../include/net/common/endpoints.h \
    ../../include/net/common/useragent.h \
    ../../include/net/common/nettypes.h \
    ../../include/net/common/netmetrics.h \
    ../../include/net/common/presentationmessages.h \
    ../../include/net/transport/networkexecutor.h \
    ../../include/net/networkstack.h \
    ../../include/net/common/protocolclient.h \
    ../../include/net/query/queryprotocolstate.h \
    ../../include/net/transport/tempfileregistry.h \
    ../../include/net/login/loginclient.h \
    ../../include/net/pay/payclient.h \
    ../../include/net/contracts/isupportservice.h \
    ../../include/net/contracts/iloginservice.h \
    ../../include/net/contracts/iqueryservice.h \
    ../../include/net/contracts/ipayservice.h \
    ../../include/net/support/supportclient.h \
    ../../include/net/transport/networkadapter.h \
    ../../include/net/transport/cookieapi.h \
    ../../include/net/query/midstation.h \
    ../../include/net/query/queryticket.h \
    ../../include/net/contracts/iorderflowservice.h \
    ../../include/net/orderflow/flowcontroller.h \
    ../../include/net/orderflow/orderflowcontroller.h \
    ../../include/net/orderflow/candidateflowcontroller.h \
    ../../include/net/orderflow/orderflowimpl.h

include(../../common.pri)
