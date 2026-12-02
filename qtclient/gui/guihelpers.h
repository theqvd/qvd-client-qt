// guihelpers.h
#pragma once

#include <QApplication>
#include <QMap>
#include <QMessageBox>
#include <QTranslator>

#include "commandlineparser.h"
#include "mainwindow.h"
#include "qvdconnectionparameters.h"

enum Action {
    None,
    Disconnect,
    Terminate
};

extern QFile qvd_log_file;
extern QTextStream qvd_log_stream;
extern const QStringList TRANSLATION_DIRS;

void setupLogging();
bool loadTranslations(QTranslator &translator, QApplication *app);
CommandLineParser::Result handleCommandLine(QVDConnectionParameters *params, NXErrorCommandData &nxerr, CommandLineParser::MiscParameters &misc_params, CommandLineParser &parser);
void handleNxError(const NXErrorCommandData &nxerr, QMap<QMessageBox::StandardButton, Action> &button_action_map);
void logMaskedCommandLine(int argc, char *argv[]);
void setupAndShowMainWindow(MainWindow &w, const QVDConnectionParameters &params, const CommandLineParser::MiscParameters &misc_params);
