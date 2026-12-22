-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local ui              = require 'pigui'
local Game            = require 'Game'
local Format          = require 'Format'
local EquipSet        = require 'EquipSet'
local StationView     = require 'pigui.views.station-view'
local EquipCard       = require 'pigui.libs.equip-card'
local MaterialIcons   = require 'pigui.libs.material-icons'
local EquipmentWidget = require 'pigui.libs.ship-equipment'
local PageLayout      = require 'pigui.libs.page-layout'
local Materials       = require 'modules.Engineering.Materials'
local Workshops       = require 'modules.Engineering.Workshops'

local colors       = ui.theme.colors
local icons        = ui.theme.icons
local buttonColors = ui.theme.buttonColors
local pionillium   = ui.fonts.pionillium
local orbiteer     = ui.fonts.orbiteer
local Vector2      = _G.Vector2
local Color        = _G.Color

local rescale       = ui.rescaleUI(Vector2(1, 1), Vector2(1920, 1080))
local itemSpace     = Vector2(6 * rescale.x, 6 * rescale.y)
local childFlags    = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'NavFlattened' }
local noScrollFlags = ui.WindowFlags { 'NoScrollbar', 'NoScrollWithMouse' }

local EquipCardWorkshop = EquipCard.New()
EquipCardWorkshop.tooltipStats = true

local EquipCardWorkshopDim = EquipCard.New()
EquipCardWorkshopDim.tooltipStats = true
EquipCardWorkshopDim.colors = buttonColors.deselected
EquipCardWorkshopDim.iconColor = colors.fontDim

local BAY_ORDER = {
	{ key = "industrial", short = "Industrial" },
	{ key = "high_tech",  short = "High-Tech" },
	{ key = "mining",     short = "Mining/Refinery" },
	{ key = "military",   short = "Military" },
	{ key = "lawless",    short = "Syndicate" },
}

local selectedSlotKey = nil
local moduleFilter    = "ALL" -- "ALL" | "HERE"
local activeModeTab   = "UPGRADES" -- "UPGRADES" | "EXCHANGE"
local exchangeFromId  = Materials.LIST[1] and Materials.LIST[1].id or nil
local exchangeToId    = Materials.LIST[2] and Materials.LIST[2].id or nil
local statusMsg       = nil
local statusIsErr     = false

local function setStatus(msg, isErr)
	statusMsg = msg
	statusIsErr = isErr == true
end

local function isModuleAvailableHere(entry, specs)
	for _, bp in ipairs(entry.blueprints) do
		if specs[bp.workshop] then return true end
	end
	for _, ex in ipairs(entry.experimentals) do
		if specs[ex.workshop] then return true end
	end
	return false
end

local function getSectionIndexForEquip(equip)
	local stype = equip and equip.slot and equip.slot.type
	if not stype then
		return #EquipmentWidget.Sections + 1
	end
	for idx, sec in ipairs(EquipmentWidget.Sections) do
		for _, t in ipairs(sec.types or { sec.type }) do
			if EquipSet.SlotTypeMatches(stype, t) then
				return idx
			end
		end
	end
	return #EquipmentWidget.Sections + 1
end

local function collectInstalledModules(ship, specs)
	local out = {}
	local equipSet = ship and ship:GetComponent('EquipSet')
	if not equipSet or not equipSet.installed then return out end

	for slotKey, equip in pairs(equipSet.installed) do
		if equip then
			local bps = Workshops.GetBlueprintsForEquipment(equip)
			local exps = Workshops.GetExperimentalsForEquipment(equip)
			if #bps > 0 or #exps > 0 then
				local entry = {
					slotKey = tostring(slotKey),
					equip = equip,
					blueprints = bps,
					experimentals = exps,
					sectionIdx = getSectionIndexForEquip(equip),
				}
				entry.availableHere = isModuleAvailableHere(entry, specs)
				table.insert(out, entry)
			end
		end
	end
	table.sort(out, function(a, b)
		if a.sectionIdx ~= b.sectionIdx then
			return a.sectionIdx < b.sectionIdx
		end
		if a.equip:GetName() ~= b.equip:GetName() then
			return a.equip:GetName() < b.equip:GetName()
		end
		return a.slotKey < b.slotKey
	end)
	return out
end

local function formatTierDelta(statKey, mult)
	local pct = math.floor(((mult or 1.0) - 1.0) * 100 + 0.5)
	return string.format("+%d%%", pct)
end

local function drawWorkshopBayStrip(specs)
	ui.withFont(pionillium.details, function()
		local availW = ui.getContentRegion().x
		local headerTxt = "WORKSHOP BAYS:"
		ui.textColored(colors.fontDim, headerTxt)
		local curX = ui.calcTextSize(headerTxt).x
		local padX = 8 * rescale.x
		local padY = 3 * rescale.y
		local gap  = 8 * rescale.x

		for _, b in ipairs(BAY_ORDER) do
			local active = specs[b.key] == true
			local ws = Workshops.SPECIALIZATIONS[b.key]
			local label = (active and "✓ " or "— ") .. b.short
			local textW = ui.calcTextSize(label).x
			local badgeSize = Vector2(textW + padX * 2, ui.getTextLineHeight() + padY * 2)

			if curX > 0 and (curX + gap + badgeSize.x) > availW then
				ui.newLine()
				curX = 0
			elseif curX > 0 then
				ui.sameLine(0, gap)
				curX = curX + gap
			end

			local pos = ui.getCursorScreenPos()
			ui.dummy(badgeSize)
			local tl, br = ui.getItemRect()

			local bgCol = active and Color(24, 58, 42, 225) or Color(26, 28, 34, 190)
			local brCol = active and colors.econProfit or Color(65, 70, 82, 160)
			local txCol = active and colors.econProfit or colors.fontDim
			ui.addRectFilled(tl, br, bgCol, 4, ui.RoundCornersAll)
			ui.addRect(tl, br, brCol, 4, ui.RoundCornersAll, 1.0)
			ui.addText(pos + Vector2(padX, padY), txCol, label)

			if ui.isItemHovered() and ws then
				ui.setTooltip(string.format("%s (%s)\n%s",
					ws.name, active and "ACTIVE AT THIS STATION" or "Not Available Here", ws.summary))
			end

			curX = curX + badgeSize.x
		end
	end)
end

local function drawModulesLeftPaneContents(modules, selectedEntry, specs)
	local availCount = 0
	for _, m in ipairs(modules) do
		if m.availableHere then availCount = availCount + 1 end
	end

	ui.textColored(colors.uiPrimaryLight, "INSTALLED SHIP MODULES")
	ui.withFont(pionillium.details, function()
		ui.textColored(colors.fontDim, "Upgrades are bound to the module and preserved in Resident Station Storage.")
	end)
	ui.spacing()

	-- Filter pills: All Engineerable | Available Here
	local availW = ui.getContentRegion().x
	local gap = 6 * rescale.x
	local btnW = math.floor((availW - gap) * 0.5)
	ui.withFont(pionillium.details, function()
		if ui.button(string.format("All Engineerable (%d)##ws_flt_all", #modules), Vector2(btnW, 24 * rescale.y),
			moduleFilter == "ALL" and buttonColors.selected or buttonColors.dark) then
			moduleFilter = "ALL"
		end
		ui.sameLine(0, gap)
		if ui.button(string.format("Available Here (%d)##ws_flt_here", availCount), Vector2(btnW, 24 * rescale.y),
			moduleFilter == "HERE" and buttonColors.selected or buttonColors.dark) then
			moduleFilter = "HERE"
		end
	end)
	ui.separator()

	ui.child("ws_modules_scroll", Vector2(0, 0), nil, ui.ChildFlags { 'NavFlattened' }, function()
		local grouped = {}
		for _, m in ipairs(modules) do
			if moduleFilter == "ALL" or m.availableHere then
				grouped[m.sectionIdx] = grouped[m.sectionIdx] or {}
				table.insert(grouped[m.sectionIdx], m)
			end
		end

		local anyShown = false
		for sIdx = 1, (#EquipmentWidget.Sections + 1) do
			local list = grouped[sIdx]
			if list and #list > 0 then
				anyShown = true
				local secDef = EquipmentWidget.Sections[sIdx]
				local secName = secDef and secDef.name or "Misc Equipment"

				local isOpen = false
				ui.withFont(pionillium.heading, function()
					isOpen = ui.treeNode(string.format("%s (%d)##ws_sec_%d", secName, #list, sIdx), { "FramePadding", "DefaultOpen" })
				end)

				if isOpen then
					for _, m in ipairs(list) do
						local cardData = EquipCard.getDataForEquip(m.equip)
						if m.availableHere then
							cardData.type = "Upgradable Here"
						else
							local firstBp = m.blueprints[1] or m.experimentals[1]
							local ws = firstBp and Workshops.SPECIALIZATIONS[firstBp.workshop]
							cardData.type = ws and ("Needs " .. (firstBp.workshop:gsub("_", " "))) or "Other Station"
						end

						local isSel = (selectedEntry and m.slotKey == selectedEntry.slotKey)
						local renderer = m.availableHere and EquipCardWorkshop or EquipCardWorkshopDim
						local clicked = renderer:draw(cardData, isSel)
						if clicked then
							selectedSlotKey = m.slotKey
							selectedEntry = m
						end
					end
					ui.treePop()
				end
			end
		end

		if not anyShown then
			ui.spacing()
			ui.textColored(colors.fontDim, "No installed modules can be upgraded at this station's bays. Switch to 'All Engineerable' to inspect required station types.")
		end
	end)

	return selectedEntry
end

local function drawModuleSummaryHeader(eq)
	local cardData = EquipCard.getDataForEquip(eq)
	local curMod = rawget(eq, "appliedMod")

	ui.icon(cardData.icon or icons.equipment, Vector2(36 * rescale.x, 36 * rescale.y), colors.uiPrimaryLight)
	ui.sameLine(0, 10 * rescale.x)
	ui.group(function()
		ui.withFont(orbiteer.heading, function()
			ui.textColored(colors.uiPrimaryLight, eq:GetName())
		end)
		ui.withFont(pionillium.details, function()
			local slotStr = eq.slot and string.format("Slot: %s (S%d)", tostring(eq.slot.type), eq.slot.size or 1) or "Internal Module"
			ui.textColored(colors.fontDim, slotStr)
		end)
	end)

	ui.spacing()
	ui.withStyleColors({
		ChildBg = Color(20, 26, 34, 220),
		Border  = (curMod and (curMod.tier or 0) > 0) and colors.econProfit or Color(70, 78, 92, 180),
	}, function()
		ui.child("ws_cur_spec", Vector2(-1, 0), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY', 'NavFlattened' }, function()
			if curMod and curMod.blueprintId and (curMod.tier or 0) > 0 then
				local curBp = Workshops.BLUEPRINTS[curMod.blueprintId]
				local pips = ""
				for t = 1, 3 do
					pips = pips .. (t <= curMod.tier and "[■]" or "[□]")
				end
				ui.textColored(colors.econProfit, string.format("ACTIVE BLUEPRINT: %s   %s Tier %d/3",
					curBp and curBp.name or curMod.blueprintId, pips, curMod.tier))
			else
				ui.textColored(colors.fontDim, "ACTIVE SPECIFICATION: Factory Stock (No Blueprint Installed)")
			end

			if curMod and curMod.experimentalId then
				local ex = Workshops.EXPERIMENTALS[curMod.experimentalId]
				ui.textColored(Color(255, 195, 70, 255), "EXPERIMENTAL OVERRIDE: " .. (ex and ex.name or curMod.experimentalId))
			end

			if curMod and curMod.statMultipliers then
				local keys = {}
				for k, _ in pairs(curMod.statMultipliers) do table.insert(keys, k) end
				table.sort(keys)
				for _, k in ipairs(keys) do
					ui.withFont(pionillium.details, function()
						ui.textColored(colors.econProfit, "• " .. Workshops.FormatStatBonus(k, curMod.statMultipliers[k]))
					end)
				end
			end
		end)
	end)
end

local function drawBlueprintsRightPaneContents(station, player, specs, selectedEntry)
	if not selectedEntry then
		ui.textColored(colors.fontDim, "Select an installed ship module on the left to inspect compatible Workshop blueprints.")
		return
	end

	local eq = selectedEntry.equip
	local curMod = rawget(eq, "appliedMod")

		drawModuleSummaryHeader(eq)
		ui.spacing()
		ui.separator()
		ui.spacing()

		ui.textColored(colors.uiPrimaryLight, "AVAILABLE BLUEPRINTS (DETERMINISTIC TIER 1–3)")
		ui.spacing()

		for _, bp in ipairs(selectedEntry.blueprints) do
			local curTier = (curMod and curMod.blueprintId == bp.id) and (curMod.tier or 0) or 0
			local nextTier = math.min(3, curTier + 1)
			local tierDef = bp.tiers[nextTier]
			local wsInfo = Workshops.SPECIALIZATIONS[bp.workshop]
			local bayActive = specs[bp.workshop] == true

			ui.withStyleColors({
				ChildBg = Color(24, 28, 36, 225),
				Border  = (curTier >= 3) and colors.econProfit or (bayActive and Color(75, 130, 185, 200) or Color(65, 70, 82, 160)),
			}, function()
				ui.child("ws_bp_card_" .. bp.id, Vector2(-1, 0), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY', 'NavFlattened' }, function()
					local cardW = ui.getContentRegion().x

					-- Title + Bay Badge
					ui.textColored(colors.white, bp.name)
					local bayTag = bayActive and "✓ Active Bay" or ("Requires: " .. (wsInfo and wsInfo.name or bp.workshop))
					local bayCol = bayActive and colors.econProfit or Color(255, 175, 70, 255)
					ui.withFont(pionillium.details, function()
						local tagW = ui.calcTextSize(bayTag).x
						ui.sameLine(math.max(0, cardW - tagW + ui.getWindowPadding().x))
						ui.textColored(bayCol, bayTag)
					end)

					ui.withFont(pionillium.details, function()
						ui.textColored(colors.fontDim, bp.desc)
					end)
					ui.spacing()

					-- Tier 1 / 2 / 3 Progression Strip
					ui.withFont(pionillium.details, function()
						for t = 1, 3 do
							local tDef = bp.tiers[t]
							local tCol = colors.fontDim
							if t <= curTier then
								tCol = colors.econProfit
							elseif t == nextTier and curTier < 3 then
								tCol = Color(90, 215, 255, 255)
							end
							ui.textColored(tCol, string.format("T%d: %s", t, formatTierDelta(bp.statKey, tDef.mult)))
							if t < 3 then
								ui.sameLine(0, 14 * rescale.x)
							end
						end
					end)

					if curTier >= 3 then
						ui.spacing()
						ui.textColored(colors.econProfit, "MAX TIER 3 INSTALLED (" .. Workshops.FormatStatBonus(bp.statKey, bp.tiers[3].mult) .. ")")
					elseif tierDef then
						ui.spacing()
						local curMult = (curTier > 0 and bp.tiers[curTier]) and bp.tiers[curTier].mult or 1.0
						ui.textColored(colors.white, string.format("Next Upgrade (Tier %d): %s  ->  %s",
							nextTier,
							formatTierDelta(bp.statKey, curMult),
							Workshops.FormatStatBonus(bp.statKey, tierDef.mult)))

						if curMod and curMod.blueprintId and curMod.blueprintId ~= bp.id and (curMod.tier or 0) > 0 then
							local prevBp = Workshops.BLUEPRINTS[curMod.blueprintId]
							ui.withFont(pionillium.details, function()
								ui.textColored(Color(255, 185, 65, 255),
									string.format("Notice: Installing this blueprint replaces your current %s (Tier %d) modification.",
										prevBp and prevBp.name or curMod.blueprintId, curMod.tier))
							end)
						end

						ui.spacing()
						MaterialIcons.DrawCostChips(player, tierDef.cost, { width = cardW })
						ui.spacing()

						local canAfford = (require 'PlayerState'.GetMoney() >= tierDef.fee)
						ui.textColored(canAfford and colors.econProfit or colors.econLoss,
							"Workshop Fee: " .. Format.Money(tierDef.fee))

						local ok, reason = Workshops.CanApplyBlueprint(station, player, eq, bp.id, nextTier)
						local btnW = 220 * rescale.x
						ui.sameLine(math.max(0, cardW - btnW + ui.getWindowPadding().x))
						local btnText = ok and string.format("Craft & Install Tier %d##craft_%s", nextTier, bp.id)
							or string.format("Locked (%s)##craft_l_%s", reason or "Unavailable", bp.id)
						if ui.button(btnText, Vector2(btnW, 28 * rescale.y), ok and buttonColors.default or buttonColors.disabled) then
							if ok then
								local applied, msg = Workshops.ApplyBlueprint(station, player, eq, bp.id, nextTier)
								setStatus(msg, not applied)
							else
								setStatus(reason, true)
							end
						end
					end
				end)
			end)
			ui.spacing()
		end

		if #selectedEntry.experimentals > 0 then
			ui.separator()
			ui.spacing()
			ui.textColored(Color(255, 195, 70, 255), "TRADE-OFF EXPERIMENTAL OVERRIDES (SYNDICATE RIG)")
			ui.spacing()

			for _, ex in ipairs(selectedEntry.experimentals) do
				local isInstalled = (curMod and curMod.experimentalId == ex.id)
				local ok, reason = Workshops.CanApplyExperimental(station, player, eq, ex.id)
				local bayActive = specs[ex.workshop] == true

				ui.withStyleColors({
					ChildBg = Color(28, 24, 30, 225),
					Border  = isInstalled and colors.econProfit or (bayActive and Color(215, 145, 55, 200) or Color(65, 70, 82, 160)),
				}, function()
					ui.child("ws_exp_card_" .. ex.id, Vector2(-1, 0), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY', 'NavFlattened' }, function()
						local cardW = ui.getContentRegion().x
						ui.textColored(colors.white, ex.name)
						local bayTag = isInstalled and "✓ Installed" or (bayActive and "✓ Syndicate Rig Active" or "Requires Syndicate / Frontier")
						local bayCol = (isInstalled or bayActive) and colors.econProfit or Color(255, 175, 70, 255)
						ui.withFont(pionillium.details, function()
							local tagW = ui.calcTextSize(bayTag).x
							ui.sameLine(math.max(0, cardW - tagW + ui.getWindowPadding().x))
							ui.textColored(bayCol, bayTag)
						end)

						ui.withFont(pionillium.details, function()
							ui.textColored(colors.fontDim, ex.desc)
						end)
						ui.spacing()
						MaterialIcons.DrawCostChips(player, ex.cost, { width = cardW })
						ui.spacing()

						local canAfford = (require 'PlayerState'.GetMoney() >= ex.fee)
						ui.textColored(canAfford and colors.econProfit or colors.econLoss, "Rig Fee: " .. Format.Money(ex.fee))

						local btnW = 220 * rescale.x
						ui.sameLine(math.max(0, cardW - btnW + ui.getWindowPadding().x))
						local btnText = isInstalled and ("Installed##exp_inst_" .. ex.id)
							or (ok and ("Install " .. ex.name .. "##exp_" .. ex.id)
							or ("Locked (" .. (reason or "Unavailable") .. ")##exp_l_" .. ex.id))
						if ui.button(btnText, Vector2(btnW, 28 * rescale.y), (ok and not isInstalled) and buttonColors.default or buttonColors.disabled) then
							if ok and not isInstalled then
								local applied, msg = Workshops.ApplyExperimental(station, player, eq, ex.id)
								setStatus(msg, not applied)
							elseif not isInstalled then
								setStatus(reason, true)
							end
						end
					end)
				end)
				ui.spacing()
			end
		end
end

local function drawExchangeGiveList(player)
	ui.textColored(colors.uiPrimaryLight, "GIVE (2 UNITS PER BATCH)")
	ui.textColored(colors.fontDim, "Select a surplus material to trade away.")
	ui.separator()
	ui.child("ws_ex_from_scroll", Vector2(0, 0), nil, ui.ChildFlags { 'NavFlattened' }, function()
		for _, mat in ipairs(Materials.LIST) do
			local cnt = (player.GetMaterialCount and player:GetMaterialCount(mat.id)) or 0
			local isSel = (exchangeFromId == mat.id)
			local canGive = cnt >= 2
			local rowStart = ui.getCursorScreenPos()
			local rowW = ui.getContentRegion().x
			local rowH = 26 * rescale.y

			local tl = Vector2(rowStart.x - 2 * rescale.x, rowStart.y)
			local br = Vector2(rowStart.x + rowW, rowStart.y + rowH)
			local selAct = ui.selectable("##ws_from_" .. mat.id, isSel, { "AllowOverlap" }, Vector2(rowW, rowH))
			local focused = ui.isItemFocused and ui.isItemFocused() or false
			local hovered = ui.isItemHovered()
			if selAct then
				exchangeFromId = mat.id
			end
			if isSel then
				ui.addRectFilled(tl, br, colors.tableSelection, 3, ui.RoundCornersAll)
			elseif hovered or focused then
				ui.addRectFilled(tl, br, colors.tableHighlight, 3, ui.RoundCornersAll)
			end
			if focused then
				ui.addRect(tl, br, colors.uiPrimaryLight, 3, ui.RoundCornersAll, 1.8)
			end
			ui.setCursorScreenPos(rowStart)

			ui.addCursorPos(Vector2(2 * rescale.x, 3 * rescale.y))
			MaterialIcons.DrawIcon(mat.id, 20 * rescale.x)
			ui.sameLine(0, 8 * rescale.x)
			ui.textColored(canGive and colors.white or colors.fontDim, mat.name)
			local cntTxt = string.format("%d / %d", cnt, mat.cap or Materials.DEFAULT_CAP)
			local cntW = ui.calcTextSize(cntTxt).x
			ui.sameLine(math.max(0, rowW - cntW - 4 * rescale.x))
			ui.textColored(canGive and colors.econProfit or colors.fontDim, cntTxt)
		end
	end)
end

local function drawExchangeReceiveAndDesk(station, player)
	ui.textColored(colors.uiPrimaryLight, "REFINERY MATERIAL EXCHANGE (2 : 1)")
	ui.textColored(colors.fontDim, "Select a target material below to receive 1 unit per 2 surplus units traded.")
	ui.spacing()

	local deskH = 96 * rescale.y
	local listH = math.max(120 * rescale.y, ui.getContentRegion().y - deskH - 8 * rescale.y)

	ui.child("ws_ex_to_scroll", Vector2(0, listH), nil, childFlags, function()
		ui.textColored(colors.uiPrimaryLight, "RECEIVE (1 UNIT PER BATCH)")
		ui.separator()
		for _, mat in ipairs(Materials.LIST) do
			local cnt = (player.GetMaterialCount and player:GetMaterialCount(mat.id)) or 0
			local cap = mat.cap or Materials.DEFAULT_CAP
			local isSel = (exchangeToId == mat.id)
			local validTarget = (mat.id ~= exchangeFromId) and (cnt < cap)
			local rowStart = ui.getCursorScreenPos()
			local rowW = ui.getContentRegion().x
			local rowH = 26 * rescale.y

			local tl = Vector2(rowStart.x - 2 * rescale.x, rowStart.y)
			local br = Vector2(rowStart.x + rowW, rowStart.y + rowH)
			local selAct = ui.selectable("##ws_to_" .. mat.id, isSel, { "AllowOverlap" }, Vector2(rowW, rowH))
			local focused = ui.isItemFocused and ui.isItemFocused() or false
			local hovered = ui.isItemHovered()
			if selAct then
				exchangeToId = mat.id
			end
			if isSel then
				ui.addRectFilled(tl, br, colors.tableSelection, 3, ui.RoundCornersAll)
			elseif hovered or focused then
				ui.addRectFilled(tl, br, colors.tableHighlight, 3, ui.RoundCornersAll)
			end
			if focused then
				ui.addRect(tl, br, colors.uiPrimaryLight, 3, ui.RoundCornersAll, 1.8)
			end
			ui.setCursorScreenPos(rowStart)

			ui.addCursorPos(Vector2(2 * rescale.x, 3 * rescale.y))
			MaterialIcons.DrawIcon(mat.id, 20 * rescale.x)
			ui.sameLine(0, 8 * rescale.x)
			ui.textColored(validTarget and colors.white or colors.fontDim, mat.name)
			local cntTxt = string.format("%d / %d", cnt, cap)
			local cntW = ui.calcTextSize(cntTxt).x
			ui.sameLine(math.max(0, rowW - cntW - 4 * rescale.x))
			ui.textColored(validTarget and colors.uiPrimaryLight or colors.fontDim, cntTxt)
		end
	end)

	ui.spacing()

	local fromMat = Materials.BY_ID[exchangeFromId] or Materials.LIST[1]
	local toMat   = Materials.BY_ID[exchangeToId] or Materials.LIST[2]
	local fromCnt = (player.GetMaterialCount and player:GetMaterialCount(fromMat.id)) or 0
	local toCnt   = (player.GetMaterialCount and player:GetMaterialCount(toMat.id)) or 0
	local toCap   = toMat.cap or Materials.DEFAULT_CAP

	MaterialIcons.DrawIcon(fromMat.id, 24 * rescale.x)
	ui.sameLine(0, 8 * rescale.x)
	ui.textColored(colors.white, string.format("%s (%d)", fromMat.name, fromCnt))
	ui.sameLine(0, 14 * rescale.x)
	ui.textColored(colors.uiPrimaryLight, "2 : 1   ->")
	ui.sameLine(0, 14 * rescale.x)
	MaterialIcons.DrawIcon(toMat.id, 24 * rescale.x)
	ui.sameLine(0, 8 * rescale.x)
	ui.textColored(colors.econProfit, string.format("%s (%d / %d)", toMat.name, toCnt, toCap))

	ui.spacing()

	local can1  = (fromMat.id ~= toMat.id) and (fromCnt >= 2)  and (toCnt < toCap)
	local can5  = (fromMat.id ~= toMat.id) and (fromCnt >= 10) and (toCnt <= toCap - 5)
	local can10 = (fromMat.id ~= toMat.id) and (fromCnt >= 20) and (toCnt <= toCap - 10)

	if ui.button("Exchange 2 -> 1##ex_1", Vector2(150 * rescale.x, 28 * rescale.y), can1 and buttonColors.default or buttonColors.disabled) and can1 then
		local ok, msg = Workshops.ExchangeMaterials(station, player, fromMat.id, toMat.id, 1)
		setStatus(msg, not ok)
	end
	ui.sameLine(0, 8 * rescale.x)
	if ui.button("Exchange 10 -> 5##ex_5", Vector2(160 * rescale.x, 28 * rescale.y), can5 and buttonColors.default or buttonColors.disabled) and can5 then
		local ok, msg = Workshops.ExchangeMaterials(station, player, fromMat.id, toMat.id, 5)
		setStatus(msg, not ok)
	end
	ui.sameLine(0, 8 * rescale.x)
	if ui.button("Exchange 20 -> 10##ex_10", Vector2(170 * rescale.x, 28 * rescale.y), can10 and buttonColors.default or buttonColors.disabled) and can10 then
		local ok, msg = Workshops.ExchangeMaterials(station, player, fromMat.id, toMat.id, 10)
		setStatus(msg, not ok)
	end
end

local function drawWorkshop()
	local player  = Game.player
	local station = player and player:GetDockedWith()
	if not player or not station then
		PageLayout.drawTwoPanel("WorkshopLeftPane", "WorkshopRightPane", function()
			ui.textColored(colors.fontDim, "Dock at a starport to access Specialized Industry Workshops.")
		end, function()
			ui.textColored(colors.fontDim, "No station workshop link active.")
		end)
		return
	end

	local specs = Workshops.GetStationSpecializations(station)
	if not next(specs) then
		PageLayout.drawTwoPanel("WorkshopLeftPane", "WorkshopRightPane", function()
			ui.withFont(orbiteer.heading, function()
				ui.textColored(colors.econLoss, "WORKSHOP ACCESS SUSPENDED")
			end)
			ui.separator()
			ui.spacing()
			ui.textColored(colors.econLoss, "Detention Facility: Engineering workshops and module tuning are suspended.")
		end, function()
			ui.textColored(colors.fontDim, "Dock at a civilian, industrial, high-tech, mining, military, or frontier starport to tune ship modules.")
		end)
		return
	end

	if not specs.mining then
		activeModeTab = "UPGRADES"
	end

	local modules = collectInstalledModules(player, specs)
	local selectedEntry = modules[1]
	for _, m in ipairs(modules) do
		if m.slotKey == selectedSlotKey then
			selectedEntry = m
			break
		end
	end
	if selectedEntry then
		selectedSlotKey = selectedEntry.slotKey
	end

	ui.withStyleVars({ ItemSpacing = itemSpace }, function()
		ui.withFont(pionillium.body, function()
			PageLayout.drawTwoPanel("WorkshopLeftPane", "WorkshopRightPane", function()
				if specs.mining then
					local availW = ui.getContentRegion().x
					local gap = 6 * rescale.x
					local btnW = math.floor((availW - gap) * 0.5)
					ui.withFont(pionillium.heading, function()
						if ui.button("Module Upgrades##ws_mode_upg", Vector2(btnW, 28 * rescale.y),
							activeModeTab == "UPGRADES" and buttonColors.selected or buttonColors.dark) then
							activeModeTab = "UPGRADES"
						end
						ui.sameLine(0, gap)
						if ui.button("Material Exchange (2:1)##ws_mode_ex", Vector2(btnW, 28 * rescale.y),
							activeModeTab == "EXCHANGE" and buttonColors.selected or buttonColors.dark) then
							activeModeTab = "EXCHANGE"
						end
					end)
					ui.spacing()
				end

				if activeModeTab == "EXCHANGE" and specs.mining then
					drawExchangeGiveList(player)
				else
					if #modules == 0 then
						ui.textColored(colors.fontDim, "No engineerable modules installed on this ship.")
					else
						selectedEntry = drawModulesLeftPaneContents(modules, selectedEntry, specs)
					end
				end
			end, function()
				ui.withFont(orbiteer.heading, function()
					ui.textColored(colors.uiPrimaryLight, string.upper(station.label or "STARPORT") .. " — SPECIALIZED WORKSHOPS")
				end)
				drawWorkshopBayStrip(specs)
				if statusMsg then
					ui.spacing()
					ui.textColored(statusIsErr and colors.econLoss or colors.econProfit, "• " .. statusMsg)
				end
				ui.separator()
				ui.spacing()

				if activeModeTab == "EXCHANGE" and specs.mining then
					drawExchangeReceiveAndDesk(station, player)
				else
					drawBlueprintsRightPaneContents(station, player, specs, selectedEntry)
				end
			end, { leftWinFlags = PageLayout.NO_SCROLL_FLAGS })
		end)
	end)
end

StationView:registerView({
	id = "workshop",
	name = "Workshop",
	icon = icons.workshop or icons.repairs or icons.ship,
	securityMode = "signature",
	tabAlign = "right",
	showView = true,
	draw = drawWorkshop,
	refresh = function(self)
		statusMsg = nil
		activeModeTab = "UPGRADES"
	end,
	debugReload = function()
		package.reimport('pigui.libs.material-icons')
		package.reimport('pigui.libs.equip-card')
		package.reimport()
	end
})
