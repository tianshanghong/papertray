QT += core gui qml quick quickcontrols2 dbus network

CONFIG += c++17 release
TARGET = papertray
TEMPLATE = app

HEADERS += \
    src/ainamer.h \
    src/archiver.h \
    src/backend.h \
    src/cli.h \
    src/enhancer.h \
    src/filepicker.h \
    src/portalfilepicker.h \
    src/scanner.h \
    src/settings.h \
    src/theme.h \
    src/translator.h \
    src/workspace.h

SOURCES += \
    src/main.cpp \
    src/ainamer.cpp \
    src/archiver.cpp \
    src/backend.cpp \
    src/cli.cpp \
    src/enhancer.cpp \
    src/portalfilepicker.cpp \
    src/scanner.cpp \
    src/settings.cpp \
    src/theme.cpp \
    src/translator.cpp \
    src/workspace.cpp

RESOURCES += src/resources.qrc
