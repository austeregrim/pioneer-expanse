-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game      = require 'Game'
local Event     = require 'Event'
local Timer     = require 'Timer'
local Comms     = require 'Comms'
local Materials = require 'modules.Engineering.Materials'

local Synthesis = {}

Synthesis.FABRICATION_TIME = 3.0

Synthesis.RECIPES = {
	{
		id = "overdrive_boost_cell",
		name = "Overdrive Boost Cell",
		desc = "Adds +1 Overdrive Boost Cell to your rack. Trigger in flight [;] to vent boost heat, reset cooldown, and boost +35% harder for 3.5s.",
		kind = "consumable",
		consumableId = "overdrive_boost_cell",
		yield = 1,
		cost = { deuterium_slush = 2, cryo_coolant = 1 },
	},
	{
		id = "fsd_charge_25",
		name = "FSD Jump Charge (+25%)",
		desc = "Injects synthesized propellant into the hyperdrive for +25% jump range on your next hyperspace jump.",
		kind = "fsd_boost",
		boostMult = 1.25,
		cost = { deuterium_slush = 2, navigational_data = 1 },
	},
	{
		id = "fsd_charge_50",
		name = "FSD Jump Charge (+50%)",
		desc = "Extended isotope FSD injection providing +50% jump range on your next hyperspace jump.",
		kind = "fsd_boost",
		boostMult = 1.50,
		cost = { deuterium_slush = 3, rare_isotopes = 2, fsd_fragments = 1 },
	},
	{
		id = "fsd_charge_100",
		name = "FSD Jump Charge (+100%)",
		desc = "Overcharged deep-void FSD injection doubling (+100%) your next hyperspace jump range.",
		kind = "fsd_boost",
		boostMult = 2.00,
		cost = { deuterium_slush = 4, rare_isotopes = 4, fsd_fragments = 2 },
	},
	{
		id = "o2_refill",
		name = "Emergency O2/N2 Canister",
		desc = "Synthesizes a pressurized life-support reserve canister for deep-space atmospheric emergencies.",
		kind = "consumable",
		consumableId = "o2_canister",
		yield = 1,
		cost = { volatile_compounds = 2, cryo_coolant = 1 },
	},
	{
		id = "munitions_pack",
		name = "Ordnance & Countermeasure Pack",
		desc = "Fabricates kinetic slugs, chaff, and heat-sink cartridges in the field.",
		kind = "consumable",
		consumableId = "munitions_pack",
		yield = 1,
		cost = { volatile_compounds = 2, refractory_alloys = 2 },
	},
	{
		id = "hull_patch_kit",
		name = "Field Hull Patch Kit",
		desc = "Stores an emergency polymer/ceramic hull patch charge (+15% hull integrity when applied).",
		kind = "consumable",
		consumableId = "hull_patch_kit",
		yield = 1,
		cost = { carbon_polymers = 3, silicate_ceramics = 2 },
	},
}

Synthesis.RECIPES_BY_ID = {}
for _, r in ipairs(Synthesis.RECIPES) do
	Synthesis.RECIPES_BY_ID[r.id] = r
end

Synthesis.CONSUMABLES = {
	{
		id = "overdrive_boost_cell",
		name = "Overdrive Boost Cell",
		desc = "Vents booster heat, resets cooldown, and grants +35% boost thrust for 3.5s. (Hotkey: ;)",
	},
	{
		id = "hull_patch_kit",
		name = "Field Hull Patch Kit",
		desc = "Repairs +15% hull integrity in deep space.",
	},
	{
		id = "o2_canister",
		name = "Emergency O2/N2 Canister",
		desc = "Replenishes emergency life-support reserves.",
	},
	{
		id = "munitions_pack",
		name = "Ordnance & Countermeasure Pack",
		desc = "Restocks field ordnance and resets ECM/countermeasure cycle.",
	},
}

local activeJob = nil
local timerRunning = false

function Synthesis.CanCraft(player, recipeId)
	if not player or not player:IsPlayer() then return false, "No active player" end
	local r = Synthesis.RECIPES_BY_ID[recipeId]
	if not r then return false, "Unknown recipe" end
	if activeJob then return false, "Fabricator busy" end

	if r.kind == "fsd_boost" and player.GetFsdJumpBoost and player:GetFsdJumpBoost() >= r.boostMult then
		return false, string.format("FSD already charged (+%d%%)", math.floor((player:GetFsdJumpBoost() - 1.0) * 100 + 0.5))
	end

	for matId, need in pairs(r.cost) do
		if (player:GetMaterialCount(matId) or 0) < need then
			local def = Materials.BY_ID[matId]
			return false, "Insufficient " .. (def and def.name or matId)
		end
	end
	return true
end

local function finishJob()
	if not activeJob then return end
	local job = activeJob
	activeJob = nil

	local player = Game.player
	if not player or not player:exists() or (player.GetHullPercent and player:GetHullPercent() <= 0) then return end
	local r = Synthesis.RECIPES_BY_ID[job.recipeId]
	if not r then return end

	for matId, need in pairs(r.cost) do
		if (player:GetMaterialCount(matId) or 0) < need then
			Event.Queue("onEngineeringToast", "Fabrication aborted: missing materials")
			return
		end
	end
	for matId, need in pairs(r.cost) do
		player:ConsumeMaterial(matId, need)
	end

	local toastMsg
	if r.kind == "consumable" then
		local added = player:AddConsumable(r.consumableId, r.yield or 1)
		if added <= 0 then
			toastMsg = r.name .. " rack full"
		else
			toastMsg = string.format("Fabricated: %s (+%d)", r.name, added)
		end
	elseif r.kind == "fsd_boost" then
		player:SetFsdJumpBoost(r.boostMult)
		local pct = math.floor((r.boostMult - 1.0) * 100 + 0.5)
		toastMsg = string.format("FSD Charged: +%d%% Next Jump Range", pct)
	end

	if toastMsg then
		Event.Queue("onEngineeringToast", toastMsg)
		Comms.Message(toastMsg, "Field Fabricator")
	end
end

function Synthesis.Update()
	if not activeJob then return end
	if Game.time >= activeJob.endTime then
		finishJob()
	end
end

function Synthesis.StartFabrication(recipeId)
	local player = Game.player
	local ok, reason = Synthesis.CanCraft(player, recipeId)
	if not ok then return false, reason end

	activeJob = {
		recipeId = recipeId,
		startTime = Game.time,
		endTime = Game.time + Synthesis.FABRICATION_TIME,
	}

	if not timerRunning then
		timerRunning = true
		Timer:CallEvery(0.25, function()
			Synthesis.Update()
			if not activeJob then
				timerRunning = false
				return true
			end
			return false
		end)
	end

	return true
end

function Synthesis.GetActiveJob()
	Synthesis.Update()
	if not activeJob then return nil end
	local total = math.max(0.01, activeJob.endTime - activeJob.startTime)
	local progress = math.clamp((Game.time - activeJob.startTime) / total, 0, 1)
	local r = Synthesis.RECIPES_BY_ID[activeJob.recipeId]
	return {
		recipeId = activeJob.recipeId,
		name = r and r.name or activeJob.recipeId,
		progress = progress,
		remaining = math.max(0, activeJob.endTime - Game.time),
	}
end

function Synthesis.UseConsumable(consumableId)
	local player = Game.player
	if not player or not player:exists() or (player.GetHullPercent and player:GetHullPercent() <= 0) then return false, "Unavailable" end
	if (player:GetConsumableCount(consumableId) or 0) < 1 then
		return false, "None remaining"
	end

	if consumableId == "overdrive_boost_cell" then
		if player:GetFlightState() ~= "FLYING" then
			return false, "Only usable in normal-space flight"
		end
		if player:TriggerBoostCell() then
			Event.Queue("onEngineeringToast", "Overdrive Boost Cell Activated (3.5s)")
			return true
		end
		return false, "Booster unavailable"
	elseif consumableId == "hull_patch_kit" then
		local curHull = player:GetHullPercent()
		if curHull >= 99.9 then
			return false, "Hull already at 100%"
		end
		if player:ConsumeConsumable("hull_patch_kit", 1) then
			local newHull = math.min(100.0, curHull + 15.0)
			player:SetHullPercent(newHull)
			local msg = string.format("Field Hull Patch Applied (%.0f%%)", newHull)
			Event.Queue("onEngineeringToast", msg)
			Comms.Message(msg, "Field Fabricator")
			return true
		end
	elseif consumableId == "o2_canister" then
		if player:ConsumeConsumable("o2_canister", 1) then
			local msg = "Emergency O2/N2 Reserves Replenished"
			Event.Queue("onEngineeringToast", msg)
			Comms.Message(msg, "Life Support")
			return true
		end
	elseif consumableId == "munitions_pack" then
		if player:ConsumeConsumable("munitions_pack", 1) then
			local msg = "Ordnance & Countermeasures Restocked"
			Event.Queue("onEngineeringToast", msg)
			Comms.Message(msg, "Armory")
			return true
		end
	end

	return false, "Unknown consumable"
end

Event.Register("onGameEnd", function()
	activeJob = nil
	timerRunning = false
end)

return Synthesis
