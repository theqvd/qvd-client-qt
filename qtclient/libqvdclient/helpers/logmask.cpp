#include "logmask.h"

#include <QRegularExpression>

static const QString MASK = QStringLiteral("********");

QString maskSecrets(const QString &msg) {
    // Header: the value runs until a real or QDebug-escaped (\r, \n) line end,
    // a closing quote or the end of the message.
    static const QRegularExpression header(
        QStringLiteral(R"(((?:\b|(?<=\\[rn]))(?:x-qvd-slave-key|x-qvd-nx-cookie|authorization|cookie|set-cookie|auth-[0-9a-z]+)\s*:\s*)(?:(?!\\[rn]|["\r\n]).)+)"),
        QRegularExpression::CaseInsensitiveOption);
    // key=value / key: value / "key" = QVariant(QString, "value") for credentials.
    static const QRegularExpression field(
        QStringLiteral(R"((\b(?:password|passwd|token)\b["']?\s*(?:[:=]\s*(?:QVariant\(QString,\s*)?)["']?)[^\s"'&,;)\\]+)"),
        QRegularExpression::CaseInsensitiveOption);

    QString out = msg;
    out.replace(header, QStringLiteral("\\1") + MASK);
    out.replace(field, QStringLiteral("\\1") + MASK);
    return out;
}
