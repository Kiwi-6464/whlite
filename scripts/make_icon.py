"""Draws the whlite logo and writes ui/logo.png, dist/whlite.ico data (as ui/whlite.res for the linker)."""
import io, os, struct
from PIL import Image, ImageDraw, ImageFilter

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = 1024


def squircle(n=5.0, inset=48):
    """superellipse mask, the shape Apple-style icons use"""
    import math
    ss = 2
    big = S * ss
    m = Image.new("L", (big, big), 0)
    r = big / 2 - inset * ss
    pts = []
    for k in range(720):
        a = 2 * math.pi * k / 720
        c, s = math.cos(a), math.sin(a)
        pts.append((big / 2 + r * math.copysign(abs(c) ** (2 / n), c), big / 2 + r * math.copysign(abs(s) ** (2 / n), s)))
    ImageDraw.Draw(m).polygon(pts, fill=255)
    return m.resize((S, S), Image.LANCZOS)


def logo():
    """flat graphite squircle with a white rounded 'w' and one accent dot, no gradients"""
    mask = squircle()
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    img.paste(Image.new("RGBA", (S, S), (22, 24, 31, 255)), (0, 0), mask)
    ss = 2
    big = Image.new("RGBA", (S * ss, S * ss), (0, 0, 0, 0))
    d = ImageDraw.Draw(big)
    w = 92 * ss
    pts = [(250, 372), (381, 668), (512, 430), (643, 668), (774, 372)]
    pts = [(x * ss, y * ss) for x, y in pts]
    d.line(pts, fill=(246, 247, 250, 255), width=w, joint="curve")
    for x, y in (pts[0], pts[-1]):
        d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=(246, 247, 250, 255))
    r = 34 * ss
    cx, cy = 512 * ss, 262 * ss
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(76, 141, 255, 255))   # the one accent: the island
    big = big.resize((S, S), Image.LANCZOS)
    img = Image.alpha_composite(img, big)
    return img


img = logo()
os.makedirs(os.path.join(root, "ui"), exist_ok=True)
img.resize((256, 256), Image.LANCZOS).save(os.path.join(root, "ui", "logo.png"))

sizes = [16, 24, 32, 48, 64, 128, 256]
pngs = []
for s in sizes:
    b = io.BytesIO()
    img.resize((s, s), Image.LANCZOS).save(b, "PNG")
    pngs.append(b.getvalue())


def res_entry(rtype, rid, data):
    hdr = struct.pack("<IIHHHHIHHII", len(data), 32, 0xFFFF, rtype, 0xFFFF, rid, 0, 0x1030, 0x0409, 0, 0)
    pad = (-len(data)) % 4
    return hdr + data + b"\0" * pad


out = b"\0" * 8 + struct.pack("<IIHHHHIHHII", 0, 32, 0xFFFF, 0, 0xFFFF, 0, 0, 0, 0, 0, 0)  # empty first entry
out = struct.pack("<IIHHHHIHHII", 0, 32, 0xFFFF, 0, 0xFFFF, 0, 0, 0, 0, 0, 0)
group = struct.pack("<HHH", 0, 1, len(sizes))
for i, (s, p) in enumerate(zip(sizes, pngs)):
    out += res_entry(3, i + 1, p)
    group += struct.pack("<BBBBHHIH", s % 256, s % 256, 0, 0, 1, 32, len(p), i + 1)
out += res_entry(14, 1, group)


def vnode(key, value=b"", children=b"", wtype=0, vlen=None):
    """one VS_VERSIONINFO node: header, key, value and children, every part aligned to 4 bytes"""
    k = (key + "\0").encode("utf-16le")
    head = struct.pack("<HHH", 0, len(value) if vlen is None else vlen, wtype) + k
    head += b"\0" * ((-len(head)) % 4)
    body = value + b"\0" * ((-len(value)) % 4 if children else 0) + children
    n = head + body
    return struct.pack("<H", len(n)) + n[2:]


def vstr(k, v):
    val = (v + "\0").encode("utf-16le")
    return vnode(k, val, b"", 1, len(val) // 2)


def version_info(desc):
    """Task Manager names a process after its FileDescription and puts processes with the same one into one group"""
    ffi = struct.pack("<IIIIIIIIIIIII", 0xFEEF04BD, 0x10000, 0x00010000, 0, 0x00010000, 0, 0x3F, 0, 0x4, 0x1, 0, 0, 0)
    strs = b"".join(pad_to4(x) for x in (vstr("CompanyName", "whlite"), vstr("FileDescription", desc), vstr("FileVersion", "1.0"),
                                         vstr("InternalName", "whlite"), vstr("OriginalFilename", "whlite.exe"), vstr("ProductName", "whlite"), vstr("ProductVersion", "1.0")))
    sfi = vnode("StringFileInfo", b"", vnode("040904B0", b"", strs))
    vfi = vnode("VarFileInfo", b"", vnode("Translation", struct.pack("<HH", 0x0409, 0x04B0)))
    return vnode("VS_VERSION_INFO", ffi, pad_to4(sfi) + vfi)


def pad_to4(b):
    return b + b"\0" * ((-len(b)) % 4)


vi = res_entry(16, 1, version_info("whlite"))
open(os.path.join(root, "src", "whlite.res"), "wb").write(out + vi)
open(os.path.join(root, "src", "mod.res"), "wb").write(out + vi)   # the tool exes get the same icon and name
for mid, nm in (("mac-dock", "Dock"), ("mac-island", "Island"), ("mac-launchpad", "Launchpad"), ("mac-widgets", "Widgets"), ("mac-wallpaper", "Wallpaper"), ("mac-stats", "Stats")):
    open(os.path.join(root, "src", "mod-" + mid + ".res"), "wb").write(out + res_entry(16, 1, version_info(nm)))   # row name inside the whlite group in Task Manager
print("ok", len(out) + len(vi))
