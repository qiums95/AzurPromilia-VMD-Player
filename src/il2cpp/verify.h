#pragma once
// ============================================================================
//  Dll/src/il2cpp/verify.h  ·  RVA 序言校验
//
//  每个 RVA 在首次使用前对 GameAssembly.dll 的实际字节做一次比对。
//  全过 → 允许走原生直调；有失配 → 调用方必须降级（只报状态，不写骨骼）。
// ============================================================================

#include <cstdint>
#include <cstddef>

namespace il2 {

// rva + 模块基址
uintptr_t At(uintptr_t rva);

// 逐条比对 offsets.h 里的 kProbes。返回通过条数；total 回填总数。
// 失败项的名字写进 firstFailure（可为空）。
int VerifyPrologues(char* firstFailure, size_t cap, int* total);

// 在任何钩子装上之前调一次，把校验结果缓存下来。
// 之后菜单/状态栏读缓存 —— 钩子会改写目标函数头，再验就会误报。
void CaptureSnapshot();

int SnapshotOk();
int SnapshotTotal();
const char* SnapshotFirstFailure();

// 只验一条
bool VerifyOne(const char* name, uintptr_t rva, const uint8_t* head, size_t len);

} // namespace il2
