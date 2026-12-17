TEMPLATE = app
TARGET = tst_growingfile
CONFIG += console c++11
CONFIG -= app_bundle
QT = core

SOURCES += tst_growingfile.cpp ../src/growingfile.cpp
HEADERS += ../src/growingfile.h
INCLUDEPATH += ../src
