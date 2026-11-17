QT += core gui qml quick quickcontrols2 multimedia

CONFIG += c++17 release link_pkgconfig
PKGCONFIG += libpipewire-0.3
TARGET = capturadora
TEMPLATE = app

HEADERS += \
    src/capture.h \
    src/audio.h \
    src/theme.h \
    src/translator.h

SOURCES += \
    src/main.cpp \
    src/capture.cpp \
    src/audio.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
