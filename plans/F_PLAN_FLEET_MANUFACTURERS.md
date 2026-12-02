# Technical Implementation Plan: Aerospace Manufacturers, Modular Slots & Combat Systems

**Document Version**: 1.2  
**Status**: Milestones 1–3 Completed (Modular Slots, Power Budget, Fixed/Gimballed/Turreted Weapons, Hardpoints, Countermeasures, All 27 Ships, New Game & Save Migration Shipped; M4 `.gltf` Fleet Asset-Gated)  
**Priority Tier**: Pillar 5 (M1–M3 Completed; `.gltf` Fleet Asset-Gated)  
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](./01_EXPANSE_LONG_TERM_ROADMAP.md)  
**Target Files**:
* `src/ship/ShipType.h`, `src/ship/ShipType.cpp` *(manufacturer ID, core slot class definitions, hardpoint mount constraints)*
* `src/ship/EquipSet.h`, `src/ship/EquipSet.cpp` *(partitionable internal compartments & gimballed/turreted mount logic)*
* `src/GunManager.h`, `src/GunManager.cpp` *(Fixed / Gimballed tracking cone / 360-deg Turreted fire-control modes)*
* `src/ShipAICmd.cpp` *(turret auto-track & hardpoint deployment animation states)*
* `data/ships/*.json` *(assign manufacturer, core slot sizes, optional compartment sizes, Class 1–4 hardpoints)*
* `data/modules/Equipment/*.lua` *(refactor equipment onto Core Internals, Utilities, Avionics, and Optional Bays)*
* `data/lang/` & `data/icons/logos/` *(aerospace corporate crests for Sol-Dynamics, Aethelgard, Guan-Haber, Frontier Voidcraft)*
* `data/models/ships/` *(modernized `.gltf`/`.glb` animated ship models & heritage classic variants)*

---

## 1. System Overview & Architectural Goals

Pioneer's original outfitting system mixes fixed equipment sizes, loose slot strings, and generic ship lore. **Pillar 5** restructures the fleet around four **Aerospace Megacorporations** with unmistakable visual and engineering identities, introduces a clean *Elite Dangerous*-style **Four-Tier Modular Slot Architecture**, supports **Fixed / Gimballed / Turreted** weapon mounts across Classes 1–4, and establishes the **3D Asset Pipeline** preserving iconic classic Pioneer hulls alongside next-generation `.gltf`/`.glb` animated ships.

```mermaid
graph TD
    subgraph Corps["1. Aerospace Manufacturers (Completed in Dealerships)"]
        C1["OPLI Orbital Yards, Kaluri Heavy Industries & Mandarava-Csepel Aero"]
        C2["ALBR Aerospace, Haber Industrial Works & Auronox Corporation"]
    end

    subgraph Slots["2. Outfitting & Combat Systems (Queued for Design Discussion)"]
        T1["Core Internals & Flexible Internal Bays (Optional Slot Cleanup)"]
        T2["Hardpoints (Fixed/Gimbal/Turret), Deployable Doors & Countermeasures"]
    end

    subgraph Assets["3. Fleet & 3D Asset Pipeline (Asset-Gated)"]
        A1["Heritage Classic Ships"]
        A2["Blender -> .gltf/.glb Animated Fleet (Gear / Hardpoint Doors / Gimbal Thrusters)"]
    end

    Corps --> Assets
    Slots --> Assets
```

---

## 2. Aerospace Manufacturers & Dealerships *(Completed)*

Six native aerospace manufacturers operate faction- and purpose-weighted starport franchise showrooms alongside independent pre-owned brokers (`data/modules/ShipDealerships/`, `data/modules/SecondHand/`, `data/modules/StationProfiles/`, `data/icons/logos/corp_*.svg`):
* **OPLI Orbital Yards** (`corp_opli.svg`)
* **Kaluri Heavy Industries** (`corp_kaluri.svg`)
* **Mandarava-Csepel Aero** (`corp_mandarava.svg`)
* **ALBR Aerospace** (`corp_albr.svg`)
* **Haber Industrial Works** (`corp_haber.svg` / `faction_haber.svg`)
* **Auronox Corporation** (`corp_auronox.svg`)

---

## 3. Outfitting & Combat Mechanics *(Queued for Design Discussion)*

### 3.1 Modular Slot Architecture (`ShipType`, `EquipSet`, `Equipment/*.lua`)
* Streamline internal bays across Core Internals, Dedicated Avionics (`Docking Computer`, `Supercruise Assist`, `FSD Interdictor`, `Discovery/Warrant Scanners`), Utility Mounts, and Flexible Internal Compartments.
* **No Mandatory `SYS/ENG/WEP` Pip Juggling**: Pioneer does not currently implement a capacitor pip distributor, and this plan **omits** manual `SYS/ENG/WEP` pip micromanagement in favor of straightforward power-budget and thermal management.
* **Living-Galaxy & Combat Integration**: Fixed/Gimballed/Turreted weapons and countermeasures feed directly into **Plan K** Builder Convoy Escort/Sabotage encounters (`ExpansionMissions.lua`), **Plan J** Frontline Combat Zones, **Plan C** workshop engineering upgrades, and **Plan H** Capital Ship multi-turret fire control.
* **Weapon Hardpoints & Utility Mounts (`GunManager`)**:
  * **Fixed**: Highest DPS, immune to chaff, zero tracking offset.
  * **Gimballed**: `~20%` lower base DPS, auto-tracks target inside `±22 deg` forward cone, disrupted by Chaff launchers.
  * **Turreted**: `~40%` lower base DPS, upper/lower hemisphere `360 deg` tracking under Fire-At-Will / Target-Only AI modes, hardpoint-axis occluded by own hull.
  * **Utility Mounts**: *Chaff Launcher*, *Heat Sink Launcher*, *Point Defense Turret*, *ECM Pod*.

---

## 4. 3D Asset Pipeline & Heritage Aging

1. **Heritage Classic Ships**:
   * Preserve beloved original Pioneer silhouettes (*Sinonatrix*, *Nerodia*, *Varanus*, *Natrix*) re-tagged as **Classic Generation** hulls—featuring worn cockpit textures, lower purchase cost, and enduring reliability for starter/frontier pilots.
2. **High-Fidelity `.gltf` / `.glb` Fleet Pipeline**:
   * Pioneer's Assimp loader already handles skeletal/node hierarchies cleanly; define standardized animation bone conventions for new hulls:
     * `gear_front`, `gear_left`, `gear_right`: Animated retraction synchronized with `Ship::GetWheelState()`.
     * `hardpoint_<idx>_door`, `hardpoint_<idx>_gimbal`: Deployed/retracted doors (`Weapons Deployed` toggle, required to fire guns & preventing FSD charge when deployed!).
     * `thruster_gimbal_<idx>`: Subtle vectoring tilt responding to rotational/lateral thruster input.
     * Detailed 3D cockpit interiors visible from `Cockpit` camera mode with holographic PiGui dashboard mount anchors.

---

## 5. Implementation Milestones

### Milestone 1: Modular Slot & Power-Budget Cleanup (`EquipSet`, `ShipType`, `Equipment/*.lua`) *(Completed)*
* [x] Streamlined internal bays across Core Internals (`reactor`, `thruster`, `hyperdrive`, `sensor.radar`, `hull`, `structure`), Dedicated Avionics (`avionics_autopilot`, `avionics_fsd`, `sensor_discovery`), Weapon/Turret Hardpoints, Utility Mounts, and Flexible Internal Compartments (`internal_1..N`) across all 27 flyable ships without introducing `SYS/ENG/WEP` capacitor pip micromanagement.
* [x] Added Reactor MW power-budget & Priority 1–4 automatic shedding (`PowerBudget.lua`) + lossless v1→v2 save migration (`SlotMigration.lua`) across live ships, `PlayerFleet`, `Insurance`, and New Game menus.

### Milestone 2: Fixed / Gimballed / Turreted Weapons & Utilities (`GunManager`) *(Completed)*
* [x] Added Fixed, Gimballed (`±22 deg` cone, chaff/ECM dispersion), and Turreted (`360 deg` hemisphere + hull occlusion + Target-Only / Fire-At-Will / Forward-Only / Hold-Fire AI modes) in `GunManager.cpp` + hardpoint deployment state (`AreHardpointsDeployed()`, blocks FSD/hyperjump until retracted).
* [x] Implemented *Chaff Launcher*, *Heat Sink Launcher*, *Point Defense Turret* (intercepts incoming missiles), and enhanced *ECM* utility active abilities + HUD/keybindings.

### Milestone 3: Manufacturer Lore, Shipyard Dealerships & SVG Logos *(Completed)*
* [x] Implemented 6 aerospace franchise dealerships (*OPLI*, *Kaluri*, *Mandarava-Csepel*, *ALBR*, *Haber*, *Auronox*), independent used brokers, 8 station profiles, and corporate SVG crests (`data/icons/logos/corp_*.svg`).

### Milestone 4: Modern `.gltf`/`.glb` Animated Fleet Rollout *(Asset-Gated)*
* [ ] Author/import Blender-rigged `.gltf`/`.glb` hulls with landing gear, hardpoint doors, and cockpit interiors while retaining Classic Heritage models.

---

## 6. Verification Criteria
1. **Outfitting Balance Test**: Verify slot constraints prevent fitting oversized weapons in smaller hardpoints, while undersizing Core FSD/Thrusters updates jump range and boost speeds cleanly.
2. **Gimbal / Chaff / Turret Combat Test**: Fire gimballed lasers at an NPC deploying Chaff; confirm tracking jitters briefly during chaff cloud duration while Fixed weapons hold dead-center aim.
3. **Power Priority & Hardpoints Test**: Deploy hardpoints exceeding `100%` reactor MW capacity and confirm low-priority non-essential modules (Cargo Scoop, FSD) power down automatically until weapons retract.
