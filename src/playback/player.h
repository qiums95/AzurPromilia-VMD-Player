#pragma once
// ============================================================================
//  Dll/src/playback/player.h  ·  MMD 播放器
//
//  线程划分：
//    渲染线程  -> Request*() 只置标志
//    游戏线程  -> Tick()：处理命令、推进时间、写骨骼（Unity 对象只能在这碰）
//    Worker    -> 解析 VMD / 重定向（纯计算，几百毫秒，不能卡游戏线程）
// ============================================================================

#include <cstdint>

namespace playback {

enum class Phase : int {
    Idle = 0,
    Binding,
    Loading,
    Ready,
    Playing,
    Paused,
    Failed,
};

struct Snapshot {
    int   phase = 0;
    bool  bound = false;
    char  targetName[96] = {};   // 当前绑定的角色（实体表里的 configName）
    int   boneCount = 0;
    int   bindPoseCount = 0;
    int   mappedBones = 0;
    int   matchedRoles = 0;
    int   rigidHold = 0;
    int   morphBindings = 0;
    bool  expressions = true;
    bool  zeroNeutral = false;
    bool  fingerReversed = false;
    bool  fingerStraighten = true;
    bool  musicOpen = false;
    bool  musicMuted = false;
    int   musicVolume = 80;
    double musicPos = 0.0;
    double musicLen = 0.0;
    bool  camEnabled = false;
    bool  camBound = false;
    int   camKeys = 0;
    bool  camFromFile = false;
    char  camName[160] = {};
    uint32_t frameCount = 0;
    double frame = 0.0;
    double fps = 30.0;
    float speed = 1.0f;
    float amplitude = 1.0f;
    float rootOffX = 0.f;
    float rootOffY = 0.f;
    float rootOffZ = 0.f;
    float camOffX = 0.f;
    float camOffY = 0.f;
    float camOffZ = 0.f;
    bool  camSyncRootOffset = true;
    bool  loop = true;
    bool  playing = false;
    int   reference = 0;
    char  motionName[160] = {};
    // 重定向时一条主链骨都没匹配上的语义角色（UpperArmL,CalfL,…）。空 = 全命中。
    char  missing[192] = {};
    char  status[320] = {};
    char  error[320] = {};
};

// ── 渲染线程可调 ────────────────────────────────────────────────────────────
void RequestBind();
void RequestLoad(const char* utf8Path);
void RequestPlay();
void RequestPause();
void RequestPlayPause();   // 播放/暂停切换（快捷键 P）
void RequestRestart();     // 回到 0 帧并播放（快捷键 O）
void RequestStop();
void RequestUnload();
void RequestSeek(double frame);

void SetLoop(bool loop);
void SetSpeed(float speed);
void SetAmplitude(float amp);
void SetReference(int preset);

// 整体平移：米，角色自身坐标轴（X 左右 / Y 上下 / Z 前后）。
// 直接叠在根骨 localPosition 上，整具模型跟着走；和动作自带的根位移相加。
void SetRootOffset(float x, float y, float z);

// 相机整体平移：米，角色自身坐标轴。只在"驱动主相机"打开且有待播放的相机轨时生效。
void SetCameraOffset(float x, float y, float z);

// 相机是否跟着角色的"整体平移"一起走（关掉后模型平移、相机不动）
void SetCameraSyncRootOffset(bool on);

// 表情
void SetExpressions(bool on);
void SetZeroNeutral(bool on);

// 手指编号方向（Finger01 = 小指时置 true），会重新加载当前动作
void SetFingerReversed(bool on);
bool FingerReversed();

// 手指静止方向对齐（补偿游戏 bind 手型微曲），会重新加载当前动作
void SetFingerStraighten(bool on);
bool FingerStraighten();

// 音乐
void RequestMusicLoad(const char* utf8Path);
void RequestMusicToggle();
void SetMusicVolume(int vol);
void SetMusicMuted(bool muted);

// 相机
void RequestCameraToggle();
void RequestCameraLoad(const char* utf8Path);
void RequestCameraClear();
void SetCameraFollow(bool on);
void SetCameraDistanceScale(float s);
void SetCameraFovOffset(float deg);

// ── 游戏线程每帧调 ──────────────────────────────────────────────────────────
void Tick(double deltaSeconds);

// ── 任意线程读 ──────────────────────────────────────────────────────────────
Snapshot GetSnapshot();

// 当前动作是否真的在写骨骼
bool Applying();

// ── 布料桥接（游戏线程）─────────────────────────────────────────────────────
// 在 MagicaCloth 布料管线入口被调：把当前帧 MMD 姿势重写（幂等），
// 让布料的骨骼采样能看到 MMD 姿势。不推进时间、不碰相机/音乐/表情。
void RewriteCurrentPose();

// 布料激励增益（0.0~3.0，默认 1.0）：
//   只作用于布料看到的姿势 —— 把 MMD 相对 bind 的旋转偏移按 gain 取幂。
//   gain>1 布料惯性输入更大（头发裙子甩更狠）；gain<1 收敛。
//   渲染姿势不受影响（主写入不变）。
void SetClothGain(float gain);
float ClothGain();

// ── 只读调试访问（游戏线程语义，给布料探针用）──────────────────────────────
// 骨架 Transform 表（未绑定时为 null）
const void* const* DebugSkeletonTransforms();
// 骨架骨数（未绑定为 0）
size_t DebugSkeletonBoneCount();
// rigidHold 索引（当前动作没有则为 null）
const int* DebugRigidHoldIndices();
// rigidHold 数量
size_t DebugRigidHoldCount();

} // namespace playback
