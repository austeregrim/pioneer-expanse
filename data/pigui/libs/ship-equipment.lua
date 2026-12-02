-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game = require 'Game'
local ShipDef = require 'ShipDef'
local ModelSpinner = require 'PiGui.Modules.ModelSpinner'
local EquipCard = require 'pigui.libs.equip-card'
local EquipSet  = require 'EquipSet'
local PlayerState = require 'PlayerState'
local pigui = require 'Engine'.pigui
local Vector2 = Vector2

local utils = require 'utils'

local Module = require 'pigui.libs.module'
local Outfitter = require 'pigui.libs.equipment-outfitter'

local Lang = require 'Lang'
local StationStorage = require 'modules.StationStorage.StationStorage'
local l = Lang.GetResource("ui-core")
local le = Lang.GetResource("equipment-core")
local ls = Lang.GetResource("ships")

local ui = require 'pigui'
local colors = ui.theme.colors
local icons = ui.theme.icons
local pionillium = ui.fonts.pionillium

local lineSpacing = ui.rescaleUI(Vector2(8, 6))
local iconSize = Vector2(pionillium.body.size)
local noSavedSettings = ui.WindowFlags { 'NoSavedSettings' }

local equipmentInfoTab

---@class UI.EquipmentWidget : UI.Module
---@field New fun(id): self
local EquipmentWidget = utils.class("UI.EquipmentWidget", Module)

-- Equipment item grouping by underlying slot kinds
EquipmentWidget.Sections = {
	{ name = le.CORE_INTERNALS or "Core Internals", types = { "reactor", "thruster", "hyperdrive", "sensor.radar", "hull", "structure" } },
	{ name = le.DEDICATED_AVIONICS or "Dedicated Avionics", types = { "computer", "sensor.discovery_scanner" } },
	{ name = le.WEAPONS, type = "weapon" },
	{ name = le.MISSILES, types = { "pylon", "missile_bay", "missile" } },
	{ name = le.UTILITY_MOUNTS or "Utility Mounts", types = { "utility", "fuel_scoop" } },
	{ name = le.FLEXIBLE_INTERNALS or "Internal Compartments", types = { "internal", "shield", "cabin" } },
}

--
-- =============================================================================
--  Equipment Market Widget
-- =============================================================================
--

---@param equip EquipType
function EquipmentWidget:onBuyItem(equip)
	local player = Game.player
	if self.ship == player then
		local okIns, Insurance = pcall(require, 'modules.Insurance.Insurance')
		if okIns and Insurance and Insurance.HasClaim and Insurance.HasClaim() then
			return
		end
	end

	if self.selectedEquip then
		self:onSellItem(self.selectedEquip)
	end

	if equip:isProto() then
		equip = equip:Instance()
	end

	local buyCost = self.market:getBuyPrice(equip)
	PlayerState.AddMoney(-buyCost)
	self.station:AddEquipmentStock(equip:GetPrototype(), -1)

	assert(self.ship:GetComponent("EquipSet"):Install(equip, self.selectedSlot))

	local okFlightLog, FlightLog = pcall(require, 'modules.FlightLog.FlightLog')
	local okFormat, Format = pcall(require, 'Format')
	if okFlightLog and FlightLog and FlightLog.RecordTransaction then
		local formatMoney = (okFormat and Format and Format.Money) or function(v) return tostring(v) .. " Cr" end
		local eqName = equip:GetPrototype().name or "Ship Module"
		FlightLog.RecordTransaction({
			category = "EQUIPMENT",
			title = string.format("Outfitting: %s (%s)", eqName, formatMoney(-buyCost)),
			amount = -buyCost,
			details = {
				{ "Equipment Module", eqName },
				{ "Order Action", "INSTALL" },
				{ "Module Price", formatMoney(buyCost) },
			},
			note = string.format("Purchased and installed %s on vessel.", eqName)
		})
	end

	self.selectedEquip = self.selectedSlot and equip
	self:buildSections()
end

---@param equip EquipType
function EquipmentWidget:onSellItem(equip)
	assert(self.selectedEquip)
	assert(self.selectedEquip == equip)

	local player = Game.player
	if self.ship == player then
		local okIns, Insurance = pcall(require, 'modules.Insurance.Insurance')
		if okIns and Insurance and Insurance.HasClaim and Insurance.HasClaim() then
			return
		end
	end
	local sellPrice = self.market:getSellPrice(equip)

	PlayerState.AddMoney(sellPrice)
	self.station:AddEquipmentStock(equip:GetPrototype(), 1)

	assert(self.ship:GetComponent("EquipSet"):Remove(equip))

	local okFlightLog, FlightLog = pcall(require, 'modules.FlightLog.FlightLog')
	local okFormat, Format = pcall(require, 'Format')
	if okFlightLog and FlightLog and FlightLog.RecordTransaction then
		local formatMoney = (okFormat and Format and Format.Money) or function(v) return tostring(v) .. " Cr" end
		local eqName = equip:GetPrototype().name or "Ship Module"
		FlightLog.RecordTransaction({
			category = "EQUIPMENT",
			title = string.format("Equipment Sold: %s (+%s)", eqName, formatMoney(sellPrice)),
			amount = sellPrice,
			details = {
				{ "Equipment Module", eqName },
				{ "Order Action", "SELL / REMOVE" },
				{ "Refund Proceeds", formatMoney(sellPrice) },
			},
			note = string.format("Uninstalled and sold %s from vessel.", eqName)
		})
	end

	self.selectedEquip = nil
	self:buildSections()
end

---@param equip EquipType
function EquipmentWidget:onStoreItem(equip)
	assert(self.selectedEquip)
	assert(self.selectedEquip == equip)

	if not self.station or not StationStorage.IsDepositAllowed(self.station) then
		return
	end
	local ok = StationStorage.DepositModuleFromFlagship(self.station, equip)
	if ok then
		ui.playSfx("OK")
		self.selectedEquip = nil
		self:buildSections()
	end
end

---@param moduleUid integer
function EquipmentWidget:onInstallStoredItem(moduleUid)
	local player = Game.player
	if self.ship == player then
		local okIns, Insurance = pcall(require, 'modules.Insurance.Insurance')
		if okIns and Insurance and Insurance.HasClaim and Insurance.HasClaim() then
			return
		end
	end

	local replaced = false
	if self.selectedEquip then
		if StationStorage.IsDepositAllowed(self.station)
			and StationStorage.CanRemoveEquipmentFromShip(self.ship, self.selectedEquip)
			and StationStorage.DepositModuleFromFlagship(self.station, self.selectedEquip) then
			replaced = true
		elseif self.market.canSellEquip then
			self:onSellItem(self.selectedEquip)
			replaced = true
		else
			return
		end
		if replaced then
			self.selectedEquip = nil
		end
	end

	local okInst, instOrErr = StationStorage.InstallModuleToSlot(self.station, moduleUid, self.ship, self.selectedSlot)
	if okInst then
		ui.playSfx("OK")
		self.selectedEquip = self.selectedSlot and instOrErr
	end
	self:buildSections()
end

--
-- =============================================================================
--  Ship Equipment Widget Display
-- =============================================================================
--

function EquipmentWidget:Constructor(id)
	Module.Constructor(self)

	self.market = Outfitter.New()

	self.market:hookMessage("onBuyItem", function(_, item)
		self:onBuyItem(item)

		if self.selectedSlot then
			local nextSlot = self.adjacentSlots[self.selectedSlot]
			if nextSlot and not nextSlot.equip then
				self:onSelectSlot(nextSlot)
			end
		end

		self.market.replaceEquip = self.selectedEquip
		self.market:refresh()
	end)

	self.market:hookMessage("onSellItem", function(_, item)
		self:onSellItem(item)

		self.market.replaceEquip = self.selectedEquip
		self.market:refresh()
	end)

	self.market:hookMessage("onStoreItem", function(_, item)
		self:onStoreItem(item)

		self.market.replaceEquip = self.selectedEquip
		self.market:refresh()
	end)

	self.market:hookMessage("onInstallStoredItem", function(_, moduleUid)
		self:onInstallStoredItem(moduleUid)

		if self.selectedSlot then
			local nextSlot = self.adjacentSlots[self.selectedSlot]
			if nextSlot and not nextSlot.equip then
				self:onSelectSlot(nextSlot)
			end
		end

		self.market.replaceEquip = self.selectedEquip
		self.market:refresh()
	end)

	self.market:hookMessage("onClose", function(_, item)
		self:clearSelection()

		self.market.replaceEquip = nil
		self.market.filterSlot = nil
	end)

	self.market:hookMessage("drawShipSpinner", function(_, size)
		self.modelSpinner:setSize(size)
		self.modelSpinner:draw()
	end)

	---@type Ship
	self.ship = nil
	---@type SpaceStation?
	self.station = nil
	self.showShipNameEdit = false
	self.showEmptySlots = true

	---@type EquipType?
	self.selectedEquip = nil
	---@type HullConfig.Slot?
	self.selectedSlot = nil
	self.selectionActive = false

	self.modelSpinner = ModelSpinner()

	self.showHoveredEquipLocation = false
	self.lastHoveredEquipLine = Vector2(0, 0)
	self.lastHoveredEquipTag = nil

	self.tabs = { equipmentInfoTab }
	self.activeTab = 1

	self.id = id or "EquipmentWidget"

	self.sectionList = {}
	---@type table<HullConfig.Slot, UI.EquipCard.Data>
	self.adjacentSlots = {}
end

function EquipmentWidget:clearSelection()
	self.selectedEquip = nil
	self.selectedSlot = nil
	self.selectionActive = false
end

---@param slotData UI.EquipCard.Data
---@param children table?
function EquipmentWidget:onSelectSlot(slotData, children)
	if not slotData then
		self:clearSelection()
		return
	end

	local isSelected = self.selectedEquip == slotData.equip
		and self.selectedSlot == slotData.slot

	if self.selectionActive and isSelected then
		self:clearSelection()
		return
	end

	if self.station then
		self.selectedSlot = slotData.slot
		self.selectedEquip = slotData.equip
		self.selectionActive = true

		local hasChildren = children and children.count > 0

		self.market.filterSlot = self.selectedSlot
		self.market.replaceEquip = self.selectedEquip

		local canBeSold = not self.selectedEquip or self.selectedEquip:CanBeSold(self.ship)

		self.market.canReplaceEquip = not hasChildren and canBeSold
		self.market.canSellEquip = not (self.selectedSlot and self.selectedSlot.required or hasChildren) and canBeSold

		self.market:refresh()
	end
end

local function sanitizeShipName(raw)
	if not raw then return nil end
	local cleaned = tostring(raw):gsub("[%c]", "")
	cleaned = cleaned:match("^%s*(.-)%s*$")
	if not cleaned or cleaned == "" then return nil end
	if #cleaned > 48 then
		cleaned = cleaned:sub(1, 48):match("^%s*(.-)%s*$")
	end
	return cleaned
end

function EquipmentWidget:onSetShipName(newName)
	local sanitized = sanitizeShipName(newName)
	if sanitized and sanitized ~= "" then
		self.ship:SetShipName(sanitized)
		self.shipNameBuffer = sanitized
	end
end

-- Return the translated name of a slot, falling back to a generic name for the
-- slot type if none is specified.
---@param slot HullConfig.Slot
function EquipmentWidget:getSlotName(slot)
	if slot.i18n_key then
		return Lang.GetResource(slot.i18n_res)[slot.i18n_key]
	end

	local base_type = slot.type:match("([%w_-]+)%.?")
	local i18n_key = (slot.hardpoint and "HARDPOINT_" or "SLOT_") .. base_type:upper()
	return le[i18n_key]
end

function EquipmentWidget:buildSlotSubgroup(equipSet, equip, card)
	local slots = utils.build_array(pairs(equip.provides_slots))
	local subGroup = self:buildSlotGroup(equipSet, equip:GetName(), slots)

	-- Subgroups use the table identity of the parent equipment item as a
	-- stable identifier
	subGroup.id = tostring(equip)

	card.present = subGroup.count
	card.total = subGroup.countMax

	return subGroup
end

function EquipmentWidget:buildSlotGroup(equipSet, name, slots)
	local items = {}
	local children = {}
	local occupied = 0
	local totalWeight = 0

	-- Sort the table of slots lexicographically
	local names = utils.map_table(slots, function(_, slot) return slot, self:getSlotName(slot) end)
	table.sort(slots, function(a, b) return names[a] < names[b] or (names[a] == names[b] and a.id < b.id) end)

	for i, slot in ipairs(slots) do
		local equip = equipSet:GetItemInSlot(slot)

		-- Build item cards for all slots
		local slotData = EquipCard.getDataForEquip(equip)

		slotData.type = names[slot]
		slotData.size = slotData.size or ("S" .. slot.size)
		slotData.count = slotData.count or slot.count
		slotData.slot = slot

		if equip then
			occupied = occupied + 1
			totalWeight = totalWeight + equip.mass

			if equip.provides_slots then
				children[i] = self:buildSlotSubgroup(equipSet, equip, slotData)
				totalWeight = totalWeight + children[i].weight
			end
		end

		local prevCard = items[#items]
		if prevCard and prevCard.slot then
			self.adjacentSlots[prevCard.slot] = slotData
		end

		table.insert(items, slotData)
	end

	return {
		name = name,
		items = items,
		children = children,
		count = occupied,
		countMax = #slots,
		weight = totalWeight
	}
end

function EquipmentWidget:buildSections()
	self.sectionList = {}
	self.adjacentSlots = {}

	local equipSet = self.ship:GetComponent("EquipSet")
	local config = equipSet.config

	for i, section in ipairs(EquipmentWidget.Sections) do
		local slots = {}

		for _, type in ipairs(section.types or { section.type }) do
			for id, slot in pairs(config.slots) do
				local matches = EquipSet.SlotTypeMatches(slot.type, type) and (section.hardpoint == nil or section.hardpoint == slot.hardpoint)

				if matches then
					table.insert(slots, slot)
				end
			end
		end

		table.insert(self.sectionList, self:buildSlotGroup(equipSet, section.name, slots))
	end

	local nonSlot = equipSet:GetInstalledNonSlot()

	-- Sort non-slot equipment by total mass
	table.sort(nonSlot, function(a, b)
		return a.mass > b.mass or (a.mass == b.mass and a:GetName() < b:GetName())
	end)

	local equipCards = {}
	local children = {}
	local equipWeight = 0.0

	for i, equip in ipairs(nonSlot) do
		local card = EquipCard.getDataForEquip(equip)

		equipWeight = equipWeight + equip.mass

		if equip.provides_slots then
			children[i] = self:buildSlotSubgroup(equipSet, equip, card)
			equipWeight = equipWeight + children[i].weight
		end

		table.insert(equipCards, card)
	end

	table.insert(self.sectionList, {
		name = le.MISC_EQUIPMENT,
		items = equipCards,
		children = children,
		count = #nonSlot,
		weight = equipWeight,
		isMiscEquip = true
	})
end

equipmentInfoTab = {
	name = l.EQUIPMENT,
	---@param self UI.EquipmentWidget
	draw = function(self)
		local okPB, PowerBudget = pcall(require, 'PowerBudget')
		if okPB and PowerBudget and PowerBudget.Compute and self.ship then
			local pb = PowerBudget.Compute(self.ship, self.ship.AreHardpointsDeployed and self.ship:AreHardpointsDeployed() or false, self.ship.shipId)
			local cap = math.max(0.1, pb.capacityMW)
			local col = pb.deployedOverload and colors.alertRed or (pb.retractedOverload and colors.alertRed or colors.uiPrimaryLight)
			ui.withFont(pionillium.details, function()
				ui.textColored(col, string.format("Reactor: %.1f MW  |  Retracted: %.1f MW (%.0f%%)  |  Deployed: %.1f MW (%.0f%%)",
					pb.capacityMW, pb.retractedDrawMW, (pb.retractedDrawMW / cap) * 100, pb.deployedDrawMW, (pb.deployedDrawMW / cap) * 100))
				if pb.deployedOverload then
					ui.textColored(colors.alertYellow, "Priority shedding active when hardpoints deploy (P4 -> P3 -> P2).")
				end
			end)
			ui.separator()
		end
		ui.withFont(pionillium.body, function()
			for _, section in ipairs(self.sectionList) do
				self:drawSlotGroup(section)
			end

		end)
	end
}

--
-- =============================================================================
--  Equipment Item Drawing Functions
-- =============================================================================
--

-- Wrapper for EquipCard which handles updating the "last hovered" information
function EquipmentWidget:drawEquipmentItem(data, isSelected)
	local pos = ui.getCursorScreenPos()
	local isClicked, isHovered, size = EquipCard:draw(data, isSelected)

	if isHovered and data.tagName then
		self.showHoveredEquipLocation = true
		self.lastHoveredEquipLine(pos.x + size.x, pos.y + size.y * 0.5)
	end

	return isClicked, isHovered
end

--
-- =============================================================================
--  Equipment Section Drawing Functions
-- =============================================================================
--

-- Show an inline detail on a section header line with optional tooltip
---@param cellEnd Vector2
local function drawHeaderDetail(cellEnd, text, icon, tooltip, textOffsetY)
	local textStart = cellEnd - Vector2(ui.calcTextSize(text).x + lineSpacing.x, 0)
	local iconPos = textStart - Vector2(iconSize.x + lineSpacing.x / 2, 0)

	ui.setCursorPos(iconPos)
	ui.icon(icon, iconSize, colors.white)
	local tl = ui.getItemRect()

	ui.setCursorPos(textStart + Vector2(0, textOffsetY or 0))
	ui.text(text)
	local br = select(2, ui.getItemRect())

	if tooltip and ui.isMouseHoveringRect(tl, br) then
		ui.setTooltip(tooltip)
	end
end

-- Draw an equipment section header
function EquipmentWidget:drawSectionHeader(section, fun)
	-- This function makes heavy use of draw cursor manipulation to achieve
	-- complicated layout goals

	local name = section.name
	local totalWeight = section.weight
	local numItems = section.count
	local maxSlots = section.countMax

	---@type boolean, Vector2, Vector2
	local sectionOpen, contentsPos, cursorPos

	local cellWidth = ui.getContentRegion().x / 5
	local textOffsetY = (pionillium.heading.size - pionillium.body.size) / 2

	ui.withFont(pionillium.heading, function()
		ui.withStyleVars({FramePadding = lineSpacing}, function()

			local nodeFlags = { "FramePadding", (self.showEmptySlots or numItems > 0) and "DefaultOpen" or nil }
			sectionOpen = ui.treeNode(name, nodeFlags)
			contentsPos = ui.getCursorPos()
			ui.sameLine(0, 0)
			cursorPos = ui.getCursorPos() + Vector2(0, lineSpacing.y)

		end)
	end)

	-- Show the total weight of all items in this section
	local weightStr = ui.Format.Mass(totalWeight * 1000, 1)
	local cellEnd = cursorPos + Vector2(ui.getContentRegion().x - lineSpacing.x, 0)
	drawHeaderDetail(cellEnd, weightStr, icons.hull, le.TOTAL_MODULE_WEIGHT, textOffsetY)

	-- For sections with definite slot counts, show the number of used and total slots
	if maxSlots then
		local capacityStr = maxSlots > 0 and string.format("%d/%d", numItems, maxSlots) or tostring(numItems)
		cellEnd = cellEnd - Vector2(cellWidth, 0)
		drawHeaderDetail(cellEnd, capacityStr, icons.antinormal, le.TOTAL_MODULE_CAPACITY, textOffsetY)
	end

	ui.setCursorPos(contentsPos)

	-- setCursorPos must be followed by a dummy if used for resizing
	-- See ImGui::ErrorCheckUsingSetCursorPosToExtendParentBoundaries
	ui.dummy(Vector2(0, 0))

	if sectionOpen then
		fun()
		ui.treePop()
	end

	return sectionOpen
end

function EquipmentWidget:drawOpenHeader(id, defaultOpen, fun)
	local isOpen = pigui.GetBoolState(id, defaultOpen)

	if isOpen then
		ui.treePush(id)
		fun()
		ui.treePop()
	end

	local iconSize = Vector2(ui.getTextLineHeight())

	local clicked = ui.invisibleButton(id, Vector2(ui.getContentRegion().x, ui.getTextLineHeight()))
	local tl, br = ui.getItemRect()

	local color = ui.getButtonColor(ui.theme.buttonColors.transparent, ui.isItemHovered(), ui.isItemActive())
	ui.addRectFilled(tl, br, color, ui.theme.styles.ItemCardRounding, ui.RoundCornersAll)

	ui.addIconSimple((tl + br - iconSize) * 0.5,
		isOpen and icons.chevron_up or icons.chevron_down,
		iconSize, colors.fontDim)

	ui.setItemTooltip(isOpen and l.COLLAPSE or l.EXPAND)

	if clicked then
		pigui.SetBoolState(id, not isOpen)
	end
end

function EquipmentWidget:drawSlotGroup(list)
	local drawList = function()
		for i, card in ipairs(list.items) do

			local equip = card.equip
			local isSelected = self.selectionActive
				and (self.selectedSlot == card.slot and self.selectedEquip == equip)

			if equip or self.showEmptySlots then
				if self:drawEquipmentItem(card, isSelected) then
					self:message("onSelectSlot", card, list.children[i])
				end

				local childSlots = list.children[i]
				if childSlots then
					self:drawSlotGroup(childSlots)
				end
			end

		end

		if self.showEmptySlots and list.isMiscEquip then
			local card = EquipCard.getDataForEquip(nil)
			local isSelected = self.selectionActive and not self.selectedSlot and not self.selectedEquip

			if self:drawEquipmentItem(card, isSelected) then
				self:message("onSelectSlot", card)
			end
		end
	end

	if list.id then
		self:drawOpenHeader(list.id, self.showEmptySlots or list.count > 0, drawList)
	else
		self:drawSectionHeader(list, drawList)
	end
end

--
-- =============================================================================
--  Ship Spinner / Station Market Display
-- =============================================================================
--

function EquipmentWidget:drawShipSpinner()
	local shipDef = ShipDef[self.ship.shipId]
	local hullName = ls[shipDef.i18n_key] or (shipDef and shipDef.name) or self.ship.shipId
	local displayName = (self.ship.shipName and self.ship.shipName ~= "") and self.ship.shipName or hullName

	ui.group(function ()

		ui.withFont(ui.fonts.orbiteer.large, function()
			ui.text(displayName)
			if self.showShipNameEdit then
				ui.sameLine()
				local btnSz = Vector2(ui.getTextLineHeight())
				if ui.iconButton("##editShipNameEquip", icons.pencil, "Rename Vessel", nil, btnSz) then
					self.shipNameBuffer = self.ship.shipName or ""
					ui.openPopup("rename_ship_popup_equip")
				end
			end
		end)
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.fontDim, string.format("%s  •  Reg: %s", hullName, self.ship.label or "----"))
		end)

		if self.showShipNameEdit then
			ui.popup("rename_ship_popup_equip", function()
				ui.text("Rename Vessel:")
				ui.spacing()
				ui.pushItemWidth(ui.rescaleUI(260, Vector2(1920, 1080)))
				local newText, entered = ui.inputText("##RenameEquipShipInput", self.shipNameBuffer or "", "Enter vessel name...", {"EnterReturnsTrue"})
				ui.popItemWidth()
				self.shipNameBuffer = newText
				ui.spacing()
				if ui.button("Save", Vector2(0, 0)) or entered then
					self:message("onSetShipName", self.shipNameBuffer)
					ui.closeCurrentPopup()
				end
				ui.sameLine()
				if ui.button("Cancel", Vector2(0, 0)) then
					ui.closeCurrentPopup()
				end
			end)
		end

		local startPos = ui.getCursorScreenPos()

		self.modelSpinner:setSize(ui.getContentRegion())
		self.modelSpinner:draw()

		-- WIP "physicalized component" display - draw a line between the equipment item
		-- and the location in the ship where it is mounted
		local lineStartPos = self.lastHoveredEquipLine

		-- TODO: disabled until all ships have tag markup for internal components
		if false and self.showHoveredEquipLocation then
			local tagPos = startPos + self.modelSpinner:getTagPos(self.lastHoveredEquipTag)
			local lineTurnPos = lineStartPos + Vector2(40, 0)
			local dir = (tagPos - lineTurnPos):normalized()
			ui.addLine(lineStartPos, lineTurnPos, colors.white, 2)
			ui.addLine(lineTurnPos, tagPos - dir * 4, colors.white, 2)
			ui.addCircle(tagPos, 4, colors.white, 16, 2)
		end

	end)
end

local commsChildFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders' }

function EquipmentWidget:render()
	ui.withFont(pionillium.body, function()
		local leftWidth = math.floor(ui.getContentRegion().x * 0.45)
		ui.child("ShipInfo", Vector2(leftWidth, 0), noSavedSettings, commsChildFlags, function()
			if #self.tabs > 1 then
				self.activeTab = ui.tabBarFont("##tabs", self.tabs, pionillium.heading, self)
			else
				self.tabs[1].draw(self)
			end
		end)

		ui.sameLine(0, lineSpacing.x * 2)

		ui.child("##container", Vector2(0, 0), noSavedSettings, commsChildFlags, function()
			if self.tabs[self.activeTab] == equipmentInfoTab and self.station and self.selectionActive then

				if self.selectionActive then
					self.market:render()
				end

			else
				self:drawShipSpinner()
			end
		end)
	end)
end

function EquipmentWidget:draw()
	-- reset hovered equipment state
	self.showHoveredEquipLocation = false

	self:update()
	self.market:update()

	self:render()
end

function EquipmentWidget:refresh()
	self.selectedEquip = nil
	self.selectedSlot = nil
	self.selectionActive = false
	self.shipNameBuffer = self.ship and (self.ship.shipName or "")

	local shipDef = ShipDef[self.ship.shipId]
	self.modelSpinner:setModel(shipDef.modelName, self.ship:GetSkin(), self.ship.model.pattern)
	self.modelSpinner.spinning = false

	self.market.ship = self.ship
	self.market.station = self.station

	self.market.filterSlot = nil
	self.market.replaceEquip = nil

	self:buildSections()
end

function EquipmentWidget:debugReload()
	package.reimport('pigui.libs.item-card')
	package.reimport('pigui.libs.equip-card')
	package.reimport('pigui.libs.equipment-outfitter')
	package.reimport('modules.Equipment.Stats')
	package.reimport()
end

return EquipmentWidget
