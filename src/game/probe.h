#pragma once
// ============================================================================
//  Dll/src/game/probe.h  ·  M1 只读探针
//
//  只读，不改游戏任何状态。产出一份 JSON：
//    骨架树 / 每根骨的 bind 与 live 姿态 / 全部 BlendShape 名字 / Animator 信息
//    / 附近实体表 / ModelControl 的 tramsPath（如果拿得到）
//
//  Unity 对象只能在游戏线程碰，所以：
//    渲染线程 -> Request()
//    游戏线程（RunAfterLateUpdate 里）-> Tick()
// ============================================================================

namespace game {
namespace probe {

// 请求一次导出（任意线程可调，幂等）
void Request();
bool Pending();

// 游戏线程每帧调一次；没有请求就立即返回。
void Tick();

// 最近一次结果的一句话状态（给 UI 用）
const char* Status();

// 输出目录（%APPDATA%\AzurPromilia\MMDPlayer\probe）
const char* OutputPath();

} // namespace probe
} // namespace game
