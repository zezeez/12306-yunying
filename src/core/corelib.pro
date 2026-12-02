# corelib: pure logic library (domain, protocol parsing, order state machine,
# train selection). No UI, no network singletons, no app-layer headers.
# scripts/check_layers.py enforces that boundary.
QT += core

TEMPLATE = lib
CONFIG += staticlib c++17
CONFIG -= app_bundle

# Single-config builds (Linux/macOS and official Qt mkspecs) do not split
# debug/release automatically, so put the library under $(OUT_PWD)/debug|release
# to match the core/debug|release lookup paths used by netlib/app/tests.
# Windows debug_and_release keeps qmake's own layout.
!contains(CONFIG, debug_and_release) {
    CONFIG(debug, debug|release): DESTDIR = $$OUT_PWD/debug
    else: DESTDIR = $$OUT_PWD/release
}

TARGET = corelib
DEFINES += QT_DEPRECATED_WARNINGS

INCLUDEPATH += $$PWD/../../include $$PWD/../..

SOURCES += \
    log/log_bus.cpp \
    orderflow/orderflow.cpp \
    orderflow/flow_strategy.cpp \
    net/request_params.cpp \
    net/http_reply.cpp \
    domain/train_description.cpp \
    domain/station_directory.cpp \
    data/secret_codec.cpp \
    domain/email_address.cpp \
    domain/seat_type_catalog.cpp \
    domain/train_type_filter.cpp \
    analysis/analysis.cpp \
    analysis/train_row.cpp \
    protocol/traininfoparser.cpp \
    protocol/ticketqueryresult.cpp \
    data/candidate_end_minutes.cpp \
    data/config_schema.cpp \
    data/config_store.cpp \
    data/config_bindings.cpp \
    data/appconfig.cpp \
    data/configdata.cpp \
    data/data_paths.cpp \
    data/sessiondata.cpp \
    data/loginconf.cpp \
    domain/frozentrain.cpp

HEADERS += \
    ../../include/core/log/log_bus.h \
    ../../include/core/orderflow/orderflow.h \
    ../../include/core/orderflow/flow_context.h \
    ../../include/core/orderflow/candidate_reply.h \
    ../../include/core/orderflow/flow_epoch.h \
    ../../include/core/orderflow/flow_strategy.h \
    ../../include/core/orderflow/submit_command.h \
    ../../include/core/domain/train_fields.h \
    ../../include/core/domain/train_prefix.h \
    ../../include/core/domain/train_description.h \
    ../../include/core/domain/station_directory.h \
    ../../include/core/domain/literals.h \
    ../../include/core/domain/data_types.h \
    ../../include/core/domain/submit_draft.h \
    ../../include/core/analysis/selection_context.h \
    ../../include/core/domain/grabselection.h \
    ../../include/core/net/request_params.h \
    ../../include/core/net/http_reply.h \
    ../../include/core/domain/passenger.h \
    ../../include/core/analysis/analysis.h \
    ../../include/core/analysis/train_row.h \
    ../../include/core/protocol/traininfoparser.h \
    ../../include/core/data/secret_codec.h \
    ../../include/core/domain/email_address.h \
    ../../include/core/domain/seat_type_catalog.h \
    ../../include/core/domain/train_type_filter.h \
    ../../include/core/protocol/train_row_fields.h \
    ../../include/core/protocol/ticketqueryresult.h \
    ../../include/core/protocol/stationcodemap.h \
    ../../include/core/data/appconfig.h \
    ../../include/core/data/config_keys.h \
    ../../include/core/data/candidate_end_minutes.h \
    ../../include/core/data/config_schema.h \
    ../../include/core/data/config_store.h \
    ../../include/core/data/configdata.h \
    ../../include/core/data/config_bindings.h \
    ../../include/core/data/sessiondata.h \
    ../../include/core/data/loginconf.h \
    ../../include/core/domain/frozentrain.h

include(../../common.pri)
