cmake_minimum_required(VERSION 3.15)

# ============================================================================
#  AzurPromilia-VMD-Player  ·  apmmd.dll
#
#  目标：蓝色星原：旅谣（AzurPromilia.exe，Unity 2022.3 IL2CPP + ACE）
#
#  本仓库只构建载荷 DLL，**不包含任何注入器**。加载方式由使用者自行负责
#  （手动映射、LoadLibrary 均可）。
#
#  编译约定：
#    /MT  静态 CRT —— 手动映射后没有加载器帮忙找 MSVCP140/VCRUNTIME140
#    不设 /ENTRY —— 默认 _DllMainCRTStartup 才会先初始化 CRT
#    /GS- /guard:cf- —— MinHook trampoline 与手写入口场景，故意关掉
#
#  用法：
#      cmake -S . -B build -G "Visual Studio 17 2022" -A x64
#      cmake --build build --config Release
# ============================================================================

set(CMAKE_SYSTEM_NAME Windows)

project(apmmd CXX C)

# mmd_morph_map.hpp 用了 std::string::starts_with 和 std::span，需要 C++20
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
set(TP_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty")
set(ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets")

# ── 核心 ────────────────────────────────────────────────────────────────────
set(PROJECT_SOURCES
    "${SRC_DIR}/dllmain.cpp"
    "${SRC_DIR}/core/log.cpp"
    "${SRC_DIR}/core/module.cpp"
)

# ── IL2CPP 访问层 ───────────────────────────────────────────────────────────
set(IL2CPP_DIR "${SRC_DIR}/il2cpp")
list(APPEND PROJECT_SOURCES
    "${IL2CPP_DIR}/api.cpp"
    "${IL2CPP_DIR}/obj.cpp"
    "${IL2CPP_DIR}/verify.cpp"
)

# ── 游戏绑定层 ──────────────────────────────────────────────────────────────
set(GAME_DIR "${SRC_DIR}/game")
list(APPEND PROJECT_SOURCES
    "${GAME_DIR}/unity.cpp"
    "${GAME_DIR}/entity.cpp"
    "${GAME_DIR}/skeleton.cpp"
    "${GAME_DIR}/probe.cpp"
    "${GAME_DIR}/cloth_probe.cpp"
    "${GAME_DIR}/cloth_params.cpp"
    "${GAME_DIR}/rim_light.cpp"
    "${GAME_DIR}/outline.cpp"
)

# ── MMD 算法层（搬运自 Cabbird BetterPose，AGPL-3.0-only）───────────────────
#  mmd_retarget.cpp 是唯一的编译单元，其余都是 header-only。
set(MMD_DIR "${SRC_DIR}/mmd")
list(APPEND PROJECT_SOURCES
    "${MMD_DIR}/mmd_retarget.cpp"
)

# ── 帧回调 / 渲染 / 界面 ────────────────────────────────────────────────────
list(APPEND PROJECT_SOURCES
    "${SRC_DIR}/hook/frame_tick.cpp"
    "${SRC_DIR}/hook/cloth_timing.cpp"
    "${SRC_DIR}/hook/hide_uid.cpp"
    "${SRC_DIR}/hook/idle_guard.cpp"
    "${SRC_DIR}/playback/player.cpp"
    "${SRC_DIR}/playback/music.cpp"
    "${SRC_DIR}/playback/camera.cpp"
    "${SRC_DIR}/render/overlay.cpp"
    "${SRC_DIR}/ui/menu.cpp"
)

# ── ImGui（DX11 + Win32 后端）──────────────────────────────────────────────
set(IMGUI_DIR "${TP_DIR}/imgui")
list(APPEND PROJECT_SOURCES
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_dx11.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_win32.cpp"
)

# ── kiero（只开 D3D11 后端；bind 内部走 MinHook）───────────────────────────
list(APPEND PROJECT_SOURCES
    "${TP_DIR}/kiero/kiero.cpp"
)

# ── MinHook（x64 只要 hde64）──────────────────────────────────────────────
list(APPEND PROJECT_SOURCES
    "${TP_DIR}/minhook/src/buffer.c"
    "${TP_DIR}/minhook/src/hook.c"
    "${TP_DIR}/minhook/src/trampoline.c"
    "${TP_DIR}/minhook/src/hde/hde64.c"
)

option(APMMD_RELEASE_LOG "Release 也保留日志（排错用，会留字符串痕迹）" OFF)
if(APMMD_RELEASE_LOG)
    set(APMMD_LOG_VALUE 1)
else()
    set(APMMD_LOG_VALUE 0)
endif()

add_library(${PROJECT_NAME} SHARED ${PROJECT_SOURCES})

target_include_directories(${PROJECT_NAME} PRIVATE
    "${SRC_DIR}"
    "${IMGUI_DIR}"
    "${IMGUI_DIR}/backends"
    "${TP_DIR}/kiero"
    "${TP_DIR}/minhook/include"
    "${TP_DIR}/stb"
    "${TP_DIR}"
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS
    $<$<CONFIG:Debug>:APMMD_ENABLE_LOG=1>
    $<$<NOT:$<CONFIG:Debug>>:APMMD_ENABLE_LOG=${APMMD_LOG_VALUE}>
)

target_compile_options(${PROJECT_NAME} PRIVATE
    /W3
    /utf-8
    "$<$<NOT:$<CONFIG:Debug>>:/O2>"
    /Oi
    /GS-
    /guard:cf-
)

target_link_options(${PROJECT_NAME} PRIVATE
    /INCREMENTAL:NO
    /MANIFEST:NO
    "$<$<CONFIG:Debug>:/DEBUG>"
)

# d3dcompiler: imgui_impl_dx11 里 D3DCompile 编 shader
# dwmapi     : imgui_impl_win32 的 EnableAlphaCompositing
# winmm      : mmd_music.hpp 的 MCI 音频
# shell32    : 打开探针输出目录
target_link_libraries(${PROJECT_NAME} PRIVATE
    kernel32.lib user32.lib gdi32.lib d3d11.lib dxgi.lib winmm.lib
    d3dcompiler.lib dwmapi.lib shell32.lib ole32.lib comdlg32.lib)

set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "apmmd")

# 运行时按 <dll 目录>\assets\ 找参考骨架和表情映射，构建后顺手铺一份到输出目录
option(APMMD_COPY_ASSETS "Build 后把 assets\\ 复制到产物目录" ON)
if(APMMD_COPY_ASSETS AND EXISTS "${ASSETS_DIR}")
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${ASSETS_DIR}" "$<TARGET_FILE_DIR:${PROJECT_NAME}>/assets"
        COMMENT "Copying assets/ next to apmmd.dll")
endif()

option(APMMD_MAP "Generate .map files for VMProtect" OFF)
if(APMMD_MAP)
    target_link_options(${PROJECT_NAME} PRIVATE
        "/MAP:${CMAKE_BINARY_DIR}/${PROJECT_NAME}.map")
endif()
