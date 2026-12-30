// Shared by the Lister (wlx) and content (wdx) plugins: libmpv loaded at run time from the plugin folder.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <xmmintrin.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <initializer_list>
#include "../third_party/libmpv/include/mpv/client.h"

#define MPV_FUNCS(X) X(mpv_create) X(mpv_initialize) X(mpv_terminate_destroy) X(mpv_set_option) X(mpv_set_option_string) \
    X(mpv_command) X(mpv_command_async) X(mpv_get_property) X(mpv_set_property_async) X(mpv_observe_property) \
    X(mpv_wait_event) X(mpv_set_wakeup_callback) X(mpv_free) X(mpv_free_node_contents) X(mpv_hook_add) X(mpv_hook_continue) \
    X(mpv_error_string)

struct MpvApi {
#define X(n) decltype(&::n) n = nullptr;
    MPV_FUNCS(X)
#undef X
    bool ok = false;
};
extern MpvApi mpv;
extern HINSTANCE g_inst;

// Total Commander (Free Pascal) runs with SSE exceptions unmasked; C/C++ libraries expect them masked.
struct FpuGuard {
    unsigned old;
    FpuGuard() : old(_mm_getcsr()) { _mm_setcsr(0x1F80); }
    ~FpuGuard() { _mm_setcsr(old & ~0x3Fu); }
};

bool LoadMpv();                                   // thread safe; tries only full paths
std::string U8(const std::wstring& s);
std::wstring U16(const char* s);

inline const mpv_node* NodeGet(const mpv_node* n, const char* key) {
    if (!n || n->format != MPV_FORMAT_NODE_MAP) return nullptr;
    for (int i = 0; i < n->u.list->num; i++)
        if (!_stricmp(n->u.list->keys[i], key)) return &n->u.list->values[i];
    return nullptr;
}
inline double NodeNum(const mpv_node* n, const char* key, double def = 0) {
    n = NodeGet(n, key);
    if (!n) return def;
    if (n->format == MPV_FORMAT_INT64) return (double)n->u.int64;
    if (n->format == MPV_FORMAT_DOUBLE) return n->u.double_;
    if (n->format == MPV_FORMAT_FLAG) return n->u.flag;
    return def;
}
inline std::wstring NodeStr(const mpv_node* n, const char* key) {
    n = NodeGet(n, key);
    return n && n->format == MPV_FORMAT_STRING ? U16(n->u.string) : std::wstring();
}
struct Prop {                                     // owns a property read as a node
    mpv_node n{};
    Prop(mpv_handle* h, const char* name) { if (mpv.mpv_get_property(h, name, MPV_FORMAT_NODE, &n) < 0) n.format = MPV_FORMAT_NONE; }
    ~Prop() { if (n.format != MPV_FORMAT_NONE) mpv.mpv_free_node_contents(&n); }
    Prop(const Prop&) = delete;
    int count() const { return n.format == MPV_FORMAT_NODE_ARRAY ? n.u.list->num : 0; }
    const mpv_node* at(int i) const { return &n.u.list->values[i]; }
};
inline double PropNum(mpv_handle* h, const char* name, double def = 0) {
    double d; return mpv.mpv_get_property(h, name, MPV_FORMAT_DOUBLE, &d) < 0 ? def : d;
}
inline std::wstring PropStr(mpv_handle* h, const char* name) {
    char* s = nullptr;
    if (mpv.mpv_get_property(h, name, MPV_FORMAT_STRING, &s) < 0 || !s) return L"";
    std::wstring w = U16(s); mpv.mpv_free(s); return w;
}

std::wstring CodecName(const std::wstring& c);    // "hevc" -> "HEVC (H.265)"
std::wstring ChannelName(int n);                  // 6 -> "5.1"
std::wstring ContainerName(const std::wstring& demuxer, const std::wstring& file);   // "mov,mp4,m4a,..." -> "MP4"
