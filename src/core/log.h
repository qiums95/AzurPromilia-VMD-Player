#pragma once
// ============================================================================
//  Dll/src/core/log.h  ·  极薄日志
//
//  - Debug 构建写 %TEMP%\apmmd_<pid>.log（UTF-8 BOM），Release 全部展开成空。
//  - 不碰 std::string / std::ofstream：这个 DLL 是手动映射进来的，
//    加载期动态初始化不可靠，日志必须能在任何阶段用。
//  - 宏名是 APMMD_LOG 而不是 LogText：imgui.h 里也有 LogText 声明，
//    用同名宏会把它改坏（C2062）。
// ============================================================================

#ifndef APMMD_ENABLE_LOG
#define APMMD_ENABLE_LOG 0
#endif

namespace core {

bool LogOpen();
void LogClose();
void LogText(const char* text);
void Logf(const char* fmt, ...);

} // namespace core

#if APMMD_ENABLE_LOG
#define APMMD_LOG(...) ::core::Logf(__VA_ARGS__)
#else
#define APMMD_LOG(...) ((void)0)
#endif
