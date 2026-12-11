#include "idle_guard.h"

#include "../core/log.h"
#include "../il2cpp/api.h"
#include "../il2cpp/offsets.h"
#include "../il2cpp/verify.h"

#include <Windows.h>

#include <MinHook.h>

#include <atomic>

// 序言实测（GameAssembly.dll，RVA 0x1C00450）：
//    40 56                push rsi
//    48 81 EC D0 00 00 00 sub  rsp, 0D0h
//    80 3D 43 C7 8C 0F    cmp  cs:byte_..., 0   ← 静态初始化闸
// MinHook 会把 push + sub 这 9 字节整体搬进 trampoline，都是无副作用的序言。

namespace hook {
namespace {

// IL2CPP 实例方法的 ABI：rcx = this，rdx = MethodInfo*（原文不用 MethodInfo）
using DoPersonalAnimFn = void (*)(void* self, const void* methodInfo);

DoPersonalAnimFn g_original = nullptr;

std::atomic<bool>               g_installed{false};
std::atomic<bool>               g_enabled{false};
std::atomic<unsigned long long> g_blocked{0};

void Detour(void* self, const void* methodInfo) {
    if (g_enabled.load(std::memory_order_relaxed)) {
        const unsigned long long n = g_blocked.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n == 1) APMMD_LOG("[+] 禁止待机动画: 已拦截首次 Personal 触发");
        return;
    }

    DoPersonalAnimFn original = g_original;
    if (original) original(self, methodInfo);
}

} // namespace

bool InstallIdleGuardHook() {
    if (g_installed.load(std::memory_order_acquire)) return true;
    if (!il2::Ready()) return false;

    // 序言失配就整体不挂 —— 绝不带着错的地址跑
    const auto& probe = rva::kProbes[rva::kIdleProbeDoPersonalAnimIdx];
    if (!il2::VerifyOne(probe.name, probe.rva, probe.head, sizeof(probe.head))) {
        APMMD_LOG("[!] 禁止待机动画 序言失配，不挂（版本变了？）");
        return false;
    }

    void* target = reinterpret_cast<void*>(il2::At(rva::kIdleBehaviorDoPersonalAnim));
    if (!target) return false;

    if (MH_CreateHook(target, reinterpret_cast<void*>(&Detour),
                      reinterpret_cast<void**>(&g_original)) != MH_OK) {
        APMMD_LOG("[!] MH_CreateHook(DoPersonalAnim) failed");
        return false;
    }
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        g_original = nullptr;
        APMMD_LOG("[!] MH_EnableHook(DoPersonalAnim) failed");
        return false;
    }

    g_installed.store(true, std::memory_order_release);
    APMMD_LOG("[+] 禁止待机动画 已挂 DoPersonalAnim @ %p（默认关）", target);
    return true;
}

IdleGuardState GetIdleGuard() {
    IdleGuardState s;
    s.installed = g_installed.load(std::memory_order_acquire);
    s.enabled   = g_enabled.load(std::memory_order_acquire);
    s.blocked   = g_blocked.load(std::memory_order_relaxed);
    return s;
}

void SetIdleGuard(bool on) {
    g_enabled.store(on, std::memory_order_release);
}

} // namespace hook
