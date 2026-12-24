TEMPLATE = app
TARGET = tst_playlists
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT = core sql

SOURCES += tst_playlists.cpp ../src/trackcache.cpp ../src/playlists.cpp ../src/queuestate.cpp ../src/m3u.cpp
HEADERS += ../src/trackcache.h ../src/localmusic.h ../src/playlists.h ../src/queuestate.h ../src/m3u.h
INCLUDEPATH += ../src
