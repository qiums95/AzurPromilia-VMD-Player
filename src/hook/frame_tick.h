#pragma once
// ============================================================================
//  Dll/src/hook/frame_tick.h  ·  游戏帧回调
//
//  挂钩点：Lens.Framework.UpdateSource::RunAfterLateUpdate（RVA 0x67FC8F0）
//  它在 Unity LateUpdate 之后、渲染之前由游戏自己调用 —— Animator / Animancer
//  当帧求值已经结束，此刻写 Transform 不会被覆盖。
//
//  这里只做两件事：转发原函数、把“这一帧到了”通知出去。
//  真正的骨骼写入留给 playback 层。
// ============================================================================

#include <cstdint>

namespace hook {

bool Install();
bool Installed();

uint64_t Hits();
uint32_t GameThreadId();
double   DeltaSeconds();

// 供 playback 层挂每帧回调（游戏线程，在 detour 里同步调用）
using FrameCallback = void (*)();
void SetFrameCallback(FrameCallback cb);

} // namespace hook
