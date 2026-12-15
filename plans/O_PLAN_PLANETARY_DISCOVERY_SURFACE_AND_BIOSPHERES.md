# Technical Implementation Plan: Progressive Planetary Discovery, Surface Mapping, POIs & Living Biospheres

**Document Version**: 1.2  
**Status**: In Progress (Milestone 1 & Milestone 2 Implemented)  
**Priority Tier**: Plan O (Code-First M1–M3 & M4A/B/C)  
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](./01_EXPANSE_LONG_TERM_ROADMAP.md)  
**Complements**: **Plan G** (Universal Cartographics, Discovery Scanner, `ScanManager`, VIP sightseeing & outer-sector aliens), **Plan E** (`GeoSphere`, `SurfaceScatter`, `WeatherSystem`, PBR/oceans/volcanoes), **Plan C** (engineering material salvage), **Plan B** (future SRV ground exploration), and **Plan K/I** (frontier outposts & smuggling caches)  

**Target Files**:
* `src/galaxy/StarSystem.h`, `src/galaxy/StarSystem.cpp`, `src/galaxy/SystemBody.h`, `src/galaxy/SectorGenerator.h` *(per-body discovery/scan bitmask persistence & save serialization)*
* `src/ship/SupercruiseController.cpp`, `src/Player.cpp` *(shared gravity-strain proximity body discovery evaluated regardless of flight state)*
* `src/WorldView.cpp` *(`WorldView::DrawSupercruiseOverlays()` gating orbital trajectory lines on discovery state)*
* `src/SystemView.h`, `src/SystemView.cpp` *(Orrery/Atlas discovery gating, uniform Atlas body scaling in `get_body_radius` / `LayoutSystemBody`, procedural gridded orb placeholder, removal of static `bodyicons` textures in `RenderAtlasBody`, and Surface View integration)*
* `src/planet/PlanetGlobeRenderer.h`, `src/planet/PlanetGlobeRenderer.cpp` *(NEW — shared standalone planet/star renderer refactored from `ObjectViewerView.cpp` for both offscreen Atlas thumbnails and the interactive rotatable Planetary Surface View)*
* `src/planet/AtlasThumbnailCache.h`, `src/planet/AtlasThumbnailCache.cpp` *(NEW — amortized offscreen `RenderTarget` thumbnail generator & LRU cache)*
* `src/planet/SurfaceFeatureGenerator.h`, `src/planet/SurfaceFeatureGenerator.cpp`, `src/planet/SurfacePOIRenderer.h`, `src/planet/SurfacePOIRenderer.cpp` *(NEW — M3 deterministic surface features, landmarks, wrecks & POIs)*
* `src/planet/BiomeClassifier.h`, `src/planet/BiomeClassifier.cpp`, `src/planet/HydrologySystem.h`, `src/planet/HydrologySystem.cpp`, `src/planet/SurfaceFlora.h`, `src/planet/SurfaceFlora.cpp`, `src/planet/ExobiologyFauna.h`, `src/planet/ExobiologyFauna.cpp` *(NEW — M4 realistic surfaces, rivers/waterfalls, procedural instanced forests/flora & cladistic procedural alien fauna)*
* `data/modules/Cartography/Cartography.lua`, `data/modules/Scout/ScanManager.lua` *(syncing `ORBITAL_SCANNED` & `SURFACE_SCANNED` flags, proximity discovery comms, POI & Exobiology payouts)*
* `data/pigui/modules/system-view-ui.lua`, `data/pigui/modules/planet-surface-ui.lua` *(NEW — Planetary Surface View launched from Orrery/Tree View with Back/ESC return, lat/lon telemetry, POI pin targeting, Exobiology Codex)*

---

## 1. Vision & Progressive Discovery Architecture

Currently, **Pioneer: Expanse** treats system knowledge as a binary toggle (`eUNEXPLORED` vs `eEXPLORED_AT_START` / `eEXPLORED_BY_PLAYER`) and renders the Hierarchical Tree View (`SystemView` Atlas mode) using static `bodyicons` PNGs scaled logarithmically by body radius.

**Plan O** replaces static icons with live procedural planet rendering and introduces a **four-stage progressive discovery funnel** tying together flight navigation, the Orrery, the Hierarchical Tree View, a new **Rotatable Planetary Surface View** (opened from Orrery / Tree View), surface landmarks/POIs, and living planetary biospheres:

```mermaid
flowchart TD
    U["Unknown System (eUNEXPLORED)<br/>No Orrery • No Tree View • No Flight Orbit Lines"]
    
    U -->|"Path A: System Scan<br/>(Discovery Scanner)"| SYS["System Scanned<br/>Orrery + Flight Orbit Lines + Tree View (Gridded Orbs)"]
    U -->|"Path B: Proximity Discovery<br/>(Grav-Strain Range — Supercruise or Sub-Light)"| PROX["Body Proximity Discovered<br/>Body + Host Chain Added to Orrery, Flight Lines & Tree View (Gridded Orb)<br/>(Arrival Primary Star Auto-Discovered on Jump-In)"]
    
    PROX -->|"System Scan"| SYS
    SYS -->|"Orbital Scan (ScanManager)"| ORB["Orbital Scanned<br/>Screen-Res Procedural Planet Thumbnail in Tree View + Atmospheric Telemetry"]
    PROX -->|"Orbital Scan (ScanManager)"| ORB
    
    ORB -->|"Surface Scan (ScanManager)"| SURF["Surface Scanned<br/>Full Rotatable 3D Planetary Surface View + Surface POIs & Biomes"]
    
    K["Known System (eEXPLORED_AT_START)"] -->|"Pre-Unlocked"| SURF
```

### Core Discovery Rules
1. **Known Systems (`eEXPLORED_AT_START`)**: Start with full Orrery, flight orbital lines, generated procedural Tree View planet images, and the rotatable Planetary Surface View unlocked immediately.
2. **Unknown Systems (`eUNEXPLORED`)**: Start with zero system telemetry—no Orrery tracks, no Tree View bodies, and no orbital trajectory lines in Flight View (except the arrival primary star's immediate grav-strain discovery upon jump-in).
3. **System Scan (Discovery Scanner)**: Unlocks the Orrery view, orbital trajectory lines in Flight View, and places all system bodies into the Tree View as **gridded orbs** (unknown surface/composition).
4. **Proximity Discovery (Grav-Strain Range — Supercruise or Sub-Light)**: Whenever the player is close enough to a body that it produces discoverable gravitational strain (whether in Supercruise or normal sub-light flight), that body (and its parent chain back to the local root) is automatically added to the Orrery, Flight View orbital lines, and Tree View as a **gridded orb**—even without a system scan. Upon jumping into an unexplored system, the primary star is immediately discovered via its gravity well, but still requires an **Orbital Scan** to unlock its details and procedural Tree View image.
5. **Orbital Scan**: Replaces the gridded orb in the Tree View with a crisp, screen-resolution procedural render of the planet/star/moon and unlocks orbital composition telemetry.
6. **Surface Scan**: Unlocks the full rotatable 3D Planetary Surface View (opened from Orrery/Tree View), reveals planetary POIs/landmarks (Milestone 3), and exposes biome/biosphere landing targets (Milestone 4).

---

## 2. Milestone 1: Progressive Discovery, Orrery/Flight Gating & Procedural Tree View

### 2.1 Per-Body Discovery Bitmask (`BodyDiscoveryFlags`)
* Extend `SystemBody` / `StarSystem` with a persistent `uint8_t m_discoveryFlags` bitmask (keyed by `SystemPath` in sector/save JSON):
  * `DISC_PROXIMITY = 1 << 0` — discovered by flying into its Supercruise gravity well (or `< 10 R_p` sub-light).
  * `DISC_SYSTEM_SCAN = 1 << 1` — revealed by a Discovery Scanner pulse.
  * `DISC_ORBITAL_SCANNED = 1 << 2` — `ScanManager` orbital scan completed.
  * `DISC_SURFACE_SCANNED = 1 << 3` — `ScanManager` surface scan completed.
* **Query Helpers**:
  * `IsBodyDiscovered()`: returns `true` if `system->GetExplored() == eEXPLORED_AT_START` or `(flags & (DISC_PROXIMITY | DISC_SYSTEM_SCAN)) != 0`.
  * `HasOrbitalVisual()`: returns `true` if `system->GetExplored() == eEXPLORED_AT_START` or `(flags & DISC_ORBITAL_SCANNED) != 0`.
  * `HasSurfaceGlobe()`: returns `true` if `system->GetExplored() == eEXPLORED_AT_START` or `(flags & DISC_SURFACE_SCANNED) != 0`.
* **Lua Synchronization**: `Cartography.RecordBodyScan(body, isOrbital)` and `Cartography.StartDiscoveryScan()` synchronize C++ flags immediately on scan completion and restore them cleanly on save load.

### 2.2 Gravity-Strain Proximity Discovery (`SupercruiseController.cpp` / `Player.cpp`)
* Extract the per-body gravity-well strain evaluation in `SupercruiseController.cpp` (around lines 2398–2495) into a shared helper (`ComputeBodyGravityStrain`) that runs **regardless of flight state** (both Supercruise and normal sub-light flight).
* Whenever the player's ship is within discoverable grav-strain range (`strain >= PROXIMITY_DISCOVERY_STRAIN_THRESHOLD`, e.g., `0.02`) for a body not yet marked `IsBodyDiscovered()`:
  * Set `DISC_PROXIMITY` on the body and recursively ensure its ancestor chain (`TYPE_GRAVPOINT` / host star) is marked visible so the Orrery and Tree View hierarchy remain structurally connected.
  * Emit `LuaEvent::Queue("onBodyProximityDiscovered", body)` to trigger a subtle cockpit sensor chime and Comms log notice (e.g., *"Gravitational anomaly resolved: [Body Name] added to local cartography"*).
  * Mark `SystemView` tracks/layout dirty so opening `F6`/`F7` immediately reflects the newly detected body.
* **Arrival Primary Star Behavior**: Jumping into an unexplored system places the ship inside the primary star's gravity well, so the arrival star is **automatically discovered upon arrival** and appears as a **gridded orb** in Tree View (still requiring an **Orbital Scan** to unlock its details and procedural thumbnail). All other planets and moons remain hidden until approached or revealed by a System Discovery Scan.

### 2.3 Flight View Orbital Lines Gating (`WorldView.cpp`)
* In `WorldView::DrawSupercruiseOverlays()` (around lines 1660–1694):
  * Gate orbital trajectory line emission (`drawOrbitInParentFrame`) on `IsBodyDiscovered(sb)` (always shown in `eEXPLORED_AT_START` systems, hidden in unexplored systems until discovered via System Scan or Grav-Strain Proximity).
  * **Safety Note**: Close-range spherical **exclusion zone** warning silhouettes (lines 1697–1720) remain active whenever a body is physically close enough to pose a dropout hazard, acting as an emergency proximity sensor even before formal charting.

### 2.4 Orrery & Tree View Discovery Gating (`SystemView.cpp`)
* Remove the blanket `if (m_system->GetUnexplored()) return;` early-outs in `SystemMapViewport::DrawAtlasView()` and `AddBodyTrack()`.
* Instead, filter `AddBodyTrack()` and `LayoutSystemBody()` per body using `IsBodyDiscovered(body)`:
  * If zero bodies in the viewed system are discovered, render a clean diegetic `"NO TELEMETRY — PERFORM SYSTEM SCAN OR APPROACH GRAVITY WELL"` state in both Orrery and Tree views.
  * If one or more bodies were discovered via proximity without a full system scan, render only those discovered bodies (and their parent orbital anchors) in both the Orrery and Tree View.

### 2.5 Procedural Planet Thumbnails Replacing Static `bodyicons`
* **Remove Static PNGs**: Eliminate `TextureBuilder::Model(layout.body->GetIcon()).GetOrCreateTexture(m_renderer, "bodyicons")` in `SystemMapViewport::RenderAtlasBody()`.
* **Shared `PlanetGlobeRenderer`**: Refactor the standalone/remote `Planet` and `Star` rendering pipeline out of `src/ObjectViewerView.cpp` into a reusable `PlanetGlobeRenderer` utility (`src/planet/PlanetGlobeRenderer.h/.cpp`) capable of rendering any `SystemBody` (live or remote) into a target viewport or offscreen `Graphics::RenderTarget`.
* **`AtlasThumbnailCache`**:
  * Renders each body with `HasOrbitalVisual() == true` into a crisp screen-resolution offscreen `RenderTarget` (`256x256` RGBA8 + depth, transparent background).
  * Uses a consistent studio 3/4 solar illumination angle so continents, oceans, clouds, volcanic lava, gas giant bands, and tilted ring systems are immediately readable without harsh pitch-black silhouettes.
  * **Amortized Generation & LRU**: Generates at most `1–2` thumbnails per frame using a low-to-medium `GeoSphere` LOD depth (completing in milliseconds with zero frame hitch) and caches results in an LRU cache (`64–96` slots keyed by `SystemPath`).

### 2.6 Gridded Orb Placeholder & Uniform Tree View Scaling
* **Gridded Orb Placeholder**:
  * When `IsBodyDiscovered(body)` is `true` and `HasOrbitalVisual(body)` is `false` (i.e., discovered by System Scan or Grav-Strain Proximity, but not yet Orbitally Scanned), `RenderAtlasBody()` renders a procedural **3D holographic gridded orb** (latitude/longitude meridian wireframe + subtle Fresnel rim tint in `systemAtlasLine` cyan/amber).
  * In `data/pigui/modules/system-view-ui.lua`, mask detailed planetary composition/atmosphere/biosphere readouts for bodies lacking an Orbital Scan (`"ORBITAL SCAN REQUIRED FOR TELEMETRY"`).
* **Logarithmic Scaling in Tree View**:
  * `get_body_radius(SystemBody *b)` in `SystemView.cpp` uses logarithmic scaling (`Clamp(0.45 + (log10(rKm) - 2.0) * 0.36, 0.45, 2.35)`) so stars, gas giants, terrestrial worlds, and moons maintain clear relative scale without tiny moons vanishing.
  * `AtlasViewPlanetGap(float)` scales proportionally (`std::max(planetRadius * 0.75f, 1.35f)`) for clean hierarchy spacing.

---

## 3. Milestone 2: Rotatable Planetary Surface View (Launched from Orrery / Tree View)

A dedicated full-screen **Planetary Surface View** launched directly for a selected body from the Orrery or Tree View, allowing players to inspect any charted planet or moon as a rotatable 3D globe before descending to land.

### 3.1 Navigation & UI Integration
* **No Top-Bar Function Button**: Does not add a standalone `F8` button to `fx-window.lua`; instead, it opens directly for the currently selected body via an **"Inspect Surface"** button on the Orrery/Tree View body detail panel (or double-clicking a body in Tree View).
* Includes a clean **Back / `ESC`** button that returns directly to the Orrery or Tree View from which it was opened.
* Built on the shared `PlanetGlobeRenderer` with full `GeoSphere` terrain, atmosphere Rayleigh/Mie scattering, dual cloud layers, ocean specular/waves, volcanic magma, and ring shadows.

### 3.2 Interactive Globe Controls & Telemetry (`planet-surface-ui.lua`)
* **Free 3D Orbit & Zoom**: Smooth mouse drag rotation around the body and scroll zoom from full-disk view (`3.5 R_p`) down to regional orbital inspection (`1.05 R_p`) with dynamic `GeoSphere` LOD refinement.
* **Illumination Mode Toggle**:
  * *Live System Sun*: Shows the real-time day/night terminator for the body's current orbital phase.
  * *Survey Light*: Front-lit / rotatable inspection light for examining terrain on the night side.
* **Cartography Overlay**:
  * Toggleable latitude/longitude graticule lines.
  * Cursor raycast readout onto the sphere/terrain: live `LAT`, `LON`, elevation (m), terrain slope, biome classification, and local temperature/pressure.
  * Clickable surface starport pins, custom coordinate bookmarks, and a **"Set Surface Nav Target"** button that locks the ship's HUD compass/Autopilot onto those coordinates.

### 3.3 Scan Gating
* **Full Render**: Shown when `HasSurfaceGlobe()` is `true` (`SURFACE_SCANNED` or Known System `eEXPLORED_AT_START`).
* **Unscanned State**: When `HasSurfaceGlobe()` is `false`, renders a rotatable holographic gridded/wireframe sphere with `"SURFACE SCAN REQUIRED"` (displaying basic orbital stats if `ORBITAL_SCANNED`, or `"NO ORBITAL TELEMETRY"` if only proximity/system-scanned).

---

## 4. Milestone 3: Surface Features, Landmarks & Planetary POIs

Once a planet is **Surface Scanned** (or in a Known System), deterministic procedural **Surface Points of Interest (POIs)** are generated and pinned on the Milestone 2 Surface View globe and the Flight HUD compass.

### 4.1 Deterministic Generation & Persistence (`SurfaceFeatureGenerator`)
* Seeded deterministically from `SystemBody::GetSeed()` + `SystemPath`, generating `0–12` POIs per landable body based on volcanicity, icyness, atmosphere, life, and proximity to inhabited bubbles.
* Each POI's `(lat, lon)` is snapped to exact `GeoSphere` terrain height and filtered for physically appropriate slope/elevation (e.g., craters on plains, geysers in volcanic/cryo basins, vistas on ridges).
* Only lightweight delta flags (`discovered`, `scanned`, `salvaged`) are stored in save JSON.

### 4.2 Brainstormed Surface POI & Feature Taxonomy
1. **Geological & Geothermal Formations**:
   * *Active Cryo-Geysers & Ice Plumes*: Periodic particle jets on icy moons/dwarf planets, visible from low orbit and producing minor vertical updrafts.
   * *Volcanic Fumaroles, Sulfur Vents & Magma Calderas*: Glowing fissures with localized heat/weather haze on high-volcanicity worlds.
   * *Impact Crater Central Peaks & Shatter-Cone Monoliths*: High-grade mineral veins yielding **Plan C** raw materials when sampled.
   * *Columnar Basalt Cliffs, Evaporite Salt Flats & Crystal Terraces*: Distinct geological formations on desert and terrestrial worlds.
   * *Tectonic Mega-Rifts & Glacial Crevasses*: Deep canyon landmarks with dramatic terrain relief.
2. **Wrecks, Salvage & Frontier Remnants**:
   * *Crashed Starships*: Procedural impact scar/trench, tilted hull, flickering distress beacon, scannable flight recorder (lore/bounty/mission hooks), and scoopable **Plan C** materials or cargo canisters.
   * *Orbital Re-Entry Debris Trails*: Scattered hull plating and heat-shield fragments along a ballistic ground track.
   * *Abandoned Frontier Outposts, Mining Rigs & Derelict Relay Towers*: Collapsed habitats and communication masts with datalink logs tying into **Plan K** (expansion history) and **Plan N** (regional news/politics).
   * *Hidden Smuggler / Pirate Stash Caches*: Low-signature ground containers on uninhabited moons (**Plan I** synergy).
3. **Scientific Anomalies & Deep-Space Mysteries**:
   * *Localized Magnetic / Gravitational Anomalies*: Subtle HUD sensor distortion and top-tier Universal Cartographics scan payouts.
   * *Fossilized Microbial / Stromatolite Beds*: Ancient biological traces on arid or cooling worlds (narrative bridge to Milestone 4).
   * *Subterranean Sinkholes & Lava-Tube Skylights*: Deep circular pits with distinct thermal signatures.
   * *Outer-Sector Non-Human Debris (`> 250 ly`)*: Dormant crystalline shards or bio-chitin husks tying directly into **Plan G (M4)** Alien Civilizations.
4. **Sightseeing & Extreme Geography**:
   * *Highest Planetary Summit & Deepest Trench/Basin*: Automatically identified extreme elevation landmarks.
   * *Astronomical Vista Ridges*: Coordinates chosen for dramatic views of planetary rings arching overhead, binary-star eclipses, or polar aurora overlooks—integrating directly with **Plan G** VIP Sightseeing contracts.

### 4.3 Close-Range Interaction Loop
* Flying within `< 5 km` (or landing / deploying a **Plan B** SRV) resolves the POI on the HUD, awards first-discovery Cartography bonuses, allows short-range composition scanning, and enables scooping/salvaging **Plan C** materials.

### 4.4 Phased Rollout Order
1. **Pass 1 (Simplest Procedural Features First)**: Geological formations, cryo-geysers/volcanic vents (procedural meshes + particles), crashed Pioneer-hull starship wrecks (reusing existing ship hull assets + impact decal/trench), and auto-detected extreme-geography summit/trench vistas.
2. **Pass 2 (Bespoke Generated Objects & Structures)**: Abandoned frontier mining rigs, derelict relay towers, smuggler caches, crater monoliths, and outer-sector non-human debris.

---

## 5. Milestone 4: Realistic Surfaces, Hydrology, Flora & Grounded Alien Fauna

Milestone 4 evolves planetary surfaces from barren rock/heightmaps into rich, ecologically coherent worlds—explicitly designed so procedural life feels **grounded in speculative exobiology** rather than cartoonish or random.

### 5.1 Phase 4A — Realistic Detailed Surfaces & Hydrology (`BiomeClassifier`, `HydrologySystem`)
* **Deterministic Biome Classification**: Classify every surface coordinate using elevation, terrain slope, latitude/insolation, liquid coverage, atmospheric pressure, chemistry, volcanicity, and life index (e.g., *Alpine Tundra*, *Temperate Broadleaf Basin*, *Arid Canyonlands*, *Basalt Magma Field*, *Cryo-Glacial Shelf*, *Coastal Mangrove/Marsh*).
* **Rivers & Waterfalls (`HydrologySystem`)**:
  * Trace deterministic downhill flow paths from high-elevation snowmelt/spring basins to sea level on liquid-bearing worlds.
  * Where a river crosses a steep terrain slope threshold, generate **Waterfalls**: cascading water/foam ribbons, plunge-pool mist/spray particles, wet rock specular darkening, and localized rushing-water audio attenuation.
* **Micro-Detail & Shoreline Polish**: Cliff strata banding, shoreline wet-sand/surf foam zones, and biome-matched `SurfaceScatter` rocks, scree, and fallen logs.

### 5.2 Phase 4B — Procedural Flora & Dense Forests (`SurfaceFlora`)
* Built directly on `SurfaceScatter`'s hardware-instancing + LRU cell-cache architecture (`MAX_VISIBLE` instanced batches per cell) with **3 Distance LOD Tiers**:
  1. *Near (`< 400 m`)*: 3D procedural branching trunks, fronds, and undergrowth with `WeatherSystem` wind sway.
  2. *Mid (`400 m – 3 km`)*: Simplified 3D canopy clusters with instanced shadow hulls.
  3. *Far (`> 3 km` to orbit)*: Octahedral billboard impostors blending smoothly into biome canopy tinting on the `GeoSphere` terrain shader.
* **Astrophysical Adaptation**:
  * *Star Spectrum Pigmentation*: Chlorophyll greens under G/K stars; deep burgundy, violet, or near-black broadband pigments under dim M-dwarf suns; pale silver-blue under hot F-class stars.
  * *Gravity & Wind Shaping*: Squat, wide-buttressed trunks and low mat-flora on high-G or high-wind worlds; tall, slender canopies on low-G worlds.
  * *Bioluminescent Groves*: Subtle nocturnal glow in twilight/cave-mouth biomes on high-life worlds.

### 5.3 Phase 4C — Grounded Procedural Alien Fauna (`ExobiologyFauna`)
To avoid the "goofy random part-mashup" pitfall, procedural fauna is driven by **cladistic evolutionary grammar + physical biome constraints**:

1. **Coherent Evolutionary Clades (Bauplans)**:
   * Instead of mixing arbitrary limbs onto generic torsos, each species belongs to a physically coherent clade with dedicated skeletal proportions and kinematics:
     * *Hexapod Striders* (stable 6-limbed browsers/runners)
     * *Quadruped Megafauna* (heavy columnar-limbed grazers/predators)
     * *Bipedal Cursors / Stalkers* (counterbalanced tails, digitigrade legs)
     * *Armored High-G Crawlers* (low-slung, segmented carapace)
     * *Atmospheric Gliders / Sky-Mantas* (membrane wings scaled to air density)
     * *Amphibious / Aquatic Swimmers* (hydrodynamic bodies near coastlines/rivers)
2. **Physics-Constrained Morphology**:
   * **Gravity (`g`)**: Governs limb cross-sectional thickness, maximum body height, and bone/carapace posture.
   * **Atmosphere Density**: Governs wing-loading area for flyers and respiratory spiracle/gill structures.
   * **Trophic Niche**: Herbivores get wide-set lateral eyes and grinding jaws/beaks; predators get forward binocular eyes and raptorial/grasping appendages.
3. **Organic Synthesis & Natural Camouflage**:
   * Articulated spline-lofted/SDF unified body meshes (no floating or clipped joints) with terrain-conforming procedural IK foot placement.
   * PBR hide, scale, feather-filament, or chitin shaders using **biome-matched camouflage palettes** (countershading, dappled forest patterns, arid earth tones—zero neon toy colors).
4. **Local-Bubble Ecology & Ship Interaction**:
   * Active simulation within a `~2–4 km` bubble around the player (`5–12` species per life-bearing world): herds grazing, drinking at rivers/waterfalls, pack stalking, seeking shelter during `WeatherSystem` storms, and reacting/fleeing from descending starships and thruster wash.
5. **Exobiology Gameplay Loop**:
   * Scan fauna from low-hover ship sensors or **Plan B** SRVs to unlock procedural binomial taxonomy, behavioral notes, an **Exobiology Field Guide** codex UI, and high-value Universal Cartographics research payouts.

---

## 6. Sequenced Implementation Milestones & Verification Criteria

### Milestone 1: Progressive Discovery & Procedural Tree View
* [x] Add `BodyDiscoveryFlags` bitmask + save persistence in `StarSystem` / `SystemBody` and sync with `Cartography.lua`.
* [x] Implement flight-state-independent gravity-strain proximity discovery (`SupercruiseController.cpp` / `Player.cpp`) + `onBodyProximityDiscovered` Lua event (auto-discovering the arrival primary star + non-star children on jump-in).
* [x] Gate `WorldView::DrawSupercruiseOverlays()` orbital lines, Flight View HUD markers (`LuaPiGui.cpp`), and `SystemView.cpp` Orrery/Atlas visibility per body.
* [x] Implement live seamless 3D planetary rendering (`PlanetGlobeRenderer::RenderAtlasBodyLive3D`) with isolated multi-star front-lit illumination (replacing static `bodyicons` PNGs).
* [x] Implement procedural 3D gridded orb placeholder for bodies without an Orbital Scan and logarithmic scaling in `get_body_radius()` / `LayoutSystemBody()`.
* **Verification**: Jump into an unexplored system—confirm only the arrival primary star is discovered (appearing as a gridded orb in Tree View and requiring an Orbital Scan for details/image) while planets/moons remain hidden; fly into a planet's grav-strain range (in Supercruise or sub-light) and confirm it appears as a gridded orb in Tree View and its orbit appears in Orrery/Flight; fire Discovery Scanner to reveal all bodies as gridded orbs; complete an Orbital Scan to replace a gridded orb with a procedural planet render; verify Known Systems start fully populated with uniformly scaled procedural thumbnails.

### Milestone 2: Rotatable Planetary Surface View
* [x] Implement dedicated `PlanetSurfaceView` launched from a selected body in Orrery or Tree View ("SURFACE MAP" / "Inspect Surface" / Tree View double-click, with Back/`ESC` return).
* [x] Implement free 3D globe rotation/zoom, Live Sun vs Survey Light toggle, lat/lon graticule, cursor terrain raycast readout, starport & bookmark pins, and "Set Surface Nav Target" (`CrossSystemNav`).
* [x] Gate full surface render on `HasSurfaceGlobe()` (showing rotatable holographic gridded globe + `"SURFACE SCAN REQUIRED"` otherwise).
* **Verification**: Inspect a Known System planet from Orrery/Tree View and verify full 3D rotation, zoom, lat/lon cursor readout, and Back/`ESC` return; inspect an unexplored planet before and after a Surface Scan to verify the gated transition from gridded orb to full surface globe.

### Milestone 3: Surface Features & Planetary POIs
* [ ] Implement `SurfaceFeatureGenerator` and `SurfacePOIRenderer` with deterministic terrain-snapped POIs across Geological, Wreck/Salvage, Anomaly, and Sightseeing categories (starting with Pass 1 procedural geysers/vents, crashed Pioneer wrecks, and extreme-geography vistas).
* [ ] Render clickable POI pins on the Planetary Surface View and compass beacons in Flight View; integrate close-range scanning and Plan C material salvage.
* **Verification**: Surface-scan a volcanic moon and a terrestrial world; confirm POIs pin accurately on the Surface View globe, target them in Flight View, fly down to the exact coordinates, and verify terrain alignment + scan/salvage completion.

### Milestone 4: Realistic Surfaces, Hydrology, Flora & Alien Fauna
* [ ] **4A**: Implement `BiomeClassifier`, downhill river/waterfall generation (`HydrologySystem`), and shoreline/cliff micro-detail.
* [ ] **4B**: Implement 3-LOD instanced `SurfaceFlora` forests with wind sway and star-spectrum pigmentation.
* [ ] **4C**: Implement cladistic `ExobiologyFauna` generator, IK locomotion, local-bubble ecology, and Exobiology Field Guide codex.
* **Verification**: Land near a waterfall and forest on a life-bearing world; confirm smooth LOD transition from orbit to treetop, realistic river/waterfall cascade + audio, and grounded alien herds reacting to weather and ship approach.

---

## 7. Confirmed Design Decisions

1. **Arrival Star & Flight-State-Independent Grav-Strain Discovery**: Upon jumping into an unexplored system, the primary star is automatically discovered via its gravity well (appearing as a gridded orb in Tree View and still requiring an Orbital Scan for details/image). Grav-strain proximity discovery works identically in both Supercruise and sub-light flight; a System Discovery Scan reveals all system bodies as gridded orbs.
2. **Planetary Surface View Navigation**: Opened directly from a selected body in Orrery or Tree View (via "Inspect Surface" or double-click) with a Back/`ESC` return, rather than adding a standalone top-bar function-key button.
3. **Milestone 3 Phasing**: Start with the simplest procedural features first (geological vents/geysers, crashed Pioneer-hull wrecks, extreme-geography vistas), followed by bespoke generated structures/objects.
