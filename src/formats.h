// File types handled by both plugins.
#pragma once
#include <string>
#include <windows.h>

static const wchar_t* const kMediaExt[] = {
    L"mp4", L"mkv", L"avi", L"mov", L"webm", L"m4v", L"wmv", L"flv", L"mpg", L"mpeg", L"m2ts", L"mts", L"ts", L"vob", L"ogv", L"3gp", L"3g2",
    L"asf", L"divx", L"f4v", L"m2v", L"mxf", L"rm", L"rmvb",
    L"mp3", L"flac", L"m4a", L"m4b", L"aac", L"ogg", L"oga", L"opus", L"wav", L"wma", L"ape", L"wv", L"aiff", L"aif", L"alac", L"ac3", L"eac3", L"dts",
    L"mka", L"mpc", L"tta", L"dsf", L"dff", L"amr", L"au", L"caf", L"w64", L"mp2", L"spx", L"tak"};

inline bool IsMediaExt(const wchar_t* e) {
    for (auto x : kMediaExt) if (!_wcsicmp(x, e)) return true;
    return false;
}

inline std::string DetectString(bool lister) {
    std::string s = lister ? "MULTIMEDIA & (" : "";     // MULTIMEDIA: take precedence over TC's internal player
    bool first = true;
    for (auto x : kMediaExt) {
        if (!first) s += "|";
        first = false;
        s += "EXT=\"";
        for (const wchar_t* c = x; *c; c++) s += (char)toupper((char)*c);
        s += "\"";
    }
    return lister ? s + ")" : s;
}

// .ts is also TypeScript: a transport stream has the 0x47 sync byte every 188 bytes.
inline bool LooksLikeMedia(const wchar_t* file) {
    const wchar_t* dot = wcsrchr(file, L'.');
    if (!dot || _wcsicmp(dot, L".ts")) return true;
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return false;
    unsigned char b[1024]; DWORD n = 0; ReadFile(h, b, sizeof b, &n, 0); CloseHandle(h);
    for (int packet : {188, 192, 204})
        for (int i = 0; i < packet && i + 2 * packet < (int)n; i++)
            if (b[i] == 0x47 && b[i + packet] == 0x47 && b[i + 2 * packet] == 0x47) return true;
    return false;
}
