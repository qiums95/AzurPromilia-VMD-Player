#include "obj.h"

#include <Windows.h>
#include <cstring>

namespace il2 {

bool SafeRead(uintptr_t address, void* dst, size_t size) {
    if (!address || !dst || !size) return false;
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(address), size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void* ReadPtr(uintptr_t address) {
    void* p = nullptr;
    SafeRead(address, &p, sizeof(p));
    return p;
}

int32_t ReadI32(uintptr_t address) {
    int32_t v = 0;
    SafeRead(address, &v, sizeof(v));
    return v;
}

uint32_t ReadU32(uintptr_t address) {
    uint32_t v = 0;
    SafeRead(address, &v, sizeof(v));
    return v;
}

float ReadF32(uintptr_t address) {
    float v = 0.f;
    SafeRead(address, &v, sizeof(v));
    return v;
}

bool IsAlive(void* unityObject) {
    if (!unityObject) return false;
    return ReadPtr(reinterpret_cast<uintptr_t>(unityObject) + kObjectCachedPtr) != nullptr;
}

std::string StringToUtf8(void* il2cppString) {
    std::string out;
    if (!il2cppString) return out;

    int32_t length = 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(il2cppString) + kStringLength, &length, sizeof(length)))
        return out;
    if (length <= 0) return out;
    if (length > 4096) length = 4096;

    const uintptr_t chars = reinterpret_cast<uintptr_t>(il2cppString) + kStringChars;
    out.reserve(static_cast<size_t>(length));

    for (int32_t i = 0; i < length; ++i) {
        uint16_t ch = 0;
        if (!SafeRead(chars + static_cast<uintptr_t>(i) * sizeof(uint16_t), &ch, sizeof(ch))) break;

        if (ch < 0x80) {
            out.push_back(static_cast<char>(ch));
        } else if (ch < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (ch >> 6)));
            out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
        } else if (ch >= 0xD800 && ch <= 0xDBFF) {
            uint16_t low = 0;
            if (i + 1 < length &&
                SafeRead(chars + static_cast<uintptr_t>(i + 1) * sizeof(uint16_t), &low, sizeof(low)) &&
                low >= 0xDC00 && low <= 0xDFFF) {
                ++i;
                const uint32_t cp = 0x10000u + ((static_cast<uint32_t>(ch) - 0xD800u) << 10) +
                                    (static_cast<uint32_t>(low) - 0xDC00u);
                out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else {
                out.push_back('?');
            }
        } else {
            out.push_back(static_cast<char>(0xE0 | (ch >> 12)));
            out.push_back(static_cast<char>(0x80 | ((ch >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (ch & 0x3F)));
        }
    }
    return out;
}

} // namespace il2
