#include "logging.h"
#include "helpers/pathtools.h"
#include "helpers/logmask.h"
#include <QFile>
#include <QTextStream>
#include <QDir>
#include <QDateTime>
#include <QDebug>
#include <QSettings>
#include <QCoreApplication>
#include <QMessageBox>
#include <QMutex>
#include <QMutexLocker>
#ifdef Q_OS_UNIX
#include <signal.h>
#endif

// Only define these here, not in main.cpp
QFile qvd_log_file;
QTextStream qvd_log_stream;

void LogHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    QString level;
    switch (type)
    {
    case QtDebugMsg:
        level = " DEBUG";
        break;
    case QtInfoMsg:
        level = " INFO ";
        break;
    case QtWarningMsg:
        level = " WARN ";
        break;
    case QtCriticalMsg:
        level = " CRIT ";
        break;
    case QtFatalMsg:
        level = " FATAL";
        break;
    }
    // Tambien escriben otros hilos (la lista USB de macOS, las colas de XPC): una linea cada vez
    static QMutex log_mutex;
    QMutexLocker locker(&log_mutex);
    QDateTime now = QDateTime::currentDateTime();
#if QT_VERSION >= QT_VERSION_CHECK(5, 7, 0)
    qvd_log_stream << now.toString(Qt::ISODateWithMs) << level << " [" << context.file << ":" << context.line << "] " << maskSecrets(msg) << "\n";
#else
    qvd_log_stream << now.toString(Qt::ISODate) << level << " [" << context.file << ":" << context.line << "] " << maskSecrets(msg) << "\n";
#endif
    qvd_log_stream.flush();
}

void setupLogging()
{
    QDir logDir(PathTools::getLogDir());
    if (!logDir.exists())
    {
        logDir.mkpath(".");
    }
    QString qvdLogPath = logDir.filePath("QVD_Client.log");
    qvd_log_file.setFileName(qvdLogPath);
    if (!qvd_log_file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append))
    {
        // fallback: try home dir
        QString fallback = QDir::home().filePath("QVD_Client.log");
        qvd_log_file.setFileName(fallback);
        qvd_log_file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append);
    }
    qvd_log_stream.setDevice(&qvd_log_file);
    qInstallMessageHandler(LogHandler);
}
