QT += core gui qml quick quickcontrols2 testlib dbus network
CONFIG += c++17 testcase
TARGET = papertray_tests
TEMPLATE = app

INCLUDEPATH += ../src

HEADERS += \
    ../src/ainamer.h \
    ../src/archiver.h \
    ../src/backend.h \
    ../src/enhancer.h \
    ../src/filepicker.h \
    ../src/portalfilepicker.h \
    ../src/scanner.h \
    ../src/settings.h \
    ../src/theme.h \
    ../src/translator.h \
    ../src/workspace.h

SOURCES += \
    papertray_tests.cpp \
    ../src/ainamer.cpp \
    ../src/archiver.cpp \
    ../src/backend.cpp \
    ../src/enhancer.cpp \
    ../src/portalfilepicker.cpp \
    ../src/scanner.cpp \
    ../src/settings.cpp \
    ../src/theme.cpp \
    ../src/translator.cpp \
    ../src/workspace.cpp
