#pragma once
// ============================================================================================
//  Dll/src/game/rim_light.h  ·  角色边缘光（RimEffect）接管
//
//  游戏侧的真身（1.0.0.30 实测，全部由反编译确认）：
//
//    AliveEntity.EnableRimLightEffect(bool,float,float,float,float,float,float)   RVA 0x17D4490
//      └─ new RimEffectArgs{enable,fade,light,black,min,max,power}
//         └─ Transmit(ETransmitType.RimEffect = 140)
//            └─ RenderSystem.OnTransmit  case 0x8C
//               ├─ enable=true  → 仅在 !m_isRim 时存 6 个值（★已在播就整段忽略）
//               └─ enable=false → m_isRim=0 + 写一次归零
//            └─ RenderSystem.OnUpdateRimEffect（每帧）
//               cycle = fade*2 + light + black
//               t = fmod(t + dt, cycle)
//               k = t<fade ? t/fade
//                 : t<fade+light ? 1
//                 : t<light+2*fade ? 1-(t-fade-light)/fade
//                 : 0
//               intensity = min + (max-min)*k      ← 纯线性三角波，没有曲线资源
//               └─ EffectUtility.SetRimLightIntensity(每个 Renderer, {m_rimColor, intensity, power})
//                  └─ _RimLightColor / _RimLightStrength / _FresnelPow
//
//  几个「代码写死、踩过一次就不会忘」的点：
//    · fade 在周期里算两遍（升坡 + 降坡），不是 fade+light+black；
//    · minValue 是黑场亮度，不是 0，给 0 才是真熄灭；
//    · power 不参与动画，全程常量，只决定边缘多薄；
//    · 颜色根本不在参数里 —— 来自 RenderSystem.m_rimColor(+0x80)，角色自身设定。
//
//  线程：UI（渲染线程）只写 std::atomic；IL2CPP 对象只在游戏线程碰
//  （Tick 由 frame_tick 的 RunAfterLateUpdate detour 调）。
// ============================================================================================

namespace game {
namespace rimlight {

struct State {
    bool  probed;         // 游戏线程是否已经做过一次序言校验（没做过就别报"失配"）
    bool  rvaOk;          // EnableRimLightEffect 序言校验是否通过
    bool  enabled;        // UI 勾选（用户意图）
    bool  active;         // 游戏侧确实收到过 enable=true
    bool  found;          // 找到并持有目标 AliveEntity
    int   entityType;     // 命中实体的 entityType（1=Hero 10=Player 11=Pet）
    char  targetName[64];

    float fade;           // 秒：单次升/降坡时长（周期里算两遍）
    float light;          // 秒：峰值保持
    float black;          // 秒：谷值保持
    float minValue;       // 谷值强度（0 = 完全熄灭）
    float maxValue;       // 峰值强度（1.0 ≈ 默认亮度）
    float power;          // _FresnelPow，越大边缘越窄
    float cycle;          // 2*fade + light + black，UI 显示用

    const char* note;     // 一句话状态
};

// ── UI 侧（渲染线程可调，只写原子）─────────────────────────────────────────
void SetEnabled(bool enable);
void SetFade(float seconds);
void SetLight(float seconds);
void SetBlack(float seconds);
void SetMin(float value);
void SetMax(float value);
void SetPower(float value);
void RequestRetarget();   // 重新扫实体表选目标（换人/换场景后点一下）

State Get();

// ── 游戏线程每帧调用；空闲时只有一次原子读 ─────────────────────────────────
void Tick();

} // namespace rimlight
} // namespace game
