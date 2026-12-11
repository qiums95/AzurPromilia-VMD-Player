#pragma once
// ============================================================================
//  Dll/src/game/cloth_params.h  ·  MagicaCloth2 参数运行时接管（全表 + 按部位）
//
//  为什么要有这个模块（2026-12 探针实测）：
//    裙布 `_QZ` 只有 1 根大腿胶囊，而且
//        blendWeight        = 0.175   ← 最终姿态只有 17.5% 来自模拟
//        animationPoseRatio = 1.0     ← 每帧起点又被拉回动画姿态
//    两个系数方向一致，把碰撞推开的位移稀释到几乎看不见。参考项目（cloth-studio）
//    接了 11 组约束约 60 个字段，我们原来只暴露这 2 个，所以从"可见响应"到
//    "结构耦合"全都调不动。本模块把整张 ClothSerializeData 表接进来，
//    按部位（衣裙/头发/尾巴/胸部）分套，每页一套值。
//
//  写哪几个字段（改一处不够，见 il2cpp/offsets.h 的说明）：
//    ClothSerializeData.blendWeight        @0x94   animationPoseRatio @0x50
//    MagicaCloth.blendWeightProperty       @0x7C   animationPoseRatioProperty @0x4C
//    MagicaCloth._blendWeightProperty      @0x80   _animationPoseRatioProperty @0x50
//    这两个字段 Animator 也会反写，必须三处同步；其余约束字段只住在 serializeData。
//  写完调一次 MagicaCloth.SetParameterChange()（RVA 0xB9B4BC0 → ClothProcess.DataUpdate
//  → TeamManager.parameterDirtyList → 下一帧 AlwaysTeamUpdate 用 GetClothParameters
//  重算 ClothParameters）—— 不重建 proxy mesh，所以约束刚度也能热改。
//
//  线程：UI（渲染线程）只碰本模块的套表（SRWLOCK），不碰 IL2CPP；
//   Unity 对象只在游戏线程碰（Tick 由 frame_tick 的 RunAfterLateUpdate detour 调）。
//  恢复：关闭接管 / 点"立即恢复" / 换角色重扫 都把原始值写回去。
// ============================================================================

namespace game {
namespace clothparams {

// ── 参数分组（UI 折叠区）────────────────────────────────────────────────────
enum ParamGroup : int {
    GroupBasic = 0,   // 基础：blend / pose / 重力 / 半径 / 阻尼
    GroupShape,       // 结构：distance / tether / bending
    GroupAngle,       // 角度：回正 / 限制
    GroupCollide,     // 碰撞：mode / friction / 自碰撞
    GroupMotion,      // 运动：背挡 / 最大位移
    GroupInertia,     // 惯性
    GroupWind,        // 风
    GroupSpring,      // 弹簧（只有 BoneSpring 生效）
    GroupTotal_
};

// ── 一套参数的元信息（UI 用；表本体在 .cpp）────────────────────────────────
struct ParamInfo {
    const char* key;      // ImGui 唯一键
    const char* label;    // 中文短名
    const char* hint;     // 一行说明
    int         group;
    float       uiMin;
    float       uiMax;
    const char* fmt;      // ImGui 格式串（"%.3f" / "%.0f"）
    float       defValue; // 预设默认值
};

// ── 部位（= EMagicClothType：Cloth=0 Hair=1 Tail=2 Breast=3）───────────────
constexpr int kPartCount      = 4;
constexpr int kScopeGlobal    = 4;   // "全部"页：先铺底，部位页再覆盖
constexpr int kScopeBaseCount = 5;   // 0..4：衣裙/头发/尾巴/胸部/全部
constexpr int kMaxItems       = 32;  // 高级设置：最多逐块自定义的布料数
// 5 + i = 第 i 块布的独立页（只在"高级设置"打开时参与写入，值一直保留）
constexpr int kScopeItemBase = kScopeBaseCount;
constexpr int kScopeCount    = kScopeItemBase + kMaxItems;

// 一块布的描述（UI 列表用；扫描时填一次）
struct ClothInfo {
    char name[64];   // GameObject 名（UTF-8，截断）
    int  part;       // EMagicClothType
};

struct State {
    bool  enabled;             // 是否正在接管
    bool  advanced;            // 高级设置：逐块布料自定义
    int   scope;               // UI 当前页（0..4 部位页，5+i 第 i 块布）
    int   found;               // 本次扫描找到的 MagicaCloth 数
    int   matched;             // 落在当前页的个数
    int   applied;             // 正在被覆盖的布料块数
    int   activeFields;        // 当前页启用中的字段数
    bool  paramChangeHooked;   // SetParameterChange 序言校验是否通过
    bool  liveValid;           // 是否读到过"游戏当前值"
    const char* note;          // 一句话状态
};

// ── 高级设置（逐块布料）────────────────────────────────────────────────────
bool GetAdvanced();
void SetAdvanced(bool on);
int  ClothCount();                              // 上次扫描到的块数（UI 线程可读）
bool GetClothInfo(int index, ClothInfo& out);   // 越界/没扫到 → false

// ── 参数表 ─────────────────────────────────────────────────────────────────
int              ParamCount();
const ParamInfo& ParamAt(int id);

// ── 逐字段读写（任意线程；只改套表，下一帧由游戏线程写入）──────────────────
float GetValue(int scope, int id);
void  SetValue(int scope, int id, float value);        // 顺带把该字段设为启用
bool  GetFieldEnabled(int scope, int id);
void  SetFieldEnabled(int scope, int id, bool on);
void  SetAllFieldsEnabled(int scope, bool on);

// 预设：0=裙摆防穿 1=发丝轻晃 2=清空本页
int         PresetCount();
const char* PresetName(int preset);
void        ApplyPreset(int scope, int preset);

// "游戏里的当前值"快照（只读；没读到过时全是 0）
float GetLive(int part, int id);
void  RequestReadback();                              // 请游戏线程读一次
void  FillFromLive(int scope, bool enableAfterFill);   // 把当前值抄进本页

// ── 总开关 / 范围 / 维护 ───────────────────────────────────────────────────
void SetEnabled(bool enable);
void SetScope(int scope);
void RequestRefresh();   // 重新扫实体 → 布料
void RestoreNow();       // 立即把原始值写回去

State Get();

// 游戏线程每帧调用；未接管且无待办时立即返回（热路径零开销）
void Tick(bool mmdApplying);

} // namespace clothparams
} // namespace game
