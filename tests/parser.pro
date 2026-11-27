QT += core testlib
QT -= gui

CONFIG += console c++11 testcase
CONFIG -= app_bundle

TEMPLATE = app
TARGET = tst_parser

INCLUDEPATH += ../include

SOURCES += \
    tst_parser.cpp \
    ../src/core/protocol/traininfoparser.cpp

HEADERS += \
    ../include/core/protocol/traininfoparser.h \
    ../include/app/data/data_types.h
