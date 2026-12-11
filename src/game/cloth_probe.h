#pragma once
// ============================================================================
//  Dll/src/game/cloth_probe.h  ·  MagicaCloth2 布料诊断探针（只读）
//
//  v3 回答四个问题（docs：头发/裙子不动 + 裙子穿模）：
//    Q1 角色身上有哪些 MagicaCloth 组件？类型（Cloth/Hair/Tail/Breast）、
//       解算类型（MeshCloth/BoneCloth/BoneSpring）、运行状态。
//    Q2 rigidHoldBones（MMD 播放时被钉回 bind 姿态的骨）和布料用到的骨
//       有没有交集？交集非空 = 有物理骨被我们冻住（候选根因 B）。
//    Q3 MMD 写姿势前后，物理链骨骼的 localRotation 有没有变化？
//    Q4 ★ 碰撞：这条布料到底有没有碰撞体？
//       cloth+0x30 → colliderCollisionConstraint@0xE0 → colliderList@0x18
//       colliderList.Count == 0 ⇒ ColliderManager.Register 直接 return
//       （RVA 0xB9C7FB0，见 il2cpp/offsets.h 的说明）⇒ 布料零碰撞响应。
//       同时扫描层级里的 ColliderComponent 实物（胶囊/球/面），给出
//       "有碰撞体但没人引用" / "根本没挂" / "挂了 N 个" 三种结论。
//       ⚠ 旧版读的是 colliderDict@0x3A8 + 0x40，那个偏移是 _keys/_values
//       （惰性创建恒 null），读数恒 0，已废弃；v3 两种 Dictionary 布局都读，
//       只为做对照，判定一律以 colliderListCount 为准。
//
//  产出：%APPDATA%\AzurPromilia\MMDPlayer\probe\cloth_probe.json（schema v3）
//  状态：ClothProbeStatus() 给 UI；日志同步输出。
//
//  全部只读。不调任何会改游戏状态的 MagicaCloth API。
//  Unity/MagicaCloth 对象只在游戏线程碰（Request -> Tick 模式，同 probe.h）。
// ============================================================================

#include <cstddef>

namespace game {
namespace clothprobe {

// 请求一次导出（任意线程可调；没绑定角色会直接报错）
void Request();

// UI 每帧读的一句话状态（线程安全）
const char* Status();

// 上次导出的文件路径（UTF-8，空串 = 还没导出过）
const char* OutputPath();

// 游戏线程每帧调用；没请求立即返回（热路径零分配）。
// 传入：当前 MMD 是否在写姿势（playback::Applying()）。
// 骨架/ rigidHold 数据由本模块直接从 playback 的 Debug 访问器读取。
void Tick(bool mmdApplying);

// 时序观测（frame_tick 在 playback::Tick 前后各调一次）：
//   RecordPre  → MMD 写姿势前采样物理链骨骼 localRotation
//   RecordPost → MMD 写姿势后采样
// 两者的差值用来判断布料写入发生在我们之前还是之后（Q3）。
void RecordPre();
void RecordPost();

} // namespace clothprobe
} // namespace game
