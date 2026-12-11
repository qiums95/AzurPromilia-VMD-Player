# AzurPromilia-VMD-Player

An **in-game MMD motion player** for *Azur Promilia* (蓝色星原：旅谣, `AzurPromilia.exe`,
Unity 2022.3 IL2CPP + Tencent ACE), shipped as a single payload DLL: **`apmmd.dll`**.

Play MMD motions (VMD) and poses (VPD) on the game's own characters — with facial
expressions, an MMD camera track and music.

**Chinese documentation: [README.zh-CN.md](README.zh-CN.md)**

---

> ## ⚠️ This repository does NOT ship an injector
>
> It contains the DLL payload **only**. There is no loader, no injector, no launcher,
> no elevation helper and no anti-cheat handling in this repository — `apmmd.dll` is
> just a DLL, and **you have to load it into `AzurPromilia.exe` with your own tool**
> (manual mapping, `LoadLibrary` + `CreateRemoteThread`, a debugger, …).
>
> The DLL is written assuming it may be **manually mapped**, so it never relies on the
> Windows loader for TLS or CRT setup (see [Manual-mapping constraints](#manual-mapping-constraints)).
> It still runs fine when loaded normally with `LoadLibrary`.
>
> Whatever you use to load it is your responsibility, and it is not covered by this
> project's license grant or support.

---

## Features

| Area | What it does |
| --- | --- |
| Motion playback | VMD motion + VPD pose on the game's skeleton, frame-accurate, loop / speed / amplitude |
| Retargeting | MMD bone naming → game skeleton via a semantic role table; three reference skeletons (`reference-pmx`, `reference-miku-unity`, `reference-endfield-standard-a`) |
| Expressions | VMD morph tracks mapped to the character's BlendShapes (`assets/azur_morph_map.json`) |
| Camera | MMD camera track — embedded in the motion VMD, or a separate `*_camera.vmd`; follow / distance / FOV offsets |
| Music | MCI playback (`.mp3 .wav .m4a .aac .ogg .wma .flac`), volume, mute, position sync |
| Overlay | Dear ImGui menu drawn from a D3D11 `Present` hook |
| Cloth | MagicaCloth pose bridging + per-cloth gain so hair/skirt react to the MMD pose |
| Extras | Rim light, outline, UID hiding, idle guard, cloth timing hooks |
| Diagnostics | Read-only probe: skeleton tree, BlendShape list, entity table, `ModelControl` path |

## Requirements

- Windows 10/11 **x64**
- **Visual Studio 2022** (MSVC v143) with the Windows 10/11 SDK
- **CMake 3.15+**
- Game build **1.0.0.30** — the RVA table is version-locked (see [Version binding](#version-binding))

## Build

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

or, with the bundled helper (finds CMake even when it is not on `PATH`):

```powershell
powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Config Release
```

Output:

```
build\Release\apmmd.dll      # the payload
build\Release\assets\        # copied next to the DLL automatically
dist\apmmd.dll               # only when built through tools\build.ps1
```

Useful CMake options:

| Option | Default | Meaning |
| --- | --- | --- |
| `-DAPMMD_RELEASE_LOG=ON` | `OFF` | Keep logging in Release builds (leaves strings in the binary) |
| `-DAPMMD_COPY_ASSETS=OFF` | `ON` | Do not copy `assets\` next to the built DLL |
| `-DAPMMD_MAP=ON` | `OFF` | Emit a `.map` file (VMProtect etc.) |

The DLL is built with `/MT` (static CRT), so it needs **no** VC++ redistributable.
Verified dependencies: `KERNEL32`, `USER32`, `WINMM`, `D3DCOMPILER_47`, `SHELL32`, `IMM32`.

## Deploy

Put the DLL and its assets wherever your loader expects them; the assets folder must
sit **next to `apmmd.dll`**:

```
<your loader dir>\
    apmmd.dll
    assets\
        azur_morph_map.json
        reference-pmx.json
        reference-miku-unity.json
        reference-endfield-standard-a.json
```

Asset lookup order at runtime:

1. `<directory of apmmd.dll>\assets\`
2. `%APPDATA%\AzurPromilia\MMDPlayer\assets\`
3. `<directory of the host exe>\assets\`

Log file: `%TEMP%\apmmd_<pid>.log`.

## In-game keys

| Key | Action |
| --- | --- |
| `Insert` | Toggle the menu |
| `Delete` | Panic — stop rendering immediately |
| `P` | Play / pause |
| `O` | Restart from frame 0 |

## Layout

```
CMakeLists.txt          builds apmmd.dll (the only target)
src/
  dllmain.cpp           entry point: self module, log, worker thread
  target.h              facts about the target (exe name, module, dump version)
  manual_map_tls.h      TLS patch for threads created by a manually mapped DLL
  core/                 logging, module path / asset lookup
  il2cpp/               export table, object primitives, RVA table + prologue verification
  game/                 Unity binding, entity table, skeleton, probes, cloth / rim / outline
  mmd/                  VMD/VPD parser + retargeting (ported from Cabbird's BetterPose)
  hook/                 RunAfterLateUpdate frame callback, cloth timing, UID hiding, idle guard
  playback/             player, music, camera
  render/               D3D11 Present hook + ImGui backends
  ui/                   menu
assets/                 reference skeletons + AzurPromilia morph map
thirdparty/             Dear ImGui, kiero, MinHook, stb_image, nlohmann/json
tools/build.ps1         one-shot build helper
```

## Manual-mapping constraints

If you write your own loader, these are the assumptions baked into the code:

1. **No function-local statics.** A manually mapped image skips `LdrpAllocateTls`, so
   magic-static initialisation can be skipped entirely and you get zeroed memory.
   File-scope globals + an explicit init function instead.
2. **No `thread_local`.** The game's threads have no TLS slot for this module.
3. **No dynamic initialisation at load time.** File scope only holds constant-initialised data.
4. **Every self-created thread starts with** `apmmd_mm::EnsureTlsForCurrentThread(self)`
   (the bundled worker already does).
5. **`/MT` required**, and **no `/ENTRY:DllMain`** — `_DllMainCRTStartup` must run so the CRT is initialised.
6. Optional: if your loader writes the source DLL's absolute path into `lpReserved`
   during `DLL_PROCESS_ATTACH`, the DLL uses it to locate `assets\`; otherwise it
   falls back to `GetModuleFileNameW`.

Threading contract: only the game thread (inside the `RunAfterLateUpdate` detour) touches
Unity/IL2CPP objects; the render thread only reads snapshots and draws ImGui; all
`MH_*` calls happen on one thread in `render/overlay.cpp`.

## Version binding

Every RVA lives in [`src/il2cpp/offsets.h`](src/il2cpp/offsets.h) and carries a prologue
byte signature. They are valid for game build **1.0.0.30** only. At startup the prologues
are verified against the live `GameAssembly.dll`; on mismatch the DLL degrades to
read-only status reporting and refuses to write bones. To support another build, re-derive
the RVAs from a dump and update the prologue bytes.

## License

**AGPL-3.0-only.** See [LICENSE.txt](LICENSE.txt) for the full text and [NOTICE](NOTICE)
for third-party attribution.

This project contains or is derived from third-party code:

- `src/mmd/*` — ported from Cabbird's *BetterPose* plugin, **AGPL-3.0-only**
- `thirdparty/` — Dear ImGui (MIT), kiero (MIT), MinHook (BSD-2-Clause),
  stb_image (Public Domain / MIT), nlohmann/json (MIT)
- `assets/reference-*.json` — bone data derived from specific MMD models; those models'
  character usage policies are independent of this repository's license

Because the retargeting layer is AGPL-3.0-only, the combined work is distributed under
AGPL-3.0-only as well.

## Disclaimer

This is a hobby/educational project, provided **as is**, without warranty of any kind.
It is not affiliated with, endorsed by or supported by the game's publisher or developer.
Modifying a running online game may violate its terms of service and can get your account
banned. Tencent ACE (AntiCheatExpert) is present in the game; **this project does not
bypass, disable or evade it**, and it does not include any loader. You are responsible
for how you use this code and for complying with all applicable laws, contracts and
terms of service.
