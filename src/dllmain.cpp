// ============================================================================
//  src/dllmain.cpp  ·  入口
//
//  这个 DLL 是按“手动映射”的前提写的：不过 LdrpAllocateTls，函数内 static
//  （magic static）初始化会被跳过。所以：
//    - 文件作用域不放需要动态初始化的对象
//    - 自建线程第一行先补 TLS（apmmd_mm::EnsureTlsForCurrentThread）
//    - 不用 thread_local
//
//  DllMain 只做最少的事：记下自身模块、开日志、起 Worker，然后立刻返回。
//  真正的装配在 Worker 里，避开 loader lock。
// ============================================================================

#include "core/log.h"
#include "core/module.h"
#include "render/overlay.h"

#include "manual_map_tls.h"

#include <Windows.h>

namespace {

HMODULE g_self = nullptr;

DWORD WINAPI Worker(LPVOID param) {
    // 自建线程必须补 TLS，否则 std::string / 日志 / 静态局部都会踩空
    apmmd_mm::EnsureTlsForCurrentThread((HMODULE)param);

    core::LogOpen();
    APMMD_LOG("================================================");
    APMMD_LOG(" AzurPromilia-VMD-Player · payload attached");
    APMMD_LOG(" pid=%lu base=%p", (unsigned long)GetCurrentProcessId(), (void*)g_self);
    APMMD_LOG("================================================");

    // 渲染线程会自己等 GameAssembly、装 Present 钩子、再装帧回调
    overlay::Start((HMODULE)param);

    while (true) {
        Sleep(1000);
    }
    return 0;
}

} // namespace

extern "C" __declspec(dllexport) void apmmd_init(void* param) {
    (void)param;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = module;

        // 约定（可选）：加载器若把源 DLL 的绝对路径写进 lpReserved，就用它定位
        // assets；手动映射拿不到模块路径，所以为空时回退 GetModuleFileNameW。
        core::SetSelfModule(module, reinterpret_cast<const wchar_t*>(reserved));

        DisableThreadLibraryCalls(module);

        HANDLE th = CreateThread(nullptr, 0, Worker, (LPVOID)module, 0, nullptr);
        if (th) CloseHandle(th);
        return TRUE;
    }

    if (reason == DLL_PROCESS_DETACH) {
        overlay::Stop();
        core::LogClose();
    }
    return TRUE;
}
