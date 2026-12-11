#pragma once
// ============================================================================
//  Dll/src/hook/cloth_timing.h  ·  MagicaCloth 布料桥（前置写入）+ 时序观测
//
//  背景（2026-12 探针实测）：
//    MagicaManager 的 PlayerLoop 委托（afterLateUpdate 槽）每帧调用
//    sub_18B9C4200 —— 布料总管线：
//      TimeManager.FrameUpdate → TransformManager.ReadTransformSchedule
//      （读骨骼世界姿态）→ ClothSimulationSchedule（模拟）→ 写回
//    该管线发生在我们 RunAfterLateUpdate 写 MMD 姿势之前 0.2ms（gap 实测）。
//    布料读到的永远是游戏 Animator 的待机姿势 → 头发/裙子无激励 → 静止。
//
//  修法（本模块）：
//    在 TimeManager.FrameUpdate 的 detour 里【先调 playback::RewriteCurrentPose()
//    把当前帧 MMD 姿势重写一遍，再调原函数】。FrameUpdate 是布料管线第一步，
//    早于 ReadTransformSchedule —— 布料采样时看到的就是 MMD 姿势。
//    主写入仍在 RunAfterLateUpdate（防 Animator 覆盖），两次写入同值幂等。
//
//  桥接开关默认开；UI 可关（关闭即回到旧行为，供对照/排错）。
//  时序统计保留（gap + 子步数），用于持续验证。
//
//  装卸都在 overlay 的 HookThread（与所有 MH_* 同线程，遵守 AGENTS 约束）。
// ============================================================================

#include <cstdint>

namespace hook {

// 时序统计（UI / 日志读取）
struct ClothTimingStats {
    bool     bridgeEnabled;      // 桥接（前置写入）当前是否开启
    bool     frameUpdateHooked;  // FrameUpdate 钩子是否挂上
    uint32_t frameUpdateCalls;   // FrameUpdate 被调用总次数
    uint32_t mmdWrites;          // RunAfterLateUpdate 里 MMD 写入次数
    uint32_t rewrites;           // 桥接前置写入执行的次数
    // 每帧结束时的分类（时序观测）
    uint32_t clothBeforeMmd;     // gap<3ms：FrameUpdate 紧贴 MMD 写入之前（同阶段，布料先跑）
    uint32_t clothAfterMmd;      // gap>=3ms：FrameUpdate 在帧的更早阶段（依然早于 MMD 写入）
    uint32_t framesTotal;        // 观测总帧数
    // 最近一帧的细节
    double   lastMmdWriteMs;     // MMD 写入距最近一次 FrameUpdate 的 ms（gap）
    uint32_t lastMmdWriteSubsteps; // 两次 MMD 写入之间的 FrameUpdate 次数（每帧子步数）
};

ClothTimingStats GetClothTiming();

// 开关桥接前置写入（UI 线程可调；关=回到旧行为）
void SetClothBridge(bool enable);

// 由 frame_tick.cpp 在 RunAfterLateUpdate detour 内、playback::Tick 写完骨骼后调用
void ClothTimingNotifyMmdWrite();

// 钩子安装（只在 overlay HookThread 里调用）
bool InstallClothTimingHook();

} // namespace hook
