#pragma once
// ============================================================================
//  Dll/src/il2cpp/obj.h  ·  托管对象内存原语
//
//  全部读操作走 SEH，失败返回 false 而不是抛。__try 不能进需要对象展开的函数，
//  所以每个原语都 __declspec(noinline)。
//
//  布局（IL2CPP x64，1.0.0.30，与 XC-lsxy 的 offsets.h 一致）：
//    UnityEngine.Object.m_CachedPtr   +0x10
//    Il2CppArray 元素起点              +0x20
//    Il2CppString 长度 +0x10 / 字符 +0x14（UTF-16）
// ============================================================================

#include <cstdint>
#include <cstddef>
#include <string>

namespace il2 {

constexpr uintptr_t kObjectCachedPtr = 0x10;
constexpr uintptr_t kArrayData       = 0x20;
constexpr uintptr_t kStringLength    = 0x10;
constexpr uintptr_t kStringChars     = 0x14;

__declspec(noinline) bool SafeRead(uintptr_t address, void* dst, size_t size);

template <typename T>
inline bool Read(uintptr_t address, T& out) {
    return SafeRead(address, &out, sizeof(T));
}

__declspec(noinline) void*     ReadPtr(uintptr_t address);
__declspec(noinline) int32_t   ReadI32(uintptr_t address);
__declspec(noinline) uint32_t  ReadU32(uintptr_t address);
__declspec(noinline) float     ReadF32(uintptr_t address);

// UnityEngine.Object 是否还活着（m_CachedPtr 非空）
bool IsAlive(void* unityObject);

// Il2CppString* -> UTF-8
std::string StringToUtf8(void* il2cppString);

// 数组元素地址（调用方保证 index 越界检查）
inline uintptr_t ArrayElement(void* arr, size_t index, size_t stride) {
    return reinterpret_cast<uintptr_t>(arr) + kArrayData + index * stride;
}

} // namespace il2
