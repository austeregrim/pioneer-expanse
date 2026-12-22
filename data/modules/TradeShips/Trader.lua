-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Commodities = require 'Commodities'
local Engine = require 'Engine'
local Game = require 'Game'
local HullConfig  = require 'HullConfig'
local Ship = require 'Ship'
local Space = require 'Space'
local Timer = require 'Timer'

local utils       = require 'utils'

local ShipBuilder  = require 'modules.MissionUtils.ShipBuilder'
local OutfitRules  = ShipBuilder.OutfitRules
local ShipRegistry = require 'modules.ShipRegistry.ShipRegistry'

local Core = require 'modules.TradeShips.Core'

local ECMRule = {
	slot = "utility",
	filter = "utility.ecm",
	limit = 1,
}

local TraderTemplate = ShipBuilder.Template:clone {
	rules = {
		OutfitRules.DefaultHyperdrive,
		OutfitRules.DefaultAtmoShield,
		OutfitRules.DefaultAutopilot,
		OutfitRules.DefaultRadar,
		{ equip = "misc.cargo_life_support" },
		-- Defensive equipment is applied based on system lawlessness and a little luck
		utils.mixin(OutfitRules.EasyWeapon, { randomChance = 0.8 }),
		{
			slot = "weapon.mining",
			filter = "weapon.energy.mining",
			limit = 2,
			randomChance = 1.0,
		},
		utils.mixin(OutfitRules.DefaultShieldGen, { limit = 2, randomChance = 1.0 }),
		utils.mixin(OutfitRules.DefaultShieldBooster, { randomChance = 0.4 }),
		-- ECM can't be used by NPC ships... yet
		utils.mixin(ECMRule, { maxSize = 2, randomChance = 0.3 }),
		-- Basic ECM is more prevalent than advanced ECM
		utils.mixin(ECMRule, { maxSize = 1, randomChance = 0.8 }),
		-- Extremely rare to have one of these onboard
		{
			slot = "hull",
			filter = "hull.autorepair",
			limit = 1,
			randomChance = 0.2
		}
	}
}

local Trader = {}
-- this module contains functions that work for single traders

Trader.addEquip = function (ship)
	assert(ship.usedCargo == 0, "equipment is only installed on an empty ship")
	local shipId = ship.shipId

	-- Compute a random modifier for more advanced equipment from lawlessness
	local lawlessness = Game.system.lawlessness
	local randomMod = 0.1 + lawlessness * 0.9

	local hullConfig = HullConfig.GetHullConfig(shipId)
	assert(hullConfig, "Can't find hull config for shipId " .. shipId)

	local existingLabel = ship:GetLabel()
	local preserveLabel = (existingLabel and existingLabel ~= "" and existingLabel ~= "UNLABELED_SHIP") and existingLabel or "UNLABELED_SHIP"
	local template = TraderTemplate:clone {
		randomModifier = randomMod,
		label = preserveLabel,
	}

	local hullThreat = ShipBuilder.GetHullThreat(shipId).total

	-- TODO: Dummy threat value since we're not using it to select hulls
	local plan = ShipBuilder.MakePlan(template, hullConfig, hullThreat + 50 * randomMod)
	assert(plan, "Couldn't make an equipment plan for trader " .. shipId)

	ShipBuilder.ApplyPlan(ship, plan)
end

Trader.addCargo = function (ship, direction)
	---@type CargoManager
	local cargoMgr = ship:GetComponent('CargoManager')

	local total = 0
	local empty_space = cargoMgr:GetFreeSpace()
	local size_factor = empty_space / 20
	local ship_cargo = {}

	local cargoTypes = direction == 'import' and Core.params.imports or Core.params.exports

	if #cargoTypes == 1 then
		total = cargoMgr:AddCommodity(cargoTypes[1], empty_space)
		ship_cargo[cargoTypes[1]] = total
	elseif #cargoTypes > 1 then

		-- happens if there was very little space left to begin with (eg small
		-- ship with lots of equipment). if we let it through then we end up
		-- trying to add 0 cargo forever
		if size_factor < 1 then
			if Core.ships[ship] then
				Core.ships[ship]['cargo'] = ship_cargo
			end
			return 0
		end

		while total < empty_space do
			-- get random for direction
			local cargo_type = cargoTypes[Engine.rand:Integer(1, #cargoTypes)]

			-- amount based on price and size of ship
			local num = math.abs(Game.system:GetCommodityBasePriceAlterations(cargo_type.name)) * size_factor
			num = Engine.rand:Integer(num, num * 2)

			local added = math.min(num, empty_space - total)
			cargoMgr:AddCommodity(cargo_type, added)

			if ship_cargo[cargo_type] == nil then
				ship_cargo[cargo_type] = added
			else
				ship_cargo[cargo_type] = ship_cargo[cargo_type] + added
			end
			total = total + added
		end
	end
	if Core.ships[ship] then
		Core.ships[ship]['cargo'] = ship_cargo
	end
	-- if the table for direction was empty then cargo is empty and total is 0
	return total
end

Trader.addCorridorCargo = function (ship, commodityId, maxUnits)
	if not ship or not ship:exists() or not commodityId then return 0 end
	local comm = Commodities[commodityId]
	if not comm then return 0 end
	---@type CargoManager
	local cargoMgr = ship:GetComponent('CargoManager')
	if not cargoMgr then return 0 end
	local empty_space = cargoMgr:GetFreeSpace()
	local unitMass = comm.mass or 1
	local capUnits = math.floor(empty_space / unitMass)
	local targetUnits = math.min(capUnits, math.max(0, math.floor(maxUnits or capUnits)))
	local added = 0
	if targetUnits > 0 and cargoMgr:AddCommodity(comm, targetUnits) then
		added = targetUnits
	end
	if Core.ships[ship] then
		Core.ships[ship]['cargo'] = added > 0 and { [comm] = added } or {}
	end
	return added
end

Trader.doOrbit = function (ship)
	local trader = Core.ships[ship]
	local sbody = trader.starport.path:GetSystemBody()
	if sbody and sbody.type == 'STARPORT_ORBITAL' and trader.starport and trader.starport:exists() then
		ship:AIEnterLowOrbit(trader.starport)
		trader['status'] = 'orbit'
		Core.log:add(ship, 'Ordering orbit near '..trader.starport.label)
		return
	end
	local body = Space.GetBody(sbody.parent.index)
	ship:AIEnterLowOrbit(body)
	trader['status'] = 'orbit'
	Core.log:add(ship, 'Ordering orbit of '..body.label)
end

local nearbySystemsCache = { sysKey = nil, byRange = {} }

local function getCachedNearbySystems(rangeLy)
	if not Game.system or not Game.system.path then return {} end
	local p = Game.system.path
	local curKey = string.format("%d,%d,%d,%d", p.sectorX or 0, p.sectorY or 0, p.sectorZ or 0, p.systemIndex or 0)
	if nearbySystemsCache.sysKey ~= curKey then
		nearbySystemsCache.sysKey = curKey
		nearbySystemsCache.byRange = {}
	end
	local rKey = math.floor((tonumber(rangeLy) or 0) + 0.5)
	local cached = nearbySystemsCache.byRange[rKey]
	if cached then
		return cached
	end
	local systems = Game.system:GetNearbySystems(rangeLy) or {}
	nearbySystemsCache.byRange[rKey] = systems
	return systems
end

local getSystem = function (ship)
	local drive = ship:GetInstalledHyperdrive()
	if not drive then return nil end
	local max_range = drive:GetMaximumRange(ship)
	max_range = math.min(max_range, 30)

	local trader = Core.ships[ship]
	if trader and trader.tradeCorridor and trader.tradeCorridor.kind == 'export' and trader.tradeCorridor.toPath then
		local toPath = trader.tradeCorridor.toPath
		local okSys, toSys = pcall(function() return toPath:GetStarSystem() end)
		if okSys and toSys and Game.system and toSys.path ~= Game.system.path then
			local okD, distLy = pcall(function() return Game.system.path:DistanceTo(toSys.path) end)
			if okD and distLy and distLy <= max_range then
				return toPath
			end
		end
	end

	local min_range = max_range / 2;
	local systems_half_range = getCachedNearbySystems(min_range)
	local systems_in_range = systems_half_range
	if #systems_in_range == 0 then
		systems_in_range = getCachedNearbySystems(max_range)
	end
	if #systems_in_range == 0 then
		return nil end
	if #systems_in_range == 1 then
		return systems_in_range[1].path
	end

	local target_system = nil
	local best_prices = 0

	-- find best system for cargo
	for _, next_system in ipairs(systems_in_range) do
		if #next_system:GetStationPaths() > 0 then
			local next_prices = 0
			---@type CargoManager
			local cargoMgr = ship:GetComponent('CargoManager')

			for name, info in pairs(cargoMgr.commodities) do
				next_prices = next_prices + (next_system:GetCommodityBasePriceAlterations(name) * info.count)
			end

			if next_prices > best_prices then
				target_system, best_prices = next_system, next_prices
			end
		end
	end

	if target_system == nil then
		-- pick a random system as fallback
		target_system = systems_in_range[Engine.rand:Integer(1, #systems_in_range)]

		if #systems_half_range > 1 then
			target_system = systems_half_range[Engine.rand:Integer(1, #systems_half_range)]
		end
	end

	-- pick a random starport, if there are any, so the game can simulate
	-- travel to it if player arrives after (see Space::DoHyperspaceTo)
	local target_starport_paths = target_system:GetStationPaths()
	if #target_starport_paths > 0 then
		return target_starport_paths[Engine.rand:Integer(1, #target_starport_paths)]
	end

	return target_system.path
end

local jumpToSystem = function (ship, target_path)
	if target_path == nil then return nil end

	local status, _, duration = ship:HyperjumpTo(target_path)

	if status ~= 'OK' then
		Core.log:add(ship, 'jump status is not OK: ' .. status)
		return status
	end

	-- update table for ship
	Core.ships[ship]['status'] = 'hyperspace_out'
	Core.ships[ship]['starport'] = nil
	Core.ships[ship]['dest_time'] = Game.time + duration
	Core.ships[ship]['jump_time'] = Game.time
	Core.ships[ship]['dest_path'] = target_path
	Core.ships[ship]['from_path'] = Game.system.path
	return status
end

Trader.getSystemAndJump = function (ship)
	if not Core.ships[ship] then return nil end
	return jumpToSystem(ship, getSystem(ship))
end

local function canAtmo(ship)
	return (ship["atmo_shield_cap"] or 0) > 0
end

local THRUSTER_UP = Engine.GetEnumValue('ShipTypeThruster', 'UP')

Trader.isStarportAcceptableForShip = function(starport, ship)
	if not starport or not starport:exists() then return false end
	if starport.type == 'STARPORT_ORBITAL' then return true end
	local sbody = starport.path and starport.path:GetSystemBody()
	local parent = sbody and sbody.parent
	if not parent then return false end
	local bellyThrust = ship:GetThrusterAcceleration(THRUSTER_UP)
	if bellyThrust <= (parent.gravity or 0) * 1.05 then return false end
	if parent.hasAtmosphere then
		if not canAtmo(ship) then return false end
		local pressLimit = ship.GetAtmosphericPressureLimit and ship:GetAtmosphericPressureLimit() or 1.0
		if (parent.surfacePressure or 0) > pressLimit * 0.98 then return false end
	end
	return true
end

Trader.getNearestOrbitalStarport = function(ship, exclude)
	local routes = Core.params and Core.params.local_routes and Core.params.local_routes[ship.shipId]
	local bestPort, bestDist
	if routes and #routes > 0 then
		for i = 1, #routes do
			local cand = routes[i].to
			if cand and cand ~= exclude and cand:exists() and cand.type == 'STARPORT_ORBITAL' and Trader.isStarportAcceptableForShip(cand, ship) then
				local d = ship:DistanceTo(cand)
				if not bestDist or d < bestDist then
					bestPort, bestDist = cand, d
				end
			end
		end
		return bestPort
	end

	local ports = Core.params and Core.params.ports
	if not ports or #ports == 0 then return nil end
	for i = 1, #ports do
		local cand = ports[i]
		if cand and cand ~= exclude and cand:exists() and cand.type == 'STARPORT_ORBITAL' and Trader.isStarportAcceptableForShip(cand, ship) then
			local d = ship:DistanceTo(cand)
			if not bestDist or d < bestDist then
				bestPort, bestDist = cand, d
			end
		end
	end
	return bestPort
end

Trader.getNearestStarport = function(ship, current)
	-- get all available routes for this model of ship
	local routes = Core.params and Core.params.local_routes and Core.params.local_routes[ship.shipId]
	local starport, distance
	if routes and #routes > 0 then
		-- Find the nearest starport that we can land at (other than current)
		for i = 1, #routes do
			local next_starport = routes[i].to
			if next_starport ~= current then
				local next_distance = ship:DistanceTo(next_starport)
				if Trader.isStarportAcceptableForShip(next_starport, ship) and ((starport == nil) or (next_distance < distance)) then
					starport, distance = next_starport, next_distance
				end
			end
		end
		return starport or current
	end

	local ports = Core.params and Core.params.ports
	if not ports or #ports == 0 then return current end
	for i = 1, #ports do
		local next_starport = ports[i]
		if next_starport ~= current and next_starport:exists() then
			local next_distance = ship:DistanceTo(next_starport)
			if Trader.isStarportAcceptableForShip(next_starport, ship) and ((starport == nil) or (next_distance < distance)) then
				starport, distance = next_starport, next_distance
			end
		end
	end
	return starport or current
end

-- Add fuel to the ship's hyperdrive
---@param ship Ship
---@param deducted number? Amount of fuel to leave empty in the drive
Trader.addHyperdriveFuel = function (ship, deducted)
	local drive = ship:GetInstalledHyperdrive()

	-- a drive must be installed
	if not drive then
		Core.log:add(ship, 'Ship has no drive!')
		return nil
	end

	-- fill the drive completely, less the amount that should be deducted
	drive:SetFuel(ship, math.max(0, drive:GetMaxFuel() - (deducted or 0)))
end

Trader.checkDistBetweenStarport = function (ship)
	local trader = Core.ships[ship]
	if not trader then return nil end
	local distance
	if trader.starport.type == "STARPORT_ORBITAL" then
		distance = ship:DistanceTo(trader.starport)
	else
		local stationsParent = trader.starport:GetSystemBody().parent.body
		distance = ship:GetAltitudeRelTo(stationsParent)
	end
	return distance >= trader.hyperjumpDist
end

-- Compute realistic variable turnaround or hangar stow plan based on cargo load,
-- repairs, pad congestion, and whether this starport is the vessel's home port.
Trader.computeStationDwellPlan = function(ship, starport, unloadedTons, damageFrac, rec, isInitialSpawn)
	unloadedTons = unloadedTons or 0
	damageFrac = damageFrac or 0
	local cargoSec = math.clamp(22.0 + unloadedTons * 0.85, 22.0, 120.0)
	local repairSec = (damageFrac > 0.001) and (45.0 + damageFrac * 180.0) or 0.0
	local prepSec = cargoSec + repairSec

	local stationIdx = starport and starport.path and starport.path.bodyIndex or nil
	local isHomePort = rec and stationIdx and rec.homeStationBodyIdx == stationIdx
	local numDocks = (starport and starport.numDocks) or 4
	local freeDocks = (starport and starport.freeDocks) or numDocks
	local occupancy = (numDocks > 0) and (1.0 - (freeDocks / numDocks)) or 0.0

	local roll = Engine.rand:Number(1)
	local hangarThreshold = isHomePort and 0.38 or 0.26
	if isInitialSpawn and occupancy < 0.50 then
		hangarThreshold = isHomePort and 0.28 or 0.20
	elseif occupancy >= 0.65 then
		hangarThreshold = math.max(hangarThreshold, 0.62)
	end

	if roll < hangarThreshold then
		local isLongLayover = (isHomePort and Engine.rand:Number(1) < 0.22) or (Engine.rand:Number(1) < 0.12)
		local hangarDur = isLongLayover and Engine.rand:Number(480, 1500) or Engine.rand:Number(110, 360)
		local padSec = isInitialSpawn and Engine.rand:Number(18, 60) or (math.min(prepSec, 85.0) + Engine.rand:Number(12, 32))
		return { action = 'hangar', padDuration = padSec, hangarDuration = hangarDur }
	elseif roll < hangarThreshold + ((1.0 - hangarThreshold) * 0.55) then
		local padSec = isInitialSpawn and Engine.rand:Number(16, 55) or (prepSec + Engine.rand:Number(15, 45))
		return { action = 'pad', padDuration = padSec }
	else
		local padSec = isInitialSpawn and Engine.rand:Number(45, 110) or (prepSec + Engine.rand:Number(45, 110))
		return { action = 'pad', padDuration = padSec }
	end
end

-- TRADER DEFERRED TASKS
--
-- call the passed function in a specified time, checking whether we are still
-- in this system
Trader.callInThisSystem = function(t, fnc)
	local current_path = Game.system.path
	Timer:CallAt(t, function()
		if Game.system and current_path:IsSameSystem(Game.system.path) then fnc() end
	end)
end

local trader_task = {}
-- a table of functions that can be assigned for delayed execution by the trader
-- { ["fnc1"] = fnc1, ... }
-- made to serialize pending job execution
-- the task function prototype should be:
-- function(ship)

trader_task.hyperjumpAtDistance = function(ship)
	-- the player may have left the system
	local trader = Core.ships[ship]
	if not trader then return end
	if not ship:exists() or ship.flightState == 'HYPERSPACE' then return end
	if trader.status == "outbound" and trader.ts_error ~= "HIT" then
		if ship.AreHardpointsDeployed and ship:AreHardpointsDeployed() then
			ship:SetHardpointsDeployed(false)
		end
		local drive = ship:GetInstalledHyperdrive()
		if not drive then
			local dockPort = (trader.starport and trader.starport:exists() and Trader.isStarportAcceptableForShip(trader.starport, ship))
				and trader.starport or Trader.getNearestStarport(ship, nil)
			trader.hyperjumpDist = nil
			if dockPort and dockPort:exists() then
				trader.starport = dockPort
				ship:CancelAI()
				ship:AIDockWith(dockPort)
				trader['status'] = 'inbound'
			else
				ship:CancelAI()
			end
			return
		end
		if (drive.storedFuel or 0) <= 0 then
			Trader.addHyperdriveFuel(ship)
		end
		if trader.hyperjumpDist == nil then
			local rolled = Engine.rand:Number(5.0e7, 2.5e8)
			local farBody = trader.assignment and trader.assignment.farBody
			if farBody and farBody:exists() and trader.starport and trader.starport:exists() then
				local span = farBody:DistanceTo(trader.starport)
				if span > 1.0e7 then
					rolled = math.min(rolled, span * 0.8)
				end
			end
			trader.hyperjumpDist = math.max(5.0e6, rolled)
		end
		local readyToJump = false
		if trader.starport ~= nil and trader.starport:exists() then
			readyToJump = Trader.checkDistBetweenStarport(ship)
			if not readyToJump and ship.GetCurrentAICommand and ship:GetCurrentAICommand() == 'CMD_NONE' then
				if ship:DistanceTo(trader.starport) >= 50000 then
					readyToJump = true
				end
			end
		else
			local nearestPort = ship:FindNearestTo("SPACESTATION")
			local dist = nearestPort and ship:DistanceTo(nearestPort) or 1.0e11
			readyToJump = (dist >= 5.0e7) or (ship.GetCurrentAICommand and ship:GetCurrentAICommand() == 'CMD_NONE' and dist >= 50000)
		end

		if readyToJump then
			local status = Trader.getSystemAndJump(ship)
			if status ~= 'OK' then
				local dockPort = (trader.starport and trader.starport:exists() and Trader.isStarportAcceptableForShip(trader.starport, ship))
					and trader.starport or Trader.getNearestStarport(ship, nil)
				if dockPort and dockPort:exists() then
					trader.starport = dockPort
					ship:CancelAI()
					ship:AIDockWith(dockPort)
					trader['status'] = 'inbound'
					trader.ts_error = 'cnt_jump_aicomp'
				end
			end
			trader.hyperjumpDist = nil
		else
			if ship.GetCurrentAICommand and ship:GetCurrentAICommand() == 'CMD_NONE' then
				local stars = Game.system and Game.system:GetStars()
				local primaryStar = stars and stars[1] and stars[1].body
				if primaryStar and primaryStar:exists() and ship:DistanceTo(primaryStar) > 1.0e8 then
					ship:AIFlyTo(primaryStar)
				end
			end
			Trader.assignTask(ship, Game.time + 10, 'hyperjumpAtDistance')
		end
	else
		trader.hyperjumpDist = nil
	end
end

trader_task.doUndock = function(ship)
	-- the player may have left the system or the ship may have already undocked
	if ship:exists() and ship:GetDockedWith() then
		local port = ship:GetDockedWith()
		-- Enforce Station Space Traffic Control (ATC) departure clearance
		if not port:CanLaunch(ship) or not ship:Undock() then
			-- Unable to launch due to active airlock corridor traffic or clearance hold: retry
			Trader.assignTask(ship, Game.time + Engine.rand:Number(8, Core.WAIT_FOR_NEXT_UNDOCK + 4), 'doUndock')
			return true
		end
	end
end

trader_task.doStowHangar = function(ship)
	local trader = Core.ships[ship]
	if not trader or not ship:exists() or ship.flightState ~= 'DOCKED' then return end
	local port = ship:GetDockedWith()
	if not port or not port:exists() then return end

	local hangarDur = trader.hangarDuration or Engine.rand:Number(120, 420)
	local okStow = port.StowShipInHangar and port:StowShipInHangar(ship)
	if okStow then
		trader.status = 'stowing'
		if Game.system and port.path then
			ShipRegistry.MarkStowed(ship:GetLabel(), Game.system.path, port.path.bodyIndex, Game.time + hangarDur)
		end
		Core.log:add(ship, 'Lowering into hangar bay at ' .. port.label)
	else
		Trader.assignTask(ship, Game.time + Engine.rand:Number(20, 45), 'doUndock')
	end
end

trader_task.doRedock = function(ship)
	local trader = Core.ships[ship]
	if trader then
		if ship:exists() and ship.flightState ~= 'HYPERSPACE' then
			trader['starport'] = Trader.getNearestStarport(ship, trader.starport)

			-- TODO: needs a proper failure state
			if trader.starport then
				ship:AIDockWith(trader.starport)
				trader['status'] = 'inbound'
				trader.ts_error = "dock_aft_6h"
			end
		end
	end
end

trader_task.doReturnFromMining = function(ship)
	local trader = Core.ships[ship]
	if not trader or not ship:exists() or ship.flightState == 'HYPERSPACE' then return end

	-- Add extracted ores/minerals to cargo hold
	---@type CargoManager
	local cargoMgr = ship:GetComponent('CargoManager')
	if cargoMgr then
		local Commodities = require 'Commodities'
		local space = cargoMgr:GetFreeSpace()
		if space > 0 then
			if Engine.rand:Number(1) < 0.10 then
				cargoMgr:AddCommodity(Commodities.precious_metals, math.min(space, Engine.rand:Integer(1, 5)))
			else
				local oreList = { Commodities.metal_ore, Commodities.carbon_ore, Commodities.water }
				local ore = oreList[Engine.rand:Integer(1, #oreList)]
				cargoMgr:AddCommodity(ore, math.min(space, Engine.rand:Integer(10, 40)))
			end
			trader.fromMining = true
		end
	end

	-- Return to refinery starport (clear assignment so onAICompleted handles any docking fallback cleanly)
	local targetPort = trader.assignment and trader.assignment.refinery
	trader.assignment = nil
	if not (targetPort and targetPort:exists() and Trader.isStarportAcceptableForShip(targetPort, ship)) then
		targetPort = (trader.starport and trader.starport:exists() and Trader.isStarportAcceptableForShip(trader.starport, ship))
			and trader.starport or Trader.getNearestStarport(ship, nil)
	end

	if targetPort and targetPort:exists() then
		trader.status = 'inbound'
		trader.starport = targetPort
		ship:AIDockWith(targetPort)
	else
		trader.status = 'outbound'
		trader.starport = nil
		Trader.assignTask(ship, Game.time + 10, 'hyperjumpAtDistance')
	end
end

-- at the appointed time the specified function will be executed, in addition,
-- it will be executed only in the same system in which it is assigned, and
-- also the assignment can be serialized
-- ship: object
-- delay: absolute game time, when to execute the task
-- fn_name: string, one of the keys in the table 'trader_task'
Trader.assignTask = function(ship, delay, fn_name)
	local trader = Core.ships[ship]
	if trader then
		trader.delay = delay
		trader.fnc = fn_name
		Trader.callInThisSystem(delay, function()
			trader.delay = nil
			trader.fnc = nil
			trader_task[fn_name](ship)
		end)
	end
end

Trader.spawnInCloud = function(ship_name, cloud, route, dest_time, registryRec, corridor)
	-- choose random local route for choosen ship,
	-- the hyperjump target depends on this (for multiple system)
	local fromSysKey = cloud and cloud.from and ShipRegistry.SystemKey(cloud.from) or nil
	local rec = registryRec or (Game.system and ShipRegistry.AcquireShipForSystem(Game.system, nil, ship_name, { fromSystemKey = fromSysKey }))
	local actualShipId = (rec and rec.shipId) or ship_name
	local ship = Space.SpawnShip(actualShipId, 0, 0, {cloud.from, route.from:GetSystemBody().path, dest_time})
	if not ship then
		if rec then ShipRegistry.ReleaseLive(rec.label) end
		return nil
	end
	if rec then
		ShipRegistry.ApplyRecordToShip(ship, rec)
	else
		ship:SetLabel(Ship.MakeRandomLabel(actualShipId, "TRADER"))
	end
	Trader.addEquip(ship)
	Trader.addHyperdriveFuel(ship)
	local loadedCorridorQty = 0
	if corridor and corridor.commodityId then
		loadedCorridorQty = Trader.addCorridorCargo(ship, corridor.commodityId, corridor.maxQty)
	else
		Trader.addCargo(ship, 'import')
	end
	Core.ships[ship] = {
		status		= 'hyperspace',
		isInterstellarArrival = true,
		dest_time	= dest_time,
		dest_path	= Game.system.path,
		from_path	= cloud.from,
		ship_name	= actualShipId,
		route = route,
		tradeCorridor = (corridor and loadedCorridorQty > 0) and {
			kind = 'import',
			commodityId = corridor.commodityId,
			fromPath = corridor.fromStationPath,
			toPath = corridor.toStationPath,
			qty = loadedCorridorQty,
		} or nil,
	}
	return ship
end

return Trader
