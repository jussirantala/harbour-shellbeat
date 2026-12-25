TEMPLATE = app
TARGET = harbour-shellbeat
CONFIG += sailfishapp sailfishapp_no_deploy_qml c++11
QT += quick multimedia sql network

SOURCES += src/main.cpp
include(src/library.pri)

APP_VERSION_NUMBER = 0.5.10
DEFINES += APP_VERSION_STRING=\\\"$$APP_VERSION_NUMBER\\\"
RESOURCES += qml/shellbeat.qrc
DISTFILES += qml/*.qml harbour-shellbeat.desktop rpm/harbour-shellbeat.spec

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
