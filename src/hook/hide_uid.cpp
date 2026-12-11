#include "hide_uid.h"

#include "../core/log.h"
#include "../il2cpp/api.h"
#include "../il2cpp/obj.h"
#include "../il2cpp/offsets.h"
#include "../il2cpp/verify.h"

#include <Windows.h>

#include <MinHook.h>

#include <atomic>

// 序言实测（GameAssembly.dll，RVA 0x35286C0）：
//    48 89 54 24 10   mov [rsp+10h], rdx     ← methodInfo
//    53               push rbx
//    48 83 EC 30      sub rsp, 30h
// 第一条正好 5 字节，MinHook 只搬这一条；被搬走的 `mov [rsp+10h], rdx`
// 落在 detour 自己的影子空间上，无副作用。

namespace hook {
namespace {

// IL2CPP 实例方法的 ABI：rcx = this，rdx = MethodInfo*；第三个参数是方法实参
using RefreshUidTextFn = void (*)(void* self, const void* methodInfo);
using SetTextFn        = void (*)(void* tmpText, void* value, const void* methodInfo);
using OpEqualityFn     = bool (*)(void* x, void* y, const void* methodInfo);

RefreshUidTextFn g_original   = nullptr;
SetTextFn        g_setText    = nullptr;
OpEqualityFn     g_opEquality = nullptr;

std::atomic<bool>               g_installed{false};
std::atomic<bool>               g_enabled{false};
std::atomic<unsigned long long> g_cleared{0};

void Detour(void* self, const void* methodInfo) {
    RefreshUidTextFn original = g_original;

    // 关着 / 没 this：原样一次
    if (!g_enabled.load(std::memory_order_relaxed) || !self) {
        if (original) original(self, methodInfo);
        return;
    }

    // m_txtUid 还没绑上：原文这里也是直接 return，什么都不用做。
    // il2::ReadPtr 自带 SEH（__try 只能包纯内存读写，所以它在 obj.cpp 里 noinline）。
    void* txt = il2::ReadPtr(reinterpret_cast<uintptr_t>(self) + rva::kTxtUidOffset);
    if (!txt) return;

    // 已销毁的 Unity 对象：托管引用还在，native 侧已经没了。原文用
    // Object.op_Equality 判，这里照做 —— 别对死对象调 set_text。
    if (g_opEquality && g_opEquality(txt, nullptr, nullptr)) return;

    SetTextFn setText = g_setText;
    if (!setText || !il2::g_api.string_new) {
        if (original) original(self, methodInfo);
        return;
    }

    // 空串每次现造：Boehm 不移动，但我们的静态指针不是 GC root，
    // 缓存下来的指针一旦被回收就是悬空的。2 秒一次分配，开销可以忽略。
    void* empty = il2::g_api.string_new("");
    if (!empty) {
        if (original) original(self, methodInfo);
        return;
    }

    // TMP 内部对「同串」会早退（先比长度再比内容），重复调不会重建网格。
    // MethodInfo 传 nullptr，和探针里直调 getter 的做法一致（该实现不用 r8）。
    setText(txt, empty, nullptr);

    const unsigned long long n = g_cleared.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n == 1) APMMD_LOG("[+] 隐藏UID: 首次清空水印 UID");
}

} // namespace

bool InstallHideUidHook() {
    if (g_installed.load(std::memory_order_acquire)) return true;
    if (!il2::Ready()) return false;

    // 三条都必须对得上：目标是下钩点，另两条是 detour 里直调的。
    // 序言失配就整体不挂 —— 绝不带着错的地址跑。
    const auto& refreshProbe = rva::kProbes[rva::kUidProbeRefreshIdx];
    const auto& setTextProbe = rva::kProbes[rva::kUidProbeSetTextIdx];
    const auto& eqProbe      = rva::kProbes[rva::kUidProbeOpEqualityIdx];

    if (!il2::VerifyOne(refreshProbe.name, refreshProbe.rva, refreshProbe.head,
                        sizeof(refreshProbe.head)) ||
        !il2::VerifyOne(setTextProbe.name, setTextProbe.rva, setTextProbe.head,
                        sizeof(setTextProbe.head)) ||
        !il2::VerifyOne(eqProbe.name, eqProbe.rva, eqProbe.head,
                        sizeof(eqProbe.head))) {
        APMMD_LOG("[!] 隐藏UID 序言失配，不挂（版本变了？）");
        return false;
    }

    g_setText    = reinterpret_cast<SetTextFn>(il2::At(rva::kTmpSetText));
    g_opEquality = reinterpret_cast<OpEqualityFn>(il2::At(rva::kObjectOpEquality));

    // il2cpp_string_new 走导出表（Bind 已经解析好），不另存 RVA
    if (!g_setText || !g_opEquality || !il2::g_api.string_new) {
        APMMD_LOG("[!] 隐藏UID 依赖缺失（set_text / op_Equality / il2cpp_string_new）");
        g_setText    = nullptr;
        g_opEquality = nullptr;
        return false;
    }

    void* target = reinterpret_cast<void*>(il2::At(rva::kRefreshUidText));
    if (!target) return false;

    if (MH_CreateHook(target, reinterpret_cast<void*>(&Detour),
                      reinterpret_cast<void**>(&g_original)) != MH_OK) {
        APMMD_LOG("[!] MH_CreateHook(RefreshUidText) failed");
        return false;
    }
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        g_original = nullptr;
        APMMD_LOG("[!] MH_EnableHook(RefreshUidText) failed");
        return false;
    }

    g_installed.store(true, std::memory_order_release);
    APMMD_LOG("[+] 隐藏UID 已挂 RefreshUidText @ %p（默认关）", target);
    return true;
}

HideUidState GetHideUid() {
    HideUidState s;
    s.installed = g_installed.load(std::memory_order_acquire);
    s.enabled   = g_enabled.load(std::memory_order_acquire);
    s.cleared   = g_cleared.load(std::memory_order_relaxed);
    return s;
}

void SetHideUid(bool on) {
    g_enabled.store(on, std::memory_order_release);
}

} // namespace hook
