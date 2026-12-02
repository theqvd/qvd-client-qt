#include "versioninfo.h"

VersionInfo::VersionInfo()
{

}

QVersionNumber VersionInfo::getVersion()
{
    return QVersionNumber(QVD_VERSION_MAJOR, QVD_VERSION_MINOR, QVD_VERSION_REVISION);
}

int VersionInfo::getBuildYear()
{
    // __DATE__ expands to "Mmm dd yyyy" at compile time; the year is
    // always the last 4 characters, so this stays correct without needing
    // to be bumped by hand every year.
    return QString(__DATE__).right(4).toInt();
}

QString VersionInfo::getCommit()
{
    return QString(QVD_COMMIT_HASH);
}

QString VersionInfo::getFullVersion()
{
    return QString(QVD_VERSION_FULL);
}

bool VersionInfo::isRunningFromSource()
{
    return getVersion().majorVersion() == 0;
}
