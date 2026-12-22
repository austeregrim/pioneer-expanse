# Pioneer: Expanse — Long-Term Master Roadmap & Priority Index

Transforming **Pioneer: Expanse** into a deep single-player space simulation combining *Elite Dangerous*-grade Newtonian/FTL flight mechanics, fleet autonomy, planetary exploration, modular engineering, electronic infiltration, and a living procedural galaxy.

---

## 1. Strategic Vision & Architectural Principles

1. **Standalone Single-Player Depth**: Deliver interconnected systemic gameplay without MMO network latency, forced server wipes, or RNG progression treadmills.
2. **Deep Simulation with Meaningful Physicality**: Ground mechanics in astrophysics and rigid-body simulation—from planetary Roche rings, Supercruise gravity wells, and Keplerian local frames down to atmospheric weather and hull acoustics.
3. **Cohesive In-Universe Lore**: Anchor aerospace manufacturers, specialized industry workshops, megastructures, and deep-space non-human encounters inside a serious **Pioneer: Expanse** setting using crisp SVG corporate iconography (`data/icons/logos/`).
4. **Asset-Smart Sequenced Pillars**: Complete code/audio/shader systems (`Plan J` Frontline Support, `Plan C`/`F`/`G` code pillars) ahead of 3D-asset-gated milestones (`Plan B` 3D Cockpits & SRVs, `Plan D` Megaships, `Plan G` M4 Aliens).

---

## 2. Master Architecture & Dependency Graph

```mermaid
graph TD
    subgraph Completed["Completed Core & Systems (Plans 02-04, A, I, E, J, C, K, M, L)"]
        F1["FSD Supercruise, Autopilot Mk 2-4 & Dual-Tank Routing"]
        F2["Macro 3D Galactic Map (100k ly), Cross-System Targets & Panning"]
        F3["NPC Supercruise Traffic, ShipRegistry & FSD Interdiction"]
        F4["Volumetric Rings, 3D Asteroid Field & Ring Mining"]
        F5["Dynamic Crises, InterCast, ISX Stocks, Lottery, Taxes & Penal"]
        F6["Plan A: Multi-Ship Hangars, Resident Vaults, Captains & Fleet Autonomy"]
        F7["Plan I: Transponder, Dark Running, Licences & Warrant Scanner"]
        F8["Plan E: PBR, Weather, Terrain, Quality Presets, Vacuum Audio & Aria Voice"]
        F9["Plan J & Plan C: Frontline Support, Deputy, Salvage & 18-Material Crafting"]
        F10["Plan K: Living Galaxy Expansion, Staging Depots, Outposts & Two-Tier Borders"]
        PM["Plan M: Galactic Politics, Governance & Living Elections"]
        PL["Plan L: Procedural In-System Asteroid Belts"]
    end

    subgraph NextSequence["Active Priority Sequence (Code-First)"]
        PN["1. Plan N: Living Politics, Zero-Meta News & Map Overlays"]
        PC["2. Plan F (Core): Turrets, Hardpoints & Countermeasures (No Pips)"]
        PG["3. Plan G (M1-M3): FSS/DSS Probes & Crisis Evacuations"]
        PO["4. Plan O: Progressive Discovery, Surface Globe, POIs & Living Worlds"]
        PP["5. Plan P: Full Controller Support, Chording & D-Pad UI"]
    end

    subgraph AssetGated["3D-Asset & Endgame Pillars"]
        PB["Plan B: 3D Cockpits, Canopy Glass & SRV Operations"]
        PD["Plan D: Megaships, Hacking & Trespass"]
        PGA["Plan G (M4): Alien Fleets"]
        PH["Plan H: Capital Ships, Fleet Carriers & Station Building"]
    end

    Completed --> NextSequence --> AssetGated
```

---

## 3. Master Plan Index & Priority Matrix

| Order | Plan Document | Scope & Core Deliverables | Dependencies | Status |
| :--- | :--- | :--- | :--- | :--- |
| **Core** | **[`02_PIONEER_EXPANSE_FOUNDATION_PLAN.md`](./Completed/02_PIONEER_EXPANSE_FOUNDATION_PLAN.md)** | Native build, 1080p UI, SVG logos, allegiance starts, 100k ly galaxy map, Cross-System Target Memory & F2 targeting, Supercruise, real-time economy (docked time dilation), Crises, InterCast, ISX, Lottery, Taxes, Penal, SAR Rebuy | None | **Completed** |
| **Core** | **[`03_VOLUMETRIC_RINGS_AND_MINING_PLAN.md`](./Completed/03_VOLUMETRIC_RINGS_AND_MINING_PLAN.md)** | Multi-band Roche rings, planetary ring shadows, planar Supercruise drop, 3-tier LOD 3D asteroid field, close-range 2D fade, collisions & laser mining | Plan 02 | **Completed** |
| **Core** | **[`04_NPC_SUPERCRUISE_INTERDICTION_PLAN.md`](./Completed/04_NPC_SUPERCRUISE_INTERDICTION_PLAN.md)** | Universal NPC Supercruise traffic, station occlusion, ambient patrol/pirate spawns, Low Wakes, FSD Interdictor tug-of-war, NPC evasion & security pacing | Plan 02 | **Completed** |
| **Plan A** | **[`A_PLAN_MULTI_SHIP_AND_CREW_AUTONOMY.md`](./Completed/A_PLAN_MULTI_SHIP_AND_CREW_AUTONOMY.md)** | Multi-ship ownership, hangars, ship swap, cargo/module transfer, Resident Station Storage Vaults (500t/50 modules), captains/5 skills/payroll, `FOLLOW`/`DOCK`/`AUTO_TRADE` Cr/hr/`AUTO_MINE`/`PATROL`/piracy, mission delegation, IS/OOS sim | Plans 02–04 | **Completed** |
| **Plan I** | **[`I_PLAN_TRANSPONDER_AND_STEALTH.md`](./Completed/I_PLAN_TRANSPONDER_AND_STEALTH.md)** | Transponder on/off, dark running `<1c`, persistent locks, police witness FOV + occlusion, bounty licences, Warrant Scanner, sub-light sensors & smugglers | Plan 04 | **Completed** |
| **Plan E** | **[`E_PLAN_GRAPHICS_AUDIO_OVERHAUL.md`](./Completed/E_PLAN_GRAPHICS_AUDIO_OVERHAUL.md)** | Enhanced Graphics toggle, Low–Extreme quality presets, PBR, terrain-occluded flares, plumes, gas giants, dual clouds, ocean waves, chemistry/weather Rayleigh/Mie, galactic skybox/starfield, dwarf planets, 20m tri-planar terrain, bump-mapped 3D `SurfaceScatter` & ring boulders, volcanic magma/plumes, 3D weather/lightning, ship lights, 4-tier chimes, hull/weather soundscapes, OpenAL EFX vacuum low-pass & **Aria** Cockpit AI voice *(3D cockpits moved to Plan B; asteroid belts spun out to Plan L)* | Plan 02 | **Completed** |
| **Plan J** | **[`J_PLAN_MILITARY_FRONTLINE_AND_DEPUTY.md`](./Completed/J_PLAN_MILITARY_FRONTLINE_AND_DEPUTY.md)** | Military enlistment, non-combat frontline support (blockade running, supply convoys, evacuations, recon, Plan A fleet support), optional combat zones, and high-standing **Faction Deputy Charter** | Plan I & Crises | **Completed** |
| **Plan K** | **[`K_PLAN_LIVING_GALAXY_EXPANSION.md`](./Completed/K_PLAN_LIVING_GALAXY_EXPANSION.md)** | Cartography-driven prospecting, nearest-station staging depots (~90d NPC / player-accelerated), builder convoy escorts, persistent constructed orbital/surface & distant science outposts (with rare Independent/Pirate takeovers), 80/20 two-tier adaptive borders, Independent takeovers & `FRONTIER` living-galaxy InterCast wire | Plans A, C, G, J | **Completed (`v2026.12.01.1-expanse`)** |
| **Plan C** | **[`C_PLAN_ENGINEERING_CRAFTING.md`](./Completed/C_PLAN_ENGINEERING_CRAFTING.md)** | Flat 18-material zero-mass ledger, single-scoop mining/wreck salvage, standard `0 → 300 km/s` sub-light booster + crafting, onboard Field Fabricator & deterministic Tier 1–3 Specialized Industry Workshops | Plan 03 & Plan I | **Completed** |
| **Plan F** | **[`F_PLAN_FLEET_MANUFACTURERS.md`](./F_PLAN_FLEET_MANUFACTURERS.md)** | **Completed (M1–M3)**: 6 Manufacturer dealerships (`corp_*.svg`), 8 station profiles, Modular Slots across all 27 ships, Reactor MW Power Budget + Priority 1–4 shedding *(no `SYS/ENG/WEP` pips)*, Fixed/Gimballed/Turreted weapons, deployable hardpoints, Chaff/Heat Sink/Point Defense/ECM countermeasures & v1→v2 save migration. **Asset-Gated**: M4 `.gltf` fleet | Plan 02 | **Completed (M1–M3; M4 Asset-Gated)** |
| **Plan G** | **[`G_PLAN_EXPLORATION_ALIENS.md`](./G_PLAN_EXPLORATION_ALIENS.md)** | **Completed**: Universal Cartographics, Discovery Scanner & Scan Manager. **Queued**: FSS waveform tuning, DSS orbital probes (surface POIs & ring hotspots), VIP liners & burning-station evacs; **Asset-Gated**: Alien fleets | Plan 03, C, D | **Partially Done (FSS/DSS/Evacs Queued)** |
| **Plan B** | **[`B_PLAN_COCKPITS_AND_SRV_OPERATIONS.md`](./B_PLAN_COCKPITS_AND_SRV_OPERATIONS.md)** | Ship & SRV 3D cockpit interiors, seated pilot framing, diegetic holographic MFDs, dynamic canopy glass (`cockpit_glass.*`), `GroundVehicle` suspension physics, amphibious sea mode, SRV bay deploy/dismiss/recall, boulder colliders & acoustic-spectral wave scanner *(requires Blender/AI cockpit & SRV 3D models)* | Plan E | **Asset-Gated (Needs Cockpit & SRV Models)** |
| **Plan L** | **[`L_PLAN_ASTEROID_BELTS.md`](./Completed/L_PLAN_ASTEROID_BELTS.md)** | Seed-safe procedural in-system asteroid belts (inner main belts & outer Kuiper/debris belts), navigable `BeltCluster` beacons, volumetric `AsteroidBeltField` mining & Supercruise drop-in | Plan 03 & Plan E | **Completed** |
| **Plan M** | **[`M_PLAN_GALACTIC_POLITICS_AND_GOVERNANCE.md`](./Completed/M_PLAN_GALACTIC_POLITICS_AND_GOVERNANCE.md)** | 6-layer government tree, 6 governance models (US/UK/Corporate/Dictatorship/Monarchy/Planned), parties/leanings & hidden leader motives, integer-indexed `PoliticalNames.lua` & mortality, market/crisis strain, fear-masked polls, issue-activated bundled voting, active leader directives (station/outpost charters, takeovers, wars & surges), lobbying & unrest-gated assassinations | Plans J3, K, I, TaxAuthority & InterCast | **Completed (`v2026.12.11.1-expanse`)** |
| **Plan N** | **[`N_PLAN_LIVING_POLITICS_NEWS_AND_MAP_OVERLAYS.md`](./Completed/N_PLAN_LIVING_POLITICS_NEWS_AND_MAP_OVERLAYS.md)** | Two-tier InterCast news (`MAJOR`/`REGIONAL`), latest-week rolling snapshot, zero-meta journalism, active Major & Minor leader promises with real trade-offs (prices/taxes/docking/bounties), player-tilted promise outcomes, recurring rivals, diegetic governance UI, 8-lens Galactic Map + News Activity Dots, fast-turnover micro-arcs & Mega-Trends, independent journalists, multi-voice coverage, and multi-beat station-building expansion arcs | Plan M, Plan K & InterCast | **Completed** |
| **Plan O** | **[`O_PLAN_PLANETARY_DISCOVERY_SURFACE_AND_BIOSPHERES.md`](./O_PLAN_PLANETARY_DISCOVERY_SURFACE_AND_BIOSPHERES.md)** | Progressive per-body discovery (grav-strain proximity + Discovery/Orbital/Surface scans), Orrery/Flight orbit gating, uniform procedural Tree View thumbnails + gridded orbs, rotatable Planetary Surface View (from Orrery/Tree), deterministic surface POIs/wrecks/geysers/vistas, realistic hydrology/waterfalls, instanced forests & cladistic alien fauna | Plan E, Plan G (Cartography), Plan C | **Approved (M1–M4)** |
| **Plan P** | **[`P_PLAN_CONTROLLER_SUPPORT.md`](./P_PLAN_CONTROLLER_SUPPORT.md)** | Positional `SDL_GameController` backend (`SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS="0"`, dedicated `padBinding`/`padAxis` slots for KB/HOTAS coexistence), non-lettered Steam-style positional diamond glyphs, modifier-agnostic live hold-chord HUD overlay, 100% remappability (including UI nav & Confirm/Back swap), flight-state `RS` stick overrides, `East` tap boost latch, ImGui 1.92.8 D-pad UI navigation & calibration | None (Core Input/UI) | **Completed (M1–M6)** |
| **Plan Z** | **[`Z_PLAN_ANDROID_MOBILE_PORT.md`](./Z_PLAN_ANDROID_MOBILE_PORT.md)** | Android `arm64-v8a` port in linked Git worktree `../pioneer-android` (`android-port`): OpenGL ES 3.2 renderer, S3TC + DXT fallback → ASTC/ETC2 asset diet (2.2 GB → ~500 MB), dual-path input (handhelds via Plan P + 3-zone touch flight HUD), touch-first PiGui/ImGui, dynamic 3D res scaling & mobile simulation budget | Plan P (Input) | **M0–M3 Completed (Verified on RG DDS; M4 Mobile UI & Gestures Next)** |
| **Plan D** | **[`D_PLAN_HACKING_INFILTRATION.md`](./D_PLAN_HACKING_INFILTRATION.md)** | Datalink Scanner & two-phase frequency-bypass puzzle, non-dockable orbital Megaships (cargo hatches/uplinks/relays), settlement trespass & Skimmer drones | Plan B & Plan F | **Queued / Asset-Gated** |
| **Plan H** | **[`H_PLAN_CAPITAL_SHIPS_AND_EMPIRE_BUILDING.md`](./H_PLAN_CAPITAL_SHIPS_AND_EMPIRE_BUILDING.md)** | Playable/AI Capital Ships & Fleet Carriers, multi-turret fire control, modular player station construction, NPC Station Managers, closed-loop industry & sector sovereignty | Plan A, Plan F, Plan G | **Queued (Endgame)** |

---

## 4. Confirmed Sequenced Rollout

1. **Step 1 — Plan J & Plan C (Completed)**:
   * Implemented non-combat frontline logistics/recon/extraction, fleet support, optional combat zones, high-standing Deputy authority (`Plan J`), and the 18-material engineering/crafting loop (`Plan C`).
2. **Step 2 — Plan K: Living Galaxy Expansion (Completed)**:
   * Implemented cartography-driven prospect queues, nearest-station staging depots, NPC + player/fleet construction logistics, builder convoy escorts/sabotage, persistent constructed orbital/surface/distant science outposts, 80/20 two-tier adaptive border growth, Independent takeovers, and `FRONTIER` living-galaxy InterCast dispatches.
3. **Step 3 — Code-First Pillars (In Progress / Completed)**:
   * **Plan F (M1–M3 Completed)** (turrets, hardpoints, countermeasures—without `SYS/ENG/WEP` pips), **Plan M (Completed)** (Galactic Politics, Governance & Living Elections), **Plan G M1–M3** (FSS/DSS probes & crisis evacuations, integrated with Plan K prospecting and Distant Outposts), **Plan L (Completed)** (seed-safe procedural in-system asteroid belts), **Plan O (Approved)** (progressive per-body discovery, procedural Tree View renders, rotatable Planetary Surface View from Orrery/Tree, surface POIs, hydrology/waterfalls, flora & grounded alien fauna), and **Plan P (Proposed)** (full `SDL_GameController` support, tap-vs-hold chording, flight-state stick overrides, and D-pad UI cursor navigation).
4. **Step 4 — 3D-Asset & Endgame Pillars**:
   * Prepare Blender/AI-assisted `.glb` assets for **Plan B** (3D Cockpits & SRVs), **Plan D** (Megaships), **Plan G M4** (Aliens), and **Plan H** (Capital Ships & Empire Building).

---

*This document serves as the executive charter and priority index for Pioneer: Expanse. Inspect the linked plan files above for C++/Lua interfaces, shader designs, milestones, and verification plans.*
