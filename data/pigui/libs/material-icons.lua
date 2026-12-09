-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local ui        = require 'pigui'
local Materials = require 'modules.Engineering.Materials'

local colors     = ui.theme.colors
local icons      = ui.theme.icons
local pionillium = ui.fonts.pionillium
local Vector2    = _G.Vector2
local Color      = _G.Color

local MaterialIcons = {}

local svgCache = {}

local POOL_COLORS = {
	icy      = Color(70, 210, 255, 255),
	rocky    = Color(255, 180, 60, 255),
	metallic = Color(200, 214, 229, 255),
	salvage  = Color(255, 127, 63, 255),
	scan     = Color(184, 130, 255, 255),
}

local MATERIAL_POOL = {
	deuterium_slush    = "icy",
	cryo_coolant       = "icy",
	volatile_compounds = "icy",
	carbon_polymers    = "icy",
	silicate_ceramics  = "rocky",
	raw_conductors     = "rocky",
	refractory_alloys  = "metallic",
	rare_isotopes      = "metallic",
	drive_coils        = "salvage",
	capacitor_banks    = "salvage",
	armor_shards       = "salvage",
	shield_emitters    = "salvage",
	focusing_lenses    = "salvage",
	fsd_fragments      = "salvage",
	encrypted_firmware = "salvage",
	drive_telemetry    = "scan",
	combat_logs        = "scan",
	navigational_data  = "scan",
}

local GROUP_COLORS = {
	Mining  = POOL_COLORS.icy,
	Salvage = POOL_COLORS.salvage,
	Scan    = POOL_COLORS.scan,
}

function MaterialIcons.GetGroupColor(group)
	return GROUP_COLORS[group] or colors.uiPrimaryLight
end

function MaterialIcons.GetColor(matId)
	local pool = MATERIAL_POOL[matId]
	return (pool and POOL_COLORS[pool]) or colors.uiPrimaryLight
end

function MaterialIcons.GetTexture(matId)
	if not matId or matId == "" then return nil end
	local cached = svgCache[matId]
	if cached == false then
		return nil
	elseif cached then
		return cached
	end

	local ok, tex = pcall(ui.loadTextureFromSVG,
		ui.dataDirPath({ "icons", "materials", matId .. ".svg" }),
		64, 64
	)
	if ok and tex then
		svgCache[matId] = tex
		return tex
	end

	svgCache[matId] = false
	return nil
end

function MaterialIcons.DrawIcon(matId, sizePx, tint)
	local sz = sizePx or 20
	local tex = MaterialIcons.GetTexture(matId)
	if tex then
		ui.dummy(Vector2(sz, sz))
		local tl, br = ui.getItemRect()
		ui.addImage(tex, tl, br, Vector2(0.0, 0.0), Vector2(1.0, 1.0), tint or colors.white)
	else
		ui.icon(icons.cargo_crate, Vector2(sz, sz), tint or MaterialIcons.GetColor(matId))
	end
end

function MaterialIcons.DrawCostChips(player, costTable, opts)
	opts = opts or {}
	local matIds = {}
	for matId, _ in pairs(costTable or {}) do
		table.insert(matIds, matId)
	end
	table.sort(matIds)
	if #matIds == 0 then return end

	local availW   = opts.width or ui.getContentRegion().x
	local iconSz   = opts.iconSize or ui.rescaleUI(16, Vector2(1920, 1080))
	local padX     = opts.padX or ui.rescaleUI(6, Vector2(1920, 1080))
	local padY     = opts.padY or ui.rescaleUI(3, Vector2(1920, 1080))
	local gapX     = opts.gapX or ui.rescaleUI(6, Vector2(1920, 1080))
	local gapY     = opts.gapY or ui.rescaleUI(4, Vector2(1920, 1080))
	local bgOk     = Color(24, 52, 38, 220)
	local bgMiss   = Color(58, 26, 28, 220)
	local bdrOk    = colors.econProfit
	local bdrMiss  = Color(210, 85, 75, 220)

	ui.withFont(opts.font or pionillium.details, function()
		local lineH = math.max(iconSz, ui.getTextLineHeight())
		local chipH = lineH + padY * 2
		local startScreenX = ui.getCursorScreenPos().x
		local curX = 0

		for idx, matId in ipairs(matIds) do
			local need = costTable[matId] or 0
			local have = (player and player.GetMaterialCount and player:GetMaterialCount(matId)) or 0
			local def  = Materials.BY_ID[matId]
			local name = def and def.name or matId
			local enough = have >= need

			local label = string.format("%s %d/%d", name, have, need)
			local textW = ui.calcTextSize(label).x
			local chipW = padX + iconSz + padX * 0.75 + textW + padX

			if curX > 0 and (curX + chipW) > availW then
				ui.newLine()
				curX = 0
			elseif idx > 1 and curX > 0 then
				ui.sameLine(0, gapX)
			end

			local pos = ui.getCursorScreenPos()
			ui.dummy(Vector2(chipW, chipH))
			local tl, br = ui.getItemRect()
			local hovered = ui.isItemHovered()

			ui.addRectFilled(tl, br, enough and bgOk or bgMiss, 4, ui.RoundCornersAll)
			ui.addRect(tl, br, enough and bdrOk or bdrMiss, 4, ui.RoundCornersAll, hovered and 1.5 or 1.0)

			local iconTL = tl + Vector2(padX, (chipH - iconSz) * 0.5)
			local tex = MaterialIcons.GetTexture(matId)
			if tex then
				ui.addImage(tex, iconTL, iconTL + Vector2(iconSz, iconSz), Vector2(0, 0), Vector2(1, 1), colors.white)
			else
				ui.addIconSimple(iconTL, icons.cargo_crate, Vector2(iconSz, iconSz), MaterialIcons.GetColor(matId))
			end

			local textPos = tl + Vector2(padX + iconSz + padX * 0.75, (chipH - ui.getTextLineHeight()) * 0.5)
			ui.addText(textPos, enough and colors.econProfit or Color(255, 165, 155, 255), label)

			if hovered then
				ui.setTooltip(string.format("%s\nIn Bank: %d / %d\nSource: %s",
					name, have, def and def.cap or Materials.DEFAULT_CAP, def and def.source or "Unknown"))
			end

			curX = (pos.x - startScreenX) + chipW + gapX
		end
	end)
end

return MaterialIcons
