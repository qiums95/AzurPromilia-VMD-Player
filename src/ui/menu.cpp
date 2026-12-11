#include "menu.h"

#include "../core/log.h"
#include "../game/cloth_params.h"
#include "../game/cloth_probe.h"
#include "../game/entity.h"
#include "../game/outline.h"
#include "../game/probe.h"
#include "../game/rim_light.h"
#include "../hook/cloth_timing.h"
#include "../hook/frame_tick.h"
#include "../hook/hide_uid.h"
#include "../hook/idle_guard.h"
#include "../il2cpp/api.h"
#include "../il2cpp/offsets.h"
#include "../il2cpp/verify.h"
#include "../playback/camera.h"
#include "../playback/player.h"

#include <Windows.h>

#include <imgui.h>

#include <cstdio>
#include <cstring>

namespace menu {
namespace {

bool g_fontLoaded = false;

bool g_verified = false;
int  g_verifyOk = 0;
int  g_verifyTotal = 0;
char g_verifyFail[160] = {};

// 路径输入框（没有文件浏览器，靠粘贴）
char g_motionPath[MAX_PATH * 3] = {};
char g_musicPathUi[MAX_PATH * 3] = {};
char g_camPathUi[MAX_PATH * 3] = {};

// 目标角色下拉框开着时的自动刷新节拍（0 = 没开）
ULONGLONG g_targetScanReqTick = 0;

void EnsureVerify() {
    if (g_verified) return;
    g_verified = true;

    // 优先用启动时（装钩子之前）抓的快照；没抓过才现验一次
    if (il2::SnapshotTotal() > 0) {
        g_verifyOk = il2::SnapshotOk();
        g_verifyTotal = il2::SnapshotTotal();
        strncpy_s(g_verifyFail, sizeof(g_verifyFail), il2::SnapshotFirstFailure(), _TRUNCATE);
    } else {
        g_verifyOk = il2::VerifyPrologues(g_verifyFail, sizeof(g_verifyFail), &g_verifyTotal);
    }
    APMMD_LOG("[verify] %d/%d prologues ok, first failure: %s", g_verifyOk, g_verifyTotal,
              g_verifyFail[0] ? g_verifyFail : "(none)");
}

// ── 状态 ────────────────────────────────────────────────────────────────────
void DrawStatus() {
    EnsureVerify();

    const bool il2ready = il2::Ready();
    const unsigned long long base = static_cast<unsigned long long>(il2::Base());

    ImGui::Text("dump 版本: %s", rva::kDumpVersion);
    ImGui::Text("GameAssembly: %s  base=0x%llX", il2ready ? "已绑定" : "未绑定", base);

    const bool allOk = (g_verifyTotal > 0 && g_verifyOk == g_verifyTotal);
    ImGui::TextColored(allOk ? ImVec4(0.4f, 1.f, 0.5f, 1.f) : ImVec4(1.f, 0.6f, 0.3f, 1.f),
                       "RVA 校验: %d/%d", g_verifyOk, g_verifyTotal);
    if (!allOk && g_verifyFail[0]) {
        ImGui::SameLine();
        ImGui::TextDisabled("首个失配: %s", g_verifyFail);
    }

    ImGui::Text("帧回调 RunAfterLateUpdate: %s", hook::Installed() ? "已挂" : "未挂");
    ImGui::Text("命中帧数: %llu   游戏线程: %lu   dt: %.2f ms",
                static_cast<unsigned long long>(hook::Hits()),
                static_cast<unsigned long>(hook::GameThreadId()),
                hook::DeltaSeconds() * 1000.0);
}

// ── 三行加载 ────────────────────────────────────────────────────────────────
void DrawLoadRows() {
    ImGui::Separator();

    ImGui::SetNextItemWidth(-96.0f);
    ImGui::InputText("##vmd", g_motionPath, sizeof(g_motionPath));
    ImGui::SameLine();
    if (ImGui::Button("加载动作")) {
        playback::RequestLoad(g_motionPath[0] ? g_motionPath : nullptr);
    }

    ImGui::SetNextItemWidth(-96.0f);
    ImGui::InputText("##music", g_musicPathUi, sizeof(g_musicPathUi));
    ImGui::SameLine();
    if (ImGui::Button("加载音乐")) {
        playback::RequestMusicLoad(g_musicPathUi[0] ? g_musicPathUi : nullptr);
    }

    ImGui::SetNextItemWidth(-96.0f);
    ImGui::InputText("##cam", g_camPathUi, sizeof(g_camPathUi));
    ImGui::SameLine();
    if (ImGui::Button("加载相机")) {
        playback::RequestCameraLoad(g_camPathUi[0] ? g_camPathUi : nullptr);
    }
}

// ── 选项 ────────────────────────────────────────────────────────────────────
void DrawOptions() {
    const playback::Snapshot s = playback::GetSnapshot();

    ImGui::Spacing();

    bool loop = s.loop;
    if (ImGui::Checkbox("循环", &loop)) playback::SetLoop(loop);

    ImGui::SameLine(150.0f);
    bool expr = s.expressions;
    if (ImGui::Checkbox("播放 MMD 表情", &expr)) playback::SetExpressions(expr);

    ImGui::SameLine(320.0f);
    bool zero = s.zeroNeutral;
    if (ImGui::Checkbox("默认脸归零", &zero)) playback::SetZeroNeutral(zero);

    bool cam = s.camEnabled;
    if (ImGui::Checkbox("驱动主相机", &cam)) playback::RequestCameraToggle();

    ImGui::SameLine(150.0f);
    bool straight = s.fingerStraighten;
    if (ImGui::Checkbox("手指伸直补偿", &straight)) playback::SetFingerStraighten(straight);

    ImGui::SameLine(320.0f);
    int ref = s.reference;
    const char* refs[] = {"标准 PMX", "Miku V4C", "Endfield A-pose"};
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::Combo("参考骨架", &ref, refs, 3)) playback::SetReference(ref);

    int vol = s.musicVolume;
    ImGui::SetNextItemWidth(160.0f);
    if (ImGui::SliderInt("音量", &vol, 0, 100)) playback::SetMusicVolume(vol);

    ImGui::SameLine();
    bool mute = s.musicMuted;
    if (ImGui::Checkbox("静音", &mute)) playback::SetMusicMuted(mute);
}

// ── 绑定 ────────────────────────────────────────────────────────────────────
// 目标角色下拉框：实体表里通常不止一个可绑角色（队伍 Hero / Player / 宠物），
// 以前只能绑“第一个命中的”，顺序一变就绑错人。这里让用户显式挑一个。
// 选择存在 game::entity 里（一个 entityId），绑定/边缘光/描边/布料都跟着走。
// 候选表由游戏线程扫、渲染线程读快照，所以打开下拉框时只是"请求刷新"。
void DrawTargetPicker(const playback::Snapshot& s) {
    game::TargetList list;
    game::GetTargetList(list);

    // 菜单刚开、还没扫过：先要一份，别让下拉框空着
    if (!list.scanned) game::RequestTargetScan();

    // 预览文字：选中项在候选表里就用名字，不在就明说
    char preview[192] = {};
    if (list.selectedId == 0) {
        _snprintf_s(preview, _TRUNCATE, "自动（实体表里第一个角色）");
    } else {
        const char* name = nullptr;
        for (int i = 0; i < list.count; ++i) {
            if (list.items[i].id == list.selectedId) {
                name = list.items[i].name;
                break;
            }
        }
        _snprintf_s(preview, _TRUNCATE, "%s（#%llu）", (name && name[0]) ? name : "已选角色",
                    static_cast<unsigned long long>(list.selectedId));
    }

    ImGui::SetNextItemWidth(360.0f);
    if (ImGui::BeginCombo("目标角色", preview)) {
        // 打开时刷一次；开着的时候每秒再刷 —— 角色是陆续加载进实体表的
        const ULONGLONG now = GetTickCount64();
        if (g_targetScanReqTick == 0 || now - g_targetScanReqTick > 1000) {
            g_targetScanReqTick = now;
            game::RequestTargetScan();
        }

        if (ImGui::Selectable("自动（实体表里第一个角色）", list.selectedId == 0)) {
            game::SelectTarget(0);
            if (s.bound) playback::RequestBind();   // 已经绑着：换人后立刻重绑
        }

        for (int i = 0; i < list.count; ++i) {
            const game::TargetCandidate& c = list.items[i];
            char label[192];
            _snprintf_s(label, _TRUNCATE, "%s  [%s] #%llu", c.name[0] ? c.name : "(无名)",
                        game::EntityTypeLabel(c.type),
                        static_cast<unsigned long long>(c.id));
            if (ImGui::Selectable(label, list.selectedId == c.id)) {
                game::SelectTarget(c.id);
                if (s.bound) playback::RequestBind();
            }
        }

        if (list.count == 0) {
            ImGui::TextDisabled(list.pending ? "扫描中…" : "没扫到可绑定角色（等模型加载完再刷新）");
        }
        ImGui::EndCombo();
    } else {
        g_targetScanReqTick = 0;
    }

    ImGui::SameLine();
    if (ImGui::Button("刷新##target")) game::RequestTargetScan();

    ImGui::SameLine();
    if (list.selectedMissing) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "选中的角色不在了（重新选）");
    } else if (!list.scanned && list.pending) {
        ImGui::TextDisabled("扫描中…");
    } else if (s.bound) {
        ImGui::TextDisabled("已绑定 %s", s.targetName[0] ? s.targetName : "角色");
    } else {
        ImGui::TextDisabled("未绑定");
    }
}

void DrawBinding() {
    const playback::Snapshot s = playback::GetSnapshot();

    ImGui::Separator();

    DrawTargetPicker(s);

    if (ImGui::Button("绑定当前角色")) playback::RequestBind();
    ImGui::SameLine();
    if (ImGui::Button("卸载动作")) playback::RequestUnload();
    ImGui::SameLine();
    // 捕获 = 没 bindpose、退回绑定瞬间 localRotation 的骨；这些骨要求绑定时角色
    // 处于默认待机姿势，否则会带一个固定的姿势偏移。
    ImGui::TextDisabled("骨 %d / bind %d / 捕获 %d", s.boneCount, s.bindPoseCount,
                        s.boneCount - s.bindPoseCount);
}

// ── 整体平移 ────────────────────────────────────────────────────────────────
// 三个滑条直接叠在根骨（Global）的 localPosition 上，整具模型跟着走。
// 和动作自带的根位移相加，不会把它顶掉。
void DrawRootOffset() {
    const playback::Snapshot s = playback::GetSnapshot();

    ImGui::Separator();
    ImGui::TextDisabled("整体平移 (m)");
    ImGui::SameLine();
    if (ImGui::Button("归零##rootoffset")) playback::SetRootOffset(0.f, 0.f, 0.f);
    ImGui::SameLine();
    ImGui::TextDisabled("当前 %+.2f / %+.2f / %+.2f", s.rootOffX, s.rootOffY, s.rootOffZ);

    float x = s.rootOffX;
    float y = s.rootOffY;
    float z = s.rootOffZ;
    bool changed = false;

    ImGui::SetNextItemWidth(260.f);
    if (ImGui::SliderFloat("左右 X##rootoffx", &x, -10.f, 10.f, "%+.2f",
                           ImGuiSliderFlags_AlwaysClamp)) {
        changed = true;
    }
    ImGui::SetNextItemWidth(260.f);
    if (ImGui::SliderFloat("上下 Y##rootoffy", &y, -10.f, 10.f, "%+.2f",
                           ImGuiSliderFlags_AlwaysClamp)) {
        changed = true;
    }
    ImGui::SetNextItemWidth(260.f);
    if (ImGui::SliderFloat("前后 Z##rootoffz", &z, -10.f, 10.f, "%+.2f",
                           ImGuiSliderFlags_AlwaysClamp)) {
        changed = true;
    }

    if (changed) playback::SetRootOffset(x, y, z);
}

// ── 相机整体平移 ────────────────────────────────────────────────────────────
// 角色自身坐标轴下的平移，叠在相机最终位置上。只有"驱动主相机"打开、
// 并且有待播放的相机轨时才有东西可挪，所以没接管时整块置灰。
void DrawCameraOffset() {
    const playback::Snapshot s = playback::GetSnapshot();

    ImGui::Separator();
    ImGui::BeginDisabled(!s.camEnabled);

    ImGui::TextDisabled("相机整体平移 (m)");
    ImGui::SameLine();
    if (ImGui::Button("归零##camoffset")) playback::SetCameraOffset(0.f, 0.f, 0.f);
    ImGui::SameLine();
    ImGui::TextDisabled("当前 %+.2f / %+.2f / %+.2f", s.camOffX, s.camOffY, s.camOffZ);

    float x = s.camOffX;
    float y = s.camOffY;
    float z = s.camOffZ;
    bool changed = false;

    ImGui::SetNextItemWidth(260.f);
    if (ImGui::SliderFloat("左右 X##camoffx", &x, -10.f, 10.f, "%+.2f",
                           ImGuiSliderFlags_AlwaysClamp)) {
        changed = true;
    }
    ImGui::SetNextItemWidth(260.f);
    if (ImGui::SliderFloat("上下 Y##camoffy", &y, -10.f, 10.f, "%+.2f",
                           ImGuiSliderFlags_AlwaysClamp)) {
        changed = true;
    }
    ImGui::SetNextItemWidth(260.f);
    if (ImGui::SliderFloat("前后 Z##camoffz", &z, -10.f, 10.f, "%+.2f",
                           ImGuiSliderFlags_AlwaysClamp)) {
        changed = true;
    }
    if (changed) playback::SetCameraOffset(x, y, z);

    bool sync = s.camSyncRootOffset;
    if (ImGui::Checkbox("同步角色整体平移##camsync", &sync)) {
        playback::SetCameraSyncRootOffset(sync);
    }

    ImGui::EndDisabled();
}

// ── 信息 ────────────────────────────────────────────────────────────────────
void DrawInfo() {
    const playback::Snapshot s = playback::GetSnapshot();

    ImGui::Spacing();
    ImGui::Text("动作: %s", s.motionName[0] ? s.motionName : "(未加载)");
    ImGui::Text("映射 %d 骨 / 命中 %d 角色 / 刚性保持 %d / 表情 %d",
                s.mappedBones, s.matchedRoles, s.rigidHold, s.morphBindings);
    if (s.missing[0]) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "未匹配骨架角色: %s", s.missing);
    }
    ImGui::Text("相机轨: %s   关键帧 %d",
                s.camFromFile ? s.camName : (s.camKeys > 0 ? "(动作内嵌)" : "(无)"), s.camKeys);
    if (s.musicOpen) {
        ImGui::Text("音乐: %.1fs / %.1fs", s.musicPos, s.musicLen);
    } else {
        ImGui::TextUnformatted("音乐: (无)");
    }
}

// ── 播放控制 ────────────────────────────────────────────────────────────────
void DrawTransport() {
    const playback::Snapshot s = playback::GetSnapshot();

    ImGui::Spacing();

    if (s.playing) {
        if (ImGui::Button("暂停")) playback::RequestPause();
    } else {
        ImGui::BeginDisabled(s.frameCount == 0);
        if (ImGui::Button("播放")) playback::RequestPlay();
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    if (ImGui::Button("停止")) playback::RequestStop();

    ImGui::SameLine();
    float speed = s.speed;
    ImGui::SetNextItemWidth(130.0f);
    if (ImGui::SliderFloat("速度", &speed, 0.05f, 3.0f, "%.2fx")) playback::SetSpeed(speed);

    ImGui::SameLine();
    float amp = s.amplitude;
    ImGui::SetNextItemWidth(130.0f);
    if (ImGui::SliderFloat("幅度", &amp, 0.0f, 2.0f, "%.2f")) playback::SetAmplitude(amp);

    if (s.frameCount > 0) {
        float f = static_cast<float>(s.frame);
        ImGui::SetNextItemWidth(-80.0f);
        if (ImGui::SliderFloat("##frame", &f, 0.0f, static_cast<float>(s.frameCount - 1), "帧 %.0f")) {
            playback::RequestSeek(static_cast<double>(f));
        }
        ImGui::SameLine();
        ImGui::Text("%.1fs", s.frame / (s.fps > 1e-3 ? s.fps : 30.0));
    }

    ImGui::TextWrapped("状态: %s", s.status);
    if (s.error[0]) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "%s", s.error);
    }
}

// ── 布料桥（开关 + 激励增益；只在挂不上时提示一行）──────────────────────────
void DrawClothTiming() {
    ImGui::Separator();

    const hook::ClothTimingStats t = hook::GetClothTiming();

    ImGui::BeginDisabled(!t.frameUpdateHooked);

    bool bridge = t.bridgeEnabled;
    if (ImGui::Checkbox("布料桥", &bridge)) hook::SetClothBridge(bridge);

    float gain = playback::ClothGain();
    ImGui::SetNextItemWidth(170.0f);
    if (ImGui::SliderFloat("布料激励增益", &gain, 0.0f, 10.0f, "%.1fx",
                           ImGuiSliderFlags_Logarithmic)) {
        playback::SetClothGain(gain);
    }

    ImGui::EndDisabled();

    // 提示统一放本区块底部，且在 BeginDisabled 之外：挂不上时整块是灰的，
    // 提示跟着变暗就看不清了。正常状态完全静默。
    if (!t.frameUpdateHooked) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "钩子未挂上");
    }
}

// ── 布料参数接管（MagicaCloth2 全表 + 按部位 + 高级设置逐块）─────────────────
// 探针实测：裙布 _QZ 的 blendWeight=0.175、animationPoseRatio=1.0，两个系数方向
// 一致，把碰撞推开的位移稀释到几乎看不见。参考项目（cloth-studio）接了 11 组约束
// 约 60 个字段，我们原来只有这两个滑块，所以结构/碰撞/回正全都调不动。
// 三个层级，后一层启用的字段覆盖前一层：
//   "全部"页（铺底）→ 部位页（衣裙/头发/尾巴/胸部）→ 高级设置里某一块布的独立页。
// 每个字段单独一个启用勾：没勾的字段一律不动（保持游戏原值）。
namespace {

const char* const kClothPartNames[] = {"衣裙", "头发", "尾巴", "胸部", "全部"};
const char* const kClothGroupNames[] = {"基础", "结构", "角度",
                                        "碰撞", "运动约束", "惯性", "风", "弹簧"};

// 一行 = 启用勾 + 名称 + 滑块 + 游戏里的当前值
// livePart：这一页的"当前值"该从哪个部位的快照里取（逐块页 = 那块布自己的部位）
void DrawClothParamRow(int scope, int livePart, int id) {
    using namespace game::clothparams;

    const ParamInfo& pi = ParamAt(id);
    ImGui::PushID(id);

    bool on = GetFieldEnabled(scope, id);
    if (ImGui::Checkbox("##on", &on)) SetFieldEnabled(scope, id, on);

    ImGui::SameLine(0.0f, 8.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(pi.label);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", pi.hint);

    // 滑块左边缘固定，扫一眼就能对齐比大小
    ImGui::SameLine(150.0f);
    ImGui::SetNextItemWidth(170.0f);
    float value = GetValue(scope, id);
    if (ImGui::SliderFloat("##v", &value, pi.uiMin, pi.uiMax, pi.fmt)) SetValue(scope, id, value);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", pi.hint);

    ImGui::SameLine();
    ImGui::TextDisabled("现 %.3f", GetLive(livePart, id));

    ImGui::PopID();
}

void DrawClothParamPage(int scope, int livePart) {
    using namespace game::clothparams;

    if (ImGui::Button("读取当前值")) RequestReadback();
    ImGui::SameLine();
    if (ImGui::Button("填入本页")) FillFromLive(scope, false);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("把游戏里的当前值抄进本页的值（不改启用勾）");
    }
    ImGui::SameLine();
    if (ImGui::Button("全部启用")) SetAllFieldsEnabled(scope, true);
    ImGui::SameLine();
    if (ImGui::Button("全部关闭")) SetAllFieldsEnabled(scope, false);
    ImGui::SameLine();
    if (ImGui::Button("预设…")) ImGui::OpenPopup("##clothpreset");
    if (ImGui::BeginPopup("##clothpreset")) {
        for (int i = 0; i < PresetCount(); ++i) {
            if (ImGui::MenuItem(PresetName(i))) ApplyPreset(scope, i);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("清空本页")) ApplyPreset(scope, -1);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("立即恢复原值")) RestoreNow();
    ImGui::SameLine();
    if (ImGui::Button("重新扫描")) RequestRefresh();

    // 分组折叠：前四组默认展开（调穿模只用得到这几组）
    for (int g = 0; g < GroupTotal_; ++g) {
        int total = 0;
        int onCount = 0;
        for (int id = 0; id < ParamCount(); ++id) {
            if (ParamAt(id).group != g) continue;
            ++total;
            if (GetFieldEnabled(scope, id)) ++onCount;
        }
        if (total == 0) continue;

        char head[80];
        std::snprintf(head, sizeof(head), "%s  (%d/%d)##g%d", kClothGroupNames[g], onCount, total,
                      g);
        const ImGuiTreeNodeFlags flags =
            (g <= GroupCollide) ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;
        if (ImGui::CollapsingHeader(head, flags)) {
            for (int id = 0; id < ParamCount(); ++id) {
                if (ParamAt(id).group != g) continue;
                DrawClothParamRow(scope, livePart, id);
            }
        }
    }
}

const char* ClothPartName(int part) {
    return (part >= 0 && part < game::clothparams::kPartCount) ? kClothPartNames[part] : "?";
}

// 逐块选择器（高级设置）：列出本次扫描到的每一块布
int DrawClothItemSelector(int scope) {
    using namespace game::clothparams;

    const int count = ClothCount();
    int selected = (scope >= kScopeItemBase) ? scope - kScopeItemBase : -1;
    // 换角色/重扫之后块数会变，选中的下标可能悬空：夹回最后一块
    if (count > 0 && selected >= count) {
        selected = count - 1;
        SetScope(kScopeItemBase + selected);
    }

    ClothInfo cur{};
    char preview[128];
    if (selected >= 0 && GetClothInfo(selected, cur)) {
        std::snprintf(preview, sizeof(preview), "#%d  %s  [%s]", selected, cur.name,
                      ClothPartName(cur.part));
    } else {
        std::snprintf(preview, sizeof(preview), "选一块布（共 %d 块）", count);
    }

    ImGui::SetNextItemWidth(360.0f);
    if (ImGui::BeginCombo("##clothitem", preview)) {
        for (int i = 0; i < count && i < kMaxItems; ++i) {
            ClothInfo info{};
            if (!GetClothInfo(i, info)) break;
            char label[160];
            std::snprintf(label, sizeof(label), "#%d  %s  [%s]##item%d", i, info.name,
                          ClothPartName(info.part), i);
            if (ImGui::Selectable(label, i == selected)) {
                SetScope(kScopeItemBase + i);
                selected = i;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("只改这一块（共 %d 块）", count);
    return selected;
}

} // namespace

void DrawClothParams() {
    using namespace game::clothparams;

    ImGui::Separator();

    State s = Get();

    bool enabled = s.enabled;
    if (ImGui::Checkbox("接管布料参数", &enabled)) SetEnabled(enabled);

    ImGui::SameLine();
    bool advanced = s.advanced;
    if (ImGui::Checkbox("高级设置（逐块布料）", &advanced)) SetAdvanced(advanced);

    ImGui::SameLine();
    if (s.found) {
        ImGui::TextDisabled("%d 块布 / 本页 %d / 已覆盖 %d / 本页启用 %d 项", s.found, s.matched,
                            s.applied, s.activeFields);
    } else {
        ImGui::TextDisabled("未扫到布料");
    }

    ImGui::BeginDisabled(!enabled);

    // 当前页：高级设置只认"某一块布"，普通模式只认五个部位页
    int scope;
    if (advanced != s.advanced) {
        // 刚切换：模块那边也刚挪过页，这里跟着走，避免本帧画到非法页
        scope = advanced ? kScopeItemBase : 0;
    } else {
        scope = s.scope;
        if (scope < 0 || scope >= kScopeCount) scope = kScopeGlobal;
        if (advanced && scope < kScopeItemBase) scope = kScopeItemBase;
        if (!advanced && scope >= kScopeItemBase) scope = 0;
    }

    int livePart = 0;
    if (advanced) {
        const int sel = DrawClothItemSelector(scope);
        if (sel >= 0) {
            scope = kScopeItemBase + sel;
            ClothInfo ci{};
            if (GetClothInfo(sel, ci)) livePart = (ci.part >= 0 && ci.part < kPartCount) ? ci.part : 0;
        }
        if (ClothCount() == 0) {
            ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f),
                               "还没扫到布料：先绑定角色、再开一次「接管布料参数」");
        }
    } else {
        for (int i = 0; i < kScopeBaseCount; ++i) {
            if (i) ImGui::SameLine();
            const bool selected = (scope == i);
            if (selected) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.26f, 0.52f, 0.78f, 1.0f));
            if (ImGui::SmallButton(kClothPartNames[i])) {
                SetScope(i);
                scope = i;
            }
            if (selected) ImGui::PopStyleColor();
        }
        livePart = (scope == kScopeGlobal) ? 0 : scope;
    }

    DrawClothParamPage(scope, livePart);

    ImGui::EndDisabled();

    // 同布料桥：提示放区块底部、BeginDisabled 之外，正常状态完全静默
    if (!s.paramChangeHooked) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "钩子未挂上");
    } else if (s.enabled && s.found == 0) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "没找到 MagicaCloth（先绑定角色）");
    }
}

// ── 边缘光（RimEffect）──────────────────────────────────────────────────────
// 参数语义全部来自 AliveEntity.EnableRimLightEffect → RimEffectArgs（7 个入参）：
//   enable 是上面那个勾选框，剩下 6 个是数值；颜色不在参数里（来自角色自身的
//   RenderSystem.m_rimColor），所以这一块没有颜色控件。
//   fade 在周期里算两遍（升坡 + 降坡），min 是黑场亮度不是 0，power 不参与动画。
void DrawRimLight() {
    ImGui::Separator();

    game::rimlight::State s = game::rimlight::Get();

    bool enabled = s.enabled;
    if (ImGui::Checkbox("边缘光", &enabled)) game::rimlight::SetEnabled(enabled);

    ImGui::SameLine();
    if (s.found) {
        ImGui::TextDisabled("%s", s.targetName[0] ? s.targetName : "角色");
    } else {
        ImGui::TextDisabled("未选中角色");
    }

    ImGui::BeginDisabled(!enabled);

    float fade = s.fade;
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::SliderFloat("渐亮/渐暗", &fade, 0.0f, 2.0f, "%.2f s")) game::rimlight::SetFade(fade);
    ImGui::SameLine();
    ImGui::TextDisabled("升/降各一次");

    float light = s.light;
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::SliderFloat("峰值保持", &light, 0.0f, 5.0f, "%.2f s")) game::rimlight::SetLight(light);
    ImGui::SameLine();
    ImGui::TextDisabled("最亮保持多久");

    float black = s.black;
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::SliderFloat("黑场保持", &black, 0.0f, 5.0f, "%.2f s")) game::rimlight::SetBlack(black);
    ImGui::SameLine();
    ImGui::TextDisabled("最暗保持多久");

    float mn = s.minValue;
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::SliderFloat("谷值强度", &mn, 0.0f, 8.0f, "%.2f")) game::rimlight::SetMin(mn);
    ImGui::SameLine();
    ImGui::TextDisabled("0 = 完全熄灭");

    float mx = s.maxValue;
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::SliderFloat("峰值强度", &mx, 0.0f, 16.0f, "%.2f")) game::rimlight::SetMax(mx);
    ImGui::SameLine();
    ImGui::TextDisabled("1.00 ≈ 默认亮度");

    float power = s.power;
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::SliderFloat("菲涅尔指数", &power, 0.0f, 32.0f, "%.1f")) game::rimlight::SetPower(power);
    ImGui::SameLine();
    ImGui::TextDisabled("越大边缘越窄");

    ImGui::TextDisabled("周期 %.2f s（渐亮算两遍）   强度 %.2f → %.2f", s.cycle, s.minValue,
                        s.maxValue);

    if (ImGui::Button("重新选择角色")) game::rimlight::RequestRetarget();

    ImGui::EndDisabled();

    // 同上面两块：提示放区块底部、BeginDisabled 之外，正常状态完全静默。
    // probed 之前不判 rvaOk —— 首帧游戏线程还没校验过，会闪一下假报警。
    if (s.probed && !s.rvaOk) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "序言失配（版本变了？）");
    } else if (s.enabled && !s.found) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "没找到角色（先绑定角色）");
    }
}

// ── 描边（OutlineGBuffer）───────────────────────────────────────────────────
// 和边缘光不是一回事：这里发的是一条 Transmit(161, ChararcterOutLineArgs)，
// 真正让它在屏幕上出现还要 OccludeOutlineRenderFeature.enable + renderingLayerMask
// 的 bit1（模块里一起做了）。宽度/颜色只进材质（_OutlineWidth / _EffectOutlineCol），
// 屏幕空间那一层的模糊宽度/纯色仍来自 URP 资产里的 OutlinesSettings。
void DrawOutline() {
    ImGui::Separator();

    game::outline::State s = game::outline::Get();

    bool enabled = s.enabled;
    if (ImGui::Checkbox("描边", &enabled)) game::outline::SetEnabled(enabled);

    ImGui::SameLine();
    if (s.entityOk) {
        ImGui::TextDisabled("%s", s.targetName[0] ? s.targetName : "角色");
    } else {
        ImGui::TextDisabled("未选中角色");
    }

    ImGui::BeginDisabled(!enabled);

    float width = s.width;
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::SliderFloat("描边宽度", &width, 0.0f, 10.0f, "%.2f")) game::outline::SetWidth(width);
    ImGui::SameLine();
    ImGui::TextDisabled("材质 _OutlineWidth");

    float col[4] = {s.color[0], s.color[1], s.color[2], s.color[3]};
    if (ImGui::ColorEdit4("描边颜色", col, ImGuiColorEditFlags_NoInputs)) {
        game::outline::SetColor(col[0], col[1], col[2], col[3]);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("材质 _EffectOutlineCol");

    ImGui::TextDisabled("已打标 %d 个部件   feature %s", s.masked, s.featureOk ? "可写" : "未找到");

    if (ImGui::Button("重新选择角色##outline")) game::outline::RequestRetarget();

    ImGui::EndDisabled();

    // 同上面几块：提示放区块底部、BeginDisabled 之外，正常状态完全静默
    if (s.probed && !s.classOk) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "找不到 ChararcterOutLineArgs（版本变了？）");
    } else if (s.probed && !s.channelOk) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "Transmit 槽位校验失败（版本变了？）");
    } else if (s.enabled && !s.entityOk) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f), "没找到角色（先绑定角色）");
    } else if (s.enabled && !s.featureOk) {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.35f, 1.f),
                           "当前 URP 资产没挂 OccludeOutlineRenderFeature（画不出来）");
    }
}

// ── 探针（不常用，放最后）───────────────────────────────────────────────────
void DrawProbe() {
    ImGui::Separator();

    // 隐藏 UID：掐水印的 ModuleNetworkInfoView.RefreshUidText（每 2 秒一次刷新），
    // 勾上后最多 2 秒 UID 变空，取消勾选最多 2 秒写回来。钩子常驻，这里只推开关。
    const hook::HideUidState uid = hook::GetHideUid();
    bool hideUid = uid.enabled;
    if (ImGui::Checkbox("隐藏UID", &hideUid)) hook::SetHideUid(hideUid);

    // 禁止待机动画：挡住 IdleBehaviorSystem 的 Personal 待机动作（不显示错误提示）
    ImGui::SameLine();
    const hook::IdleGuardState idleGuard = hook::GetIdleGuard();
    bool noIdle = idleGuard.enabled;
    if (ImGui::Checkbox("禁止待机动画", &noIdle)) hook::SetIdleGuard(noIdle);

    if (uid.installed && uid.enabled && uid.cleared == 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("等待水印刷新（≤2s）");
    }

    // 隐藏UID 这一段后面还要加别的功能，用线跟下面的导出按钮隔开
    ImGui::Separator();

    ImGui::BeginDisabled(game::probe::Pending());
    if (ImGui::Button("导出骨架 / 表情 / 实体表")) game::probe::Request();
    ImGui::EndDisabled();

    if (ImGui::Button("导出布料诊断 (MagicaCloth)")) game::clothprobe::Request();

    if (game::clothprobe::OutputPath()[0]) {
        ImGui::TextWrapped("布料诊断: %s", game::clothprobe::Status());
    } else {
        ImGui::TextWrapped("布料探针: %s", game::clothprobe::Status());
    }

    ImGui::TextWrapped("骨架探针状态: %s", game::probe::Status());
}

} // namespace

void Init() {
    ImGuiIO& io = ImGui::GetIO();

    // 系统字体，带简体中文常用字；找不到就退回默认字体（英文还能看）
    static const char* kFonts[] = {
        "C:\\Windows\\Fonts\\msyh.ttc",
        "C:\\Windows\\Fonts\\msyh.ttf",
        "C:\\Windows\\Fonts\\simhei.ttf",
        "C:\\Windows\\Fonts\\simsun.ttc",
    };

    for (const char* f : kFonts) {
        if (GetFileAttributesA(f) == INVALID_FILE_ATTRIBUTES) continue;
        ImFont* font = io.Fonts->AddFontFromFileTTF(f, 17.0f, nullptr,
                                                    io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
        if (font) {
            g_fontLoaded = true;
            APMMD_LOG("[ui] font: %s", f);
            break;
        }
    }
    if (!g_fontLoaded) {
        io.Fonts->AddFontDefault();
        APMMD_LOG("[ui] fallback default font");
    }

    ImGui::StyleColorsDark();
}

void Render(bool visible) {
    if (!visible) return;

    ImGui::SetNextWindowSize(ImVec2(620, 660), ImGuiCond_FirstUseEver);
    ImGui::Begin("AzurPromilia MMD Player", nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);

    DrawStatus();
    DrawLoadRows();
    DrawOptions();
    DrawBinding();
    DrawRootOffset();
    DrawCameraOffset();
    DrawInfo();
    DrawTransport();
    DrawClothTiming();
    DrawClothParams();
    DrawRimLight();
    DrawOutline();
    DrawProbe();

    ImGui::Separator();
    ImGui::TextDisabled("Insert 显示/隐藏   Delete 紧急停渲染   P 播放/暂停   O 从头开始");

    ImGui::End();
}

} // namespace menu
