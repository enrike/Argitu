// SPDX-License-Identifier: GPL-3.0-only
// Windows VST3 bundle-local Cairo loader.
#if defined(_WIN32) && defined(_MSC_VER)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <delayimp.h>
#include <cwchar>
#include <cstring>

namespace {
FARPROC WINAPI loadBundleDependency(unsigned notification, PDelayLoadInfo info) {
    if (notification != dliNotePreLoadLibrary || !info || !info->szDll ||
        _stricmp(info->szDll, "cairo-2.dll") != 0)
        return nullptr;

    HMODULE plugin = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&loadBundleDependency), &plugin))
        return nullptr;

    wchar_t path[32768];
    const DWORD length = GetModuleFileNameW(plugin, path, static_cast<DWORD>(_countof(path)));
    if (!length || length >= _countof(path))
        return nullptr;
    wchar_t* leaf = std::wcsrchr(path, L'\\');
    if (!leaf || wcscpy_s(leaf + 1, _countof(path) - (leaf + 1 - path), L"cairo-2.dll"))
        return nullptr;

    // Include the DLL's own directory when resolving its imports, without
    // changing the DAW's process-wide DLL search order or PATH.
    HMODULE cairo = LoadLibraryExW(path, nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    return reinterpret_cast<FARPROC>(cairo);
}
}
extern "C" const PfnDliHook __pfnDliNotifyHook2 = loadBundleDependency;
#endif
