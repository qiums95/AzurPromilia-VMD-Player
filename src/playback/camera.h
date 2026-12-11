#pragma once
// ============================================================================
//  Dll/src/playback/camera.h  ·  MMD 相机
//
//  VMD 相机轨 -> Unity 主相机。Cinemachine 会在 RunAfterLateUpdate 之后
//  再写一次相机，所以接管时先把 CinemachineBrain 关掉，退出时恢复。
// ============================================================================

#include <vector>

#include "../mmd/mmd_camera.hpp"
#include "../mmd/mmd_retarget.hpp"

namespace playback {
namespace camera {

struct Anchor {
    bool   valid = false;
    apmmd::Vec3 feetWorldPos{};
    double charYawRad = 0.0;
    double unitMeters = 0.08;
};

// 取主相机、关掉 Cinemachine。失败返回 false（相机功能不可用，不影响骨骼播放）
bool Bind();

// 恢复 Cinemachine
void Release();

bool Bound();
const char* Status();

// 每帧应用；keys 为空或 anchor 无效时什么都不做。
// charRootOffset = 角色"整体平移"在角色自身坐标轴下的位移（米），
// 要不要带着相机一起走由 settings.syncRootOffset 决定。
bool Apply(const std::vector<apmmd::mmd::VmdCameraKey>& keys, double frame,
           const Anchor& anchor, const apmmd::mmd::MmdCameraSettings& settings,
           const apmmd::Vec3& authoredRootDelta, const apmmd::Vec3& appliedRootDelta,
           const apmmd::Vec3& charRootOffset);

} // namespace camera
} // namespace playback
