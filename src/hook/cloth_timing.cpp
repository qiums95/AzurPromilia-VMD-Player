#include "cloth_timing.h"

#include "../core/log.h"
#include "../il2cpp/api.h"
#include "../il2cpp/offsets.h"
#include "../il2cpp/verify.h"
#include "../playback/player.h"

#include <Windows.h>

#include <MinHook.h>

#include <atomic>

namespace hook {
namespace {

// TimeManager.FrameUpdate 的托管签名：internal void FrameUpdate() —— 实例方法
// ABI：rcx=this, rdx=MethodInfo*
using FrameUpdateFn = void (*)(void*, void*);

FrameUpdateFn g_origFrameUpdate = nullptr;
void*         g_frameUpdateTarget = nullptr;

std::atomic<bool> g_installed{false};
std::atomic<bool> g_bridgeEnabled{true};   // 默认开（要对照再关）

// ── 帧内时间轴（游戏线程独占写，UI 线程通过 GetClothTiming 加锁读快照）──────
SRWLOCK g_statLock = SRWLOCK_INIT;
ClothTimingStats g_stats{};

// 帧内辅助（只在游戏线程）
uint64_t g_qpcFreq = 0;
uint64_t g_lastFrameUpdateQpc = 0;   // 最近一次 FrameUpdate 的 QPC
uint32_t g_frameUpdatesSinceLastMmd = 0;   // 两次 MMD 写入之间的 FrameUpdate 次数（子步数）
uint64_t g_lastMmdWriteQpc = 0;

double QpcToMs(uint64_t ticks) {
    if (!g_qpcFreq) return 0.0;
    return static_cast<double>(ticks) * 1000.0 / static_cast<double>(g_qpcFreq);
}

// FrameUpdate detour：布料管线入口。
// 桥接开启且 MMD 在写 → 先把当前帧姿势重写（幂等），再调原函数，
// 让管线里的 ReadTransformSchedule 采到 MMD 姿势。
void DetourFrameUpdate(void* self, void* methodInfo) {
    uint64_t now = 0;
    QueryPerformanceCounter(reinterpret_cast<LARGE_INTEGER*>(&now));

    {
        AcquireSRWLockExclusive(&g_statLock);
        g_stats.frameUpdateCalls += 1;
        ReleaseSRWLockExclusive(&g_statLock);
    }
    ++g_frameUpdatesSinceLastMmd;

    g_lastFrameUpdateQpc = now;

    // ★ 布料桥：前置写入（时序：先写姿势，再让布料管线跑）
    if (g_bridgeEnabled.load(std::memory_order_relaxed)) {
        if (playback::Applying()) {
            playback::RewriteCurrentPose();
            AcquireSRWLockExclusive(&g_statLock);
            g_stats.rewrites += 1;
            ReleaseSRWLockExclusive(&g_statLock);
        }
    }

    if (g_origFrameUpdate) g_origFrameUpdate(self, methodInfo);
}

} // namespace

// frame_tick（RunAfterLateUpdate detour 内、playback::Tick 写完之后）调用
void ClothTimingNotifyMmdWrite() {
    uint64_t now = 0;
    QueryPerformanceCounter(reinterpret_cast<LARGE_INTEGER*>(&now));

    if (!g_qpcFreq) {
        QueryPerformanceFrequency(reinterpret_cast<LARGE_INTEGER*>(&g_qpcFreq));
    }
    if (!g_qpcFreq) return;

    // gap = MMD 写入距最近一次 FrameUpdate 的 ms
    const double gapMs = g_lastFrameUpdateQpc ? QpcToMs(now - g_lastFrameUpdateQpc) : -1.0;
    const uint32_t subs = g_frameUpdatesSinceLastMmd;
    g_frameUpdatesSinceLastMmd = 0;

    {
        AcquireSRWLockExclusive(&g_statLock);
        g_stats.mmdWrites += 1;
        g_stats.framesTotal += 1;
        g_stats.lastMmdWriteMs = gapMs;
        g_stats.lastMmdWriteSubsteps = subs;

        if (gapMs >= 0.0 && gapMs < 3.0) {
            g_stats.clothBeforeMmd += 1;   // 布料紧贴在我们写入前（同阶段先跑）
        } else if (gapMs >= 3.0) {
            g_stats.clothAfterMmd += 1;    // 布料在帧的更早阶段
        }
        ReleaseSRWLockExclusive(&g_statLock);
    }

    g_lastMmdWriteQpc = now;
}

ClothTimingStats GetClothTiming() {
    AcquireSRWLockShared(&g_statLock);
    ClothTimingStats s = g_stats;
    ReleaseSRWLockShared(&g_statLock);
    s.frameUpdateHooked = g_installed.load(std::memory_order_acquire);
    s.bridgeEnabled = g_bridgeEnabled.load(std::memory_order_acquire);
    return s;
}

void SetClothBridge(bool enable) {
    g_bridgeEnabled.store(enable, std::memory_order_relaxed);
}

bool InstallClothTimingHook() {
    if (g_installed.load(std::memory_order_acquire)) return true;
    if (!il2::Ready()) return false;

    const uintptr_t addr = il2::At(rva::kMagicaTimeManagerFrameUpdate);
    if (!addr) return false;

    if (!il2::VerifyOne("MagicaTime.FrameUpdate", rva::kMagicaTimeManagerFrameUpdate,
                        rva::kProbes[rva::kMagicaProbeFrameUpdateIdx].head,
                        sizeof(rva::kProbes[rva::kMagicaProbeFrameUpdateIdx].head))) {
        APMMD_LOG("[!] TimeManager.FrameUpdate 序言失配，布料桥不挂（版本变了？）");
        return false;
    }

    g_frameUpdateTarget = reinterpret_cast<void*>(addr);
    if (MH_CreateHook(g_frameUpdateTarget, reinterpret_cast<void*>(&DetourFrameUpdate),
                      reinterpret_cast<void**>(&g_origFrameUpdate)) != MH_OK) {
        APMMD_LOG("[!] MH_CreateHook(TimeManager.FrameUpdate) failed");
        g_frameUpdateTarget = nullptr;
        return false;
    }
    if (MH_EnableHook(g_frameUpdateTarget) != MH_OK) {
        MH_RemoveHook(g_frameUpdateTarget);
        g_frameUpdateTarget = nullptr;
        g_origFrameUpdate = nullptr;
        APMMD_LOG("[!] MH_EnableHook(TimeManager.FrameUpdate) failed");
        return false;
    }

    g_installed.store(true, std::memory_order_release);
    APMMD_LOG("[+] 布料桥已挂 TimeManager.FrameUpdate @ %p（前置写入默认开）",
              g_frameUpdateTarget);
    return true;
}

} // namespace hook
