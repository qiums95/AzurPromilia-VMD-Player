#pragma once
// ============================================================================
//  Dll/src/hook/idle_guard.h  ·  禁止玩家待机动画
//
//  目标（dump-1.0.0.30-late）：
//      Lens.Gameplay.Modules.BigWorld.IdleBehaviorSystem.DoPersonalAnim()
//      dump:1391296（类）、dump:1391398（方法）
//      RVA 0x1C00450，实例方法、无参 → void (*)(void* self, const void* methodInfo)
//
//  为什么钩这一条：
//      玩家站着不动进入 Idle(EFsmStateType.Idle=2) 后，IdleBehaviorSystem 会按配置
//      的等待时间累计 curWaitTime；到点后走 DoPersonalAnim → 写动作索引 →
//      FSM.ChangeState(EFsmStateType.Personal=46)。
//      把 6 个 ChangeState / ForceChangeState / ChangeStateParallel 重载的全部调用点
//      扫了一遍，调用前 mov edx,2Eh 的只有 DoPersonalAnim —— 它是 Personal 的唯一入口，
//      而且是被 OnUpdateDeltaTime 直接 call 的，不走接口虚表，钩上必命中。
//
//  钩子的做法：
//      开着  → 直接 return，不推进 Personal 状态；
//      关着  → 原样透传。
//    计时器本身不归我们管：OnUpdateDeltaTime 下一帧会把 m_playPersonalState 归 0
//    （curWaitTime 已被原文清零），不会卡在 PersonalStart；之后每个等待周期会再调
//    一次并被挡掉，只多一次原子读。
//
//  代价 / 边界：
//    · 只挡 IdleBehaviorSystem 这一条入口；剧情/展示若将来另有 Personal 入口，
//      本钩子管不到（当前版本全 binary 未发现）；
//    · 基础 Idle 呼吸循环不受影响，仍然在播 —— 这里掐的是"站久后做的待机动作"；
//    · 版本升级 RVA 变了会序言失配，钩子不挂，不会带着错地址跑。
// ============================================================================

#include <cstdint>

namespace hook {

struct IdleGuardState {
    bool     installed;   // 钩子是否挂上
    bool     enabled;     // 开关（UI 线程写，detour 读）
    unsigned long long blocked;  // 挡下过多少次（调试用，只增不减）
};

IdleGuardState GetIdleGuard();

// UI 线程可调；detour 里只读原子，不加锁
void SetIdleGuard(bool on);

// 装钩子。只在 overlay 的 HookThread 里调（MH_* 必须同线程），
// 且必须在 il2::CaptureSnapshot() 之后（钩子会改写目标函数头）。
// 序言失配一律返回 false，不抛。
bool InstallIdleGuardHook();

} // namespace hook
