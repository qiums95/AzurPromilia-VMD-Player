# AzurPromilia-VMD-Player

《蓝色星原：旅谣》（`AzurPromilia.exe`，Unity 2022.3 IL2CPP + 腾讯 ACE）的**游戏内 MMD 播放器**，
产物只有一个载荷 DLL：**`apmmd.dll`**。

用游戏自己的角色跳 MMD 动作（VMD / VPD），带表情、MMD 相机轨和音乐。

**English documentation: [README.md](README.md)**

---

> ## ⚠️ 本仓库不带注入器
>
> 这里**只有 DLL 载荷**。仓库内没有加载器、没有注入器、没有启动器、没有提权辅助，
> 也不处理任何反作弊 —— `apmmd.dll` 就是一个普通 DLL，**必须由你自己用工具把它加载进
> `AzurPromilia.exe`**（手动映射、`LoadLibrary` + `CreateRemoteThread`、调试器……都行）。
>
> 代码是按“**可能被手动映射**”的前提写的，因此不依赖 Windows 加载器来做 TLS / CRT 初始化
> （见 [手动映射约束](#手动映射约束)）。用 `LoadLibrary` 正常加载同样可以跑。
>
> 用什么加载、怎么加载，是使用者自己的事，不在本项目的授权范围与支持范围内。

---

## 功能

| 模块 | 说明 |
| --- | --- |
| 动作播放 | VMD 动作 + VPD 姿势套到游戏骨架，逐帧精确，支持循环 / 速度 / 幅度 |
| 重定向 | MMD 骨骼命名 → 游戏骨架，走语义角色表；三套参考骨架（`reference-pmx`、`reference-miku-unity`、`reference-endfield-standard-a`） |
| 表情 | VMD 表情轨映射到角色 BlendShape（`assets/azur_morph_map.json`） |
| 相机 | MMD 相机轨 —— 动作 VMD 内嵌，或独立的 `*_camera.vmd`；跟随 / 距离 / FOV 偏移 |
| 音乐 | MCI 播放（`.mp3 .wav .m4a .aac .ogg .wma .flac`），音量、静音、进度同步 |
| 覆盖层 | D3D11 `Present` 钩子 + Dear ImGui 菜单 |
| 布料 | MagicaCloth 姿势桥接 + 每件布料增益，让头发裙子跟着 MMD 姿势甩 |
| 附加 | 边缘光、描边、隐藏 UID、待机保护、布料时序钩子 |
| 诊断 | 只读探针：骨架树、BlendShape 名单、实体表、`ModelControl` 骨架路径 |

## 环境要求

- Windows 10/11 **x64**
- **Visual Studio 2022**（MSVC v143）+ Windows 10/11 SDK
- **CMake 3.15+**
- 游戏版本 **1.0.0.30** —— RVA 表与版本绑定（见 [版本绑定](#版本绑定)）

## 编译

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

或者用自带的脚本（CMake 不在 `PATH` 里也能找到）：

```powershell
powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Config Release
```

产物：

```
build\Release\apmmd.dll      # 载荷
build\Release\assets\        # 构建时自动铺到 DLL 旁边
dist\apmmd.dll               # 只有走 tools\build.ps1 才会生成
```

常用 CMake 选项：

| 选项 | 默认 | 含义 |
| --- | --- | --- |
| `-DAPMMD_RELEASE_LOG=ON` | `OFF` | Release 也保留日志（排错用，会留字符串痕迹） |
| `-DAPMMD_COPY_ASSETS=OFF` | `ON` | 不把 `assets\` 复制到产物目录 |
| `-DAPMMD_MAP=ON` | `OFF` | 生成 `.map` 文件（VMProtect 之类要用） |

DLL 用 `/MT` 静态 CRT 编译，**不需要** VC++ 运行库。
实测依赖：`KERNEL32`、`USER32`、`WINMM`、`D3DCOMPILER_47`、`SHELL32`、`IMM32`。

## 部署

把 DLL 和 assets 放到你的加载器期望的位置，assets 目录必须和 `apmmd.dll` **同级**：

```
<你的加载器目录>\
    apmmd.dll
    assets\
        azur_morph_map.json
        reference-pmx.json
        reference-miku-unity.json
        reference-endfield-standard-a.json
```

运行时的 assets 查找顺序：

1. `<apmmd.dll 所在目录>\assets\`
2. `%APPDATA%\AzurPromilia\MMDPlayer\assets\`
3. `<宿主 exe 所在目录>\assets\`

日志：`%TEMP%\apmmd_<pid>.log`。

## 游戏内快捷键

| 按键 | 作用 |
| --- | --- |
| `Insert` | 开关菜单 |
| `Delete` | 紧急停止渲染 |
| `P` | 播放 / 暂停 |
| `O` | 回到 0 帧重播 |

## 目录结构

```
CMakeLists.txt          构建 apmmd.dll（唯一的 target）
src/
  dllmain.cpp           入口：自身模块、日志、Worker 线程
  target.h              目标事实（进程名、模块名、dump 版本）
  manual_map_tls.h      手动映射后给自建线程补 TLS
  core/                 日志、模块路径 / assets 查找
  il2cpp/               导出表、对象原语、RVA 表与序言校验
  game/                 Unity 绑定、实体表、骨架、探针、布料 / 边缘光 / 描边
  mmd/                  VMD/VPD 解析 + 重定向（移植自 Cabbird BetterPose）
  hook/                 RunAfterLateUpdate 帧回调、布料时序、隐藏 UID、待机保护
  playback/             播放器、音乐、相机
  render/               D3D11 Present 钩子 + ImGui 后端
  ui/                   菜单
assets/                 参考骨架 + 蓝色星原表情映射
thirdparty/             Dear ImGui、kiero、MinHook、stb_image、nlohmann/json
tools/build.ps1         一键构建脚本
```

## 手动映射约束

如果你自己写加载器，代码里有这些前提：

1. **禁止函数内 static 对象**。手动映射的镜像跳过 `LdrpAllocateTls`，magic static 初始化
   会被跳过，拿到全 0 内存。用文件作用域全局 + 显式初始化函数。
2. **禁止 `thread_local`**。游戏自己的线程没有本模块的 TLS 槽。
3. **加载期不做动态初始化**。文件作用域只放常量初始化的东西。
4. **自建线程第一行必须** `apmmd_mm::EnsureTlsForCurrentThread(self)`（仓库里的 Worker 已经这么做了）。
5. **必须 `/MT`**，且不能设 `/ENTRY:DllMain` —— 要靠 `_DllMainCRTStartup` 初始化 CRT。
6. 可选：加载器若在 `DLL_PROCESS_ATTACH` 时把源 DLL 的绝对路径写进 `lpReserved`，
   DLL 会用它定位 `assets\`；为空则回退 `GetModuleFileNameW`。

线程边界：只有游戏线程（`RunAfterLateUpdate` detour 内）碰 Unity / IL2CPP 对象；
渲染线程只读快照、画 ImGui；所有 `MH_*` 调用都在 `render/overlay.cpp` 的同一个线程里。

## 版本绑定

所有 RVA 都在 [`src/il2cpp/offsets.h`](src/il2cpp/offsets.h)，每条都带序言字节做烟测，
只对 **1.0.0.30** 成立。启动时会拿 `GameAssembly.dll` 的实际字节校验；序言失配时
DLL 整体降级（只报状态，不写骨骼）。要支持别的版本，从 dump 重新取 RVA 并更新序言字节。

## 许可证

**AGPL-3.0-only**。全文见 [LICENSE.txt](LICENSE.txt)，第三方归属见 [NOTICE](NOTICE)。

本项目包含或派生自第三方代码：

- `src/mmd/*` —— 移植自 Cabbird 的 *BetterPose* 插件，**AGPL-3.0-only**
- `thirdparty/` —— Dear ImGui（MIT）、kiero（MIT）、MinHook（BSD-2-Clause）、
  stb_image（Public Domain / MIT）、nlohmann/json（MIT）
- `assets/reference-*.json` —— 骨骼数据派生自特定 MMD 模型，那些模型的角色使用规约
  独立于本仓库的许可证

因为重定向算法层是 AGPL-3.0-only，整体按 AGPL-3.0-only 分发。

## 免责声明

业余 / 学习项目，**按原样**提供，不附带任何担保。与游戏开发商、发行商无关联，
也未获其认可或支持。修改运行中的在线游戏可能违反其服务条款，并可能导致账号被封禁。
游戏内存在腾讯 ACE（AntiCheatExpert）；**本项目不绕过、不关闭、不规避它**，也不包含
任何加载器。使用本代码的方式及由此产生的合规责任由使用者自行承担。
