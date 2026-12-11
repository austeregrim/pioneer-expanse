-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

-- Lightweight Smuggler NPCs (Plan I M9):
-- Carry illegal goods with transponder OFF and Supercruise speed capped below 1c
-- so they traverse policed systems unseen, turning transponder ON just before docking.

local Commodities = require 'Commodities'
local Engine = require 'Engine'
local Equipment = require 'Equipment'
local Event = require 'Event'
local Game = require 'Game'
local Legal = require 'Legal'
local Serializer = require 'Serializer'
local Space = require 'Space'
local Timer = require 'Timer'

local MissionUtils = require 'modules.MissionUtils'
local ShipBuilder  = require 'modules.MissionUtils.ShipBuilder'
local ShipRegistry = require 'modules.ShipRegistry.ShipRegistry'

local LIGHT_SPEED = 299792458.0
local SUB_LIGHT_SC_CAP = 0.85 * LIGHT_SPEED

local smugglers = {}
local loaded_data = nil
local smugglerTimerActive = false

local function findIllegalCommodities(system)
	local illegal = {}
	if not system then return illegal end
	for name, comm in pairs(Commodities) do
		if type(comm) == "table" and comm.name and not system:IsCommodityLegal(name) then
			table.insert(illegal, comm)
		end
	end
	return illegal
end

local function installEquip(ship, equipId)
	local equipSet = ship:GetComponent("EquipSet")
	local proto = Equipment.Get(equipId)
	if not equipSet or not proto then return end
	local inst = proto:Instance()
	local slot = equipSet:GetFreeSlotForEquip(inst)
	if slot then
		equipSet:Install(inst, slot)
	end
end

local function spawnSmugglers(system)
	if not system or not Legal.IsTransponderRequired(system) then return end
	local stations = system:GetStationPaths()
	if not stations or #stations < 1 then return end

	local illegalList = findIllegalCommodities(system)
	if #illegalList == 0 then return end

	local stars = system:GetStars()
	local primaryStar = stars and stars[1]
	if not primaryStar or not primaryStar.body then return end

	local desired = (system.lawlessness > 0.25) and 2 or 1
	local template = MissionUtils.ShipTemplates.GenericMerchant or MissionUtils.ShipTemplates.GenericPirate

	for i = 1, desired do
		local stPath = stations[Engine.rand:Integer(1, #stations)]
		local destStation = Space.GetBody(stPath.bodyIndex)
		if destStation then
			local rec = ShipRegistry.AcquireShipForSystem(system, "COURIER")
			local tmpl = template:clone {
				shipId = "coronatrix",
				label = rec and rec.label or nil,
			}
			local starR = math.max(primaryStar.radius or 7e8, 7e8)
			local ship = ShipBuilder.MakeShipOrbit(primaryStar.body, tmpl, 25.0, starR * 4.5, starR * 7.5)
			if ship then
				if rec then
					ShipRegistry.ApplyRecordToShip(ship, rec)
				end
				installEquip(ship, "misc.scan_detector")
				if ship.UpdateEquipStats then ship:UpdateEquipStats() end
				if ShipBuilder.EnsureReactorPower then
					ShipBuilder.EnsureReactorPower(ship)
				end

				local cargoMgr = ship:GetComponent("CargoManager")
				if cargoMgr then
					local comm = illegalList[Engine.rand:Integer(1, #illegalList)]
					local maxCount = math.floor(cargoMgr:GetFreeSpace() / (comm.mass or 1))
					local amt = math.min(maxCount, Engine.rand:Integer(2, 8))
					if amt > 0 then
						cargoMgr:AddCommodity(comm, amt)
					end
				end

				if ship.SetTransponder then ship:SetTransponder(false) end
				if ship.SetSupercruiseSpeedCap then ship:SetSupercruiseSpeedCap(SUB_LIGHT_SC_CAP) end
				Space.PutShipOnRoute(ship, destStation, Engine.rand:Number(0.15, 0.55))
				ship:AIDockWith(destStation)

				smugglers[ship] = {
					dest = destStation,
					dockingCleared = false,
				}
			elseif rec then
				ShipRegistry.ReleaseLive(rec.label)
			end
		end
	end
end

local THRUSTER_UP = Engine.GetEnumValue('ShipTypeThruster', 'UP')

local function isPortAcceptable(port, ship)
	if not port or not port:exists() or not ship or not ship:exists() then return false end
	if port.type == 'STARPORT_ORBITAL' then return true end
	local sbody = port.path and port.path:GetSystemBody()
	local parent = sbody and sbody.parent
	if not parent then return false end
	local bellyThrust = ship.GetThrusterAcceleration and ship:GetThrusterAcceleration(THRUSTER_UP) or 0
	if bellyThrust <= (parent.gravity or 0) * 1.05 then return false end
	if parent.hasAtmosphere then
		if (ship["atmo_shield_cap"] or 0) <= 0 then return false end
		local pressLimit = ship.GetAtmosphericPressureLimit and ship:GetAtmosphericPressureLimit() or 1.0
		if (parent.surfacePressure or 0) > pressLimit * 0.98 then return false end
	end
	return true
end

local function pickAcceptableStation(ship, excludePort)
	if not Game.system or not ship or not ship:exists() then return nil end
	local stations = Game.system:GetStationPaths() or {}
	local candidates = {}
	for _, sp in ipairs(stations) do
		local body = Space.GetBody(sp.bodyIndex)
		if body and body ~= excludePort and isPortAcceptable(body, ship) then
			table.insert(candidates, body)
		end
	end
	if #candidates > 0 then
		return candidates[Engine.rand:Integer(1, #candidates)]
	end
	return nil
end

local function updateSmugglers()
	if not Game.player then
		smugglerTimerActive = false
		return true
	end
	if not Game.system or Game.InHyperspace() or next(smugglers) == nil then
		return false
	end
	local policeId = Game.system.faction and Game.system.faction.policeShip
	local allShips = Space.GetBodies("Ship")

	for ship, st in pairs(smugglers) do
		if not ship or not ship:exists() then
			smugglers[ship] = nil
		else
			local fs = ship:GetFlightState()
			local fuelPct = ship.fuel or 100
			if fs == "DOCKED" then
				local curPort = ship:GetDockedWith()
				ship:SetFuelPercent(100)
				local drive = ship.GetInstalledHyperdrive and ship:GetInstalledHyperdrive()
				if drive and drive.SetFuel and drive.GetMaxFuel then
					drive:SetFuel(ship, drive:GetMaxFuel())
				end
				st.emergencyRefuelUsed = nil
				if not st.undockAt then
					st.undockAt = Game.time + Engine.rand:Number(30, 80)
					local nextDest = pickAcceptableStation(ship, curPort)
					if nextDest then
						st.dest = nextDest
						st.dockingCleared = false
					end
				elseif Game.time >= st.undockAt and curPort and curPort:exists() then
					if curPort:CanLaunch(ship) and ship:Undock() then
						st.undockAt = nil
					end
				end
			elseif (fs == "FLYING" or fs == "SUPERCRUISE") and fuelPct < 25 and not st.refueling then
				if fuelPct <= 0.1 and not st.emergencyRefuelUsed then
					ship:SetFuelPercent(15)
					st.emergencyRefuelUsed = true
				end
				local refuelPort = pickAcceptableStation(ship, nil)
				if refuelPort then
					st.dest = refuelPort
					st.refueling = true
					st.dockingCleared = false
					ship:AIDockWith(refuelPort)
				end
			elseif st.dest and st.dest:exists() then
				local distToDest = ship:DistanceTo(st.dest)
				if fs == "FLYING" and distToDest <= 25000.0 then
					-- Stations refuse dark ships: turn transponder ON right before final docking approach
					if ship.SetTransponder and not ship:GetTransponder() then
						ship:SetTransponder(true)
					end
					st.dockingCleared = true
				elseif fs == "SUPERCRUISE" then
					-- Check if any police ship has unoccluded line of sight; if completely clear, can briefly boost
					local policeLOS = false
					if policeId then
						for _, other in ipairs(allShips) do
							if other:exists() and other.shipId == policeId and ship.IsOccludedFrom and not ship:IsOccludedFrom(other) then
								policeLOS = true
								break
							end
						end
					end
					if ship.SetSupercruiseSpeedCap then
						ship:SetSupercruiseSpeedCap(policeLOS and SUB_LIGHT_SC_CAP or 0)
					end
					if ship.SetTransponder and ship:GetTransponder() then
						ship:SetTransponder(false)
					end
				end
			end
		end
	end
end

Event.Register("onEnterSystem", function()
	smugglers = {}
	if Game.system and Game.system.isInterstellar then return end
	spawnSmugglers(Game.system)
end)

Event.Register("onLeaveSystem", function()
	smugglers = {}
end)

Event.Register("onShipUndocked", function(ship, station)
	if smugglers[ship] then
		local st = smugglers[ship]
		st.dockingCleared = false
		st.undockAt = nil
		st.refueling = false
		st.departing = true
		if ship.SetTransponder then ship:SetTransponder(false) end
		if ship.SetSupercruiseSpeedCap then ship:SetSupercruiseSpeedCap(SUB_LIGHT_SC_CAP) end
		ship:AIDepart(station)
	end
end)

Event.Register("onAICompleted", function(ship, ai_error)
	if not ship or not ship:exists() or not smugglers[ship] then return end
	local st = smugglers[ship]
	if st.departing then
		st.departing = false
		if not (st.dest and st.dest:exists() and isPortAcceptable(st.dest, ship)) then
			st.dest = pickAcceptableStation(ship, nil)
		end
		if st.dest and st.dest:exists() then
			ship:AIDockWith(st.dest)
		end
	elseif ai_error ~= 'NONE' and ship:GetFlightState() ~= 'DOCKED' then
		local alt = pickAcceptableStation(ship, st.dest)
		if alt and alt:exists() then
			st.dest = alt
			ship:AIDockWith(alt)
		end
	end
end)

Event.Register("onShipOutOfFuel", function(ship)
	if not ship or ship:IsPlayer() or not smugglers[ship] then return end
	local st = smugglers[ship]
	if not st.emergencyRefuelUsed then
		ship:SetFuelPercent(15)
		st.emergencyRefuelUsed = true
		local refuelPort = pickAcceptableStation(ship, nil)
		if refuelPort then
			st.dest = refuelPort
			st.refueling = true
			ship:AIDockWith(refuelPort)
		end
	end
end)

Event.Register("onShipDestroyed", function(ship)
	smugglers[ship] = nil
end)

Event.Register("onGameStart", function()
	if loaded_data then
		smugglers = loaded_data.smugglers or {}
		loaded_data = nil
		for k, _ in pairs(smugglers) do
			if type(k) ~= 'userdata' or not k:exists() then
				smugglers[k] = nil
			end
		end
	elseif Game.system then
		spawnSmugglers(Game.system)
	end
	if not smugglerTimerActive then
		smugglerTimerActive = true
		Timer:CallEvery(5, updateSmugglers)
	end
end)

Event.Register("onGameEnd", function()
	smugglers = {}
	loaded_data = nil
	smugglerTimerActive = false
end)

Serializer:Register("Smugglers", function()
	for ship, st in pairs(smugglers) do
		if type(ship) ~= 'userdata' or not ship:exists() or type(st) ~= 'table' then
			smugglers[ship] = nil
		elseif st.dest ~= nil and (type(st.dest) ~= 'userdata' or not st.dest:exists()) then
			st.dest = nil
		end
	end
	return { smugglers = smugglers }
end, function(data)
	loaded_data = data
end)
