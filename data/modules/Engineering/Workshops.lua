-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game            = require 'Game'
local Event           = require 'Event'
local Comms           = require 'Comms'
local Economy         = require 'Economy'
local PlayerState     = require 'PlayerState'
local StationProfiles = require 'StationProfiles'
local Materials       = require 'modules.Engineering.Materials'

local Workshops = {}

Workshops.SPECIALIZATIONS = {
	industrial = {
		id = "industrial",
		name = "Industrial Propulsion & Hull Workshop",
		summary = "Thrusters, Sub-Light Boosters (Longer / Quicker), and Reinforced Hull Plating.",
	},
	high_tech = {
		id = "high_tech",
		name = "High-Tech Avionics & FSD Lab",
		summary = "Hyperdrive Range Coils, Shield Emitters, and Wideband Sensors.",
	},
	mining = {
		id = "mining",
		name = "Mining & Refinery Engineering Bay",
		summary = "Mining Laser Focus Upgrades and Deterministic Material Exchange (2:1).",
	},
	military = {
		id = "military",
		name = "Military Ordnance & Systems Armory",
		summary = "Weapon Overcharge Lenses and Reinforced Tactical Subsystems.",
	},
	lawless = {
		id = "lawless",
		name = "Syndicate Custom Tuning Rig",
		summary = "Trade-Off Experimental Overrides (Thermal Vent, Corrosive Shell, Mass Manager).",
	},
}

Workshops.BLUEPRINTS = {
	booster_cryo_manifold = {
		id = "booster_cryo_manifold",
		name = "Cryo-Cooled Booster Manifold (Boost Longer)",
		desc = "Expands sub-light booster thermal capacity and slows capacitor drain for longer burns.",
		workshop = "industrial",
		slotPrefix = "thruster",
		statKey = "booster_longer",
		tiers = {
			[1] = { mult = 1.25, fee = 2500,  cost = { cryo_coolant = 6, silicate_ceramics = 4, drive_coils = 2 } },
			[2] = { mult = 1.50, fee = 7500,  cost = { cryo_coolant = 10, silicate_ceramics = 6, drive_coils = 4 } },
			[3] = { mult = 1.85, fee = 18000, cost = { cryo_coolant = 16, silicate_ceramics = 10, drive_coils = 6, drive_telemetry = 2 } },
		},
	},
	booster_high_impulse = {
		id = "booster_high_impulse",
		name = "High-Impulse Booster Capacitor (Boost Quicker)",
		desc = "Increases sub-light booster acceleration rate and shortens recharge cooldown.",
		workshop = "industrial",
		slotPrefix = "thruster",
		statKey = "booster_quicker",
		tiers = {
			[1] = { mult = 1.25, fee = 2500,  cost = { deuterium_slush = 6, rare_isotopes = 3, capacitor_banks = 2 } },
			[2] = { mult = 1.50, fee = 7500,  cost = { deuterium_slush = 10, rare_isotopes = 5, capacitor_banks = 4 } },
			[3] = { mult = 1.85, fee = 18000, cost = { deuterium_slush = 16, rare_isotopes = 8, capacitor_banks = 6, drive_telemetry = 2 } },
		},
	},
	hull_reinforced_plating = {
		id = "hull_reinforced_plating",
		name = "Composite Hull Reinforcement",
		desc = "Bonds refractory alloy and polymer layers onto internal hull structure modules.",
		workshop = "industrial",
		slotPrefixes = { "structure", "hull" },
		statKey = "hull_strength",
		tiers = {
			[1] = { mult = 1.12, fee = 3000,  cost = { refractory_alloys = 5, armor_shards = 3, carbon_polymers = 4 } },
			[2] = { mult = 1.25, fee = 8500,  cost = { refractory_alloys = 9, armor_shards = 5, carbon_polymers = 7 } },
			[3] = { mult = 1.40, fee = 19000, cost = { refractory_alloys = 14, armor_shards = 8, carbon_polymers = 10 } },
		},
	},
	fsd_range_coil = {
		id = "fsd_range_coil",
		name = "Long-Range FSD Field Coil",
		desc = "Optimizes hyperdrive spatial field geometry for extended single-jump range.",
		workshop = "high_tech",
		slotPrefixes = { "hyperdrive", "internal.hyperdrive" },
		statKey = "fsd_range",
		tiers = {
			[1] = { mult = 1.12, fee = 4000,  cost = { rare_isotopes = 4, fsd_fragments = 2, navigational_data = 2 } },
			[2] = { mult = 1.25, fee = 11000, cost = { rare_isotopes = 8, fsd_fragments = 4, navigational_data = 4 } },
			[3] = { mult = 1.40, fee = 24000, cost = { rare_isotopes = 14, fsd_fragments = 7, navigational_data = 6 } },
		},
	},
	shield_emitter_tuning = {
		id = "shield_emitter_tuning",
		name = "Reinforced Shield Emitter",
		desc = "Amplifies shield generator capacity through high-conductivity field windings.",
		workshop = "high_tech",
		slotPrefix = "shield",
		statKey = "shield_strength",
		tiers = {
			[1] = { mult = 1.15, fee = 3500,  cost = { shield_emitters = 3, raw_conductors = 5, capacitor_banks = 2 } },
			[2] = { mult = 1.30, fee = 9500,  cost = { shield_emitters = 5, raw_conductors = 9, capacitor_banks = 4 } },
			[3] = { mult = 1.50, fee = 21000, cost = { shield_emitters = 8, raw_conductors = 14, capacitor_banks = 6 } },
		},
	},
	sensor_wideband = {
		id = "sensor_wideband",
		name = "Wideband Telemetry Array",
		desc = "Calibrates sensor receivers for sharper long-range signature resolution.",
		workshop = "high_tech",
		slotPrefix = "sensor",
		statKey = "sensor_gain",
		tiers = {
			[1] = { mult = 1.15, fee = 2500,  cost = { raw_conductors = 4, drive_telemetry = 2 } },
			[2] = { mult = 1.30, fee = 6500,  cost = { raw_conductors = 8, drive_telemetry = 4, encrypted_firmware = 1 } },
			[3] = { mult = 1.50, fee = 14000, cost = { raw_conductors = 12, drive_telemetry = 6, encrypted_firmware = 3 } },
		},
	},
	mining_laser_focus = {
		id = "mining_laser_focus",
		name = "Resonant Mining Laser Focus",
		desc = "Sharpens mining beam thermal coupling for cleaner asteroid and ring extraction.",
		workshop = "mining",
		slotPrefix = "weapon.mining",
		statKey = "mining_yield",
		tiers = {
			[1] = { mult = 1.15, fee = 2000, cost = { focusing_lenses = 2, silicate_ceramics = 4, raw_conductors = 4 } },
			[2] = { mult = 1.30, fee = 5500, cost = { focusing_lenses = 4, silicate_ceramics = 8, raw_conductors = 7 } },
			[3] = { mult = 1.50, fee = 12500, cost = { focusing_lenses = 6, silicate_ceramics = 12, raw_conductors = 10 } },
		},
	},
	weapon_overcharged_lenses = {
		id = "weapon_overcharged_lenses",
		name = "Overcharged Optical Lenses",
		desc = "Hardens primary weapon emitters for improved sustained thermal efficiency.",
		workshop = "military",
		slotPrefixes = { "weapon.energy", "weapon.turret.energy" },
		excludePrefix = "weapon.mining",
		statKey = "weapon_efficiency",
		tiers = {
			[1] = { mult = 1.10, fee = 3500,  cost = { focusing_lenses = 3, volatile_compounds = 4, combat_logs = 2 } },
			[2] = { mult = 1.22, fee = 9500,  cost = { focusing_lenses = 5, volatile_compounds = 7, combat_logs = 4 } },
			[3] = { mult = 1.35, fee = 22000, cost = { focusing_lenses = 8, volatile_compounds = 12, combat_logs = 6 } },
		},
	},
}

Workshops.EXPERIMENTALS = {
	mass_manager = {
		id = "mass_manager",
		name = "Mass Manager",
		desc = "+6% hyperdrive jump range multiplier.",
		workshop = "lawless",
		slotPrefixes = { "hyperdrive", "internal.hyperdrive" },
		statKey = "fsd_range",
		mult = 1.06,
		fee = 9000,
		cost = { rare_isotopes = 4, fsd_fragments = 3, encrypted_firmware = 2 },
	},
	thermal_vent = {
		id = "thermal_vent",
		name = "Thermal Vent",
		desc = "Vents excess emitter heat (+12% weapon thermal efficiency).",
		workshop = "lawless",
		slotPrefixes = { "weapon.energy", "weapon.turret.energy" },
		statKey = "weapon_efficiency",
		mult = 1.12,
		fee = 8000,
		cost = { cryo_coolant = 6, focusing_lenses = 3, encrypted_firmware = 2 },
	},
	corrosive_shell = {
		id = "corrosive_shell",
		name = "Overpressure Injector",
		desc = "+12% sub-light booster surge efficiency.",
		workshop = "lawless",
		slotPrefix = "thruster",
		statKey = "booster_quicker",
		mult = 1.12,
		fee = 8000,
		cost = { volatile_compounds = 6, capacitor_banks = 3, encrypted_firmware = 2 },
	},
}

local MINING_INDUSTRIES = {
	ore_mine = true,
	carbon_mine = true,
	ice_mine = true,
	ore_refinery = true,
	telluric_ore_refinery = true,
	recycling = true,
}

function Workshops.GetStationSpecializations(station)
	if not station then return {} end
	local profile = StationProfiles.Classify(station)
	if profile and profile.purpose == StationProfiles.PURPOSES.PENAL then
		return {}
	end

	local specs = {}
	local sbody = StationProfiles.GetSystemBody(station)
	local industries = {}
	if sbody then
		local okEcon, econ = pcall(Economy.GetStationEconomy, sbody)
		if okEcon and econ and econ.industries then
			industries = econ.industries
		end
	end

	local hasMiningInd = false
	for _, indId in ipairs(industries) do
		if MINING_INDUSTRIES[indId] then
			hasMiningInd = true
			break
		end
	end

	if profile then
		local secondary = profile.secondary or {}
		if profile.purpose == StationProfiles.PURPOSES.INDUSTRIAL or secondary.INDUSTRIAL then
			specs.industrial = true
		end
		if profile.purpose == StationProfiles.PURPOSES.SCIENCE or secondary.SCIENCE then
			specs.high_tech = true
		end
		if hasMiningInd or profile.purpose == StationProfiles.PURPOSES.INDUSTRIAL then
			specs.mining = true
		end
		if profile.purpose == StationProfiles.PURPOSES.MILITARY or secondary.MILITARY then
			specs.military = true
		end
		if (profile.lawlessness or 0) >= 0.45 or profile.purpose == StationProfiles.PURPOSES.FRONTIER or secondary.FRONTIER then
			specs.lawless = true
		end
	end

	-- Every non-penal civilian starport maintains at least a baseline Industrial Propulsion & Hull Workshop
	if not next(specs) then
		specs.industrial = true
	end

	return specs
end

function Workshops.MatchesEquipment(bp, equip)
	if not bp or not equip or not equip.slot or not equip.slot.type then return false end
	local stype = equip.slot.type
	if bp.excludePrefix and stype:sub(1, #bp.excludePrefix) == bp.excludePrefix then
		return false
	end
	if bp.slotPrefixes then
		for _, p in ipairs(bp.slotPrefixes) do
			if stype:sub(1, #p) == p then return true end
		end
		return false
	end
	if bp.slotPrefix then
		return stype:sub(1, #bp.slotPrefix) == bp.slotPrefix
	end
	return false
end

function Workshops.GetBlueprintsForEquipment(equip)
	local out = {}
	for _, bp in pairs(Workshops.BLUEPRINTS) do
		if Workshops.MatchesEquipment(bp, equip) then
			table.insert(out, bp)
		end
	end
	table.sort(out, function(a, b) return a.name < b.name end)
	return out
end

function Workshops.GetExperimentalsForEquipment(equip)
	local out = {}
	for _, ex in pairs(Workshops.EXPERIMENTALS) do
		if Workshops.MatchesEquipment(ex, equip) then
			table.insert(out, ex)
		end
	end
	table.sort(out, function(a, b) return a.name < b.name end)
	return out
end

local function rebuildStatMultipliers(mod)
	local mults = {}
	if mod.blueprintId and mod.tier and mod.tier > 0 then
		local bp = Workshops.BLUEPRINTS[mod.blueprintId]
		if bp and bp.tiers[mod.tier] then
			mults[bp.statKey] = bp.tiers[mod.tier].mult
		end
	end
	if mod.experimentalId then
		local ex = Workshops.EXPERIMENTALS[mod.experimentalId]
		if ex then
			mults[ex.statKey] = (mults[ex.statKey] or 1.0) * ex.mult
		end
	end
	mod.statMultipliers = mults
end

Workshops.STAT_LABELS = {
	booster_longer    = "Booster Burn Duration",
	booster_quicker   = "Booster Ramp & Cooldown",
	hull_strength     = "Effective Hull Durability",
	fsd_range         = "Hyperdrive Jump Range",
	shield_strength   = "Shield Capacity",
	sensor_gain       = "Sensor & Radar Range",
	mining_yield      = "Mining Laser Yield",
	weapon_efficiency = "Weapon Thermal Efficiency",
}

function Workshops.FormatStatBonus(statKey, mult)
	local label = Workshops.STAT_LABELS[statKey] or tostring(statKey)
	local pct = math.floor(((mult or 1.0) - 1.0) * 100 + 0.5)
	if pct >= 0 then
		return string.format("+%d%% %s", pct, label)
	else
		return string.format("%d%% %s", pct, label)
	end
end

function Workshops.RecalculateShipTuning(ship)
	if not ship or not ship:exists() then return end
	local equipSet = ship:GetComponent('EquipSet')
	if not equipSet then return end

	local totals = {
		booster_longer  = 1.0,
		booster_quicker = 1.0,
		shield_strength = 1.0,
		hull_strength   = 1.0,
		sensor_gain     = 1.0,
		mining_yield    = 1.0,
	}

	for slotKey, equip in pairs(equipSet.installed or {}) do
		local mod = equip and rawget(equip, "appliedMod")
		if mod and mod.statMultipliers then
			for k, v in pairs(mod.statMultipliers) do
				if totals[k] ~= nil and type(v) == "number" and v > 1.0 then
					totals[k] = math.max(totals[k], v)
				end
			end
		end
		if equip and equip.RefreshWeaponTuning then
			local slot = (equipSet.config and equipSet.config.slots and equipSet.config.slots[slotKey])
				or equip.slot
				or (type(slotKey) == "string" and { id = slotKey } or nil)
			if slot and slot.id then
				equip:RefreshWeaponTuning(ship, slot)
			end
		end
	end

	if ship.SetBoosterTuning then
		ship:SetBoosterTuning(totals.booster_longer, totals.booster_quicker)
	end
	if ship.setprop then
		ship:setprop("shield_tuning_mult", totals.shield_strength)
		ship:setprop("hull_tuning_mult", totals.hull_strength)
		ship:setprop("sensor_tuning_mult", totals.sensor_gain)
		ship:setprop("mining_tuning_mult", totals.mining_yield)
	end
	if ship.UpdateEquipStats then
		ship:UpdateEquipStats()
	end
	if ship.UpdateLuaStats then
		ship:UpdateLuaStats()
	end
end

function Workshops.CanApplyBlueprint(station, player, equip, blueprintId, targetTier)
	if not station or not player or not equip then return false, "Dock at a station first" end
	local bp = Workshops.BLUEPRINTS[blueprintId]
	if not bp then return false, "Unknown blueprint" end
	if not Workshops.MatchesEquipment(bp, equip) then return false, "Incompatible module" end

	local specs = Workshops.GetStationSpecializations(station)
	if not specs[bp.workshop] then
		local ws = Workshops.SPECIALIZATIONS[bp.workshop]
		return false, "Requires " .. (ws and ws.name or bp.workshop)
	end

	local tierDef = bp.tiers[targetTier]
	if not tierDef then return false, "Invalid tier" end

	local curMod = rawget(equip, "appliedMod")
	local curTier = (curMod and curMod.blueprintId == blueprintId) and (curMod.tier or 0) or 0
	if targetTier <= curTier then
		return false, "Already at Tier " .. tostring(curTier)
	end
	if targetTier > curTier + 1 then
		return false, "Must craft Tier " .. tostring(curTier + 1) .. " first"
	end

	if PlayerState.GetMoney() < tierDef.fee then
		return false, "Insufficient credits"
	end

	for matId, need in pairs(tierDef.cost) do
		if (player:GetMaterialCount(matId) or 0) < need then
			local def = Materials.BY_ID[matId]
			return false, "Missing " .. (def and def.name or matId)
		end
	end

	return true
end

function Workshops.ApplyBlueprint(station, player, equip, blueprintId, targetTier)
	local ok, reason = Workshops.CanApplyBlueprint(station, player, equip, blueprintId, targetTier)
	if not ok then return false, reason end

	local bp = Workshops.BLUEPRINTS[blueprintId]
	local tierDef = bp.tiers[targetTier]

	for matId, need in pairs(tierDef.cost) do
		player:ConsumeMaterial(matId, need)
	end
	PlayerState.AddMoney(-tierDef.fee)

	local curMod = rawget(equip, "appliedMod")
	local expId = curMod and curMod.experimentalId or nil
	local newMod = {
		blueprintId = blueprintId,
		tier = targetTier,
		experimentalId = expId,
		statMultipliers = {},
	}
	rebuildStatMultipliers(newMod)
	equip.appliedMod = newMod

	Workshops.RecalculateShipTuning(player)

	local msg = string.format("Crafted %s (Tier %d) on %s", bp.name, targetTier, equip:GetName())
	Event.Queue("onEngineeringToast", msg)
	Comms.Message(msg, "Station Workshop")
	return true, msg
end

function Workshops.CanApplyExperimental(station, player, equip, expId)
	if not station or not player or not equip then return false, "Dock at a station first" end
	local ex = Workshops.EXPERIMENTALS[expId]
	if not ex then return false, "Unknown experimental mod" end
	if not Workshops.MatchesEquipment(ex, equip) then return false, "Incompatible module" end

	local specs = Workshops.GetStationSpecializations(station)
	if not specs[ex.workshop] then
		return false, "Requires Syndicate / Frontier Outpost"
	end

	local curMod = rawget(equip, "appliedMod")
	if curMod and curMod.experimentalId == expId then
		return false, "Already installed"
	end

	if PlayerState.GetMoney() < ex.fee then
		return false, "Insufficient credits"
	end
	for matId, need in pairs(ex.cost) do
		if (player:GetMaterialCount(matId) or 0) < need then
			local def = Materials.BY_ID[matId]
			return false, "Missing " .. (def and def.name or matId)
		end
	end
	return true
end

function Workshops.ApplyExperimental(station, player, equip, expId)
	local ok, reason = Workshops.CanApplyExperimental(station, player, equip, expId)
	if not ok then return false, reason end

	local ex = Workshops.EXPERIMENTALS[expId]
	for matId, need in pairs(ex.cost) do
		player:ConsumeMaterial(matId, need)
	end
	PlayerState.AddMoney(-ex.fee)

	local curMod = rawget(equip, "appliedMod") or {}
	local newMod = {
		blueprintId = curMod.blueprintId,
		tier = curMod.tier or 0,
		experimentalId = expId,
		statMultipliers = {},
	}
	rebuildStatMultipliers(newMod)
	equip.appliedMod = newMod

	Workshops.RecalculateShipTuning(player)

	local msg = string.format("Installed %s on %s", ex.name, equip:GetName())
	Event.Queue("onEngineeringToast", msg)
	Comms.Message(msg, "Syndicate Rig")
	return true, msg
end

function Workshops.ExchangeMaterials(station, player, fromId, toId, batches)
	batches = math.max(1, math.floor(batches or 1))
	if not station or not player then return false, "Dock at a Mining/Refinery station" end
	local specs = Workshops.GetStationSpecializations(station)
	if not specs.mining then return false, "Requires Mining / Refinery station" end
	if not fromId or not toId or fromId == toId then return false, "Select two different materials" end

	local spend = batches * 2
	if (player:GetMaterialCount(fromId) or 0) < spend then
		return false, "Need " .. tostring(spend) .. " source units"
	end
	local added = player:AddMaterial(toId, batches, Materials.DEFAULT_CAP)
	if added <= 0 then
		return false, "Target material storage full"
	end
	player:ConsumeMaterial(fromId, added * 2)

	local fromDef = Materials.BY_ID[fromId]
	local toDef = Materials.BY_ID[toId]
	local msg = string.format("Exchanged %d %s -> %d %s",
		added * 2, fromDef and fromDef.name or fromId,
		added, toDef and toDef.name or toId)
	Event.Queue("onEngineeringToast", msg)
	return true, msg
end

Event.Register("onGameStart", function()
	if Game.player then
		Workshops.RecalculateShipTuning(Game.player)
	end
end)

Event.Register("onShipEquipmentChanged", function(ship)
	if ship and ship.IsPlayer and ship:IsPlayer() then
		Workshops.RecalculateShipTuning(ship)
	end
end)

Event.Register("onShipDocked", function(ship, station)
	if ship and ship.IsPlayer and ship:IsPlayer() then
		Workshops.RecalculateShipTuning(ship)
	end
end)

return Workshops
