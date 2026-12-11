-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Equipment = require 'Equipment'
local Commodities = require 'Commodities'

local HyperdriveType = require '.Types'.HyperdriveType

--
-- Civilian Drives
--

-- Player-flyable ships
Equipment.Register("hyperspace.hyperdrive_1", HyperdriveType.New {
	l10n_key="DRIVE_CLASS1", fuel=Commodities.hydrogen,
	slot = { type="hyperdrive.civilian", size=1 },
	mass=1.4, volume=2.5, power_draw=0.5, default_priority=4, capabilities={ hyperclass=1 },
	fuel_resv_size = 1, factor_eff = 65, fsd_grade = 2,
	price=1700, purchasable=true, tech_level=3,
	icon_name="equip_hyperdrive"
})
Equipment.Register("hyperspace.hyperdrive_2", HyperdriveType.New {
	l10n_key="DRIVE_CLASS2", fuel=Commodities.hydrogen,
	slot = { type="hyperdrive.civilian", size=2 },
	mass=4, volume=6, power_draw=0.8, default_priority=4, capabilities={ hyperclass=2 },
	fuel_resv_size = 4, factor_eff = 60, fsd_grade = 2,
	price=2300, purchasable=true, tech_level=4,
	icon_name="equip_hyperdrive"
})
Equipment.Register("hyperspace.hyperdrive_3", HyperdriveType.New {
	l10n_key="DRIVE_CLASS3", fuel=Commodities.hydrogen,
	slot = { type="hyperdrive.civilian", size=3 },
	mass=9.5, volume=15, power_draw=1.3, default_priority=4, capabilities={ hyperclass=3 },
	fuel_resv_size = 10, factor_eff = 55, fsd_grade = 2,
	price=7500, purchasable=true, tech_level=4,
	icon_name="equip_hyperdrive"
})
Equipment.Register("hyperspace.hyperdrive_4", HyperdriveType.New {
	l10n_key="DRIVE_CLASS4", fuel=Commodities.hydrogen,
	slot = { type="hyperdrive.civilian", size=4 },
	mass=25, volume=40, power_draw=2.0, default_priority=4, capabilities={ hyperclass=4 },
	fuel_resv_size = 30, factor_eff = 42, fsd_grade = 2,
	price=21000, purchasable=true, tech_level=6,
	icon_name="equip_hyperdrive"
})
Equipment.Register("hyperspace.hyperdrive_5", HyperdriveType.New {
	l10n_key="DRIVE_CLASS5", fuel=Commodities.hydrogen,
	slot = { type="hyperdrive.civilian", size=5 },
	mass=76, volume=120, power_draw=3.0, default_priority=4, capabilities={ hyperclass=5 },
	fuel_resv_size = 75, factor_eff = 35, fsd_grade = 2,
	price=68000, purchasable=true, tech_level=7,
	icon_name="equip_hyperdrive"
})

-- Small bulk-ship jumpdrive
Equipment.Register("hyperspace.hyperdrive_6", HyperdriveType.New {
	l10n_key="DRIVE_CLASS6", fuel=Commodities.hydrogen,
	slot = { type="hyperdrive.civilian", size=6 },
	mass=152, volume=340, power_draw=4.5, default_priority=4, capabilities={ hyperclass=6 },
	fuel_resv_size = 120, factor_eff = 30, fsd_grade = 2,
	price=129000, purchasable=true, tech_level=7,
	icon_name="equip_hyperdrive"
})
-- Large bulk-ship jumpdrive
Equipment.Register("hyperspace.hyperdrive_7", HyperdriveType.New {
	l10n_key="DRIVE_CLASS7", fuel=Commodities.hydrogen,
	slot = { type="hyperdrive.civilian", size=7 },
	mass=540, volume=960, power_draw=6.0, default_priority=4, capabilities={ hyperclass=7 },
	fuel_resv_size = 350, factor_eff = 25, fsd_grade = 2,
	price=341000, purchasable=true, tech_level=9,
	icon_name="equip_hyperdrive"
})

-- Bay-mounted retrofit hyperdrive for short-range hulls without a factory hyperdrive slot
Equipment.Register("hyperspace.hyperdrive_retrofit_1", HyperdriveType.New {
	l10n_key = "DRIVE_RETROFIT_CLASS1", fuel = Commodities.hydrogen,
	slot = { type = "internal.hyperdrive", size = 1 },
	mass = 2.0, volume = 3.0, power_draw = 0.65, default_priority = 4, capabilities = { hyperclass = 1 },
	fuel_resv_size = 1, factor_eff = 52, factor_time = 0.85, fsd_grade = 1,
	price = 4200, purchasable = true, tech_level = 3,
	icon_name = "equip_hyperdrive"
})

--
-- Upgraded Civilian Drives (Grade C / B / A)
--

local civilian_base_specs = {
	{ class=1, mass=1.4, volume=2.5, fuel_resv_size=1,   factor_eff=65, price=1700,   tech_level=3 },
	{ class=2, mass=4.0, volume=6.0, fuel_resv_size=4,   factor_eff=60, price=2300,   tech_level=4 },
	{ class=3, mass=9.5, volume=15,  fuel_resv_size=10,  factor_eff=55, price=7500,   tech_level=4 },
	{ class=4, mass=25,  volume=40,  fuel_resv_size=30,  factor_eff=42, price=21000,  tech_level=6 },
	{ class=5, mass=76,  volume=120, fuel_resv_size=75,  factor_eff=35, price=68000,  tech_level=7 },
	{ class=6, mass=152, volume=340, fuel_resv_size=120, factor_eff=30, price=129000, tech_level=7 },
	{ class=7, mass=540, volume=960, fuel_resv_size=350, factor_eff=25, price=341000, tech_level=9 },
}

local civilian_upgrade_grades = {
	{ suffix="c", key="C", fuel_mult=1.5, eff_mult=1.20, time_mult=1.10, mass_mult=1.00, price_mult=2.5,  tl_add=1, fsd_grade=3 },
	{ suffix="b", key="B", fuel_mult=2.0, eff_mult=1.38, time_mult=1.25, mass_mult=0.95, price_mult=5.5,  tl_add=2, fsd_grade=4 },
	{ suffix="a", key="A", fuel_mult=2.5, eff_mult=1.60, time_mult=1.40, mass_mult=0.85, price_mult=12.0, tl_add=3, fsd_grade=5 },
}

for _, base in ipairs(civilian_base_specs) do
	for _, grade in ipairs(civilian_upgrade_grades) do
		local id = string.format("hyperspace.hyperdrive_%d_%s", base.class, grade.suffix)
		local l10n = string.format("DRIVE_CLASS%d_%s", base.class, grade.key)
		-- Round reservoir to 0.5t increments for clean UI display
		local resv = math.floor(base.fuel_resv_size * grade.fuel_mult * 2 + 0.5) / 2
		local mass = math.floor(base.mass * grade.mass_mult * 10 + 0.5) / 10
		local eff = math.floor(base.factor_eff * grade.eff_mult + 0.5)
		local price = math.floor(base.price * grade.price_mult / 100 + 0.5) * 100

		Equipment.Register(id, HyperdriveType.New {
			l10n_key = l10n, fuel = Commodities.hydrogen,
			slot = { type = "hyperdrive.civilian", size = base.class },
			mass = mass, volume = base.volume, power_draw = (0.4 + base.class * 0.45), default_priority = 4, capabilities = { hyperclass = base.class },
			fuel_resv_size = resv, factor_eff = eff, factor_time = grade.time_mult, fsd_grade = grade.fsd_grade,
			price = price, purchasable = true, tech_level = math.min(10, base.tech_level + grade.tl_add),
			icon_name = "equip_hyperdrive"
		})
	end
end

--
-- Military Drives (not yet ported)
--

Equipment.Register("hyperspace.hyperdrive_mil1", HyperdriveType.New {
	l10n_key="DRIVE_MIL1", fuel=Commodities.military_fuel, byproduct=Commodities.radioactives,
	slot = { type="hyperdrive.military", size=1 },
	mass=2, volume=2.5, power_draw=0.6, default_priority=4, capabilities={ hyperclass=1 },
	fuel_resv_size = 1, factor_eff = 75, fsd_grade = 6,
	price=23000, purchasable=true, tech_level=10,
	icon_name="equip_hyperdrive_mil"
})
Equipment.Register("hyperspace.hyperdrive_mil2", HyperdriveType.New {
	l10n_key="DRIVE_MIL2", fuel=Commodities.military_fuel, byproduct=Commodities.radioactives,
	slot = { type="hyperdrive.military", size=2 },
	mass=5.5, volume=6, power_draw=1.0, default_priority=4, capabilities={ hyperclass=2 },
	fuel_resv_size = 4, factor_eff = 68, fsd_grade = 6,
	price=47000, purchasable=true, tech_level="MILITARY",
	icon_name="equip_hyperdrive_mil"
})
Equipment.Register("hyperspace.hyperdrive_mil3", HyperdriveType.New {
	l10n_key="DRIVE_MIL3", fuel=Commodities.military_fuel, byproduct=Commodities.radioactives,
	slot = { type="hyperdrive.military", size=3 },
	mass=12.5, volume=15, power_draw=1.6, default_priority=4, capabilities={ hyperclass=3 },
	fuel_resv_size = 10, factor_eff = 60, fsd_grade = 6,
	price=85000, purchasable=true, tech_level="MILITARY",
	icon_name="equip_hyperdrive_mil"
})
Equipment.Register("hyperspace.hyperdrive_mil4", HyperdriveType.New {
	l10n_key="DRIVE_MIL4", fuel=Commodities.military_fuel, byproduct=Commodities.radioactives,
	slot = { type="hyperdrive.military", size=4 },
	mass=32, volume=40, power_draw=2.4, default_priority=4, capabilities={ hyperclass=4 },
	fuel_resv_size = 30, factor_eff = 48, fsd_grade = 6,
	price=214000, purchasable=true, tech_level="MILITARY",
	icon_name="equip_hyperdrive_mil"
})
Equipment.Register("hyperspace.hyperdrive_mil5", HyperdriveType.New {
	l10n_key="DRIVE_MIL5", fuel=Commodities.military_fuel, byproduct=Commodities.radioactives,
	slot = { type="hyperdrive.military", size=5 },
	mass=105, volume=120, power_draw=3.6, default_priority=4, capabilities={ hyperclass=5 },
	fuel_resv_size = 75, factor_eff = 42, fsd_grade = 6,
	price=540000, purchasable=false, tech_level="MILITARY",
	icon_name="equip_hyperdrive_mil"
})
