-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game = require 'Game'
local Format = require "Format"
local ui = require 'pigui'
local debugView = require 'pigui.views.debug'
local Commodities = require 'Commodities'
local Equipment   = require 'Equipment'
local EquipSet    = require 'EquipSet'
local PlayerState = require 'PlayerState'
local amount = 1000

local Legal = require "Legal"
local utils = require "utils"
local Lang = require 'Lang'
local l = Lang.GetResource("ui-core")

-- build list of all crime types:
local crime_types = {}
for k, _ in pairs(Legal.CrimeType) do
	table.insert(crime_types, k)
end

local Character = require "Character"

local commodities = {}
local commodities_name = {}
local selected_commodity = 0
local cargo_amount = 0

local get_commodities = function()
	for _, commodity in pairs(Commodities) do
		table.insert(commodities, commodity)
	end

	table.sort(commodities, function(a, b) return a:GetName() < b:GetName() end)

	for _, commodity in ipairs(commodities) do
		table.insert(commodities_name, commodity:GetName())
	end
end

local equipment = {}
local selected_equip = 0
local selected_slot_id = nil
local debug_equip_status = nil

local get_equipment = function()
	for id, equip in pairs(Equipment.new) do
		table.insert(equipment, { "{} (S{})" % { equip:GetName(), equip.slot and equip.slot.size or "-" }, equip })
	end

	table.sort(equipment, function(a, b) return a[1] < b[1] end)
end

local function getCompatibleSlots(equipSet, proto)
	local slots = {}
	if not proto or not proto.slot then return slots end

	for slotId, slot in pairs(equipSet.slotCache or {}) do
		if slot.hardpoint == proto.slot.hardpoint and EquipSet.CompatibleWithSlot(proto, slot) then
			table.insert(slots, {
				id = slotId,
				slot = slot,
				occupant = equipSet:GetItemInSlot(slot),
			})
		end
	end

	table.sort(slots, function(a, b) return a.id < b.id end)
	return slots
end

local function findConflictingUniqueItems(equipSet, proto, targetSlot)
	local conflicts = {}
	if not proto or not proto.capabilities then return conflicts end

	local occupant = targetSlot and equipSet:GetItemInSlot(targetSlot) or nil
	local checkTrade = (proto.capabilities.trade_computer or 0) > 0
	local checkHyper = (proto.capabilities.hyperclass or 0) > 0
	if not checkTrade and not checkHyper then return conflicts end

	for _, item in pairs(equipSet.installed) do
		if item ~= occupant and item.capabilities then
			if (checkTrade and (item.capabilities.trade_computer or 0) > 0)
				or (checkHyper and (item.capabilities.hyperclass or 0) > 0)
			then
				table.insert(conflicts, item)
			end
		end
	end

	return conflicts
end

local function removeEquipSafely(equipSet, item)
	if not item then return end
	if item.provides_slots then
		for _, subSlot in pairs(item.provides_slots) do
			local subItem = equipSet:GetItemInSlot(subSlot)
			if subItem then
				removeEquipSafely(equipSet, subItem)
			end
		end
	end
	equipSet:Remove(item)
end

debugView.registerTab("debug-player", {
	icon = ui.theme.icons.personal,
	label = "Player Debug",
	show = function() return Game.player ~= nil end,
	draw = function()
		ui.text("State: " .. Game.player:GetFlightState())

		-- Reputation
		Character.persistent.player.reputation = ui.sliderInt("Reputation", Character.persistent.player.reputation, 0, 512)
		ui.sameLine()
		ui.text(Character.persistent.player:GetReputationRating())

		-- Kills
		Character.persistent.player.killcount = ui.sliderInt("Kills", Character.persistent.player.killcount, 0, 6000)
		ui.sameLine()
		ui.text(Character.persistent.player:GetCombatRating())

		-- Ship hull condition
		local hull = ui.sliderInt("Hull", Game.player.hullPercent, 0, 100)
		Game.player:SetHullPercent(hull)

		if ui.collapsingHeader("Money", {"DefaultOpen"}) then
			-- args: label, default, min, max, (optional: str format)
			amount = ui.sliderInt("Amount", amount, 0, 100000)
			if ui.button("Give money", Vector2(100, 0)) then
				PlayerState.AddMoney(amount)
			end
			ui.sameLine()
			ui.text("Current money: " .. Format.Money(PlayerState.GetMoney()))
		end
		ui.separator()

		if ui.collapsingHeader("Crime", {}) then

			ui.text("ADD CRIMINAL CHARGES:")
			local selected_crime = 0
			for i, v in pairs(crime_types) do
				if ui.selectable(v:lower(), selected_crime == i, {}) then
					Legal:notifyOfCrime(Game.player, crime_types[i])
				end
			end

			ui.dummy(Vector2(0,10))
			-- CRIME
			local crimes, fine = PlayerState.GetCrimeOutstanding()
			if #utils.build_array(pairs(crimes)) > 0 then
				ui.text(l.OUTSTANDING_FINES)
				for k,v in pairs(crimes) do
					ui.text(v.count.."\t"..Legal.CrimeType[k].name)
				end
				ui.text("Fine:\t".. tostring(fine))
			end

			ui.dummy(Vector2(0,10))
			local past_crimes, _ = PlayerState.GetCrimeRecord()
			if #utils.build_array(pairs(past_crimes)) > 0 then
				ui.text(l.CRIMINAL_RECORD)
				for k,v in pairs(past_crimes) do
					local s = v.count.."\t"..Legal.CrimeType[k].name
					ui.text(s, Vector2(100, 0))
				end
			end
		end

		-- Add equipment
		if ui.collapsingHeader("Equipment") then

			if #equipment == 0 then
				get_equipment()
			end

			local active_equip = equipment[selected_equip]

			ui.comboBox("##Selected", active_equip and active_equip[1] or "<None>", function()
				for i, pair in ipairs(equipment) do
					if ui.selectable(pair[1], selected_equip == i) then
						selected_equip = i
						active_equip = pair
						selected_slot_id = nil
						debug_equip_status = nil
					end
				end
			end)

			if active_equip then
				local proto = active_equip[2]
				local equipSet = Game.player:GetComponent('EquipSet')

				if not proto.slot then
					ui.sameLine()
					if ui.button("Install##dbgEquip") then
						local inst = proto:Instance()
						if inst.SpecializeForShip then
							inst:SpecializeForShip(equipSet.config)
						end
						if equipSet:CanInstallLoose(inst) and equipSet:Install(inst) then
							debug_equip_status = "Installed " .. proto:GetName()
						else
							debug_equip_status = "Insufficient equipment volume for " .. proto:GetName()
						end
					end
					ui.text("Slot Status: Loose Item")
				else
					local compatSlots = getCompatibleSlots(equipSet, proto)
					if #compatSlots == 0 then
						ui.text("Slot Status: No compatible slot on this hull")
					else
						local selectedEntry = nil
						if selected_slot_id then
							for _, entry in ipairs(compatSlots) do
								if entry.id == selected_slot_id then
									selectedEntry = entry
									break
								end
							end
						end

						if not selectedEntry then
							local checkTrade = proto.capabilities and (proto.capabilities.trade_computer or 0) > 0
							local checkHyper = proto.capabilities and (proto.capabilities.hyperclass or 0) > 0
							if checkTrade or checkHyper then
								for _, entry in ipairs(compatSlots) do
									local occ = entry.occupant
									if occ and occ.capabilities and (
										(checkTrade and (occ.capabilities.trade_computer or 0) > 0)
										or (checkHyper and (occ.capabilities.hyperclass or 0) > 0)
									) then
										selectedEntry = entry
										break
									end
								end
							end
							if not selectedEntry then
								for _, entry in ipairs(compatSlots) do
									if not entry.occupant then
										selectedEntry = entry
										break
									end
								end
							end
							selectedEntry = selectedEntry or compatSlots[1]
							selected_slot_id = selectedEntry.id
						end

						local function formatSlotLabel(entry)
							local occName = entry.occupant and entry.occupant:GetName() or "Empty"
							return string.format("%s [%s]", entry.id, occName)
						end

						ui.comboBox("##SelectedSlot", formatSlotLabel(selectedEntry), function()
							for _, entry in ipairs(compatSlots) do
								if ui.selectable(formatSlotLabel(entry), entry.id == selected_slot_id) then
									selected_slot_id = entry.id
									selectedEntry = entry
									debug_equip_status = nil
								end
							end
						end)

						local targetSlot = selectedEntry.slot
						local occupant = selectedEntry.occupant
						local conflicts = findConflictingUniqueItems(equipSet, proto, targetSlot)
						local needVol = proto.volume or 0
						local reclaimedVol = (occupant and occupant.volume or 0)
						for _, c in ipairs(conflicts) do
							reclaimedVol = reclaimedVol + (c.volume or 0)
						end
						local hasVolume = (equipSet:GetFreeVolume() + reclaimedVol) >= needVol
						local btnLabel = (occupant or #conflicts > 0) and "Replace##dbgEquip" or "Install##dbgEquip"

						ui.sameLine()
						if ui.button(btnLabel) then
							if not hasVolume then
								debug_equip_status = "Insufficient equipment volume for " .. proto:GetName()
							else
								---@type EquipType
								local inst = proto:Instance()
								if inst.SpecializeForShip then
									inst:SpecializeForShip(equipSet.config)
								end
								if targetSlot.count then
									inst:SetCount(targetSlot.count)
								end

								for _, c in ipairs(conflicts) do
									removeEquipSafely(equipSet, c)
								end
								if occupant then
									removeEquipSafely(equipSet, occupant)
								end

								if equipSet:CanInstallInSlot(targetSlot, inst) and equipSet:Install(inst, targetSlot) then
									debug_equip_status = string.format("Installed %s in %s", proto:GetName(), selectedEntry.id)
								else
									debug_equip_status = string.format("Failed to install %s in %s", proto:GetName(), selectedEntry.id)
								end
							end
						end

						if not hasVolume then
							ui.text("Slot Status: Insufficient equipment volume")
						elseif occupant then
							ui.text("Slot Status: Will replace " .. occupant:GetName())
						elseif #conflicts > 0 then
							ui.text("Slot Status: Will replace " .. conflicts[1]:GetName())
						else
							ui.text("Slot Status: Available (" .. selectedEntry.id .. ")")
						end
					end
				end

				if debug_equip_status then
					ui.text(debug_equip_status)
				end
			end

		end

		-- Load up on commodities
		if ui.collapsingHeader("Cargo", {}) then  -- {"OpenOnDoubleClick"}

			---@type CargoManager
			local cargoMgr = Game.player:GetComponent('CargoManager')
			local free_space = cargoMgr:GetFreeSpace()

			ui.nextItemWidth(-1.0)
			cargo_amount = ui.sliderInt("##CommodityAmount", math.min(cargo_amount, free_space), 0, free_space)

			if #commodities == 0 then
				get_commodities()
			end

			if ui.button("Buy commodity") then
				cargoMgr:AddCommodity(commodities[selected_commodity + 1], cargo_amount)
			end

			ui.sameLine()
			ui.nextItemWidth(-1.0)

			local _
			_, selected_commodity = ui.combo("##Commodities", selected_commodity, commodities_name)

		end

	end
})
