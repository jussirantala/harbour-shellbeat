SOURCES += $$PWD/library.cpp $$PWD/localmusic.cpp $$PWD/grouping.cpp $$PWD/sources.cpp $$PWD/sourceconnect.cpp $$PWD/sshclient.cpp $$PWD/ffprobe.cpp \
    $$PWD/sftpscanner.cpp $$PWD/trackcache.cpp $$PWD/httprange.cpp $$PWD/streamserver.cpp $$PWD/coverart.cpp $$PWD/coverprovider.cpp \
    $$PWD/queuestate.cpp $$PWD/playlists.cpp $$PWD/m3u.cpp $$PWD/lyrics.cpp $$PWD/lyricslookup.cpp $$PWD/onlinemeta.cpp $$PWD/transcode.cpp \
    $$PWD/growingfile.cpp $$PWD/streamcache.cpp $$PWD/socketwrite.cpp
HEADERS += $$PWD/library.h $$PWD/localmusic.h $$PWD/grouping.h $$PWD/sources.h $$PWD/sourceconnect.h $$PWD/sshclient.h $$PWD/ffprobe.h $$PWD/sftpscanner.h \
    $$PWD/trackcache.h $$PWD/httprange.h $$PWD/streamserver.h $$PWD/coverart.h $$PWD/coverprovider.h \
    $$PWD/queuestate.h $$PWD/playlists.h $$PWD/m3u.h $$PWD/lyrics.h $$PWD/lyricslookup.h $$PWD/onlinemeta.h $$PWD/mp4boxes.h $$PWD/transcode.h $$PWD/growingfile.h $$PWD/streamcache.h $$PWD/socketwrite.h

include(../3rdparty/libssh2.pri)

SOURCES += $$PWD/trackdownload.cpp
HEADERS += $$PWD/trackdownload.h
