# Technical Implementation Plan: Progressive Planetary Discovery, Surface Mapping, POIs & Living Biospheres

**Document Version**: 1.3  
**Status**: In Progress (Milestone 1 & Milestone 2 Implemented; Milestone 3A/3B Planned)  
**Priority Tier**: Plan O (Code-First M1–M3 & M4A/B/C)  
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](./01_EXPANSE_LONG_TERM_ROADMAP.md)  
**Complements**: **Plan G** (Universal Cartographics, Discovery Scanner, `ScanManager`, VIP sightseeing & outer-sector aliens), **Plan E** (`GeoSphere`, `SurfaceScatter`, `WeatherSystem`, PBR/oceans/volcanoes), **Plan C** (engineering material salvage), **Plan B** (future SRV ground exploration), and **Plan K/I** (frontier outposts & smuggling caches)  

**Target Files**:
* `src/galaxy/StarSystem.h`, `src/galaxy/StarSystem.cpp`, `src/galaxy/SystemBody.h`, `src/galaxy/SectorGenerator.h` *(per-body discovery/scan bitmask persistence & save serialization)*
* `src/ship/SupercruiseController.cpp`, `src/Player.cpp` *(shared gravity-strain proximity body discovery evaluated regardless of flight state)*
* `src/WorldView.cpp` *(`WorldView::DrawSupercruiseOverlays()` gating orbital trajectory lines on discovery state)*
* `src/SystemView.h`, `src/SystemView.cpp` *(Orrery/Atlas discovery gating, uniform Atlas body scaling in `get_body_radius` / `LayoutSystemBody`, procedural gridded orb placeholder, removal of static `bodyicons` textures in `RenderAtlasBody`, and Surface View integration)*
* `src/planet/PlanetGlobeRenderer.h`, `src/planet/PlanetGlobeRenderer.cpp` *(shared standalone planet/star renderer refactored from `ObjectViewerView.cpp` for both offscreen Atlas thumbnails and the interactive rotatable Planetary Surface View)*
* `src/planet/AtlasThumbnailCache.h`, `src/planet/AtlasThumbnailCache.cpp` *(amortized offscreen `RenderTarget` thumbnail generator & LRU cache)*
* `src/perlin.h`, `src/perlin.cpp` *(analytical 3D simplex derivatives `noise_with_deriv` for Jordan/Swiss erosion FBM)*
* `src/terrain/PlanetaryGeology.h`, `src/terrain/PlanetaryGeology.cpp`, `src/terrain/TerrainGeological.cpp` *(NEW — M3A lazy thread-safe cubed-sphere macro-geology, tectonic plates, Priority-Flood + Stream-Power erosion, `GeologicalFeatureCatalog`, stratigraphic LUT & unified `TerrainHeightGeological` / `TerrainColorGeological`)*
* `src/GeoPatchContext.h`, `src/GeoPatchContext.cpp`, `src/GeoPatchJobs.h`, `src/GeoPatchJobs.cpp`, `src/GeoPatch.h`, `src/GeoPatch.cpp`, `src/GeoSphere.h`, `src/GeoSphere.cpp`, `data/shaders/opengl/geosphere_terrain.*`, `data/shaders/opengl/rayleigh_geosphere_terrain.*` *(M3A VBO provenance channels, `strataLutTex` tilted bedding & geological weathering shaders)*
* `src/planet/SurfaceScatter.h`, `src/planet/SurfaceScatter.cpp` *(M3A Tier-0 procedural 3D Mega-Outcrop meshes — Vasquez hogback slabs, Antelope slot ribs, basalt pillars, crater monoliths — with rotating-frame `GeomTree` ship collision)*
* `src/planet/SurfaceFeatureGenerator.h`, `src/planet/SurfaceFeatureGenerator.cpp`, `src/planet/SurfacePOIRenderer.h`, `src/planet/SurfacePOIRenderer.cpp` *(NEW — M3B deterministic surface features, landmarks, plumes, mineral deposits, wrecks & POIs)*
* `src/planet/BiomeClassifier.h`, `src/planet/BiomeClassifier.cpp`, `src/planet/HydrologySystem.h`, `src/planet/HydrologySystem.cpp`, `src/planet/SurfaceFlora.h`, `src/planet/SurfaceFlora.cpp`, `src/planet/ExobiologyFauna.h`, `src/planet/ExobiologyFauna.cpp` *(NEW — M4 realistic surfaces, rivers/waterfalls, procedural instanced forests/flora & cladistic procedural alien fauna)*
* `data/modules/Cartography/Cartography.lua`, `data/modules/Scout/ScanManager.lua`, `data/modules/Sightseeing/Sightseeing.lua` *(syncing `ORBITAL_SCANNED` & `SURFACE_SCANNED` flags, proximity discovery comms, POI & Exobiology payouts, round-trip Passenger Cabin BBS Sightseeing Charters)*
* `data/pigui/modules/system-view-ui.lua`, `data/pigui/modules/planet-surface-ui.lua` *(Planetary Surface View launched from Orrery/Tree View with Back/ESC return, lat/lon telemetry, two-tier POI pin targeting, Exobiology Codex)*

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

## 4. Milestone 3: Geological Realism, Surface Features, Landmarks & Planetary POIs

Milestone 3 is split into **Phase 3A (Unified Procedural Geology, Erosion, Stratigraphy & 3D Mega-Outcrops)** and **Phase 3B (Geology-Driven POIs, Two-Tier Visual Prospecting, Active Plumes, Surface Mineral Mining & BBS Sightseeing Charters)**.

### 4.1 Phase 3A — Unified Procedural Geology, Erosion & 3D Mega-Outcrops (`PlanetaryGeology`, `TerrainGeological`)
* **Unified Physics-Driven Pipeline**: Replace all ~20 legacy procedural landable `TerrainHeight*` / `TerrainColor*` combinations in `Terrain::InstanceTerrain()` with `TerrainHeightGeological` + `TerrainColorGeological`, keeping Sol/custom NASA `.hmap` bodies, gas giants, and stars intact.
* **Lazy Thread-Safe Cubed-Sphere Macro-Simulation (`PlanetaryGeology`)**:
  * Constructed with zero jump-in cost and lazily initialized (`std::call_once`, ~2–4 ms) on first terrain evaluation using `N = 64` + `PAD = 10` overlapping cubed-sphere faces (`C2` quintic partition-of-unity cross-edge blending — zero cube-edge seams).
  * **Spherical Voronoi Tectonic Plates (`12–24`)**: Convergent alpine uplift belts (New Zealand Southern Alps), divergent rift grabens, and transform/thrust foreland `hogbackMask` + tangent dip vectors (`dipEast`, `dipNorth`) tilting strata `30°–62°` (Vasquez Rocks / Red Rock Canyon).
  * **Deterministic Feature Catalog (`GeologicalFeatureCatalog`)**: Stamps `IMPACT_CRATER_MAJOR`, `IMPACT_CRATER_MINERAL`, `VOLCANIC_SHIELD_CALDERA`, `GEYSER_FUMAROLE_BASIN`, `HOGBACK_ESCARPMENT`, `ENTRENCHED_CANYON`, `SLOT_CANYON_GORGE`, `ALPINE_SUMMIT`, `ABYSSAL_TRENCH`, and `ASTRONOMICAL_VISTA`.
  * **Priority-Flood + D8 Stream-Power Erosion & Talus Relaxation**: Globally draining downhill river/canyon incision (Grand Canyon tiered benches, Antelope sinuous slot canyons) and slope-limited talus scree aprons.
* **Analytical Micro-Detail & Stratigraphic Shaders**:
  * `noise_with_deriv` Jordan/Swiss erosion FBM, asymmetric hogback cuestas, terraced canyons, volcanic cinder-cone pimples, and atmosphere-filtered cellular micro-craters.
  * Per-planet `256x4` mipmapped `strataLutTex` tilted by 3D tectonic dip (`vStrataCoordM`) + CPU vertex provenance channels (`vGeoProv`: `talusScree`, `impactEjecta`, `fluvialSilt`, `volcanicAlt`) with zero extra GPU 3D FBM loops.
* **Tier-0 3D Mega-Outcrops (`SurfaceScatter`)**:
  * Procedural overhanging 3D meshes (`MEGA_HOGBACK_SLAB`, `MEGA_SLOT_CANYON_RIB`, `MEGA_BASALT_PILLAR_CLUSTER`, `MEGA_CRATER_MONOLITH`) with quantized meter-scale `GeomTree` + `Geom` rotating-frame ship collision (`< 3.5 km` active bubble).

### 4.2 Phase 3B — Deterministic POI Generation, Unified Reveal, Search Areas & Persistence (`SurfaceFeatureGenerator`)
* Seeded deterministically from `PlanetaryGeology::GetFeatureCatalog()` + `SystemBody::GetSeed()` + `SystemPath`, generating `4–14` POIs per landable body snapped to exact `GeoSphere` terrain height.
* **Unified Surface Scan Reveal + Search Area Resolution**:
  * A Surface Scan immediately reveals **100% of POIs** on `PlanetSurfaceView` and the Flight HUD (including craters and triangulated distress signals from crashed ships).
  * **Macro Formations** (`HOGBACK_FORMATION`, `SLOT_CANYON`, `BASALT_PILLARS`, `VOLCANIC_CALDERA`, `CRATER_MONOLITH`) pin directly to their exact landmark coordinates (`searchRadiusM = 0`).
  * **Localized Sites** (`CRASHED_WRECK` distress signals, `DIAMOND_CRATER`, `PRECIOUS_METAL_CRATER`, `GEYSER_PLUME`, `FUMAROLE_VENT`) appear as a **Search Area** circle (`searchRadiusM`) around a deterministically offset center until the player flies within `< 3.5 km` of the site to pinpoint its exact coordinates (`scanned = true`) and claim the Universal Cartographics survey bonus.
* Only lightweight delta flags (`discovered`, `scanned`, `mission_known`) are stored in save JSON.

### 4.3 Surface POI & Feature Taxonomy
1. **Geological & Geothermal Formations**:
   * *Active Cryo-Geysers & Ice Plumes*: Periodic particle jets on icy moons/dwarf planets, visible from low orbit, producing physical thermal updrafts.
   * *Volcanic Fumaroles, Sulfur Vents & Magma Calderas*: Glowing fissures and caldera plumes with localized thermal updrafts on high-volcanicity worlds.
   * *Impact Crater Central Peaks, Icy Monoliths & Diamond/Precious-Metal Clusters*: Visual high-grade mineral crystal and metallic ore clusters in crater basins (pure POIs; physical extraction awaits **Plan B** SRV rovers).
   * *Hogback Escarpments (Vasquez Rocks / Red Rock), Columnar Basalt Cliffs & Slot Canyons (Antelope Canyon)*: Dramatic overhanging 3D rock formations and terraced canyon vistas.
   * *Tectonic Mega-Rifts & Glacial Crevasses*: Deep canyon landmarks with dramatic terrain relief.
2. **Wrecks & Frontier Remnants**:
   * *Crashed Starships*: Procedural impact scar/trench, tilted hull with rotating-frame `GeomTree` collision, flickering distress beacon, and visual emergency life pods beside the hull (pure POI; physical pod recovery awaits **Plan B** SRVs).
   * *Orbital Re-Entry Debris Trails*: Scattered hull plating and heat-shield fragments along a ballistic ground track.
   * *Abandoned Frontier Outposts, Mining Rigs & Derelict Relay Towers*: Collapsed habitats and communication masts with datalink logs tying into **Plan K** (expansion history) and **Plan N** (regional news/politics).
   * *Hidden Smuggler / Pirate Stash Caches*: Low-signature ground containers on uninhabited moons (**Plan I** synergy).
3. **Scientific Anomalies & Deep-Space Mysteries**:
   * *Localized Magnetic / Gravitational Anomalies*: Subtle HUD sensor distortion and top-tier Universal Cartographics scan payouts.
   * *Fossilized Microbial / Stromatolite Beds*: Ancient biological traces on arid or cooling worlds (narrative bridge to Milestone 4).
   * *Subterranean Sinkholes & Lava-Tube Skylights*: Deep circular pits with distinct thermal signatures.
   * *Outer-Sector Non-Human Debris (`> 250 ly`)*: Dormant crystalline shards or bio-chitin husks tying directly into **Plan G (M4)** Alien Civilizations.
4. **Sightseeing, Extreme Geography & BBS Charters (`Sightseeing.lua`)**:
   * *Highest Planetary Summit, Deepest Trench/Basin & Astronomical Vista Ridges*: Coordinates chosen for dramatic views of planetary rings arching overhead, binary-star eclipses, or canyon overlooks.
   * *Round-Trip Passenger Cabin BBS Sightseeing Charters*: Requires `Equipment.CabinType` berths; board **Tourist**, **Photojournalist**, or **Planetary Geologist** clients, fly to `1–3` real geological landmark POIs for a low-altitude scenic observation hold (`10s` within `2.5 km`), and return to origin starport (with bonus payouts for zero hull damage or tight proximity passes).

### 4.4 Close-Range Interaction Loop
* Flying within `< 3.5 km` of a Search Area POI (or `< 4.5 km` of a macro landmark) pinpoints the exact coordinates on `PlanetSurfaceView` and the Flight HUD, snaps any active surface nav target to the exact site, and logs Universal Cartographics survey bonuses. Physical surface pod/cache retrieval will integrate with **Plan B** SRV rovers.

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

### Milestone 3A: Unified Procedural Geology, Erosion, Stratigraphy & 3D Mega-Outcrops
* [x] Implement `noise_with_deriv` analytical 3D simplex derivatives (`src/perlin.h/.cpp`).
* [x] Implement lazy thread-safe `PlanetaryGeology` cubed-sphere macro-simulation (tectonic plates, multi-age craters, volcanic edifices, Priority-Flood + Stream-Power river/canyon erosion, talus relaxation, `GeologicalFeatureCatalog`, and `256x4` stratigraphic column LUT).
* [x] Implement `TerrainHeightGeological` + `TerrainColorGeological` and route all procedural landable bodies in `Terrain::InstanceTerrain()` through the unified geological pipeline (keeping Sol/custom `.hmap` bodies, gas giants, and stars intact).
* [x] Extend `GeoPatchContext` / `GeoPatchJobs` / `GeoPatch` / `GeoSphere` and both terrain shaders (`geosphere_terrain.*`, `rayleigh_geosphere_terrain.*`) with vertex provenance (`talusScree`, `impactEjecta`, `fluvialSilt`, `volcanicAlt`, `strataCoordM`) and `strataLutTex`.
* [x] Extend `SurfaceScatter` with Tier-0 overhanging 3D Mega-Outcrop meshes (tilted Vasquez hogback slabs, Antelope slot ribs, basalt pillars, crater monoliths) + rotating-frame `GeomTree` ship collision.
* **Verification**: Unit tests verify `noise_with_deriv`, cube-edge seam continuity (`< 8 m` step), shoreline C1 continuity (`< 0.60 m` 20m grid error), thread safety, physical differentiation, and CPU throughput; `pioneer`, `build-data`, and `unittest` build and pass cleanly.

### Milestone 3B: Surface Features, Plumes, Search Areas & BBS Sightseeing Charters
* [x] Implement `SurfaceFeatureGenerator` and `SurfacePOIRenderer` driven by `PlanetaryGeology::GetFeatureCatalog()` (geysers/fumaroles with thermal updrafts, diamond/precious-metal crater clusters, crashed Pioneer wrecks with visual emergency life pods, vistas/summits/trenches).
* [x] Implement Unified Surface Scan Reveal + Search Area Pinpointing (`< 3.5 km` search zone resolution for craters/vents/distress signals, `< 4.5 km` survey bonus for macro landmarks), Universal Cartographics POI payouts, and `Sightseeing.lua` round-trip Passenger Cabin BBS charters.
* **Verification**: Surface-scan a volcanic moon and a terrestrial world; confirm 100% of POIs appear on the Surface View globe (with Search Area rings on craters/vents/distress signals), pinpoint a Search Area `< 3.5 km`, and complete a multi-stop BBS Sightseeing charter.

### Milestone 4: Realistic Surfaces, Hydrology, Flora & Alien Fauna
* [ ] **4A**: Implement `BiomeClassifier`, downhill river/waterfall generation (`HydrologySystem`), and shoreline/cliff micro-detail.
* [ ] **4B**: Implement 3-LOD instanced `SurfaceFlora` forests with wind sway and star-spectrum pigmentation.
* [ ] **4C**: Implement cladistic `ExobiologyFauna` generator, IK locomotion, local-bubble ecology, and Exobiology Field Guide codex.
* **Verification**: Land near a waterfall and forest on a life-bearing world; confirm smooth LOD transition from orbit to treetop, realistic river/waterfall cascade + audio, and grounded alien herds reacting to weather and ship approach.

---

## 7. Confirmed Design Decisions

1. **Arrival Star & Flight-State-Independent Grav-Strain Discovery**: Upon jumping into an unexplored system, the primary star is automatically discovered via its gravity well (appearing as a gridded orb in Tree View and still requiring an Orbital Scan for details/image). Grav-strain proximity discovery works identically in both Supercruise and sub-light flight; a System Discovery Scan reveals all system bodies as gridded orbs.
2. **Planetary Surface View Navigation**: Opened directly from a selected body in Orrery or Tree View (via "Inspect Surface" or double-click) with a Back/`ESC` return, rather than adding a standalone top-bar function-key button.
3. **Milestone 3A/3B Geology, Outcrops, Mining & Sightseeing**:
   * *Unified Geology*: Replace legacy procedural landable `TerrainHeight*` / `TerrainColor*` generators with a lazy thread-safe cubed-sphere macro-simulation (`PlanetaryGeology`) + analytical derivative micro-detail (`TerrainGeological`), keeping Sol/custom NASA `.hmap` bodies, gas giants, and stars intact.
   * *Hybrid 3D Mega-Outcrops*: Combine heightfield cuestas/canyons with overhanging procedural 3D Mega-Outcrop meshes in `SurfaceScatter` (with quantized rotating-frame `GeomTree` ship collision).
   * *Stratigraphy & Provenance Shaders*: Use a per-planet `256x4` `strataLutTex` tilted by local tectonic dip + CPU vertex provenance channels (`talusScree`, `impactEjecta`, `fluvialSilt`, `volcanicAlt`) to minimize GPU fragment cost.
   * *Unified Surface Scan Reveal, Search Areas & Sightseeing*: Surface scans reveal 100% of POIs immediately; localized craters, vents, and distress signals appear as Search Areas until pinpointed within `< 3.5 km` for Cartography bonuses; surface features are pure POIs (awaiting **Plan B** SRVs for physical pod/cache collection); `Sightseeing.lua` provides `1–3` stop Passenger Cabin round-trip charters.
