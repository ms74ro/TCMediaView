// Hosts MediaView.wlx64 like Lister. harness dll file [-quick] [-dark] [-size WxH] steps...
// steps: drag:x1,y1,x2,y2  wait:ms key:VKhex shot:file.bmp next:file click:x,y dbl:x,y move:x,y full-shot:file.bmp
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string>
static HWND g_child; static int g_next;
static LRESULT CALLBACK P(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_SIZE && g_child && GetParent(g_child) == h) MoveWindow(g_child, 0, 0, LOWORD(l), HIWORD(l), TRUE);
    if (m == WM_COMMAND && HIWORD(w) == 0xFFFA) { printf("itm_next received\n"); g_next++; }
    if (m == WM_KEYDOWN) printf("host got key %02X\n", (unsigned)w);
    return DefWindowProcW(h, m, w, l);
}
static void Pump(DWORD ms) { DWORD t = GetTickCount(); MSG m; do { while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) { if (m.message == WM_LBUTTONDOWN || m.message == WM_LBUTTONUP || m.message == WM_MOUSEWHEEL) { POINT c; GetCursorPos(&c); LASTINPUTINFO li = {sizeof li}; GetLastInputInfo(&li); wchar_t cn[64]; GetClassNameW(m.hwnd, cn, 64); printf("  [mouse] msg %04X %ls at %d,%d cursor %ld,%ld last real input %lu ms ago\n", m.message, cn, (short)LOWORD(m.lParam), (short)HIWORD(m.lParam), c.x, c.y, GetTickCount() - li.dwTime); } TranslateMessage(&m); DispatchMessageW(&m); } Sleep(5); } while (GetTickCount() - t < ms); }
static void Shot(const wchar_t* f, RECT r) {
    int w = r.right - r.left, h = r.bottom - r.top; HDC sd = GetDC(0), md = CreateCompatibleDC(sd); HBITMAP b = CreateCompatibleBitmap(sd, w, h); SelectObject(md, b);
    BitBlt(md, 0, 0, w, h, sd, r.left, r.top, SRCCOPY); BITMAPINFOHEADER bi = {sizeof bi, w, h, 1, 24}; int st = (w * 3 + 3) & ~3; BYTE* p = new BYTE[st * h];
    GetDIBits(md, b, 0, h, p, (BITMAPINFO*)&bi, 0); BITMAPFILEHEADER fh = {0x4D42, (DWORD)(54 + st * h), 0, 0, 54}; FILE* o = _wfopen(f, L"wb"); fwrite(&fh, 14, 1, o); fwrite(&bi, 40, 1, o); fwrite(p, st * h, 1, o); fclose(o); delete[] p;
}
int wmain(int c, wchar_t** a) {
    setvbuf(stdout, 0, _IONBF, 0); SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HMODULE d = LoadLibraryW(a[1]); if (!d) return printf("load failed %lu\n", GetLastError());
    auto load = (HWND(__stdcall*)(HWND, WCHAR*, int))GetProcAddress(d, "ListLoadW"); auto next = (int(__stdcall*)(HWND, HWND, WCHAR*, int))GetProcAddress(d, "ListLoadNextW");
    auto close = (void(__stdcall*)(HWND))GetProcAddress(d, "ListCloseWindow"); auto det = (int(__stdcall*)(char*, int))GetProcAddress(d, "ListGetDetectString");
    bool quick = false; int fl = 0, W = 1100, H = 720, i = 3;
    for (; i < c && a[i][0] == '-'; i++) { if (!wcscmp(a[i], L"-quick")) quick = true; if (!wcscmp(a[i], L"-dark")) fl = 128; if (!wcscmp(a[i], L"-size")) swscanf(a[++i], L"%dx%d", &W, &H); }
    char ds[4096]; det(ds, 4096); printf("detect length %zu\n", strlen(ds));
    WNDCLASSW wc = {}; wc.lpfnWndProc = P; wc.hInstance = GetModuleHandle(0); wc.lpszClassName = quick ? L"TTOTAL_CMD" : L"TLister"; RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_TOPMOST, wc.lpszClassName, L"harness", WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN, 60, 60, W, H, 0, 0, wc.hInstance, 0);
    _mm_setcsr(_mm_getcsr() & ~0x0E80);                 // like Free Pascal: invalid / div0 / overflow unmasked
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    g_child = load(w, a[2], fl); QueryPerformanceCounter(&t1); printf("ListLoadW %p in %.0f ms\n", g_child, (t1.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart);
    if (!g_child) return 4;
    for (; i < c; i++) {
        std::wstring s = a[i], v = s.substr(s.find(L':') + 1); int x = 0, y = 0; swscanf(v.c_str(), L"%d,%d", &x, &y);
        if (s.rfind(L"wait", 0) == 0) Pump(_wtoi(v.c_str()));
        else if (s.rfind(L"key", 0) == 0) { PostMessageW(g_child, WM_KEYDOWN, wcstol(v.c_str(), 0, 16), 0); Pump(150); }
        else if (s.rfind(L"next", 0) == 0) printf("next -> %d\n", next(w, g_child, &v[0], fl));
        else if (s.rfind(L"shot", 0) == 0) { RECT r; GetClientRect(g_child, &r); MapWindowPoints(g_child, 0, (POINT*)&r, 2); Shot(v.c_str(), r); }
        else if (s.rfind(L"drag", 0) == 0) {                          // both points in client coordinates of the view; the move goes to whoever has the capture
            int x2 = 0, y2 = 0; swscanf(v.c_str(), L"%d,%d,%d,%d", &x, &y, &x2, &y2);
            POINT p = {x, y}, e = {x2, y2}; ClientToScreen(g_child, &p); ClientToScreen(g_child, &e); HWND t = g_child;
            for (;;) { POINT q = p; ScreenToClient(t, &q); HWND n = ChildWindowFromPointEx(t, q, CWP_SKIPDISABLED | CWP_SKIPINVISIBLE); if (!n || n == t) break; t = n; }
            wchar_t cn[64]; GetClassNameW(t, cn, 64); POINT q = p; ScreenToClient(t, &q); SendMessageW(t, WM_LBUTTONDOWN, 1, MAKELPARAM(q.x, q.y));
            HWND cap = GetCapture(); wchar_t cc[64] = L"none"; if (cap) GetClassNameW(cap, cc, 64); printf("%ls -> %ls, capture %ls\n", s.c_str(), cn, cc);
            if (cap) { for (int k = 1; k <= 8; k++) { q = {p.x + (e.x - p.x) * k / 8, p.y + (e.y - p.y) * k / 8}; ScreenToClient(cap, &q); SendMessageW(cap, WM_MOUSEMOVE, 1, MAKELPARAM(q.x, q.y)); Pump(20); }
                SendMessageW(cap, WM_LBUTTONUP, 0, MAKELPARAM(q.x, q.y)); }
            Pump(200);
        }
        else if (s.rfind(L"click", 0) == 0 || s.rfind(L"dbl", 0) == 0 || s.rfind(L"move", 0) == 0) {   // client coordinates of the view, sent to the window found there
            POINT p = {x, y}; ClientToScreen(g_child, &p); HWND t = g_child;
            for (;;) { POINT q = p; ScreenToClient(t, &q); HWND n = ChildWindowFromPointEx(t, q, CWP_SKIPDISABLED | CWP_SKIPINVISIBLE); if (!n || n == t) break; t = n; }
            wchar_t cn[64]; GetClassNameW(t, cn, 64); ScreenToClient(t, &p); LPARAM l = MAKELPARAM(p.x, p.y); printf("%ls -> %ls\n", s.c_str(), cn);
            PostMessageW(t, WM_MOUSEMOVE, 0, l);
            if (s[0] != 'm') { PostMessageW(t, WM_LBUTTONDOWN, 1, l); PostMessageW(t, WM_LBUTTONUP, 0, l); }
            if (s[0] == 'd') { PostMessageW(t, WM_LBUTTONDBLCLK, 1, l); PostMessageW(t, WM_LBUTTONUP, 0, l); }
            Pump(200);
        }
    }
    QueryPerformanceCounter(&t0); close(g_child); QueryPerformanceCounter(&t1); printf("close in %.0f ms\n", (t1.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart);
    return 0;
}

