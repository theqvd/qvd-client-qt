#pragma once

#include <QSslCertificate>
#include <QTextStream>

#include "qvdclient.h"
#include "qvdconnectionparameters.h"

// Utility: checks if the given certificate is trusted (present in [SSL] AcceptedCertificates)
bool isCertificateTrusted(const QSslCertificate &cert);

// Utility: saves the given certificate to [SSL] AcceptedCertificates in the ini file
void saveAcceptedCertificate(const QSslCertificate &cert, QTextStream *err_stream = nullptr);
