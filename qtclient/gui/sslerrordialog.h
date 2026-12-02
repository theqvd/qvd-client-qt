#ifndef SSLERRORDIALOG_H
#define SSLERRORDIALOG_H

#include <QDialog>
#include <QSslError>

#include "QSettings"

namespace Ui {
class SSLErrorDialog;
}

class QVDConnectionParameters;

class SSLErrorDialog : public QDialog {
    Q_OBJECT

   public:
    explicit SSLErrorDialog(QWidget *parent = 0);
    SSLErrorDialog(QWidget *parent, QVDConnectionParameters *params);
    ~SSLErrorDialog();

    void displayErrors(const QList<QSslError> &errors, const QList<QSslCertificate> &cert_chain);

    QSettings settings_cert;

   private slots:
    void accept_ssl();
    void accept_save_ssl();
    void reject_ssl();

   private:
    static QString errorText(const QSslError &error);
    Ui::SSLErrorDialog *ui;
    QVDConnectionParameters *m_params = nullptr;
};

#endif  // SSLERRORDIALOG_H
