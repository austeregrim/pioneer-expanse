-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Economy   = require 'Economy'
local Equipment = require 'Equipment'
local EquipSet  = require 'EquipSet'
local Lang      = require 'Lang'
local utils     = require 'utils'
local PlayerState = require 'PlayerState'
local StationProfiles = require 'StationProfiles'
local StationStorage = require 'modules.StationStorage.StationStorage'

local ui = require 'pigui'

local pionillium = ui.fonts.pionillium
local orbiteer = ui.fonts.orbiteer

local colors = ui.theme.colors
local icons = ui.theme.icons
local styles = ui.theme.styles

local Module = require 'pigui.libs.module'
local EquipCard = require 'pigui.libs.equip-card'
local SortBar = require 'pigui.libs.sort-bar'

local l = Lang.GetResource("ui-core")
local le = Lang.GetResource("equipment-core")

local compare = function(a, b, invert)
	local n = invert and b - a or a - b
	if n > 0 then
		return colors.compareBetter
	elseif n == 0 then
		return colors.font
	else
		return colors.compareWorse
	end
end


local pigui = require 'Engine'.pigui

local framePadding = ui.rescaleUI(Vector2(10, 12))
local function getCustomButtonHeight()
	return framePadding.y * 2.0 + pionillium.heading.size * 1.5
end

local customButton = function(label, icon, infoText, variant)
	local lineHeight = pionillium.heading.size * 1.5
	local height = lineHeight + framePadding.y * 2.0
	local icon_size = Vector2(lineHeight)
	local size = Vector2(ui.getContentRegion().x, height)
	local rounding = styles.ItemCardRounding

	local iconOffset = framePadding + Vector2(rounding, 0)
	local textOffset = iconOffset   + Vector2(icon_size.x + framePadding.x, pionillium.heading.size * 0.25)
	local fontCol = variant == ui.theme.buttonColors.disabled and colors.fontDisabled or colors.font

	local startPos = ui.getCursorScreenPos()

	variant = variant or ui.theme.buttonColors.dark
	local clicked = false

	ui.withButtonColors(variant, function()
		pigui.PushStyleVar("FramePadding", framePadding)
		pigui.PushStyleVar("FrameRounding", rounding)
		clicked = pigui.Button("##" .. label, size)
		pigui.PopStyleVar(2)
	end)

	if ui.isItemHovered() then
		local tl, br = ui.getItemRect()
		ui.addRectFilled(tl, tl + Vector2(rounding, size.y), fontCol, 4, ui.RoundCornersLeft)
	end

	ui.withFont(pionillium.heading, function()
		ui.addIconSimple(startPos + iconOffset, icon, icon_size, fontCol)
		ui.addText(startPos + textOffset, fontCol, label)

		if infoText then
			local calcSize = ui.calcTextSize(infoText)
			local infoTextOffset = Vector2(size.x - (framePadding.x + calcSize.x), textOffset.y)
			ui.addText(startPos + infoTextOffset, fontCol, infoText)
		else
			local endOffset = size.x - framePadding.x
			local width = ui.getTextLineHeight() / 1.6
			ui.addRectFilled(
				startPos + Vector2(endOffset - width, framePadding.y),
				startPos + Vector2(endOffset, height - framePadding.y),
				variant.normal, 4, ui.RoundCornersNone)
		end
	end)

	return clicked
end

--=============================================================================

local EquipCardAvailable = EquipCard.New()
EquipCardAvailable.tooltipStats = false

---@param data UI.EquipmentOutfitter.EquipData
function EquipCardAvailable:tooltipContents(data, isSelected)
	EquipCard.tooltipContents(self, data, isSelected)
	ui.spacing()

	if data.installed then
		ui.withStyleColors({ Text = colors.fontDim }, function()
			ui.withFont(pionillium.details, function()
				ui.textWrapped(l.EQUIPMENT_ALREADY_INSTALLED_HERE)
			end)
		end)
	end
end

---@class UI.EquipmentOutfitter.EquipData : UI.EquipCard.Data
---@field canInstall boolean
---@field canReplace boolean
---@field outOfStock boolean
---@field available boolean
---@field installed boolean
---@field price number
---@field techLevel number

---@class UI.EquipmentOutfitter.EquipCard : UI.EquipCard
local EquipCardUnavailable = EquipCard.New()

EquipCardUnavailable.tooltipStats = false
EquipCardUnavailable.colors = ui.theme.buttonColors.deselected
EquipCardUnavailable.textColor = ui.theme.styleColors.danger_300

---@param data UI.EquipmentOutfitter.EquipData
function EquipCardUnavailable:tooltipContents(data, isSelected)
	EquipCard.tooltipContents(self, data, isSelected)

	ui.spacing()

	ui.withStyleColors({ Text = self.textColor }, function()
		ui.withFont(pionillium.details, function()

			if not data.isCompatible then
				ui.textWrapped(l.NOT_SUPPORTED_ON_THIS_SHIP % { equipment = data.name } .. ".")
			elseif not data.canInstall then
				ui.textWrapped(l.NOT_ENOUGH_SPACE_FOR_EQUIPMENT)
			elseif not data.canReplace then
				ui.textWrapped(l.CANNOT_SELL_NONEMPTY_EQUIP)
			elseif data.outOfStock then
				ui.textWrapped(l.ITEM_IS_OUT_OF_STOCK)
			else
				ui.textWrapped(l.YOU_NOT_ENOUGH_MONEY .. ".")
			end

		end)
	end)
end

--=============================================================================

---@class UI.EquipmentOutfitter : UI.Module
---@field New fun(): self
local Outfitter = utils.class("UI.EquipmentOutfitter", Module)

Outfitter.SortKeys = {
	{ id = "name", label = l.NAME_OBJECT },
	{ id = "mass", label = l.MASS },
	{ id = "volume", label = l.VOLUME },
	{ id = "price", label = l.PRICE },
}

---@type table<string, fun(a: UI.EquipmentOutfitter.EquipData, b: UI.EquipmentOutfitter.EquipData): boolean>
Outfitter.SortFuncs = {
	name = function(a, b)
		return a.name < b.name
	end,
	mass = function(a, b)
		return a.equip.mass < b.equip.mass or (a.equip.mass == b.equip.mass and a.name < b.name)
	end,
	volume = function(a, b)
		return a.equip.volume < b.equip.volume or (a.equip.volume == b.equip.volume and a.name < b.name)
	end,
	price = function(a, b)
		return a.price < b.price or (a.price == b.price and a.name < b.name)
	end,
	default = function(a, b)
		if a.equip.slot then
			return a.equip.slot.size < b.equip.slot.size
				or (a.equip.slot.size == b.equip.slot.size and a.name < b.name)
		else
			return a.name < b.name
		end
	end
}

function Outfitter:Constructor()
	Module.Constructor(self)

	self.ship = nil ---@type Ship
	self.station = nil ---@type SpaceStation
	self.filterSlot = nil ---@type HullConfig.Slot?
	self.replaceEquip = nil ---@type EquipType?
	self.canReplaceEquip = false
	self.canSellEquip = false
	self.sourceMode = "MARKET" -- "MARKET" | "VAULT"

	self.sortId = nil ---@type string?
	self.sortState = nil ---@type integer?

	self.equipmentList = {} ---@type UI.EquipmentOutfitter.EquipData[]
	self.selectedEquip = nil ---@type UI.EquipmentOutfitter.EquipData?
	self.currentEquip = nil ---@type UI.EquipCard.Data?

	self.compare_stats = nil ---@type { label: string, a: EquipType.UI.Stats?, b: EquipType.UI.Stats? }[]?
end

function Outfitter:getStoredEquipmentCount()
	local vault = self.station and StationStorage.GetVault(self.station)
	return StationStorage.GetVaultModuleCount(vault)
end

--==================
-- Helper functions
--==================

function Outfitter:stationHasTech(level)
	if level ~= "MILITARY" then
		return self.station.techLevel >= level
	else
		level = 11
		return self.station.techLevel == level
	end
end

-- Override to support e.g. custom equipment shops
---@return EquipType[]
function Outfitter:getAvailableEquipment()
	local equipSet = self.ship:GetComponent('EquipSet')
	local shipConfig = equipSet.config
	local hasNativeHyperdriveSlot = #equipSet:GetAllSlotsOfType("hyperdrive") > 0
	local slotCount = self.filterSlot and self.filterSlot.count

	return utils.map_table(Equipment.new, function(id, equip)

		if not equip.purchasable or not self.station:GetEquipmentStock(equip) then
			return id, nil
		end

		if not EquipSet.CompatibleWithSlot(equip, self.filterSlot) then
			return id, nil
		end

		if hasNativeHyperdriveSlot and equip.slot and EquipSet.SlotTypeMatches(equip.slot.type, "internal.hyperdrive") then
			return id, nil
		end

		-- Instance the equipment item if we need to modify it for the ship it's installed in
		if slotCount or equip.SpecializeForShip then
			equip = equip:Instance()
		end

		-- Some equipment items might change their details based on the ship they're installed in
		if equip.SpecializeForShip then
			equip:SpecializeForShip(shipConfig)
		end

		-- Some slots collapse multiple equipment items into a single logical item
		-- Those slots are treated as all-or-nothing for less confusion
		if slotCount then
			equip:SetCount(slotCount)
		end

		return id, equip
	end)
end

---@param e EquipType
function Outfitter:getStock(e)
	return self.station:GetEquipmentStock(e:GetPrototype())
end

-- Cost of the equipment item if buying
function Outfitter:getBuyPrice(e)
	local proto = e:GetPrototype()
	local rawPrice = rawget(e, "price")
	local stationPrice = self.station:GetEquipmentPrice(proto)
	if rawPrice and proto.price and proto.price > 0 then
		return math.max(1, math.floor(rawPrice * (stationPrice / proto.price) + 0.5))
	end
	return rawPrice or stationPrice
end

-- Money gained from equipment item if selling
function Outfitter:getSellPrice(e)
	-- If the item instance has a specific price, use that instead of the station price
	-- TODO: the station should instead have a price modifier that adjusts the price of an equipment item
	return (rawget(e, "price") or self.station:GetEquipmentPrice(e:GetPrototype())) * Economy.BaseResellPriceModifier
end

-- Purchase price of an item less the sale cost of the old item
function Outfitter:getInstallPrice(e)
	return self:getBuyPrice(e) - (self.replaceEquip and self:getSellPrice(self.replaceEquip) or 0)
end

local function fmt_number(val) return ui.Format.Number(val, 0) end

-- Prepend information about the current station's stocking information to an equipment item's detailed stats
---@param data UI.EquipCard.Data
function Outfitter:modifyEquipmentStats(data)
	local stock = self:getStock(data.equip) or 0

	table.insert(data.stats, 1, { l.AVAILABLE_STOCK, icons.cargo_crate, stock, fmt_number })
	table.insert(data.stats, 2, { l.TECH_LEVEL, icons.station_orbital_large, data.equip.tech_level, fmt_number })
end

function Outfitter:buildEquipmentList()
	local currentProto = self.replaceEquip and self.replaceEquip:GetPrototype()
	local equipSet = self.ship:GetComponent("EquipSet")
	local shipConfig = equipSet.config
	local money = PlayerState.GetMoney()

	self.currentEquip = self.replaceEquip and EquipCard.getDataForEquip(self.replaceEquip) or nil

	if self.currentEquip then
		self:modifyEquipmentStats(self.currentEquip)
	end

	if self.sourceMode == "VAULT" and self.station then
		local vault = StationStorage.GetVault(self.station)
		local list = {}
		for _, rec in ipairs((vault and vault.modules) or {}) do
			local inst = StationStorage.InstantiateRecordForConfig(rec, shipConfig)
			if inst then
				local isCompat = false
				local canInstall = false
				if self.filterSlot then
					local countOk = (self.filterSlot.count == nil) or ((rec.count or 1) == self.filterSlot.count)
					isCompat = countOk and EquipSet.CompatibleWithSlot(inst, self.filterSlot)
					canInstall = isCompat and equipSet:CanInstallInSlot(self.filterSlot, inst)
				else
					isCompat = not inst.slot
					canInstall = isCompat and equipSet:CanInstallLoose(inst)
				end

				if isCompat then
					local data = EquipCard.getDataForEquip(inst, self.replaceEquip)
					data.isStored = true
					data.storedUid = rec.uid
					data.storedRec = rec
					data.price = 0
					data.count = 1
					data.isCompatible = true
					data.canInstall = canInstall
					data.canReplace = not self.replaceEquip or self.canReplaceEquip
					data.available = data.canInstall and data.canReplace
					local integPct = math.floor(((rec.integrity or 1.0) * 100) + 0.5)
					data[#data] = { nil, string.format("VAULT (%d%%)", integPct) }
					table.insert(list, data)
				end
			end
		end
		self.equipmentList = list
		self:sortEquipmentList()
		return
	end

	local equipment = self:getAvailableEquipment()

	---@type EquipType[]
	local equipList = {}

	for _, v in pairs(equipment) do
		table.insert(equipList, v)
	end

	self.equipmentList = utils.map_array(equipList, function(equip)
		local data = EquipCard.getDataForEquip(equip, self.replaceEquip)
		---@cast data UI.EquipmentOutfitter.EquipData

		data.price = self:getBuyPrice(equip)
		data.count = self:getStock(equip)

		self:modifyEquipmentStats(data)

		if self.filterSlot then
			data.isCompatible = EquipSet.CompatibleWithSlot(equip, self.filterSlot)
			data.canInstall = data.isCompatible and equipSet:CanInstallInSlot(self.filterSlot, equip)
		else
			-- For loose install, "compatibility" means "is slotless equipment"
			data.isCompatible = not equip.slot
			data.canInstall = equipSet:CanInstallLoose(equip)
		end

		data.canReplace = not self.replaceEquip or self.canReplaceEquip

		data.outOfStock = data.count <= 0

		data.available = data.canInstall and data.canReplace and not data.outOfStock
		    and money >= self:getInstallPrice(equip)

		-- Replace condition widget with price instead (clean Format.Money already includes 'Cr' suffix)
		data[#data] = { nil, ui.Format.Money(data.price) }

		if equip:GetPrototype() == currentProto then
			data.type = l.INSTALLED
			data.installed = true
		end

		return data
	end)

	self:sortEquipmentList()
end

function Outfitter:sortEquipmentList()
	local sortFunc = self.sortId and Outfitter.SortFuncs[self.sortId] or Outfitter.SortFuncs.default

	table.sort(self.equipmentList, function(a, b)
		return not sortFunc(a, b) ~= (not self.sortState or self.sortState > 0)
	end)
end

local emptyStats = {}

function Outfitter:buildCompareStats()
	local a = self.selectedEquip and self.selectedEquip.stats or emptyStats
	local b = self.currentEquip and self.currentEquip.stats or emptyStats

	local out = {}

	if a and b then
		local s1 = 1
		local s2 = 1

		-- A bit messy, but essentially inserts the shared prefix of the array
		-- followed by the leftover values from A and then the leftover values
		-- from B.
		while s1 <= #a or s2 <= #b do
			local stat_a = a[s1]
			local stat_b = b[s2]

			if s1 == s2 and stat_a and stat_b and stat_a[1] == stat_b[1] then
				table.insert(out, { label = stat_a[1], a = stat_a, b = stat_b })
				s1 = s1 + 1
				s2 = s2 + 1
			elseif stat_a then
				table.insert(out, { label = stat_a[1], a = stat_a, b = nil })
				s1 = s1 + 1
			elseif stat_b then
				table.insert(out, { label = stat_b[1], a = nil, b = stat_b})
				s2 = s2 + 1
			end
		end
	elseif a then
		out = utils.map_array(a, function(v) return { label = v[1], a = v, b = nil } end)
	elseif b then
		out = utils.map_array(b, function(v) return { label = v[1], a = nil, b = v } end)
	end

	self.compare_stats = out
end

--==================
-- Message handlers
--==================

---@param item UI.EquipmentOutfitter.EquipData
function Outfitter:onSelectItem(item)
	self.selectedEquip = item
	self:buildCompareStats()
end

---@param item EquipType
function Outfitter:onBuyItem(item)
	self.selectedEquip = nil
end

---@param item EquipType
function Outfitter:onSellItem(item)
	self.selectedEquip = nil
end

---@param item EquipType
function Outfitter:onStoreItem(item)
	self.selectedEquip = nil
end

---@param moduleUid integer
function Outfitter:onInstallStoredItem(moduleUid)
	self.selectedEquip = nil
end

function Outfitter:onSetSort(id, state)
	self.sortId = id
	self.sortState = state

	self:sortEquipmentList()
end

function Outfitter:onClose()
	return
end

function Outfitter:refresh()
	self.selectedEquip = nil

	if not self.ship or not self.station then
		self.equipmentList = {}
		return
	end

	self:buildEquipmentList()
	self:buildCompareStats()
end

--==================
-- Render functions
--==================

function Outfitter:drawEquipmentItem(data, isSelected)
	if data.available then
		return EquipCardAvailable:draw(data, isSelected)
	else
		return EquipCardUnavailable:draw(data, isSelected)
	end
end

---@param data UI.EquipmentOutfitter.EquipData
function Outfitter:drawBuyButton(data)
	local icon = icons.autopilot_dock
	if data.isStored then
		local variant = data.available and ui.theme.buttonColors.selected or ui.theme.buttonColors.disabled
		if customButton("Install from Vault: " .. (data.name or ""), icon, "FREE", variant) and data.available then
			self:message("onInstallStoredItem", data.storedUid)
		end
		return
	end

	local price_text = ui.Format.Money(self:getInstallPrice(data.equip))

	-- TODO: currently, you are prevented from buying a duplicate item
	-- This does not take into account per-item information like item condition (when implemented)
	local can_buy = data.available and not data.installed
	local variant = can_buy and ui.theme.buttonColors.dark or ui.theme.buttonColors.disabled

	if customButton(l.BUY_EQUIP % data, icon, price_text, variant) and data.available then
		self:message("onBuyItem", data.equip)
	end
end

---@param data UI.EquipCard.Data
function Outfitter:drawSellButton(data)
	local icon = icons.autopilot_undock_illegal
	local price_text = ui.Format.Money(self:getSellPrice(data.equip))

	local variant = self.canSellEquip and ui.theme.buttonColors.dark or ui.theme.buttonColors.disabled
	if customButton(l.SELL_EQUIP % data, icon, price_text, variant) and self.canSellEquip then
		self:message("onSellItem", data.equip)
	end
end

---@param data UI.EquipCard.Data
function Outfitter:drawStoreButton(data)
	if not self.station or not StationStorage.IsDepositAllowed(self.station) then
		return
	end
	local vault = StationStorage.GetVault(self.station)
	local usedMods = StationStorage.GetVaultModuleCount(vault)
	local _, maxMods = StationStorage.GetLimits()
	local okRem, remReason = StationStorage.CanRemoveEquipmentFromShip(self.ship, data.equip)
	local canStore = self.canSellEquip and okRem and (usedMods < maxMods)
	local variant = canStore and ui.theme.buttonColors.dark or ui.theme.buttonColors.disabled

	if customButton("Store in Resident Vault", icons.cargo_crate, string.format("VAULT %d/%d", usedMods, maxMods), variant) and canStore then
		self:message("onStoreItem", data.equip)
	elseif not canStore and ui.isItemHovered() then
		local tip = (usedMods >= maxMods and "Resident module vault is full.")
			or (not okRem and remReason)
			or "Cannot store a required or occupied slot."
		ui.setTooltip(tip)
	end
end

function Outfitter:drawSortRow()
	local newId, newState, changed = SortBar.draw("sort", Outfitter.SortKeys, self.sortId, self.sortState, { allowReset = true })
	if changed then
		self:message("onSetSort", newId, newState)
	end
end

---@param label string
---@param stat_a EquipType.UI.Stats?
---@param stat_b EquipType.UI.Stats?
function Outfitter:renderCompareRow(label, stat_a, stat_b)
	ui.tableNextColumn()
	ui.text(label)

	local icon_size = Vector2(ui.getTextLineHeight())
	local ref_val = (stat_a or stat_b)[3]
	local default = (type(ref_val) == "number" or ref_val == "MILITARY") and 0 or ""
	local cmp_a, cmp_b = default, default

	if stat_a then
		cmp_a = stat_a[3] == "MILITARY" and 11 or stat_a[3]
	end
	if stat_b then
		cmp_b = stat_b[3] == "MILITARY" and 11 or stat_b[3]
	end
	local color = compare(cmp_a, cmp_b, (stat_a or stat_b)[5])
		or colors.font

	local icon = (stat_a or stat_b)[2]
	local format = (stat_a or stat_b)[4]

	ui.tableNextColumn()
	ui.icon(icon, icon_size, colors.font)
	ui.sameLine()

	if stat_a and stat_a[3] == "MILITARY" then
		ui.icon(icons.shield_other, icon_size, color)
	else
		ui.textColored(color, stat_a and format(stat_a[3]) or format(default))
	end

	ui.tableNextColumn()
	ui.icon(icon, icon_size, colors.font)
	ui.sameLine()

	if stat_b and stat_b[3] == "MILITARY" then
		ui.icon(icons.shield_other, icon_size, color)
	else
		ui.textColored(color, stat_b and format(stat_b[3]) or format(default))
	end
end

function Outfitter:renderCompareStats()
	if self.selectedEquip then
		ui.group(function()
			ui.text(l.SELECTED .. ":")

			ui.withFont(pionillium.heading, function()
				ui.text(self.selectedEquip.name)
			end)
		end)
	end

	if self.currentEquip then
		ui.sameLine()

		ui.group(function()
			ui.textAligned(l.EQUIPPED .. ":", 1.0)

			ui.withFont(pionillium.heading, function()
				ui.textAligned(self.currentEquip.name, 1.0)
			end)
		end)
	end

	ui.separator()
	ui.spacing()

	-- Draw the equipment description.
	-- If present, the tooltip is used as a heading followed by the description
	local equip = self.selectedEquip and self.selectedEquip.equip
	              or self.currentEquip and self.currentEquip.equip
	              or nil
	if equip then
		ui.textWrapped(equip:GetDescription())
		local flavour = equip:GetFlavourText()
		if flavour and flavour ~= "" then
			ui.spacing()
			ui.textWrapped(flavour)
		end
	end

	ui.spacing()

	if self.compare_stats then

		if ui.beginTable("##CompareEquipStats", 3) then

			ui.tableSetupColumn("##name", { "WidthStretch" })
			ui.tableSetupColumn("##selected", { "WidthFixed" })
			ui.tableSetupColumn("##current", { "WidthFixed" })

			for _, row in ipairs(self.compare_stats) do
				ui.tableNextRow()
				self:renderCompareRow(row.label, row.a, row.b)
			end

			ui.endTable()

		end -- render equipment stats

	end -- render equipment details

end

function Outfitter:render()

	local spacing = ui.getItemSpacing()
	local panelWidth = (ui.getContentRegion().x - spacing.x * 4.0) / 2
	local depositAllowed = self.station and StationStorage.IsDepositAllowed(self.station)
	local storedCount = self:getStoredEquipmentCount()

	if self.sourceMode == "VAULT" and not depositAllowed and storedCount == 0 then
		self.sourceMode = "MARKET"
		self:refresh()
	end

	ui.child("##ListPane", Vector2(panelWidth, 0), ui.WindowFlags { 'NoScrollbar', 'NoScrollWithMouse' }, ui.ChildFlags { 'NavFlattened' }, function()

		ui.withStyleVars({ FrameRounding = 4 }, function()
			ui.withFont(orbiteer.heading, function()
				local okGn, gn = pcall(require, 'pigui.libs.gamepad-nav')
				if okGn and gn and gn.isGamepadActive() and not gn.modalOpen
					and not (ui.wasNavCancelConsumed and ui.wasNavCancelConsumed())
					and gn.consumeCancel() then
					self:message("onClose")
					ui.playSfx("Cancel")
				end
				if ui.iconButton("back", icons.decrease_thick, l.CLOSE, nil, nil, styles.IconButtonPadding * 1.5) then
					self:message("onClose")
				end

				ui.sameLine()

				ui.alignTextToFramePadding()
				if self.sourceMode == "VAULT" then
					ui.text("RESIDENT VAULT MODULES")
				else
					ui.text(self.replaceEquip and l.REPLACE_EQUIPMENT or l.AVAILABLE_FOR_PURCHASE)
				end
			end)

			local profile = self.station and (self.station.GetStationProfile and self.station:GetStationProfile() or StationProfiles.Classify(self.station))
			if profile then
				ui.withFont(pionillium.details, function()
					local tlLabel = (self.station.techLevel == 11) and "MILITARY (TL 11)" or string.format("TL %d", self.station.techLevel or 1)
					ui.textColored(colors.uiPrimaryLight or colors.font, string.format("%s  //  %s", profile.shortLabel, tlLabel))
					if ui.isItemHovered() then
						ui.setTooltip(string.format("%s\n\nOutfitting Focus: %s\nPricing: %s", profile.label, profile.equipFocus, profile.priceHint))
					end
				end)
			end

			if depositAllowed or storedCount > 0 then
				if ui.button("Market Stock##outfitter_src_mkt", Vector2(0, 0), self.sourceMode == "MARKET" and ui.theme.buttonColors.selected or ui.theme.buttonColors.dark) then
					if self.sourceMode ~= "MARKET" then
						self.sourceMode = "MARKET"
						self:refresh()
					end
				end
				ui.sameLine()
				if ui.button(string.format("Resident Vault (%d)##outfitter_src_vault", storedCount), Vector2(0, 0), self.sourceMode == "VAULT" and ui.theme.buttonColors.selected or ui.theme.buttonColors.dark) then
					if self.sourceMode ~= "VAULT" then
						self.sourceMode = "VAULT"
						self:refresh()
					end
				end
			end

			self:drawSortRow()
		end)


		ui.spacing()

		local buttonLineHeight = 0.0
		local btnSpacing = ui.getItemSpacing()
		local numButtons = 0

		if self.selectedEquip then
			numButtons = numButtons + 1
		end

		if self.currentEquip then
			numButtons = numButtons + 1
			if depositAllowed then
				numButtons = numButtons + 1
			end
		end

		if numButtons > 0 then
			buttonLineHeight = numButtons * (getCustomButtonHeight() + btnSpacing.y) + btnSpacing.y * 3.0 + 6.0
		end

		local listChildFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'NavFlattened' }
		ui.child("##EquipmentList", Vector2(0, -buttonLineHeight), nil, listChildFlags, function()
			if #self.equipmentList == 0 then
				ui.spacing()
				ui.withStyleColors({ Text = colors.fontDim }, function()
					if self.sourceMode == "VAULT" then
						ui.textWrapped("No compatible modules stored in your Resident Vault for this slot.")
					else
						ui.textWrapped(StationProfiles.GetRecommendedPurposeForSlot(self.filterSlot))
					end
				end)
			else
				for i, data in ipairs(self.equipmentList) do
					local clicked = false
					if data.isStored then
						ui.withID("ov_" .. tostring(data.storedUid), function()
							clicked = self:drawEquipmentItem(data, data == self.selectedEquip)
						end)
					else
						ui.withID("mkt_" .. tostring(i), function()
							clicked = self:drawEquipmentItem(data, data == self.selectedEquip)
						end)
					end

					if clicked then
						self:message("onSelectItem", data)
					end

					local doubleClicked = clicked and ui.isMouseDoubleClicked(0)

					if doubleClicked and data.available then
						if data.isStored then
							self:message("onInstallStoredItem", data.storedUid)
						else
							self:message("onBuyItem", data.equip)
						end
					end
				end
			end
		end)

		if self.selectedEquip or self.currentEquip then
			ui.separator()
			ui.spacing()
		end

		if self.selectedEquip then
			self:drawBuyButton(self.selectedEquip)
		end

		if self.currentEquip then
			self:drawSellButton(self.currentEquip)
			self:drawStoreButton(self.currentEquip)
		end

	end)

	ui.sameLine(0, spacing.x * 4)

	local linePos = ui.getCursorScreenPos() - Vector2(spacing.x * 2, 0)
	ui.addLine(linePos, linePos + Vector2(0, ui.getContentRegion().y), ui.theme.styleColors.gray_500, 2.0)

	ui.group(function()
		local scannerSize = Vector2(panelWidth, (ui.getContentRegion().y - ui.getItemSpacing().y) / 2.0)

		ui.child("##EquipmentDetails", Vector2(panelWidth, scannerSize.y), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders' }, function()

			if self.selectedEquip or self.currentEquip then

				ui.withFont(pionillium.body, function()
					self:renderCompareStats()
				end)

			end

		end)

		self:drawShipSpinner(scannerSize)
	end)

end

function Outfitter:drawShipSpinner(size)
	-- Override this in an owning widget to draw a ship spinner
end

return Outfitter
