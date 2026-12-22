# Technical Implementation Plan: Android Mobile & Handheld Port

**Document Version**: 1.0  
**Status**: M0–M1 Completed (Booting on RG DDS; M2 Next)  
**Priority Tier**: Platform Port (Parallel Branch — `android-port`)  
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](./01_EXPANSE_LONG_TERM_ROADMAP.md)  
**Target Files**:
* `CMakeLists.txt`, `buildopts.h.cmakein` *(`PIONEER_GLES`, `PIONEER_WITH_ASSIMP`, Android shared library `main` target)*
* `android/` *(Gradle project, `PioneerActivity.java`, `AndroidManifest.xml`, `thirdparty/CMakeLists.txt`)*
* `src/main.cpp`, `src/posix/FileSystemPosix.cpp`, `src/core/Log.cpp`, `src/utils.cpp`, `src/GameConfig.cpp` *(Android entry, paths, logcat mirroring, mobile preset defaults)*
* `src/scenegraph/Loader.h`, `src/scenegraph/Loader.cpp`, `src/versioningInfo.cpp` *(Assimp-free `.sgm` runtime)*
* `src/graphics/opengl/OpenGLLibs.h`, `RendererGL.cpp`, `Program.cpp`, `TextureGL.cpp`, `UniformBuffer.cpp`, `VertexBufferGL.cpp`, `GLDebug.h` *(OpenGL 3.2 → OpenGL ES 3.2)*
* `src/graphics/TextureBuilder.cpp`, `src/graphics/Renderer.h` *(S3TC + CPU DXT1/DXT5 fallback in M1; ASTC/ETC2 in M2)*
* `data/shaders/opengl/*.glsl`, `*.vert`, `*.frag` *(ESSL 3.20 compatibility & mobile fragment reductions)*
* `src/pigui/PiGui.cpp`, `data/pigui/styles.lua`, `data/pigui/modules/flight-ui/`, `data/pigui/modules/station-view/` *(Touch flight HUD, kinetic ImGui scroll, DPI/safe-area scaling, compact mobile layouts)*
* `scripts/pack_android_dev_data.py` *(Dev asset packager & M2 offline diet/transcoder)*

---

## 1. Vision & Workspace Architecture

**Plan Z** brings **Pioneer: Expanse** to Android `arm64-v8a` across **both**:
1. **Touchscreen Smartphones & Tablets** (touch-primary 3-zone flight HUD + radial systems wheel + compact station/info drawers), and
2. **Android Gaming Handhelds with Built-In Controls** (such as the Qualcomm Adreno `RG DDS`, Android 16 / API 36, `720x1200` @ 240 dpi), building directly on **Plan P**'s `SDL_GameController` backend, `elite_expanse` preset, and hold-chord overlay.

### Workspace Isolation (Git Worktree, Shared Backbone)
Desktop `main` stays 100% clean. Android development runs in a **linked Git worktree** sharing the same `.git` repository:

```bash
git worktree add ../pioneer-android -b android-port
```

* `/home/austeregrim/Projects/pioneer` stays on `main` (desktop build & feature backbone).
* `/home/austeregrim/Projects/pioneer-android` tracks branch `android-port` (Android builds, Gradle, GLES 3.2 shims).
* Sync desktop features anytime via `git merge main` or `git rebase main` inside `../pioneer-android`.

```mermaid
graph TD
    subgraph Repo["Shared Git Repository (.git)"]
        MAIN["/home/austeregrim/Projects/pioneer\n(branch: main — Desktop Backbone)"]
        ANDR["/home/austeregrim/Projects/pioneer-android\n(branch: android-port — Android Worktree)"]
    end

    subgraph Targets["Target Android Form Factors (arm64-v8a, GLES 3.2)"]
        HH["Android Handhelds (e.g. RG DDS)\nBuilt-in Controls (Plan P) + Touch UI"]
        PH["Phones & Tablets\n3-Zone Touch Flight HUD + Optional BT Pad"]
    end

    MAIN -- "git merge main" --> ANDR
    ANDR --> HH
    ANDR --> PH
```

---

## 2. Engine & Asset Porting Architecture

### 2.1 OpenGL 3.2 → OpenGL ES 3.2
* Replace GLEW with `<GLES3/gl32.h>`, `<GLES2/gl2ext.h>`, and `<EGL/egl.h>` under `PIONEER_GLES`.
* Replace `glMapBuffer` with `glMapBufferRange` in `UniformBuffer.cpp` and `VertexBufferGL.cpp` (including fixing `GL_READ_ONLY`/`GL_WRITE_ONLY` → `GL_MAP_READ_BIT`/`GL_MAP_WRITE_BIT`).
* Guard desktop-only calls (`glPolygonMode`, `glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS)`, `glEnable(GL_PROGRAM_POINT_SIZE)`, `glHint(GL_LINE_SMOOTH_HINT, ...)`, `glHint(GL_TEXTURE_COMPRESSION_HINT, ...)`) and replace `glReadBuffer(GL_FRONT)` with `GL_BACK`.
* **Reverse-Z Depth Buffer**: On GLES 3.2, resolve `glClipControlEXT` via `eglGetProcAddress` when `GL_EXT_clip_control` is available, calling `glDepthRangef(0.0f, 1.0f)` and `glClipControlEXT(GL_LOWER_LEFT_EXT, GL_ZERO_TO_ONE_EXT)` with `glClearDepthf(0.0f)`.
* **Sized Internal Formats**: Use `GL_RGB8`, `GL_RGBA8`, `GL_RG8`, `GL_R8` in `TextureGL.cpp` (required by GLES 3.0+ for `glTexImage3D`, `glTexStorage2DMultisample`, and `glGenerateMipmap`).
* **Shaders (`Program.cpp`)**: Switch desktop `#version 140` preamble to `#version 320 es` with explicit `precision highp` declarations, guard `#extension GL_ARB_explicit_attrib_location` with `#ifndef GL_ES`, and resolve strict ESSL 3.20 type/implicit-cast issues.

### 2.2 Two-Stage Texture Strategy
* **Stage 1 (M1 — Fast First Boot)**: Keep native S3TC when `GL_EXT_texture_compression_s3tc` is reported (available on Adreno `RG DDS`), AND add a **CPU DXT1/DXT5 → RGBA8** software decoder fallback in `TextureBuilder.cpp` so non-S3TC GPUs (Mali / emulators) render cleanly instead of aborting.
* **Stage 2 (M2 — Shipping Size & Bandwidth)**: Add **ASTC / ETC2** texture upload support in `TextureGL.cpp` and transcode `.dds` assets offline in the Android asset packer (max 1024 px for mobile).

### 2.3 Audio, Model Loading & Dependencies
* **Bundled in `contrib/`**: Lua 5.2, Dear ImGui 1.92.8, fmt, lz4, miniz, nanosockets, nanosvg, PicoDDS, jenkins, profiler.
* **Cross-compiled for `arm64-v8a`** (via CMake `FetchContent` in `android/thirdparty/CMakeLists.txt`):
  * `SDL2` (shared `libSDL2.so` — required by `SDLActivity`), `SDL2_image` (static, STB backend), `FreeType` (static), `libogg` + `libvorbis`/`libvorbisfile` (static), `libsigc++-2.0` (static).
* **Assimp-free Runtime**: `PIONEER_WITH_ASSIMP=OFF` on Android; all models are precompiled to `.sgm` on desktop via `modelcompiler`.
* **Audio**: Default to `SdlAudioBackend` (`BUILD_WITH_OPENAL=OFF`) for M1; optional OpenAL-soft (Oboe/AAudio) can be added in M2+.

### 2.4 Android Storage, Logging & Lifecycle
* **Early Env Injection**: `PioneerActivity.onCreate()` sets `PIONEER_USER_DIR` and `PIONEER_DATA_DIR` inside app-private external storage (`getExternalFilesDir(null)`) **before** `super.onCreate()` loads `libmain.so`, guaranteeing C++ static initializers in `FileSystem.cpp` resolve valid paths.
* **Logcat Mirroring**: Mirror `Log`, `Output()`, and `Error()` to `__android_log_print(ANDROID_LOG_*, "Pioneer", ...)` under `__ANDROID__`.
* **Lifecycle Hooks** (M2+): Handle `SDL_APP_WILLENTERBACKGROUND` / `SDL_APP_DIDENTERFOREGROUND` to auto-pause, suspend audio, and trigger quick-save.
* **Android 16 Compatibility**: Build with NDK r28+ so ELF segments support 16 KB page alignment on API 36.

---

## 3. Asset Diet, Graphics Preset & Simulation Budget

### 3.1 `data/` Asset Diet (2.2 GB → ~450–650 MB)
* **Cut completely (zero gameplay loss)**:
  * `data/models/cockpits/` (**294 MB**) — `EnableCockpit` defaults to `0`.
  * `data/music/old/` (**251 MB**) — legacy unused music.
  * `data/facegen/` (**22 MB**) — replaced by Expanse SVG logos.
  * Raw source meshes in `data/models/` (`.obj`, `.dae`, `.gltf`, `.glb`, `.blend`, `.mtl`, `.xcf`) — ship `.sgm` + textures only.
  * Desktop-only binaries/features: `src/editor`, `modelcompiler`, `savegamedump`, `WITH_DEVKEYS` *(retain `WITH_OBJECTVIEWER=ON` for Expanse's Planet Inspector)*.
* **Mobile Music Policy *(Completed — 337.1 MB → 82.4 MB)***:
  * `music/core/menu/`: **`MenuC2.ogg` only** (`39 MB → 6.3 MB`).
  * `music/core/docked/`: **`Docked 3.ogg` only** (`17 MB → 4.8 MB`).
  * Every other `music/core/<category>/`: keep **50%** (`tracks[::2]`, always ≥ 1 track; 47 tracks total).
  * All 47 kept tracks re-encoded to **`44100 Hz libvorbis -q:a 2`** (~96 kbps VBR; cached by `pack_android_dev_data.py`).
* **Heightmaps & Galaxy Disc *(Completed — 307.9 MB → 73.6 MB)***:
  * `data/heightmaps/*.hmap`: 2×2 box-averaged downsample (`288.0 MB → 72.0 MB`; `earth`/`mars`/`moon` 64 MB → 16 MB, 6 others 16 MB → 4 MB). Zero C++ changes.
  * `data/galaxy_4k.png`: Resized `4096×4096 → 1024×1024` RGBA (`19.9 MB → 1.6 MB`), retained for the classic fallback galactic disc path in `SectorMap.cpp:698`.
* **Current On-Device `data/` Footprint**: **`936 MB`** (down from **`2.2 GB`**).
* **Biggest Remaining Data Targets (M2)**:
  * `data/models/` (**672.7 MB** total: `ships/` 335.3 MB, `stations/` 281.5 MB, `buildings/` 51.2 MB) — transcoding textures to **ASTC/ETC2** (max 1024 px) will bring total mobile `data/` comfortably under **~450–600 MB**.
  * `data/sounds/` (**30.0 MB**), `data/textures/` (**28.9 MB**), `data/lang/` (**14.6 MB**).

### 3.2 Mobile `GameConfig` Defaults (`#ifdef __ANDROID__`)
| Config Key | Desktop | Android Default | Rationale |
| :--- | :---: | :---: | :--- |
| `StartFullscreen` | `0` | `1` | Immersive landscape |
| `AntiAliasingMode` | `2` | `0` | High-DPI screens rarely need MSAA |
| `RealisticScattering` | `2` | `1` | Fast Rayleigh/Mie cuts fragment cost dramatically |
| `WaterQuality` | `2` | `1` | 1-layer waves instead of multi-cascade FFT |
| `IceQuality` | `3` | `1` | Reduced shader cost on icy worlds |
| `AtmosphereQuality` | `3` | `1` | Lower raymarch steps |
| `SurfaceScatterQuality` / `Amount` | `3` / `2` | `1` / `0` | Keeps instanced feel without overdraw spike |
| `WeatherEffectsQuality` | `3` | `1` | Lighter precipitation particles |
| `VolumetricRings` | `3` | `1` | Reduced near-field instance count |
| `DetailPlanets` / `DetailCities` | `1` / `1` | `0` / `0` | Lower quadtree & draw-call pressure |
| `ProceduralMilkyWay` | `1` | `0` | Lightweight skybox instead of per-sector bake |
| `MaxPhysicsCyclesPerRender` | `4` | `2` | Prevents thermal frame-time spirals |
| `WorkerThreads` | `0` (auto) | `2` | Avoids saturating big/LITTLE cores |
| `VacuumAcoustics` | `1` | `0` | Saves DSP overhead (Aria voice stays enabled) |
| `AudioBackend` | `""` | `SDL` | Low-dependency SDL audio output |
| `MaxFPS` | `0` | `60` | Capped to avoid wasted heat/battery (30 FPS toggle in M2) |

### 3.3 Dynamic Resolution & Simulation Throttling (M2)
* **3D Scene Resolution Scale**: Render 3D scene at **70–80%** resolution scale into an offscreen target, keeping **PiGui/ImGui text at 100% native resolution**.
* **Preserve All Strategic Pillars**: Keep Politics, Living Galaxy, InterCast, ISX, Fleet Autonomy, and Engineering **fully intact** — they run on low-frequency periodic ticks.
* **Trim Only Per-Frame Hot Paths**: Reduce simultaneous spawned NPC ships (`TradeShips`, `PolicePatrol`, `Pirates`, `BulkShips`, belt miners) by ~40–50%, shorten `AsteroidBeltField`/`RingField` near-field LOD radii, and double polling intervals for background UI tickers.

---

## 4. Touch Flight Controls & Dual-Path Input (Handheld + Phone)

### 4.1 Handheld / Controller Path (First-Class via Plan P)
* Built-in controls on Android handhelds (`RG DDS`) and Bluetooth/USB controllers (Backbone, Kishi, Xbox, DualSense) work natively through SDL2 + Plan P's `elite_expanse` preset and `chord-overlay.lua`.
* Touchscreen remains available simultaneously for menus, system/sector map gestures, and quick taps.

### 4.2 Touch Flight HUD (3 Zones → `PlayerShipController`)
* **Left Thumb Zone**:
  * **Floating Virtual Flight Stick**: Spawns where the left thumb lands (Pitch + Yaw, option for Pitch + Roll).
  * **Vertical Throttle Rail (far-left edge)**: Continuous slide with tactile **75% Blue Zone snap detent** for Expanse's Supercruise 6-second rule, plus 0% and 100% stops.
  * **Context Strafe Pad**: Lateral Up/Down/Left/Right thrusters appear only when landing gear is deployed or `STRAFE` toggle is active (mirroring `GamepadLandingOverride`).
  * **Optional Gyro Fine-Aim**: SDL2 accelerometer/gyro assist for combat and manual docking.
* **Center Viewport**:
  * **Tap-to-Target** any 3D ship, station, planet, or HUD marker (~48 dp hit radius).
  * **Drag on open right-center space** for Roll or Free-look.
* **Right Thumb Zone (5–6 Context-Sensitive Controls)**:
  * **Smart FSD Button** (`FSD` → `SUPERCRUISE` → pulsing `SAFE DROP`).
  * **Primary Fire & Secondary/Boost** (auto-hidden in Supercruise).
  * **1-Tap Autopilot / Assist Pill** (Supercruise Assist, Orbit, Auto-Dock).
  * **Hold-and-Slide Radial Wheel ("Ship Systems")**: Fans out into Hardpoints, Gear, Scoop, Lights, Transponder, Chaff/Heatsink/ECM, Fire Group, Subsystems.
* **Mobile Defaults**: Rotation Damping ON, Cruise/Set-Speed ON, favor Gimballed starter weapons (Plan F).

---

## 5. Touch-First PiGui & Responsive Station Views

1. **DPI-Aware Scaling & Safe Areas**: Drive `styles.lua`'s `ui.rescaleUI` from physical DPI so every interactive target is **≥ 44–48 dp**. Increase ImGui `TouchExtraPadding`, `FramePadding`, and `ItemSpacing`. Expose Android cutout/gesture margins via `ui.getSafeInsets()`.
2. **Kinetic Swipe-to-Scroll**: Touch-drag inertia handler in `PiGui.cpp` so single-finger vertical dragging anywhere in a scrollable ImGui window scrolls smoothly without hunting scrollbars.
3. **Eliminate Hover & Right-Click Dependencies**: Replace hover tooltips with tap-to-select / long-press (350 ms) detail cards. Maps (`SectorView`, `SystemView`) use **1-finger drag = pan/orbit**, **2-finger pinch = zoom**, **tap = select**.
4. **Compact Mobile Layouts (`ui.isCompactMobile()`)**: Group the 14 station tabs into a touch-friendly Station Hub / scrollable pill bar (*Market, Missions, Hangar/Ships, Outfitting/Workshop, News/ISX/Services*). Convert wide master-detail panels into list → detail drawer on phones while keeping 2-column split on tablets.
5. **Soft Keyboard**: Call `SDL_StartTextInput()` / `SDL_StopTextInput()` automatically when ImGui `InputText` gains/loses focus.

---

## 6. Phased Milestones

### Milestone 0: Worktree, NDK & Android Build Skeleton *(Completed)*
* [x] Create Git worktree `../pioneer-android` on branch `android-port`.
* [x] Install Android NDK `28.2.13676358` and CMake `3.31.6` via `sdkmanager`.
* [x] Add `android/` Gradle project (`compileSdk 36`, `minSdk 26`, `targetSdk 35`, `arm64-v8a`), `PioneerActivity.java`, `AndroidManifest.xml`, and `android/thirdparty/CMakeLists.txt` (SDL2, SDL2_image, FreeType, ogg/vorbis, libsigc++2 with vendored generated headers).

### Milestone 1: GLES 3.2 Engine Port, Dev Data Pack & First Boot *(Completed)*
* [x] Guard Assimp (`PIONEER_WITH_ASSIMP=OFF`), Linux desktop SDL hints, and build `libmain.so` via CMake Android target *(note: `WITH_OBJECTVIEWER=ON` retained because Expanse uses `ObjectViewerView` for the in-game Planet Inspector)*.
* [x] Port `src/graphics/opengl/` to OpenGL ES 3.2 (`GL_EXT_clip_control` reverse-Z, `glMapBufferRange`, sized formats, `GL_FLOAT` for `TEXTURE_DEPTH`, `#version 320 es`).
* [x] Implement CPU DXT1/DXT5 → RGBA8 fallback in `TextureBuilder.{h,cpp}` alongside native S3TC detection.
* [x] Mirror logs to Android `logcat`, add mobile `GameConfig` defaults, and disable `_FORTIFY_SOURCE` specifically on bundled Lua 5.2 (fixes Bionic `__strchr_chk` false-positive on `TString + 1`).
* [x] Create `scripts/pack_android_dev_data.py`, build `app-debug.apk` (24 MB, `SDL_main` exported), deploy to connected `RG DDS` (data owned by app UID `u0_a185` for Android 16 scoped storage), fix `thruster.vert` ESSL 3.20 `int - float`, and verify live main-menu boot (11/11 shaders compiled, 0 GL errors, 72,635 stars, `retrogame_joypad` detected, screenshot visually verified).

### Milestone 2: Asset Diet, Resolution Scaling, Lifecycle & Sim Caps *(Completed)*
* [x] Asset diet in `scripts/pack_android_dev_data.py`: excluded orphaned `models/ships/*_cockpit*` assets, lossless DDS mip-drop to max `1024px`, Lanczos model PNG resize to max `1024px`, and auto-inclusion of sibling desktop pre-compiled `.sgm` models (**`600 MB` on-device**, `592.9 MB` raw / `380.4 MB` zip, `88` `.sgm`, down from `936 MB` / `2.2 GB` desktop). *(Note: ASTC/ETC2 transcoding deferred behind M5 since Adreno natively supports S3TC and mip-drop already hit target size.)*
* [x] Dynamic 3D scene resolution scale (`SceneResolutionScale = 0.75` default on Android, `1.0` desktop) via `GuiApplication::{Begin,End}SceneRenderPass()` with 100% native PiGui rendering and `activeRT`-aware `DrawHyperspaceJumpPostFx`.
* [x] Android lifecycle safety: `SDL_AddEventWatch` for `SDL_APP_WILLENTERBACKGROUND` / `SDL_APP_DIDENTERFOREGROUND` audio pause/resume + null-safe `Sound::Pause` + main-thread game pause & throttled `_exit` autosave on focus loss/minimize.
* [x] Exposed `Engine.isMobile` and applied ~0.6× mobile NPC traffic caps (`TradeShips/Core.lua` `MAX_SHIPS = 60`, `PolicePatrol.lua`, `Pirates.lua`, `BulkShips.lua`) while preserving all strategic/economic/political systems.
* [x] Added `-PpioneerAbis` multi-ABI Gradle property; evaluated OpenAL-soft and deferred in favor of the zero-dependency SDL audio backend.
* [x] **Verified Metrics**:
  * `RG DDS` (`arm64-v8a`, Adreno GLES 3.2): on-device `data/` **`600 MB`**, `SceneResolutionScale=0.75` + crisp PiGui, StationView Lobby (`FLIGHT OPS // TELEMETRY` unclipped), Comms (0 Lua warnings), background/resume lifecycle (`Home → 3s → resume`) verified with pause + `_exit` autosave + audio suspend/resume, `TOTAL PSS 1,318 MB` (~1.26 GB; Native Heap `713 MB`, Graphics `561 MB`), 0 GL/Lua errors.
  * `x86_64` 3 GB RAM AVD (`medium_phone`, `MemTotal 3,048 MB`): `-PpioneerAbis=x86_64` APK compiled, installed, and loaded `613 MB` data cleanly; confirmed host Android Emulator GLES translator caps at GLES 3.0 (`196608`) without `GL_EXT_clip_control`, validating Pioneer: Expanse's GLES 3.2 hardware floor.

### Milestone 3: Touch Flight Controls & Handheld Polish *(Completed)*
* [x] Verified built-in handheld controller (`RG DDS` `retrogame_joypad`) and Plan P chord overlay compatibility alongside simultaneous touchscreen input.
* [x] Added raw `SDL_FINGER*` multi-touch finger tracking (`PiGui::GetActiveTouches()` / `ClearActiveTouches()`, `ui.getActiveTouches`) and enlarged mobile tap-to-target radius (`>= 36 * ui.uiScale`) in `game.lua`.
* [x] Added `TouchFlightInput` + `SetTouchFlightInput()` / `ClearTouchFlightInput()` + lazy Android `SDL_SENSOR_GYRO` fine-aim (`SetGyroAimEnabled()` / `IsGyroAimEnabled()`, off by default) in `PlayerShipController.{h,cpp}` and exposed Player Lua helpers (`TriggerFrameShiftDrive`, `FireMissile`, `CycleFireGroup`, `ToggleShipLights`, `ToggleTransponder`).
* [x] Implemented 3-zone Touch Flight HUD (`data/pigui/modules/flight-ui/touch-controls.lua`): far-left Throttle Rail (75% Blue Zone magnetic detent in Supercruise, center 0% stop in sublight), floating virtual stick (deadzone/power curve), gear-triggered context Strafe Pad, center-right drag Roll, right-thumb Smart FSD / AUTO / FIRE / BOOST / MSL / 8-sector hold-and-slide `SYS` radial wheel, and `TCH:A` / `STRF` pills (auto-hides on hardware gamepad input in `"auto"` mode).
* [x] Verified live on `RG DDS` (`arm64-v8a`): crisp non-overlapping layout across Mars High Orbit launch & flight with 0 Lua/GL errors. *(Pre-existing non-M3 note: `Continue Game` hits `modules/Scout/ScanManager.lua:176: attempt to call method 'AddListener' (a nil value)` on `EquipSet` during `_exit` deserialization.)*

### Milestone 4: Touch PiGui, Gestures & Compact Mobile Layouts *(Completed)*
* [x] Added automatic Android soft keyboard (`SDL_StartTextInput` / `SDL_StopTextInput` driven by `io.WantTextInput` in `PiGui::Render()`) and kinetic swipe-to-scroll inertia (window-ID safe exponential decay in `PiGui.cpp`).
* [x] Exported Android display-cutout safe-area insets (`PIONEER_SAFE_INSETS` from `PioneerActivity.java` → `ui.getSafeInsets()` in `LuaPiGui.cpp` / `forwarded.lua`) and added `ui.isCompactMobile()`.
* [x] Implemented multi-touch map gestures in `SectorMap.{h,cpp}` (1-finger view-plane pan, 2-finger pinch zoom + orbit) and `SystemView.{h,cpp}` (1-finger Orrery orbit / Atlas pan, 2-finger pinch zoom) gated on `!PiGui::WantCaptureMouse()`.
* [x] Applied mobile touch-target & spacing polish across dense station tabs (`05-bulletinBoard.lua`, `06-interCastNews.lua`, `08-shipMarket.lua`).
* [x] Verified live on `RG DDS` (`arm64-v8a`): SystemView Orrery 1-finger orbit, Atlas View, Ship Maintenance, Bulletin Board, and Equipment Market all render crisply with 0 Lua/GL errors. *(Minor follow-up: slightly shorten/clamp expanded tab-label width on `1200x720` when a right-side station tab like `Equipment Market` opens.)*

### Milestone 5: Thermal, Memory & Distribution Profiling *(Completed)*
* [x] Audited `geosphere_terrain.frag` and `planet_clouds.frag`: capped ice raymarch loop under `#ifdef GL_ES` (`steps <= 8` max; Android default `IceQuality=1` already runs `6` steps).
* [x] Fixed `ScanManager.lua:176` deferred `EquipSet:AddListener` during `Unserialize()`, `ScanManager.lua:1322` `type(scan) ~= "table"` guard, and clamped right-side expanded tab label width (`maxTabLabelW = 115`) on compact mobile in `tab-view.lua`.
* [x] Configured `android/app/build.gradle` `release` build (`CMAKE_BUILD_TYPE=Release` `-O3`, optional env-provided keystore signing with debug fallback for local sideloads, `versionName "0.1.0-expanse-android"`) and added `scripts/build_android_release.sh` (outputs `dist/pioneer-expanse-arm64-release.apk` + `dist/pioneer-expanse-android-data.zip`).
* [x] **Verified Release `-O3` Metrics on `RG DDS` (`arm64-v8a`)**:
  * Stripped Release APK: **`12 MB`** (down from `24 MB` Debug).
  * On-device `data/`: **`600 MB`** (`592.9 MB` raw / `380.4 MB` zip, `88` `.sgm`, down from `2.2 GB` desktop).
  * `dumpsys meminfo`: **`TOTAL PSS 1,192.6 MB`** (~1.14 GB; Native Heap `618 MB`, Graphics `556 MB` — **-125 MB** vs Debug).
  * `dumpsys gfxinfo`: 50th percentile `5ms`, 90/95/99th `21ms`, 0 GL errors.
  * **Second-Device Verification — Samsung Galaxy Tab S5e (`SM-T720`, `gts4lvwifi`, Android 11, Adreno 615, `2560×1600`, 6 GB RAM)**:
    * Confirmed `GL_EXT_clip_control` Reverse-Z works and **`GL_EXT_texture_compression_s3tc` is absent**, live-verifying the **CPU DXT1/DXT5 → RGBA8 fallback** decoder (`Sinonatrix`, `Deneb`, Mars High Orbit hangar all render cleanly).
    * Caught & fixed strict ESSL 3.20 `int`/`float` mismatches in `rayleigh-lib.glsl` & `rayleigh_geosphere_sky_fast.frag` (`android-port` `844bd79`) — post-fix boot, Mars High Orbit, StationView Lobby, undock, SystemView Orrery swipe, and background/resume lifecycle (`WILLENTERBACKGROUND`/`DIDENTERFOREGROUND` + `_exit` autosave) all passed with **0 shader/GL/Lua errors**.
    * `dumpsys meminfo` (Release `-O3`, CPU DXT fallback): **`TOTAL PSS 2,163 MB`** (Native Heap `695 MB`, **Graphics `1,435 MB`** — ~2.6× higher texture memory than `RG DDS`'s native S3TC `556 MB`, confirming ASTC/ETC2 transcoding as the top optimization if targeting ≤ 4 GB non-S3TC devices).
    * **ASTC 6×6 + Auto-720p + Low-Spec Optimization Verified (`android-port`)**:
      * Installed `astcenc v5.2.0`, added `TEXTURE_ASTC_6x6` (`0x93B4`) KTX1 loader in `TextureGL.cpp` & `TextureBuilder.{h,cpp}`, and transcoded all `267` 2D DDS textures in parallel (**`531 MB` on-device**, `511.2 MB` raw / `376.2 MB` zip, `858.3 MB` saved vs desktop).
      * Added live **3D Render Resolution** dropdown (`Get/SetSceneResolutionScale`, clamp `[0.25, 1.0]`), automatic `<= 720p` 3D cap (`SceneResolutionScale = 0` default → `0.45` = `1152×720` on `2560×1600`), and **`Low-Spec (Mobile)`** preset (`30 FPS`, `540p` cap, low shaders).
      * Added GitHub Actions workflow `.github/workflows/android-build.yml` for CI/release APK builds.
      * **SM-T720 In-Game Mars High Orbit Before → After**: Graphics `1,435 MB → 663 MB` (**`-772 MB` / `-54%`**), TOTAL PSS `2,163 MB → 1,389 MB` (**`-774 MB` / `-36%`**), Swap PSS `0.5 MB`, **0 GL/shader/Lua errors**.
  * *(Follow-up noted: older `_exit` save written before M5 still hits `libs/EquipSet.lua:835: attempt to index local 'v' (a number value)` on legacy `LoadGame`; fresh saves unaffected.)*
