#include "music.h"

#include "../core/log.h"

#include <Windows.h>
#include <mmsystem.h>

#include <cstdio>
#include <cstring>

namespace playback {
namespace music {

namespace {

wchar_t g_alias[64] = L"apmmd_mci";
bool    g_open = false;
bool    g_playing = false;
bool    g_muted = false;
int     g_volume = 100;
double  g_lengthMs = 0.0;

bool Mci(const wchar_t* cmd, wchar_t* out, size_t outChars) {
    const MCIERROR err = mciSendStringW(cmd, out, static_cast<UINT>(outChars), nullptr);
    if (err == 0) return true;

    wchar_t msg[256] = {};
    mciGetErrorStringW(err, msg, 256);
    APMMD_LOG("[mci] failed (%lu): %ls | cmd=%ls", static_cast<unsigned long>(err), msg, cmd);
    return false;
}

bool QueryNum(const wchar_t* what, double& out) {
    wchar_t cmd[128] = {};
    _snwprintf_s(cmd, _TRUNCATE, L"status %s %s", g_alias, what);

    wchar_t buf[64] = {};
    if (!Mci(cmd, buf, 64)) return false;

    long long v = 0;
    if (swscanf_s(buf, L"%lld", &v) != 1) return false;
    out = static_cast<double>(v);
    return true;
}

void ApplyVolume() {
    wchar_t cmd[128] = {};
    _snwprintf_s(cmd, _TRUNCATE, L"setaudio %s volume to %d", g_alias,
                 g_muted ? 0 : (g_volume * 10));
    Mci(cmd, nullptr, 0);
}

} // namespace

bool Open(const char* utf8Path, char* err, size_t cap) {
    Close();
    if (!utf8Path || !utf8Path[0]) {
        if (err && cap) strncpy_s(err, cap, "空路径", _TRUNCATE);
        return false;
    }

    wchar_t pathW[MAX_PATH * 3] = {};
    MultiByteToWideChar(CP_UTF8, 0, utf8Path, -1, pathW, MAX_PATH * 3);

    wchar_t cmd[MAX_PATH * 3 + 128] = {};
    _snwprintf_s(cmd, _TRUNCATE, L"open \"%s\" type mpegvideo alias %s", pathW, g_alias);

    if (!Mci(cmd, nullptr, 0)) {
        if (err && cap) strncpy_s(err, cap, "MCI 打不开这个音频（格式不支持？）", _TRUNCATE);
        return false;
    }

    g_open = true;
    g_playing = false;

    wchar_t timeFmt[128] = {};
    _snwprintf_s(timeFmt, _TRUNCATE, L"set %s time format ms", g_alias);
    Mci(timeFmt, nullptr, 0);

    g_lengthMs = 0.0;
    QueryNum(L"length", g_lengthMs);
    ApplyVolume();

    APMMD_LOG("[music] opened: %s (%.1fs)", utf8Path, g_lengthMs / 1000.0);
    return true;
}

void Close() {
    if (!g_open) return;

    wchar_t cmd[128] = {};
    _snwprintf_s(cmd, _TRUNCATE, L"close %s", g_alias);
    Mci(cmd, nullptr, 0);

    g_open = false;
    g_playing = false;
    g_lengthMs = 0.0;
}

bool IsOpen() { return g_open; }
bool IsPlaying() { return g_open && g_playing; }

void Play(double fromSeconds) {
    if (!g_open) return;

    if (fromSeconds < 0.0) fromSeconds = 0.0;
    const long long ms = static_cast<long long>(fromSeconds * 1000.0);

    wchar_t cmd[160] = {};
    _snwprintf_s(cmd, _TRUNCATE, L"play %s from %lld", g_alias, ms);
    if (Mci(cmd, nullptr, 0)) g_playing = true;
}

void Pause() {
    if (!g_open) return;
    wchar_t cmd[128] = {};
    _snwprintf_s(cmd, _TRUNCATE, L"pause %s", g_alias);
    Mci(cmd, nullptr, 0);
    g_playing = false;
}

void Stop() {
    if (!g_open) return;
    wchar_t cmd[160] = {};
    _snwprintf_s(cmd, _TRUNCATE, L"stop %s", g_alias);
    Mci(cmd, nullptr, 0);
    _snwprintf_s(cmd, _TRUNCATE, L"seek %s to start", g_alias);
    Mci(cmd, nullptr, 0);
    g_playing = false;
}

void SetVolume(int vol) {
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    g_volume = vol;
    if (g_open) ApplyVolume();
}

void SetMuted(bool muted) {
    g_muted = muted;
    if (g_open) ApplyVolume();
}

double PositionSeconds() {
    if (!g_open) return 0.0;
    double ms = 0.0;
    if (!QueryNum(L"position", ms)) return 0.0;
    return ms / 1000.0;
}

double LengthSeconds() {
    return g_lengthMs / 1000.0;
}

} // namespace music
} // namespace playback
