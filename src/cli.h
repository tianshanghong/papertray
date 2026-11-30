#pragma once

#include <QGuiApplication>
#include <QString>

// Checks argv before constructing QGuiApplication so headless subcommands can force offscreen Qt.
bool shouldRunHeadless(int argc, char *argv[]);

// Extracts an initial file path passed to `papertray [open] <file>` when launching the GUI.
QString initialOpenFileArg(int argc, char *argv[]);

// Executes headless CLI commands and returns process exit code.
int runHeadlessCli(QGuiApplication &app);
