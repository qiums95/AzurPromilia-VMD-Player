#include "probe.h"

#include "entity.h"
#include "skeleton.h"
#include "unity.h"

#include "../core/log.h"
#include "../il2cpp/api.h"
#include "../il2cpp/obj.h"
#include "../il2cpp/offsets.h"
#include "../il2cpp/verify.h"

#include <nlohmann/json.hpp>

#include <Windows.h>
#include <atomic>
#include <cstring>
#include <exception>
#include <fstream>
#include <string>
#include <vector>

namespace game {
namespace probe {

namespace {

using json = nlohmann::json;

std::atomic<bool> g_requested{false};
SRWLOCK           g_statusLock = SRWLOCK_INIT;
char              g_status[512] = "未导出";
wchar_t           g_outPath[MAX_PATH] = {0};

void SetStatus(const char* text) {
    AcquireSRWLockExclusive(&g_statusLock);
    strncpy_s(g_status, sizeof(g_status), text ? text : "", _TRUNCATE);
    ReleaseSRWLockExclusive(&g_statusLock);
}

bool EnsureDir(const wchar_t* path) {
    if (!path || !path[0]) return false;
    const DWORD attr = GetFileAttributesW(path);
    if (attr != INVALID_FILE_ATTRIBUTES) return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;

    wchar_t tmp[MAX_PATH * 2] = {};
    wcsncpy_s(tmp, path, _TRUNCATE);
    for (wchar_t* p = tmp + 3; *p; ++p) {
        if (*p == L'\\') {
            *p = 0;
            CreateDirectoryW(tmp, nullptr);
            *p = L'\\';
        }
    }
    CreateDirectoryW(tmp, nullptr);
    const DWORD after = GetFileAttributesW(path);
    return after != INVALID_FILE_ATTRIBUTES;
}

bool BuildOutputPath() {
    wchar_t appData[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH)) return false;

    wchar_t dir[MAX_PATH * 2] = {};
    _snwprintf_s(dir, _TRUNCATE, L"%s\\AzurPromilia\\MMDPlayer\\probe", appData);
    if (!EnsureDir(dir)) return false;

    _snwprintf_s(g_outPath, _TRUNCATE, L"%s\\probe.json", dir);
    return true;
}

const char* EntityTypeName(int32_t t) {
    switch (t) {
    case kHero: return "Hero";
    case kPlayer: return "Player";
    case kPet: return "Pet";
    case kMonster: return "Monster";
    case kNpc: return "Npc";
    default: return "Other";
    }
}

json Vec3Json(const Vec3& v) { return json::array({v.x, v.y, v.z}); }
json QuatJson(const Quat& q) { return json::array({q.x, q.y, q.z, q.w}); }

json DumpSkinnedMesh(void* smr, int index) {
    json j;
    j["index"] = index;
    j["name"] = NameOf(smr);

    void* go = GameObjectOf(smr);
    if (go) j["gameObject"] = NameOf(go);

    // 骨骼数组
    std::vector<void*> bones;
    void* boneArr = SafeGetBones(smr);
    if (boneArr && il2::g_api.array_length) {
        const uint32_t n = il2::g_api.array_length(boneArr);
        for (uint32_t i = 0; i < n && i < 1024; ++i) {
            void* t = il2::ReadPtr(il2::ArrayElement(boneArr, i, sizeof(void*)));
            if (t) bones.push_back(t);
        }
    }
    j["boneCount"] = bones.size();

    {
        void* root = SafeGetRootBone(smr);
        j["rootBone"] = root ? NameOf(root) : "";
    }

    // 骨架树
    json jb = json::array();
    std::vector<std::string> names(bones.size());
    std::vector<int> parents(bones.size(), -1);
    std::vector<std::string> parentNames(bones.size());

    for (size_t i = 0; i < bones.size(); ++i) {
        names[i] = NameOf(bones[i]);
        void* parent = SafeGetParent(bones[i]);
        if (parent) {
            // SMR.bones[] 是"蒙皮骨表"，不是父链：驱动骨（Global / LeftArm / LeftForeArm …）
            // 常常不在里面。所以父名单独记一份，别让 parent = -1 被读成"根骨"。
            parentNames[i] = NameOf(parent);
            for (size_t k = 0; k < bones.size(); ++k) {
                if (bones[k] == parent) {
                    parents[i] = static_cast<int>(k);
                    break;
                }
            }
        }
    }

    for (size_t i = 0; i < bones.size(); ++i) {
        json b;
        b["i"] = i;
        b["name"] = names[i];
        b["parent"] = parents[i];
        b["parentName"] = parentNames[i];

        Vec3 wp{}, lp{};
        Quat lr{};
        SafeGetPosition(bones[i], wp);
        SafeGetLocalPosition(bones[i], lp);
        SafeGetLocalRotation(bones[i], lr);

        b["worldPos"] = Vec3Json(wp);
        b["localPos"] = Vec3Json(lp);
        b["localRot"] = QuatJson(lr);
        jb.push_back(std::move(b));
    }
    j["bones"] = std::move(jb);

    // 表情
    json jm = json::array();
    void* mesh = SafeGetSharedMesh(smr);
    if (mesh) {
        const int32_t n = SafeGetBlendShapeCount(mesh);
        j["blendShapeCount"] = n;
        for (int32_t i = 0; i < n && i < 512; ++i) {
            void* nameObj = SafeGetBlendShapeName(mesh, i);
            json m;
            m["index"] = i;
            m["name"] = il2::StringToUtf8(nameObj);
            m["weight"] = SafeGetBlendShapeWeight(smr, i);
            jm.push_back(std::move(m));
        }
    } else {
        j["blendShapeCount"] = 0;
    }
    j["blendShapes"] = std::move(jm);

    // bindpose 数量（只报数量，矩阵体积太大）
    void* bindposes = SafeGetBindposes(mesh);
    j["bindposeCount"] = (bindposes && il2::g_api.array_length) ? il2::g_api.array_length(bindposes) : 0;

    return j;
}

// ModelControl / ModelControl2 的骨架表（游戏自己的权威名单）
json DumpModelControl(void* gameObject) {
    json j;
    j["found"] = false;
    if (!gameObject) return j;

    void* kModel1 = il2::FindClass("Lens.Gameplay.Modules.BigWorld", "ModelControl");
    void* kModel2 = il2::FindClass("Lens.Gameplay.Modules.BigWorld", "ModelControl2");

    void* comp = nullptr;
    bool isSecond = false;
    if (kModel1) {
        comp = GetComponentOf(gameObject, kModel1);
    }
    if (!comp && kModel2) {
        comp = GetComponentOf(gameObject, kModel2);
        isSecond = true;
    }
    if (!comp) return j;

    j["found"] = true;
    j["className"] = isSecond ? "ModelControl2" : "ModelControl";
    j["objectName"] = NameOf(comp);

    // ModelControl : trams 0xa8 / tramsPath 0xb0
    // ModelControl2: trams 0x88 / tramsPath 0x90
    const uintptr_t offTrams = isSecond ? 0x88 : 0xA8;
    const uintptr_t offPaths = isSecond ? 0x90 : 0xB0;

    void* trams = il2::ReadPtr(reinterpret_cast<uintptr_t>(comp) + offTrams);
    void* paths = il2::ReadPtr(reinterpret_cast<uintptr_t>(comp) + offPaths);

    if (paths && il2::g_api.array_length) {
        const uint32_t n = il2::g_api.array_length(paths);
        j["tramsPathCount"] = n;
        json arr = json::array();
        for (uint32_t i = 0; i < n && i < 512; ++i) {
            void* s = il2::ReadPtr(il2::ArrayElement(paths, i, sizeof(void*)));
            arr.push_back(il2::StringToUtf8(s));
        }
        j["tramsPath"] = std::move(arr);
    } else {
        j["tramsPathCount"] = 0;
    }

    if (trams && il2::g_api.array_length) {
        j["tramsCount"] = il2::g_api.array_length(trams);
    } else {
        j["tramsCount"] = 0;
    }

    return j;
}

json DumpAnimator(void* gameObject) {
    json j;
    j["found"] = false;
    if (!gameObject || !g_unity.kAnimator) return j;

    void* animator = GetComponentOf(gameObject, g_unity.kAnimator);
    if (!animator) return j;

    j["found"] = true;
    j["speed"] = SafeGetAnimatorSpeed(animator);
    return j;
}

bool RunImpl() {
    APMMD_LOG("[probe] start");
    json doc;
    doc["schema"] = "apmmd.probe.v1";
    doc["dumpVersion"] = rva::kDumpVersion;
    doc["timestamp"] = static_cast<long long>(GetTickCount64());

    // 1. RVA 校验（优先用装钩子之前的快照 —— 钩子会改写目标函数头）
    {
        char fail[128] = {};
        int total = 0;
        int ok = 0;
        if (il2::SnapshotTotal() > 0) {
            ok = il2::SnapshotOk();
            total = il2::SnapshotTotal();
            strncpy_s(fail, sizeof(fail), il2::SnapshotFirstFailure(), _TRUNCATE);
        } else {
            ok = il2::VerifyPrologues(fail, sizeof(fail), &total);
        }
        json r;
        r["ok"] = ok;
        r["total"] = total;
        r["firstFailure"] = fail;
        doc["rva"] = std::move(r);
        APMMD_LOG("[probe] rva %d/%d first=%s", ok, total, fail);
    }

    // 2. 实体表
    std::vector<EntityRef> entities;
    CollectEntities(entities, 400);
    APMMD_LOG("[probe] entities=%zu", entities.size());

    json je = json::array();
    for (size_t i = 0; i < entities.size() && i < 200; ++i) {
        json e;
        e["i"] = i;
        e["id"] = entities[i].id;
        e["camp"] = entities[i].camp;
        e["type"] = entities[i].type;
        e["typeName"] = EntityTypeName(entities[i].type);
        e["name"] = entities[i].name;
        e["hasTransform"] = entities[i].transform != nullptr;
        je.push_back(std::move(e));
    }
    doc["entityCount"] = entities.size();
    doc["entities"] = std::move(je);

    // 3. 目标
    const int pick = PickPlayerEntity(entities);
    if (pick < 0) {
        doc["target"] = json{{"found", false}};
    } else {
        const EntityRef& ref = entities[static_cast<size_t>(pick)];
        void* gameObject = ref.transform ? GameObjectOf(ref.transform) : nullptr;

        json jt;
        jt["found"] = ref.transform != nullptr;
        jt["entityIndex"] = pick;
        jt["id"] = ref.id;
        jt["type"] = ref.type;
        jt["typeName"] = EntityTypeName(ref.type);
        jt["name"] = ref.name;
        jt["gameObject"] = gameObject ? NameOf(gameObject) : "";

        jt["animator"] = DumpAnimator(gameObject);
        jt["modelControl"] = DumpModelControl(gameObject);
        APMMD_LOG("[probe] target picked idx=%d id=%llu type=%d", pick,
                  static_cast<unsigned long long>(ref.id), ref.type);

        std::vector<void*> smrs;
        SkinnedMeshesOf(ref.transform, smrs, 16);
        APMMD_LOG("[probe] skinned meshes=%zu", smrs.size());
        json js = json::array();
        for (size_t i = 0; i < smrs.size(); ++i) {
            APMMD_LOG("[probe] dumping smr #%zu", i);
            js.push_back(DumpSkinnedMesh(smrs[i], static_cast<int>(i)));
        }
        jt["skinnedMeshCount"] = smrs.size();
        jt["skinnedMeshes"] = std::move(js);

        // 真正喂给重定向的那份骨架（game::BuildSkeleton 的合并结果）。
        // 和上面按 SMR 导出的树不一样：这里会把 bones[] 里没出现的驱动骨补进来，
        // 父链才是真的。骨骼映射出问题时先看这一段。
        {
            game::Skeleton skel;
            json jk;
            if (game::BuildSkeleton(ref.transform, ref.name, skel) && skel.valid) {
                jk["valid"] = true;
                jk["boneCount"] = skel.bones.size();
                jk["bindPoseCount"] = skel.bindPoseCount;
                jk["rootBoneIndex"] = skel.rootBoneIndex;
                jk["rootBone"] = (skel.rootBoneIndex >= 0 &&
                                  static_cast<size_t>(skel.rootBoneIndex) < skel.bones.size())
                                     ? skel.bones[static_cast<size_t>(skel.rootBoneIndex)].name
                                     : "";
                jk["goToRootParentRot"] = json::array(
                    {skel.goToRootParentRot.x, skel.goToRootParentRot.y,
                     skel.goToRootParentRot.z, skel.goToRootParentRot.w});

                json ja = json::array();
                int roots = 0;
                for (size_t i = 0; i < skel.bones.size(); ++i) {
                    const apmmd::mmd::TargetBoneInput& b = skel.bones[i];
                    if (b.parent < 0) ++roots;
                    json jbone;
                    jbone["i"] = i;
                    jbone["name"] = b.name;
                    jbone["parent"] = b.parent;
                    jbone["localPos"] = json::array({b.localPos.x, b.localPos.y, b.localPos.z});
                    jbone["restLocalRot"] = json::array(
                        {b.restLocalRot.x, b.restLocalRot.y, b.restLocalRot.z, b.restLocalRot.w});
                    jbone["hasBindPose"] = b.hasBindPose;
                    ja.push_back(std::move(jbone));
                }
                jk["rootCount"] = roots;
                jk["bones"] = std::move(ja);
                APMMD_LOG("[probe] skeleton bones=%zu bind=%d roots=%d", skel.bones.size(),
                          skel.bindPoseCount, roots);
            } else {
                jk["valid"] = false;
            }
            jt["skeleton"] = std::move(jk);
        }

        doc["target"] = std::move(jt);
    }

    // 4. 落盘
    if (!BuildOutputPath()) {
        SetStatus("失败：拿不到 %APPDATA% 路径");
        return false;
    }

    char utf8Path[MAX_PATH * 3] = {};
    WideCharToMultiByte(CP_UTF8, 0, g_outPath, -1, utf8Path, sizeof(utf8Path), nullptr, nullptr);

    std::ofstream out(g_outPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        SetStatus("失败：写文件打不开");
        return false;
    }
    const std::string text = doc.dump(2);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();

    APMMD_LOG("[probe] written: %s (%zu bytes)", utf8Path, text.size());

    char line[512];
    _snprintf_s(line, _TRUNCATE, "已导出 %zu 字节 -> %s", text.size(), utf8Path);
    SetStatus(line);
    return true;
}

// nlohmann 会抛 C++ 异常，__except 接不住，所以再包一层
bool Run() {
    try {
        return RunImpl();
    } catch (const std::exception& e) {
        APMMD_LOG("[probe] std::exception: %s", e.what());
        SetStatus("失败：导出时抛了 C++ 异常（详见日志）");
        return false;
    } catch (...) {
        APMMD_LOG("[probe] unknown exception");
        SetStatus("失败：导出时抛了未知异常");
        return false;
    }
}

} // namespace

void Request() {
    g_requested.store(true, std::memory_order_release);
    SetStatus("已排队，等游戏线程…");
}

bool Pending() {
    return g_requested.load(std::memory_order_acquire);
}

void Tick() {
    if (!g_requested.exchange(false, std::memory_order_acq_rel)) return;

    if (!il2::AttachThread()) {
        SetStatus("失败：il2cpp_thread_attach 失败");
        return;
    }
    if (!InitUnity()) {
        SetStatus("失败：Unity 类没找到");
        return;
    }

    __try {
        Run();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        SetStatus("失败：导出过程踩到访问违例");
    }
}

const char* Status() {
    return g_status;
}

const char* OutputPath() {
    static char utf8[MAX_PATH * 3] = {};
    if (!g_outPath[0]) return "";
    WideCharToMultiByte(CP_UTF8, 0, g_outPath, -1, utf8, sizeof(utf8), nullptr, nullptr);
    return utf8;
}

} // namespace probe
} // namespace game
