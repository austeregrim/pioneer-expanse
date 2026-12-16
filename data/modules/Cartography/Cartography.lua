-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game = require 'Game'
local Space = require 'Space'
local Event = require 'Event'
local Timer = require 'Timer'
local Comms = require 'Comms'
local Serializer = require 'Serializer'
local PlayerState = require 'PlayerState'
local Lang = require 'Lang'

local l = Lang.GetResource("module-system")

---@class Cartography
local Cartography = {}

Cartography.MIN_SALE_DISTANCE_LY = 10.0

local DISCOVERY_CHARGE_TIME = 3.0

-- Persistent state (saved with game)
local state = {
	originallyUnexplored = {}, -- [systemKey] = true
	unsoldSystems = {},        -- [systemKey] = SystemRecord
	soldKeys = {},             -- [systemKey] = { discovery = bool, bodies = { [bodyKey] = { orbital = bool, surface = bool } } }
	stats = {
		systemsDiscovered = 0,
		orbitalScans = 0,
		surfaceScans = 0,
		totalEarned = 0,
	},
}

-- Transient scan charge state
local activeDiscovery = nil -- { systemKey, startTime, duration }

function Cartography.GetSystemKey(path)
	if not path then return nil end
	return string.format("%d,%d,%d,%d", path.sectorX, path.sectorY, path.sectorZ, path.systemIndex)
end

function Cartography.GetBodyKey(path)
	if not path then return nil end
	return string.format("%d,%d,%d,%d,%d", path.sectorX, path.sectorY, path.sectorZ, path.systemIndex, path.bodyIndex or 0)
end

function Cartography.HasDiscoveryScanner(ship)
	ship = ship or Game.player
	if not ship then return false end
	local equipSet = ship:GetComponent("EquipSet")
	if not equipSet then return false end
	local scanners = equipSet:GetInstalledOfType("sensor.discovery_scanner")
	if not scanners then return false end
	for _, s in ipairs(scanners) do
		if not s.powerOffline then
			return true
		end
	end
	return false
end

function Cartography.IsSystemOriginallyUnexplored(system)
	system = system or Game.system
	if not system then return false end
	local key = Cartography.GetSystemKey(system.path)
	if state.originallyUnexplored[key] then
		return true
	end
	return not system.explored
end

local function ensureSystemRecord(system)
	local key = Cartography.GetSystemKey(system.path)
	local rec = state.unsoldSystems[key]
	if not rec then
		local bodies = Space.GetBodies()
		local scannableCount = 0
		for _, b in ipairs(bodies) do
			local sb = b:GetSystemBody()
			if sb and sb.superType ~= "STARPORT" then
				scannableCount = scannableCount + 1
			end
		end
		rec = {
			key = key,
			systemPath = system.path,
			name = system.name,
			scannableCount = scannableCount,
			discovered = false,
			originallyUnexplored = Cartography.IsSystemOriginallyUnexplored(system),
			bodies = {},
		}
		state.unsoldSystems[key] = rec
	end
	return rec, key
end

local function getSoldRecord(key)
	local s = state.soldKeys[key]
	if not s then
		s = { discovery = false, bodies = {} }
		state.soldKeys[key] = s
	end
	return s
end

-- Base value by SystemBody properties (tiered: Earth-like/Life > Water/Terrestrial > Gas Giant > Rocky/Ice/Asteroid)
function Cartography.GetBodyBaseValue(sbody)
	if not sbody then return 500 end
	local t = sbody.type
	if t == "PLANET_TERRESTRIAL" then
		local life = sbody.life or 0
		local atmos = sbody.volatileGas or 0
		local water = sbody.volatileLiquid or 0
		if life > 0.1 then
			return 4500
		elseif water > 0.1 and atmos > 0.1 then
			return 2800
		elseif atmos > 0.05 then
			return 1800
		else
			return 950
		end
	elseif t == "PLANET_GAS_GIANT" then
		return 1100
	elseif t == "PLANET_ASTEROID" then
		return 400
	elseif sbody.superType == "STAR" then
		return 600
	end
	return 750
end

function Cartography.IsDiscoveryScanActive()
	return activeDiscovery ~= nil
end

function Cartography.GetDiscoveryScanProgress()
	if not activeDiscovery then return 0 end
	local elapsed = Game.time - activeDiscovery.startTime
	return math.min(1.0, math.max(0.0, elapsed / activeDiscovery.duration))
end

function Cartography.CanStartDiscoveryScan()
	if not Game.system or Game.InHyperspace() then return false, "HYPERSPACE" end
	if not Cartography.HasDiscoveryScanner(Game.player) then return false, "NO_SCANNER" end
	if Game.system.explored then return false, "ALREADY_EXPLORED" end
	if activeDiscovery then return false, "SCANNING" end
	return true
end

function Cartography.StartDiscoveryScan()
	local ok, reason = Cartography.CanStartDiscoveryScan()
	if not ok then return false, reason end

	local system = Game.system
	local key = Cartography.GetSystemKey(system.path)
	state.originallyUnexplored[key] = true

	activeDiscovery = {
		systemKey = key,
		system = system,
		startTime = Game.time,
		duration = DISCOVERY_CHARGE_TIME,
	}

	Comms.Message(l.GETTING_SENSOR_DATA)

	Timer:CallAt(Game.time + DISCOVERY_CHARGE_TIME, function()
		if not activeDiscovery or activeDiscovery.systemKey ~= key then
			return
		end
		activeDiscovery = nil
		if not Game.system or Cartography.GetSystemKey(Game.system.path) ~= key then
			return
		end

		local majorBodies = #Space.GetBodies("TerrainBody")
		local starports = #Space.GetBodies("SpaceStation")

		system:Explore()

		local sold = getSoldRecord(key)
		if not sold.discovery then
			local rec = ensureSystemRecord(system)
			rec.discovered = true
			state.stats.systemsDiscovered = state.stats.systemsDiscovered + 1
		end

		local bodiesLabel = (majorBodies == 1) and l.BODY or l.BODIES
		Comms.ImportantMessage(l.EXPLORED_SYSTEM:interp({ bodycount = majorBodies, bodies = bodiesLabel }))

		if starports > 0 then
			local basesLabel = (starports == 1) and l.BASE or l.BASES
			Comms.ImportantMessage(l.DISCOVERED_HIDDEN_BASES:interp({ portcount = starports, bases = basesLabel }))
		end

		Event.Queue("onSystemDiscovered", system)
	end)

	return true
end

local KNOWN_SYSTEM_PAYOUT_MULT = 0.20 -- 80% heavily reduced payout if system is already known to Universal Cartographics
local RESCAN_PAYOUT_MULT = 0.10       -- 90% reduced payout for routine update rescan of an already-sold body

function Cartography.RecordBodyScan(body, isOrbital)
	if not body or not Game.system then return false end

	local sbody = (body.GetSystemBody and body:GetSystemBody()) or (body.isa and body:isa("SystemBody") and body) or body
	if not sbody or not sbody.path then return false end

	local sysKey = Cartography.GetSystemKey(Game.system.path)
	local bodyKey = Cartography.GetBodyKey(sbody.path)

	local sold = getSoldRecord(sysKey)
	local soldBody = sold.bodies[bodyKey]
	local isRescan = false
	if soldBody then
		if (isOrbital and soldBody.orbital) or ((not isOrbital) and soldBody.surface) then
			isRescan = true
		end
	end

	local rec = ensureSystemRecord(Game.system)
	local isKnownSystem = not Cartography.IsSystemOriginallyUnexplored(Game.system)

	local bRec = rec.bodies[bodyKey]
	if not bRec then
		bRec = {
			key = bodyKey,
			name = body.label or sbody.name or "Unknown Body",
			baseValue = Cartography.GetBodyBaseValue(sbody),
			bodyType = sbody.type,
			orbital = false,
			surface = false,
			isKnownSystem = isKnownSystem,
			isRescan = isRescan,
		}
		rec.bodies[bodyKey] = bRec
	end

	if isKnownSystem then
		bRec.isKnownSystem = true
	end
	if isRescan then
		bRec.isRescan = true
	end

	if isOrbital and not bRec.orbital then
		bRec.orbital = true
		state.stats.orbitalScans = state.stats.orbitalScans + 1
	elseif (not isOrbital) and not bRec.surface then
		bRec.surface = true
		state.stats.surfaceScans = state.stats.surfaceScans + 1
	end

	if Game.system and Game.system.MarkBodyScanned and sbody and sbody.index then
		Game.system:MarkBodyScanned(sbody.index, isOrbital == true)
	end

	Event.Queue("onCartographyScanRecorded", Game.system, body, isOrbital)
	return true
end

function Cartography.HasUnsoldScan(body, isOrbital)
	if not body or not Game.system then return false end
	local sbody = (body.GetSystemBody and body:GetSystemBody()) or (body.isa and body:isa("SystemBody") and body) or body
	if not sbody or not sbody.path then return false end
	local sysKey = Cartography.GetSystemKey(Game.system.path)
	local bodyKey = Cartography.GetBodyKey(sbody.path)

	local rec = state.unsoldSystems[sysKey]
	if rec and rec.bodies[bodyKey] then
		if isOrbital and rec.bodies[bodyKey].orbital then return true end
		if (not isOrbital) and rec.bodies[bodyKey].surface then return true end
	end
	return false
end

function Cartography.HasSoldScan(body, isOrbital)
	if not body or not Game.system then return false end
	local sbody = (body.GetSystemBody and body:GetSystemBody()) or (body.isa and body:isa("SystemBody") and body) or body
	if not sbody or not sbody.path then return false end
	local sysKey = Cartography.GetSystemKey(Game.system.path)
	local bodyKey = Cartography.GetBodyKey(sbody.path)

	local sold = state.soldKeys[sysKey]
	if sold and sold.bodies[bodyKey] then
		if isOrbital and sold.bodies[bodyKey].orbital then return true end
		if (not isOrbital) and sold.bodies[bodyKey].surface then return true end
	end
	return false
end

function Cartography.HasScannedBody(body, isOrbital)
	return Cartography.HasUnsoldScan(body, isOrbital) or Cartography.HasSoldScan(body, isOrbital)
end

local function computeSystemPayout(rec)
	local isKnownSys = not rec.originallyUnexplored
	local discoveryPay = (not isKnownSys and rec.discovered) and (250 + 120 * (rec.scannableCount or 0)) or 0
	local bodyTotal = 0
	local scannedBodies = 0
	local bodyList = {}

	for _, b in pairs(rec.bodies) do
		local mult = 1.0
		if b.isRescan then
			mult = RESCAN_PAYOUT_MULT
		elseif b.isKnownSystem or isKnownSys then
			mult = KNOWN_SYSTEM_PAYOUT_MULT
		end

		local effectiveBase = math.max(50, math.floor(b.baseValue * mult))
		local orbPay = b.orbital and (effectiveBase * 2) or 0
		local surfPay = b.surface and (effectiveBase * 5) or 0
		local sub = orbPay + surfPay
		if sub > 0 then
			scannedBodies = scannedBodies + 1
			bodyTotal = bodyTotal + sub
			table.insert(bodyList, {
				key = b.key,
				name = b.name,
				bodyType = b.bodyType,
				orbital = b.orbital,
				surface = b.surface,
				orbitalPay = orbPay,
				surfacePay = surfPay,
				totalPay = sub,
				isKnownSystem = b.isKnownSystem or isKnownSys,
				isRescan = b.isRescan,
			})
		end
	end

	table.sort(bodyList, function(a, b) return a.totalPay > b.totalPay end)

	local fullSystemBonus = 0
	local isFullSystem = (not isKnownSys) and (rec.scannableCount or 0) > 0 and scannedBodies >= rec.scannableCount
	if isFullSystem then
		fullSystemBonus = math.floor((discoveryPay + bodyTotal) * 0.25)
	end

	local currentSys = Game.system
	local dist = 0.0
	if currentSys and rec.systemPath then
		dist = currentSys:DistanceTo(rec.systemPath)
	end
	local isEligibleDistance = (dist >= Cartography.MIN_SALE_DISTANCE_LY)

	local poiTotal = 0
	if rec.pois then
		for _, p in pairs(rec.pois) do
			poiTotal = poiTotal + (p.bonus or 0)
		end
	end

	local total = discoveryPay + bodyTotal + fullSystemBonus + poiTotal
	return {
		key = rec.key,
		name = rec.name,
		systemPath = rec.systemPath,
		discovered = rec.discovered and not isKnownSys,
		discoveryPay = discoveryPay,
		scannableCount = rec.scannableCount or 0,
		scannedCount = scannedBodies,
		isFullSystem = isFullSystem,
		fullSystemBonus = fullSystemBonus,
		poiTotal = poiTotal,
		isKnownSystem = isKnownSys,
		bodies = bodyList,
		totalPay = total,
		distance = dist,
		isEligibleDistance = isEligibleDistance,
	}
end

function Cartography.GetUnsoldList()
	local list = {}
	for _, rec in pairs(state.unsoldSystems) do
		local item = computeSystemPayout(rec)
		if item.totalPay > 0 then
			table.insert(list, item)
		end
	end
	table.sort(list, function(a, b) return a.totalPay > b.totalPay end)
	return list
end

function Cartography.GetTotalUnsoldValue()
	local total = 0
	local eligibleTotal = 0
	for _, rec in pairs(state.unsoldSystems) do
		local item = computeSystemPayout(rec)
		total = total + item.totalPay
		if item.isEligibleDistance then
			eligibleTotal = eligibleTotal + item.totalPay
		end
	end
	return total, eligibleTotal
end

function Cartography.SellSystem(sysKey)
	local rec = state.unsoldSystems[sysKey]
	if not rec then return 0, "No data found" end

	local payout = computeSystemPayout(rec)
	if payout.totalPay <= 0 then return 0, "No survey value" end
	if not payout.isEligibleDistance then
		return 0, string.format("Too close to station (%.1f ly / min %.1f ly required)", payout.distance, Cartography.MIN_SALE_DISTANCE_LY)
	end

	local sold = getSoldRecord(sysKey)
	if rec.discovered then
		sold.discovery = true
	end
	for bKey, b in pairs(rec.bodies) do
		local sb = sold.bodies[bKey]
		if not sb then
			sb = { orbital = false, surface = false }
			sold.bodies[bKey] = sb
		end
		if b.orbital then sb.orbital = true end
		if b.surface then sb.surface = true end
	end

	local okTax, TaxAuthority = pcall(require, 'modules.Economy.TaxAuthority')
	local isHomeStation = false
	local currentStation = Game.player and Game.player:GetDockedWith()
	if okTax and TaxAuthority and TaxAuthority.IsHomeStation then
		isHomeStation = TaxAuthority.IsHomeStation(currentStation)
	end

	local actualPayout = payout.totalPay
	if isHomeStation then
		-- Home University Grant: +10% academic research bonus!
		actualPayout = math.floor(actualPayout * 1.10)
	end

	local buyingFaction = Game.system and Game.system.faction and Game.system.faction.name
	local charterBonus, charterLabel = 0, nil
	if buyingFaction then
		local okPE, PoliticsEngine = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
		if okPE and PoliticsEngine and PoliticsEngine.GetCartographyBountyBonus then
			local okB, bCredits, bLbl = pcall(PoliticsEngine.GetCartographyBountyBonus, buyingFaction, rec, payout)
			if okB and type(bCredits) == "number" and bCredits > 0 then
				charterBonus = bCredits
				charterLabel = bLbl
				actualPayout = actualPayout + charterBonus
			end
		end
	end

	state.unsoldSystems[sysKey] = nil
	state.stats.totalEarned = state.stats.totalEarned + actualPayout
	PlayerState.AddMoney(actualPayout)

	local okFlightLog, FlightLog = pcall(require, 'modules.FlightLog.FlightLog')
	local okFormat, Format = pcall(require, 'Format')
	if okFlightLog and FlightLog and FlightLog.RecordTransaction then
		local formatMoney = (okFormat and Format and Format.Money) or function(v) return tostring(v) .. " Cr" end
		FlightLog.RecordTransaction({
			category = "CARTOGRAPHY",
			title = string.format("Cartographic Survey Sale: %s (+%s)", payout.name, formatMoney(actualPayout)),
			amount = actualPayout,
			details = {
				{ "Surveyed Star System", payout.name },
				{ "Bodies Scanned", string.format("%d bodies", payout.scannedCount or 0) },
				{ "Distance from Target", string.format("%.1f ly", payout.distance or 0) },
				{ "Gross Sale Proceeds", formatMoney(actualPayout) },
			},
			note = string.format("Transferred orbital scan data for %s to Universal Cartographics.", payout.name)
		})
	end

	if okTax and TaxAuthority and TaxAuthority.RecordCartographyIncome then
		TaxAuthority.RecordCartographyIncome(actualPayout, isHomeStation)
	end

	-- Plan K2 + Plan M4a: Feed high-scoring surveyed systems into the buying faction's Expansion Prospect Queue
	if buyingFaction and rec.systemPath then
		local okMG, MacroGalaxyEngine = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
		if okMG and MacroGalaxyEngine and MacroGalaxyEngine.SubmitCartographyProspect then
			local okSub, accepted, targetFaction, prospect = pcall(
				MacroGalaxyEngine.SubmitCartographyProspect,
				buyingFaction,
				rec.systemPath,
				rec.name,
				{ playerSurveyed = true, scannedCount = payout.scannedCount, totalPay = actualPayout }
			)
			if okSub and accepted and targetFaction and prospect then
				local okPE, PoliticsEngine = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
				if okPE and PoliticsEngine and PoliticsEngine.OnCartographyCharterMatch then
					pcall(PoliticsEngine.OnCartographyCharterMatch, buyingFaction, prospect, Game.time)
				end
				Comms.Message(
					string.format("%s Cartographic Directorate logged %s (%s) as a Priority Expansion Prospect. Finder's Charter active.%s",
						targetFaction, rec.name or "System", prospect.summary or "Frontier Site",
						(charterBonus > 0) and string.format(" (+%d Cr %s)", charterBonus, charterLabel or "Bounty") or ""),
					"Universal Cartographics"
				)
			elseif charterBonus > 0 then
				Comms.Message(
					string.format("%s State Cartography Charter awarded +%d Cr bonus for %s (%s).",
						buyingFaction, charterBonus, rec.name or "System", charterLabel or "Charter"),
					"Universal Cartographics"
				)
			end
		end
	end

	Event.Queue("onCartographyDataSold", actualPayout, { payout })
	return actualPayout
end

function Cartography.SellAll()
	local total = 0
	local soldItems = {}
	local keys = {}
	for k, rec in pairs(state.unsoldSystems) do
		local item = computeSystemPayout(rec)
		if item.isEligibleDistance and item.totalPay > 0 then
			table.insert(keys, k)
		end
	end
	for _, k in ipairs(keys) do
		local rec = state.unsoldSystems[k]
		local item = computeSystemPayout(rec)
		local earned = Cartography.SellSystem(k)
		if earned > 0 then
			total = total + earned
			table.insert(soldItems, item)
		end
	end
	return total, soldItems
end

function Cartography.GetStats()
	return state.stats
end

local function syncSavedScansToGalaxy()
	if not Game.system or Game.system.isInterstellar or not Game.system.MarkBodyScanned then return end
	local sysKey = Cartography.GetSystemKey(Game.system.path)
	if not sysKey then return end
	local function syncTable(bodies)
		if not bodies then return end
		for bodyKey, bRec in pairs(bodies) do
			local idxStr = tostring(bodyKey):match("(%d+)$")
			local idx = idxStr and tonumber(idxStr)
			if idx then
				if bRec.orbital then Game.system:MarkBodyScanned(idx, true) end
				if bRec.surface then Game.system:MarkBodyScanned(idx, false) end
			end
		end
	end
	local rec = state.unsoldSystems[sysKey]
	if rec then syncTable(rec.bodies) end
	local sold = state.soldKeys[sysKey]
	if sold then syncTable(sold.bodies) end
end

local function onEnterSystem()
	activeDiscovery = nil
	if Game.system and Game.system.isInterstellar then return end
	if Game.system and not Game.system.explored then
		local key = Cartography.GetSystemKey(Game.system.path)
		state.originallyUnexplored[key] = true
	end
	syncSavedScansToGalaxy()
end

local function onLeaveSystem()
	activeDiscovery = nil
end

local function onGameStart()
	activeDiscovery = nil
	if Game.system and Game.system.isInterstellar then return end
	if Game.system and not Game.system.explored then
		local key = Cartography.GetSystemKey(Game.system.path)
		state.originallyUnexplored[key] = true
	end
	syncSavedScansToGalaxy()
end

Event.Register("onBodyProximityDiscovered", function(body, newlyFound)
	if not body then return end
	if newlyFound and newlyFound > 1 then
		Comms.Message(string.format("Gravitational perturbations resolved around %s: %d bodies charted.", body.label or "Unknown Body", newlyFound))
	else
		Comms.Message(string.format("Gravity well detected: %s added to system chart.", body.label or "Unknown Body"))
	end
end)

Event.Register("onSurfacePOIDiscovered", function(player, poiName, poiKind, bonusCr, bodyPath)
	if not player or not player:IsPlayer() or not Game.system then return end
	local rec = ensureSystemRecord(Game.system)
	rec.pois = rec.pois or {}
	local poiKey = tostring(bodyPath or "") .. "#" .. tostring(poiName or "")
	if not rec.pois[poiKey] then
		rec.pois[poiKey] = {
			name = poiName,
			kind = poiKind,
			bonus = math.floor((tonumber(bonusCr) or 1200) * 0.5),
			scanned = false,
		}
		Comms.ImportantMessage(string.format("Surface Anomaly Detected: %s. Approach closely to identify and survey.",
			tostring(poiName)))
	end
end)

Event.Register("onSurfacePOIScanned", function(player, poiId, poiName, poiKind, bonusCr, bodyPath, ox, oy, oz, latDeg, lonDeg, elevM)
	if not player or not player:IsPlayer() or not Game.system then return end
	local rec = ensureSystemRecord(Game.system)
	rec.pois = rec.pois or {}
	local poiKey = tostring(bodyPath or "") .. "#" .. tostring(poiId or poiName or "")
	local entry = rec.pois[poiKey]
	if not entry or not entry.scanned then
		local fullBonus = math.floor(tonumber(bonusCr) or 1200)
		rec.pois[poiKey] = {
			name = poiName,
			kind = poiKind,
			bonus = fullBonus,
			scanned = true,
		}
		Comms.ImportantMessage(string.format("Surface Site Identified & Surveyed: %s (+%d Cr cartography data).",
			tostring(poiName), fullBonus))

		local okNav, CrossSystemNav = pcall(require, 'modules.System.CrossSystemNav')
		if okNav and CrossSystemNav and ox and oy and oz then
			local active = CrossSystemNav.GetActivePositionBookmark and CrossSystemNav.GetActivePositionBookmark()
			if active and active.id == ("surface_poi_" .. tostring(poiId)) then
				CrossSystemNav.SetActivePositionBookmark(active.id, {
					kind = "POSITION",
					path = bodyPath,
					label = poiName,
					offset = { x = ox, y = oy, z = oz },
					rotating = true,
					lat = latDeg,
					lon = lonDeg,
					alt = elevM,
					isSurface = true,
				})
			end
		end
	end
end)

Event.Register("onEnterSystem", onEnterSystem)
Event.Register("onLeaveSystem", onLeaveSystem)
Event.Register("onGameStart", onGameStart)
Event.Register("onDiscoveryScanRequested", function()
	local ok, reason = Cartography.StartDiscoveryScan()
	if not ok then
		if reason == "NO_SCANNER" then
			Comms.Message("System Discovery Scanner not equipped.")
		elseif reason == "ALREADY_EXPLORED" then
			Comms.Message("Star system is already charted.")
		end
	end
end)

Serializer:Register("Cartography",
	function() return state end,
	function(data)
		if data then
			state = data
			state.originallyUnexplored = state.originallyUnexplored or {}
			state.unsoldSystems = state.unsoldSystems or {}
			state.soldKeys = state.soldKeys or {}
			state.stats = state.stats or { systemsDiscovered = 0, orbitalScans = 0, surfaceScans = 0, totalEarned = 0 }
		end
	end
)

return Cartography
