#include "overlay.h"

#include "../core/log.h"
#include "../hook/cloth_timing.h"
#include "../hook/frame_tick.h"
#include "../hook/hide_uid.h"
#include "../hook/idle_guard.h"
#include "../il2cpp/api.h"
#include "../il2cpp/verify.h"
#include "../playback/player.h"
#include "../ui/menu.h"

#include "manual_map_tls.h"
#include "target.h"

#include <d3d11.h>
#include <dxgi.h>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include "kiero.h"

#include <MinHook.h>

// imgui_impl_win32.h 把这条声明关在 #if 0 里，官方注释就是让调用方自己抄一遍。
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg,
                                                            WPARAM wParam, LPARAM lParam);

namespace overlay {
namespace {

using PresentFn       = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using ResizeBuffersFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

PresentFn       g_present = nullptr;
ResizeBuffersFn g_resize  = nullptr;

ID3D11Device*           g_device  = nullptr;
ID3D11DeviceContext*    g_context = nullptr;
ID3D11RenderTargetView* g_rtv     = nullptr;

HWND    g_hwnd        = nullptr;
WNDPROC g_origWndProc = nullptr;

bool g_imguiReady = false;
bool g_hooked     = false;
bool g_active     = true;
bool g_visible    = true;

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_imguiReady && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp))
        return 0;

    if (g_imguiReady && g_visible) {
        switch (msg) {
        case WM_INPUT:
        case WM_MOUSEMOVE:
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_CHAR:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
            return 0;
        default:
            break;
        }
    }

    if (!g_origWndProc) return DefWindowProcW(hwnd, msg, wp, lp);
    return CallWindowProcW(g_origWndProc, hwnd, msg, wp, lp);
}

void ReleaseRTV() {
    if (g_rtv) {
        g_rtv->Release();
        g_rtv = nullptr;
    }
}

bool CreateRTV(IDXGISwapChain* sc) {
    ID3D11Texture2D* back = nullptr;
    if (FAILED(sc->GetBuffer(0, IID_PPV_ARGS(&back))) || !back) return false;

    const HRESULT hr = g_device->CreateRenderTargetView(back, nullptr, &g_rtv);
    back->Release();
    return SUCCEEDED(hr);
}

bool InitImGui(IDXGISwapChain* sc) {
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&g_device)) || !g_device)
        return false;

    g_device->GetImmediateContext(&g_context);
    if (!g_context) return false;

    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(sc->GetDesc(&desc)) || !desc.OutputWindow) return false;
    g_hwnd = desc.OutputWindow;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    menu::Init();

    if (!ImGui_ImplWin32_Init(g_hwnd)) return false;
    if (!ImGui_ImplDX11_Init(g_device, g_context)) return false;

    g_origWndProc = (WNDPROC)SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, (LONG_PTR)WndProc);
    g_imguiReady = true;
    APMMD_LOG("[+] imgui ready");
    return true;
}

// 菜单里的输入框/滑块正在吃键盘时，别把 P/O 抢走（路径虽然是粘的，也有人手打）。
// ActiveId 是上一帧的状态，读在 NewFrame 之前正好是"用户此刻是否在操作控件"。
bool UiBusy() {
    return g_imguiReady && g_visible && ImGui::IsAnyItemActive();
}

void KeyCheck() {
    static bool insertDown = false;
    static bool panicDown = false;
    static bool playDown = false;
    static bool restartDown = false;

    const bool insertNow = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    if (insertNow && !insertDown) {
        g_visible = !g_visible;
        if (g_visible) {
            ClipCursor(nullptr);
            while (ShowCursor(TRUE) < 0) {}
        }
    }
    insertDown = insertNow;

    const bool panicNow = (GetAsyncKeyState(VK_DELETE) & 0x8000) != 0;
    if (panicNow && !panicDown) {
        g_visible = false;
        g_active = false;
        APMMD_LOG("[!] panic: overlay disabled");
    }
    panicDown = panicNow;

    // P 播放/暂停，O 从头开始。走全局键状态而不是 ImGui 的按键队列：
    // 菜单收起时也要能控制播放。按键事件仍会传给游戏（和 Insert 一样的代价）。
    const bool busy = UiBusy();

    const bool playNow = (GetAsyncKeyState('P') & 0x8000) != 0;
    if (playNow && !playDown && !busy) playback::RequestPlayPause();
    playDown = playNow;

    const bool restartNow = (GetAsyncKeyState('O') & 0x8000) != 0;
    if (restartNow && !restartDown && !busy) playback::RequestRestart();
    restartDown = restartNow;
}

HRESULT STDMETHODCALLTYPE hkPresent(IDXGISwapChain* sc, UINT sync, UINT flags) {
    if (!g_active) return g_present(sc, sync, flags);

    if (!g_imguiReady) {
        static int attempts = 0;
        if (attempts >= 3) return g_present(sc, sync, flags);
        if (!InitImGui(sc)) {
            ++attempts;
            return g_present(sc, sync, flags);
        }
    }

    KeyCheck();

    if (!g_rtv) CreateRTV(sc);

    if (g_rtv && g_context) {
        ImGuiIO& io = ImGui::GetIO();
        io.MouseDrawCursor = g_visible;

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        menu::Render(g_visible);

        ImGui::Render();
        g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    }

    return g_present(sc, sync, flags);
}

HRESULT STDMETHODCALLTYPE hkResizeBuffers(IDXGISwapChain* sc, UINT count, UINT w, UINT h,
                                          DXGI_FORMAT fmt, UINT flags) {
    ReleaseRTV();
    const HRESULT hr = g_resize(sc, count, w, h, fmt, flags);
    if (g_imguiReady && g_active) CreateRTV(sc);
    return hr;
}

bool IsTargetProcess() {
    wchar_t path[MAX_PATH] = {};
    if (!GetModuleFileNameW(nullptr, path, MAX_PATH)) return false;

    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    return _wcsicmp(name, APMMD_TARGET_EXE_NAME) == 0;
}

DWORD WINAPI HookThread(LPVOID param) {
    apmmd_mm::EnsureTlsForCurrentThread((HMODULE)param);

    for (int i = 0; i < 300 && !GetModuleHandleW(L"d3d11.dll"); ++i) Sleep(100);

    if (IsTargetProcess()) {
        for (int i = 0; i < 300 && !GetModuleHandleW(APMMD_TARGET_MODULE); ++i) Sleep(100);
    }
    Sleep(300);

    // MinHook 内部无锁：初始化、下钩、摘钩必须都在本线程做完。
    // 这里先点着，kiero::init 里那句 MH_Initialize 会拿到 ALREADY_INITIALIZED。
    MH_Initialize();

    // 游戏帧回调也在这条线程上挂，保证所有 MH_* 都在同一线程
    if (IsTargetProcess() && il2::Bind()) {
        il2::AttachThread();
        il2::CaptureSnapshot();   // 必须在装钩子之前：钩子会改写函数头
        hook::Install();
        // MagicaCloth 时序确认探针（只读，失败不影响主功能）
        if (!hook::InstallClothTimingHook()) {
            APMMD_LOG("[!] 布料时序探针没挂上（不影响 MMD 播放）");
        }
        // 隐藏 UID：水印 ModuleNetworkInfoView.RefreshUidText（开关默认关，UI 里勾）
        if (!hook::InstallHideUidHook()) {
            APMMD_LOG("[!] 隐藏UID 钩子没挂上（不影响 MMD 播放）");
        }
        // 禁止待机动画：IdleBehaviorSystem.DoPersonalAnim（开关默认关，UI 里勾）
        if (!hook::InstallIdleGuardHook()) {
            APMMD_LOG("[!] 禁止待机动画 钩子没挂上（不影响 MMD 播放）");
        }
    }

    if (kiero::init(kiero::RenderType::D3D11) != kiero::Status::Success) {
        APMMD_LOG("[!] kiero init failed (d3d11?)");
        return 1;
    }

    if (kiero::bind(8, (void**)&g_present, (void*)hkPresent) != kiero::Status::Success) {
        APMMD_LOG("[!] bind Present(8) failed");
        return 1;
    }
    if (kiero::bind(13, (void**)&g_resize, (void*)hkResizeBuffers) != kiero::Status::Success) {
        APMMD_LOG("[!] bind ResizeBuffers(13) failed");
        return 1;
    }

    g_hooked = true;
    APMMD_LOG("[+] overlay hooked: Present/ResizeBuffers");
    return 0;
}

} // namespace

void Start(HMODULE self) {
    HANDLE th = CreateThread(nullptr, 0, HookThread, (LPVOID)self, 0, nullptr);
    if (th) CloseHandle(th);
    else    APMMD_LOG("[!] overlay thread create failed");
}

void Stop() {
    if (!g_hooked) return;
    kiero::unbind(8);
    kiero::unbind(13);
    kiero::shutdown();
    ReleaseRTV();
    g_hooked = false;
    APMMD_LOG("[-] overlay unhooked");
}

bool Ready() {
    return g_hooked;
}

bool Visible() {
    return g_visible;
}

void SetVisible(bool visible) {
    g_visible = visible;
}

} // namespace overlay
