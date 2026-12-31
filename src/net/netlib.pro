# transport + protocol layer: HTTP plumbing, cookies, 12306 request/response
# handling. Depends on corelib only; nothing in here may touch UI classes.
QT += core network xml concurrent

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
    transport/httptransport.cpp \
    transport/limitedfilewriter.cpp \
    transport/referer_policy.cpp \
    transport/rtt_tracker.cpp \
    transport/redirect_replayer.cpp \
    transport/reply_classifier.cpp \
    common/netmetrics.cpp \
    transport/networkexecutor.cpp \
    transport/request_handle.cpp \
    networkstack.cpp \
    net_meta_types.cpp \
    transport/tempfileregistry.cpp \
    support/supportclient_update.cpp \
    support/supportclient_misc.cpp \
    transport/networkadapter.cpp \
    transport/cookieapi.cpp \
    cdn/cdnproxy.cpp \
    cdn/connectproxy.cpp \
    cdn/cdnprobe.cpp \
    cdn/dns_a.cpp \
    cdn/iplocation.cpp \
    cdn/configcoordinator.cpp \
    query/midstation.cpp \
    login/loginclient.cpp \
    pay/payclient.cpp \
    stun/stunclient.cpp \
    query/queryticket.cpp \
    query/frozentrainservice.cpp \
    query/stationdirectoryservice.cpp \
    query/saletimeservice.cpp \
    query/passengerservice.cpp \
    query/queryoutcomecoordinator.cpp \
    orderflow/flowcontroller.cpp \
    orderflow/qt_flow_timer.cpp \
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
    ../../include/net/common/processlatency.h \
    ../../include/net/transport/networkexecutor.h \
    ../../include/net/transport/request_handle.h \
    ../../include/net/networkstack.h \
    ../../include/net/net_meta_types.h \
    ../../include/net/common/protocolclient.h \
    ../../include/net/query/queryprotocolstate.h \
    ../../include/net/transport/tempfileregistry.h \
    ../../include/net/login/loginclient.h \
    ../../include/net/pay/payclient.h \
    ../../include/net/stun/stunprotocol.h \
    ../../include/net/stun/stunclient.h \
    ../../include/net/stun/stunservers.h \
    ../../include/net/contracts/isupportservice.h \
    ../../include/net/contracts/iloginservice.h \
    ../../include/net/contracts/iqueryservice.h \
    ../../include/net/contracts/ifrozentrainservice.h \
    ../../include/net/query/frozentrainservice.h \
    ../../include/net/contracts/istationdirectoryservice.h \
    ../../include/net/query/stationdirectoryservice.h \
    ../../include/net/contracts/isaletimeservice.h \
    ../../include/net/query/saletimeservice.h \
    ../../include/net/contracts/ipassengerservice.h \
    ../../include/net/query/passengerservice.h \
    ../../include/net/contracts/ipayservice.h \
    ../../include/net/contracts/icdnoperations.h \
    ../../include/net/contracts/cdn_dns_regions.h \
    ../../include/net/support/supportclient.h \
    ../../include/net/transport/networkadapter.h \
    ../../include/net/transport/cookieapi.h \
    ../../include/net/cdn/cdnproxy.h \
    ../../include/net/cdn/connectproxy.h \
    ../../include/net/cdn/cdnprobe.h \
    ../../include/net/cdn/dns_a.h \
    ../../include/net/cdn/iplocation.h \
    ../../include/net/cdn/configcoordinator.h \
    ../../include/net/query/midstation.h \
    ../../include/net/query/queryticket.h \
    ../../include/net/query/queryoutcomecoordinator.h \
    ../../include/net/contracts/iorderflowservice.h \
    ../../include/net/orderflow/flowcontroller.h \
    ../../include/net/orderflow/qt_flow_timer.h \
    ../../include/net/orderflow/orderflowcontroller.h \
    ../../include/net/orderflow/candidateflowcontroller.h \
    ../../include/net/orderflow/orderflowimpl.h

include(../../common.pri)
