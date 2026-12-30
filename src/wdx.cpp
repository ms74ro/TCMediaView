// MediaView content plugin (WDX): media properties as Total Commander columns, tooltips, search and rename fields.
#include "common.h"
#include "formats.h"
#include <atomic>
#include <map>
#include <mutex>

enum { ft_nomorefields = 0, ft_numeric_32 = 1, ft_numeric_floating = 3, ft_time = 5, ft_string = 8, ft_stringw = 11,
       ft_nosuchfield = -1, ft_fileerror = -2, ft_fieldempty = -3, ft_delayed = 0, CONTENT_DELAYIFSLOW = 1 };
struct ttimeformat { WORD wHour, wMinute, wSecond; };

enum Field { F_DUR, F_DURS, F_RES, F_W, F_H, F_FPS, F_VCODEC, F_ACODEC, F_CH, F_RATE, F_BITRATE, F_ALANG, F_SLANG, F_ATRACKS,
             F_TITLE, F_ARTIST, F_ALBUM, F_TRACK, F_YEAR, F_GENRE, F_FORMAT, F_COUNT };
static const struct { const char* name; int type; } kFields[F_COUNT] = {
    {"Duration", ft_time}, {"Duration (seconds)", ft_numeric_32}, {"Resolution", ft_stringw}, {"Width", ft_numeric_32}, {"Height", ft_numeric_32},
    {"FPS", ft_numeric_floating}, {"Video codec", ft_stringw}, {"Audio codec", ft_stringw}, {"Channels", ft_numeric_32}, {"Sample rate (Hz)", ft_numeric_32},
    {"Bitrate (kbps)", ft_numeric_32}, {"Audio languages", ft_stringw}, {"Subtitle languages", ft_stringw}, {"Audio tracks", ft_numeric_32},
    {"Title", ft_stringw}, {"Artist", ft_stringw}, {"Album", ft_stringw}, {"Track", ft_stringw}, {"Year", ft_stringw}, {"Genre", ft_stringw}, {"Container", ft_stringw}};

struct Info { bool ok = false; double num[F_COUNT] = {}; std::wstring str[F_COUNT]; ULONGLONG size = 0, time = 0; };

static std::mutex g_mpvLock, g_cacheLock;
static mpv_handle* g_h;
static std::map<std::wstring, Info> g_cache;
static std::atomic<bool> g_abort{false};

static void AddLang(std::wstring& s, const std::wstring& l) {
    if (l.empty() || s.find(l) != std::wstring::npos) return;
    if (!s.empty()) s += L", ";
    s += l;
}

static void Collect(Info& i, const std::wstring& file) {
    double dur = PropNum(g_h, "duration");
    i.num[F_DUR] = i.num[F_DURS] = dur;
    if (dur > 0) i.num[F_BITRATE] = i.size * 8.0 / dur / 1000;
    i.str[F_FORMAT] = ContainerName(PropStr(g_h, "file-format"), file);
    Prop tr(g_h, "track-list");
    bool v = false, a = false;
    for (int k = 0; k < tr.count(); k++) {
        const mpv_node* t = tr.at(k);
        std::wstring type = NodeStr(t, "type"), lang = NodeStr(t, "lang");
        if (NodeNum(t, "external")) continue;
        if (type == L"video" && !v && !NodeNum(t, "albumart") && !NodeNum(t, "image")) {
            v = true;
            i.str[F_VCODEC] = CodecName(NodeStr(t, "codec"));
            i.num[F_W] = NodeNum(t, "demux-w"); i.num[F_H] = NodeNum(t, "demux-h"); i.num[F_FPS] = NodeNum(t, "demux-fps");
            if (i.num[F_W] > 0) i.str[F_RES] = std::to_wstring((int)i.num[F_W]) + L"x" + std::to_wstring((int)i.num[F_H]);
        } else if (type == L"audio") {
            i.num[F_ATRACKS]++;
            AddLang(i.str[F_ALANG], lang);
            if (!a) {
                a = true;
                i.str[F_ACODEC] = CodecName(NodeStr(t, "codec"));
                i.num[F_CH] = NodeNum(t, "demux-channel-count"); i.num[F_RATE] = NodeNum(t, "demux-samplerate");
            }
        } else if (type == L"sub") AddLang(i.str[F_SLANG], lang);
    }
    Prop md(g_h, "metadata");
    i.str[F_TITLE] = NodeStr(&md.n, "title"); i.str[F_ARTIST] = NodeStr(&md.n, "artist"); i.str[F_ALBUM] = NodeStr(&md.n, "album");
    i.str[F_TRACK] = NodeStr(&md.n, "track"); i.str[F_GENRE] = NodeStr(&md.n, "genre");
    i.str[F_YEAR] = NodeStr(&md.n, "date"); if (i.str[F_YEAR].empty()) i.str[F_YEAR] = NodeStr(&md.n, "year");
    i.str[F_YEAR] = i.str[F_YEAR].substr(0, 4);
    i.ok = v || a;
}

// Opens the file up to the "on_preloaded" hook: the header is parsed but no decoder is started. false = aborted.
static bool Probe(const std::wstring& file, Info& i) {
    if (!LoadMpv()) return true;
    if (!g_h) {
        if (!(g_h = mpv.mpv_create())) return true;
        const char* o[][2] = {{"config", "no"}, {"load-scripts", "no"}, {"ytdl", "no"}, {"terminal", "no"}, {"idle", "yes"}, {"vid", "no"}, {"aid", "no"},
            {"sid", "no"}, {"vo", "null"}, {"ao", "null"}, {"sub-auto", "no"}, {"audio-file-auto", "no"}, {"cover-art-auto", "no"}, {"access-references", "no"},
            {"autoload-files", "no"}, {"cache", "no"}, {"demuxer-thread", "no"}};
        for (auto& e : o) mpv.mpv_set_option_string(g_h, e[0], e[1]);
        if (mpv.mpv_initialize(g_h) < 0) { mpv.mpv_terminate_destroy(g_h); g_h = nullptr; return true; }
        mpv.mpv_hook_add(g_h, 0, "on_preloaded", 0);
    }
    std::string f = U8(file);
    const char* load[] = {"loadfile", f.c_str(), "replace", nullptr};
    if (mpv.mpv_command(g_h, load) < 0) return true;
    ULONGLONG t0 = GetTickCount64();
    bool stopped = false, aborted = false, started = false;
    for (;;) {
        mpv_event* e = mpv.mpv_wait_event(g_h, 0.05);
        if (e->event_id == MPV_EVENT_START_FILE) started = true;
        if (e->event_id == MPV_EVENT_HOOK) {
            if (!stopped) Collect(i, file);
            mpv.mpv_hook_continue(g_h, ((mpv_event_hook*)e->data)->id);
        }
        if (e->event_id == MPV_EVENT_END_FILE && started) return !aborted;
        if (e->event_id == MPV_EVENT_SHUTDOWN) { mpv.mpv_terminate_destroy(g_h); g_h = nullptr; return true; }
        if (!stopped && (g_abort || GetTickCount64() - t0 > 10000)) {
            const char* stop[] = {"stop", nullptr};
            mpv.mpv_command_async(g_h, 0, stop);
            stopped = true; aborted = g_abort;
        }
    }
}

extern "C" {

int __stdcall ContentGetSupportedField(int idx, char* name, char* units, int maxlen) {
    if (idx < 0 || idx >= F_COUNT) return ft_nomorefields;
    strncpy_s(name, maxlen, kFields[idx].name, _TRUNCATE);
    units[0] = 0;
    return kFields[idx].type;
}

int __stdcall ContentGetValueW(WCHAR* file, int idx, int /*unit*/, void* value, int maxlen, int flags) {
    FpuGuard fpu;
    if (idx < 0 || idx >= F_COUNT) return ft_nosuchfield;
    const wchar_t* dot = wcsrchr(file, L'.');
    if (!dot || !IsMediaExt(dot + 1)) return ft_fieldempty;
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(file, GetFileExInfoStandard, &a)) return ft_fileerror;
    // never make OneDrive & co. download a file just to fill a column
    if (a.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE | 0x00400000 /*RECALL_ON_DATA_ACCESS*/)) return ft_fieldempty;
    ULONGLONG size = (ULONGLONG)a.nFileSizeHigh << 32 | a.nFileSizeLow;
    ULONGLONG time = (ULONGLONG)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime;
    if (!size || !LooksLikeMedia(file)) return ft_fieldempty;

    Info i;
    auto cached = [&] {
        std::lock_guard<std::mutex> l(g_cacheLock);
        auto it = g_cache.find(file);
        if (it == g_cache.end() || it->second.size != size || it->second.time != time) return false;
        i = it->second; return true;
    };
    if (!cached()) {
        if (flags & CONTENT_DELAYIFSLOW) return ft_delayed;    // TC asks again from its background thread
        g_abort = false;
        std::lock_guard<std::mutex> l(g_mpvLock);
        if (!cached()) {
            i = Info(); i.size = size; i.time = time;
            if (!Probe(file, i)) return ft_fieldempty;
            std::lock_guard<std::mutex> c(g_cacheLock);
            if (g_cache.size() > 5000) g_cache.clear();
            g_cache[file] = i;
        }
    }
    if (!i.ok) return ft_fieldempty;
    switch (kFields[idx].type) {
    case ft_numeric_32:
        if (i.num[idx] <= 0) return ft_fieldempty;
        *(int*)value = (int)(i.num[idx] + 0.5); return ft_numeric_32;
    case ft_numeric_floating:
        if (i.num[idx] <= 0) return ft_fieldempty;
        *(double*)value = i.num[idx];
        if (maxlen >= 24) _snprintf_s((char*)value + 8, 16, _TRUNCATE, "%.3f", i.num[idx]);
        return ft_numeric_floating;
    case ft_time: {
        if (i.num[idx] <= 0) return ft_fieldempty;
        int s = (int)(i.num[idx] + 0.5);
        ttimeformat t = {(WORD)(s / 3600), (WORD)(s / 60 % 60), (WORD)(s % 60)};
        *(ttimeformat*)value = t; return ft_time;
    }
    default:
        if (i.str[idx].empty() || maxlen < 4) return ft_fieldempty;
        wcsncpy_s((wchar_t*)value, maxlen / 2, i.str[idx].c_str(), _TRUNCATE); return ft_stringw;
    }
}

int __stdcall ContentGetValue(char* file, int idx, int unit, void* value, int maxlen, int flags) {
    wchar_t w[MAX_PATH * 2];
    if (!MultiByteToWideChar(CP_ACP, 0, file, -1, w, MAX_PATH * 2)) return ft_fileerror;
    int r = ContentGetValueW(w, idx, unit, value, maxlen, flags);
    if (r == ft_stringw) {
        std::wstring s((wchar_t*)value);
        if (!WideCharToMultiByte(CP_ACP, 0, s.c_str(), -1, (char*)value, maxlen, 0, 0)) ((char*)value)[maxlen - 1] = 0;
        r = ft_string;
    }
    return r;
}

void __stdcall ContentStopGetValueW(WCHAR*) { g_abort = true; }
void __stdcall ContentStopGetValue(char*) { g_abort = true; }

void __stdcall ContentPluginUnloading() {
    FpuGuard fpu;
    g_abort = true;
    std::lock_guard<std::mutex> l(g_mpvLock);
    if (g_h) { mpv.mpv_terminate_destroy(g_h); g_h = nullptr; }
}

int __stdcall ContentGetDetectString(char* detect, int maxlen) {
    strncpy_s(detect, maxlen, DetectString(false).c_str(), _TRUNCATE);
    return 0;
}

}
