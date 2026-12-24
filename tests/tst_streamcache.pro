TEMPLATE = app
TARGET = tst_streamcache
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT = core network sql

SOURCES += tst_streamcache.cpp ../src/sshclient.cpp ../src/sources.cpp ../src/sourceconnect.cpp ../src/transcode.cpp ../src/growingfile.cpp ../src/streamcache.cpp
HEADERS += ../src/sshclient.h ../src/sources.h ../src/sourceconnect.h ../src/transcode.h ../src/growingfile.h ../src/streamcache.h
INCLUDEPATH += ../src
include(../3rdparty/libssh2.pri)
