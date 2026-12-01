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
	startingFactionCount = 104,
	startingFactionPct   = 100,
	randomizeFactions    = false,
	territoryMode        = "OPEN_FRONTIER", -- "OPEN_FRONTIER" | "CONSOLIDATED"
	distantEnclave       = false,
	galaxySeed           = 0,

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
	startingFactionCount = { min = 1,    max = 135, integer = true },
	startingFactionPct   = { min = 1,    max = 130, integer = true },
	galaxySeed           = { min = 0,    max = 999999999, integer = true },
	geopoliticsScale     = { min = 0.0,  max = 3.0 },
	crisisIntensity      = { min = 0.25, max = 2.5 },
	splinterChance       = { min = 0.0,  max = 1.0 },
	frontierExpansion    = { min = 0.0,  max = 2.5 },
	pirateActivity       = { min = 0.0,  max = 2.5 },
	policePresence       = { min = 0.0,  max = 2.5 },
	trafficDensity       = { min = 0.25, max = 2.0 },
	taxScale             = { min = 0.0,  max = 2.0 },
	wearScale            = { min = 0.0,  max = 2.5 },
	insuranceScale       = { min = 0.5,  max = 2.0 },
}

local CORE_POWERS = {
	["Solar Federation"] = true,
	["Commonwealth of Independent Worlds"] = true,
	["Haber Corporation"] = true,
}

-- Only Independent and Solar Federation (Sol) are permanently anchored so custom faction counts can scale down to 1
local PROTECTED_FACTIONS = {
	["Independent"] = true,
	["Solar Federation"] = true,
}

local EXTRA_FACTION_PREFIXES = {
	"Rim", "Obsidian", "United", "Shattered", "Free", "Stellar",
	"Vanguard", "Horizon", "Astral", "Meridian", "Cygnus", "Solstice",
	"Aegis", "Kepler", "Polaris", "Frontier", "Bastion", "Helios",
	"Zenith", "Rigel", "Draco", "Covenant", "Nomad", "Iron",
	"Crimson", "Silver", "Cobalt",
}

local EXTRA_FACTION_SUFFIXES = {
	"Alliance", "Union", "Network", "League", "Systems", "Council",
	"Worlds", "Commonwealth", "Republic", "Territories", "Compact",
	"Directorate", "Syndicate", "Collective", "Concordat",
	"Protectorate", "Charter", "Federation", "Enclave",
}

local SOL_SYS_PATH = SystemPath.New(0, 0, 0, 0)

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

	-- Backwards-compatible migration from legacy startingFactionPct saves/configs
	if src.startingFactionCount == nil and type(src.startingFactionPct) == "number" then
		local rCount = UniverseOptions.RANGES.startingFactionCount
		out.startingFactionCount = clampNumber(
			math.floor(104 * (src.startingFactionPct / 100.0) + 0.5),
			UniverseOptions.DEFAULTS.startingFactionCount,
			rCount.min,
			rCount.max,
			true
		)
	end
	out.startingFactionPct = clampNumber(
		math.floor((out.startingFactionCount / 104.0) * 100.0 + 0.5),
		100,
		UniverseOptions.RANGES.startingFactionPct.min,
		UniverseOptions.RANGES.startingFactionPct.max,
		true
	)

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

local function tryGetSectorPaths(galaxy, sx, sy, sz)
	if not galaxy then return nil end
	if galaxy.GetSectorPaths then
		local ok, entries = pcall(function() return galaxy:GetSectorPaths(sx, sy, sz) end)
		if ok and type(entries) == "table" and #entries > 0 then
			return entries
		end
		return nil
	end
	return tryGetSectorSystems(galaxy, sx, sy, sz)
end

function UniverseOptions.ComputeTierSplit(totalCount)
	local n = math.max(1, math.floor((totalCount or 104) + 0.5))
	if n == 1 then
		return 1, 0, 0
	elseif n <= 4 then
		return 1, n - 1, 0
	end
	local majorCount = math.max(1, math.min(n, math.ceil(n * 0.14)))
	local rem = n - majorCount
	local minorCount = math.floor(rem * 0.80 + 0.5)
	local indepCount = math.max(0, rem - minorCount)
	return majorCount, minorCount, indepCount
end

local function findStarportInSystem(sys)
	if not sys or not sys.rootSystemBody then return nil end
	local stack = { sys.rootSystemBody }
	local firstSurface = nil
	while #stack > 0 do
		local body = table.remove(stack)
		if body.superType == "STARPORT" then
			if body.type == "STARPORT_ORBITAL" then
				return body
			elseif not firstSurface then
				firstSurface = body
			end
		end
		local children = body.children
		if children then
			for i = #children, 1, -1 do
				table.insert(stack, children[i])
			end
		end
	end
	return firstSurface
end

local function makeTargetApi(targetObj)
	if targetObj and type(targetObj) ~= "table" and targetObj.GetFactions then
		return {
			reset = targetObj.ResetFactions and function() targetObj:ResetFactions() end or nil,
			getFactions = function() return targetObj:GetFactions() end,
			eliminateFaction = function(name) return targetObj:EliminateFaction(name) end,
			adjustFactionRadius = function(name, delta) return targetObj:AdjustFactionRadius(name, delta) end,
			setSystemFaction = function(path, name) return targetObj:SetSystemFaction(path, name) end,
			createDynamicFaction = function(spec) return targetObj:CreateDynamicFaction(spec) end,
			setFactionHierarchy = targetObj.SetFactionHierarchy and function(name, isMaj, parent) return targetObj:SetFactionHierarchy(name, isMaj, parent) end or nil,
			clearStarSystemCache = targetObj.ClearStarSystemCache and function() targetObj:ClearStarSystemCache() end or nil,
			refreshBorders = nil,
		}
	end
	return {
		reset = nil,
		getFactions = Game.GetFactions,
		eliminateFaction = Game.EliminateFaction,
		adjustFactionRadius = Game.AdjustFactionRadius,
		setSystemFaction = Game.SetSystemFaction,
		createDynamicFaction = Game.CreateDynamicFaction,
		setFactionHierarchy = Game.SetFactionHierarchy,
		clearStarSystemCache = nil,
		refreshBorders = Game.RefreshGalaxyBorders,
	}
end

local GOV_CHOICES = { "CISLIBDEM", "SOCDEM", "CORPORATE", "PLUTOCRATIC", "MILDICT1", "COMMUNIST", "LIBDEM", "DISORDER" }

local function pickUniqueFactionName(rand, existingNames)
	for _ = 1, 16 do
		local candName = EXTRA_FACTION_PREFIXES[rand:Integer(1, #EXTRA_FACTION_PREFIXES)]
			.. " " .. EXTRA_FACTION_SUFFIXES[rand:Integer(1, #EXTRA_FACTION_SUFFIXES)]
		if not existingNames[candName] then
			return candName
		end
	end
	local base = EXTRA_FACTION_PREFIXES[rand:Integer(1, #EXTRA_FACTION_PREFIXES)]
		.. " " .. EXTRA_FACTION_SUFFIXES[rand:Integer(1, #EXTRA_FACTION_SUFFIXES)]
	for suffix = 2, 20 do
		local numbered = base .. " " .. tostring(suffix)
		if not existingNames[numbered] then
			return numbered
		end
	end
	return nil
end

local function createProceduralFaction(api, rand, existingNames, existingHomeworlds, pickPath, targetRadiusLy, isMajor, parentName, colRgb)
	local fName = pickUniqueFactionName(rand, existingNames)
	if not fName then return nil end

	local gov = GOV_CHOICES[rand:Integer(1, #GOV_CHOICES)]
	local okCreate, fac = pcall(api.createDynamicFaction, {
		name = fName,
		homeworld = pickPath:SystemOnly(),
		colour = colRgb,
		radius = 6.0,
		govType = gov,
		militaryName = fName .. (isMajor and " Armada" or " Defense Fleet"),
		policeName = fName .. " Security",
		isMajor = isMajor,
		parentFaction = parentName or "",
	})
	if okCreate and fac then
		local boost = targetRadiusLy - 6.0
		if math.abs(boost) > 0.1 and api.adjustFactionRadius then
			pcall(api.adjustFactionRadius, fName, boost)
		end
		existingNames[fName] = true
		table.insert(existingHomeworlds, pickPath:SystemOnly())
		return {
			name = fName,
			path = pickPath:SystemOnly(),
			radius = targetRadiusLy,
			color = colRgb,
		}
	end
	return nil
end

local function spawnProceduralFactions(api, galaxy, rand, count, existingHomeworlds, existingNames, minDistLy, maxDistLy, radiusBoostLy)
	if count <= 0 or not api.createDynamicFaction or not galaxy then return 0, false end

	local created = 0
	local attempts = 0
	local maxAttempts = math.max(120, count * 28)
	local changed = false
	local maxSector = math.max(2, math.ceil(maxDistLy / 8.0))
	local minSpacingSq = (count <= 24) and 225.0 or 144.0

	while created < count and attempts < maxAttempts do
		attempts = attempts + 1
		local sx = rand:Integer(-maxSector, maxSector)
		local sy = rand:Integer(-maxSector, maxSector)
		local sz = rand:Integer(-math.min(6, maxSector), math.min(6, maxSector))
		local distLy = math.sqrt(sx * sx + sy * sy + sz * sz) * 8.0
		if distLy >= minDistLy and distLy <= maxDistLy then
			local entries = tryGetSectorPaths(galaxy, sx, sy, sz)
			if entries then
				local pick = entries[rand:Integer(1, #entries)]
				local pickPath = pick and pick.path
				if pickPath then
					local tooClose = false
					for _, hw in ipairs(existingHomeworlds) do
						if distanceSqLy(pickPath, hw) < minSpacingSq then
							tooClose = true
							break
						end
					end
					if not tooClose then
						local r, g, b = hsvToRgb(rand:Number(0.02, 0.98), 0.72, 0.92)
						local createdEntry = createProceduralFaction(api, rand, existingNames, existingHomeworlds, pickPath, 6.0 + radiusBoostLy, false, "", { r, g, b })
						if createdEntry then
							created = created + 1
							changed = true
						end
					end
				end
			end
		end
	end

	return created, changed
end

local function spawnNestedMinorInsideMajor(api, galaxy, rand, parent, existingNames, existingHomeworlds, minorHomeworlds, allMajors)
	if not api.createDynamicFaction or not galaxy or not parent or not parent.path then
		return nil, false
	end

	local radiusExpanded = false

	local function tryFindSpot(minHabScore)
		for _ = 1, 10 do
			local theta = rand:Number(0.0, math.pi * 2.0)
			local zFrac = rand:Number(-0.22, 0.22)
			local xyScale = math.sqrt(math.max(0.05, 1.0 - zFrac * zFrac))
			local distFrac = rand:Number(0.32, 0.88)
			local targetDist = parent.radius * distFrac
			local px = (parent.path.sectorX or 0) + math.floor((math.cos(theta) * xyScale * targetDist) / 8.0 + 0.5)
			local py = (parent.path.sectorY or 0) + math.floor((math.sin(theta) * xyScale * targetDist) / 8.0 + 0.5)
			local pz = math.max(-8, math.min(8, (parent.path.sectorZ or 0) + math.floor((zFrac * targetDist) / 8.0 + 0.5)))

			local pickPath = nil
			if minHabScore > 0 and galaxy.FindHabitableCapital then
				local okH, hab = pcall(function() return galaxy:FindHabitableCapital(px, py, pz, 2) end)
				if okH and hab and hab.path and (hab.score or 0) >= minHabScore then
					pickPath = hab.path
				end
			end
			if not pickPath and minHabScore == 0 then
				local entries = tryGetSectorPaths(galaxy, px, py, pz)
				if entries then
					local pick = entries[rand:Integer(1, #entries)]
					pickPath = pick and pick.path
				end
			end

			if pickPath then
				local dParentSq = distanceSqLy(pickPath, parent.path)
				if dParentSq <= (parent.radius * parent.radius) and dParentSq >= (16.0 * 16.0) then
					local tooClose = false
					for _, mp in ipairs(allMajors) do
						if distanceSqLy(pickPath, mp.path) < (16.0 * 16.0) then
							tooClose = true
							break
						end
					end
					if not tooClose then
						for _, mh in ipairs(minorHomeworlds) do
							if distanceSqLy(pickPath, mh) < (18.0 * 18.0) then
								tooClose = true
								break
							end
						end
					end
					if not tooClose then
						return pickPath
					end
				end
			end
		end
		return nil
	end

	-- Pass 1: Look for Earth-like / Water worlds (score >= 200), then terrestrial candidates (score >= 100)
	local pickPath = tryFindSpot(200) or tryFindSpot(100)

	-- Adaptive Major Power Expansion: if no Earth-like/habitable capital is found inside parent's boundary,
	-- safely expand the Major Power's radius (without swallowing any rival Major Power's capital) and retry.
	if not pickPath and parent.radius < 195.0 and api.adjustFactionRadius then
		local minOtherDist = 195.0
		for _, mp in ipairs(allMajors) do
			if mp.name ~= parent.name and mp.path then
				local d = math.sqrt(distanceSqLy(parent.path, mp.path))
				if d - 25.0 < minOtherDist then
					minOtherDist = d - 25.0
				end
			end
		end
		local maxSafeRad = math.min(195.0, math.max(parent.radius, minOtherDist))
		local expandBy = math.min(25.0, maxSafeRad - parent.radius)
		if expandBy >= 4.0 then
			local okAdj = pcall(api.adjustFactionRadius, parent.name, expandBy)
			if okAdj then
				parent.radius = parent.radius + expandBy
				radiusExpanded = true
				pickPath = tryFindSpot(200) or tryFindSpot(100)
			end
		end
	end

	-- Pass 2: Fallback to any valid non-overlapping system inside the Major Power boundary
	if not pickPath then
		pickPath = tryFindSpot(0)
	end
	if not pickPath then
		return nil, radiusExpanded
	end

	local minorRad = rand:Number(15.0, 25.0)
	local pCol = parent.color or { 0.45, 0.55, 0.90 }
	local rr, gg, bb = hsvToRgb(rand:Number(0.02, 0.98), 0.68, 0.90)
	local col = {
		pCol[1] * 0.35 + rr * 0.65,
		pCol[2] * 0.35 + gg * 0.65,
		pCol[3] * 0.35 + bb * 0.65,
	}
	local createdMinor = createProceduralFaction(api, rand, existingNames, existingHomeworlds, pickPath, minorRad, false, parent.name, col)
	if createdMinor then
		table.insert(minorHomeworlds, createdMinor.path)
		return createdMinor, true
	end
	return nil, radiusExpanded
end

local function placeTwoTierRandomizedFactions(api, galaxy, rand, targetCount, territoryMode, existingHomeworlds, existingNames, surviving)
	if not api.createDynamicFaction or not galaxy then return false end

	local majorCount, minorCount, indepCount = UniverseOptions.ComputeTierSplit(targetCount)
	local changed = false

	-- Anchor Solar Federation at Sol as the primary Major Power with generous scale for nested Minors
	local solRadius = (targetCount == 1) and 95.0 or ((territoryMode == "CONSOLIDATED") and 145.0 or 120.0)
	local solCurRad = 150.0
	for _, f in ipairs(surviving) do
		if f.name == "Solar Federation" then
			solCurRad = f.radius or 150.0
			break
		end
	end
	if api.adjustFactionRadius and math.abs(solRadius - solCurRad) > 0.1 then
		pcall(api.adjustFactionRadius, "Solar Federation", solRadius - solCurRad)
		changed = true
	end
	if api.setFactionHierarchy then
		pcall(api.setFactionHierarchy, "Solar Federation", true, "")
	end

	local majorPowers = {
		{ name = "Solar Federation", path = SOL_SYS_PATH, radius = solRadius, color = { 0.40, 0.40, 1.00 } },
	}

	-- 1. Spawn remaining Major Powers well-spaced in the horizontal galactic disc, centered on habitable worlds
	local majorsNeeded = math.max(0, majorCount - 1)
	local maxMajorDist = math.min(620.0, 210.0 + majorCount * 38.0)
	local minMajorDist = 115.0
	local maxMajorSector = math.max(14, math.ceil(maxMajorDist / 8.0))
	local spacing = math.max(120.0, math.min(200.0, 220.0 - majorCount * 6.0))
	local minMajorSpacingSq = spacing * spacing
	local attempts = 0
	while #majorPowers < (1 + majorsNeeded) and attempts < math.max(260, majorsNeeded * 70) do
		attempts = attempts + 1
		local sx = rand:Integer(-maxMajorSector, maxMajorSector)
		local sy = rand:Integer(-maxMajorSector, maxMajorSector)
		local sz = rand:Integer(-6, 6)
		local distLy = math.sqrt(sx * sx + sy * sy + sz * sz) * 8.0
		if distLy >= minMajorDist and distLy <= maxMajorDist then
			local pickPath = nil
			if galaxy.FindHabitableCapital then
				local okH, hab = pcall(function() return galaxy:FindHabitableCapital(sx, sy, sz, 1) end)
				if okH and hab and hab.path and (hab.score or 0) >= 100 then
					pickPath = hab.path
				end
			end
			if not pickPath then
				local entries = tryGetSectorPaths(galaxy, sx, sy, sz)
				if entries then
					local pick = entries[rand:Integer(1, #entries)]
					pickPath = pick and pick.path
				end
			end
			if pickPath then
				local tooClose = false
				for _, mp in ipairs(majorPowers) do
					if distanceSqLy(pickPath, mp.path) < minMajorSpacingSq then
						tooClose = true
						break
					end
				end
				if not tooClose then
					local rad = (territoryMode == "CONSOLIDATED")
						and rand:Number(115.0, 155.0)
						or rand:Number(100.0, 135.0)
					local r, g, b = hsvToRgb(rand:Number(0.02, 0.98), 0.74, 0.94)
					local createdMajor = createProceduralFaction(api, rand, existingNames, existingHomeworlds, pickPath, rad, true, "", { r, g, b })
					if createdMajor then
						table.insert(majorPowers, createdMajor)
						changed = true
					end
				end
			end
		end
	end

	-- 2. Spawn Minor Factions nested inside / along parent Major Power borders (expanding Majors if needed for Earth-likes)
	local minorHomeworlds = {}
	local minorSpawned = 0
	for i = 1, minorCount do
		local parent = majorPowers[((i - 1) % #majorPowers) + 1]
		local createdMinor, didChange = spawnNestedMinorInsideMajor(
			api, galaxy, rand, parent, existingNames, existingHomeworlds, minorHomeworlds, majorPowers
		)
		if didChange then changed = true end
		if createdMinor then
			minorSpawned = minorSpawned + 1
		end
	end

	-- 3. Spawn Independent Factions strictly outside all Major Power spheres in the galactic disc
	local indepSpawned = 0
	attempts = 0
	local maxIndepDist = maxMajorDist + 160.0
	local maxIndepSector = math.max(14, math.ceil(maxIndepDist / 8.0))
	while indepSpawned < indepCount and attempts < math.max(200, indepCount * 50) do
		attempts = attempts + 1
		local sx = rand:Integer(-maxIndepSector, maxIndepSector)
		local sy = rand:Integer(-maxIndepSector, maxIndepSector)
		local sz = rand:Integer(-6, 6)
		local distLy = math.sqrt(sx * sx + sy * sy + sz * sz) * 8.0
		if distLy >= 50.0 and distLy <= maxIndepDist then
			local pickPath = nil
			if galaxy.FindHabitableCapital then
				local okH, hab = pcall(function() return galaxy:FindHabitableCapital(sx, sy, sz, 1) end)
				if okH and hab and hab.path and (hab.score or 0) >= 100 then
					pickPath = hab.path
				end
			end
			if not pickPath then
				local entries = tryGetSectorPaths(galaxy, sx, sy, sz)
				if entries then
					local pick = entries[rand:Integer(1, #entries)]
					pickPath = pick and pick.path
				end
			end
			if pickPath then
				local validSpot = true
				for _, mp in ipairs(majorPowers) do
					local clearance = mp.radius + 24.0
					if distanceSqLy(pickPath, mp.path) < (clearance * clearance) then
						validSpot = false
						break
					end
				end
				if validSpot then
					for _, hw in ipairs(existingHomeworlds) do
						if distanceSqLy(pickPath, hw) < (18.0 * 18.0) then
							validSpot = false
							break
						end
					end
				end
				if validSpot then
					local indepRad = rand:Number(12.0, 22.0)
					local r, g, b = hsvToRgb(rand:Number(0.02, 0.98), 0.65, 0.88)
					local createdIndep = createProceduralFaction(api, rand, existingNames, existingHomeworlds, pickPath, indepRad, false, "", { r, g, b })
					if createdIndep then
						indepSpawned = indepSpawned + 1
						changed = true
					end
				end
			end
		end
	end

	return changed
end

local function selectMajorPowersFromList(allFacs, majorTarget)
	local priorityScore = function(f)
		if f.name == "Solar Federation" then return 100000
		elseif f.name == "Commonwealth of Independent Worlds" then return 90000
		elseif f.name == "Haber Corporation" then return 80000
		end
		return f.radius or 0
	end

	local sorted = {}
	for _, f in ipairs(allFacs) do
		if f and f.name and f.hasHomeworld and f.homeworld then
			table.insert(sorted, f)
		end
	end
	table.sort(sorted, function(a, b)
		local pa, pb = priorityScore(a), priorityScore(b)
		if pa ~= pb then return pa > pb end
		return a.name < b.name
	end)

	local majors = {}
	local majorSet = {}
	local function addMajorsWithSpacing(minSpacingSq)
		for _, f in ipairs(sorted) do
			if #majors >= majorTarget then break end
			if not majorSet[f.name] then
				local wellSpaced = true
				if f.name ~= "Solar Federation" and f.name ~= "Commonwealth of Independent Worlds" and f.name ~= "Haber Corporation" then
					for _, m in ipairs(majors) do
						if distanceSqLy(f.homeworld, m.homeworld) < minSpacingSq then
							wellSpaced = false
							break
						end
					end
				end
				if wellSpaced then
					table.insert(majors, f)
					majorSet[f.name] = true
				end
			end
		end
	end

	addMajorsWithSpacing(135.0 * 135.0)
	if #majors < majorTarget then
		addMajorsWithSpacing(85.0 * 85.0)
	end
	if #majors < majorTarget then
		addMajorsWithSpacing(0.0)
	end
	return majors, majorSet, sorted
end

local function classifyExistingFactionsIntoTiers(api, galaxy, rand, targetCount, territoryMode, existingHomeworlds, existingNames, chosenAllegianceName, startSystemPath)
	if not api.getFactions or not api.setFactionHierarchy then return false end
	local okF, allFacs = pcall(api.getFactions)
	if not okF or type(allFacs) ~= "table" or #allFacs == 0 then return false end

	local changed = false
	local majorTarget, minorTarget, indepTarget = UniverseOptions.ComputeTierSplit(math.min(targetCount, math.max(targetCount, #allFacs)))
	local majors, majorSet, sorted = selectMajorPowersFromList(allFacs, majorTarget)

	-- Ensure Major Powers are large enough to host nested Minor Factions visibly inside their spheres
	local majorEffRadii = {}
	local majorEntries = {}
	local minorsPerMajor = {}
	local minorHomeworlds = {}

	for _, m in ipairs(majors) do
		local origRad = m.radius or 60.0
		local minTargetRad = (territoryMode == "CONSOLIDATED") and 130.0 or 115.0
		local effRad = origRad
		if m.name == "Commonwealth of Independent Worlds" then
			effRad = math.max(origRad, 110.0)
		elseif origRad < minTargetRad then
			effRad = math.min(150.0, math.max(minTargetRad, origRad * 1.45))
		end
		if effRad > origRad + 0.1 and api.adjustFactionRadius then
			pcall(api.adjustFactionRadius, m.name, effRad - origRad)
			changed = true
		end
		majorEffRadii[m.name] = effRad
		minorsPerMajor[m.name] = 0
		local col = m.colour
		local colRgb = col and { (col.r or 120) / 255.0, (col.g or 160) / 255.0, (col.b or 230) / 255.0 } or { 0.45, 0.65, 0.92 }
		table.insert(majorEntries, {
			name = m.name,
			path = m.homeworld,
			radius = effRad,
			color = colRgb,
		})
	end

	local indepFactions = {}
	for _, f in ipairs(sorted) do
		if majorSet[f.name] then
			pcall(api.setFactionHierarchy, f.name, true, "")
		else
			local bestParent = ""
			local bestParentEffRad = 0.0
			local bestDistSq = math.huge
			for _, m in ipairs(majors) do
				local mEffRad = majorEffRadii[m.name] or (m.radius or 0)
				local mRad = mEffRad * 1.12
				local dSq = distanceSqLy(f.homeworld, m.homeworld)
				if dSq <= (mRad * mRad) and dSq < bestDistSq then
					bestDistSq = dSq
					bestParent = m.name
					bestParentEffRad = mEffRad
				end
			end
			pcall(api.setFactionHierarchy, f.name, false, bestParent)

			local curRad = f.radius or 60.0
			local targetRad
			if bestParent ~= "" then
				minorsPerMajor[bestParent] = (minorsPerMajor[bestParent] or 0) + 1
				table.insert(minorHomeworlds, f.homeworld)
				targetRad = math.max(15.0, math.min(26.0, math.min(bestParentEffRad * 0.28, curRad * 0.30)))
			else
				table.insert(indepFactions, f)
				targetRad = math.max(14.0, math.min(24.0, curRad * 0.30))
			end
			local delta = targetRad - curRad
			if api.adjustFactionRadius and math.abs(delta) > 0.1 then
				pcall(api.adjustFactionRadius, f.name, delta)
				changed = true
			end
		end
	end

	-- Backfill nested Minor Factions into any Major Power that has too few (auto-expanding Major if needed for Earth-likes)
	if #majorEntries > 0 and minorTarget > 0 and api.createDynamicFaction and galaxy then
		local minPerMajor = math.max(2, math.floor(minorTarget / #majorEntries))
		local prunableIndeps = {}
		for _, ind in ipairs(indepFactions) do
			if not PROTECTED_FACTIONS[ind.name] and ind.name ~= chosenAllegianceName then
				table.insert(prunableIndeps, ind)
			end
		end

		local totalActive = #sorted
		for _, mp in ipairs(majorEntries) do
			local curMinors = minorsPerMajor[mp.name] or 0
			local attempts = 0
			while curMinors < minPerMajor and attempts < 6 do
				attempts = attempts + 1
				-- If at/above targetCount, retire a surplus outside Independent first to keep total count balanced
				local createdMinor, didChange = spawnNestedMinorInsideMajor(
					api, galaxy, rand, mp, existingNames, existingHomeworlds, minorHomeworlds, majorEntries
				)
				if didChange then changed = true end
				if createdMinor then
					curMinors = curMinors + 1
					minorsPerMajor[mp.name] = curMinors
					totalActive = totalActive + 1
					if totalActive > targetCount and #prunableIndeps > 0 and api.eliminateFaction then
						local drop = table.remove(prunableIndeps)
						if drop and drop.name then
							pcall(api.eliminateFaction, drop.name)
							totalActive = totalActive - 1
						end
					end
				end
			end
		end
	end

	return changed
end

function UniverseOptions.ApplyStartingGalaxySetup(chosenAllegianceName, startSystemPath, galaxy, targetObj)
	local api = makeTargetApi(targetObj)
	if not api.getFactions then return end

	if api.reset then
		pcall(api.reset)
	end

	local opts = currentOptions or UniverseOptions.DEFAULTS
	local seedVal = (opts.galaxySeed and opts.galaxySeed > 0) and opts.galaxySeed or 32001337
	local rand = Rand.New(seedVal)
	local changedBorders = false
	distantEnclaveInfo = nil

	local okF, rawFactions = pcall(api.getFactions)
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
			if isProtected then
				protectedCount = protectedCount + 1
				table.insert(surviving, f)
			else
				table.insert(prunable, f)
			end
		end
	end

	local targetCount = opts.startingFactionCount
	if not targetCount then
		targetCount = math.max(1, math.floor(totalCount * ((opts.startingFactionPct or 100) / 100.0) + 0.5))
	end
	targetCount = math.max(1, targetCount)

	if opts.randomizeFactions then
		-- Preserve SolFed, eliminate other base factions, then populate Major Powers, nested Minors, and Independent states
		local keptHomeworlds = {}
		local keptNames = {}
		for _, f in ipairs(surviving) do
			keptNames[f.name] = true
			if f.hasHomeworld and f.homeworld then
				table.insert(keptHomeworlds, f.homeworld)
			end
		end
		if api.eliminateFaction then
			for _, fac in ipairs(prunable) do
				if fac and fac.name then
					local okElim = pcall(api.eliminateFaction, fac.name)
					if okElim then
						changedBorders = true
					end
				end
			end
		end

		if placeTwoTierRandomizedFactions(api, galaxy, rand, targetCount, opts.territoryMode, keptHomeworlds, keptNames, surviving) then
			changedBorders = true
		end
	else
		-- 1. Tier-aware pruning when targetCount < totalCount: preserve Major Powers & nested Minors first, trim excess Independents
		if targetCount < totalCount and api.eliminateFaction and #prunable > 0 then
			local clampedTarget = math.max(protectedCount, targetCount)
			local toRemove = math.max(0, totalCount - clampedTarget)
			toRemove = math.min(toRemove, #prunable)

			local majorGoal, minorGoal = UniverseOptions.ComputeTierSplit(clampedTarget)
			local preMajors, preMajorSet = selectMajorPowersFromList(rawFactions, majorGoal)

			local insideMinors = {}
			local outsideIndeps = {}
			for _, fac in ipairs(prunable) do
				if fac and fac.name and not preMajorSet[fac.name] and fac.name ~= chosenAllegianceName then
					local insideAny = false
					if fac.hasHomeworld and fac.homeworld then
						for _, m in ipairs(preMajors) do
							local mRad = math.max(115.0, m.radius or 60.0) * 1.12
							if distanceSqLy(fac.homeworld, m.homeworld) <= (mRad * mRad) then
								insideAny = true
								break
							end
						end
					end
					if insideAny then
						table.insert(insideMinors, fac)
					else
						table.insert(outsideIndeps, fac)
					end
				end
			end

			local function shuffleList(t)
				for i = #t, 2, -1 do
					local j = rand:Integer(1, i)
					t[i], t[j] = t[j], t[i]
				end
			end
			shuffleList(outsideIndeps)
			shuffleList(insideMinors)

			-- Build elimination order: outside Independents first, then excess Minors if still needed
			local elimOrder = {}
			for _, fac in ipairs(outsideIndeps) do
				table.insert(elimOrder, fac)
			end
			for _, fac in ipairs(insideMinors) do
				table.insert(elimOrder, fac)
			end

			local eliminatedSet = {}
			for i = 1, math.min(toRemove, #elimOrder) do
				local fac = elimOrder[i]
				if fac and fac.name then
					local okElim = pcall(api.eliminateFaction, fac.name)
					if okElim then
						eliminatedSet[fac.name] = true
						changedBorders = true
					end
				end
			end

			for _, fac in ipairs(prunable) do
				if fac and not eliminatedSet[fac.name] then
					table.insert(surviving, fac)
				end
			end

			-- Consolidated territory mode: expand surviving factions to absorb vacated space
			if toRemove > 0 and opts.territoryMode == "CONSOLIDATED" and api.adjustFactionRadius then
				local boostLy = math.min(18.0, (1.0 - clampedTarget / math.max(1, totalCount)) * 18.0)
				if boostLy > 0.1 then
					for _, f in ipairs(surviving) do
						if f.name ~= "Independent" and f.hasHomeworld then
							local mult = CORE_POWERS[f.name] and 0.45 or 1.0
							pcall(api.adjustFactionRadius, f.name, boostLy * mult)
						end
					end
					if startSystemPath and chosenAllegianceName and chosenAllegianceName ~= "" and api.setSystemFaction then
						local sysPath = startSystemPath:SystemOnly()
						local okSys, sysObj = pcall(function()
							return galaxy and galaxy:GetStarSystem(sysPath) or sysPath:GetStarSystem()
						end)
						if okSys and sysObj and sysObj.faction and sysObj.faction.name ~= chosenAllegianceName then
							pcall(api.setSystemFaction, sysPath, chosenAllegianceName)
						end
					end
				end
			end
		end

		-- 2. Spawn additional minor frontier factions when targetCount > totalCount
		if targetCount > totalCount then
			local extraTarget = math.min(35, targetCount - totalCount)
			local _, spawnedChanged = spawnProceduralFactions(api, galaxy, rand, extraTarget, existingHomeworlds, existingNames, 45.0, 115.0, 2.0)
			if spawnedChanged then changedBorders = true end
		end

		if classifyExistingFactionsIntoTiers(api, galaxy, rand, targetCount, opts.territoryMode, existingHomeworlds, existingNames, chosenAllegianceName, startSystemPath) then
			changedBorders = true
		end
	end

	-- 3. Distant Frontier Enclave (Colonia-style deep-space colony far west of Sol)
	if opts.distantEnclave and api.createDynamicFaction and galaxy then
		local enclaveSeed = Rand.New(seedVal + 7717)
		local enclaveName = ENCLAVE_NAMES[enclaveSeed:Integer(1, #ENCLAVE_NAMES)]
		if existingNames[enclaveName] then
			enclaveName = enclaveName .. " II"
		end

		local placed = false
		for _ = 1, 120 do
			local sx = enclaveSeed:Integer(-2980, -2890)
			local sy = enclaveSeed:Integer(-2570, -2480)
			local sz = enclaveSeed:Integer(-3, 2)
			local systems = tryGetSectorSystems(galaxy, sx, sy, sz)
			if systems then
				local pick = systems[enclaveSeed:Integer(1, #systems)]
				if pick and pick.path then
					local sp = pick.path:SystemOnly()
					local okCreate, fac = pcall(api.createDynamicFaction, {
						name = enclaveName,
						homeworld = sp,
						colour = { 0.18, 0.85, 0.92 },
						radius = 6.0,
						govType = "CISLIBDEM",
						militaryName = enclaveName .. " Frontier Wing",
						policeName = enclaveName .. " Marshal Service",
					})
					if okCreate and fac then
						if api.adjustFactionRadius then
							pcall(api.adjustFactionRadius, enclaveName, 16.0) -- 6.0 + 16.0 = 22.0 ly enclave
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

	if changedBorders and api.clearStarSystemCache then
		pcall(api.clearStarSystemCache)
	end

	if changedBorders and api.refreshBorders then
		pcall(api.refreshBorders)
	end
end

local function makeStationResult(sys, sbody)
	local sysPath = sys.path:SystemOnly()
	return {
		location = sbody.path,
		stationName = sbody.name,
		systemName = sys.name,
		distLy = math.sqrt(distanceSqLy(sysPath, SOL_SYS_PATH)),
		govType = sys.govtype or "CISLIBDEM",
	}
end

function UniverseOptions.ResolveStartingStationForFaction(galaxy, faction, classicMetaByFaction)
	if not galaxy or not faction or not faction.name then return nil end

	local classic = classicMetaByFaction and classicMetaByFaction[faction.name]
	if classic and classic.location then
		local okSys, sys = pcall(function() return galaxy:GetStarSystem(classic.location:SystemOnly()) end)
		if okSys and sys and sys.faction and sys.faction.name == faction.name then
			local okBody, sbody = pcall(function() return sys:GetBodyByPath(classic.location) end)
			if okBody and sbody and sbody.superType == "STARPORT" then
				return makeStationResult(sys, sbody)
			end
		end
	end

	-- Special handling for Independent (no homeworld)
	if not faction.hasHomeworld or not faction.homeworld then
		local barnardPath = SystemPath.New(-1, 0, 0, 0, 16)
		local okB, bSys = pcall(function() return galaxy:GetStarSystem(barnardPath:SystemOnly()) end)
		if okB and bSys and bSys.faction and bSys.faction.name == faction.name then
			local okSb, bPort = pcall(function() return bSys:GetBodyByPath(barnardPath) end)
			if okSb and bPort and bPort.superType == "STARPORT" then
				return makeStationResult(bSys, bPort)
			end
		end

		local bestSys, bestPort, bestScore = nil, nil, -1
		for r = 0, 3 do
			for dx = -r, r do
				for dy = -r, r do
					for dz = -math.min(2, r), math.min(2, r) do
						if math.max(math.abs(dx), math.abs(dy), math.abs(dz)) == r then
							local systems = tryGetSectorSystems(galaxy, dx, dy, dz)
							if systems then
								for _, sys in ipairs(systems) do
									if sys and sys.faction and sys.faction.name == faction.name then
										local port = findStarportInSystem(sys)
										if port then
											local score = (port.type == "STARPORT_ORBITAL" and 1000 or 0) + (sys.population or 0)
											if score > bestScore then
												bestScore = score
												bestSys = sys
												bestPort = port
											end
										end
									end
								end
							end
						end
					end
				end
			end
			if bestPort then break end
		end
		if bestSys and bestPort then
			return makeStationResult(bestSys, bestPort)
		end
		return nil
	end

	-- Check faction homeworld first
	local hwPath = faction.homeworld:SystemOnly()
	local okHw, hwSys = pcall(function() return galaxy:GetStarSystem(hwPath) end)
	if okHw and hwSys then
		local port = findStarportInSystem(hwSys)
		if port then
			return makeStationResult(hwSys, port)
		end
	end

	-- Search nearby sectors (radius 1..2) for a system owned by this faction with a starport
	local bestSys, bestPort, bestScore = nil, nil, -1
	for r = 0, 2 do
		for dx = -r, r do
			for dy = -r, r do
				for dz = -math.min(1, r), math.min(1, r) do
					if math.max(math.abs(dx), math.abs(dy), math.abs(dz)) == r then
						local systems = tryGetSectorSystems(galaxy, hwPath.sectorX + dx, hwPath.sectorY + dy, hwPath.sectorZ + dz)
						if systems then
							for _, sys in ipairs(systems) do
								if sys and sys.faction and sys.faction.name == faction.name then
									local port = findStarportInSystem(sys)
									if port then
										local score = (port.type == "STARPORT_ORBITAL" and 1000 or 0) + (sys.population or 0)
										if score > bestScore then
											bestScore = score
											bestSys = sys
											bestPort = port
										end
									end
								end
							end
						end
					end
				end
			end
		end
		if bestPort then break end
	end

	if bestSys and bestPort then
		return makeStationResult(bestSys, bestPort)
	end
	return nil
end

local function buildGovRegionalLoadout(govType)
	if govType == "CORPORATE" or govType == "PLUTOCRATIC" then
		return "REGIONAL OUTFITTING (Corporate/Industrial): Improved Thrusters for industrial acceleration, 2MW heavy Pulse Cannons, dual Miner shielding, and Subsystem Targeting.",
			{
				trader    = { weapon_s2_1 = "laser.pulsecannon_2mw", thruster = "thruster.improved_s2" },
				miner     = { shield_s1_2 = "shield.basic_s1", thruster = "thruster.improved_s1" },
				explorer  = { weapon_s2_1 = "laser.pulsecannon_2mw", utility_s2_1 = "misc.target_scanner" },
				mercenary = { computer_2 = "misc.subsystem_targeting_computer", thruster = "thruster.improved_s2" },
			}
	elseif govType == "MILDICT1" or govType == "MILDICT2" or govType == "EARTHMILDICT" or govType == "EMPIREMILDICT" or govType == "EMPIRERULE" then
		return "REGIONAL OUTFITTING (Stratocracy/Imperial): Subsystem Targeting Computers, ECM suites, Target Scanners, Wake Tracer telemetry, and Dual-Pulse batteries.",
			{
				trader    = { weapon_s2_1 = "laser.pulsecannon_dual_1mw", utility_s1_3 = "misc.target_scanner", utility_s1_4 = "misc.ecm_basic" },
				miner     = { utility_s1_1 = "misc.target_scanner", utility_s1_2 = "misc.ecm_basic" },
				explorer  = { weapon_s2_1 = "laser.beamlaser_1mw", computer_3 = "misc.subsystem_targeting_computer", utility_s2_1 = "misc.target_scanner" },
				mercenary = { computer_2 = "misc.subsystem_targeting_computer", utility_s1_1 = "misc.wake_tracer", laser_front_s2 = "laser.pulsecannon_dual_1mw" },
			}
	elseif govType == "DISORDER" then
		return "REGIONAL OUTFITTING (Frontier Syndicate): Concealed Smuggler Cargo Racks, Scan Detectors, FSD Interdictor, Wake Tracer, and dual-pulse weaponry.",
			{
				trader    = { cabin_s1_1 = "misc.cabin_smuggler_hold_s1", utility_s1_3 = "misc.scan_detector", weapon_s2_1 = "laser.pulsecannon_dual_1mw" },
				miner     = { cabin_s1_1 = "misc.cabin_smuggler_hold_s1", utility_s1_1 = "misc.scan_detector", computer_2 = "misc.fsd_interdictor_1" },
				explorer  = { weapon_s2_1 = "laser.beamlaser_1mw", utility_s2_1 = "misc.scan_detector", cabin_s1_2 = "misc.cabin_smuggler_hold_s1" },
				mercenary = { laser_front_s2 = "laser.pulsecannon_dual_1mw", utility_s1_1 = "misc.wake_tracer" },
			}
	elseif govType == "COMMUNIST" or govType == "CISSOCDEM" then
		return "REGIONAL OUTFITTING (Collective/Confederal): Auxiliary Cargo Racks on Traders/Miners, dual Miner shielding, Autopilot Mk 2, and ECM protection.",
			{
				trader    = { cabin_s1_2 = "misc.cabin_hold_s1", computer = "misc.autopilot_mk2", utility_s1_3 = "misc.target_scanner" },
				miner     = { shield_s1_2 = "shield.basic_s1", cabin_s1_2 = "misc.cabin_hold_s1", computer_1 = "misc.autopilot_mk2" },
				explorer  = { weapon_s2_1 = "laser.pulsecannon_dual_1mw", computer_3 = "misc.trade_computer" },
				mercenary = { computer_1 = "misc.autopilot_mk2", utility_s1_1 = "misc.ecm_basic" },
			}
	elseif govType == "CISLIBDEM" or govType == "LIBDEM" or govType == "SOCDEM" or govType == "EARTHDEMOC" or govType == "EARTHCOLONIAL" then
		return "REGIONAL OUTFITTING (Democratic/Core): Precision Beam Lasers, Autopilot Mk 2 avionics, Target Scanners, and Planetary/Orbital Survey optics.",
			{
				trader    = { weapon_s2_1 = "laser.beamlaser_1mw", utility_s1_3 = "misc.target_scanner", computer = "misc.autopilot_mk2" },
				miner     = { computer_1 = "misc.autopilot_mk2", utility_s1_1 = "misc.planetscanner" },
				explorer  = { weapon_s2_1 = "laser.beamlaser_1mw", utility_s2_1 = "misc.target_scanner", computer_3 = "misc.trade_computer" },
				mercenary = { computer_1 = "misc.autopilot_mk2", laser_front_s2 = "laser.beamlaser_dual_1mw" },
			}
	end
	return "REGIONAL OUTFITTING (Frontier): Sublight Sensor Arrays, Scan Detectors, defensive ECM, and Hypercloud Analyzer for frontier operations.",
		{
			trader    = { utility_s1_3 = "misc.ecm_basic", utility_s1_4 = "misc.scan_detector" },
			miner     = { utility_s1_1 = "misc.scan_detector", sensor = "sensor.sublight_array_1" },
			explorer  = { utility_s2_1 = "misc.hypercloud_analyzer", sensor = "sensor.sublight_array_1" },
			mercenary = { utility_s1_1 = "misc.wake_tracer", sensor = "sensor.sublight_array_1" },
		}
end

function UniverseOptions.BuildAvailableAllegiances(galaxy, classicMetaByFaction)
	if not galaxy or not galaxy.GetFactions then return {} end

	local factions = galaxy:GetFactions() or {}
	local entries = {}
	local seen = {}

	for _, f in ipairs(factions) do
		if f and f.name and not seen[f.name] then
			seen[f.name] = true
			local st = UniverseOptions.ResolveStartingStationForFaction(galaxy, f, classicMetaByFaction)
			if st then
				local classic = classicMetaByFaction and classicMetaByFaction[f.name]
				local distRounded = math.floor(st.distLy + 0.5)
				if classic then
					local sameLoc = classic.location and classic.location:IsSameSystem(st.location) and classic.location.bodyIndex == st.location.bodyIndex
					local entry = {
						id               = classic.id,
						name             = sameLoc and classic.name or string.format("%s (%s — %s | ~%d ly)", f.name, st.systemName, st.stationName, distRounded),
						faction          = f.name,
						isMajor          = (f.isMajor == true),
						parentFaction    = f.parentFaction,
						location         = st.location,
						desc             = sameLoc and classic.desc or string.format("STARTING FACTION: %s (%s — %s | ~%d ly from Sol)\n%s", f.name, st.systemName, st.stationName, distRounded, f.description or classic.desc),
						loadoutSummary   = classic.loadoutSummary,
						logPrefix        = sameLoc and classic.logPrefix or string.format("Commissioned at %s (%s) under %s charter.", st.stationName, st.systemName, f.name),
						trimColor        = classic.trimColor,
						loadoutOverrides = classic.loadoutOverrides,
						distLy           = st.distLy,
					}
					table.insert(entries, entry)
				else
					local slug = string.lower(string.gsub(f.name, "[^%w]+", "_"))
					local loadoutSummary, overrides = buildGovRegionalLoadout(st.govType)
					local isMaj = (f.isMajor == true)
					local parentFac = f.parentFaction
					local tierLine = isMaj and "Major Power"
						or (parentFac and ("Minor Faction (aligned with " .. parentFac .. ")") or "Independent Frontier State")
					local descText = (f.description and f.description ~= "") and f.description
						or (f.descriptionShort and f.descriptionShort ~= "" and f.descriptionShort)
						or "An autonomous regional star nation operating from its frontier capital."
					local r = (f.colour and f.colour.r) or 180
					local g = (f.colour and f.colour.g) or 190
					local b = (f.colour and f.colour.b) or 210
					table.insert(entries, {
						id               = slug,
						name             = string.format("%s (%s — %s | ~%d ly)", f.name, st.systemName, st.stationName, distRounded),
						faction          = f.name,
						isMajor          = isMaj,
						parentFaction    = parentFac,
						location         = st.location,
						desc             = string.format("STARTING FACTION: %s [%s] (%s — %s | ~%d ly from Sol)\n%s", f.name, tierLine, st.systemName, st.stationName, distRounded, descText),
						loadoutSummary   = loadoutSummary,
						logPrefix        = string.format("Commissioned at %s (%s) under %s charter.", st.stationName, st.systemName, f.name),
						trimColor        = Color(r, g, b),
						loadoutOverrides = overrides,
						distLy           = st.distLy,
					})
				end
			end
		end
	end

	table.sort(entries, function(a, b)
		if a.faction == "Solar Federation" and b.faction ~= "Solar Federation" then return true end
		if b.faction == "Solar Federation" and a.faction ~= "Solar Federation" then return false end
		if math.abs((a.distLy or 0) - (b.distLy or 0)) > 0.05 then
			return (a.distLy or 0) < (b.distLy or 0)
		end
		return a.faction < b.faction
	end)

	-- Always offer an Independent frontier start when an Independent starport exists
	local indStation = UniverseOptions.ResolveStartingStationForFaction(galaxy, { name = "Independent", hasHomeworld = false }, classicMetaByFaction)
	if indStation then
		local classicInd = classicMetaByFaction and classicMetaByFaction["Independent"]
		local distRounded = math.floor(indStation.distLy + 0.5)
		local sameLoc = classicInd and classicInd.location and classicInd.location:IsSameSystem(indStation.location) and classicInd.location.bodyIndex == indStation.location.bodyIndex
		local loadoutSummary, overrides = buildGovRegionalLoadout("NONE")
		local indEntry = {
			id               = "independent",
			name             = (classicInd and sameLoc) and classicInd.name or string.format("Independent Frontier (%s — %s | ~%d ly)", indStation.systemName, indStation.stationName, distRounded),
			faction          = "Independent",
			isMajor          = false,
			parentFaction    = nil,
			location         = indStation.location,
			desc             = (classicInd and sameLoc) and classicInd.desc or string.format("STARTING FACTION: Independent Frontier (%s — %s | ~%d ly from Sol)\nAn autonomous frontier starport outside superpower jurisdiction. Suited for freelance couriers, prospectors, and independent operators.", indStation.systemName, indStation.stationName, distRounded),
			loadoutSummary   = (classicInd and classicInd.loadoutSummary) or loadoutSummary,
			logPrefix        = (classicInd and sameLoc) and classicInd.logPrefix or string.format("Departing %s (%s) as an independent commander.", indStation.stationName, indStation.systemName),
			trimColor        = (classicInd and classicInd.trimColor) or Color('D4AC0D'),
			loadoutOverrides = (classicInd and classicInd.loadoutOverrides) or overrides,
			distLy           = indStation.distLy,
		}
		-- Place Independent right after Solar Federation for convenient access
		local insertPos = (#entries > 0 and entries[1].faction == "Solar Federation") and 2 or 1
		table.insert(entries, insertPos, indEntry)
	end

	return entries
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
