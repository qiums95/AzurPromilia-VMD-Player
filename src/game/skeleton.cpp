#include "skeleton.h"

#include "../core/log.h"
#include "../il2cpp/api.h"
#include "../il2cpp/obj.h"

#include "../mmd/pose_math.hpp"

#include <Windows.h>
#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace game {

void Skeleton::Clear() {
    valid = false;
    targetName.clear();
    rootBoneIndex = -1;
    goToRootParentRot = game::Quat{};
    bones.clear();
    transforms.clear();
    smrs.clear();
    morphSlots.clear();
    skinnedMeshCount = 0;
    bindPoseCount = 0;
}

namespace {

// 注意：game::Quat / game::Mat4 是 Unity 侧的裸布局，
// apmmd::Quat / apmmd::Mat4 是 pose_math 的双精度版。两者不能混用名字。
using M4 = apmmd::Mat4;
using Q4 = apmmd::Quat;
using V3 = apmmd::Vec3;

Q4 ToQ4(const game::Quat& q) {
    return Q4{static_cast<double>(q.w), static_cast<double>(q.x),
              static_cast<double>(q.y), static_cast<double>(q.z)}.Normalized();
}

V3 ToV3(const game::Vec3& v) {
    return V3{static_cast<double>(v.x), static_cast<double>(v.y), static_cast<double>(v.z)};
}

// UnityEngine.Matrix4x4 是列主序 16 float；pose_math 的 Mat4::m[16] 按行主序索引。
M4 FromUnityMat(const game::Mat4& raw) {
    M4 m{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            m.m[r * 4 + c] = raw.m[c * 4 + r];
        }
    }
    return m;
}

} // namespace

bool BuildSkeleton(void* rootTransform, const std::string& targetName, Skeleton& out) {
    out.Clear();
    out.targetName = targetName;

    if (!rootTransform) return false;

    std::vector<void*> smrs;
    SkinnedMeshesOf(rootTransform, smrs, 32);
    out.skinnedMeshCount = static_cast<int>(smrs.size());
    if (smrs.empty()) {
        APMMD_LOG("[skel] no SkinnedMeshRenderer under target");
        return false;
    }

    // 角色根的世界矩阵；求逆得到"世界 -> 角色空间"
    M4 rootInv = M4::Identity();
    game::Mat4 rootL2W{};
    const bool hasRootMat = SafeGetLocalToWorld(rootTransform, rootL2W);
    if (hasRootMat) {
        const M4 r = FromUnityMat(rootL2W);
        if (!r.Inverse(rootInv)) {
            rootInv = M4::Identity();
        }
    }

    std::unordered_map<uintptr_t, int> rawIndex;
    std::vector<void*> rawBones;
    std::vector<int> rawParent;
    std::vector<apmmd::SmrBindPoseSet> smrSets;

    out.smrs = smrs;

    auto RegisterBone = [&](void* tf) -> int {
        const uintptr_t key = reinterpret_cast<uintptr_t>(tf);
        auto it = rawIndex.find(key);
        if (it != rawIndex.end()) return it->second;
        const int idx = static_cast<int>(rawBones.size());
        rawIndex.emplace(key, idx);
        rawBones.push_back(tf);
        rawParent.push_back(-1);
        return idx;
    };

    // 骨架根（本作是 "Global"）不在任何 SMR.bones[] 里，先登记它。
    // 否则下面补父链时每根骨都爬到角色 GameObject 就停了。
    for (void* smr : smrs) {
        if (void* root = SafeGetRootBone(smr)) RegisterBone(root);
    }

    for (size_t si = 0; si < smrs.size(); ++si) {
        void* smr = smrs[si];
        void* boneArr = SafeGetBones(smr);
        if (!boneArr || !il2::g_api.array_length) continue;

        const uint32_t n = il2::g_api.array_length(boneArr);
        if (n == 0 || n > 1024) continue;

        void* mesh = SafeGetSharedMesh(smr);
        void* bindArr = mesh ? SafeGetBindposes(mesh) : nullptr;
        const uint32_t bindCount = (bindArr && il2::g_api.array_length) ? il2::g_api.array_length(bindArr) : 0;

        apmmd::SmrBindPoseSet set;
        set.smrUnderBone = false;

        game::Mat4 smrL2W{};
        if (hasRootMat && SafeGetLocalToWorld(smr, smrL2W)) {
            set.smrInGo = M4::Multiply(rootInv, FromUnityMat(smrL2W));
        } else {
            set.smrInGo = M4::Identity();
        }

        for (uint32_t i = 0; i < n; ++i) {
            void* tf = il2::ReadPtr(il2::ArrayElement(boneArr, i, sizeof(void*)));
            if (!tf) continue;

            const int idx = RegisterBone(tf);

            if (i < bindCount) {
                game::Mat4 bp{};
                if (il2::SafeRead(il2::ArrayElement(bindArr, i, 64), &bp, sizeof(bp))) {
                    set.entries.emplace_back(idx, FromUnityMat(bp));
                }
            }
        }

        if (!set.entries.empty()) smrSets.push_back(std::move(set));

        // 表情槽位：名字 + 索引，给 Worker 做 MMD 表情名绑定
        if (mesh) {
            const int32_t bsCount = SafeGetBlendShapeCount(mesh);
            for (int32_t b = 0; b < bsCount && b < 512; ++b) {
                void* nameObj = SafeGetBlendShapeName(mesh, b);
                std::string bsName = il2::StringToUtf8(nameObj);
                if (bsName.empty()) continue;

                apmmd::mmd::MorphTargetSlot slot;
                slot.smrIndex = static_cast<int>(si);
                slot.shapeIndex = b;
                slot.name = std::move(bsName);
                out.morphSlots.push_back(std::move(slot));
            }
        }
    }

    // SMR.bones[] 只装真正参与蒙皮的 Transform。本作的驱动骨
    // （Global / LeftArm / LeftForeArm / LeftUpLeg / LeftLeg）没有权重，
    // 挂在它们下面的 *Adjust / *Twist 就找不到父级、被当成"根骨"：
    // rest 旋转退化成角色空间、bindpose 反算不出来，手和脚写下去直接翻 180°。
    // 从每根已登记骨往上爬到已登记骨，把中间断掉的链整条补进来
    // （BetterPose 的 LoadSkeletonFromTarget 就是这么做的）。
    {
        const uintptr_t rootKey = reinterpret_cast<uintptr_t>(rootTransform);
        const size_t initialCount = rawBones.size();
        for (size_t i = 0; i < initialCount; ++i) {
            std::vector<void*> bridge;
            void* cur = rawBones[i];
            for (int depth = 0; depth < 32 && rawBones.size() < 1024; ++depth) {
                void* parent = SafeGetParent(cur);
                if (!parent) break;
                const uintptr_t key = reinterpret_cast<uintptr_t>(parent);
                if (key == rootKey) break;   // 爬到角色根就停，绝不把非骨骼节点算进来
                if (rawIndex.find(key) != rawIndex.end()) {
                    for (void* tf : bridge) RegisterBone(tf);
                    break;
                }
                bridge.push_back(parent);
                cur = parent;
            }
        }
    }

    const size_t count = rawBones.size();
    if (count == 0) return false;

    // 父链
    for (size_t i = 0; i < count; ++i) {
        void* parent = SafeGetParent(rawBones[i]);
        if (!parent) continue;
        auto it = rawIndex.find(reinterpret_cast<uintptr_t>(parent));
        if (it != rawIndex.end() && it->second != static_cast<int>(i)) {
            rawParent[i] = it->second;
        }
    }

    // 拓扑排序
    std::vector<size_t> order;
    order.reserve(count);
    std::vector<uint8_t> state(count, 0);
    auto visit = [&](auto&& self, size_t idx) -> void {
        if (state[idx] != 0) return;
        state[idx] = 1;
        const int p = rawParent[idx];
        if (p >= 0 && static_cast<size_t>(p) < count && state[static_cast<size_t>(p)] == 0) {
            self(self, static_cast<size_t>(p));
        }
        state[idx] = 2;
        order.push_back(idx);
    };
    for (size_t i = 0; i < count; ++i) visit(visit, i);

    std::vector<int> rawToSorted(count, -1);
    for (size_t s = 0; s < order.size(); ++s) rawToSorted[order[s]] = static_cast<int>(s);

    // 读姿态
    std::vector<int> parents(count, -1);
    std::vector<std::string> names(count);
    std::vector<V3> localPos(count);
    std::vector<V3> localScale(count, V3{1.0, 1.0, 1.0});
    std::vector<Q4> liveLocalRot(count, Q4::Identity());
    std::vector<M4> rootParentInGo(count, M4::Identity());

    out.transforms.assign(count, nullptr);
    out.bones.assign(count, apmmd::mmd::TargetBoneInput{});

    for (size_t s = 0; s < count; ++s) {
        const size_t raw = order[s];
        void* tf = rawBones[raw];

        out.transforms[s] = tf;
        names[s] = NameOf(tf);
        if (names[s].empty()) names[s] = "Bone_" + std::to_string(s);

        const int rp = rawParent[raw];
        parents[s] = (rp >= 0) ? rawToSorted[static_cast<size_t>(rp)] : -1;

        game::Vec3 lp{};
        game::Quat lr{};
        SafeGetLocalPosition(tf, lp);
        SafeGetLocalRotation(tf, lr);
        localPos[s] = ToV3(lp);
        liveLocalRot[s] = ToQ4(lr);

        out.bones[s].name = names[s];
        out.bones[s].parent = parents[s];
        out.bones[s].localPos = localPos[s];
        out.bones[s].localScale = localScale[s];
    }

    // bindpose 的骨索引从 raw 映射到 sorted
    for (auto& set : smrSets) {
        for (auto& e : set.entries) {
            const int raw = e.first;
            e.first = (raw >= 0 && static_cast<size_t>(raw) < count) ? rawToSorted[static_cast<size_t>(raw)] : -1;
        }
        set.entries.erase(std::remove_if(set.entries.begin(), set.entries.end(),
                                         [](const std::pair<int, M4>& e) { return e.first < 0; }),
                          set.entries.end());
    }

    // bind 局部旋转
    std::vector<Q4> bindRot;
    std::vector<bool> bindRotValid;
    std::vector<V3> bindPos;
    std::vector<bool> bindPosValid;
    apmmd::ComputeBindLocalTransforms(parents, localPos, localScale, rootParentInGo, smrSets,
                                      bindRot, bindRotValid, bindPos, bindPosValid);

    // bindpose 反算不出旋转的骨（父级是没蒙皮的驱动骨，例如
    // LeftArm -> LeftArmAdjust -> LeftArmTwist），退回捕获时的 localRotation。
    // 绝不能填 Identity：本作骨骼的局部静止旋转普遍不是单位四元数
    // （LeftShoulder 就有 177°），填 Identity 等于把整条肢体当场掰 180°。
    int bindOk = 0;
    int fromCapture = 0;
    for (size_t i = 0; i < count; ++i) {
        if (bindRotValid[i]) {
            out.bones[i].hasBindPose = true;
            out.bones[i].restLocalRot = bindRot[i];
            ++bindOk;
        } else {
            out.bones[i].hasBindPose = false;
            out.bones[i].restLocalRot = liveLocalRot[i];
            ++fromCapture;
        }
    }
    out.bindPoseCount = bindOk;

    // 根骨
    int firstRoot = -1;
    for (size_t i = 0; i < count; ++i) {
        if (parents[i] < 0) {
            firstRoot = static_cast<int>(i);
            break;
        }
    }
    out.rootBoneIndex = (firstRoot >= 0) ? firstRoot : 0;

    // goToRootParentRot = 角色世界旋转⁻¹ * 根骨父的世界旋转
    Q4 charRot = Q4::Identity();
    {
        Q4 invRot;
        if (rootInv.ExtractRotation(invRot)) {
            charRot = invRot.Conjugate().Normalized();
        }
    }
    Q4 rootParentRot = Q4::Identity();
    if (out.rootBoneIndex >= 0 && static_cast<size_t>(out.rootBoneIndex) < count) {
        void* rootTf = out.transforms[static_cast<size_t>(out.rootBoneIndex)];
        void* rootParent = SafeGetParent(rootTf);
        if (rootParent) {
            game::Mat4 m{};
            if (SafeGetLocalToWorld(rootParent, m)) {
                Q4 q;
                if (FromUnityMat(m).ExtractRotation(q)) rootParentRot = q;
            }
        }
    }
    const Q4 finalRot = (charRot.Conjugate() * rootParentRot).Normalized();
    out.goToRootParentRot.x = static_cast<float>(finalRot.x);
    out.goToRootParentRot.y = static_cast<float>(finalRot.y);
    out.goToRootParentRot.z = static_cast<float>(finalRot.z);
    out.goToRootParentRot.w = static_cast<float>(finalRot.w);

    out.valid = count > 0 && bindOk > 0;

    APMMD_LOG("[skel] bones=%zu bind=%d captured=%d smrs=%zu root=%d '%s'", count, bindOk,
              fromCapture, smrs.size(), out.rootBoneIndex,
              out.rootBoneIndex >= 0 ? names[static_cast<size_t>(out.rootBoneIndex)].c_str() : "?");
    return out.valid;
}

int FindBone(const Skeleton& skel, const char* name) {
    if (!skel.valid || !name) return -1;
    for (size_t i = 0; i < skel.bones.size(); ++i) {
        if (skel.bones[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

} // namespace game
