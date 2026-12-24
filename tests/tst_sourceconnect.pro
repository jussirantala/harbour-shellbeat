TEMPLATE = app
TARGET = tst_sourceconnect
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT = core network

SOURCES += tst_sourceconnect.cpp ../src/sourceconnect.cpp ../src/sources.cpp ../src/sshclient.cpp
HEADERS += ../src/sourceconnect.h ../src/sources.h ../src/sshclient.h
INCLUDEPATH += ../src
include(../3rdparty/libssh2.pri)
