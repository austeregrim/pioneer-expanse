-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local ui        = require 'pigui'
local Game      = require 'Game'
local InfoView  = require 'pigui.views.info-view'
local Materials = require 'modules.Engineering.Materials'
local Synthesis = require 'modules.Engineering.Synthesis'

local colors     = ui.theme.colors
local icons      = ui.theme.icons
local pionillium = ui.fonts.pionillium
local orbiteer   = ui.fonts.orbiteer
local Vector2    = _G.Vector2

local rescale    = ui.rescaleUI(Vector2(1, 1), Vector2(1920, 1080))
local itemSpace  = Vector2(6 * rescale.x, 6 * rescale.y)
local childFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders' }

local statusBanner = nil
local statusColor  = colors.uiPrimaryLight

local function setStatus(msg, isError)
	statusBanner = msg
	statusColor = isError and colors.econLoss or colors.econProfit
end

local function drawMaterialsBank(player)
	ui.withFont(orbiteer.heading, function()
		ui.textColored(colors.uiPrimaryLight, "MATERIALS BANK (ZERO MASS)")
	end)
	ui.textColored(colors.fontDim, "Single-scoop mining traces, ship-wreck salvage, and passive scan data follow you across all ships.")
	ui.separator()

	local groups = {
		{ key = "Mining",  label = "RING & ASTEROID MINING (8)" },
		{ key = "Salvage", label = "SHIP WRECK SALVAGE (7)" },
		{ key = "Scan",    label = "PASSIVE SCANS & EXPLORATION (3)" },
	}

	for _, g in ipairs(groups) do
		ui.spacing()
		ui.textColored(colors.uiPrimaryLight, g.label)
		for _, mat in ipairs(Materials.LIST) do
			if mat.group == g.key then
				local cnt = (player.GetMaterialCount and player:GetMaterialCount(mat.id)) or 0
				local cap = mat.cap or Materials.DEFAULT_CAP
				ui.text(string.format("%s", mat.name))
				ui.sameLine(ui.rescaleUI(210, Vector2(1920, 1080)))
				ui.withStyleColors({ PlotHistogram = cnt > 0 and colors.uiPrimary or colors.grey }, function()
					ui.progressBar(cnt / cap, Vector2(ui.rescaleUI(140, Vector2(1920, 1080)), ui.rescaleUI(16, Vector2(1920, 1080))),
						string.format("%d / %d", cnt, cap))
				end)
				if ui.isItemHovered() then
					ui.setTooltip(string.format("Source: %s\nUsed for: %s", mat.source, mat.uses))
				end
				ui.sameLine()
				ui.textColored(colors.fontDim, mat.source)
			end
		end
	end
end

local function drawFieldFabricator(player)
	ui.withFont(orbiteer.heading, function()
		ui.textColored(colors.uiPrimaryLight, "ONBOARD FIELD FABRICATOR")
	end)

	if statusBanner then
		ui.textColored(statusColor, "• " .. statusBanner)
	end

	local fsdBoost = (player.GetFsdJumpBoost and player:GetFsdJumpBoost()) or 1.0
	if fsdBoost > 1.001 then
		local pct = math.floor((fsdBoost - 1.0) * 100 + 0.5)
		ui.textColored(colors.econProfit, string.format("ARMED FSD INJECTION: +%d%% Next Jump Range", pct))
	end

	local job = Synthesis.GetActiveJob()
	if job then
		ui.spacing()
		ui.textColored(colors.uiPrimaryLight, string.format("Fabricating %s (%.1fs remaining)...", job.name, job.remaining))
		ui.progressBar(job.progress, Vector2(-1, ui.rescaleUI(20, Vector2(1920, 1080))),
			string.format("%.0f%%", job.progress * 100))
	end

	ui.separator()
	ui.textColored(colors.uiPrimaryLight, "SYNTHESIS RECIPES (3.0s)")

	for _, r in ipairs(Synthesis.RECIPES) do
		ui.spacing()
		ui.text(r.name)
		ui.textColored(colors.fontDim, r.desc)

		local costParts = {}
		local matIds = {}
		for matId, _ in pairs(r.cost) do table.insert(matIds, matId) end
		table.sort(matIds)
		for _, matId in ipairs(matIds) do
			local need = r.cost[matId]
			local have = (player.GetMaterialCount and player:GetMaterialCount(matId)) or 0
			local def = Materials.BY_ID[matId]
			table.insert(costParts, string.format("%s %d/%d", def and def.name or matId, have, need))
		end

		local canCraft, reason = Synthesis.CanCraft(player, r.id)
		ui.textColored(canCraft and colors.econProfit or colors.fontDim, "  Cost: " .. table.concat(costParts, "  |  "))
		ui.sameLine()
		local btnStyle = canCraft and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled
		if ui.button("Fabricate##fab_" .. r.id, Vector2(ui.rescaleUI(105, Vector2(1920, 1080)), 0), btnStyle) then
			if canCraft then
				local ok, err = Synthesis.StartFabrication(r.id)
				if ok then
					setStatus("Fabricating " .. r.name .. "...", false)
				else
					setStatus(err or "Cannot fabricate", true)
				end
			else
				setStatus(reason or "Missing materials", true)
			end
		end
		ui.separator()
	end

	ui.spacing()
	ui.textColored(colors.uiPrimaryLight, "CONSUMABLE RACK")
	for _, c in ipairs(Synthesis.CONSUMABLES) do
		local cnt = (player.GetConsumableCount and player:GetConsumableCount(c.id)) or 0
		ui.text(string.format("%s: %d", c.name, cnt))
		if ui.isItemHovered() then
			ui.setTooltip(c.desc)
		end
		ui.sameLine(ui.rescaleUI(320, Vector2(1920, 1080)))
		local btnStyle = cnt > 0 and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled
		if ui.button("Use##use_" .. c.id, Vector2(ui.rescaleUI(80, Vector2(1920, 1080)), 0), btnStyle) then
			local ok, msg = Synthesis.UseConsumable(c.id)
			setStatus(ok and (c.name .. " used") or (msg or "Cannot use"), not ok)
		end
	end
end

InfoView:registerView({
	id = "engineering",
	name = "Engineering",
	icon = icons.repairs or icons.equipment or icons.ship,
	securityMode = "signature",
	showView = true,

	draw = function()
		local player = Game.player
		if not player then return end

		ui.withStyleVars({ ItemSpacing = itemSpace }, function()
			ui.withFont(pionillium.body, function()
				local region = ui.getContentRegion()
				local leftW = math.floor(region.x * 0.50)

				ui.child("eng_materials_pane", Vector2(leftW, 0), nil, childFlags, function()
					drawMaterialsBank(player)
				end)

				ui.sameLine()

				ui.child("eng_fabricator_pane", Vector2(0, 0), nil, childFlags, function()
					drawFieldFabricator(player)
				end)
			end)
		end)
	end,

	refresh = function()
		statusBanner = nil
	end,

	debugReload = function()
		package.reimport()
	end
})
