-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Equipment  = require 'Equipment'
local EquipSet   = require 'EquipSet'
local Event      = require 'Event'
local HullConfig = require 'HullConfig'

local SlotMigration = {}

SlotMigration.SCHEMA_VERSION = 2

local pendingEquipSets = setmetatable({}, { __mode = "k" })

local function slotTypeMatches(actualType, filter)
	return EquipSet.SlotTypeMatches(actualType, filter)
end

local function isParentSlotKey(k)
	return type(k) == "string" and not k:find("##", 1, true)
end

--- Check whether a live EquipSet needs v1 -> v2 slot migration.
---@param equipSet EquipSet
---@return boolean
function SlotMigration.NeedsMigration(equipSet)
	if not equipSet then return false end
	if equipSet.slotSchemaVersion ~= SlotMigration.SCHEMA_VERSION then
		return true
	end
	for key, eq in pairs(equipSet.installed or {}) do
		if type(key) == "string" then
			if not equipSet.slotCache or not equipSet.slotCache[key] then
				return true
			end
		elseif type(key) == "number" then
			if eq and eq.slot then
				return true
			end
		end
	end
	if equipSet.config and equipSet.config.slots then
		for slotId, slot in pairs(equipSet.config.slots) do
			if slot.required and not equipSet.installed[slotId] then
				return true
			end
		end
	end
	return false
end

--- Find the best-fitting (smallest sufficient size) free slot matching a predicate.
local function findBestFitSlot(slotsMap, occupiedMap, equipProto, predicate)
	if not equipProto or not equipProto.slot then return nil end
	local bestId, bestSlot = nil, nil
	for slotId, slot in pairs(slotsMap) do
		if not occupiedMap[slotId]
			and ((not slot.hardpoint) == (not equipProto.slot.hardpoint))
			and EquipSet.CompatibleWithSlot(equipProto, slot)
			and (not predicate or predicate(slotId, slot))
		then
			if not bestSlot
				or (slot.size < bestSlot.size)
				or (slot.size == bestSlot.size and slotId < bestId)
			then
				bestId = slotId
				bestSlot = slot
			end
		end
	end
	return bestId, bestSlot
end

--- Pure deterministic migration of a ship's installed items to v2 HullConfig slots.
---@param shipId string
---@param itemList table[] Each entry: { slotId = string|nil, equipId = string, equip = any }
---@return table result
function SlotMigration.MigrateItems(shipId, itemList)
	local config = HullConfig.GetHullConfig(shipId)
	if not config or not config.slots then
		return { placed = {}, loose = itemList or {}, remappedParents = {}, addedDefaults = {}, migrated = false, warnings = {} }
	end

	-- Split into parent/loose items and child subslot items (parent##child)
	local parents = {}
	local children = {}
	for _, entry in ipairs(itemList or {}) do
		local sid = entry.slotId
		if type(sid) == "string" and sid:find("##", 1, true) then
			local parentKey, childKey = sid:match("^([^#]+)##(.+)$")
			table.insert(children, { parentKey = parentKey, childKey = childKey, entry = entry })
		else
			table.insert(parents, entry)
		end
	end

	-- Deterministic order: exact existing keys first, then string keys alphabetically, then numeric loose items
	table.sort(parents, function(a, b)
		local aExact = type(a.slotId) == "string" and config.slots[a.slotId] ~= nil
		local bExact = type(b.slotId) == "string" and config.slots[b.slotId] ~= nil
		if aExact ~= bExact then return aExact end
		local aStr = type(a.slotId) == "string"
		local bStr = type(b.slotId) == "string"
		if aStr ~= bStr then return aStr end
		if aStr and bStr then return a.slotId < b.slotId end
		return tostring(a.equipId) < tostring(b.equipId)
	end)

	local placed = {}
	local occupied = {}
	local loose = {}
	local remappedParents = {}
	local warnings = {}
	local changed = false

	local function getProto(entry)
		if entry.equip and entry.equip.slot ~= nil then
			return entry.equip
		end
		return entry.equipId and Equipment.Get(entry.equipId) or entry.equip
	end

	-- Pass 1: Exact slot ID match where compatible
	local remaining = {}
	for _, entry in ipairs(parents) do
		local proto = getProto(entry)
		local sid = entry.slotId
		if type(sid) == "string" and config.slots[sid] and not occupied[sid] and proto and EquipSet.CompatibleWithSlot(proto, config.slots[sid]) then
			placed[sid] = entry
			occupied[sid] = true
			remappedParents[sid] = sid
		else
			table.insert(remaining, entry)
		end
	end

	-- Pass 2: Explicit legacy mapping by equipment slot type
	local pass3 = {}
	for _, entry in ipairs(remaining) do
		local proto = getProto(entry)
		local st = proto and proto.slot and proto.slot.type or nil
		local newSlotId = nil

		if proto and st then
			if slotTypeMatches(st, "computer.autopilot") then
				newSlotId = findBestFitSlot(config.slots, occupied, proto, function(id) return id == "avionics_autopilot" end)
					or findBestFitSlot(config.slots, occupied, proto, function(_, s) return slotTypeMatches(s.type, "computer") end)
			elseif slotTypeMatches(st, "computer.fsd") or slotTypeMatches(st, "computer.interdictor") or slotTypeMatches(st, "computer.countermeasure") then
				newSlotId = findBestFitSlot(config.slots, occupied, proto, function(id) return id == "avionics_fsd" end)
					or findBestFitSlot(config.slots, occupied, proto, function(_, s) return slotTypeMatches(s.type, "computer") end)
			elseif slotTypeMatches(st, "computer") then
				newSlotId = findBestFitSlot(config.slots, occupied, proto, function(_, s) return s.type == "computer" end)
					or findBestFitSlot(config.slots, occupied, proto)
			elseif slotTypeMatches(st, "sensor.radar") then
				newSlotId = findBestFitSlot(config.slots, occupied, proto, function(id) return id == "sensor" end)
					or findBestFitSlot(config.slots, occupied, proto)
			elseif slotTypeMatches(st, "sensor.discovery_scanner") then
				newSlotId = findBestFitSlot(config.slots, occupied, proto, function(id) return id == "sensor_discovery" end)
					or findBestFitSlot(config.slots, occupied, proto)
			elseif slotTypeMatches(st, "shield") or slotTypeMatches(st, "cabin") or slotTypeMatches(st, "internal") then
				newSlotId = findBestFitSlot(config.slots, occupied, proto, function(_, s) return s.type == "internal" end)
					or findBestFitSlot(config.slots, occupied, proto)
			elseif slotTypeMatches(st, "utility") then
				newSlotId = findBestFitSlot(config.slots, occupied, proto, function(_, s) return slotTypeMatches(s.type, "utility") end)
			elseif slotTypeMatches(st, "weapon") then
				newSlotId = findBestFitSlot(config.slots, occupied, proto, function(_, s) return slotTypeMatches(s.type, "weapon") end)
			else
				newSlotId = findBestFitSlot(config.slots, occupied, proto)
			end
		end

		if newSlotId then
			placed[newSlotId] = entry
			occupied[newSlotId] = true
			if type(entry.slotId) == "string" then
				remappedParents[entry.slotId] = newSlotId
			end
			changed = true
		else
			table.insert(pass3, entry)
		end
	end

	-- Pass 3: Generic best-fit fallback across all remaining compatible slots
	local pass4 = {}
	for _, entry in ipairs(pass3) do
		local proto = getProto(entry)
		local newSlotId = proto and proto.slot and findBestFitSlot(config.slots, occupied, proto) or nil
		if newSlotId then
			placed[newSlotId] = entry
			occupied[newSlotId] = true
			if type(entry.slotId) == "string" then
				remappedParents[entry.slotId] = newSlotId
			end
			changed = true
		else
			table.insert(pass4, entry)
		end
	end

	-- Pass 4: Zero-loss overflow — preserve unplaceable legacy items in loose storage
	for _, entry in ipairs(pass4) do
		table.insert(loose, entry)
		if entry.slotId ~= nil then
			changed = true
			table.insert(warnings, string.format("SlotMigration[%s]: preserved %s in loose storage (no matching v2 slot for %s)",
				tostring(shipId), tostring(entry.equipId), tostring(entry.slotId)))
		end
	end

	-- Pass 5: Required Core Guarantee (e.g. Reactor)
	local addedDefaults = {}
	for slotId, slot in pairs(config.slots) do
		if slot.required and not occupied[slotId] and slot.default then
			local proto = Equipment.Get(slot.default)
			if proto then
				local inst = proto:Instance()
				if inst.SpecializeForShip then
					inst:SpecializeForShip(config)
				end
				if slot.count and inst.SetCount then
					inst:SetCount(slot.count)
				end
				local defEntry = { slotId = slotId, equipId = slot.default, equip = inst }
				placed[slotId] = defEntry
				occupied[slotId] = true
				table.insert(addedDefaults, { slotId = slotId, id = slot.default })
				changed = true
			end
		end
	end

	-- Pass 6: Remap child subslots (parent##child)
	for _, child in ipairs(children) do
		local mappedParent = remappedParents[child.parentKey] or child.parentKey
		local newChildId = mappedParent .. "##" .. child.childKey
		if placed[mappedParent] and not occupied[newChildId] then
			placed[newChildId] = child.entry
			occupied[newChildId] = true
			if newChildId ~= child.entry.slotId then
				changed = true
			end
		else
			table.insert(loose, child.entry)
			changed = true
			table.insert(warnings, string.format("SlotMigration[%s]: preserved sub-slot %s in loose storage",
				tostring(shipId), tostring(child.entry.slotId)))
		end
	end

	return {
		placed = placed,
		loose = loose,
		remappedParents = remappedParents,
		addedDefaults = addedDefaults,
		migrated = changed,
		warnings = warnings,
	}
end

--- Migrate a live EquipSet in-place during Unserialize().
---@param equipSet EquipSet
function SlotMigration.MigrateEquipSet(equipSet)
	if not equipSet or not equipSet.config then return false end
	local shipId = equipSet.config.id or (equipSet.ship and equipSet.ship.shipId)
	if not shipId then return false end

	local itemList = {}
	for k, eq in pairs(equipSet.installed or {}) do
		table.insert(itemList, {
			slotId = (type(k) == "string") and k or nil,
			equipId = eq and eq.id or nil,
			equip = eq,
		})
	end

	local res = SlotMigration.MigrateItems(shipId, itemList)
	for _, w in ipairs(res.warnings) do
		logWarning(w)
	end

	local newInstalled = {}
	for slotId, entry in pairs(res.placed) do
		newInstalled[slotId] = entry.equip
	end
	for _, entry in ipairs(res.loose) do
		table.insert(newInstalled, entry.equip)
	end

	equipSet.installed = newInstalled
	equipSet.cache = {}
	equipSet.cacheIndex = 1
	for k, v in pairs(equipSet.installed) do
		equipSet.cache[v] = k
		if type(k) == "number" and k >= equipSet.cacheIndex then
			equipSet.cacheIndex = k + 1
		end
	end

	equipSet.slotCache = {}
	equipSet.idCache = {}
	equipSet:BuildSlotCache()
	equipSet.slotSchemaVersion = SlotMigration.SCHEMA_VERSION

	pendingEquipSets[equipSet] = true
	return true
end

--- Migrate a serialized equipment list (PlayerFleet or Insurance) in-place.
---@param shipId string
---@param equipList table[]
---@param slotKeyName string? ("slotId" for PlayerFleet, "slot" for Insurance)
function SlotMigration.MigrateStoredList(shipId, equipList, slotKeyName)
	if not shipId or type(equipList) ~= "table" then return equipList end
	slotKeyName = slotKeyName or "slotId"

	local itemList = {}
	for _, item in ipairs(equipList) do
		if type(item) == "table" and item.id then
			table.insert(itemList, {
				slotId = item[slotKeyName],
				equipId = item.id,
				raw = item,
			})
		end
	end

	local res = SlotMigration.MigrateItems(shipId, itemList)
	local out = {}

	local slotKeys = {}
	for slotId in pairs(res.placed) do
		table.insert(slotKeys, slotId)
	end
	table.sort(slotKeys, function(a, b)
		if #a ~= #b then return #a < #b end
		return a < b
	end)

	for _, slotId in ipairs(slotKeys) do
		local entry = res.placed[slotId]
		if entry.raw then
			entry.raw[slotKeyName] = slotId
			table.insert(out, entry.raw)
		else
			table.insert(out, {
				[slotKeyName] = slotId,
				id = entry.equipId,
				integrity = 1.0,
			})
		end
	end

	for _, entry in ipairs(res.loose) do
		if entry.raw then
			entry.raw[slotKeyName] = nil
			table.insert(out, entry.raw)
		end
	end

	return out
end

--- Migrate a new-game-window ShipEquip recovery tree in-place.
---@param shipId string
---@param valueTree table
function SlotMigration.MigrateRecoveryTree(shipId, valueTree)
	if not shipId or type(valueTree) ~= "table" then return valueTree end
	local itemList = {}

	for k, node in pairs(valueTree) do
		if type(k) == "number" and type(node) == "string" then
			table.insert(itemList, { slotId = nil, equipId = node })
		elseif type(k) == "string" then
			if type(node) == "string" then
				table.insert(itemList, { slotId = k, equipId = node })
			elseif type(node) == "table" then
				if node.id then
					table.insert(itemList, { slotId = k, equipId = node.id })
				end
				if type(node.slots) == "table" then
					for subId, subItem in pairs(node.slots) do
						if type(subItem) == "string" then
							table.insert(itemList, { slotId = k .. "##" .. subId, equipId = subItem })
						elseif type(subItem) == "table" and subItem.id then
							table.insert(itemList, { slotId = k .. "##" .. subId, equipId = subItem.id })
						end
					end
				end
			end
		end
	end

	local res = SlotMigration.MigrateItems(shipId, itemList)
	local out = {}
	for slotId, entry in pairs(res.placed) do
		if slotId:find("##", 1, true) then
			local parentKey, childKey = slotId:match("^([^#]+)##(.+)$")
			if type(out[parentKey]) == "string" then
				out[parentKey] = { id = out[parentKey], slots = {} }
			elseif type(out[parentKey]) ~= "table" then
				out[parentKey] = { slots = {} }
			end
			out[parentKey].slots[childKey] = entry.equipId
		else
			if type(out[slotId]) == "table" then
				out[slotId].id = entry.equipId
			else
				out[slotId] = entry.equipId
			end
		end
	end
	for _, entry in ipairs(res.loose) do
		table.insert(out, entry.equipId)
	end
	return out
end

--- Recalculate all ship properties from scratch after slot migration.
local function resyncMigratedShip(equipSet)
	local ship = equipSet and equipSet.ship
	if not ship or not ship:exists() then return end

	-- Recompute mass_cap, equipVolume, and all *_cap cleanly from installed items
	local massCap = 0.0
	local equipVol = 0.0
	local caps = {}

	for _, eq in pairs(equipSet.installed or {}) do
		massCap = massCap + (eq.mass or 0)
		equipVol = equipVol + (eq.volume or 0)
		if eq.capabilities then
			for k, v in pairs(eq.capabilities) do
				caps[k] = (caps[k] or 0) + v
			end
		end
	end

	ship:setprop("mass_cap", massCap)
	ship:setprop("equipVolume", equipVol)
	for k, v in pairs(caps) do
		ship:setprop(k .. "_cap", v)
	end

	if ship.UpdateWeaponSlots then
		ship:UpdateWeaponSlots()
	end

	local gunManager = ship:GetComponent("GunManager")
	if gunManager then
		for slotId, eq in pairs(equipSet.installed or {}) do
			if type(slotId) == "string" and eq and eq.weapon_data then
				if not gunManager:IsWeaponMounted(slotId) then
					gunManager:MountWeapon(slotId, eq.weapon_data)
				end
			end
		end
		gunManager:SetGroupFireWithoutTargeting(0, true)
	end

	ship:UpdateEquipStats()

	local okCI, ComponentIntegrity = pcall(require, 'modules.ComponentIntegrity.ComponentIntegrity')
	if okCI and ComponentIntegrity and ComponentIntegrity.SyncShipSubsystems then
		ComponentIntegrity.SyncShipSubsystems(ship)
	end

	local okPB, PowerBudget = pcall(require, 'PowerBudget')
	if okPB and PowerBudget and PowerBudget.Recalculate then
		PowerBudget.Recalculate(ship)
	end
end

Event.Register("onGameStart", function()
	local Game = require 'Game'
	local migratedPlayer = false
	for equipSet in pairs(pendingEquipSets) do
		resyncMigratedShip(equipSet)
		if Game.player and equipSet.ship == Game.player then
			migratedPlayer = true
		end
	end
	pendingEquipSets = setmetatable({}, { __mode = "k" })

	if migratedPlayer then
		local Comms = require 'Comms'
		Comms.ImportantMessage("Ship outfitting slots upgraded to Modular Slot Architecture v2 (reactor & flexible internal bays assigned).")
	end
end)

return SlotMigration
