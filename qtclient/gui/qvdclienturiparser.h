#pragma once
#include <QString>
#include <QVariantMap>

#include "qvdconnectionparameters.h"

class QvdClientUriParser {
   public:
    // Parses a qvdclient:// URI and applies the parameters to the given QVDConnectionParameters*
    static void parse(const QString &uri, QVDConnectionParameters *params);
};
