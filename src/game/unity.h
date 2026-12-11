#pragma once
// ============================================================================
//  Dll/src/game/unity.h  ·  UnityEngine 侧绑定
//
//  一次解析、长期复用：类句柄、MethodInfo*、原生函数指针。
//  热路径（每帧写骨骼）走原生直调；初始化与一次性查询走 runtime_invoke。
//
//  ABI 依据（1.0.0.30 实测，见 il2cpp/offsets.h 的序言表）：
//    Transform.get_position        void(*)(Vector3* out, void* self, void* mi)
//    Transform.get_localRotation   void(*)(Quaternion* out, void* self, void* mi)
//    Transform.set_localRotation   void(*)(void* self, Quaternion* v, void* mi)
//    Object.get_name               void*(*)(void* self, void* mi)
// ============================================================================

#include <cstdint>
#include <string>
#include <vector>

namespace game {

struct Vec3 { float x{}, y{}, z{}; };
struct Quat { float x{}, y{}, z{}, w{1.f}; };
struct Mat4 { float m[16]{}; };

using TransformGetVec3Fn = void (*)(Vec3*, void*, void*);
using TransformSetVec3Fn = void (*)(void*, Vec3*, void*);
using TransformGetQuatFn = void (*)(Quat*, void*, void*);
using TransformSetQuatFn = void (*)(void*, Quat*, void*);
using ObjectGetFn        = void* (*)(void*, void*);
using GetIntFn           = int32_t (*)(void*, void*);
using GetFloatFn         = float (*)(void*, void*);
using GetNameFn          = void* (*)(void*, void*);
using TransformGetMat4Fn = void (*)(Mat4*, void*, void*);
using SetFloatFn         = void (*)(void*, float, void*);
using SetBoolFn          = void (*)(void*, bool, void*);
using StaticObjectFn     = void* (*)(void*);
using IntFloatArgFn      = void (*)(void*, int32_t, float, void*);

struct Unity {
    bool ready = false;

    // 类
    void* kObject = nullptr;
    void* kComponent = nullptr;
    void* kBehaviour = nullptr;
    void* kGameObject = nullptr;
    void* kTransform = nullptr;
    void* kSMR = nullptr;
    void* kMesh = nullptr;
    void* kAnimator = nullptr;
    void* kAvatar = nullptr;
    void* kCamera = nullptr;

    // MethodInfo*
    const void* mGetName = nullptr;
    const void* mComponentGetGameObject = nullptr;
    const void* mGoGetComponentsInChildren = nullptr;
    const void* mGoGetComponent = nullptr;
    const void* mComponentGetComponent = nullptr;
    const void* mTransformGetChildCount = nullptr;
    const void* mTransformGetChild = nullptr;
    const void* mSmrGetBones = nullptr;
    const void* mSmrGetRootBone = nullptr;
    const void* mSmrGetSharedMesh = nullptr;
    const void* mSmrGetBlendShapeWeight = nullptr;
    const void* mMeshGetBlendShapeCount = nullptr;
    const void* mMeshGetBlendShapeName = nullptr;
    const void* mMeshGetBindposes = nullptr;
    const void* mTransformGetParent = nullptr;
    const void* mTransformGetPosition = nullptr;
    const void* mTransformGetLocalPosition = nullptr;
    const void* mTransformGetLocalRotation = nullptr;
    const void* mTransformGetRotation = nullptr;
    const void* mTransformSetLocalRotation = nullptr;
    const void* mTransformSetLocalPosition = nullptr;
    const void* mTransformSetPosition = nullptr;
    const void* mTransformSetRotation = nullptr;
    const void* mTransformGetLocalToWorld = nullptr;
    const void* mAnimatorGetSpeed = nullptr;
    const void* mSmrSetBlendShapeWeight = nullptr;
    const void* mCameraGetMain = nullptr;
    const void* mCameraSetFieldOfView = nullptr;
    const void* mBehaviourSetEnabled = nullptr;

    // 原生函数（Base()+RVA）
    TransformGetVec3Fn fnGetPosition = nullptr;
    TransformGetQuatFn fnGetLocalRotation = nullptr;
    TransformGetQuatFn fnGetRotation = nullptr;
    TransformGetVec3Fn fnGetLocalPosition = nullptr;
    TransformSetQuatFn fnSetLocalRotation = nullptr;
    TransformSetVec3Fn fnSetLocalPosition = nullptr;
    GetNameFn          fnGetName = nullptr;
    ObjectGetFn        fnGetParent = nullptr;
    ObjectGetFn        fnGetBones = nullptr;
    ObjectGetFn        fnGetRootBone = nullptr;
    ObjectGetFn        fnGetSharedMesh = nullptr;
    ObjectGetFn        fnGetBindposes = nullptr;
    GetIntFn           fnGetBlendShapeCount = nullptr;
    GetFloatFn         fnGetAnimatorSpeed = nullptr;
    GetIntFn           fnGetChildCount = nullptr;
    TransformGetMat4Fn fnGetLocalToWorld = nullptr;

    // 带 int 参数的原生调用
    using IntArgFloatFn = float (*)(void*, int32_t, void*);
    using IntArgObjectFn = void* (*)(void*, int32_t, void*);
    IntArgFloatFn fnBlendShapeWeight = nullptr;
    IntArgObjectFn fnBlendShapeName = nullptr;
    IntArgObjectFn fnGetChild = nullptr;
    IntFloatArgFn fnSetBlendShapeWeight = nullptr;
    TransformSetVec3Fn fnSetPosition = nullptr;
    TransformSetQuatFn fnSetRotation = nullptr;
    StaticObjectFn fnGetMainCamera = nullptr;
    SetFloatFn fnSetFieldOfView = nullptr;
    SetBoolFn fnSetEnabled = nullptr;
};

extern Unity g_unity;

bool InitUnity();

// 组件/对象名（UTF-8）
std::string NameOf(void* unityObject);

// 组件 -> GameObject
void* GameObjectOf(void* component);

// 从角色根 Transform 往下遍历，收集全部 SkinnedMeshRenderer（含未激活）
int SkinnedMeshesOf(void* rootTransform, std::vector<void*>& out, int maxMeshes);

// 取某 GameObject 上指定类的组件（走 GameObject.GetComponent(Type)）
void* GetComponentOf(void* gameObject, void* klass);

// 取某组件（Transform 等）自己身上的组件（走 Component.GetComponent(Type)）
void* GetComponentOn(void* component, void* klass);

// ── SEH 保护的原生调用 ──────────────────────────────────────────────────────
// 直接调原生函数比 runtime_invoke 快两个数量级，但地址错了就是 AV。
// 这些包装全部 __declspec(noinline)，失败返回 false / nullptr。
bool  SafeGetPosition(void* transform, Vec3& out);
bool  SafeGetLocalPosition(void* transform, Vec3& out);
bool  SafeGetLocalRotation(void* transform, Quat& out);
bool  SafeGetRotation(void* transform, Quat& out);
bool  SafeSetLocalRotation(void* transform, const Quat& q);
bool  SafeSetLocalPosition(void* transform, const Vec3& v);
bool  SafeGetLocalToWorld(void* transform, Mat4& out);
void* SafeGetParent(void* transform);
void* SafeGetBones(void* smr);
void* SafeGetRootBone(void* smr);
void* SafeGetSharedMesh(void* smr);
void* SafeGetBindposes(void* mesh);
int32_t SafeGetBlendShapeCount(void* mesh);
void* SafeGetBlendShapeName(void* mesh, int32_t index);
float SafeGetBlendShapeWeight(void* smr, int32_t index);
float SafeGetAnimatorSpeed(void* animator);
bool  SafeSetBlendShapeWeight(void* smr, int32_t index, float weight);
void* SafeGetMainCamera();
bool  SafeSetFieldOfView(void* camera, float fov);
bool  SafeSetEnabled(void* behaviour, bool enabled);
bool  SafeSetPosition(void* transform, const Vec3& v);
bool  SafeSetRotation(void* transform, const Quat& q);

} // namespace game
