#include "outline.h"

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
namespace outline {

namespace {

// ── UI → 游戏线程（只走原子）────────────────────────────────────────────────
std::atomic<bool>  g_enabled{false};
std::atomic<float> g_width{3.0f};
std::atomic<float> g_cr{1.0f};
std::atomic<float> g_cg{0.85f};
std::atomic<float> g_cb{0.35f};
std::atomic<float> g_ca{1.0f};
std::atomic<bool>  g_dirty{true};
std::atomic<bool>  g_retarget{false};
std::atomic<bool>  g_idle{false};   // 初始 false：第一帧就把解析结果发布出去

// ── 解析结果 ───────────────────────────────────────────────────────────────
bool g_attached = false;
bool g_resolved = false;
bool g_probed = false;
bool g_suffixTried = false;
bool g_classOk = false;
bool g_channelOk = false;
bool g_featureOk = false;

void*       g_argsClass = nullptr;
const void* g_ctor = nullptr;        // MethodInfo（优先）
void*       g_ctorAddr = nullptr;    // RVA 退路（FindMethod 失手时）
size_t      g_offEnable = rva::kOutlineArgsEnable;
size_t      g_offWidth = rva::kOutlineArgsWidth;
size_t      g_offColor = rva::kOutlineArgsColor;

void*  g_featureClass = nullptr;
size_t g_offFeatureEnable = static_cast<size_t>(-1);
bool   g_featureOwned = false;       // enable 是我们点开的吗（战斗里游戏自己开的就别关）
const void* g_mGetInstance = nullptr;  // OccludeOutlineRenderFeature.get_instance
const void* g_mGetPass = nullptr;      // OccludeOutlineRenderFeature.get_blurOutlinePass

// CharacterColorAdjust：不用我们检查。OnTransmit 的 case 0xA1 里游戏自己做
//   GetComponentFastPath<CharacterColorAdjust>() → 没有就 AddComponent<T>() → 再没有才抛。
// 所以「模型上没有这个组件」是首次使用前的正常状态，拦它反而把路堵死了。


using GetRlmFn = uint32_t (*)(void*, void*);
using SetRlmFn = void (*)(void*, uint32_t, void*);
GetRlmFn g_fnGetRlm = nullptr;
SetRlmFn g_fnSetRlm = nullptr;

// ── 运行态（游戏线程私有）──────────────────────────────────────────────────
void*     g_alive = nullptr;
EntityRef g_target{};
char      g_name[64] = {};
bool      g_sentOn = false;
int       g_masked = 0;
int       g_targetType = 0;
uint32_t  g_cooldown = 0;
uint32_t  g_resolveCooldown = 0;

SRWLOCK g_lock = SRWLOCK_INIT;
State   g_state{};

// 前置声明（定义在下面，Resolve 里要先问一次 instance）
void* FeatureInstance();
void ApplyPassStyle(void* feat);

// ── SEH 叶子（不能有对象展开）──────────────────────────────────────────────
__declspec(noinline) bool WriteBytes(void* dst, const void* src, size_t n) {
    if (!dst || !src) return false;
    __try {
        std::memcpy(dst, src, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) bool CallTransmit(void* alive, void* fn, void* mi, int32_t type, void* args) {
    if (!alive || !fn) return false;
    using Fn = void (*)(void*, int32_t, void*, void*);
    __try {
        reinterpret_cast<Fn>(fn)(alive, type, args, mi);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) bool CallCtorRva(void* obj) {
    if (!obj || !g_ctorAddr) return false;
    using Fn = void (*)(void*, void*);
    __try {
        reinterpret_cast<Fn>(g_ctorAddr)(obj, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) uint32_t GetMask(void* renderer) {
    if (!renderer || !g_fnGetRlm) return 0;
    __try {
        return g_fnGetRlm(renderer, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

__declspec(noinline) bool SetMask(void* renderer, uint32_t value) {
    if (!renderer || !g_fnSetRlm) return false;
    __try {
        g_fnSetRlm(renderer, value, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ── 解析：类 / ctor / 字段 / feature / renderingLayerMask 访问器 ────────────
void Resolve() {
    if (g_resolved) return;
    if (g_resolveCooldown > 0) {
        --g_resolveCooldown;
        return;
    }
    g_probed = true;

    // 参数类：名字 → 命名空间候选 → image 全量枚举（后者很贵，只做一次）
    if (!g_argsClass) {
        g_argsClass = il2::FindClass("", "ChararcterOutLineArgs");
        if (!g_argsClass) {
            g_argsClass = il2::FindClass("Lens.Gameplay.Modules.BigWorld", "ChararcterOutLineArgs");
        }
        if (!g_argsClass && !g_suffixTried) {
            g_suffixTried = true;
            g_argsClass = il2::FindClassBySuffix("ChararcterOutLineArgs");
            APMMD_LOG("[outline] suffix scan -> %p", g_argsClass);
        }
    }

    if (g_argsClass) {
        g_ctor = il2::FindMethod(g_argsClass, ".ctor", 0);

        const size_t oe = il2::FieldOffset(g_argsClass, "isOpenOutLine");
        const size_t ow = il2::FieldOffset(g_argsClass, "outlineWidth");
        const size_t oc = il2::FieldOffset(g_argsClass, "outlineColor");
        if (oe != static_cast<size_t>(-1)) g_offEnable = oe;
        if (ow != static_cast<size_t>(-1)) g_offWidth = ow;
        if (oc != static_cast<size_t>(-1)) g_offColor = oc;

        // ctor 的 RVA 退路：类按名字找到了、但方法表里查不到时还能造对象
        if (!g_ctor) {
            const uintptr_t addr = il2::At(rva::kOutlineArgsCtor);
            if (addr && il2::VerifyOne("ChararcterOutLineArgs..ctor", rva::kOutlineArgsCtor,
                                       rva::kOutlineArgsCtorHead,
                                       sizeof(rva::kOutlineArgsCtorHead))) {
                g_ctorAddr = reinterpret_cast<void*>(addr);
            }
        }
    }
    g_classOk = (g_argsClass != nullptr) && il2::g_api.object_new &&
                (g_ctor != nullptr || g_ctorAddr != nullptr);

    // feature：enable 是静态字段，写在 klass->static_fields + offset 上
    if (!g_featureClass) {
        g_featureClass = il2::FindClass("UnityEngine.Rendering.Azur", "OccludeOutlineRenderFeature");
        if (!g_featureClass) g_featureClass = il2::FindClassBySuffix("OccludeOutlineRenderFeature");
    }
    if (g_featureClass) {
        g_offFeatureEnable = il2::FieldOffset(g_featureClass, "enable");
    }
    const bool featureWritable =
        (g_featureClass != nullptr) && (g_offFeatureEnable != static_cast<size_t>(-1));
    g_featureOk = featureWritable && (FeatureInstance() != nullptr);

    // renderingLayerMask：那一对 accessor，序言验过才用
    if (!g_fnGetRlm) {
        const uintptr_t a = il2::At(rva::kRendererGetRlm);
        if (a && il2::VerifyOne("Renderer.get_renderingLayerMask", rva::kRendererGetRlm,
                                rva::kRendererGetRlmHead, sizeof(rva::kRendererGetRlmHead))) {
            g_fnGetRlm = reinterpret_cast<GetRlmFn>(a);
        }
        const uintptr_t b = il2::At(rva::kRendererSetRlm);
        if (b && il2::VerifyOne("Renderer.set_renderingLayerMask", rva::kRendererSetRlm,
                                rva::kRendererSetRlmHead, sizeof(rva::kRendererSetRlmHead))) {
            g_fnSetRlm = reinterpret_cast<SetRlmFn>(b);
        }
    }

    // 通道：槽位没法用序言校验，只能靠 method_get_name 验名，所以要这个导出
    g_channelOk = (il2::g_api.method_get_name != nullptr);

    g_resolved = g_classOk;
    if (!g_resolved) g_resolveCooldown = 90;

    APMMD_LOG("[outline] resolve cls=%p ctor=%p/%p feat=%p(%zu) rlm=%p/%p", g_argsClass, g_ctor,
              g_ctorAddr, g_featureClass, g_offFeatureEnable, reinterpret_cast<void*>(g_fnGetRlm),
              reinterpret_cast<void*>(g_fnSetRlm));
}

bool SetFeatureEnable(bool on) {
    if (!g_featureOk) return false;
    void* statics = il2::ReadPtr(reinterpret_cast<uintptr_t>(g_featureClass) +
                                 rva::kIl2CppClassStaticFields);
    if (!statics) return false;
    const uint8_t v = on ? 1 : 0;
    return WriteBytes(reinterpret_cast<char*>(statics) + g_offFeatureEnable, &v, 1);
}

// 只有 feature 真的挂在当前 URP 资产上，instance 才非空 —— 这也是「描边到底会不会
// 被画出来」的唯一可靠判据：类存在但资产里没挂，写 enable 也没人读。
void* FeatureInstance() {
    if (!g_featureClass) return nullptr;
    if (!g_mGetInstance) g_mGetInstance = il2::FindMethod(g_featureClass, "get_instance", 0);
    if (!g_mGetInstance) return nullptr;
    return il2::InvokeStatic(g_mGetInstance, nullptr);
}

// 把宽度/颜色推给 blur pass。游戏自己是在 OpenOccludeOutlineRenderFeature 里从
// URP 资产读一份再 ModifyWidth/ModifyColor 的；我们不调 Open，就自己推一次，
// 否则 pass 上的 _Width/_Color 还是材质默认值（可能根本不是我们想要的）。
void ApplyPassStyle(void* feat) {
    if (!feat) return;
    if (!g_mGetPass) g_mGetPass = il2::FindMethod(g_featureClass, "get_blurOutlinePass", 0);
    if (!g_mGetPass) return;

    void* exc = nullptr;
    void* pass = il2::g_api.runtime_invoke(g_mGetPass, feat, nullptr, &exc);
    if (exc || !pass) return;

    void* passKlass = il2::g_api.object_get_class ? il2::g_api.object_get_class(pass) : nullptr;
    if (!passKlass) return;

    if (const void* mw = il2::FindMethod(passKlass, "ModifyWidth", 1)) {
        float w = g_width.load(std::memory_order_relaxed);
        void* args[1] = {&w};
        exc = nullptr;
        il2::g_api.runtime_invoke(mw, pass, args, &exc);
    }
    if (const void* mc = il2::FindMethod(passKlass, "ModifyColor", 1)) {
        float col[4] = {g_cr.load(std::memory_order_relaxed), g_cg.load(std::memory_order_relaxed),
                        g_cb.load(std::memory_order_relaxed), g_ca.load(std::memory_order_relaxed)};
        void* args[1] = {col};
        exc = nullptr;
        il2::g_api.runtime_invoke(mc, pass, args, &exc);
    }
}

bool Retarget() {
    EntityRef ref;
    if (!FindTargetEntity(ref)) {
        g_alive = nullptr;
        g_target = EntityRef{};
        g_name[0] = 0;
        g_targetType = 0;
        return false;
    }
    if (!ref.transform) return false;

    std::vector<void*> smrs;
    SkinnedMeshesOf(ref.transform, smrs, 1);
    if (smrs.empty()) {
        APMMD_LOG("[outline] target '%s' has no SkinnedMeshRenderer yet", ref.name.c_str());
        return false;
    }

    g_target = ref;
    g_alive = ref.entity;
    g_targetType = ref.type;
    strncpy_s(g_name, sizeof(g_name), ref.name.c_str(), _TRUNCATE);
    APMMD_LOG("[outline] target type=%d name=%s entity=%p", g_targetType, g_name, g_alive);
    return true;
}

// 目标身上有没有 CharacterColorAdjust 不用查：游戏自己在 OnTransmit 里
// GetComponent → AddComponent，缺了会补上。

int ApplyMask(bool on) {
    if (!g_target.transform || !g_fnGetRlm || !g_fnSetRlm) return 0;

    std::vector<void*> smrs;
    SkinnedMeshesOf(g_target.transform, smrs, 32);
    int n = 0;
    for (void* smr : smrs) {
        const uint32_t cur = GetMask(smr);
        const uint32_t want = on ? (cur | rva::kRenderingLayerOutline)
                                 : (cur & ~rva::kRenderingLayerOutline);
        if (want != cur) SetMask(smr, want);
        ++n;
    }
    return n;
}

void* NewArgs(bool on) {
    if (!g_classOk || !il2::g_api.object_new) return nullptr;

    void* obj = il2::g_api.object_new(g_argsClass);
    if (!obj) return nullptr;

    bool ctorOk = false;
    if (g_ctor) {
        void* exc = nullptr;
        il2::g_api.runtime_invoke(g_ctor, obj, nullptr, &exc);
        ctorOk = (exc == nullptr);
    } else {
        ctorOk = CallCtorRva(obj);
    }
    if (!ctorOk) {
        APMMD_LOG("[outline] ctor failed");
        return nullptr;
    }

    const uint8_t en = on ? 1 : 0;
    const float w = g_width.load(std::memory_order_relaxed);
    const float col[4] = {g_cr.load(std::memory_order_relaxed), g_cg.load(std::memory_order_relaxed),
                          g_cb.load(std::memory_order_relaxed), g_ca.load(std::memory_order_relaxed)};

    if (!WriteBytes(reinterpret_cast<char*>(obj) + g_offEnable, &en, sizeof(en))) return nullptr;
    if (!WriteBytes(reinterpret_cast<char*>(obj) + g_offWidth, &w, sizeof(w))) return nullptr;
    if (!WriteBytes(reinterpret_cast<char*>(obj) + g_offColor, col, sizeof(col))) return nullptr;
    return obj;
}

bool SendArgs(bool on) {
    if (!g_alive) return false;
    // 槽位是硬偏移，验不了序言；没有 method_get_name 就没法确认这一格真的是 Transmit，
    // 那就干脆不发 —— 宁可功能不生效，也不把参数扔进一个不知道是什么的方法。
    if (!il2::g_api.method_get_name) return false;

    void* vt = il2::ReadPtr(reinterpret_cast<uintptr_t>(g_alive));
    if (!vt) return false;
    void* fn = il2::ReadPtr(reinterpret_cast<uintptr_t>(vt) + rva::kTransmitSlotFn);
    void* mi = il2::ReadPtr(reinterpret_cast<uintptr_t>(vt) + rva::kTransmitSlotMi);
    if (!fn || !mi) return false;

    // 槽位偏移没法用序言校验：这里靠方法名兜底，对不上就当通道不可用
    const char* name = il2::g_api.method_get_name(mi);
    if (!name || std::strcmp(name, "Transmit") != 0) {
        APMMD_LOG("[outline] slot 0x3A8 is '%s', not Transmit", name ? name : "?");
        g_channelOk = false;
        return false;
    }

    void* obj = NewArgs(on);
    if (!obj) return false;

    return CallTransmit(g_alive, fn, mi, rva::kTransmitTypeCharacterOutline, obj);
}

// 打开：feature → blur pass 的宽/色 → renderingLayerMask → 161(true)（关闭反着来）
bool ApplyOn() {
    void* feat = FeatureInstance();
    if (feat) {
        SetFeatureEnable(true);
        g_featureOwned = true;
        ApplyPassStyle(feat);   // 宽/色推给模糊合成那一层
    } else {
        g_featureOk = false;    // 资产里没挂 feature：enable 写了也没人读
    }

    g_masked = ApplyMask(true);
    if (!SendArgs(true)) return false;
    g_sentOn = true;
    APMMD_LOG("[outline] on masked=%d feature=%d owned=%d", g_masked, g_featureOk ? 1 : 0,
              g_featureOwned ? 1 : 0);
    return true;
}

void ApplyOff() {
    const bool wasOn = g_sentOn;
    if (g_sentOn && g_alive) SendArgs(false);
    g_sentOn = false;
    if (g_masked > 0) ApplyMask(false);
    g_masked = 0;
    if (g_featureOwned) {
        SetFeatureEnable(false);
        g_featureOwned = false;
    }
    if (wasOn) APMMD_LOG("[outline] off");
}

void Publish() {
    State s{};
    s.probed = g_probed;
    s.classOk = g_classOk;
    s.channelOk = g_channelOk;
    s.featureOk = g_featureOk;
    s.enabled = g_enabled.load(std::memory_order_relaxed);
    s.active = g_sentOn;
    s.entityOk = g_alive != nullptr;
    s.maskOk = g_masked > 0;
    s.entityType = g_targetType;
    std::memcpy(s.targetName, g_name, sizeof(s.targetName));
    s.masked = g_masked;

    s.width = g_width.load(std::memory_order_relaxed);
    s.color[0] = g_cr.load(std::memory_order_relaxed);
    s.color[1] = g_cg.load(std::memory_order_relaxed);
    s.color[2] = g_cb.load(std::memory_order_relaxed);
    s.color[3] = g_ca.load(std::memory_order_relaxed);

    if (!s.classOk) s.note = "找不到 ChararcterOutLineArgs";
    else if (!s.channelOk) s.note = "Transmit 槽位校验失败";
    else if (!s.enabled) s.note = "未接管";
    else if (!s.entityOk) s.note = "没找到角色：先绑定角色再开";
    else if (s.active) s.note = "已开启";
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
    if (enable) g_retarget.store(true, std::memory_order_release);
    MarkDirty();
}

void SetWidth(float width) {
    if (width < 0.0f) width = 0.0f;
    if (width > 10.0f) width = 10.0f;
    g_width.store(width, std::memory_order_release);
    MarkDirty();
}

void SetColor(float r, float g, float b, float a) {
    g_cr.store(r, std::memory_order_release);
    g_cg.store(g, std::memory_order_release);
    g_cb.store(b, std::memory_order_release);
    g_ca.store(a, std::memory_order_release);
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
    if (g_idle.load(std::memory_order_acquire) && !g_retarget.load(std::memory_order_relaxed)) {
        return;
    }

    if (!g_attached) {
        if (!il2::AttachThread()) return;
        g_attached = true;
    }
    if (!InitUnity()) return;

    Resolve();
    if (!g_resolved) {
        Publish();
        return;   // 留着重试（Resolve 自己带节流）
    }

    const bool enable = g_enabled.load(std::memory_order_relaxed);

    // ── 关闭 ───────────────────────────────────────────────────────────────
    if (!enable) {
        ApplyOff();
        g_dirty.store(false, std::memory_order_relaxed);
        g_retarget.store(false, std::memory_order_relaxed);
        Publish();
        g_idle.store(true, std::memory_order_release);
        return;
    }

    // ── 目标失效 → 先撤干净再重扫 ──────────────────────────────────────────
    const bool wantRetarget = g_retarget.exchange(false, std::memory_order_acq_rel);
    const bool lost = !g_alive || !il2::ReadPtr(reinterpret_cast<uintptr_t>(g_alive) +
                                                rva::kEntityDataOffset);
    if (lost && g_alive) {
        ApplyOff();
        g_alive = nullptr;
        g_target = EntityRef{};
        g_name[0] = 0;
        g_targetType = 0;
    }

    if (wantRetarget || (!g_alive && g_cooldown == 0)) {
        Retarget();
        g_cooldown = 90;   // 约 1.5 秒再试
    }
    if (g_cooldown > 0) --g_cooldown;

    if (!g_alive) {
        Publish();
        return;   // 不置 idle：开着但没目标时要继续试
    }

    // ── 应用 ───────────────────────────────────────────────────────────────
    const bool dirty = g_dirty.exchange(false, std::memory_order_acq_rel);
    if (dirty || !g_sentOn) {
        if (!ApplyOn()) {
            APMMD_LOG("[outline] apply failed, drop target");
            ApplyOff();
            g_alive = nullptr;
            g_target = EntityRef{};
            g_name[0] = 0;
            g_targetType = 0;
            Publish();
            return;   // 下一轮 cooldown 到点再试
        }
    }

    Publish();
    g_idle.store(true, std::memory_order_release);
}

} // namespace outline
} // namespace game
