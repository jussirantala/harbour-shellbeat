TEMPLATE = app
TARGET = tst_localmusic
CONFIG += console c++11
CONFIG -= app_bundle
QT = core

SOURCES += tst_localmusic.cpp ../src/localmusic.cpp ../src/coverart.cpp ../src/lyrics.cpp
HEADERS += ../src/localmusic.h ../src/coverart.h ../src/lyrics.h ../src/mp4boxes.h
INCLUDEPATH += ../src
