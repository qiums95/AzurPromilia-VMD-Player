#pragma once
// ============================================================================
//  Dll/src/game/skeleton.h  ·  从游戏角色采集骨架
//
//  流程（全部在游戏线程）：
//    1. 从角色根 Transform 遍历出全部 SkinnedMeshRenderer
//    2. 合并所有 SMR 的 bones[]，按 Transform 指针去重
//    3. 补父链：SMR.bones[] 只是"蒙皮骨表"，没蒙皮的驱动骨（Global / LeftArm /
//       LeftForeArm / LeftUpLeg / LeftLeg …）不在里面。从每根已登记骨往上爬到
//       已登记骨把断链补齐，再拓扑排序成稳定索引
//    4. 读每根骨的 localPosition / localRotation
//    5. 用每个 SMR 的 Mesh.bindposes 反算 bind 局部旋转
//       —— 这一步不能省：角色被捕获时在任意动画姿势，直接拿 live localRotation
//          当基准会让 A-pose 校正和腿 IK 全错。反算不出来的骨退回第 4 步的
//          localRotation（不能填 Identity）
//    6. 算 goToRootParentRot（角色空间 → 根骨父空间），给根位移换空间用
// ============================================================================

#include "unity.h"

#include "../mmd/mmd_morph_map.hpp"
#include "../mmd/mmd_retarget.hpp"

#include <string>
#include <vector>

namespace game {

struct Skeleton {
    bool valid = false;
    std::string targetName;

    int rootBoneIndex = -1;
    Quat goToRootParentRot{};

    std::vector<apmmd::mmd::TargetBoneInput> bones;

    // 只在游戏线程有效；发布给 Worker 前必须清空
    std::vector<void*> transforms;
    std::vector<void*> smrs;

    // 表情槽位（名字 + 索引），发布给 Worker 用来做绑定
    std::vector<apmmd::mmd::MorphTargetSlot> morphSlots;

    int skinnedMeshCount = 0;
    int bindPoseCount = 0;   // 成功反算出 bind 旋转的骨数

    void Clear();
};

// 采集骨架。rootTransform = 角色根（实体表里的 BaseData.transform）
bool BuildSkeleton(void* rootTransform, const std::string& targetName, Skeleton& out);

// 按名字找骨索引（大小写不敏感的子串匹配，取第一个）
int FindBone(const Skeleton& skel, const char* name);

} // namespace game
