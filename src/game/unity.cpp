#include "unity.h"

#include "../core/log.h"
#include "../il2cpp/api.h"
#include "../il2cpp/obj.h"
#include "../il2cpp/offsets.h"
#include "../il2cpp/verify.h"

#include <Windows.h>
#include <cstring>

namespace game {

Unity g_unity{};

namespace {

template <typename T>
T FnAt(uintptr_t rva) {
    return reinterpret_cast<T>(il2::At(rva));
}

void* ResolveTypeObject(void* klass) {
    if (!klass || !il2::g_api.class_get_type || !il2::g_api.type_get_object) return nullptr;
    const void* t = il2::g_api.class_get_type(klass);
    return t ? il2::g_api.type_get_object(t) : nullptr;
}

// __try 不能进需要对象展开的函数，所以 SEH 一律放在这种纯 POD 的叶子里。
__declspec(noinline) void* CallGetName(GetNameFn fn, void* obj, void* mi) {
    __try {
        return fn(obj, mi);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

__declspec(noinline) int32_t CallChildCount(GetIntFn fn, void* tf, void* mi) {
    __try {
        return fn(tf, mi);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

__declspec(noinline) void* CallGetChild(Unity::IntArgObjectFn fn, void* tf, int32_t i, void* mi) {
    __try {
        return fn(tf, i, mi);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

} // namespace

bool InitUnity() {
    if (g_unity.ready) return true;
    if (!il2::Ready()) return false;

    Unity& u = g_unity;

    u.kObject     = il2::FindClass("UnityEngine", "Object");
    u.kComponent  = il2::FindClass("UnityEngine", "Component");
    u.kBehaviour  = il2::FindClass("UnityEngine", "Behaviour");
    u.kGameObject = il2::FindClass("UnityEngine", "GameObject");
    u.kTransform  = il2::FindClass("UnityEngine", "Transform");
    u.kSMR        = il2::FindClass("UnityEngine", "SkinnedMeshRenderer");
    u.kMesh       = il2::FindClass("UnityEngine", "Mesh");
    u.kAnimator   = il2::FindClass("UnityEngine", "Animator");
    u.kAvatar     = il2::FindClass("UnityEngine", "Avatar");
    u.kCamera     = il2::FindClass("UnityEngine", "Camera");

    if (!u.kObject || !u.kComponent || !u.kGameObject || !u.kTransform || !u.kSMR || !u.kMesh) {
        APMMD_LOG("[!] InitUnity: core classes missing (obj=%p comp=%p go=%p tf=%p smr=%p mesh=%p)",
                  u.kObject, u.kComponent, u.kGameObject, u.kTransform, u.kSMR, u.kMesh);
        return false;
    }

    u.mGetName                    = il2::FindMethod(u.kObject, "get_name", 0);
    u.mComponentGetGameObject     = il2::FindMethod(u.kComponent, "get_gameObject", 0);
    u.mGoGetComponentsInChildren  = il2::FindMethod(u.kGameObject, "GetComponentsInChildren", 2);
    u.mGoGetComponent             = il2::FindMethod(u.kGameObject, "GetComponent", 1);
    u.mComponentGetComponent      = il2::FindMethod(u.kComponent, "GetComponent", 1);
    u.mTransformGetChildCount     = il2::FindMethod(u.kTransform, "get_childCount", 0);
    u.mTransformGetChild          = il2::FindMethod(u.kTransform, "GetChild", 1);
    u.mSmrGetBones                = il2::FindMethod(u.kSMR, "get_bones", 0);
    u.mSmrGetRootBone             = il2::FindMethod(u.kSMR, "get_rootBone", 0);
    u.mSmrGetSharedMesh           = il2::FindMethod(u.kSMR, "get_sharedMesh", 0);
    u.mSmrGetBlendShapeWeight     = il2::FindMethod(u.kSMR, "GetBlendShapeWeight", 1);
    u.mMeshGetBlendShapeCount     = il2::FindMethod(u.kMesh, "get_blendShapeCount", 0);
    u.mMeshGetBlendShapeName      = il2::FindMethod(u.kMesh, "GetBlendShapeName", 1);
    u.mMeshGetBindposes           = il2::FindMethod(u.kMesh, "get_bindposes", 0);
    u.mTransformGetParent         = il2::FindMethod(u.kTransform, "get_parent", 0);
    u.mTransformGetPosition       = il2::FindMethod(u.kTransform, "get_position", 0);
    u.mTransformGetLocalPosition  = il2::FindMethod(u.kTransform, "get_localPosition", 0);
    u.mTransformGetLocalRotation  = il2::FindMethod(u.kTransform, "get_localRotation", 0);
    u.mTransformGetRotation       = il2::FindMethod(u.kTransform, "get_rotation", 0);
    u.mTransformSetLocalRotation  = il2::FindMethod(u.kTransform, "set_localRotation", 1);
    u.mTransformSetLocalPosition  = il2::FindMethod(u.kTransform, "set_localPosition", 1);
    u.mTransformSetPosition       = il2::FindMethod(u.kTransform, "set_position", 1);
    u.mTransformSetRotation       = il2::FindMethod(u.kTransform, "set_rotation", 1);
    u.mTransformGetLocalToWorld   = il2::FindMethod(u.kTransform, "get_localToWorldMatrix", 0);
    u.mAnimatorGetSpeed           = u.kAnimator ? il2::FindMethod(u.kAnimator, "get_speed", 0) : nullptr;
    u.mSmrSetBlendShapeWeight     = il2::FindMethod(u.kSMR, "SetBlendShapeWeight", 2);
    u.mCameraGetMain              = u.kCamera ? il2::FindMethod(u.kCamera, "get_main", 0) : nullptr;
    u.mCameraSetFieldOfView       = u.kCamera ? il2::FindMethod(u.kCamera, "set_fieldOfView", 1) : nullptr;
    u.mBehaviourSetEnabled        = u.kBehaviour ? il2::FindMethod(u.kBehaviour, "set_enabled", 1) : nullptr;

    u.fnGetPosition        = FnAt<TransformGetVec3Fn>(rva::kTransformGetPosition);
    u.fnGetLocalPosition   = FnAt<TransformGetVec3Fn>(rva::kTransformGetLocalPosition);
    u.fnGetLocalRotation   = FnAt<TransformGetQuatFn>(rva::kTransformGetLocalRotation);
    u.fnGetRotation        = FnAt<TransformGetQuatFn>(rva::kTransformGetRotation);
    u.fnSetLocalRotation   = FnAt<TransformSetQuatFn>(rva::kTransformSetLocalRotation);
    u.fnSetLocalPosition   = FnAt<TransformSetVec3Fn>(rva::kTransformSetLocalPosition);
    u.fnGetName            = FnAt<GetNameFn>(rva::kObjectGetName);
    u.fnGetParent          = FnAt<ObjectGetFn>(rva::kTransformGetParent);
    u.fnGetBones           = FnAt<ObjectGetFn>(rva::kSmrGetBones);
    u.fnGetRootBone        = FnAt<ObjectGetFn>(rva::kSmrGetRootBone);
    u.fnGetSharedMesh      = FnAt<ObjectGetFn>(rva::kSmrGetSharedMesh);
    u.fnGetBindposes       = FnAt<ObjectGetFn>(rva::kMeshGetBindposes);
    u.fnGetBlendShapeCount = FnAt<GetIntFn>(rva::kMeshGetBlendShapeCount);
    u.fnGetAnimatorSpeed   = FnAt<GetFloatFn>(rva::kAnimatorGetSpeed);
    u.fnGetChildCount      = FnAt<GetIntFn>(rva::kTransformGetChildCount);
    u.fnGetChild           = FnAt<Unity::IntArgObjectFn>(rva::kTransformGetChild);
    u.fnGetLocalToWorld    = FnAt<TransformGetMat4Fn>(rva::kTransformGetLocalToWorld);
    u.fnSetBlendShapeWeight = FnAt<IntFloatArgFn>(rva::kSmrSetBlendShapeWeight);
    u.fnSetPosition        = FnAt<TransformSetVec3Fn>(rva::kTransformSetPosition);
    u.fnSetRotation        = FnAt<TransformSetQuatFn>(rva::kTransformSetRotation);
    u.fnGetMainCamera      = FnAt<StaticObjectFn>(rva::kCameraGetMain);
    u.fnSetFieldOfView     = FnAt<SetFloatFn>(rva::kCameraSetFieldOfView);
    u.fnSetEnabled         = FnAt<SetBoolFn>(rva::kBehaviourSetEnabled);
    u.fnBlendShapeWeight   = FnAt<Unity::IntArgFloatFn>(rva::kSmrGetBlendShapeWeight);
    u.fnBlendShapeName     = FnAt<Unity::IntArgObjectFn>(rva::kMeshGetBlendShapeName);

    u.ready = true;
    return true;
}

std::string NameOf(void* unityObject) {
    if (!unityObject || !g_unity.ready || !g_unity.fnGetName) return {};
    if (!il2::IsAlive(unityObject)) return {};

    void* s = CallGetName(g_unity.fnGetName, unityObject, const_cast<void*>(g_unity.mGetName));
    return il2::StringToUtf8(s);
}

void* GameObjectOf(void* component) {
    if (!component || !g_unity.ready || !g_unity.mComponentGetGameObject) return nullptr;
    if (!il2::IsAlive(component)) return nullptr;

    void* exc = nullptr;
    void* ret = il2::g_api.runtime_invoke(g_unity.mComponentGetGameObject, component, nullptr, &exc);
    if (exc) return nullptr;
    return ret;
}

int SkinnedMeshesOf(void* rootTransform, std::vector<void*>& out, int maxMeshes) {
    out.clear();
    if (!rootTransform || !g_unity.ready || !g_unity.kSMR) return 0;
    if (!g_unity.fnGetChildCount || !g_unity.fnGetChild || !g_unity.mTransformGetChildCount) return 0;

    // 显式栈遍历：不递归，避免深层骨架把游戏线程栈吃穿
    std::vector<void*> stack;
    stack.push_back(rootTransform);

    size_t guard = 0;
    while (!stack.empty() && guard < 4096) {
        ++guard;
        void* tf = stack.back();
        stack.pop_back();
        if (!tf) continue;

        void* smr = GetComponentOn(tf, g_unity.kSMR);
        if (smr && static_cast<int>(out.size()) < maxMeshes) out.push_back(smr);

        int32_t n = CallChildCount(g_unity.fnGetChildCount, tf,
                                   const_cast<void*>(g_unity.mTransformGetChildCount));
        if (n < 0) n = 0;
        if (n > 256) n = 256;

        for (int32_t i = 0; i < n; ++i) {
            void* child = CallGetChild(g_unity.fnGetChild, tf, i,
                                       const_cast<void*>(g_unity.mTransformGetChild));
            if (child) stack.push_back(child);
        }
    }

    return static_cast<int>(out.size());
}

void* GetComponentOn(void* component, void* klass) {
    if (!component || !klass || !g_unity.ready || !g_unity.mComponentGetComponent) return nullptr;

    void* typeObj = ResolveTypeObject(klass);
    if (!typeObj) return nullptr;

    void* args[1] = { typeObj };
    void* exc = nullptr;
    void* ret = il2::g_api.runtime_invoke(g_unity.mComponentGetComponent, component, args, &exc);
    if (exc) return nullptr;
    return ret;
}

void* GetComponentOf(void* gameObject, void* klass) {
    if (!gameObject || !klass || !g_unity.ready || !g_unity.mGoGetComponent) return nullptr;

    void* typeObj = ResolveTypeObject(klass);
    if (!typeObj) return nullptr;

    void* args[1] = { typeObj };
    void* exc = nullptr;
    void* ret = il2::g_api.runtime_invoke(g_unity.mGoGetComponent, gameObject, args, &exc);
    if (exc) return nullptr;
    return ret;
}

// ── SEH 保护的原生调用 ──────────────────────────────────────────────────────

bool SafeGetPosition(void* transform, Vec3& out) {
    if (!transform || !g_unity.fnGetPosition) return false;
    __try {
        g_unity.fnGetPosition(&out, transform, const_cast<void*>(g_unity.mTransformGetPosition));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeGetLocalPosition(void* transform, Vec3& out) {
    if (!transform || !g_unity.fnGetLocalPosition) return false;
    __try {
        g_unity.fnGetLocalPosition(&out, transform, const_cast<void*>(g_unity.mTransformGetLocalPosition));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeGetLocalRotation(void* transform, Quat& out) {
    if (!transform || !g_unity.fnGetLocalRotation) return false;
    __try {
        g_unity.fnGetLocalRotation(&out, transform, const_cast<void*>(g_unity.mTransformGetLocalRotation));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeGetRotation(void* transform, Quat& out) {
    if (!transform || !g_unity.fnGetRotation) return false;
    __try {
        g_unity.fnGetRotation(&out, transform, const_cast<void*>(g_unity.mTransformGetRotation));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeSetLocalRotation(void* transform, const Quat& q) {
    if (!transform || !g_unity.fnSetLocalRotation) return false;
    __try {
        Quat v = q;
        g_unity.fnSetLocalRotation(transform, &v, const_cast<void*>(g_unity.mTransformSetLocalRotation));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeSetLocalPosition(void* transform, const Vec3& v) {
    if (!transform || !g_unity.fnSetLocalPosition) return false;
    __try {
        Vec3 p = v;
        g_unity.fnSetLocalPosition(transform, &p, const_cast<void*>(g_unity.mTransformSetLocalPosition));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeGetLocalToWorld(void* transform, Mat4& out) {
    if (!transform || !g_unity.fnGetLocalToWorld) return false;
    __try {
        g_unity.fnGetLocalToWorld(&out, transform,
                                  const_cast<void*>(g_unity.mTransformGetLocalToWorld));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void* SafeGetParent(void* transform) {
    if (!transform || !g_unity.fnGetParent) return nullptr;
    __try {
        return g_unity.fnGetParent(transform, const_cast<void*>(g_unity.mTransformGetParent));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

void* SafeGetBones(void* smr) {
    if (!smr || !g_unity.fnGetBones) return nullptr;
    __try {
        return g_unity.fnGetBones(smr, const_cast<void*>(g_unity.mSmrGetBones));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

void* SafeGetRootBone(void* smr) {
    if (!smr || !g_unity.fnGetRootBone) return nullptr;
    __try {
        return g_unity.fnGetRootBone(smr, const_cast<void*>(g_unity.mSmrGetRootBone));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

void* SafeGetSharedMesh(void* smr) {
    if (!smr || !g_unity.fnGetSharedMesh) return nullptr;
    __try {
        return g_unity.fnGetSharedMesh(smr, const_cast<void*>(g_unity.mSmrGetSharedMesh));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

void* SafeGetBindposes(void* mesh) {
    if (!mesh || !g_unity.fnGetBindposes) return nullptr;
    __try {
        return g_unity.fnGetBindposes(mesh, const_cast<void*>(g_unity.mMeshGetBindposes));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

int32_t SafeGetBlendShapeCount(void* mesh) {
    if (!mesh || !g_unity.fnGetBlendShapeCount) return 0;
    __try {
        return g_unity.fnGetBlendShapeCount(mesh, const_cast<void*>(g_unity.mMeshGetBlendShapeCount));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void* SafeGetBlendShapeName(void* mesh, int32_t index) {
    if (!mesh || !g_unity.fnBlendShapeName) return nullptr;
    __try {
        return g_unity.fnBlendShapeName(mesh, index, const_cast<void*>(g_unity.mMeshGetBlendShapeName));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

float SafeGetBlendShapeWeight(void* smr, int32_t index) {
    if (!smr || !g_unity.fnBlendShapeWeight) return 0.f;
    __try {
        return g_unity.fnBlendShapeWeight(smr, index, const_cast<void*>(g_unity.mSmrGetBlendShapeWeight));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0.f;
    }
}

float SafeGetAnimatorSpeed(void* animator) {
    if (!animator || !g_unity.fnGetAnimatorSpeed) return 1.f;
    __try {
        return g_unity.fnGetAnimatorSpeed(animator, const_cast<void*>(g_unity.mAnimatorGetSpeed));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1.f;
    }
}

bool SafeSetBlendShapeWeight(void* smr, int32_t index, float weight) {
    if (!smr || !g_unity.fnSetBlendShapeWeight) return false;
    __try {
        g_unity.fnSetBlendShapeWeight(smr, index, weight,
                                      const_cast<void*>(g_unity.mSmrSetBlendShapeWeight));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void* SafeGetMainCamera() {
    if (!g_unity.fnGetMainCamera) return nullptr;
    __try {
        return g_unity.fnGetMainCamera(const_cast<void*>(g_unity.mCameraGetMain));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool SafeSetFieldOfView(void* camera, float fov) {
    if (!camera || !g_unity.fnSetFieldOfView) return false;
    __try {
        g_unity.fnSetFieldOfView(camera, fov, const_cast<void*>(g_unity.mCameraSetFieldOfView));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeSetEnabled(void* behaviour, bool enabled) {
    if (!behaviour || !g_unity.fnSetEnabled) return false;
    __try {
        g_unity.fnSetEnabled(behaviour, enabled, const_cast<void*>(g_unity.mBehaviourSetEnabled));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeSetPosition(void* transform, const Vec3& v) {
    if (!transform || !g_unity.fnSetPosition) return false;
    __try {
        Vec3 p = v;
        g_unity.fnSetPosition(transform, &p, const_cast<void*>(g_unity.mTransformSetPosition));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SafeSetRotation(void* transform, const Quat& q) {
    if (!transform || !g_unity.fnSetRotation) return false;
    __try {
        Quat r = q;
        g_unity.fnSetRotation(transform, &r, const_cast<void*>(g_unity.mTransformSetRotation));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace game
