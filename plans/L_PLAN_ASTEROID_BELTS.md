# Technical Implementation Plan: Procedural In-System Asteroid Belts

**Document Version**: 1.0  
**Status**: Queued (Code-First; Spun Out from Plan E Track 2)  
**Priority Tier**: Small Code-First Pillar (Reuses Plan 03 `RingField` & Plan C/A Mining)  
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](./01_EXPANSE_LONG_TERM_ROADMAP.md)  
**Target Files**:
* `src/galaxy/AsteroidBelt.h` *(NEW — `AsteroidBelt`, `BeltCluster` data structures)*
* `src/galaxy/StarSystem.h`, `src/galaxy/StarSystem.cpp`, `src/galaxy/StarSystemGenerator.cpp` *(seed-safe post-pass belt generation)*
* `src/planet/AsteroidBeltField.h`, `src/planet/AsteroidBeltField.cpp` *(NEW — volumetric 3D belt instanced field mirroring `RingField`)*
* `src/Space.h`, `src/Space.cpp`, `src/WorldView.cpp` *(active belt field lifecycle, rendering, ray-trace hooks)*
* `src/Beam.cpp`, `src/Projectile.cpp`, `src/ship/SupercruiseController.cpp` *(belt mining raycasts & Supercruise cluster safe disengage)*
* `src/SystemView.cpp`, `src/lua/LuaStarSystem.cpp`, `data/pigui/modules/system-view-ui.lua` *(belt annulus + navigable cluster markers)*
* `data/modules/Mining.lua`, `data/modules/PlayerFleet/PlayerFleet.lua` *(belt yields, Plan C materials, `AUTO_MINE` belt targeting)*
* `src/test/TestAsteroidBelts.cpp` *(NEW — seed-preservation & generation unit tests)*

---

## 1. Design Goal & Non-Negotiable Seed Constraint

Add localized, navigable, minable **in-system procedural asteroid belts**—inner rocky/metallic main belts between terrestrial and gas-giant orbits, outer icy Kuiper-style belts beyond the stellar frost line, and optional custom-system belts (such as Sol's Main Asteroid Belt)—**without altering existing `StarSystemGenerator` body counts, `SystemPath` indices, or planetary/station RNG seeds**.

### Strict Seed-Preservation Rule
* Store `std::vector<AsteroidBelt>` as a sidecar collection on `StarSystem` rather than inserting `SystemBody` nodes into `StarSystem::m_bodies`.
* Populate belts in a **post-pass at the very end of `StarSystemGenerator::Generate`** using an **isolated local `Random` instance** seeded from `system->GetSeed() ^ 0xA57E201Du` (never consuming the main generator RNG).
* Existing save games, `SystemPath` indices, station placements, and planet terrain seeds remain 100% deterministic and unchanged.

---

## 2. Data Model & Orbital Placement (`src/galaxy/AsteroidBelt.h`)

```cpp
struct BeltCluster {
    uint32_t id;
    std::string name;             // e.g., "Main Belt Cluster Alpha"
    double orbitalAngleRad;       // Mean anomaly along belt centerline
    double radiusAU;              // Cluster center radius (AU)
    double verticalOffsetKm;      // Local Z/Y offset within belt thickness
    RingReserveGrade reserveGrade;// Reuses src/galaxy/RingStyle.h
    uint32_t seed;
};

struct AsteroidBelt {
    uint32_t id;
    std::string name;
    SystemPath parentStarPath;
    double innerRadiusAU;
    double outerRadiusAU;
    double thicknessKm;           // Vertical scatter (500 - 5,000 km)
    double inclinationRad;
    RingComposition composition;  // Reuses src/galaxy/RingStyle.h
    RingReserveGrade reserveGrade;
    uint32_t seed;
    std::vector<BeltCluster> clusters; // 2-6 navigable prospecting/mining beacons
};
```

1. **Orbital Gap Detection**:
   * Scan primary star's direct planetary orbits (semi-major axis in AU) to identify clear gaps:
     * **Inner Main Belt**: Placed in the largest gap between the outermost terrestrial/barren planet and innermost gas giant (if Hill-sphere clearance is satisfied).
     * **Outer Kuiper/Debris Belt**: Placed beyond the frost line and outermost major planet on systems with sufficient metallicity/mass.
   * Skip belt generation if no gap satisfies minimum Hill-sphere clearance from neighboring planets.
2. **Cluster Beacons**:
   * Generate 2–6 deterministic `BeltCluster` points per belt at spaced orbital angles so players and NPCs have concrete navigable destinations without needing to blindly fly into empty space.

---

## 3. Volumetric Field & Mining (`AsteroidBeltField`)

Reuse the proven architecture of [`src/planet/RingField.h`](../src/planet/RingField.h) / `RingField.cpp`:
* **Instanced 3D Rock Field**:
  * Reuse the 8 bump-mapped procedural rock mesh variants (`data/textures/rock_normal.png`), GPU instancing, 4-tier spatial hash, and O(1) LRU cell cache.
  * Adapt cell sizes, spacing, and vertical scatter for belt scale: wider inter-asteroid spacing, larger boulder/planetesimal scales (`5 m – 120 m`), and full 3D vertical distribution (`±thicknessKm * 0.5`) instead of a thin planetary ring plane.
* **Collisions, Laser Mining & Audio**:
  * Hook `AsteroidBeltField::TraceRay()` into `Beam.cpp` and `Projectile.cpp` alongside `RingField::TraceRay()`.
  * Reuse `m_depletedYield` tracking and fragment ejection feeding `data/modules/Mining.lua` and Plan C's 18-material `MaterialsInventory`.
  * Trigger Plan E's `hull_ring_debris` ambient soundscape in `AmbientSounds.cpp` when flying inside an active belt volume.

---

## 4. Navigation, System Map & Supercruise

1. **System Map (`SystemView` & `system-view-ui.lua`)**:
   * Render faint translucent belt annuli (tinted by `RingComposition`) and clickable `BeltCluster` icons with reserve grade and composition tooltips.
2. **Supercruise Integration (`SupercruiseController.cpp`)**:
   * Allow targeting any `BeltCluster` for Supercruise navigation and safe-disengage drop-in (`< 1,000 km` bubble).
   * Apply gentle mass-lock drag inside belt volumes without lethal exclusion-zone emergency dropouts.
3. **Fleet Autonomy (`PlayerFleet.lua`)**:
   * Allow `AUTO_MINE` NPC captains to target local `BeltCluster` beacons when a system has asteroid belts and no closer ringed planet.

---

## 5. Implementation Milestones

### Milestone 1: Seed-Safe `AsteroidBelt` Data Model, Generator & Lua Bindings
* [ ] Add `src/galaxy/AsteroidBelt.h` and `std::vector<AsteroidBelt>` sidecar on `StarSystem`.
* [ ] Implement isolated-RNG post-pass belt/cluster generation in `StarSystemGenerator::Generate` plus Lua bindings in `LuaStarSystem.cpp`.
* [ ] Add `src/test/TestAsteroidBelts.cpp` asserting zero changes to existing `StarSystem::m_bodies` counts, types, names, and seeds.

### Milestone 2: `AsteroidBeltField` 3D Instanced Rendering, Collisions & Mining
* [ ] Implement `src/planet/AsteroidBeltField.*` mirroring `RingField` (4-tier spatial hash, LRU cache, bump-mapped rock variants, 3D vertical scatter).
* [ ] Wire active belt field lifecycle into `Space` / `WorldView`, ray-trace mining into `Beam.cpp` / `Projectile.cpp` / `Mining.lua`, Plan C material drops, and `hull_ring_debris` audio.

### Milestone 3: `SystemView` UI, Supercruise Drop-In & Fleet `AUTO_MINE`
* [ ] Render belt annuli and selectable `BeltCluster` markers in `SystemView.cpp` / `system-view-ui.lua`.
* [ ] Support `BeltCluster` Supercruise targeting, safe-disengage drop-in, gentle belt mass-lock drag, and `PlayerFleet.lua` `AUTO_MINE` belt routing.

---

## 6. Verification Criteria
1. **Seed-Preservation Regression**: `TestAsteroidBelts` verifies that Sol and sampled procedural systems produce identical `SystemBody` hierarchies, counts, and seeds before and after belt generation.
2. **In-Belt Performance & Visuals**: Dropping into a `BeltCluster` renders a smooth 3D asteroid field with bump-mapped boulders, stable FPS, and no z-fighting or pop-in artifacts.
3. **Mining & Supercruise**: Laser mining an asteroid in a belt ejects ore canisters and awards Plan C trace materials; Supercruise targeting and safe-disengage into a `BeltCluster` work cleanly.
4. **Build & Unit Tests**: `cmake --build build --target pioneer build-data unittest -j 8 && ./build/unittest` passes cleanly.
