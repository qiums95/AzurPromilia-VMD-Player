#include "rim_light.h"

#include "entity.h"
#include "unity.h"

#include "../core/log.h"
#include "../il2cpp/api.h"
#include "../il2cpp/obj.h"
#include "../il2cpp/offsets.h"
#include "../il2cpp/verify.h"

#include <Windows.h>

#include <atomic>
#include <cstring>
#include <vector>

namespace game {
namespace rimlight {

namespace {

// ── UI → 游戏线程（只走原子）────────────────────────────────────────────────
std::atomic<bool>  g_enabled{false};
std::atomic<float> g_fade{0.15f};      // 大招一闪的起点：升/降坡 150ms
std::atomic<float> g_light{0.60f};     // 峰值保持 0.6s
std::atomic<float> g_black{0.50f};     // 谷值保持 0.5s
std::atomic<float> g_min{0.20f};       // 谷值留一点余光；给 0 就是完全熄灭
std::atomic<float> g_max{3.00f};
std::atomic<float> g_power{4.00f};
std::atomic<bool>  g_dirty{true};
std::atomic<bool>  g_retarget{false};
std::atomic<bool>  g_idle{false};      // 初始 false：让第一帧就能把状态发布出去

// ── 游戏线程私有 ───────────────────────────────────────────────────────────
using EnableRimFn = void (*)(void* self, bool enable, float fade, float light,
                             float black, float mn, float mx, float power, void* methodInfo);

EnableRimFn g_fn = nullptr;
bool g_resolved = false;
bool g_rvaOk = false;
bool g_attached = false;

void*    g_alive = nullptr;      // AliveEntity*
int      g_aliveType = 0;
char     g_aliveName[64] = {};
bool     g_sent = false;         // 游戏侧当前是否处于「已开」状态
float    g_sentArgs[6] = {};     // 上次成功发送的 6 个参数
uint32_t g_cooldown = 0;         // 丢目标后的重扫节流（帧）

SRWLOCK g_lock = SRWLOCK_INIT;
State   g_state{};

// ── SEH 叶子（不能有对象展开）──────────────────────────────────────────────
// MethodInfo 是第 9 个参数（栈上）；EnableRimLightEffect 本体不读它，
// 传 nullptr 即可，和 WorldProxy.GetInstance 的调法一致。
__declspec(noinline) bool CallEnable(void* alive, bool on, const float* a) {
    if (!alive || !g_fn) return false;
    __try {
        g_fn(alive, on, a[0], a[1], a[2], a[3], a[4], a[5], nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// 目标还活着吗：Entity.data(+0x18) 非空，且 entityType 落在 AliveEntity 的三个分支里。
bool AliveValid(void* alive) {
    if (!alive) return false;
    void* data = il2::ReadPtr(reinterpret_cast<uintptr_t>(alive) + rva::kEntityDataOffset);
    if (!data) return false;
    const int32_t type = il2::ReadI32(reinterpret_cast<uintptr_t>(data) + rva::kDataEntityType);
    return type == kHero || type == kPlayer || type == kPet;
}

// ── 一次性解析 + 序言校验 ──────────────────────────────────────────────────
bool Resolve() {
    if (g_resolved) return g_rvaOk;
    g_resolved = true;
    if (!il2::Ready()) return false;

    const uintptr_t addr = il2::At(rva::kEnableRimLightEffect);
    g_rvaOk = addr != 0 && il2::VerifyOne("AliveEntity.EnableRimLightEffect",
                                          rva::kEnableRimLightEffect,
                                          rva::kEnableRimHead, sizeof(rva::kEnableRimHead));
    if (g_rvaOk) g_fn = reinterpret_cast<EnableRimFn>(addr);

    APMMD_LOG("[rim] resolve fn=%p ok=%d", reinterpret_cast<void*>(g_fn), g_rvaOk ? 1 : 0);
    return g_rvaOk;
}

// 全表扫一遍挑目标（认哪些类型由 entity.h 的 kTargetTypeOrder 决定，目前只认 Hero）
//
// 额外要求「模型已就绪」：至少要能在这个 Transform 下面找到一个 SkinnedMeshRenderer。
// 这不是洁癖 —— RenderSystem 的 m_Renderers 为空时，OnUpdateRimEffect 里的
// SetRimEffectIntensity 会抛 NullReferenceException，而那是游戏的每帧循环，
// 托管异常在 native 里是 C++ 异常，__except 接不住。宁可晚 1.5 秒再亮。
bool Retarget() {
    EntityRef ref;
    if (!FindTargetEntity(ref)) {
        g_alive = nullptr;
        g_aliveType = 0;
        g_aliveName[0] = 0;
        return false;
    }
    if (!ref.transform) return false;

    std::vector<void*> smrs;
    SkinnedMeshesOf(ref.transform, smrs, 1);
    if (smrs.empty()) {
        APMMD_LOG("[rim] target '%s' has no SkinnedMeshRenderer yet", ref.name.c_str());
        return false;
    }

    g_alive = ref.entity;
    g_aliveType = ref.type;
    strncpy_s(g_aliveName, sizeof(g_aliveName), ref.name.c_str(), _TRUNCATE);
    APMMD_LOG("[rim] target type=%d name=%s entity=%p", g_aliveType, g_aliveName, g_alive);
    return true;
}

void Publish() {
    State s{};
    s.probed = g_resolved;
    s.rvaOk = g_rvaOk;
    s.enabled = g_enabled.load(std::memory_order_relaxed);
    s.active = g_sent;
    s.found = g_alive != nullptr;
    s.entityType = g_aliveType;
    std::memcpy(s.targetName, g_aliveName, sizeof(s.targetName));

    s.fade = g_fade.load(std::memory_order_relaxed);
    s.light = g_light.load(std::memory_order_relaxed);
    s.black = g_black.load(std::memory_order_relaxed);
    s.minValue = g_min.load(std::memory_order_relaxed);
    s.maxValue = g_max.load(std::memory_order_relaxed);
    s.power = g_power.load(std::memory_order_relaxed);
    s.cycle = s.fade * 2.0f + s.light + s.black;

    if (!s.rvaOk) s.note = "序言失配（版本变了？）";
    else if (!s.enabled) s.note = "未接管";
    else if (!s.found) s.note = "没找到角色：先绑定角色再开";
    else if (s.active) s.note = "已启用";
    else s.note = "待生效";

    AcquireSRWLockExclusive(&g_lock);
    g_state = s;
    ReleaseSRWLockExclusive(&g_lock);
}

void MarkDirty() {
    g_dirty.store(true, std::memory_order_release);
    g_idle.store(false, std::memory_order_release);
}

} // namespace

// ── 对外接口 ───────────────────────────────────────────────────────────────
void SetEnabled(bool enable) {
    g_enabled.store(enable, std::memory_order_release);
    if (enable) g_retarget.store(true, std::memory_order_release);  // 开的时候顺手重扫一次
    MarkDirty();
}

void SetFade(float seconds) {
    if (seconds < 0.0f) seconds = 0.0f;
    if (seconds > 5.0f) seconds = 5.0f;
    g_fade.store(seconds, std::memory_order_release);
    MarkDirty();
}

void SetLight(float seconds) {
    if (seconds < 0.0f) seconds = 0.0f;
    if (seconds > 10.0f) seconds = 10.0f;
    g_light.store(seconds, std::memory_order_release);
    MarkDirty();
}

void SetBlack(float seconds) {
    if (seconds < 0.0f) seconds = 0.0f;
    if (seconds > 10.0f) seconds = 10.0f;
    g_black.store(seconds, std::memory_order_release);
    MarkDirty();
}

void SetMin(float value) {
    if (value < 0.0f) value = 0.0f;
    if (value > 8.0f) value = 8.0f;
    g_min.store(value, std::memory_order_release);
    MarkDirty();
}

void SetMax(float value) {
    if (value < 0.0f) value = 0.0f;
    if (value > 16.0f) value = 16.0f;
    g_max.store(value, std::memory_order_release);
    MarkDirty();
}

void SetPower(float value) {
    if (value < 0.0f) value = 0.0f;
    if (value > 32.0f) value = 32.0f;
    g_power.store(value, std::memory_order_release);
    MarkDirty();
}

void RequestRetarget() {
    g_retarget.store(true, std::memory_order_release);
    g_idle.store(false, std::memory_order_release);
}

State Get() {
    AcquireSRWLockShared(&g_lock);
    State s = g_state;
    ReleaseSRWLockShared(&g_lock);
    if (!s.note) s.note = "";
    return s;
}

void Tick() {
    // 空闲快路径：没有待办就只花一次原子读
    if (g_idle.load(std::memory_order_acquire) && !g_retarget.load(std::memory_order_relaxed)) {
        return;
    }

    if (!g_attached) {
        if (!il2::AttachThread()) return;
        g_attached = true;
    }
    if (!InitUnity()) return;
    if (!Resolve()) {
        Publish();
        g_idle.store(true, std::memory_order_release);
        return;
    }

    const bool enable = g_enabled.load(std::memory_order_relaxed);
    float args[6];
    args[0] = g_fade.load(std::memory_order_relaxed);
    args[1] = g_light.load(std::memory_order_relaxed);
    args[2] = g_black.load(std::memory_order_relaxed);
    args[3] = g_min.load(std::memory_order_relaxed);
    args[4] = g_max.load(std::memory_order_relaxed);
    args[5] = g_power.load(std::memory_order_relaxed);

    // ── 关闭：把光归零，否则会停在最后一次的强度上 ────────────────────────
    if (!enable) {
        if (g_sent) {
            const float off[6] = {};
            if (!CallEnable(g_alive, false, off)) g_alive = nullptr;
            g_sent = false;
            APMMD_LOG("[rim] off");
        }
        g_dirty.store(false, std::memory_order_relaxed);
        g_retarget.store(false, std::memory_order_relaxed);
        Publish();
        g_idle.store(true, std::memory_order_release);
        return;
    }

    // ── 目标失效就丢掉重扫（丢目标时立刻停止写，免得对着悬空指针调）──────
    const bool wantRetarget = g_retarget.exchange(false, std::memory_order_acq_rel);
    const bool lost = !g_alive || !AliveValid(g_alive);
    if (lost && g_alive) {
        if (g_sent) {
            const float off[6] = {};
            CallEnable(g_alive, false, off);
            g_sent = false;
        }
        g_alive = nullptr;
        g_aliveType = 0;
        g_aliveName[0] = 0;
    }

    if (wantRetarget || (!g_alive && g_cooldown == 0)) {
        Retarget();
        g_cooldown = 90;   // 约 1.5 秒再试
    }
    if (g_cooldown > 0) --g_cooldown;

    if (!g_alive) {
        // 不置 idle：开着但没目标时要按 cooldown 的节奏继续试，
        // 置了 idle 就会永远停在「没找到角色」。
        Publish();
        return;
    }

    // ── 发送：★运行中重发会被游戏整段忽略，改参数必须先关一次 ─────────────
    bool changed = false;
    for (int i = 0; i < 6; ++i) {
        if (args[i] != g_sentArgs[i]) {
            changed = true;
            break;
        }
    }

    const bool dirty = g_dirty.exchange(false, std::memory_order_acq_rel);
    if (!g_sent || (dirty && changed)) {
        if (g_sent) {
            const float off[6] = {};
            if (!CallEnable(g_alive, false, off)) {
                APMMD_LOG("[rim] retrigger failed, drop target");
                g_alive = nullptr;
                g_sent = false;
                Publish();
                return;   // 同上：留着重扫的机会
            }
            g_sent = false;
        }
        if (!CallEnable(g_alive, true, args)) {
            APMMD_LOG("[rim] enable failed, drop target");
            g_alive = nullptr;
            g_sent = false;
            Publish();
            return;
        }
        g_sent = true;
        std::memcpy(g_sentArgs, args, sizeof(g_sentArgs));
        APMMD_LOG("[rim] on fade=%.2f light=%.2f black=%.2f min=%.2f max=%.2f pow=%.2f",
                  args[0], args[1], args[2], args[3], args[4], args[5]);
    }

    Publish();
    g_idle.store(true, std::memory_order_release);
}

} // namespace rimlight
} // namespace game
