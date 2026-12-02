#pragma once

#include <QEventLoop>
#include <QTextStream>

#include "qvdclient.h"
#include "qvdconnectionparameters.h"

// Utility: Used to run list-vms, connectToVM, ping and other commands for QVD API usage
// Runs the list-vms command, handling SSL errors and certificate saving/trusting as in the main GUI/CLI logic.
// Returns 0 on success, nonzero on error.

int runListVMs(QVDConnectionParameters *params);
int runConnectToVM(QVDConnectionParameters *params);
int runPing(QVDConnectionParameters *params);
int runStopVm(QVDConnectionParameters *params);
int runAuthenticateUser(QVDConnectionParameters *params);
int runListApplications(QVDConnectionParameters *params);
int runCreateAuthToken(QVDConnectionParameters *params);

// Internal helper for SSL error handling
namespace QVDAPI {
void handleSslErrors(QVDClient *client, QEventLoop *loop, QTextStream &err_stream,
                     const QList<QSslError> &errors, const QList<QSslCertificate> &peerCerts, bool &continue_connection);
}
