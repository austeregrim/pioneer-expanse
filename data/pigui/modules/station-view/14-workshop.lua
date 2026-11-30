-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local ui          = require 'pigui'
local Game        = require 'Game'
local Format      = require 'Format'
local StationView = require 'pigui.views.station-view'
local Materials   = require 'modules.Engineering.Materials'
local Workshops   = require 'modules.Engineering.Workshops'

local colors     = ui.theme.colors
local icons      = ui.theme.icons
local pionillium = ui.fonts.pionillium
local orbiteer   = ui.fonts.orbiteer
local Vector2    = _G.Vector2

local rescale    = ui.rescaleUI(Vector2(1, 1), Vector2(1920, 1080))
local itemSpace  = Vector2(6 * rescale.x, 6 * rescale.y)
local childFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders' }

local selectedSlotKey = nil
local exchangeFromIdx = 1
local exchangeToIdx   = 2
local statusMsg       = nil
local statusIsErr     = false

local function setStatus(msg, isErr)
	statusMsg = msg
	statusIsErr = isErr == true
end

local function collectInstalledModules(ship)
	local out = {}
	local equipSet = ship and ship:GetComponent('EquipSet')
	if not equipSet or not equipSet.installed then return out end

	for slotKey, equip in pairs(equipSet.installed) do
		if equip then
			local bps = Workshops.GetBlueprintsForEquipment(equip)
			local exps = Workshops.GetExperimentalsForEquipment(equip)
			if #bps > 0 or #exps > 0 then
				table.insert(out, {
					slotKey = tostring(slotKey),
					equip = equip,
					blueprints = bps,
					experimentals = exps,
				})
			end
		end
	end
	table.sort(out, function(a, b)
		if a.equip:GetName() ~= b.equip:GetName() then
			return a.equip:GetName() < b.equip:GetName()
		end
		return a.slotKey < b.slotKey
	end)
	return out
end

local function formatCost(player, cost)
	local keys = {}
	for k, _ in pairs(cost or {}) do table.insert(keys, k) end
	table.sort(keys)
	local parts = {}
	for _, matId in ipairs(keys) do
		local need = cost[matId]
		local have = (player.GetMaterialCount and player:GetMaterialCount(matId)) or 0
		local def = Materials.BY_ID[matId]
		table.insert(parts, string.format("%s %d/%d", def and def.name or matId, have, need))
	end
	return table.concat(parts, " | ")
end

local function drawMaterialExchange(station, player)
	ui.spacing()
	ui.separator()
	ui.spacing()
	ui.textColored(colors.uiPrimaryLight, "REFINERY MATERIAL EXCHANGE (2 : 1)")
	ui.textColored(colors.fontDim, "Convert 2 units of any surplus material into 1 unit of any target material.")

	local list = Materials.LIST
	if #list < 2 then return end
	if exchangeFromIdx > #list then exchangeFromIdx = 1 end
	if exchangeToIdx > #list then exchangeToIdx = 2 end

	local fromMat = list[exchangeFromIdx]
	local toMat   = list[exchangeToIdx]
	local fromCnt = player:GetMaterialCount(fromMat.id) or 0
	local toCnt   = player:GetMaterialCount(toMat.id) or 0

	ui.text(string.format("From: %s (%d)", fromMat.name, fromCnt))
	ui.sameLine()
	if ui.button("<##ex_f_prev", Vector2(28 * rescale.x, 0)) then
		exchangeFromIdx = ((exchangeFromIdx - 2) % #list) + 1
	end
	ui.sameLine()
	if ui.button(">##ex_f_next", Vector2(28 * rescale.x, 0)) then
		exchangeFromIdx = (exchangeFromIdx % #list) + 1
	end

	ui.text(string.format("To:   %s (%d)", toMat.name, toCnt))
	ui.sameLine()
	if ui.button("<##ex_t_prev", Vector2(28 * rescale.x, 0)) then
		exchangeToIdx = ((exchangeToIdx - 2) % #list) + 1
	end
	ui.sameLine()
	if ui.button(">##ex_t_next", Vector2(28 * rescale.x, 0)) then
		exchangeToIdx = (exchangeToIdx % #list) + 1
	end

	local can1 = (fromMat.id ~= toMat.id) and (fromCnt >= 2) and (toCnt < Materials.DEFAULT_CAP)
	local can5 = (fromMat.id ~= toMat.id) and (fromCnt >= 10) and (toCnt <= Materials.DEFAULT_CAP - 5)

	if ui.button("Exchange 2 -> 1##ex_1", Vector2(140 * rescale.x, 0), can1 and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled) then
		local ok, msg = Workshops.ExchangeMaterials(station, player, fromMat.id, toMat.id, 1)
		setStatus(msg, not ok)
	end
	ui.sameLine()
	if ui.button("Exchange 10 -> 5##ex_5", Vector2(150 * rescale.x, 0), can5 and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled) then
		local ok, msg = Workshops.ExchangeMaterials(station, player, fromMat.id, toMat.id, 5)
		setStatus(msg, not ok)
	end
end

local function drawWorkshop()
	local player  = Game.player
	local station = player and player:GetDockedWith()
	if not player or not station then
		ui.textColored(colors.fontDim, "Dock at a starport to access Specialized Industry Workshops.")
		return
	end

	local specs = Workshops.GetStationSpecializations(station)

	ui.withFont(orbiteer.heading, function()
		ui.textColored(colors.uiPrimaryLight, string.upper(station.label or "STARPORT") .. " — SPECIALIZED WORKSHOPS")
	end)

	if not next(specs) then
		ui.textColored(colors.econLoss, "Detention Facility: Engineering workshops and module tuning are suspended.")
		return
	end

	local specNames = {}
	for _, key in ipairs({ "industrial", "high_tech", "mining", "military", "lawless" }) do
		if specs[key] and Workshops.SPECIALIZATIONS[key] then
			table.insert(specNames, Workshops.SPECIALIZATIONS[key].name)
		end
	end
	ui.textColored(colors.econProfit, "Active Bays: " .. table.concat(specNames, "  |  "))

	if statusMsg then
		ui.textColored(statusIsErr and colors.econLoss or colors.econProfit, "• " .. statusMsg)
	end
	ui.separator()

	local modules = collectInstalledModules(player)
	if #modules == 0 then
		ui.textColored(colors.fontDim, "No engineerable modules installed on this ship.")
		return
	end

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
			local region = ui.getContentRegion()
			local leftW  = math.floor(region.x * 0.40)

			ui.child("ws_modules_left", Vector2(leftW, 0), nil, childFlags, function()
				ui.textColored(colors.uiPrimaryLight, "INSTALLED SHIP MODULES")
				ui.textColored(colors.fontDim, "Upgrades attach directly to the module and stay with it in Plan A Station Storage.")
				ui.separator()

				for _, m in ipairs(modules) do
					local mod = rawget(m.equip, "appliedMod")
					local tag = ""
					if mod and mod.tier and mod.tier > 0 then
						tag = string.format(" [T%d]", mod.tier)
					end
					if mod and mod.experimentalId then
						local ex = Workshops.EXPERIMENTALS[mod.experimentalId]
						tag = tag .. " [" .. (ex and ex.name or mod.experimentalId) .. "]"
					end

					local isSel = (selectedEntry and m.slotKey == selectedEntry.slotKey)
					local label = string.format("%s%s##ws_mod_%s", m.equip:GetName(), tag, m.slotKey)
					if ui.button(label, Vector2(-1, 34 * rescale.y), isSel and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
						selectedSlotKey = m.slotKey
						selectedEntry = m
					end
				end
			end)

			ui.sameLine()

			ui.child("ws_blueprints_right", Vector2(0, 0), nil, childFlags, function()
				if not selectedEntry then return end
				local eq = selectedEntry.equip
				local curMod = rawget(eq, "appliedMod")

				ui.withFont(orbiteer.heading, function()
					ui.textColored(colors.uiPrimaryLight, eq:GetName())
				end)
				if curMod and curMod.blueprintId then
					local curBp = Workshops.BLUEPRINTS[curMod.blueprintId]
					ui.textColored(colors.econProfit, string.format("Installed Blueprint: %s — Tier %d",
						curBp and curBp.name or curMod.blueprintId, curMod.tier or 0))
				else
					ui.textColored(colors.fontDim, "Stock factory specification (no blueprint crafted yet)")
				end
				ui.separator()

				for _, bp in ipairs(selectedEntry.blueprints) do
					local curTier = (curMod and curMod.blueprintId == bp.id) and (curMod.tier or 0) or 0
					local nextTier = math.min(3, curTier + 1)
					local tierDef = bp.tiers[nextTier]
					local wsInfo = Workshops.SPECIALIZATIONS[bp.workshop]

					ui.spacing()
					ui.textColored(colors.uiPrimaryLight, bp.name)
					ui.textColored(colors.fontDim, bp.desc)
					ui.textColored(colors.fontDim, "Requires: " .. (wsInfo and wsInfo.name or bp.workshop))

					if curTier >= 3 then
						ui.textColored(colors.econProfit, string.format("MAX TIER 3 CRAFTED (%.2fx)", bp.tiers[3].mult))
					elseif tierDef then
						ui.text(string.format("Next: Tier %d (%.2fx)  |  Fee: %s", nextTier, tierDef.mult, Format.Money(tierDef.fee)))
						local ok, reason = Workshops.CanApplyBlueprint(station, player, eq, bp.id, nextTier)
						ui.textColored(ok and colors.econProfit or colors.fontDim, "Materials: " .. formatCost(player, tierDef.cost))
						local btnText = ok and string.format("Craft & Install Tier %d##craft_%s", nextTier, bp.id)
							or string.format("Locked (%s)##craft_l_%s", reason or "Unavailable", bp.id)
						if ui.button(btnText, Vector2(-1, 0), ok and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled) then
							if ok then
								local applied, msg = Workshops.ApplyBlueprint(station, player, eq, bp.id, nextTier)
								setStatus(msg, not applied)
							else
								setStatus(reason, true)
							end
						end
					end
					ui.separator()
				end

				if #selectedEntry.experimentals > 0 then
					ui.spacing()
					ui.textColored(colors.uiPrimaryLight, "TRADE-OFF EXPERIMENTAL OVERRIDES (SYNDICATE / FRONTIER)")
					for _, ex in ipairs(selectedEntry.experimentals) do
						local ok, reason = Workshops.CanApplyExperimental(station, player, eq, ex.id)
						ui.text(string.format("%s — %s (Fee: %s)", ex.name, ex.desc, Format.Money(ex.fee)))
						ui.textColored(ok and colors.econProfit or colors.fontDim, "Materials: " .. formatCost(player, ex.cost))
						local btnText = ok and ("Install " .. ex.name .. "##exp_" .. ex.id)
							or ("Locked (" .. (reason or "Unavailable") .. ")##exp_l_" .. ex.id)
						if ui.button(btnText, Vector2(-1, 0), ok and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled) then
							if ok then
								local applied, msg = Workshops.ApplyExperimental(station, player, eq, ex.id)
								setStatus(msg, not applied)
							else
								setStatus(reason, true)
							end
						end
					end
				end

				if specs.mining then
					drawMaterialExchange(station, player)
				end
			end)
		end)
	end)
end

StationView:registerView({
	id = "workshop",
	name = "Workshop",
	icon = icons.equipment or icons.repairs or icons.ship,
	securityMode = "signature",
	showView = true,
	draw = drawWorkshop,
	refresh = function(self)
		statusMsg = nil
	end,
	debugReload = function()
		package.reimport()
	end
})
