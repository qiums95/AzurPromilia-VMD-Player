#include "entity.h"

#include "../core/log.h"
#include "../il2cpp/api.h"
#include "../il2cpp/obj.h"
#include "../il2cpp/offsets.h"
#include "../il2cpp/verify.h"

#include <Windows.h>

#include <atomic>
#include <cstring>

namespace game {

namespace {

using GetWorldProxyFn = void* (*)(void* methodInfo);

constexpr int kMaxListItems = 50000;

// ── 目标角色候选表 / 选择状态 ───────────────────────────────────────────────
// 候选表由游戏线程填、渲染线程整块拷走，所以用 SRWLOCK 护住；
// 选择只存一个 id，原子量就够（UI 写、两个线程读）。
SRWLOCK g_targetLock = SRWLOCK_INIT;
TargetList g_targetList;                  // 受 g_targetLock 保护
std::atomic<uint64_t> g_selectedId{0};    // 0 = 自动
std::atomic<bool> g_scanWanted{false};
ULONGLONG g_lastScanTick = 0;             // 游戏线程独占

// 两次扫描的最小间隔。UI 开着下拉框时会持续请求，别每帧都去翻实体表。
constexpr ULONGLONG kScanMinIntervalMs = 400;

// Hero/Player/Pet 是 AliveEntity 的三个分支（同 rim_light 的 AliveValid）；
// Monster 走 WorldEntity 那条线，字段布局不一样，绝不能放进来。
bool IsBindableType(int32_t t) {
    return t == kHero || t == kPlayer || t == kPet;
}

// 单独一个不展开对象的叶子函数：__try 不能进需要对象展开的函数
__declspec(noinline) void* CallWorldProxy(uintptr_t fn) {
    __try {
        return reinterpret_cast<GetWorldProxyFn>(fn)(nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

} // namespace

int CollectEntities(std::vector<EntityRef>& out, int maxEntities) {
    out.clear();
    if (!il2::Ready()) return 0;

    const uintptr_t base = il2::Base();
    if (!base) return 0;

    void* worldProxy = CallWorldProxy(base + rva::kWorldProxyGetInstance);
    if (!worldProxy) return 0;

    void* worldManager = il2::ReadPtr(reinterpret_cast<uintptr_t>(worldProxy) + rva::kWorldManagerOffset);
    if (!worldManager) return 0;

    void* entityManager = il2::ReadPtr(reinterpret_cast<uintptr_t>(worldManager) + rva::kEntityManagerOffset);
    if (!entityManager) return 0;

    void* list = il2::ReadPtr(reinterpret_cast<uintptr_t>(entityManager) + rva::kEntityListOffset);
    if (!list) return 0;

    void* items = il2::ReadPtr(reinterpret_cast<uintptr_t>(list) + rva::kListItemsOffset);
    const int32_t size = il2::ReadI32(reinterpret_cast<uintptr_t>(list) + rva::kListSizeOffset);
    if (!items || size <= 0) return 0;

    const int count = (size > kMaxListItems) ? kMaxListItems : size;
    const int cap = (maxEntities > 0 && count > maxEntities) ? maxEntities : count;

    for (int i = 0; i < cap; ++i) {
        void* handle = il2::ReadPtr(il2::ArrayElement(items, static_cast<size_t>(i), sizeof(void*)));
        if (!handle) continue;

        void* entity = il2::ReadPtr(reinterpret_cast<uintptr_t>(handle) + rva::kHandleEntityOffset);
        if (!entity) continue;

        void* data = il2::ReadPtr(reinterpret_cast<uintptr_t>(entity) + rva::kEntityDataOffset);
        if (!data) continue;

        EntityRef ref{};
        ref.entity = entity;
        ref.data = data;
        ref.id = static_cast<uint64_t>(il2::ReadI32(reinterpret_cast<uintptr_t>(data) + rva::kDataEntityId));
        ref.camp = il2::ReadI32(reinterpret_cast<uintptr_t>(data) + rva::kDataCampType);
        ref.type = il2::ReadI32(reinterpret_cast<uintptr_t>(data) + rva::kDataEntityType);

        void* nameStr = il2::ReadPtr(reinterpret_cast<uintptr_t>(data) + rva::kDataConfigName);
        ref.name = il2::StringToUtf8(nameStr);

        void* relTf = il2::ReadPtr(reinterpret_cast<uintptr_t>(data) + rva::kDataTransform);
        if (relTf) {
            ref.transform = il2::ReadPtr(reinterpret_cast<uintptr_t>(relTf) + rva::kRelativeTransformPtr);
        }

        out.push_back(std::move(ref));
    }

    return static_cast<int>(out.size());
}

// ── 目标角色查找 ────────────────────────────────────────────────────────────
// 只信任 entityType：Hero(1)/Player(10)/Pet(11) 都是 AliveEntity 的子类，
// MonsterEntity 走的是 WorldEntity 那条线，字段布局对不上，绝不能混进来。
bool FindTargetEntity(EntityRef& out, bool* selectionMissing) {
    if (selectionMissing) *selectionMissing = false;

    std::vector<EntityRef> list;
    CollectEntities(list, 400);
    if (list.empty()) return false;

    const uint64_t sel = SelectedTargetId();
    if (sel != 0) {
        // 显式指定：只认这一个。找不到就报错，不退回自动 —— 悄悄换人比不做更糟。
        for (const EntityRef& r : list) {
            if (r.id != sel) continue;
            if (!r.entity || !IsBindableType(r.type)) continue;
            out = r;
            return true;
        }
        if (selectionMissing) *selectionMissing = true;
        return false;
    }

    static_assert(kTargetTypeOrderCount > 0, "kTargetTypeOrder 不能为空");

    for (int t = 0; t < kTargetTypeOrderCount; ++t) {
        const int32_t want = kTargetTypeOrder[t];
        for (const EntityRef& r : list) {
            if (r.type != want) continue;
            if (!r.entity) continue;   // 没有 Entity 指针就等于没有 AliveEntity
            out = r;
            return true;
        }
    }
    return false;
}

// ── 候选表 / 显式选择 ───────────────────────────────────────────────────────
void RequestTargetScan() {
    g_scanWanted.store(true, std::memory_order_release);
}

void TickTargetScan() {
    if (!g_scanWanted.exchange(false, std::memory_order_acq_rel)) return;

    const ULONGLONG now = GetTickCount64();
    if (g_lastScanTick != 0 && now - g_lastScanTick < kScanMinIntervalMs) {
        g_scanWanted.store(true, std::memory_order_release);  // 太密，下一帧再来
        return;
    }
    if (!il2::Ready()) {
        g_scanWanted.store(true, std::memory_order_release);  // 还没绑上，晚点再试
        return;
    }
    g_lastScanTick = now;

    std::vector<EntityRef> entities;
    CollectEntities(entities, 400);

    TargetList snap{};
    snap.scanned = true;
    snap.selectedId = g_selectedId.load(std::memory_order_acquire);

    bool selectedFound = false;
    for (const EntityRef& r : entities) {
        if (!IsBindableType(r.type) || !r.entity || !r.transform) continue;
        if (r.id == snap.selectedId) selectedFound = true;
        if (snap.count >= kMaxTargetCandidates) continue;

        TargetCandidate& c = snap.items[snap.count++];
        c.id = r.id;
        c.type = r.type;
        c.camp = r.camp;
        strncpy_s(c.name, sizeof(c.name), r.name.c_str(), _TRUNCATE);
    }
    snap.selectedMissing = (snap.selectedId != 0) && !selectedFound;

    AcquireSRWLockExclusive(&g_targetLock);
    g_targetList = snap;
    ReleaseSRWLockExclusive(&g_targetLock);
}

void GetTargetList(TargetList& out) {
    AcquireSRWLockShared(&g_targetLock);
    out = g_targetList;
    ReleaseSRWLockShared(&g_targetLock);
    out.pending = g_scanWanted.load(std::memory_order_acquire);
}

void SelectTarget(uint64_t entityId) {
    if (g_selectedId.exchange(entityId, std::memory_order_acq_rel) == entityId) return;
    APMMD_LOG("[target] select id=%llu (0=auto)", static_cast<unsigned long long>(entityId));
    RequestTargetScan();
}

uint64_t SelectedTargetId() {
    return g_selectedId.load(std::memory_order_acquire);
}

const char* EntityTypeLabel(int32_t type) {
    switch (type) {
    case kHero: return "英雄";
    case kPlayer: return "玩家";
    case kPet: return "宠物";
    default: return "角色";
    }
}

int PickPlayerEntity(const std::vector<EntityRef>& list) {
    // 有显式选择就只认它：绑定、布料、探针都跟着走同一个角色。
    const uint64_t sel = SelectedTargetId();
    if (sel != 0) {
        for (int i = 0; i < static_cast<int>(list.size()); ++i) {
            if (list[i].id != sel) continue;
            if (!list[i].entity || !IsBindableType(list[i].type)) continue;
            return i;
        }
        return -1;   // 选中的没了：让调用方报错，别乱挑一个顶上去
    }

    int bestHero = -1;
    int bestPlayer = -1;
    int bestPet = -1;

    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
        if (!list[i].transform) continue;
        switch (list[i].type) {
        case kHero:
            if (bestHero < 0) bestHero = i;
            break;
        case kPlayer:
            if (bestPlayer < 0) bestPlayer = i;
            break;
        case kPet:
            if (bestPet < 0) bestPet = i;
            break;
        default:
            break;
        }
    }

    if (bestHero >= 0) return bestHero;
    if (bestPlayer >= 0) return bestPlayer;
    if (bestPet >= 0) return bestPet;

    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
        if (list[i].transform) return i;
    }
    return -1;
}

} // namespace game
