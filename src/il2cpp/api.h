#pragma once
// ============================================================================
//  Dll/src/il2cpp/api.h  ·  IL2CPP 导出表
//
//  只解析真正用得到的 il2cpp_* 导出。全部是常量初始化，加载期不跑动态初始化
//  （手动映射的镜像里 _initterm 不可靠）。
//
//  两条调用路线：
//    1) 初始化期：class_from_name / class_get_method_from_name / runtime_invoke
//    2) 每帧热路径：Base() + RVA 直调原生函数（见 offsets.h），不经过 invoke
// ============================================================================

#include <cstdint>
#include <cstddef>

namespace il2 {

struct Api {
    void* (*domain_get)();
    void* (*thread_attach)(void* domain);
    const void** (*domain_get_assemblies)(const void* domain, size_t* size);
    const void* (*assembly_get_image)(const void* assembly);
    void* (*class_from_name)(const void* image, const char* namespaze, const char* name);
    const void* (*class_get_type)(void* klass);
    void* (*type_get_object)(const void* type);
    void* (*class_get_parent)(void* klass);
    void* (*class_get_field_from_name)(void* klass, const char* name);
    size_t (*field_get_offset)(void* field);
    const void* (*class_get_method_from_name)(void* klass, const char* name, int argc);
    void* (*runtime_invoke)(const void* method, void* obj, void** params, void** exc);
    void* (*object_get_class)(void* obj);
    uint32_t (*gchandle_new)(void* obj, bool pinned);
    void* (*gchandle_get_target)(uint32_t handle);
    void (*gchandle_free)(uint32_t handle);
    uint32_t (*array_length)(void* array);
    void* (*string_new)(const char* str);
    const char* (*class_get_name)(void* klass);
    const char* (*image_get_name)(const void* image);
    void* (*object_new)(void* klass);  // il2cpp_object_new，布料探针造 HashSet 用；可缺

    // 按 image 枚举类（FindClass 的兜底用）。三个都可缺，缺了就只走名字查找。
    uint32_t (*image_get_class_count)(const void* image);
    const void* (*image_get_class)(const void* image, uint32_t index);
    // MethodInfo -> 方法名。虚拟槽位（Entity.Transmit）没法用序言校验，靠它验名。
    const char* (*method_get_name)(const void* method);
};

extern Api g_api;

// 解析 GameAssembly.dll 与全部导出；重复调用只做一次。没加载就返回 false。
bool Bind();
bool Ready();

// 模块基址（RVA 加上它就是函数地址）
uintptr_t Base();

// 把当前线程挂到 IL2CPP 的 GC 上；从非游戏线程碰托管对象前必须先来一次。
bool AttachThread();

// 按镜像名找 image（"Assembly-CSharp.dll" / "UnityEngine.CoreModule.dll" …）
const void* FindImage(const char* imageName);

// 跨所有 image 找类；找不到返回 nullptr。
void* FindClass(const char* namespaze, const char* name);

// FindClass 的兜底：遍历所有 image 的全部类，按「类名最后一段」精确匹配。
// （嵌套类 Assembly-CSharp 里是 Outer/Inner，所以取 '/' 之后那一段。）
// 用途：命名空间写错、或者游戏改了命名空间但类名没变时还能命中。
// 代价：一次全量遍历（Assembly-CSharp 几万个类），只适合初始化期调一次。
void* FindClassBySuffix(const char* name);

// 找方法；找不到返回 nullptr。
const void* FindMethod(void* klass, const char* name, int argc);

// 按名字取实例字段偏移；失败返回 (size_t)-1。
size_t FieldOffset(void* klass, const char* name);

// 调一个无参静态方法（返回对象指针，可空）。
void* InvokeStatic(const void* method, void** params);

} // namespace il2
