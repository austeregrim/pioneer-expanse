-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local ui       = require 'pigui'
local Game     = require 'Game'
local Event    = require 'Event'
local Vector2  = _G.Vector2
local Color    = _G.Color

local pionillium = ui.fonts.pionillium
local gameView   = require 'pigui.views.game'

local colPanelBg   = Color(8, 14, 22, 195)
local colBarBg     = Color(18, 28, 42, 215)
local colBorder    = Color(60, 130, 180, 150)
local colCyan      = Color(70, 210, 255, 240)
local colAmber     = Color(255, 185, 40, 240)
local colRed       = Color(255, 70, 55, 245)
local colGreen     = Color(75, 235, 130, 240)
local colWhite     = Color(235, 245, 255, 240)
local colDim       = Color(150, 175, 195, 215)

local toastQueue = {}

Event.Register("onEngineeringToast", function(msg)
	if not msg or msg == "" then return end
	table.insert(toastQueue, {
		text = tostring(msg),
		expiresAt = Game.time + 4.0,
	})
	while #toastQueue > 3 do
		table.remove(toastQueue, 1)
	end
end)

Event.Register("onGameEnd", function()
	toastQueue = {}
end)

Event.Register("onLeaveSystem", function()
	toastQueue = {}
end)

local function drawBar(tl, br, frac, fillCol)
	ui.addRectFilled(tl, br, colBarBg, 2, ui.RoundCornersAll)
	local f = math.clamp(frac or 0, 0, 1)
	if f > 0.005 then
		ui.addRectFilled(tl, Vector2(tl.x + (br.x - tl.x) * f, br.y), fillCol, 2, ui.RoundCornersAll)
	end
	ui.addRect(tl, br, Color(80, 120, 150, 110), 2, ui.RoundCornersAll, 1.0)
end

local function drawToasts(center, radius)
	local now = Game.time
	for i = #toastQueue, 1, -1 do
		if now > toastQueue[i].expiresAt then
			table.remove(toastQueue, i)
		end
	end
	if #toastQueue == 0 then return end

	local y = center.y - radius - 118
	for i = #toastQueue, 1, -1 do
		local t = toastQueue[i]
		local boxW = 430
		local boxH = 24
		local tl = Vector2(center.x - boxW * 0.5, y)
		local br = Vector2(center.x + boxW * 0.5, y + boxH)
		ui.addRectFilled(tl, br, colPanelBg, 4, ui.RoundCornersAll)
		ui.addRect(tl, br, colGreen, 4, ui.RoundCornersAll, 1.2)
		ui.addStyledText(Vector2(center.x, tl.y + boxH * 0.5), ui.anchor.center, ui.anchor.center,
			t.text, colGreen, pionillium.small)
		y = y - 28
	end
end

local function drawBoosterHUD(player, center, radius)
	if player:GetFlightState() ~= "FLYING" then return end
	if not player.GetBoosterCapacitor then return end

	local cap        = player:GetBoosterCapacitor() or 1.0
	local heat       = player:GetBoosterHeat() or 0.0
	local active     = player:IsBoosterActive()
	local overheated = player:IsBoosterOverheated()
	local overdrive  = player:GetBoosterOverdriveTimer() or 0.0
	local cells      = (player.GetConsumableCount and player:GetConsumableCount("overdrive_boost_cell")) or 0
	local fsdBoost   = (player.GetFsdJumpBoost and player:GetFsdJumpBoost()) or 1.0

	local panelW = 196
	local panelH = (fsdBoost > 1.001) and 92 or 74
	local x = math.max(18, center.x - radius - panelW - 36)
	local y = center.y + 18
	local tl = Vector2(x, y)
	local br = Vector2(x + panelW, y + panelH)

	local borderCol = overheated and colRed or ((overdrive > 0.0) and colGreen or (active and colCyan or colBorder))
	ui.addRectFilled(tl, br, colPanelBg, 4, ui.RoundCornersAll)
	ui.addRect(tl, br, borderCol, 4, ui.RoundCornersAll, (active or overheated) and 1.8 or 1.0)

	local header = "BOOST [LALT]"
	local headerCol = colWhite
	if overheated then
		header = "BOOST OVERHEAT"
		headerCol = colRed
	elseif overdrive > 0.0 then
		header = string.format("OVERDRIVE %.1fs", overdrive)
		headerCol = colGreen
	elseif active then
		header = "BOOST ACTIVE"
		headerCol = colCyan
	end

	ui.addStyledText(Vector2(x + 8, y + 6), ui.anchor.left, ui.anchor.top, header, headerCol, pionillium.tiny)
	ui.addStyledText(Vector2(x + panelW - 8, y + 6), ui.anchor.right, ui.anchor.top,
		string.format("CELLS:%d [;]", cells), cells > 0 and colAmber or colDim, pionillium.tiny)

	-- Capacitor bar
	ui.addStyledText(Vector2(x + 8, y + 25), ui.anchor.left, ui.anchor.top, "CAP", colDim, pionillium.tiny)
	drawBar(Vector2(x + 42, y + 27), Vector2(x + panelW - 8, y + 36), cap,
		overdrive > 0 and colGreen or (cap < 0.25 and colAmber or colCyan))

	-- Heat bar
	ui.addStyledText(Vector2(x + 8, y + 43), ui.anchor.left, ui.anchor.top, "HEAT", colDim, pionillium.tiny)
	drawBar(Vector2(x + 42, y + 45), Vector2(x + panelW - 8, y + 54), heat,
		(heat >= 0.80 or overheated) and colRed or (heat >= 0.50 and colAmber or Color(235, 130, 55, 220)))

	if fsdBoost > 1.001 then
		local pct = math.floor((fsdBoost - 1.0) * 100 + 0.5)
		ui.addStyledText(Vector2(x + 8, y + 65), ui.anchor.left, ui.anchor.top,
			string.format("FSD INJECTED: +%d%% RANGE", pct), colGreen, pionillium.tiny)
	end
end

gameView.registerModule("sublight-booster", {
	showInHyperspace = false,
	draw = function()
		local player = Game.player
		if not player or not player:exists() or (player.GetHullPercent and player:GetHullPercent() <= 0) then return end

		local center = gameView.center or Vector2(ui.screenWidth * 0.5, ui.screenHeight * 0.5)
		local radius = ui.reticuleCircleRadius or (math.min(ui.screenWidth, ui.screenHeight) / 8)

		drawToasts(center, radius)
		drawBoosterHUD(player, center, radius)
	end,
	debugReload = function()
		package.reimport()
	end
})
