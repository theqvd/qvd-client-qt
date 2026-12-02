#pragma once

#include <QFile>
#include <QTextStream>
#include <QMessageLogContext>
#include <QString>

// Global log file and stream
extern QFile qvd_log_file;
extern QTextStream qvd_log_stream;

// Logging setup and handler
void setupLogging();
void LogHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg);
