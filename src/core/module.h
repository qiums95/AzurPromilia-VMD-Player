#pragma once
// ============================================================================
//  src/core/module.h  ·  自身模块信息
//
//  手动映射进来的 DLL 不在加载器模块表里：
//    GetModuleHandleExW(FROM_ADDRESS) / GetModuleFileNameW 都拿不到它。
//  所以约定：加载器可以把源 DLL 的绝对路径塞进 lpReserved 传给 DllMain，
//  这里存下来；没有就回退 GetModuleFileNameW。
// ============================================================================

#include <Windows.h>

namespace core {

// DllMain 里调一次；path 可为空（IAT 注入等场景）
void SetSelfModule(HMODULE mod, const wchar_t* path);

HMODULE SelfModule();

// 本 DLL 所在目录（带结尾反斜杠），UTF-8；拿不到返回空串
const char* ModuleDirectory();

// 在几个候选位置找 assets 下的文件，返回 UTF-8 绝对路径；找不到返回空串
// 顺序：DLL 目录、%APPDATA%\AzurPromilia\MMDPlayer、宿主 exe 目录
const char* FindAsset(const char* fileName, char* out, size_t cap);

} // namespace core
