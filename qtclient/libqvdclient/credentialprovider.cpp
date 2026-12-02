#include "credentialprovider.h"

CredentialProvider::~CredentialProvider() = default;

CredentialProviderRegistry &CredentialProviderRegistry::instance() {
    static CredentialProviderRegistry registry;
    return registry;
}

void CredentialProviderRegistry::registerProvider(Factory factory, const QString &help, const QString &authFailedMessage) {
    m_factories.append(std::move(factory));
    m_help += help;
    if (!authFailedMessage.isEmpty()) {
        m_auth_failed_message = authFailedMessage;
    }
}

QList<CredentialProvider *> CredentialProviderRegistry::createProviders(QObject *parent) const {
    QList<CredentialProvider *> providers;
    for (const Factory &factory : m_factories) {
        CredentialProvider *provider = factory();
        if (provider) {
            provider->setParent(parent);
            providers.append(provider);
        }
    }
    return providers;
}

QString CredentialProviderRegistry::helpText() const {
    return m_help;
}

QString CredentialProviderRegistry::authenticationFailedMessage() const {
    return m_auth_failed_message;
}

CredentialProviderRegistrar::CredentialProviderRegistrar(CredentialProviderRegistry::Factory factory, const QString &help,
                                                         const QString &authFailedMessage) {
    CredentialProviderRegistry::instance().registerProvider(std::move(factory), help, authFailedMessage);
}
