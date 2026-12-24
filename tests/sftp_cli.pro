TEMPLATE = app
TARGET = sftp_cli
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT = core network sql

SOURCES += sftp_cli.cpp ../src/localmusic.cpp ../src/grouping.cpp ../src/sshclient.cpp ../src/ffprobe.cpp ../src/sftpscanner.cpp \
    ../src/sources.cpp ../src/sourceconnect.cpp ../src/trackcache.cpp ../src/httprange.cpp ../src/streamserver.cpp ../src/socketwrite.cpp ../src/transcode.cpp \
    ../src/growingfile.cpp ../src/streamcache.cpp
HEADERS += ../src/localmusic.h ../src/grouping.h ../src/sshclient.h ../src/ffprobe.h ../src/sftpscanner.h ../src/sources.h ../src/sourceconnect.h \
    ../src/trackcache.h ../src/httprange.h ../src/streamserver.h ../src/socketwrite.h ../src/transcode.h ../src/growingfile.h ../src/streamcache.h
INCLUDEPATH += ../src
include(../3rdparty/libssh2.pri)
