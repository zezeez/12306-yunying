# corelib: pure logic library (domain, protocol parsing, order state machine,
# train selection). No UI, no network singletons, no app-layer headers.
# scripts/check_layers.py enforces that boundary.
QT += core

TEMPLATE = lib
CONFIG += staticlib c++17
CONFIG -= app_bundle

# 单配置构建（Linux/macOS 及 Qt 官方 mkspec）不会自动分出 debug/release
# 子目录，所以这里显式把库放进 $(OUT_PWD)/debug|release，与 netlib/app/tests
# 里 $(OUT_PWD)/../core/debug|release 的查找路径一致。Windows 的
# debug_and_release 由 qmake 自己分目录，保持原样。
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
    net/request_params.cpp \
    domain/train_description.cpp \
    domain/station_directory.cpp \
    analysis/analysis.cpp \
    analysis/train_row.cpp \
    protocol/traininfoparser.cpp \
    data/candidate_end_minutes.cpp \
    data/config_schema.cpp \
    data/config_store.cpp \
    data/configdata.cpp \
    data/data_paths.cpp \
    data/sessiondata.cpp \
    data/loginconf.cpp \
    domain/frozentrain.cpp

HEADERS += \
    ../../include/core/log/log_bus.h \
    ../../include/core/orderflow/orderflow.h \
    ../../include/core/orderflow/flow_context.h \
    ../../include/core/domain/train_fields.h \
    ../../include/core/domain/train_prefix.h \
    ../../include/core/domain/train_description.h \
    ../../include/core/domain/station_directory.h \
    ../../include/core/domain/literals.h \
    ../../include/core/domain/data_types.h \
    ../../include/core/domain/submit_draft.h \
    ../../include/core/domain/seat_codes.h \
    ../../include/core/analysis/selection_context.h \
    ../../include/core/domain/grabselection.h \
    ../../include/core/net/request_params.h \
    ../../include/core/domain/passenger.h \
    ../../include/core/analysis/analysis.h \
    ../../include/core/analysis/train_row.h \
    ../../include/core/protocol/traininfoparser.h \
    ../../include/core/data/appconfig.h \
    ../../include/core/data/appdata.h \
    ../../include/core/data/config_keys.h \
    ../../include/core/data/candidate_end_minutes.h \
    ../../include/core/data/config_schema.h \
    ../../include/core/data/config_store.h \
    ../../include/core/data/configdata.h \
    ../../include/core/data/sessiondata.h \
    ../../include/core/data/loginconf.h \
    ../../include/core/domain/frozentrain.h

include(../../common.pri)
