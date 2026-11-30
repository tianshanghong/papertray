QT += core gui qml quick quickcontrols2 dbus network

CONFIG += c++17 release
TARGET = folio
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
    src/theme.h \
    src/translator.h

SOURCES += \
    src/main.cpp \
    src/ainamer.cpp \
    src/archiver.cpp \
    src/backend.cpp \
    src/cli.cpp \
    src/enhancer.cpp \
    src/portalfilepicker.cpp \
    src/scanner.cpp \
    src/theme.cpp \
    src/translator.cpp

RESOURCES += src/resources.qrc
