// Prints every WDX field for each file given.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
int wmain(int c, wchar_t** a) {
    SetConsoleOutputCP(65001);
    HMODULE d = LoadLibraryW(a[1]); if (!d) return 3;
    auto fld = (int(__stdcall*)(int, char*, char*, int))GetProcAddress(d, "ContentGetSupportedField"); auto val = (int(__stdcall*)(WCHAR*, int, int, void*, int, int))GetProcAddress(d, "ContentGetValueW");
    auto unl = (void(__stdcall*)())GetProcAddress(d, "ContentPluginUnloading");
    for (int k = 2; k < c; k++) {
        ULONGLONG t = GetTickCount64(); char n[64], u[64]; BYTE b[2048]; int delayed = val(a[k], 0, 0, b, 2048, 1);
        printf("== %ls (delayed flag -> %d)", wcsrchr(a[k], '\\') + 1, delayed); val(a[k], 0, 0, b, 2048, 0); printf(" %llu ms\n", GetTickCount64() - t);
        for (int i = 0; fld(i, n, u, 64); i++) {
            int r = val(a[k], i, 0, b, 2048, 0); 
            if (r == 1) printf("  %s=%d", n, *(int*)b); else if (r == 3) printf("  %s=%s", n, b + 8); else if (r == 5) printf("  %s=%d:%02d:%02d", n, ((WORD*)b)[0], ((WORD*)b)[1], ((WORD*)b)[2]);
            else if (r == 11) { char s[2048]; WideCharToMultiByte(65001, 0, (WCHAR*)b, -1, s, 2048, 0, 0); printf("  %s=%s", n, s); } else if (r != -3) printf("  %s ERR %d", n, r);
        }
        printf("\n");
    }
    unl(); return 0;
}
