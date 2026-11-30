-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Event      = require 'Event'
local Game       = require 'Game'
local Rand       = require 'Rand'
local Serializer = require 'Serializer'
local SystemPath = require 'SystemPath'

local UniverseOptions = {}

UniverseOptions.DEFAULTS = {
	-- Galaxy & Factions
	startingFactionPct = 100,
	territoryMode      = "OPEN_FRONTIER", -- "OPEN_FRONTIER" | "CONSOLIDATED"
	distantEnclave     = false,
	galaxySeed         = 0,

	-- Geopolitics & War
	geopoliticsScale   = 1.0,
	crisisIntensity    = 1.0,
	splinterChance     = 0.55,
	coreResilience     = true,
	frontierExpansion  = 1.0,

	-- Security, Piracy & Traffic
	pirateActivity     = 1.0,
	policePresence     = 1.0,
	trafficDensity     = 1.0,

	-- Economy & Ship Operations
	taxScale           = 1.0,
	wearScale          = 1.0,
	insuranceScale     = 1.0,
}

UniverseOptions.RANGES = {
	startingFactionPct = { min = 15,   max = 130,  integer = true },
	galaxySeed         = { min = 0,    max = 999999999, integer = true },
	geopoliticsScale   = { min = 0.0,  max = 3.0 },
	crisisIntensity    = { min = 0.25, max = 2.5 },
	splinterChance     = { min = 0.0,  max = 1.0 },
	frontierExpansion  = { min = 0.0,  max = 2.5 },
	pirateActivity     = { min = 0.0,  max = 2.5 },
	policePresence     = { min = 0.0,  max = 2.5 },
	trafficDensity     = { min = 0.25, max = 2.0 },
	taxScale           = { min = 0.0,  max = 2.0 },
	wearScale          = { min = 0.0,  max = 2.5 },
	insuranceScale     = { min = 0.5,  max = 2.0 },
}

local CORE_POWERS = {
	["Solar Federation"] = true,
	["Commonwealth of Independent Worlds"] = true,
	["Haber Corporation"] = true,
}

-- All New Game preset allegiances remain protected so preset starts and regional loadouts never break
local PROTECTED_FACTIONS = {
	["Independent"] = true,
	["Solar Federation"] = true,
	["Commonwealth of Independent Worlds"] = true,
	["Haber Corporation"] = true,
	["Rim Commonwealth"] = true,
	["Druello Pirates"] = true,
	["Free Systems"] = true,
	["Obsidian Worlds"] = true,
	["Tolisian Scientific Community"] = true,
	["Blood Expanse"] = true,
	["Stellar Union"] = true,
}

local EXTRA_FACTION_PREFIXES = {
	"Vanguard", "Horizon", "Astral", "Meridian", "Cygnus", "Solstice",
	"Aegis", "Kepler", "Polaris", "Frontier", "Bastion", "Helios",
	"Zenith", "Rigel", "Draco", "Covenant", "Pelican", "Nomad",
}

local EXTRA_FACTION_SUFFIXES = {
	"Compact", "Directorate", "League", "Commonwealth", "Syndicate",
	"Collective", "Concordat", "Protectorate", "Charter", "Union",
}

local ENCLAVE_NAMES = {
	"Vanguard Reach",
	"Far West Colony",
	"Aurora Enclave",
	"Outrider Collective",
	"Colonia Horizon",
	"Meridian Haven",
}

local currentOptions = nil
local distantEnclaveInfo = nil

local function clampNumber(val, defaultVal, minVal, maxVal, isInt)
	if type(val) ~= "number" or val ~= val then
		return defaultVal
	end
	local clamped = math.max(minVal, math.min(maxVal, val))
	if isInt then
		clamped = math.floor(clamped + 0.5)
	end
	return clamped
end

function UniverseOptions.Sanitize(opts)
	local out = {}
	local src = (type(opts) == "table") and opts or {}

	for k, defVal in pairs(UniverseOptions.DEFAULTS) do
		local range = UniverseOptions.RANGES[k]
		if range then
			out[k] = clampNumber(src[k], defVal, range.min, range.max, range.integer)
		elseif type(defVal) == "boolean" then
			if type(src[k]) == "boolean" then
				out[k] = src[k]
			else
				out[k] = defVal
			end
		elseif k == "territoryMode" then
			if src[k] == "CONSOLIDATED" or src[k] == "OPEN_FRONTIER" then
				out[k] = src[k]
			else
				out[k] = defVal
			end
		else
			out[k] = (src[k] ~= nil) and src[k] or defVal
		end
	end

	return out
end

currentOptions = UniverseOptions.Sanitize(nil)

function UniverseOptions.Get()
	local copy = {}
	for k, v in pairs(currentOptions) do
		copy[k] = v
	end
	return copy
end

function UniverseOptions.GetValue(key)
	if currentOptions and currentOptions[key] ~= nil then
		return currentOptions[key]
	end
	return UniverseOptions.DEFAULTS[key]
end

function UniverseOptions.Set(opts)
	currentOptions = UniverseOptions.Sanitize(opts)
	return UniverseOptions.Get()
end

function UniverseOptions.GetDistantEnclave()
	if not distantEnclaveInfo then return nil end
	return {
		name = distantEnclaveInfo.name,
		systemName = distantEnclaveInfo.systemName,
		path = distantEnclaveInfo.path and {
			x = distantEnclaveInfo.path.x,
			y = distantEnclaveInfo.path.y,
			z = distantEnclaveInfo.path.z,
			i = distantEnclaveInfo.path.i,
		} or nil,
	}
end

local function hsvToRgb(h, s, v)
	local i = math.floor(h * 6)
	local f = h * 6 - i
	local p = v * (1 - s)
	local q = v * (1 - f * s)
	local t = v * (1 - (1 - f) * s)
	local m = i % 6
	if m == 0 then return v, t, p
	elseif m == 1 then return q, v, p
	elseif m == 2 then return p, v, t
	elseif m == 3 then return p, q, v
	elseif m == 4 then return t, p, v
	else return v, p, q end
end

local function distanceSqLy(p1, p2)
	local dx = ((p1.sectorX or 0) - (p2.sectorX or 0)) * 8.0
	local dy = ((p1.sectorY or 0) - (p2.sectorY or 0)) * 8.0
	local dz = ((p1.sectorZ or 0) - (p2.sectorZ or 0)) * 8.0
	return dx * dx + dy * dy + dz * dz
end

local function tryGetSectorSystems(galaxy, sx, sy, sz)
	if not galaxy or not galaxy.GetSector then return nil end
	local ok, systems = pcall(function() return galaxy:GetSector(sx, sy, sz) end)
	if ok and type(systems) == "table" and #systems > 0 then
		return systems
	end
	return nil
end

function UniverseOptions.ApplyStartingGalaxySetup(chosenAllegianceName, startSystemPath, galaxy)
	if not Game.GetFactions then return end

	local opts = currentOptions or UniverseOptions.DEFAULTS
	local seedVal = (opts.galaxySeed and opts.galaxySeed > 0) and opts.galaxySeed or 32001337
	local rand = Rand.New(seedVal)
	local changedBorders = false
	distantEnclaveInfo = nil

	local okF, rawFactions = pcall(Game.GetFactions)
	if not okF or type(rawFactions) ~= "table" then return end

	local totalCount = 0
	local protectedCount = 0
	local prunable = {}
	local surviving = {}
	local existingHomeworlds = {}
	local existingNames = {}

	for _, f in ipairs(rawFactions) do
		if f and f.name then
			totalCount = totalCount + 1
			existingNames[f.name] = true
			if f.hasHomeworld and f.homeworld then
				table.insert(existingHomeworlds, f.homeworld)
			end
			local isProtected = PROTECTED_FACTIONS[f.name]
				or (chosenAllegianceName and f.name == chosenAllegianceName)
			if isProtected then
				protectedCount = protectedCount + 1
				table.insert(surviving, f)
			else
				table.insert(prunable, f)
			end
		end
	end

	-- 1. Prune factions when startingFactionPct < 100
	local pct = opts.startingFactionPct or 100
	if pct < 100 and Game.EliminateFaction and #prunable > 0 then
		local targetTotal = math.max(protectedCount, math.floor(totalCount * (pct / 100.0) + 0.5))
		local toRemove = math.max(0, totalCount - targetTotal)
		toRemove = math.min(toRemove, #prunable)

		for i = #prunable, 2, -1 do
			local j = rand:Integer(1, i)
			prunable[i], prunable[j] = prunable[j], prunable[i]
		end

		local eliminatedSet = {}
		for i = 1, toRemove do
			local fac = prunable[i]
			if fac and fac.name then
				local okElim = pcall(Game.EliminateFaction, fac.name)
				if okElim then
					eliminatedSet[fac.name] = true
					changedBorders = true
				end
			end
		end

		for i = toRemove + 1, #prunable do
			if prunable[i] and not eliminatedSet[prunable[i].name] then
				table.insert(surviving, prunable[i])
			end
		end

		-- Consolidated territory mode: expand surviving factions to absorb vacated space
		if toRemove > 0 and opts.territoryMode == "CONSOLIDATED" and Game.AdjustFactionRadius then
			local boostLy = math.min(10.0, (1.0 - pct / 100.0) * 12.0)
			if boostLy > 0.1 then
				for _, f in ipairs(surviving) do
					if f.name ~= "Independent" and f.hasHomeworld then
						local mult = CORE_POWERS[f.name] and 0.45 or 1.0
						pcall(Game.AdjustFactionRadius, f.name, boostLy * mult)
					end
				end
				-- Protect the player's starting system ownership if consolidated radii overlapped it
				if startSystemPath and chosenAllegianceName and chosenAllegianceName ~= "" and Game.SetSystemFaction then
					local sysPath = startSystemPath:SystemOnly()
					local okSys, sysObj = pcall(function() return sysPath:GetStarSystem() end)
					if okSys and sysObj and sysObj.faction and sysObj.faction.name ~= chosenAllegianceName then
						pcall(Game.SetSystemFaction, sysPath, chosenAllegianceName)
					end
				end
			end
		end
	end

	-- 2. Spawn additional minor frontier factions when startingFactionPct > 100
	if pct > 100 and Game.CreateDynamicFaction and galaxy then
		local extraTarget = math.min(18, math.floor((pct - 100) / 100.0 * 50 + 0.5))
		local created = 0
		local attempts = 0
		local govChoices = { "CISLIBDEM", "SOCDEM", "MILDICT1", "PLUTOCRATIC", "COMMUNIST" }

		while created < extraTarget and attempts < extraTarget * 18 do
			attempts = attempts + 1
			local sx = rand:Integer(-14, 14)
			local sy = rand:Integer(-14, 14)
			local sz = rand:Integer(-6, 6)
			local distLy = math.sqrt(sx * sx + sy * sy + sz * sz) * 8.0
			if distLy >= 45.0 and distLy <= 115.0 then
				local systems = tryGetSectorSystems(galaxy, sx, sy, sz)
				if systems then
					local pick = systems[rand:Integer(1, #systems)]
					local pickPath = pick and pick.path
					if pickPath then
						local tooClose = false
						if startSystemPath and distanceSqLy(pickPath, startSystemPath) < 144.0 then
							tooClose = true
						end
						if not tooClose then
							for _, hw in ipairs(existingHomeworlds) do
								if distanceSqLy(pickPath, hw) < 144.0 then
									tooClose = true
									break
								end
							end
						end
						if not tooClose then
							local fName = EXTRA_FACTION_PREFIXES[rand:Integer(1, #EXTRA_FACTION_PREFIXES)]
								.. " " .. EXTRA_FACTION_SUFFIXES[rand:Integer(1, #EXTRA_FACTION_SUFFIXES)]
							if not existingNames[fName] then
								local r, g, b = hsvToRgb(rand:Number(0.02, 0.98), 0.70, 0.90)
								local gov = govChoices[rand:Integer(1, #govChoices)]
								local okCreate, fac = pcall(Game.CreateDynamicFaction, {
									name = fName,
									homeworld = pickPath:SystemOnly(),
									colour = { r, g, b },
									radius = 5.5,
									govType = gov,
									militaryName = fName .. " Defense Fleet",
									policeName = fName .. " Security",
								})
								if okCreate and fac then
									existingNames[fName] = true
									table.insert(existingHomeworlds, pickPath:SystemOnly())
									created = created + 1
									changedBorders = true
								end
							end
						end
					end
				end
			end
		end
	end

	-- 3. Distant Frontier Enclave (Colonia-style deep-space colony far west of Sol)
	if opts.distantEnclave and Game.CreateDynamicFaction and galaxy then
		local enclaveSeed = Rand.New(seedVal + 7717)
		local enclaveName = ENCLAVE_NAMES[enclaveSeed:Integer(1, #ENCLAVE_NAMES)]
		if existingNames[enclaveName] then
			enclaveName = enclaveName .. " II"
		end

		local placed = false
		for attempt = 1, 120 do
			local sx = enclaveSeed:Integer(-2980, -2890)
			local sy = enclaveSeed:Integer(-2570, -2480)
			local sz = enclaveSeed:Integer(-3, 2)
			local systems = tryGetSectorSystems(galaxy, sx, sy, sz)
			if systems then
				local pick = systems[enclaveSeed:Integer(1, #systems)]
				if pick and pick.path then
					local sp = pick.path:SystemOnly()
					local okCreate, fac = pcall(Game.CreateDynamicFaction, {
						name = enclaveName,
						homeworld = sp,
						colour = { 0.18, 0.85, 0.92 },
						radius = 6.0,
						govType = "CISLIBDEM",
						militaryName = enclaveName .. " Frontier Wing",
						policeName = enclaveName .. " Marshal Service",
					})
					if okCreate and fac then
						if Game.AdjustFactionRadius then
							pcall(Game.AdjustFactionRadius, enclaveName, 16.0) -- 6.0 + 16.0 = 22.0 ly enclave
						end
						distantEnclaveInfo = {
							name = enclaveName,
							systemName = pick.name or "Deep Frontier",
							path = {
								x = sp.sectorX,
								y = sp.sectorY,
								z = sp.sectorZ,
								i = sp.systemIndex,
							},
						}
						changedBorders = true
						placed = true
						break
					end
				end
			end
		end
		if not placed then
			logWarning("UniverseOptions: Unable to locate star system for Distant Frontier Enclave.")
		end
	end

	if changedBorders and Game.RefreshGalaxyBorders then
		pcall(Game.RefreshGalaxyBorders)
	end
end

Event.Register("onGameEnd", function()
	currentOptions = UniverseOptions.Sanitize(nil)
	distantEnclaveInfo = nil
end)

local function serialize()
	return {
		options = currentOptions,
		distantEnclaveInfo = distantEnclaveInfo,
	}
end

local function unserialize(data)
	if type(data) == "table" then
		currentOptions = UniverseOptions.Sanitize(data.options)
		distantEnclaveInfo = data.distantEnclaveInfo
	else
		currentOptions = UniverseOptions.Sanitize(nil)
		distantEnclaveInfo = nil
	end
end

Serializer:Register("UniverseOptionsDB", serialize, unserialize)

return UniverseOptions
