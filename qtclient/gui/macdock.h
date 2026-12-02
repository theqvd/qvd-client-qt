#ifndef MACDOCK_H
#define MACDOCK_H

#include <functional>

/**
 * Instala un manejador del evento "reabrir aplicacion" de macOS (clic en el icono del Dock, o en el de
 * Finder, con la app ya abierta) que ejecuta \a callback y despues deja que Qt haga lo suyo
 * (reabrir/mostrar ventanas). Debe llamarse con el bucle de eventos ya en marcha: AppKit instala el
 * suyo en finishLaunching y sobreescribiria uno anterior.
 */
void macInstallDockReopenHandler(std::function<void()> callback);

#endif // MACDOCK_H
