TEMPLATE = app
TARGET = tst_growingfile
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT = core

SOURCES += tst_growingfile.cpp ../src/growingfile.cpp
HEADERS += ../src/growingfile.h
INCLUDEPATH += ../src
