TEMPLATE = app
TARGET = tst_settings
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT = core

SOURCES += tst_settings.cpp ../src/sources.cpp
HEADERS += ../src/sources.h ../src/sshclient.h
INCLUDEPATH += ../src
