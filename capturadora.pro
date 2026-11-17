QT += core gui qml quick quickcontrols2

CONFIG += c++17 release link_pkgconfig
PKGCONFIG += libpipewire-0.3 egl libdrm
TARGET = capturadora
TEMPLATE = app

HEADERS += \
    src/capture.h \
    src/captureview.h \
    src/frame.h \
    src/audio.h \
    src/theme.h \
    src/translator.h

SOURCES += \
    src/main.cpp \
    src/capture.cpp \
    src/captureview.cpp \
    src/audio.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
