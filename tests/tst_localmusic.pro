TEMPLATE = app
TARGET = tst_localmusic
CONFIG += console c++11
CONFIG -= app_bundle
QT = core

SOURCES += tst_localmusic.cpp ../src/localmusic.cpp
HEADERS += ../src/localmusic.h
INCLUDEPATH += ../src
