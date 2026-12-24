TEMPLATE = app
TARGET = tst_remote
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT = core sql

SOURCES += tst_remote.cpp ../src/localmusic.cpp ../src/grouping.cpp ../src/ffprobe.cpp ../src/httprange.cpp ../src/trackcache.cpp ../src/transcode.cpp
HEADERS += ../src/localmusic.h ../src/grouping.h ../src/ffprobe.h ../src/httprange.h ../src/trackcache.h ../src/transcode.h
INCLUDEPATH += ../src
