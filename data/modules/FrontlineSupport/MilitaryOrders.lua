-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

-- Direct Naval Command Orders (Plan J2)
-- Provides faction-anchored standing orders and mandatory priority orders
-- without waiting on passive BBS advert rolls. Combat is never mandatory.

local Character       = require 'Character'
local Commodities     = require 'Commodities'
local Comms           = require 'Comms'
local Engine          = require 'Engine'
local Event           = require 'Event'
local FactionRoles    = require 'FactionRoles'
local FactionStanding = require 'FactionStanding'
local Format          = require 'Format'
local Game            = require 'Game'
local Mission         = require 'Mission'
local Passengers      = require 'Passengers'
local PlayerState     = require 'PlayerState'
local Serializer      = require 'Serializer'
local SystemPath      = require 'SystemPath'
local Timer           = require 'Timer'

local MissionUtils    = require 'modules.MissionUtils'
local ShipBuilder     = require 'modules.MissionUtils.ShipBuilder'
local FrontlineCommon = require 'modules.FrontlineSupport.FrontlineCommon'

local MilitaryOrders = {}

local DAYS = 86400
local HOURS = 3600
local MAX_STANDING_ORDERS = 3
local STANDING_REFRESH_INTERVAL = 3 * DAYS

local SUPPLY_COMMODITIES = {
	"medicines",
	"metal_alloys",
	"air_processors",
	"hydrogen",
	"liquid_oxygen",
	"industrial_machinery",
}

local RELIEF_COMMODITIES = {
	"medicines",
	"grain",
	"water",
	"air_processors",
}

local pendingMandatoryOrder = nil
local standingOrders = {}
local activeOrders = {} -- orderId -> { order = ..., mission = ... }
local nextMandatoryOrderAt = 0
local lastStandingRefreshAt = 0
local orderCounter = 0
local pollerActive = false
local transientPatrolShips = {}
local transientSarTargets = {}
local loaded_data = nil

local function getMacroEngine()
	local ok, mod = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
	if ok and mod then return mod end
	return nil
end

local function isPlayerOrAlliedEscort(attacker)
	if not attacker or type(attacker) ~= "userdata" then return false end
	if attacker:isa("Ship") and attacker:IsPlayer() then
		return true
	end
	local okPF, PlayerFleet = pcall(require, 'modules.PlayerFleet.PlayerFleet')
	if okPF and PlayerFleet and PlayerFleet.GetShips then
		for _, entry in ipairs(PlayerFleet.GetShips()) do
			if entry.liveShip and entry.liveShip == attacker then
				return true
			end
		end
	end
	return false
end

local function playerHasWeapons()
	if not Game.player then return false end
	local equipSet = Game.player:GetComponent("EquipSet")
	if not equipSet or not equipSet.GetInstalledWithFilter then return false end
	local ok, lasers = pcall(function()
		return equipSet:GetInstalledWithFilter('Equipment.LaserType', function() return true end)
	end)
	return ok and lasers and #lasers > 0
end

local function getPlayerFreeCargo()
	if not Game.player then return 0 end
	local cargoMgr = Game.player:GetComponent('CargoManager')
	if not cargoMgr then return 0 end
	return cargoMgr:GetFreeSpace() or 0
end

local function nextOrderId(prefix)
	orderCounter = orderCounter + 1
	return string.format("%s_%d_%d", prefix or "ord", math.floor(Game.time or 0), orderCounter)
end

local function pickValidStationInSystem(starSystem)
	if not starSystem then return nil, nil end
	local stPaths = starSystem:GetStationPaths()
	if not stPaths or #stPaths == 0 then return nil, nil end
	local valid = {}
	for _, stPath in ipairs(stPaths) do
		if not FrontlineCommon.IsPrisonStationPath(stPath) then
			table.insert(valid, stPath)
		end
	end
	if #valid == 0 then return nil, nil end
	local pick = valid[Engine.rand:Integer(1, #valid)]
	local okB, sbody = pcall(function() return pick:GetSystemBody() end)
	return pick, (okB and sbody and sbody.name) or "Naval Starport"
end

local function getFactionStationPool(factionName)
	local pool = {}
	local seen = {}
	local macro = getMacroEngine()
	if macro and macro.GetFactionSystems then
		for _, entry in ipairs(macro.GetFactionSystems(factionName) or {}) do
			if entry.path and not seen[entry.name] then
				local okSys, ss = pcall(function() return entry.path:GetStarSystem() end)
				if okSys and ss then
					local stPath, stName = pickValidStationInSystem(ss)
					if stPath then
						seen[entry.name] = true
						table.insert(pool, {
							systemName = entry.name,
							systemPath = entry.path,
							starSystem = ss,
							stationPath = stPath,
							stationName = stName,
							isBorder = entry.isBorder == true,
							neighborFaction = entry.neighborFaction,
						})
					end
				end
			end
		end
	end

	-- Fallback to faction homeworld if needed
	if #pool == 0 and Game.GetFaction then
		local okF, f = pcall(Game.GetFaction, factionName)
		if okF and f and f.hasHomeworld and f.homeworld then
			local homePath = f.homeworld:SystemOnly()
			local okSys, ss = pcall(function() return homePath:GetStarSystem() end)
			if okSys and ss then
				local stPath, stName = pickValidStationInSystem(ss)
				if stPath then
					table.insert(pool, {
						systemName = ss.name,
						systemPath = homePath,
						starSystem = ss,
						stationPath = stPath,
						stationName = stName,
						isBorder = false,
						neighborFaction = nil,
					})
				end
			end
		end
	end

	return pool
end

local function distanceFromPlayerLy(sysPath)
	if not sysPath then return 15.0 end
	if Game.system and Game.system.path then
		local curPath = Game.system.path:SystemOnly()
		if curPath:IsSameSystem(sysPath) then
			return 0.0
		end
		local okD, dist = pcall(function() return curPath:DistanceTo(sysPath) end)
		if okD and dist then return dist end
	end
	return 15.0
end

local function calcDeadline(distLy, isMandatory, targetPath)
	local now = Game.time or 0
	if (distLy or 0) <= 0.01 then
		local baseDays = isMandatory and 5 or 3
		return now + baseDays * DAYS
	end
	local hyperDur = MissionUtils.TravelTime(distLy, targetPath) * (isMandatory and 1.6 or 1.4)
	local minDur = (isMandatory and 12 or 8) * DAYS
	local bufferDur = (isMandatory and 4 or 2) * DAYS
	return now + math.max(minDur, hyperDur + bufferDur)
end

local function pickLegalCommodity(pool, destSys)
	local valid = {}
	for _, cname in ipairs(pool) do
		local comm = Commodities[cname]
		if comm then
			local destOk = (not destSys) or destSys:IsCommodityLegal(cname)
			local origOk = (not Game.system) or Game.system:IsCommodityLegal(cname)
			if destOk and origOk then
				table.insert(valid, cname)
			end
		end
	end
	if #valid == 0 then
		return "medicines"
	end
	return valid[Engine.rand:Integer(1, #valid)]
end

local function buildOrder(kind, factionName, targetInfo, options)
	options = options or {}
	local isMandatory = options.isMandatory == true
	local distLy = distanceFromPlayerLy(targetInfo.systemPath)
	local due = calcDeadline(distLy, isMandatory, targetInfo.stationPath or targetInfo.systemPath)
	local sev = options.severity or 1
	local crisisType = options.crisisType
	local priorityMult = isMandatory and 1.25 or 1.0
	local distBonus = math.min(4000, math.floor(distLy * 25))

	local order = {
		id = nextOrderId(isMandatory and "req" or "cmd"),
		kind = kind,
		isMandatory = isMandatory,
		accepted = false,
		factionName = factionName,
		targetSystemName = targetInfo.systemName,
		targetSystemPath = targetInfo.systemPath,
		targetStationPath = targetInfo.stationPath,
		targetStationName = targetInfo.stationName,
		originStationPath = options.originStationPath,
		originSystemName = options.originSystemName,
		crisisType = crisisType,
		severity = sev,
		issuedAt = Game.time or 0,
		due = due,
		distLy = distLy,
		status = "PENDING",
	}

	if kind == "FRONTLINE_SUPPLY" then
		local free = math.max(2, getPlayerFreeCargo())
		local amt = math.min(math.max(2, math.floor(free * 0.5)), 12)
		if isMandatory then
			amt = math.min(amt, 6)
		end
		local cname = pickLegalCommodity(SUPPLY_COMMODITIES, targetInfo.starSystem)
		local commName = Commodities[cname] and Commodities[cname]:GetName() or cname
		local baseReward = math.floor((3500 + amt * 320 + distBonus) * priorityMult)
		order.cargoName = cname
		order.amount = amt
		order.cargoLoaded = false
		order.crisisDelta = 10.0 + sev * 2.5
		order.militaryXP = isMandatory and 65 or 45
		order.standingDelta = isMandatory and 4 or 3
		order.baseReward = baseReward
		order.reward = FrontlineCommon.ComputeReward(baseReward, factionName, true, sev)
		order.title = string.format("Frontline Supply: %dt %s -> %s", amt, commName, targetInfo.systemName)
		order.brief = string.format(
			"Deliver %dt of %s to %s (%s) to sustain frontline operations.",
			amt, commName, targetInfo.stationName, targetInfo.systemName
		)

	elseif kind == "DISASTER_RELIEF" then
		local free = math.max(2, getPlayerFreeCargo())
		local amt = math.min(math.max(2, math.floor(free * 0.5)), 10)
		if isMandatory then
			amt = math.min(amt, 6)
		end
		local cname = pickLegalCommodity(RELIEF_COMMODITIES, targetInfo.starSystem)
		local commName = Commodities[cname] and Commodities[cname]:GetName() or cname
		local baseReward = math.floor((3200 + amt * 300 + distBonus) * priorityMult)
		order.cargoName = cname
		order.amount = amt
		order.cargoLoaded = false
		order.crisisDelta = 11.0 + sev * 2.0
		order.militaryXP = isMandatory and 60 or 40
		order.standingDelta = isMandatory and 4 or 3
		order.baseReward = baseReward
		order.reward = FrontlineCommon.ComputeReward(baseReward, factionName, true, sev)
		order.title = string.format("Civil Relief: %dt %s -> %s", amt, commName, targetInfo.systemName)
		order.brief = string.format(
			"Emergency civil defense airlift: deliver %dt of %s to %s (%s).",
			amt, commName, targetInfo.stationName, targetInfo.systemName
		)

	elseif kind == "GARRISON_COURIER" then
		local baseReward = math.floor((2800 + distBonus) * priorityMult)
		order.crisisDelta = options.hasCrisis and 6.0 or 0
		order.militaryXP = isMandatory and 55 or 35
		order.standingDelta = isMandatory and 3 or 2
		order.baseReward = baseReward
		order.reward = FrontlineCommon.ComputeReward(baseReward, factionName, true, sev)
		order.title = string.format("Command Dispatch -> %s", targetInfo.systemName)
		order.brief = string.format(
			"Carry encrypted Naval Command dispatches (0t) to %s in %s and report to port command.",
			targetInfo.stationName, targetInfo.systemName
		)

	elseif kind == "FRONTIER_PATROL" then
		local kills = Engine.rand:Integer(1, 2)
		local baseReward = math.floor((4200 + kills * 1600 + distBonus) * priorityMult)
		order.killsRequired = kills
		order.killsDone = 0
		order.patrolSpawned = false
		order.crisisDelta = 12.0
		order.militaryXP = 55
		order.standingDelta = 3
		order.baseReward = baseReward
		order.reward = FrontlineCommon.ComputeReward(baseReward, factionName, true, sev)
		order.title = string.format("Anti-Piracy Sweep: %s (%d hostiles)", targetInfo.systemName, kills)
		order.brief = string.format(
			"Patrol %s, neutralize %d hostile raider/wanted vessel(s), and dock at %s to file telemetry.",
			targetInfo.systemName, kills, targetInfo.stationName
		)

	elseif kind == "GARRISON_EVAC" then
		local pax = math.min(math.max(1, Passengers.CountFreeBerths(Game.player)), 3)
		local baseReward = math.floor((3800 + pax * 950 + distBonus) * priorityMult)
		order.passengersRequired = pax
		order.pickupDone = false
		order.passengerList = {}
		order.crisisDelta = 10.0
		order.militaryXP = 50
		order.standingDelta = 3
		order.baseReward = baseReward
		order.reward = FrontlineCommon.ComputeReward(baseReward, factionName, true, sev)
		order.title = string.format("Personnel Extraction: %s -> %s", options.originSystemName or "Frontline", targetInfo.systemName)
		order.brief = string.format(
			"Embark %d naval/diplomatic personnel at %s (%s) and extract to %s (%s).",
			pax, options.originStationName or "Contested Port", options.originSystemName or "Frontline",
			targetInfo.stationName, targetInfo.systemName
		)

	elseif kind == "NAVAL_SAR" then
		local variant = options.sarVariant or "BLACK_BOX"
		local baseReward = math.floor((3900 + distBonus) * priorityMult)
		order.sarVariant = variant
		order.recoveryDone = false
		order.sarSpawned = false
		order.passengerList = {}
		order.crisisDelta = 11.0 + sev * 1.5
		order.militaryXP = isMandatory and 65 or 50
		order.standingDelta = isMandatory and 4 or 3
		order.baseReward = baseReward
		order.reward = FrontlineCommon.ComputeReward(baseReward, factionName, true, sev)
		if variant == "CREW_POD" then
			order.passengersRequired = 1
			order.title = string.format("Naval SAR (Crew Pod): %s -> %s", targetInfo.systemName, targetInfo.stationName)
			order.brief = string.format(
				"Locate the stranded naval officer life pod in %s deep space (close within 500 m to recover) and return to %s (%s).",
				targetInfo.systemName, targetInfo.stationName, targetInfo.systemName
			)
		else
			order.title = string.format("Naval SAR (Black Box): %s -> %s", targetInfo.systemName, targetInfo.stationName)
			order.brief = string.format(
				"Recover encrypted flight-recorder core from the derelict naval beacon in %s deep space (0t cargo) and dock at %s.",
				targetInfo.systemName, targetInfo.stationName
			)
		end
	end

	return order
end

local function generateOrderForFaction(factionName, isMandatory, preferredKinds)
	local macro = getMacroEngine()
	if macro and macro.EnsureEnlistedFactionPresence then
		macro.EnsureEnlistedFactionPresence(factionName)
	end

	local frontlines = FrontlineCommon.GetActiveFrontlines(factionName, nil)
	local civilCrises = FrontlineCommon.GetCivilDefenseCrises(factionName, nil)
	local stations = getFactionStationPool(factionName)
	if #stations == 0 then return nil end

	local freeCargo = getPlayerFreeCargo()
	local freeBerths = Game.player and Passengers.CountFreeBerths(Game.player) or 0
	local hasWeapons = playerHasWeapons()

	local function resolveTargetFromCrisis(cEntry)
		local stPath, stName = pickValidStationInSystem(cEntry.starSystem)
		if not stPath then return nil end
		return {
			systemName = cEntry.systemName,
			systemPath = cEntry.systemPath,
			starSystem = cEntry.starSystem,
			stationPath = stPath,
			stationName = stName,
		}
	end

	local distToFaction = distanceFromPlayerLy(stations[1].systemPath)

	if isMandatory then
		-- Combat is NEVER mandatory. If player is very far away or low cargo, issue COURIER (or NAVAL_SAR BLACK_BOX when within 45 ly).
		local candidates = {}
		if distToFaction > 45 then
			table.insert(candidates, "GARRISON_COURIER")
		elseif freeCargo < 2 then
			table.insert(candidates, "GARRISON_COURIER")
			table.insert(candidates, "NAVAL_SAR")
		else
			table.insert(candidates, "GARRISON_COURIER")
			table.insert(candidates, "NAVAL_SAR")
			if #frontlines > 0 then
				table.insert(candidates, "FRONTLINE_SUPPLY")
			end
			if #civilCrises > 0 then
				table.insert(candidates, "DISASTER_RELIEF")
			end
		end
		local kind = candidates[Engine.rand:Integer(1, #candidates)]
		if kind == "FRONTLINE_SUPPLY" and #frontlines > 0 then
			local fl = frontlines[Engine.rand:Integer(1, #frontlines)]
			local target = resolveTargetFromCrisis(fl)
			if target then
				return buildOrder("FRONTLINE_SUPPLY", factionName, target, {
					isMandatory = true,
					severity = fl.severity,
					crisisType = fl.crisis and fl.crisis.type,
				})
			end
		elseif kind == "DISASTER_RELIEF" and #civilCrises > 0 then
			local cc = civilCrises[Engine.rand:Integer(1, #civilCrises)]
			local target = resolveTargetFromCrisis(cc)
			if target then
				return buildOrder("DISASTER_RELIEF", factionName, target, {
					isMandatory = true,
					severity = cc.severity,
					crisisType = cc.crisis and cc.crisis.type,
				})
			end
		elseif kind == "NAVAL_SAR" then
			local target = nil
			local sev = 1
			local cType = nil
			if #frontlines > 0 then
				local fl = frontlines[Engine.rand:Integer(1, #frontlines)]
				target = resolveTargetFromCrisis(fl)
				sev = fl.severity or 1
				cType = fl.crisis and fl.crisis.type
			end
			if not target then
				for _, s in ipairs(stations) do
					if s.isBorder then target = s break end
				end
				target = target or stations[Engine.rand:Integer(1, #stations)]
			end
			if target then
				return buildOrder("NAVAL_SAR", factionName, target, {
					isMandatory = true,
					sarVariant = "BLACK_BOX",
					severity = sev,
					crisisType = cType,
				})
			end
		end
		local pick = stations[Engine.rand:Integer(1, #stations)]
		return buildOrder("GARRISON_COURIER", factionName, pick, {
			isMandatory = true,
			hasCrisis = (#frontlines > 0),
		})
	end

	-- Standing order generation (try preferred kind or varied mix)
	local kindsPool = preferredKinds or {}
	if #kindsPool == 0 then
		if #frontlines > 0 and freeCargo >= 2 then
			table.insert(kindsPool, "FRONTLINE_SUPPLY")
		end
		if #civilCrises > 0 and freeCargo >= 2 then
			table.insert(kindsPool, "DISASTER_RELIEF")
		end
		if (#frontlines > 0 or hasWeapons) then
			table.insert(kindsPool, "FRONTIER_PATROL")
		end
		if (#frontlines > 0 or #civilCrises > 0) and freeBerths >= 1 and #stations >= 2 then
			table.insert(kindsPool, "GARRISON_EVAC")
		end
		table.insert(kindsPool, "NAVAL_SAR")
		table.insert(kindsPool, "GARRISON_COURIER")
	end

	local chosenKind = kindsPool[Engine.rand:Integer(1, #kindsPool)]

	if chosenKind == "FRONTLINE_SUPPLY" and #frontlines > 0 then
		local fl = frontlines[Engine.rand:Integer(1, #frontlines)]
		local target = resolveTargetFromCrisis(fl)
		if target then
			return buildOrder("FRONTLINE_SUPPLY", factionName, target, {
				severity = fl.severity,
				crisisType = fl.crisis and fl.crisis.type,
			})
		end
	elseif chosenKind == "DISASTER_RELIEF" and #civilCrises > 0 then
		local cc = civilCrises[Engine.rand:Integer(1, #civilCrises)]
		local target = resolveTargetFromCrisis(cc)
		if target then
			return buildOrder("DISASTER_RELIEF", factionName, target, {
				severity = cc.severity,
				crisisType = cc.crisis and cc.crisis.type,
			})
		end
	elseif chosenKind == "FRONTIER_PATROL" then
		local target = nil
		local sev = 1
		local cType = "PIRATE_RAID"
		if #frontlines > 0 then
			local fl = frontlines[Engine.rand:Integer(1, #frontlines)]
			target = resolveTargetFromCrisis(fl)
			sev = fl.severity or 1
			cType = fl.crisis and fl.crisis.type or "PIRATE_RAID"
		end
		if not target then
			for _, s in ipairs(stations) do
				if s.isBorder then target = s break end
			end
			target = target or stations[Engine.rand:Integer(1, #stations)]
		end
		if target then
			return buildOrder("FRONTIER_PATROL", factionName, target, {
				severity = sev,
				crisisType = cType,
			})
		end
	elseif chosenKind == "GARRISON_EVAC" and freeBerths >= 1 and #stations >= 2 then
		local originInfo = nil
		local sev = 1
		if #frontlines > 0 then
			local fl = frontlines[Engine.rand:Integer(1, #frontlines)]
			originInfo = resolveTargetFromCrisis(fl)
			sev = fl.severity or 1
		elseif #civilCrises > 0 then
			local cc = civilCrises[Engine.rand:Integer(1, #civilCrises)]
			originInfo = resolveTargetFromCrisis(cc)
			sev = cc.severity or 1
		end
		if originInfo then
			local dest = nil
			for _, s in ipairs(stations) do
				if s.systemName ~= originInfo.systemName then
					dest = s
					break
				end
			end
			if dest then
				return buildOrder("GARRISON_EVAC", factionName, dest, {
					severity = sev,
					originStationPath = originInfo.stationPath,
					originStationName = originInfo.stationName,
					originSystemName = originInfo.systemName,
				})
			end
		end
	elseif chosenKind == "NAVAL_SAR" then
		local target = nil
		local sev = 1
		local cType = nil
		if #frontlines > 0 then
			local fl = frontlines[Engine.rand:Integer(1, #frontlines)]
			target = resolveTargetFromCrisis(fl)
			sev = fl.severity or 1
			cType = fl.crisis and fl.crisis.type
		end
		if not target then
			for _, s in ipairs(stations) do
				if s.isBorder then target = s break end
			end
			target = target or stations[Engine.rand:Integer(1, #stations)]
		end
		if target then
			local sarVariant = (freeBerths >= 1 and Engine.rand:Integer(1, 2) == 1) and "CREW_POD" or "BLACK_BOX"
			return buildOrder("NAVAL_SAR", factionName, target, {
				sarVariant = sarVariant,
				severity = sev,
				crisisType = cType,
			})
		end
	end

	local pick = stations[Engine.rand:Integer(1, #stations)]
	return buildOrder("GARRISON_COURIER", factionName, pick, {
		hasCrisis = (#frontlines > 0),
	})
end

local function refreshStandingOrders(factionName, force)
	if not factionName or FactionRoles.IsStatelessFaction(factionName) then
		standingOrders = {}
		return
	end

	local now = Game.time or 0
	if force or (now - lastStandingRefreshAt) >= STANDING_REFRESH_INTERVAL then
		standingOrders = {}
		lastStandingRefreshAt = now
	else
		local kept = {}
		for _, ord in ipairs(standingOrders) do
			if ord.factionName == factionName and ord.due > now and not activeOrders[ord.id] then
				table.insert(kept, ord)
			end
		end
		standingOrders = kept
	end

	local desiredPools = {
		{ "FRONTLINE_SUPPLY", "DISASTER_RELIEF", "GARRISON_COURIER" },
		{ "FRONTIER_PATROL", "NAVAL_SAR", "GARRISON_EVAC" },
		{ "NAVAL_SAR", "GARRISON_COURIER", "DISASTER_RELIEF" },
	}

	local attempts = 0
	while #standingOrders < MAX_STANDING_ORDERS and attempts < 8 do
		attempts = attempts + 1
		local pool = desiredPools[(#standingOrders % #desiredPools) + 1]
		local ord = generateOrderForFaction(factionName, false, pool)
		if not ord then break end
		table.insert(standingOrders, ord)
	end
end

local function issueMandatoryOrderIfDue()
	local enlistedFaction = FactionRoles.GetActiveEnlistment()
	if not enlistedFaction then return end
	if pendingMandatoryOrder then return end
	for _, entry in pairs(activeOrders) do
		if entry.order and entry.order.isMandatory then
			return
		end
	end

	local now = Game.time or 0
	if nextMandatoryOrderAt > 0 and now < nextMandatoryOrderAt then
		return
	end

	local ord = generateOrderForFaction(enlistedFaction, true)
	if not ord then return end

	pendingMandatoryOrder = ord
	Comms.ImportantMessage(
		string.format(
			"PRIORITY COMMAND ORDER (%s): %s. Acknowledge and review in Law Enforcement > Military Command before %s.",
			enlistedFaction, ord.title, Format.Date(ord.due)
		),
		enlistedFaction .. " Naval Command"
	)
end

local function handleMandatoryFailure(order, reason)
	if not order then return end
	local factionName = order.factionName
	if pendingMandatoryOrder and pendingMandatoryOrder.id == order.id then
		pendingMandatoryOrder = nil
	end
	if activeOrders[order.id] then
		local entry = activeOrders[order.id]
		if entry.mission then
			entry.mission.status = "FAILED"
			entry.mission:Remove()
		end
		activeOrders[order.id] = nil
	end

	nextMandatoryOrderAt = (Game.time or 0) + Engine.rand:Integer(10, 18) * DAYS

	local _, discharged, msg = FactionRoles.RecordMilitaryInfraction(
		factionName,
		reason or ("Failed mandatory order: " .. order.title),
		5
	)
	Comms.ImportantMessage(
		msg or "Disciplinary reprimand recorded for mandatory order non-compliance.",
		(factionName or "Naval") .. " Command"
	)
	return discharged, msg
end

local function checkOverdueOrders()
	local now = Game.time or 0
	if pendingMandatoryOrder and not pendingMandatoryOrder.accepted and now > pendingMandatoryOrder.due then
		handleMandatoryFailure(pendingMandatoryOrder, "Mandatory order acknowledgment window expired: " .. pendingMandatoryOrder.title)
	end

	local expiredIds = {}
	for id, entry in pairs(activeOrders) do
		local ord = entry.order
		if ord and now > ord.due then
			table.insert(expiredIds, id)
		end
	end

	for _, id in ipairs(expiredIds) do
		local entry = activeOrders[id]
		local ord = entry.order
		transientSarTargets[id] = nil
		if (ord.kind == "GARRISON_EVAC" or ord.kind == "NAVAL_SAR") and ord.passengerList and #ord.passengerList > 0 and Game.player then
			for _, pax in ipairs(ord.passengerList) do
				pcall(Passengers.DisembarkPassenger, Game.player, pax)
			end
		end
		if ord.isMandatory then
			handleMandatoryFailure(ord, "Mandatory order deadline missed: " .. ord.title)
		else
			if entry.mission then
				entry.mission.status = "FAILED"
				entry.mission:Remove()
			end
			activeOrders[id] = nil
			FactionStanding.ApplyMissionOutcome(ord.factionName, -2, nil, "Standing military order expired")
			Comms.ImportantMessage(
				string.format("Standing order expired: %s.", ord.title),
				(ord.factionName or "Naval") .. " Command"
			)
		end
	end
end

local function tryLoadSupplyCargo(order, mission)
	if not order or order.cargoLoaded then return true, "Supplies already loaded." end
	if not Game.player then return false, "Player vessel unavailable." end
	local st = Game.player:GetDockedWith()
	if not st then
		return false, "Must be docked at a friendly station to requisition supply cargo."
	end
	if FrontlineCommon.IsPrisonStationPath(st.path) then
		return false, "Military requisitions cannot be loaded at penal facilities."
	end
	local curFaction = Game.system and Game.system.faction and Game.system.faction.name or "Independent"
	if not FactionRoles.IsStatelessFaction(curFaction) and FactionStanding.Get(curFaction) <= -60 then
		return false, "Hostile stations will not issue military requisition cargo."
	end

	local comm = Commodities[order.cargoName]
	if not comm then return false, "Invalid supply commodity." end
	local cargoMgr = Game.player:GetComponent('CargoManager')
	if not cargoMgr or (cargoMgr:GetFreeSpace() or 0) < order.amount then
		return false, string.format("Insufficient free cargo space (%dt required).", order.amount)
	end

	cargoMgr:AddCommodity(comm, order.amount)
	order.cargoLoaded = true
	if mission then
		mission.cargoLoaded = true
	end
	return true, string.format("Requisitioned %dt of %s for delivery to %s.", order.amount, comm:GetName(), order.targetStationName)
end

local function buildMissionDescription(mission)
	local ui = require 'pigui'
	local entry = mission.orderId and activeOrders[mission.orderId] or nil
	local order = entry and entry.order or mission

	local destPath = mission.destination or order.targetStationPath or order.targetSystemPath
	local dist = Game.system and destPath and string.format("%.1f ly", Game.system:DistanceTo(destPath)) or "???"
	local details = {
		{ "Issuing Command", (order.factionName or "Naval") .. " Command" },
		{ "Priority", order.isMandatory and "REQUIRED ORDER (+25% Bonus)" or "Standing Order" },
		{ "Target System", order.targetSystemName or "Unknown" },
		{ "Target Port", order.targetStationName or "Any Faction Port" },
		{ "Distance", dist },
		false,
	}

	if order.kind == "FRONTLINE_SUPPLY" or order.kind == "DISASTER_RELIEF" then
		local comm = Commodities[order.cargoName]
		local commName = comm and comm:GetName():scase() or (order.cargoName or "Supplies")
		table.insert(details, { "Supply Cargo", string.format("%dt %s", order.amount or 0, commName) })
		table.insert(details, { "Requisition Status", order.cargoLoaded and "Loaded Aboard" or "Source or Load at Friendly Port" })
	elseif order.kind == "FRONTIER_PATROL" then
		table.insert(details, { "Hostiles Neutralized", string.format("%d / %d", order.killsDone or 0, order.killsRequired or 1) })
	elseif order.kind == "GARRISON_EVAC" then
		table.insert(details, { "Personnel", string.format("%d (%s)", order.passengersRequired or 1, order.pickupDone and "Aboard" or "Awaiting Embarkation") })
	elseif order.kind == "NAVAL_SAR" then
		local sarLabel = (order.sarVariant == "CREW_POD") and "Stranded Naval Crew Pod" or "Black-Box Data Core"
		table.insert(details, { "SAR Objective", sarLabel })
		table.insert(details, { "Recovery Status", order.recoveryDone and "Recovered — Return to Port" or "Awaiting Deep-Space Recovery" })
	end

	table.insert(details, { "Deadline", ui.Format.Date(order.due) })
	table.insert(details, { "Compensation", ui.Format.Money(order.reward or 0, false) })

	local desc = {
		client = mission.client,
		description = order.brief or order.title,
		location = destPath,
		details = details,
	}

	if (order.kind == "FRONTLINE_SUPPLY" or order.kind == "DISASTER_RELIEF") and not order.cargoLoaded then
		desc.customActions = {{
			id = "milorder_load_cargo",
			label = "Load Military Requisition Cargo",
			enabled = function()
				local st = Game.player and Game.player:GetDockedWith()
				return st and not order.cargoLoaded and not FrontlineCommon.IsPrisonStationPath(st.path)
			end,
			onClick = function()
				local ok, msg = tryLoadSupplyCargo(order, mission)
				Comms.ImportantMessage(msg, (order.factionName or "Naval") .. " Logistics")
				return ok
			end,
		}}
	end

	return desc
end

local function completeOrder(order, mission)
	if not order then return end
	PlayerState.AddMoney(order.reward or 0)

	local okTax, TaxAuthority = pcall(require, 'modules.Economy.TaxAuthority')
	if okTax and TaxAuthority and TaxAuthority.RecordBBSIncome then
		TaxAuthority.RecordBBSIncome(order.reward or 0, false)
	end

	FrontlineCommon.RecordFrontlineContribution({
		systemName    = order.targetSystemName,
		factionName   = order.factionName,
		crisisDelta   = order.crisisDelta or 0,
		militaryXP    = order.militaryXP or 35,
		commendations = 1,
		standingDelta = order.standingDelta or 3,
		reason        = (order.isMandatory and "Mandatory Naval Command order completed: " or "Naval Command order completed: ") .. order.title,
		logTitle      = (order.isMandatory and "Required Order: " or "Command Order: ") .. order.title,
		reward        = order.reward or 0,
	})

	Comms.ImportantMessage(
		string.format("Order completed: %s. %s and +%d military XP awarded.",
			order.title, Format.Money(order.reward or 0, false), order.militaryXP or 35),
		(order.factionName or "Naval") .. " Command"
	)

	if mission then
		mission.status = "COMPLETED"
		mission:Remove()
	end
	activeOrders[order.id] = nil
	if pendingMandatoryOrder and pendingMandatoryOrder.id == order.id then
		pendingMandatoryOrder = nil
	end
	if order.isMandatory then
		nextMandatoryOrderAt = (Game.time or 0) + Engine.rand:Integer(10, 18) * DAYS
	end
end

local function trySpawnPatrolRaidersForOrder(order)
	if not order or order.kind ~= "FRONTIER_PATROL" or order.patrolSpawned or order.fleetAssignedUid then return end
	if not Game.system or Game.InHyperspace() or not Game.player or not Game.player:exists() then return end
	if Game.player:GetFlightState() ~= "FLYING" then return end
	if Game.player.IsSupercruiseActive and Game.player:IsSupercruiseActive() then return end
	if not order.targetSystemPath or not Game.system.path or not Game.system.path:IsSameSystem(order.targetSystemPath) then
		return
	end

	local nearestStation = Game.player:FindNearestTo("SPACESTATION")
	if nearestStation and nearestStation:exists() and Game.player:DistanceTo(nearestStation) <= 25000 then
		return
	end

	order.patrolSpawned = true
	local want = math.max(1, (order.killsRequired or 1) - (order.killsDone or 0))
	local tpl = MissionUtils.ShipTemplates.GenericPirate:clone {
		label = "Corsair Raider",
	}
	for _ = 1, want do
		local threat = Engine.rand:Number(18, 36)
		local okSpawn, ship = pcall(ShipBuilder.MakeShipNear, Game.player, tpl, threat, 7, 14)
		if okSpawn and ship and ship:exists() then
			transientPatrolShips[ship] = true
			pcall(function() ship:AIKill(Game.player) end)
		end
	end
	Comms.Message(
		string.format("Patrol telemetry: %d hostile corsair signature(s) detected on intercept vector.", want),
		(order.factionName or "Naval") .. " Command"
	)
end

local function trySpawnAndCheckSarForOrder(order, mission)
	if not order or order.kind ~= "NAVAL_SAR" or order.recoveryDone or order.fleetAssignedUid then return end
	if not Game.system or Game.InHyperspace() or not Game.player or not Game.player:exists() then return end
	if Game.player:GetFlightState() ~= "FLYING" then return end
	if Game.player.IsSupercruiseActive and Game.player:IsSupercruiseActive() then return end
	if not order.targetSystemPath or not Game.system.path or not Game.system.path:IsSameSystem(order.targetSystemPath) then
		return
	end

	local target = transientSarTargets[order.id]
	if target and (not target:exists()) then
		transientSarTargets[order.id] = nil
		target = nil
	end

	if not target and not order.sarSpawned then
		local nearestStation = Game.player:FindNearestTo("SPACESTATION")
		if nearestStation and nearestStation:exists() and Game.player:DistanceTo(nearestStation) <= 20000 then
			return
		end

		order.sarSpawned = true
		local label = (order.sarVariant == "CREW_POD") and "Stranded Naval Life Pod" or "Naval Black-Box Beacon"
		local tpl = MissionUtils.ShipTemplates.GenericMerchant:clone {
			label = label,
		}
		local okSpawn, ship = pcall(ShipBuilder.MakeShipNear, Game.player, tpl, 8, 4, 8)
		if okSpawn and ship and ship:exists() then
			pcall(function() ship:CancelAI() end)
			transientSarTargets[order.id] = ship
			target = ship
			Comms.ImportantMessage(
				string.format("Distress transponder acquired (%s) — close within 500 m to recover.", label),
				(order.factionName or "Naval") .. " SAR"
			)
		end
	end

	if target and target:exists() and Game.player:DistanceTo(target) <= 500 then
		if order.sarVariant == "CREW_POD" then
			local freeBerths = Passengers.CountFreeBerths(Game.player)
			if freeBerths < 1 then
				if not order.sarBerthWarned then
					order.sarBerthWarned = true
					Comms.ImportantMessage(
						"Cannot recover Stranded Naval Life Pod: at least 1 free passenger berth is required.",
						(order.factionName or "Naval") .. " SAR"
					)
				end
				return
			end
			order.passengerList = order.passengerList or {}
			local officer = Character.New({ title = "Stranded Naval Officer" })
			if Passengers.EmbarkPassenger(Game.player, officer) then
				table.insert(order.passengerList, officer)
			end
			if #order.passengerList < 1 then return end
			Comms.ImportantMessage(
				string.format("Stranded Naval Officer recovered aboard. Return to %s (%s).",
					order.targetStationName or "Command Port", order.targetSystemName or "System"),
				(order.factionName or "Naval") .. " SAR"
			)
		else
			Comms.ImportantMessage(
				string.format("Encrypted Black-Box Data Core recovered (0t). Return to %s (%s).",
					order.targetStationName or "Command Port", order.targetSystemName or "System"),
				(order.factionName or "Naval") .. " SAR"
			)
		end

		order.recoveryDone = true
		if mission then
			mission.recoveryDone = true
			mission.destination = order.targetStationPath or order.targetSystemPath
		end
		transientSarTargets[order.id] = nil
	end
end

-- Public API

function MilitaryOrders.GetState()
	local enlistedFaction = FactionRoles.GetActiveEnlistment()
	if not enlistedFaction then
		return {
			enlistedFaction = nil,
			mandatoryOrder = nil,
			activeOrders = {},
			standingOrders = {},
		}
	end

	checkOverdueOrders()
	if #standingOrders < MAX_STANDING_ORDERS then
		refreshStandingOrders(enlistedFaction, false)
	end
	issueMandatoryOrderIfDue()

	local activeList = {}
	for _, entry in pairs(activeOrders) do
		if entry.order then
			entry.order.distLy = distanceFromPlayerLy(entry.order.targetSystemPath)
			table.insert(activeList, entry.order)
		end
	end
	table.sort(activeList, function(a, b)
		if a.isMandatory ~= b.isMandatory then return a.isMandatory end
		return (a.due or 0) < (b.due or 0)
	end)

	if pendingMandatoryOrder then
		pendingMandatoryOrder.distLy = distanceFromPlayerLy(pendingMandatoryOrder.targetSystemPath)
	end
	for _, ord in ipairs(standingOrders) do
		ord.distLy = distanceFromPlayerLy(ord.targetSystemPath)
	end

	return {
		enlistedFaction = enlistedFaction,
		mandatoryOrder = (pendingMandatoryOrder and not pendingMandatoryOrder.accepted) and pendingMandatoryOrder or nil,
		activeOrders = activeList,
		standingOrders = standingOrders,
	}
end

function MilitaryOrders.RefreshOrders(force)
	local enlistedFaction = FactionRoles.GetActiveEnlistment()
	if not enlistedFaction then return false end
	checkOverdueOrders()
	refreshStandingOrders(enlistedFaction, force == true)
	issueMandatoryOrderIfDue()
	return true
end

function MilitaryOrders.AcceptOrder(orderId, opts)
	opts = opts or {}
	local forFleet = opts.forFleet == true
	local enlistedFaction = FactionRoles.GetActiveEnlistment()
	if not enlistedFaction then
		return false, "You are not actively enlisted in any military."
	end
	if activeOrders[orderId] then
		return false, "Order is already active."
	end

	local order = nil
	local standingIdx = nil
	if pendingMandatoryOrder and pendingMandatoryOrder.id == orderId then
		order = pendingMandatoryOrder
	else
		for i, ord in ipairs(standingOrders) do
			if ord.id == orderId then
				order = ord
				standingIdx = i
				break
			end
		end
	end

	if not order then
		return false, "Order not found or expired."
	end
	if (Game.time or 0) > order.due then
		checkOverdueOrders()
		return false, "Order deadline has already passed."
	end

	local cargoNote = ""
	if not forFleet then
		if order.kind == "FRONTLINE_SUPPLY" or order.kind == "DISASTER_RELIEF" then
			local st = Game.player and Game.player:GetDockedWith()
			if st and not FrontlineCommon.IsPrisonStationPath(st.path) and getPlayerFreeCargo() >= order.amount then
				local loadedOk, loadMsg = tryLoadSupplyCargo(order, nil)
				if loadedOk then
					cargoNote = " " .. loadMsg
				end
			else
				local comm = Commodities[order.cargoName]
				local cname = comm and comm:GetName() or order.cargoName
				cargoNote = string.format(" Deliver %dt of %s (or load requisition cargo at any friendly port via Missions).", order.amount, cname)
			end
		elseif order.kind == "GARRISON_EVAC" then
			local freeBerths = Game.player and Passengers.CountFreeBerths(Game.player) or 0
			if freeBerths < (order.passengersRequired or 1) then
				return false, string.format("Insufficient passenger berths (%d required, %d available).", order.passengersRequired or 1, freeBerths)
			end
			local st = Game.player and Game.player:GetDockedWith()
			if st and order.originStationPath and st.path == order.originStationPath then
				order.passengerList = {}
				for i = 1, order.passengersRequired do
					local pax = Character.New({ title = "Naval Personnel" })
					if Passengers.EmbarkPassenger(Game.player, pax) then
						table.insert(order.passengerList, pax)
					end
				end
				order.pickupDone = (#order.passengerList >= order.passengersRequired)
			end
		elseif order.kind == "NAVAL_SAR" and order.sarVariant == "CREW_POD" then
			local freeBerths = Game.player and Passengers.CountFreeBerths(Game.player) or 0
			if freeBerths < 1 then
				return false, "At least 1 free passenger berth is required to recover a stranded naval crew pod."
			end
		end
	end

	local initialDest = order.targetStationPath or order.targetSystemPath
	if order.kind == "GARRISON_EVAC" and not order.pickupDone and order.originStationPath then
		initialDest = order.originStationPath
	elseif order.kind == "FRONTIER_PATROL" or (order.kind == "NAVAL_SAR" and not order.recoveryDone) then
		initialDest = order.targetSystemPath
	end

	local client = Character.New({ title = (order.factionName or "Naval") .. " Command" })
	local mission = Mission.New({
		type               = "MilitaryOrder",
		orderId            = order.id,
		orderKind          = order.kind,
		client             = client,
		destination        = initialDest,
		factionName        = order.factionName,
		due                = order.due,
		reward             = order.reward,
		status             = "ACTIVE",
		targetSystemPath   = order.targetSystemPath,
		targetStationPath  = order.targetStationPath,
		originStationPath  = order.originStationPath,
		targetSystemName   = order.targetSystemName,
		cargoName          = order.cargoName,
		amount             = order.amount,
		cargoLoaded        = order.cargoLoaded,
		passengersRequired = order.passengersRequired,
		sarVariant         = order.sarVariant,
		crisisDelta        = order.crisisDelta,
		militaryXP         = order.militaryXP,
		standingDelta      = order.standingDelta,
		isMandatory        = order.isMandatory,
		pickupDone         = order.pickupDone,
		recoveryDone       = order.recoveryDone,
	})

	order.accepted = true
	order.status = "ACTIVE"
	activeOrders[order.id] = { order = order, mission = mission }

	if standingIdx then
		table.remove(standingOrders, standingIdx)
		if not forFleet then
			refreshStandingOrders(enlistedFaction, false)
		end
	end

	return true, string.format("Order accepted: %s.%s", order.title, cargoNote)
end

function MilitaryOrders.DeclineMandatoryOrder(orderId)
	if not pendingMandatoryOrder or pendingMandatoryOrder.id ~= orderId then
		return false, "No matching pending mandatory order."
	end
	local _, msg = handleMandatoryFailure(pendingMandatoryOrder, "Declined mandatory Naval Command order: " .. pendingMandatoryOrder.title)
	return true, msg
end

function MilitaryOrders.PlotOrderDestination(orderId)
	local order = nil
	if pendingMandatoryOrder and pendingMandatoryOrder.id == orderId then
		order = pendingMandatoryOrder
	elseif activeOrders[orderId] then
		order = activeOrders[orderId].order
	else
		for _, ord in ipairs(standingOrders) do
			if ord.id == orderId then
				order = ord
				break
			end
		end
	end
	if not order then return false, "Order not found." end

	local targetPath = order.targetSystemPath
	if order.kind == "GARRISON_EVAC" and not order.pickupDone and order.originStationPath then
		targetPath = order.originStationPath:SystemOnly()
	elseif targetPath and targetPath.SystemOnly then
		targetPath = targetPath:SystemOnly()
	end
	if not targetPath then return false, "Target coordinates unavailable." end

	if Game.sectorView and Game.sectorView.SetHyperspaceTarget then
		Game.sectorView:SetHyperspaceTarget(targetPath)
	elseif Game.player and Game.player.SetHyperspaceTarget then
		Game.player:SetHyperspaceTarget(targetPath)
	else
		return false, "Navigation computer unavailable."
	end
	return true, string.format("Hyperspace destination plotted: %s.", order.targetSystemName)
end

local function findOrderAnywhere(orderId)
	if pendingMandatoryOrder and pendingMandatoryOrder.id == orderId then
		return pendingMandatoryOrder, "MANDATORY"
	elseif activeOrders[orderId] then
		return activeOrders[orderId].order, "ACTIVE"
	else
		for _, ord in ipairs(standingOrders) do
			if ord.id == orderId then
				return ord, "STANDING"
			end
		end
	end
	return nil, nil
end

function MilitaryOrders.GetEligibleFleetShips(orderId)
	local order = findOrderAnywhere(orderId)
	if not order or order.fleetAssignedUid then
		return {}
	end
	if (order.kind == "GARRISON_EVAC" and order.pickupDone)
		or (order.kind == "NAVAL_SAR" and order.recoveryDone) then
		return {}
	end

	local okPF, PlayerFleet = pcall(require, 'modules.PlayerFleet.PlayerFleet')
	if not (okPF and PlayerFleet and PlayerFleet.GetShips) then
		return {}
	end

	local ships = PlayerFleet.GetShips() or {}
	local out = {}
	for _, entry in ipairs(ships) do
		if entry.captain and entry.order ~= "MISSION" and entry.status ~= "DESTROYED" then
			local eligible = true
			local note = "Ready"

			local destPath = order.targetStationPath or order.targetSystemPath
			local crossSys = true
			if entry.locationPath and destPath and entry.locationPath.IsSameSystem then
				local sameTarget = entry.locationPath:IsSameSystem(destPath)
				local sameOrigin = (order.kind ~= "GARRISON_EVAC") or (not order.originStationPath) or entry.locationPath:IsSameSystem(order.originStationPath)
				crossSys = not (sameTarget and sameOrigin)
			end
			if crossSys and PlayerFleet.HasHyperdrive and not PlayerFleet.HasHyperdrive(entry) then
				eligible = false
			end

			if eligible and (order.kind == "FRONTLINE_SUPPLY" or order.kind == "DISASTER_RELIEF") then
				local needed = order.amount or 0
				local held = (order.cargoName and entry.cargo and entry.cargo[order.cargoName]) or 0
				local free = PlayerFleet.GetCargoFree and PlayerFleet.GetCargoFree(entry) or 0
				if (held + free) < needed then
					eligible = false
				end
			elseif eligible and order.kind == "GARRISON_EVAC" then
				local neededBerths = order.passengersRequired or 1
				local cap = PlayerFleet.GetPassengerCap and PlayerFleet.GetPassengerCap(entry) or 0
				if cap < neededBerths then
					eligible = false
				end
			elseif eligible and order.kind == "NAVAL_SAR" and order.sarVariant == "CREW_POD" then
				local cap = PlayerFleet.GetPassengerCap and PlayerFleet.GetPassengerCap(entry) or 0
				if cap < 1 then
					eligible = false
				end
			elseif eligible and order.kind == "FRONTIER_PATROL" then
				if PlayerFleet.GetShipCombatScore and PlayerFleet.GetShipCombatScore(entry) < 20 then
					note = "Low firepower (risky)"
				end
			end

			if eligible then
				table.insert(out, {
					uid = entry.uid,
					shipName = entry.shipName,
					shipType = entry.shipType,
					locationName = entry.locationName or "Docked",
					note = note,
				})
			end
		end
	end
	return out
end

function MilitaryOrders.AssignOrderToFleet(orderId, shipUid)
	local okPF, PlayerFleet = pcall(require, 'modules.PlayerFleet.PlayerFleet')
	if not (okPF and PlayerFleet and PlayerFleet.AssignMission) then
		return false, "Fleet Command system unavailable."
	end

	local order, sourceKind = findOrderAnywhere(orderId)
	if not order then
		return false, "Order not found or expired."
	end

	local autoAccepted = false
	if sourceKind ~= "ACTIVE" then
		local accOk, accMsg = MilitaryOrders.AcceptOrder(orderId, { forFleet = true })
		if not accOk then
			return false, accMsg
		end
		autoAccepted = true
	end

	local entry = activeOrders[orderId]
	if not entry or not entry.mission then
		return false, "Failed to initialize mission record."
	end

	local assignOk, assignMsg = PlayerFleet.AssignMission(shipUid, entry.mission)
	if not assignOk then
		if autoAccepted then
			if entry.mission then
				entry.mission.status = "CANCELLED"
				local okFL, FlightLog = pcall(require, 'modules.FlightLog.FlightLog')
				if okFL and FlightLog and FlightLog.RemoveMissionEntry then
					FlightLog.RemoveMissionEntry(entry.mission)
				end
				entry.mission:Remove("CANCELLED")
			end
			activeOrders[orderId] = nil
			order.accepted = false
			order.status = "PENDING"
			if sourceKind == "STANDING" then
				table.insert(standingOrders, 1, order)
			end
		end
		return false, assignMsg or "Failed to assign order to fleet ship."
	end

	entry.order.fleetAssignedUid = shipUid
	entry.order.fleetAssignedName = entry.mission.fleetAssignedName
	entry.order.cargoLoaded = entry.mission.cargoLoaded
	if autoAccepted and sourceKind == "STANDING" then
		local enlisted = FactionRoles.GetActiveEnlistment()
		if enlisted then
			refreshStandingOrders(enlisted, false)
		end
	end

	return true, assignMsg
end

function MilitaryOrders.CompleteDelegatedOrder(orderId, shipName)
	local entry = activeOrders[orderId]
	if not entry or not entry.order then
		return false
	end
	local order = entry.order
	local xp = math.floor((order.militaryXP or 35) * 0.65 + 0.5)

	FrontlineCommon.RecordFrontlineContribution({
		systemName    = order.targetSystemName,
		factionName   = order.factionName,
		crisisDelta   = order.crisisDelta or 0,
		militaryXP    = xp,
		commendations = 1,
		standingDelta = order.standingDelta or 3,
		reason        = string.format("Fleet vessel %s completed Naval Command order: %s", shipName or "Escort", order.title),
		logTitle      = nil,
		reward        = 0,
	})

	Comms.ImportantMessage(
		string.format("Fleet Command: %s completed %s (+%d military XP).",
			shipName or "Assigned vessel", order.title, xp),
		(order.factionName or "Naval") .. " Command"
	)

	activeOrders[orderId] = nil
	transientSarTargets[orderId] = nil
	if pendingMandatoryOrder and pendingMandatoryOrder.id == orderId then
		pendingMandatoryOrder = nil
	end
	if order.isMandatory then
		nextMandatoryOrderAt = (Game.time or 0) + Engine.rand:Integer(10, 18) * DAYS
	end
	return true
end

function MilitaryOrders.FailDelegatedOrder(orderId, reason)
	local entry = activeOrders[orderId]
	if not entry or not entry.order then
		return false
	end
	local order = entry.order
	transientSarTargets[orderId] = nil
	if order.isMandatory then
		handleMandatoryFailure(order, reason or ("Fleet vessel failed mandatory order: " .. order.title))
	else
		if entry.mission then
			entry.mission.status = "FAILED"
			entry.mission:Remove()
		end
		activeOrders[orderId] = nil
		FactionStanding.ApplyMissionOutcome(order.factionName, -2, nil, reason or "Delegated Naval Command order failed")
		Comms.ImportantMessage(
			string.format("Delegated standing order failed: %s.", order.title),
			(order.factionName or "Naval") .. " Command"
		)
	end
	return true
end

-- Event Handlers

local function onPlayerDocked(player, station)
	if not player or not player:IsPlayer() or not station then return end
	checkOverdueOrders()

	local cargoMgr = player:GetComponent('CargoManager')
	local completedList = {}

	for id, entry in pairs(activeOrders) do
		local ord = entry.order
		local mission = entry.mission
		if ord and (not ord.fleetAssignedUid) and (Game.time or 0) <= ord.due then
			if ord.kind == "GARRISON_COURIER" then
				if ord.targetStationPath and station.path == ord.targetStationPath then
					table.insert(completedList, id)
				end

			elseif ord.kind == "FRONTLINE_SUPPLY" or ord.kind == "DISASTER_RELIEF" then
				if ord.targetStationPath and station.path == ord.targetStationPath then
					local comm = Commodities[ord.cargoName]
					local aboard = (comm and cargoMgr) and cargoMgr:CountCommodity(comm) or 0
					if aboard >= (ord.amount or 0) then
						cargoMgr:RemoveCommodity(comm, ord.amount)
						table.insert(completedList, id)
					else
						Comms.ImportantMessage(
							string.format("Cannot finalize supply delivery: %dt of %s required (%dt aboard).",
								ord.amount, comm and comm:GetName() or ord.cargoName, aboard),
							(ord.factionName or "Naval") .. " Command"
						)
					end
				end

			elseif ord.kind == "GARRISON_EVAC" then
				if not ord.pickupDone and ord.originStationPath and station.path == ord.originStationPath then
					local freeBerths = Passengers.CountFreeBerths(player)
					if freeBerths >= (ord.passengersRequired or 1) then
						ord.passengerList = {}
						for _ = 1, (ord.passengersRequired or 1) do
							local pax = Character.New({ title = "Naval Personnel" })
							if Passengers.EmbarkPassenger(player, pax) then
								table.insert(ord.passengerList, pax)
							end
						end
						if #ord.passengerList >= (ord.passengersRequired or 1) then
							ord.pickupDone = true
							if mission then
								mission.pickupDone = true
								mission.destination = ord.targetStationPath
							end
							Comms.ImportantMessage(
								string.format("Personnel embarked (%d). Proceed to %s (%s).",
									#ord.passengerList, ord.targetStationName, ord.targetSystemName),
								(ord.factionName or "Naval") .. " Command"
							)
						end
					else
						Comms.ImportantMessage(
							string.format("Need %d free passenger berths to embark extraction personnel.", ord.passengersRequired or 1),
							(ord.factionName or "Naval") .. " Command"
						)
					end
				elseif ord.pickupDone and ord.targetStationPath and station.path == ord.targetStationPath then
					for _, pax in ipairs(ord.passengerList or {}) do
						pcall(Passengers.DisembarkPassenger, player, pax)
					end
					table.insert(completedList, id)
				end

			elseif ord.kind == "FRONTIER_PATROL" then
				if (ord.killsDone or 0) >= (ord.killsRequired or 1) then
					local inTargetSys = ord.targetSystemPath and Game.system and Game.system.path and Game.system.path:IsSameSystem(ord.targetSystemPath)
					local atFactionStation = Game.system and Game.system.faction and Game.system.faction.name == ord.factionName
					if inTargetSys or atFactionStation then
						table.insert(completedList, id)
					end
				end

			elseif ord.kind == "NAVAL_SAR" then
				if ord.recoveryDone then
					local inTargetSys = ord.targetSystemPath and Game.system and Game.system.path and Game.system.path:IsSameSystem(ord.targetSystemPath)
					local atFactionStation = Game.system and Game.system.faction and Game.system.faction.name == ord.factionName
					if inTargetSys or atFactionStation then
						for _, pax in ipairs(ord.passengerList or {}) do
							pcall(Passengers.DisembarkPassenger, player, pax)
						end
						table.insert(completedList, id)
					end
				end
			end
		end
	end

	for _, id in ipairs(completedList) do
		local entry = activeOrders[id]
		if entry then
			completeOrder(entry.order, entry.mission)
		end
	end

	local enlisted = FactionRoles.GetActiveEnlistment()
	if enlisted then
		refreshStandingOrders(enlisted, false)
		issueMandatoryOrderIfDue()
	end
end

local function onShipDestroyed(ship, attacker)
	if not ship then return end
	local isTransient = transientPatrolShips[ship] == true
	transientPatrolShips[ship] = nil

	if not isPlayerOrAlliedEscort(attacker) then return end
	if not Game.system or not Game.system.path then return end

	local isWanted = ship.IsWanted and ship:IsWanted() or false
	local okCZ, FrontlineCZ = pcall(require, 'modules.FrontlineSupport.FrontlineCombatZones')
	local isCZHostile = okCZ and FrontlineCZ and FrontlineCZ.IsHostileTarget and FrontlineCZ.IsHostileTarget(ship)

	if not (isTransient or isWanted or isCZHostile) then return end

	for _, entry in pairs(activeOrders) do
		local ord = entry.order
		if ord and (not ord.fleetAssignedUid) and ord.kind == "FRONTIER_PATROL" and (ord.killsDone or 0) < (ord.killsRequired or 1) then
			if ord.targetSystemPath and Game.system.path:IsSameSystem(ord.targetSystemPath) then
				ord.killsDone = (ord.killsDone or 0) + 1
				if ord.killsDone >= (ord.killsRequired or 1) then
					if entry.mission then
						entry.mission.destination = ord.targetStationPath
					end
					Comms.ImportantMessage(
						string.format("Patrol quota met (%d/%d). Dock at %s (%s) to file patrol telemetry.",
							ord.killsDone, ord.killsRequired, ord.targetStationName, ord.targetSystemName),
						(ord.factionName or "Naval") .. " Command"
					)
				else
					Comms.Message(
						string.format("Patrol kill confirmed (%d/%d).", ord.killsDone, ord.killsRequired),
						(ord.factionName or "Naval") .. " Command"
					)
				end
			end
		end
	end
end

local function ensurePoller()
	if pollerActive then return end
	pollerActive = true
	Timer:CallEvery(3, function()
		if not Game.player then
			pollerActive = false
			return true
		end
		if Game.InHyperspace and Game.InHyperspace() then
			return false
		end
		checkOverdueOrders()
		for _, entry in pairs(activeOrders) do
			if entry.order then
				if entry.order.kind == "FRONTIER_PATROL" then
					trySpawnPatrolRaidersForOrder(entry.order)
				elseif entry.order.kind == "NAVAL_SAR" then
					trySpawnAndCheckSarForOrder(entry.order, entry.mission)
				end
			end
		end
		return false
	end)
end

Event.Register("onEnlistmentChanged", function(factionName, enlisted)
	transientPatrolShips = {}
	transientSarTargets = {}
	if not enlisted then
		pendingMandatoryOrder = nil
		standingOrders = {}
		nextMandatoryOrderAt = 0
		for id, entry in pairs(activeOrders) do
			if entry.order and (entry.order.kind == "GARRISON_EVAC" or entry.order.kind == "NAVAL_SAR") and entry.order.passengerList and Game.player then
				for _, pax in ipairs(entry.order.passengerList) do
					pcall(Passengers.DisembarkPassenger, Game.player, pax)
				end
			end
			if entry.mission then
				entry.mission.status = "CANCELLED"
				entry.mission:Remove()
			end
			activeOrders[id] = nil
		end
		return
	end

	nextMandatoryOrderAt = 0
	refreshStandingOrders(factionName, true)
	issueMandatoryOrderIfDue()
end)

Event.Register("onEnterSystem", function()
	transientPatrolShips = {}
	transientSarTargets = {}
	for _, entry in pairs(activeOrders) do
		if entry.order and entry.order.kind == "NAVAL_SAR" and not entry.order.recoveryDone then
			entry.order.sarSpawned = false
		end
	end
	checkOverdueOrders()
	local enlisted = FactionRoles.GetActiveEnlistment()
	if enlisted then
		issueMandatoryOrderIfDue()
	end
end)

Event.Register("onPlayerDocked", onPlayerDocked)
Event.Register("onShipDestroyed", onShipDestroyed)

Event.Register("onGameStart", function()
	transientPatrolShips = {}
	transientSarTargets = {}
	if loaded_data then
		pendingMandatoryOrder = loaded_data.pendingMandatoryOrder
		standingOrders = loaded_data.standingOrders or {}
		activeOrders = loaded_data.activeOrders or {}
		nextMandatoryOrderAt = loaded_data.nextMandatoryOrderAt or 0
		lastStandingRefreshAt = loaded_data.lastStandingRefreshAt or 0
		orderCounter = loaded_data.orderCounter or 0
		loaded_data = nil
	else
		pendingMandatoryOrder = nil
		standingOrders = {}
		activeOrders = {}
		nextMandatoryOrderAt = 0
		lastStandingRefreshAt = 0
		orderCounter = 0
	end

	local enlisted = FactionRoles.GetActiveEnlistment()
	if enlisted then
		refreshStandingOrders(enlisted, false)
		issueMandatoryOrderIfDue()
	end
	ensurePoller()
end)

Event.Register("onGameEnd", function()
	pendingMandatoryOrder = nil
	standingOrders = {}
	activeOrders = {}
	nextMandatoryOrderAt = 0
	lastStandingRefreshAt = 0
	orderCounter = 0
	pollerActive = false
	transientPatrolShips = {}
	transientSarTargets = {}
	loaded_data = nil
end)

Mission.RegisterType("MilitaryOrder", "Naval Command Order", buildMissionDescription)

Serializer:Register("MilitaryOrdersDB", function()
	return {
		pendingMandatoryOrder = pendingMandatoryOrder,
		standingOrders = standingOrders,
		activeOrders = activeOrders,
		nextMandatoryOrderAt = nextMandatoryOrderAt,
		lastStandingRefreshAt = lastStandingRefreshAt,
		orderCounter = orderCounter,
	}
end, function(data)
	loaded_data = data
end)

return MilitaryOrders
