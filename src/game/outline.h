#pragma once
// ============================================================================================
//  Dll/src/game/outline.h  ·  角色描边（OutlineGBuffer + OccludeOutline）接管
//
//  和边缘光不是一回事：边缘光是材质里的一项菲涅尔，一条消息就落到 shader 上；
//  描边是「材质 pass 写 mask → 屏幕空间模糊合成」，要三个东西同时成立才看得见。
//
//  游戏侧的链路（1.0.0.30，反编译确认）：
//
//    Entity.Transmit(ETransmitType.CharacterOutLine = 161, ChararcterOutLineArgs)   ← 我们发这个
//      └─ RenderSystem.OnTransmit  case 0xA1
//         ├─ m_CharacterColorAdjust(+0xA8).outlineColor(+0x84) / outlineWidth(+0x94)
//         ├─ CharacterColorAdjust.enabled = true      ← SubEffectBase 会写材质属性
//         └─ UpdateMaterialShaderPass(true)           ← 每个材质 SetShaderPassEnabled("OutlineGBuffer", true)
//
//  但屏幕上要真看见，还差两件（平时由 OutlineRenderEffect 在**进战斗**时做）：
//    ① OccludeOutlineRenderFeature.enable = true     （静态字段，默认 false）
//    ② 角色每个 SkinnedMeshRenderer.renderingLayerMask |= 2
//  只发 161 不开这两件，就是「材质 pass 开了、没人画」——大世界里完全没有反应。
//
//  参数类是托管对象，只能自己造：
//     il2cpp_object_new(klass) → .ctor → 填 isOpenOutLine(0x18) / outlineWidth(0x1C) /
//     outlineColor(0x20, 4 float)。类名查找走 名字 → 命名空间候选 → image 全量枚举。
//
//  关闭：先发 161(isOpenOutLine=false)（CharacterColorAdjust 走 OnDisable 还原料质），
//  再撤 renderingLayerMask；feature.enable 只在我们自己点开的情况下才关。
//
//  线程：UI 只写原子；IL2CPP 只在游戏线程碰（Tick 由 RunAfterLateUpdate detour 调）。
// ============================================================================================

namespace game {
namespace outline {

struct State {
    bool  probed;         // 游戏线程已经尝试过一次解析
    bool  classOk;        // ChararcterOutLineArgs 类 + ctor + 三字段都就位
    bool  channelOk;      // Transmit 槽位可用（能拿到 MethodInfo 并验名）
    bool  featureOk;      // OccludeOutlineRenderFeature 找到，enable 字段可写
    bool  enabled;        // UI 勾选
    bool  active;         // 已发出 isOpenOutLine = true
    bool  entityOk;       // 有目标 AliveEntity
    bool  maskOk;         // renderingLayerMask 的 bit1 已打上

    int   entityType;
    char  targetName[64];
    int   masked;         // 实际打上 bit1 的 renderer 数

    float width;
    float color[4];

    const char* note;     // 一句话状态
};

// ── UI 侧（渲染线程可调，只写原子）─────────────────────────────────────────
void SetEnabled(bool enable);
void SetWidth(float width);
void SetColor(float r, float g, float b, float a);
void RequestRetarget();

State Get();

// ── 游戏线程每帧调用；空闲时只有一次原子读 ─────────────────────────────────
void Tick();

} // namespace outline
} // namespace game
