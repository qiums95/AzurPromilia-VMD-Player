#pragma once
// ============================================================================
//  Dll/src/ui/menu.h  ·  ImGui 菜单
// ============================================================================

namespace menu {

// ImGui 上下文创建之后、后端初始化之前调（加载字体）
void Init();

// 每帧在 NewFrame / Render 之间调
void Render(bool visible);

} // namespace menu
