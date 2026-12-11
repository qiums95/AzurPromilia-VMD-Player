#pragma once
// ============================================================================
//  Dll/src/render/overlay.h  ·  D3D11 Present 钩子 + ImGui 帧循环
//
//  ⚠ 不能在 DllMain 里做（loader lock 下建设备会死锁），统一从 Worker 线程调 Start。
// ============================================================================

#include <Windows.h>

namespace overlay {

void Start(HMODULE self);
void Stop();
bool Ready();

bool Visible();
void SetVisible(bool visible);

} // namespace overlay
