TEMPLATE = app
TARGET = tst_online
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT = core network

SOURCES += tst_online.cpp ../src/lyrics.cpp ../src/onlinemeta.cpp
HEADERS += ../src/lyrics.h ../src/onlinemeta.h
INCLUDEPATH += ../src

SOURCES += ../src/lyricslookup.cpp ../src/sources.cpp ../src/sourceconnect.cpp ../src/sshclient.cpp
HEADERS += ../src/lyricslookup.h ../src/sources.h ../src/sourceconnect.h ../src/sshclient.h
include(../3rdparty/libssh2.pri)
