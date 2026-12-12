# Plan M: Galactic Politics, Governance & Living Elections

**Document Version**: 1.3  
**Status**: Completed (Phases 1–3 / M1–M7 — Shipped in v2026.12.11.1-expanse)  
**Priority Tier**: Plan M (Macro Geopolitics & Living Simulation — builds on Plans J3, K, I, TaxAuthority, ISX & InterCast)  
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](../01_EXPANSE_LONG_TERM_ROADMAP.md)  

---

## 1. Strategic Vision & Cause-and-Effect Loop

**Pioneer: Expanse** already simulates dynamic crises (`MacroGalaxyEngine.lua`), territorial border wars (`Plan J3`), cartography-driven frontier station building (`Plan K`), faction taxation (`TaxAuthority.lua`), interstellar equities (`StockExchange.lua`), and galactic journalism (`InterCast.lua`). Today, those systems are driven primarily by weighted timers and probabilities.

**Plan M** supplies the **"Who"** and **"Why"** behind the map: named political leaders, distinct governing institutions, integer-indexed local officials down to starports and planetary districts, real market- and crisis-driven resource strain, private vs. reported public opinion, and issue-activated elections. Instead of a faction randomly building an outpost or starting a border war, a named leader wins office on a concrete platform born from the galaxy's lived economic and military pressures—and then alters real gameplay levers across the sector.

```mermaid
flowchart LR
    R["1. Real Galaxy Conditions<br/>(Market/Crisis Resource Strain,<br/>Border Losses, Trade Booms)"] --> O["2. Demographic Sentiment<br/>(True Private Sentiment vs.<br/>Reported Polls / Fear Mask)"]
    O --> T["3. Issue-Activated Turnout<br/>(Dormant Voters Pulled to Polls;<br/>Bundled Ballots Counted Together)"]
    T --> P["4. Dynamic Platforms & Selection<br/>(Elections, Snap Votes, AGMs,<br/>Succession, or Coups)"]
    P --> L["5. Named Leader & Mandate<br/>(2 Strengths + 1 Flaw;<br/>Expansion & Policy Priority)"]
    L --> A["6. Executive Directives & Gameplay Impact<br/>(New Stations/Outposts, Takeovers,<br/>Wars & Surges, Prices, Taxes, InterCast)"]
    A --> R
```

---

## 2. Six-Layer Galactic Government Tree

Every inhabited world in Pioneer sits inside a six-layer physical and political hierarchy. Power, laws, taxes, and strategic mandates flow **downward**; votes, tax revenue, market strain, strikes, and revolutions flow **upward**.

```mermaid
flowchart TD
    L1["1. Major Power Bubble<br/>(Federal / National Capital — e.g., SolFed, CIW, Haber Corp)"]
    L2["2. Nested Minor Faction Bubble<br/>(State / Province / Subsidiary / Noble House — Plan K 80/20;<br/>plus 20% Sovereign Independent States)"]
    L3["3. Star System<br/>(County / Constituency / Garrison District)"]
    L4["4. Planet / Moon<br/>(Planetary Government / Viceroy / Site Director)"]
    L5["5. Space Stations & Starports<br/>(Port Authority — Trade, Customs, Fuel, Docking)"]
    L6["6. Non-Visible Planetary Cities & Habitats<br/>(Mass Population via 5 System-Derived Demographic Blocs)"]

    L1 -->|"Laws, Federal Taxes, War Posture, Plan K Mandates"| L2
    L2 -->|"Regional Budgets, Patrols, Staging Depots"| L3
    L3 -->|"System Jurisdiction, Security, Markets"| L4
    L4 --> L5
    L4 --> L6
    L6 -.->|"Votes, Sentiment, Tax Base, Strikes & Unrest"| L3
    L5 -.->|"Commodity Prices, Trade Volume, Fuel/Food Strain"| L3
    L3 -.->|"Electoral Votes / MPs / Tithes / Revolt"| L2
    L2 -.->|"Seats, Coalition Support, Coups, Secession"| L1
```

| Layer | Real-World Analogue | In-Game Entity | Primary Political Role |
| :--- | :--- | :--- | :--- |
| **1. Major Power Bubble** | Federal / National Government | Top-tier superpower (`Solar Federation`, `CIW`, `Haber Corporation`, etc.) | Holds Head of State, Governing Body, Policy Mandate, Tax/Contraband policy, and Plan K/J3 strategic direction. |
| **2. Minor Faction Bubble** | State / Province / Subsidiary / Duchy | Nested Minor Faction (`Plan K` 80%) or Sovereign Independent (20%) | Holds Regional Governor / VP / Duke, regional sentiment, Staging Depots, and legislative seats or coalition leverage. |
| **3. Star System** | County / Constituency | Inhabited `StarSystem` | Aggregates 4-axis Resource Strain, electoral district / riding votes, garrison posture, and System Representative flavor slot. |
| **4. Planet / Moon** | Municipal / Planetary Council | Inhabited body (`Earth-like`, `Mining Rock`, `Habitat`) | Hosts Planetary Council flavor slot and weights demographic blocs by planetary population and economy. |
| **5. Space Stations & Starports** | Port Authority | Orbital & surface `SpaceStation` instances | Hosts Port Director flavor slot, live commodity markets, docking fees, and local Station Comms civic bulletins. |
| **6. Non-Visible Planetary Cities** | Mass Electorate / Workforce | 5 system-derived **Demographic Blocs** | Represents billions of surface/habitat citizens without per-citizen simulation overhead. |

### Local Officials (Layers 3–5): Narrative Flavor & Promotion Pipeline
* **No Direct Macro Levers**: Star System, Planetary, and Starport officials do **not** directly alter macro taxes, war declarations, or Plan K directives. They exist as named civic flavor and the organic talent pipeline for higher office.
* **Lazy Popularity & Publicity**: A local official's popularity is derived lazily from observable local conditions—station trade volume/profitability, low Resource Strain, and crisis survival.
* **Upward Promotion Ladder**: When higher-tier vacancies or election cycles open, high-popularity local officials roll for promotion (`Starport Director -> Planetary Council -> System Representative -> Minor Faction Governor -> Major Power Candidate`). Only upon promotion is their compact integer record copied into the persistent **Active Roster**, maintaining **0 bytes** in save JSON until promoted.

### Lightweight Layer 6 Simulation (5 Demographic Blocs)
Every populated system derives weights across five **Demographic Blocs** from its existing planetary population, body types, and economic profile:
1. **Urban Core / Planetary Cities** *(dominant on high-population Earth-like worlds)* — prioritizes **Food prices**, **Outbreak healthcare**, and **Taxation**.
2. **Industrial Miners & Orbital Dockers** *(dominant in mining, ringed gas-giant, and refinery systems)* — prioritizes **Fuel prices**, **Ore demand**, and **Labor rights** (primary driver of `LABOR_STRIKE`).
3. **Merchants & Port Operators** *(dominant in commercial hubs and high-traffic starports)* — prioritizes **Trade tariffs**, **Piracy/Security**, and **ISX stability**.
4. **Frontier Colonists & Homesteaders** *(dominant in low-population outer colonies and Plan K outposts)* — prioritizes **Expansion support**, **Local autonomy**, and **Supply access**.
5. **Military & Security Veterans** *(elevated in border systems, garrisons, and dictatorships)* — prioritizes **Border defense**, **Lost territory**, and **Law & Order**.

---

## 3. Six Playable Governance Models & Turnover Timeframes

Pioneer's `Polit::GovType` (`src/galaxy/Polit.h`) maps onto **six mechanically distinct governance models**. Timeframes are tuned to hyperspace travel (where jumps advance weeks/months) and future empire-management play (where years pass), emulating US and UK political cadences. On a new game, Major Power clocks are **staggered** so political events unfold naturally every 2–4 in-game months somewhere in the galaxy.

| Governance Model | `GovType` Mapping | Executive & Governing Body | Term & Turnover Rules | Mechanical Signature |
| :--- | :--- | :--- | :--- | :--- |
| **Federal Republic** *(US-style)* | `EARTHDEMOC`, `LIBDEM`, `EARTHCOLONIAL` *(Colonial Territory)* | **President** + **Senate / Assembly** *(+ parent-appointed Colonial Governor)* | **4-year** Presidential term (**2-term limit**); **2-year Midterm** legislative elections. | Divided executive/legislature creates **gridlock**, slowing sudden tax hikes or war declarations and telegraphing shifts on InterCast. `EARTHCOLONIAL` systems (e.g., in `001_Solar_Federation.lua`) operate as non-voting Colonial Territories under parent-appointed Governors until developed. |
| **Parliamentary Confederation** *(UK-style)* | `CISSOCDEM`, `CISLIBDEM`, `SOCDEM` | **Prime Minister / Chancellor** + **Parliament** | **Up to 5-year** term (**no term limit**); early **Vote of No Confidence** (`< 50%` coalition) or **Snap Election**. | Coalition partners bolt during prolonged famines or lost wars, triggering rapid mid-term **Snap Elections** and compromise mandates. |
| **Corporate Board / Oligarchy** | `CORPORATE`, `PLUTOCRATIC` | **CEO** + **Board of Directors** | **1-year Annual General Meeting (AGM)**; mid-year **Emergency Boardroom Coup** after 2–3 bad ISX/trade quarters. | No citizen ballots; profits and ISX performance rule. Worker anger bypasses ballots and erupts as `LABOR_STRIKE` or sabotage. |
| **Military Dictatorship / Junta** | `EARTHMILDICT`, `MILDICT1`, `MILDICT2`, `EMPIREMILDICT` | **Supreme Marshal** + **High Command Council** | **For Life** (or overthrown). Power rests on 3 **Keys to Power**: *Military*, *Security*, and *Economic Elites*. | Instant war/policy pivots and tight contraband order, but ruler death or military defeat sparks **Coups** or **Succession Crises**. |
| **Hereditary Monarchy / Empire** | `EMPIRERULE` | **Monarch** + **Privy Council / Noble Houses** | **For Life** → passes to named **Heir** (backed by nested Minor Faction Houses). | High stability during long reigns; weak or disputed heirs invite Noble House ultimatums and secession pressure. |
| **Single-Party Planned State / Technocracy** | `COMMUNIST`, Scientific Communities | **Chairman / Director** + **Central Committee / Academy** | **For Life** or **5-Year Party Congress** internal selection. | Laser-focused **Plan K** megaprojects (Science Outposts, Agri-Domes) even when unprofitable; brittle if supply chains fracture. |

### Unmapped / Non-Standard `GovType` Handling
* **`GOV_NONE` (Uninhabited / Ungoverned)**: No political offices, no demographic blocs, no strain tracking, and no elections.
* **`GOV_DISORDER` (Lawless / Warlord Territory)**: Heavily weighted in frontier/pirate factions (e.g., `Obsidian Union`, `Dagger Union`, `Rim League` in `data/factions/`). No formal elections or legislatures; led by a deterministic **Warlord / Syndicate Boss** with high turnover via violent coups/challenges, elevated piracy/`INSURGENCY` pressure, and primary eligibility as targets for neighboring Annexation or Stabilization Directives.

### Time Acceleration & Chronological Catch-Up Simulation
While active flight runs 1:1 real-time, hyperspace jumps advance days, weeks, or months, and docked time acceleration (`1000x`–`10000x`) advances months or years quickly:
* **Incremental Time-Slicing**: `PoliticsEngine.lua` mirrors `MacroGalaxyEngine.lua`'s incremental time-slicing (`MAX_DAYS_PER_SLICE`, `catchupPending`) so multi-year jumps or `10000x` docked waits never stall the UI thread.
* **Strict Chronological Event Queue**: All due political events (elections, midterms, AGMs, pre-rolled natural deaths, coups, directive milestones, and policy grace cutovers) are processed strictly in **chronological timestamp order**.
* **Distributed InterCast Timestamps**: When a single jump or wait spans multiple sequential events, each resolves in order and generated InterCast articles are timestamped across the elapsed period rather than clumped onto arrival time.

---

## 4. Compact Integer-Indexed Name Registry (`PoliticalNames.lua`) & Universal Mortality

To create the living feel of **thousands of named individuals** across Major Powers, Minor Factions, Star Systems, Planets, and Starports without bloating save files:

### Integer-Indexed Lookup & Lazy Derivation
1. **Static Lookup Tables (`data/libs/PoliticalNames.lua`)**:
   - Integer-indexed arrays `FIRST_NAMES_M`, `FIRST_NAMES_F`, `SURNAMES`, and `OFFICE_TITLES` (keyed by governance model and tier).
   - A person's complete identity is stored as a tiny integer record (`{ f = int, l = int, g = 0|1, birthYear = int, traits = int, affil = int, integrity = int, hiddenMotive = int }` or packed 53-bit integer) instead of repeated strings (`affil` encodes a 3-bit party/clique affiliation ID).
2. **Zero-Byte Lazy Resolution & Next-Leader Derivation (`successionGen`)**:
   - Untouched local offices at Star Systems, Planets, and Starports store **0 bytes** in save JSON (`successionGen = 0`), deterministically resolving from `(systemSeed, bodyIndex, officeSlot, 0)` via `Rand`.
   - **Succession / Replacement**: When a local official dies, retires, gets voted out, or is assassinated, a single sparse entry is persisted: `officeState[slotKey] = { gen = gen + 1, termStartYear = currentYear }`. Feeding `gen + 1` into the same resolver deterministically derives a brand-new named individual with `birthYear` anchored relative to `termStartYear` (`termStartYear - rand(32, 60)`), ensuring replacements match the current era rather than spawning elderly.
   - **Promotion onto the Galactic Stage**: When a local official climbs to Minor Governor or runs for Major Power leadership, their exact compact integer record is copied into the **Active Roster** so the same person rises through the ranks, while their old local office increments `gen` (`0 → 1`) to spawn their local successor.
   - **Hereditary Dynasty Rule (Monarchies / Noble Houses)**: Peaceful heir succession increments `gen + 1` while preserving `lastIdx` (dynasty surname) and rolling a new `firstIdx` and younger `birthYear`; the surname resets only if the ruling house is overthrown.

### Deterministic Pre-Rolled Mortality, Health Foreshadowing & Coups
* **Pre-Rolled `naturalDeathYear` & `healthTrait`**: Every official's `naturalDeathYear` and optional `healthTrait` are derived deterministically from their identity seed at resolution time (**0 extra save bytes** for untouched offices), naturally supporting occasional early deaths from chronic health conditions without per-year RNG ticks across thousands of NPCs.
* **InterCast Health Foreshadowing**: Because natural death dates are known ahead of time, `PoliticsEngine` emits authentic **InterCast health rumors and succession speculation** 2–6 months prior to an aging or ill leader's passing.
* **Violent / External Overrides**: Dictators with collapsing Keys to Power, unpopular monarchs, or scandal-ridden leaders can fall to NPC-driven coups or assassinations even without player involvement. Violent removals (NPC coups, NPC assassinations, or player `Assassination.lua` contracts) override the pre-rolled date and immediately increment `successionGen`.

### Save Schema, Append-Only Registry & Border-Shift Rules
* **Versioned Serialization**: `Serializer:Register("PoliticsEngine", ...)` persists `schemaVersion` and `nameRegistryVersion` for clean forward migration and backwards-compatible loading of pre-M saves.
* **Append-Only Name Tables**: `FIRST_NAMES_M`, `FIRST_NAMES_F`, `SURNAMES`, and `OFFICE_TITLES` in `PoliticalNames.lua` are strictly **append-only** across patches so saved integer indices never shift.
* **Border-Shift Office Reset**: Sparse local office state is keyed by `(systemPathKey, bodyIndex, officeSlot)` along with `ownerFaction`. When a system changes ownership under Plan K adaptive borders or Plan J3 conquest, `officeState` increments `gen + 1` with `termStartYear = currentYear` and re-resolves the office under the new controlling faction's governance model and titles; if the displaced official was already in the **Active Roster**, they retire or move to an exiled/opposition pool cleanly.

---

## 5. Market & Crisis-Driven Resource Strain

Every inhabited system maintains four lightweight **Strain Gauges** (`0` to `100`):
* `fuelStrain`: Hydrogen / Military Fuel scarcity and price spikes.
* `foodStrain`: Grain, Animal Meat, Fruit & Veg, and Water deficits.
* `industrialStrain`: Ore, Metals, Industrial Machinery, and Electronics bottlenecks.
* `civilStrain`: Crime, war exhaustion, tax burden, and medical shortages.

**Strain Drivers & Relief**:
* **Upward Pressure**: Station commodity shortages/price spikes above baseline (including heavy player or NPC bulk purchasing), high tax rates (`TaxAuthority.lua`), war exhaustion, and active `MacroGalaxyEngine` crises (`FAMINE` → Food, `OUTBREAK` → Civil/Food, `BLOCKADE`/`EMBARGO` → Fuel/Food/Industrial, `LABOR_STRIKE` → Industrial/Civil).
* **Downward Pressure**: Player, NPC, and Plan A autonomous `AUTO_TRADE` / `AUTO_MINE` fleet deliveries, crisis resolution, and completing an aligned **Plan K Expansion Outpost** (e.g., a new Refinery Outpost relieves regional `fuelStrain`; a new Agri-Colony relieves `foodStrain`).

### Sparse Delta Storage & Lazy Mean-Reversion
* **No Dense Galaxy-Wide Storage**: Storing dense per-system strain across tens of thousands of populated systems is explicitly prohibited.
* **Active-Delta Persistence**: `systemStrain[systemPathKey] = { fuel, food, ind, civil, updatedAt }` is persisted **only** for systems actively perturbed from their seed-derived baseline (active crises, border fronts, active Plan K/M Directives, heavy player or Plan A fleet trade, or recently visited systems).
* **Lazy Decay & Pruning**: On read or periodic sparse sweep, gauges lazily decay back toward their seed-derived baseline using `(now - updatedAt)`. Once a system returns within epsilon of baseline, its entry is **pruned/deleted** from the table, keeping save footprint in the tens-to-low-hundreds of KB.

---

## 6. Population Opinion, Preference Falsification & Issue-Activated Voter Turnout

### True Private Sentiment vs. Public / Reported Approval
Per-system `True Sentiment` and `Reported Approval` use the same **sparse delta + lazy decay + baseline pruning** pattern as Section 5—untouched systems resolve deterministically from baseline with **0 save bytes**. Each tracked system maintains two distinct opinion values:
1. **True Sentiment (Private)**: Driven directly by local Resource Strain, taxes, war outcomes, and recent crisis relief. Determines real votes, strikes, and `INSURGENCY` risk.
2. **Reported Approval (Public Polls)**: Published by InterCast.
   - **Democracies / Confederations**: Tracks True Sentiment with realistic polling noise and **shy frontier populist error** (frontier blocs under-report to capital pollsters).
   - **Dictatorships / Corporate States**: Applies a **Repression Fear Mask**. InterCast may report *"94% Confidence in Supreme Marshal Vane"* while True Sentiment has rotted to `22%` under high food/fuel strain—hiding instability until a crisis, defeat, or leader death shatters the mask into sudden `INSURGENCY` or a military coup.

### Issue-Salience Voter Activation & Bundled Ballots ("Pull-to-the-Polls")
Each Demographic Bloc holds stances (`-100` to `+100`) across core policy axes (*Fuel Subsidies*, *Grain/Food Tax*, *Border Defense*, *Expansion Focus*, *Contraband/Trade Law*) and is split into three turnout groups:
* **Always-Voters (`30–40%`)**: Vote in every election regardless of conditions.
* **Conditional / Dormant Voters (`40–50%`)**: Stay home by default unless **at least one** high-salience issue crosses their **Activation Threshold** (e.g., `fuelStrain >= 60`, active `FAMINE`, steep tax hike, or nearby `BLOCKADE`).
* **Apathetic / Suppressed (`10–25%`)**: Rarely participate (or blocked under autocracy).

> **Worked Example — Fuel Surge Tipping a Grain Tax Vote**:  
> A SolFed mining system has 10M Miners & Dockers with `35%` baseline turnout. Most dormant miners quietly oppose a proposed **Grain Tax** (they import all food), but that tax alone isn't painful enough to pull them to the polls. When regional **Hydrogen Fuel** reserves run dry and `fuelStrain` hits `68`, dormant miners flood the ballot box (`35% → 78%` turnout) to back the **"Energy Sovereignty"** candidate—and **every bundled issue on their ballot** (including their opposition to the Grain Tax) is counted alongside it, defeating a Grain Tax bill that InterCast polls projected would pass easily.

---

## 7. Political Parties, Ideological Leanings & Hidden Leader Motives

### 7.1 Two-Axis Ideological Compass
Every Demographic Bloc, party, and named official sits on a two-axis political compass:
1. **Autonomy vs. Collective Axis**:
   - **Autonomist / Localist** (*"Collective view of independence — uniting tightly on direct personal and local threats"*): High voting discipline when hit directly (fuel spikes, tax hikes, border raids); skeptical of distant federal spending, foreign relief, or central mandates.
   - **Collectivist / Federalist** (*"Independent view of the collective — investing in shared programs while debating priorities internally"*): Backs system-wide crisis relief, science charters, and central regulation, but is more prone to internal coalition fracturing when sub-group priorities collide (e.g., Urban food subsidies vs. Academic science outposts vs. Miner wage/fuel protections).
2. **Security / Order vs. Open / Market Axis**:
   - Strong military patrols, strict contraband enforcement, protective tariffs, and assertive defense vs. low tariffs, diplomatic treaties, free ports, and deregulation.

Each Demographic Bloc pairs a **Baseline Leaning** (e.g., Urban Core leans Collectivist; Frontier Colonists lean Autonomist; Miners swing hard on Fuel/Labor) with **Active Issue Pain**—driving depressed turnout or party defections when their own party fails them.

### 7.2 Parties, Coalitions, Cliques & Court Factions by Governance Model

| Governance Model | Party / Affiliation Structure | Named Factions / Wings | Gameplay Effect |
| :--- | :--- | :--- | :--- |
| **Federal Republic** *(US-style)* | **2 Big-Tent Parties** (+ rare Frontier Independents) | **Federal Union Party** *(Collectivist / Core Stability & Science)* vs. **Frontier Sovereignty Party** *(Autonomist / Low Tax, Energy & Defense)* | Same party in Presidency + Senate = fast Directives; split control after 2-yr Midterms = gridlock & watered-down bills. |
| **Parliamentary Confederation** *(UK-style)* | **4–5 Multi-Party Blocs** forming Coalitions | **Social Democratic Alliance**, **Free Worlds Liberals**, **Industrial Labor Bloc**, **Colonial Heritage**, **Science Caucus** | No single party holds `>50%` alone; 2–3 parties form a **Ruling Coalition**. Junior-partner walkouts trigger **No Confidence & Snap Elections**. |
| **Corporate Board** *(Haber)* | **3 Executive / Shareholder Blocs** | **Extraction Hardliners**, **Dividend Hawks**, **Acquisitions Division** | Contest Board seats at the Annual AGM and trigger **Boardroom Coups** during ISX slumps. |
| **Military Dictatorship** *(Junta)* | **Banned Opposition + 3 Regime Cliques** | **Fleet Hardliners**, **Internal Security**, **State Oligarchs** + underground **Rebel Cells** | Behind-the-scenes clique rivalry; sidelining a clique spikes **Coup** risk, while Rebel Cells feed `INSURGENCY`. |
| **Hereditary Monarchy** | **3 Court Factions & Noble Houses** | **Crown Centralists**, **Ducal Autonomists**, **Chartered Guilds** | Nested Minor Faction Houses align with a Court Faction and press the Monarch or Heir for concessions. |
| **Planned State / Technocracy** | **Single Party with 3 Internal Wings** | **Orthodox Planners**, **Pragmatic Reformers**, **Frontier Visionaries** | Compete internally at every **5-Year Party Congress** to set the next multi-system Plan K mandate. |

### 7.3 Public Stance vs. Hidden Leader Motives (Flip-Flops & Covert Sabotage)
Mirroring Population Preference Falsification, every leader and candidate carries both a **Public Platform** and a private **Sincerity / Hidden Motive** profile:
* **True Believer (`~60–70%`)**: Genuinely pursues their campaigned mandate.
* **Pragmatist / Opportunist (`~20–25%`)**: Quietly bends or cuts backroom deals under lobby, war, or coalition pressure.
* **Duplicitous / Captured (`~10–15%`)**: Campaigns loudly on one promise (e.g., *"Crush Fuel Prices!"*) while serving a conflicting hidden agenda (*Energy Cartel Backed*, *War Profiteer*, *Tax Skimmer*, or *Power Consolidator*).

**Two Behaviors in Office**:
1. **Overt Flip-Flop**: Shelves or reverses their promised directive after taking office, triggering immediate *"Betrayed Mandate"* backlash.
2. **Covert Sabotage / Quiet Manipulation**: Continues making loud InterCast speeches against high fuel prices while quietly stalling Plan K Refinery Staging Depots, approving export quotas, or protecting cartel margins—actively making fuel prices **higher** behind the scenes.

**Detection, Leaks & Fallout**:
* **No Raw Motive UI**: Raw hidden-motive values are never exposed as player-facing UI stats.
* **Sparse Stance & Lobbying Ledger**: Active Roster officials maintain a compact sparse log (`{ officialId, issueAxis, stanceOrLobby, year }`) recording major campaign pledges and player lobbying commitments.
* **Action-vs.-Rhetoric Drift & Career Reversals**: Rising strain contradicting public rhetoric gradually erodes voter trust. When an official later votes, decrees, or stalls a directive against an earlier campaign pledge or lobbied position, InterCast generates *"Career Reversal"* / *"Broken Pledge"* investigative news.
* **Investigative Exposés & Clique Leaks**: Covert actions accumulate Exposure Risk (higher under free press in Democracies/Confederations; leaked by rival cliques in Dictatorships/Boards). Exposure drops a major InterCast scandal, crashes Approval & `ISX` stocks, triggers Impeachment / No-Confidence / Boardroom Coup pressure, and breeds voter cynicism.
* **Player Tie-In**: Low-integrity or opportunist officials are cheaper, more receptive targets for Player Dark-Money Lobbying (Section 10), and InterCast scandal/reversal coverage moves `ISX` equities.

---

## 8. Dynamic Platforms, Leader Archetypes & Real World Mandates

Candidates and ballot referendums are **generated from real recent faction history**, never pure RNG:

| Triggering Galaxy Condition | Generated Platform / Mandate | Concrete Gameplay Effects |
| :--- | :--- | :--- |
| Sustained `fuelStrain` / Refinery deficits | **Energy Sovereignty** | Plan K prioritizes **Gas Giants & Refinery Outposts**; fuel haul subsidies; lowers regional fuel prices over time. |
| `FAMINE` crises / high `foodStrain` | **Breadbasket Renewal** | Plan K prioritizes **Earth-like / Water Agri-Colonies**; tariff-free food imports; higher relief payouts. |
| Low unrest + high treasury / science hubs | **Deep Frontier Science** | Plan K funds **Distant Science Outposts** (`80–350 ly`); Cartography Finder's Charter bonuses. |
| Lost `Plan J3` border system / high piracy | **Revanchist / Security Hawk** | Tighter contraband/police scans (`Plan I`), reduced truce patience, faster border tension buildup. |
| High merchant share / stagnation | **Free-Port Deregulation** | Lower `TaxAuthority` rates, looser contraband checks, `ISX` market rally bias. |

Each Major Power leader also rolls **2 Strengths + 1 Flaw** (e.g., *Logistics Architect*: `-20%` Plan K staging time; *Iron-Fisted*: `-30%` piracy/crime but masks dissent; *Populist Spender*: `+15%` approval but slowly raises tax pressure).

---

## 9. Active Leader Directives — Executive Initiatives That Move the Map

Leaders are not passive stat modifiers. Every Major Power leader (and ambitious Minor Faction governor) actively proposes and executes **Named Executive Directives** that physically reshape the 3D Macro Map: founding new stations and outposts, hunting Earth-like or fuel-rich systems, absorbing Independent worlds, or starting and prolonging wars.

### Directive Catalog & Direct `MacroGalaxyEngine.lua` Hooks

| Executive Directive | Leader Trigger | Direct `MacroGalaxyEngine` / Map Action |
| :--- | :--- | :--- |
| **Fuel Extraction Charter** *(e.g., "Vance Refinery Corridor")* | High `fuelStrain` or *Energy Sovereignty* mandate | Commands `tryRunBackgroundSurveyors` to hunt nearby unaligned **Gas Giant / Ringed Fuel Systems**, immediately calls `launchExpansionProject` with state-subsidized staging to build a **Fuel Refinery Outpost**, pushes borders on completion, and lowers regional fuel prices. |
| **Habitable Colony Charter** *(Earth-Like / Water Hunt)* | High `foodStrain`, population pressure, or *Breadbasket* mandate | Issues a state-backed **Cartography Bounty** (paying players bonus Finder's Charter payouts in `Cartography.lua` for Earth-like / Water world scans) + accelerated NPC sweeps; once found, commissions a **Tier 3 Colonial Starport** via `launchExpansionProject`, creating a major new populated hub on the map. |
| **Deep Frontier Science Expedition** | *Deep Frontier Science* mandate or healthy surplus | Directly commissions a **Distant Science Outpost** (`80–350 ly` beyond borders) around a Neutron Star, Black Hole, or anomaly via `launchExpansionProject`, planting new deep-space outposts on the galaxy map. |
| **Industrial / Mining Frontier Push** | High `industrialStrain` or Corporate growth target | Commissions **Tier 2 Mining Outposts** in metal-rich or ringed systems to feed shipyards and war logistics. |
| **Territorial Takeover / Annexation Order** | Expansionist / Hegemon / Corporate merger drive | Actively directs `tryAdvanceIndependentDiplomacy` or spawns a targeted `BLOCKADE` campaign (`ForceSpawnCrisis` / `activeCampaigns`) against a neighboring Independent world or rival frontier system—via **Hostile Annexation** or **Diplomatic Incorporation**—folding the system into the Major Power on the 3D Sector Map. |
| **War of Choice / Border Reclamation** | *Revanchist Hawk* or cornered autocrat ("wag the dog") | Shatters a cooling treaty (`setTreaty` override / border tension spike) to launch a deliberate `BLOCKADE` campaign targeting a strategic border system (such as a lost world or rival fuel hub). |
| **War Continuation / Surge Directive** | Hawkish leader refusing armistice | Overrides normal `Plan J3` War Exhaustion armistice triggers—vetoes peace talks, levies emergency war taxes, and dispatches extra frontline waves to force a decisive annexation (at steep risk of spiking `civilStrain`, Parliamentary revolt, or a Military Coup if the surge stalls). |
| **Executive Peace Summit** | Trade / Diplomatic leader during costly war | Initiates a `PEACE_SUMMIT` to conclude an active border war early via `concludeCampaign` / `setTreaty`, reopening trade lanes and lifting `ISX` equities. |

### Institutional Gatekeeping (Vote Math & Governance Control)
* **Federal Republic (100-Seat Senate)** & **Parliamentary Confederation (100-Seat Parliament)**: Seats are distributed among party blocs at each election or midterm. Each bloc evaluates a proposed Directive via `ideologicalAlignment + strainUrgency + leaderWhipBonus - scandalPenalty + lobbyingModifier`; passage requires `> 50` seats. In Federal Republics, opposition control creates gridlock and watered-down bills; in Parliamentary systems, losing a confidence-tagged War Surge or Annexation vote collapses the coalition into an immediate **Snap Election**.
* **Corporate Board (100 Voting Shares across 3 Blocs)**: Evaluates projected ROI, `ISX` trend, and treasury delta; passes at `> 50` shares. Two to three consecutive negative quarters drop CEO support into **Boardroom Coup** range.
* **Military Dictatorship (3 Keys to Power: *Military*, *Security*, *Economic Elites* — `0–100` each)**: Issued **immediately by decree**, but failed directives or severe strain drain the associated Key; average Keys `< 40` or any single Key `< 20` triggers a **Military Coup**.
* **Hereditary Monarchy (Noble House Loyalty `0–100`)**: Decrees proceed directly, but low Noble House loyalty (`< 35`) triggers ultimatums, blocked levies, or secession pressure.
* **Planned State / Technocracy (Central Committee — 100 Votes across 3 Internal Wings)**: Approves sweeping multi-system **5-Year Megaproject Charters** (`> 50` wing votes) regardless of short-term profitability; supply-chain fractures erode Orthodox Planner support.

### Anti-Runaway & Balance Guardrails
* **Macro War Cap Compliance**: All leader-triggered Wars of Choice and Hostile Annexations MUST respect `MacroGalaxyEngine.lua`'s `getMaxTerritorialWars()` cap (scaling with `UniverseOptions` `crisisIntensity`).
* **Directive Concurrency & Cooldowns**: Major Powers are capped at `1–2` concurrent Major Directives with per-faction cooldowns between aggressive expansion or war directives.
* **Bounded War Continuation / Surge**: A War Surge extends baseline Plan J3 War Exhaustion armistice thresholds by a hard ceiling (e.g., `+40%` exhaustion tolerance / max `+90` days) rather than permitting infinite war, while sharply escalating `civilStrain` and coup/no-confidence risk.
* **Core Capital Safeguard**: Major Power homeworlds and core capitals cannot be erased by automated directive chains outside an explicit `collapsedFactions` collapse event.

### Policy Implementation Grace Period & Grandfathering
* **7-Day Advance Notice**: When an election, referendum, or directive changes tax rates (`TaxAuthority.lua`) or contraband legality (`Plan I`), the new rules enter a **7-day grace period** announced via InterCast and Station Comms before taking effect.
* **Grandfathered Licences & Active Missions**: Existing player licences (`FactionRoles` Bounty Hunter Licences, Deputy Charters) and already-accepted BBS missions remain **grandfathered** through completion.

### Reactive Defense & External Challenge Gatekeeping (Event-Driven)
* **Immediate Self-Defense Bypass (All Governments)**: Local fleets and patrols immediately defend attacked systems or Builder Convoys without waiting on legislative votes.
* **Governance-Specific Escalation Rules**:
  - **Federal Republic**: Emergency defensive war powers cover immediate defense, while counter-offensives and annexations require **Senate War Authorization**. External attacks trigger a *"Rally 'Round the Flag"* polling boost until war exhaustion erodes it.
  - **Parliamentary Confederation**: Can form a temporary **National Unity Coalition**, or swiftly replace a faltering wartime PM via a **No-Confidence Vote**.
  - **Corporate Board**: Pure ROI evaluation—may order the CEO to settle or cede low-value rim systems, or immediately authorize fleet/mercenary retaliation for lucrative fuel or ore hubs.
  - **Dictatorship / Monarchy**: Instant full counter-offensive by decree, carrying severe **Military Coup** risk if the defense collapses.
  - **Diplomatic Deterrence**: Border encroachment can first fire an **Ultimatum / Trade Embargo** event before escalating to full `BLOCKADE` war.

### Leader Report Card & Electoral Accountability
Every approved Directive is tracked with a live **Status** (*Surveying*, *Staging*, *In Progress*, *Delivered*, *Blocked*, *Failed*) in the InterCast Political Status desk and Macro Map Dossier. **Delivered Directives** (new Fuel Outpost anchored, Earth-like Starport built, border system annexed) award a strong incumbent approval and re-election boost; **Failed or Blocked Promises** become ammunition for rival candidates on InterCast (*"Broken Mandate"*), eroding True Sentiment and activating opposition voters.

---

## 10. Player Agency: Voting, Lobbying, Political BBS Missions, Assassinations & Cross-Plan Boundaries

1. **Direct Early / Mail-In Voting (Residency-Gated Tiebreaker)**:
   - Major elections open a **45–60 in-game day Early / Mail-In Voting Window** so players never miss a vote while in hyperspace.
   - **Residency & Citizenship Eligibility**: Anchored directly to `FactionRoles.GetCitizenship()` and `TaxAuthority.GetResidencyInfo()` (which already enforce single-faction citizenship, a 90-day residency lock, and automatic citizenship revocation upon residency transfer). Requires active citizenship/residency tenure (`>= 90` in-game days via `citizenship.grantedAt` / `residencyTimestamp`, or active prior to the voting window opening) to prevent last-minute jurisdiction-hopping.
   - **Missed Voting Windows**: If a long hyperspace jump or `10000x` docked wait skips completely past the 45–60 day window, the player simply misses that cycle (no standing proxy or auto-vote).
   - **Hidden Tiebreaker Swing**: A direct player ballot applies a quiet **`+2%` to `+3%` directional tiebreaker** in the player's home constituency—acting only when the constituency margin falls inside that band, once per election (invisible in UI, logged internally for debug and verification).
2. **Campaign Donations & Policy Lobbying**:
   - **Campaign Contributions**: Donate credits during a campaign to boost media visibility (nudges reported polls, raises friendly turnout, earns standing if the backed candidate wins).
   - **Policy Lobbying**: Spend credits to lobby a Governing Body toward a specific mandate (e.g., fuel expansion or lower trade taxes), recorded in the sparse Stance & Lobbying Ledger (Section 7.3). Optional high-leverage **Dark-Money Lobbying** carries a chance of an **InterCast Scandal Leak** damaging both the official and player standing.
3. **Political BBS Missions (`05-bulletinBoard.lua`)**:
   - **Campaign Courier Runs**: Urgent transport of campaign dossiers, polling data, or rally supplies during active election, midterm, or AGM cycles.
   - **Diplomatic Envoy Transport**: VIP/negotiator transport for Minor Governors, Senators/MPs, or Peace Summit delegations (heightened availability during `PEACE_SUMMIT` or Ultimatum events).
   - **Ballot-Box & Electoral Logistics Hauling**: Time-sensitive transport of sealed frontier ballot pods from Plan K outposts back to constituency capitals during Early/Mail-In Voting windows.
   - **Mid-Mission Disruption Safety**: If a sponsoring candidate or leader dies, or a government collapses mid-mission, the mission either transfers cleanly to the successor/caretaker or closes with a prorated settlement / void notice and zero reputation penalty.
4. **Political Assassination Contracts (`Assassination.lua` + Plan I Witness)**:
   - **Standard High-Tier Targets**: Minor Faction Governors, Senators/MPs, Corporate VPs, and Rival Candidates traveling in escorted convoys.
   - **Major Power Heads of State (Strictly Gated to Major Political Unrest)**: Presidents, Prime Ministers, CEOs, Monarchs, and Supreme Marshals become eligible assassination targets **only during Major Political Unrest** (active `INSURGENCY`, Martial Law, fractured coalition crisis, or brewing coup) aboard heavily escorted diplomatic convoys.
   - **NPC-First Race Condition Rule**: If an active political assassination target dies early via an NPC coup, rival NPC assassination, or pre-rolled natural death before the player strikes, the contract cancels cleanly with a Station Comms / InterCast bulletin and zero reputation penalty.
   - **Consequences**: Triggers immediate Succession Crises, Snap Elections, or Martial Law, sharp `ISX` swings, and superpower-wide **High Treason** bounties if witnessed (`Plan I`).
5. **Cross-Plan Integration & Boundaries (Plans A, J, K & H)**:
   - **Plan J (Military & Deputy Charter)**: `FactionRoles` Deputy Charter and military rank represent law-enforcement/defense service, distinct from elected political office (no seat or legislative veto overlap).
   - **Plan H (Player Station Building) & Plan K**: All Plan M Expansion Directives (`Fuel Extraction`, `Habitable Colony`, `Science Expedition`, `Mining Push`) MUST check and skip any system/body already claimed by a player-owned `ConstructedStationRecord` (Plan H) or an active Plan K `expansionProjects` staging site.
   - **Plan A (Autonomous Fleet)**: Autonomous `AUTO_TRADE` and `AUTO_MINE` traffic feeds directly into local supply/strain relief (Section 5).

---

## 11. Zero-Bloat UI Architecture

To avoid crowding the existing 14-tab station sidebar (`data/pigui/modules/station-view/`), Plan M adds **zero new top-level station buttons**:

* **Macro Galactic Map Dossier (`data/pigui/views/map-sector-view.lua`)**: Adds a compact **Government** block showing Governance Style, Named Leader (+ Age/Term), Active Mandate, Public Approval vs. Unrest indicator, and Next Election/AGM countdown (ships read-only in **M3a** for early visibility).
* **InterCast News → `Political Status` Page (`data/pigui/modules/station-view/06-interCastNews.lua`)**: Dedicated view inside InterCast displaying the 6-Layer Government Tree, Governing Body seats/coalition split, Leader Strengths/Flaws, System Strain drivers, Polls vs. Top Issues, and Election Count breakdowns (including turnout-surge post-mortems).
* **Station Lobby → Contextual `Civic / Ballot` Sub-Tab (`data/pigui/modules/station-view/01-lobby.lua`)**: Lights up during Early/Mail-In Voting windows for citizen voting, and houses Campaign Donations & Lobbying.
* **Bulletin Board (`data/pigui/modules/station-view/05-bulletinBoard.lua`)**: Surfaces Political BBS Missions (campaign couriers, diplomatic envoys, ballot-box hauling) using the existing board without adding top-level tabs.
* **Station Comms**: Emits concise docking bulletins when an election window opens, a referendum passes, a 7-day policy grace period begins, or martial law/unrest is declared.

---

## 12. Phased Implementation Roadmap (Phases 1–3 / M1–M7) & Verification

### Phase 1 — Core Engine, Governance & Elections (`M1`–`M3d`)
| Milestone | Deliverables & Integration |
| :--- | :--- |
| **M1 — Name Registry, Sparse Engine Core & Save Schema** | Implement `data/libs/PoliticalNames.lua` (append-only integer-indexed tables, `affil` bits, deterministic lazy resolver with `successionGen` + `termStartYear`, hereditary surname preservation, deterministic pre-rolled `naturalDeathYear` & `healthTrait`) and `data/modules/MacroGalaxy/PoliticsEngine.lua` core (`schemaVersion`, `nameRegistryVersion`, chronological catch-up queue mirroring `MacroGalaxyEngine` slicing, sparse storage scaffolding, `GOV_NONE` / `GOV_DISORDER` / `EARTHCOLONIAL` mapping, border-shift office reset, minimal debug/InterCast output, backwards-compatible with pre-M saves). |
| **M2 — Sparse Resource Strain & Opinion** | Wire 4-axis sparse per-system Strain (`fuel`, `food`, `ind`, `civil`) with lazy mean-reversion & baseline pruning to commodity markets, Plan A fleet trade, and `MacroGalaxyEngine` crises; add 5 Demographic Blocs, sparse True vs. Reported Opinion (Fear Mask), local Layer 3–5 popularity derivation, and InterCast polling bulletins. |
| **M3a — Leaders, Offices, Mortality, Succession & Read-Only Map UI** | Implement all 6 Governance Models + `GOV_DISORDER` warlords, staggered clocks, pre-rolled mortality + InterCast health foreshadowing, local-to-national promotion ladder (`Layers 3–5 -> Active Roster`), and the early read-only Government block in `map-sector-view.lua`. |
| **M3b — Parties, Ideological Compass & Institutional Seats** | Implement Two-Axis Ideological Compass, 6-model Party/Coalition/Clique/Court/Wing structures, seat/share/Key-to-Power tracking, and institutional vote math (Section 9). |
| **M3c — Dynamic Platforms, Leader Traits & Issue-Activated Voting** | Implement Section 8 history-driven Platform generation + 2 Strengths / 1 Flaw traits, Issue-Salience Voter Activation, Bundled Ballot Counting, Midterms/AGMs/Party Congresses, and InterCast election coverage. |
| **M3d — Hidden Motives, Stance Ledger & InterCast Exposés** | Implement Leader Sincerity / Hidden Motives, sparse `(officialId, issueAxis, stanceOrLobby, year)` Stance & Lobbying Ledger, Exposure Risk, and InterCast *"Career Reversal"* / Scandal Exposé articles. |

### Phase 2 — Active Directives, Player Politics, BBS Missions & Assassinations (`M4a`–`M6`)
| Milestone | Deliverables & Integration |
| :--- | :--- |
| **M4a — Economic & Strategic Directives (Plan K, Taxes, Markets)** | Connect Fuel/Colony/Science/Mining Charters into `MacroGalaxyEngine.lua` `launchExpansionProject` (respecting Plan H/K site-claim exclusions), `Cartography.lua` bounties, `TaxAuthority.lua` & `Plan I` contraband shifts with **7-day grace period + grandfathering**, `StockExchange.lua` impacts, and Leader Report Cards. |
| **M4b — War, Diplomacy, Reactive Defense & Coups** | Implement Takeovers, Wars of Choice, bounded War Surges (respecting `getMaxTerritorialWars()` and core capital protection), Peace Summits, Reactive Defense (Ultimatums, Senate War Authorization, Unity Coalitions), Parliamentary No-Confidence Snap Elections, Military Coups, and NPC Assassinations. |
| **M4c — Covert Sabotage Hooks** | Wire Duplicitous leaders quietly stalling Staging Depots, manipulating export quotas, or driving strain behind public rhetoric until voter drift or M3d InterCast Exposés trigger scandal fallout. |
| **M5 — Full Zero-Bloat UI, Player Politics & Political BBS Missions** | *(Depends on M4)* Add full `Political Status` view to `06-interCastNews.lua`, `Civic / Ballot` sub-tab to `01-lobby.lua` (`FactionRoles` + `TaxAuthority` residency-gated voting with 90-day tenure check, hidden tiebreaker swing, missed-window handling, donations & lobbying), Station Comms bulletins, and Political BBS Missions (`05-bulletinBoard.lua`: campaign couriers, diplomatic envoys, ballot-box hauling with mid-mission disruption safety). |
| **M6 — Political Assassinations** | Extend `data/modules/Assassination/Assassination.lua` with escorted political target convoys, Major Unrest gating for Major Power Heads of State, Plan I High Treason bounties, NPC-killed-first clean contract cancellation, and succession/ISX/InterCast fallout. |

### Phase 3 — Final Soak, Balance Tuning & Playtest Sign-Off (`M7`)
| Milestone | Deliverables & Integration |
| :--- | :--- |
| **M7 — User Playtest Sign-Off, Balance Tuning & Soak Verification** | Primarily user-driven final verification building on incremental Phase 1 and Phase 2 testing: multi-year soak playtesting (multi-month hyperspace jumps & `10000x` docked catch-up bursts), anti-runaway balance tuning, sparse-save size & frame-time sign-off, and pre-M save migration verification. |

### Verification Criteria

#### Phase 1 Checks
1. **Syntax & Load Safety**: `luac -p` passes on all new/modified Lua files; pre-M saves load cleanly and initialize staggered political clocks without errors.
2. **Bundled Turnout Test**: Simulate a `fuelStrain` spike in a mining constituency and verify dormant voter activation surges turnout and flips a bundled secondary referendum (e.g., Grain Tax) against baseline polls.
3. **Fear Mask & Collapse Test**: Drive True Sentiment low inside an autocracy while Reported Approval remains masked; verify an `INSURGENCY` or coup triggers on shock rather than gradual polling drift.
4. **Chronological Catch-Up, Pre-Rolled Mortality & Career Continuity**: Advance game time across multi-month hyperspace jumps and `10000x` docked waits; verify events resolve in chronological order with distributed InterCast timestamps, officials emit health foreshadowing prior to pre-rolled deaths, and promoted local officials retain their exact integer-indexed identity.
7. **Party Splits, Stance Ledger & Hidden-Motive Exposé**: Verify a Parliamentary junior coalition partner walkout triggers a No-Confidence Snap Election, and verify a Duplicitous leader acting against their Stance/Lobbying Ledger generates InterCast *"Career Reversal"* / Scandal Exposé coverage and fallout.
9. **Border-Shift & Office Integrity**: Transfer a system between factions via Plan K borders or Plan J3 conquest and verify `officeState` increments `gen + 1` and re-resolves cleanly under the new faction's governance model without dangling state.
10. **Determinism & Append-Only Registry Safety**: Verify identical galaxy seeds resolve identical officials and `naturalDeathYear` values across fresh loads and save/load roundtrips with `schemaVersion` / `nameRegistryVersion`.

#### Phase 2 Checks
5. **UI Cleanliness**: Verify zero new top-level station sidebar buttons are added and all political workflows function cleanly inside InterCast, Lobby, Bulletin Board, and Macro Map Dossier.
6. **Leader-Driven Map Growth, Bounded War & Site Exclusions**: Trigger a Fuel Extraction or Habitable Colony Charter and verify it skips Plan H/K claimed sites, discovers a matching system, launches and completes a persistent Plan K station on the map, and updates the Leader Report Card; trigger a Hawkish War Surge and verify it respects `getMaxTerritorialWars()` and bounded exhaustion limits (or triggers Parliamentary collapse if voted down).
11. **Policy Grace Period, Residency Anti-Abuse & Contract Race Safety**: Verify tax/contraband shifts enforce a 7-day notice and grandfather active licences/missions; verify 90-day residency tenure and missed-window handling; and verify active political assassination or Political BBS missions void cleanly with zero reputation penalty if an NPC kills the target or collapses the government first.

#### Phase 3 Final Sign-Off
8. **Performance & Sparse Save-Size Budget**: Verify sparse strain/opinion entries prune cleanly back to baseline after crisis resolution (keeping save deltas in tens-to-low-hundreds of KB) and multi-year catch-up slicing completes without frame stalls, alongside full end-to-end soak and balance verification across Phases 1–2.
