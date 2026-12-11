#pragma once
// ============================================================================
//  Dll/src/game/entity.h  ·  实体表
//
//  链路（XC-lsxy 已实测，1.0.0.30）：
//    WorldProxy.GetInstance (RVA 0x20A3C50)
//      -> +0x10 WorldManager
//      -> +0x78 EntityManager
//      -> +0x88 EntityList (List<EntityHandle>)
//      -> _items +0x10 / _size +0x18，元素从 +0x20 起
//      -> EntityHandle +0x10 = Entity
//      -> Entity      +0x18 = BaseData
//      -> BaseData    +0xa0 = RelativeTransform，+0x10 = Transform
// ============================================================================

#include <cstdint>
#include <string>
#include <vector>

namespace game {

struct EntityRef {
    void*       entity = nullptr;     // Entity*（Hero/Player/Pet 时就是 AliveEntity*）
    void*       data = nullptr;       // BaseData*
    void*       transform = nullptr;  // UnityEngine.Transform*
    uint64_t    id = 0;
    int32_t     camp = 0;
    int32_t     type = 0;
    std::string name;
};

// EEntityType 里我们关心的几个（dump:1317460）
enum EntityType : int32_t {
    kHero    = 1,
    kPlayer  = 10,
    kPet     = 11,
    kMonster = 14,
    kNpc     = 31,
};

// 扫一遍实体表。返回写入条数；表还没建好就返回 0。
int CollectEntities(std::vector<EntityRef>& out, int maxEntities);

// 从实体表里挑一个“最像当前操控角色”的：Hero/Player 优先，其次按骨骼数。
// 有显式选择（SelectTarget）时只认选中的那个，找不到返回 -1。
int PickPlayerEntity(const std::vector<EntityRef>& list);

// ── 目标角色（边缘光等“要作用在某个人身上”的功能用）────────────────────────
// 优先级表：按顺序找第一个命中的实体。想扩展目标（怪物 / NPC / 宠物）只改这张表
// 就行，查找逻辑不用动；想指定到某一个具体角色走 SelectTarget。
// 目前只认 Hero：这是唯一“确定是 AliveEntity”又不依赖操控状态的类型。
inline constexpr int32_t kTargetTypeOrder[] = {kHero};
inline constexpr int kTargetTypeOrderCount =
    static_cast<int>(sizeof(kTargetTypeOrder) / sizeof(kTargetTypeOrder[0]));

// 全表扫一遍找目标：
//   - 有显式选择（见下面的 SelectTarget）：只认那个 entityId，找不到就返回 false，
//     绝不悄悄换成别人 —— 绑错角色比什么都不做更糟。
//   - 没选择：按 kTargetTypeOrder 找第一个带 Entity 指针的实体。
// 命中把完整信息写进 out 并返回 true；out.entity 即 AliveEntity*（Hero/Player/Pet）。
// selectionMissing 非空时写入选中的角色是否不在实体表里（给 UI 提示用）。
bool FindTargetEntity(EntityRef& out, bool* selectionMissing = nullptr);

// ── 目标角色候选表 / 显式选择 ───────────────────────────────────────────────
// 场景里通常不止一个可绑角色（队伍里的 Hero、Player、宠物…）。以前一律取
// “实体表里第一个命中的”，绑定谁全看表的顺序；现在可以由 UI 显式指定。
//
// 线程划分（同 probe）：
//   渲染线程  RequestTargetScan / SelectTarget / GetTargetList（只碰原子量 + 快照）
//   游戏线程  TickTargetScan：CollectEntities 扫表 → 发布候选列表
//
// 选择只存一个 entityId（0 = 自动）。FindTargetEntity / PickPlayerEntity 都认它，
// 所以绑定、边缘光、描边、布料这些“要作用在某个人身上”的功能用的是同一个角色。
struct TargetCandidate {
    uint64_t id = 0;         // BaseData.entityId
    int32_t  type = 0;       // EEntityType（只会是 Hero/Player/Pet）
    int32_t  camp = 0;
    char     name[96] = {};  // BaseData.configName（UTF-8），可能为空
};

inline constexpr int kMaxTargetCandidates = 48;

struct TargetList {
    int      count = 0;
    bool     scanned = false;          // 游戏线程扫过至少一次
    bool     pending = false;          // 有请求还没被游戏线程处理
    bool     selectedMissing = false;  // 选中的角色不在最近一次扫描结果里
    uint64_t selectedId = 0;           // 0 = 自动
    TargetCandidate items[kMaxTargetCandidates] = {};
};

// 请求一次扫描（任意线程；幂等，游戏线程内部限频）
void RequestTargetScan();

// 游戏线程每帧调一次（frame_tick 里）；没请求立即返回
void TickTargetScan();

// 读候选列表快照（任意线程）
void GetTargetList(TargetList& out);

// 选一个角色（entityId；0 = 恢复自动）。任意线程。
void SelectTarget(uint64_t entityId);
uint64_t SelectedTargetId();

// EEntityType -> 下拉框里的短标签（英雄 / 玩家 / 宠物）
const char* EntityTypeLabel(int32_t type);

} // namespace game
