TEMPLATE = app
TARGET = tst_queueqml
include(common.pri)
CONFIG += console c++11
CONFIG -= app_bundle
QT += quick
INCLUDEPATH += ../src
SOURCES += tst_queueqml.cpp ../src/queuestate.cpp
RESOURCES += ../qml/shellbeat.qrc
