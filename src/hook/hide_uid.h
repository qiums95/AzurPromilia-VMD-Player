#pragma once
// ============================================================================
//  Dll/src/hook/hide_uid.h  ·  隐藏水印上的玩家 UID
//
//  目标（dump-1.0.0.30-late，dump:1747455）：
//      Lens.Gameplay.UI.Watermark.ModuleNetworkInfoView.RefreshUidText()
//      RVA 0x35286C0，实例方法、无参 → void (*)(void* self, const void* methodInfo)
//
//  为什么只掐这一条：全 dump 里 m_txtUid（self+0x40）只在这个类出现，Awake 只做
//  transform.Find 取引用、不写文本，所以「UID 什么时候被写到屏上」只有这一个出口。
//  RefreshView（0x3528880）结尾那条 call 就是它，Update（0x3528BF0）每 2 秒推一次。
//
//  原文在干什么（反编译 + dump 对回来的）：
//      if (m_txtUid == null) return;                       Object.op_Equality
//      uid = PlayerData.get_myDisplayPlayerId();
//      if (uid == 0) return;
//      tag = String.get_WaterMaskTag();
//      text = IsNullOrWhiteSpace(tag) ? String.Concat(prefix, uid.ToString())
//                                     : String.Concat(prefix, tag, sep, uid.ToString());
//      if (m_txtUid.text != text) m_txtUid.text = text;    TMP_Text.set_text
//
//  本钩子的做法：
//      开着  → 不调原文，直接把 m_txtUid 的文本设成空串（TMP_Text.set_text）
//      关着  → 原样透传，下一次 2 秒刷新自己会把 UID 写回来
//    不调原文是为了不白做一次 ToString + Concat；调 set_text 之前先用
//    Object.op_Equality 判一次活（原文同款），已销毁的「假空」对象直接放过。
//
//  代价 / 边界（明写在这里）：
//    · 开关生效最多有 2 秒延迟（Update 的 m_nextRefreshTime 节拍）；
//    · 只清 UID 文本，不碰 m_txtNet / m_root —— 延迟、信号格照旧；
//    · 只覆盖这一个 View，别处若另拼 myDisplayPlayerId 本钩子管不到；
//    · 联机下这只是本地显示，服务器那边该记的 UID 一条不少。
// ============================================================================

#include <cstdint>

namespace hook {

struct HideUidState {
    bool     installed;   // 钩子是否挂上
    bool     enabled;     // 开关（UI 线程写，detour 读）
    unsigned long long cleared;  // 已经清掉过多少次（调试用，只增不减）
};

HideUidState GetHideUid();

// UI 线程可调；detour 里只读原子，不加锁
void SetHideUid(bool on);

// 装钩子。只在 overlay 的 HookThread 里调（MH_* 必须同线程），
// 且必须在 il2::CaptureSnapshot() 之后（钩子会改写目标函数头）。
// 序言失配 / 依赖缺失一律返回 false，不抛。
bool InstallHideUidHook();

} // namespace hook
