#pragma once
// ============================================================================
//  Dll/src/playback/music.h  ·  背景音乐（WinMM MCI）
//
//  用 mciSendStringW 的 mpegvideo 设备，mp3 / wav 都能放，不引入第三方库。
//  全部调用都在游戏线程（Tick 里），避免和渲染线程抢。
// ============================================================================

namespace playback {
namespace music {

bool Open(const char* utf8Path, char* err, size_t cap);
void Close();

bool IsOpen();
bool IsPlaying();

void Play(double fromSeconds);
void Pause();
void Stop();

void SetVolume(int vol);   // 0..100
void SetMuted(bool muted);

double PositionSeconds();
double LengthSeconds();

} // namespace music
} // namespace playback
