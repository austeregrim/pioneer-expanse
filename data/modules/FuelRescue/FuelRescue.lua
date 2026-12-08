-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Comms       = require 'Comms'
local Commodities = require 'Commodities'
local Equipment   = require 'Equipment'
local Event       = require 'Event'
local Format      = require 'Format'
local Game        = require 'Game'
local ModelSkin   = require 'SceneGraph.ModelSkin'
local PlayerState = require 'PlayerState'
local Serializer  = require 'Serializer'
local ShipDef     = require 'ShipDef'
local Space       = require 'Space'
local SystemPath  = require 'SystemPath'
local Timer       = require 'Timer'
local Color       = _G.Color

local FuelRescue = {}

local TRANSFER_DURATION = 5.0
local APPROACH_LOCK_DIST_M = 650.0
local APPROACH_LOCK_REL_VEL = 80.0
local APPROACH_FAILSAFE_TIME = 45.0
local APPROACH_FAILSAFE_DIST_M = 4000.0

local rescue = {
	state = "IDLE", -- "IDLE" | "DISPATCHED" | "APPROACHING" | "TRANSFERRING" | "DEPARTING"
	tanker = nil,
	etaTime = 0,
	dispatchTime = 0,
	approachStartTime = 0,
	departStartTime = 0,
	transferProgress = 0,
	hyperFuelToDeliver = 0,
	hyperFuelDelivered = 0,
	thrusterPctTarget = 0,
	fee = 0,
	escapePath = nil,
	warnedSpeed = false,
	lastFlyToTime = 0,
}

local pollerActive = false

local function resetState()
	rescue.state = "IDLE"
	rescue.tanker = nil
	rescue.etaTime = 0
	rescue.dispatchTime = 0
	rescue.approachStartTime = 0
	rescue.departStartTime = 0
	rescue.transferProgress = 0
	rescue.hyperFuelToDeliver = 0
	rescue.hyperFuelDelivered = 0
	rescue.thrusterPctTarget = 0
	rescue.fee = 0
	rescue.escapePath = nil
	rescue.warnedSpeed = false
	rescue.lastFlyToTime = 0
end

local function findNearestStar()
	if not Game.system then
		return SystemPath.New(0, 0, 0, 0), 0.0
	end
	local paths, dists = Game.system:GetNearbySystemPaths(100, false, 1)
	if (not paths or #paths == 0) then
		paths, dists = Game.system:GetNearbySystemPaths(120, false, 1)
	end
	if paths and paths[1] then
		return paths[1], dists and dists[1] or 10.0
	end
	local fallback = SystemPath.New(0, 0, 0, 0)
	local dist = 25.0
	local ok, d = pcall(function() return Game.system:DistanceTo(fallback) end)
	if ok and d then dist = d end
	return fallback, dist
end

function FuelRescue.GetQuote()
	local player = Game.player
	if not player or not Game.system then
		return { canRequest = false, reason = "Unavailable.", state = rescue.state }
	end

	if Game.InHyperspace() or player:IsHyperspaceActive() or player.flightState == "HYPERSPACE" or player.flightState == "JUMPING" then
		return { canRequest = false, reason = "Unavailable during hyperspace transit.", state = rescue.state }
	end

	if player:IsDocked() or player:IsLanded() then
		return { canRequest = false, reason = "Refuel directly via Station Services.", state = rescue.state }
	end

	if player.IsSupercruiseActive and (player:IsSupercruiseActive() or (player.IsSupercruiseCharging and player:IsSupercruiseCharging())) then
		return { canRequest = false, reason = "Drop from Supercruise [J] to normal space to receive SAR tanker.", state = rescue.state }
	end

	if rescue.state ~= "IDLE" then
		return { canRequest = false, reason = "SAR rescue already in progress.", state = rescue.state, tanker = rescue.tanker }
	end

	local drive = player.GetInstalledHyperdrive and player:GetInstalledHyperdrive() or nil
	local maxHyper = drive and drive:GetMaxFuel() or 0
	local curHyper = drive and (drive.storedFuel or 0) or 0
	local hyperNeeded = drive and math.max(0, maxHyper - curHyper) or 0

	local curThrusterPct = player.fuel or 0
	local thrusterTargetPct = (curThrusterPct < 30) and 30 or curThrusterPct
	local needsThruster = (curThrusterPct < 25)

	if hyperNeeded < 0.05 and not needsThruster then
		return { canRequest = false, reason = "Fuel reserves are sufficient.", state = rescue.state }
	end

	local _, nearestDistLy = findNearestStar()
	local isMil = drive and drive.fuel and drive.fuel.name == "military_fuel"
	local perTon = isMil and 130 or 45
	local baseFee = 450 + math.floor(nearestDistLy * 20)
	local fuelFee = math.floor(hyperNeeded * perTon + 0.5) + (needsThruster and 100 or 0)
	local totalFee = baseFee + fuelFee
	local cash = PlayerState.GetMoney()

	return {
		canRequest = true,
		state = rescue.state,
		hyperFuelNeeded = hyperNeeded,
		thrusterTargetPct = thrusterTargetPct,
		needsThruster = needsThruster,
		nearestDistLy = nearestDistLy,
		fee = totalFee,
		emergencyCredit = (cash < totalFee),
	}
end

function FuelRescue.GetStatus()
	local player = Game.player
	local etaRemaining = math.max(0, rescue.etaTime - (Game.time or 0))
	local tankerDistM = nil
	if rescue.tanker and rescue.tanker:exists() and rescue.tanker:GetFlightState() == "FLYING" and player and player:exists() then
		local ok, d = pcall(function() return rescue.tanker:DistanceTo(player) end)
		if ok and d then tankerDistM = d end
	end
	local transferPct = math.floor(math.clamp(rescue.transferProgress / TRANSFER_DURATION, 0, 1) * 100 + 0.5)
	return {
		state = rescue.state,
		tanker = rescue.tanker,
		etaRemaining = etaRemaining,
		tankerDistM = tankerDistM,
		transferPct = transferPct,
		fee = rescue.fee,
		hyperFuelToDeliver = rescue.hyperFuelToDeliver,
	}
end

local function equipTankerHyperdrive(tanker)
	if not tanker or not tanker:exists() then return end
	local existing = tanker.GetInstalledHyperdrive and tanker:GetInstalledHyperdrive() or nil
	if existing then
		existing:SetFuel(tanker, existing:GetMaxFuel())
		return
	end
	local equipSet = tanker:GetComponent('EquipSet')
	if not equipSet then return end
	local proto = Equipment.Get("hyperspace.hyperdrive_5_a") or Equipment.Get("hyperspace.hyperdrive_5")
	if not proto then return end
	local inst = proto:Instance()
	local slot = equipSet:GetFreeSlotForEquip(inst)
	if slot then
		equipSet:Install(inst, slot)
		inst:SetFuel(tanker, inst:GetMaxFuel())
	end
end

local function applyDeliveredFuel(targetHyperAdd, targetThrusterPct)
	local player = Game.player
	if not player or not player:exists() then return end

	if targetHyperAdd > 0 then
		local drive = player.GetInstalledHyperdrive and player:GetInstalledHyperdrive() or nil
		if drive then
			local delta = targetHyperAdd - rescue.hyperFuelDelivered
			if delta > 0.0001 then
				local newFuel = math.min(drive:GetMaxFuel(), (drive.storedFuel or 0) + delta)
				drive:SetFuel(player, newFuel)
				rescue.hyperFuelDelivered = targetHyperAdd
			end
		end
	end

	if targetThrusterPct > (player.fuel or 0) then
		local shipDef = ShipDef[player.shipId]
		local tankMass = shipDef and shipDef.fuelTankMass or 0
		local newPct = math.min(100, targetThrusterPct)
		player:SetFuelPercent(newPct)
		player:setprop("fuel", newPct)
		if tankMass > 0 then
			player:setprop("fuelMassLeft", tankMass * (newPct / 100.0))
		end
	end
end

local function finishTransferAndDepart()
	local player = Game.player
	applyDeliveredFuel(rescue.hyperFuelToDeliver, rescue.thrusterPctTarget)

	local cash = PlayerState.GetMoney()
	local charged = math.min(cash, rescue.fee)
	if charged > 0 then
		PlayerState.AddMoney(-charged)
	end

	local feeText = (cash >= rescue.fee)
		and string.format("SAR fee %s settled.", Format.Money(rescue.fee, false))
		or string.format("Emergency SAR Credit applied (%s settled).", Format.Money(charged, false))

	Comms.ImportantMessage(string.format(
		"Refueling complete (+%.1f t hyperfuel). %s Safe flying, Commander! Clearing area.",
		rescue.hyperFuelToDeliver, feeText), "SAR-TANKER")

	rescue.state = "DEPARTING"
	rescue.departStartTime = Game.time

	if rescue.tanker and rescue.tanker:exists() then
		local t = rescue.tanker
		local dest = rescue.escapePath or findNearestStar()
		pcall(function()
			t:CancelAI()
			local st = t:HyperjumpTo(dest)
			if st ~= "OK" then
				t:InitiateHyperjumpTo(dest, 3, 10, {
					warmup = "Hyperdrive_Charge",
					abort = "Hyperdrive_Abort",
					jump = "Hyperdrive_Jump",
				})
			end
		end)
	end
end

local function onTick()
	if rescue.state == "IDLE" then
		pollerActive = false
		return true
	end

	local player = Game.player
	if not player or not player:exists() or Game.InHyperspace() or player:IsDocked() or player:IsLanded() then
		resetState()
		pollerActive = false
		return true
	end

	if not rescue.tanker or not rescue.tanker:exists() then
		if rescue.state ~= "DEPARTING" then
			Comms.ImportantMessage("SAR Tanker telemetry lost — distress operation aborted.", "SAR Fuel Dispatch")
		end
		resetState()
		pollerActive = false
		return true
	end

	local t = rescue.tanker
	local tState = t:GetFlightState()

	if rescue.state == "DISPATCHED" then
		if tState == "FLYING" then
			rescue.state = "APPROACHING"
			rescue.approachStartTime = Game.time
			rescue.lastFlyToTime = Game.time
			equipTankerHyperdrive(t)
			pcall(function() t:AIFlyTo(player) end)
			Comms.ImportantMessage("SAR Tanker on grid! Closing to fuel-transfer range (< 650 m). Please hold steady.", "SAR-TANKER")
		end
		return false
	end

	if rescue.state == "APPROACHING" then
		if tState ~= "FLYING" then return false end
		local dist = t:DistanceTo(player)
		local relVel = (t:GetVelocity() - player:GetVelocity()):length()

		if (Game.time - rescue.lastFlyToTime) >= 4.0 and dist > APPROACH_LOCK_DIST_M then
			rescue.lastFlyToTime = Game.time
			pcall(function() t:AIFlyTo(player) end)
		end

		if relVel > 180 and not rescue.warnedSpeed and dist < 2500 then
			rescue.warnedSpeed = true
			Comms.ImportantMessage("Commander, reduce relative velocity so we can lock fuel transfer umbilicals.", "SAR-TANKER")
		end

		local normalLock = (dist <= APPROACH_LOCK_DIST_M and relVel <= APPROACH_LOCK_REL_VEL)
		local failsafeLock = ((Game.time - rescue.approachStartTime) >= APPROACH_FAILSAFE_TIME and dist <= APPROACH_FAILSAFE_DIST_M)
		if normalLock or failsafeLock then
			rescue.state = "TRANSFERRING"
			rescue.transferProgress = 0
			pcall(function() t:CancelAI() end)
			if failsafeLock and not normalLock then
				Comms.ImportantMessage("Deploying long-range fuel transfer drone. Pumping propellant...", "SAR-TANKER")
			else
				Comms.ImportantMessage("Fuel transfer umbilicals locked. Pumping propellant...", "SAR-TANKER")
			end
		end
		return false
	end

	if rescue.state == "TRANSFERRING" then
		rescue.transferProgress = rescue.transferProgress + 1.0
		local frac = math.clamp(rescue.transferProgress / TRANSFER_DURATION, 0, 1)
		local targetHyper = rescue.hyperFuelToDeliver * frac
		local curFuel = player.fuel or 0
		local targetThruster = curFuel + (rescue.thrusterPctTarget - curFuel) * frac
		applyDeliveredFuel(targetHyper, targetThruster)

		if rescue.transferProgress >= TRANSFER_DURATION then
			finishTransferAndDepart()
		end
		return false
	end

	if rescue.state == "DEPARTING" then
		if tState == "HYPERSPACE" or (Game.time - rescue.departStartTime) >= 25.0 then
			resetState()
			pollerActive = false
			return true
		end
		return false
	end

	return false
end

local function ensurePoller()
	if pollerActive then return end
	pollerActive = true
	Timer:CallEvery(1, onTick)
end

function FuelRescue.RequestRescue()
	local quote = FuelRescue.GetQuote()
	if not quote.canRequest then
		return false, quote.reason
	end

	local player = Game.player
	local originPath = findNearestStar()
	local eta = Game.time + 10.0

	local okSpawn, tanker = pcall(function()
		return Space.SpawnShipNear("dsminer", player, 2.2, 3.2, { originPath, eta }, player:GetVelocity())
	end)
	if not okSpawn or not tanker then
		return false, "Failed to dispatch SAR Tanker."
	end

	tanker:SetLabel("SAR-TANKER")
	if tanker.SetTransponder then
		tanker:SetTransponder(true)
	end
	local skin = ModelSkin.New()
	skin:SetColors({
		primary   = Color(235, 110, 20),
		secondary = Color(235, 240, 245),
		trim      = Color(45, 52, 62),
	})
	tanker:SetSkin(skin)

	rescue.state = "DISPATCHED"
	rescue.tanker = tanker
	rescue.etaTime = eta
	rescue.dispatchTime = Game.time
	rescue.approachStartTime = 0
	rescue.departStartTime = 0
	rescue.transferProgress = 0
	rescue.hyperFuelToDeliver = quote.hyperFuelNeeded
	rescue.hyperFuelDelivered = 0
	rescue.thrusterPctTarget = quote.thrusterTargetPct
	rescue.fee = quote.fee
	rescue.escapePath = originPath
	rescue.warnedSpeed = false
	rescue.lastFlyToTime = 0

	Comms.ImportantMessage(
		"Distress beacon received! SAR Tanker en route — hyperspace emergence in 10 seconds. Hold position.",
		"SAR Fuel Dispatch")

	ensurePoller()
	return true
end

Event.Register("onLeaveSystem", function()
	resetState()
	pollerActive = false
end)

Event.Register("onGameEnd", function()
	resetState()
	pollerActive = false
end)

Serializer:Register("FuelRescue",
	function()
		return {}
	end,
	function()
		resetState()
		pollerActive = false
	end
)

return FuelRescue
