#include "frame_tick.h"

#include "../core/log.h"
#include "cloth_timing.h"
#include "../game/cloth_params.h"
#include "../game/cloth_probe.h"
#include "../game/entity.h"
#include "../game/outline.h"
#include "../game/probe.h"
#include "../game/rim_light.h"
#include "../playback/player.h"
#include "../il2cpp/api.h"
#include "../il2cpp/offsets.h"
#include "../il2cpp/verify.h"

#include <Windows.h>
#include <atomic>

#include <MinHook.h>

namespace hook {
namespace {

using AfterLateFn = void (*)(const void* methodInfo);

AfterLateFn g_original = nullptr;
void*       g_target = nullptr;

std::atomic<bool>     g_installed{false};
std::atomic<uint64_t> g_hits{0};
std::atomic<uint32_t> g_gameThread{0};
std::atomic<uint32_t> g_busy{0};
std::atomic<FrameCallback> g_callback{nullptr};

LARGE_INTEGER g_freq{};
LARGE_INTEGER g_last{};
double g_delta = 0.0;

void UpdateDelta() {
    if (!g_freq.QuadPart) QueryPerformanceFrequency(&g_freq);

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if (g_last.QuadPart && g_freq.QuadPart) {
        const double dt = static_cast<double>(now.QuadPart - g_last.QuadPart) /
                          static_cast<double>(g_freq.QuadPart);
        // 钳一下：暂停/断点回来时不要给出巨大的 dt
        g_delta = (dt > 0.0 && dt < 0.5) ? dt : 0.0;
    }
    g_last = now;
}

void Detour(const void* methodInfo) {
    if (g_original) g_original(methodInfo);

    // 重入闸：RunAfterLateUpdate 理论上每帧一次，但渲染/物理子系统可能间接再触发
    if (g_busy.exchange(1, std::memory_order_acq_rel)) return;
    struct BusyRelease {
        std::atomic<uint32_t>& f;
        ~BusyRelease() { f.store(0, std::memory_order_release); }
    } guard{g_busy};

    g_hits.fetch_add(1, std::memory_order_relaxed);
    g_gameThread.store(GetCurrentThreadId(), std::memory_order_relaxed);
    UpdateDelta();

    // 目标角色候选表：UI 打开下拉框时请求一次，这里扫实体表并发布快照。
    // 必须在游戏线程跑（CollectEntities 碰托管对象），平时一次原子读就返回。
    game::TickTargetScan();

    // M1 探针：只有被请求时才跑，且必须在游戏线程
    game::probe::Tick();

    // 布料探针：骨架引用刷新 + （有请求时）导出
    game::clothprobe::Tick(playback::Applying());

    // MMD 播放器：推进时间 + 写骨骼。
    // 写入前后各采一次物理链骨骼姿态（布料时序观测 Q3）。
    game::clothprobe::RecordPre();
    playback::Tick(DeltaSeconds());
    game::clothprobe::RecordPost();

    // 布料参数接管（blendWeight / animationPoseRatio）：只在滑块动过的那一帧真正写，
    // 平时一次原子读就返回。写的时候会跟一次 MagicaCloth.SetParameterChange。
    game::clothparams::Tick(playback::Applying());

    // 角色边缘光：只在开关/参数变动的那一帧真正调游戏侧 API，平时一次原子读就返回。
    // 走 AliveEntity.EnableRimLightEffect（= RimEffectArgs + Transmit(140)），
    // 呼吸曲线由游戏的 RenderSystem.OnUpdateRimEffect 自己跑。
    game::rimlight::Tick();

    // 角色描边：发 Entity.Transmit(161, ChararcterOutLineArgs) + 开
    // OccludeOutlineRenderFeature.enable + 给角色 renderer 打 renderingLayerMask bit1。
    // 同样是"只在变动那一帧动"，平时一次原子读返回。
    game::outline::Tick();

    // 布料时序探针：MMD 写入完成时刻（与 TimeManager.FrameUpdate 的钩子比对）
    hook::ClothTimingNotifyMmdWrite();

    if (FrameCallback cb = g_callback.load(std::memory_order_acquire)) {
        cb();
    }
}

} // namespace

bool Install() {
    if (g_installed.load(std::memory_order_acquire)) return true;
    if (!il2::Ready()) return false;

    const uintptr_t addr = il2::At(rva::kRunAfterLateUpdate);
    if (!addr) return false;

    if (!il2::VerifyOne("RunAfterLateUpdate", rva::kRunAfterLateUpdate,
                        rva::kProbes[0].head, sizeof(rva::kProbes[0].head))) {
        APMMD_LOG("[!] RunAfterLateUpdate 序言失配，拒绝挂钩（版本变了？）");
        return false;
    }

    g_target = reinterpret_cast<void*>(addr);

    if (MH_CreateHook(g_target, reinterpret_cast<void*>(&Detour),
                      reinterpret_cast<void**>(&g_original)) != MH_OK) {
        APMMD_LOG("[!] MH_CreateHook(RunAfterLateUpdate) failed");
        g_target = nullptr;
        return false;
    }
    if (MH_EnableHook(g_target) != MH_OK) {
        MH_RemoveHook(g_target);
        g_target = nullptr;
        g_original = nullptr;
        APMMD_LOG("[!] MH_EnableHook(RunAfterLateUpdate) failed");
        return false;
    }

    g_installed.store(true, std::memory_order_release);
    APMMD_LOG("[+] RunAfterLateUpdate hooked @ %p", g_target);
    return true;
}

bool Installed() {
    return g_installed.load(std::memory_order_acquire);
}

uint64_t Hits() {
    return g_hits.load(std::memory_order_relaxed);
}

uint32_t GameThreadId() {
    return g_gameThread.load(std::memory_order_relaxed);
}

double DeltaSeconds() {
    return g_delta;
}

void SetFrameCallback(FrameCallback cb) {
    g_callback.store(cb, std::memory_order_release);
}

} // namespace hook
