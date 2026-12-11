#include "camera.h"

#include "../core/log.h"
#include "../game/unity.h"
#include "../il2cpp/api.h"

#include <Windows.h>
#include <cstring>

namespace playback {
namespace camera {

namespace {

void* g_cam = nullptr;
void* g_camTf = nullptr;
void* g_brain = nullptr;
bool  g_bound = false;
char  g_status[192] = "未绑定";

void SetStatus(const char* s) {
    strncpy_s(g_status, sizeof(g_status), s ? s : "", _TRUNCATE);
}

game::Vec3 ToUnity(const apmmd::Vec3& v) {
    game::Vec3 o{};
    o.x = static_cast<float>(v.x);
    o.y = static_cast<float>(v.y);
    o.z = static_cast<float>(v.z);
    return o;
}

game::Quat ToUnity(const apmmd::Quat& q) {
    game::Quat o{};
    o.x = static_cast<float>(q.x);
    o.y = static_cast<float>(q.y);
    o.z = static_cast<float>(q.z);
    o.w = static_cast<float>(q.w);
    return o;
}

} // namespace

bool Bind() {
    if (g_bound) return true;
    if (!game::g_unity.ready) {
        SetStatus("Unity 未初始化");
        return false;
    }

    g_cam = game::SafeGetMainCamera();
    if (!g_cam) {
        SetStatus("拿不到主相机");
        APMMD_LOG("[cam] Camera.main is null");
        return false;
    }

    void* go = game::GameObjectOf(g_cam);
    g_camTf = go ? game::GetComponentOf(go, game::g_unity.kTransform) : nullptr;
    if (!g_camTf) {
        SetStatus("拿不到相机 Transform");
        return false;
    }

    // Cinemachine 会在我们之后覆盖相机
    void* brainClass = il2::FindClass("Cinemachine", "CinemachineBrain");
    if (brainClass && go) {
        g_brain = game::GetComponentOf(go, brainClass);
        if (g_brain) {
            if (game::SafeSetEnabled(g_brain, false)) {
                APMMD_LOG("[cam] CinemachineBrain disabled");
            } else {
                g_brain = nullptr;
            }
        }
    }

    g_bound = true;
    SetStatus(g_brain ? "已接管（Cinemachine 已停）" : "已接管");
    APMMD_LOG("[cam] bound: cam=%p tf=%p brain=%p", g_cam, g_camTf, g_brain);
    return true;
}

void Release() {
    if (g_brain) {
        game::SafeSetEnabled(g_brain, true);
        APMMD_LOG("[cam] CinemachineBrain restored");
    }
    g_brain = nullptr;
    g_cam = nullptr;
    g_camTf = nullptr;
    g_bound = false;
    SetStatus("已释放");
}

bool Bound() { return g_bound; }
const char* Status() { return g_status; }

bool Apply(const std::vector<apmmd::mmd::VmdCameraKey>& keys, double frame,
           const Anchor& anchor, const apmmd::mmd::MmdCameraSettings& settings,
           const apmmd::Vec3& authoredRootDelta, const apmmd::Vec3& appliedRootDelta,
           const apmmd::Vec3& charRootOffset) {
    if (!g_bound || keys.empty() || !anchor.valid) return false;

    apmmd::mmd::MmdCameraAnchor a;
    a.valid = anchor.valid;
    a.feetWorldPos = anchor.feetWorldPos;
    a.charYawRad = anchor.charYawRad;
    a.unitMeters = anchor.unitMeters;

    const auto pose = apmmd::mmd::EvaluateMmdCameraUnity(keys, frame, a, settings,
                                                         authoredRootDelta, appliedRootDelta,
                                                         charRootOffset);
    if (!pose.valid) return false;

    if (!game::SafeSetPosition(g_camTf, ToUnity(pose.worldPos))) return false;
    game::SafeSetRotation(g_camTf, ToUnity(pose.worldRot));
    game::SafeSetFieldOfView(g_cam, pose.verticalFovDeg);
    return true;
}

} // namespace camera
} // namespace playback
