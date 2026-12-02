#include "keyboarddetector.h"
#include <QDebug>


#if defined(USE_LIB_X11_KEYBOARD_DETECTION) && !defined(Q_OS_MACOS)
//Q_OS_UNIX
#include <X11/Xlib.h>
#include <X11/Intrinsic.h>
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/extensions/XKBrules.h>
#endif

#ifdef Q_OS_WIN32
#include <Windows.h>
#include <tchar.h>
#include <string>
#endif

KeyboardDetector::KeyboardDetector()
{

}


static QString getNext(unsigned char *buf, int *pos, int max_len) {
    if ( *pos == max_len-1)
        return QString();

    QString ret = QString((char*) &buf[*pos]);

    while( buf[*pos] != '\0' && *pos < max_len+1)
        (*pos)++;


    // Skip past the \0
    (*pos)++;

    return ret;
}

#ifdef Q_OS_WIN32
QString tchar_to_qstring(const TCHAR *str) {
    QString ret;

#ifdef UNICODE
    ret = QString::fromStdWString(std::wstring(str));
#else
    ret = QString::fromStdString(std::string(str));
#endif

    return ret;
}


QString get_windows_error() {
    DWORD err = GetLastError();
    LPVOID msgbuf;


    FormatMessage(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPTSTR)&msgbuf, 0, NULL );
    return tchar_to_qstring((TCHAR*)msgbuf);
}
#endif

#ifdef Q_OS_MACOS
#include <Carbon/Carbon.h>   // Text Input Sources (TIS)
#include <QHash>
#include <QStringList>

static QString cfString(CFStringRef s)
{
    if (!s) return QString();
    char buf[256];
    if (CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8)) {
        return QString::fromUtf8(buf);
    }
    return QString();
}

// Distribucion de teclado de macOS -> nombre de distribucion XKB (lo que espera el servidor en
// "qvd.client.keyboard=pc105/<distribucion>", igual que el cliente de Windows: modelo pc105).
static QString macKeyboardLayout()
{
    static const QHash<QString, QString> by_id{
        {"Spanish", "es"}, {"Spanish-ISO", "es"}, {"Catalan", "es"}, {"LatinAmerican", "latam"},
        {"US", "us"}, {"ABC", "us"}, {"USInternational-PC", "us"}, {"Colemak", "us"}, {"Dvorak", "us"},
        {"Australian", "us"}, {"British", "gb"}, {"British-PC", "gb"}, {"Irish", "ie"}, {"IrishExtended", "ie"},
        {"German", "de"}, {"Austrian", "at"}, {"Swiss", "ch"}, {"SwissFrench", "ch"}, {"SwissGerman", "ch"},
        {"French", "fr"}, {"French-PC", "fr"}, {"Belgian", "be"}, {"Canadian-CSA", "ca"}, {"Canadian", "ca"},
        {"Italian", "it"}, {"Italian-Pro", "it"}, {"Portuguese", "pt"}, {"Brazilian", "br"}, {"Brazilian-ABNT2", "br"},
        {"Dutch", "nl"}, {"Swedish", "se"}, {"Swedish-Pro", "se"}, {"Norwegian", "no"}, {"Danish", "dk"},
        {"Finnish", "fi"}, {"Russian", "ru"}, {"RussianWin", "ru"}, {"Polish", "pl"}, {"PolishPro", "pl"},
        {"Czech", "cz"}, {"Turkish", "tr"}, {"Turkish-QWERTY-PC", "tr"}, {"Japanese", "jp"}, {"Hungarian", "hu"},
        {"Greek", "gr"}, {"Ukrainian", "ua"}, {"Romanian", "ro"},
    };
    static const QHash<QString, QString> by_lang{
        {"en", "us"}, {"ja", "jp"}, {"sv", "se"}, {"da", "dk"}, {"nb", "no"}, {"cs", "cz"}, {"el", "gr"},
        {"uk", "ua"}, {"ko", "kr"}, {"zh", "cn"},
    };
    QString layout = "us";
    TISInputSourceRef src = TISCopyCurrentKeyboardLayoutInputSource();
    if (!src) {
        qWarning() << "TISCopyCurrentKeyboardLayoutInputSource returned null, using pc105/us";
        return "pc105/" + layout;
    }
    QString id = cfString(static_cast<CFStringRef>(TISGetInputSourceProperty(src, kTISPropertyInputSourceID)));
    QString lang;
    CFArrayRef langs = static_cast<CFArrayRef>(TISGetInputSourceProperty(src, kTISPropertyInputSourceLanguages));
    if (langs && CFArrayGetCount(langs) > 0) {
        lang = cfString(static_cast<CFStringRef>(CFArrayGetValueAtIndex(langs, 0))).section('-', 0, 0);
    }
    CFRelease(src);
    const QString name = id.section('.', -1);
    if (by_id.contains(name)) {
        layout = by_id.value(name);
    } else if (!lang.isEmpty()) {
        layout = by_lang.value(lang, lang);
    }
    qInfo() << "macOS keyboard layout input source:" << id << "language:" << lang << "-> XKB layout:" << layout;
    return "pc105/" + layout;
}
#endif

QString KeyboardDetector::getKeyboardLayout() {
#ifdef Q_OS_MACOS
    // El servidor X de macOS (XQuartz) usa códigos de tecla propios del Mac: un mapa XKB de PC
    // (pc105/es) aplicado en nxagent desordena el teclado (Borrar -> coma, Control -> 8). "query"
    // hace que nxagent copie el mapa del servidor X local, como hacía el cliente NX para macOS.
    // La distribución detectada solo se registra en el log.
    macKeyboardLayout();
    return "query";
#endif
#if defined(USE_LIB_X11_KEYBOARD_DETECTION) && !defined(Q_OS_MACOS)
    Display *disp = nullptr;

     int format;
     unsigned long nitems, bytes_after;
     unsigned char *prop = nullptr;
     Atom xkb_rules_name, type;

     qInfo() << "Connecting to X11 display";
     disp = XOpenDisplay(nullptr);

     if (!disp) {
         qCritical() << "Failed to open X11 display";
         return QString();
     }

     qInfo() << "Getting atom";
     xkb_rules_name = XInternAtom (disp, _XKB_RF_NAMES_PROP_ATOM, TRUE);
     if (xkb_rules_name == None) {
         qCritical() <<  "Could not get XKB rules atom";
         return QString();
     }


     qInfo() << "Getting property";
     if ( XGetWindowProperty(disp, DefaultRootWindow(disp), xkb_rules_name, 0, _XKB_RF_NAMES_PROP_MAXLEN, FALSE, XA_STRING,
                        &type, &format, &nitems, &bytes_after, &prop) != Success) {
         qWarning() << "Could not get _KXB_RF_NAMES_PROP_ATOM";
         XCloseDisplay(disp);
         return QString();
     }

     int pos = 0;

     QString rules   = getNext(prop, &pos, _XKB_RF_NAMES_PROP_MAXLEN);
     QString model   = getNext(prop, &pos, _XKB_RF_NAMES_PROP_MAXLEN);
     QString layouts = getNext(prop, &pos, _XKB_RF_NAMES_PROP_MAXLEN);
     QString variant = getNext(prop, &pos, _XKB_RF_NAMES_PROP_MAXLEN);
     QString options = getNext(prop, &pos, _XKB_RF_NAMES_PROP_MAXLEN);

     QStringList layout_list = layouts.split(",");
     QString layout;

     if ( layout_list.length() > 0 )
         layout = layout_list[0];

     qInfo() << "Rules  : " << rules;
     qInfo() << "Model  : " << model;
     qInfo() << "Layouts: " << layouts;
     qInfo() << "Layout : " << layout;
     qInfo() << "Variant: " << variant;
     qInfo() << "Options: " << options;

     XCloseDisplay(disp);

     qDebug() << "Returning detected layout: '" << model << "/" << layout << "'";
     return model + "/" + layout;
#endif
#ifdef Q_OS_WIN32
     TCHAR buf[KL_NAMELENGTH];
     TCHAR locale_name_buf[255];

     QString layout = "pc105/en";


     GetKeyboardLayoutName(buf);

     qDebug() << "Keyboard layout: " << buf;

     QString layout_id_str = tchar_to_qstring(buf+2); // skip past 0x
     bool ret;
     uint layout_id = layout_id_str.toUInt(&ret, 16);

     if ( ret ) {
         qDebug() << "Numeric id: " << layout_id;

         int gli_ret = GetLocaleInfo(layout_id, LOCALE_SISO639LANGNAME, locale_name_buf, sizeof(locale_name_buf) );
         if ( gli_ret != 0 ) {
             layout = tchar_to_qstring(locale_name_buf);
             qDebug() << "GetLocaleInfo returned '" << layout << "'";

             layout = "pc105/" + layout.toLower();
         } else {
             qCritical() << "GetLocaleInfo failed with error '" << gli_ret << "(" << get_windows_error() << "'. Can't determine keyboard layout.";
         }

     } else {
         qCritical() << "Failed to convert layout ID " << layout_id_str << " to uint";
     }


     qInfo() << "Final keyboard layout: " << layout;

     return layout;
#endif

     qInfo() << "No keyboard detection code built in, falling back to empty answer";
     return "empty/empty";
}
