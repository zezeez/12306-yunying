TARGET = tst_completer

INCLUDEPATH += $$PWD/../../../include $$PWD/../../..

SOURCES += \
    $$PWD/tst_completer.cpp \
    $$PWD/../../../src/app/presentation/station_completion_index.cpp \
    $$PWD/../../../src/app/presentation/station_hot_weights.cpp \
    $$PWD/../../../src/app/presentation/station_usage_store.cpp

HEADERS += \
    $$PWD/../../../include/app/presentation/station_completion_index.h \
    $$PWD/../../../include/app/presentation/station_hot_weights.h \
    $$PWD/../../../include/app/presentation/station_usage_store.h

include(../../testcase.pri)
