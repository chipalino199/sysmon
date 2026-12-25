// ui_kit.h — общий графический «набор» SysMon и его установщика:
// темы (светлая/тёмная), плавные анимации, отрисовка через GDI+ с двойной буферизацией.
// Только стандартные средства Windows (GDI+), без сторонних библиотек.
#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#include <algorithm>
using std::min;   // нужны заголовкам GDI+ (при NOMINMAX макросов min/max нет)
using std::max;
#include <windows.h>
#include <gdiplus.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <map>
#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "msimg32.lib")
#endif

namespace G = Gdiplus;

namespace ui {

typedef unsigned int u32;

// ---------- Цвет ----------
inline G::Color col(u32 c, float alpha = 1.0f) {
    float a = (float)((c >> 24) & 0xFF) * alpha;
    if (a < 0) a = 0;
    if (a > 255) a = 255;
    return G::Color((BYTE)(a + 0.5f), (BYTE)((c >> 16) & 0xFF), (BYTE)((c >> 8) & 0xFF), (BYTE)(c & 0xFF));
}

inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

inline u32 mixc(u32 a, u32 b, float t) {
    t = clamp01(t);
    u32 out = 0;
    for (int sh = 24; sh >= 0; sh -= 8) {
        float x = (float)((a >> sh) & 0xFF), y = (float)((b >> sh) & 0xFF);
        u32 v = (u32)(x + (y - x) * t + 0.5f);
        out |= (v & 0xFF) << sh;
    }
    return out;
}

// ---------- Темы ----------
struct Theme {
    u32 bg, card, card2, text, dim, line, accent, accent2, good, warn, bad;
};

// Чёрно-белая палитра, как в презентации. Состояния различаются подписью и заливкой, а не цветом.
static const Theme DARK = {0xFF0A0A0A, 0xFF0A0A0A, 0xFF262626, 0xFFFFFFFF, 0xFFB8B8B8, 0xFFFFFFFF,
                           0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF};
static const Theme LIGHT = {0xFFF2F2F2, 0xFFFFFFFF, 0xFFE4E4E4, 0xFF0A0A0A, 0xFF4A4A4A, 0xFF0A0A0A,
                            0xFF0A0A0A, 0xFF0A0A0A, 0xFF0A0A0A, 0xFF0A0A0A, 0xFF0A0A0A};

inline Theme lerpTheme(const Theme& a, const Theme& b, float t) {
    Theme r;
    r.bg = mixc(a.bg, b.bg, t);
    r.card = mixc(a.card, b.card, t);
    r.card2 = mixc(a.card2, b.card2, t);
    r.text = mixc(a.text, b.text, t);
    r.dim = mixc(a.dim, b.dim, t);
    r.line = mixc(a.line, b.line, t);
    r.accent = mixc(a.accent, b.accent, t);
    r.accent2 = mixc(a.accent2, b.accent2, t);
    r.good = mixc(a.good, b.good, t);
    r.warn = mixc(a.warn, b.warn, t);
    r.bad = mixc(a.bad, b.bad, t);
    return r;
}

// ---------- Анимация ----------
// Режим для слабых компьютеров: анимации мгновенные, тяжёлые эффекты отключены.
inline bool& liteMode() {
    static bool v = false;
    return v;
}

// Плавное приближение к цели (не зависит от частоты кадров).
// eps — «неразличимая глазом» разница: когда она достигнута, анимация считается законченной,
// и программа перестаёт перерисовывать окно (это главная экономия процессора).
struct Anim {
    float v = 0, t = 0, speed = 8.0f, eps = 0.0015f;
    void set(float x) { t = x; }
    void snap(float x) { v = t = x; }
    bool step(float dt) {  // true — значение изменилось, нужна перерисовка
        float d = t - v;
        if (d == 0.0f) return false;
        if (liteMode() || std::fabs(d) < eps) {
            v = t;
            return true;
        }
        v += d * (1.0f - std::exp(-speed * dt));
        return true;
    }
};

inline float easeOut(float t) { t = clamp01(t); return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); }
inline float smooth01(float t) { t = clamp01(t); return t * t * (3.0f - 2.0f * t); }
inline float easeInOut(float t) {
    t = clamp01(t);
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) / 2.0f;
}
// «выскакивание» с мягким перелётом (для логотипа)
inline float easeBack(float t) {
    t = clamp01(t);
    const float c1 = 1.2f, c3 = c1 + 1.0f;
    return 1.0f + c3 * std::pow(t - 1.0f, 3.0f) + c1 * std::pow(t - 1.0f, 2.0f);
}

// ---------- Прямоугольник ----------
struct R {
    float x = 0, y = 0, w = 0, h = 0;
    R() {}
    R(float X, float Y, float W, float H) : x(X), y(Y), w(W), h(H) {}
    bool in(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    R inset(float d) const { return R(x + d, y + d, w - 2 * d, h - 2 * d); }
};

// ---------- Буфер кадра (DIB) ----------
struct Back {
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    int w = 0, h = 0;
    void release() {
        if (dc) {
            SelectObject(dc, old);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        dc = nullptr; bmp = nullptr; old = nullptr; w = h = 0;
    }
    void ensure(HDC ref, int W, int H) {
        if (dc && W == w && H == h) return;
        release();
        if (W < 1) W = 1;
        if (H < 1) H = 1;
        w = W; h = H;
        dc = CreateCompatibleDC(ref);
        BITMAPINFO bi;
        ZeroMemory(&bi, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = W;
        bi.bmiHeader.biHeight = -H;  // сверху вниз
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        bmp = CreateDIBSection(ref, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        old = SelectObject(dc, bmp);
    }
};

// ---------- Готовое свечение (спрайт) ----------
// Мягкое круглое пятно рисуется один раз в память, потом просто накладывается (AlphaBlend).
// Это в десятки раз дешевле, чем заливать PathGradientBrush на каждом кадре.
struct Sprite {
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    int w = 0, h = 0;
    void release() {
        if (dc) {
            SelectObject(dc, old);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        dc = nullptr; bmp = nullptr; old = nullptr; w = h = 0;
    }
    void makeGlow(HDC ref, int r, u32 c, float alpha) {
        release();
        if (r < 2) r = 2;
        w = h = 2 * r;
        BITMAPINFO bi;
        ZeroMemory(&bi, sizeof(bi));
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        bmp = CreateDIBSection(ref, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        dc = CreateCompatibleDC(ref);
        old = SelectObject(dc, bmp);
        if (!bits) return;
        unsigned int* px = (unsigned int*)bits;
        float cr = (float)((c >> 16) & 0xFF), cg = (float)((c >> 8) & 0xFF), cb = (float)(c & 0xFF);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float dx = ((float)x + 0.5f - (float)r) / (float)r, dy = ((float)y + 0.5f - (float)r) / (float)r;
                float d = std::sqrt(dx * dx + dy * dy), a = 0.0f;
                if (d < 1.0f) {
                    float s = 1.0f - d;
                    a = alpha * s * s * (3.0f - 2.0f * s);
                }
                unsigned int A = (unsigned int)(a * 255.0f + 0.5f);
                unsigned int R = (unsigned int)(cr * a + 0.5f), G = (unsigned int)(cg * a + 0.5f), B = (unsigned int)(cb * a + 0.5f);
                px[y * w + x] = (A << 24) | (R << 16) | (G << 8) | B;  // цвета уже умножены на прозрачность
            }
        }
    }
    void draw(HDC dst, int cx, int cy) const {
        if (!dc) return;
        BLENDFUNCTION bf;
        bf.BlendOp = AC_SRC_OVER;
        bf.BlendFlags = 0;
        bf.SourceConstantAlpha = 255;
        bf.AlphaFormat = AC_SRC_ALPHA;
        AlphaBlend(dst, cx - w / 2, cy - h / 2, w, h, dc, 0, 0, w, h, bf);
    }
};

// ---------- Шрифты и форматы текста ----------
static float FONT_SCALE = 1.0f;  // текущий масштаб интерфейса: от него зависит, какие надписи считать крупными

struct FontCache {
    G::PrivateFontCollection head, body;
    G::FontFamily fam[2];
    bool loaded = false;
    std::map<int, G::Font*> cache;

    static void load(G::PrivateFontCollection& pc, int id, G::FontFamily& out) {
        HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
        if (!r) return;
        pc.AddMemoryFont(LockResource(LoadResource(nullptr, r)), (INT)SizeofResource(nullptr, r));
        INT found = 0;
        pc.GetFamilies(1, &out, &found);
    }
    // Крупные жирные надписи набираются Press Start 2P, остальной текст — Handjet (оба с кириллицей).
    G::Font* get(float px, bool bold) {
        if (!loaded) {
            load(head, 201, fam[0]);
            load(body, 202, fam[1]);
            loaded = true;
        }
        bool large = bold && px >= 15.5f * FONT_SCALE;
        int key = (int)(px * 4.0f) * 4 + (bold ? 2 : 0) + (large ? 1 : 0);
        std::map<int, G::Font*>::iterator it = cache.find(key);
        if (it != cache.end()) return it->second;
        float dpi = 1.0f;
        HDC dc = GetDC(nullptr);
        if (dc) {
            dpi = GetDeviceCaps(dc, LOGPIXELSX) / 96.0f;
            ReleaseDC(nullptr, dc);
        }
        (void)dpi;
        bool big = bold && px >= 15.5f * FONT_SCALE;
        int i = big ? 0 : 1;
        G::Font* f = new G::Font(&fam[i], big ? px * 0.64f : px * 1.16f, G::FontStyleRegular, G::UnitPixel);
        if (!f->IsAvailable()) {
            delete f;
            f = new G::Font(L"Arial", px, G::FontStyleRegular, G::UnitPixel);
        }
        cache[key] = f;
        return f;
    }
    void freeAll() {  // вызвать до GdiplusShutdown
        for (std::map<int, G::Font*>::iterator it = cache.begin(); it != cache.end(); ++it) delete it->second;
        cache.clear();
    }
};
inline FontCache& fonts() {
    static FontCache f;
    return f;
}

// align: 0 — слева, 1 — по центру, 2 — справа
inline G::StringFormat& strFmt(int align, bool vcenter, bool wrap) {
    static G::StringFormat* tbl[3][2][2] = {};
    G::StringFormat*& p = tbl[align][vcenter ? 1 : 0][wrap ? 1 : 0];
    if (!p) {
        p = new G::StringFormat();
        p->SetAlignment(align == 0 ? G::StringAlignmentNear : (align == 1 ? G::StringAlignmentCenter : G::StringAlignmentFar));
        p->SetLineAlignment(vcenter ? G::StringAlignmentCenter : G::StringAlignmentNear);
        p->SetTrimming(G::StringTrimmingEllipsisCharacter);
        p->SetFormatFlags(wrap ? 0 : (int)G::StringFormatFlagsNoWrap);
    }
    return *p;
}

inline void text(G::Graphics& g, const std::wstring& s, float x, float y, float w, float h, float px, bool bold,
                 u32 color, int align = 0, bool vcenter = true, bool wrap = false, float alpha = 1.0f) {
    if (s.empty()) return;
    G::SolidBrush br(col(color, alpha));
    G::RectF layout(x, y, w, h);
    g.DrawString(s.c_str(), (INT)s.size(), fonts().get(px, bold), layout, &strFmt(align, vcenter, wrap), &br);
}

inline std::wstring itow(int v) {
    if (v == 0) return L"0";
    bool neg = v < 0;
    unsigned int u = neg ? (unsigned int)(-(long long)v) : (unsigned int)v;
    std::wstring s;
    while (u > 0) {
        s.insert(s.begin(), (wchar_t)(L'0' + (u % 10)));
        u /= 10;
    }
    return neg ? L"-" + s : s;
}

inline std::map<std::wstring, float>& measureCache() {
    static std::map<std::wstring, float> m;
    return m;
}

inline float textH(G::Graphics& g, const std::wstring& s, float w, float px, bool bold) {
    if (s.empty()) return 0;
    std::wstring key = s + L"|h|" + itow((int)(px * 4.0f)) + (bold ? L"|1|" : L"|0|") + itow((int)w);
    std::map<std::wstring, float>& mc = measureCache();
    std::map<std::wstring, float>::iterator it = mc.find(key);
    if (it != mc.end()) return it->second;
    if (mc.size() > 3000) mc.clear();
    G::RectF bound;
    G::RectF layout(0.0f, 0.0f, w, 100000.0f);
    g.MeasureString(s.c_str(), (INT)s.size(), fonts().get(px, bold), layout, &strFmt(0, false, true), &bound);
    mc[key] = bound.Height;
    return bound.Height;
}

inline float textW(G::Graphics& g, const std::wstring& s, float px, bool bold) {
    if (s.empty()) return 0;
    std::wstring key = s + L"|w|" + itow((int)(px * 4.0f)) + (bold ? L"|1" : L"|0");
    std::map<std::wstring, float>& mc = measureCache();
    std::map<std::wstring, float>::iterator it = mc.find(key);
    if (it != mc.end()) return it->second;
    if (mc.size() > 3000) mc.clear();
    G::RectF bound;
    G::RectF layout(0.0f, 0.0f, 100000.0f, 1000.0f);
    g.MeasureString(s.c_str(), (INT)s.size(), fonts().get(px, bold), layout, &strFmt(0, false, false), &bound);
    mc[key] = bound.Width;
    return bound.Width;
}

// ---------- Фигуры ----------
inline void rrPath(G::GraphicsPath& p, float x, float y, float w, float h, float r) {
    float d = r * 2.0f;
    if (d > w) d = w;
    if (d > h) d = h;
    if (d < 0.5f) d = 0.5f;
    p.AddArc(x, y, d, d, 180.0f, 90.0f);
    p.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    p.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    p.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

inline void fillRR(G::Graphics& g, float x, float y, float w, float h, float, const G::Color& c) {
    G::SolidBrush b(c);
    g.FillRectangle(&b, x, y, w, h);
}

inline void strokeRR(G::Graphics& g, float x, float y, float w, float h, float, const G::Color& c, float lw) {
    G::Pen pen(c, lw < 2.0f ? 2.0f : lw);
    g.DrawRectangle(&pen, x, y, w, h);
}

inline void fillRRGrad(G::Graphics& g, float x, float y, float w, float h, float r, u32 c1, u32, float alpha = 1.0f) {
    fillRR(g, x, y, w, h, r, col(c1, alpha));
}

inline void fillCircle(G::Graphics& g, float cx, float cy, float r, const G::Color& c) {
    float q = r * 0.86f;  // вместо кругов — квадратные пиксели
    fillRR(g, cx - q, cy - q, 2.0f * q, 2.0f * q, 0, c);
}

inline void line(G::Graphics& g, float x1, float y1, float x2, float y2, const G::Color& c, float lw, bool round = false) {
    G::Pen p(c, lw);
    if (round) {
        p.SetStartCap(G::LineCapRound);
        p.SetEndCap(G::LineCapRound);
    }
    g.DrawLine(&p, x1, y1, x2, y2);
}

// Кольцевой индикатор: дуга на 270 градусов, значение frac = 0..1
// Кольцевой индикатор из 24 квадратных делений на 270 градусов, frac = 0..1
inline void ring(G::Graphics& g, float cx, float cy, float r, float thick, float frac, u32, u32 c1, u32, float alpha = 1.0f) {
    const int n = 24;
    int on = (int)(clamp01(frac) * n + 0.5f);
    float s = std::floor(std::min(thick * 0.8f, r * 0.17f) + 0.5f);
    for (int i = 0; i < n; ++i) {
        float a = (135.0f + 270.0f * (float)i / (n - 1)) * 3.14159265f / 180.0f;
        fillRR(g, std::floor(cx + std::cos(a) * r - s / 2), std::floor(cy + std::sin(a) * r - s / 2), s, s, 0,
               col(c1, i < on ? alpha : alpha * 0.16f));
    }
}

// Маскот «Пиксель» — тот же спрайт 24x24, что в презентации и на сайте. mood: 0 норма, 1 внимание, 2 критично
static const u32 MASCOT[3][24] = {
    {0x001800, 0x003C00, 0x001800, 0x001800, 0x0FFFF0, 0x1FFFF8, 0x1C0038, 0x19FF98, 0x1BFFD8, 0x1B3CD8, 0x7B3CDE, 0x7BFFDE, 0x7BBDDE, 0x1BC3D8, 0x19FF98, 0x1C0038, 0x1FFFF8, 0x1C3EB8, 0x0FFFF0, 0x00C300, 0x00C300, 0x03C3C0, 0x03C3C0, 0x000000},
    {0x001800, 0x003C00, 0x001800, 0x001800, 0x0FFFF0, 0x1FFFF8, 0x1C0038, 0x19FF98, 0x1B3CD8, 0x1BFFD8, 0x7B3CDE, 0x7B3CDE, 0x7BFFDE, 0x1BC3D8, 0x19FF98, 0x1C0038, 0x1FFFF8, 0x1C3EB8, 0x0FFFF0, 0x00C300, 0x00C300, 0x03C3C0, 0x03C3C0, 0x000000},
    {0x001800, 0x003C00, 0x001800, 0x001800, 0x0FFFF0, 0x1FFFF8, 0x1C0038, 0x19FF98, 0x1ABD58, 0x1B7ED8, 0x7ABD5E, 0x7BFFDE, 0x7BC3DE, 0x1BBDD8, 0x19FF98, 0x1C0038, 0x1FFFF8, 0x1C3EB8, 0x0FFFF0, 0x00C300, 0x00C300, 0x03C3C0, 0x03C3C0, 0x000000}};

inline void logoMark(G::Graphics& g, float x, float y, float s, u32 c1, u32, float alpha = 1.0f, int mood = 0) {
    int lum = (int)(((c1 >> 16) & 255) + ((c1 >> 8) & 255) + (c1 & 255)) / 3;
    fillRR(g, x, y, s, s, 0, col(c1, alpha));
    G::SolidBrush ink(col(lum > 127 ? 0xFF0A0A0A : 0xFFFFFFFF, alpha));
    int cell = (int)(s / 24.0f);
    if (cell < 1) cell = 1;
    int ox = (int)(x + (s - 24 * cell) / 2), oy = (int)(y + (s - 24 * cell) / 2);
    for (int row = 0; row < 24; ++row)
        for (int c = 0; c < 24; ++c)
            if (MASCOT[mood][row] & (1u << c)) g.FillRectangle(&ink, ox + c * cell, oy + row * cell, cell, cell);
}

// Мягкое радиальное свечение (для фона)
inline void glow(G::Graphics&, float, float, float, u32, float) {}  // свечения убраны

// ---------- Система ----------
inline void dpiAware() {
    HMODULE u = GetModuleHandleW(L"user32.dll");
    typedef BOOL(WINAPI * Ctx)(HANDLE);
    Ctx f = reinterpret_cast<Ctx>(GetProcAddress(u, "SetProcessDpiAwarenessContext"));
    if (f && f((HANDLE)-4)) return;  // PerMonitorV2
    typedef BOOL(WINAPI * Old)();
    Old o = reinterpret_cast<Old>(GetProcAddress(u, "SetProcessDPIAware"));
    if (o) o();
}

inline float dpiScale(HWND h) {
    typedef UINT(WINAPI * Fn)(HWND);
    HMODULE u = GetModuleHandleW(L"user32.dll");
    Fn f = reinterpret_cast<Fn>(GetProcAddress(u, "GetDpiForWindow"));
    if (f && h) {
        UINT d = f(h);
        if (d) return (float)d / 96.0f;
    }
    HDC dc = GetDC(nullptr);
    int d = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return d > 0 ? (float)d / 96.0f : 1.0f;
}

// Тёмный заголовок окна (Windows 10 1809+/11) и цвет заголовка (Windows 11)
inline void dwmTheme(HWND h, bool dark, u32 bg, u32 txt) {
    HMODULE m = LoadLibraryW(L"dwmapi.dll");
    if (!m) return;
    typedef HRESULT(WINAPI * Fn)(HWND, DWORD, LPCVOID, DWORD);
    Fn f = reinterpret_cast<Fn>(GetProcAddress(m, "DwmSetWindowAttribute"));
    if (f) {
        BOOL v = dark ? TRUE : FALSE;
        if (FAILED(f(h, 20, &v, sizeof(v)))) f(h, 19, &v, sizeof(v));
        COLORREF cap = RGB((bg >> 16) & 255, (bg >> 8) & 255, bg & 255);
        f(h, 35, &cap, sizeof(cap));
        COLORREF tx = RGB((txt >> 16) & 255, (txt >> 8) & 255, txt & 255);
        f(h, 36, &tx, sizeof(tx));
    }
    FreeLibrary(m);
}

inline bool systemDark() {
    DWORD v = 1, sz = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS)
        return v == 0;
    return true;
}

inline std::wstring fmt(const wchar_t* f, ...) {
    wchar_t buf[4096];
    va_list a;
    va_start(a, f);
    _vsnwprintf(buf, 4095, f, a);
    va_end(a);
    buf[4095] = 0;
    return buf;
}

}  // namespace ui
