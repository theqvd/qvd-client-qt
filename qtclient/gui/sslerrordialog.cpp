#include "sslerrordialog.h"

#include <QPushButton>
#include <QTimer>

#include "QDebug"
#include "qvdconnectionparameters.h"
#include "sslcerthandler.h"
#include "ui_sslerrordialog.h"

struct QVDCert {
    QString PEM;
    qint32 Accept;
};

QList<QVDCert> qvdCerts;

/// Text of an SSL error in the client's language: Qt's own text (QSslError::errorString()) is only
/// in English. The usual errors of a QVD server certificate are translated; the rest keep Qt's text.
QString SSLErrorDialog::errorText(const QSslError &error) {
    switch (error.error()) {
        case QSslError::SelfSignedCertificate:
            return tr("The certificate is self-signed and untrusted");
        case QSslError::SelfSignedCertificateInChain:
            return tr("The root certificate of the chain is self-signed and untrusted");
        case QSslError::CertificateUntrusted:
            return tr("The root CA certificate is not trusted for this purpose");
        case QSslError::UnableToGetLocalIssuerCertificate:
        case QSslError::UnableToGetIssuerCertificate:
            return tr("The issuer certificate could not be found");
        case QSslError::UnableToVerifyFirstCertificate:
            return tr("No certificates could be verified");
        case QSslError::CertificateExpired:
            return tr("The certificate has expired");
        case QSslError::CertificateNotYetValid:
            return tr("The certificate is not yet valid");
        case QSslError::HostNameMismatch:
            return tr("The host name did not match any of the valid hosts for this certificate");
        case QSslError::CertificateRevoked:
            return tr("The certificate has been revoked");
        case QSslError::CertificateRejected:
            return tr("The root CA certificate is marked to reject the specified purpose");
        default:
            return error.errorString();
    }
}

SSLErrorDialog::SSLErrorDialog(QWidget *parent, QVDConnectionParameters *params) : QDialog(parent),
                                                                                   ui(new Ui::SSLErrorDialog),
                                                                                   m_params(params) {
    ui->setupUi(this);
    settings_cert.beginWriteArray("SSL");

    ui->errorTree->setHeaderLabels(QStringList({tr("Severity"), tr("Error")}));

    connect(ui->buttonBox->button(QDialogButtonBox::Ok), SIGNAL(clicked()), this, SLOT(accept_ssl()));
    connect(ui->buttonBox->button(QDialogButtonBox::Save), SIGNAL(clicked()), this, SLOT(accept_save_ssl()));
    connect(ui->buttonBox->button(QDialogButtonBox::Cancel), SIGNAL(clicked()), this, SLOT(reject_ssl()));

    ui->buttonBox->button(QDialogButtonBox::Ok)->setText(tr("Accept temporarily"));
    ui->buttonBox->button(QDialogButtonBox::Save)->setText(tr("Accept permanently"));
    ui->buttonBox->button(QDialogButtonBox::Cancel)->setText(tr("Cancel"));
}

void SSLErrorDialog::displayErrors(const QList<QSslError> &errors, const QList<QSslCertificate> &cert_chain) {
    // Auto-accept if parameters are set
    if (m_params) {
        if (m_params->sslNoCertCheck()) {
            setResult(1);  // QDialog::Accepted
            QTimer::singleShot(0, this, SLOT(accept_ssl()));
            return;
        }
        if (m_params->sslSaveCert()) {
            setResult(2);  // Custom code for permanent accept
            QTimer::singleShot(0, this, SLOT(accept_save_ssl()));
            return;
        }
    }

    // Auto-accept if already trusted
    if (!cert_chain.isEmpty() && isCertificateTrusted(cert_chain.first())) {
        setResult(1);  // QDialog::Accepted
        QTimer::singleShot(0, this, SLOT(accept_ssl()));
        return;
    }

    ui->errorTree->clear();

    QMap<QByteArray, QTreeWidgetItem *> cert_list;

    for (auto cert : cert_chain) {
        QTreeWidgetItem *cert_item = new QTreeWidgetItem(ui->errorTree);
        cert_item->setExpanded(true);
        cert_item->setText(0, cert.subjectInfo(QSslCertificate::CommonName)[0]);
        cert_list[cert.digest()] = cert_item;

        ui->certDescription->setPlainText(cert.toText());
    }

    for (auto error : errors) {
        QTreeWidgetItem *root = cert_list[error.certificate().digest()];
        QTreeWidgetItem *e = new QTreeWidgetItem(root);

        e->setText(0, tr("Medium"));
        e->setText(1, errorText(error));
    }
}

void SSLErrorDialog::accept_ssl() {
    qDebug() << "(accept_ssl) Accepting settings certificate once";
    setResult(1);
    close();
}

void SSLErrorDialog::accept_save_ssl() {
    qDebug() << "(accept_save_ssl) Saving settings certificate";
    setResult(2);
    close();
}

void SSLErrorDialog::reject_ssl() {
    qDebug() << "(reject_ssl) Reject settings certificate";
    setResult(0);
    close();
}

SSLErrorDialog::~SSLErrorDialog() {
    delete ui;
}
