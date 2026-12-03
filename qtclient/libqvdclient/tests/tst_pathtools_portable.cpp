// Modo portable: getLogDir() debe usar la carpeta "Data" junto al ejecutable
// incluso antes de crear la QApplication (setupLogging() corre asi en main()).
// No usa QtTest ni QTEST_MAIN a proposito: QTEST_MAIN crearia la instancia
// antes de la comprobacion.
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <cstdio>
#include "helpers/pathtools.h"

#define CHECK(cond, msg) do { if (!(cond)) { std::printf("FALLO: %s\n", msg); failures++; } else { std::printf("ok: %s\n", msg); } } while (0)

int main(int argc, char *argv[])
{
    int failures = 0;
    // Solo para el test: el ejecutable se lanza con ruta absoluta (ctest).
    const QString exeDir = QFileInfo(QString::fromLocal8Bit(argv[0])).absolutePath();
    const QString dataDir = QDir(exeDir).filePath("Data");
    if (QFileInfo(dataDir).exists()) {
        std::printf("FALLO: %s ya existe, no se toca\n", qPrintable(dataDir));
        return 2;
    }
    // Sin instancia de QCoreApplication todavia, y desde un cwd distinto.
    QDir::setCurrent(QDir::tempPath());
    QCoreApplication::setOrganizationName("QVDProject");
    QCoreApplication::setApplicationName("QVD_Client");

    const QString normal = PathTools::getLogDir();
    CHECK(!normal.startsWith(dataDir), "sin carpeta Data, el log NO va junto al ejecutable");

    QDir().mkpath(dataDir);
    const QString portable = PathTools::getLogDir();
    CHECK(QFileInfo(portable).absoluteFilePath() == QFileInfo(QDir(dataDir).filePath("logs")).absoluteFilePath(), "sin QCoreApplication y con Data, el log va a Data/logs");

    QCoreApplication app(argc, argv);
    const QString portable2 = PathTools::getLogDir();
    CHECK(QFileInfo(portable2).absoluteFilePath() == QFileInfo(portable).absoluteFilePath(), "con QCoreApplication el resultado es el mismo");

    QDir(dataDir).removeRecursively();
    return failures ? 1 : 0;
}
