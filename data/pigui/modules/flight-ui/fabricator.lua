-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local ui            = require 'pigui'
local Game          = require 'Game'
local gameView      = require 'pigui.views.game'
local MaterialIcons = require 'pigui.libs.material-icons'
local Materials     = require 'modules.Engineering.Materials'
local Synthesis     = require 'modules.Engineering.Synthesis'

local colors       = ui.theme.colors
local icons        = ui.theme.icons
local buttonColors = ui.theme.buttonColors
local pionillium   = ui.fonts.pionillium
local Vector2      = _G.Vector2
local Color        = _G.Color

local rescale = ui.rescaleUI(Vector2(1, 1), Vector2(1920, 1080))

local CONSUMABLE_ROWS = {
	{
		recipeId = "overdrive_boost_cell",
		consumableId = "overdrive_boost_cell",
		shortName = "Boost Cell [;]",
	},
	{
		recipeId = "hull_patch_kit",
		consumableId = "hull_patch_kit",
		shortName = "Hull Patch (+15%)",
	},
	{
		recipeId = "o2_refill",
		consumableId = "o2_canister",
		shortName = "O2/N2 Reserve",
	},
	{
		recipeId = "munitions_pack",
		consumableId = "munitions_pack",
		shortName = "Ordnance Pack",
	},
}

local FSD_TIERS = {
	{ recipeId = "fsd_charge_25",  label = "+25%",  mult = 1.25 },
	{ recipeId = "fsd_charge_50",  label = "+50%",  mult = 1.50 },
	{ recipeId = "fsd_charge_100", label = "+100%", mult = 2.00 },
}

local statusText = nil
local statusErr  = false
local statusExpires = 0

local function setStatus(msg, isErr)
	statusText = msg
	statusErr = isErr == true
	statusExpires = (Game.time or 0) + 4.0
end

local function drawRecipeTooltip(player, recipe, reason)
	if not recipe then return end
	ui.customTooltip(function()
		ui.withFont(pionillium.body, function()
			ui.textColored(colors.uiPrimaryLight, recipe.name)
		end)
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.fontDim, recipe.desc)
			ui.spacing()
			MaterialIcons.DrawCostChips(player, recipe.cost, { width = 260 * rescale.x })
			if reason then
				ui.spacing()
				ui.textColored(colors.alertYellow, reason)
			end
		end)
	end)
end

gameView.registerSidebarModule("field-fabricator", {
	side = "right",
	priority = 30,
	showInHyperspace = false,
	icon = icons.repairs or icons.equipment,
	tooltip = "Onboard Field Fabricator",
	exclusive = true,

	debugReload = function()
		package.reimport('pigui.libs.material-icons')
		package.reimport()
	end,

	drawTitle = function()
		ui.textColored(colors.white, "Field Fabricator")
		local player = Game.player
		local fsdBoost = (player and player.GetFsdJumpBoost and player:GetFsdJumpBoost()) or 1.0
		if fsdBoost > 1.001 then
			local pct = math.floor((fsdBoost - 1.0) * 100 + 0.5)
			ui.sameLine()
			ui.textColored(colors.econProfit, string.format("[FSD +%d%%]", pct))
		end
	end,

	drawBody = function()
		local player = Game.player
		if not player or not player:exists() then return end

		-- Live Status Strip
		local job = Synthesis.GetActiveJob()
		if job then
			ui.withFont(pionillium.details, function()
				ui.textColored(colors.uiPrimaryLight, string.format("Fabricating %s (%.1fs)", job.name, job.remaining))
			end)
			ui.progressBar(job.progress, Vector2(-1, 16 * rescale.y), string.format("%.0f%%", job.progress * 100))
			ui.spacing()
		end

		local fsdBoost = (player.GetFsdJumpBoost and player:GetFsdJumpBoost()) or 1.0
		if fsdBoost > 1.001 then
			local pct = math.floor((fsdBoost - 1.0) * 100 + 0.5)
			ui.withFont(pionillium.details, function()
				ui.textColored(colors.econProfit, string.format("FSD ARMED: +%d%% NEXT JUMP", pct))
			end)
			ui.spacing()
		end

		if statusText and (Game.time or 0) <= statusExpires then
			ui.withFont(pionillium.details, function()
				ui.textColored(statusErr and colors.econLoss or colors.econProfit, "• " .. statusText)
			end)
			ui.spacing()
		end

		-- Consumables Quick-Rack
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.uiPrimaryLight, "FIELD CONSUMABLES (3.0s)")
		end)
		ui.spacing()

		local availW = ui.getContentRegion().x
		local craftBtnW = 54 * rescale.x
		local useBtnW   = 44 * rescale.x
		local gap       = 4 * rescale.x

		for _, row in ipairs(CONSUMABLE_ROWS) do
			local recipe = Synthesis.RECIPES_BY_ID[row.recipeId]
			local cnt = (player.GetConsumableCount and player:GetConsumableCount(row.consumableId)) or 0
			local canCraft, reason = Synthesis.CanCraft(player, row.recipeId)

			ui.withStyleColors({
				ChildBg = Color(22, 26, 34, 210),
				Border  = Color(65, 75, 90, 170),
			}, function()
				ui.child("sfab_row_" .. row.recipeId, Vector2(-1, 0), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY', 'NavFlattened' }, function()
					local rowW = ui.getContentRegion().x
					ui.withFont(pionillium.details, function()
						ui.alignTextToFramePadding()
						ui.textColored(colors.white, row.shortName)
						ui.sameLine(0, 6 * rescale.x)
						ui.textColored(cnt > 0 and colors.econProfit or colors.fontDim, string.format("x%d", cnt))

						local rightStart = rowW - (craftBtnW + useBtnW + gap) + ui.getWindowPadding().x
						ui.sameLine(math.max(0, rightStart))

						local cStyle = canCraft and buttonColors.default or buttonColors.disabled
						if ui.button("Craft##sf_c_" .. row.recipeId, Vector2(craftBtnW, 22 * rescale.y), cStyle) then
							if canCraft then
								local ok, err = Synthesis.StartFabrication(row.recipeId)
								setStatus(ok and ("Fabricating " .. row.shortName) or (err or "Cannot craft"), not ok)
							else
								setStatus(reason or "Missing materials", true)
							end
						end
						if ui.isItemHovered() then
							drawRecipeTooltip(player, recipe, not canCraft and reason or nil)
						end

						ui.sameLine(0, gap)

						local uStyle = cnt > 0 and buttonColors.dark or buttonColors.disabled
						if ui.button("Use##sf_u_" .. row.consumableId, Vector2(useBtnW, 22 * rescale.y), uStyle) then
							local ok, msg = Synthesis.UseConsumable(row.consumableId)
							setStatus(ok and (row.shortName .. " activated") or (msg or "Unavailable"), not ok)
						end
					end)
				end)
			end)
		end

		ui.spacing()
		ui.separator()
		ui.spacing()

		-- FSD Jump Injection Strip
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.uiPrimaryLight, "FSD JUMP INJECTION (+NEXT JUMP)")
		end)
		ui.spacing()

		local tierGap = 6 * rescale.x
		local tierW = math.floor((availW - (#FSD_TIERS - 1) * tierGap) / #FSD_TIERS)
		ui.withFont(pionillium.details, function()
			for i, t in ipairs(FSD_TIERS) do
				local recipe = Synthesis.RECIPES_BY_ID[t.recipeId]
				local canCraft, reason = Synthesis.CanCraft(player, t.recipeId)
				local isArmed = math.abs(fsdBoost - t.mult) < 0.02
				local style = isArmed and buttonColors.selected or (canCraft and buttonColors.default or buttonColors.disabled)

				if ui.button(t.label .. "##sf_fsd_" .. t.recipeId, Vector2(tierW, 26 * rescale.y), style) then
					if canCraft then
						local ok, err = Synthesis.StartFabrication(t.recipeId)
						setStatus(ok and ("Charging FSD " .. t.label) or (err or "Cannot inject"), not ok)
					else
						setStatus(reason or "Unavailable", true)
					end
				end
				if ui.isItemHovered() then
					drawRecipeTooltip(player, recipe, isArmed and "Currently armed for next jump" or (not canCraft and reason or nil))
				end
				if i < #FSD_TIERS then
					ui.sameLine(0, tierGap)
				end
			end
		end)
	end
})
