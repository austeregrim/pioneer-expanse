# Pioneer: Expanse — Project Plans & Roadmaps Index

This directory centralizes all implementation plans, technical designs, and strategic roadmaps for the **Pioneer: Expanse** single-player space simulation project.

---

## Core Roadmaps & Completed Foundation Plans (`01`–`04`)

| File | Title | Description | Status |
| :--- | :--- | :--- | :--- |
| **[`01_EXPANSE_LONG_TERM_ROADMAP.md`](./01_EXPANSE_LONG_TERM_ROADMAP.md)** | **Expanse Long-Term Master Roadmap & Priority Index** | Executive charter, architecture dependency graph, and sequenced priority matrix linking Core Plans `02`–`04` and Pillar Plans `A`–`M`. | **Master Index** |
| **[`02_PIONEER_EXPANSE_FOUNDATION_PLAN.md`](./Completed/02_PIONEER_EXPANSE_FOUNDATION_PLAN.md)** | **Core Foundation Implementation Plan** | Groundwork and foundational milestones (Phases 1–8: Native build, 1080p UI, Allegiance starts, Cross-System Target Memory, Macro Galactic Map, FSD Supercruise, Real-Time Economy, Crises, InterCast, ISX, Lottery, Taxes, Penal & SAR Rebuy). | **Completed** |
| **[`03_VOLUMETRIC_RINGS_AND_MINING_PLAN.md`](./Completed/03_VOLUMETRIC_RINGS_AND_MINING_PLAN.md)** | **Volumetric Planetary Rings & Asteroid Mining** | Planetary ring lifecycle: astrophysical frost-line/Roche generation, self-shadowing shaders, close-range 2D fade-out, Supercruise planar drops, 3-tier LOD 3D asteroid field (`RingField`), physical collisions, and laser mining. | **Completed** |
| **[`04_NPC_SUPERCRUISE_INTERDICTION_PLAN.md`](./Completed/04_NPC_SUPERCRUISE_INTERDICTION_PLAN.md)** | **NPC Supercruise & Interdiction Plan** | Universal NPC Supercruise traffic, station occlusion, active patrol/pirate spawns, FSD interdictor tug-of-war mechanics, NPC evasion steering, low-wake drops, and security-scaled interdiction pacing. | **Completed** |

---

## Lettered Expansion Pillar Plans (`A`–`O`)

| File | Pillar | Scope & Key Systems | Priority | Status |
| :--- | :--- | :--- | :--- | :--- |
| **[`A_PLAN_MULTI_SHIP_AND_CREW_AUTONOMY.md`](./Completed/A_PLAN_MULTI_SHIP_AND_CREW_AUTONOMY.md)** | **Plan A** | Multi-ship ownership & hangars, ship swap, cargo/module transfer, Resident Station Storage Vaults (500t/50 modules), NPC Captains & 5 skills/payroll, `FOLLOW`/`DOCK`/`AUTO_TRADE` Cr/hr/`AUTO_MINE`/`PATROL`/piracy, mission delegation & IS/OOS sim. | **Shipped** | **Completed** |
| **[`I_PLAN_TRANSPONDER_AND_STEALTH.md`](./Completed/I_PLAN_TRANSPONDER_AND_STEALTH.md)** | **Plan I** | Transponder on/off switch, dark running `<1c`, persistent locks, police witness FOV + occlusion, per-faction bounty licences, Warrant Scanner, sub-light sensors & smugglers. | **Shipped** | **Completed** |
| **[`E_PLAN_GRAPHICS_AUDIO_OVERHAUL.md`](./Completed/E_PLAN_GRAPHICS_AUDIO_OVERHAUL.md)** | **Plan E** | Enhanced Graphics toggle, Low–Extreme quality presets, PBR, terrain-occluded flares, plumes, gas giants, dual clouds, ocean waves, chemistry/weather Rayleigh/Mie, galactic skybox/starfield, dwarf planets, 20m tri-planar terrain, bump-mapped 3D boulders, 3D weather/lightning, ship lights, 4-tier chimes, hull/weather soundscapes, OpenAL EFX vacuum low-pass & **Aria** Cockpit AI voice *(3D cockpits moved to Plan B; asteroid belts spun out to Plan L)*. | **Shipped** | **Completed** |
| **[`J_PLAN_MILITARY_FRONTLINE_AND_DEPUTY.md`](./Completed/J_PLAN_MILITARY_FRONTLINE_AND_DEPUTY.md)** | **Plan J** | Military enlistment (citizenship + residency chain, permanent rival lockout), non-combat frontline support (blockade running, supply convoys, evacuations, recon, Plan A fleet support), optional combat zones, and high-standing **Faction Deputy Charter**. | **Shipped** | **Completed (`PLAN_J_BATCH_1`–`5`)** |
| **[`C_PLAN_ENGINEERING_CRAFTING.md`](./Completed/C_PLAN_ENGINEERING_CRAFTING.md)** | **Plan C** | Flat 18-material zero-mass `MaterialsInventory`, single-scoop mining/wreck salvage, standard `0 → 300 km/s` sub-light booster + crafting, onboard Field Fabricator, and deterministic Tier 1–3 Specialized Industry Workshops. | **Shipped** | **Completed** |
| **[`K_PLAN_LIVING_GALAXY_EXPANSION.md`](./Completed/K_PLAN_LIVING_GALAXY_EXPANSION.md)** | **Plan K** | Cartography-driven prospecting, nearest-station staging depots (~90d NPC / player & `PlayerFleet` acceleration), builder convoy escorts/sabotage, persistent `ConstructedStationRecord` outposts/starports, 80/20 two-tier adaptive borders, Distant Science Outposts & `FRONTIER` InterCast wire. | **Shipped** | **Completed** |
| **[`F_PLAN_FLEET_MANUFACTURERS.md`](./F_PLAN_FLEET_MANUFACTURERS.md)** | **Plan F** | **Completed**: 6 aerospace franchise dealerships (`corp_*.svg`) & 8 station profiles. **Queued**: Modular slot cleanup, Fixed/Gimballed/Turreted weapons, deployable hardpoints & countermeasures *(no `SYS/ENG/WEP` pips)*; **Asset-Gated**: `.gltf` fleet. | **P5** | **Partially Done (Combat/Slots Queued)** |
| **[`G_PLAN_EXPLORATION_ALIENS.md`](./G_PLAN_EXPLORATION_ALIENS.md)** | **Plan G** | **Completed**: Universal Cartographics, Discovery Scanner & Plan K prospect integration. **Queued**: Waveform FSS scanner, orbital DSS probes (POIs & ring hotspots), VIP liners & burning-station evacs; **Asset-Gated**: Alien fleets (tying into Distant Science Outposts). | **P6** | **Partially Done (FSS/DSS/Evacs Queued)** |
| **[`B_PLAN_COCKPITS_AND_SRV_OPERATIONS.md`](./B_PLAN_COCKPITS_AND_SRV_OPERATIONS.md)** | **Plan B** | Ship & SRV 3D cockpit interiors, seated pilot framing, diegetic holographic MFDs, dynamic canopy glass (`cockpit_glass.*`), `GroundVehicle` raycast suspension, amphibious waterjet mode, SRV bay deploy/dismissal (`> 2.5 km`)/recall (`< 500 m`), surface boulder scatter (Plan E `SurfaceScatter`) & acoustic-spectral waterfall scanner. | **Asset-Gated** | **Ready for Assets (Cockpit & SRV Models)** |
| **[`L_PLAN_ASTEROID_BELTS.md`](./Completed/L_PLAN_ASTEROID_BELTS.md)** | **Plan L** | Seed-safe procedural in-system asteroid belts, navigable `BeltCluster` beacons, volumetric `AsteroidBeltField` mining, Plan C material drops & Supercruise cluster drop-in. | **Shipped** | **Completed** |
| **[`M_PLAN_GALACTIC_POLITICS_AND_GOVERNANCE.md`](./Completed/M_PLAN_GALACTIC_POLITICS_AND_GOVERNANCE.md)** | **Plan M** | 6-layer government tree, 6 governance models, parties/leanings & hidden leader motives, integer-indexed `PoliticalNames.lua` & mortality, market/crisis strain, fear-masked polls, issue-activated bundled voting, active leader directives (station/outpost charters, takeovers, wars & surges), lobbying & unrest-gated assassinations. | **Shipped** | **Completed** |
| **[`N_PLAN_LIVING_POLITICS_NEWS_AND_MAP_OVERLAYS.md`](./Completed/N_PLAN_LIVING_POLITICS_NEWS_AND_MAP_OVERLAYS.md)** | **Plan N** | Two-tier InterCast news (`MAJOR`/`REGIONAL`), latest-week rolling snapshot, zero-meta journalism, active Major & Minor leader promises with real trade-offs (prices, taxes, docking fees, bounties), player-tilted outcomes, recurring rivals, diegetic governance UI, 8-lens Galactic Map + News Activity Dots, fast-turnover micro-arcs & Mega-Trends, independent journalists, multi-voice coverage, and multi-beat station-building expansion arcs. | **Shipped** | **Completed** |
| **[`O_PLAN_PLANETARY_DISCOVERY_SURFACE_AND_BIOSPHERES.md`](./O_PLAN_PLANETARY_DISCOVERY_SURFACE_AND_BIOSPHERES.md)** | **Plan O** | Progressive per-body discovery (grav-strain proximity + Discovery/Orbital/Surface scans), Orrery/Flight orbit gating, uniform procedural Tree View thumbnails + gridded orbs, rotatable Planetary Surface View (from Orrery/Tree), deterministic surface POIs/wrecks/geysers/vistas, realistic hydrology/waterfalls, instanced forests & cladistic alien fauna. | **Active Plan** | **Approved (M1–M4)** |
| **[`D_PLAN_HACKING_INFILTRATION.md`](./D_PLAN_HACKING_INFILTRATION.md)** | **Plan D** | Line-of-sight `DatalinkScanner`, two-phase waveform/node-routing frequency-bypass puzzle, non-dockable orbital `Megaship` complexes, and settlement trespass escalation + Skimmer drones. | **Queued / Assets** | **Queued** |
| **[`H_PLAN_CAPITAL_SHIPS_AND_EMPIRE_BUILDING.md`](./H_PLAN_CAPITAL_SHIPS_AND_EMPIRE_BUILDING.md)** | **Plan H** | Capital ships & mobile Fleet Carriers, multi-turret fire control, player modular station construction (extending Plan K `ConstructedStationRecord`), NPC Station Managers, closed-loop production chains & two-tier sector sovereignty. | **Endgame** | **Queued (Endgame)** |

---

## Completed Performance & Visual Fix Batches (`plans/Completed/`)

| File | Batch | Scope & Key Deliverables | Status |
| :--- | :--- | :--- | :--- |
| **[`PERF_BATCH_A_PLAN.md`](./Completed/PERF_BATCH_A_PLAN.md)** | **Batch A** | Planet/sky shaders, cloud & sunset fixes (#5, #6), and Planet Inspector. | **Completed** |
| **[`PERF_BATCH_B_PLAN.md`](./Completed/PERF_BATCH_B_PLAN.md)** | **Batch B** | CPU caching (`WeatherSystem::Sample`, seasonal orbit), typed `Space` lists, `WorldView` occluder deduplication, `SectorMap` static VBOs & Lua HUD/GC hygiene. | **Completed** |
| **[`PERF_BATCH_C_PLAN.md`](./Completed/PERF_BATCH_C_PLAN.md)** | **Batch C** | Hardware instancing for `RingField` & `SurfaceScatter`, LRU cell caches, scatter shadows (#3) & proactive planet LODs (#9). | **Completed** |
