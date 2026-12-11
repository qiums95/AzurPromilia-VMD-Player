#pragma once
// ============================================================================
//  src/target.h  ·  目标常量
//
//  目标：蓝色星原：旅谣（AzurPromilia）
//        Unity 2022.3 IL2CPP（GameAssembly.dll）+ 腾讯 ACE（AntiCheatExpert）
//
//  这里只放“目标是谁”的事实，不放任何注入/加载逻辑。
//  改游戏版本/安装位置只改这一处。本仓库不提供加载器，下面的路径常量只做
//  信息展示（UI 里报状态用）。
// ============================================================================

// 进程名（toolhelp 比对用）
#define APMMD_TARGET_EXE_NAME       L"AzurPromilia.exe"

// 游戏本体默认路径（信息展示用；实际加载由使用者自己的加载器决定）。
#define APMMD_TARGET_DEFAULT_PATH   L"D:\\Game\\AzurPromilia\\AzurPromilia_Game\\AzurPromilia.exe"

// 启动器传给游戏本体的启动项（抓包所得，不带它游戏可能停在登录/校验）
#define APMMD_TARGET_LAUNCH_ARGS    L"-start=azurpromilia_launcher"

// IL2CPP 运行时模块名（dump / 运行时原语都靠它）
#define APMMD_TARGET_MODULE         L"GameAssembly.dll"

// 反作弊目录（相对游戏根目录）
#define APMMD_TARGET_ACE_DIR        L"AntiCheatExpert"

// 展示名
#define APMMD_TARGET_DISPLAY        L"蓝色星原：旅谣 (AzurPromilia)"

// 载荷 DLL 名
#define APMMD_PAYLOAD_DLL           L"apmmd.dll"

// 本仓库对应的 dump 版本；RVA 表与它绑定，换版本必须重做 il2cpp/offsets.h
#define APMMD_DUMP_VERSION          "1.0.0.30"
