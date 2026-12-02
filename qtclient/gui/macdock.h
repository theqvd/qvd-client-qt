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

/**
 * Saca el proceso de App Nap mientras viva. Durante una sesion la ventana del cliente queda oculta o tapada
 * por la del servidor X y macOS lo pasa a prioridad de segundo plano (PRI 4, temporizadores agrupados), pero
 * es este proceso el que cifra y reenvia todo el trafico NX entre nxproxy y el servidor.
 */
void macDisableAppNap();

#endif // MACDOCK_H
