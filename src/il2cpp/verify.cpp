#include "verify.h"
#include "api.h"
#include "obj.h"
#include "offsets.h"

#include <cstring>

namespace il2 {

uintptr_t At(uintptr_t rva) {
    const uintptr_t base = Base();
    return base ? base + rva : 0;
}

bool VerifyOne(const char* /*name*/, uintptr_t rva, const uint8_t* head, size_t len) {
    const uintptr_t addr = At(rva);
    if (!addr || !head || !len) return false;

    uint8_t actual[16]{};
    if (len > sizeof(actual)) len = sizeof(actual);
    if (!SafeRead(addr, actual, len)) return false;
    return std::memcmp(actual, head, len) == 0;
}

int VerifyPrologues(char* firstFailure, size_t cap, int* total) {
    if (firstFailure && cap) firstFailure[0] = 0;
    if (total) *total = static_cast<int>(rva::kProbeCount);

    int ok = 0;
    for (size_t i = 0; i < rva::kProbeCount; ++i) {
        const auto& p = rva::kProbes[i];
        if (VerifyOne(p.name, p.rva, p.head, sizeof(p.head))) {
            ++ok;
        } else if (firstFailure && cap && !firstFailure[0]) {
            _snprintf_s(firstFailure, cap, _TRUNCATE, "%s @0x%llX",
                        p.name, static_cast<unsigned long long>(p.rva));
        }
    }
    return ok;
}

namespace {
int  g_snapOk = -1;
int  g_snapTotal = 0;
char g_snapFail[160] = {};

bool g_snapTaken = false;
} // namespace

void CaptureSnapshot() {
    if (g_snapTaken) return;
    g_snapTaken = true;
    g_snapOk = VerifyPrologues(g_snapFail, sizeof(g_snapFail), &g_snapTotal);
}

int SnapshotOk() { return g_snapOk; }
int SnapshotTotal() { return g_snapTotal; }
const char* SnapshotFirstFailure() { return g_snapFail; }

} // namespace il2
