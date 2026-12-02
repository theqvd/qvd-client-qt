#!/usr/bin/env python3
"""Copia a <Frameworks> las dylibs de DEPS_PREFIX (build-deps.sh) de las que dependen los Mach-O dados (cierre
transitivo), las reescribe a @rpath/<nombre> y anade a cada ejecutable el rpath relativo indicado.
Uso: bundle-dylibs.py <Frameworks> <rpath_relativo>=<ejecutable> ...   (p.ej. @executable_path/../Frameworks=app/Contents/MacOS/xauth)
     bundle-dylibs.py --prune <App>   quita de Frameworks las dylibs que no pide nadie y comprueba que toda
                                      referencia @rpath/@executable_path/@loader_path tiene su fichero en la app
Las dylibs ya presentes en Frameworks (p.ej. por macdeployqt) se reutilizan. Una dependencia de Homebrew u otra
ruta absoluta que no sea del sistema es un error: lo que va en la app sale de DEPS_PREFIX (macOS 13.0)."""
import os, shutil, subprocess, sys, glob

DEPS = os.path.realpath(os.environ["DEPS_PREFIX"]) if "DEPS_PREFIX" in os.environ else None
SYSTEM = ("/usr/lib/", "/System/")

def otool(path):
    out = subprocess.run(["otool", "-L", path], capture_output=True, text=True, check=True).stdout.splitlines()[1:]
    return [l.split()[0] for l in out]

def own_id(path):
    out = subprocess.run(["otool", "-D", path], capture_output=True, text=True).stdout.splitlines()
    return out[1].strip() if len(out) > 1 else None

def run(*a):
    subprocess.run(a, check=True, capture_output=True)

def is_macho(path):
    with open(path, "rb") as f:
        return f.read(4) in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe", b"\xce\xfa\xed\xfe")

if sys.argv[1] == "--prune":
    app = sys.argv[2]; fw = os.path.join(app, "Contents", "Frameworks")
    files = [os.path.join(d, n) for d, _, ns in os.walk(app) for n in ns]
    files = [f for f in files if not os.path.islink(f) and is_macho(f)]
    refs = {f: [d for d in otool(f) if d != own_id(f)] for f in files}
    while True:
        wanted = {os.path.basename(d) for f, ds in refs.items() for d in ds}
        gone = [f for f in refs if os.path.dirname(f) == fw and f.endswith(".dylib") and os.path.basename(f) not in wanted]
        if not gone:
            break
        for f in gone:
            print("sin uso, fuera:", os.path.basename(f)); os.remove(f); del refs[f]
    have = {os.path.basename(f) for f in refs}
    bad = [(f, d) for f, ds in refs.items() for d in ds if d.startswith("@") and os.path.basename(d) not in have]
    for f, d in bad:
        print(f"ERROR: {os.path.relpath(f, app)} pide {d}, que no esta en la app")
    sys.exit(1 if bad else 0)

fw = sys.argv[1]
if not DEPS:
    sys.exit("falta DEPS_PREFIX")

def resolve(dep, requester):
    """ruta real en DEPS_PREFIX de una dependencia, o None si ya es relativa al bundle/sistema"""
    if dep.startswith(SYSTEM) or dep.startswith("@executable_path") or dep.startswith("@loader_path"):
        return None
    if dep.startswith("@rpath/"):
        name = dep[len("@rpath/"):]
        if os.path.exists(os.path.join(fw, name)):
            return None
        c = glob.glob(f"{DEPS}/lib/{name}") + glob.glob(f"{DEPS}/lib/*/{name}")
        if not c:
            sys.exit(f"no encuentro {dep} en DEPS_PREFIX (pedida por {requester})")
        return os.path.realpath(c[0])
    real = os.path.realpath(dep)
    if real.startswith(DEPS + "/"):
        return real
    sys.exit(f"dependencia fuera de DEPS_PREFIX en {requester}: {dep}")

queue = []
for spec in sys.argv[2:]:
    rp, exe = spec.split("=", 1)
    queue.append((exe, rp))
seen = set()
while queue:
    f, rp = queue.pop()
    if f in seen:
        continue
    seen.add(f)
    me = own_id(f)
    for dep in otool(f):
        if dep == me:
            continue
        real = resolve(dep, f)
        if real is None:
            continue
        name = os.path.basename(dep)   # el nombre del install name (libX11.6.dylib)
        dest = os.path.join(fw, name)
        if not os.path.exists(dest):
            shutil.copy2(real, dest)
            os.chmod(dest, 0o755)
            run("install_name_tool", "-id", f"@rpath/{name}", dest)
            queue.append((dest, "@loader_path"))
        run("install_name_tool", "-change", dep, f"@rpath/{name}", f)
    rpaths = subprocess.run(["otool", "-l", f], capture_output=True, text=True).stdout
    if f"path {rp} " not in rpaths:
        run("install_name_tool", "-add_rpath", rp, f)

# Las dylibs que dejo macdeployqt se referencian entre si como @executable_path/../Frameworks/x: eso solo
# vale para ejecutables de Contents/MacOS. Se pasan a @rpath/x para que carguen tambien desde el bundle
# auxiliar del servidor X (Contents/Helpers/QVD X Server.app/Contents/MacOS).
PREFIX = "@executable_path/../Frameworks/"
for lib in glob.glob(os.path.join(fw, "*.dylib")):
    for dep in otool(lib):
        if dep.startswith(PREFIX):
            run("install_name_tool", "-change", dep, "@rpath/" + dep[len(PREFIX):], lib)
