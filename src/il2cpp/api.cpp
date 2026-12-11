#include "api.h"

#include <Windows.h>
#include <cstring>

namespace il2 {

Api g_api{};

namespace {

HMODULE  g_module = nullptr;
bool     g_ready = false;

constexpr size_t kMaxImages = 512;
const void* g_images[kMaxImages]{};
size_t      g_imageCount = 0;

template <typename T>
void BindOne(T& slot, HMODULE mod, const char* name) {
    slot = reinterpret_cast<T>(GetProcAddress(mod, name));
}

} // namespace

bool Bind() {
    if (g_ready) return true;

    if (!g_module) g_module = GetModuleHandleW(L"GameAssembly.dll");
    if (!g_module) return false;

    HMODULE m = g_module;
    BindOne(g_api.domain_get, m, "il2cpp_domain_get");
    BindOne(g_api.thread_attach, m, "il2cpp_thread_attach");
    BindOne(g_api.domain_get_assemblies, m, "il2cpp_domain_get_assemblies");
    BindOne(g_api.assembly_get_image, m, "il2cpp_assembly_get_image");
    BindOne(g_api.class_from_name, m, "il2cpp_class_from_name");
    BindOne(g_api.class_get_type, m, "il2cpp_class_get_type");
    BindOne(g_api.type_get_object, m, "il2cpp_type_get_object");
    BindOne(g_api.class_get_parent, m, "il2cpp_class_get_parent");
    BindOne(g_api.class_get_field_from_name, m, "il2cpp_class_get_field_from_name");
    BindOne(g_api.field_get_offset, m, "il2cpp_field_get_offset");
    BindOne(g_api.class_get_method_from_name, m, "il2cpp_class_get_method_from_name");
    BindOne(g_api.runtime_invoke, m, "il2cpp_runtime_invoke");
    BindOne(g_api.object_get_class, m, "il2cpp_object_get_class");
    BindOne(g_api.gchandle_new, m, "il2cpp_gchandle_new");
    BindOne(g_api.gchandle_get_target, m, "il2cpp_gchandle_get_target");
    BindOne(g_api.gchandle_free, m, "il2cpp_gchandle_free");
    BindOne(g_api.array_length, m, "il2cpp_array_length");
    BindOne(g_api.string_new, m, "il2cpp_string_new");
    BindOne(g_api.class_get_name, m, "il2cpp_class_get_name");
    BindOne(g_api.image_get_name, m, "il2cpp_image_get_name");
    BindOne(g_api.object_new, m, "il2cpp_object_new");  // 可选，缺了探针降级
    BindOne(g_api.image_get_class_count, m, "il2cpp_image_get_class_count");  // 可选
    BindOne(g_api.image_get_class, m, "il2cpp_image_get_class");              // 可选
    BindOne(g_api.method_get_name, m, "il2cpp_method_get_name");              // 可选

    if (!g_api.domain_get || !g_api.thread_attach || !g_api.class_from_name ||
        !g_api.domain_get_assemblies || !g_api.assembly_get_image ||
        !g_api.runtime_invoke || !g_api.gchandle_new) {
        return false;
    }

    g_ready = true;
    return true;
}

bool Ready() {
    return g_ready;
}

uintptr_t Base() {
    return reinterpret_cast<uintptr_t>(g_module);
}

bool AttachThread() {
    if (!Bind()) return false;

    void* domain = g_api.domain_get();
    if (!domain) return false;
    return g_api.thread_attach(domain) != nullptr;
}

namespace {

void EnsureImages() {
    if (g_imageCount) return;
    if (!g_api.domain_get_assemblies) return;

    void* domain = g_api.domain_get();
    if (!domain) return;

    size_t count = 0;
    const void** asms = g_api.domain_get_assemblies(domain, &count);
    if (!asms) return;

    for (size_t i = 0; i < count && g_imageCount < kMaxImages; ++i) {
        if (!asms[i]) continue;
        const void* img = g_api.assembly_get_image(asms[i]);
        if (img) g_images[g_imageCount++] = img;
    }
}

} // namespace

const void* FindImage(const char* imageName) {
    if (!Ready() || !imageName) return nullptr;
    EnsureImages();

    for (size_t i = 0; i < g_imageCount; ++i) {
        const char* n = g_api.image_get_name ? g_api.image_get_name(g_images[i]) : nullptr;
        if (n && _stricmp(n, imageName) == 0) return g_images[i];
    }
    return nullptr;
}

void* FindClass(const char* namespaze, const char* name) {
    if (!Ready() || !name) return nullptr;
    EnsureImages();

    for (size_t i = 0; i < g_imageCount; ++i) {
        void* k = g_api.class_from_name(g_images[i], namespaze, name);
        if (k) return k;
    }
    return nullptr;
}

void* FindClassBySuffix(const char* name) {
    if (!Ready() || !name) return nullptr;
    if (!g_api.image_get_class_count || !g_api.image_get_class || !g_api.class_get_name) {
        return nullptr;
    }
    EnsureImages();

    for (size_t i = 0; i < g_imageCount; ++i) {
        const uint32_t n = g_api.image_get_class_count(g_images[i]);
        // 防御：万一返回的是 size_t 而高位有垃圾，别真去遍历 40 亿个
        const uint32_t cap = (n > 200000u) ? 200000u : n;
        for (uint32_t j = 0; j < cap; ++j) {
            void* k = const_cast<void*>(g_api.image_get_class(g_images[i], j));
            if (!k) continue;

            const char* full = g_api.class_get_name(k);
            if (!full) continue;
            const char* tail = strrchr(full, '/');   // 嵌套类取最后一段
            if (_stricmp(tail ? tail + 1 : full, name) == 0) return k;
        }
    }
    return nullptr;
}

const void* FindMethod(void* klass, const char* name, int argc) {
    if (!Ready() || !klass || !name) return nullptr;
    return g_api.class_get_method_from_name(klass, name, argc);
}

size_t FieldOffset(void* klass, const char* name) {
    if (!Ready() || !klass || !name) return static_cast<size_t>(-1);
    void* f = g_api.class_get_field_from_name(klass, name);
    if (!f) return static_cast<size_t>(-1);
    return g_api.field_get_offset(f);
}

void* InvokeStatic(const void* method, void** params) {
    if (!Ready() || !method) return nullptr;
    void* exc = nullptr;
    return g_api.runtime_invoke(method, nullptr, params, &exc);
}

} // namespace il2
