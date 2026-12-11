-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Event = require 'Event'

local PowerBudget = {}

local DEFAULT_REACTOR_MW_BY_SIZE = {
	[1] = 8.0,
	[2] = 14.0,
	[3] = 22.0,
	[4] = 34.0,
	[5] = 50.0,
}

local function calcSubsystemPerf(health)
	local h = math.max(0.0, math.min(1.0, tonumber(health) or 1.0))
	if h <= 0.001 then return 0.0 end
	if h >= 0.75 then return 1.0 end
	return 0.40 + 0.60 * (h / 0.75)
end

local function slotTypeMatches(actualType, filter)
	if not actualType or not filter then return false end
	return actualType == filter or string.sub(actualType, 1, #filter + 1) == (filter .. ".")
end

local function isShipObject(source)
	local t = type(source)
	return (t == "userdata" or t == "table") and source.GetComponent ~= nil
end

--- Compute reactor MW capacity and thermal multiplier from installed modules or item list.
---@param source any Ship or EquipSet or array/map of { id, equip }
---@param hullId string?
---@return number capacityMW, number thermalMult
function PowerBudget.GetReactorCapacity(source, hullId)
	local items = {}
	if isShipObject(source) then
		local equipSet = source:GetComponent("EquipSet")
		if equipSet then
			for k, eq in pairs(equipSet:GetInstalledEquipment()) do
				table.insert(items, { slotId = k, equip = eq })
			end
		end
		hullId = hullId or source.shipId
	elseif type(source) == "table" and source.GetInstalledEquipment then
		for k, eq in pairs(source:GetInstalledEquipment()) do
			table.insert(items, { slotId = k, equip = eq })
		end
	elseif type(source) == "table" then
		for k, eq in pairs(source) do
			if type(eq) == "table" and eq.equip then
				table.insert(items, { slotId = eq.slotId or k, equip = eq.equip })
			elseif type(eq) == "table" then
				table.insert(items, { slotId = k, equip = eq })
			end
		end
	end

	local capacity = 0.0
	local thermalMult = 1.0
	local foundReactor = false

	for _, entry in ipairs(items) do
		local eq = entry.equip
		local st = eq and eq.slot and eq.slot.type
		if st and slotTypeMatches(st, "reactor") then
			foundReactor = true
			local baseMW = (eq.capabilities and eq.capabilities.reactor_power) or DEFAULT_REACTOR_MW_BY_SIZE[eq.slot.size or 1] or 8.0
			local integ = rawget(eq, "integrity")
			local perf = calcSubsystemPerf(integ == nil and 1.0 or integ)
			capacity = capacity + baseMW * perf
			local tm = eq.capabilities and eq.capabilities.reactor_thermal_mult
			if type(tm) == "number" then
				thermalMult = tm
			end
		end
	end

	if not foundReactor then
		-- Fallback when no reactor is installed (e.g. legacy pre-migration snapshot)
		local ShipDef = require 'ShipDef'
		local HullConfig = require 'HullConfig'
		local cfg = hullId and HullConfig.GetHullConfig(hullId)
		local rSlot = cfg and cfg.slots and cfg.slots.reactor
		local sz = (rSlot and rSlot.size) or 1
		capacity = DEFAULT_REACTOR_MW_BY_SIZE[sz] or 8.0
	end

	return capacity, thermalMult
end

function PowerBudget.GetModulePowerDraw(equip)
	if not equip then return 0.0 end
	return tonumber(equip.power_draw) or 0.0
end

function PowerBudget.GetModulePriority(equip)
	if not equip then return 2 end
	local p = rawget(equip, "powerPriority") or equip.default_priority or 2
	return math.max(1, math.min(4, math.floor(tonumber(p) or 2)))
end

function PowerBudget.IsModuleEnabled(equip)
	if not equip then return true end
	return rawget(equip, "powerEnabled") ~= false
end

function PowerBudget.IsWeaponEquip(equip)
	local st = equip and equip.slot and equip.slot.type
	return st and slotTypeMatches(st, "weapon") or false
end

--- Compute power budget breakdown and Priority 4->3->2 shedding.
---@param source any Ship or EquipSet or list of { slotId, equip }
---@param hardpointsDeployed boolean?
---@param hullId string?
function PowerBudget.Compute(source, hardpointsDeployed, hullId)
	local entries = {}
	local isShip = isShipObject(source)

	if isShip then
		local equipSet = source:GetComponent("EquipSet")
		if equipSet then
			for slotId, eq in pairs(equipSet:GetInstalledEquipment()) do
				table.insert(entries, { slotId = slotId, equip = eq })
			end
		end
		if hardpointsDeployed == nil and source.AreHardpointsDeployed then
			hardpointsDeployed = source:AreHardpointsDeployed()
		end
		hullId = hullId or source.shipId
	elseif type(source) == "table" and source.GetInstalledEquipment then
		for slotId, eq in pairs(source:GetInstalledEquipment()) do
			table.insert(entries, { slotId = slotId, equip = eq })
		end
	elseif type(source) == "table" then
		for k, item in pairs(source) do
			if type(item) == "table" and item.equip then
				table.insert(entries, { slotId = item.slotId or k, equip = item.equip })
			elseif type(item) == "table" then
				table.insert(entries, { slotId = k, equip = item })
			end
		end
	end

	local capacityMW, thermalMult = PowerBudget.GetReactorCapacity(entries, hullId)
	local retractedDraw = 0.0
	local deployedDraw = 0.0
	local activeDraw = 0.0

	local activeEntries = {}
	for _, entry in ipairs(entries) do
		local eq = entry.equip
		local draw = PowerBudget.GetModulePowerDraw(eq)
		local enabled = PowerBudget.IsModuleEnabled(eq)
		local prio = PowerBudget.GetModulePriority(eq)
		local isWeapon = PowerBudget.IsWeaponEquip(eq)

		local info = {
			slotId = entry.slotId,
			equip = eq,
			draw = draw,
			priority = prio,
			enabled = enabled,
			isWeapon = isWeapon,
			offline = false,
		}
		table.insert(activeEntries, info)

		if enabled and draw > 0 then
			deployedDraw = deployedDraw + draw
			if not isWeapon then
				retractedDraw = retractedDraw + draw
			end
			if hardpointsDeployed or not isWeapon then
				activeDraw = activeDraw + draw
			else
				info.standby = true
			end
		elseif not enabled then
			info.offline = true
		end
	end

	-- Priority shedding: shed Priority 4, then 3, then 2 until activeDraw <= capacityMW
	-- Priority 1 (Thrusters / Reactor / Core Sensors) is never shed unless manually disabled.
	local shedOrder = { 4, 3, 2 }
	local shedDraw = activeDraw
	for _, prio in ipairs(shedOrder) do
		if shedDraw <= capacityMW + 1e-6 then break end
		-- Sort deterministically by slotId for consistent shedding order
		local candidates = {}
		for _, info in ipairs(activeEntries) do
			if info.enabled and not info.standby and not info.offline and info.draw > 0 and info.priority == prio then
				table.insert(candidates, info)
			end
		end
		table.sort(candidates, function(a, b)
			return tostring(a.slotId) < tostring(b.slotId)
		end)
		for _, info in ipairs(candidates) do
			if shedDraw <= capacityMW + 1e-6 then break end
			info.offline = true
			shedDraw = shedDraw - info.draw
		end
	end

	return {
		capacityMW = capacityMW,
		thermalMult = thermalMult,
		retractedDrawMW = retractedDraw,
		deployedDrawMW = deployedDraw,
		activeDrawMW = activeDraw,
		poweredDrawMW = shedDraw,
		overload = activeDraw > (capacityMW + 1e-6),
		retractedOverload = retractedDraw > (capacityMW + 1e-6),
		deployedOverload = deployedDraw > (capacityMW + 1e-6),
		hardpointsDeployed = hardpointsDeployed == true,
		modules = activeEntries,
	}
end

local function resolveHyperdriveGrade(eq)
	if not eq then return 0 end
	if type(eq.fsd_grade) == "number" and eq.fsd_grade > 0 then
		return math.floor(eq.fsd_grade)
	end
	local id = type(eq.id) == "string" and eq.id or ""
	if id:match("hyperdrive_mil") then return 6 end
	if id:match("_a$") then return 5 end
	if id:match("_b$") then return 4 end
	if id:match("_c$") then return 3 end
	if id:match("retrofit") then return 1 end
	return 2
end

--- Apply computed power budget and offline flags onto a live Ship + GunManager.
---@param ship Ship
function PowerBudget.Recalculate(ship)
	if not ship or not ship:exists() then return nil end
	local equipSet = ship:GetComponent("EquipSet")
	if not equipSet then return nil end

	local result = PowerBudget.Compute(ship, ship.AreHardpointsDeployed and ship:AreHardpointsDeployed() or false, ship.shipId)
	local gunManager = ship:GetComponent("GunManager")

	local fsdOff = false
	local fsdGrade = 0
	local ecmOff = false
	local pdOff = false
	local chaffOff = false
	local hsOff = false
	local thrusterCount = 0
	local thrusterOnlineCount = 0
	local sensorCount = 0
	local sensorOnlineCount = 0
	local totalShieldCap = 0.0
	local poweredShieldCap = 0.0

	for _, info in ipairs(result.modules) do
		local eq = info.equip
		if eq then
			eq.powerOffline = info.offline
		end
		local st = eq and eq.slot and eq.slot.type or ""

		if info.isWeapon and gunManager and type(info.slotId) == "string" then
			gunManager:SetWeaponPowerOffline(info.slotId, info.offline)
		elseif slotTypeMatches(st, "hyperdrive") or slotTypeMatches(st, "internal.hyperdrive") then
			if info.offline then fsdOff = true end
			fsdGrade = math.max(fsdGrade, resolveHyperdriveGrade(eq))
		elseif slotTypeMatches(st, "thruster") then
			thrusterCount = thrusterCount + 1
			if not info.offline then
				thrusterOnlineCount = thrusterOnlineCount + 1
			end
		elseif slotTypeMatches(st, "sensor.radar") then
			sensorCount = sensorCount + 1
			if not info.offline then
				sensorOnlineCount = sensorOnlineCount + 1
			end
		elseif slotTypeMatches(st, "utility.ecm") then
			if info.offline then ecmOff = true end
		elseif slotTypeMatches(st, "utility.point_defense") then
			if info.offline then pdOff = true end
		elseif slotTypeMatches(st, "utility.chaff") then
			if info.offline then chaffOff = true end
		elseif slotTypeMatches(st, "utility.heatsink") then
			if info.offline then hsOff = true end
		end

		local shieldCap = eq and eq.capabilities and eq.capabilities.shield
		if type(shieldCap) == "number" and shieldCap > 0 then
			totalShieldCap = totalShieldCap + shieldCap
			if not info.offline then
				poweredShieldCap = poweredShieldCap + shieldCap
			end
		end
	end

	local thrusterOff = (thrusterCount > 0 and thrusterOnlineCount == 0)
	local sensorOff = (sensorCount > 0 and sensorOnlineCount == 0)

	local shieldMult = 1.0
	if totalShieldCap > 0 then
		shieldMult = poweredShieldCap / totalShieldCap
	end

	if equipSet.SyncPoweredCapabilities then
		equipSet:SyncPoweredCapabilities()
	end

	ship:setprop("fsd_grade_cap", fsdGrade)

	if ship.SetPowerOfflineState then
		ship:SetPowerOfflineState(fsdOff, shieldMult, ecmOff, pdOff, chaffOff, hsOff, result.thermalMult or 1.0, thrusterOff, sensorOff, result.poweredDrawMW or 0.0)
	end

	if ship.IsPlayer and ship:IsPlayer() then
		local apCap = ship["autopilot_cap"] or 0
		if apCap <= 0 then
			if ship.GetFlightControlState and ship:GetFlightControlState() == "CONTROL_AUTOPILOT" then
				if ship.CancelAI then ship:CancelAI() end
				if ship.SetFlightControlState then ship:SetFlightControlState("CONTROL_MANUAL") end
			end
			if ship.IsSupercruiseAssistActive and ship:IsSupercruiseAssistActive() and ship.SetSupercruiseAssist then
				ship:SetSupercruiseAssist(false)
			end
		end
		if thrusterOff then
			if ship.GetFlightControlState and ship:GetFlightControlState() == "CONTROL_AUTOPILOT" then
				if ship.CancelAI then ship:CancelAI() end
				if ship.SetFlightControlState then ship:SetFlightControlState("CONTROL_MANUAL") end
			end
		end
	end

	return result
end

Event.Register("onShipHardpointsChanged", function(ship)
	PowerBudget.Recalculate(ship)
end)

Event.Register("onGameStart", function()
	local Game = require 'Game'
	local Space = require 'Space'
	if Game.player then
		PowerBudget.Recalculate(Game.player)
	end
	local ok, ships = pcall(Space.GetBodies, "Ship")
	if ok and type(ships) == "table" then
		for _, s in ipairs(ships) do
			if s and s:exists() and s ~= Game.player then
				PowerBudget.Recalculate(s)
			end
		end
	end
end)

return PowerBudget
