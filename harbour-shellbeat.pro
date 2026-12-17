TEMPLATE = app
TARGET = harbour-shellbeat
CONFIG += sailfishapp sailfishapp_no_deploy_qml c++11
QT += quick multimedia sql network

SOURCES += src/main.cpp src/library.cpp src/localmusic.cpp src/sources.cpp src/sshclient.cpp src/ffprobe.cpp \
    src/sftpscanner.cpp src/trackcache.cpp src/httprange.cpp src/streamserver.cpp src/coverart.cpp src/coverprovider.cpp \
    src/queuestate.cpp src/playlists.cpp src/m3u.cpp src/lyrics.cpp src/lyricslookup.cpp src/onlinemeta.cpp src/transcode.cpp \
    src/growingfile.cpp src/streamcache.cpp
HEADERS += src/library.h src/localmusic.h src/sources.h src/sshclient.h src/ffprobe.h src/sftpscanner.h \
    src/trackcache.h src/httprange.h src/streamserver.h src/coverart.h src/coverprovider.h \
    src/queuestate.h src/playlists.h src/m3u.h src/lyrics.h src/lyricslookup.h src/onlinemeta.h src/mp4boxes.h src/transcode.h src/growingfile.h src/streamcache.h
APP_VERSION_NUMBER = 0.5.0
DEFINES += APP_VERSION_STRING=\\\"$$APP_VERSION_NUMBER\\\"
RESOURCES += qml/shellbeat.qrc
DISTFILES += qml/*.qml harbour-shellbeat.desktop rpm/harbour-shellbeat.spec

include(3rdparty/libssh2.pri)

SAILFISHAPP_ICONS = 86x86 108x108 128x128 172x172
license.files = LICENSE.md THIRD-PARTY-NOTICES.md
license.path = /usr/share/harbour-shellbeat
INSTALLS += license

TRANSLATIONS = translations/harbour-shellbeat-en.ts translations/harbour-shellbeat-fi.ts
lrelease = $$[QT_INSTALL_BINS]/lrelease
!exists($$lrelease): lrelease = $$system(command -v lrelease-qt5 || command -v lrelease)
isEmpty(lrelease): error("lrelease is required to build translations")
qm.input = TRANSLATIONS
qm.output = ${QMAKE_FILE_BASE}.qm
qm.commands = $$shell_quote($$lrelease) -nounfinished ${QMAKE_FILE_IN} -qm ${QMAKE_FILE_OUT}
qm.CONFIG += no_link target_predeps
qm.variable_out = GENERATED_TRANSLATIONS
QMAKE_EXTRA_COMPILERS += qm
translations.files = $$OUT_PWD/harbour-shellbeat-en.qm $$OUT_PWD/harbour-shellbeat-fi.qm
translations.path = /usr/share/harbour-shellbeat/translations
translations.CONFIG += no_check_exist
INSTALLS += translations

load(sailfishapp)
QMAKE_RPATHDIR -= /usr/share/harbour-shellbeat/lib
