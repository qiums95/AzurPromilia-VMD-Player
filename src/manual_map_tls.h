#pragma once
// ============================================================================
//  src/manual_map_tls.h  ·  手动映射后的 TLS 补丁
//
//  手动映射不经过加载器的 LdrpAllocateTls：
//    · 镜像的 AddressOfIndex 没有被写（静态 CRT 的 _tls_index 还是 0）
//    · 新线程的 TLS 块不会被加载器按模板拷贝
//  结果就是静态 CRT 的魔法静态会去读写宿主模块的 TLS 槽，行为随机。
//
//  调用方的加载器需要自己给“主线程”补一次（本仓库不带加载器）；本头文件
//  负责给 DLL 自己创建的每个线程补一次（调用点：线程函数第一行）。
//
//  加载器正常 LoadLibrary 时 _tls_index 和块都已存在，函数直接返回。
// ============================================================================

#include <windows.h>

// 静态 CRT 的 TLS 索引，链接器提供。
extern "C" unsigned long _tls_index;

namespace apmmd_mm {

inline void EnsureTlsForCurrentThread(HMODULE self) {
    static bool s_indexReady = false;

    BYTE* base = reinterpret_cast<BYTE*>(self);
    if (!base) return;

    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_TLS];
    if (!dir.Size || !dir.VirtualAddress) return;

    if (!s_indexReady) {
        if (_tls_index == 0) {
            DWORD idx = TlsAlloc();
            if (idx == TLS_OUT_OF_INDEXES) return;
            _tls_index = idx;
        }
        if (_tls_index == TLS_OUT_OF_INDEXES) return;
        s_indexReady = true;
    }
    if (TlsGetValue(_tls_index)) return;

    auto* tls = reinterpret_cast<IMAGE_TLS_DIRECTORY*>(base + dir.VirtualAddress);
    SIZE_T rawSize = static_cast<SIZE_T>(tls->EndAddressOfRawData - tls->StartAddressOfRawData);
    SIZE_T tlsSize = rawSize + static_cast<SIZE_T>(tls->SizeOfZeroFill);
    if (!tlsSize) return;

    BYTE* block = reinterpret_cast<BYTE*>(
        VirtualAlloc(nullptr, tlsSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!block) return;

    if (rawSize) CopyMemory(block, reinterpret_cast<const void*>(tls->StartAddressOfRawData), rawSize);
    if (tlsSize > rawSize) ZeroMemory(block + rawSize, tlsSize - rawSize);
    TlsSetValue(_tls_index, block);
}

} // namespace apmmd_mm
