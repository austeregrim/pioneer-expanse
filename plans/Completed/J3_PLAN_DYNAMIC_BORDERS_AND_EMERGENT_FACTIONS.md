# Plan J3: Dynamic Borders, Territorial Conquest & Emergent Factions

**Document Version**: 1.1  
**Status**: Completed (Phases 1–4 Implemented)  
**Priority Tier**: Plan J Extension (Dynamic Geopolitics & Living Galaxy)  
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](../01_EXPANSE_LONG_TERM_ROADMAP.md)  
**Builds Upon**: [`J2_PLAN_LIVING_FRONTLINES_AND_COMMAND_ORDERS.md`](./J2_PLAN_LIVING_FRONTLINES_AND_COMMAND_ORDERS.md)

---

## 1. Problem Statement & Vision

In Plan J2, the galaxy gained faction-aware border detection, Direct Naval Command Orders, and Multi-System War-Score Theater Campaigns. However, star system allegiance and galactic borders remain static at the C++ engine level:

1. **Static Ownership Assignment**: `FactionsDatabase::GetNearestClaimant` (`src/galaxy/Factions.cpp`) assigns every system once from fixed faction `homeworld` coordinates and static `Faction::Radius()`.
2. **One-Shot Macro Map Borders**: `SectorMap::InitMacroGalaxy()` (`src/SectorMap.cpp`) computes 3D territorial bubbles and Voronoi boundary rings once during initialization and never updates them during a campaign.
3. **Permanent Status Quo**: Even when a Theater Campaign ends in decisive `VICTORY` or `DEFEAT`, or an `INSURGENCY` overwhelms local authorities, no system changes hands, no faction can be annexed or eliminated, and no breakaway states can form.

**Plan J3** turns Plan J2's war-score campaigns and civil emergencies into living galactic history: contested borders physically shift on the 3D Macro Map, annexed systems adopt their new ruler's jurisdiction and patrols, collapsing factions can fall, and civil wars can spawn **Independent** breakaways or brand-new **Dynamic Splinter Factions**—while preserving peaceful regions and realistic multi-month pacing.

---

## 2. Core Design Principles & Pacing Guardrails

* **Selective Contested Borders**: Not every border is at war. At any given time, at most **4** active territorial border wars (`BLOCKADE`) exist across the ~100-faction galaxy (`territorialWar` flag), weighted by border adjacency and bilateral truces. Most borders remain peaceful.
* **Post-War Truces, Exhaustion & Overextension (Stellaris-Inspired Counterweights)**:
  * Concluding a border campaign locks a **90 in-game day bilateral truce** (`truceMap`) between the two belligerents so adjacent systems do not flip back and forth every week.
  * Both sides accumulate **War Exhaustion** (`defenderExhaustion` / `attackerExhaustion`, faster when losing or overextended beyond 14 systems); mutual `100%` exhaustion forces a **Status Quo Armistice**.
  * **Balanced AI-vs-AI Resolution**: Daily seeded battle swings incorporate system count, overextension drag, and core superpower resilience instead of unconditional defender drift.
* **Homeworld & Superpower Resilience**:
  * A faction's **homeworld** cannot be annexed while outer buffer systems remain unless War Score collapses past extreme thresholds (`<= 15%` / `>= 85%`).
  * Core superpowers (*Solar Federation*, *Commonwealth of Independent Worlds*, *Haber Corporation*) carry higher defensive inertia (`+0.15–0.20`).
* **Modest Splinter Starting Radius**: Emergent civil-war splinter factions spawn with a compact `3.5 ly` influence radius so they claim their home system and immediate neighbors without swallowing adjacent empires overnight.
* **Player Asset & Career Safety**:
  * Annexation or faction elimination **never** deletes player ships, Resident Station Storage, or docked modules in affected systems.
  * If the player is actively enlisted in a faction that collapses, `FactionRoles` performs an **honorable service dissolution** (zero dishonourable discharge, zero standing penalty, rank history preserved).
* **Combat Remains Never Mandatory**: Non-combat supply runs, civil relief, `NAVAL_SAR` recoveries, and fleet delegations continue to move Theater Campaign War Score and decide territorial outcomes.

---

## 3. Staged Implementation Path

### Phase 1: C++ Mutable Faction Territory & Live Macro Map Rebuild
* **Save-Persisted Territory Overrides (`src/galaxy/Factions.h`, `src/galaxy/Factions.cpp`)**:
  * Add dynamic geopolitical state on `FactionsDatabase`:
    * `m_systemFactionOverrides`: `std::map<SystemPath, std::string>` mapping conquered/seceded systems (`SystemOnly()`) to their new faction name (or `"Independent"`).
    * `m_radiusDeltas`: `std::unordered_map<std::string, double>` shifting each faction's effective territorial radius (`f->Radius() + delta`).
    * `m_eliminatedFactions`: `std::unordered_set<std::string>` marking collapsed/annexed factions.
    * Dynamic runtime faction registry (`CreateDynamicFaction(...)`) appending procedural splinter factions with custom name, `SystemPath` homeworld, generated RGB color, `GovType` weights, initial radius, and police/military titles.
  * Update `FactionsDatabase::GetNearestClaimant(const Sector::System *sys)` to check `m_systemFactionOverrides` first and skip any faction in `m_eliminatedFactions`, using effective radius `std::max(0.0, f->Radius() + delta)`.
* **Sector & System Cache Invalidation (`src/galaxy/Sector.h`, `src/galaxy/Sector.cpp`)**:
  * Expose a method to refresh cached `m_faction` pointers on loaded `Sector::System` entries (and live non-current `StarSystem` instances) whenever a system flips ownership; current system jurisdiction updates cleanly on next dock/re-entry or jurisdiction check.
* **Live 3D Macro Map Rebuild (`src/SectorMap.h`, `src/SectorMap.cpp`)**:
  * Add `SectorMap::RebuildMacroGalaxy()` (recomputing `m_factionSites` and `m_voronoiEdges` using effective radii and omitting eliminated factions).
  * Highlight actively contested Voronoi border edges (e.g., amber/crimson border pulse when a `BLOCKADE` campaign is active between two adjacent factions).
* **Lua Bindings & Save Serialization (`src/lua/LuaGame.cpp`, `src/Game.cpp`)**:
  * Expose:
    * `Game.SetSystemFaction(systemPath, factionName)`
    * `Game.AdjustFactionRadius(factionName, deltaLy)`
    * `Game.EliminateFaction(factionName)`
    * `Game.CreateDynamicFaction(optsTable)`
    * `Game.IsFactionEliminated(factionName)`
    * `Game.RefreshGalaxyBorders()`
  * Serialize and deserialize all overrides, radius deltas, eliminated factions, and dynamic factions in `Game::ToJson` / `Game::FromJson` with full backwards compatibility for existing saves.

### Phase 2: Territorial Conquest & Faction Collapse (`MacroGalaxyEngine.lua`)
* **Decisive Campaign Annexation**:
  * Extend `concludeCampaign(camp)` in `data/modules/MacroGalaxy/MacroGalaxyEngine.lua`:
    * When a `BLOCKADE` border campaign ends decisively:
      * `warScore >= 75`: Defender counter-annexes a contested border system of `opponentFaction` (if real faction), expands victor radius (`+1.5` to `+3.0 ly`), and contracts loser radius (`-1.5` to `-3.0 ly`).
      * `warScore <= 25`: `opponentFaction` captures the contested border system from `factionName`, shifting radii accordingly.
    * Call `Game.SetSystemFaction`, `Game.AdjustFactionRadius`, and `Game.RefreshGalaxyBorders()`.
    * Clear `factionSystemCache` for both factions so `MacroGalaxyEngine` immediately discovers the **new** border systems for future campaigns.
    * Record a `60–120` day bilateral truce in `truceMap` and publish a high-priority InterCast annexation bulletin.
* **Faction Collapse & Elimination**:
  * After any system flip, verify remaining populated systems for the losing faction:
    * If `0` populated systems remain or its homeworld fell in a decisive siege (`warScore <= 15%` / `>= 85%`), invoke `Game.EliminateFaction(losingFaction)` and `Game.RefreshGalaxyBorders()`.
    * Reassign any remaining minor outposts to the victor or `"Independent"`.
    * Trigger safe honorable enlistment dissolution in `data/libs/FactionRoles.lua` if the player was enlisted in the collapsed faction.
    * Publish a historic InterCast faction-collapse headline.

### Phase 3: Civil Wars, Secession & Emergent Splinter Factions
* **Insurgency Outcomes (`INSURGENCY` Campaigns)**:
  * When an `INSURGENCY` campaign ends in `DEFEAT` (`warScore <= 25`) for the ruling faction:
    * **Independent Secession**: Breakaway system flips to `"Independent"` (stateless frontier), or
    * **Dynamic Splinter Faction**: Spawn a new faction via `Game.CreateDynamicFaction` anchored on the rebel system as its new homeworld:
      * Procedural naming (*"Free \<System\> Coalition"*, *"New \<System\> Republic"*, *"\<System\> Separatist Pact"*).
      * Distinct non-colliding color, rebel/frontier `GovType`, custom police/military names, and initial radius (`10–14 ly`).
      * Immediately appears on the 3D Macro Map with its own Voronoi bubble and becomes eligible for future `MacroGalaxyEngine` crises, diplomacy, enlistment, and border wars.
* **Ideological & Border Friction Weighting**:
  * Weight `chooseCrisisTypeForCandidate` and `BLOCKADE` selection by neighbor government incompatibility (e.g., Corporate vs. Communist, Dictatorship vs. Democracy, or newly emerged Splinter States vs. former parent empire), ensuring realistic conflict hotspots rather than uniform border churn.

### Phase 4: UI, Map Telemetry & Stakes Visibility
* **Macro Galactic Map Dossier (`data/pigui/views/map-sector-view.lua`)**:
  * Display **Geopolitical Status** in the faction dossier sidebar (*Expanding*, *Contested*, *Strained*, *Emergent Splinter*, or *Collapsed*), active bilateral truces, and recent systems gained/lost.
* **Military Command Tab (`data/pigui/modules/station-view/02-police.lua`)**:
  * Display **"System at Stake"** on active Theater Campaigns (e.g., *"Decisive Victory annexes \<Target\> / Decisive Defeat cedes \<Border System\>"*) so enlisted pilots see the exact territorial consequences of their efforts.

---

## 4. Verification Criteria

1. **Physical Border Shift & Jurisdiction Update**: Drive a border `BLOCKADE` campaign to decisive victory/defeat; verify the target system flips to the winning faction (`system.faction.name`), station/police jurisdiction updates, `SectorMap` 3D Voronoi borders visibly move, and `MacroGalaxyEngine` recalculates the new frontier.
2. **Faction Collapse & Player Safety**: Eliminate a small outer faction by conquering its last populated system/homeworld; verify its Macro Map bubble vanishes, InterCast announces the collapse, any stored player fleet/hangar ships remain intact, and an enlisted player receives an honorable dissolution without penalty.
3. **Civil War & Emergent Splinter Faction**: Let an `INSURGENCY` campaign collapse (`warScore <= 25`); verify either Independent secession or a newly created Dynamic Splinter Faction appears on the Macro Map with its own color, bubble, stations, and ability to generate future orders/conflicts.
4. **Save/Load & Backwards Compatibility**: Save immediately after a border shift and splinter faction spawn, reload, verify identical territory/borders/factions, and verify loading a pre-J3 save initializes cleanly with empty override tables.
