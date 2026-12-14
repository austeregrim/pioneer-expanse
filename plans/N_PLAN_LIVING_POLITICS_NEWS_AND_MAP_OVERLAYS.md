# Plan N: Living Politics, Journalism & Galactic Map Overlays

**Document Version**: 1.1  
**Status**: M1–M4 Completed; M5 Planned (Fast-Turnover News Cycles & Thematic Mega-Trends)  
**Priority Tier**: Plan N (Living Geopolitics, Zero-Meta Journalism & Multi-Lens Galactic Map — builds on Plans J, K, M, InterCast, TaxAuthority, Economy & SectorMap)  
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](./01_EXPANSE_LONG_TERM_ROADMAP.md)  

---

## 1. Executive Summary & Root-Cause Diagnosis

While **Plan M** established the underlying six-layer governance engine, strain gauges, and election math, and **Plan K** established frontier expansion corridors, live observation during accelerated time (`1000x`–`10000x`) revealed four structural gaps that prevent the galaxy from feeling alive, legible, and politically driven:

1. **Ambient Filler Eviction & Missing Political Wire (`InterCast.lua`)**:
   * `InterCast.lua` caps history at `MAX_ARTICLES = 320` and generates ambient corporate/civic filler every `180–280` game seconds (~16 articles/hour). Under `1000x`/`10000x` docked time acceleration, filler overwrites the entire 320-article buffer in seconds, evicting real political, war, and expansion dispatches.
   * `generateSingleWireArticle()` has 7 wire branches and **zero** branches connected to `PoliticsEngine.lua`.
2. **Sparse Political Pacing & Silenced Minor Factions (`PoliticsEngine.lua`)**:
   * `PoliticsEngine` emits only 1 polling bulletin every 21 days and proposes an executive directive at most once every 30 days at a 35% chance (~1 directive galaxy-wide every ~85 days).
   * Directives are gated strictly to `fData.isMajor`, silencing all Minor Factions and regional governors.
   * Political articles currently pass `system = fName` with **no `systemPath`**, making them impossible to pinpoint on the 3D star map.
3. **Meta-Stat Leakage in UI & Wire (`06-interCastNews.lua`, `map-sector-view.lua`, `InterCast.lua`, `MacroGalaxyEngine.lua`)**:
   * `drawPoliticalStatusView()` exposes raw internal stats (`Strengths`, `Known Flaw`, numeric `Report Card: X Delivered | Y Blocked | Z Failed`, Junta `Keys to Power %`, Monarchy `Noble House Loyalty %`, and raw `0–100` `Strain` numbers).
   * Wire templates print gamey engine metrics (`WAR SCORE AT 62%`, `TENSION MEASURES 74%`, `REACHES 48% STAGING`) rather than authentic in-universe journalism.
4. **Local-Only Map Overlays & Missing Strategic Lenses (`SectorMap.cpp`, `map-sector-view.lua`)**:
   * `m_conflictSystems` matches by string system name and only renders in local sector view (`m_zoom < 65`), vanishing completely at macro Human Bubble and Galactic scales.
   * There is no dedicated Map Overlay Lens Bar, no visualization for **intended growth** (`expansionProspects` / surveying pledges) or **brewing border flashpoints**, and no wide-scale **News Activity Dots** layer.

```mermaid
flowchart LR
    P["1. Active Political Promises<br/>(Major & Minor Leaders + Trade-Offs)"] --> F["2. Living Friction & Player Agency<br/>(Traits, Motives, Clashes, Hauling/Bounties/Carto)"]
    F --> J["3. Two-Tier Zero-Meta Journalism<br/>(Front Page + Regional Feed; No Engine Metrics)"]
    J --> U["4. Diegetic Governance UI<br/>(Public Dossier, Posted Pilot Law, Opposition Watch)"]
    J --> M["5. Multi-Lens Galactic Map<br/>(8 Base Lenses + Stackable News Activity Dots)"]
    M --> P
```

---

## 2. Narrative Architecture — Branching Story Arcs & 5-Block Composable Journalism

To ensure the news wire feels like a believable, reactive political world rather than repetitive mad-libs, **Plan N** pairs a lightweight branching state machine with a modular journalism assembler:

### 2.1 Layer A: Branching Story Arc State Machine (`data/libs/PoliticalStoryArcs.lua`)
Every major promise, minor-faction clash, or border crisis spawns a multi-chapter **Story Arc** tracking the named leader, their persistent opposition rival, affected star system(s), policy trade-off, arc memory tags, and the live mood of the **5 Demographic Blocs** (*Urban Core*, *Miners & Dockers*, *Merchants & Port Operators*, *Frontier Colonists*, *Veterans*).

```mermaid
flowchart TD
    S["Beat 1: Inciting Spark<br/>Fuel shortage hits -> Miners rally -> Leader pledges<br/>Cheap Propellant Pact (funded by 2.5x Docking Fees)"]
    
    S --> G1["Path A: Passes Legislature<br/>7-day grace; haulers rush ports"]
    S --> G2["Path B: Watered-Down Compromise<br/>Smaller subsidy; both sides bitter"]
    S --> G3["Path C: Blocked / Coalition Walkout<br/>Rival blocks vote; leader blames gridlock"]

    G1 --> F1{"Live World & Populace Check"}
    G2 --> F1

    F1 -->|"Merchants & Dockers furious"| B1["Port Boycott & Strike Branch<br/>Freighters divert; Port Director<br/>publicly breaks with capital"]
    F1 -->|"Hidden Flaw / Duplicitous Motive"| B2["Whistleblower Leak Branch<br/>Investigative expose: fuel cartels<br/>pocketing subsidy -> scandal & ISX drop"]
    F1 -->|"Autocracy + Cracking Fear Mask"| B3["State Spin vs. Street Rumor<br/>Major Wire boasts 'unanimous support'<br/>while Regional Wire reports port crackdowns"]
    F1 -->|"Player/NPCs haul hydrogen"| B4["Supply Relief Surge<br/>Depots refill early; Miners cheer;<br/>Merchant anger cools"]

    B1 --> R1["Repealed Under Pressure<br/>(Saved to Leader Memory)"]
    B2 --> R2["Broken Promise / Scandal Collapse<br/>(Impeachment / Coup / Resignation)"]
    B3 --> R3["Simmering Distrust / Insurgency Risk"]
    B4 --> R4["Fulfilled Mandate<br/>(Boosts Re-election & Confidence)"]
```

* **Cross-Arc Institutional Memory**: Each faction persists its last 4 resolved arc outcomes (`brokenPledges`, `recentScandal`, `forcedRepeal`, `wonBorderClash`), so subsequent chapters and new initiatives reference prior failures or victories.
* **Two-Perspective Reporting**: Under autocracies (`MILITARY_JUNTA`, `MONARCHY`, `TECHNOCRACY`), `MAJOR` dispatches reflect state-approved spin while `REGIONAL` dispatches from outer starports surface street protests, dockworker pushback, and Port Director dissent.
* **Save Footprint**: Only ~25–40 active arc state records plus each faction's 4-item outcome memory are serialized (~15–30 KB total).

### 2.2 Layer B: 5-Block Composable Journalism (`data/libs/InterCastWriter.lua`)
Instead of monolithic text templates, `InterCastWriter.Compose(ctx, rand)` assembles each dispatch dynamically from five independent blocks:

| Block | Purpose | Dynamic Inputs |
| :--- | :--- | :--- |
| **1. Headline + Bureau Voice** | Matches institutional outlet tone | `DEMOCRATIC_DESK`, `STATE_WIRE`, `FRONTIER_STRINGER`, `FINANCIAL_DESK`, `DEFENSE_DESK` |
| **2. Concrete Lead** | Skimmable 1–2 sentence core fact | Leader, faction, star system, real-world numbers only (no engine metrics) |
| **3. Continuity / Callback** | Links to prior chapters or faction record | Arc beat history, prior broken pledges, recent crises |
| **4. Populace & Rival Reaction** | Voices live bloc feelings & named opposition | `dominantBloc`, `emotion` (`DISTRUST`, `ANGER`, `DEFIANCE`, `CYNICISM`, `RELIEF`, `ANXIETY`, `FEAR_SUPPRESSED`), `rivalName`, `localOfficialName` |
| **5. Forward Stakes** | Zero-meta hint at what comes next | Upcoming election/AGM, trade corridor impact, security posture, or border tension |

* **Anti-Repetition Rolling LRU**: Tracks recently used headline frames and reaction phrasings (rolling 24-entry LRU) so consecutive wire dispatches never repeat the same sentence rhythm.

---

## 3. Milestone 1 — Two-Tier InterCast News, Latest-Week Snapshot & Zero-Meta Journalism

### Target Files
* [`data/modules/InterCast/InterCast.lua`](../data/modules/InterCast/InterCast.lua)
* [`data/modules/MacroGalaxy/PoliticsEngine.lua`](../data/modules/MacroGalaxy/PoliticsEngine.lua)
* [`data/modules/MacroGalaxy/MacroGalaxyEngine.lua`](../data/modules/MacroGalaxy/MacroGalaxyEngine.lua)
* [`data/pigui/modules/station-view/06-interCastNews.lua`](../data/pigui/modules/station-view/06-interCastNews.lua)
* [`data/pigui/modules/flight-ui/intercast-ticker.lua`](../data/pigui/modules/flight-ui/intercast-ticker.lua)

### 3.1 Two-Tier Wire Architecture (`tier`)
Every InterCast dispatch carries an explicit `tier` field so the galaxy can feel vast, noisy, and active without drowning major galaxy-shaping news in local chatter:

| Tier | Scope | Content |
| :--- | :--- | :--- |
| **`MAJOR`** *(Curated Front Page)* | Superpower & galaxy-shaping events | Major Power promises/directives, elections, snap votes, coups, major corruption exposés, declared wars, diplomatic ultimatums, peace summits, Tier 3 starport openings, and severe crises. |
| **`REGIONAL`** *(Regional & Local Feed / Map Dots)* | Minor factions, local officials & street-level chatter | Minor faction governor pledges, parent-vs.-minor clashes, Starport Director & Planetary Council stories, dockworker protests, local scandals, regional price/fee reactions, and system-level dispatches. |

### 3.2 Latest-Week Rolling Snapshot & Eviction Protection
* **Expanded Retention**: Increase buffer capacity (`MAX_ARTICLES = 600`, or split retention budgets such as `250` `MAJOR` + `350` `REGIONAL`) so stopping after `1000x`–`10000x` time acceleration presents a dense, living **latest-week snapshot** of what is happening across the galaxy right now.
* **Eviction Priority**: Tag generic filler with `isAmbient = true`. When trimming old articles, **always evict `isAmbient` filler first** before any simulation-driven `POLITICS`, `FRONTLINE`, `FRONTIER`, or `HUMANITARIAN` event.
* **Time-Accel Filler Throttling**: Dramatically reduce generic ambient corporate/civic filler generation during `1000x`/`10000x` docked acceleration so real political, conflict, and expansion events dominate the wire.
* **Chronological Insertion**: Insert dispatches sorted by `timestamp` descending so multi-system catch-up events from `PoliticsEngine` and `MacroGalaxyEngine` interleave cleanly by date.
* **Mandatory Map Anchoring**: Every political, diplomatic, expansion, and crisis article MUST attach:
  * `systemPath` (`SystemPath` or `{ x, y, z, i }`, resolved from homeworld, contested border system, staging depot, or prospect target — never `nil` for faction-anchored news).
  * `factionName` (primary faction involved).
  * `leaderName` / `officialId` (when a named politician or local official is featured).

### 3.3 Strict Zero-Meta Journalism (Real-World Figures Only)
Audit and rewrite **all** existing and new templates across `InterCast.lua`, `MacroGalaxyEngine.lua`, and `PoliticsEngine.lua`:
* **Banned Everywhere**: `war score %`, `tension %`, `staging %`, `convoy progress %`, `strain` numbers, `unrestRisk`, `keys %`, `loyalty %`, `scandalPenalty`, and raw internal trait names.
* **Permitted Authentic Figures**: Public polling percentages (in democracies/confederations), tax rate percentages, docking fee credit amounts, posted bounty values/multipliers, commodity price shifts, and cargo tonnage needed at staging depots.

### 3.4 Balanced 5-Beat Tonal Mix
Wire generation and `PoliticsEngine` / `MacroGalaxyEngine` dispatches are balanced equally across five narrative beats:
1. **Political Distrust, Scandals & Broken Promises**: Leaked memos, corruption probes, backroom deals, resignations, opposition attacks, and missed project deadlines.
2. **Mass Public Anger & Civic Unrest**: Street protests, fuel/water riots, dockworker strikes, consumer boycotts, and heavy-handed state crackdowns.
3. **Geopolitical Brinkmanship & Shadow Conflicts**: Recalled envoys, border standoffs, proxy raids, arms buildups, and fragile truces.
4. **Frontier Gold Rush & Expansion Races**: Prospector claims, rival factions eyeing the same system, colonial charters, and convoy ambushes.
5. **Street-Level Economic Fallout**: Haulers, miners, and bounty hunters reacting to docking fee hikes, water/fuel subsidies, tax shifts, and bounty surges.

### 3.5 Wire Dispatches UI Upgrades (`06-interCastNews.lua`)
* **Tier Filter Toggle**: Switch cleanly between **Front Page (`MAJOR`)**, **Regional & Local (`REGIONAL`)**, and **All Dispatches**.
* **Faction & Politician Quick-Filter**: Filter wire dispatches by faction or search/click a named politician to trace their ongoing story arc.
* **`Locate on Map` Button**: Available on every article with a `systemPath`; switches to `SectorView`, centers the camera on that star system, and activates the **News Activity Dots** overlay (keeping hyperspace routing/target controls in `SectorView` rather than inside news articles).

---

## 4. Milestone 2 — Active Political Promises, Policy Trade-Offs, Minor Faction Agency & Recurring Cast

### Target Files
* [`data/libs/PoliticsModel.lua`](../data/libs/PoliticsModel.lua)
* [`data/libs/PoliticalNames.lua`](../data/libs/PoliticalNames.lua)
* [`data/modules/MacroGalaxy/PoliticsEngine.lua`](../data/modules/MacroGalaxy/PoliticsEngine.lua)
* [`data/modules/StationRefuelling/StationRefuelling.lua`](../data/modules/StationRefuelling/StationRefuelling.lua)
* [`data/modules/Pirates.lua`](../data/modules/Pirates.lua)
* [`data/modules/PolicePatrol/PolicePatrol.lua`](../data/modules/PolicePatrol/PolicePatrol.lua)
* [`data/modules/PlayerFleet/PlayerFleet.lua`](../data/modules/PlayerFleet/PlayerFleet.lua)
* [`data/libs/Legal.lua`](../data/libs/Legal.lua)
* [`data/modules/Economy/TaxAuthority.lua`](../data/modules/Economy/TaxAuthority.lua)
* [`data/libs/Economy.lua`](../data/libs/Economy.lua)

### 4.1 Active Political Promises & Noticeable Gameplay Trade-Offs
Every **Major Power Head of State** AND every active **Minor Faction Governor / Duke / Director / Warlord** holds **1–2 active Political Promises** generated from real local strain, piracy, economy, or border pressure. Each promise pairs a concrete benefit with a real systemic trade-off (`±15–25%` commodity prices, `±2–4%` taxes, `0.5x–3x` docking fees, `+35–75%` bounties):

| Political Promise / Objective | Targeted Goal (Visible Benefit) | Policy Trade-Off (Real Gameplay Cost) |
| :--- | :--- | :--- |
| **Affordable Water & Food Pact** | Subsidizes `water`, `grain`, `fruit_and_veg` (`-15%` to `-25%`), relieves `foodStrain` | Raises Faction Tax Rate (`+2%` to `+4%` via `TaxAuthority`) |
| **Cheap Propellant Initiative** | Lowers `hydrogen` & `military_fuel` (`-15%` to `-22%`), relieves `fuelStrain` | Increases Starport Docking / Refuelling Fees (`1.5x`–`3.0x` via `PoliticsEngine.GetDockingFeeMultiplier`) |
| **Crime & Piracy Crackdown** | Raises Wanted Pirate Bounties (`+35%` to `+75%` via `PoliticsEngine.GetBountyMultiplier`) & cuts piracy/civil strain | Tighter customs/contraband scans (`STRICT` posture) + security tax levy |
| **Free-Port Commerce Drive** | Slashes docking fees (`0.5x`) and cuts taxes (`-2%`), boosts ISX/trade | Reduced patrol funding → elevated piracy & smuggling pressure |
| **Industrial & Refinery Push** | Ore/alloy subsidy or Plan K Mining/Refinery Outpost (`launchExpansionProject`) | Elevates dockworker/labor friction (`LABOR_STRIKE` risk & union pushback) |
| **Frontier Homestead Charter** | Targets a specific prospected frontier system + Cartography Finder's Bounty | Drains core treasury (tax pressure) & raises neighbor border friction |
| **Border Reclamation / Fortification** | Builds garrison readiness or presses a contested border claim | Emergency war levy (`+2.5%` tax) + rising civil exhaustion |
| **Medical & Habitat Relief** | Subsidizes `medicines` / `air_processors` & speeds `OUTBREAK`/`FAMINE` recovery | Temporary trade tariff surcharge on luxury/industrial goods |

### 4.2 Multi-Beat Promise Lifecycle & Player Influence
Each promise progresses through a multi-beat narrative arc:
1. **`PLEDGED`**: Leader publicly commits to the promise on InterCast (naming the leader, faction, and target system/commodities).
2. **`ENACTED`** *(7-Day Grace)*: Policy clears institutional gatekeeping (or hits Senate/Parliament/Board resistance), announcing the concrete trade-off with a 7-day grace notice.
3. **`MID_TERM_FRICTION`**: Hidden **Strengths, Flaws, and Hidden Motives** steer real-world outcomes without ever being printed as stats:
   * *Logistics Architect* accelerates completion; *Bureaucratic Rigid* stalls staging; *Populist Spender* triggers tax/deficit warnings; *Cartel Entangled* / *Duplicitous* leaders quietly undermine their own pledge and risk an investigative leak.
   * Citizens, haulers, dockers, and rival politicians react on InterCast.
4. **`RESOLVED`** (*Fulfilled*, *Compromised*, *Stalled*, or *Broken*):
   * Baseline Living Friction targets ~45–50% clean delivery, ~25–30% compromise/stall, ~20–30% failure/scandal.
   * **Player Action Tilts Outcomes**: Delivering needed commodities (`RecordMarketTrade`) or staging cargo (`DeliverConstructionCommodity`), turning in matching Cartography scans (`OnCartographyCharterMatch`), hunting wanted pirates in-faction (`onShipDestroyed` / `PlayerFleet`), frontline war support, and lobbying/donations actively push matching promises toward **Fulfilled** (or against them if sabotaging).
   * Broken or stalled promises trigger named opposition attacks and InterCast retrospectives (e.g., *"Observers note this marks Chief Executive Goldstein's second stalled industrial pledge this term"*).

### 4.3 Governance- & Ideology-Driven Minor Faction Agency
* Lift the `isMajor`-only directive restriction in `PoliticsEngine.lua`.
* Add a lightweight rotating **Minor Faction Pulse** (processing 2–4 active minor factions per 10–15 day pulse using zero-stall metadata).
* **Follow vs. Clash Rules**: Whether a Minor Faction aligns with or clashes against its parent Major Power depends on:
  1. **Parent Governance Model**:
     * *Military Junta / Planned Technocracy*: Enforces strict top-down compliance; minor clashes manifest as covert foot-dragging, suppressed strikes, purges, or sudden `INSURGENCY`.
     * *Federal Republic / Parliamentary Confederation*: Allows open governor pushback, public tax protests, legislative rebellion, and regional petitions.
     * *Hereditary Monarchy*: Noble Houses / Dukes issue court ultimatums or threaten autonomous charters.
     * *Corporate Board*: Subsidiaries clash over margin quotas, docking levies, and leaked boardroom memos.
  2. **Ideological Distance**: Computed on the two-axis compass (`autonomy` / `order`) between the Minor Faction's ruling bloc/leader and the Parent Major Power's ruling bloc.

### 4.4 Recurring Cast + Deep Local Network
* **Persistent Rivals (`rivals`)**: Each Major Power and active Minor Faction persists 1–2 named opposition/rival politicians (integer-indexed via `PoliticalNames`) alongside the incumbent, so the same named critics repeatedly attack broken pledges, lead walkouts, and run in the next election.
* **Deep Local Network**: Deterministic zero-byte `PoliticalNames` local officials (`L3 System Rep`, `L4 Planetary Council`, `L5 Port Director`) also generate `REGIONAL` InterCast stories across populated systems (including unvisited systems via lightweight system metadata).

### 4.5 Staggered Lived-In New Game Start
* Rather than every faction starting a brand-new promise simultaneously on Day 1, new game initialization staggers active political history:
  * **~35–40% Mid-Arc**: Start in `ENACTED` or `MID_TERM_FRICTION` with active policy trade-offs, seeded prior-term outcome memory, and initial backfill dispatches so the galaxy immediately has political history on Day 1.
  * **~35–40% Freshly Pledged**: Start in `PLEDGED`, rolling out across the first 1–3 weeks.
  * **~20–25% Between Initiatives**: Approaching an upcoming election/AGM or cooling down before their next initiative.

### 4.6 Debug Storyline & Any-Faction/System Inspector (`DebugGalaxySim.lua`)
* Upgrade the `Ctrl+I` **News & Galaxy Sim** debug tab so developers/testers can pick **any Major/Minor faction or star system** (not just `Game.system`), inspect all hidden meta-stats (`Strengths`, `Flaws`, `Hidden Motives`, Junta `Keys`, `Noble Loyalty`, `Strain`, bloc emotions), view active promises and branching story arcs with history tags, and step/force arc branches directly.

---

## 5. Milestone 3 — Diegetic Governance UI & Opposition Watch

### Target Files
* [`data/pigui/modules/station-view/06-interCastNews.lua`](../data/pigui/modules/station-view/06-interCastNews.lua)
* [`data/pigui/views/map-sector-view.lua`](../data/pigui/views/map-sector-view.lua)
* [`data/modules/MacroGalaxy/PoliticsEngine.lua`](../data/modules/MacroGalaxy/PoliticsEngine.lua)

### 5.1 Strict Meta-Stat Removal
Remove all internal simulation numbers from player-facing UI (keeping them strictly inside `DebugGalaxySim.lua` for testing):
* Remove `Strengths: ...` and `Known Flaw: ...`.
* Remove `Report Card: X Delivered | Y Blocked | Z Failed`.
* Remove Junta `Keys to Power %`, Monarchy `Noble House Loyalty %`, and raw `0–100` `Strain` readouts.

### 5.2 Redesigned `InterCast -> Political Status` (Public Dossier + Opposition Watch)
1. **Executive Leadership & Governing Body**: Head of State name, title, age, term, heir (monarchy), ruling bloc, and public seat counts (for public legislatures/boards only).
2. **Active Public Pledges & Posted Pilot Law**:
   * Leader's current stated promises with diegetic public status (*Announced*, *Before Legislature*, *Enacted*, *Facing Pushback*, *Stalled*, *Delivered*).
   * Concrete posted pilot law: Tax Rate Delta, Docking Fee Multiplier, Bounty Premium, Customs Posture, Active Commodity Subsidies, and 7-Day Grace Notices.
3. **Authentic Institutional Confidence Framing**:
   * *Federal Republic / Parliamentary*: Public Approval Polling `%`.
   * *Military Junta / Monarchy / Technocracy*: Rosy state-media confidence claims (while leaks and news expose real cracks underneath).
   * *Corporate Board*: Shareholder / Board Sentiment.
   * *Warlord*: No public polling (`"Unverified / No Public Polling"`).
4. **Qualitative Civic Climate & Opposition Watch**:
   * Plain-English regional conditions (*"Severe industrial supply bottlenecks"*, *"Public mood restless"*, *"Heavy press scrutiny"*).
   * **Opposition Watch**: Rotating quote or rumor blurb from the faction's named opposition rivals/critics, synthesized from stalled pledges, hidden flaws, or hidden motives without naming internal traits.
5. **Local Officials (`L3`–`L5`) & Electoral Calendar**.
6. **Recent Press Clippings**: Live filtered list of InterCast articles mentioning the selected faction or its named leaders, clickable to jump straight to the article.

### 5.3 Sector/Galactic Map Sidebar (`map-sector-view.lua`)
* Keep the map sidebar's political block as a **Concise Pilot Brief**: Faction, Governance Type, Head of State, and Posted Pilot-Relevant Law (tax delta, docking fee tier, bounty bonus, customs posture).
* **No headlines** in the map sidebar.

---

## 6. Milestone 4 — C++ `SectorMap` Overlay Engine & Multi-Lens Galactic Map

### Target Files
* [`src/SectorMap.h`](../src/SectorMap.h)
* [`src/SectorMap.cpp`](../src/SectorMap.cpp)
* [`src/lua/LuaSectorMap.cpp`](../src/lua/LuaSectorMap.cpp)
* [`data/pigui/views/map-sector-view.lua`](../data/pigui/views/map-sector-view.lua)
* [`data/modules/MacroGalaxy/MacroGalaxyEngine.lua`](../data/modules/MacroGalaxy/MacroGalaxyEngine.lua)

### 6.1 Primary Lens + Stackable News Dots Architecture
* Add a clean, always-accessible **Map Overlay Lens Bar** in `SectorView`, functioning continuously from local star zoom (`2 ly`) out through the Human Bubble (`85–500 ly`) and Macro Galactic View (`1000+ ly`).
* **Primary Lens + Stackable News Dots**: Select **1 Base Strategic Lens** and independently toggle **InterCast News Activity Dots** on top of any lens.
* **Dim Neutral Territory**: When any non-Territory lens is active (or when News Dots are spotlighted), softly fade neutral/uninvolved faction Voronoi spheres and boundaries to ~25–30% opacity so active conflicts, intended growth arcs, and highlighted dots pop unmistakably.

### 6.2 Eight Base Strategic Lenses
1. **Territory (Default)**: Standard faction bubbles & Voronoi boundaries (with Major / Minor border toggle).
2. **Frontlines & Political Conflicts**: Pulsing crimson war frontlines & contested-system beacons (`activeCampaigns`), directional assault arcs, amber high-tension border flashpoints (`borderTension`), diplomatic ultimatums, and insurgency hotspots.
3. **Galactic Growth & Intended Expansion**: Solid animated staging-to-target construction corridors (`expansionProjects`), **dashed intended-growth vectors & hollow target reticles** from factions to queued high-priority prospects & surveying expansion pledges (`MacroGalaxyEngine.GetExpansionProspects()` + `SURVEYING` promises), plus teal Distant Science Outpost diamonds.
4. **Political & Policy Climate**: Sub-modes for Governance Model, Stability/Unrest Climate, or Pilot Policy Zones (High-Bounty Crackdowns, Cheap Fuel/Food Subsidies, Low-Tax Free Ports, Strict Customs).
5. **Security & Piracy Threat**: Safe core corridors vs. pirate-infested borderlands, warlord enclaves, and active bounty-crackdown zones.
6. **Economic Weather & Supply Crises**: Active famines, outbreaks, mineral rushes, labor strikes, embargoes, and politically subsidized commodity hubs.
7. **Exploration & Cartography Frontier**: Wide-scale uncharted vs. player-discovered vs. pre-charted systems + active State Cartography Bounty spheres.
8. **Population & Civilization Density**: Heat-scale spotlighting mega-capitals, industrial hubs, and sparse frontier colonies.

### 6.3 Stackable Layer: Wide-Scale InterCast News Activity Dots
* Renders bright, zoom-adaptive **highlighted star system dots** at the exact 3D `SystemPath` coordinates across local, far, AND macro bubble LODs.
* Color-coded by category (**Red** Frontline, **Purple** Politics, **Emerald** Frontier/Growth, **Cyan** Humanitarian, **Amber** Market), with subtle animated pulse halos for `FLASH`/urgent or multi-story hotspots.
* Includes quick **Category Chips** (*All / Politics / Frontline / Frontier / Market / Humanitarian*) and **Time Window** (*24h / 7d / All*).
* **Hover Tooltip + Normal Click**: Hovering a highlighted dot shows a clean floating tooltip with the system name and top 2–3 headlines; clicking selects the star normally on the map without intrusive popovers.

### 6.4 C++ `SectorMap` Engine Primitives
* **`MapOverlayDot`**: `{ posLy, systemPath, systemName, color, radius, pulse, category, count, key }` rendered across near, far, and macro zoom levels with screen-space hover picking (`GetHoveredOverlayDot()`).
* **`MapOverlayArc`**: `{ fromLy, toLy, color, style (SOLID/DASHED/ANIMATED), progress, pulse }` for frontlines, border flashpoints, active expansion corridors, and intended growth vectors.
* **`FactionTintOverride` & `m_neutralBubbleDimFactor`**: Per-faction color/alpha overrides for Policy, Conflict, Security, and Growth lenses.
* **Lua API (`LuaSectorMap.cpp`)**: `ClearOverlayDots()`, `AddOverlayDot(...)`, `ClearOverlayArcs()`, `AddOverlayArc(...)`, `SetFactionTintOverride(...)`, `ClearFactionTintOverrides()`, `SetNeutralBubbleDim(factor)`, `GetHoveredOverlayDot()`.
* **Prospect Export (`MacroGalaxyEngine.lua`)**: Expose `MacroGalaxyEngine.GetExpansionProspects()` so Lua can feed intended-growth vectors into `SectorMap`.

---

## 7. Milestone 5 — Fast-Turnover News Cycles, Thematic Mega-Trends & Anti-Repetition Story Engine

### Target Files
* [`data/libs/FastNewsArcs.lua`](../data/libs/FastNewsArcs.lua) *(New: Combinatorial Micro-Arc + Mega-Trend State Machine & Novelty Ledger)*
* [`data/libs/InterCastWriter.lua`](../data/libs/InterCastWriter.lua) *(Extended with Mega-Trend & Micro-Arc Beat Composers + Causal Callbacks)*
* [`data/modules/InterCast/InterCast.lua`](../data/modules/InterCast/InterCast.lua) *(Hooks FastNewsArcs into Wire Updates & Catch-up)*
* [`data/modules/MacroGalaxy/PoliticsEngine.lua`](../data/modules/MacroGalaxy/PoliticsEngine.lua) *(Political Hearing / Scandal / Regulatory Ripples)*
* [`data/modules/StockMarket/StockExchange.lua`](../data/modules/StockMarket/StockExchange.lua) *(Short-Term Megacorp Share & Sector Shock Ripples)*
* [`data/modules/Debug/DebugGalaxySim.lua`](../data/modules/Debug/DebugGalaxySim.lua) *(Mega-Trend & Micro-Arc Inspector)*
* [`scripts/storyline_sim.py`](../scripts/storyline_sim.py) *(14-Day & 60-Day Fast-Arc Repetition Audit)*

### Problem Statement
Promise arcs (`14–30` days per beat) and expansion projects (`~90` days) drive long-term strategic history, but normal `2–10` day hyperjump loops and day-to-day play also need snappy, real-world news cycles (`2–14` days) with surprising twists that connect back to multi-month sector trends — without feeling duplicative or repetitive.

### 7.1 Nested Three-Tier Story Architecture
1. **Thematic Mega-Trends (Multi-Month Super-Arcs, 2–3 Active Galaxy-Wide)**:
   Long-horizon sector themes that color commodities, corporate valuations, and political hearings across multiple factions without spamming identical articles:
   * *Autonomous Ship-Core AI Race* (Compute/Robotics demand, military vs. civic AI control hearings, corporate espionage & boardroom upheavals).
   * *Silica & Compute Hardware Crunch* (RAM, storage, and avionics fab bottlenecks lifting Computers & Robotics prices across industrial hubs).
   * *Helium & Propellant Refining Squeeze* (Fuel tightness, skimmer cartel pricing disputes, starport rationing politics).
   * *Orbital Bio-Pharma Patent Wars* (Medicine pricing audits, black-market generics, habitat health outcry).
   * *Automated Freight vs. Dockworker Guilds* (Autonomous hauler rollouts, port wildcat strikes, labor board hearings).
   * *Deep-Range Transponder Privacy vs. Naval Surveillance* (Warrant-scanner expansion, smuggler pushback, civil-liberties challenges).
2. **Fast-Turnover Micro-Arcs (2–14 Days, 3–5 Rapid Beats)**:
   High-turnover, real-world style story arcs spanning just a few in-game days to two weeks, optionally anchored to an active Mega-Trend so disparate stories weave into a coherent galactic narrative:
   * *Corporate Espionage & Boardroom Shake-Up* (e.g., spy/honeypot leak or whistleblower scandal → emergency CEO ouster → twist: atypical rehiring after shareholder revolt OR criminal indictment → congressional/directorate oversight hearing).
   * *Supply-Chain / Fab Shock* (localized refinery/wafer incident → sudden spot-price spike on Computers/Robotics/Alloys → trader rush → emergency reserve release or tariff clash).
   * *Military / Intelligence Disclosure* (classified autonomous-weapons or border-probe leak → rival power diplomatic protest → closed-door defense subcommittee hearing → admiral resignation or emergency defense bill).
   * *Port / Labor Flashpoint* (wildcat dockside strike → port authority lockout threat → automated drone bypass OR wage compromise → cargo backlog clearing).
   * *Courtroom / Regulatory Flashpoint* (controversial orbital safety/zoning/AI-liability ruling → public protest & rival politician grandstanding → appellate reversal or executive veto).
   * *Frontier Discovery & Claim Dispute* (survey ship finds rich vein/derelict/biosignature → speculative stock & mining rush → minor-vs-parent jurisdiction clash → sovereign charter or quarantine).
3. **Staggered Lived-In Micro-History**:
   New games seed 3–4 micro-arcs already mid-cycle alongside active Mega-Trends so the wire feels immediately alive on Day 1.

### 7.2 Anti-Repetition & Combinatorial Novelty Engine (`FastNewsArcs.lua`)
* **Orthogonal Combinatorial Graph**: Compose each micro-arc from independent slots — **Parent Mega-Trend** × **Catalyst** × **Named Real Actor** (real `StockExchange` Megacorp/CEO, real `PoliticsEngine` Leader/Rival/Local Official, or persistent `PoliticalNames` Executive/Admiral/Judge) × **Mid-Arc Twist** (e.g., *atypical rehiring after revolt*, *leaked counter-memo implicating rival*, *emergency gag order*, *whistleblower seeks asylum*, *wildcat sympathy walkout*, *surprise congressional subpoena*) × **Resolution** — producing hundreds of distinct story shapes rather than repeating fixed mad-libs.
* **Global Cooldown & Novelty Ledger**: Enforce per-archetype cooldowns (`45–60` days), per-twist cooldowns (`90` days), per-megacorp/actor cooldowns (`30` days), and phrase-block LRU deduplication in `InterCastWriter.lua`.
* **Causal Continuity Callbacks**: Every beat explicitly references the prior beat's concrete event and the parent Mega-Trend (e.g., *"three days after the emergency board vote"*, *"as the months-long compute hardware squeeze deepens"*).

### 7.3 Real Gameplay Ripples (Zero-Meta) & Tooling
* Micro-arcs trigger authentic, temporary gameplay ripples: ISX megacorp share shocks (`StockExchange`), short-term local commodity price spikes (`MacroGalaxyEngine` / `Economy`), and political scandal/approval jolts (`PoliticsEngine`) — strictly zero-meta in prose and UI.
* Expose active Mega-Trends and Fast Micro-Arcs in the `Ctrl+I` Debug screen (`DebugGalaxySim.lua`) and in the standalone CLI simulator (`scripts/storyline_sim.py` — supporting 14-day & 60-day fast-arc repetition audits).

---

## 8. Phased Rollout & Verification Plan

| Milestone | Scope | Verification Criteria |
| :--- | :--- | :--- |
| **M1 — Two-Tier News & Zero-Meta Wire** *(Completed)* | Tiered `MAJOR`/`REGIONAL` buffers (`MAX_ARTICLES = 600`), ambient eviction priority, time-accel throttling, chronological sorting, `systemPath` anchoring, zero-meta template audit, 5-beat mix, `Locate on Map` & Faction/Politician filter. | Accelerated `10000x` docked test (1–2 in-game years): verify political, frontline, and growth stories are never flushed by filler; grep/inspect wire output to confirm zero `war score %` / `tension %` / `staging %` / `strain` strings. |
| **M2 — Promises, Trade-Offs & Minor Agency** *(Completed)* | Promise catalog (`±15–25%` prices, `±2–4%` taxes, `0.5x–3x` docking fees, `+35–75%` bounties), multi-beat promise lifecycle, player-action influence hooks, minor faction rotating pulse + governance/ideology clash rules, recurring rivals + local officials. | Lua sim test + in-game docked fee/commodity/bounty verification confirming trade-offs apply after 7-day grace and player hauling/cartography/bounties tilt active promises. |
| **M3 — Diegetic Governance UI & Opposition Watch** *(Completed)* | Strip Strengths/Flaws/Report Card/Keys/Strain from `06-interCastNews.lua` & `map-sector-view.lua`; add Public Pledges, Posted Pilot Law, Authentic Confidence Framing, Opposition Watch, Press Clippings, and Concise Map Pilot Brief. | Visual inspection of `InterCast -> Political Status` and `SectorView` sidebar confirming zero raw meta-stats leak and no headlines appear in the map sidebar. |
| **M4 — C++ `SectorMap` Overlays & Lens Bar** *(Completed)* | `MapOverlayDot`, `MapOverlayArc`, `FactionTintOverride`, `m_neutralBubbleDimFactor`, `GetHoveredOverlayDot()`, `GetExpansionProspects()`, 8-lens Left-Sidebar Panel, Lower-Right Legend & stackable News Activity Dots. | `cmake --build build --target pioneer build-data -j 8` & `./build/unittest`; zoom sweep from `2 ly` to `1000+ ly` verifying wide-scale News dots, Frontlines, Intended Growth arcs, hover tooltips, and normal click selection. |
| **M5 — Fast-Turnover News & Mega-Trends** *(Planned)* | `FastNewsArcs.lua` combinatorial 2–14 day micro-arcs nested under multi-month Thematic Mega-Trends, global cooldown/novelty ledger, causal callbacks, ISX/market/scandal ripples, `Ctrl+I` & CLI simulator support. | 14-day and 60-day CLI simulator & Lua audits verifying rapid multi-beat turnover, 0 back-to-back archetype/twist repeats, 0 forbidden meta strings, and clean `./build/unittest`. |
