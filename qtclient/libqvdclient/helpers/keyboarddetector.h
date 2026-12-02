#ifndef KEYBOARDDETECTOR_H
#define KEYBOARDDETECTOR_H

#include <QString>
#include "qvdclient_global.h"


/**
 * @brief Detects the keyboard
 *
 * This is an OS-specific class.
 *
 * On \b{Linux} it requests the keyboard from the X server
 * On \b{Windows} it calls the WinAPI
 * On \b{macOS} it reads the current keyboard layout input source (Text Input Sources, Carbon) and maps it to
 * the XKB layout name ("pc105/es" for Spanish - ISO, as the Windows client sends "pc105/es"). It must be
 * called from the main thread. The X server used to look at (XQuartz) only reports empty/empty.
 */

class LIBQVDCLIENT_EXPORT KeyboardDetector
{
public:
    KeyboardDetector();
    static QString getKeyboardLayout();
};

#endif // KEYBOARDDETECTOR_H
