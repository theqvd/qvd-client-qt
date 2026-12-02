#ifndef CONFIGLOADER_H
#define CONFIGLOADER_H

#include <QObject>
#include <QSettings>

#include "qvdconnectionparameters.h"

class ConfigLoader {
   public:
    ConfigLoader();

    static QVDConnectionParameters *loadConnectionParameters();

    /**
     * @brief Seeds any QSettings::SystemScope key missing from the given
     * (UserScope) QSettings into its in-memory state.
     *
     * Works around qvd-client-qt#102: QSettings::setDefaultFormat(IniFormat)
     * (main.cpp) disables Qt's normal UserScope->SystemScope fallback
     * merging, so a system-wide .ini (e.g. /etc/xdg/<org>/<app>.conf) is
     * otherwise silently ignored.
     *
     * QSettings::setValue() only updates the in-memory map; it's not
     * flushed to disk until sync()/destruction. Call this once, right after
     * constructing @p settings and before any beginGroup()/value() calls,
     * so every subsequent read transparently sees the system value as if it
     * had been present in the user file all along. If the user's .ini is
     * read-only (the deployment model for a locked-down thin client), the
     * eventual disk sync of these seeded values simply fails silently --
     * nothing is ever actually written back to that file.
     *
     * CAVEAT (verified empirically): unlike Qt's real NativeFormat fallback
     * (which is read-only/transparent -- system values are never persisted
     * into the user scope), if the user's .ini IS writable, these seeded
     * values get flushed to it. Two independent triggers, not just one:
     *   1. @p settings itself going out of scope (its destructor calls
     *      sync()) -- happens for the UI group keys (settingsTabVisible
     *      etc.), which MainWindow::saveSettings() never re-writes.
     *   2. MainWindow::saveSettings() (called e.g. on Connect), which
     *      unconditionally re-writes every QVDConnectionParameters key from
     *      current UI state -- state that loadSettings() populated from the
     *      merged values. This is the more likely trigger in practice for
     *      the Connection group keys (host, timezone, audio_compression,
     *      etc.), since it fires on normal use, not just once at the first
     *      launch.
     * Either way, from that point on the user's file "contains" the key, so
     * a later change to the system-wide file won't reach that user anymore
     * -- the seed is a one-time copy, not a live merge. Acceptable for the
     * locked-down (read-only user .ini) deployment this was written for;
     * something to revisit if this is ever relied on for a writable-user-
     * file scenario where live updates to the system config are expected to
     * propagate.
     */
    static void mergeSystemScopeFallback(QSettings &settings);
};

#endif  // CONFIGLOADER_H
