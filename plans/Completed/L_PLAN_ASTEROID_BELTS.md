# Technical Implementation Plan: Procedural In-System Asteroid Belts

**Document Version**: 2.0
**Status**: Completed (Code-First; Spun Out from Plan E Track 2)
**Priority Tier**: Small Code-First Pillar (Reuses & Upgrades Plan 03 `RingField` & Plan C/A Mining)
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](../01_EXPANSE_LONG_TERM_ROADMAP.md)
**Target Files**:
* `src/galaxy/AsteroidBelt.h`, `src/galaxy/AsteroidBelt.cpp` *(NEW — `AsteroidBelt`, `BeltCluster`, gap/Hill-sphere/frost-line/multi-star/Sol generator)*
* `src/galaxy/StarSystem.h`, `src/galaxy/StarSystem.cpp`, `src/galaxy/StarSystemGenerator.cpp` *(seed-safe post-pass belt generation at end of `PopulateStarSystemGenerator::Apply`)*
* `src/BeltClusterBody.h`, `src/BeltClusterBody.cpp`, `src/Body.h`, `src/Body.cpp` *(NEW — targetable zero-mass `ObjectType::BELTCLUSTER` body)*
* `src/planet/AsteroidBeltField.h`, `src/planet/AsteroidBeltField.cpp` *(NEW — 5-tier multi-scale 3D instanced belt field, distant dust ribbon, dirty dust & icy snow-dust particles, depletion persistence)*
* `src/planet/RingField.h`, `src/planet/RingField.cpp` *(upgraded rock scale variety, dirty dust clouds & near-field grit/ice-snow particle pass)*
* `src/Space.h`, `src/Space.cpp`, `src/Camera.cpp`, `src/WorldView.cpp`, `src/sound/AmbientSounds.cpp` *(active belt field lifecycle, rendering, audio)*
* `src/Beam.cpp`, `src/Projectile.cpp`, `src/ship/SupercruiseController.h`, `src/ship/SupercruiseController.cpp`, `src/ship/PlayerShipController.cpp` *(belt mining raycasts, gentle drag, rock-free 1,000 km safe disengage)*
* `src/SystemView.h`, `src/SystemView.cpp`, `src/lua/LuaStarSystem.cpp`, `src/lua/LuaSpace.cpp`, `src/lua/LuaBody.cpp`, `src/lua/LuaPiGui.cpp`, `data/pigui/modules/system-view-ui.lua` *(belt annulus + navigable cluster markers)*
* `data/modules/Mining.lua`, `data/modules/Engineering/Materials.lua`, `data/modules/PlayerFleet/PlayerFleet.lua`, `data/modules/TradeShips/Flow.lua`, `data/modules/TradeShips/Events.lua` *(belt yields, Plan C materials, `AUTO_MINE` & NPC miners)*
* `src/test/TestAsteroidBelts.cpp` *(NEW — gap/Hill-sphere, determinism, geometry, seed-preservation, Sol, and depletion JSON unit tests)*

---

## 1. Design Goal & Non-Negotiable Seed Constraint

Add localized, navigable, minable **in-system procedural asteroid belts**—inner rocky/metallic main belts between terrestrial and gas-giant orbits, outer icy Kuiper-style belts beyond the stellar frost line, and canonical Sol belts—**without altering existing `StarSystemGenerator` body counts, `SystemPath` indices, or planetary/station RNG seeds**.

### Strict Seed-Preservation & Save-Compatibility Rule
* Store `std::vector<AsteroidBelt>` as a sidecar collection on `StarSystem` rather than inserting `SystemBody` nodes into `StarSystem::m_bodies`.
* Populate belts at the very end of `PopulateStarSystemGenerator::Apply` using an **isolated local `Random` instance** seeded from `system->GetSeed() ^ 0xA57E201Du` (never consuming the main generator RNG, and without adding a new `StarSystemGeneratorStage` so `GalaxyGenerator::FromJson` stage counts remain 100% compatible).
* Existing save games, `SystemPath` indices, station placements, and planet terrain seeds remain 100% deterministic and unchanged.

---

## 2. Data Model, Frame Ownership & Orbital Placement

### 2.1 Frame & `BeltClusterBody` Ownership
* Each `AsteroidBelt` stores `parentStarPath` (resolving to the host star's non-rotating orbital `FrameId`, or root `TYPE_GRAVPOINT` for circumbinary belts).
* `Space` owns `std::unique_ptr<AsteroidBeltField> m_asteroidBeltField` and synthesizes lightweight `BeltClusterBody` (`ObjectType::BELTCLUSTER`) beacons in `Space::SyncAsteroidBeltClusters()` (including on save-load fixup for legacy saves).
* Because `BeltClusterBody` is a `Body`, it integrates cleanly with `GetNavTarget()`, `SystemView`, HUD reticles, `PlayerShipController`, and `SupercruiseController`.

### 2.2 Orbital Gap, Hill-Sphere & Multi-Star Rules (`src/galaxy/AsteroidBelt.*`)
* **Frost Line**: $r_{\text{frost}} = 2.7 \sqrt{\max(L / L_\odot, 10^{-4})}\text{ AU}$.
* **Forbidden Intervals**: Ignore minor/dwarf bodies (`TYPE_PLANET_ASTEROID`, mass $< 0.002 M_\oplus$, or radius $< 600\text{ km}$). For each major planet, compute periapsis $q = a(1-e)$, apoapsis $Q = a(1+e)$, Hill radius $R_H = q (M_p / (3 M_{\text{host}}))^{1/3}$, and exclusion margin $\Delta = \max(3.5 R_H, 0.08 a, 0.04\text{ AU})$, merging overlapping `[q - \Delta, Q + \Delta]` intervals.
* **Inner Main Belt**: Scan clear gaps inside `[minBoundAU, maxBoundAU]`, preferring gaps between an inner rocky planet and an outer gas giant; otherwise pick the widest qualifying gap ($\ge \max(0.18, 0.14 r_{\text{mid}})\text{ AU}$).
* **Outer Kuiper Belt**: Placed beyond $\max(1.6 r_{\text{frost}}, \text{outermostForbiddenMax})$ up to binary stability limit $\min(65\text{ AU}, 0.30\, q_{\text{companion}})$.
* **Sol Canonical Override**: Sol (`0,0,0,0`) receives a canonical Main Asteroid Belt (`2.15–3.25 AU`, 5 named clusters) and Kuiper Belt (`32–48 AU`, 4 clusters).

---

## 3. Volumetric Field, Multi-Scale Asteroids & Dusty / Ice-Snow Particles

### 3.1 Double-Precision Camera-Relative Rebasing
* `AsteroidBeltField::Render` transforms `camInHost` and `camInBelt` in `double` precision and computes `posView = beltToCamRot * (worldPosInBelt - camInBelt)` in `double` before casting to `float` for GPU upload—preventing AU-scale floating-point jitter.

### 3.2 Multi-Scale Asteroids (5 Tiers, 12 Mesh Variants)
* 12 distinct procedural mesh variants (craggy boulders, elongated spindles, angular fractured shards, cratered monoliths) with bump-mapped `rock_diffuse.png` / `rock_normal.png`.
* 5 3D spatial hash tiers (`(gx, gy, gz, beltIdx, tier)` in an 8,192-entry O(1) LRU cache):
  * `PEBBLE` (`1.2–5.5 m`), `SMALL` (`5–18 m`), `MEDIUM` (`18–55 m`), `LARGE` (`55–145 m`), `MEGA` (`150–360 m`).
* `RingField` also receives expanded size variation (`0.9 m – 145 m` across its 4 tiers).

### 3.3 Volumetric Dust, Dirty Grit & Ice-Ring Snow-Dust
* **Pass 0 (Distant LOD)**: Translucent 3D belt dust ribbon around the host star when within `0.35 AU`, fading smoothly into the volumetric interior.
* **Pass 2 (Macro Dust Puffs)**: Soft volumetric haze clouds tinted by composition and Mie starlight scattering—thick murky ochre/soot/iron dust in rocky/metallic belts & rings, cool cryo-mist in icy belts & rings.
* **Pass 3 / RingField Pass 4 (Near-Field Toroidal Micro-Particles)**:
  * **Rocky / Metal-Rich / Metallic**: Dense drifting dirty grit, charcoal/ochre regolith specks, hazy micro-wisps, and occasional metallic glints.
  * **Icy (`ICE_WATER`, `ICE_AMMONIA_METHANE`)**: Constantly raining/drifting snow-dust flakes and twinkling diamond-dust ice crystals in a seamless camera-centered toroidal box.

### 3.4 Collisions, Mining, Audio & Depletion Persistence
* `TimeStepUpdate` applies kinetic collision response (0.18x gentle scrape multiplier for `PEBBLE`, full kinetic damage for `SMALL..MEGA`).
* `TraceRay` hooks into `Beam.cpp` and `Projectile.cpp`, draining yield inversely with rock size and spawning `CargoBody` fragments tagged `"belt:<comp>:<grade>"`.
* `m_depletedYield` is serialized into `spaceObj["asteroid_belt_depletion"]` in `Space::ToJson` / `Space::Space(..., Json, ...)`.
* `AmbientSounds.cpp` drives `hull_ring_debris` from `AsteroidBeltField::EvaluateProximity` when inside a belt.

---

## 4. Navigation, System Map, Supercruise & Economy

* **System Map**: `SystemMapViewport::RenderAsteroidBelts()` draws translucent 3D belt annuli; `SystemView` tracks `BELTCLUSTER` bodies as selectable/targetable objects with composition/reserve info in `system-view-ui.lua`.
* **Supercruise**: `1,000 km` safe disengage bubble (`BELT_CLUSTER_SAFE_DROP_DIST`), gentle dust drag (`maxStrain <= 0.18`, no lethal emergency dropouts), and `FindSafeDropPosition()` rock-free drop-in.
* **Mining & Fleet**: `Mining.lua` (`SpawnBeltMiningContainer`), `Materials.lua` (`belt:` Plan C extraction), `PlayerFleet.lua` (`AUTO_MINE` fallback to belt clusters without `AIEnterLowOrbit`), and `TradeShips/Flow.lua` & `Events.lua` NPC miners.

---

## 5. Implementation Milestones

### Milestone 1: Seed-Safe `AsteroidBelt` Data Model, Generator & `BeltClusterBody`
* [x] Implement `src/galaxy/AsteroidBelt.*` and wire post-pass into `StarSystem` / `StarSystemGenerator.cpp`.
* [x] Add `ObjectType::BELTCLUSTER` and `src/BeltClusterBody.*` with `Space` sync & save-load synthesis.

### Milestone 2: `AsteroidBeltField`, Multi-Scale Rocks, Dust/Snow Particles & `RingField` Upgrade
* [x] Implement `src/planet/AsteroidBeltField.*` (12 variants, 5 tiers, distant ribbon, dirty dust & icy snow-dust, collisions, ray-trace mining, depletion persistence).
* [x] Upgrade `src/planet/RingField.*` with expanded rock scales and composition-specific dirty dust / raining snow-dust micro-particles.
* [x] Wire `Camera.cpp`, `Beam.cpp`, `Projectile.cpp`, and `AmbientSounds.cpp`.

### Milestone 3: `SystemView`, Supercruise, Lua APIs, Fleet `AUTO_MINE` & Verification
* [x] Render belt annuli and cluster markers in `SystemView` / `system-view-ui.lua`, add Lua APIs (`LuaStarSystem`, `LuaSpace`, `LuaBody`), Supercruise drag/drop-in, `Mining.lua` / `Materials.lua`, and `PlayerFleet` / `TradeShips` support.
* [x] Add `src/test/TestAsteroidBelts.cpp` and verify `pioneer`, `build-data`, and `unittest`.
