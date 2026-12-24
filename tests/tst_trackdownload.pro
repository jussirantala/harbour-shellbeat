TEMPLATE = app
TARGET = tst_trackdownload
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT += network
INCLUDEPATH += ../src
SOURCES += tst_trackdownload.cpp ../src/trackdownload.cpp ../src/sourceconnect.cpp ../src/sources.cpp ../src/sshclient.cpp ../src/transcode.cpp
HEADERS += ../src/trackdownload.h ../src/sourceconnect.h ../src/sources.h ../src/sshclient.h ../src/transcode.h
include(../3rdparty/libssh2.pri)
