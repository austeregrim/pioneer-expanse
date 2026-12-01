# Plan K: Living Galaxy Expansion, Cartography Prospecting & Station Construction

**Document Version**: 1.1  
**Status**: Completed (Phases K1–K5 Implemented)  
**Priority Tier**: Plan K (Signature Living-Galaxy Loop — bridges Plans A, C, G, J & H)  
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](../01_EXPANSE_LONG_TERM_ROADMAP.md)  

---

## 1. Strategic Objective

Make **Pioneer: Expanse** truly live up to its name by turning the galactic frontier into a self-sustaining, living geopolitical simulation. Background NPC explorers, freighters, builders, and fleets continuously survey, supply, and expand faction borders over time—while the player can **dramatically accelerate, profit from, or disrupt** every stage of expansion through exploration, hauling, escort combat, or privateering.

```mermaid
flowchart TD
    E["1. Exploration & Cartography (Player Scans + NPC Surveyors)"] --> P["2. Prospect Scoring (Earth-Like, Water, Rich Ores, Anomalies)"]
    P --> S["3. Nearest Station Staging Depot (Construction Manifest & Hauling)"]
    S -->|"NPC Trickle + Player / Fleet Hauls"| C["4. Builder Convoy Dispatch (Pirate & Rival Interdiction Window)"]
    C -->|"Escort Success or OOS Resolution"| B["5. New Station Built & System Claimed (Orbital / Surface / Outpost)"]
    B -->|"Minor Factions Push Parent Borders"| G["6. Geopolitics: Border Wars, Treaties & Independent Takeovers"]
    G --> P
```

---

## 2. Two-Tier Territorial Pressure, Border Wars & Independent Takeovers

1. **Minor Factions as the Expansion Front**:
   - Nested **Minor Factions** actively prospect and expand along their parent **Major Power's** perimeter.
   - When a Minor Faction establishes a new station or wins a border system, it pushes its parent Major Power's effective frontier outward—unless blocked by a standing **Major Power Non-Aggression Treaty** or **Armistice** (tracked in `MacroGalaxyEngine.lua`).
2. **Cross-Bloc Encroachment & Border Wars**:
   - In open unaligned space, expansion is uncontested except by **pirate syndicates** raiding supply lines.
   - When two rival blocs' Minor Factions encroach on the same frontier corridor, **Border Tension** rises (`borderTension` in `MacroGalaxyEngine.lua`). Once tension crosses threshold (or no treaty holds), a **Border War** erupts over rival border stations—spawning frontline combat/logistics contracts (`Plan J`) and shifting system ownership (`SetSystemFactionOverride`) when a station changes hands.
3. **Independent States: Peaceful Incorporation vs. Hostile Takeover**:
   - **Peaceful Incorporation**: A Major Power with strong regional trade/diplomatic pull can sign an incorporation charter with an **Independent State** outside its borders, converting it into a nested **Minor Faction** under that Major Power's umbrella.
   - **Hostile Takeover**: Alternatively, an expansionist faction can stage a blockade/assault to annex an Independent system outright—creating defense contracts for players backing the Independents or privateer/mercenary work for the aggressor.

---

## 3. Cartography-Driven Prospecting (`Cartography.lua` + Background Surveyors)

1. **System Prospect Valuation**:
   - Systems are scored by strategic value:
     - **Habitable / Colonial Value**: Earth-like worlds, terraforming candidates, and Water worlds.
     - **Industrial / Mining Value**: Metal-rich planets, ringed gas giants, and high-yield asteroid/ring belts.
     - **Scientific Value**: Neutron stars, black holes, exotic chemistries, or deep-space anomalies (targets for **Distant Science Outposts**).
2. **Dual-Track Discovery & Player Agency Boundary**:
   - **Player Cartography**: Players are **not** a faction and cannot directly pick or sponsor a faction's target systems (player-owned station building and expansion belong to **Plan H**). Instead, selling system scans in [`Cartography.lua`](../../data/modules/Cartography/Cartography.lua) (`SellSystem`) feeds high-scoring systems into the buying faction's **Expansion Prospect Queue**, granting the player a **Finder's Charter** bonus payout (and InterCast first-surveyor credit) if the faction later builds there.
   - **Background NPC Surveyors**: On simulation ticks in [`MacroGalaxyEngine.lua`](../../data/modules/MacroGalaxy/MacroGalaxyEngine.lua), factions periodically discover nearby unaligned prospects on their own so the galaxy never stalls without player input.

---

## 4. Construction Logistics, Staging Depots & Builder Convoys

1. **Nearest-Station Staging Depots**:
   - Once a faction commits to an expansion prospect, it designates its **nearest existing station** to the target system as a **Construction Staging Depot** and opens a tiered **Construction Manifest** (e.g., *Steel Alloys, Industrial Machinery, Fusion Reactors, Habitat Composites, Electronics*):
     - **Tier 1 — Frontier Science / Listening Outpost**: Light manifest, fast turnaround.
     - **Tier 2 — Mining / Extraction Outpost**: Medium manifest, prioritized near ore/ring-rich worlds.
     - **Tier 3 — Full Colonial Starport**: Heavy manifest, prioritized for Earth-like / Water worlds.
2. **NPC Baseline (~90 Days) + Rapid Player Acceleration**:
   - **Background NPC Logistics**: Autonomous faction freighters steadily advance staging progress at ~`1.1%` per game day (~90 in-game days for an unassisted project to complete naturally).
   - **Player & Fleet Acceleration**: Delivering manifest commodities directly to the Staging Depot, taking BBS **Construction Supply Haul** contracts, or assigning **Plan A (`PlayerFleet`)** autonomous traders to supply the depot accelerates completion dramatically and pays premium scarcity margins.
3. **Builder Convoy Dispatch & Combat Window**:
   - At 100% staging, a **Builder Convoy** launches from the Staging Depot toward the target system.
   - During transit and initial anchor deployment, pirates (in open space) or rival raiders (near contested borders) attempt to interdict and destroy the convoy.
   - Players can fly **Convoy Escort** contracts (live Supercruise / drop-in defense) or accept rival **Convoy Sabotage** contracts. If the player is elsewhere, `MacroGalaxyEngine` resolves transit deterministically via OOS security vs. local piracy risk.

---

## 5. Constructed Stations, Surface Outposts & Distant Science Outposts

1. **Persistent Constructed Station Registry (C++ + Save JSON)**:
   - Extend `FactionsDatabase` with a `ConstructedStationRecord` list (`systemPath`, `parentBodyIndex`, `stationType` orbital/surface, `modelName`, `stationName`, `ownerFaction`, `createdTime`) serialized cleanly in save JSON.
   - Hook [`PopulateStarSystemGenerator::PopulateAddStations`](../../src/galaxy/StarSystemGenerator.cpp) so newly claimed uninhabited systems receive an initial frontier population, `SetSystemFactionOverride(sysPath, ownerFaction)`, and persistent orbital or surface stations at runtime (persisting across system cache evictions and reloads).
2. **Compact Zero-G Orbital Outpost (`orbital_station_outpost.model`)**:
   - Assemble a dedicated small orbital outpost `.model` using existing modular meshes (`station_hub_B.dae` + `station_docking_B.dae` + `station_B_coll.dae`, omitting the 2 km centrifuge ring from [`orbital_station_2-2k.model`](../../data/models/stations/orbital_station/orbital_station_2-2k.model)) — delivering a plausible deep-space science/listening outpost with **zero new 3D art assets**.
3. **Body-Scaled Surface Outposts**:
   - Newly built surface bases automatically inherit `CityOnPlanet` body-size/population scaling (1–2 buildings on asteroid moons, compact frontier clusters on moons/small planets, growing over time as colony population rises).
4. **Distant Science & Frontier Outposts**:
   - Major Powers and scientific factions can fund isolated **Distant Science Outposts** (`~80–350 ly` beyond their borders, using `SetSystemFactionOverride` without stretching their core Voronoi sphere).
   - Outposts remain single-system outposts rather than sprawling into full colonies.
   - **Very Rare Takeover Scenario**: On rare occasion, an isolated deep-space outpost can suffer a mutiny, syndicate raid, or secession crisis and flip to **Independent** or **Pirate** control (generating an InterCast dispatch and optional recovery/reclamation contracts).

---

## 6. Player Mission Suite, Map Overlays & InterCast Integration

| Role | Gameplay Loop & Missions |
| :--- | :--- |
| **Explorer** | Sell high-value `Cartography` scans to trigger faction prospects; earn Finder's Charter royalties when construction finishes; chart Distant Science Outpost sites. |
| **Trader / Hauler** | Haul Construction Manifest goods to Staging Depots for premium profits; assign `PlayerFleet` ships (`Plan A`) to automate supply runs. |
| **Combat / Deputy** | Escort Builder Convoys through pirate/contested corridors; fight Border War defense/assault sorties (`Plan J`); protect Independent worlds. |
| **Privateer / Saboteur** | Raid rival Builder Convoys or supply lines to stall enemy expansion and lower their frontier momentum. |

* **Sector Map & Dossier**: Render subtle dashed **Expansion Corridors** (Staging Depot → Target Prospect) when zoomed into regional view, list **Active Expansion Projects & Staging %** in the Faction Dossier, and broadcast major milestones via **InterCast** news dispatches.

---

## 7. Phased Implementation & Verification Plan

1. **Phase K1 — C++ Station Registry & Outpost Model**:
   - Add `ConstructedStationRecord` to `FactionsDatabase` (Lua bindings + JSON save/load), create `orbital_station_outpost.model` & `.json`, hook `PopulateStarSystemGenerator::PopulateAddStations`, and add `TestDynamicFactions` unit tests.
2. **Phase K2 — Cartography Prospecting & Background Expansion Tick**:
   - Wire `Cartography.lua` `SellSystem` valuation into `MacroGalaxyEngine` prospect queues alongside background NPC surveyor/logistics simulation ticks.
3. **Phase K3 — Staging Depot Logistics, BBS Contracts & Convoy Escorts**:
   - Implement Staging Depot commodity demand/acceleration, BBS Haul / Escort / Sabotage missions, and `PlayerFleet` supply integration.
4. **Phase K4 — Two-Tier Border Growth, Distant Outposts & Independent Takeovers**:
   - Connect completed projects to Minor-drives-Major border radius growth, isolated Distant Science Outposts (`SetSystemFactionOverride`), and Independent peaceful/hostile takeover events.
5. **Phase K5 — Sector Map Expansion Overlays & InterCast Dispatches**:
   - Draw active Expansion Corridors on `SectorMap`, show project progress in the Faction Dossier, and emit InterCast milestone dispatches.

**Verification**:
- `cmake --build build --target pioneer build-data unittest -j 8`
- `./build/unittest` (`0` failures)
- `luac -p` on all modified/new Lua modules
- Save/load round-trip test verifying constructed stations and system faction overrides persist cleanly.

### Post-K5 Polish & Living-Galaxy Enhancements (`v2026.12.01.1-expanse`)
- **80/20 Two-Tier Faction Rebalance & Adaptive Major Power Expansion** (`UniverseOptions.lua`, `SectorMap.cpp`): Rebalanced faction placement so 80% of non-major factions nest inside Major Powers, added adaptive Major Power radius expansion (up to `195 ly`) when searching for Earth-like/habitable minor capitals, and improved nested Minor contour visibility.
- **`FRONTIER` News Category & Dynamic Living-Galaxy Wire** (`MacroGalaxyEngine.lua`, `InterCast.lua`, `06-interCastNews.lua`, `intercast-ticker.lua`): Added the emerald `FRONTIER` category, 50% staging milestone bulletins, 6 periodic living-galaxy events, live-state wire stories across active bubble systems, and context-aware system arrival dispatches.
