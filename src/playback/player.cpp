#include "player.h"

#include "camera.h"
#include "music.h"

#include "../core/log.h"
#include "../core/module.h"
#include "../game/entity.h"
#include "../game/skeleton.h"
#include "../game/unity.h"
#include "../il2cpp/api.h"

#include "../mmd/mmd_camera.hpp"
#include "../mmd/mmd_morph_map.hpp"
#include "../mmd/mmd_retarget.hpp"
#include "../mmd/pose_math.hpp"

#include "manual_map_tls.h"

#include <Windows.h>

#include <nlohmann/json.hpp>

#include <atomic>
#include <cmath>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace playback {

namespace {

using apmmd::Quat;
using apmmd::Vec3;
using apmmd::mmd::LoadedMotion;
using apmmd::mmd::MotionAmplitude;
using apmmd::mmd::RetargetOptions;
using apmmd::mmd::TargetSkeletonInput;

enum : int {
    kCmdNone = 0,
    kCmdBind,
    kCmdLoad,
    kCmdPlay,
    kCmdPause,
    kCmdPlayPause,
    kCmdStop,
    kCmdRestart,
    kCmdUnload,
    kCmdSeek,
    kCmdMusicLoad,
    kCmdMusicToggle,
    kCmdCamToggle,
    kCmdCamLoad,
    kCmdCamClear,
};

std::atomic<int>   g_cmd{kCmdNone};
std::atomic<bool>  g_loop{true};
std::atomic<float> g_speed{1.0f};
std::atomic<float> g_amp{1.0f};
std::atomic<int>   g_ref{0};
std::atomic<bool>  g_loading{false};
std::atomic<bool>  g_applying{false};
std::atomic<double> g_seekTo{-1.0};
// 加载期间点了「绑定」：worker 手里是旧骨架快照，等它收工再绑（见 Tick 末尾）
std::atomic<bool>  g_rebindPending{false};

// 整体平移（米，根骨的父空间 = 角色自身坐标轴）。叠在根骨 localPosition 上，
// 和动作自带的根位移相加，互不覆盖。
std::atomic<float> g_offX{0.f};
std::atomic<float> g_offY{0.f};
std::atomic<float> g_offZ{0.f};

// 相机整体平移（米，角色自身坐标轴）+ 是否跟着角色的整体平移走
std::atomic<float> g_camOffX{0.f};
std::atomic<float> g_camOffY{0.f};
std::atomic<float> g_camOffZ{0.f};
std::atomic<bool>  g_camSyncRootOffset{true};

// 共享状态一律用 SRWLOCK 护住；不放需要动态初始化的文件作用域对象
SRWLOCK g_lock = SRWLOCK_INIT;
char    g_loadPath[MAX_PATH * 3] = {};
bool    g_hasTarget = false;
TargetSkeletonInput* g_targetInput = nullptr;
LoadedMotion* g_pending = nullptr;
char    g_pendingError[320] = {};

// 游戏线程独占
game::Skeleton* g_skel = nullptr;
LoadedMotion*   g_motion = nullptr;
double g_frame = 0.0;
bool   g_playing = false;
uint64_t g_boundId = 0;   // 当前绑定的 entityId（0 = 还没绑过）

// 表情
std::vector<apmmd::mmd::MorphTargetSlot>* g_morphSlots = nullptr;    // 受 g_lock 保护
std::vector<apmmd::mmd::MorphBinding>*    g_morphs = nullptr;        // 游戏线程
std::vector<apmmd::mmd::MorphBinding>*    g_pendingMorphs = nullptr;
std::vector<std::string>*                 g_pendingNeutral = nullptr;
std::vector<std::string>*                 g_neutralShapes = nullptr;
std::atomic<bool> g_zeroNeutral{false};
std::atomic<bool> g_expressions{true};

// 音乐
char g_musicPath[MAX_PATH * 3] = {};
std::atomic<bool> g_musicMuted{false};
std::atomic<int>  g_musicVolume{80};
bool   g_musicOpen = false;
int    g_musicAppliedVolume = -1;
bool   g_musicAppliedMuted = false;
double g_musicPos = 0.0;
double g_musicPosAge = 0.0;
double g_musicLastSync = 0.0;

// 相机
std::atomic<bool> g_camEnabled{false};
apmmd::mmd::MmdCameraSettings g_camSettings{};

// 独立相机轨（*_camera.vmd）；为空时退回动作文件内嵌的相机通道
std::vector<apmmd::mmd::VmdCameraKey>* g_camKeys = nullptr;      // 游戏线程
std::vector<apmmd::mmd::VmdCameraKey>* g_pendingCam = nullptr;   // 受 g_lock 保护
char g_camPath[MAX_PATH * 3] = {};
char g_camName[160] = {};

// 快照
SRWLOCK g_snapLock = SRWLOCK_INIT;
Snapshot g_snap;

const char* ReferenceFileName(int preset) {
    switch (preset) {
    case 1: return "reference-miku-unity.json";
    case 2: return "reference-endfield-standard-a.json";
    default: return "reference-pmx.json";
    }
}

// UTF-8 -> filesystem::path。
// 不能直接 std::filesystem::path(const std::string&)：Windows 上那会按 ANSI
// 代码页解释，UTF-8 的日文/中文目录名是非法序列，构造时直接抛 system_error。
std::filesystem::path PathFromUtf8(const char* utf8) {
    if (!utf8 || !utf8[0]) return std::filesystem::path();
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (n <= 0) return std::filesystem::path();
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w.data(), n);
    return std::filesystem::path(w);
}

void TryAutoPairCamera(const std::filesystem::path& motionPath);
void DropMotion();   // 定义在下面；绑定换角色时要用

void WideToUtf8(const std::wstring& w, char* out, size_t cap) {
    if (!out || !cap) return;
    out[0] = 0;
    if (w.empty()) return;
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out, static_cast<int>(cap), nullptr, nullptr);
}

void SetSnapPhase(Phase p, const char* status) {
    AcquireSRWLockExclusive(&g_snapLock);
    g_snap.phase = static_cast<int>(p);
    if (status) strncpy_s(g_snap.status, sizeof(g_snap.status), status, _TRUNCATE);
    ReleaseSRWLockExclusive(&g_snapLock);
}

void SetSnapError(const char* err) {
    APMMD_LOG("[play][err] %s", err ? err : "");
    AcquireSRWLockExclusive(&g_snapLock);
    g_snap.phase = static_cast<int>(Phase::Failed);
    strncpy_s(g_snap.error, sizeof(g_snap.error), err ? err : "", _TRUNCATE);
    ReleaseSRWLockExclusive(&g_snapLock);
}

void WriteBone(int idx, const Quat& q) {
    if (!g_skel) return;
    if (idx < 0 || static_cast<size_t>(idx) >= g_skel->transforms.size()) return;
    void* tf = g_skel->transforms[static_cast<size_t>(idx)];
    if (!tf) return;

    game::Quat uq{};
    uq.x = static_cast<float>(q.x);
    uq.y = static_cast<float>(q.y);
    uq.z = static_cast<float>(q.z);
    uq.w = static_cast<float>(q.w);
    game::SafeSetLocalRotation(tf, uq);
}

void WriteBonePos(int idx, const Vec3& v) {
    if (!g_skel) return;
    if (idx < 0 || static_cast<size_t>(idx) >= g_skel->transforms.size()) return;
    void* tf = g_skel->transforms[static_cast<size_t>(idx)];
    if (!tf) return;

    game::Vec3 p{};
    p.x = static_cast<float>(v.x);
    p.y = static_cast<float>(v.y);
    p.z = static_cast<float>(v.z);
    game::SafeSetLocalPosition(tf, p);
}

// ── 整体平移 ────────────────────────────────────────────────────────────────
// 三个滑条直接叠在根骨（本作是 "Global"）的 localPosition 上，整具模型跟着走。
// 坐标系是根骨的父空间，也就是角色自身：X 左右 / Y 上下 / Z 前后。

Vec3 UserOffset() {
    return Vec3{static_cast<double>(g_offX.load(std::memory_order_relaxed)),
                static_cast<double>(g_offY.load(std::memory_order_relaxed)),
                static_cast<double>(g_offZ.load(std::memory_order_relaxed))};
}

bool UserOffsetActive() {
    return std::fabs(g_offX.load(std::memory_order_relaxed)) > 1e-6f ||
           std::fabs(g_offY.load(std::memory_order_relaxed)) > 1e-6f ||
           std::fabs(g_offZ.load(std::memory_order_relaxed)) > 1e-6f;
}

// 动作自带根位移轨时，根骨位置由 ApplyMotion 统一写（基线 + 根位移 + 用户平移）。
bool RootTrackActive() {
    return g_motion && g_motion->rootBoneIndex >= 0 && !g_motion->rootTranslationsLocal.empty() &&
           g_skel && static_cast<size_t>(g_motion->rootBoneIndex) < g_skel->bones.size();
}

bool g_rootOffsetApplied = false;   // 游戏线程：上一帧有没有写过平移

// 没有根位移轨时，单独写一次「绑定基线 + 用户平移」。
// 归零后还要再写一次基线才能复位，所以这里记一个 applied 标志。
void WriteRootOffset() {
    if (!g_skel) return;

    const bool active = UserOffsetActive();
    if (RootTrackActive()) {
        // 根骨位置由 ApplyMotion 写，这里只同步"是否需要复位"的标志
        g_rootOffsetApplied = active;
        return;
    }

    const int idx = g_skel->rootBoneIndex;
    if (idx < 0 || static_cast<size_t>(idx) >= g_skel->bones.size()) return;
    if (static_cast<size_t>(idx) >= g_skel->transforms.size()) return;
    if (!g_skel->transforms[static_cast<size_t>(idx)]) return;

    if (!active && !g_rootOffsetApplied) return;

    Vec3 pos = g_skel->bones[static_cast<size_t>(idx)].localPos;
    if (active) pos += UserOffset();
    WriteBonePos(idx, pos);
    g_rootOffsetApplied = active;
}

// 相机锚点：角色根骨的世界位置 + 朝向
void ComputeAnchor(camera::Anchor& a) {
    a.valid = false;
    if (!g_skel || g_skel->transforms.empty()) return;

    const int ri = g_skel->rootBoneIndex;
    if (ri < 0 || static_cast<size_t>(ri) >= g_skel->transforms.size()) return;

    void* tf = g_skel->transforms[static_cast<size_t>(ri)];
    if (!tf) return;

    game::Vec3 p{};
    if (!game::SafeGetPosition(tf, p)) return;

    game::Quat q{};
    if (!game::SafeGetRotation(tf, q)) return;

    // 锚点按"没做过整体平移"的位置算：相机的 XYZ 滑条和"同步角色整体平移"
    // 都以此为基准，模型挪开后要不要跟着走由那个勾选框决定。
    // 平移写在根骨的父空间（就是角色根），用父节点的世界旋转换算回世界空间。
    Vec3 anchorPos{p.x, p.y, p.z};
    if (UserOffsetActive()) {
        if (void* parentTf = game::SafeGetParent(tf)) {
            game::Quat pq{};
            if (game::SafeGetRotation(parentTf, pq)) {
                const apmmd::Quat parentRot{static_cast<double>(pq.w), static_cast<double>(pq.x),
                                            static_cast<double>(pq.y), static_cast<double>(pq.z)};
                anchorPos -= parentRot.Normalized().Rotate(UserOffset());
            }
        }
    }

    // forward = q * (0,0,1)
    const double x = q.x, y = q.y, z = q.z, w = q.w;
    const double fx = 2.0 * (x * z + w * y);
    const double fz = 1.0 - 2.0 * (x * x + y * y);

    a.feetWorldPos = anchorPos;
    a.charYawRad = std::atan2(fx, fz);
    a.unitMeters = 0.08;
    a.valid = true;
}

void ApplyMotion(const LoadedMotion& mot, double frame) {
    MotionAmplitude amp;
    amp.master = g_amp.load(std::memory_order_relaxed);

    for (const auto& tr : mot.boneTracks) {
        WriteBone(tr.targetBoneIndex, apmmd::mmd::SampleMappedBoneFrame(tr, frame, amp));
    }

    for (int idx : mot.rigidHoldBones) {
        if (!g_skel || idx < 0 || static_cast<size_t>(idx) >= g_skel->bones.size()) continue;
        WriteBone(idx, g_skel->bones[static_cast<size_t>(idx)].restLocalRot);
    }

    for (const auto& off : mot.boneOffsetTracks) {
        if (off.frames.empty()) continue;
        WriteBonePos(off.targetBoneIndex, apmmd::mmd::SampleVec3Track(off.frames, frame));
    }

    if (mot.rootBoneIndex >= 0 && !mot.rootTranslationsLocal.empty() && g_skel &&
        static_cast<size_t>(mot.rootBoneIndex) < g_skel->bones.size()) {
        const Vec3 base = g_skel->bones[static_cast<size_t>(mot.rootBoneIndex)].localPos;
        const Vec3 t = apmmd::mmd::SampleVec3Track(mot.rootTranslationsLocal, frame);
        const Vec3 off = UserOffset();
        WriteBonePos(mot.rootBoneIndex,
                     Vec3{base.x + t.x + off.x, base.y + t.y + off.y, base.z + t.z + off.z});
    }
}

void ApplyMorphs(const LoadedMotion& mot, double frame) {
    if (!g_expressions.load(std::memory_order_relaxed)) return;
    if (!g_morphs || g_morphs->empty() || !g_skel) return;

    for (const auto& b : *g_morphs) {
        if (b.trackIndex >= mot.morphTracks.size()) continue;
        if (b.smrIndex < 0 || static_cast<size_t>(b.smrIndex) >= g_skel->smrs.size()) continue;

        float w = apmmd::mmd::SampleMorphTrack(mot.morphTracks[b.trackIndex], frame) * b.scale * 100.0f;
        if (!(w > 0.f)) w = 0.f;
        if (w > 100.f) w = 100.f;
        game::SafeSetBlendShapeWeight(g_skel->smrs[static_cast<size_t>(b.smrIndex)], b.shapeIndex, w);
    }
}

// 表情槽位里那些"默认脸"形状：播放表情时归零，否则会和 mouth_a 之类叠加
void ZeroNeutralShapes() {
    if (!g_skel || !g_neutralShapes) return;
    for (const auto& name : *g_neutralShapes) {
        for (const auto& slot : g_skel->morphSlots) {
            if (slot.name == name && slot.smrIndex >= 0 &&
                static_cast<size_t>(slot.smrIndex) < g_skel->smrs.size()) {
                game::SafeSetBlendShapeWeight(g_skel->smrs[static_cast<size_t>(slot.smrIndex)],
                                              slot.shapeIndex, 0.f);
            }
        }
    }
}

// ── Worker：解析 + 重定向 ───────────────────────────────────────────────────
void BuildMorphBindings(const std::filesystem::path& mapPath,
                        const std::vector<apmmd::mmd::MorphTargetSlot>& slots,
                        const std::vector<apmmd::mmd::VmdMorphTrack>& tracks,
                        std::vector<apmmd::mmd::MorphBinding>& out,
                        std::vector<std::string>& neutral) {
    out.clear();
    neutral.clear();
    if (mapPath.empty() || slots.empty() || tracks.empty()) return;

    std::ifstream in(mapPath, std::ios::binary);
    if (!in.is_open()) {
        APMMD_LOG("[play] morph map open failed");
        return;
    }

    nlohmann::json doc = nlohmann::json::parse(in, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
        APMMD_LOG("[play] morph map parse failed");
        return;
    }

    if (doc.contains("neutral") && doc["neutral"].is_array()) {
        for (const auto& n : doc["neutral"]) {
            if (n.is_string()) neutral.push_back(n.get<std::string>());
        }
    }
    if (!doc.contains("morphs") || !doc["morphs"].is_array()) return;

    const auto& table = doc["morphs"];
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        const std::string& mmdName = tracks[ti].name;

        for (const auto& entry : table) {
            if (!entry.is_object()) continue;
            if (entry.value("mmd", std::string{}) != mmdName) continue;

            const float scale = entry.value("scale", 1.0f);
            if (entry.contains("targets") && entry["targets"].is_array()) {
                for (const auto& t : entry["targets"]) {
                    if (!t.is_string()) continue;
                    const std::string target = t.get<std::string>();
                    for (const auto& slot : slots) {
                        if (slot.name == target) {
                            apmmd::mmd::MorphBinding b;
                            b.trackIndex = ti;
                            b.smrIndex = slot.smrIndex;
                            b.shapeIndex = slot.shapeIndex;
                            b.scale = scale;
                            out.push_back(b);
                        }
                    }
                }
            }
            break;  // 一条 VMD 轨道只认第一条匹配
        }
    }
}

DWORD WINAPI LoadThreadImpl(LPVOID) {
    apmmd_mm::EnsureTlsForCurrentThread(core::SelfModule());

    char path[MAX_PATH * 3] = {};
    {
        AcquireSRWLockShared(&g_lock);
        strncpy_s(path, sizeof(path), g_loadPath, _TRUNCATE);
        ReleaseSRWLockShared(&g_lock);
    }

    APMMD_LOG("[play] load start: path='%s'", path);
    APMMD_LOG("[play] module dir='%s'", core::ModuleDirectory());

    if (!path[0]) {
        g_loading.store(false);
        SetSnapError("没有指定动作文件：先在输入框填路径，或用下面的文件浏览器选");
        return 0;
    }

    // 目标骨架快照
    TargetSkeletonInput target;
    {
        AcquireSRWLockShared(&g_lock);
        if (g_targetInput) target = *g_targetInput;
        ReleaseSRWLockShared(&g_lock);
    }
    if (target.bones.empty()) {
        g_loading.store(false);
        SetSnapError("没有骨架快照，先绑定角色");
        return 0;
    }

    SetSnapPhase(Phase::Loading, "解析动作…");
    APMMD_LOG("[play] target bones=%zu", target.bones.size());

    apmmd::mmd::VmdDocument vmd;
    std::string err;

    const std::string spath(path);
    const bool isVpd = spath.size() > 4 &&
                       (_stricmp(spath.c_str() + spath.size() - 4, ".vpd") == 0);
    const std::filesystem::path fspath = PathFromUtf8(path);
    {
        std::error_code ec;
        const auto sz = std::filesystem::file_size(fspath, ec);
        APMMD_LOG("[play] fs path ok, vpd=%d size=%llu err=%d", static_cast<int>(isVpd),
                  ec ? 0ULL : static_cast<unsigned long long>(sz), ec ? 1 : 0);
    }

    const bool parsed = isVpd ? apmmd::mmd::ParseVpdFile(fspath, vmd, err)
                              : apmmd::mmd::ParseVmdFile(fspath, vmd, err);
    if (!parsed) {
        g_loading.store(false);
        char msg[320];
        _snprintf_s(msg, _TRUNCATE, "解析失败: %s", err.c_str());
        SetSnapError(msg);
        return 0;
    }

    APMMD_LOG("[play] parsed: boneTracks=%zu morph=%zu camera=%zu maxBoneFrame=%u",
              vmd.boneTracks.size(), vmd.morphTracks.size(), vmd.cameraKeys.size(),
              vmd.maxBoneFrame);

    // 独立相机 VMD 自动配对
    TryAutoPairCamera(fspath);

    // 参考骨架
    char refPath[MAX_PATH * 3] = {};
    const char* refName = ReferenceFileName(g_ref.load());
    core::FindAsset(refName, refPath, sizeof(refPath));
    APMMD_LOG("[play] reference asset '%s' -> '%s'", refName, refPath);

    if (!refPath[0]) {
        g_loading.store(false);
        char msg[320];
        _snprintf_s(msg, _TRUNCATE, "找不到参考骨架 %s（应放在 apmmd.dll 同级的 assets\\ 下）", refName);
        SetSnapError(msg);
        return 0;
    }

    apmmd::mmd::ReferenceSkeleton ref;
    if (!apmmd::mmd::LoadReferenceSkeletonFile(PathFromUtf8(refPath), ref, err)) {
        g_loading.store(false);
        char msg[320];
        _snprintf_s(msg, _TRUNCATE, "参考骨架加载失败 (%s): %s", refPath, err.c_str());
        SetSnapError(msg);
        return 0;
    }

    SetSnapPhase(Phase::Loading, "重定向中…");

    RetargetOptions opt;
    opt.fps = 30.0;
    opt.ikMode = apmmd::mmd::IkMode::FollowMotion;
    opt.hipOnPelvis = true;
    opt.feetAnchor = false;
    opt.targetLegIk = true;

    LoadedMotion* motion = new LoadedMotion();
    if (!apmmd::mmd::BuildUnityMotion(vmd, ref, target, opt, *motion, err)) {
        delete motion;
        g_loading.store(false);
        char msg[320];
        _snprintf_s(msg, _TRUNCATE, "重定向失败: %s", err.c_str());
        SetSnapError(msg);
        return 0;
    }
    motion->sourcePath = path;
    if (motion->displayName.empty()) {
        const size_t slash = spath.find_last_of("\\/");
        motion->displayName = (slash == std::string::npos) ? spath : spath.substr(slash + 1);
    }

    APMMD_LOG("[play] retarget ok: %s frames=%u fps=%.1f mapped=%u roles=%u",
              motion->displayName.c_str(), motion->frameCount, motion->fps,
              motion->mappedBoneCount, motion->matchedTargetRoles);
    {
        std::string names;
        for (size_t i = 0; i < motion->boneTracks.size() && i < 80; ++i) {
            if (!names.empty()) names += ',';
            names += motion->boneTracks[i].targetBoneName;
        }
        APMMD_LOG("[play] mapped bones: %s", names.c_str());
        if (!motion->missingSummary.empty()) {
            APMMD_LOG("[play] missing: %s", motion->missingSummary.c_str());
        }
    }
    {
        int fingerTracks = 0;
        int animated = 0;
        for (const auto& tr : vmd.boneTracks) {
            if (tr.name.find("指") == std::string::npos) continue;  // i18n-data
            ++fingerTracks;
            for (const auto& k : tr.keys) {
                double w = std::fabs(static_cast<double>(k.rotation.w));
                if (w > 1.0) w = 1.0;
                if (2.0 * std::acos(w) > 0.05) {
                    ++animated;
                    break;
                }
            }
        }
        APMMD_LOG("[play] vmd finger tracks=%d with-animation=%d", fingerTracks, animated);
    }
    {
        std::string line;
        int shown = 0;
        for (const auto& t : motion->boneTracks) {
            if (shown >= 6) break;
            if (t.targetBoneName.find("Finger") == std::string::npos) continue;
            if (t.frames.empty()) continue;

            const apmmd::Quat d = (t.restLocalRot.Conjugate() * t.frames[0]).Normalized();
            double w = std::fabs(d.w);
            if (w > 1.0) w = 1.0;
            const double ang = 2.0 * std::acos(w) * 57.29577951308232;

            char buf[128];
            _snprintf_s(buf, _TRUNCATE, "%s=%.1f ", t.targetBoneName.c_str(), ang);
            line += buf;
            ++shown;
        }
        APMMD_LOG("[play] finger delta @frame0: %s", line.c_str());
    }

    // 表情绑定
    std::vector<apmmd::mmd::MorphBinding> bindings;
    std::vector<std::string> neutral;
    {
        std::vector<apmmd::mmd::MorphTargetSlot> slots;
        AcquireSRWLockShared(&g_lock);
        if (g_morphSlots) slots = *g_morphSlots;
        ReleaseSRWLockShared(&g_lock);

        char mapPath[MAX_PATH * 3] = {};
        core::FindAsset("azur_morph_map.json", mapPath, sizeof(mapPath));
        APMMD_LOG("[play] morph map '%s' slots=%zu tracks=%zu", mapPath, slots.size(),
                  vmd.morphTracks.size());
        BuildMorphBindings(PathFromUtf8(mapPath), slots, vmd.morphTracks, bindings, neutral);
        APMMD_LOG("[play] morph bindings=%zu neutral=%zu", bindings.size(), neutral.size());
    }

    {
        AcquireSRWLockExclusive(&g_lock);
        delete g_pending;
        g_pending = motion;
        g_pendingError[0] = 0;

        if (!g_pendingMorphs) g_pendingMorphs = new std::vector<apmmd::mmd::MorphBinding>();
        *g_pendingMorphs = std::move(bindings);

        if (!g_pendingNeutral) g_pendingNeutral = new std::vector<std::string>();
        *g_pendingNeutral = std::move(neutral);

        ReleaseSRWLockExclusive(&g_lock);
    }

    g_loading.store(false);
    SetSnapPhase(Phase::Ready, "已就绪，按播放");
    return 0;
}

// Worker 线程里任何 C++ 异常都不能跑出去 —— 未捕获异常会 std::terminate 掉整个游戏。
// 典型来源：std::filesystem::path 从非 ASCII 的 std::string 构造。
DWORD WINAPI LoadThread(LPVOID) {
    try {
        return LoadThreadImpl(nullptr);
    } catch (const std::exception& e) {
        APMMD_LOG("[play] exception: %s", e.what());
        SetSnapError(e.what());
    } catch (...) {
        APMMD_LOG("[play] unknown exception");
        SetSnapError("加载时抛了未知 C++ 异常");
    }
    g_loading.store(false);
    return 0;
}

// ── 相机轨加载 ──────────────────────────────────────────────────────────────
DWORD WINAPI CamLoadThreadImpl(LPVOID) {
    char path[MAX_PATH * 3] = {};
    {
        AcquireSRWLockShared(&g_lock);
        strncpy_s(path, sizeof(path), g_camPath, _TRUNCATE);
        ReleaseSRWLockShared(&g_lock);
    }

    APMMD_LOG("[cam] load start: '%s'", path);
    if (!path[0]) {
        g_loading.store(false);
        SetSnapError("没有指定相机文件");
        return 0;
    }

    apmmd::mmd::VmdDocument doc;
    std::string err;
    if (!apmmd::mmd::ParseVmdFile(PathFromUtf8(path), doc, err)) {
        g_loading.store(false);
        char msg[320];
        _snprintf_s(msg, _TRUNCATE, "相机 VMD 解析失败: %s", err.c_str());
        SetSnapError(msg);
        return 0;
    }

    APMMD_LOG("[cam] parsed cameraKeys=%zu", doc.cameraKeys.size());
    if (doc.cameraKeys.empty()) {
        g_loading.store(false);
        SetSnapError("这个 VMD 里没有相机关键帧");
        return 0;
    }

    {
        const std::string sp(path);
        const size_t slash = sp.find_last_of("\\/");
        const char* base = (slash == std::string::npos) ? path : path + slash + 1;

        AcquireSRWLockExclusive(&g_lock);
        if (!g_pendingCam) g_pendingCam = new std::vector<apmmd::mmd::VmdCameraKey>();
        *g_pendingCam = std::move(doc.cameraKeys);
        strncpy_s(g_camName, sizeof(g_camName), base, _TRUNCATE);
        ReleaseSRWLockExclusive(&g_lock);
    }

    g_loading.store(false);
    SetSnapPhase(Phase::Ready, "相机已加载");
    return 0;
}
DWORD WINAPI CamLoadThread(LPVOID) {
    try {
        return CamLoadThreadImpl(nullptr);
    } catch (const std::exception& e) {
        APMMD_LOG("[cam] exception: %s", e.what());
        SetSnapError(e.what());
    } catch (...) {
        APMMD_LOG("[cam] unknown exception");
        SetSnapError("相机加载时抛了未知异常");
    }
    g_loading.store(false);
    return 0;
}

// 同目录 / 一级子目录下找 <stem>_camera.vmd（MMD 常见命名）
void TryAutoPairCamera(const std::filesystem::path& motionPath) {
    bool haveCam = false;
    {
        AcquireSRWLockShared(&g_lock);
        haveCam = (g_pendingCam && !g_pendingCam->empty());
        ReleaseSRWLockShared(&g_lock);
    }
    if (haveCam) return;

    std::error_code ec;
    const std::wstring stem = motionPath.stem().wstring();
    const std::filesystem::path dir = motionPath.parent_path();

    std::filesystem::path candidates[8];
    size_t candidateCount = 0;

    auto push = [&](const std::filesystem::path& p) {
        if (candidateCount < 8) candidates[candidateCount++] = p;
    };

    // 1) 同目录
    push(dir / (stem + L"_camera.vmd"));

    // 2) 一级子目录（很多配布把相机单独放一个文件夹）
    std::error_code iterEc;
    std::filesystem::directory_iterator it(dir, iterEc);
    if (!iterEc) {
        for (const auto& entry : it) {
            std::error_code stEc;
            if (!entry.is_directory(stEc) || stEc) continue;
            push(entry.path() / (stem + L"_camera.vmd"));
        }
    }

    // 3) 子目录里任意 *_camera.vmd
    std::filesystem::directory_iterator it2(dir, iterEc);
    if (!iterEc) {
        for (const auto& entry : it2) {
            std::error_code stEc;
            if (!entry.is_directory(stEc) || stEc) continue;
            std::error_code subEc;
            std::filesystem::directory_iterator sub(entry.path(), subEc);
            if (subEc) continue;
            for (const auto& f : sub) {
                std::error_code fEc;
                if (!f.is_regular_file(fEc) || fEc) continue;
                const std::wstring name = f.path().filename().wstring();
                if (name.size() > 11 &&
                    _wcsicmp(name.c_str() + name.size() - 11, L"_camera.vmd") == 0) {
                    push(f.path());
                    break;
                }
            }
        }
    }

    for (size_t i = 0; i < candidateCount; ++i) {
        std::error_code exEc;
        if (!std::filesystem::exists(candidates[i], exEc) || exEc) continue;

        apmmd::mmd::VmdDocument camDoc;
        std::string cerr;
        if (!apmmd::mmd::ParseVmdFile(candidates[i], camDoc, cerr) || camDoc.cameraKeys.empty())
            continue;

        const size_t keys = camDoc.cameraKeys.size();
        char pathUtf8[MAX_PATH * 3] = {};
        WideToUtf8(candidates[i].wstring(), pathUtf8, sizeof(pathUtf8));

        {
            AcquireSRWLockExclusive(&g_lock);
            if (!g_pendingCam) g_pendingCam = new std::vector<apmmd::mmd::VmdCameraKey>();
            *g_pendingCam = std::move(camDoc.cameraKeys);
            WideToUtf8(candidates[i].filename().wstring(), g_camName, sizeof(g_camName));
            ReleaseSRWLockExclusive(&g_lock);
        }
        APMMD_LOG("[cam] auto-paired camera: %s (%zu keys)", pathUtf8, keys);
        return;
    }

    APMMD_LOG("[cam] no sibling camera found next to the motion");
}

// ── 绑定 ────────────────────────────────────────────────────────────────────
bool BindCharacter() {
    // 后台还在重定向时换骨架：worker 手里是旧骨架快照，装回来的动作骨索引会
    // 跟新骨架对不上。记下来，等它收工后由 Tick 补绑（在 AdoptPending 之前）。
    if (g_loading.load(std::memory_order_acquire)) {
        g_rebindPending.store(true, std::memory_order_release);
        SetSnapPhase(Phase::Loading, "加载完成后自动重新绑定…");
        APMMD_LOG("[skel] bind deferred until the load finishes");
        return false;
    }

    SetSnapPhase(Phase::Binding, "采集骨架…");

    // 必须先解析 Unity 类，否则 SkinnedMeshesOf 拿不到 g_unity.ready
    if (!game::InitUnity()) {
        SetSnapError("Unity 类没找到（il2cpp 还没就绪？）");
        return false;
    }

    std::vector<game::EntityRef> entities;
    game::CollectEntities(entities, 400);
    const int pick = game::PickPlayerEntity(entities);
    if (pick < 0) {
        // 有显式选择时 PickPlayerEntity 只认那一个：找不到就是它不在了
        if (game::SelectedTargetId() != 0) {
            SetSnapError("选中的角色不在实体表里了（下拉框里重新选一个）");
        } else {
            SetSnapError("实体表里没有可用角色");
        }
        return false;
    }

    game::EntityRef& ref = entities[static_cast<size_t>(pick)];
    if (!ref.transform) {
        SetSnapError("角色没有 Transform");
        return false;
    }

    // 先采到临时对象：采集失败时旧骨架和旧动作还能继续用
    game::Skeleton fresh;
    if (!game::BuildSkeleton(ref.transform, ref.name, fresh)) {
        SetSnapError("骨架采集失败（详见日志）");
        return false;
    }

    // 换人了（或骨数变了）：旧动作的骨索引属于旧骨架，继续写只会写错骨。
    // 正在播的动作和 worker 刚装好、还没被 AdoptPending 采纳的那份都要丢掉，
    // 绑定成功后按原路径重新加载一次。
    const size_t prevBones = g_skel ? g_skel->bones.size() : 0;
    const bool targetChanged = (ref.id != g_boundId || fresh.bones.size() != prevBones);
    bool reloadMotion = false;
    if (targetChanged) {
        bool hadMotion = false;
        if (g_motion) {
            APMMD_LOG("[skel] target changed (%llu -> %llu), dropping stale motion",
                      static_cast<unsigned long long>(g_boundId),
                      static_cast<unsigned long long>(ref.id));
            DropMotion();
            hadMotion = true;
        }

        AcquireSRWLockExclusive(&g_lock);
        if (g_pending) {
            delete g_pending;
            g_pending = nullptr;
            hadMotion = true;
        }
        reloadMotion = hadMotion && (g_loadPath[0] != 0);
        ReleaseSRWLockExclusive(&g_lock);
    }

    if (!g_skel) g_skel = new game::Skeleton();
    *g_skel = std::move(fresh);
    g_boundId = ref.id;

    TargetSkeletonInput input;
    input.targetName = ref.name;
    input.rootBoneIndex = g_skel->rootBoneIndex;
    input.goToRootParentRot = apmmd::Quat{
        static_cast<double>(g_skel->goToRootParentRot.w),
        static_cast<double>(g_skel->goToRootParentRot.x),
        static_cast<double>(g_skel->goToRootParentRot.y),
        static_cast<double>(g_skel->goToRootParentRot.z)};
    input.bones = g_skel->bones;

    {
        AcquireSRWLockExclusive(&g_lock);
        if (!g_targetInput) g_targetInput = new TargetSkeletonInput();
        *g_targetInput = std::move(input);
        if (!g_morphSlots) g_morphSlots = new std::vector<apmmd::mmd::MorphTargetSlot>();
        *g_morphSlots = g_skel->morphSlots;
        g_hasTarget = true;
        ReleaseSRWLockExclusive(&g_lock);
    }

    APMMD_LOG("[skel] bound id=%llu type=%d name='%s' morph slots=%zu",
              static_cast<unsigned long long>(ref.id), ref.type, ref.name.c_str(),
              g_skel->morphSlots.size());

    AcquireSRWLockExclusive(&g_snapLock);
    g_snap.bound = true;
    strncpy_s(g_snap.targetName, sizeof(g_snap.targetName), ref.name.c_str(), _TRUNCATE);
    g_snap.boneCount = static_cast<int>(g_skel->bones.size());
    g_snap.bindPoseCount = g_skel->bindPoseCount;
    ReleaseSRWLockExclusive(&g_snapLock);

    // 候选表里的“已选/不在场”跟着刷新一次（换了角色后 UI 要显示新的目标）
    game::RequestTargetScan();

    char msg[160];
    _snprintf_s(msg, _TRUNCATE, "已绑定 %s：%zu 骨 / bind %d",
                ref.name.empty() ? "角色" : ref.name.c_str(), g_skel->bones.size(),
                g_skel->bindPoseCount);
    SetSnapPhase(Phase::Ready, msg);

    // 下一帧 Tick 处理：用新骨架把刚丢掉的动作重新重定向一遍
    if (reloadMotion) {
        APMMD_LOG("[skel] reloading motion for the new target");
        g_cmd.store(kCmdLoad, std::memory_order_release);
    }
    return true;
}

void DropMotion() {
    if (g_motion) {
        delete g_motion;
        g_motion = nullptr;
    }
    g_playing = false;
    g_frame = 0.0;
    AcquireSRWLockExclusive(&g_snapLock);
    g_snap.motionName[0] = 0;
    g_snap.missing[0] = 0;
    g_snap.frameCount = 0;
    g_snap.frame = 0.0;
    g_snap.mappedBones = 0;
    g_snap.matchedRoles = 0;
    g_snap.rigidHold = 0;
    g_snap.playing = false;
    ReleaseSRWLockExclusive(&g_snapLock);
}

void AdoptPending() {
    LoadedMotion* incoming = nullptr;
    AcquireSRWLockExclusive(&g_lock);
    incoming = g_pending;
    g_pending = nullptr;
    ReleaseSRWLockExclusive(&g_lock);

    if (!incoming) return;

    DropMotion();
    g_motion = incoming;

    // 表情绑定
    if (!g_morphs) g_morphs = new std::vector<apmmd::mmd::MorphBinding>();
    if (!g_neutralShapes) g_neutralShapes = new std::vector<std::string>();
    {
        AcquireSRWLockExclusive(&g_lock);
        if (g_pendingMorphs) *g_morphs = *g_pendingMorphs;
        if (g_pendingNeutral) *g_neutralShapes = *g_pendingNeutral;
        ReleaseSRWLockExclusive(&g_lock);
    }
    if (g_zeroNeutral.load(std::memory_order_relaxed)) ZeroNeutralShapes();

    AcquireSRWLockExclusive(&g_snapLock);
    strncpy_s(g_snap.motionName, sizeof(g_snap.motionName), incoming->displayName.c_str(), _TRUNCATE);
    strncpy_s(g_snap.missing, sizeof(g_snap.missing), incoming->missingSummary.c_str(), _TRUNCATE);
    g_snap.frameCount = incoming->frameCount;
    g_snap.fps = incoming->fps;
    g_snap.mappedBones = static_cast<int>(incoming->mappedBoneCount);
    g_snap.matchedRoles = static_cast<int>(incoming->matchedTargetRoles);
    g_snap.rigidHold = static_cast<int>(incoming->rigidHoldBones.size());
    g_snap.phase = static_cast<int>(Phase::Ready);
    ReleaseSRWLockExclusive(&g_snapLock);
}

// 相机轨和动作是两条独立通道：只加载相机（没有新动作）时也必须被采纳。
// 早先写在 AdoptPending 里，会被 "没有 pending motion 就 return" 挡掉。
void AdoptPendingCamera() {
    bool has = false;
    {
        AcquireSRWLockShared(&g_lock);
        has = (g_pendingCam && !g_pendingCam->empty());
        ReleaseSRWLockShared(&g_lock);
    }
    if (!has) return;

    size_t count = 0;
    AcquireSRWLockExclusive(&g_lock);
    if (g_pendingCam && !g_pendingCam->empty()) {
        if (!g_camKeys) g_camKeys = new std::vector<apmmd::mmd::VmdCameraKey>();
        *g_camKeys = std::move(*g_pendingCam);
        g_pendingCam->clear();
        count = g_camKeys->size();
    }
    ReleaseSRWLockExclusive(&g_lock);

    APMMD_LOG("[cam] adopted camera track: %zu keys", count);
}

// 播放 / 暂停的实体动作。UI 按钮和快捷键（P）都走这里，
// 保证"按当前帧给音乐定位"只有一套算法。
void DoPlay() {
    g_playing = true;
    SetSnapPhase(Phase::Playing, "播放中");
    if (g_musicOpen) {
        const double fps = (g_motion && g_motion->fps > 1e-3) ? g_motion->fps : 30.0;
        music::Play(g_frame / fps);
    }
}

void DoPause() {
    g_playing = false;
    if (g_motion) SetSnapPhase(Phase::Paused, "已暂停");
    if (g_musicOpen) music::Pause();
}

} // namespace

void RequestBind() {
    g_cmd.store(kCmdBind, std::memory_order_release);
}

void RequestLoad(const char* utf8Path) {
    if (utf8Path && utf8Path[0]) {
        AcquireSRWLockExclusive(&g_lock);
        strncpy_s(g_loadPath, sizeof(g_loadPath), utf8Path, _TRUNCATE);
        ReleaseSRWLockExclusive(&g_lock);
    }
    g_cmd.store(kCmdLoad, std::memory_order_release);
}

void RequestPlay() {
    g_cmd.store(kCmdPlay, std::memory_order_release);
}

void RequestPause() {
    g_cmd.store(kCmdPause, std::memory_order_release);
}

// 快捷键 P：播放 / 暂停切换。判定在游戏线程做，避免渲染线程拿过期快照来回抖。
void RequestPlayPause() {
    g_cmd.store(kCmdPlayPause, std::memory_order_release);
}

// 快捷键 O：回到开头并播放
void RequestRestart() {
    g_cmd.store(kCmdRestart, std::memory_order_release);
}

void RequestStop() {
    g_cmd.store(kCmdStop, std::memory_order_release);
}

void RequestUnload() {
    g_cmd.store(kCmdUnload, std::memory_order_release);
}

void RequestSeek(double frame) {
    g_seekTo.store(frame, std::memory_order_release);
    g_cmd.store(kCmdSeek, std::memory_order_release);
}

void SetLoop(bool loop) { g_loop.store(loop); }
void SetSpeed(float speed) { g_speed.store(speed); }
void SetAmplitude(float amp) { g_amp.store(amp); }
void SetReference(int preset) { g_ref.store(preset); }

void SetRootOffset(float x, float y, float z) {
    g_offX.store(x, std::memory_order_relaxed);
    g_offY.store(y, std::memory_order_relaxed);
    g_offZ.store(z, std::memory_order_relaxed);
}

void SetCameraOffset(float x, float y, float z) {
    g_camOffX.store(x, std::memory_order_relaxed);
    g_camOffY.store(y, std::memory_order_relaxed);
    g_camOffZ.store(z, std::memory_order_relaxed);
}

void SetCameraSyncRootOffset(bool on) {
    g_camSyncRootOffset.store(on, std::memory_order_relaxed);
}

void SetExpressions(bool on) { g_expressions.store(on); }
void SetZeroNeutral(bool on) { g_zeroNeutral.store(on); }

// 本作 Finger01 = 小指，默认反序（与 mmd_retarget 的默认值保持一致）
std::atomic<bool> g_fingerReversed{true};

void SetFingerReversed(bool on) {    if (g_fingerReversed.exchange(on) == on) return;

    apmmd::mmd::SetFingerIndexReversed(on);
    APMMD_LOG("[play] finger order reversed = %d, reloading", on ? 1 : 0);

    bool hasPath = false;
    {
        AcquireSRWLockShared(&g_lock);
        hasPath = (g_loadPath[0] != 0);
        ReleaseSRWLockShared(&g_lock);
    }
    if (hasPath) g_cmd.store(kCmdLoad, std::memory_order_release);
}

bool FingerReversed() { return g_fingerReversed.load(); }

std::atomic<bool> g_fingerStraighten{true};

void SetFingerStraighten(bool on) {
    if (g_fingerStraighten.exchange(on) == on) return;

    apmmd::mmd::SetFingerStraighten(on);
    APMMD_LOG("[play] finger straighten = %d, reloading", on ? 1 : 0);

    bool hasPath = false;
    {
        AcquireSRWLockShared(&g_lock);
        hasPath = (g_loadPath[0] != 0);
        ReleaseSRWLockShared(&g_lock);
    }
    if (hasPath) g_cmd.store(kCmdLoad, std::memory_order_release);
}

bool FingerStraighten() { return g_fingerStraighten.load(); }

void RequestMusicLoad(const char* utf8Path) {
    if (utf8Path) {
        AcquireSRWLockExclusive(&g_lock);
        strncpy_s(g_musicPath, sizeof(g_musicPath), utf8Path, _TRUNCATE);
        ReleaseSRWLockExclusive(&g_lock);
    }
    g_cmd.store(kCmdMusicLoad, std::memory_order_release);
}

void RequestMusicToggle() {
    g_cmd.store(kCmdMusicToggle, std::memory_order_release);
}

void SetMusicVolume(int vol) {
    g_musicVolume.store(vol);
}

void SetMusicMuted(bool muted) {
    g_musicMuted.store(muted);
}

void RequestCameraToggle() {
    g_cmd.store(kCmdCamToggle, std::memory_order_release);
}

void RequestCameraLoad(const char* utf8Path) {
    if (utf8Path) {
        AcquireSRWLockExclusive(&g_lock);
        strncpy_s(g_camPath, sizeof(g_camPath), utf8Path, _TRUNCATE);
        ReleaseSRWLockExclusive(&g_lock);
    }
    g_cmd.store(kCmdCamLoad, std::memory_order_release);
}

void RequestCameraClear() {
    g_cmd.store(kCmdCamClear, std::memory_order_release);
}

void SetCameraFollow(bool on) { g_camSettings.followCharacter = on; }
void SetCameraDistanceScale(float s) { g_camSettings.distanceScale = s; }
void SetCameraFovOffset(float deg) { g_camSettings.fovOffsetDeg = deg; }

void Tick(double deltaSeconds) {
    const int cmd = g_cmd.exchange(kCmdNone, std::memory_order_acq_rel);
    switch (cmd) {
    case kCmdBind:
        BindCharacter();
        break;
    case kCmdLoad: {
        bool bound = false;
        {
            AcquireSRWLockShared(&g_lock);
            bound = g_hasTarget;
            ReleaseSRWLockShared(&g_lock);
        }
        if (!bound) {
            SetSnapError("先点「绑定当前角色」");
            break;
        }
        if (g_loading.load()) {
            SetSnapPhase(Phase::Loading, "上一个还在加载…");
            break;
        }
        g_loading.store(true);
        SetSnapPhase(Phase::Loading, "开始加载…");
        HANDLE th = CreateThread(nullptr, 0, LoadThread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
        else {
            g_loading.store(false);
            SetSnapError("创建加载线程失败");
        }
        break;
    }
    case kCmdPlay:
        if (g_motion) DoPlay();
        break;
    case kCmdPause:
        DoPause();
        break;
    // 快捷键 P：没有动作时无事发生，避免在空播放器上误触发
    case kCmdPlayPause:
        if (!g_motion) break;
        if (g_playing) DoPause();
        else           DoPlay();
        break;
    case kCmdStop:
        g_playing = false;
        g_frame = 0.0;
        if (g_motion) SetSnapPhase(Phase::Ready, "已停止");
        if (g_musicOpen) music::Stop();
        break;
    // 快捷键 O：回到 0 帧并直接播，音乐也从 0 重开
    case kCmdRestart:
        if (!g_motion) break;
        g_frame = 0.0;
        DoPlay();
        SetSnapPhase(Phase::Playing, "从头播放");
        break;
    case kCmdUnload:
        DropMotion();
        SetSnapPhase(Phase::Idle, "未加载");
        break;
    case kCmdSeek: {
        const double target = g_seekTo.exchange(-1.0, std::memory_order_acq_rel);
        if (target >= 0.0 && g_motion) {
            const double last = (g_motion->frameCount > 0) ? static_cast<double>(g_motion->frameCount - 1) : 0.0;
            g_frame = (target > last) ? last : target;
            if (g_musicOpen && g_playing) music::Play(g_frame / (g_motion->fps > 1e-3 ? g_motion->fps : 30.0));
        }
        break;
    }
    case kCmdMusicLoad: {
        char path[MAX_PATH * 3] = {};
        {
            AcquireSRWLockShared(&g_lock);
            strncpy_s(path, sizeof(path), g_musicPath, _TRUNCATE);
            ReleaseSRWLockShared(&g_lock);
        }
        if (!path[0]) {
            SetSnapError("没有指定音乐文件");
            break;
        }
        char err[256] = {};
        g_musicOpen = music::Open(path, err, sizeof(err));
        if (g_musicOpen) {
            music::SetVolume(g_musicVolume.load());
            music::SetMuted(g_musicMuted.load());
            APMMD_LOG("[music] loaded %s len=%.1fs", path, music::LengthSeconds());
        } else {
            APMMD_LOG("[music] open failed: %s", err);
        }
        break;
    }
    case kCmdMusicToggle:
        if (g_musicOpen) {
            if (music::IsPlaying()) {
                music::Pause();
            } else if (g_motion) {
                music::Play(g_frame / (g_motion->fps > 1e-3 ? g_motion->fps : 30.0));
            }
        }
        break;
    case kCmdCamToggle:
        if (g_camEnabled.load()) {
            g_camEnabled.store(false);
            camera::Release();
        } else {
            if (camera::Bind()) {
                g_camSettings.enabled = true;
                g_camEnabled.store(true);
            }
        }
        break;
    case kCmdCamLoad: {
        if (g_loading.load()) {
            SetSnapPhase(Phase::Loading, "上一个还在加载…");
            break;
        }
        g_loading.store(true);
        SetSnapPhase(Phase::Loading, "加载相机…");
        HANDLE th = CreateThread(nullptr, 0, CamLoadThread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
        else {
            g_loading.store(false);
            SetSnapError("创建相机加载线程失败");
        }
        break;
    }
    case kCmdCamClear:
        if (g_camKeys) g_camKeys->clear();
        SetSnapPhase(Phase::Ready, "相机轨已清空");
        break;
    default:
        break;
    }

    // 加载期间用户换了目标角色：worker 刚收工，这里把绑定补上。
    // 必须在 AdoptPending 之前 —— 刚装好的那份动作是旧骨架的，别先采纳再丢掉。
    if (g_rebindPending.load(std::memory_order_acquire) &&
        !g_loading.load(std::memory_order_acquire)) {
        g_rebindPending.store(false, std::memory_order_release);
        BindCharacter();
    }

    AdoptPending();
    AdoptPendingCamera();

    // 音量 / 静音：UI 只改原子量，真正的 MCI 调用统一在这里做
    if (g_musicOpen) {
        const int vol = g_musicVolume.load(std::memory_order_relaxed);
        if (vol != g_musicAppliedVolume) {
            music::SetVolume(vol);
            g_musicAppliedVolume = vol;
        }
        const bool muted = g_musicMuted.load(std::memory_order_relaxed);
        if (muted != g_musicAppliedMuted) {
            music::SetMuted(muted);
            g_musicAppliedMuted = muted;
        }
    }

    // 时间轴：动作优先，没有动作时用相机轨自己的长度
    const double tlFps = (g_motion && g_motion->fps > 1e-3) ? g_motion->fps : 30.0;
    double tlLast = 0.0;
    if (g_motion) {
        tlLast = (g_motion->frameCount > 0) ? static_cast<double>(g_motion->frameCount - 1) : 0.0;
    } else if (g_camKeys && !g_camKeys->empty()) {
        tlLast = static_cast<double>(g_camKeys->back().frame);
    }

    if (g_playing && (g_motion || (g_camKeys && !g_camKeys->empty()))) {
        const double speed = static_cast<double>(g_speed.load(std::memory_order_relaxed));
        const double dt = (deltaSeconds > 0.0 && deltaSeconds < 0.5) ? deltaSeconds : 0.0;
        g_frame += dt * tlFps * speed;

        if (g_frame > tlLast) {
            if (g_loop.load(std::memory_order_relaxed)) {
                if (tlLast > 0.0) {
                    g_frame = std::fmod(g_frame, tlLast);
                    if (g_musicOpen) music::Play(0.0);
                }
            } else {
                g_frame = tlLast;
                g_playing = false;
                SetSnapPhase(Phase::Paused, "播放结束");
                if (g_musicOpen) music::Pause();
            }
        }
    }

    if (g_motion) {
        g_applying.store(g_playing || g_frame > 0.0, std::memory_order_relaxed);
        ApplyMotion(*g_motion, g_frame);
        ApplyMorphs(*g_motion, g_frame);
    } else {
        g_applying.store(false, std::memory_order_relaxed);
    }

    // 整体平移：动作没有根位移轨时也要能挪模型
    WriteRootOffset();

    // 相机：独立 *_camera.vmd 优先，否则用动作文件内嵌的相机通道
    {
        const std::vector<apmmd::mmd::VmdCameraKey>* keys = nullptr;
        if (g_camKeys && !g_camKeys->empty()) keys = g_camKeys;
        else if (g_motion && !g_motion->embeddedCameraKeys.empty()) keys = &g_motion->embeddedCameraKeys;

        if (g_camEnabled.load(std::memory_order_relaxed) && keys) {
            if (!camera::Bound() && !camera::Bind()) {
                g_camEnabled.store(false);
            } else {
                camera::Anchor anchor;
                ComputeAnchor(anchor);
                const double camFrame = g_frame * 30.0 / tlFps;

                apmmd::mmd::MmdCameraSettings settings = g_camSettings;
                settings.offsetX = g_camOffX.load(std::memory_order_relaxed);
                settings.offsetY = g_camOffY.load(std::memory_order_relaxed);
                settings.offsetZ = g_camOffZ.load(std::memory_order_relaxed);
                settings.syncRootOffset = g_camSyncRootOffset.load(std::memory_order_relaxed);

                camera::Apply(*keys, camFrame, anchor, settings, Vec3{}, Vec3{}, UserOffset());
            }
        }
    }

    // 音乐软同步：每秒最多查一次位置，漂移超过 0.25s 才重定位
    if (g_musicOpen && g_playing && g_motion) {
        const double want = g_frame / tlFps;

        g_musicPosAge += (deltaSeconds > 0.0 && deltaSeconds < 0.5) ? deltaSeconds : 0.0;
        if (g_musicPosAge >= 1.0) {
            g_musicPosAge = 0.0;
            g_musicPos = music::PositionSeconds();
            const double drift = g_musicPos - want;
            if (std::fabs(drift) > 0.25) {
                music::Play(want);
                APMMD_LOG("[music] resync drift=%.2fs", drift);
            }
        }
        if (!music::IsPlaying()) music::Play(want);
    } else if (g_musicOpen && music::IsPlaying() && !g_playing) {
        music::Pause();
    }

    AcquireSRWLockExclusive(&g_snapLock);
    g_snap.frame = g_frame;
    g_snap.playing = g_playing;
    g_snap.loop = g_loop.load();
    g_snap.speed = g_speed.load();
    g_snap.amplitude = g_amp.load();
    g_snap.rootOffX = g_offX.load(std::memory_order_relaxed);
    g_snap.rootOffY = g_offY.load(std::memory_order_relaxed);
    g_snap.rootOffZ = g_offZ.load(std::memory_order_relaxed);
    g_snap.camOffX = g_camOffX.load(std::memory_order_relaxed);
    g_snap.camOffY = g_camOffY.load(std::memory_order_relaxed);
    g_snap.camOffZ = g_camOffZ.load(std::memory_order_relaxed);
    g_snap.camSyncRootOffset = g_camSyncRootOffset.load(std::memory_order_relaxed);
    g_snap.reference = g_ref.load();
    g_snap.morphBindings = (g_morphs ? static_cast<int>(g_morphs->size()) : 0);
    g_snap.expressions = g_expressions.load();
    g_snap.zeroNeutral = g_zeroNeutral.load();
    g_snap.fingerReversed = g_fingerReversed.load();
    g_snap.fingerStraighten = g_fingerStraighten.load();
    g_snap.musicOpen = g_musicOpen;
    g_snap.musicMuted = g_musicMuted.load();
    g_snap.musicVolume = g_musicVolume.load();
    g_snap.musicLen = g_musicOpen ? music::LengthSeconds() : 0.0;
    g_snap.musicPos = g_musicOpen ? music::PositionSeconds() : 0.0;
    g_snap.camEnabled = g_camEnabled.load();
    g_snap.camBound = camera::Bound();
    g_snap.camKeys = (g_camKeys ? static_cast<int>(g_camKeys->size())
                                : (g_motion ? static_cast<int>(g_motion->embeddedCameraKeys.size()) : 0));
    g_snap.camFromFile = (g_camKeys && !g_camKeys->empty());
    if (g_snap.camFromFile) strncpy_s(g_snap.camName, sizeof(g_snap.camName), g_camName, _TRUNCATE);
    else g_snap.camName[0] = 0;
    ReleaseSRWLockExclusive(&g_snapLock);
}

Snapshot GetSnapshot() {
    AcquireSRWLockShared(&g_snapLock);
    Snapshot s = g_snap;
    ReleaseSRWLockShared(&g_snapLock);
    return s;
}

bool Applying() {
    return g_applying.load(std::memory_order_relaxed);
}

// ── 布料桥接（游戏线程，在 MagicaManager 布料管线入口被调）──────────────────
// 把当前帧姿势重写一遍（不推进时间、不动相机/音乐/表情状态）。
// 用途：布料的 ReadTransformSchedule 在管线里读骨骼世界姿态，MMD 主写入
// 发生在管线之后（gap 探针实测 0.2ms），布料看不到姿势。在管线入口
// （TimeManager.FrameUpdate detour）先重写一次，布料就能采样到 MMD 姿势。
//
// 激励增益 gain（UI 滑条）：
//   gain == 1：原样重写（幂等，与主写入同值）
//   gain != 1：把 MMD 相对 bind 姿态的旋转差放大/收敛 ——
//       delta = mmdRot * bindRest⁻¹（本骨的姿势偏移）
//       写入  = Slerp(bindRest, mmdRot, gain) 的四元数等价形式
//             = SlerpQuat(bindRest, bindRest * delta^gain, 1) 中的
//               delta 用轴角指数缩放（幂四元数）
//   gain>1 头发/裙子获得的惯性输入更大（甩更狠）；gain<1 更收敛。
//   注意：这只影响"布料看到的姿势"，主写入（渲染姿势）不受影响，
//   所以 gain 大时可能出现"身体正常、布料反应过度"的观感 —— 这正是
//   把物理激励与视觉姿势解耦的调参入口。
std::atomic<float> g_clothGain{1.0f};

// delta^gain：轴角分解后对角度取幂。四元数幂（角度缩放）。
__declspec(noinline) Quat QuatPow(const Quat& q, double p) noexcept {
    Quat n = q.Normalized();
    // 与 Identity 夹角
    double d = n.w;
    if (d > 1.0) d = 1.0;
    if (d < -1.0) d = -1.0;
    const double theta = std::acos(d);          // 半角
    if (theta < 1e-6) return n;                 // 近单位 → 幂不变
    const double s = std::sin(p * theta) / std::sin(theta);
    if (!std::isfinite(s)) return Quat::Identity();
    return Quat{std::cos(p * theta), n.x * s, n.y * s, n.z * s}.Normalized();
}

void RewriteCurrentPose() {
    if (!g_motion || !g_applying.load(std::memory_order_relaxed)) return;

    const float gainF = g_clothGain.load(std::memory_order_relaxed);
    if (std::fabs(static_cast<double>(gainF) - 1.0) < 1e-3) {
        // 常规路径：原样重写（幂等）
        ApplyMotion(*g_motion, g_frame);
        return;
    }

    // 增益路径：把每根映射骨的姿势偏移（相对骨架 bind 姿态）取幂后重写。
    // bindRest 来自骨架快照（bones[i].restLocalRot，绑定时的 bind 反算值）。
    const double gain = gainF;
    const LoadedMotion& mot = *g_motion;
    MotionAmplitude amp;
    amp.master = g_amp.load(std::memory_order_relaxed);

    for (const auto& tr : mot.boneTracks) {
        const Quat mmdRot = apmmd::mmd::SampleMappedBoneFrame(tr, g_frame, amp);
        const int idx = tr.targetBoneIndex;
        if (!g_skel || idx < 0 || static_cast<size_t>(idx) >= g_skel->bones.size()) continue;

        const Quat& bindRest = g_skel->bones[static_cast<size_t>(idx)].restLocalRot;
        // delta = bindRest⁻¹ * mmdRot：本骨在 bind 系下的姿势偏移
        const Quat delta = (bindRest.Conjugate() * mmdRot).Normalized();
        const Quat scaled = (bindRest * QuatPow(delta, gain)).Normalized();
        WriteBone(idx, scaled);
    }

    // rigidHold 与位置轨道照抄主写入（这些不是激励源，无需增益）
    for (int idx : mot.rigidHoldBones) {
        if (!g_skel || idx < 0 || static_cast<size_t>(idx) >= g_skel->bones.size()) continue;
        WriteBone(idx, g_skel->bones[static_cast<size_t>(idx)].restLocalRot);
    }
    for (const auto& off : mot.boneOffsetTracks) {
        if (off.frames.empty()) continue;
        WriteBonePos(off.targetBoneIndex, apmmd::mmd::SampleVec3Track(off.frames, g_frame));
    }
}

void SetClothGain(float gain) {
    if (gain < 0.0f) gain = 0.0f;
    if (gain > 10.0f) gain = 10.0f;
    g_clothGain.store(gain, std::memory_order_relaxed);
}

float ClothGain() {
    return g_clothGain.load(std::memory_order_relaxed);
}

// ── 布料探针只读访问（游戏线程语义，只在 frame_tick 里被调）────────────────
const void* const* DebugSkeletonTransforms() {
    return g_skel ? g_skel->transforms.data() : nullptr;
}

size_t DebugSkeletonBoneCount() {
    return g_skel ? g_skel->transforms.size() : 0;
}

const int* DebugRigidHoldIndices() {
    return (g_motion && !g_motion->rigidHoldBones.empty()) ? g_motion->rigidHoldBones.data()
                                                           : nullptr;
}

size_t DebugRigidHoldCount() {
    return g_motion ? g_motion->rigidHoldBones.size() : 0;
}

} // namespace playback
