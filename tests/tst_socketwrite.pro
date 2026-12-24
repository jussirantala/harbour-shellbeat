TEMPLATE = app
TARGET = tst_socketwrite
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT = core network

SOURCES += tst_socketwrite.cpp ../src/socketwrite.cpp
HEADERS += ../src/socketwrite.h
INCLUDEPATH += ../src
