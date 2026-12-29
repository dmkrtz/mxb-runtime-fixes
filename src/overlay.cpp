// The in-game menu and the frame tick.
//
// SwapBuffers is hooked: every frame the stall profiler gets its tick, and while the menu is open
// (hotkey, F7 unless the config says otherwise) it is drawn over the finished frame with plain
// fixed-function OpenGL - coloured rectangles and text from a small font texture made with GDI.
//
// While the menu is open, the game gets no keyboard and no mouse: the window messages are
// swallowed in a window procedure of ours, GetAsyncKeyState / GetKeyState answer "nothing held",
// and the DirectInput keyboard and mouse read "nothing".
#define INITGUID
#define DIRECTINPUT_VERSION 0x0800
#include "common.h"

#include <dinput.h>
#include <windowsx.h>
#include <GL/gl.h>

#include <MinHook.h>

#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

#define GL_CURRENT_PROGRAM_          0x8B8D
#define GL_DRAW_FRAMEBUFFER_         0x8CA9
#define GL_DRAW_FRAMEBUFFER_BINDING_ 0x8CA6
#define GL_PIXEL_UNPACK_BUFFER_      0x88EC
#define GL_PIXEL_UNPACK_BUFFER_BIND_ 0x88EF
#define GL_ACTIVE_TEXTURE_           0x84E0
#define GL_TEXTURE0_                 0x84C0
#define GL_CLAMP_TO_EDGE_            0x812F

namespace overlay {
namespace {
// Creates and enables a hook: the overlay's hooks are never switched by the modules.
MH_STATUS mk(void* target, void* detour, void** original) {
    const MH_STATUS st = MH_CreateHook(target, detour, original);
    if (st != MH_OK) return st;
    return MH_EnableHook(target);
}
std::atomic<bool> g_open{false};
std::atomic<bool> g_dead{false};   // shut down but still in the window's chain: pass everything on
int g_hotkey = VK_F7;
std::string g_hotkeyName = "F7";
bool g_hint = true;
HWND g_hwnd = nullptr;
WNDPROC g_origProc = nullptr;

std::mutex g_menuMx;   // the selection and the rows' places (drawing thread / window procedure)
int g_sel = 0;
struct Row { int y0, y1; };
Row g_rows[32];
int g_rowX0 = 0, g_rowX1 = 0;
bool g_swallowed[256];   // keys whose press went to the menu: their release must not reach the game either

// ---------------- the menu's actions ----------------
void toggleModule(int i) {
    if (i < 0 || i >= fx::moduleCount()) return;
    fx::Module& m = fx::modules()[i];
    if (!fx::selectable(m)) return;
    const bool ok = fx::changeSetting(m, !m.running);
    logf("menu: %s %s", m.id, ok ? (m.running ? "switched on" : "switched off") : "cannot be switched on");
}
void setOpen(bool on) {
    g_open = on;
    logf("menu: %s", on ? "opened" : "closed");
}
void onKey(int vk) {
    std::lock_guard<std::mutex> lk(g_menuMx);
    const int n = fx::moduleCount();
    if (vk == VK_UP) g_sel = (g_sel + n - 1) % n;
    else if (vk == VK_DOWN) g_sel = (g_sel + 1) % n;
    else if (vk == VK_HOME) g_sel = 0;
    else if (vk == VK_END) g_sel = n - 1;
    else if (vk == VK_RETURN || vk == VK_SPACE) toggleModule(g_sel);
    else if (vk == VK_ESCAPE) setOpen(false);
}
int rowAt(int x, int y) {   // (g_menuMx held)
    if (x < g_rowX0 || x >= g_rowX1) return -1;
    for (int i = 0; i < fx::moduleCount(); ++i) if (y >= g_rows[i].y0 && y < g_rows[i].y1) return i;
    return -1;
}

// ---------------- window messages ----------------
LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    life::Inside in;
    if (g_dead) return CallWindowProc(g_origProc, h, m, wp, lp);
    const bool keyDown = m == WM_KEYDOWN || m == WM_SYSKEYDOWN, keyUp = m == WM_KEYUP || m == WM_SYSKEYUP;
    if ((keyDown || keyUp) && (int)wp == g_hotkey) {   // the hotkey never reaches the game
        if (keyDown && !(lp & (1 << 30))) setOpen(!g_open);
        return 0;
    }
    if (keyUp && wp < 256 && g_swallowed[wp]) { g_swallowed[wp] = false; return 0; }
    if (!g_open) return CallWindowProc(g_origProc, h, m, wp, lp);
    switch (m) {
        case WM_SYSKEYDOWN: case WM_SYSKEYUP: case WM_SYSCHAR:
            return DefWindowProc(h, m, wp, lp);   // (Alt+F4 and the like stay Windows' business, but not the game's)
        case WM_KEYDOWN:
            if (wp < 256) g_swallowed[wp] = true;
            onKey((int)wp);
            return 0;
        case WM_KEYUP:
            break;   // (the release of a key pressed before the menu opened: the game must see it, or the key sticks)
        case WM_CHAR: case WM_DEADCHAR:
            return 0;
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
            std::lock_guard<std::mutex> lk(g_menuMx);
            const int i = rowAt(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            if (i >= 0) { g_sel = i; toggleModule(i); }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            std::lock_guard<std::mutex> lk(g_menuMx);
            const int n = fx::moduleCount();
            g_sel = (g_sel + (GET_WHEEL_DELTA_WPARAM(wp) > 0 ? n - 1 : 1)) % n;
            return 0;
        }
        case WM_INPUT:
            return DefWindowProc(h, m, wp, lp);   // (raw input: released properly, not handed to the game)
        default:
            if (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) return 0;
    }
    return CallWindowProc(g_origProc, h, m, wp, lp);
}
void attachWindow(HWND h) {
    if (h == g_hwnd || !h) return;
    g_hwnd = h;
    g_origProc = (WNDPROC)SetWindowLongPtr(h, GWLP_WNDPROC, (LONG_PTR)wndProc);
    logf("menu: attached to the game window (hotkey %s)", g_hotkeyName.c_str());
}

// ---------------- key state / DirectInput: nothing while the menu is open ----------------
using KeyStateFn = SHORT(WINAPI*)(int);
KeyStateFn oAsync = nullptr, oKeyState = nullptr;
SHORT WINAPI hAsync(int vk) { life::Inside in; return g_open ? 0 : oAsync(vk); }
SHORT WINAPI hKeyState(int vk) { life::Inside in; return g_open ? 0 : oKeyState(vk); }

using StateFn = HRESULT(STDMETHODCALLTYPE*)(void*, DWORD, LPVOID);
using DataFn = HRESULT(STDMETHODCALLTYPE*)(void*, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);
StateFn oStateA = nullptr, oStateW = nullptr;
DataFn oDataA = nullptr, oDataW = nullptr;
std::mutex g_devMx;
std::unordered_map<void*, bool> g_isKeyOrMouse;
// Keyboard or mouse (not wheels, pads, handlebars): once per device.
bool keyOrMouse(void* dev) {
    {
        std::lock_guard<std::mutex> lk(g_devMx);
        auto it = g_isKeyOrMouse.find(dev);
        if (it != g_isKeyOrMouse.end()) return it->second;
    }
    DIDEVCAPS caps{};
    caps.dwSize = sizeof caps;
    bool is = false;
    if (SUCCEEDED(((IDirectInputDevice8W*)dev)->GetCapabilities(&caps))) {
        const DWORD t = GET_DIDEVICE_TYPE(caps.dwDevType);
        is = t == DI8DEVTYPE_MOUSE || t == DI8DEVTYPE_KEYBOARD;
    }
    std::lock_guard<std::mutex> lk(g_devMx);
    g_isKeyOrMouse[dev] = is;
    return is;
}
HRESULT state(StateFn orig, void* dev, DWORD cb, LPVOID data) {
    life::Inside in;
    const HRESULT r = orig(dev, cb, data);
    if (SUCCEEDED(r) && data && g_open && keyOrMouse(dev)) memset(data, 0, cb);   // no keys, no motion, no buttons
    return r;
}
HRESULT buffered(DataFn orig, void* dev, DWORD cbObj, LPDIDEVICEOBJECTDATA rg, LPDWORD inOut, DWORD flags) {
    life::Inside in;
    const HRESULT r = orig(dev, cbObj, rg, inOut, flags);
    if (SUCCEEDED(r) && inOut && g_open && keyOrMouse(dev)) *inOut = 0;   // the events are dropped
    return r;
}
HRESULT STDMETHODCALLTYPE hStateA(void* d, DWORD cb, LPVOID p) { return state(oStateA, d, cb, p); }
HRESULT STDMETHODCALLTYPE hStateW(void* d, DWORD cb, LPVOID p) { return state(oStateW, d, cb, p); }
HRESULT STDMETHODCALLTYPE hDataA(void* d, DWORD c, LPDIDEVICEOBJECTDATA rg, LPDWORD n, DWORD f) { return buffered(oDataA, d, c, rg, n, f); }
HRESULT STDMETHODCALLTYPE hDataW(void* d, DWORD c, LPDIDEVICEOBJECTDATA rg, LPDWORD n, DWORD f) { return buffered(oDataW, d, c, rg, n, f); }

// The devices' GetDeviceState / GetDeviceData (vtable slots 9 / 10; one implementation for all devices).
template <class Dev>
int hookDevice(Dev* dev, void* hs, StateFn* os, void* hd, DataFn* od) {
    void** vt = *(void***)dev;
    return (mk(vt[9], hs, (void**)os) == MH_OK) + (mk(vt[10], hd, (void**)od) == MH_OK);
}
void installInputHooks() {
    int ok = 0;
    HMODULE u32 = GetModuleHandleA("user32.dll");
    if (void* p = u32 ? (void*)GetProcAddress(u32, "GetAsyncKeyState") : nullptr) ok += mk(p, (void*)hAsync, (void**)&oAsync) == MH_OK;
    if (void* p = u32 ? (void*)GetProcAddress(u32, "GetKeyState") : nullptr) ok += mk(p, (void*)hKeyState, (void**)&oKeyState) == MH_OK;
    int di = 0;
    HMODULE m = LoadLibraryA("dinput8.dll");
    using CreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
    if (auto create = m ? (CreateFn)GetProcAddress(m, "DirectInput8Create") : nullptr) {
        IDirectInput8W* w = nullptr;
        if (SUCCEEDED(create(GetModuleHandleA(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W, (void**)&w, nullptr))) {
            IDirectInputDevice8W* d = nullptr;
            if (SUCCEEDED(w->CreateDevice(GUID_SysMouse, &d, nullptr))) { di += hookDevice(d, (void*)hStateW, &oStateW, (void*)hDataW, &oDataW); d->Release(); }
            w->Release();
        }
        IDirectInput8A* a = nullptr;
        if (SUCCEEDED(create(GetModuleHandleA(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8A, (void**)&a, nullptr))) {
            IDirectInputDevice8A* d = nullptr;
            if (SUCCEEDED(a->CreateDevice(GUID_SysMouse, &d, nullptr))) { di += hookDevice(d, (void*)hStateA, &oStateA, (void*)hDataA, &oDataA); d->Release(); }
            a->Release();
        }
    }
    logf("menu: input hooks: %d of 2 key state, %d DirectInput", ok, di);
}

// ---------------- drawing ----------------
void (APIENTRY* pUseProgram)(GLuint) = nullptr;
void (APIENTRY* pBindFramebuffer)(GLenum, GLuint) = nullptr;
void (APIENTRY* pBindBuffer)(GLenum, GLuint) = nullptr;
void (APIENTRY* pActiveTexture)(GLenum) = nullptr;
template <class T> void glProc(T& p, const char* n) { if (!p) p = (T)wglGetProcAddress(n); }

// A fixed-width font as a texture: the characters 32..126 in a grid, white with the shape in alpha.
struct Font {
    GLuint tex = 0;
    HGLRC rc = nullptr;
    int px = 0, cw = 0, ch = 0, cellW = 0, cellH = 0, texW = 0, texH = 0;
} g_font;
bool buildFont(int px) {
    HGLRC rc = wglGetCurrentContext();
    if (g_font.tex && g_font.px == px && g_font.rc == rc && glIsTexture(g_font.tex)) return true;
    if (g_font.tex && g_font.rc == rc) glDeleteTextures(1, &g_font.tex);
    g_font = Font{};
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;
    HFONT f = CreateFontA(-px, 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN,
                          "Consolas");
    HGDIOBJ oldF = SelectObject(dc, f);
    TEXTMETRICA tm{};
    GetTextMetricsA(dc, &tm);
    Font n;
    n.px = px; n.rc = rc;
    n.cw = tm.tmAveCharWidth; n.ch = tm.tmHeight;
    n.cellW = n.cw + 2; n.cellH = n.ch + 2;
    n.texW = 64; while (n.texW < 16 * n.cellW) n.texW *= 2;
    n.texH = 64; while (n.texH < 6 * n.cellH) n.texH *= 2;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = n.texW; bi.bmiHeader.biHeight = -n.texH;   // (top row first)
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (bmp && bits && n.cw > 0) {
        HGDIOBJ oldB = SelectObject(dc, bmp);
        memset(bits, 0, (size_t)n.texW * n.texH * 4);
        SetTextColor(dc, RGB(255, 255, 255));
        SetBkMode(dc, TRANSPARENT);
        for (int c = 32; c < 127; ++c) {
            const char s = (char)c;
            TextOutA(dc, ((c - 32) % 16) * n.cellW + 1, ((c - 32) / 16) * n.cellH + 1, &s, 1);
        }
        GdiFlush();
        std::vector<unsigned char> rgba((size_t)n.texW * n.texH * 4);
        const unsigned char* b = (const unsigned char*)bits;
        for (size_t i = 0; i < (size_t)n.texW * n.texH; ++i) {
            unsigned char a = b[i * 4];
            if (b[i * 4 + 1] > a) a = b[i * 4 + 1];
            if (b[i * 4 + 2] > a) a = b[i * 4 + 2];
            rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = a;
        }
        glGenTextures(1, &n.tex);
        glBindTexture(GL_TEXTURE_2D, n.tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
        glPixelStorei(GL_UNPACK_SWAP_BYTES, GL_FALSE);
        glPixelStorei(GL_UNPACK_LSB_FIRST, GL_FALSE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, n.texW, n.texH, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        ok = n.tex != 0;
        SelectObject(dc, oldB);
    }
    if (bmp) DeleteObject(bmp);
    SelectObject(dc, oldF);
    DeleteObject(f);
    DeleteDC(dc);
    if (ok) g_font = n;
    return ok;
}

struct Color { float r, g, b, a; };
const Color kWhite{0.95f, 0.96f, 0.97f, 1}, kDim{0.62f, 0.66f, 0.70f, 1}, kGreen{0.45f, 0.86f, 0.52f, 1}, kYellow{0.98f, 0.82f, 0.35f, 1},
    kOrange{0.98f, 0.62f, 0.30f, 1}, kRed{0.98f, 0.42f, 0.40f, 1}, kGrey{0.50f, 0.53f, 0.56f, 1}, kAccent{0.40f, 0.72f, 0.98f, 1};

void rect(float x, float y, float w, float h, Color c) {
    glDisable(GL_TEXTURE_2D);
    glColor4f(c.r, c.g, c.b, c.a);
    glBegin(GL_QUADS);
    glVertex2f(x, y); glVertex2f(x + w, y); glVertex2f(x + w, y + h); glVertex2f(x, y + h);
    glEnd();
}
void text(int x, int y, const std::string& s, Color c, size_t maxChars = 400) {
    const Font& f = g_font;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, f.tex);
    glColor4f(c.r, c.g, c.b, c.a);
    glBegin(GL_QUADS);
    for (size_t i = 0; i < s.size() && i < maxChars; ++i, x += f.cw) {
        int ch = (unsigned char)s[i];
        if (ch == ' ') continue;
        if (ch < 32 || ch > 126) ch = '?';
        const float u0 = (float)(((ch - 32) % 16) * f.cellW + 1) / f.texW, v0 = (float)(((ch - 32) / 16) * f.cellH + 1) / f.texH;
        const float u1 = u0 + (float)f.cw / f.texW, v1 = v0 + (float)f.ch / f.texH;
        glTexCoord2f(u0, v0); glVertex2i(x, y);
        glTexCoord2f(u1, v0); glVertex2i(x + f.cw, y);
        glTexCoord2f(u1, v1); glVertex2i(x + f.cw, y + f.ch);
        glTexCoord2f(u0, v1); glVertex2i(x, y + f.ch);
    }
    glEnd();
}

// A module's state in words, as the menu shows it.
std::string statusOf(const fx::Module& m, Color& c) {
    std::string s;
    switch (m.state.load()) {
        case fx::kUnknownBuild: c = kOrange; return "unknown game build - left alone";
        case fx::kForeign: c = kOrange; return std::string("hooked by ") + (m.who[0] ? m.who : "another plugin") + " - left alone";
        case fx::kDelegated: c = kOrange; return "mxbfix.dlo present - protection unverified";
        case fx::kAlreadyFixed: c = kGreen; return std::string("fixed by ") + (m.who[0] ? m.who : "another plugin");
        case fx::kHookFailed: c = kRed; return "hook failed - cannot be switched on";
        default: break;
    }
    if (m.failed) { s = std::string("check failed - off (") + (m.noteReady ? m.failNote : "module unavailable") + ")"; c = kRed; }
    else if (m.nextStart && crashfix::owns(m) && m.running != crashfix::written(m)) {
        s = m.running ? "on from next start" : "active until restart"; c = kYellow;
    }
    else if (!m.running) { s = "off"; c = kGrey; }
    else if (!m.needBits) { s = "on"; c = kGreen; }
    else if ((m.passed & m.needBits) == m.needBits) { s = "on - checked against the game's code"; c = kGreen; }
    else { s = "on - checking the first calls"; c = kYellow; }
    return s;
}

void drawMenu(int W, int H, POINT mouse, bool mouseMoved) {
    const Font& f = g_font;
    const int cols = 108, lh = f.ch + 4, pad = f.cw * 2, n = fx::moduleCount();
    const int rowH = 2 * lh + 6;
    const int panelW = cols * f.cw + 2 * pad, panelH = pad * 2 + lh * 3 + n * rowH + lh * 4 + 8;
    const int x0 = (W - panelW) / 2, y0 = (H - panelH) / 2 > 0 ? (H - panelH) / 2 : 0;
    const int tx = x0 + pad;

    rect(0, 0, (float)W, (float)H, {0, 0, 0, 0.45f});
    rect((float)x0 - 1, (float)y0 - 1, (float)panelW + 2, (float)panelH + 2, {0.40f, 0.72f, 0.98f, 0.55f});
    rect((float)x0, (float)y0, (float)panelW, (float)panelH, {0.07f, 0.08f, 0.10f, 0.96f});

    int y = y0 + pad;
    text(tx, y, "MXB Runtime Fixes " MXB_FIXES_VERSION, kAccent);
    const std::string build = "game build " + fx::buildKey();
    text(tx + (cols - (int)build.size()) * f.cw, y, build, kDim);
    y += lh;
    text(tx, y, "Up/Down or mouse: select    Enter, Space or click: switch on/off    " + g_hotkeyName + " or Esc: close", kDim, cols);
    y += lh * 2;

    std::lock_guard<std::mutex> lk(g_menuMx);
    g_rowX0 = x0; g_rowX1 = x0 + panelW;
    for (int i = 0; i < n; ++i) { g_rows[i].y0 = y + i * rowH - 3; g_rows[i].y1 = y + (i + 1) * rowH - 3; }
    if (mouseMoved) { const int over = rowAt(mouse.x, mouse.y); if (over >= 0) g_sel = over; }
    for (int i = 0; i < n; ++i, y += rowH) {
        const fx::Module& m = fx::modules()[i];
        if (i == g_sel) {
            rect((float)x0 + 4, (float)y - 3, (float)panelW - 8, (float)rowH, {0.40f, 0.72f, 0.98f, 0.16f});
            rect((float)x0 + 4, (float)y - 3, 3, (float)rowH, kAccent);
        }
        Color c;
        const std::string st = statusOf(m, c);
        text(tx, y, m.running && !m.failed ? "[x]" : "[ ]", m.running && !m.failed ? kWhite : kGrey);
        text(tx + 4 * f.cw, y, m.title, kWhite, 28);
        text(tx + 33 * f.cw, y, st, c, (size_t)cols - 33);
        char numbers[200] = "";
        if (fx::activeNow(m) && m.stats) m.stats(numbers, sizeof numbers);
        text(tx + 4 * f.cw, y + lh, numbers[0] ? numbers : m.about, kDim, (size_t)cols - 4);
    }
    y += lh / 2;
    text(tx, y, fx::modules()[g_sel].about, kWhite, cols);
    y += lh + lh / 2;
    text(tx, y, "A switch takes effect at once. A switched-off fix's code stays loaded until the game closes.", kDim, cols);
    y += lh;
    {
    char b[160];
    snprintf(b, sizeof b, "Last load: %.1f s, longest since the game started: %.1f s (loads.log).   Config and logs: plugins\\mxb_fixes\\",
             loadlog::lastMs() / 1000.0, loadlog::longestMs() / 1000.0);
    text(tx, y, b, kDim, cols);
    }

    // the mouse pointer (the game may hide the system's)
    if (mouse.x >= 0 && mouse.y >= 0 && mouse.x < W && mouse.y < H) {
        const float mx = (float)mouse.x, my = (float)mouse.y, s = (float)f.ch;
        glDisable(GL_TEXTURE_2D);
        glBegin(GL_TRIANGLES);
        glColor4f(0, 0, 0, 1);
        glVertex2f(mx - 1, my - 2); glVertex2f(mx - 1, my + s * 0.95f + 2); glVertex2f(mx + s * 0.70f + 2, my + s * 0.66f + 1);
        glColor4f(1, 1, 1, 1);
        glVertex2f(mx, my); glVertex2f(mx, my + s * 0.85f); glVertex2f(mx + s * 0.62f, my + s * 0.60f);
        glEnd();
    }
}

DWORD g_firstFrame = 0;
bool g_menu = true;   // false: MXB-UI shows the settings - no menu, no input hooks, only the frame tick
void draw(HDC dc) {
    stalls::onFrame();
    loadlog::onFrame();
    ui::tick();
    crashguard::selfTestTick();
    if (!g_menu) return;
    HWND h = WindowFromDC(dc);
    if (!h || life::quitting()) return;
    attachWindow(h);
    if (!g_firstFrame) g_firstFrame = GetTickCount() | 1;
    const bool hint = g_hint && !g_open && GetTickCount() - g_firstFrame < 10000;
    if (!g_open && !hint) return;
    if (!wglGetCurrentContext()) return;
    RECT rc;
    GetClientRect(h, &rc);
    const int W = rc.right, H = rc.bottom;
    if (W < 320 || H < 200) return;

    glProc(pUseProgram, "glUseProgram");
    glProc(pBindFramebuffer, "glBindFramebuffer");
    glProc(pBindBuffer, "glBindBuffer");
    glProc(pActiveTexture, "glActiveTexture");
    // the game's state is put back exactly as it was
    GLint prog = 0, fbo = 0, pbo = 0, active = GL_TEXTURE0_;
    glGetIntegerv(GL_CURRENT_PROGRAM_, &prog);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING_, &fbo);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BIND_, &pbo);
    glGetIntegerv(GL_ACTIVE_TEXTURE_, &active);
    while (glGetError() != GL_NO_ERROR) {}   // (a query an old context does not know)
    if (pUseProgram) pUseProgram(0);
    if (pBindFramebuffer) pBindFramebuffer(GL_DRAW_FRAMEBUFFER_, 0);
    if (pBindBuffer) pBindBuffer(GL_PIXEL_UNPACK_BUFFER_, 0);
    glPushAttrib(GL_ALL_ATTRIB_BITS);
    glPushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
    if (pActiveTexture) {
        for (int u = 3; u >= 1; --u) { pActiveTexture(GL_TEXTURE0_ + u); glDisable(GL_TEXTURE_2D); }
        pActiveTexture(GL_TEXTURE0_);
    }
    glMatrixMode(GL_TEXTURE);    glPushMatrix(); glLoadIdentity();
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity(); glOrtho(0, W, H, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glViewport(0, 0, W, H);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_LIGHTING); glDisable(GL_ALPHA_TEST);
    glDisable(GL_SCISSOR_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_FOG); glDisable(GL_COLOR_MATERIAL);
    glDisable(GL_TEXTURE_GEN_S); glDisable(GL_TEXTURE_GEN_T); glDisable(GL_TEXTURE_1D);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glShadeModel(GL_SMOOTH);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

    int px = H / 42 < W / 64 ? H / 42 : W / 64;
    px = px < 11 ? 11 : px > 24 ? 24 : px;
    if (buildFont(px)) {
        if (g_open) {
            static POINT last{-1, -1};
            POINT p{-1, -1};
            if (GetCursorPos(&p)) ScreenToClient(h, &p);
            const bool moved = p.x != last.x || p.y != last.y;
            last = p;
            drawMenu(W, H, p, moved);
        } else {
            int on = 0, all = 0;
            for (int i = 0; i < fx::moduleCount(); ++i) {
                const fx::Module& m = fx::modules()[i];
                if (!strcmp(m.id, "stall_profiler")) continue;
                ++all;
                on += fx::activeNow(m);
            }
            char b[120];
            snprintf(b, sizeof b, "MXB Runtime Fixes: %d of %d fixes on - menu: %s", on, all, g_hotkeyName.c_str());
            const int w = (int)strlen(b) * g_font.cw;
            rect(8, 8, (float)w + 16, (float)g_font.ch + 10, {0.07f, 0.08f, 0.10f, 0.80f});
            text(16, 13, b, on == all ? kGreen : kYellow);
        }
    }

    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_TEXTURE);    glPopMatrix();
    glPopClientAttrib();
    glPopAttrib();
    if (pActiveTexture) pActiveTexture((GLenum)active);
    if (pBindBuffer) pBindBuffer(GL_PIXEL_UNPACK_BUFFER_, (GLuint)pbo);
    if (pBindFramebuffer) pBindFramebuffer(GL_DRAW_FRAMEBUFFER_, (GLuint)fbo);
    if (pUseProgram) pUseProgram((GLuint)prog);
}

using SwapFn = BOOL(WINAPI*)(HDC);
SwapFn oWgl = nullptr, oGdi = nullptr;
thread_local int t_depth = 0;   // (gdi32's SwapBuffers calls opengl32's: one frame, drawn once)
BOOL WINAPI hWgl(HDC dc) {
    life::Inside in;
    if (t_depth++ == 0) draw(dc);
    const BOOL r = oWgl(dc);
    --t_depth;
    return r;
}
BOOL WINAPI hGdi(HDC dc) {
    life::Inside in;
    if (t_depth++ == 0) draw(dc);
    const BOOL r = oGdi(dc);
    --t_depth;
    return r;
}

int parseHotkey(const std::string& s) {
    if (s.size() >= 2 && (s[0] == 'F' || s[0] == 'f')) {
        const int n = atoi(s.c_str() + 1);
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    return 0;
}
}  // namespace

// MinHook must be initialised already; the hooks are enabled with all the others.
// menu = false: MXB-UI shows the settings (page Plugins) - only the SwapBuffers hooks for the frame tick (load log, profiler).
bool install(bool menu) {
    g_menu = menu;
    const std::string key = fx::cfgStr("menu", "hotkey", "F7");
    if (const int vk = parseHotkey(key)) { g_hotkey = vk; g_hotkeyName = "F" + std::to_string(vk - VK_F1 + 1); }
    else logf("menu: hotkey '%s' not understood (F1 ... F24) - using F7", key.c_str());
    g_hint = fx::cfgInt("menu", "hint", 1) != 0;
    HMODULE gl = LoadLibraryA("opengl32.dll");   // (whatever the game loaded)
    HMODULE gdi = LoadLibraryA("gdi32.dll");
    int ok = 0;
    if (void* p = gl ? (void*)GetProcAddress(gl, "wglSwapBuffers") : nullptr) ok += mk(p, (void*)hWgl, (void**)&oWgl) == MH_OK;
    if (void* p = gdi ? (void*)GetProcAddress(gdi, "SwapBuffers") : nullptr) ok += mk(p, (void*)hGdi, (void**)&oGdi) == MH_OK;
    if (!menu) { logf("frame tick: %d of 2 SwapBuffers hooks (the settings are in MXB-UI: Settings > Plugins - no own menu)", ok); return ok > 0; }
    logf("menu: %d of 2 SwapBuffers hooks, hotkey %s", ok, g_hotkeyName.c_str());
    installInputHooks();
    return ok > 0;
}

bool g_detached = true;
bool detached() { return g_detached; }
void uninstall() {
    g_open = false;
    // Our window procedure leaves the chain - unless someone subclassed after us: then it must stay
    // (and only passes messages on).
    if (g_hwnd && g_origProc) {
        if (GetWindowLongPtr(g_hwnd, GWLP_WNDPROC) == (LONG_PTR)wndProc) SetWindowLongPtr(g_hwnd, GWLP_WNDPROC, (LONG_PTR)g_origProc);
        else { g_dead = true; g_detached = false; }
    }
}
}  // namespace overlay
