#include "cloth_probe.h"

#include "entity.h"
#include "unity.h"

#include "../core/log.h"
#include "../il2cpp/api.h"
#include "../il2cpp/obj.h"
#include "../il2cpp/offsets.h"
#include "../il2cpp/verify.h"
#include "../playback/player.h"

#include <nlohmann/json.hpp>

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <exception>
#include <fstream>
#include <string>
#include <vector>

namespace game {
namespace clothprobe {

namespace {

using json = nlohmann::json;

// ── 全局状态（常量初始化，符合手动映射约束）────────────────────────────────
std::atomic<bool> g_requested{false};
std::atomic<bool> g_mmdApplying{false};

// 上一帧 MMD 写入前后的物理骨姿态（Q3 时序观测）
SRWLOCK g_obsLock = SRWLOCK_INIT;
bool  g_obsValid = false;
char g_obsBoneNames[3][64] = {};          // 观测的三根"物理链"骨名
float g_obsBefore[3][4] = {};             // MMD 写入前的 localRotation
float g_obsAfter[3][4] = {};              // MMD 写入后（本帧 RunAfterLateUpdate 尾）的 localRotation
int   g_obsChanged[3] = {0, 0, 0};        // 探针自跑以来"写入后被第三方改写"的帧计数

// 骨架引用（导出请求被处理的那一刻从 playback 快照，同线程无竞争）
const void* const* g_skTransforms = nullptr;
size_t       g_skCount = 0;
const int*   g_rigidHold = nullptr;
size_t       g_rigidHoldCount = 0;

SRWLOCK g_statusLock = SRWLOCK_INIT;
char    g_status[512] = "未导出";
// Status() 无锁读：UI 渲染线程读它，游戏线程只在导出瞬间写。
// 撕裂最多表现为一句话显示不完整，无崩溃风险，可接受。
const char* g_statusUnsafe = g_status;
wchar_t g_outPath[MAX_PATH] = {0};
char    g_outPathUtf8[MAX_PATH * 3] = {};

// 解析缓存（只装常量，文件作用域指针）
void* g_kMagicaCloth = nullptr;           // MagicaCloth2.MagicaCloth
void* g_kColliderComponent = nullptr;     // MagicaCloth2.ColliderComponent（抽象基类）
void* g_kCapsuleCollider = nullptr;       // MagicaCloth2.MagicaCapsuleCollider
void* g_kSphereCollider = nullptr;        // MagicaCloth2.MagicaSphereCollider
void* g_kPlaneCollider = nullptr;         // MagicaCloth2.MagicaPlaneCollider
const void* g_mIsValid = nullptr;         // MagicaCloth::IsValid
const void* g_mGetUsedTransform = nullptr;// MagicaCloth::GetUsedTransform()
const void* g_mGetProcess = nullptr;      // MagicaCloth::get_Process()
bool g_resolved = false;

// 原生直调（快路径）
using BoolFn    = bool (*)(void*, void*);
using ObjectFn  = void* (*)(void*, void*);
using IntFn     = int32_t (*)(void*);   // 静态无参方法（第二个槽是 MethodInfo*，但 ABI 只传 rcx）
BoolFn   g_fnIsValid = nullptr;
ObjectFn g_fnGetProcess = nullptr;
IntFn    g_fnGetUpdateLocation = nullptr;

// 全局配置快照（导出时填充，UI 也可读）
SRWLOCK g_cfgLock = SRWLOCK_INIT;
int  g_updateLocation = -1;   // -1 未知 / 0 AfterLateUpdate / 1 BeforeLateUpdate
bool g_magicaPlaying = false;

void SetStatus(const char* text) {
    AcquireSRWLockExclusive(&g_statusLock);
    strncpy_s(g_status, sizeof(g_status), text ? text : "", _TRUNCATE);
    ReleaseSRWLockExclusive(&g_statusLock);
}

// ── 类/方法解析（一次性）────────────────────────────────────────────────────
bool ResolveMagica() {
    if (g_resolved) return g_kMagicaCloth != nullptr;
    g_resolved = true;

    g_kMagicaCloth = il2::FindClass("MagicaCloth2", "MagicaCloth");
    if (!g_kMagicaCloth) {
        // 也可能在无命名空间的 v1 里
        g_kMagicaCloth = il2::FindClass("", "MagicaCloth");
    }
    if (!g_kMagicaCloth) {
        SetStatus("失败：找不到 MagicaCloth 类（MagicaClothV2 没加载？）");
        APMMD_LOG("[cloth] MagicaCloth class not found");
        return false;
    }
    g_kColliderComponent = il2::FindClass("MagicaCloth2", "ColliderComponent");
    // 三个具体子类：基类 GetComponent 命中不了时兜底（抽象类 + 版本改名都可能失手）
    g_kCapsuleCollider = il2::FindClass("MagicaCloth2", "MagicaCapsuleCollider");
    g_kSphereCollider  = il2::FindClass("MagicaCloth2", "MagicaSphereCollider");
    g_kPlaneCollider   = il2::FindClass("MagicaCloth2", "MagicaPlaneCollider");

    g_mIsValid          = il2::FindMethod(g_kMagicaCloth, "IsValid", 0);
    g_mGetUsedTransform = il2::FindMethod(g_kMagicaCloth, "GetUsedTransform", 0);
    g_mGetProcess       = il2::FindMethod(g_kMagicaCloth, "get_Process", 0);

    // 原生直调 + 序言校验（序言字节直接取自 kProbes 表条目）
    if (il2::VerifyOne("MagicaCloth.IsValid", rva::kMagicaClothIsValid,
                       rva::kProbes[rva::kMagicaProbeIsValidIdx].head,
                       sizeof(rva::kProbes[rva::kMagicaProbeIsValidIdx].head))) {
        g_fnIsValid = reinterpret_cast<BoolFn>(il2::At(rva::kMagicaClothIsValid));
    }
    if (il2::VerifyOne("MagicaCloth.get_Process", rva::kMagicaClothGetProcess,
                       rva::kProbes[rva::kMagicaProbeGetProcessIdx].head,
                       sizeof(rva::kProbes[rva::kMagicaProbeGetProcessIdx].head))) {
        g_fnGetProcess = reinterpret_cast<ObjectFn>(il2::At(rva::kMagicaClothGetProcess));
    }
    // MagicaManager.GetUpdateLocation（静态方法，返回 UpdateLocation 枚举 int）
    if (il2::VerifyOne("MagicaManager.GetUpdateLocation", rva::kMagicaGetUpdateLocation,
                       rva::kProbes[rva::kMagicaProbeGetUpdateLocIdx].head,
                       sizeof(rva::kProbes[rva::kMagicaProbeGetUpdateLocIdx].head))) {
        g_fnGetUpdateLocation = reinterpret_cast<IntFn>(il2::At(rva::kMagicaGetUpdateLocation));
    }

    APMMD_LOG("[cloth] resolved: class=%p colliderComp=%p mi(valid=%p used=%p proc=%p) native(valid=%p proc=%p)",
              g_kMagicaCloth, g_kColliderComponent, g_mIsValid, g_mGetUsedTransform,
              g_mGetProcess, g_fnIsValid, g_fnGetProcess);
    return true;
}

// SEH 包裹的原生/托管调用（叶子函数，noinline）
__declspec(noinline) bool SafeIsValid(void* cloth) {
    if (g_fnIsValid) {
        __try {
            return g_fnIsValid(cloth, nullptr);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }
    // 降级 runtime_invoke
    if (!g_mIsValid || !il2::IsAlive(cloth)) return false;
    void* exc = nullptr;
    void* args[1] = {};
    void* ret = il2::g_api.runtime_invoke(g_mIsValid, cloth, args, &exc);
    if (exc) return false;
    return ret != nullptr && *static_cast<uint8_t*>(ret) != 0;
}

__declspec(noinline) void* SafeGetProcess(void* cloth) {
    if (g_fnGetProcess) {
        __try {
            return g_fnGetProcess(cloth, nullptr);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return nullptr;
        }
    }
    if (!g_mGetProcess || !il2::IsAlive(cloth)) return nullptr;
    void* exc = nullptr;
    void* args[1] = {};
    return il2::g_api.runtime_invoke(g_mGetProcess, cloth, args, &exc);
}

// ── 遍历角色层级找 MagicaCloth 组件 ─────────────────────────────────────────
// 不用 GetComponentsInChildren(Type)：探针启动时 g_unity 尚未保证解析过
// GameObject.GetComponentsInChildren，且 transform 栈遍历这里已有现成实现。
// __try 需要拆进 noinline 叶子（vector 有对象展开）。
__declspec(noinline) int32_t ChildCountSafe(void* tf) {
    __try {
        return g_unity.fnGetChildCount(tf, const_cast<void*>(g_unity.mTransformGetChildCount));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

__declspec(noinline) void* GetChildSafe(void* tf, int32_t i) {
    __try {
        return g_unity.fnGetChild(tf, i, const_cast<void*>(g_unity.mTransformGetChild));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

int CollectMagicaCloths(void* rootTransform, std::vector<void*>& out, int maxCount) {
    out.clear();
    if (!rootTransform || !g_unity.ready || !g_unity.fnGetChildCount || !g_unity.fnGetChild ||
        !g_unity.mTransformGetChildCount) {
        return 0;
    }

    // 显式栈，不递归
    std::vector<void*> stack;
    stack.push_back(rootTransform);

    size_t guard = 0;
    while (!stack.empty() && guard < 8192) {
        ++guard;
        void* tf = stack.back();
        stack.pop_back();
        if (!tf) continue;

        if (g_kMagicaCloth) {
            void* comp = GetComponentOn(tf, g_kMagicaCloth);
            if (comp && static_cast<int>(out.size()) < maxCount) out.push_back(comp);
        }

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

// Behaviour.get_enabled 的 SEH 叶子（签名在调用点局部展开，用函数指针+void*）
using GetBoolFn = bool (*)(void*, void*);

__declspec(noinline) bool GetEnabledSafe(GetBoolFn fn, void* obj) {
    if (!fn || !obj) return false;
    __try {
        return fn(obj, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ── v3 通用小工具 ───────────────────────────────────────────────────────────
// 注意：ClothSerializeData / SerializeData / ClothProcess 都是**普通托管类**，
// 不是 UnityEngine.Object —— 它们的 +0x10 不是 m_CachedPtr，绝对不能用 IsAlive()
// 判活（ClothSerializeData 的 +0x10 是 clothType 枚举，MeshCloth 时恰好是 0，
// 会被误判成"已销毁"）。这里只做地址合法性粗筛。
bool LooksLikeObject(const void* p) {
    const uintptr_t v = reinterpret_cast<uintptr_t>(p);
    return v > 0x10000 && (v & 7) == 0;
}

std::string ClassNameOf(void* obj) {
    if (!obj || !il2::g_api.object_get_class || !il2::g_api.class_get_name) return std::string();
    void* k = il2::g_api.object_get_class(obj);
    if (!k) return std::string();
    const char* n = il2::g_api.class_get_name(k);
    return n ? std::string(n) : std::string();
}

const char* ModeName(int32_t m) {
    switch (m) {
        case 0: return "None";
        case 1: return "Point";
        case 2: return "Edge";
        default: return "?";
    }
}

const char* DirectionName(int32_t d) {
    switch (d) {
        case 0: return "X";
        case 1: return "Y";
        case 2: return "Z";
        case 3: return "-X";
        case 4: return "-Y";
        case 5: return "-Z";
        default: return "?";
    }
}

int32_t ListCount(void* list) {
    return LooksLikeObject(list)
               ? il2::ReadI32(reinterpret_cast<uintptr_t>(list) + rva::kListSizeOffset)
               : -1;
}

// SerializeData：mode / friction / colliderList / collisionBones
// （colliderCollisionConstraint 与 selfCollisionConstraint 同型，只是语义不同）
json DumpConstraint(void* sd, uintptr_t offset, const char* modeNote) {
    json o;
    void* cons = il2::ReadPtr(reinterpret_cast<uintptr_t>(sd) + offset);
    const bool present = LooksLikeObject(cons);
    o["present"] = present;
    if (!present) return o;

    const uintptr_t p = reinterpret_cast<uintptr_t>(cons);
    const int32_t mode = il2::ReadI32(p + rva::kConstraintMode);
    o["modeRaw"] = mode;
    o["mode"] = ModeName(mode);
    o["modeNote"] = modeNote;
    o["friction"] = il2::ReadF32(p + rva::kConstraintFriction);

    // ★ 核心字段
    void* list = il2::ReadPtr(p + rva::kConstraintColliderList);
    const int32_t n = ListCount(list);
    o["colliderListCount"] = n;

    json items = json::array();
    if (n > 0 && n <= 256) {
        void* arr = il2::ReadPtr(reinterpret_cast<uintptr_t>(list) + rva::kListItemsOffset);
        if (LooksLikeObject(arr)) {
            for (int32_t i = 0; i < n; ++i) {
                void* col =
                    il2::ReadPtr(il2::ArrayElement(arr, static_cast<size_t>(i), sizeof(void*)));
                json e;
                e["index"] = i;
                e["alive"] = col != nullptr && il2::IsAlive(col);
                e["type"] = col ? ClassNameOf(col) : std::string();
                e["name"] = col ? NameOf(col) : std::string();
                items.push_back(std::move(e));
            }
        }
    }
    o["colliderList"] = std::move(items);

    o["collisionBonesCount"] = ListCount(il2::ReadPtr(p + rva::kConstraintCollisionBones));
    return o;
}

// 仿真旋钮：updateMode / animationPoseRatio / blendWeight / rootBones
json DumpSim(void* sd) {
    json j;
    const uintptr_t p = reinterpret_cast<uintptr_t>(sd);

    const int32_t um = il2::ReadI32(p + rva::kSdUpdateMode);
    const char* umn = "?";
    switch (um) {
        case 0: umn = "Normal"; break;
        case 1: umn = "UnityPhysics"; break;
        case 2: umn = "Unscaled"; break;
        case 10: umn = "AnimatorLinkage"; break;
        default: break;
    }
    j["updateMode"] = um;
    j["updateModeName"] = umn;
    j["animationPoseRatio"] = il2::ReadF32(p + rva::kSdAnimPoseRatio);
    j["blendWeight"] = il2::ReadF32(p + rva::kSdBlendWeight);
    j["rootBonesCount"] = ListCount(il2::ReadPtr(p + rva::kSdRootBones));
    return j;
}

// ── Q1: 单个 MagicaCloth 组件的信息 ─────────────────────────────────────────
json DumpCloth(void* cloth, int index) {
    json j;
    j["index"] = index;
    j["objectName"] = NameOf(cloth);

    void* go = GameObjectOf(cloth);
    j["gameObject"] = go ? NameOf(go) : "";

    // magicClothType @0x28 (EMagicClothType)
    const int32_t magicType = il2::ReadI32(reinterpret_cast<uintptr_t>(cloth) + rva::kClothMagicType);
    const char* magicNames[] = {"Cloth", "Hair", "Tail", "Breast"};
    j["magicClothType"] = (magicType >= 0 && magicType <= 3) ? magicNames[magicType]
                                                             : std::to_string(magicType);

    j["enabled"] = false;
    {
        // Behaviour.get_enabled 原生直调（RVA 已在 kBehaviourGetEnabled）。
        // __try 拆进叶子（json j 有对象展开）。
        GetBoolFn fn = reinterpret_cast<GetBoolFn>(il2::At(rva::kBehaviourGetEnabled));
        j["enabled"] = GetEnabledSafe(fn, cloth);
    }

    // ClothProcess（只读字段 @0x40，比对 get_Process 两条路的结果）
    void* process = SafeGetProcess(cloth);
    void* processDirect = il2::ReadPtr(reinterpret_cast<uintptr_t>(cloth) + rva::kClothProcessField);
    if (!process) process = processDirect;
    j["process"] = process != nullptr;
    j["processFieldMatchesGetter"] = (process == processDirect);

    if (process && il2::IsAlive(process)) {
        // clothType @0x68
        const int32_t ct = il2::ReadI32(reinterpret_cast<uintptr_t>(process) + rva::kProcessClothType);
        const char* clothTypeNames[] = {"MeshCloth", "BoneCloth"};
        if (ct == 10) j["clothType"] = "BoneSpring";
        else if (ct >= 0 && ct <= 1) j["clothType"] = clothTypeNames[ct];
        else j["clothType"] = std::to_string(ct);

        // 状态位 @0x20（BitField32）：State_Enable=1/InitSuccess=3/InitComplete=4/Build=5/Running=6
        const uint32_t flags = static_cast<uint32_t>(
            il2::ReadI32(reinterpret_cast<uintptr_t>(process) + rva::kProcessStateFlag));
        j["stateFlag"] = flags;
        j["stateRunning"] = (flags & (1u << 6)) != 0;
        j["stateBuild"] = (flags & (1u << 5)) != 0;
        j["stateEnable"] = (flags & (1u << 1)) != 0;

        // colliderDict @0x3A8（Dictionary<ColliderComponent,int2>）——
        // 只由 ColliderManager.AddCollider 填，而 Register 在 colliderList 为空时直接返回，
        // 所以它只是"注册结果"，不能倒过来当"有没有碰撞"的证据。两种 BCL 布局都读，
        // 跟下面 colliderCollision.colliderListCount 对上的那个才是真偏移。
        void* dict = il2::ReadPtr(reinterpret_cast<uintptr_t>(process) + rva::kProcessColliderDict);
        json jd;
        jd["present"] = LooksLikeObject(dict);
        if (LooksLikeObject(dict)) {
            const uintptr_t d = reinterpret_cast<uintptr_t>(dict);
            jd["countIfClassic"] = il2::ReadI32(d + rva::kDictCountClassic);
            jd["countIfCoreClr"] = il2::ReadI32(d + rva::kDictCountCoreClr);
            jd["countOldOffset0x40"] = il2::ReadI32(d + 0x40);  // 旧读数，已证伪，留作对照
        }
        j["colliderDict"] = std::move(jd);
    }

    // ── v3 结论段：碰撞配置 + 仿真旋钮 ──────────────────────────────────────
    {
        void* sd = il2::ReadPtr(reinterpret_cast<uintptr_t>(cloth) + rva::kClothSerializeData);
        if (LooksLikeObject(sd)) {
            j["sim"] = DumpSim(sd);
            json jc = DumpConstraint(sd, rva::kSdColliderConstraint, "0=None 1=Point 2=Edge");
            const int32_t mode = jc.value("modeRaw", -1);
            const int32_t cnt = jc.value("colliderListCount", -1);
            jc["collisionEnabled"] = (cnt > 0) && (mode != 0);
            jc["noCollisionReason"] =
                (cnt < 0)     ? "colliderList 字段读不到（serializeData 或 List 指针异常）"
                : (cnt == 0)  ? "colliderList 为空：ColliderManager.Register 直接返回，零碰撞"
                : (mode == 0) ? "mode=None：列表有东西但碰撞模式关闭"
                              : "";
            j["colliderCollision"] = std::move(jc);
            j["selfCollision"] = DumpConstraint(
                sd, rva::kSdSelfCollision, "0=None 2=FullMesh（这是 SelfCollisionMode，不是 Mode）");
        } else {
            j["sim"] = json{{"error", "serializeData 读不到"}};
        }
    }

    // GetUsedTransform() 需要造 HashSet<Transform> 泛型实例传参（太绕，放弃）。
    // 布料实际用的骨表改走 serializeData.rootList 字段直读，见 DumpRigidHoldIntersection。

    return j;
}

// ── Q2: rigidHold ∩ 物理骨 ──────────────────────────────────────────────────
// 骨表来源改走 ClothSerializeData2（GetSerializeData2 的实现就是 mov rax,[rcx+0x38]，
// 交叉验证过 serializeData2 @0x38 偏移正确）：
//   serializeData2 @0x38
//     .initData @0x10（ClothInitSerializeData）
//       .customSkinningBoneRecords @0x30  List<TransformRecordSerializeData>
//         （TransformRecordSerializeData 里是 boneName 字符串 / hash，不是 Transform）
//     .boneAttributeDict @0x20  Dictionary<Transform, VertexAttribute>
//       IL2CPP Dictionary 布局（x64）：
//         _buckets@0x10 _entries@0x18 _count@0x3C(int32, 与 _freeList 打包)
//       Entry: key@0x08(相对 entry 起点) value@0x10 next@0x18
// 两条路都读：dict 给 Transform 指针（能做交集），records 给名字（人可读）。
json DumpRigidHoldIntersection(void* cloth, int clothIndex,
                               const std::vector<std::string>& skelNames) {
    json j;
    j["clothIndex"] = clothIndex;

    std::vector<const void*> usedBones;
    std::vector<std::string> usedBoneNames;

    // 路 1：serializeData2.boneAttributeDict —— Dictionary<Transform, VertexAttribute>
    void* sd2 = il2::ReadPtr(reinterpret_cast<uintptr_t>(cloth) + rva::kClothSerializeData2);
    if (sd2 && il2::IsAlive(sd2)) {
        void* dict = il2::ReadPtr(reinterpret_cast<uintptr_t>(sd2) + rva::kSd2BoneAttrDict);
        if (dict && il2::IsAlive(dict)) {
            void* entries = il2::ReadPtr(reinterpret_cast<uintptr_t>(dict) + 0x18);
            const int32_t count = il2::ReadI32(reinterpret_cast<uintptr_t>(dict) + 0x3C);
            j["boneAttrDictCount"] = count;
            if (entries && count > 0 && count < 4096) {
                // DictionaryEntry<Transform,VertexAttribute>：hashCode@0 next@4 -> 起步 0x8
                // key@0x08, value@0x10, next@0x18 → 步长 0x20（0x8 头 + key/value/next 对齐）
                // 保守按步长 0x20 读 key；hashCode<0 的槽是空槽
                for (int32_t i = 0; i < count && usedBones.size() < 512; ++i) {
                    const uintptr_t e = reinterpret_cast<uintptr_t>(entries) + 0x20 * i;
                    const int32_t hash = il2::ReadI32(e);
                    if (hash < 0) continue;   // 空槽 / free 链
                    const void* key = il2::ReadPtr(e + 0x08);
                    if (key) usedBones.push_back(key);
                }
            }
        } else {
            j["boneAttrDictCount"] = 0;
        }

        // 路 2：initData.customSkinningBoneRecords —— List<TransformRecordSerializeData>
        void* initData = il2::ReadPtr(reinterpret_cast<uintptr_t>(sd2) + rva::kSd2InitData);
        if (initData && il2::IsAlive(initData)) {
            void* recList = il2::ReadPtr(reinterpret_cast<uintptr_t>(initData) + rva::kInitDataBoneRecords);
            if (recList) {
                void* items = il2::ReadPtr(reinterpret_cast<uintptr_t>(recList) + 0x10);
                const int32_t size = il2::ReadI32(reinterpret_cast<uintptr_t>(recList) + 0x18);
                j["skinBoneRecordCount"] = size;
                if (items && size > 0 && size < 4096) {
                    json rn = json::array();
                    for (int32_t i = 0; i < size && i < 128; ++i) {
                        void* rec = il2::ReadPtr(il2::ArrayElement(items, static_cast<size_t>(i), sizeof(void*)));
                        if (!rec) continue;
                        // TransformRecordSerializeData：猜 boneName @0x10（String）
                        // 读失败就跳过，名字只是人读的辅助
                        void* nameObj = il2::ReadPtr(reinterpret_cast<uintptr_t>(rec) + 0x10);
                        if (nameObj) {
                            std::string n = il2::StringToUtf8(nameObj);
                            if (!n.empty()) {
                                usedBoneNames.push_back(n);
                                rn.push_back(n);
                            }
                        }
                    }
                    if (!rn.empty()) j["skinBoneRecordNames"] = std::move(rn);
                }
            }
        }
    }
    j["usedBoneCount"] = usedBones.size();
    if (!usedBoneNames.empty()) {
        json un = json::array();
        for (size_t i = 0; i < usedBoneNames.size() && i < 128; ++i) un.push_back(usedBoneNames[i]);
        j["usedBoneNames"] = std::move(un);
    }

    // 交集：布料骨 ∩ MMD rigidHold
    json inter = json::array();
    int hits = 0;
    for (size_t r = 0; r < g_rigidHoldCount; ++r) {
        const int idx = g_rigidHold[r];
        if (idx < 0 || static_cast<size_t>(idx) >= g_skCount) continue;
        const void* tf = g_skTransforms[static_cast<size_t>(idx)];
        if (!tf) continue;
        for (const void* u : usedBones) {
            if (u == tf) {
                json e;
                e["rigidHoldIndex"] = idx;
                e["boneName"] = skelNames.empty() ? "" : skelNames[static_cast<size_t>(idx)];
                inter.push_back(std::move(e));
                ++hits;
                break;
            }
        }
    }
    j["rigidHoldHits"] = hits;
    j["intersection"] = std::move(inter);

    // 布料骨 ∩ MMD 映射集（mapped bones）：布料锚点是否被 MMD 驱动 —— 这决定
    // 布料能否"看到"MMD 姿势。锚点被驱动 = 有激励源。
    // mapped 集合拿不到（在 Worker 侧的 LoadedMotion 里），改用反向描述：
    // 布料骨里有多少在骨架快照里（= 参与蒙皮、被我们间接影响）。
    int inSkeleton = 0;
    for (const void* u : usedBones) {
        for (size_t i = 0; i < g_skCount; ++i) {
            if (g_skTransforms && g_skTransforms[i] == u) { ++inSkeleton; break; }
        }
    }
    j["usedBonesInSkeleton"] = inSkeleton;
    return j;
}

// ── v3: 层级里的 ColliderComponent 实物 ────────────────────────────────────
// 游戏的碰撞体不是 prefab 里写死的，是 CostumeChangeManager 按 MagicaClothAsset
// 的 CapsuleColliderComponentAsset[] 在切套装时按骨名 hash 挂上去的。
// 所以"这套衣服到底有没有碰撞体"只能现场数。
//
// 先按抽象基类 ColliderComponent 找（Unity 的 GetComponent(Type) 对基类会命中派生类），
// 找不到再按三个具体子类各试一次 —— 基类解析失败时不至于全报 0。
// visitedOut 回填走过的 Transform 数：0 说明遍历没跑起来，"没找到"不能当成"没有"。
int CollectColliders(void* rootTransform, std::vector<void*>& comps, std::vector<void*>& tfs,
                     int maxCount, int* visitedOut) {
    comps.clear();
    tfs.clear();
    if (visitedOut) *visitedOut = 0;
    if (!rootTransform || !g_unity.ready || !g_unity.fnGetChildCount || !g_unity.fnGetChild ||
        !g_unity.mTransformGetChildCount) {
        return 0;
    }

    std::vector<void*> stack;
    stack.push_back(rootTransform);
    int visited = 0;

    size_t guard = 0;
    while (!stack.empty() && guard < 16384) {
        ++guard;
        void* tf = stack.back();
        stack.pop_back();
        if (!tf) continue;
        ++visited;

        void* comp = nullptr;
        if (g_kColliderComponent) comp = GetComponentOn(tf, g_kColliderComponent);
        if (!comp) {
            void* concrete[3] = {g_kCapsuleCollider, g_kSphereCollider, g_kPlaneCollider};
            for (int i = 0; i < 3 && !comp; ++i) {
                if (concrete[i]) comp = GetComponentOn(tf, concrete[i]);
            }
        }
        if (comp && static_cast<int>(comps.size()) < maxCount) {
            comps.push_back(comp);
            tfs.push_back(tf);
        }

        int32_t n = ChildCountSafe(tf);
        if (n < 0) n = 0;
        if (n > 256) n = 256;
        for (int32_t i = 0; i < n; ++i) {
            void* child = GetChildSafe(tf, i);
            if (child) stack.push_back(child);
        }
    }
    if (visitedOut) *visitedOut = visited;
    return static_cast<int>(comps.size());
}

json DumpCollider(void* comp, void* tf, int index) {
    json j;
    if (!comp) return j;

    j["index"] = index;
    j["type"] = ClassNameOf(comp);
    j["name"] = NameOf(comp);
    j["bone"] = tf ? NameOf(tf) : std::string();
    void* parent = tf ? SafeGetParent(tf) : nullptr;
    j["parentBone"] = parent ? NameOf(parent) : std::string();

    const uintptr_t p = reinterpret_cast<uintptr_t>(comp);
    j["center"] = json::array({il2::ReadF32(p + rva::kColliderCenter),
                               il2::ReadF32(p + rva::kColliderCenter + 4),
                               il2::ReadF32(p + rva::kColliderCenter + 8)});
    // 胶囊：x=起始半径 y=末端半径 z=长度；球：x=半径；面：x/y
    j["size"] = json::array({il2::ReadF32(p + rva::kColliderSize),
                             il2::ReadF32(p + rva::kColliderSize + 4),
                             il2::ReadF32(p + rva::kColliderSize + 8)});
    j["symmetryMode"] = il2::ReadI32(p + rva::kColliderSymmetryMode);

    if (j["type"].get<std::string>().find("Capsule") != std::string::npos) {
        const int32_t dir = il2::ReadI32(p + rva::kCapsuleDirection);
        j["direction"] = dir;
        j["directionName"] = DirectionName(dir);
        j["reverseDirection"] = il2::ReadI32(p + rva::kCapsuleReverseDir) != 0;
        j["radiusSeparation"] = il2::ReadI32(p + rva::kCapsuleRadiusSep) != 0;
    }

    // teamIdSet.Count > 0 → 这个碰撞体确实被某个 Team 收录并参与了模拟
    void* teams = il2::ReadPtr(p + rva::kColliderTeamIdSet);
    j["teamCount"] = LooksLikeObject(teams)
                         ? il2::ReadI32(reinterpret_cast<uintptr_t>(teams) + rva::kHashSetCountOffset)
                         : -1;

    Vec3 wp{};
    if (tf && SafeGetPosition(tf, wp)) {
        j["worldPos"] = json::array({wp.x, wp.y, wp.z});
    }
    return j;
}

// ── Q3: 物理骨姿态观测（每帧，零分配路径）──────────────────────────────────
// 选三根"看起来像物理链"的骨（名字含 hair/skirt/cloth/dress/tail 之一），
// 每帧在 RunAfterLateUpdate detour 里：
//   RecordPre()  在 playback::Tick（MMD 写入）之前读 localRotation
//   RecordPost() 在 playback::Tick 之后读
// 若 MMD 未在播放而 post != pre 持续变化 -> 布料在活跃地写这根骨（它在跑）
// 若 MMD 在播放且 post == 我们写入的值（即 post 与 pre 相差一个 MMD 姿势）-> 顺序正常
// 若 MMD 在播放且 post 被拉回 pre 附近 -> 布料在我们之后覆盖写（根因坐实）
int g_obsIndices[3] = {-1, -1, -1};
bool g_obsPicked = false;
int g_obsFrames = 0;

// Q3 观测骨选定关键词（文件作用域常量，符合手动映射约束）
const char* kPhysicsKeywords[] = {"hair", "skirt", "cloth", "dress", "tail", "bang", "ahoge",
                                  "ribbon", "cape", "cloak"};

bool LooksLikePhysicsBone(const char* name) {
    if (!name) return false;
    // 小写关键词（ASCII 名足够；游戏骨名是混淆英文）
    char lower[64] = {};
    size_t n = strlen(name);
    if (n >= sizeof(lower)) n = sizeof(lower) - 1;
    for (size_t i = 0; i < n; ++i) lower[i] = static_cast<char>(tolower(name[i]));
    for (const char* kw : kPhysicsKeywords) {
        if (strstr(lower, kw)) return true;
    }
    return false;
}

// 热路径：MMD 写入前采样（在 frame_tick 的 playback::Tick 之前调用）
__declspec(noinline) void RecordPreImpl() {
    if (!g_obsValid) return;
    for (int i = 0; i < 3; ++i) {
        const int idx = g_obsIndices[i];
        if (idx < 0 || static_cast<size_t>(idx) >= g_skCount) continue;
        Quat q{};
        if (SafeGetLocalRotation(const_cast<void*>(g_skTransforms[static_cast<size_t>(idx)]), q)) {
            g_obsBefore[i][0] = q.x; g_obsBefore[i][1] = q.y;
            g_obsBefore[i][2] = q.z; g_obsBefore[i][3] = q.w;
        }
    }
}

// 热路径：MMD 写入后采样（playback::Tick 之后调用）
__declspec(noinline) void RecordPostImpl() {
    if (!g_obsValid) return;
    ++g_obsFrames;
    for (int i = 0; i < 3; ++i) {
        const int idx = g_obsIndices[i];
        if (idx < 0 || static_cast<size_t>(idx) >= g_skCount) continue;
        Quat q{};
        if (!SafeGetLocalRotation(const_cast<void*>(g_skTransforms[static_cast<size_t>(idx)]), q)) continue;
        g_obsAfter[i][0] = q.x; g_obsAfter[i][1] = q.y;
        g_obsAfter[i][2] = q.z; g_obsAfter[i][3] = q.w;

        // post 和 pre 的角距离
        float dot = g_obsBefore[i][0]*q.x + g_obsBefore[i][1]*q.y +
                    g_obsBefore[i][2]*q.z + g_obsBefore[i][3]*q.w;
        if (dot < 0.f) dot = -dot;
        if (dot < 1.f) dot = 1.f;
        const float angleDeg = 2.f * std::acos(dot) * 57.29578f;

        // MMD 没在写但这根骨在本帧被改了 → 布料（或其他系统）在写它
        if (!g_mmdApplying.load(std::memory_order_relaxed) && angleDeg > 0.05f) {
            ++g_obsChanged[i];
        }
    }
}

// MagicaManager.GetUpdateLocation 的 SEH 叶子（静态方法，rcx=MethodInfo 槽可空）
__declspec(noinline) int32_t GetUpdateLocationSafe() {
    if (!g_fnGetUpdateLocation) return -1;
    __try {
        return g_fnGetUpdateLocation(nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// ── 一次性导出 ───────────────────────────────────────────────────────────────
bool BuildOutputPath() {
    wchar_t appData[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH)) return false;

    wchar_t dir[MAX_PATH * 2] = {};
    _snwprintf_s(dir, _TRUNCATE, L"%s\\AzurPromilia\\MMDPlayer\\probe", appData);
    // 建目录（probe.cpp 已建过也无所谓，幂等）
    wchar_t tmp[MAX_PATH * 2] = {};
    wcsncpy_s(tmp, dir, _TRUNCATE);
    for (wchar_t* p = tmp + 3; *p; ++p) {
        if (*p == L'\\') { *p = 0; CreateDirectoryW(tmp, nullptr); *p = L'\\'; }
    }
    CreateDirectoryW(dir, nullptr);

    _snwprintf_s(g_outPath, _TRUNCATE, L"%s\\cloth_probe.json", dir);
    WideCharToMultiByte(CP_UTF8, 0, g_outPath, -1, g_outPathUtf8, sizeof(g_outPathUtf8),
                        nullptr, nullptr);
    return true;
}

bool RunImpl() {
    APMMD_LOG("[cloth] probe start");
    json doc;
    doc["schema"] = "apmmd.clothprobe.v3";
    doc["dumpVersion"] = rva::kDumpVersion;
    doc["mmdApplying"] = g_mmdApplying.load();

    // MagicaManager 全局配置：UpdateLocation（布料在 LateUpdate 前还是后跑）
    {
        const int loc = GetUpdateLocationSafe();
        AcquireSRWLockExclusive(&g_cfgLock);
        g_updateLocation = loc;
        ReleaseSRWLockExclusive(&g_cfgLock);

        doc["magicaUpdateLocation"] = loc;   // 0=AfterLateUpdate 1=BeforeLateUpdate -1=未知
        APMMD_LOG("[cloth] MagicaManager.GetUpdateLocation() = %d (0=AfterLate 1=BeforeLate)", loc);
    }

    // RVA 快照
    {
        int total = 0, ok = 0;
        char fail[128] = {};
        ok = il2::VerifyPrologues(fail, sizeof(fail), &total);
        json r;
        r["ok"] = ok;
        r["total"] = total;
        r["firstFailure"] = fail;
        doc["rva"] = std::move(r);
    }

    // 骨架引用快照
    {
        const void* const* tfs = g_skTransforms;
        const size_t n = g_skCount;
        const int* rigidIdxs = g_rigidHold;
        const size_t rhN = g_rigidHoldCount;
        doc["skeletonBones"] = n;
        doc["rigidHoldCount"] = rhN;

        // 骨名（一次性读全量 —— 导出路径允许慢）
        std::vector<std::string> names(n);
        for (size_t i = 0; i < n; ++i) {
            names[i] = (tfs && tfs[i]) ? NameOf(const_cast<void*>(tfs[i])) : std::string();
        }

        // rigidHold 名单（截断到 200）
        json jr = json::array();
        for (size_t i = 0; i < rhN && i < 200; ++i) {
            jr.push_back(names.empty() ? "" : names[static_cast<size_t>(rigidIdxs[i])]);
        }
        doc["rigidHoldNames"] = std::move(jr);

        // Q3 观测骨选定：名字像物理链 + 未被 rigidHold
        int picked = 0;
        for (size_t i = 0; i < n && picked < 3; ++i) {
            if (!tfs || !tfs[i]) continue;
            bool inRigid = false;
            for (size_t r = 0; r < rhN; ++r) {
                if (rigidIdxs[r] == static_cast<int>(i)) { inRigid = true; break; }
            }
            if (inRigid) continue;
            if (LooksLikePhysicsBone(names[i].c_str())) {
                g_obsIndices[picked] = static_cast<int>(i);
                strncpy_s(g_obsBoneNames[picked], sizeof(g_obsBoneNames[0]),
                          names[i].c_str(), _TRUNCATE);
                ++picked;
            }
        }
        // 兜底：没匹配到关键词，取骨架尾部 3 根（物理链通常在尾部）
        for (size_t back = n; back > 0 && picked < 3; --back) {
            const size_t i = back - 1;
            if (!tfs || !tfs[i]) continue;
            bool inRigid = false;
            for (size_t r = 0; r < rhN; ++r) {
                if (rigidIdxs[r] == static_cast<int>(i)) { inRigid = true; break; }
            }
            if (inRigid) continue;
            g_obsIndices[picked] = static_cast<int>(i);
            strncpy_s(g_obsBoneNames[picked], sizeof(g_obsBoneNames[0]),
                      names[i].c_str(), _TRUNCATE);
            ++picked;
        }

        AcquireSRWLockExclusive(&g_obsLock);
        g_obsValid = (picked > 0);
        g_obsFrames = 0;
        g_obsChanged[0] = g_obsChanged[1] = g_obsChanged[2] = 0;
        ReleaseSRWLockExclusive(&g_obsLock);

        doc["observationBones"] = picked;
        APMMD_LOG("[cloth] observation bones picked=%d: [%s] [%s] [%s]",
                  picked, g_obsBoneNames[0], g_obsBoneNames[1], g_obsBoneNames[2]);
    }

    // 实体 → 目标角色
    std::vector<EntityRef> entities;
    CollectEntities(entities, 400);
    const int pick = PickPlayerEntity(entities);
    if (pick < 0) {
        doc["target"] = json{{"found", false}};
    } else {
        const EntityRef& ref = entities[static_cast<size_t>(pick)];
        json jt;
        jt["found"] = true;
        jt["name"] = ref.name;

        // MagicaCloth 组件枚举
        std::vector<void*> cloths;
        const int clothCount = CollectMagicaCloths(ref.transform, cloths, 32);
        jt["magicaClothCount"] = clothCount;

        json jc = json::array();
        for (int i = 0; i < clothCount; ++i) {
            jc.push_back(DumpCloth(cloths[static_cast<size_t>(i)], i));
        }

        // v3：先统计每条布料的 colliderListCount，再做碰撞体实物扫描，最后给一句人话结论
        int clothsWithCollider = 0;
        int colliderRefsTotal = 0;
        int clothsUnreadable = 0;
        for (const auto& c : jc) {
            const auto it = c.find("colliderCollision");
            if (it == c.end()) continue;
            const int32_t n = it->value("colliderListCount", 0);
            if (n > 0) {
                ++clothsWithCollider;
                colliderRefsTotal += n;
            } else if (n < 0) {
                ++clothsUnreadable;
            }
        }
        jt["magicaCloths"] = std::move(jc);

        // 碰撞体实物：切套装时按骨名 hash 挂上去的 MagicaCapsule/Sphere/Plane
        std::vector<void*> colliders;
        std::vector<void*> colliderTfs;
        int scanVisited = 0;
        const int colliderCount =
            CollectColliders(ref.transform, colliders, colliderTfs, 64, &scanVisited);
        const bool colliderClassOk =
            g_kColliderComponent || g_kCapsuleCollider || g_kSphereCollider || g_kPlaneCollider;
        jt["colliderClassResolved"] = colliderClassOk;
        jt["scanVisitedTransforms"] = scanVisited;
        jt["colliderComponentCount"] = colliderCount;
        json jcol = json::array();
        for (int i = 0; i < colliderCount; ++i) {
            jcol.push_back(DumpCollider(colliders[static_cast<size_t>(i)],
                                        colliderTfs[static_cast<size_t>(i)], i));
        }
        jt["colliders"] = std::move(jcol);

        std::string verdict;
        if (!colliderClassOk) {
            verdict = "找不到 MagicaCloth2.ColliderComponent 类：碰撞体扫描无效";
        } else if (scanVisited == 0) {
            verdict = "层级遍历没跑起来（Unity 绑定未就绪）：碰撞体扫描无效";
        } else if (clothsUnreadable > 0 && clothsWithCollider == 0) {
            verdict = "碰撞配置读不到（" + std::to_string(clothsUnreadable) +
                      " 个 cloth 的 colliderListCount=-1）：serializeData/colliderList 偏移可能变了";
        } else if (colliderCount == 0) {
            verdict = "层级内 0 个 ColliderComponent（扫了 " + std::to_string(scanVisited) +
                      " 个 Transform）：没有碰撞体可注册，裙子不存在任何碰撞响应";
        } else if (clothsWithCollider == 0) {
            verdict = "有 " + std::to_string(colliderCount) +
                      " 个 ColliderComponent，但没有任何 cloth 的 colliderList 引用它们";
        } else {
            verdict = std::to_string(clothsWithCollider) + "/" + std::to_string(clothCount) +
                      " 个 cloth 挂了碰撞体，累计 " + std::to_string(colliderRefsTotal) + " 个引用";
        }
        jt["verdict"] = verdict;

        doc["clothSummary"] = json{{"cloths", clothCount},
                                   {"clothsWithCollider", clothsWithCollider},
                                   {"clothsUnreadable", clothsUnreadable},
                                   {"colliderRefs", colliderRefsTotal},
                                   {"colliderComponents", colliderCount},
                                   {"verdict", verdict}};

        // 注意：jt 要等 Q2 段写完再 move 进 doc，不能提前
        // Q2 交集
        if (g_rigidHoldCount > 0) {
            json ji = json::array();
            std::vector<std::string> names(g_skCount);
            for (size_t i = 0; i < g_skCount; ++i) {
                names[i] = (g_skTransforms && g_skTransforms[i])
                               ? NameOf(const_cast<void*>(g_skTransforms[i]))
                               : std::string();
            }
            for (int i = 0; i < clothCount; ++i) {
                ji.push_back(DumpRigidHoldIntersection(cloths[static_cast<size_t>(i)], i, names));
            }
            jt["rigidHoldIntersection"] = std::move(ji);
        }

        doc["target"] = std::move(jt);
    }

    // Q3 快照（导出瞬间的累计观测；持续观测结果写入 log）
    {
        AcquireSRWLockShared(&g_obsLock);
        json obs;
        obs["valid"] = g_obsValid;
        json arr = json::array();
        for (int i = 0; i < 3; ++i) {
            json o;
            o["name"] = g_obsBoneNames[i];
            o["before"] = json::array({g_obsBefore[i][0], g_obsBefore[i][1],
                                       g_obsBefore[i][2], g_obsBefore[i][3]});
            o["after"] = json::array({g_obsAfter[i][0], g_obsAfter[i][1],
                                      g_obsAfter[i][2], g_obsAfter[i][3]});
            o["changedFrames"] = g_obsChanged[i];
            arr.push_back(std::move(o));
        }
        obs["bones"] = std::move(arr);
        ReleaseSRWLockShared(&g_obsLock);
        doc["observation"] = std::move(obs);
    }

    // 落盘
    if (!BuildOutputPath()) {
        SetStatus("失败：拿不到 %APPDATA% 路径");
        return false;
    }
    std::ofstream out(g_outPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        SetStatus("失败：写文件打不开");
        return false;
    }
    const std::string text = doc.dump(2);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();

    APMMD_LOG("[cloth] written: %s (%zu bytes)", g_outPathUtf8, text.size());

    char line[512];
    std::string verdictText = "未取到目标角色";
    {
        const auto cs = doc.find("clothSummary");
        if (cs != doc.end() && cs->is_object()) verdictText = cs->value("verdict", verdictText);
    }
    _snprintf_s(line, _TRUNCATE, "已导出 %zu 字节 | %s", text.size(), verdictText.c_str());
    SetStatus(line);
    return true;
}

bool Run() {
    try {
        return RunImpl();
    } catch (const std::exception&) {
        SetStatus("失败：导出时抛了 C++ 异常（详见日志）");
        return false;
    } catch (...) {
        SetStatus("失败：导出时抛了未知 C++ 异常");
        return false;
    }
}

} // namespace

void Request() {
    g_requested.store(true, std::memory_order_release);
    SetStatus("已排队，等游戏线程…");
}

const char* Status() {
    return g_statusUnsafe;
}

const char* OutputPath() {
    return g_outPathUtf8;
}

void Tick(bool mmdApplying) {
    g_mmdApplying.store(mmdApplying, std::memory_order_relaxed);

    // 骨架引用每帧刷新（零成本：四个指针/计数搬运）。
    // 不能在导出那一刻才取 —— 换动作、重绑骨架、切角色都会换 Transform 指针，
    // 旧 JSON 里 Q3 的 before/after 全是 0 就是读到了失效指针。
    g_skTransforms  = playback::DebugSkeletonTransforms();
    g_skCount       = playback::DebugSkeletonBoneCount();
    g_rigidHold     = playback::DebugRigidHoldIndices();
    g_rigidHoldCount = playback::DebugRigidHoldCount();

    // Q3 持续观测在 hook 层做（RecordPre/RecordPost 由 frame_tick 显式调，
    // 避免本 Tick 与 playback::Tick 的顺序耦合），这里只处理导出请求。
    if (!g_requested.exchange(false, std::memory_order_acq_rel)) return;

    if (!il2::AttachThread()) {
        SetStatus("失败：il2cpp_thread_attach 失败");
        return;
    }
    if (!InitUnity()) {
        SetStatus("失败：Unity 类没找到");
        return;
    }
    if (!ResolveMagica()) return;

    __try {
        Run();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        SetStatus("失败：导出过程踩到访问违例");
    }
}

// ── frame_tick 调用的两个时序钩子 ───────────────────────────────────────────
// 公开给 frame_tick.cpp（头文件里补充声明）
void RecordPre() {
    if (!g_requested.load(std::memory_order_relaxed) && !g_obsValid) return;
    RecordPreImpl();
}

void RecordPost() {
    if (!g_requested.load(std::memory_order_relaxed) && !g_obsValid) return;
    RecordPostImpl();
}

} // namespace clothprobe
} // namespace game
