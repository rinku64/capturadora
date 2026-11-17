QT += core gui quick quickcontrols2 multimedia testlib
CONFIG += c++17 testcase link_pkgconfig
PKGCONFIG += libpipewire-0.3
TARGET = capturadora_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += ../src/capture.h ../src/audio.h ../src/theme.h ../src/translator.h
SOURCES += capturadora_tests.cpp ../src/capture.cpp ../src/audio.cpp ../src/theme.cpp ../src/translator.cpp
