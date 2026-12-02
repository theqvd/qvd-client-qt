/* qvd-xlocaluser: autoriza en el servidor X propio (DISPLAY/XAUTHORITY del entorno) solo al usuario
 * local actual (xhost +si:localuser:<usuario>). nxagent se lanza en el servidor QVD sin cookie, así que
 * nxproxy no puede presentar una; con -nolisten tcp y esta entrada, solo los procesos de este usuario
 * por el socket unix pueden conectar. Equivale a "xhost +si:localuser:$USER" sin depender de xhost. */
#include <X11/Xlib.h>
#include <pwd.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    struct passwd *pw = getpwuid(getuid());
    if (!pw) { fprintf(stderr, "qvd-xlocaluser: sin usuario\n"); return 2; }
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) { fprintf(stderr, "qvd-xlocaluser: no se puede abrir el display\n"); return 1; }
    const char *type = "localuser";
    size_t tl = strlen(type), ul = strlen(pw->pw_name);
    XServerInterpretedAddress si; si.typelength = (int)tl; si.type = (char *)type; si.valuelength = (int)ul; si.value = pw->pw_name;
    XHostAddress ha = { FamilyServerInterpreted, (int)sizeof(si), (char *)&si };
    XAddHost(dpy, &ha);
    XSync(dpy, False);
    XCloseDisplay(dpy);
    printf("qvd-xlocaluser: autorizado localuser:%s\n", pw->pw_name);
    return 0;
}
