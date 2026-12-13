-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game          = require 'Game'
local Space         = require 'Space'
local Engine        = require 'Engine'
local Event         = require 'Event'
local Comms         = require 'Comms'
local Serializer    = require 'Serializer'
local CommodityType = require 'CommodityType'

local Materials = {}

Materials.DEFAULT_CAP = 250

Materials.LIST = {
	-- Ring & Asteroid Mining (8)
	{
		id = "deuterium_slush",
		name = "Deuterium Slush",
		group = "Mining",
		source = "Icy (Water) Rings",
		uses = "High-Impulse Booster, Boost Cells, FSD Jump Charges",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "cryo_coolant",
		name = "Cryo-Coolant",
		group = "Mining",
		source = "Icy (Water) Rings",
		uses = "Cryo-Cooled Booster, Boost Cells, O2 Refill",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "volatile_compounds",
		name = "Volatile Compounds",
		group = "Mining",
		source = "Icy (Ammonia/Methane) Rings",
		uses = "Munitions, Countermeasures, O2/N2 Refill",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "carbon_polymers",
		name = "Carbon Polymers",
		group = "Mining",
		source = "Icy (Ammonia/Methane) Rings",
		uses = "Hull Patch Kits, Reinforced Hull Plating",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "silicate_ceramics",
		name = "Silicate Ceramics",
		group = "Mining",
		source = "Rocky Rings & Asteroids",
		uses = "Cryo-Cooled Booster, Hull Patch Kits, Mining Focus",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "raw_conductors",
		name = "Raw Conductors",
		group = "Mining",
		source = "Rocky Rings & Asteroids",
		uses = "Shield Tuning, Mining Focus, Sensor Tuning",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "refractory_alloys",
		name = "Refractory Alloys",
		group = "Mining",
		source = "Metal-Rich / Metallic Rings",
		uses = "Reinforced Hull, Munitions, Thruster Nozzles",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "rare_isotopes",
		name = "Rare Isotopes",
		group = "Mining",
		source = "Metal-Rich / Metallic Rings",
		uses = "High-Impulse Booster, FSD Coils, +50%/+100% FSD Charges",
		cap = Materials.DEFAULT_CAP,
	},

	-- Ship Wreck Salvage (6)
	{
		id = "drive_coils",
		name = "Drive Coils",
		group = "Salvage",
		source = "Ship Wreckage",
		uses = "Cryo-Cooled Booster, Thruster Tuning",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "capacitor_banks",
		name = "Capacitor Banks",
		group = "Salvage",
		source = "Ship Wreckage",
		uses = "High-Impulse Booster, Shield Tuning",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "armor_shards",
		name = "Armor Shards",
		group = "Salvage",
		source = "Ship Wreckage",
		uses = "Reinforced Hull Plating",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "shield_emitters",
		name = "Shield Emitters",
		group = "Salvage",
		source = "Ship Wreckage",
		uses = "Shield Emitter Tuning",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "focusing_lenses",
		name = "Focusing Lenses",
		group = "Salvage",
		source = "Ship Wreckage",
		uses = "Weapon Lenses, Mining Laser Focus",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "fsd_fragments",
		name = "FSD Fragments",
		group = "Salvage",
		source = "Ship Wreckage",
		uses = "FSD Range Coils, Extended FSD Charges",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "encrypted_firmware",
		name = "Encrypted Firmware",
		group = "Salvage",
		source = "Ship Wreckage (Rare)",
		uses = "Experimental & Syndicate Mods",
		cap = Materials.DEFAULT_CAP,
	},

	-- Passive Scans & Exploration (3)
	{
		id = "drive_telemetry",
		name = "Drive Telemetry",
		group = "Scan",
		source = "Ship & Wake Scans",
		uses = "Propulsion & Booster Diagnostics",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "combat_logs",
		name = "Combat Logs",
		group = "Scan",
		source = "Combat Scans & Skirmishes",
		uses = "Weapon Overcharge Calibration",
		cap = Materials.DEFAULT_CAP,
	},
	{
		id = "navigational_data",
		name = "Navigational Data",
		group = "Scan",
		source = "System Exploration",
		uses = "FSD Range Coils, Standard FSD Charges",
		cap = Materials.DEFAULT_CAP,
	},
}

Materials.BY_ID = {}
for _, m in ipairs(Materials.LIST) do
	Materials.BY_ID[m.id] = m
end

local SALVAGE_IDS = {
	"drive_coils",
	"capacitor_banks",
	"armor_shards",
	"shield_emitters",
	"focusing_lenses",
	"fsd_fragments",
}

local RESERVE_MULT = {
	Depleted = 0.5,
	Low      = 0.75,
	Common   = 1.0,
	Major    = 1.5,
	Pristine = 2.0,
}

local RING_MATS = {
	["Icy (Water)"]           = { "deuterium_slush", "cryo_coolant" },
	["Icy (Ammonia/Methane)"] = { "volatile_compounds", "carbon_polymers" },
	["Rocky"]                 = { "silicate_ceramics", "raw_conductors" },
	["Metal-Rich"]            = { "refractory_alloys", "rare_isotopes" },
	["Metallic"]              = { "refractory_alloys", "rare_isotopes" },
}

local ship_wreckage = CommodityType.GetCommodity("ship_wreckage")
if not ship_wreckage then
	ship_wreckage = CommodityType.RegisterCommodity("ship_wreckage", {
		l10n_key = "SHIP_WRECKAGE",
		l10n_resource = "commodity",
		price = 0,
		mass = 0,
		purchasable = false,
		icon_name = "Default",
		model_name = "cargo",
	})
end

local awardedKeys = {}

local function emitAwardToast(prefix, awards)
	if not awards or #awards == 0 then return end
	local parts = {}
	for _, a in ipairs(awards) do
		local def = Materials.BY_ID[a.id]
		local label = def and def.name or a.id
		table.insert(parts, string.format("+%d %s", a.qty, label))
	end
	local msg = prefix .. ": " .. table.concat(parts, ", ")
	Event.Queue("onEngineeringToast", msg)
	Comms.Message(msg, "Engineering")
end

local function grantMaterials(player, specList, prefix)
	if not player or not player:IsPlayer() or not player.AddMaterial then return {} end
	local awards = {}
	for _, spec in ipairs(specList) do
		local added = player:AddMaterial(spec.id, spec.qty, Materials.DEFAULT_CAP)
		if added and added > 0 then
			table.insert(awards, { id = spec.id, qty = added })
		end
	end
	if #awards > 0 and prefix then
		emitAwardToast(prefix, awards)
	end
	return awards
end

function Materials.ExtractFromMiningScoop(player, sourceTag)
	if not player or not player:IsPlayer() or type(sourceTag) ~= "string" then return end

	local miningMult = math.max(1.0, tonumber(player["mining_tuning_mult"]) or 1.0)
	local specs = {}
	if sourceTag:sub(1, 5) == "ring:" then
		local rest = sourceTag:sub(6)
		local sep = rest:match("^.*():")
		local comp = sep and rest:sub(1, sep - 1) or rest
		local grade = sep and rest:sub(sep + 1) or "Common"
		local mult = (RESERVE_MULT[grade] or 1.0) * miningMult
		local pool = RING_MATS[comp] or RING_MATS["Rocky"]

		local primaryId = pool[1]
		local secondaryId = pool[2]
		local primaryQty = math.max(1, math.floor(Engine.rand:Integer(1, 2) * mult + 0.5))
		table.insert(specs, { id = primaryId, qty = primaryQty })
		if Engine.rand:Number(0, 1) < (0.45 * mult) then
			local secQty = math.max(1, math.floor(1 * mult + 0.5))
			table.insert(specs, { id = secondaryId, qty = secQty })
		end
		grantMaterials(player, specs, "Ore Scoop Extracted")
	elseif sourceTag:sub(1, 5) == "belt:" then
		local rest = sourceTag:sub(6)
		local sep = rest:match("^.*():")
		local comp = sep and rest:sub(1, sep - 1) or rest
		local grade = sep and rest:sub(sep + 1) or "Common"
		local mult = (RESERVE_MULT[grade] or 1.0) * miningMult
		local pool = RING_MATS[comp] or RING_MATS["Rocky"]

		local primaryId = pool[1]
		local secondaryId = pool[2]
		local primaryQty = math.max(1, math.floor(Engine.rand:Integer(1, 2) * mult + 0.5))
		table.insert(specs, { id = primaryId, qty = primaryQty })
		if Engine.rand:Number(0, 1) < (0.70 * mult) then
			local secQty = math.max(1, math.floor(1 * mult + 0.5))
			table.insert(specs, { id = secondaryId, qty = secQty })
		end
		grantMaterials(player, specs, "Belt Ore Scoop Extracted")
	elseif sourceTag:sub(1, 9) == "asteroid:" then
		local metal = tonumber(sourceTag:sub(10)) or 0.3
		local primaryId = (metal >= 0.5) and "refractory_alloys" or "silicate_ceramics"
		local secondaryId = (metal >= 0.5) and "rare_isotopes" or "raw_conductors"
		local primaryQty = math.max(1, math.floor(Engine.rand:Integer(1, 2) * miningMult + 0.5))
		table.insert(specs, { id = primaryId, qty = primaryQty })
		if Engine.rand:Number(0, 1) < (0.45 * miningMult) then
			table.insert(specs, { id = secondaryId, qty = 1 })
		end
		grantMaterials(player, specs, "Asteroid Scoop Extracted")
	end
end

function Materials.ExtractFromWreckScoop(player, sourceTag)
	if not player or not player:IsPlayer() then return end

	local reclaimerMult = ((player["scrap_reclaimer_cap"] or 0) > 0) and 1.75 or 1.0
	local idx1 = Engine.rand:Integer(1, #SALVAGE_IDS)
	local idx2 = Engine.rand:Integer(1, #SALVAGE_IDS)
	if idx2 == idx1 then
		idx2 = (idx1 % #SALVAGE_IDS) + 1
	end

	local qty1 = math.max(1, math.ceil(Engine.rand:Integer(1, 2) * reclaimerMult))
	local specs = { { id = SALVAGE_IDS[idx1], qty = qty1 } }
	if Engine.rand:Number(0, 1) < 0.65 then
		local qty2 = math.max(1, math.ceil(1 * reclaimerMult))
		table.insert(specs, { id = SALVAGE_IDS[idx2], qty = qty2 })
	end

	local isWantedWreck = type(sourceTag) == "string" and sourceTag:sub(1, 13) == "wreck:wanted:"
	local firmwareChance = isWantedWreck and 0.40 or 0.20
	if (player["scrap_reclaimer_cap"] or 0) > 0 then
		firmwareChance = firmwareChance + 0.10
	end
	if Engine.rand:Number(0, 1) < firmwareChance then
		table.insert(specs, { id = "encrypted_firmware", qty = 1 })
	end

	local label = ((player["scrap_reclaimer_cap"] or 0) > 0) and "Reclaimer Salvaged" or "Wreck Salvaged"
	grantMaterials(player, specs, label)
end

local function onShipExploded(ship, cause, speed)
	if not ship or ship:IsPlayer() then return end
	if not Game.player or not Game.player:exists() or (Game.player.GetHullPercent and Game.player:GetHullPercent() <= 0) then return end
	if ship.GetFlightState and ship:GetFlightState() ~= "FLYING" then return end
	if Game.player.GetFlightState and Game.player:GetFlightState() == "HYPERSPACE" then return end

	local okDist, dist = pcall(function() return ship:DistanceTo(Game.player) end)
	if not okDist or not dist or dist > 50000 then return end

	local count = Engine.rand:Integer(1, 3)
	local isWanted = ship.IsWanted and ship:IsWanted()
	local prefix = isWanted and "wreck:wanted:" or "wreck:"
	local tag = prefix .. tostring(ship.shipId or "hull")
	for _ = 1, count do
		local cb = Space.SpawnCargoNear(ship_wreckage, ship, 15, 75, 600)
		if cb and cb.SetSourceTag then
			cb:SetSourceTag(tag)
		end
	end
end

local function onScanComplete(player, scanId)
	if not player or not player:IsPlayer() then return end
	local key = "scan:" .. tostring(Game.system and Game.system.path or "") .. ":" .. tostring(scanId)
	if awardedKeys[key] then return end
	awardedKeys[key] = true

	local specs = { { id = "navigational_data", qty = 1 } }
	grantMaterials(player, specs, "Scan Telemetry")
end

local function onShipScanned(target, scanner, scanType)
	local player = Game.player
	if not player or not scanner or scanner ~= player then return end
	local tLabel = (target and target.GetLabel) and target:GetLabel() or "ship"
	local key = "shipscan:" .. tostring(Game.system and Game.system.path or "") .. ":" .. tostring(tLabel) .. ":" .. tostring(scanType or "")
	if awardedKeys[key] then return end
	awardedKeys[key] = true

	local specs = {}
	if target and target.IsWanted and target:IsWanted() then
		table.insert(specs, { id = "combat_logs", qty = 1 })
	else
		table.insert(specs, { id = "drive_telemetry", qty = 1 })
	end
	grantMaterials(player, specs, "Passive Scan")
end

local function onEnterSystem(ship)
	if not ship or not ship:IsPlayer() or not Game.system then return end
	local key = "sys:" .. tostring(Game.system.path)
	if awardedKeys[key] then return end
	awardedKeys[key] = true

	local specs = { { id = "navigational_data", qty = 1 } }
	grantMaterials(ship, specs, "System Telemetry")
end

Event.Register("onShipExploded", onShipExploded)
Event.Register("onScanComplete", onScanComplete)
Event.Register("onShipScanned", onShipScanned)
Event.Register("onEnterSystem", onEnterSystem)

Serializer:Register("EngineeringMaterials",
	function()
		return { awardedKeys = awardedKeys }
	end,
	function(data)
		awardedKeys = (data and data.awardedKeys) or {}
	end
)

return Materials
