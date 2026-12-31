[![Build](https://github.com/austeregrim/pioneer-expanse/actions/workflows/build-ci.yml/badge.svg)](https://github.com/austeregrim/pioneer-expanse/actions)
[![License GPLv3](https://img.shields.io/badge/license-GPL_v3-green.svg)](http://www.gnu.org/licenses/gpl-3.0.html)
[![Screenshots & UI](https://img.shields.io/badge/gallery-Screenshots_%26_UI-2f81f7.svg)](SCREENSHOTS.md)

# Pioneer: Expanse

<p align="center">
  <img src="data/icons/badge.png" alt="Pioneer: Expanse Badge" width="220" />
</p>

<p align="center">
  <a href="SCREENSHOTS.md"><strong>Screenshots &amp; UI Gallery</strong></a> ·
  <a href="plans/01_EXPANSE_LONG_TERM_ROADMAP.md"><strong>Roadmap</strong></a> ·
  <a href="Changelog.txt"><strong>Changelog</strong></a>
</p>

**Pioneer: Expanse** is an independent single-player fork of the open-source space simulation game [Pioneer](https://github.com/pioneerspacesim/pioneer) (originally inspired by *Frontier: Elite II*). It reimagines Pioneer with *Elite: Dangerous*-style FTL Supercruise, exploration, and stealth alongside *X4*-style autonomous fleet logistics and a living, self-expanding galaxy.

### Upstream Heritage
Pioneer: Expanse builds with deep appreciation upon the foundation created by the upstream Pioneer contributors:
* Upstream Pioneer Project: [https://pioneerspacesim.net/](https://pioneerspacesim.net/)
* Upstream Repository: [https://github.com/pioneerspacesim/pioneer](https://github.com/pioneerspacesim/pioneer)
* License: [GNU General Public License v3 (GPLv3)](http://www.gnu.org/licenses/gpl-3.0.html)

---

## Screenshots

<p align="center">
  <a href="docs/screenshots/glamour_freighter_station.jpg">
    <img src="docs/screenshots/glamour_freighter_station.jpg" alt="Freighter approaching Ando Ore Terminal with illuminated moon and volumetric spotlights" width="100%" />
  </a>
  <br />
  <em>Freighter approaching Ando Ore Terminal above Nowakowski with volumetric lighting and cratered horizon.</em>
</p>

<table>
  <tr>
    <td width="50%" align="center">
      <a href="docs/screenshots/glamour_sagittarius_a.jpg">
        <img src="docs/screenshots/glamour_sagittarius_a.jpg" alt="Sagittarius A* relativistic black hole" width="100%" />
      </a>
      <br />
      <em>Sagittarius A* — relativistic black hole &amp; gravitational lensing</em>
    </td>
    <td width="50%" align="center">
      <a href="docs/screenshots/glamour_ringed_gas_giant.jpg">
        <img src="docs/screenshots/glamour_ringed_gas_giant.jpg" alt="Crimson ringed gas giant and 3D asteroid belt" width="100%" />
      </a>
      <br />
      <em>Exle B b — backlit ringed gas giant &amp; 3D instanced asteroid field</em>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <a href="docs/screenshots/glamour_ring_interior.jpg">
        <img src="docs/screenshots/glamour_ring_interior.jpg" alt="Ship gliding past the interior city deck of a rotating ring station" width="100%" />
      </a>
      <br />
      <em>Close flyby over the illuminated interior deck of Ando Ore Terminal</em>
    </td>
    <td width="50%" align="center">
      <a href="docs/screenshots/glamour_lightning_storm.jpg">
        <img src="docs/screenshots/glamour_lightning_storm.jpg" alt="Landed Skipjack during a surface lightning storm" width="100%" />
      </a>
      <br />
      <em>Oligrgaz C b — dynamic lightning storm &amp; atmospheric scattering</em>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <a href="docs/screenshots/glamour_mars_coast.jpg">
        <img src="docs/screenshots/glamour_mars_coast.jpg" alt="Shoreline on terraformed Mars at dawn" width="100%" />
      </a>
      <br />
      <em>Mars, Sol — coastal reflections &amp; Rayleigh/Mie sky scattering</em>
    </td>
    <td width="50%" align="center">
      <a href="docs/screenshots/glamour_volcanic_sunset.jpg">
        <img src="docs/screenshots/glamour_volcanic_sunset.jpg" alt="Fiery cloudscape and lava basin on Berger" width="100%" />
      </a>
      <br />
      <em>Berger — fiery cloud deck, lava shoreline &amp; 3D surface scatter</em>
    </td>
  </tr>
</table>

<p align="center">
  <strong><a href="SCREENSHOTS.md">Explore the full Glamour &amp; UI Screenshot Gallery (31 images) →</a></strong>
</p>

---

## Releases & Compiling from Source

* **Releases**: [GitHub Releases](https://github.com/austeregrim/pioneer-expanse/releases) are published for major milestones and hotfixes; Windows, Linux `.tar.gz`, and AppImage builds are generated automatically by CI ~20 minutes after tagging.
* **Linux Build** (CMake + Ninja; NVIDIA Optimus and AMD PRIME GPUs are detected automatically):

```bash
# Install dependencies (Debian/Ubuntu)
sudo apt-get install cmake ninja-build libsdl2-dev libglew-dev libassimp-dev \
                     libvorbis-dev libsigc++-2.0-dev libfreetype-dev libopenal-dev

# Configure and compile
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target pioneer unittest build-data -j $(nproc)

# Run unit tests & launch
./build/unittest
./build/pioneer
```

For detailed platform notes, see [COMPILING.txt](COMPILING.txt).

---

## Major Differences from Original Pioneer

| System | Original Pioneer | Pioneer: Expanse |
| :--- | :--- | :--- |
| **In-System Travel & Clock** | Newtonian flight accelerated via manual time-warp buttons ($1\times$–$10,000\times$); offline time can expire missions. | **FTL Supercruise** (`30 km/s`–`2,001c`), 75% blue-zone 6-second rule, terrain-aware exclusion zones, **Autopilot Mk 2–4**, **1:1 real-time flight clock** & offline freeze (time dilation while docked). |
| **Living Galaxy & Two-Tier Factions** (`Plan K` / `J3`) | Static faction spheres on a tilted 45° plane; unchanging station counts. | **80/20 Two-Tier Hierarchy** (Major Powers + nested Minor Factions + outer Independents) in the horizontal galactic disc, **Cartography-driven prospecting**, **Staging Depots** (~90d NPC / player & fleet accelerated), **Builder Convoys** (escort/sabotage), persistent constructed orbital/surface & **Distant Science Outposts**, treaties, border wars & **`InterCast` (`FRONTIER` + live geopolitical wire)**. |
| **Military Frontlines & Law** (`Plan J` / `I`) | Omniscient sensors; basic local fines and bounties. | Faction enlistment, non-combat frontline logistics/recon/extraction, optional combat zones, **Faction Deputy Charter**, toggleable **Transponder / Dark Running (`< 1c`)**, body-occluded sensors, **Warrant Scanners**, Bounty Licences & **Penal Stations**. |
| **Multi-Ship Fleet Autonomy** (`Plan A`) | Single active ship only; buying a new ship discards the old one. | Unlimited hangared ships, **Resident Station Storage Vaults**, hired NPC Captains (5 skills), `FOLLOW` / `DOCK` / `AUTO_TRADE` / `AUTO_MINE` / `PATROL` orders, mission delegation & dual IS/OOS simulation. |
| **Engineering & Salvage** (`Plan C`) | Static module stats; no material crafting loop. | **18-material zero-mass ledger**, single-scoop mining/wreck salvage, `0 → 300 km/s` sub-light booster, onboard **Field Fabricator** & deterministic **Tier 1–3 Specialized Industry Workshops**. |
| **NPC Supercruise & Interdiction** (`Plan 04`) | Ephemeral station-bound NPC spawns. | Persistent regional `ShipRegistry` (`PREFIX-NNNNNL`), living Supercruise shipping lanes, Low Wakes, **FSD Interdiction** tug-of-war & Interdiction Nullifiers. |
| **Volumetric Rings & Mining** (`Plan 03`) | Flat 2D billboard ring textures. | **Volumetric 3D Roche rings** with planetary shadows, planar Supercruise drops, 3-tier LOD instanced asteroid fields & laser mining. |
| **Maps, Routing & Cartography** | Local sector grid; single-jump fuel transfers. | Continuous **`100,000 ly` 3D Milky Way Macro Map**, 3D Fresnel spheres, **Expansion Corridors**, Cross-System Target Memory, dual-tank scoopable routing & **Universal Cartographics** with Finder's Charter royalties. |
| **Starports, Dealerships & ATC** | Generic stations with uniform markets. | **8 specialized starport profiles**, **6 manufacturer dealerships** + used brokers, body-scaled surface outposts, animated 3D hangar elevators & active **ATC** corridor control. |
| **Graphics, Weather & Audio** (`Plan E M1–7`) | Classic Blinn-Phong shaders and basic beeps. | Live-toggleable **Low–Extreme PBR**, relativistic black holes, terrain-occluded flares, dual clouds, ocean waves, per-planet chemistry Rayleigh/Mie atmospheres, 20m tri-planar terrain, 3D `SurfaceScatter`, dynamic weather/lightning, OpenAL EFX vacuum audio & **Aria Cockpit AI voice**. |
| **Economy, Combat & Survival** | Whole-hull HP; basic trade and sudden game over. | **3D subsystem targeting & component wear**, **Interstellar Stock Exchange (ISX)**, **3D Astrolabe Lottery**, quarterly taxation + ledger, and **Escape Pod SAR / 5% Rebuy** (or Hardcore permadeath). |
| **UI & Aesthetics** | `1600x900` UI; procedural `facegen` sliders. | Native **`1920x1080` UI density**, Universe Options & live 3D New Game preview, and crisp SVG corporate/faction crests. |

For detailed technical specifications of every shipped system, see [`plans/README.md`](plans/README.md).

---

## Planned Roadmap

All roadmap and technical design documents live in [`plans/`](plans/) (master index: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](plans/01_EXPANSE_LONG_TERM_ROADMAP.md)).

### Completed Pillars
* [`plans/Completed/`](plans/Completed/): Core Foundation (`02`), Volumetric Rings & Mining (`03`), NPC Supercruise & Interdiction (`04`), Multi-Ship Fleet Autonomy (`A`), Transponders & Stealth (`I`), Military Frontlines & Dynamic Borders (`J` / `J2` / `J3`), and Living Galaxy Expansion (`K`).
* [`Plan C`](plans/C_PLAN_ENGINEERING_CRAFTING.md): Engineering, Salvage & Sub-Light Booster; [`Plan E (M1–7)`](plans/E_PLAN_GRAPHICS_AUDIO_OVERHAUL.md): Graphics, Weather & Audio Overhaul.

### Next Up (Code-First)
* **[Plan F — Modular Slots, Turrets & Countermeasures](plans/F_PLAN_FLEET_MANUFACTURERS.md)**: Slot cleanup, Fixed/Gimballed/Turreted mounts, deployable hardpoints & active countermeasures *(no `SYS/ENG/WEP` pips)*; `.gltf`/`.glb` animated fleet asset-gated.
* **[Plan G (M1–M3) — Deep Exploration & Crisis Evacuations](plans/G_PLAN_EXPLORATION_ALIENS.md)**: FSS waveform scanner, orbital DSS probes (surface POIs & ring hotspots), hired NPC wingmen, VIP liners & burning-station refugee evacuations.

### Asset-Gated & Endgame Pillars
* **[Plan B — SRV Surface Operations](plans/B_PLAN_SRV_SURFACE_OPERATIONS.md)** *(Asset-Gated)*: Multi-wheel suspension & amphibious SRVs, Wave Scanner, ship dismiss/recall & Bullet colliders on Plan E's `SurfaceScatter`.
* **[Plan E (M8) — 3D Cockpits & Canopy Glass](plans/E_PLAN_GRAPHICS_AUDIO_OVERHAUL.md)** *(Asset-Gated)*.
* **[Plan D — Megaships, Hacking & Infiltration](plans/D_PLAN_HACKING_INFILTRATION.md)** *(Queued / Asset-Gated)*: Non-dockable orbital Megaships, Datalink Scanner frequency-bypass hacking & settlement trespass/Skimmer drones.
* **[Plan G (M4) — Outer-Sector Alien Civilizations](plans/G_PLAN_EXPLORATION_ALIENS.md)** *(Asset-Gated)*: *Hydrazine Swarm* & *Archon Automata* encounters tied to deep-space Distant Science Outposts.
* **[Plan H — Capital Ships & Player Empire Building](plans/H_PLAN_CAPITAL_SHIPS_AND_EMPIRE_BUILDING.md)** *(Endgame)*: Playable/AI Capital Ships & Fleet Carriers, player modular station construction (extending Plan K), NPC Station Managers & closed-loop sovereignty.

---

## Open Source Licensing & AI Collaboration

Pioneer: Expanse is free and open-source software distributed under the **[GNU General Public License version 3 (GPLv3)](http://www.gnu.org/licenses/gpl-3.0.html)** (or any later version), maintaining full licensing continuity with Pioneer.

This fork is developed in human-AI architectural collaboration using Google DeepMind frontier models (**Google Argon / Gemini 4** and **Gemini 3.8**). All contributions are licensed under the **GNU GPLv3**, with an unconditional **Public Domain (CC0 1.0)** fallback wherever applicable for full downstream open-source compatibility.

For the complete log of changes since the upstream baseline, see [Changelog.txt](Changelog.txt).
