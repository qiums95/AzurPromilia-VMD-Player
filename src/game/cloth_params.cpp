#include "cloth_params.h"

#include "entity.h"
#include "unity.h"

#include "../core/log.h"
#include "../il2cpp/api.h"
#include "../il2cpp/obj.h"
#include "../il2cpp/offsets.h"
#include "../il2cpp/verify.h"

#include <Windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace game {
namespace clothparams {
namespace {

// ── 字段种类 ───────────────────────────────────────────────────────────────
//  K_CURVE：CurveSerializeData = {value@0x10, useCurve@0x14, curve@0x18}
//  useCurve≠0 时 value 会被 AnimationCurve 按顶点深度覆盖，所以写值必须同时把
//  useCurve 清 0（只碰两个 4 字节字段，不解析 AnimationCurve 的关键帧数组）。
enum Kind : uint8_t {
    K_F32,      // 直接写 float
    K_BOOL,     // 写 1 字节
    K_INT,      // 写 int32（枚举）
    K_CURVE,    // CurveSerializeData
    K_BLEND_PS, // blendWeight：serializeData + property + cached 三处
    K_POSE_PS   // animationPoseRatio：同上（Animator 会反写这两项）
};

// path[0..depth-1] 依次解引用，path[depth] 落在最终字段上。
struct Slot {
    uint32_t path[3];
    uint8_t  depth;
    uint8_t  kind;
};

// id 顺序必须与 kEntries 一致（下面有 static_assert）
enum Id : int {
    IdBlendWeight = 0,
    IdAnimPoseRatio,
    IdGravity,
    IdGravityFalloff,
    IdStabilize,
    IdRadius,
    IdDamping,

    IdDistanceStiffness,
    IdTetherCompression,
    IdBendingStiffness,

    IdAngleRestoreUse,
    IdAngleRestoreStiffness,
    IdAngleRestoreVelAtten,
    IdAngleRestoreGravityFalloff,
    IdAngleLimitUse,
    IdAngleLimitAngle,
    IdAngleLimitStiffness,

    IdColliderMode,
    IdColliderFriction,
    IdSelfMode,
    IdSelfThickness,
    IdSelfClothMass,

    IdMotionUseMaxDistance,
    IdMotionMaxDistance,
    IdMotionUseBackstop,
    IdMotionBackstopRadius,
    IdMotionBackstopDistance,
    IdMotionStiffness,

    IdInertiaAnchor,
    IdInertiaWorld,
    IdInertiaSmoothing,
    IdInertiaLocal,
    IdInertiaDepth,
    IdInertiaCentrifugal,

    IdWindInfluence,
    IdWindFrequency,
    IdWindTurbulence,
    IdWindBlend,
    IdWindSync,
    IdWindDepthWeight,
    IdWindMovingWind,

    IdSpringUse,
    IdSpringPower,
    IdSpringLimit,
    IdSpringNormalRatio,
    IdSpringNoise,

    IdCount
};

struct Entry {
    ParamInfo info;
    Slot      slot;
};

// 全部是常量初始化（加载期不做动态初始化，符合手动映射约束）。
// 偏移与语义出处：il2cpp/offsets.h 的「MagicaCloth2 参数全表」，dump 1.0.0.30-late。
const Entry kEntries[] = {
    // ── 基础 ────────────────────────────────────────────────────────────────
    {{"blendWeight", "blend 强度", "模拟结果在最终姿态里的占比（1.0=全额）", GroupBasic, 0.f, 1.f,
      "%.3f", 1.0f},
     {{0x94u, 0, 0}, 0, K_BLEND_PS}},
    {{"animationPoseRatio", "pose 比", "每帧把模拟结果往动画姿态拉回多少（0=全靠模拟）",
      GroupBasic, 0.f, 1.f, "%.3f", 0.10f},
     {{0x50u, 0, 0}, 0, K_POSE_PS}},
    {{"gravity", "重力", "重力大小（0=不落）", GroupBasic, 0.f, 10.f, "%.2f", 2.0f},
     {{rva::kSdGravity, 0, 0}, 0, K_F32}},
    {{"gravityFalloff", "重力衰减", "初始姿势下重力的衰减率", GroupBasic, 0.f, 1.f, "%.2f", 0.0f},
     {{rva::kSdGravityFalloff, 0, 0}, 0, K_F32}},
    {{"stabilize", "复位稳定", "重置后抑制速度突变的时长（秒）", GroupBasic, 0.f, 1.f, "%.2f", 0.1f},
     {{rva::kSdStabilize, 0, 0}, 0, K_F32}},
    {{"radius", "碰撞半径", "粒子半径=碰撞外扩量（碰撞体 AABB 按它各向张开）", GroupBasic, 0.f,
      0.2f, "%.3f", 0.045f},
     {{rva::kSdRadius, rva::kCurveValue, 0}, 1, K_CURVE}},
    {{"damping", "阻尼", "空气阻力", GroupBasic, 0.f, 1.f, "%.3f", 0.10f},
     {{rva::kSdDamping, rva::kCurveValue, 0}, 1, K_CURVE}},

    // ── 结构 ────────────────────────────────────────────────────────────────
    {{"distanceStiffness", "结构刚度", "沿约束边保持等距的力度（沿链×1.0 / 跨链×0.5）",
      GroupShape, 0.f, 1.f, "%.3f", 0.85f},
     {{rva::kSdDistance, rva::kDistanceStiffness, rva::kCurveValue}, 2, K_CURVE}},
    {{"tetherCompression", "拉扯压缩", "允许顶点向基准线起点压缩的比例（越小越撑形状）",
      GroupShape, 0.f, 1.f, "%.3f", 0.05f},
     {{rva::kSdTether, rva::kTetherCompression, 0}, 1, K_F32}},
    {{"bendingStiffness", "弯曲刚度", "三角面弯曲/体积恢复力（0=关；要有三角面才生效）",
      GroupShape, 0.f, 1.f, "%.3f", 0.70f},
     {{rva::kSdBending, rva::kBendingStiffness, 0}, 1, K_F32}},

    // ── 角度 ────────────────────────────────────────────────────────────────
    {{"angleRestoreUse", "回正开关", "是否启用角度回正", GroupAngle, 0.f, 1.f, "%.0f", 1.0f},
     {{rva::kSdAngleRestore, rva::kRestUseAngle, 0}, 1, K_BOOL}},
    {{"angleRestoreStiffness", "回正刚度", "把顶点拉回原始角度的力度（大=撞开就弹回）",
      GroupAngle, 0.f, 1.f, "%.3f", 0.10f},
     {{rva::kSdAngleRestore, rva::kRestStiffness, rva::kCurveValue}, 2, K_CURVE}},
    {{"angleRestoreVelAtten", "回正减速", "回正过程的速度衰减（大=留得住动量）", GroupAngle, 0.f,
      1.f, "%.3f", 0.85f},
     {{rva::kSdAngleRestore, rva::kRestVelAtten, 0}, 1, K_F32}},
    {{"angleRestoreGravityFalloff", "回正重力衰减", "回正的重力方向衰减", GroupAngle, 0.f, 1.f,
      "%.2f", 0.0f},
     {{rva::kSdAngleRestore, rva::kRestGravityFalloff, 0}, 1, K_F32}},
    {{"angleLimitUse", "角度限制开关", "是否启用角度硬限制", GroupAngle, 0.f, 1.f, "%.0f", 0.0f},
     {{rva::kSdAngleLimit, rva::kLimitUseAngle, 0}, 1, K_BOOL}},
    {{"angleLimitAngle", "角度上限°", "限制角度（度）", GroupAngle, 0.f, 180.f, "%.0f", 45.0f},
     {{rva::kSdAngleLimit, rva::kLimitAngleCurve, rva::kCurveValue}, 2, K_CURVE}},
    {{"angleLimitStiffness", "限制刚度", "角度限制的硬度", GroupAngle, 0.f, 1.f, "%.2f", 0.5f},
     {{rva::kSdAngleLimit, rva::kLimitStiffness, 0}, 1, K_F32}},

    // ── 碰撞 ────────────────────────────────────────────────────────────────
    {{"colliderMode", "碰撞模式", "0=None 1=Point(顶点) 2=Edge(骨段，覆盖更好)", GroupCollide,
      0.f, 2.f, "%.0f", 2.0f},
     {{rva::kSdColliderConstraint, rva::kConstraintMode, 0}, 1, K_INT}},
    {{"colliderFriction", "摩擦", "动/静摩擦（同一值，上限 0.5）", GroupCollide, 0.f, 0.5f,
      "%.3f", 0.45f},
     {{rva::kSdColliderConstraint, rva::kConstraintFriction, 0}, 1, K_F32}},
    {{"selfMode", "自碰撞模式", "0=None 2=FullMesh（数据建面时生成，改这里通常要重建）",
      GroupCollide, 0.f, 2.f, "%.0f", 0.0f},
     {{rva::kSdSelfCollision, rva::kSelfMode, 0}, 1, K_INT}},
    {{"selfThickness", "自碰撞厚度", "判定厚度（双方相加，0.005 实际间距 0.01）", GroupCollide,
      0.f, 0.05f, "%.4f", 0.010f},
     {{rva::kSdSelfCollision, rva::kSelfThickness, rva::kCurveValue}, 2, K_CURVE}},
    {{"selfClothMass", "布料质量", "布料自重（重的推轻的）", GroupCollide, 0.f, 1.f, "%.2f",
      0.0f},
     {{rva::kSdSelfCollision, rva::kSelfClothMass, 0}, 1, K_F32}},

    // ── 运动约束 ────────────────────────────────────────────────────────────
    {{"motionUseMaxDistance", "最大位移开关", "是否限制单帧位移", GroupMotion, 0.f, 1.f, "%.0f",
      0.0f},
     {{rva::kSdMotion, rva::kMotionUseMaxDist, 0}, 1, K_BOOL}},
    {{"motionMaxDistance", "最大位移", "单帧最大位移（米）", GroupMotion, 0.f, 5.f, "%.3f", 0.3f},
     {{rva::kSdMotion, rva::kMotionMaxDist, rva::kCurveValue}, 2, K_CURVE}},
    {{"motionUseBackstop", "背挡", "顶点不许被顶进身体（不用碰撞体的防穿）", GroupMotion, 0.f,
      1.f, "%.0f", 1.0f},
     {{rva::kSdMotion, rva::kMotionUseBackstop, 0}, 1, K_BOOL}},
    {{"motionBackstopRadius", "背挡半径", "背挡球半径（出厂 10 = 等于没开）", GroupMotion, 0.f,
      1.f, "%.3f", 0.15f},
     {{rva::kSdMotion, rva::kMotionBackstopRad, 0}, 1, K_F32}},
    {{"motionBackstopDistance", "背挡距离", "顶点到背挡球允许的距离", GroupMotion, 0.f, 1.f,
      "%.3f", 0.03f},
     {{rva::kSdMotion, rva::kMotionBackstopDist, rva::kCurveValue}, 2, K_CURVE}},
    {{"motionStiffness", "运动约束刚度", "斥力强度", GroupMotion, 0.f, 1.f, "%.2f", 1.0f},
     {{rva::kSdMotion, rva::kMotionStiffness, 0}, 1, K_F32}},

    // ── 惯性 ────────────────────────────────────────────────────────────────
    {{"inertiaAnchor", "锚点惯性", "锚点惯性的强度", GroupInertia, 0.f, 1.f, "%.2f", 0.0f},
     {{rva::kSdInertia, 0x18u, 0}, 1, K_F32}},
    {{"inertiaWorld", "世界惯性", "世界移动带动布料的比例（甩动幅度）", GroupInertia, 0.f, 1.f,
      "%.2f", 1.0f},
     {{rva::kSdInertia, 0x1Cu, 0}, 1, K_F32}},
    {{"inertiaSmoothing", "惯性平滑", "世界移动影响的平滑度", GroupInertia, 0.f, 1.f, "%.2f",
      0.4f},
     {{rva::kSdInertia, 0x20u, 0}, 1, K_F32}},
    {{"inertiaLocal", "局部惯性", "局部惯性影响", GroupInertia, 0.f, 1.f, "%.2f", 0.10f},
     {{rva::kSdInertia, 0x38u, 0}, 1, K_F32}},
    {{"inertiaDepth", "深度惯性", "按深度的惯性差", GroupInertia, 0.f, 1.f, "%.2f", 0.0f},
     {{rva::kSdInertia, 0x50u, 0}, 1, K_F32}},
    {{"inertiaCentrifugal", "离心加速度", "离心力系数", GroupInertia, 0.f, 1.f, "%.2f", 0.0f},
     {{rva::kSdInertia, 0x54u, 0}, 1, K_F32}},

    // ── 风 ──────────────────────────────────────────────────────────────────
    {{"windInfluence", "风影响", "风整体影响率（1.0=100%）", GroupWind, 0.f, 2.f, "%.2f", 0.2f},
     {{rva::kSdWind, 0x10u, 0}, 1, K_F32}},
    {{"windFrequency", "风频率", "摇晃周期（越大越快）", GroupWind, 0.f, 2.f, "%.2f", 1.0f},
     {{rva::kSdWind, 0x14u, 0}, 1, K_F32}},
    {{"windTurbulence", "风湍流", "湍流率", GroupWind, 0.f, 2.f, "%.2f", 1.0f},
     {{rva::kSdWind, 0x18u, 0}, 1, K_F32}},
    {{"windBlend", "风混合", "正弦/噪声混合（0=正弦 1=噪声）", GroupWind, 0.f, 1.f, "%.2f", 0.7f},
     {{rva::kSdWind, 0x1Cu, 0}, 1, K_F32}},
    {{"windSync", "风同步", "按基准线的同步率", GroupWind, 0.f, 1.f, "%.2f", 0.7f},
     {{rva::kSdWind, 0x20u, 0}, 1, K_F32}},
    {{"windDepthWeight", "风深度权重", "深度影响率", GroupWind, 0.f, 1.f, "%.2f", 0.0f},
     {{rva::kSdWind, 0x24u, 0}, 1, K_F32}},
    {{"windMovingWind", "移动风速", "移动时附加的风速（m/s）", GroupWind, 0.f, 10.f, "%.2f",
      0.0f},
     {{rva::kSdWind, 0x28u, 0}, 1, K_F32}},

    // ── 弹簧（只有 BoneSpring 生效）─────────────────────────────────────────
    {{"springUse", "弹簧开关", "只 BoneSpring 生效；BoneCloth 被引擎强制 0", GroupSpring, 0.f,
      1.f, "%.0f", 0.0f},
     {{rva::kSdSpring, rva::kSpringUse, 0}, 1, K_BOOL}},
    {{"springPower", "弹簧强度", "越小晃动越大（只 BoneSpring）", GroupSpring, 0.001f, 0.2f,
      "%.3f", 0.04f},
     {{rva::kSdSpring, rva::kSpringPower, 0}, 1, K_F32}},
    {{"springLimit", "弹簧范围", "粒子可离开原位的最大距离", GroupSpring, 0.f, 1.f, "%.3f",
      0.10f},
     {{rva::kSdSpring, rva::kSpringLimit, 0}, 1, K_F32}},
    {{"springNormalRatio", "弹簧法线比", "法线方向的限制比例", GroupSpring, 0.f, 1.f, "%.2f",
      1.0f},
     {{rva::kSdSpring, rva::kSpringNormalRatio, 0}, 1, K_F32}},
    {{"springNoise", "弹簧噪声", "弹簧附加抖动", GroupSpring, 0.f, 1.f, "%.3f", 0.0f},
     {{rva::kSdSpring, rva::kSpringNoise, 0}, 1, K_F32}},
};

constexpr int kCount = static_cast<int>(sizeof(kEntries) / sizeof(kEntries[0]));
static_assert(kCount == IdCount, "kEntries 与 Id 枚举不同步");

// ── 预设 ───────────────────────────────────────────────────────────────────
struct PresetItem {
    int   id;
    float value;
};

// 0 = 裙摆防穿：收紧结构 + 加厚 + 背挡 + 保住被撞开的位移
const PresetItem kPresetSkirt[] = {
    {IdBlendWeight, 1.0f},
    {IdAnimPoseRatio, 0.10f},
    {IdGravity, 2.0f},
    {IdRadius, 0.045f},
    {IdDamping, 0.10f},
    {IdDistanceStiffness, 0.85f},
    {IdTetherCompression, 0.05f},
    {IdBendingStiffness, 0.70f},
    {IdAngleRestoreUse, 1.0f},
    {IdAngleRestoreStiffness, 0.10f},
    {IdAngleRestoreVelAtten, 0.85f},
    {IdAngleLimitUse, 0.0f},
    {IdColliderMode, 2.0f},
    {IdColliderFriction, 0.45f},
    {IdMotionUseBackstop, 1.0f},
    {IdMotionBackstopRadius, 0.15f},
    {IdMotionBackstopDistance, 0.03f},
    {IdMotionStiffness, 1.0f},
};

// 1 = 发丝轻晃：结构松、回正弱、风大
const PresetItem kPresetHair[] = {
    {IdBlendWeight, 0.85f},
    {IdAnimPoseRatio, 0.15f},
    {IdGravity, 3.0f},
    {IdRadius, 0.03f},
    {IdDamping, 0.15f},
    {IdDistanceStiffness, 0.45f},
    {IdAngleRestoreUse, 1.0f},
    {IdAngleRestoreStiffness, 0.20f},
    {IdAngleRestoreVelAtten, 0.80f},
    {IdColliderMode, 2.0f},
    {IdColliderFriction, 0.30f},
    {IdWindInfluence, 0.30f},
};

struct Preset {
    const char*       name;
    const PresetItem* items;
    int               count;
};

const Preset kPresets[] = {
    {"裙摆防穿", kPresetSkirt, static_cast<int>(sizeof(kPresetSkirt) / sizeof(kPresetSkirt[0]))},
    {"发丝轻晃", kPresetHair, static_cast<int>(sizeof(kPresetHair) / sizeof(kPresetHair[0]))},
};
constexpr int kPresetCount = static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));

// ── 套表（UI 写 / 游戏线程读）──────────────────────────────────────────────
struct FieldSet {
    uint8_t on[kCount];
    float   value[kCount];
};

SRWLOCK  g_setLock  = SRWLOCK_INIT;
// 文件作用域 + 显式初始化：禁止加载期动态初始化。
FieldSet g_sets[kScopeCount];
bool     g_setsReady = false;

// 每次修改 +1，游戏线程据此判断要不要重新对账
std::atomic<uint32_t> g_gen{1};

std::atomic<bool> g_enabled{false};
std::atomic<bool> g_advanced{false};   // 高级设置：逐块布料自定义
std::atomic<int>  g_scope{kScopeGlobal};   // 默认停在"全部"页
std::atomic<bool> g_dirty{false};
std::atomic<bool> g_refresh{false};
std::atomic<bool> g_restoreReq{false};
std::atomic<bool> g_readback{false};
std::atomic<bool> g_idle{false};

void EnsureSets() {
    if (g_setsReady) return;
    AcquireSRWLockExclusive(&g_setLock);
    if (!g_setsReady) {
        for (int s = 0; s < kScopeCount; ++s) {
            for (int i = 0; i < kCount; ++i) {
                g_sets[s].on[i] = 0;
                g_sets[s].value[i] = kEntries[i].info.defValue;
            }
        }
        g_setsReady = true;
    }
    ReleaseSRWLockExclusive(&g_setLock);
}

void Bump() {
    g_gen.fetch_add(1, std::memory_order_release);
    g_dirty.store(true, std::memory_order_release);
    g_idle.store(false, std::memory_order_release);
}

float ClampToUi(int id, float v) {
    const ParamInfo& pi = kEntries[id].info;
    if (!(v == v)) return pi.uiMin;   // NaN 兜底
    if (v < pi.uiMin) return pi.uiMin;
    if (v > pi.uiMax) return pi.uiMax;
    return v;
}

// ── SEH 叶子（不能有对象展开）──────────────────────────────────────────────
using VoidFn = void (*)(void*, void*);
VoidFn g_fnSetParam = nullptr;   // Resolve 里填；下面的叶子要用，先声明

bool LooksLikeObject(const void* p) {
    const uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return v > 0x10000 && (v & 7) == 0;
}

__declspec(noinline) bool WriteF32(void* obj, uintptr_t offset, float value) {
    if (!obj) return false;
    __try {
        *reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(obj) + offset) = value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) bool WriteAbsF32(uintptr_t address, float value) {
    if (!address) return false;
    __try {
        *reinterpret_cast<float*>(address) = value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) bool WriteAbsU8(uintptr_t address, uint8_t value) {
    if (!address) return false;
    __try {
        *reinterpret_cast<uint8_t*>(address) = value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) bool WriteAbsI32(uintptr_t address, int32_t value) {
    if (!address) return false;
    __try {
        *reinterpret_cast<int32_t*>(address) = value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) bool ReadAbsF32(uintptr_t address, float& out) {
    if (!address) return false;
    __try {
        out = *reinterpret_cast<float*>(address);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) bool ReadAbsU8(uintptr_t address, uint8_t& out) {
    if (!address) return false;
    __try {
        out = *reinterpret_cast<uint8_t*>(address);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) bool ReadAbsI32(uintptr_t address, int32_t& out) {
    if (!address) return false;
    __try {
        out = *reinterpret_cast<int32_t*>(address);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) bool SafeSetParameterChange(void* cloth) {
    if (!cloth || !g_fnSetParam) return false;
    __try {
        g_fnSetParam(cloth, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) int32_t ChildCountSafe(void* tf) {
    __try {
        return g_unity.fnGetChildCount(tf, const_cast<void*>(g_unity.mTransformGetChildCount));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

__declspec(noinline) void* GetChildSafe(void* tf, int32_t index) {
    __try {
        return g_unity.fnGetChild(tf, index, const_cast<void*>(g_unity.mTransformGetChild));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// ── 游戏线程私有状态 ───────────────────────────────────────────────────────
struct Item {
    void*   cloth = nullptr;
    int32_t part = 0;   // EMagicClothType {Cloth=0,Hair=1,Tail=2,Breast=3}

    float   orig[kCount]  = {};   // serializeData 那份
    float   origA[kCount] = {};   // property（只有 K_*_PS 用）
    float   origB[kCount] = {};   // cached
    uint8_t captured[kCount] = {};
    uint8_t applied[kCount]  = {};

    void Reset() {
        cloth = nullptr;
        part = 0;
        std::memset(orig, 0, sizeof(orig));
        std::memset(origA, 0, sizeof(origA));
        std::memset(origB, 0, sizeof(origB));
        std::memset(captured, 0, sizeof(captured));
        std::memset(applied, 0, sizeof(applied));
    }
};

std::vector<Item> g_items;      // 只在游戏线程动
void*    g_root = nullptr;
uint32_t g_scanCooldown = 0;    // 丢目标时的重扫节流（帧）
uint32_t g_lastGen = 0;         // 上次对账用的 gen
bool     g_resolved = false;
bool     g_attached = false;
bool     g_paramHooked = false;
void*    g_kMagicaCloth = nullptr;

// ── 快照（UI 读）──────────────────────────────────────────────────────────
float g_live[kPartCount][kCount] = {};
bool  g_liveValid[kPartCount] = {};
bool  g_liveAny = false;

// 布料清单（游戏线程扫描时填，Publish 抄进 UI 快照）
ClothInfo g_names[kMaxItems] = {};
int       g_nameCount = 0;
bool      g_namesDirty = false;

SRWLOCK g_lock = SRWLOCK_INIT;
State   g_state{};
ClothInfo g_clothInfo[kMaxItems] = {};
int       g_clothCount = 0;

// ── 一次性解析：类 + SetParameterChange ────────────────────────────────────
bool Resolve() {
    if (g_resolved) return g_kMagicaCloth != nullptr;
    g_resolved = true;
    if (!il2::Ready()) return false;

    g_kMagicaCloth = il2::FindClass("MagicaCloth2", "MagicaCloth");
    if (!g_kMagicaCloth) g_kMagicaCloth = il2::FindClass("", "MagicaCloth");

    const uintptr_t addr = il2::At(rva::kClothSetParameterChange);
    if (addr && il2::VerifyOne("MagicaCloth.SetParameterChange", rva::kClothSetParameterChange,
                               rva::kSetParamChangeHead, sizeof(rva::kSetParamChangeHead))) {
        g_fnSetParam = reinterpret_cast<VoidFn>(addr);
        g_paramHooked = true;
    }

    APMMD_LOG("[cloth] params resolved: class=%p SetParameterChange=%p fields=%d", g_kMagicaCloth,
              reinterpret_cast<void*>(g_fnSetParam), kCount);
    return g_kMagicaCloth != nullptr;
}

// ── 遍历角色层级找 MagicaCloth ─────────────────────────────────────────────
int CollectCloths(void* rootTransform, std::vector<void*>& out, int maxCount) {
    out.clear();
    if (!rootTransform || !g_kMagicaCloth || !g_unity.ready || !g_unity.fnGetChildCount ||
        !g_unity.fnGetChild || !g_unity.mTransformGetChildCount) {
        return 0;
    }

    std::vector<void*> stack;
    stack.push_back(rootTransform);

    size_t guard = 0;
    while (!stack.empty() && guard < 16384) {
        ++guard;
        void* tf = stack.back();
        stack.pop_back();
        if (!tf) continue;

        void* cloth = GetComponentOn(tf, g_kMagicaCloth);
        if (cloth && static_cast<int>(out.size()) < maxCount) out.push_back(cloth);

        int32_t n = ChildCountSafe(tf);
        if (n < 0) n = 0;
        if (n > 256) n = 256;
        for (int32_t i = 0; i < n; ++i) {
            void* child = GetChildSafe(tf, i);
            if (child) stack.push_back(child);
        }
    }
    return static_cast<int>(out.size());
}

// ── 字段地址解析：path[0..depth-1] 解引用，path[depth] 落到最终字段 ────────
uintptr_t ResolveField(void* sd, const Slot& slot) {
    if (!sd) return 0;
    uintptr_t addr = reinterpret_cast<uintptr_t>(sd);
    for (int i = 0; i < slot.depth; ++i) {
        void* next = il2::ReadPtr(addr + slot.path[i]);
        if (!LooksLikeObject(next)) return 0;
        addr = reinterpret_cast<uintptr_t>(next);
    }
    return addr + slot.path[slot.depth];
}

// 读一个字段的当前值（bool/enum 折成 float）
bool ReadField(const Slot& slot, uintptr_t addr, float& out) {
    out = 0.f;
    switch (slot.kind) {
        case K_BOOL: {
            uint8_t b = 0;
            if (!ReadAbsU8(addr, b)) return false;
            out = b ? 1.f : 0.f;
            return true;
        }
        case K_INT: {
            int32_t i = 0;
            if (!ReadAbsI32(addr, i)) return false;
            out = static_cast<float>(i);
            return true;
        }
        default:
            return ReadAbsF32(addr, out);
    }
}

void RestoreAll();

} // namespace

// ══════════════════════════════════════════════════════════════════════════
//  参数表访问
// ══════════════════════════════════════════════════════════════════════════
int ParamCount() { return kCount; }

const ParamInfo& ParamAt(int id) {
    if (id < 0 || id >= kCount) id = 0;
    return kEntries[id].info;
}

int PresetCount() { return kPresetCount; }

const char* PresetName(int preset) {
    if (preset < 0 || preset >= kPresetCount) return "";
    return kPresets[preset].name;
}

float GetValue(int scope, int id) {
    EnsureSets();
    if (scope < 0 || scope >= kScopeCount || id < 0 || id >= kCount) return 0.f;
    AcquireSRWLockShared(&g_setLock);
    const float v = g_sets[scope].value[id];
    ReleaseSRWLockShared(&g_setLock);
    return v;
}

void SetValue(int scope, int id, float value) {
    EnsureSets();
    if (scope < 0 || scope >= kScopeCount || id < 0 || id >= kCount) return;
    value = ClampToUi(id, value);
    AcquireSRWLockExclusive(&g_setLock);
    g_sets[scope].value[id] = value;
    g_sets[scope].on[id] = 1;
    ReleaseSRWLockExclusive(&g_setLock);
    Bump();
}

bool GetFieldEnabled(int scope, int id) {
    EnsureSets();
    if (scope < 0 || scope >= kScopeCount || id < 0 || id >= kCount) return false;
    AcquireSRWLockShared(&g_setLock);
    const bool on = g_sets[scope].on[id] != 0;
    ReleaseSRWLockShared(&g_setLock);
    return on;
}

void SetFieldEnabled(int scope, int id, bool on) {
    EnsureSets();
    if (scope < 0 || scope >= kScopeCount || id < 0 || id >= kCount) return;
    AcquireSRWLockExclusive(&g_setLock);
    g_sets[scope].on[id] = on ? 1 : 0;
    ReleaseSRWLockExclusive(&g_setLock);
    Bump();
}

void SetAllFieldsEnabled(int scope, bool on) {
    EnsureSets();
    if (scope < 0 || scope >= kScopeCount) return;
    AcquireSRWLockExclusive(&g_setLock);
    for (int i = 0; i < kCount; ++i) g_sets[scope].on[i] = on ? 1 : 0;
    ReleaseSRWLockExclusive(&g_setLock);
    Bump();
}

void ApplyPreset(int scope, int preset) {
    EnsureSets();
    if (scope < 0 || scope >= kScopeCount) return;

    AcquireSRWLockExclusive(&g_setLock);
    for (int i = 0; i < kCount; ++i) g_sets[scope].on[i] = 0;
    if (preset >= 0 && preset < kPresetCount) {
        const Preset& p = kPresets[preset];
        for (int i = 0; i < p.count; ++i) {
            const int id = p.items[i].id;
            if (id < 0 || id >= kCount) continue;
            g_sets[scope].on[id] = 1;
            g_sets[scope].value[id] = ClampToUi(id, p.items[i].value);
        }
    }
    ReleaseSRWLockExclusive(&g_setLock);
    Bump();
}

float GetLive(int part, int id) {
    if (part < 0 || part >= kPartCount || id < 0 || id >= kCount) return 0.f;
    AcquireSRWLockShared(&g_lock);
    const float v = g_live[part][id];
    ReleaseSRWLockShared(&g_lock);
    return v;
}

void RequestReadback() {
    g_readback.store(true, std::memory_order_release);
    g_idle.store(false, std::memory_order_release);
}

void FillFromLive(int scope, bool enableAfterFill) {
    EnsureSets();
    if (scope < 0 || scope >= kScopeCount) return;

    // 快照先拷出来（g_lock），再去改套表（g_setLock），两把锁不嵌套
    float live[kPartCount][kCount];
    bool  valid[kPartCount] = {false, false, false, false};
    {
        AcquireSRWLockShared(&g_lock);
        std::memcpy(live, g_live, sizeof(live));
        for (int p = 0; p < kPartCount; ++p) valid[p] = g_liveValid[p];
        ReleaseSRWLockShared(&g_lock);
    }

    // 部位页取自己那一份；逐块页按该块布的部位取；"全部"页取第一个读到的部位
    int srcPart = -1;
    if (scope >= kScopeItemBase) {
        const int idx = scope - kScopeItemBase;
        AcquireSRWLockShared(&g_lock);
        const int part = (idx >= 0 && idx < g_clothCount) ? g_clothInfo[idx].part : -1;
        ReleaseSRWLockShared(&g_lock);
        if (part >= 0 && part < kPartCount && valid[part]) srcPart = part;
    } else if (scope < kPartCount && valid[scope]) {
        srcPart = scope;
    }
    if (srcPart < 0) {
        for (int p = 0; p < kPartCount; ++p) {
            if (valid[p]) {
                srcPart = p;
                break;
            }
        }
    }
    if (srcPart < 0) return;

    AcquireSRWLockExclusive(&g_setLock);
    for (int i = 0; i < kCount; ++i) {
        g_sets[scope].value[i] = live[srcPart][i];
        if (enableAfterFill) g_sets[scope].on[i] = 1;
    }
    ReleaseSRWLockExclusive(&g_setLock);
    Bump();
}

void SetEnabled(bool enable) {
    g_enabled.store(enable, std::memory_order_release);
    if (enable) {
        g_refresh.store(true, std::memory_order_release);
    } else {
        g_restoreReq.store(true, std::memory_order_release);
    }
    g_dirty.store(true, std::memory_order_release);
    g_idle.store(false, std::memory_order_release);
}

void SetScope(int scope) {
    if (scope < 0) scope = 0;
    if (scope >= kScopeCount) scope = kScopeGlobal;
    g_scope.store(scope, std::memory_order_release);
    g_idle.store(false, std::memory_order_release);
}

// ── 高级设置（逐块布料）───────────────────────────────────────────────────
bool GetAdvanced() { return g_advanced.load(std::memory_order_acquire); }

void SetAdvanced(bool on) {
    g_advanced.store(on, std::memory_order_release);
    // 进/出高级模式时把当前页挪到合法区间，免得 UI 指着一个不存在的页
    const int scope = g_scope.load(std::memory_order_relaxed);
    if (on) {
        if (scope < kScopeItemBase) g_scope.store(kScopeItemBase, std::memory_order_release);
    } else if (scope >= kScopeItemBase) {
        g_scope.store(0, std::memory_order_release);   // 回到"衣裙"页
    }
    Bump();
}

int ClothCount() {
    AcquireSRWLockShared(&g_lock);
    const int n = g_clothCount;
    ReleaseSRWLockShared(&g_lock);
    return n;
}

bool GetClothInfo(int index, ClothInfo& out) {
    if (index < 0 || index >= kMaxItems) return false;
    AcquireSRWLockShared(&g_lock);
    const bool ok = index < g_clothCount;
    if (ok) out = g_clothInfo[index];
    ReleaseSRWLockShared(&g_lock);
    return ok;
}

void RequestRefresh() {
    g_refresh.store(true, std::memory_order_release);
    g_dirty.store(true, std::memory_order_release);
    g_idle.store(false, std::memory_order_release);
}

void RestoreNow() {
    g_restoreReq.store(true, std::memory_order_release);
    g_idle.store(false, std::memory_order_release);
}

State Get() {
    AcquireSRWLockShared(&g_lock);
    State s = g_state;
    ReleaseSRWLockShared(&g_lock);
    if (!s.note) s.note = "";
    return s;
}

// ══════════════════════════════════════════════════════════════════════════
//  游戏线程：捕获 / 写入 / 恢复 / 对账
// ══════════════════════════════════════════════════════════════════════════
namespace {

bool ScanTarget() {
    if (!g_items.empty()) RestoreAll();
    for (auto& it : g_items) it.Reset();
    g_items.clear();
    g_root = nullptr;

    std::vector<EntityRef> entities;
    CollectEntities(entities, 400);
    const int pick = PickPlayerEntity(entities);
    if (pick < 0) return false;

    g_root = entities[static_cast<size_t>(pick)].transform;
    if (!g_root) return false;

    std::vector<void*> cloths;
    const int count = CollectCloths(g_root, cloths, 32);
    for (int i = 0; i < count; ++i) {
        Item item;
        item.cloth = cloths[static_cast<size_t>(i)];
        item.part = il2::ReadI32(reinterpret_cast<uintptr_t>(item.cloth) + rva::kClothMagicType);
        if (item.part < 0 || item.part >= kPartCount) item.part = 0;
        g_items.push_back(std::move(item));
    }

    // 布料清单（高级设置逐块选目标用）：名字在这里取一次，别放到每帧的 Publish 里
    g_nameCount = 0;
    for (auto& item : g_items) {
        if (g_nameCount >= kMaxItems) break;
        ClothInfo& rec = g_names[g_nameCount];
        std::memset(rec.name, 0, sizeof(rec.name));
        const std::string n = NameOf(item.cloth);
        if (!n.empty()) {
            std::strncpy(rec.name, n.c_str(), sizeof(rec.name) - 1);
        } else {
            std::strncpy(rec.name, "(无名布料)", sizeof(rec.name) - 1);
        }
        rec.part = item.part;
        ++g_nameCount;
    }
    g_namesDirty = true;

    return !g_items.empty();
}

void CaptureField(Item& it, int id, uintptr_t addr) {
    const Slot& slot = kEntries[id].slot;
    if (!ReadField(slot, addr, it.orig[id])) {
        it.captured[id] = 0;
        return;
    }
    if (slot.kind == K_CURVE) {
        // 写值会把 useCurve 关掉，原值必须一起记下来，否则恢复时曲线就永久丢了
        uint8_t use = 0;
        it.origB[id] = ReadAbsU8(addr + (rva::kCurveUse - rva::kCurveValue), use)
                           ? static_cast<float>(use)
                           : 0.0f;
    } else if (slot.kind == K_BLEND_PS) {
        it.origA[id] = il2::ReadF32(reinterpret_cast<uintptr_t>(it.cloth) + rva::kClothBlendProp);
        it.origB[id] = il2::ReadF32(reinterpret_cast<uintptr_t>(it.cloth) + rva::kClothBlendPropCur);
    } else if (slot.kind == K_POSE_PS) {
        it.origA[id] = il2::ReadF32(reinterpret_cast<uintptr_t>(it.cloth) + rva::kClothAnimPoseProp);
        it.origB[id] =
            il2::ReadF32(reinterpret_cast<uintptr_t>(it.cloth) + rva::kClothAnimPosePropCur);
    }
    it.captured[id] = 1;
}

bool WriteField(Item& it, int id, uintptr_t addr, float value) {
    const Slot& slot = kEntries[id].slot;
    switch (slot.kind) {
        case K_BOOL:
            return WriteAbsU8(addr, value >= 0.5f ? 1 : 0);
        case K_INT:
            return WriteAbsI32(addr, static_cast<int32_t>(value + (value < 0.f ? -0.5f : 0.5f)));
        case K_CURVE:
            // 先把曲线关掉，否则 value 会被 AnimationCurve 覆盖
            if (!WriteAbsU8(addr + (rva::kCurveUse - rva::kCurveValue), 0)) return false;
            return WriteAbsF32(addr, value);
        case K_BLEND_PS:
            return WriteAbsF32(addr, value) &&
                   WriteF32(it.cloth, rva::kClothBlendProp, value) &&
                   WriteF32(it.cloth, rva::kClothBlendPropCur, value);
        case K_POSE_PS:
            return WriteAbsF32(addr, value) &&
                   WriteF32(it.cloth, rva::kClothAnimPoseProp, value) &&
                   WriteF32(it.cloth, rva::kClothAnimPosePropCur, value);
        case K_F32:
        default:
            return WriteAbsF32(addr, value);
    }
}

void RestoreField(Item& it, int id, uintptr_t addr) {
    const Slot& slot = kEntries[id].slot;
    switch (slot.kind) {
        case K_BOOL:
            WriteAbsU8(addr, it.orig[id] >= 0.5f ? 1 : 0);
            break;
        case K_INT:
            WriteAbsI32(addr, static_cast<int32_t>(it.orig[id] + 0.5f));
            break;
        case K_CURVE:
            WriteAbsF32(addr, it.orig[id]);
            WriteAbsU8(addr + (rva::kCurveUse - rva::kCurveValue),
                       it.origB[id] >= 0.5f ? 1 : 0);
            break;
        case K_BLEND_PS:
            WriteAbsF32(addr, it.orig[id]);
            WriteF32(it.cloth, rva::kClothBlendProp, it.origA[id]);
            WriteF32(it.cloth, rva::kClothBlendPropCur, it.origB[id]);
            break;
        case K_POSE_PS:
            WriteAbsF32(addr, it.orig[id]);
            WriteF32(it.cloth, rva::kClothAnimPoseProp, it.origA[id]);
            WriteF32(it.cloth, rva::kClothAnimPosePropCur, it.origB[id]);
            break;
        case K_F32:
        default:
            WriteAbsF32(addr, it.orig[id]);
            break;
    }
}

// 对账：把"想要的套表值"和"已经写下去的值"对齐。只在 gen 变化 / 重扫时调。
// 优先级（后者覆盖前者）：全部页 → 部位页 → 高级设置里该块布自己的页。
void Reconcile() {
    FieldSet snap[kScopeCount];
    AcquireSRWLockShared(&g_setLock);
    std::memcpy(snap, g_sets, sizeof(snap));
    ReleaseSRWLockShared(&g_setLock);

    const bool advanced = g_advanced.load(std::memory_order_relaxed);
    const FieldSet& globSet = snap[kScopeGlobal];

    int itemIndex = 0;
    for (auto& it : g_items) {
        const int myIndex = itemIndex++;
        if (!it.cloth || !il2::IsAlive(it.cloth)) continue;

        void* sd = il2::ReadPtr(reinterpret_cast<uintptr_t>(it.cloth) + rva::kClothSerializeData);
        if (!sd) continue;

        const int part = (it.part >= 0 && it.part < kPartCount) ? it.part : 0;
        const FieldSet& partSet = snap[part];
        // 逐块页只在"高级设置"打开时参与写入（关掉=回到按部位，值仍保留）
        const FieldSet* itemSet =
            (advanced && myIndex < kMaxItems) ? &snap[kScopeItemBase + myIndex] : nullptr;

        bool touched = false;
        for (int id = 0; id < kCount; ++id) {
            bool want = false;
            float value = 0.f;
            if (globSet.on[id]) {
                want = true;
                value = globSet.value[id];
            }
            if (partSet.on[id]) {
                want = true;
                value = partSet.value[id];
            }
            if (itemSet && itemSet->on[id]) {
                want = true;
                value = itemSet->value[id];
            }

            if (want) {
                const uintptr_t addr = ResolveField(sd, kEntries[id].slot);
                if (!addr) continue;
                // 读不到原始值就不许写：否则恢复时会把 0 写回去
                if (!it.captured[id]) CaptureField(it, id, addr);
                if (!it.captured[id]) continue;
                if (!WriteField(it, id, addr, value)) continue;
                it.applied[id] = 1;
                touched = true;
            } else if (it.applied[id]) {
                const uintptr_t addr = ResolveField(sd, kEntries[id].slot);
                if (addr) RestoreField(it, id, addr);
                it.applied[id] = 0;
                touched = true;
            }
        }
        if (touched) SafeSetParameterChange(it.cloth);
    }
}

void RestoreAll() {
    for (auto& it : g_items) {
        if (!it.cloth || !il2::IsAlive(it.cloth)) continue;
        void* sd = il2::ReadPtr(reinterpret_cast<uintptr_t>(it.cloth) + rva::kClothSerializeData);
        bool touched = false;
        for (int id = 0; id < kCount; ++id) {
            if (!it.applied[id]) continue;
            it.applied[id] = 0;
            touched = true;
            if (!sd) continue;
            const uintptr_t addr = ResolveField(sd, kEntries[id].slot);
            if (addr) RestoreField(it, id, addr);
        }
        if (touched) SafeSetParameterChange(it.cloth);
    }
}

// 读一次"游戏里的当前值"（每个部位取第一块布）
void ReadbackLive() {
    float live[kPartCount][kCount];
    bool  valid[kPartCount] = {false, false, false, false};
    bool  any = false;

    std::memset(live, 0, sizeof(live));

    for (auto& it : g_items) {
        if (!it.cloth || !il2::IsAlive(it.cloth)) continue;
        const int part = it.part;
        if (part < 0 || part >= kPartCount || valid[part]) continue;
        void* sd = il2::ReadPtr(reinterpret_cast<uintptr_t>(it.cloth) + rva::kClothSerializeData);
        if (!sd) continue;

        for (int id = 0; id < kCount; ++id) {
            const uintptr_t addr = ResolveField(sd, kEntries[id].slot);
            float v = 0.f;
            if (addr && ReadField(kEntries[id].slot, addr, v)) live[part][id] = v;
        }
        valid[part] = true;
        any = true;
    }

    AcquireSRWLockExclusive(&g_lock);
    std::memcpy(g_live, live, sizeof(g_live));
    for (int p = 0; p < kPartCount; ++p) g_liveValid[p] = valid[p];
    g_liveAny = any;
    ReleaseSRWLockExclusive(&g_lock);
}

void Publish() {
    State s{};
    s.enabled = g_enabled.load(std::memory_order_relaxed);
    s.advanced = g_advanced.load(std::memory_order_relaxed);
    s.scope = g_scope.load(std::memory_order_relaxed);
    s.found = static_cast<int>(g_items.size());
    s.paramChangeHooked = g_paramHooked;

    int matched = 0;
    int appliedItems = 0;
    int index = 0;
    for (const auto& it : g_items) {
        const int part = (it.part >= 0 && it.part < kPartCount) ? it.part : 0;
        if (s.scope >= kScopeItemBase) {
            // 逐块页：只有那一块算"本页"
            if (index == s.scope - kScopeItemBase) ++matched;
        } else if (s.scope == kScopeGlobal || s.scope == part) {
            ++matched;
        }
        ++index;
        for (int id = 0; id < kCount; ++id) {
            if (it.applied[id]) {
                ++appliedItems;
                break;
            }
        }
    }
    s.matched = matched;
    s.applied = appliedItems;

    int active = 0;
    if (s.scope >= 0 && s.scope < kScopeCount) {
        AcquireSRWLockShared(&g_setLock);
        for (int i = 0; i < kCount; ++i) {
            if (g_sets[s.scope].on[i]) ++active;
        }
        ReleaseSRWLockShared(&g_setLock);
    }
    s.activeFields = active;

    AcquireSRWLockExclusive(&g_lock);
    s.liveValid = g_liveAny;
    g_state = s;
    if (g_namesDirty) {
        std::memcpy(g_clothInfo, g_names, sizeof(g_clothInfo));
        g_clothCount = g_nameCount;
        g_namesDirty = false;
    }
    ReleaseSRWLockExclusive(&g_lock);

    if (!s.enabled) s.note = "未接管（布料保持游戏原始参数）";
    else if (s.found == 0) s.note = "没扫到 MagicaCloth：先绑定角色再开";
    else if (s.matched == 0) s.note = "这一页没有布料（换个部位页）";
    else if (s.activeFields == 0) s.note = "这一页没有启用任何参数";
    else if (!s.paramChangeHooked) s.note = "已写入，但 SetParameterChange 校验失败，可能不生效";
    else s.note = "已接管，改动即时生效";
}

} // namespace

void Tick(bool) {
    // 空闲快路径：没有待办就只花一次原子读
    if (g_idle.load(std::memory_order_acquire) && !g_restoreReq.load(std::memory_order_relaxed) &&
        !g_readback.load(std::memory_order_relaxed)) {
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

    if (g_restoreReq.exchange(false, std::memory_order_acq_rel)) {
        RestoreAll();
        Publish();
    }

    if (!g_enabled.load(std::memory_order_relaxed)) {
        g_dirty.store(false, std::memory_order_relaxed);
        Publish();
        g_idle.store(true, std::memory_order_release);
        return;
    }

    bool rescanned = false;
    const bool wantRefresh = g_refresh.exchange(false, std::memory_order_acq_rel);
    // 目标丢了也别每帧扫：实体表 400 条 + 角色层级 278 个 Transform，一次几毫秒。
    const bool lost = g_items.empty() || !g_root || !il2::IsAlive(g_root);
    if (wantRefresh || (lost && g_scanCooldown == 0)) {
        rescanned = ScanTarget();
        g_scanCooldown = 90;   // 约 1.5 秒重试一次
        APMMD_LOG("[cloth] params scan: root=%p cloths=%zu", g_root, g_items.size());
        g_readback.store(true, std::memory_order_release);
    }
    if (g_scanCooldown > 0) --g_scanCooldown;

    if (g_readback.exchange(false, std::memory_order_acq_rel)) ReadbackLive();

    const bool dirty = g_dirty.exchange(false, std::memory_order_acq_rel);
    const uint32_t gen = g_gen.load(std::memory_order_acquire);
    if (dirty || rescanned || gen != g_lastGen) {
        g_lastGen = gen;
        Reconcile();
    }

    Publish();
    g_idle.store(true, std::memory_order_release);
}

} // namespace clothparams
} // namespace game
