#include "module.h"

#include <cstdio>
#include <cstring>

namespace core {

namespace {

HMODULE g_self = nullptr;
wchar_t g_pathW[MAX_PATH * 2] = {};
bool    g_hasPath = false;

char g_dirUtf8[MAX_PATH * 3] = {};
bool g_dirReady = false;

void EnsureDir() {
    if (g_dirReady) return;
    g_dirReady = true;

    wchar_t path[MAX_PATH * 2] = {};

    if (g_hasPath) {
        wcsncpy_s(path, g_pathW, _TRUNCATE);
    } else if (g_self) {
        if (!GetModuleFileNameW(g_self, path, MAX_PATH * 2)) path[0] = 0;
    }

    if (!path[0]) return;

    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return;
    *(slash + 1) = 0;

    WideCharToMultiByte(CP_UTF8, 0, path, -1, g_dirUtf8, sizeof(g_dirUtf8), nullptr, nullptr);
}

bool FileExistsW(const wchar_t* p) {
    const DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

void Utf8(const wchar_t* w, char* out, size_t cap) {
    if (!out || !cap) return;
    out[0] = 0;
    if (!w) return;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, static_cast<int>(cap), nullptr, nullptr);
}

} // namespace

void SetSelfModule(HMODULE mod, const wchar_t* path) {
    if (mod && !g_self) g_self = mod;
    if (path && path[0] && !g_hasPath) {
        wcsncpy_s(g_pathW, path, _TRUNCATE);
        g_hasPath = true;
    }
}

HMODULE SelfModule() {
    if (g_self) return g_self;

    HMODULE h = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&SelfModule), &h)) {
        g_self = h;
    }
    return g_self;
}

const char* ModuleDirectory() {
    EnsureDir();
    return g_dirUtf8;
}

const char* FindAsset(const char* fileName, char* out, size_t cap) {
    if (!out || !cap) return out;
    out[0] = 0;
    if (!fileName || !fileName[0]) return out;

    wchar_t nameW[512] = {};
    MultiByteToWideChar(CP_UTF8, 0, fileName, -1, nameW, 512);

    wchar_t candidate[MAX_PATH * 2] = {};

    // 1. DLL 目录
    const char* dir = ModuleDirectory();
    if (dir && dir[0]) {
        wchar_t dirW[MAX_PATH * 2] = {};
        MultiByteToWideChar(CP_UTF8, 0, dir, -1, dirW, MAX_PATH * 2);
        _snwprintf_s(candidate, _TRUNCATE, L"%sassets\\%s", dirW, nameW);
        if (FileExistsW(candidate)) {
            Utf8(candidate, out, cap);
            return out;
        }
    }

    // 2. %APPDATA%\AzurPromilia\MMDPlayer\assets
    wchar_t appData[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH)) {
        _snwprintf_s(candidate, _TRUNCATE, L"%s\\AzurPromilia\\MMDPlayer\\assets\\%s", appData, nameW);
        if (FileExistsW(candidate)) {
            Utf8(candidate, out, cap);
            return out;
        }
    }

    // 3. 宿主 exe 目录
    wchar_t exe[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, exe, MAX_PATH)) {
        wchar_t* slash = wcsrchr(exe, L'\\');
        if (slash) *(slash + 1) = 0;
        _snwprintf_s(candidate, _TRUNCATE, L"%sassets\\%s", exe, nameW);
        if (FileExistsW(candidate)) {
            Utf8(candidate, out, cap);
            return out;
        }
    }

    return out;
}

} // namespace core
