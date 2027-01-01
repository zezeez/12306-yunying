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

INCLUDEPATH += $$PWD/../../include $$PWD/../.. \
               $$PWD/../../lib/base64/include $$PWD/../../lib/sm4/include

# lib/sm4 与 lib/base64 只在这里编译一次：netlib 和 app 都通过 corelib 拿到符号。
# 以前编在 netlib 里，app/platform（只该依赖 core 的工具箱）单独编译时链接失败。
SOURCES += \
    ../../lib/base64/src/base64.cpp \
    ../../lib/sm4/src/sm4.cpp \
    log/log_bus.cpp \
    orderflow/orderflow.cpp \
    orderflow/flow_strategy.cpp \
    payflow/payflow.cpp \
    login/login_flow.cpp \
    login/login_fsm.cpp \
    protocol/request_params.cpp \
    protocol/http_reply.cpp \
    protocol/ntp_protocol.cpp \
    domain/train_description.cpp \
    domain/train_identify_key.cpp \
    domain/station_directory.cpp \
    config/secret_codec.cpp \
    config/config_service.cpp \
    domain/email_address.cpp \
    domain/login_credentials.cpp \
    domain/smtp_directory.cpp \
    domain/time_window.cpp \
    domain/query_date.cpp \
    domain/grab_fixed_time.cpp \
    domain/seat_type_catalog.cpp \
    domain/train_type_filter.cpp \
    selection/analysis.cpp \
    selection/analysis_batch.cpp \
    selection/ticket_matrix.cpp \
    selection/train_selector.cpp \
    selection/seat_allocator.cpp \
    selection/submit_formatter.cpp \
    selection/train_row.cpp \
    protocol/traininfoparser.cpp \
    protocol/ticketqueryresult.cpp \
    config/candidate_end_minutes.cpp \
    config/config_schema.cpp \
    config/config_store.cpp \
    config/config_bindings.cpp \
    config/appconfig.cpp \
    config/configdata.cpp \
    config/data_paths.cpp \
    session/sessiondata.cpp \
    session/loginconf.cpp \
    domain/frozentrain.cpp \
    update/update_manifest.cpp \
    update/update_install.cpp \
    update/ed25519.cpp

HEADERS += \
    ../../include/core/flow/request_token.h \
    ../../include/core/log/log_bus.h \
    ../../include/core/orderflow/orderflow.h \
    ../../include/core/orderflow/flow_context.h \
    ../../include/core/orderflow/flow_machine.h \
    ../../include/core/orderflow/round_state.h \
    ../../include/core/orderflow/candidate_reply.h \
    ../../include/core/orderflow/flow_epoch.h \
    ../../include/core/orderflow/flow_timer.h \
    ../../include/core/orderflow/flow_strategy.h \
    ../../include/core/orderflow/submit_command.h \
    ../../include/core/payflow/payflow.h \
    ../../include/core/domain/train_fields.h \
    ../../include/core/domain/train_prefix.h \
    ../../include/core/domain/train_description.h \
    ../../include/core/domain/train_identify_key.h \
    ../../include/core/domain/clock_skew.h \
    ../../include/core/domain/station_directory.h \
    ../../include/core/domain/station_name_version.h \
    ../../include/core/domain/literals.h \
    ../../include/core/domain/login_stage.h \
    ../../include/core/domain/submit_draft.h \
    ../../include/core/selection/selection_context.h \
    ../../include/core/selection/seat_choice.h \
    ../../include/core/domain/grabselection.h \
    ../../include/core/protocol/request_params.h \
    ../../include/core/protocol/http_reply.h \
    ../../include/core/protocol/ntp_protocol.h \
    ../../include/core/protocol/sm4key.h \
    ../../include/core/login/login_flow.h \
    ../../include/core/login/login_fsm.h \
    ../../include/core/domain/passenger.h \
    ../../include/core/domain/passenger_type.h \
    ../../include/core/domain/ticket_count.h \
    ../../include/core/selection/analysis.h \
    ../../include/core/selection/analysis_batch.h \
    ../../include/core/selection/analysis_result.h \
    ../../include/core/selection/selection_snapshot.h \
    ../../include/core/selection/ticket_matrix.h \
    ../../include/core/selection/ticket_matrix_data.h \
    ../../include/core/selection/train_selector.h \
    ../../include/core/selection/seat_allocator.h \
    ../../include/core/selection/submit_formatter.h \
    ../../include/core/selection/train_row.h \
    ../../include/core/protocol/traininfoparser.h \
    ../../include/core/config/secret_codec.h \
    ../../include/core/domain/email_address.h \
    ../../include/core/domain/login_credentials.h \
    ../../include/core/domain/smtp_directory.h \
    ../../include/core/domain/time_window.h \
    ../../include/core/domain/query_date.h \
    ../../include/core/domain/order_limits.h \
    ../../include/core/domain/seat_type_catalog.h \
    ../../include/core/domain/price_bucket.h \
    ../../include/core/domain/user_config.h \
    ../../include/core/domain/grab_setting.h \
    ../../include/core/domain/silent_car.h \
    ../../include/core/domain/grab_fixed_time.h \
    ../../include/core/domain/candidate_info.h \
    ../../include/core/domain/notify_setting.h \
    ../../include/core/domain/pay_setting.h \
    ../../include/core/domain/general_setting.h \
    ../../include/core/domain/train_type_filter.h \
    ../../include/core/protocol/train_row_fields.h \
    ../../include/core/protocol/ticketqueryresult.h \
    ../../include/core/protocol/stationcodemap.h \
    ../../include/core/protocol/qrcode.h \
    ../../include/core/protocol/saletime.h \
    ../../include/core/protocol/stopstation.h \
    ../../include/core/protocol/updateinfo.h \
    ../../include/core/protocol/wxnotify.h \
    ../../include/core/protocol/webhook.h \
    ../../include/core/protocol/feedback.h \
    ../../include/core/notify/ticketed_notice.h \
    ../../include/core/config/appconfig.h \
    ../../include/core/config/config_service.h \
    ../../include/core/config/config_keys.h \
    ../../include/core/config/candidate_end_minutes.h \
    ../../include/core/config/config_schema.h \
    ../../include/core/config/config_store.h \
    ../../include/core/config/configdata.h \
    ../../include/core/config/data_paths.h \
    ../../include/core/config/config_bindings.h \
    ../../include/core/session/sessiondata.h \
    ../../include/core/session/loginconf.h \
    ../../include/core/domain/frozentrain.h \
    ../../include/core/update/update_manifest.h \
    ../../include/core/update/update_install.h \
    ../../include/core/update/ed25519.h

include(../../common.pri)
