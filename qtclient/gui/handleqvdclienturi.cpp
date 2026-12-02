#include "handleqvdclienturi.h"

#include <QString>
#include <QTextStream>

#include "qvdapi.h"
#include "qvdclienturiparser.h"
// handleQvdClientUriIfPresent: returns 0 on success, >0 on error, <0 if not a qvdclient:// URI
int handleQvdClientUriIfPresent(int argc, char *argv[], QVDConnectionParameters *params) {
    if (argc == 2) {
        QString arg = QString::fromLocal8Bit(argv[1]);
        if (arg.startsWith("qvdclient://", Qt::CaseInsensitive)) {
            QvdClientUriParser::parse(arg, params);
            qDebug() << "Params after parsing qvdclient:// URI:" << *params;
            // Validate required parameters (same as connect-to-vm)
            QTextStream err_stream(stderr, QIODevice::WriteOnly);
            QString u = params ? params->username() : QString();
            QString p = params ? params->password() : QString();
            QString token = params ? params->token() : QString();
            QString h = params ? params->host() : QString();
            int v = params ? params->vmId() : -1;
            QString proto = params ? params->vmProtocol() : QString();
            bool hasUserPass = !u.isEmpty() && !p.isEmpty();
            bool hasToken = !token.isEmpty();
            if ((!hasUserPass && !hasToken) || h.isEmpty() || proto.isEmpty() || v <= 0) {
                err_stream << "qvdclient:// URI requires host, (username+password or token), vm_id (>0), and vm_protocol." << Qt::endl;
                return 1;
            }
            QString protoLower = proto.trimmed().toLower();
            if (protoLower != "nx" && protoLower != "rdp") {
                err_stream << "qvdclient:// URI: vm_protocol must be either 'nx' or 'rdp'." << Qt::endl;
                return 1;
            }
            // Print params before running connect, to avoid use-after-free
            int exitCode = runConnectToVM(params);
            qDebug() << "handleQvdClientUriIfPresent: runConnectToVM returned exitCode:" << exitCode;
            return exitCode;
        }
    }
    return -1;
}
