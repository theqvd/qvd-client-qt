#include "passwordstore.h"

#include <QDebug>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dpapi.h>
#endif

#ifdef Q_OS_MACOS
#include <Security/Security.h>
#include <CoreFoundation/CoreFoundation.h>

// Elemento unico de tipo "contraseña generica" del llavero de inicio de sesion del usuario. El nombre
// de servicio se puede cambiar por entorno solo para pruebas.
static CFStringRef keychainService()
{
    static CFStringRef s = nullptr;
    if (!s) {
        const QByteArray over = qgetenv("QVD_KEYCHAIN_SERVICE");
        const QByteArray name = over.isEmpty() ? QByteArrayLiteral("com.theqvd.client") : over;
        s = CFStringCreateWithCString(nullptr, name.constData(), kCFStringEncodingUTF8);
    }
    return s;
}
static CFStringRef keychainAccount()
{
    return CFSTR("remembered-password");
}

static CFMutableDictionaryRef keychainQuery()
{
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(q, kSecAttrService, keychainService());
    CFDictionarySetValue(q, kSecAttrAccount, keychainAccount());
    return q;
}

static bool keychainStore(const QByteArray &plain)
{
    CFDataRef data = CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(plain.constData()), plain.size());
    CFMutableDictionaryRef q = keychainQuery();
    CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(attrs, kSecValueData, data);
    OSStatus st = SecItemUpdate(q, attrs);
    if (st == errSecItemNotFound) {
        CFDictionarySetValue(q, kSecValueData, data);
        CFDictionarySetValue(q, kSecAttrLabel, CFSTR("QVD Client"));
        st = SecItemAdd(q, nullptr);
    }
    CFRelease(attrs);
    CFRelease(q);
    CFRelease(data);
    if (st != errSecSuccess) {
        qWarning() << "Keychain: could not save the password, OSStatus" << static_cast<int>(st);
        return false;
    }
    return true;
}

static QString keychainLoad()
{
    CFMutableDictionaryRef q = keychainQuery();
    CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
    CFTypeRef result = nullptr;
    OSStatus st = SecItemCopyMatching(q, &result);
    CFRelease(q);
    if (st != errSecSuccess || !result) {
        qWarning() << "Keychain: could not read the saved password, OSStatus" << static_cast<int>(st) << "- ignoring it";
        return QString();
    }
    CFDataRef data = static_cast<CFDataRef>(result);
    QString pw = QString::fromUtf8(reinterpret_cast<const char *>(CFDataGetBytePtr(data)), static_cast<int>(CFDataGetLength(data)));
    CFRelease(result);
    return pw;
}

static void keychainDelete()
{
    CFMutableDictionaryRef q = keychainQuery();
    SecItemDelete(q);
    CFRelease(q);
}
#endif

static const QByteArray kDpapiPrefix = QByteArrayLiteral("dpapi:");
#ifdef Q_OS_MACOS
static const QByteArray kKeychainMarker = QByteArrayLiteral("keychain:v1");
#endif

QByteArray PasswordStore::protect(const QString &password) {
    if (password.isEmpty())
        return QByteArray();
    QByteArray plain = password.toUtf8();
#ifdef Q_OS_WIN
    DATA_BLOB in { static_cast<DWORD>(plain.size()), reinterpret_cast<BYTE *>(plain.data()) };
    DATA_BLOB out { 0, nullptr };
    if (!CryptProtectData(&in, L"QVD Client", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        qWarning() << "CryptProtectData failed, error" << GetLastError() << "-- password not saved";
        plain.fill('\0');
        return QByteArray();
    }
    QByteArray result = kDpapiPrefix + QByteArray(reinterpret_cast<const char *>(out.pbData), static_cast<int>(out.cbData)).toBase64();
    LocalFree(out.pbData);
    plain.fill('\0');
    return result;
#elif defined(Q_OS_MACOS)
    // La contraseña va al llavero; en el .ini solo queda la marca. Si el llavero falla no se guarda nada.
    const bool ok = keychainStore(plain);
    plain.fill('\0');
    return ok ? kKeychainMarker : QByteArray();
#else
    return plain.toBase64();
#endif
}

QString PasswordStore::unprotect(const QByteArray &stored, bool *legacy) {
    if (legacy)
        *legacy = false;
    if (stored.isEmpty())
        return QString();
#ifdef Q_OS_MACOS
    if (stored == kKeychainMarker)
        return keychainLoad();
#endif
    if (!stored.startsWith(kDpapiPrefix)) {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
        if (legacy)
            *legacy = true;   // Base64 antiguo: el llamante lo reescribe protegido (DPAPI / llavero)
#endif
        return QString::fromUtf8(QByteArray::fromBase64(stored));
    }
#ifdef Q_OS_WIN
    QByteArray blob = QByteArray::fromBase64(stored.mid(kDpapiPrefix.size()));
    DATA_BLOB in { static_cast<DWORD>(blob.size()), reinterpret_cast<BYTE *>(blob.data()) };
    DATA_BLOB out { 0, nullptr };
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        qWarning() << "CryptUnprotectData failed, error" << GetLastError() << "-- ignoring the saved password";
        return QString();
    }
    QString result = QString::fromUtf8(reinterpret_cast<const char *>(out.pbData), static_cast<int>(out.cbData));
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return result;
#else
    qWarning() << "Saved password is DPAPI-protected and can only be read on Windows -- ignoring it";
    return QString();
#endif
}

void PasswordStore::forget() {
#ifdef Q_OS_MACOS
    keychainDelete();
#endif
}
