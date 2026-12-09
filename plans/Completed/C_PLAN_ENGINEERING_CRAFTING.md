# Technical Implementation Plan: Engineering, Salvage, Crafting & Sub-Light Boosters

**Document Version**: 2.0  
**Status**: Completed (M1–M5 Implemented & Verified)  
**Priority Tier**: Pillar 2 (Code-First; Feeds From Ring Mining, Combat Salvage & Scans)  
**Parent Roadmap**: [`01_EXPANSE_LONG_TERM_ROADMAP.md`](./01_EXPANSE_LONG_TERM_ROADMAP.md)  
**Target Files**:
* `src/MaterialsInventory.h`, `src/MaterialsInventory.cpp` *(NEW — zero-mass flat 18-material player ledger)*
* `src/ShipTuning.h`, `src/ShipTuning.cpp` *(NEW — deterministic Tier 1–3 module modifiers & trade-off experimental mods)*
* `src/ship/SublightBooster.h`, `src/ship/SublightBooster.cpp` *(NEW — standard `0 → 300 km/s` booster physics, heat & capacitor bar, Overdrive Boost Cell integration)*
* `src/ship/SupercruiseController.cpp`, `src/ship/Hyperspace.cpp`, `src/Ship.cpp` *(booster input/thrust hooks, FSD jump charge hook, wreck canister drops)*
* `src/EquipType.h`, `src/lua/LuaEquipType.cpp` *(engineered `AppliedModification` serialization on installed `Equipment`, preserved in Plan A Station Storage)*
* `src/planet/RingField.cpp`, `data/modules/Mining.lua` *(single-scoop trace material extraction from mined canisters)*
* `data/modules/Engineering/Materials.lua` *(NEW — flat 18-material catalog, sources & reserve-grade multipliers)*
* `data/modules/Engineering/Synthesis.lua` *(NEW — Onboard Field Fabricator recipes & consumable racks)*
* `data/modules/Engineering/Workshops.lua` *(NEW — Specialized Industry Workshop blueprints, Tier 1–3 upgrades & Material Exchange)*
* `data/pigui/libs/material-icons.lua` *(NEW — 18 NanoSVG material icon loader & cost-chip renderer)*
* `data/pigui/modules/info-view/08-engineering.lua` *(Commodities-Market-style Materials Bank, Field Fabricator & Material Dossier UI)*
* `data/pigui/modules/flight-ui/fabricator.lua` *(NEW — right-sidebar compact Flight View Field Fabricator)*
* `data/pigui/modules/flight-ui/booster.lua` *(HUD Boost Capacitor + Heat gauge & Boost Cell rack readout)*

---

## 1. System Overview & Progression Philosophy

In **Pioneer: Expanse**, engineering and crafting reward active spacefaring—mining planetary rings, salvaging ship wreckage, scanning traffic, and exploring—without MMO RNG slot machines, sprawling grade matrices, or artificial recluse-engineer unlock grinds. **Plan C** pairs a **flat, readable 18-material economy** with a **standard `0 → 300 km/s` Sub-Light Booster** on every ship, **Onboard Field Fabrication** for consumable charges, and **Specialized Industry Workshops** tied directly to Pioneer's starport economy types.

```mermaid
graph TD
    subgraph Sources["1. Acquisition Channels (No Tedium)"]
        A1["Ring & Asteroid Mining (Single Scoop: 1t Ore + Trace Materials)"]
        A2["Ship Wreck Salvage (Single Scoop: 1-3 Wreckage Canisters)"]
        A3["Passive Scans & Exploration (Telemetry, Combat Logs, Nav Data)"]
    end

    subgraph Storage["2. Micro-Storage"]
        M1["MaterialsInventory (Zero-Mass Bank, 18 Flat Materials)"]
    end

    subgraph Fabricator["3. Onboard Field Fabricator (Consumables)"]
        F1["Overdrive Boost Cells (Vent Heat / Reset Cooldown)"]
        F2["FSD Jump Charges (+25% / +50% / +100% Range)"]
        F3["Emergency O2/N2, Munitions, Countermeasures & Hull Patch Kits"]
    end

    subgraph Workshops["4. Specialized Industry Workshops (Deterministic T1-T3)"]
        W1["Industrial: Thrusters, Sub-Light Boosters & Hull"]
        W2["High-Tech: FSD, Shields, Sensors & Capacitors"]
        W3["Mining/Refinery: Lasers, Scoops, Reclaimers & Material Exchange"]
        W4["Military & Lawless: Weapons, Stealth & Experimental Mods"]
    end

    A1 --> M1
    A2 --> M1
    A3 --> M1
    M1 --> Fabricator
    M1 --> Workshops
```

---

## 2. Flat Material Economy & Single-Scoop Collection (`MaterialsInventory`)

### 2.1 Zero-Mass 18-Material Ledger (No Grades)
Materials reside in dedicated ship micro-containers and mainframe memory banks (`MaterialsInventory`, zero cargo tonnage, persisted across ship swaps and save/load). Instead of confusing 5-grade matrices, **Plan C** uses **18 distinct, purpose-driven materials** with straightforward per-material storage caps (e.g., `250` units each):

#### A. Ring & Asteroid Mining (8 Materials — Single Scoop)
Mining lasers still chip off standard **1-ton market commodity canisters** (`CargoBody`) as implemented in [RingField.cpp](../src/planet/RingField.cpp) and [Mining.lua](../data/modules/Mining.lua). When the player scoops a mined canister, they **keep the 1t commodity to sell for credits** *and* the cargo scoop's internal separator automatically extracts trace materials directly into `MaterialsInventory`—no chasing separate glowing fragments. Yields scale with ring reserve grade (`Depleted` `0.25×` → `Pristine` `2.4×`).

| Ring / Body Source | Material ID | Display Name | Primary Crafting Uses |
| :--- | :--- | :--- | :--- |
| **Icy (Water)** | `deuterium_slush` | **Deuterium Slush** | *High-Impulse Booster Capacitor*, *Overdrive Boost Cells*, *FSD Jump Charges* |
| **Icy (Water)** | `cryo_coolant` | **Cryo-Coolant** | *Cryo-Cooled Booster Manifold*, *Overdrive Boost Cells*, thermal venting mods |
| **Icy (Ammonia/Methane)** | `volatile_compounds` | **Volatile Compounds** | Munitions, countermeasures, emergency O2/N2, explosive payload tuning |
| **Icy (Ammonia/Methane)** | `carbon_polymers` | **Carbon Polymers** | Lightweight structural seals, hull patch kits, stealth coatings |
| **Rocky** | `silicate_ceramics` | **Silicate Ceramics** | *Cryo-Cooled Booster Manifold*, heat shields, thermal armor liners |
| **Rocky** | `raw_conductors` | **Raw Conductors** | Power distribution, sensor/capacitor bus upgrades |
| **Metal-Rich / Metallic** | `refractory_alloys` | **Refractory Alloys** | Thruster nozzles, reinforced hull plating, weapon barrels |
| **Metal-Rich / Metallic** | `rare_isotopes` | **Rare Isotopes** | *High-Impulse Booster Capacitor*, FSD range coils, `+100%` jump charges |

#### B. Ship Wreck Salvage (7 Materials — Single Scoop)
When NPC ships are destroyed in normal space (`Ship::Explode`), they drop **1–3 Wreckage Canisters** (`CargoBody` salvage). Scooping a wreckage canister deposits salvaged components directly into `MaterialsInventory` (no cargo hold clutter). Installing an optional internal **Scrap Reclaimer** (`misc.scrap_reclaimer_1`) increases component recovery per canister (`+50%` to `+100%` yield).

| Material ID | Display Name | Primary Crafting Uses |
| :--- | :--- | :--- |
| `drive_coils` | **Drive Coils** | *Cryo-Cooled Booster Manifold*, main thruster tuning |
| `capacitor_banks` | **Capacitor Banks** | *High-Impulse Booster Capacitor*, recharge & weapon power couplers |
| `armor_shards` | **Armor Shards** | Hull reinforcement & reactive plating upgrades |
| `shield_emitters` | **Shield Emitters** | Shield generator strength, regen & thermal resistance |
| `focusing_lenses` | **Focusing Lenses** | Mining laser efficiency, beam thermal control & energy weapons |
| `fsd_fragments` | **FSD Fragments** | Hyperdrive optimal mass & boot/spool speed upgrades |
| `encrypted_firmware` | **Encrypted Firmware** | Stealth/low-emission tuning, syndicate mods & future Plan D hacking |

#### C. Passive Scans & Exploration (3 Materials — Automatic)
Earned automatically from passive ship/wake scans (`ScanManager` / Plan I), combat engagement scans, and system exploration (Plan G):

| Material ID | Display Name | Primary Crafting Uses |
| :--- | :--- | :--- |
| `drive_telemetry` | **Drive Telemetry** | Thruster responsiveness, Supercruise & boost control tuning |
| `combat_logs` | **Combat Logs** | Weapon tracking, kinetic/thermal experimental calibration |
| `navigational_data` | **Navigational Data** | FSD plotting efficiency, long-range jump optimization |

### 2.2 Material Exchange (Mining / Refinery Stations)
Mining and Refinery starports host a deterministic **Material Exchange** desk allowing players to trade surplus materials within or across pools at fair, transparent conversion rates so rare drops remain accessible without tedious farming.

---

## 3. Standard Sub-Light Booster (`0 → 300 km/s`) & Craftable Support

### 3.1 Built-In Flight Mechanic (`SublightBooster`)
Every ship comes equipped out of the box with a **Standard Sub-Light Booster** (dedicated boost key, e.g. `Tab`) to make normal-space flight responsive when closing station distances, escaping gravity wells, or maneuvering in combat:
* **Performance Envelope:** Dumps high-impulse thrust to accelerate rapidly from `0` to `~300 km/s` (scaled cleanly by ship class and current mass).
* **Tactical Constraints:** Governed by a **Boost Capacitor + Heat** bar on the HUD. Sustained boosting builds heat and drains the boost capacitor; releasing boost allows thermal dissipation and capacitor recharge. Overheating triggers thermal throttling and mild module/hull stress rather than an instant lockup.

### 3.2 Crafting Support (Boost Longer, Boost Quicker & Boost Cells)
Mining materials do **not** passively buff the booster—players actively **craft** upgrades and consumables from their materials:

1. **Permanent Workshop Upgrades (Installed on Thruster/Booster System, Tier 1–3):**
   * **Cryo-Cooled Booster Manifold (*Boost Longer*):**
     * *Recipe (Tier 1 base):* `6× Cryo-Coolant` + `4× Silicate Ceramics` + `2× Drive Coils` + workshop fee.
     * *Effect:* Expands thermal/capacitor ceiling so the ship can sustain high-impulse boost burns noticeably longer before hitting heat limits.
   * **High-Impulse Booster Capacitor (*Boost Quicker*):**
     * *Recipe (Tier 1 base):* `6× Deuterium Slush` + `3× Rare Isotopes` + `2× Capacitor Banks` + workshop fee.
     * *Effect:* Increases acceleration ramp-up toward `300 km/s` and shortens capacitor recharge cooldown between bursts.
2. **Consumable Field Crafting (Onboard Fabricator):**
   * **Overdrive Boost Cell:**
     * *Recipe:* `2× Deuterium Slush` + `1× Cryo-Coolant`.
     * *Effect:* Adds a charge to the ship's visible boost cell rack (`Boost Cells: N`). Activating a cell in flight immediately vents accumulated boost heat, resets capacitor cooldown, and sustains an extended surge.

---

## 4. Specialized Industry Workshops (Deterministic Upgrades, No Recluse Engineers)

Instead of 6–8 hidden MMO-style recluse engineers with arbitrary unlock chores, **permanent module crafting** is hosted directly at starports matching Pioneer's existing economy profiles (`data/economy/industries/`):

| Starport Industry / Type | Workshop Specialization |
| :--- | :--- |
| **Industrial Stations** | Thrusters, **Sub-Light Boosters** (*Boost Longer* / *Boost Quicker*), Hull & Armor |
| **High-Tech Stations** | Frame Shift Drives, Shields, Sensors & Capacitors |
| **Mining / Refinery Stations** | Mining Lasers, Cargo Scoops, Scrap Reclaimers & **Material Exchange** |
| **Military / Frontline Bases** | Weapons, Countermeasures & Reinforced Subsystems |
| **Lawless / Syndicate Outposts** | Stealth, Low-Emission & trade-off Experimental Mods *(e.g., Thermal Vent, Corrosive Shell)* |

### Deterministic `AppliedModification` Persistence (`ShipTuning`)
Every equipment item can carry an `AppliedModification` struct saved in JSON. Crafting an upgrade **modifies the installed module directly**—taking **no extra equipment slots**—and travels with that module whenever moved between ships via Plan A's hangar transfer or **Resident Station Storage**:

```cpp
struct AppliedModification {
    std::string blueprintId;     // e.g., "booster_cryo_manifold", "booster_high_impulse", "fsd_range_coil"
    uint8_t tier = 0;            // 1..3 (exact deterministic % bonus, zero RNG)
    std::string experimentalId;  // optional trade-off mod, e.g., "thermal_vent", "corrosive_shell"
    std::unordered_map<std::string, double> statMultipliers;
};
```

* **Zero RNG:** Tier 1, Tier 2, and Tier 3 deliver exact, predictable stat changes with transparent material + credit costs.
* **Trade-Off Experimental Mods (Optional):** Lawless/Syndicate and Military workshops allow fitting one signature trade-off modifier per eligible module (e.g., *Thermal Vent* on Beam Lasers, *Corrosive Shell* on Kinetic Cannons, *Mass Manager* on FSDs).

---

## 5. Onboard Field Fabricator (`Synthesis.lua`)

Accessible directly from the cockpit Inventory/Systems panel (`engineering-view.lua`) with a short `3.0s` fabrication progress bar, keeping materials continuously useful after permanent upgrades are completed:

1. **Overdrive Boost Cells:** `2× Deuterium Slush` + `1× Cryo-Coolant` → `+1` boost rack charge for instant heat dump / cooldown reset.
2. **FSD Jump Charges:**
   * *Standard (`+25%` next jump range):* `2× Deuterium Slush` + `1× Navigational Data`.
   * *Extended (`+50%` next jump range):* `3× Deuterium Slush` + `2× Rare Isotopes` + `1× FSD Fragments`.
   * *Overcharged (`+100%` next jump range):* `4× Deuterium Slush` + `4× Rare Isotopes` + `2× FSD Fragments`.
   * Consumed on the next hyperspace jump (`Hyperspace.cpp` multiplies jump range cap for a single jump).
3. **Life Support O2/N2 Refill:** `2× Volatile Compounds` + `1× Cryo-Coolant` → replenishes emergency atmospheric reserves.
4. **Ordnance & Countermeasure Restock:** `2× Volatile Compounds` + `2× Refractory Alloys` → refills kinetic ammo, chaff, or heat-sink cartridges in deep space.
5. **Field Hull Patch Kit:** `3× Carbon Polymers` + `2× Silicate Ceramics` → emergency in-flight hull seal/repair charge.

---

## 6. Implementation Milestones

### Milestone 1: `MaterialsInventory`, Flat 18-Material Catalog & Single-Scoop Mining
* [x] Implement zero-mass `MaterialsInventory` component on `Player`, persisted in save JSON and exposed to Lua (`player:AddMaterial`, `player:GetMaterialCount`, `player:ConsumeMaterial`).
* [x] Define the 18-material catalog in `data/modules/Engineering/Materials.lua`.
* [x] Hook single-scoop extraction into mined `CargoBody` collection ([RingField.cpp](../src/planet/RingField.cpp), [Mining.lua](../data/modules/Mining.lua), `Ship::OnScoopCargo`) so scooping 1t ore/ice keeps the commodity and deposits trace materials scaled by reserve grade.

### Milestone 2: Standard Sub-Light Booster (`0 → 300 km/s`) & HUD Gauge
* [x] Implement `SublightBooster` on `Ship` with dedicated boost input (`LAlt` / `BindSublightBoost`), rapid `0 → 300 km/s` acceleration curve, Boost Capacitor + Heat tracking, and thermal throttling.
* [x] Render the HUD Boost Capacitor / Heat bar and Boost Cell rack indicator in `data/pigui/modules/flight-ui/booster.lua`.

### Milestone 3: Ship Wreckage Drops, Salvage Reclamation & Passive Scans
* [x] Spawn 1–3 weighted Wreckage Canisters (`CargoBody`) when NPC ships explode cleanly in normal space (`onShipExploded`).
* [x] Implement single-scoop wreck extraction into `MaterialsInventory` and add optional `misc.scrap_reclaimer_1` internal module to boost salvage yields.
* [x] Hook passive scan/exploration events (`onScanComplete`, `onShipScanned`, `onEnterSystem`) to award `drive_telemetry`, `combat_logs`, `navigational_data`, and `encrypted_firmware`.

### Milestone 4: Onboard Field Fabricator (`Synthesis.lua`)
* [x] Implement `Synthesis.lua` recipes, `3.0s` fabrication timer, and consumable charge racks (Overdrive Boost Cells, FSD Jump Charges, O2/N2, Munitions/Countermeasures, Hull Patch Kits).
* [x] Hook `SublightBooster` boost cell trigger and `HyperdriveType:GetRange` single-jump range multiplier (`Player:GetFsdJumpBoost` / `OnEnterHyperspace`).
* [x] Build the cockpit Materials Bank & Field Fabricator UI in `data/pigui/modules/info-view/08-engineering.lua`.

### Milestone 5: Specialized Industry Workshops & `AppliedModification` Persistence
* [x] Add `AppliedModification` serialization onto `Equipment` instances and ensure modifications persist across ship swaps and Plan A **Resident Station Storage** transfers.
* [x] Implement `Workshops.lua` routing by starport economy (`industrial`, `high_tech`, `mining`, `military`, `lawless`), deterministic Tier 1–3 blueprints (including *Cryo-Cooled Booster Manifold* and *High-Impulse Booster Capacitor*), trade-off Experimental Mods, and the Mining/Refinery **Material Exchange**.
* [x] Add the Station Workshop tab in `data/pigui/modules/station-view/14-workshop.lua`.
* [x] **Closeout Polish Pass:** Author 18 custom vector SVG material icons (`data/icons/materials/*.svg`) + `material-icons.lua`, redesign Engineering (`08-engineering.lua`) to match Commodities Market's sortable/filterable master-detail layout with Material Dossier, add compact right-sidebar Flight View Field Fabricator (`flight-ui/fabricator.lua`), overhaul Station Workshop (`14-workshop.lua`) with Equipment-Market-style module sections/EquipCards, bay status strip, Before/After blueprint cards & 2-list Material Exchange, wire remaining blueprint stats (`hull_strength`, `sensor_gain`, `mining_yield`, live `weapon_efficiency`), add `[T1–T3]` engineering badges/tooltips to `EquipCard`, and fix Equipment Market scrollbar padding (`equipment-outfitter.lua`).

---

## 7. Verification Criteria
1. **Persistence & Zero Mass:** Collect mining, salvage, and scan materials; verify zero impact on `ship.freeCapacity` / jump mass and full persistence across save/load.
2. **Single-Scoop Extraction:** Mine a Planetary Ring boulder and destroy an NPC ship; scoop the 1t ore canister and wreckage canister, confirming the ore enters cargo hold for sale while matching trace/salvage materials enter `MaterialsInventory` with no extra micro-fragments to chase.
3. **Standard Booster & Crafted Support:** Verify stock ships boost rapidly `0 → 300 km/s` governed by Boost Capacitor + Heat; craft *Cryo-Cooled Booster Manifold* (longer burn) and *High-Impulse Booster Capacitor* (faster ramp/recharge) at an Industrial Workshop plus an *Overdrive Boost Cell* in the Field Fabricator, and confirm measurable flight-model improvements and cell consumption.
4. **Field Synthesis & Workshop Persistence:** Craft and trigger a `+100%` FSD Jump Charge to verify single-jump range doubling and consumption on transit; unequip a Tier-3 upgraded module into Plan A Resident Station Storage and equip it onto another ship, verifying `AppliedModification` stats remain intact.
