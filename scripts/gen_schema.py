"""Builds ui/schema.json (+ ui/defaults/<id>.txt for our own mods) from the mod sources (settings YAML + metadata)."""
import json, os, re, sys
import yaml

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = os.path.join(root, "backup", "ModsSource")
modsdir = os.path.join(root, "mods")
out = os.path.join(root, "ui", "schema.json")

# Which process hosts each imported Windhawk mod; our own mods ("tool") are standalone exes.
HOST = {
    "invisible-borders": "native",
    "dynamic-island-for-windows": "island",
    "taskbar-dock-animation": "shell",
    "windows-11-taskbar-styler": "shell",
    "windows-11-start-menu-styler": "shell",
}


def meta(text, key):
    m = re.search(r"^//\s*@%s\s+(.*)$" % re.escape(key), text, re.M)
    return m.group(1).strip() if m else ""


def flatten(items, prefix, groupname, acc):
    for item in items:
        if not isinstance(item, dict):
            continue
        keys = [k for k in item if not str(k).startswith("$")]
        if not keys:
            continue
        key = keys[0]
        val = item[key]
        full = prefix + str(key)
        if isinstance(val, list):
            if val and all(isinstance(v, dict) for v in val) and any(
                not str(k).startswith("$") for v in val for k in v
            ) and not any("$name" in v for v in val):
                # array of objects / values, e.g. controlStyles[%d].target: kept as is
                acc.append({"key": full, "type": "array", "name": item.get("$name", full), "group": groupname})
            elif val and all(isinstance(v, dict) for v in val):
                flatten(val, full + ".", str(key), acc)
            else:
                acc.append({"key": full, "type": "array", "name": item.get("$name", full), "group": groupname})
            continue
        entry = {
            "key": full,
            "name": str(item.get("$name", full)),
            "description": " ".join(str(item.get("$description", "")).split()),
            "group": groupname,
            "default": val,
        }
        for k in ("min", "max", "step"):
            if "$" + k in item:
                entry[k] = item["$" + k]
        opts = item.get("$options")
        if opts:
            entry["type"] = "select"
            entry["options"] = [[str(list(o.keys())[0]), " ".join(str(list(o.values())[0]).split())] for o in opts]
            entry["default"] = str(val)
        elif isinstance(val, bool):
            entry["type"] = "bool"
        elif isinstance(val, int):
            entry["type"] = "int"
        else:
            entry["type"] = "text"
            entry["default"] = "" if val is None else str(val)
        acc.append(entry)


def esc(s):
    return s.replace("\\", "\\\\").replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t")


def sources():
    for fn in sorted(os.listdir(src)):
        if fn.endswith(".wh.cpp") and fn.startswith("invisible-borders"):   # the only imported Windhawk mod we still ship
            yield os.path.join(src, fn), False
    for d in sorted(os.listdir(modsdir)):
        f = os.path.join(modsdir, d, "main.cpp")
        if os.path.exists(f):
            yield f, True


mods = []
os.makedirs(os.path.join(root, "ui", "defaults"), exist_ok=True)
for path, own in sources():
    text = open(path, encoding="utf-8").read()
    mid = meta(text, "id")
    m = re.search(r"==WindhawkModSettings==\s*/\*(.*?)\*/", text, re.S)
    settings = []
    if m:
        data = yaml.safe_load(m.group(1)) or []
        flatten(data, "", "", settings)
    if own:
        lines = []
        for st in settings:
            if st["type"] == "array":
                continue
            if st["type"] in ("text", "select"):
                lines.append("%s\ts\t%s" % (esc(st["key"]), esc(str(st["default"]))))
            elif st["type"] == "bool":
                lines.append("%s\ti\t%d" % (esc(st["key"]), int(bool(st["default"]))))
            else:
                lines.append("%s\ti\t%d" % (esc(st["key"]), int(st["default"])))
        with open(os.path.join(root, "ui", "defaults", mid + ".txt"), "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines) + "\n")
    mods.append({
        "id": mid,
        "name": meta(text, "name"),
        "description": meta(text, "description"),
        "version": meta(text, "version"),
        "author": meta(text, "author"),
        "host": "tool" if own else HOST.get(mid, "shell"),
        "settings": settings,
    })

os.makedirs(os.path.dirname(out), exist_ok=True)
json.dump(mods, open(out, "w", encoding="utf-8"), ensure_ascii=False, indent=1)
print(out, len(mods), "mods,", sum(len(m["settings"]) for m in mods), "settings")
