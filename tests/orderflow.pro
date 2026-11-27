QT += core testlib
QT -= gui

CONFIG += console c++11 testcase
CONFIG -= app_bundle

TEMPLATE = app
TARGET = tst_orderflow

INCLUDEPATH += ../include

SOURCES += \
    tst_orderflow.cpp \
    ../src/core/orderflow/orderflow.cpp

HEADERS += \
    ../include/app/orderflow.h
