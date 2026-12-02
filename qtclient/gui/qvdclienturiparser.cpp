#include "qvdclienturiparser.h"

#include <QDebug>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

void QvdClientUriParser::parse(const QString &uri, QVDConnectionParameters *params) {
    if (!params) return;
    QVariantMap result;
    QUrl url(uri);
    if (!url.isValid() || url.scheme() != "qvdclient") {
        qWarning() << "Invalid QVD client URI:" << uri;
        return;
    }

    // Username and password
    if (!url.userName().isEmpty())
        result[QVDConnectionParameters::KEY_USERNAME] = url.userName();
    if (!url.password().isEmpty())
        result[QVDConnectionParameters::KEY_PASSWORD] = url.password();

    // Host and port
    if (!url.host().isEmpty())
        result[QVDConnectionParameters::KEY_HOST] = url.host();
    if (url.port() > 0)
        result[QVDConnectionParameters::KEY_PORT] = url.port();

    // Path/query: /option1=value&option2=value2
    QString path = url.path();
    if (path.startsWith('/')) path = path.mid(1);
    QUrlQuery query(path);
    QUrlQuery urlQuery(url.query());

    // Helper lambda to insert multi-valued parameters
    auto insertMulti = [&result](const QList<QPair<QString, QString>> &items) {
        for (const auto &item : items) {
            if (!item.first.isEmpty() && !item.second.isEmpty()) {
                if (result.contains(item.first)) {
                    // If already a QStringList, append; else, convert to QStringList
                    QVariant prev = result[item.first];
                    if (prev.canConvert<QStringList>()) {
                        QStringList list = prev.toStringList();
                        list.append(item.second);
                        result[item.first] = list;
                    } else {
                        QStringList list;
                        list << prev.toString() << item.second;
                        result[item.first] = list;
                    }
                } else {
                    result[item.first] = item.second;
                }
            }
        }
    };

    insertMulti(query.queryItems());
    insertMulti(urlQuery.queryItems());

    if (!result.isEmpty()) {
        params->fromVariantMap(result);
    }
}
