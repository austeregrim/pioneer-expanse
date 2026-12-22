# Plan P — Full Controller Support, Chording & D-Pad UI Navigation

First-class, hardware-independent gamepad support for **Pioneer: Expanse** (8BitDo, Anbernic handhelds, Nintendo Switch controllers, Xbox 360 / One / Series, DualSense / DualShock 4, Steam Deck, remote streaming via Moonlight/Sunshine/Steam Remote Play, and any SDL-mapped controller). Ensures every UI screen is fully navigable with a D-pad cursor in deterministic reading order, every control is 100% remappable, holding any chord modifier dynamically displays its live mapping, and all prompts use **non-lettered positional glyphs** instead of conflicting `A`/`B`/`X`/`Y` labels.

> **Status**: Completed (M1–M6)  
> **Scope**: `SDL_GameController` backend (`SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS="0"`), canonical positional `Pad*` bindings with dedicated `padBinding`/`padAxis` slots for KB+HOTAS+Gamepad coexistence, tap-vs-hold chord disambiguation, modifier-agnostic live hold-chord HUD overlay, universal Steam-style positional diamond glyphs, flight-state `RS` stick overrides, `East` tap boost latch, Dear ImGui 1.92.8 D-pad UI navigation, custom widget conversions, full page focus ordering, 3D map/surface controls, and controller settings/calibration.

---

## 1. Vision, Design Pillars & Confirmed Decisions

### Goal
Deliver seamless, zero-mouse/zero-keyboard playability across the entire game loop — from Main Menu and New Game creation through undocking, sublight combat, Supercruise, planetary landings, station trading/outfitting, engineering, and Galactic/System Map planning — while keeping existing keyboard, mouse, and raw HOTAS/flight-stick (`SDL_Joystick` / `Joy<GUID>`) bindings completely intact.

### Confirmed User Decisions

1. **Non-Lettered Positional Glyphs (Default & Universal)**:
   * Controllers like **8BitDo**, **Anbernic handhelds**, **Nintendo Switch pads**, **DualSense**, and **remote streaming setups** (Moonlight / Sunshine / Steam Remote Play, which frequently spoof an Xbox virtual pad over Nintendo-labeled hardware) have conflicting printed face letters.
   * **Zero `A`/`B`/`X`/`Y` letters** appear anywhere in the default UI, chord overlay, prompts, or binding lists.
   * Instead, all face buttons use **Steam-style positional diamond glyphs** (4 circles in a diamond — 3 hollow rings + 1 solid filled circle indicating `South`, `East`, `West`, or `North`).
2. **Sticks & Context Overrides** (*modified from standard Elite default*):
   * **Left Stick (`LS`)**: Pitch (`LS-Y`) + Yaw (`LS-X`) across all flight modes.
   * **Right Stick (`RS`) — Normal Sublight Flight (gear up)**: Roll (`RS-X`) + Vertical Thrust (`RS-Y`).
   * **Right Stick (`RS`) — Supercruise**: Roll (`RS-X`).
   * **Right Stick (`RS`) — Landing Mode (landing gear down or `LANDED`)**: Horizontal/Lateral Thrust (`RS-X`) + Vertical Thrust (`RS-Y`).
   * **Right Stick Click (`R3`)**: Headlook Toggle (`RS` switches to `BindLookYaw` / `BindLookPitch` until clicked again).
3. **Bare D-Pad in Active Flight** (replacing Elite's `SYS`/`ENG`/`WEP` power pips, which Pioneer: Expanse intentionally omits):
   * `D-Pad Up`: Toggle Cruise / Flight Assist (`BindToggleCruise`)
   * `D-Pad Down`: Kill Rot / 0% Throttle (`BindKillRot`)
   * `D-Pad Left`: Deploy Chaff (`BindDeployChaff`)
   * `D-Pad Right`: Deploy Heat Sink (`BindDeployHeatSink`)
4. **Right Face Button (`East`) Boost vs. Chord Disambiguation**:
   * **Tap `East`** (short press, no chord fired): Toggle / Latch Sublight Boost (`BindSublightBoostToggle`), staying latched until tapped again, boost is exhausted (`capacitor` depleted), overheated, entering Supercruise, docking/landing, or autopilot takeover.
   * **Hold `East` + secondary button**: Ship Function Context Menu chord (suppresses `East` tap on release — zero accidental boosting into station walls).
5. **Live Hold-Chord Mapping Overlay**:
   * Holding down **any** button used as a chord modifier dynamically displays the **current live mapping** for every chord bound to that modifier — updating immediately whenever bindings are remapped.
6. **Complete Remappability Guarantee**:
   * **Zero controller buttons, axes, overrides, or chords are hardcoded.** Every flight action, axis, Landing Override axis, Headlook control, 3D map/surface control, HUD/view shortcut, **and every UI navigation binding** (`Confirm`, `Back`, `Tab Prev/Next`, `Pane Prev/Next`, etc.) is fully rebindable in Settings.
7. **Backward Compatibility**:
   * Existing keyboard, mouse, and raw `SDL_Joystick` / HOTAS `Joy<GUID>` bindings remain unchanged and coexist cleanly alongside gamepad bindings.

---

## 2. Input Architecture: Positional `SDL_GameController`, Dedicated Slots & Tap-vs-Hold Chording

### 2.1 SDL GameController Subsystem & Positional Hardware Guarantee
* **Files**: `src/core/GuiApplication.cpp`, `src/Input.h`, `src/Input.cpp`
* **Critical Positional Hint**: Call
  ```cpp
  SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
  ```
  **before** `SDL_Init(SDL_INIT_GAMECONTROLLER)` so SDL2 **always** maps face buttons by **physical diamond position** (`South`/`East`/`West`/`North`), never silently swapping them on Nintendo / 8BitDo Switch-mode controllers or handhelds.
* Add `SDL_INIT_GAMECONTROLLER` alongside `SDL_INIT_VIDEO | SDL_INIT_JOYSTICK` in `GuiApplication::StartupRenderer` and `Input::InitJoysticks`.
* Maintain `SDL_GameController *` handles for all SDL-recognized gamepads:
  * Handle hot-plug events cleanly: `SDL_CONTROLLERDEVICEADDED` and `SDL_CONTROLLERDEVICEREMOVED`.
  * **Double-event suppression**: When a joystick index is opened as a canonical `SDL_GameController`, suppress duplicate raw `SDL_JOY*` event dispatch for that instance ID inside `Input::Manager::HandleSDLEvent`. Keep the raw `SDL_Joystick` path exclusively for non-controller HOTAS/flight sticks or explicit raw `Joy<GUID>` bindings.

### 2.2 Hardware-Independent Positional Bindings & Non-Destructive Coexistence
* **Files**: `src/InputBindings.h`, `src/InputBindings.cpp`, `src/lua/LuaInput.cpp`, `data/libs/bind-manager.lua`
* Extend `InputBindings::KeyBinding::Type` with `GamepadButton`, covering:
  * All 15 standard `SDL_GameControllerButton` values (mapped positionally).
  * 2 virtual analog-trigger digital buttons: `TriggerLeft` (`PadL2`) and `TriggerRight` (`PadR2`), using configurable activation hysteresis (press `>= 0.35`, release `<= 0.25`).
* Extend `InputBindings::JoyAxis` (or add a `GamepadAxis` union mode) to support canonical positional `PadAxis` entries: `PadLeftX`, `PadLeftY`, `PadRightX`, `PadRightY`, `PadTriggerLeft`, `PadTriggerRight`.
  * Because `SDL_GameControllerGetAxis` guarantees normalized trigger ranges (`0..32767` -> `0.0..1.0`) and uniform stick orientations across OSes, default presets work identically on every 8BitDo, Anbernic, Switch, Xbox, DualSense, and Steam Deck controller without GUID remapping.
* **Dedicated Gamepad Slots for KB + HOTAS + Gamepad Coexistence**:
  * Pioneer's existing `InputBindings::Action` already uses `binding` and `binding2` for keyboard alternates (e.g., `BindKillRot` uses `P` + `X`, `BindToggleHardpoints` uses `'` + `Shift+U`), and `InputBindings::Axis` currently only holds **one** `JoyAxis axis` slot (so binding a gamepad stick would overwrite a HOTAS stick).
  * Add a dedicated **`padBinding`** slot on `Action` (alongside `binding` / `binding2`) and a dedicated **`padAxis`** slot on `Axis` (alongside `axis`, `negative`, `positive`).
  * Keyboard, HOTAS, and Gamepad bindings can **all stay bound simultaneously** without stomping on each other, and all three are independently editable and persisted in `config.ini`.
* **INI-safe, strictly positional serialization format** (backward compatible with `Key54`, `Joy<GUID>/B3`, `Mouse1`):
  * **Face Diamond**: `PadSouth` (bottom), `PadEast` (right), `PadWest` (left), `PadNorth` (top)
  * **Shoulders & Triggers**: `PadL1` (left bumper), `PadR1` (right bumper), `PadL2` (left trigger virtual button), `PadR2` (right trigger virtual button)
  * **Sticks & Clicks**: `PadL3` (left stick click), `PadR3` (right stick click)
  * **D-Pad**: `PadDpadUp`, `PadDpadDown`, `PadDpadLeft`, `PadDpadRight`
  * **Center Buttons**: `PadSelect` (left center / View / Minus), `PadStart` (right center / Menu / Plus)
  * **Axes**: `[-]PadLeftX`, `[-]PadLeftY`, `[-]PadRightX`, `[-]PadRightY`, `[-]PadTriggerLeft`, `[-]PadTriggerRight`
  * **Chords**: `KeyChord(PadDpadUp + PadSouth)` (reuses the existing `KeyChord` `activator + modifier1 [+ modifier2]` representation).

### 2.3 Universal Positional Glyph System
* **Files**: `data/icons/gamepad_glyphs.svg`, `data/pigui/libs/gamepad-glyphs.lua`
* Replace lettered prompts everywhere (HUD overlays, Settings binding rows, bottom menu legend bar, tooltips, prompts) with **crisp vector positional glyphs** rendered via Pioneer's existing `PiSVGLoader` icon font plus a direct draw-list helper `gamepadGlyphs.draw(pos, size, buttonId, color)` for custom HUD overlays:
  * **Face Diamond (`South` / `East` / `West` / `North`)**: 4 circles in a diamond layout — 3 hollow stroked rings + 1 solid filled circle marking the exact physical button position (matching Steam's non-lettered positional glyph style).
  * **D-Pad Cross (`Up` / `Down` / `Left` / `Right`)**: 4-arm plus silhouette with the active direction arm filled solid.
  * **Shoulders (`L1` / `R1`) & Triggers (`L2` / `R2`)**: distinct compact rounded bumper pill vs. deeper angled trigger profile with `L`/`R` side cue (no Xbox `LB`/`LT` or PlayStation-only assumptions).
  * **Sticks (`LS` / `RS`, `L3` / `R3`)**: circular thumbstick icon with `L`/`R` + directional arrow or press-down ring for stick click.
  * **Center Buttons (`Select` / `Start`)**: universal view/window (`⧉`) and menu (`≡`) icons.
* **Default**: `Positional (Universal)` — strictly no `A`/`B`/`X`/`Y` letters anywhere by default.

### 2.4 Tap-vs-Hold Chord Disambiguation State Machine
* **Files**: `src/Input.h`, `src/Input.cpp`
* Naive immediate `Pressed` dispatch fails whenever any button `M` serves as **both** a solo tap action and a chord modifier (e.g., holding `East` for `East + D-Pad Down` Landing Gear would immediately trigger Sublight Boost).
* **Modifier-Agnostic Classification Rule**: Any `KeyBinding` `M` — not just face buttons! — that appears as `modifier1` (or `modifier2`) of at least one active chord in the current `InputFrame` stack is automatically treated as a **dual-role chord modifier**.
* Actions that require continuous zero-latency hold (`R2` Primary Fire, `L2` Secondary Fire, `L1`/`R1` Throttle, `LS`/`RS` analog axes) are **not** chord modifiers by default (except an explicit `L1 + R1` simultaneous chord), so they keep immediate-press latency.

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> HeldPending: "M Pressed (t = t0, chordConsumed = false)\nDefer solo M onPressed"
    HeldPending --> ChordFired: "Chord activator K Pressed\nFire KeyChord(K + M) immediately\nchordConsumed = true"
    HeldPending --> OverlayVisible: "t - t0 >= chordOverlayDelay (0.25s)\nShow Live Chord Mapping Overlay"
    OverlayVisible --> ChordFired: "Chord activator K Pressed\nFire KeyChord(K + M) immediately\nchordConsumed = true"
    HeldPending --> Idle: "M Released & !chordConsumed & (t - t0 < tapMaxDuration)\nEmit 1-frame solo M Pressed + Released pulse"
    OverlayVisible --> Idle: "M Released & !chordConsumed & (t - t0 >= tapMaxDuration)\nPeek-only release: fire nothing"
    ChordFired --> Idle: "M Released\nchordConsumed = true: suppress solo M"
```

* **Configurable Timings**:
  * `chordOverlayDelay` (default `0.25s`, range `0.00s–0.50s` — `0.00s` enables instant overlay).
  * `tapMaxDuration` (default `0.35s`): maximum hold time for a clean solo tap release to synthesize the solo action pulse.
* **Lua Introspection**:
  * `Input.GetHeldChordModifier()` returns the currently held modifier binding `M`, elapsed hold duration, and **all live active bindings** whose `modifier1` or `modifier2` matches `M` (works for any button the player chooses to use as a modifier).
  * `Input.GetLastChordFired()` returns the most recently fired chord ID + timestamp for brief HUD slot-flash confirmation (`180ms`).

---

## 3. Context-Aware Flight Stick Overrides & Sublight Boost Latch

### 3.1 Flight-State Stick Context Routing
* **Files**: `src/ship/PlayerShipController.h`, `src/ship/PlayerShipController.cpp`, `src/ship/ShipViewController.cpp`
* Add optional, individually rebindable **Landing Override Axes** (each with its own `padAxis` slot):
  * `BindLandingThrustLeft` (default `PadRightX`)
  * `BindLandingThrustUp` (default `PadRightY`)
  * `BindLandingThrustForward` (unbound by default)
  * `BindLandingPitch`, `BindLandingYaw`, `BindLandingRoll` (unbound by default)
* **Active Routing Rules** (evaluated each frame in `PlayerShipController::PollControls` / `ShipViewController`):

| Flight Context | Detection Condition | Left Stick (`LS`) | Right Stick (`RS`) | Notes |
| :--- | :--- | :--- | :--- | :--- |
| **Supercruise** | `flightState == Ship::SUPERCRUISE` | Pitch (`LS-Y`) / Yaw (`LS-X`) | Roll (`RS-X`) | Linear thrusters disabled |
| **Normal Sublight (Gear Up)** | `flightState == Ship::FLYING` & `wheelState < 0.05` | Pitch (`LS-Y`) / Yaw (`LS-X`) | Roll (`RS-X`) / Vertical Thrust (`RS-Y`) | Standard combat/cruising |
| **Landing Override (Gear Down / Landed)** | `wheelState >= 0.05` or `flightState == Ship::LANDED` | Pitch (`LS-Y`) / Yaw (`LS-X`) | Lateral Thrust (`RS-X`) / Vertical Thrust (`RS-Y`) | Hold `RS-Y` up for surface liftoff |
| **Headlook Active** | `m_headlookToggled == true` (`R3`) | Unchanged | Look Yaw (`RS-X`) / Look Pitch (`RS-Y`) | Masks `RS` from ship attitude/thrust; auto-clears on dock/view change |

* Display a subtle diegetic HUD mode badge (`LANDING OVERRIDE` / `HEADLOOK`) near the reticle/flight status whenever `RS` is remapped from its default sublight role.

### 3.2 Sublight Boost Latch
* **Files**: `src/ship/SublightBooster.h`, `src/ship/SublightBooster.cpp`, `src/ship/PlayerShipController.cpp`
* Preserve existing hold-to-boost `BindSublightBoost` (`LAlt`) for keyboard players.
* Add `BindSublightBoostToggle` (default `PadEast` tap), toggling `m_boostLatched` on `PlayerShipController`.
* Drive booster with `SublightBooster::SetInputHeld(holdActive || m_boostLatched)`.
* Automatically clear `m_boostLatched` on:
  * Second `East` tap.
  * Booster capacitor exhausted (depleted to 0%).
  * Booster overheat.
  * Entering Supercruise.
  * Docking or landing.
  * Autopilot takeover.

### 3.3 New Rebindable Flight, HUD, View & UI Navigation Actions
Replace hardcoded Lua `ui.isKeyReleased(ui.keys.f1..f8)` checks and hardcoded UI controller checks with proper `Input::Manager` actions so every action can be bound to keyboard, HOTAS, or gamepad chords:
* **Flight & Combat**: `BindFrameShiftDrive` (smart Hyperjump / Supercruise), `BindSelectHighestThreat`, `BindToggleShipLights`, `BindToggleHeadlook`, `BindThrottleZero` / `BindThrottle75` (`L1 + R1` chord), `BindCycleFireGroupNext` / `BindCycleFireGroupPrev`.
* **View & Panel Shortcuts**: `BindOpenSectorMap`, `BindOpenSystemMap`, `BindOpenInfoView`, `BindOpenCommsOrStation`, `BindToggleShipInternals`, `BindFocusLeftSidebar`, `BindFocusRightSidebar`, `BindOpenSurfaceOrScanner`, `BindOpenGameMenu`.
* **Remappable UI Navigation Bindings**: `BindUiConfirm` (default `PadSouth`), `BindUiCancel` (default `PadEast`), `BindUiTabPrev` (default `PadL1`), `BindUiTabNext` (default `PadR1`), `BindUiPanePrev` (default `PadL2`), `BindUiPaneNext` (default `PadR2`), `BindUiSecondary` (default `PadWest`), `BindUiQuickAction` (default `PadNorth`), `BindUiMenu` (default `PadStart`).

---

## 4. Default Positional Controller Layout ("Elite Expanse Default")

All button names below refer strictly to **physical position** (rendered in-game with non-lettered positional glyphs, never `A`/`B`/`X`/`Y` letters).

### 4.1 Sticks, Triggers, Bumpers & Center Buttons

| Physical Control | Flight (Normal) | Supercruise | Landing Override | Headlook |
| :--- | :--- | :--- | :--- | :--- |
| **`LS` (X / Y)** | Yaw / Pitch | Yaw / Pitch | Yaw / Pitch | Yaw / Pitch |
| **`L3` (LS Click)** | Discovery Scan (`BindDiscoveryScan`) | Discovery Scan | Discovery Scan | Discovery Scan |
| **`RS` (X / Y)** | Roll / Vertical Thrust | Roll / — | Lateral Thrust / Vertical Thrust | Headlook Yaw / Pitch |
| **`R3` (RS Click)** | Toggle Headlook | Toggle Headlook | Toggle Headlook | Toggle Headlook (Exit) |
| **`L2` (Left Trigger)** | Secondary Fire / Interdictor | FSD Interdictor | Secondary Fire | Secondary Fire |
| **`R2` (Right Trigger)** | Primary Fire (auto-deploys hardpoints) | — | Primary Fire | Primary Fire |
| **`L1` / `R1` (Shoulders)** | Decrease / Increase Throttle | Decrease / Increase Throttle | Decrease / Increase Throttle | Decrease / Increase Throttle |
| **`L1 + R1`** | Throttle 0% (Full Stop) | Throttle 75% (Blue Zone) | Throttle 0% (Full Stop) | Throttle 0% / 75% |
| **`Start` (Right Center `≡`)** | Game Menu / Pause / Options | Game Menu / Pause / Options | Game Menu / Pause / Options | Game Menu / Pause / Options |
| **`Select` (Left Center `⧉`)** | Toggle Ship Internals (`F8`) | Toggle Ship Internals (`F8`) | Toggle Ship Internals (`F8`) | Toggle Ship Internals (`F8`) |

### 4.2 Bare Face Buttons (Tap) & Bare D-Pad in Flight

| Physical Control | Flight Action |
| :--- | :--- |
| **Tap `South` (Bottom ◆)** | Select Target Ahead (`BindTargetObject`) |
| **Tap `East` (Right ◆)** | Toggle / Latch Sublight Boost (`BindSublightBoostToggle`) |
| **Tap `West` (Left ◆)** | Deploy / Retract Hardpoints (`BindToggleHardpoints`) |
| **Tap `North` (Top ◆)** | Engage / Disengage Frame Shift Drive (smart Hyperjump / Supercruise) |
| **D-Pad Up** | Toggle Cruise / Flight Assist (`BindToggleCruise`) |
| **D-Pad Down** | Kill Rot / 0% Throttle (`BindKillRot`) |
| **D-Pad Left** | Time Accel - (`BindDecreaseTimeAcceleration`; menu-safe) |
| **D-Pad Right** | Time Accel + (`BindIncreaseTimeAcceleration`; menu-safe) |

### 4.3 Default Hold-Chord Context Menus (All 100% Remappable)

| Hold Modifier | `L2` | `R2` | `L1` | `R1` | `D-Pad Up` | `D-Pad Down` | `D-Pad Left` | `D-Pad Right` |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Hold `South` (Bottom ◆)** *(Target)* | Target Radial Menu | — | Radar Zoom In | Radar Zoom Out | Cycle Next Subsystem | Select Highest Threat | Cycle Next Target | Cycle Next Hostile |
| **Hold `East` (Right ◆)** *(Ship Functions)* | Deploy Chaff | Deploy Heat Sink | Toggle Transponder (Dark Running) | Trigger ECM | Toggle Rotation Damping | Toggle Landing Gear | Toggle Ship Lights | Cycle Camera Suite |
| **Hold `West` (Left ◆)** *(HUD / Panels)* | — | — | Prev Fire Group | Next Fire Group | Focus Comms / Station | Open Info / Role Panel | Focus Left Sidebar | Focus Right Sidebar |
| **Hold `North` (Top ◆)** *(Navigation)* | — | Smart Autopilot | Discovery Scan | Open Surface / Scanner | Switch Cockpit / HUD Mode | Toggle Supercruise Only | Open Galaxy Map (`SectorView`) | Open System Map (`SystemView`) |
| **Hold `Select` (`⧉`)** *(Docked / Menus)* | — | — | — | — | — | — | Time Accel - (menu-safe) | Time Accel + (menu-safe) |

### 4.4 3D Map & Surface View Controls (`SectorView`, `SystemView`, `PlanetSurfaceView`)

| Physical Control | Action |
| :--- | :--- |
| **`LS` (X / Y)** | Pan / Move Map Camera (`MoveLeft` / `MoveForward`) |
| **`RS` (X / Y)** | Orbit / Rotate Map Camera (`Yaw` / `Pitch`) |
| **`L2` / `R2`** | Zoom Out / Zoom In |
| **`L1` / `R1`** | Cycle Map Overlay Lens / Body Tree Filter |
| **`South` (Bottom ◆)** | Select Focused System / Body / POI |
| **`East` (Right ◆)** | Close Popup / Return to Previous View (`WorldView`) |
| **`West` (Left ◆)** | Set Nav / Hyperjump Route Target |
| **`North` (Top ◆)** | Toggle Viewport Camera Control ↔ Side-Panel D-Pad UI Focus |
| **D-Pad** | Navigate Side Panel / Body Tree / Bookmarks when UI Focus active |

### 4.5 UI Navigation Controls (All Remappable; Menus, `StationView`, `InfoView`, Modals, Sidebars)

| Physical Control (Default) | UI Action Binding | Function |
| :--- | :--- | :--- |
| **D-Pad / `LS`** | ImGui Directional Nav | Move Focus Cursor (strict reading order) |
| **`RS` (Y)** | Scroll Axis | Smooth Scroll Focused Child Window / List |
| **`South` (Bottom ◆)** | `BindUiConfirm` | Activate / Select / Confirm |
| **`East` (Right ◆)** | `BindUiCancel` | Back / Cancel / Close Popup → Modal → Sidebar → View |
| **`L1` / `R1`** | `BindUiTabPrev` / `BindUiTabNext` | Previous / Next Top-Level Tab or HUD Sidebar Panel (`PiGuiTabView`, Options, New Game, Left/Right Sidebars) |
| **`L2` / `R2`** | `BindUiPanePrev` / `BindUiPaneNext` | Jump Between Split-View Panes / Scan Manager Sub-Tabs (or `±10` / `±Max` numeric step in markets) |
| **`West` (Left ◆)** | `BindUiSecondary` | Secondary Action (e.g. Target Radial / Autopilot Menu in System Overview, Set Target, Bookmark, Inspect) |
| **`North` (Top ◆)** | `BindUiQuickAction` | Quick / Context Action (e.g. Toggle Filter, Map↔Panel toggle) |
| **`Start` (`≡`)** | `BindUiMenu` | Open / Close Options / Pause Menu |

> **Nintendo-Style Confirm/Back Option**: A 1-click toggle in Controller Settings swaps `BindUiConfirm` ↔ `BindUiCancel` (`East = Confirm / South = Back`), or players can rebind either button manually.

### 4.6 Dynamic, Modifier-Agnostic Hold-Chord HUD Overlay
* **File**: `data/pigui/modules/flight-ui/chord-overlay.lua`
* **Completely data-driven — never hardcoded to the 4 face buttons**:
  * Whenever the player holds **any** button `M` that is currently assigned as `modifier1` (or `modifier2`) on at least one active binding in the current `InputFrame` stack, after `chordOverlayDelay` (default `0.25s`, configurable `0.00s–0.50s`), the **Live Chord Mapping Overlay** fades in centered on screen.
  * **Header**: Positional glyph of the held modifier `M` (e.g. filled-South diamond) + `HOLD`.
  * **Shoulder / Trigger Row**: Dynamically renders any active `M + L1`, `M + R1`, `M + L2`, `M + R2` bindings above the cross using positional shoulder/trigger glyphs.
  * **D-Pad Cross Region**: Dynamically maps any active `M + D-Pad Up/Down/Left/Right` bindings onto the 4 arms of a visual D-Pad cross with their localized action names.
  * **Extra Chord Slots Row** (dynamic overflow): If the player remaps chords onto other buttons (e.g. `M + North`, `M + L3`, `M + R3`, `M + Start`, or a 3-button chord `M1 + M2 + K`), those are automatically listed in a clean secondary row beneath the cross — **no remapped chord is ever hidden or dropped from the overlay.**
  * Pressing any chord activator briefly flashes that slot (`180ms`) for immediate visual confirmation.
  * Updates live the instant any binding is modified in Settings.

---

## 5. Full D-Pad UI Cursor Navigation & Deterministic Focus Order

### 5.1 Dear ImGui 1.92.8 Gamepad Navigation Core
* **Files**: `src/pigui/PiGui.cpp`, `src/core/GuiApplication.cpp`, `src/lua/LuaPiGui.cpp`, `data/pigui/libs/forwarded.lua`
* Enable `io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad` (gated by active input mode).
* Expose required ImGui nav primitives to Lua:
  * `SetItemDefaultFocus`, `IsItemFocused`, `SetKeyboardFocusHere`
  * `PushItemFlag` / `PopItemFlag` (`NoNav`, `NoNavDefaultFocus`)
  * `IsGamepadNavActive`, `GetLastInputDevice` (`"mouse_kb"` vs `"gamepad"`), `NavMoveRequestCancel`
* **Input Mode Arbitration**:
  * Maintain 5 explicit input modes: `FLIGHT`, `MAP_3D`, `UI_NAV`, `MODAL`, `BIND_CAPTURE`.
  * Route gamepad input to ImGui **only** in `UI_NAV` and `MODAL` (MainMenu, StationView, InfoView, Options, NewGame, SaveLoad, ChatForm, focused HUD Sidebar, or Map UI-focus mode), translating ImGui's nav confirm/cancel/tab/pane events from the player's **remappable `BindUi*` bindings**.
  * Route gamepad input to `Input::Manager` **only** in `FLIGHT` and `MAP_3D`.
  * When `LastInputDevice` transitions to `"gamepad"`, hide the OS mouse cursor (`SDL_ShowCursor(SDL_DISABLE)`) and suppress mouse-hover interference in ImGui until deliberate mouse motion (`> 8 px`) restores `"mouse_kb"`.

### 5.2 Central Gamepad UI Coordinator
* **File**: `data/pigui/libs/gamepad-nav.lua`
* **Passive Window Hygiene**: Apply `NoNav` / `NoNavInputs` to all non-interactive / decorative overlays (`mainMenuLogo`, `headingWindow`, `ShipLightsBar`, `InterCastTicker`, `Reticule`, `Gauges`, `MasterAlarm`, `PlanetaryInfo`, `MassTwrDisplay`, `Notification`) so the D-pad cursor can never stray onto decorative chrome.
* **Deterministic Focus Zones**: Every page declares ordered focus zones (e.g., `ListPane` → `DetailPane` → `ActionFooter`) so D-pad navigation follows visual reading order predictably without skipping widgets or dead-ending.
* **Tab & Back Orchestration**:
  * `BindUiTabPrev` / `BindUiTabNext` switch tabs across `PiGuiTabView` (`StationView` / `InfoView`), `Options`, and `NewGameWindow`, explicitly setting window focus and defaulting to the first interactive widget on the new tab.
  * `BindUiCancel` unwinds cleanly in priority order: active dropdown/combo → child popup → topmost `ModalWindow` → focused HUD Sidebar back to `FLIGHT` → `InfoView`/`SectorView`/`SystemView` back to `WorldView`.

### 5.3 Custom Mouse-Only Widget Conversion Inventory

| File | Current Pattern | Controller-Safe Replacement | Screens Fixed |
| :--- | :--- | :--- | :--- |
| `data/pigui/libs/item-card.lua` (L68–72) | `ui.dummy()` + `ui.isItemClicked(0)` | `ui.invisibleButton()` + `ui.isItemFocused()` highlight ring | `EquipCard`, Equipment Market, Ship Market, Hangar, Outfitting, Cargo, Crew, Engineering cards |
| `data/pigui/libs/table.lua` (L143–149) | `isMouseHoveringRect()` + `isMouseClicked(0)` | `ImGui::Selectable` (`SpanAllColumns`, `AllowOverlap`) | Commodity Market, Bulletin Board, Missions, Stock Exchange |
| `data/pigui/libs/array-table.lua` (L138–143) | Raw rect hit-testing + `isMouseClicked(0)` | `ImGui::Selectable` (`SpanAllColumns`, `AllowOverlap`) | Hyperspace Planner, Flight Log, Trade Routes |
| `data/pigui/libs/modal-win.lua` | Free focus / ESC-only close | Trap nav focus in topmost modal, auto-focus default button, `BindUiCancel` closes (opt-out flag for `captureBindingWindow`) | All modal dialogs |
| `data/pigui/libs/radial-menu.lua` & `src/pigui/Widgets.cpp` | Mouse-angle selection | `LS` / `RS` aim + `BindUiConfirm` select / `BindUiCancel` cancel | In-space & map radial menus |
| `data/pigui/modules/station-view/14-workshop.lua` (L492, L536) | Hovered `isMouseClicked(0)` cards | `ui.invisibleButton()` / `ui.selectable()` with focus highlight | Workshop blueprint & tier selection |
| `data/pigui/modules/info-view/08-engineering.lua` (L195) | Raw `isMouseClicked(0)` | Focusable button / selectable | Engineering material & recipe cards |
| `data/pigui/modules/flight-ui/supercruise.lua`, `reticule.lua`, `radar.lua` | Mouse-only HUD clicks | Direct flight bindings/chords + focusable widgets when sidebar/HUD-cursor mode is active | Flight HUD interactions |
| `data/pigui/modules/system-view-ui.lua`, `planet-surface-ui.lua`, `views/map-sector-view.lua` | Raw map/bookmark clicks | Focusable selectables + `North` viewport↔UI panel toggle | Orrery, Tree View, Surface Globe, Sector Map |

### 5.4 Complete Page-by-Page Audit & Focus Order Matrix

| Category | Screens / Files | Deterministic Cursor Order |
| :--- | :--- | :--- |
| **Front-End & Core Modals** | `mainmenu.lua`, `saveloadgame.lua`, `settings-window.lua`, `new-game-window/*`, `about-window.lua` | Top-to-bottom menu list → primary confirm button (`Continue` / `Start` / `Save`) → secondary actions (`Cancel` / `Back`). Tab bars on `TabPrev`/`TabNext`. |
| **`StationView` (14 tabs)** | `01-lobby`, `02-police`, `03-insuranceRebuy`, `04-universalCartographics`, `05-bulletinBoard`, `06-interCastNews`, `07-commodityMarket`, `08-shipMarket`, `09-equipmentMarket`, `10-shipRepairs`, `11-hangar`, `12-stockExchange`, `13-navLocusLottery`, `14-workshop` | Left list/table (`D-Pad Up/Down`) → Right detail pane / quantity steppers (`PanePrev`/`PaneNext` jump) → Primary action button (`Buy`/`Sell`/`Accept`/`Install`/`Launch`). Tabs on `TabPrev`/`TabNext`. |
| **`InfoView` (8 tabs)** | `01-commander`, `02-missions`, `03-ship-info`, `04-flightlog`, `05-fleet`, `06-crew`, `07-econ-trade`, `08-engineering` | Left list/sub-nav → Right detail/orders panel → Action footer (`Set Target`, `Give Order`, `Craft`). Tabs on `TabPrev`/`TabNext`. |
| **Maps & Surface Views** | `map-sector-view.lua`, `system-view-ui.lua`, `planet-surface-ui.lua` | `North` toggles 3D viewport camera ↔ UI panel. Inside UI panel: Filter/Search → Bookmark/Body List → Selected Body Actions (`Plot Route`, `Set Target`, `Surface View`). |
| **Flight HUD Sidebars & Time** | `sidebar/bookmarks.lua`, `sidebar/cargo.lua`, `system-overview.lua`, `comms.lua`, `ship-internals-window.lua`, `time-window.lua` (docked) | Opened via `Hold West` chords (default); top-to-bottom interactive controls inside active sidebar; `BindUiCancel` exits sidebar cleanly back to `FLIGHT`. |

### 5.5 Visual Polish, Positional Prompt Bar & Text Entry
* **High-Contrast Focus Cursor**: Style `ImGuiCol_NavCursor` with a crisp `2.0px` Expanse cyan/amber outline matching the UI theme.
* **Subtle Navigation Audio**: Reuse soft UI SFX for cursor move, confirm, tab switch, and back/cancel.
* **Contextual Bottom Legend Bar**: Render a compact prompt strip using **live positional glyphs** for the player's actual `BindUi*` bindings along the bottom margin only when `LastInputDevice == "gamepad"`.
* **Numeric & Text Input Fallback**: Provide D-pad `±1` / `L2/R2 ±10` steppers for numeric quantities and a compact on-screen text entry modal fallback for `InputText` fields (search boxes, bookmark names, ship rename) when using a controller.

---

## 6. Settings UI, Chord Capture, Calibration & Full Remappability

* **Files**: `data/pigui/modules/settings-window.lua`, `data/lang/input-core/en.json`
* **Complete Remappability**:
  * Every single action and axis exposes independent **`Keyboard/Mouse`**, **`HOTAS/Joystick`**, and **`Gamepad`** binding columns (`padBinding` / `padAxis` slots) so binding or clearing one never erases the others.
  * Players can bind **any** button as a modifier in a 2- or 3-button chord (`activator + modifier1 [+ modifier2]`), clear any default chord, rebind every Landing Override axis, and rebind every `BindUi*` navigation action.
  * **1-Click UI Confirm/Back Swap**: Toggle between `South = Confirm / East = Back` and Nintendo-style `East = Confirm / South = Back`.
* **Controller Preset Selector** (in Controls tab):
  * `Elite Expanse Default (LS Pitch/Yaw)`
  * `Classic Pitch/Roll (LS Pitch/Roll)`
  * `Clear Gamepad Bindings`
  * `Reset All`
* **Chord-Aware Binding Capture Modal**:
  * Supports recording single gamepad buttons, analog triggers (`PadL2`/`PadR2`), sticks/axes, and multi-button chords (e.g., hold `South` + press `D-Pad Up` → captures `PadSouth + PadDpadUp`; or hold `L1 + North` + press `R3`).
  * Opts out of normal `BindUiCancel`-to-close modal behavior: press `Start` or hold `East` for `1.5s` to cancel capture cleanly.
* **Controller Calibration Panel**:
  * Per-stick deadzone & response curve sliders.
  * Invert Pitch / Yaw / Roll / Headlook toggles.
  * Landing Override toggle (default ON).
  * Hold-Chord Overlay delay slider (`0ms–500ms`, default `250ms`).
  * Live visual stick deflection, trigger pressure, and positional button test readout.
* **Glyph Labels (`data/lang/input-core/en.json` + `gamepad_glyphs.svg`)**:
  * Default everywhere is **non-lettered positional SVG glyphs** (`South`, `East`, `West`, `North` filled-circle diamond; D-pad cross; shoulder/trigger silhouettes; stick icons).
  * Accessibility text fallback (when plain text is unavoidable, e.g. log files or raw config export) uses positional names (`South`, `East`, `West`, `North`, `L1`, `R1`, `L2`, `R2`, `L3`, `R3`, `Select`, `Start`).

---

## 7. Sequenced Implementation Milestones (M1–M6)

| Milestone | Scope | Key Files Touched | Acceptance Criteria |
| :--- | :--- | :--- | :--- |
| **M1 — Positional `SDL_GameController` Backend & Chording** | Set `SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS="0"`, virtual triggers, positional `Pad*` serialization, dedicated `padBinding`/`padAxis` slots for KB+HOTAS+Gamepad coexistence, hot-plug safety, modifier-agnostic tap-vs-hold chord state machine, unit tests. | `GuiApplication.cpp`, `Input.h/.cpp`, `InputBindings.h/.cpp`, `LuaInput.cpp`, `bind-manager.lua`, unit tests | All `Pad*` & coexistence unit tests pass; no duplicate `SDL_JOY*` events; any chord modifier suppresses solo tap. |
| **M2 — Flight Controls, Overrides, Boost Latch, Glyphs & Live Chord Overlay** | Elite Expanse Default preset, Normal/SC/Landing/Headlook `RS` overrides, `East` tap boost latch, new FSD/HUD/view actions, `gamepad_glyphs.svg` + `gamepad-glyphs.lua`, modifier-agnostic live hold-chord HUD overlay (D-Pad + Shoulders/Triggers + Overflow row). | `PlayerShipController.h/.cpp`, `SublightBooster.h/.cpp`, `ShipViewController.cpp`, `WorldView.cpp`, `fx-window.lua`, `autopilot-window.lua`, `ship-internals-window.lua`, `ship-lights.lua`, `gamepad_glyphs.svg`, `gamepad-glyphs.lua`, `chord-overlay.lua` | Full flight, combat, Supercruise, landing override touchdown, and headlook playable via controller; holding any modifier shows its live remapped chords using positional glyphs. |
| **M3 — ImGui Gamepad Nav Core & Shared Widgets** | Enable `NavEnableGamepad`, expose Lua nav helpers, wire remappable `BindUi*` bindings, mode arbitration, mouse cursor auto-hide, convert shared mouse-only libs. | `PiGui.cpp`, `LuaPiGui.cpp`, `forwarded.lua`, `gamepad-nav.lua`, `item-card.lua`, `table.lua`, `array-table.lua`, `modal-win.lua`, `radial-menu.lua`, `tab-view.lua`, `sidebar.lua` | D-pad moves focus cleanly through cards, tables, modals, tabs, and sidebars with zero mouse hover fights. |
| **M4 — Page-by-Page UI D-Pad Audit & Focus Order** | Convert remaining module clicks, verify reading-order focus across all menus, 14 StationView tabs, 8 InfoView tabs, HUD sidebars, docked time controls, bottom positional glyph prompt bar. | `mainmenu.lua`, `saveloadgame.lua`, `new-game-window/*`, `station-view/*` (`14-workshop.lua`), `info-view/*` (`08-engineering.lua`), `sidebar/*`, `time-window.lua` | Every interactive control across every screen is reachable and usable strictly via D-pad + remappable `BindUi*` buttons. |
| **M5 — 3D Map & Surface View Controller Support** | Smooth stick pan/orbit, trigger zoom, `North` viewport↔UI panel toggle, focusable body/bookmark lists. | `SectorView.cpp`, `SectorMap.cpp`, `SystemView.cpp`, `PlanetSurfaceView.cpp`, `map-sector-view.lua`, `system-view-ui.lua`, `planet-surface-ui.lua` | Complete route plotting, bookmarking, orrery navigation, and surface inspection with controller only. |
| **M6 — Settings UI, Full Remapping, Calibration & Verification** | Separate KB/HOTAS/Gamepad binding columns, preset selector, chord-aware capture modal, 1-click Confirm/Back swap, calibration sliders + live positional readout, full playthrough test. | `settings-window.lua`, `data/lang/input-core/en.json` | Full mouse-free walkthrough passes from Main Menu to Save & Quit on positional handheld/8BitDo controller. |

---

## 8. Risks, Edge Cases & Verification Plan

### Key Pitfalls & Mitigations
1. **Nintendo / 8BitDo / Remote-Streaming Face-Letter Swapping**: Without `SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS="0"`, SDL2 swaps `South`/`East` and `West`/`North` on Switch-mode pads and remote-streamed virtual controllers. Setting the hint **before** `SDL_Init(SDL_INIT_GAMECONTROLLER)` guarantees physical positional consistency everywhere.
2. **SDL Linux Double-Events**: Linux exposes controllers as both `SDL_JOY*` and `SDL_CONTROLLER*` events. Suppress raw `SDL_JOY*` dispatch for any device instance managed by `SDL_GameController`.
3. **Keyboard / HOTAS Overwrite When Binding Gamepad**: Dedicated `padBinding` and `padAxis` slots ensure remapping a gamepad button or stick never wipes existing keyboard alternates or HOTAS axes.
4. **X11 / Wayland Mouse Hover Fighting D-Pad Focus**: A stationary cursor resting over a button overrides ImGui gamepad focus. While `LastInputDevice == "gamepad"`, hide the cursor and suppress ImGui hover updates until real mouse motion exceeds `8 px`.
5. **`ImGuiWindowFlags_NoFocusOnAppearing` Blocking Initial Focus**: `PiGuiTabView` and `Sidebar` use `NoFocusOnAppearing`; `gamepad-nav.lua` must explicitly focus the content window and default widget when entering a view, tab, or sidebar.
6. **Analog Trigger Rest Values**: Raw `SDL_Joystick` reports triggers at `-32768` at rest vs `0` for `SDL_GameController`. Always read canonical triggers via `SDL_GameControllerGetAxis` (`0..32767` -> `0.0..1.0`).
7. **`captureBindingWindow` + Cancel Conflict**: Normal modal `BindUiCancel`-to-close must be disabled during binding capture so players can record `East`, `South`, and `East + ...` chords safely. Cancel capture via `Start` or holding `East` for `1.5s`.

### Automated Unit Tests (`./build/unittest`)
* Canonical positional `Pad*` button, virtual trigger, and axis serialization/deserialization round-trip tests.
* Dedicated `padBinding` / `padAxis` coexistence tests (keyboard + HOTAS + gamepad bindings saved/loaded independently).
* Virtual trigger hysteresis tests (press `>= 0.35`, hold between `0.25–0.35`, release `<= 0.25`).
* Modifier-agnostic tap-vs-hold chord state machine tests:
  * Short solo tap fires 1-frame `Pressed` + `Released` pulse on release.
  * Chord (`M + K`) fires chord immediately and suppresses solo `M` on release.
  * Long hold peek (`>= tapMaxDuration`) with no chord fires nothing on release.
  * Custom non-face modifiers (e.g. `L3` or `Select`) work identically to default face modifiers.
  * Multi-modifier precedence prevents shorter chords from firing simultaneously.
* Stick context override routing tests (Normal Sublight vs Supercruise vs Landing Gear Down vs Headlook Toggle).

### Manual End-to-End Controller Walkthrough Checklist
* [ ] Test with a Nintendo-labeled controller (8BitDo / Anbernic) and verify physical bottom/right/left/top positions match the filled-circle positional diamond glyphs everywhere — zero `A`/`B`/`X`/`Y` letters.
* [ ] Navigate Main Menu → New Game → customize start profile → launch into cockpit.
* [ ] Open/close Options, switch tabs with `L1`/`R1`, test remapping a chord onto a non-default modifier (e.g. `L3 + D-Pad Up`) and confirm the live hold-chord overlay displays it immediately.
* [ ] Test the 1-click UI Confirm/Back swap (`South` ↔ `East`).
* [ ] Undock, fly normal sublight (`LS` pitch/yaw, `RS` roll/vertical thrust), test `East` tap boost latch and second-tap cancel.
* [ ] Hold each chord modifier individually to confirm the live overlay fades in cleanly after `250ms` (D-Pad cross + Shoulders/Triggers + Overflow row) and flashes fired slots.
* [ ] Deploy hardpoints (`West`), fire primary/secondary (`R2`/`L2`), cycle fire groups (`Hold West + L1/R1`), deploy chaff/heat sink (`D-Pad Left/Right`).
* [ ] Engage Supercruise (`North`), verify `RS-X` roll only, test `L1 + R1` 75% blue zone throttle, interdiction, and safe drop.
* [ ] Deploy landing gear (`Hold East + D-Pad Down`), verify `RS` switches to Lateral + Vertical thrust, perform smooth touchdown.
* [ ] Navigate all 14 `StationView` tabs and 8 `InfoView` tabs using D-pad, `L1`/`R1`, `L2`/`R2`, `Confirm`/`Back`.
* [ ] Open `SectorView`, `SystemView`, and `PlanetSurfaceView`; toggle viewport ↔ UI panel with `North`, plot a route, save & quit — **zero mouse or keyboard touches**.
