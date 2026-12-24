TEMPLATE = app
TARGET = tst_localmusic
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT = core

SOURCES += tst_localmusic.cpp ../src/localmusic.cpp ../src/grouping.cpp ../src/coverart.cpp ../src/lyrics.cpp ../src/queuestate.cpp
HEADERS += ../src/localmusic.h ../src/grouping.h ../src/coverart.h ../src/lyrics.h ../src/mp4boxes.h ../src/queuestate.h
INCLUDEPATH += ../src
