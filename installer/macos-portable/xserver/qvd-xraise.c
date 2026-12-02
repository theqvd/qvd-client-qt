/* qvd-xraise: trae al frente las ventanas de la sesion del servidor X propio de QVD Client y restaura las
 * minimizadas. Lo lanza el cliente (XServerLauncher::raiseActiveSession) cuando el usuario pulsa el icono
 * de QVD en el Dock. Hace lo que un "pager": envia _NET_ACTIVE_WINDOW al gestor de ventanas (quartz-wm), que
 * al enfocar una ventana minimizada la desminimiza, y pide a macOS que el servidor X pase a primer plano.
 * Compilar: cc -I$BREW/include -L$BREW/lib qvd-xraise.c -o qvd-xraise -lX11 -lAppleWM
 * Licencia: MIT. */
#include <stdio.h>
#include <stdlib.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/applewm.h>

static Atom wm_state, net_active;
static int sent;

static int has_wm_state(Display *d, Window w)
{
    Atom type; int fmt; unsigned long n, after; unsigned char *data = NULL;
    if (XGetWindowProperty(d, w, wm_state, 0, 2, False, wm_state, &type, &fmt, &n, &after, &data) == Success && data) {
        XFree(data);
        return type == wm_state;
    }
    return 0;
}

static void walk(Display *d, Window root, Window w, int depth)
{
    Window r, p, *kids = NULL; unsigned int n = 0, i;
    if (!XQueryTree(d, w, &r, &p, &kids, &n)) return;
    for (i = 0; i < n; i++) {           /* de abajo arriba: se conserva el orden de apilado */
        if (has_wm_state(d, kids[i])) {
            XEvent e = {0};
            e.xclient.type = ClientMessage;
            e.xclient.window = kids[i];
            e.xclient.message_type = net_active;
            e.xclient.format = 32;
            e.xclient.data.l[0] = 1;    /* origen: aplicacion */
            e.xclient.data.l[1] = CurrentTime;
            XSendEvent(d, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
            sent++;
        } else if (depth < 3) {
            walk(d, root, kids[i], depth + 1);
        }
    }
    if (kids) XFree(kids);
}

int main(void)
{
    Display *d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "qvd-xraise: no puedo abrir el display\n"); return 1; }
    wm_state = XInternAtom(d, "WM_STATE", False);
    net_active = XInternAtom(d, "_NET_ACTIVE_WINDOW", False);
    XAppleWMSetFrontProcess(d);
    walk(d, DefaultRootWindow(d), DefaultRootWindow(d), 0);
    XSync(d, False);
    XCloseDisplay(d);
    fprintf(stderr, "qvd-xraise: %d ventana(s)\n", sent);
    return 0;
}
