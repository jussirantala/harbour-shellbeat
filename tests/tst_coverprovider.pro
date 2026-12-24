TEMPLATE = app
TARGET = tst_coverprovider
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT = quick network

SOURCES += tst_coverprovider.cpp ../src/coverprovider.cpp ../src/coverart.cpp ../src/onlinemeta.cpp \
    ../src/sources.cpp ../src/sourceconnect.cpp ../src/sshclient.cpp
HEADERS += ../src/coverprovider.h ../src/coverart.h ../src/onlinemeta.h ../src/sources.h ../src/sourceconnect.h ../src/sshclient.h
INCLUDEPATH += ../src
include(../3rdparty/libssh2.pri)
