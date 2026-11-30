# Plan J2: Living Galaxy Frontlines & Direct Naval Command Orders

**Document Version**: 1.1  
**Status**: Completed (Phases 1–3 Implemented)  
**Priority Tier**: Plan J Extension (Military & Geopolitical Simulation)  
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](../01_EXPANSE_LONG_TERM_ROADMAP.md)  
**Builds Upon**: [`J_PLAN_MILITARY_FRONTLINE_AND_DEPUTY.md`](./J_PLAN_MILITARY_FRONTLINE_AND_DEPUTY.md)

---

## 1. Problem Statement

The initial Plan J implementation suffered from four core systemic gaps when playing outside the Sol bubble (e.g., as a **Rim Commonwealth** citizen near sector `(-2, -26, -26)`):

1. **Sol-Bubble Hardcoding**: `MacroGalaxyEngine` only seeded crises in 35 hardcoded Sol-neighborhood systems (`REGIONAL_SYSTEMS`). Outer factions never received frontlines, blockades, or civil emergencies in their own territory.
2. **Unfiltered Active Frontlines UI**: The Military Command tab displayed every crisis across Sol space regardless of the player's enlisted faction, even though `FrontlineCommon.RecordFrontlineContribution` only grants military XP/commendations for the player's enlisted faction.
3. **Lack of Geopolitical Border Intelligence & Short Lifecycles**: Crises were rolled uniformly without checking borders, opposing belligerents, or lawlessness, and expired in 7–16 days (`6%–14%/day`)—often before a pilot could even reach the theater.
4. **Passive BBS Waiting**: Enlisted pilots had to dock and hope a BBS advert rolled for a nearby frontline instead of receiving direct **Naval Command Orders** (both voluntary standing orders and mandatory priority orders).

---

## 2. Scope Boundary (Plan D Separation)

* **Excluded (Reserved for Plan D — Infiltration & Hacking)**: Covert cyber-intrusion, signal decryption, relay hacking, and espionage operations are explicitly **not** included in Plan J2 and remain reserved for Plan D.
* **Core Design Principle**: Combat remains **never mandatory** for progression. Mandatory Naval Command orders are always non-combat logistics, civil relief, or strategic courier dispatches; anti-piracy patrols and combat zones are optional/voluntary or weapon-gated.

---

## 3. Staged Upgrade Path

### Phase 1: Galaxy-Wide Geopolitical `MacroGalaxyEngine` & Border Intelligence
* **C++ Faction Enumeration (`src/lua/LuaGame.cpp`)**:
  * Expose `Game.GetFactions()` and `Game.GetFaction(name)` from `FactionsDatabase` so Lua systems can query every valid faction and its `homeworld` across the entire populated galaxy.
* **Lazy Galaxy-Wide Border & System Discovery (`data/modules/MacroGalaxy/MacroGalaxyEngine.lua`)**:
  * Maintain a lightweight homeworld proximity neighbor graph across all ~100 factions (`< 1 ms` pure `SystemPath:DistanceTo` math).
  * Lazily resolve populated systems around faction homeworlds (`1–2` uncached factions per seed cycle to keep frame times bounded), while **immediately** resolving the player's enlisted faction and current system faction.
  * Classify systems as **Border** (adjacent to another faction's populated system or outer edge toward a neighbor faction) vs. **Interior**, recording `systemPath`, `factionName`, `opponentFaction`, `conflictReason`, and `isBorder` on every crisis.
  * Guarantee active representation in the player's **enlisted faction** territory alongside ~18–22 active crises distributed across the populated galaxy.
* **New Threat & Reclassification**:
  * Add `PIRATE_RAID` (`category = "FRONTLINE"`, 3 stages, `+8%` piracy threat, Naval Combat Zone support).
  * Reclassify `INDUSTRIAL_DISASTER` to `category = "HUMANITARIAN"` (still supported as Civil Defense / Disaster Relief military orders).
  * Extend frontline campaign lifetimes (`1.6%–3.2%/day`, ~30–62 days) and dynamically record `BLOCKADE` border wars in `FactionRoles.RecordFactionConflict`.
* **O(1) Path Resolution (`data/modules/FrontlineSupport/FrontlineCommon.lua`)**:
  * Resolve crises anywhere in the galaxy directly via serialized `crisis.systemPath` (`ResolveCrisisPath`), keeping name-based lookup as a legacy-save fallback.

### Phase 2: Faction-Focused Active Frontlines UI & Direct Naval Command Orders
* **Disciplinary & Reprimand System (`data/libs/FactionRoles.lua`)**:
  * Add `FactionRoles.RecordMilitaryInfraction(factionOrName, reason, standingPenalty)` tracking reprimands (`0..3`), deducting standing, logging to `FlightLog`, and triggering dishonourable discharge at 3 reprimands.
* **Direct Naval Command Orders (`data/modules/FrontlineSupport/MilitaryOrders.lua`)**:
  * **Mission Archetypes** (combat never mandatory):
    1. `FRONTLINE_SUPPLY`: Priority supply convoy to a faction frontline system.
    2. `DISASTER_RELIEF`: Civil defense medical/food/repair relief for `OUTBREAK`, `FAMINE`, or `INDUSTRIAL_DISASTER`.
    3. `GARRISON_COURIER`: Strategic encrypted command dispatch between faction stations (`0t` cargo, works for any ship in peacetime or wartime).
    4. `FRONTIER_PATROL`: Voluntary anti-piracy / border patrol sweep (`PIRATE_RAID` or border systems).
    5. `GARRISON_EVAC`: Priority personnel extraction when passenger berths are available.
  * **Standing & Mandatory Orders**:
    * Always keep 2–3 voluntary standing orders available for the enlisted faction.
    * Periodically issue a **REQUIRED PRIORITY ORDER** (strictly non-combat: courier, supply, or disaster relief) with `Comms.Message` notification, realistic distance-scaled deadline (14–30 days), and a `+25%` completion bonus. Declining or missing the deadline records a military reprimand.
* **Upgraded Military Command Tab (`data/pigui/modules/station-view/02-police.lua`)**:
  * Add a **Direct Naval Command Orders** section (Mandatory Orders banner + Active Accepted Orders + Available Standing Orders — zero BBS waiting).
  * Filter **Active Military Frontlines** to the player's **enlisted faction** by default (with an optional `"Show Other Factions' Conflicts"` toggle), displaying **Conflict / Belligerents**, **Status / Est. Left**, **Distance**, and galaxy-wide **Plot** buttons.

### Phase 3: Deep-Space Naval SAR, Multi-System Campaigns & Fleet Command (Completed)
* **Deep-Space Naval SAR & Recovery (`data/modules/FrontlineSupport/MilitaryOrders.lua`)**:
  * Added `NAVAL_SAR` orders (`BLACK_BOX` `0t` flight-recorder data core recovery eligible for standing and mandatory priority orders, and `CREW_POD` stranded naval officer life-pod recovery for vessels with free passenger berths) with deep-space derelict transponder spawning and `< 500 m` proximity recovery.
* **Multi-System War-Score Campaigns (`data/modules/MacroGalaxy/MacroGalaxyEngine.lua`)**:
  * Grouped active frontline crises by `(factionName, opponentFaction)` into persistent named theater campaigns (`activeCampaigns`) with `0–100%` war score, gentle enemy pressure ticks, player contribution boosts, InterCast outcome bulletins, and 30-day regional piracy/trade/patrol modifiers (`campaignOutcomes`).
* **Plan A Fleet Command Integration (`MilitaryOrders.lua`, `PlayerFleet.lua`, `02-police.lua`)**:
  * Enabled `MilitaryOrder` delegation in `PlayerFleet`, added `GetEligibleFleetShips` / `AssignOrderToFleet` / `CompleteDelegatedOrder` / `FailDelegatedOrder` in `MilitaryOrders`, and added a **Theater Campaigns** progress panel plus direct **Dispatch Fleet...** vessel-picker popups on Mandatory, Active, and Standing orders in the Military Command tab.
