// A stand-in for the game, to try the plugin without MX Bikes: a window with a legacy OpenGL
// context that loads mxb_fixes.dlo, calls its Startup and swaps frames. Since this program is not
// mxbikes.exe, every fix must report "unknown game build - left alone"; the menu must open with
// the hotkey, take the keys (none may reach this window) and toggle modules in the config.
// Writes host_hint.bmp / host_menu.bmp (what was on screen) next to itself and prints what it saw.
//
//   menu_host.exe [path\to\mxb_fixes.dlo]
#include <windows.h>
#include <GL/gl.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "../src/mxb_api.h"
#include <vector>

static int g_keysSeen = 0, g_mouseSeen = 0;
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN || m == WM_KEYUP || m == WM_CHAR) ++g_keysSeen;
    if (m == WM_LBUTTONDOWN || m == WM_LBUTTONUP || m == WM_MOUSEWHEEL) ++g_mouseSeen;
    if (m == WM_CLOSE) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(h, m, w, l);
}
static void pump() {
    MSG msg;
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageA(&msg); }
}
static void frames(HDC dc, int n) {
    for (int i = 0; i < n; ++i) {
        pump();
        glClearColor(0.15f, 0.30f, 0.45f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glBegin(GL_TRIANGLES);
        glColor3f(1, 0.5f, 0); glVertex2f(-0.6f, -0.6f); glVertex2f(0.6f, -0.6f); glVertex2f(0, 0.7f);
        glEnd();
        SwapBuffers(dc);
        Sleep(10);
    }
}
static void shot(const std::string& file, int w, int h) {
    std::vector<unsigned char> px((size_t)w * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_FRONT);
    glReadPixels(0, 0, w, h, GL_BGR_EXT, GL_UNSIGNED_BYTE, px.data());
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    const int row = (w * 3 + 3) & ~3;
    fh.bfType = 0x4D42; fh.bfOffBits = sizeof fh + sizeof ih; fh.bfSize = fh.bfOffBits + row * h;
    ih.biSize = sizeof ih; ih.biWidth = w; ih.biHeight = h; ih.biPlanes = 1; ih.biBitCount = 24;
    if (FILE* f = fopen(file.c_str(), "wb")) {
        fwrite(&fh, sizeof fh, 1, f); fwrite(&ih, sizeof ih, 1, f);
        const unsigned char padBytes[3] = {};
        for (int y = 0; y < h; ++y) { fwrite(&px[(size_t)y * w * 3], 1, (size_t)w * 3, f); fwrite(padBytes, 1, (size_t)row - w * 3, f); }
        fclose(f);
    }
}
static void key(HWND h, int vk) { PostMessageA(h, WM_KEYDOWN, vk, 1); PostMessageA(h, WM_KEYUP, vk, 0xC0000001); }

int main(int argc, char** argv) {
    char self[MAX_PATH];
    GetModuleFileNameA(nullptr, self, MAX_PATH);
    std::string dir(self);
    dir = dir.substr(0, dir.find_last_of("\\/"));
    const std::string dlo = argc > 1 ? argv[1] : dir + "\\mxb_fixes.dlo";

    WNDCLASSA wc{};
    wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleA(nullptr); wc.lpszClassName = "mxb_fixes_host"; wc.style = CS_OWNDC;
    RegisterClassA(&wc);
    RECT r{0, 0, 1280, 720};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND h = CreateWindowA(wc.lpszClassName, "mxb_fixes menu host", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, r.right - r.left, r.bottom - r.top, nullptr,
                           nullptr, wc.hInstance, nullptr);
    HDC dc = GetDC(h);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof pfd; pfd.nVersion = 1; pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER | PFD_SWAP_COPY;
    pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32; pfd.cDepthBits = 24;
    SetPixelFormat(dc, ChoosePixelFormat(dc, &pfd), &pfd);
    HGLRC rc = wglCreateContext(dc);
    wglMakeCurrent(dc, rc);
    printf("GL: %s\n", (const char*)glGetString(GL_VERSION));

    HMODULE m = LoadLibraryA(dlo.c_str());
    if (!m) { printf("FAIL: cannot load %s (%lu)\n", dlo.c_str(), GetLastError()); return 1; }
    auto startup = (int (*)(char*))GetProcAddress(m, "Startup");
    auto shutdown = (void (*)())GetProcAddress(m, "Shutdown");
    auto modId = (char* (*)())GetProcAddress(m, "GetModID");
    if (!startup || !shutdown || !modId) { printf("FAIL: plugin interface missing\n"); return 1; }
    printf("GetModID: %s, Startup: %d\n", modId(), startup((char*)""));

    int fails = 0;
    auto expect = [&](bool ok, const char* what) { printf("%s: %s\n", ok ? "ok  " : "FAIL", what); fails += !ok; };
    frames(dc, 20);
    shot(dir + "\\host_hint.bmp", 1280, 720);

    key(h, 'A');
    frames(dc, 3);
    expect(g_keysSeen >= 2, "menu closed: a key reaches the window");   // (down, char, up)
    g_keysSeen = 0;
    key(h, VK_F7);   // open
    frames(dc, 3);
    key(h, 'A'); key(h, VK_DOWN); key(h, VK_DOWN); key(h, VK_RETURN);   // third module: switched
    PostMessageA(h, WM_LBUTTONDOWN, 0, MAKELPARAM(5, 5));
    PostMessageA(h, WM_LBUTTONUP, 0, MAKELPARAM(5, 5));
    frames(dc, 5);
    shot(dir + "\\host_menu.bmp", 1280, 720);
    expect(g_keysSeen == 0 && g_mouseSeen == 0, "menu open: no key and no click reaches the window");
    expect(GetAsyncKeyState(VK_SHIFT) == 0, "menu open: GetAsyncKeyState answers 'nothing held'");
    const std::string cfg = dir + "\\mxb_fixes\\mxb_fixes.ini";
    const int before = GetPrivateProfileIntA("modules", "zlib", -1, cfg.c_str());
    key(h, VK_RETURN);   // and back
    frames(dc, 3);
    const int after = GetPrivateProfileIntA("modules", "zlib", -1, cfg.c_str());
    // (this host is not mxbikes.exe: zlib's code is unknown here, so it cannot be switched on)
    expect(before == 0 && after == 0, "a module that cannot be used is not switched on");
    key(h, VK_F7);   // close
    frames(dc, 3);
    expect(g_keysSeen == 0, "the hotkey itself never reaches the window");
    key(h, 'A');
    frames(dc, 3);
    expect(g_keysSeen >= 2, "menu closed again: keys reach the window");

    // live switching: the stall profiler (last entry) goes on and off without a restart
    key(h, VK_F7); frames(dc, 3);
    key(h, VK_END); key(h, VK_RETURN); frames(dc, 3);
    expect(GetPrivateProfileIntA("modules", "stall_profiler", -1, cfg.c_str()) == 1, "stall profiler switched on while running");
    expect(GetFileAttributesA((dir + "\\mxb_fixes\\stalls.log").c_str()) != INVALID_FILE_ATTRIBUTES, "and it starts its log");
    key(h, VK_RETURN); frames(dc, 3);
    expect(GetPrivateProfileIntA("modules", "stall_profiler", -1, cfg.c_str()) == 0, "and switched off again");
    key(h, VK_F7); frames(dc, 3);

    // the load log: an event, then 1.3 s without a frame (like a load), then frames again
    auto eventInit = (void (*)(void*, int))GetProcAddress(m, "EventInit");
    SPluginsBikeEvent_t ev{};
    strcpy(ev.m_szTrackName, "TestTrack");
    strcpy(ev.m_szBikeName, "TestBike");
    if (eventInit) eventInit(&ev, (int)sizeof ev);
    Sleep(1300);
    frames(dc, 3);
    shutdown();
    std::string loads;
    if (FILE* f = fopen((dir + "\\mxb_fixes\\loads.log").c_str(), "rb")) {
        char b[4096];
        size_t n;
        while ((n = fread(b, 1, sizeof b, f)) > 0) loads.append(b, n);
        fclose(f);
    }
    expect(loads.find("--- game start") != std::string::npos, "loads.log: the game start with the modules");
    expect(loads.find("event: track \"TestTrack\", bike \"TestBike\"") != std::string::npos, "loads.log: the event from EventInit");
    expect(loads.find(" 1.3 s") != std::string::npos && loads.find("track \"TestTrack\"", loads.find(" 1.3 s")) != std::string::npos,
           "loads.log: the 1.3 s gap, named with the event");
    expect(loads.find("--- game closed") != std::string::npos, "loads.log: the session summary");
    printf("%s", loads.c_str());

    printf(fails ? "%d check(s) FAILED\n" : "all checks passed\n", fails);
    return fails ? 1 : 0;
}
