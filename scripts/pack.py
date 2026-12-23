"""Builds dist/whlite-single.exe: whlite.exe + payload (runtime, mods, settings) from the installed folder."""
import os, struct, sys
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
inst = os.path.join(os.environ["LOCALAPPDATA"], "whlite")
exe = open(os.path.join(root, "dist", "whlite.exe"), "rb").read()
dll = open(os.path.join(root, "dist", "windhawk.dll"), "rb").read()
files = [("windhawk.dll", dll)]
for sub in ("mods", "settings"):
    for n in sorted(os.listdir(os.path.join(inst, sub))):
        if n.endswith(".bak") or n.startswith(("windows-11-", "taskbar-dock", "dynamic-island-for", "mac-")): continue   # leftovers of the removed Windhawk mods and the old tool exes
        if os.path.isdir(os.path.join(inst, sub, n)): continue
        files.append((sub + "\\" + n, open(os.path.join(inst, sub, n), "rb").read()))
files.append(("mods.cfg", open(os.path.join(inst, "mods.cfg"), "rb").read()))
st = os.path.join(inst, "storage")
for n in sorted(os.listdir(st)):
    if n.endswith(".values"):
        files.append(("storage\\" + n, open(os.path.join(st, n), "rb").read()))
sym = os.path.join(inst, "symbols")
for n in sorted(os.listdir(sym)) if os.path.isdir(sym) else []:
    if n.endswith(".txt"):
        files.append(("symbols\\" + n, open(os.path.join(sym, n), "rb").read()))
# own tool mods: exe, default settings (never overwrite the user's), default cfg entries
modsdist = os.path.join(root, "dist", "mods")
for n in sorted(os.listdir(modsdist)) if os.path.isdir(modsdist) else []:
    f = os.path.join(modsdist, n, "whlite.exe")   # every tool is called whlite.exe, in mods\<id>\
    if os.path.isfile(f):
        files.append(("mods\\" + n + "\\whlite.exe", open(f, "rb").read()))
dd = os.path.join(root, "ui", "defaults")
for n in sorted(os.listdir(dd)) if os.path.isdir(dd) else []:
    files.append(("settings\\" + n, open(os.path.join(dd, n), "rb").read()))
files.append(("mods.default.cfg", open(os.path.join(root, "mods", "mods.default.cfg"), "rb").read()))
for n in ("index.html", "schema.json", "lang.tsv", "logo.png"):
    files.append(("ui\\" + n, open(os.path.join(root, "ui", n), "rb").read()))
blob = struct.pack("<I", len(files))
for name, data in files:
    nb = name.encode()
    blob += struct.pack("<I", len(nb)) + nb + struct.pack("<Q", len(data)) + data
out = exe + blob + struct.pack("<Q", len(exe)) + b"WHLPAYLD"
dst = os.path.join(root, "dist", "whlite-single.exe")
open(dst, "wb").write(out)
print(dst, len(out), "bytes,", len(files), "files")
