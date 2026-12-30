#include "common.h"
#include <mutex>

MpvApi mpv;
HINSTANCE g_inst;

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { g_inst = h; DisableThreadLibraryCalls(h); }
    return TRUE;
}

std::string U8(const std::wstring& s) {
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), 0, 0, 0, 0);
    std::string r(n, 0); WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &r[0], n, 0, 0); return r;
}
std::wstring U16(const char* s) {
    int len = s ? (int)strlen(s) : 0, n = MultiByteToWideChar(CP_UTF8, 0, s, len, 0, 0);
    std::wstring r(n, 0); if (n) MultiByteToWideChar(CP_UTF8, 0, s, len, &r[0], n); return r;
}

bool LoadMpv() {
    static std::mutex m;
    std::lock_guard<std::mutex> l(m);
    if (mpv.ok) return true;
    wchar_t self[1024]; GetModuleFileNameW(g_inst, self, 1024);
    std::wstring dir(self); dir.resize(dir.find_last_of(L'\\') + 1);
    // the wdx is usually installed in Plugins\wdx\MediaView, next to Plugins\wlx\MediaView
    std::vector<std::wstring> tries = {dir + L"libmpv-2.dll", dir + L"..\\..\\wlx\\MediaView\\libmpv-2.dll"};
    wchar_t cp[1024]; DWORD n = GetEnvironmentVariableW(L"COMMANDER_PATH", cp, 1024);
    if (n && n < 1024) tries.push_back(std::wstring(cp) + L"\\Plugins\\wlx\\MediaView\\libmpv-2.dll");
    HMODULE dll = 0;
    for (auto& t : tries) {
        wchar_t full[1024];
        if (!GetFullPathNameW(t.c_str(), 1024, full, 0) || GetFileAttributesW(full) == INVALID_FILE_ATTRIBUTES) continue;
        if ((dll = LoadLibraryExW(full, 0, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)) != 0) break;
    }
    if (!dll) return false;
#define X(f) if (!(mpv.f = (decltype(mpv.f))GetProcAddress(dll, #f))) return false;
    MPV_FUNCS(X)
#undef X
    return mpv.ok = true;
}

std::wstring CodecName(const std::wstring& c) {
    static const wchar_t* t[][2] = {{L"h264", L"H.264 (AVC)"}, {L"hevc", L"H.265 (HEVC)"}, {L"vvc", L"H.266 (VVC)"}, {L"av1", L"AV1"},
        {L"vp9", L"VP9"}, {L"vp8", L"VP8"}, {L"mpeg4", L"MPEG-4"}, {L"mpeg2video", L"MPEG-2"}, {L"mpeg1video", L"MPEG-1"}, {L"msmpeg4v3", L"DivX 3"},
        {L"prores", L"ProRes"}, {L"mjpeg", L"MJPEG"}, {L"png", L"PNG"}, {L"wmv3", L"WMV 9"}, {L"vc1", L"VC-1"}, {L"theora", L"Theora"},
        {L"aac", L"AAC"}, {L"mp3", L"MP3"}, {L"ac3", L"Dolby Digital (AC-3)"}, {L"eac3", L"Dolby Digital Plus (E-AC-3)"}, {L"truehd", L"Dolby TrueHD"},
        {L"dts", L"DTS"}, {L"flac", L"FLAC"}, {L"alac", L"ALAC"}, {L"opus", L"Opus"}, {L"vorbis", L"Vorbis"}, {L"ape", L"Monkey's Audio"},
        {L"wmav2", L"WMA"}, {L"wmapro", L"WMA Pro"}, {L"subrip", L"SRT"}, {L"ass", L"ASS"}, {L"hdmv_pgs_subtitle", L"PGS"}, {L"dvd_subtitle", L"VobSub"},
        {L"mov_text", L"TX3G"}, {L"webvtt", L"WebVTT"}};
    for (auto& e : t) if (c == e[0]) return e[1];
    if (c.compare(0, 4, L"pcm_") == 0) return L"PCM " + c.substr(4);
    return c;
}
std::wstring ChannelName(int n) {
    switch (n) { case 1: return L"mono"; case 2: return L"stereo"; case 6: return L"5.1"; case 8: return L"7.1"; }
    return std::to_wstring(n) + L" ch";
}

std::wstring ContainerName(const std::wstring& d, const std::wstring& file) {
    size_t dot = file.find_last_of(L'.');
    std::wstring ext = dot == std::wstring::npos ? L"" : file.substr(dot + 1);
    for (auto& c : ext) c = (wchar_t)towupper(c);
    if (d == L"mkv") return ext == L"WEBM" ? L"WebM" : L"Matroska";
    if (d == L"mpegts") return L"MPEG-TS";
    if (d == L"mpeg") return L"MPEG-PS";
    if (d == L"asf") return L"ASF (Windows Media)";
    if (d.compare(0, 4, L"mov,") == 0) return ext == L"MOV" || ext == L"3GP" || ext == L"3G2" || ext == L"F4V" ? ext : L"MP4";
    std::wstring r = d; for (auto& c : r) c = (wchar_t)towupper(c);
    return r;
}
