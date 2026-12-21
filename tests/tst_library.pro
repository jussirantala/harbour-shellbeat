TEMPLATE = app
TARGET = tst_library
CONFIG += console c++11
CONFIG -= app_bundle
QT += quick sql network
INCLUDEPATH += ../src
SOURCES += tst_library.cpp
include(../src/library.pri)
