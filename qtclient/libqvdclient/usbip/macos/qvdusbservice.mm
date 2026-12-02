#include "qvdusbservice.h"

#import <Foundation/Foundation.h>
#import <Security/Security.h>
#import <ServiceManagement/ServiceManagement.h>

#include <QDebug>

#include "qvd_usbipd_protocol.h"
#include "qvdusbipd_client_config.h"

namespace {

#if QVD_USBIPD_APPLE_DEVELOPMENT
// Build de pruebas que acepta un servicio firmado con Apple Development: sign-notarize.sh no lo firma
[[maybe_unused]] __attribute__((used)) const char kAppleDevelopmentMarker[] = QVD_USB_APPLE_DEVELOPMENT_MARKER;
#endif

#if QVD_USBIPD_DEV_BUILD
// Para que sign-notarize.sh reconozca y rechace este binario
[[maybe_unused]] __attribute__((used)) const char kDevBuildMarker[] = QVD_USB_DEV_BUILD_MARKER;

// TeamIdentifier de la firma de este proceso (vacio si es ad-hoc o no tiene)
QString ownTeamId() {
    QString team;
    SecCodeRef self = nullptr;
    if (SecCodeCopySelf(kSecCSDefaultFlags, &self) != errSecSuccess) return team;
    SecStaticCodeRef stat = nullptr;
    CFDictionaryRef info = nullptr;
    if (SecCodeCopyStaticCode(self, kSecCSDefaultFlags, &stat) == errSecSuccess &&
        SecCodeCopySigningInformation(stat, kSecCSSigningInformation, &info) == errSecSuccess && info != nullptr) {
        CFTypeRef t = CFDictionaryGetValue(info, kSecCodeInfoTeamIdentifier);
        if (t != nullptr && CFGetTypeID(t) == CFStringGetTypeID()) team = QString::fromCFString((CFStringRef)t);
    }
    if (info != nullptr) CFRelease(info);
    if (stat != nullptr) CFRelease(stat);
    CFRelease(self);
    return team;
}
#endif

NSString *const kPlistName = @"com.theqvd.client.usb.plist";

bool bundled() {
    NSString *plist = [[[NSBundle mainBundle] bundlePath]
        stringByAppendingPathComponent:[@"Contents/Library/LaunchDaemons" stringByAppendingPathComponent:kPlistName]];
    NSString *exe = [[[NSBundle mainBundle] bundlePath] stringByAppendingPathComponent:@"Contents/MacOS/qvd-usbipd"];
    NSFileManager *fm = [NSFileManager defaultManager];
    return [fm fileExistsAtPath:plist] && [fm isExecutableFileAtPath:exe];
}

bool osSupported() {
    if (@available(macOS 13.3, *)) {
        return true;
    }
    return false;
}

SMAppService *service() {
    return [SMAppService daemonServiceWithPlistName:kPlistName];
}

QvdUsbService::Status fromSM(SMAppServiceStatus s) {
    switch (s) {
        case SMAppServiceStatusNotRegistered:
            return QvdUsbService::Status::NotRegistered;
        case SMAppServiceStatusEnabled:
            return QvdUsbService::Status::Enabled;
        case SMAppServiceStatusRequiresApproval:
            return QvdUsbService::Status::RequiresApproval;
        case SMAppServiceStatusNotFound:
            return QvdUsbService::Status::NotFound;
    }
    return QvdUsbService::Status::NotFound;
}

QString describe(NSError *e) {
    if (e == nil) return QString();
    return QString::fromNSString([e localizedDescription]) + QStringLiteral(" (%1 %2)")
                                                                   .arg(QString::fromNSString([e domain]))
                                                                   .arg(long([e code]));
}

}  // namespace

namespace QvdUsbService {

bool devBuildRefused() {
#if QVD_USBIPD_DEV_BUILD
    static const bool refused = [] {
        const QString team = ownTeamId();
        if (!team.isEmpty()) {
            qCritical() << "[qvd-usbipd] DEVELOPMENT BUILD of the USB support signed by team" << team
                        << ": USB redirection disabled (development builds are only signed ad-hoc)";
            return true;
        }
        return false;
    }();
    return refused;
#else
    return false;
#endif
}

bool isAvailable() {
    return bundled() && osSupported() && !devBuildRefused();
}

Status status() {
    if (!bundled() || devBuildRefused()) return Status::NotBundled;
    if (!osSupported()) return Status::UnsupportedOS;
    @autoreleasepool {
        return fromSM([service() status]);
    }
}

const char *statusName(Status s) {
    switch (s) {
        case Status::NotBundled:
            return "not-bundled";
        case Status::UnsupportedOS:
            return "unsupported-os";
        case Status::NotRegistered:
            return "not-registered";
        case Status::RequiresApproval:
            return "requires-approval";
        case Status::Enabled:
            return "enabled";
        case Status::NotFound:
            return "not-found";
    }
    return "?";
}

Status registerService(QString *error) {
    const Status before = status();
    if (before != Status::NotRegistered && before != Status::NotFound) {
        return before;
    }
    @autoreleasepool {
        NSError *e = nil;
        SMAppService *svc = service();
        if (![svc registerAndReturnError:&e]) {
            // Error 1 "Operation not permitted" + requiresApproval es lo normal
            // la primera vez: el usuario tiene que permitirlo en Ajustes.
            if (error != nullptr) *error = describe(e);
            qInfo() << "[qvd-usbipd] SMAppService register:" << describe(e);
        }
        const Status after = fromSM([svc status]);
        qInfo() << "[qvd-usbipd] USB service status after register:" << statusName(after);
        return after;
    }
}

bool unregisterService(QString *error) {
    const Status before = status();
    if (before == Status::NotBundled || before == Status::UnsupportedOS || before == Status::NotRegistered) {
        return true;
    }
    @autoreleasepool {
        NSError *e = nil;
        SMAppService *svc = service();
        if (![svc unregisterAndReturnError:&e]) {
            if (error != nullptr) *error = describe(e);
            qWarning() << "[qvd-usbipd] SMAppService unregister:" << describe(e);
        }
        return fromSM([svc status]) == Status::NotRegistered;
    }
}

void openSystemSettings() {
    [SMAppService openSystemSettingsLoginItems];
}

}  // namespace QvdUsbService
