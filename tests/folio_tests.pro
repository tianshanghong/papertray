QT += core gui qml quick quickcontrols2 testlib dbus
CONFIG += c++17 testcase
TARGET = folio_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += \
    ../src/archiver.h \
    ../src/backend.h \
    ../src/filepicker.h \
    ../src/portalfilepicker.h \
    ../src/scanner.h \
    ../src/theme.h \
    ../src/translator.h

SOURCES += \
    folio_tests.cpp \
    ../src/archiver.cpp \
    ../src/backend.cpp \
    ../src/portalfilepicker.cpp \
    ../src/scanner.cpp \
    ../src/theme.cpp \
    ../src/translator.cpp
