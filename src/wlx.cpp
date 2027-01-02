// MediaView Lister plugin (WLX): modern audio/video viewer on top of libmpv, UI drawn with Direct2D.
#include "common.h"
#include "formats.h"
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <d2d1.h>
#include <dwrite.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <thread>

// Total Commander subclasses the window it gets from ListLoad and drops its messages once it is no longer inside Lister.
// So TC gets a plain frame (kFrame) that never moves; the view inside it (kMain) is what goes full screen.
static const wchar_t* kFrame = L"ms74ro.MediaView", *kMain = L"ms74ro.MediaView.View", *kVideo = L"ms74ro.MediaView.Video", *kBar = L"ms74ro.MediaView.Bar";
enum { WM_MPV = WM_APP + 1, WM_WAVE, WM_PLACE, T_FOCUS = 1, T_HIDE, T_TOAST, T_CLOSE };
enum { lcp_darkmode = 128, lcp_darkmodenative = 256, lc_copy = 1, lc_newparams = 2, itm_next = 0xFFFA };
enum { O_TIME = 1, O_DUR, O_PAUSE, O_VOL, O_MUTE, O_EOF, O_SPEED, O_TRACKS, O_CHAPTERS, O_LOOP, O_VPARAMS, O_APARAMS, O_HWDEC };
enum { kBarH = 72, kInfoW = 330, kInfoMin = 240, kBins = 3000 };

static bool g_ro = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_ROMANIAN;
#define T(en, ro) (g_ro ? L##ro : L##en)

static ID2D1Factory* g_d2d;
static IDWriteFactory* g_dw;
static IDWriteTextFormat *g_fText, *g_fBold, *g_fSmall, *g_fTitle, *g_fIcon, *g_fIconBig;

struct Settings { int volume = 80, mute = 0, info = 0, quickAutoplay = 0, closeAtEnd = 0, infoW = kInfoW, keepWin = 0, winMax = 0; RECT win{}; std::wstring ini; } g_set;
static std::once_flag g_setOnce;

static void LoadSettings() {
    wchar_t p[1024]; GetModuleFileNameW(g_inst, p, 1024);
    std::wstring s(p); s.resize(s.find_last_of(L'\\') + 1);
    if (g_set.ini.empty()) g_set.ini = s + L"MediaView.ini";
    auto get = [](const wchar_t* k, int d) { return (int)GetPrivateProfileIntW(L"MediaView", k, d, g_set.ini.c_str()); };
    g_set.volume = std::clamp(get(L"Volume", 80), 0, 130); g_set.mute = get(L"Mute", 0);
    g_set.info = get(L"InfoPanel", 0); g_set.quickAutoplay = get(L"QuickViewAutoplay", 0); g_set.closeAtEnd = get(L"CloseAtEnd", 0);
    g_set.infoW = std::max<int>(get(L"InfoWidth", kInfoW), kInfoMin);
    g_set.keepWin = get(L"KeepWindow", 0); g_set.winMax = get(L"WindowMaximized", 0);
    g_set.win = {get(L"WindowLeft", 0), get(L"WindowTop", 0), get(L"WindowRight", 0), get(L"WindowBottom", 0)};
}
static void SaveSettings() {
    auto put = [](const wchar_t* k, int v) { WritePrivateProfileStringW(L"MediaView", k, std::to_wstring(v).c_str(), g_set.ini.c_str()); };
    put(L"Volume", g_set.volume); put(L"Mute", g_set.mute); put(L"InfoPanel", g_set.info); put(L"QuickViewAutoplay", g_set.quickAutoplay); put(L"CloseAtEnd", g_set.closeAtEnd);
    put(L"InfoWidth", g_set.infoW);
    put(L"KeepWindow", g_set.keepWin);
    if (g_set.win.right > g_set.win.left) {
        put(L"WindowLeft", g_set.win.left); put(L"WindowTop", g_set.win.top); put(L"WindowRight", g_set.win.right); put(L"WindowBottom", g_set.win.bottom);
        put(L"WindowMaximized", g_set.winMax);
    }
}

static std::wstring Fmt(const wchar_t* f, ...) {
    wchar_t b[512]; va_list a; va_start(a, f); _vsnwprintf_s(b, 512, _TRUNCATE, f, a); va_end(a); return b;
}
static std::wstring TimeStr(double t) {
    int s = (int)std::max(0.0, t);
    return s >= 3600 ? Fmt(L"%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60) : Fmt(L"%d:%02d", s / 60, s % 60);
}

// ------------------------------------------------------------------ waveform: second mpv core writes PCM into a named pipe
struct Wave {
    std::thread th;
    HANDLE cancel = CreateEventW(0, TRUE, FALSE, 0);
    std::mutex m;
    std::vector<float> peak = std::vector<float>(kBins, 0.f);
    int done = 0;
    HWND notify = 0;
    ~Wave() { SetEvent(cancel); if (th.joinable()) th.join(); CloseHandle(cancel); }

    void Run(std::string file) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        static std::atomic<int> seq{0};
        std::wstring name = Fmt(L"\\\\.\\pipe\\mediaview_%lu_%d", GetCurrentProcessId(), ++seq);
        HANDLE pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                       PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 1 << 16, 1 << 16, 0, 0);
        if (pipe == INVALID_HANDLE_VALUE) return;
        mpv_handle* h = mpv.mpv_create();
        OVERLAPPED ov{}; ov.hEvent = CreateEventW(0, TRUE, FALSE, 0);
        const int rate = 11025;
        if (h) {
            const char* o[][2] = {{"config", "no"}, {"load-scripts", "no"}, {"ytdl", "no"}, {"terminal", "no"}, {"idle", "yes"}, {"vid", "no"}, {"sid", "no"},
                {"ao", "pcm"}, {"ao-pcm-waveheader", "no"}, {"audio-format", "s16"}, {"audio-samplerate", "11025"}, {"audio-channels", "mono"},
                {"access-references", "no"}, {"autoload-files", "no"}, {"replaygain", "no"}};
            for (auto& e : o) mpv.mpv_set_option_string(h, e[0], e[1]);
            mpv.mpv_set_option_string(h, "ao-pcm-file", U8(name).c_str());
            if (mpv.mpv_initialize(h) >= 0) {
                const char* load[] = {"loadfile", file.c_str(), nullptr};
                mpv.mpv_command_async(h, 0, load);
                if (WaitIo(h, pipe, ov, ConnectNamedPipe(pipe, &ov), nullptr)) {
                    double dur = PropNum(h, "duration");
                    std::vector<short> buf(16384);
                    unsigned long long pos = 0; DWORD n = 0; ULONGLONG last = 0;
                    BYTE odd = 0; bool hasOdd = false;
                    while (dur > 0 && WaitIo(h, pipe, ov, ReadFile(pipe, (BYTE*)buf.data() + hasOdd, (DWORD)(buf.size() * 2 - 1), 0, &ov), &n)) {
                        if (hasOdd) *(BYTE*)buf.data() = odd;
                        n += hasOdd; hasOdd = n & 1; if (hasOdd) odd = ((BYTE*)buf.data())[n - 1];
                        std::lock_guard<std::mutex> l(m);
                        for (DWORD i = 0; i < n / 2; i++, pos++) {
                            int b = (int)(pos / (dur * rate) * kBins);
                            if (b >= kBins) b = kBins - 1;
                            peak[b] = std::max(peak[b], std::abs((float)buf[i]) / 32768.f);
                            done = b;
                        }
                        if (GetTickCount64() - last > 150) { last = GetTickCount64(); PostMessageW(notify, WM_WAVE, 0, 0); }
                    }
                    { std::lock_guard<std::mutex> l(m); if (pos) done = kBins; }
                    PostMessageW(notify, WM_WAVE, 0, 0);
                }
            }
        }
        CancelIo(pipe); DisconnectNamedPipe(pipe); CloseHandle(pipe);      // unblocks mpv if it is still writing
        if (h) mpv.mpv_terminate_destroy(h);
        CloseHandle(ov.hEvent);
    }
    bool WaitIo(mpv_handle* h, HANDLE pipe, OVERLAPPED& ov, BOOL ok, DWORD* n) {
        DWORD e = ok ? 0 : GetLastError(), dummy;
        if (!ok && e == ERROR_PIPE_CONNECTED) return true;
        if (!ok && e != ERROR_IO_PENDING) return false;
        HANDLE w[2] = {ov.hEvent, cancel};
        for (;;) {
            DWORD r = WaitForMultipleObjects(2, w, FALSE, 100);
            if (r == WAIT_OBJECT_0) return GetOverlappedResult(pipe, &ov, n ? n : &dummy, FALSE) != 0;
            bool dead = r == WAIT_OBJECT_0 + 1;
            while (!dead) {
                mpv_event* ev = mpv.mpv_wait_event(h, 0);
                if (ev->event_id == MPV_EVENT_NONE) break;
                if (ev->event_id == MPV_EVENT_SHUTDOWN || (ev->event_id == MPV_EVENT_END_FILE && !n)) dead = true;    // no audio: nobody will connect
            }
            if (dead) { CancelIo(pipe); GetOverlappedResult(pipe, &ov, &dummy, TRUE); return false; }
        }
    }
};

// ------------------------------------------------------------------ view
struct Track { int id; bool sel; std::wstring type, label; };
struct Chapter { double t; std::wstring title; };
struct InfoLine { std::wstring k, v; };            // empty v = section header
enum BtnId { B_NONE, B_PLAY, B_MUTE, B_VOL, B_SPEED, B_LOOP, B_AUDIO, B_SUB, B_CHAP, B_SHOT, B_INFO, B_FULL, B_SEEK, B_SPLIT, B_SCROLL };
struct Btn { BtnId id; D2D1_RECT_F r; };

struct Theme { D2D1_COLOR_F bg, bar, text, dim, line, accent, hover; };
static D2D1_COLOR_F C(unsigned rgb, float a = 1) { return D2D1::ColorF(rgb, a); }

struct Surface {
    HWND h = 0; ID2D1HwndRenderTarget* rt = nullptr; ID2D1SolidColorBrush* br = nullptr;
    void Drop() { if (br) br->Release(); if (rt) rt->Release(); br = nullptr; rt = nullptr; }
};

struct View {
    HWND frame = 0, hwnd = 0, video = 0, bar = 0, tip = 0, lister = 0, prevFocus = 0;
    Surface sMain, sBar;
    mpv_handle* h = nullptr;
    Wave* wave = nullptr;
    std::wstring file, title, artist, album, error, toast;
    bool quick = false, wraps = false, dark = true, loaded = false, isVideo = false, hasCover = false, full = false, barShown = true, info = false;
    bool pause = false, mute = false, eof = false, loop = false;
    double time = 0, dur = 0, speed = 1; int vol = 80;
    std::vector<Track> tracks; std::vector<Chapter> chapters; std::vector<InfoLine> lines;
    std::vector<Btn> btns; BtnId hot = B_NONE, drag = B_NONE; float hoverX = -1;
    D2D1_RECT_F waveR{}, infoR{}, contentR{}, coverR{};
    float scroll = 0, infoH = 0, grab = 0;
    LONG_PTR restoreStyle = 0; POINT lastMouse{};
    ULONGLONG lastPaint = 0;

    float Scale() const { return GetDpiForWindow(hwnd) / 96.f; }
    Theme Th() const {
        if (dark || full) return {C(0x121316), C(0x1B1D21), C(0xF0F1F3), C(0x9CA1AA), C(0x3A3E46), C(0xFF9F45), C(0xFFFFFF, .09f)};
        return {C(0xF6F6F7), C(0xFFFFFF), C(0x1A1C20), C(0x646A75), C(0xD2D5DA), C(0xC2570C), C(0x000000, .07f)};
    }
};
static thread_local int t_hooks; static thread_local HHOOK t_hook;

static void Cmd(View* v, std::initializer_list<const char*> a) {
    std::vector<const char*> c(a); c.push_back(nullptr);
    if (v->h) mpv.mpv_command_async(v->h, 0, c.data());
}
static void Set(View* v, const char* k, const std::string& val) { Cmd(v, {"set", k, val.c_str()}); }
static void RepaintBar(View* v) { InvalidateRect(v->bar, 0, FALSE); }
static void RepaintAll(View* v) { InvalidateRect(v->hwnd, 0, FALSE); RepaintBar(v); }

static void Toast(View* v, const std::wstring& s) {            // short feedback line in the control bar
    v->toast = s; SetTimer(v->hwnd, T_TOAST, 1600, 0); RepaintBar(v);
}

static void InitGraphics() {
    if (g_d2d) return;
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2d);
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&g_dw);
    if (!g_d2d || !g_dw) return;
    auto has = [](const wchar_t* n) {
        IDWriteFontCollection* c = nullptr; UINT32 i; BOOL e = FALSE;
        if (SUCCEEDED(g_dw->GetSystemFontCollection(&c))) { c->FindFamilyName(n, &i, &e); c->Release(); }
        return e != 0;
    };
    const wchar_t* ui = has(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
    const wchar_t* ic = has(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    auto mk = [](IDWriteTextFormat** f, const wchar_t* fam, float sz, DWRITE_FONT_WEIGHT w, bool center) {
        if (FAILED(g_dw->CreateTextFormat(fam, 0, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sz, L"", f))) return;
        (*f)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        (*f)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (center) (*f)->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        DWRITE_TRIMMING t = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0}; IDWriteInlineObject* s = nullptr;
        g_dw->CreateEllipsisTrimmingSign(*f, &s); (*f)->SetTrimming(&t, s); if (s) s->Release();
    };
    mk(&g_fText, ui, 13, DWRITE_FONT_WEIGHT_NORMAL, false);
    mk(&g_fBold, ui, 13, DWRITE_FONT_WEIGHT_SEMI_BOLD, false);
    mk(&g_fSmall, ui, 12, DWRITE_FONT_WEIGHT_NORMAL, false);
    mk(&g_fTitle, ui, 22, DWRITE_FONT_WEIGHT_SEMI_BOLD, false);
    mk(&g_fIcon, ic, 16, DWRITE_FONT_WEIGHT_NORMAL, true);
    mk(&g_fIconBig, ic, 64, DWRITE_FONT_WEIGHT_NORMAL, true);
}

// ------------------------------------------------------------------ drawing
struct Painter {
    ID2D1HwndRenderTarget* rt; ID2D1SolidColorBrush* br;
    void Fill(D2D1_RECT_F r, D2D1_COLOR_F c, float rad = 0) {
        br->SetColor(c);
        if (rad > 0) rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br); else rt->FillRectangle(r, br);
    }
    void Text(const std::wstring& s, IDWriteTextFormat* f, D2D1_RECT_F r, D2D1_COLOR_F c, DWRITE_TEXT_ALIGNMENT al = DWRITE_TEXT_ALIGNMENT_LEADING) {
        if (!f || r.right <= r.left) return;
        br->SetColor(c); f->SetTextAlignment(al);
        rt->DrawText(s.c_str(), (UINT32)s.size(), f, r, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void Icon(wchar_t g, IDWriteTextFormat* f, D2D1_RECT_F r, D2D1_COLOR_F c) { Text(std::wstring(1, g), f, r, c, DWRITE_TEXT_ALIGNMENT_CENTER); }
};
static float TextWidth(const std::wstring& s, IDWriteTextFormat* f) {
    IDWriteTextLayout* l = nullptr; DWRITE_TEXT_METRICS m{};
    if (f && SUCCEEDED(g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 4000, 50, &l))) { f->GetTextAlignment(); l->GetMetrics(&m); l->Release(); }
    return m.widthIncludingTrailingWhitespace;
}

template <class F> static void Paint(View* v, Surface& s, F draw) {
    PAINTSTRUCT ps; BeginPaint(s.h, &ps);
    RECT r; GetClientRect(s.h, &r);
    D2D1_SIZE_U sz = {(UINT32)std::max<LONG>(r.right, 1), (UINT32)std::max<LONG>(r.bottom, 1)};
    if (!s.rt && g_d2d) {
        g_d2d->CreateHwndRenderTarget(D2D1::RenderTargetProperties(), D2D1::HwndRenderTargetProperties(s.h, sz), &s.rt);
        if (s.rt) s.rt->CreateSolidColorBrush(C(0), &s.br);
    }
    if (s.rt && s.br) {
        D2D1_SIZE_U cur = s.rt->GetPixelSize();
        if (cur.width != sz.width || cur.height != sz.height) s.rt->Resize(sz);
        float k = 96.f * v->Scale();
        s.rt->SetDpi(k, k);
        s.rt->BeginDraw();
        Painter p{s.rt, s.br};
        draw(p, r.right / v->Scale(), r.bottom / v->Scale());
        if (s.rt->EndDraw() == D2DERR_RECREATE_TARGET) { s.Drop(); InvalidateRect(s.h, 0, FALSE); }
    }
    EndPaint(s.h, &ps);
}

static int CountTracks(View* v, const wchar_t* type) {
    int n = 0; for (auto& t : v->tracks) n += t.type == type; return n;
}

static void LayoutBar(View* v, float w) {
    v->btns.clear();
    v->btns.push_back({B_SEEK, {12, 4, w - 12, 26}});
    v->btns.push_back({B_PLAY, {8, 28, 48, 64}});
    // what fits is decided by importance, the order on screen is fixed
    struct Opt { BtnId id; float w; bool want; };
    Opt byPrio[] = {{B_FULL, 36, true}, {B_MUTE, 36, true}, {B_INFO, 36, true}, {B_SUB, 36, v->isVideo}, {B_AUDIO, 36, CountTracks(v, L"audio") > 1},
                    {B_CHAP, 36, !v->chapters.empty()}, {B_SPEED, 48, true}, {B_VOL, 84, true}, {B_LOOP, 36, true}, {B_SHOT, 36, v->isVideo}};
    float room = w - 48 - 8 - (v->dur >= 3600 ? 136 : 104);
    unsigned fit = 0;
    for (auto& o : byPrio) if (o.want && o.w <= room) { room -= o.w; fit |= 1u << o.id; } else if (o.want) break;
    static const BtnId order[] = {B_FULL, B_INFO, B_SHOT, B_LOOP, B_SPEED, B_CHAP, B_AUDIO, B_SUB, B_VOL, B_MUTE};
    float x = w - 8;
    for (BtnId id : order) if (fit & 1u << id) {
        float bw = id == B_VOL ? 84.f : id == B_SPEED ? 48.f : 36.f;
        v->btns.push_back({id, {x - bw, 28, x, 64}}); x -= bw;
    }
}
static const Btn* Find(View* v, BtnId id) { for (auto& b : v->btns) if (b.id == id) return &b; return nullptr; }

static void DrawBar(View* v, Painter& p, float w, float h) {
    Theme t = v->Th();
    LayoutBar(v, w);
    p.rt->Clear(t.bar);
    const Btn* seek = Find(v, B_SEEK);
    float x0 = seek->r.left, x1 = seek->r.right, y = 15, th = v->hot == B_SEEK || v->drag == B_SEEK ? 3.f : 2.f;
    double frac = v->dur > 0 ? std::clamp(v->time / v->dur, 0.0, 1.0) : 0;
    float px = x0 + (float)frac * (x1 - x0);
    p.Fill({x0, y - th, x1, y + th}, t.line, th);
    p.Fill({x0, y - th, px, y + th}, t.accent, th);
    if (v->dur > 0) for (auto& c : v->chapters) if (c.t > 0) {
        float cx = x0 + (float)(c.t / v->dur) * (x1 - x0);
        p.Fill({cx - 1, y - th, cx + 1, y + th}, t.bar);
    }
    p.br->SetColor(t.accent); p.rt->FillEllipse(D2D1::Ellipse({px, y}, th + 4, th + 4), p.br);

    float left = w;
    for (auto& b : v->btns) if (b.id != B_SEEK) {
        if (b.id != B_PLAY) left = std::min(left, b.r.left);
        if (v->hot == b.id && b.id != B_VOL) p.Fill({b.r.left + 2, b.r.top + 2, b.r.right - 2, b.r.bottom - 2}, t.hover, 6);
        wchar_t g = 0; bool on = false;
        switch (b.id) {
        case B_PLAY: g = v->eof ? 0xE72C : v->pause ? 0xE768 : 0xE769; break;
        case B_MUTE: g = v->mute || !v->vol ? 0xE74F : 0xE767; break;
        case B_LOOP: g = 0xE8EE; on = v->loop; break;
        case B_AUDIO: g = 0xE8D6; break;
        case B_SUB: g = 0xE7F0; for (auto& k : v->tracks) on |= k.type == L"sub" && k.sel; break;
        case B_CHAP: g = 0xE8FD; break;
        case B_SHOT: g = 0xE722; break;
        case B_INFO: g = 0xE946; on = v->info; break;
        case B_FULL: g = v->full ? 0xE73F : 0xE740; break;
        case B_SPEED: p.Text(Fmt(L"%g\u00D7", v->speed), g_fBold, b.r, v->speed != 1 ? t.accent : t.text, DWRITE_TEXT_ALIGNMENT_CENTER); break;
        case B_VOL: {
            float a = b.r.left + 6, z = b.r.right - 10, cy = 46, kx = a + (z - a) * std::min(v->vol, 100) / 100.f;
            p.Fill({a, cy - 2, z, cy + 2}, t.line, 2);
            p.Fill({a, cy - 2, kx, cy + 2}, v->mute ? t.dim : t.text, 2);
            p.br->SetColor(v->mute ? t.dim : t.text); p.rt->FillEllipse(D2D1::Ellipse({kx, cy}, 5, 5), p.br);
            break;
        }
        default: break;
        }
        if (g) p.Icon(g, g_fIcon, b.r, on ? t.accent : t.text);
    }
    std::wstring s = TimeStr(v->time) + L" / " + TimeStr(v->dur);
    D2D1_COLOR_F col = t.dim;
    if (!v->toast.empty()) { s = v->toast; col = t.text; }
    else if (v->hoverX >= 0 && v->dur > 0) {
        double at = v->hoverX * v->dur; s = TimeStr(at); col = t.text;
        const Chapter* cur = nullptr; for (auto& c : v->chapters) if (c.t <= at) cur = &c;
        if (cur && !cur->title.empty()) s += L"  " + cur->title;
    }
    p.Text(s, g_fText, {54, 28, left - 4, 64}, col);
}

static void DrawWave(View* v, Painter& p, Theme& t) {
    D2D1_RECT_F r = v->waveR;
    if (r.right <= r.left || !v->wave) return;
    std::lock_guard<std::mutex> l(v->wave->m);
    int n = std::max(1, (int)((r.right - r.left) / 4));
    float mx = 0.05f; for (float f : v->wave->peak) mx = std::max(mx, f);
    float cy = (r.top + r.bottom) / 2, hh = (r.bottom - r.top) / 2, played = v->dur > 0 ? (float)(v->time / v->dur) * n : 0;
    for (int i = 0; i < n; i++) {
        int a = i * kBins / n, b = std::max(a + 1, (i + 1) * kBins / n);
        float pk = 0; if (a < v->wave->done) for (int k = a; k < b; k++) pk = std::max(pk, v->wave->peak[k]);
        float bh = std::max(1.f, pk / mx * hh), x = r.left + i * 4.f;
        p.Fill({x, cy - bh, x + 3, cy + bh}, i < played ? t.accent : t.line, 1.5f);
    }
}

static D2D1_RECT_F Thumb(View* v) {                // scroll thumb of the info panel, empty when everything fits
    D2D1_RECT_F r = v->infoR; float view = r.bottom - r.top;
    if (view <= 0 || v->infoH <= view + .5f) return {};
    float len = std::max(24.f, view * view / v->infoH), y = r.top + (view - len) * v->scroll / (v->infoH - view);
    return {r.right - 11, y + 2, r.right - 1, y + len - 2};
}

static void DrawMain(View* v, Painter& p, float, float) {
    Theme t = v->Th();
    p.rt->Clear(v->isVideo ? C(0) : t.bg);
    D2D1_RECT_F c = v->contentR;
    if (!v->error.empty()) p.Text(v->error, g_fText, c, t.dim, DWRITE_TEXT_ALIGNMENT_CENTER);
    else if (v->loaded && !v->isVideo) {
        D2D1_RECT_F k = v->coverR;
        if (!v->hasCover && k.right > k.left) { p.Fill(k, t.bar, 8); p.Icon(0xEC4F, g_fIconBig, k, t.line); }
        float y = v->waveR.top - 74, m = 24;
        p.Text(v->title, g_fTitle, {c.left + m, y, c.right - m, y + 32}, t.text, DWRITE_TEXT_ALIGNMENT_CENTER);
        std::wstring s = v->artist; if (!v->album.empty()) s += (s.empty() ? L"" : L"  \u00B7  ") + v->album;
        p.Text(s, g_fText, {c.left + m, y + 32, c.right - m, y + 54}, t.dim, DWRITE_TEXT_ALIGNMENT_CENTER);
        DrawWave(v, p, t);
    }
    D2D1_RECT_F r = v->infoR;
    if (r.right > r.left) {
        p.Fill(r, t.bar);
        p.rt->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
        // long values wrap, so everything is measured first: the scroll range depends on the width
        const float kw = 112, vx = r.left + 18 + kw, view = r.bottom - r.top;
        std::vector<std::pair<IDWriteTextLayout*, float>> val;
        float total = 24;
        for (auto& l : v->lines) {
            IDWriteTextLayout* tl = nullptr; float rowH = 34;
            if (!l.v.empty()) {
                rowH = 21;
                if (g_fSmall && SUCCEEDED(g_dw->CreateTextLayout(l.v.c_str(), (UINT32)l.v.size(), g_fSmall, std::max(20.f, r.right - 14 - vx), 10000, &tl))) {
                    DWRITE_TEXT_METRICS m{};
                    tl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                    tl->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);   // file names have no spaces
                    DWRITE_TRIMMING none = {DWRITE_TRIMMING_GRANULARITY_NONE, 0, 0}; tl->SetTrimming(&none, nullptr);
                    if (SUCCEEDED(tl->GetMetrics(&m))) rowH = std::max(21.f, std::ceil(m.height) + 5);
                }
            }
            val.push_back({tl, rowH}); total += rowH;
        }
        v->infoH = total;
        v->scroll = std::clamp(v->scroll, 0.f, std::max(0.f, total - view));
        float y = r.top + 12 - v->scroll;
        for (size_t i = 0; i < v->lines.size(); i++) {
            auto& l = v->lines[i]; auto [tl, rowH] = val[i];
            if (l.v.empty()) p.Text(l.k, g_fBold, {r.left + 18, y + 8, r.right - 14, y + 32}, t.accent);
            else {
                p.Text(l.k, g_fSmall, {r.left + 18, y, vx - 6, y + 21}, t.dim);
                if (tl) { p.br->SetColor(t.text); p.rt->DrawTextLayout({vx, y + 2}, tl, p.br); tl->Release(); }
            }
            y += rowH;
        }
        D2D1_RECT_F th = Thumb(v);
        if (th.bottom > th.top) p.Fill({th.left + 3, th.top, th.right - 3, th.bottom}, v->drag == B_SCROLL ? t.accent : t.line, 2);
        if (r.left > 0) p.Fill({r.left, r.top, r.left + (v->drag == B_SPLIT ? 2.f : 1.f), r.bottom}, v->drag == B_SPLIT ? t.accent : t.line);
        p.rt->PopAxisAlignedClip();
    }
}

// ------------------------------------------------------------------ layout
static void Layout(View* v) {
    RECT rc; GetClientRect(v->hwnd, &rc);
    float k = v->Scale(), w = rc.right / k, h = rc.bottom / k;
    int barPx = (int)(kBarH * k + .5f);
    SetWindowPos(v->bar, HWND_TOP, 0, rc.bottom - barPx, rc.right, barPx, SWP_NOACTIVATE | (v->full && !v->barShown ? SWP_HIDEWINDOW : SWP_SHOWWINDOW));
    D2D1_RECT_F c = {0, 0, w, v->full && v->isVideo ? h : std::max(0.f, h - kBarH)};
    v->infoR = {};
    float ih = v->full && v->isVideo && !v->barShown ? h : h - kBarH;
    if (v->info && !v->lines.empty()) {
        if (w >= 640) { float iw = std::min((float)g_set.infoW, w - 240); v->infoR = {w - iw, 0, w, ih}; c.right -= iw; }
        else { float y = std::floor(c.bottom * .5f); v->infoR = {0, y, w, ih}; c.bottom = y; }
    }
    v->contentR = c;
    v->coverR = v->waveR = {};
    D2D1_RECT_F vid{};
    if (v->isVideo) vid = c;
    else {
        float cw = c.right - c.left, ch = c.bottom - c.top, wh = std::clamp(ch * .2f, 28.f, 96.f);
        float side = std::min({cw - 48, ch - wh - 24 - 74 - 40, 380.f});
        float block = (side > 72 ? side + 16 : 0) + 74 + wh, top = c.top + std::max(8.f, (ch - block) / 2);
        if (side > 72) {
            float cx = (c.left + c.right) / 2;
            v->coverR = {cx - side / 2, top, cx + side / 2, top + side}; top += side + 16;
            if (v->hasCover) vid = v->coverR;
        }
        v->waveR = {c.left + 24, top + 74, c.right - 24, top + 74 + wh};
    }
    bool show = v->loaded && v->error.empty() && vid.right > vid.left;
    if (!show) vid = c;                            // hidden but full size: mpv sizes a new video output from this window
    SetWindowPos(v->video, HWND_BOTTOM, (int)(vid.left * k), (int)(vid.top * k), (int)((vid.right - vid.left) * k), (int)((vid.bottom - vid.top) * k),
                 SWP_NOACTIVATE | (show ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    RepaintAll(v);
}

// ------------------------------------------------------------------ media information
static std::wstring Kbps(double bps) { return bps >= 1e7 ? Fmt(L"%.1f Mbps", bps / 1e6) : Fmt(L"%.0f kbps", bps / 1e3); }

static void RefreshInfo(View* v) {
    if (!v->loaded) return;
    mpv_handle* h = v->h;
    v->tracks.clear(); v->chapters.clear(); v->lines.clear();
    v->isVideo = v->hasCover = false;
    auto add = [&](const std::wstring& k, const std::wstring& val) { if (!val.empty()) v->lines.push_back({k, val}); };
    auto head = [&](const std::wstring& k) { v->lines.push_back({k, L""}); };

    size_t slash = v->file.find_last_of(L'\\');
    std::wstring name = v->file.substr(slash + 1);
    double size = PropNum(h, "file-size");
    head(T("File", "Fișier"));
    add(T("Name", "Nume"), name);
    add(T("Container", "Container"), ContainerName(PropStr(h, "file-format"), v->file));
    if (size > 0) add(T("Size", "Dimensiune"), size >= 1 << 30 ? Fmt(L"%.2f GB", size / (1 << 30)) : Fmt(L"%.2f MB", size / (1 << 20)));
    if (v->dur > 0) {
        add(T("Duration", "Durată"), TimeStr(v->dur));
        if (size > 0) add(T("Total bitrate", "Bitrate total"), Kbps(size * 8 / v->dur));
    }

    Prop tr(h, "track-list");
    int num[3] = {};
    for (int i = 0; i < tr.count(); i++) {
        const mpv_node* n = tr.at(i);
        Track t; t.id = (int)NodeNum(n, "id"); t.sel = NodeNum(n, "selected") != 0; t.type = NodeStr(n, "type");
        std::wstring codec = CodecName(NodeStr(n, "codec")), lang = NodeStr(n, "lang"), title = NodeStr(n, "title"), prof = NodeStr(n, "codec-profile");
        int ch = (int)NodeNum(n, "demux-channel-count"); double br = NodeNum(n, "demux-bitrate"), sr = NodeNum(n, "demux-samplerate");
        bool art = NodeNum(n, "albumart") || NodeNum(n, "image");
        if (t.type == L"video" && art) { v->hasCover = true; continue; }
        if (!prof.empty()) codec += L", " + prof;
        t.label = lang.empty() ? L"" : L"[" + lang + L"] ";
        if (!title.empty()) t.label += title + L" \u2013 ";
        t.label += codec; if (ch) t.label += L", " + ChannelName(ch);
        if (NodeNum(n, "default")) t.label += T(" (default)", " (implicit)");
        if (NodeNum(n, "forced")) t.label += T(" (forced)", " (forțat)");
        if (t.type == L"video") {
            v->isVideo = true;
            head(++num[0] > 1 ? Fmt(L"Video #%d", num[0]) : L"Video");
            add(L"Codec", codec);
            int w = (int)NodeNum(n, "demux-w"), hh = (int)NodeNum(n, "demux-h"); double fps = NodeNum(n, "demux-fps");
            if (w) add(T("Resolution", "Rezoluție"), Fmt(L"%d \u00D7 %d", w, hh));
            if (fps > 0) add(T("Frame rate", "Cadre/s"), Fmt(L"%.4g fps", fps));
            if (br > 0) add(L"Bitrate", Kbps(br));
            if (t.sel) {
                Prop vp(h, "video-params");
                std::wstring gamma = NodeStr(&vp.n, "gamma"), hw = PropStr(h, "hwdec-current");
                std::wstring pf = NodeStr(&vp.n, "hw-pixelformat"); if (pf.empty()) pf = NodeStr(&vp.n, "pixelformat");
                add(T("Pixel format", "Format pixel"), pf);
                int dv = (int)NodeNum(n, "dolby-vision-profile");
                std::wstring hdr = dv ? Fmt(L"Dolby Vision (P%d)", dv) : gamma == L"pq" ? L"HDR10 (PQ)" : gamma == L"hlg" ? L"HLG" : gamma.empty() ? L"" : L"SDR";
                add(T("Dynamic range", "Gamă dinamică"), hdr);
                add(T("Color space", "Spațiu culoare"), NodeStr(&vp.n, "primaries"));
                if (!gamma.empty()) add(T("Decoding", "Decodare"), hw.empty() || hw == L"no" ? L"CPU" : L"GPU (" + hw + L")");
            }
        } else if (t.type == L"audio") {
            head(++num[1] > 1 ? Fmt(L"Audio #%d", num[1]) : L"Audio");
            add(L"Codec", codec);
            if (ch) add(T("Channels", "Canale"), ChannelName(ch));
            if (sr > 0) add(T("Sample rate", "Eșantionare"), Fmt(L"%g kHz", sr / 1000));
            if (br > 0) add(L"Bitrate", Kbps(br));
            if (t.sel) { Prop ap(h, "audio-params"); add(T("Sample format", "Format eșantion"), NodeStr(&ap.n, "format")); }
            add(T("Language", "Limbă"), lang); add(T("Title", "Titlu"), title);
        }
        v->tracks.push_back(t);
    }
    bool first = true;
    for (auto& t : v->tracks) if (t.type == L"sub") {
        if (first) head(T("Subtitles", "Subtitrări"));
        first = false; add(Fmt(L"#%d", t.id), t.label);
    }
    Prop ch(h, "chapter-list");
    for (int i = 0; i < ch.count(); i++) v->chapters.push_back({NodeNum(ch.at(i), "time"), NodeStr(ch.at(i), "title")});
    if (!v->chapters.empty()) {
        head(T("Chapters", "Capitole"));
        for (auto& c : v->chapters) add(TimeStr(c.t), c.title.empty() ? L"\u2013" : c.title);
    }
    Prop md(h, "metadata");
    v->title = NodeStr(&md.n, "title"); v->artist = NodeStr(&md.n, "artist"); v->album = NodeStr(&md.n, "album");
    if (v->title.empty()) v->title = name;
    if (md.n.format == MPV_FORMAT_NODE_MAP && md.n.u.list->num) {
        head(T("Tags", "Etichete"));
        for (int i = 0; i < md.n.u.list->num; i++) {
            std::wstring val = NodeStr(&md.n, md.n.u.list->keys[i]);
            for (auto& c : val) if (c == L'\n' || c == L'\r') c = L' ';
            add(U16(md.n.u.list->keys[i]), val);
        }
    }
    Layout(v);
}

static void CopyInfo(View* v) {
    std::wstring s;
    for (auto& l : v->lines) s += l.v.empty() ? L"\r\n" + l.k + L"\r\n" : L"  " + l.k + L": " + l.v + L"\r\n";
    if (s.empty() || !OpenClipboard(v->hwnd)) return;
    EmptyClipboard();
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * 2);
    memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * 2); GlobalUnlock(g);
    if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
    CloseClipboard();
    Toast(v, T("Info copied", "Informații copiate"));
}

// ------------------------------------------------------------------ actions
static void LoadFile(View* v, const std::wstring& file) {
    delete v->wave; v->wave = nullptr;
    KillTimer(v->hwnd, T_CLOSE);
    v->file = file; v->loaded = v->eof = false; v->error.clear(); v->toast.clear(); v->lines.clear(); v->tracks.clear(); v->chapters.clear();
    v->title = v->artist = v->album = L""; v->time = v->dur = 0; v->scroll = 0;
    Set(v, "pause", v->quick && !g_set.quickAutoplay ? "yes" : "no");
    Set(v, "speed", "1"); Set(v, "aid", "auto"); Set(v, "sid", "auto");
    std::string f = U8(file);
    Cmd(v, {"loadfile", f.c_str(), "replace"});
}

static void SeekFrac(View* v, double f, bool exact) {
    if (v->dur <= 0) return;
    f = std::clamp(f, 0.0, 1.0); v->time = f * v->dur;
    char b[40]; sprintf_s(b, "%.3f", v->time);
    Cmd(v, {"seek", b, exact ? "absolute+exact" : "absolute+keyframes"});
    RepaintAll(v);
}
static void SeekRel(View* v, int s) { Cmd(v, {"seek", std::to_string(s).c_str(), "relative+exact"}); }
static void SetVolume(View* v, int vol) {
    v->vol = std::clamp(vol, 0, 130); Set(v, "volume", std::to_string(v->vol));
    if (v->mute) Set(v, "mute", "no");
    Toast(v, Fmt(T("Volume %d%%", "Volum %d%%"), v->vol));
}
static void SetSpeed(View* v, double s) { s = std::clamp(s, 0.25, 4.0); char b[16]; sprintf_s(b, "%.2f", s); Set(v, "speed", b); }
static void TogglePlay(View* v) {
    if (v->eof) { Cmd(v, {"seek", "0", "absolute"}); Set(v, "pause", "no"); }
    else Cmd(v, {"cycle", "pause"});
}

static void Snapshot(View* v) {
    PWSTR pics = nullptr;
    if (!v->isVideo || FAILED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, 0, &pics))) return;
    std::wstring dir = std::wstring(pics) + L"\\MediaView"; CoTaskMemFree(pics);
    CreateDirectoryW(dir.c_str(), 0);
    std::wstring name = v->file.substr(v->file.find_last_of(L'\\') + 1); name.resize(name.find_last_of(L'.'));
    int ms = (int)(v->time * 1000);
    std::wstring out = dir + L"\\" + name + Fmt(L"_%02d-%02d-%02d.%03d.png", ms / 3600000, ms / 60000 % 60, ms / 1000 % 60, ms % 1000);
    Cmd(v, {"screenshot-to-file", U8(out).c_str(), "subtitles"});
    Toast(v, T("Saved in Pictures\\MediaView", "Salvat în Imagini\\MediaView"));
}

// The size of the F3 window is the host's business; with KeepWindow on, media files get their own.
static void KeepPlace(View* v) {
    HWND root = GetAncestor(v->lister, GA_ROOT); WINDOWPLACEMENT p = {sizeof p};
    if (v->quick || !g_set.keepWin || !root || !GetWindowPlacement(root, &p) || IsIconic(root)) return;
    g_set.win = p.rcNormalPosition; g_set.winMax = IsZoomed(root) != 0;
    if (!g_set.winMax) {                                          // a window snapped to a screen edge reports its size from before
        MONITORINFO mi = {sizeof mi}; GetMonitorInfoW(MonitorFromWindow(root, MONITOR_DEFAULTTONEAREST), &mi);
        GetWindowRect(root, &g_set.win);
        OffsetRect(&g_set.win, mi.rcMonitor.left - mi.rcWork.left, mi.rcMonitor.top - mi.rcWork.top);   // placements use work area coordinates
    }
}
static void RestorePlace(View* v) {
    HWND root = GetAncestor(v->lister, GA_ROOT); WINDOWPLACEMENT p = {sizeof p}; RECT r = g_set.win;
    if (v->quick || !g_set.keepWin || !root || r.right - r.left < 200 || r.bottom - r.top < 150 || !GetWindowPlacement(root, &p)) return;
    RECT grip = {r.left, r.top, r.right, r.top + 40};             // the title bar has to be reachable, the monitor may be gone
    HMONITOR on = MonitorFromRect(&grip, MONITOR_DEFAULTTONULL);
    if (!on) {
        MONITORINFO mi = {sizeof mi}; GetMonitorInfoW(MonitorFromWindow(root, MONITOR_DEFAULTTONEAREST), &mi); RECT a = mi.rcWork;
        LONG w = std::min(r.right - r.left, a.right - a.left), h = std::min(r.bottom - r.top, a.bottom - a.top);
        r.left = (a.left + a.right - w) / 2; r.top = (a.top + a.bottom - h) / 2; r.right = r.left + w; r.bottom = r.top + h;
    }
    bool vis = IsWindowVisible(root) != 0;
    if (EqualRect(&p.rcNormalPosition, &r) && (!vis || (IsZoomed(root) != 0) == (g_set.winMax != 0))) return;
    p.rcNormalPosition = r; p.flags = 0;
    p.showCmd = !vis ? SW_HIDE : g_set.winMax ? SW_SHOWMAXIMIZED : SW_SHOWNOACTIVATE;
    SetWindowPlacement(root, &p);
}

static void ShowBar(View* v, bool on) {
    if (v->barShown != on) { v->barShown = on; Layout(v); }
}
static void ToggleFull(View* v) {
    if (!v->full) {
        v->prevFocus = GetFocus();
        v->restoreStyle = GetWindowLongPtrW(v->hwnd, GWL_STYLE);
        MONITORINFO mi = {sizeof mi}; GetMonitorInfoW(MonitorFromWindow(v->frame, MONITOR_DEFAULTTONEAREST), &mi);
        v->full = true; v->barShown = true;
        ShowWindow(v->hwnd, SW_HIDE);
        SetParent(v->hwnd, 0);
        SetWindowLongPtrW(v->hwnd, GWL_STYLE, WS_POPUP | WS_CLIPCHILDREN);
        SetWindowPos(v->hwnd, HWND_TOPMOST, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        SetForegroundWindow(v->hwnd); SetFocus(v->hwnd);
        GetCursorPos(&v->lastMouse); SetTimer(v->hwnd, T_HIDE, 2200, 0);
    } else {
        v->full = false; KillTimer(v->hwnd, T_HIDE);
        ShowWindow(v->hwnd, SW_HIDE);
        SetWindowLongPtrW(v->hwnd, GWL_STYLE, v->restoreStyle & ~(LONG_PTR)WS_VISIBLE);
        SetParent(v->hwnd, v->frame);
        RECT r; GetClientRect(v->frame, &r);
        SetWindowPos(v->hwnd, HWND_TOP, 0, 0, r.right, r.bottom, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        SetForegroundWindow(GetAncestor(v->lister, GA_ROOT));
        SetFocus(v->quick && IsWindow(v->prevFocus) ? v->prevFocus : v->hwnd);
    }
    Layout(v);
}

static void AddSubtitle(View* v) {
    wchar_t f[1024] = L"";
    OPENFILENAMEW o = {sizeof o}; o.hwndOwner = v->hwnd; o.lpstrFile = f; o.nMaxFile = 1024;
    o.lpstrFilter = L"Subtitles\0*.srt;*.ass;*.ssa;*.sub;*.vtt;*.sup;*.idx\0*.*\0*.*\0";
    std::wstring dir = v->file.substr(0, v->file.find_last_of(L'\\')); o.lpstrInitialDir = dir.c_str();
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&o)) Cmd(v, {"sub-add", U8(f).c_str(), "select"});
}

static void Menu(View* v, BtnId what, POINT at) {
    enum { M_AUDIO = 1000, M_SUB = 2000, M_SPEED = 3000, M_CHAP = 4000, M_ADDSUB = 1, M_COPY, M_INFO, M_FULL, M_SHOT, M_LOOP, M_PLAY, M_AUTO, M_CLOSE, M_KEEP };
    static const double speeds[] = {.5, .75, 1, 1.25, 1.5, 1.75, 2, 3};
    auto esc = [](std::wstring s) { for (size_t i = 0; (i = s.find(L'&', i)) != std::wstring::npos; i += 2) s.insert(i, 1, L'&'); return s; };
    auto fill = [&](HMENU m, BtnId id) {
        if (id == B_AUDIO || id == B_SUB) {
            const wchar_t* type = id == B_AUDIO ? L"audio" : L"sub"; int base = id == B_AUDIO ? M_AUDIO : M_SUB; bool any = false;
            for (auto& t : v->tracks) if (t.type == type) { any |= t.sel; AppendMenuW(m, t.sel ? MF_CHECKED : 0, base + t.id, esc(t.label).c_str()); }
            AppendMenuW(m, any ? 0 : MF_CHECKED, base, T("Off", "Dezactivat"));
            if (id == B_SUB) { AppendMenuW(m, MF_SEPARATOR, 0, 0); AppendMenuW(m, 0, M_ADDSUB, T("Load subtitle file...", "Încarcă fișier de subtitrare...")); }
        } else if (id == B_SPEED) {
            for (int i = 0; i < 8; i++) AppendMenuW(m, std::abs(speeds[i] - v->speed) < .01 ? MF_CHECKED : 0, M_SPEED + i, Fmt(L"%g\u00D7", speeds[i]).c_str());
        } else if (id == B_CHAP) {
            int cur = -1; for (size_t i = 0; i < v->chapters.size(); i++) if (v->chapters[i].t <= v->time + .05) cur = (int)i;
            for (size_t i = 0; i < v->chapters.size(); i++)
                AppendMenuW(m, (int)i == cur ? MF_CHECKED : 0, M_CHAP + i, (TimeStr(v->chapters[i].t) + L"   " + esc(v->chapters[i].title)).c_str());
        }
    };
    HMENU m = CreatePopupMenu();
    if (what != B_NONE) fill(m, what);
    else {
        AppendMenuW(m, 0, M_PLAY, v->pause ? T("Play\tSpace", "Redare\tSpațiu") : T("Pause\tSpace", "Pauză\tSpațiu"));
        auto sub = [&](BtnId id, const wchar_t* n) { HMENU s = CreatePopupMenu(); fill(s, id); AppendMenuW(m, MF_POPUP, (UINT_PTR)s, n); };
        if (CountTracks(v, L"audio")) sub(B_AUDIO, T("Audio track", "Pistă audio"));
        if (v->isVideo) sub(B_SUB, T("Subtitles", "Subtitrări"));
        if (!v->chapters.empty()) sub(B_CHAP, T("Chapters", "Capitole"));
        sub(B_SPEED, T("Speed", "Viteză"));
        AppendMenuW(m, v->loop ? MF_CHECKED : 0, M_LOOP, T("Repeat\tL", "Repetă\tL"));
        AppendMenuW(m, MF_SEPARATOR, 0, 0);
        if (v->isVideo) AppendMenuW(m, 0, M_SHOT, T("Save frame as PNG\tC", "Salvează cadrul ca PNG\tC"));
        AppendMenuW(m, v->info ? MF_CHECKED : 0, M_INFO, T("Technical info\tI", "Informații tehnice\tI"));
        AppendMenuW(m, 0, M_COPY, T("Copy technical info", "Copiază informațiile tehnice"));
        AppendMenuW(m, v->full ? MF_CHECKED : 0, M_FULL, T("Full screen\tF", "Ecran complet\tF"));
        AppendMenuW(m, MF_SEPARATOR, 0, 0);
        if (!v->quick) AppendMenuW(m, g_set.closeAtEnd ? MF_CHECKED : 0, M_CLOSE, T("Close window when finished", "Închide fereastra la final"));
        if (!v->quick) AppendMenuW(m, g_set.keepWin ? MF_CHECKED : 0, M_KEEP, T("Remember window size", "Ține minte dimensiunea ferestrei"));
        AppendMenuW(m, g_set.quickAutoplay ? MF_CHECKED : 0, M_AUTO, T("Autoplay in Quick View", "Redare automată în Quick View"));
    }
    int c = TrackPopupMenu(m, TPM_RETURNCMD | (what != B_NONE ? TPM_BOTTOMALIGN : 0), at.x, at.y, 0, v->hwnd, 0);
    DestroyMenu(m);
    auto pick = [&](const char* prop, int id) { Set(v, prop, id ? std::to_string(id) : "no"); };
    if (c >= M_CHAP) Cmd(v, {"set", "chapter", std::to_string(c - M_CHAP).c_str()});
    else if (c >= M_SPEED) SetSpeed(v, speeds[c - M_SPEED]);
    else if (c >= M_SUB) pick("sid", c - M_SUB);
    else if (c >= M_AUDIO) pick("aid", c - M_AUDIO);
    else switch (c) {
        case M_ADDSUB: AddSubtitle(v); break;
        case M_COPY: CopyInfo(v); break;
        case M_INFO: v->info = !v->info; g_set.info = v->info; Layout(v); break;
        case M_FULL: ToggleFull(v); break;
        case M_SHOT: Snapshot(v); break;
        case M_LOOP: Cmd(v, {"cycle-values", "loop-file", "inf", "no"}); break;
        case M_PLAY: TogglePlay(v); break;
        case M_CLOSE: g_set.closeAtEnd = !g_set.closeAtEnd; SaveSettings(); break;
        case M_KEEP: g_set.keepWin = !g_set.keepWin; KeepPlace(v); SaveSettings(); break;
        case M_AUTO: g_set.quickAutoplay = !g_set.quickAutoplay; SaveSettings(); break;
    }
}

static void Click(View* v, BtnId id) {
    switch (id) {
    case B_PLAY: TogglePlay(v); break;
    case B_MUTE: Cmd(v, {"cycle", "mute"}); break;
    case B_LOOP: Cmd(v, {"cycle-values", "loop-file", "inf", "no"}); break;
    case B_SHOT: Snapshot(v); break;
    case B_INFO: v->info = !v->info; g_set.info = v->info; Layout(v); break;
    case B_FULL: ToggleFull(v); break;
    case B_AUDIO: case B_SUB: case B_CHAP: case B_SPEED: {
        const Btn* b = Find(v, id); if (!b) return;
        POINT p = {(LONG)(b->r.left * v->Scale()), (LONG)(b->r.top * v->Scale())}; ClientToScreen(v->bar, &p);
        Menu(v, id, p); break;
    }
    default: break;
    }
}

static bool HandleKey(View* v, WPARAM k) {
    bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    if (GetKeyState(VK_MENU) < 0) return false;
    if (ctrl && k != VK_LEFT && k != VK_RIGHT) return false;        // Ctrl+C, Ctrl+Q ... belong to Lister
    int step = ctrl ? 60 : shift ? 1 : 5;
    switch (k) {
    case VK_SPACE: case VK_MEDIA_PLAY_PAUSE: TogglePlay(v); break;
    case VK_LEFT: SeekRel(v, -step); break;
    case VK_RIGHT: SeekRel(v, step); break;
    case VK_UP: SetVolume(v, v->vol + 5); break;
    case VK_DOWN: SetVolume(v, v->vol - 5); break;
    case VK_HOME: Cmd(v, {"seek", "0", "absolute"}); break;
    case VK_PRIOR: if (v->chapters.empty()) SeekRel(v, -60); else Cmd(v, {"add", "chapter", "-1"}); break;
    case VK_NEXT: if (v->chapters.empty()) SeekRel(v, 60); else Cmd(v, {"add", "chapter", "1"}); break;
    case VK_OEM_COMMA: Cmd(v, {"frame-back-step"}); break;
    case VK_OEM_PERIOD: Cmd(v, {"frame-step"}); break;
    case VK_OEM_4: SetSpeed(v, v->speed - .25); break;              // [
    case VK_OEM_6: SetSpeed(v, v->speed + .25); break;              // ]
    case VK_BACK: SetSpeed(v, 1); break;
    case 'M': Click(v, B_MUTE); break;
    case 'L': Click(v, B_LOOP); break;
    case 'I': Click(v, B_INFO); break;
    case 'C': Click(v, B_SHOT); break;
    case 'A': Cmd(v, {"cycle", "aid"}); break;
    case 'S': Cmd(v, {"cycle", "sid"}); break;
    case 'F': case VK_F11: case VK_RETURN: ToggleFull(v); break;
    case VK_ESCAPE: if (!v->full) return false; ToggleFull(v); break;
    default: return false;
    }
    return true;
}

// ------------------------------------------------------------------ mpv events
static void OnMpv(View* v) {
    bool info = false, bar = false;
    while (v->h) {
        mpv_event* e = mpv.mpv_wait_event(v->h, 0);
        if (e->event_id == MPV_EVENT_NONE) break;
        if (e->event_id == MPV_EVENT_FILE_LOADED) {
            v->loaded = true; info = true;
            v->dur = PropNum(v->h, "duration");
        } else if (e->event_id == MPV_EVENT_END_FILE) {
            auto* f = (mpv_event_end_file*)e->data;
            if (f->reason == MPV_END_FILE_REASON_ERROR) {
                v->error = std::wstring(T("Cannot play this file: ", "Fișierul nu poate fi redat: ")) + U16(mpv.mpv_error_string(f->error));
                Layout(v);
            }
        } else if (e->event_id == MPV_EVENT_PROPERTY_CHANGE) {
            auto* p = (mpv_event_property*)e->data;
            double d = p->format == MPV_FORMAT_DOUBLE ? *(double*)p->data : 0;
            bool f = p->format == MPV_FORMAT_FLAG && *(int*)p->data;
            switch (e->reply_userdata) {
            case O_TIME:
                if (p->format == MPV_FORMAT_DOUBLE && v->drag != B_SEEK) v->time = d;
                if (GetTickCount64() - v->lastPaint > 60) {
                    v->lastPaint = GetTickCount64(); bar = true;
                    if (!v->isVideo && v->waveR.right > v->waveR.left) InvalidateRect(v->hwnd, 0, FALSE);
                }
                break;
            case O_DUR: v->dur = d; bar = true; break;
            case O_PAUSE: v->pause = f; bar = true; break;
            case O_VOL: v->vol = (int)(d + .5); g_set.volume = v->vol; bar = true; break;
            case O_MUTE: v->mute = f; g_set.mute = f; bar = true; break;
            case O_SPEED: v->speed = d; bar = true; break;
            case O_LOOP: v->loop = p->format == MPV_FORMAT_STRING && strcmp(*(char**)p->data, "no"); bar = true; break;
            case O_EOF:
                if (f && !v->eof && v->loaded && !v->quick && v->drag == B_NONE) {
                    // Total Commander moves on only while there are more selected files. Double Commander goes through the
                    // whole folder and starts over, so waiting for "no next file" would never end: close right away there.
                    if (!(g_set.closeAtEnd && v->wraps)) PostMessageW(v->lister, WM_COMMAND, MAKELONG(0, itm_next), (LPARAM)v->frame);
                    if (g_set.closeAtEnd) SetTimer(v->hwnd, T_CLOSE, 700, 0);                        // no next file by then (LoadFile stops the timer): close
                }
                v->eof = f; bar = true; break;
            default: info = true;
            }
        }
    }
    if (info && v->loaded) {
        RefreshInfo(v);
        if (!v->isVideo && !v->wave && v->dur > 0) {
            v->wave = new Wave; v->wave->notify = v->hwnd;
            v->wave->th = std::thread(&Wave::Run, v->wave, U8(v->file));
        }
    }
    if (bar) RepaintBar(v);
}

static bool StartMpv(View* v) {
    if (!LoadMpv() || !(v->h = mpv.mpv_create())) return false;
    int64_t wid = (int64_t)(intptr_t)v->video;
    mpv.mpv_set_option(v->h, "wid", MPV_FORMAT_INT64, &wid);
    const char* o[][2] = {{"config", "no"}, {"load-scripts", "no"}, {"ytdl", "no"}, {"terminal", "no"}, {"idle", "yes"}, {"keep-open", "yes"}, {"osc", "no"},
        {"osd-level", "0"}, {"input-default-bindings", "no"}, {"input-vo-keyboard", "no"}, {"input-cursor", "no"}, {"cursor-autohide", "no"},
        {"vo", "gpu-next,gpu"}, {"gpu-context", "d3d11"}, {"hwdec", "auto-safe"}, {"sub-auto", "fuzzy"}, {"access-references", "no"},
        {"audio-display", "embedded-first"}, {"volume-max", "130"}, {"audio-client-name", "MediaView"}, {"hr-seek", "yes"}};
    for (auto& e : o) mpv.mpv_set_option_string(v->h, e[0], e[1]);
    mpv.mpv_set_option_string(v->h, "volume", std::to_string(g_set.volume).c_str());
    mpv.mpv_set_option_string(v->h, "mute", g_set.mute ? "yes" : "no");
    if (const wchar_t* log = _wgetenv(L"MEDIAVIEW_LOG")) mpv.mpv_set_option_string(v->h, "log-file", U8(log).c_str());
    if (mpv.mpv_initialize(v->h) < 0) return false;
    struct { int id; const char* n; mpv_format f; } obs[] = {{O_TIME, "time-pos", MPV_FORMAT_DOUBLE}, {O_DUR, "duration", MPV_FORMAT_DOUBLE},
        {O_PAUSE, "pause", MPV_FORMAT_FLAG}, {O_VOL, "volume", MPV_FORMAT_DOUBLE}, {O_MUTE, "mute", MPV_FORMAT_FLAG}, {O_EOF, "eof-reached", MPV_FORMAT_FLAG},
        {O_SPEED, "speed", MPV_FORMAT_DOUBLE}, {O_LOOP, "loop-file", MPV_FORMAT_STRING}, {O_TRACKS, "track-list", MPV_FORMAT_NONE},
        {O_CHAPTERS, "chapter-list", MPV_FORMAT_NONE}, {O_VPARAMS, "video-params", MPV_FORMAT_NONE}, {O_APARAMS, "audio-params", MPV_FORMAT_NONE},
        {O_HWDEC, "hwdec-current", MPV_FORMAT_NONE}};
    for (auto& e : obs) mpv.mpv_observe_property(v->h, e.id, e.n, e.f);
    mpv.mpv_set_wakeup_callback(v->h, [](void* w) { PostMessageW((HWND)w, WM_MPV, 0, 0); }, v->hwnd);
    return true;
}

// ------------------------------------------------------------------ windows
static bool IsClass(HWND h, const wchar_t* cls) { wchar_t c[40]; return h && GetClassNameW(h, c, 40) && !wcscmp(c, cls); }

// The host may swallow keys (shortcuts) before they reach the focused window; a message hook sees them first.
static LRESULT CALLBACK GetMsgProc(int code, WPARAM wp, LPARAM lp) {
    MSG* m = (MSG*)lp;
    if (code == HC_ACTION && wp == PM_REMOVE && m->message == WM_KEYDOWN && IsClass(m->hwnd, kMain)) {
        FpuGuard fpu;
        View* v = (View*)GetWindowLongPtrW(m->hwnd, GWLP_USERDATA);
        GUITHREADINFO gi = {sizeof gi};                            // an open context menu reads its keys from the same queue
        bool menu = GetGUIThreadInfo(GetCurrentThreadId(), &gi) && (gi.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE));
        if (v && !menu && HandleKey(v, m->wParam)) m->message = WM_NULL;
    }
    return CallNextHookEx(0, code, wp, lp);
}

static BtnId HitBar(View* v, float x, float y) {
    for (auto& b : v->btns) if (x >= b.r.left && x < b.r.right && y >= b.r.top && y < b.r.bottom) return b.id;
    return B_NONE;
}
static const wchar_t* TipText(BtnId id) {
    switch (id) {
    case B_PLAY: return T("Play / pause (Space)", "Redare / pauză (Spațiu)");
    case B_MUTE: return T("Mute (M)", "Fără sunet (M)");
    case B_VOL: return T("Volume (Up / Down)", "Volum (Sus / Jos)");
    case B_SPEED: return T("Speed ([ and ])", "Viteză ([ și ])");
    case B_LOOP: return T("Repeat (L)", "Repetă (L)");
    case B_AUDIO: return T("Audio track (A)", "Pistă audio (A)");
    case B_SUB: return T("Subtitles (S)", "Subtitrări (S)");
    case B_CHAP: return T("Chapters (PgUp / PgDn)", "Capitole (PgUp / PgDn)");
    case B_SHOT: return T("Save frame as PNG (C)", "Salvează cadrul ca PNG (C)");
    case B_INFO: return T("Technical info (I)", "Informații tehnice (I)");
    case B_FULL: return T("Full screen (F)", "Ecran complet (F)");
    default: return L"";
    }
}

static bool In(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

static bool OnSplit(View* v, float x, float y) {     // left edge of the info panel, a few pixels on both sides; not when the panel is below
    return v->infoR.right > v->infoR.left && v->infoR.left > 0 && x >= v->infoR.left - 4 && x < v->infoR.left + 7 && y >= v->infoR.top && y < v->infoR.bottom;
}

static void MouseWake(View* v) {                   // full screen: movement brings the bar and the cursor back
    if (!v->full) return;
    POINT p; GetCursorPos(&p);
    if (p.x == v->lastMouse.x && p.y == v->lastMouse.y) return;
    v->lastMouse = p; ShowBar(v, true); SetTimer(v->hwnd, T_HIDE, 2200, 0);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    FpuGuard fpu;
    if (msg == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
    View* v = (View*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!v || !v->hwnd) return DefWindowProcW(h, msg, wp, lp);
    bool isBar = h == v->bar, isMain = h == v->hwnd;
    float k = v->Scale(), x = GET_X_LPARAM(lp) / k, y = GET_Y_LPARAM(lp) / k;
    switch (msg) {
    case WM_MPV: OnMpv(v); return 0;
    case WM_PLACE: RestorePlace(v); return 0;
    case WM_WAVE: InvalidateRect(h, 0, FALSE); return 0;
    case WM_ERASEBKGND:
        if (h == v->video) { RECT r; GetClientRect(h, &r); FillRect((HDC)wp, &r, (HBRUSH)GetStockObject(BLACK_BRUSH)); }
        return 1;
    case WM_PAINT:
        if (isBar) Paint(v, v->sBar, [&](Painter& p, float w, float hh) { DrawBar(v, p, w, hh); });
        else if (isMain) Paint(v, v->sMain, [&](Painter& p, float w, float hh) { DrawMain(v, p, w, hh); });
        else break;
        return 0;
    case WM_SIZE: if (isMain) Layout(v); return 0;
    case WM_TIMER:
        if (wp == T_FOCUS) { KillTimer(h, T_FOCUS); if (GetFocus() != h) SetFocus(h); }
        if (wp == T_CLOSE) {
            KillTimer(h, T_CLOSE);
            if (v->eof && g_set.closeAtEnd && !v->quick) {
                if (v->full) ToggleFull(v);
                PostMessageW(GetAncestor(v->lister, GA_ROOT), WM_CLOSE, 0, 0);
            }
            return 0;
        }
        if (wp == T_TOAST) { KillTimer(h, T_TOAST); v->toast.clear(); RepaintBar(v); }
        if (wp == T_HIDE && v->full && v->isVideo && v->hot == B_NONE && v->drag == B_NONE) { ShowBar(v, false); SetCursor(0); }
        return 0;
    case WM_MOUSEACTIVATE:
        if (v->quick && !v->full) return MA_NOACTIVATE;            // leave the focus in the file panel
        SetFocus(v->hwnd); return MA_ACTIVATE;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT p; GetCursorPos(&p); ScreenToClient(v->hwnd, &p);
            SetCursor(v->full && !v->barShown ? 0 : LoadCursorW(0, !isBar && OnSplit(v, p.x / k, p.y / k) ? IDC_SIZEWE : IDC_ARROW)); return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        if (!isBar) {                                                // the edge may be hit on the video side too
            POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; MapWindowPoints(h, v->hwnd, &p, 1);
            float mx = p.x / k, my = p.y / k; D2D1_RECT_F th = Thumb(v);
            if (OnSplit(v, mx, my)) {
                if (msg == WM_LBUTTONDBLCLK) { g_set.infoW = kInfoW; SaveSettings(); Layout(v); return 0; }
                v->drag = B_SPLIT; v->grab = mx - v->infoR.left; SetCapture(v->hwnd); InvalidateRect(v->hwnd, 0, FALSE); return 0;
            }
            if (In(th, mx, my)) { v->drag = B_SCROLL; v->grab = my - th.top; SetCapture(v->hwnd); InvalidateRect(v->hwnd, 0, FALSE); return 0; }
        }
        if (isBar) {
            BtnId b = HitBar(v, x, y);
            if (b == B_SEEK || b == B_VOL) { v->drag = b; SetCapture(h); SendMessageW(h, WM_MOUSEMOVE, wp, lp); }
            else Click(v, b);
        } else if (isMain && In(v->waveR, x, y)) { v->drag = B_SEEK; SetCapture(h); SendMessageW(h, WM_MOUSEMOVE, wp, lp); }
        else if (msg == WM_LBUTTONDBLCLK && !(isMain && In(v->infoR, x, y))) { TogglePlay(v); ToggleFull(v); }   // undoes the first click's toggle
        else if (h == v->video) TogglePlay(v);
        return 0;
    case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        if (v->drag != B_NONE) {
            BtnId d = v->drag; v->drag = B_NONE;
            if (msg == WM_LBUTTONUP) { ReleaseCapture(); if (d == B_SEEK && v->dur > 0) SeekFrac(v, v->time / v->dur, true); }
            if (d == B_SPLIT) SaveSettings();
            if (d == B_SPLIT || d == B_SCROLL) InvalidateRect(v->hwnd, 0, FALSE);
        }
        return 0;
    case WM_MOUSEMOVE: {
        MouseWake(v);
        TRACKMOUSEEVENT te = {sizeof te, TME_LEAVE, h}; TrackMouseEvent(&te);
        if (isBar) {
            BtnId b = v->drag != B_NONE ? v->drag : HitBar(v, x, y);
            const Btn* s = Find(v, B_SEEK); float hx = -1;
            if (s && b == B_SEEK) hx = std::clamp((x - s->r.left) / (s->r.right - s->r.left), 0.f, 1.f);
            if (b != v->hot) { v->hot = b; SendMessageW(v->tip, TTM_POP, 0, 0); RepaintBar(v); }
            if (hx != v->hoverX) { v->hoverX = hx; RepaintBar(v); }
            if (v->drag == B_SEEK) SeekFrac(v, hx, false);
            if (v->drag == B_VOL) if (const Btn* o = Find(v, B_VOL)) SetVolume(v, (int)std::clamp((x - o->r.left - 6) / (o->r.right - o->r.left - 16) * 100 + .5f, 0.f, 100.f));
        } else if (isMain && v->drag == B_SPLIT) {
            int iw = (int)std::max((float)kInfoMin, std::min(v->infoR.right - (x - v->grab), v->infoR.right - 240) + .5f);
            if (iw != g_set.infoW) { g_set.infoW = iw; Layout(v); }
        } else if (isMain && v->drag == B_SCROLL) {
            D2D1_RECT_F th = Thumb(v); float view = v->infoR.bottom - v->infoR.top, room = view - (th.bottom - th.top + 4);
            if (room > 0) { v->scroll = std::clamp((y - v->grab - 2 - v->infoR.top) / room, 0.f, 1.f) * (v->infoH - view); InvalidateRect(h, 0, FALSE); }
        } else if (isMain && v->drag == B_SEEK) SeekFrac(v, (x - v->waveR.left) / std::max(1.f, v->waveR.right - v->waveR.left), false);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (isBar && v->drag == B_NONE) { v->hot = B_NONE; v->hoverX = -1; RepaintBar(v); }
        return 0;
    case WM_MOUSEWHEEL: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}; ScreenToClient(v->hwnd, &p);
        float d = GET_WHEEL_DELTA_WPARAM(wp) / 120.f;
        if (In(v->infoR, p.x / k, p.y / k)) {
            v->scroll = std::clamp(v->scroll - d * 63, 0.f, std::max(0.f, v->infoH - (v->infoR.bottom - v->infoR.top)));
            InvalidateRect(v->hwnd, 0, FALSE);
        } else SetVolume(v, v->vol + (d > 0 ? 5 : -5));
        return 0;
    }
    case WM_RBUTTONUP: { POINT p; GetCursorPos(&p); Menu(v, B_NONE, p); return 0; }
    case WM_NOTIFY:
        if (((NMHDR*)lp)->code == TTN_GETDISPINFOW) { ((NMTTDISPINFOW*)lp)->lpszText = (LPWSTR)TipText(v->hot); return 0; }
        break;
    case WM_CLOSE: if (v->full) { ToggleFull(v); return 0; } break;     // Alt+F4 only leaves full screen
    case WM_GETDLGCODE: return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_KEYDOWN:
        if (!v->quick && HandleKey(v, wp)) return 0;
        if (v->quick && v->full && HandleKey(v, wp)) return 0;
        [[fallthrough]];
    case WM_KEYUP:
        PostMessageW(v->frame, msg, wp, lp);                       // ESC, N, P, F-keys ... belong to the Lister
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static LRESULT CALLBACK FrameProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    View* v = (View*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (v && v->hwnd) switch (msg) {
    case WM_SIZE: if (!v->full) MoveWindow(v->hwnd, 0, 0, LOWORD(lp), HIWORD(lp), TRUE); return 0;
    case WM_SETFOCUS: if (!v->quick || v->full) SetFocus(v->hwnd); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_KEYDOWN: case WM_KEYUP: PostMessageW(v->lister, msg, wp, lp); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void CloseView(View* v) {
    HWND h = v->hwnd;
    if (v->full) ToggleFull(v);
    if (v->h) KeepPlace(v);
    delete v->wave; v->wave = nullptr;
    if (v->h) { mpv.mpv_set_wakeup_callback(v->h, 0, 0); mpv.mpv_terminate_destroy(v->h); v->h = nullptr; }
    if (t_hooks > 0 && --t_hooks == 0) { UnhookWindowsHookEx(t_hook); t_hook = 0; }
    v->sMain.Drop(); v->sBar.Drop();
    for (HWND w : {v->video, v->bar, h, v->frame}) if (w) SetWindowLongPtrW(w, GWLP_USERDATA, 0);
    if (v->frame) DestroyWindow(v->frame);
    SaveSettings();
    delete v;
}

static bool IsDark(int flags) { return (flags & (lcp_darkmode | lcp_darkmodenative)) != 0; }
static bool Accept(const wchar_t* f) {
    const wchar_t* dot = wcsrchr(f, L'.');
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!dot || !IsMediaExt(dot + 1) || !GetFileAttributesExW(f, GetFileExInfoStandard, &a)) return false;
    return !(a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && (a.nFileSizeLow || a.nFileSizeHigh) && LooksLikeMedia(f);
}

extern "C" {

HWND __stdcall ListLoadW(HWND parent, WCHAR* file, int flags) {
    FpuGuard fpu;
    if (!Accept(file) || !LoadMpv()) return NULL;
    std::call_once(g_setOnce, LoadSettings);
    InitGraphics();
    static bool reg = false;
    if (!reg) {
        for (const wchar_t* c : {kFrame, kMain, kVideo, kBar}) {
            WNDCLASSW wc = {}; wc.style = CS_DBLCLKS; wc.lpfnWndProc = c == kFrame ? FrameProc : WndProc; wc.hInstance = g_inst; wc.lpszClassName = c; RegisterClassW(&wc);
        }
        reg = true;
    }
    View* v = new View;
    v->lister = parent; v->dark = IsDark(flags); v->info = g_set.info != 0; v->vol = g_set.volume;
    wchar_t cls[64] = L"";                                      // the Ctrl+Q panel lives inside the main window; Lister is its own window
    if (HWND root = GetAncestor(parent, GA_ROOT)) GetClassNameW(root, cls, 64);
    v->quick = !wcscmp(cls, L"TTOTAL_CMD");                     // Double Commander uses the same class name for its main window
    v->wraps = !v->quick && wcscmp(cls, L"TLister");
    RECT r; GetClientRect(parent, &r);
    const DWORD st = WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
    v->frame = CreateWindowExW(0, kFrame, L"MediaView", st, 0, 0, r.right, r.bottom, parent, 0, g_inst, 0);
    HWND h = v->frame ? CreateWindowExW(0, kMain, L"MediaView", st | WS_VISIBLE, 0, 0, r.right, r.bottom, v->frame, 0, g_inst, v) : 0;
    if (!h) { if (v->frame) DestroyWindow(v->frame); delete v; return NULL; }
    SetWindowLongPtrW(v->frame, GWLP_USERDATA, (LONG_PTR)v);
    v->video = CreateWindowExW(0, kVideo, L"", st, 0, 0, 10, 10, h, 0, g_inst, v);
    v->bar = CreateWindowExW(0, kBar, L"", st | WS_VISIBLE, 0, 0, 10, 10, h, 0, g_inst, v);
    v->sMain.h = h; v->sBar.h = v->bar; v->hwnd = h;
    INITCOMMONCONTROLSEX ic = {sizeof ic, ICC_BAR_CLASSES}; InitCommonControlsEx(&ic);
    v->tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, 0, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, 0, 0, 0, 0, h, 0, g_inst, 0);
    TOOLINFOW ti = {}; ti.cbSize = TTTOOLINFOW_V1_SIZE; ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS; ti.hwnd = h; ti.uId = (UINT_PTR)v->bar; ti.lpszText = LPSTR_TEXTCALLBACKW;
    SendMessageW(v->tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    if (!StartMpv(v)) { CloseView(v); return NULL; }
    if (t_hooks++ == 0) t_hook = SetWindowsHookExW(WH_GETMESSAGE, GetMsgProc, g_inst, GetCurrentThreadId());
    LoadFile(v, file);
    Layout(v);
    RestorePlace(v); PostMessageW(h, WM_PLACE, 0, 0);               // now, and again once the host has shown its window
    ShowWindow(v->frame, SW_SHOWNA);
    if (!v->quick) { SetFocus(h); SetTimer(h, T_FOCUS, 100, 0); }      // Lister may take the focus back right after ListLoad returns
    return v->frame;
}

int __stdcall ListLoadNextW(HWND, HWND win, WCHAR* file, int flags) {
    FpuGuard fpu;
    View* v = IsClass(win, kFrame) ? (View*)GetWindowLongPtrW(win, GWLP_USERDATA) : nullptr;
    if (!v || !Accept(file)) return 1;
    v->dark = IsDark(flags);
    LoadFile(v, file);
    RepaintAll(v);
    return 0;
}

HWND __stdcall ListLoad(HWND parent, char* file, int flags) {
    WCHAR w[MAX_PATH * 2];
    return MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH * 2) ? ListLoadW(parent, w, flags) : NULL;
}
int __stdcall ListLoadNext(HWND parent, HWND win, char* file, int flags) {
    WCHAR w[MAX_PATH * 2];
    return MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH * 2) ? ListLoadNextW(parent, win, w, flags) : 1;
}

void __stdcall ListCloseWindow(HWND h) {
    FpuGuard fpu;
    View* v = (View*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (v) CloseView(v); else DestroyWindow(h);
}

int __stdcall ListSendCommand(HWND h, int cmd, int param) {
    FpuGuard fpu;
    View* v = (View*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!v) return 1;
    if (cmd == lc_copy) CopyInfo(v);
    else if (cmd == lc_newparams) { v->dark = IsDark(param); RepaintAll(v); }
    else return 1;
    return 0;
}

struct ListDefaultParamStruct { int size; DWORD lo, hi; char ini[MAX_PATH]; };
void __stdcall ListSetDefaultParams(ListDefaultParamStruct* p) {       // MediaView.ini goes next to TC's lsplugin.ini
    std::string s(p->ini, strnlen(p->ini, MAX_PATH)); size_t b = s.find_last_of('\\');
    if (b == std::string::npos) return;
    s = s.substr(0, b + 1) + "MediaView.ini";
    WCHAR w[MAX_PATH * 2]; if (MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, w, MAX_PATH * 2)) g_set.ini = w;
}

int __stdcall ListGetDetectString(char* detect, int maxlen) {
    strncpy_s(detect, maxlen, DetectString(true).c_str(), _TRUNCATE);
    return 0;
}

}
