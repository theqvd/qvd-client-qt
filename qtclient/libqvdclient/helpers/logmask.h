#ifndef LOGMASK_H
#define LOGMASK_H

#include <QString>

#include "qvdclient_global.h"

/**
 * @brief Replaces secrets in a log message with "********"
 *
 * Masks the value of the headers X-QVD-Slave-Key, Authorization, Cookie,
 * Set-Cookie and Auth-*, and of password / passwd / token fields written as
 * key=value or key: value, wherever they appear in the message. It also copes
 * with HTTP data dumped through QDebug, where CR/LF show up as the literal
 * text \r\n inside a quoted string.
 */
LIBQVDCLIENT_EXPORT QString maskSecrets(const QString &msg);

#endif // LOGMASK_H
