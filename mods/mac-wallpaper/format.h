// Wallpaper Engine file formats: a small JSON reader, the scene.pkg container, LZ4 and DXT decoding, and .tex textures.
// Included by main.cpp (one translation unit); needs Rel() and the WIC headers from there.
#pragma once

// ---- scene wallpapers: scene.pkg holds a scene.json with layers; they are composed once into one picture (no effects, no motion) ----------
struct JV { char t = 0; double n = 0; std::string s; std::vector<std::pair<std::string, JV>> o; std::vector<JV> a; };   // t: n number, s string, o object, a array, b bool, 0 null
struct JParse {
    const char* p; const char* e;
    void ws() { while (p < e && (unsigned char)*p <= ' ') p++; }
    bool str(std::string& out) {
        out.clear(); if (p >= e || *p != '"') return false; p++;
        while (p < e && *p != '"') {
            if (*p == '\\' && p + 1 < e) {
                p++; char c = *p++;
                if (c == 'n') out += '\n'; else if (c == 't') out += '\t';
                else if (c == 'u' && p + 4 <= e) {
                    unsigned v = (unsigned)strtoul(std::string(p, 4).c_str(), nullptr, 16); p += 4;
                    if (v < 0x80) out += (char)v; else if (v < 0x800) { out += (char)(0xC0 | v >> 6); out += (char)(0x80 | (v & 63)); }
                    else { out += (char)(0xE0 | v >> 12); out += (char)(0x80 | ((v >> 6) & 63)); out += (char)(0x80 | (v & 63)); }
                } else out += c;
            } else out += *p++;
        }
        if (p < e) p++;
        return true;
    }
    bool val(JV& v, int depth = 0) {
        ws(); if (p >= e || depth > 64) return false;
        if (*p == '{') {
            v.t = 'o'; p++;
            for (;;) {
                ws(); if (p < e && *p == '}') { p++; return true; }
                std::string k; if (!str(k)) return false; ws(); if (p >= e || *p != ':') return false; p++;
                v.o.emplace_back(k, JV()); if (!val(v.o.back().second, depth + 1)) return false;
                ws(); if (p < e && *p == ',') p++;
            }
        }
        if (*p == '[') {
            v.t = 'a'; p++;
            for (;;) { ws(); if (p < e && *p == ']') { p++; return true; } v.a.emplace_back(); if (!val(v.a.back(), depth + 1)) return false; ws(); if (p < e && *p == ',') p++; }
        }
        if (*p == '"') { v.t = 's'; return str(v.s); }
        if (e - p >= 4 && !strncmp(p, "true", 4)) { v.t = 'b'; v.n = 1; p += 4; return true; }
        if (e - p >= 5 && !strncmp(p, "false", 5)) { v.t = 'b'; v.n = 0; p += 5; return true; }
        if (e - p >= 4 && !strncmp(p, "null", 4)) { v.t = 0; p += 4; return true; }
        char* end = nullptr; v.n = strtod(p, &end); if (end == p) return false;
        v.t = 'n'; p = end; return true;
    }
};
const JV* JGet(const JV* v, const char* k) { if (!v || v->t != 'o') return nullptr; for (auto& kv : v->o) if (kv.first == k) return &kv.second; return nullptr; }
const JV* JVal(const JV* v) { if (v && v->t == 'o') if (const JV* x = JGet(v, "value")) return x; return v; }   // animated or scripted values keep the plain one in "value"
double JNum(const JV* v, double d) { v = JVal(v); if (!v) return d; if (v->t == 'n' || v->t == 'b') return v->n; if (v->t == 's') return atof(v->s.c_str()); return d; }
int JVec(const JV* v, double* o, int n) { v = JVal(v); if (!v || v->t != 's') return 0; const char* c = v->s.c_str(); int i = 0; for (; i < n; i++) { char* e; o[i] = strtod(c, &e); if (e == c) break; c = e; } return i; }
std::string JStr(const JV* v) { v = JVal(v); return v && v->t == 's' ? v->s : std::string(); }

struct Pkg {
    HANDLE f = INVALID_HANDLE_VALUE, m = nullptr; const unsigned char* b = nullptr; size_t size = 0, data = 0;
    struct E { std::string name; size_t off, sz; }; std::vector<E> ents;
    bool Open(const std::wstring& path) {
        f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr); if (f == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER z; if (!GetFileSizeEx(f, &z) || z.QuadPart < 16) return false; size = (size_t)z.QuadPart;
        m = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr); if (!m) return false;
        b = (const unsigned char*)MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0); if (!b) return false;
        auto u32 = [&](size_t o) { return o + 4 <= size ? *(const unsigned*)(b + o) : 0u; };
        size_t p = 0; unsigned n = u32(p); if (n > 32) return false; p += 4 + n;
        unsigned cnt = u32(p); p += 4; if (cnt > 100000) return false;
        for (unsigned i = 0; i < cnt; i++) {
            unsigned l = u32(p); p += 4; if (l > 1024 || p + l + 8 > size) return false;
            E e; e.name.assign((const char*)b + p, l); p += l; e.off = u32(p); e.sz = u32(p + 4); p += 8; ents.push_back(std::move(e));
        }
        data = p; return true;
    }
    const unsigned char* Find(const std::string& nm, size_t& sz) {
        for (auto& e : ents) if (!_stricmp(e.name.c_str(), nm.c_str()) && data + e.off + e.sz <= size) { sz = e.sz; return b + data + e.off; }
        return nullptr;
    }
    bool Json(const std::string& nm, JV& out) {
        size_t sz; const unsigned char* d = Find(nm, sz); if (!d) return false;
        std::string s((const char*)d, sz); JParse jp{ s.c_str(), s.c_str() + s.size() }; return jp.val(out);
    }
    ~Pkg() { if (b) UnmapViewOfFile(b); if (m) CloseHandle(m); if (f != INVALID_HANDLE_VALUE) CloseHandle(f); }
};

int Lz4(const unsigned char* s, size_t sn, unsigned char* d, size_t dn) {   // one LZ4 block
    size_t i = 0, o = 0;
    while (i < sn) {
        unsigned t = s[i++]; size_t lit = t >> 4;
        if (lit == 15) { unsigned char c; do { if (i >= sn) return -1; c = s[i++]; lit += c; } while (c == 255); }
        if (i + lit > sn || o + lit > dn) return -1;
        memcpy(d + o, s + i, lit); i += lit; o += lit;
        if (i >= sn) break;
        if (i + 2 > sn) return -1;
        size_t off = s[i] | (size_t)s[i + 1] << 8; i += 2; if (!off || off > o) return -1;
        size_t ml = t & 15; if (ml == 15) { unsigned char c; do { if (i >= sn) return -1; c = s[i++]; ml += c; } while (c == 255); }
        ml += 4; if (o + ml > dn) return -1;
        for (size_t k = 0; k < ml; k++, o++) d[o] = d[o - off];
    }
    return (int)o;
}

void Bc(const unsigned char* s, int w, int h, int kind, unsigned* out) {   // DXT1 (1), DXT3 (3), DXT5 (5) to BGRA
    int bw = (w + 3) / 4, bh = (h + 3) / 4, bs = kind == 1 ? 8 : 16;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
        const unsigned char* b = s + ((size_t)by * bw + bx) * bs; unsigned char al[16]; memset(al, 255, 16);
        if (kind == 3) for (int i = 0; i < 16; i++) al[i] = ((b[i / 2] >> ((i & 1) * 4)) & 15) * 17;
        else if (kind == 5) {
            int a0 = b[0], a1 = b[1], tb[8]; tb[0] = a0; tb[1] = a1;
            if (a0 > a1) for (int i = 1; i < 7; i++) tb[i + 1] = ((7 - i) * a0 + i * a1) / 7;
            else { for (int i = 1; i < 5; i++) tb[i + 1] = ((5 - i) * a0 + i * a1) / 5; tb[6] = 0; tb[7] = 255; }
            unsigned long long bits = 0; for (int i = 0; i < 6; i++) bits |= (unsigned long long)b[2 + i] << (8 * i);
            for (int i = 0; i < 16; i++) al[i] = (unsigned char)tb[(bits >> (3 * i)) & 7];
        }
        const unsigned char* c = b + (kind == 1 ? 0 : 8);
        unsigned c0 = c[0] | c[1] << 8, c1 = c[2] | c[3] << 8, idx = c[4] | c[5] << 8 | c[6] << 16 | (unsigned)c[7] << 24;
        int col[4][4];
        auto ex = [](unsigned v, int* o) { o[0] = ((v >> 11) & 31) * 255 / 31; o[1] = ((v >> 5) & 63) * 255 / 63; o[2] = (v & 31) * 255 / 31; };
        ex(c0, col[0]); ex(c1, col[1]);
        for (int k = 0; k < 3; k++) col[0][k] = col[0][k], col[3][k] = 0;
        bool four = c0 > c1 || kind != 1;
        for (int k = 0; k < 3; k++) {
            if (four) { col[2][k] = (2 * col[0][k] + col[1][k]) / 3; col[3][k] = (col[0][k] + 2 * col[1][k]) / 3; }
            else { col[2][k] = (col[0][k] + col[1][k]) / 2; col[3][k] = 0; }
        }
        for (int py = 0; py < 4; py++) for (int px = 0; px < 4; px++) {
            int x = bx * 4 + px, y = by * 4 + py; if (x >= w || y >= h) continue;
            int i = py * 4 + px, ci = (idx >> (2 * i)) & 3; unsigned a = al[i]; if (kind == 1 && !four && ci == 3) a = 0;
            out[(size_t)y * w + x] = a << 24 | (unsigned)col[ci][0] << 16 | (unsigned)col[ci][1] << 8 | (unsigned)col[ci][2];
        }
    }
}

// the picture in a .tex file as a WIC source in premultiplied BGRA (mip 0 only)
IWICBitmapSource* TexSource(IWICImagingFactory* wic, Pkg& pk, const std::string& file) {
    size_t sz; const unsigned char* t = pk.Find(file, sz); if (!t || sz < 80 || memcmp(t, "TEXV", 4)) return nullptr;
    auto i32 = [&](size_t o) { return o + 4 <= sz ? *(const int*)(t + o) : 0; };
    size_t p = 18; int format = i32(p), imgW = i32(p + 16), imgH = i32(p + 20); p += 28;
    if (p + 9 > sz || memcmp(t + p, "TEXB", 4)) return nullptr;
    int ver = atoi(std::string((const char*)t + p + 4, 4).c_str()); p += 9;
    int count = i32(p); p += 4; int ifmt = -1, mp4 = 0;
    if (ver >= 3) { ifmt = i32(p); p += 4; }
    if (ver >= 4) { mp4 = i32(p); p += 4; }
    if (count < 1 || mp4) return nullptr;
    int mips = i32(p); p += 4; if (mips < 1) return nullptr;
    int mw = i32(p), mh = i32(p + 4); p += 8; int lz = 0, dsz = 0;
    if (ver >= 3) { lz = i32(p); dsz = i32(p + 4); p += 8; }
    int csz = i32(p); p += 4; if (csz <= 0 || mw <= 0 || mh <= 0 || p + (size_t)csz > sz) return nullptr;
    const unsigned char* data = t + p; std::vector<unsigned char> raw;
    if (lz) { if (dsz <= 0 || dsz > (1 << 29)) return nullptr; raw.resize(dsz); if (Lz4(data, csz, raw.data(), dsz) != dsz) return nullptr; data = raw.data(); csz = dsz; }
    if (ifmt >= 0) {   // an ordinary image file (png, jpg) inside
        IStream* st = SHCreateMemStream(data, (UINT)csz); if (!st) return nullptr;
        IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* fr = nullptr; IWICFormatConverter* cv = nullptr;
        bool ok = SUCCEEDED(wic->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &dec)) && SUCCEEDED(dec->GetFrame(0, &fr)) &&
                  SUCCEEDED(wic->CreateFormatConverter(&cv)) && SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
        Rel(fr); Rel(dec); Rel(st);
        if (!ok) { Rel(cv); return nullptr; }
        return cv;
    }
    std::vector<unsigned> px((size_t)mw * mh);
    if (format == 0 && (size_t)csz >= px.size() * 4) { for (size_t i = 0; i < px.size(); i++) { const unsigned char* c = data + i * 4; px[i] = (unsigned)c[3] << 24 | c[0] << 16 | c[1] << 8 | c[2]; } }
    else if (format == 7 || format == 6 || format == 4) Bc(data, mw, mh, format == 7 ? 1 : format == 6 ? 3 : 5, px.data());
    else if (format == 9 && (size_t)csz >= px.size()) { for (size_t i = 0; i < px.size(); i++) px[i] = 0xFF000000u | data[i] * 0x010101u; }
    else if (format == 8 && (size_t)csz >= px.size() * 2) { for (size_t i = 0; i < px.size(); i++) px[i] = (unsigned)data[i * 2 + 1] << 24 | data[i * 2] * 0x010101u; }
    else return nullptr;
    for (auto& v : px) {   // straight to premultiplied
        unsigned a = v >> 24; if (a == 255) continue;
        v = a << 24 | ((v >> 16 & 255) * a / 255) << 16 | ((v >> 8 & 255) * a / 255) << 8 | ((v & 255) * a / 255);
    }
    IWICBitmap* bm = nullptr;
    if (FAILED(wic->CreateBitmapFromMemory(mw, mh, GUID_WICPixelFormat32bppPBGRA, mw * 4, (UINT)(px.size() * 4), (BYTE*)px.data(), &bm))) return nullptr;
    if (imgW > 0 && imgH > 0 && (imgW < mw || imgH < mh) && imgW <= mw && imgH <= mh) {   // the texture is padded to a power of two: the picture sits in the corner
        IWICBitmap* cr = nullptr;
        if (SUCCEEDED(wic->CreateBitmapFromSourceRect(bm, 0, 0, imgW, imgH, &cr))) { bm->Release(); return cr; }
    }
    return bm;
}

