// sysdll.cpp - LoadSystemDlls of sysdll.h.
//
// The program's code calls these functions as the Windows headers declare them (dllimport): each call goes through a
// pointer named __imp_<function>. Instead of the import libraries, this file defines those pointers, and fills them
// from DLLs loaded by LoadLibraryExW with LOAD_LIBRARY_SEARCH_SYSTEM32. Nothing calls them before that.
#include "sysdll.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#define FAS_SYS_FUNCTIONS(X)                                                                                         \
    X("d2d1.dll", D2D1CreateFactory)                                                                                 \
    X("dwrite.dll", DWriteCreateFactory)                                                                             \
    X("dwmapi.dll", DwmSetWindowAttribute)                                                                           \
    X("dwmapi.dll", DwmExtendFrameIntoClientArea)                                                                    \
    X("dwmapi.dll", DwmFlush)                                                                                        \
    X("bcrypt.dll", BCryptOpenAlgorithmProvider)                                                                     \
    X("bcrypt.dll", BCryptCreateHash)                                                                                \
    X("bcrypt.dll", BCryptHashData)                                                                                  \
    X("bcrypt.dll", BCryptFinishHash)                                                                                \
    X("bcrypt.dll", BCryptDestroyHash)                                                                               \
    X("bcrypt.dll", BCryptDuplicateHash)                                                                             \
    X("winhttp.dll", WinHttpOpen)                                                                                    \
    X("winhttp.dll", WinHttpSetTimeouts)                                                                             \
    X("winhttp.dll", WinHttpCloseHandle)                                                                             \
    X("winhttp.dll", WinHttpCrackUrl)                                                                                \
    X("winhttp.dll", WinHttpConnect)                                                                                 \
    X("winhttp.dll", WinHttpOpenRequest)                                                                             \
    X("winhttp.dll", WinHttpSetOption)                                                                               \
    X("winhttp.dll", WinHttpSendRequest)                                                                             \
    X("winhttp.dll", WinHttpReceiveResponse)                                                                         \
    X("winhttp.dll", WinHttpQueryHeaders)                                                                            \
    X("winhttp.dll", WinHttpReadData)                                                                                \
    X("winhttp.dll", WinHttpQueryDataAvailable)

// The pointers the dllimport calls go through (one data symbol each, as an import library would give).
#define FAS_DEFINE(dll, fn) extern "C" void* __imp_##fn = nullptr;
FAS_SYS_FUNCTIONS(FAS_DEFINE)
#undef FAS_DEFINE

// Some of mingw's headers declare these without dllimport, so the calls name the function itself: these functions
// forward through the same pointers. (C linkage and the same ABI as the headers' declarations: a REFIID is a pointer
// at the ABI level, an NTSTATUS a LONG, a handle a pointer.)
extern "C" {
HRESULT WINAPI D2D1CreateFactory(int type, const GUID* riid, const void* options, void** factory) {
    return ((HRESULT(WINAPI*)(int, const GUID*, const void*, void**))__imp_D2D1CreateFactory)(type, riid, options, factory);
}
HRESULT WINAPI DWriteCreateFactory(int type, const GUID* riid, void** factory) {
    return ((HRESULT(WINAPI*)(int, const GUID*, void**))__imp_DWriteCreateFactory)(type, riid, factory);
}
LONG WINAPI BCryptOpenAlgorithmProvider(void** alg, const wchar_t* id, const wchar_t* impl, ULONG flags) {
    return ((LONG(WINAPI*)(void**, const wchar_t*, const wchar_t*, ULONG))__imp_BCryptOpenAlgorithmProvider)(alg, id, impl, flags);
}
LONG WINAPI BCryptCreateHash(void* alg, void** hash, unsigned char* obj, ULONG cb, unsigned char* secret, ULONG cbs, ULONG flags) {
    return ((LONG(WINAPI*)(void*, void**, unsigned char*, ULONG, unsigned char*, ULONG, ULONG))__imp_BCryptCreateHash)(alg, hash, obj, cb, secret, cbs, flags);
}
LONG WINAPI BCryptHashData(void* hash, unsigned char* in, ULONG cb, ULONG flags) {
    return ((LONG(WINAPI*)(void*, unsigned char*, ULONG, ULONG))__imp_BCryptHashData)(hash, in, cb, flags);
}
LONG WINAPI BCryptFinishHash(void* hash, unsigned char* out, ULONG cb, ULONG flags) {
    return ((LONG(WINAPI*)(void*, unsigned char*, ULONG, ULONG))__imp_BCryptFinishHash)(hash, out, cb, flags);
}
LONG WINAPI BCryptDestroyHash(void* hash) { return ((LONG(WINAPI*)(void*))__imp_BCryptDestroyHash)(hash); }
LONG WINAPI BCryptDuplicateHash(void* hash, void** copy, unsigned char* obj, ULONG cb, ULONG flags) {
    return ((LONG(WINAPI*)(void*, void**, unsigned char*, ULONG, ULONG))__imp_BCryptDuplicateHash)(hash, copy, obj, cb, flags);
}
}

namespace fas {

std::string LoadSystemDlls() {
    // Every later search (COM's and the shell's own loads included) is limited to System32 and the folders added on
    // purpose: never the folder the setup lies in.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    struct Entry { const char* dll; const char* fn; void** slot; };
#define FAS_ENTRY(dll, fn) {dll, #fn, &__imp_##fn},
    static const Entry table[] = {FAS_SYS_FUNCTIONS(FAS_ENTRY)};
#undef FAS_ENTRY
    for (const Entry& e : table) {
        wchar_t w[64];
        MultiByteToWideChar(CP_ACP, 0, e.dll, -1, w, 64);
        HMODULE m = LoadLibraryExW(w, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        FARPROC p = m ? GetProcAddress(m, e.fn) : nullptr;
        if (!p) return std::string(e.dll) + " " + e.fn;
        *e.slot = (void*)p;
    }
    return {};
}

}  // namespace fas
