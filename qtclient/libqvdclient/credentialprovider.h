#ifndef CREDENTIALPROVIDER_H
#define CREDENTIALPROVIDER_H

#include <QList>
#include <QObject>
#include <QSettings>
#include <QString>
#include <functional>

#include "qvdclient_global.h"

/**
 * Generic extension point to obtain the user's credentials from somewhere
 * other than the login dialog (a single sign-on agent, a keyring...).
 *
 * The core ships no concrete provider. An extension built with the CMake
 * option QVD_EXTENSION_DIR adds its own sources and registers a provider
 * with a CredentialProviderRegistrar (see below).
 */
class LIBQVDCLIENT_EXPORT CredentialProvider : public QObject {
    Q_OBJECT
   public:
    explicit CredentialProvider(QObject *parent = nullptr) : QObject(parent) {}
    ~CredentialProvider() override;

    /**
     * Called when the main window loads the settings, with no QSettings group
     * active. The provider reads its own configuration from `settings` and
     * returns false if it is not enabled (nothing else happens). If enabled it
     * returns true and, now or later, emits credentialsReady() or failed().
     * While a provider is enabled the stored login is not loaded and the
     * credentials fields are locked.
     */
    virtual bool start(QSettings &settings) = 0;

   signals:
    void credentialsReady(const QString &username, const QString &password);
    void failed(const QString &errorMessage);
};

class LIBQVDCLIENT_EXPORT CredentialProviderRegistry {
   public:
    using Factory = std::function<CredentialProvider *()>;

    static CredentialProviderRegistry &instance();

    /**
     * `help` is optional text (same format as the rest of the command line help)
     * documenting the .ini keys of the provider; it is appended to --help.
     * `authFailedMessage` is optional: if not empty, it replaces the default message shown when
     * the server rejects the credentials (HTTP 401), in the GUI and in the command line.
     */
    void registerProvider(Factory factory, const QString &help = QString(), const QString &authFailedMessage = QString());

    /** Instantiates every registered provider, owned by `parent`. */
    QList<CredentialProvider *> createProviders(QObject *parent) const;

    QString helpText() const;
    QString authenticationFailedMessage() const;

   private:
    CredentialProviderRegistry() = default;
    QList<Factory> m_factories;
    QString m_help;
    QString m_auth_failed_message;
};

/** Declare a static instance in the extension to register its provider: `static CredentialProviderRegistrar r([] { return new MyProvider; });` */
struct LIBQVDCLIENT_EXPORT CredentialProviderRegistrar {
    explicit CredentialProviderRegistrar(CredentialProviderRegistry::Factory factory, const QString &help = QString(),
                                         const QString &authFailedMessage = QString());
};

#endif  // CREDENTIALPROVIDER_H
