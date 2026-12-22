-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt
--
-- Universal Steam-style non-lettered positional gamepad glyph renderer.
-- Renders face buttons as 4-circle diamonds (3 hollow rings + 1 filled circle)
-- so physical positions match identically across 8BitDo, Anbernic, Nintendo,
-- Xbox, PlayStation, Steam Deck, and remote-streaming controllers.

local ui = require 'pigui.baseui'
local Vector2 = _G.Vector2
local Color = _G.Color

local gamepadGlyphs = {}

local DEFAULT_FG = Color(235, 242, 250, 245)
local DEFAULT_ACCENT = Color(72, 210, 255, 255)

local function drawDiamond(center, size, activePos, fg, accent)
	local r = size * 0.165
	local dist = size * 0.285
	local stroke = math.max(1.4, size * 0.065)
	local positions = {
		North = Vector2(center.x, center.y - dist),
		South = Vector2(center.x, center.y + dist),
		West  = Vector2(center.x - dist, center.y),
		East  = Vector2(center.x + dist, center.y),
	}
	for name, p in pairs(positions) do
		if name == activePos then
			ui.addCircleFilled(p, r, accent or fg, 18)
		else
			ui.addCircle(p, r, fg, 18, stroke)
		end
	end
end

local function drawDpad(center, size, activeDir, fg, accent)
	local armW = size * 0.26
	local armL = size * 0.42
	local halfW = armW * 0.5
	local stroke = math.max(1.2, size * 0.055)
	local colActive = accent or fg

	local rects = {
		Up    = { Vector2(center.x - halfW, center.y - armL), Vector2(center.x + halfW, center.y - halfW) },
		Down  = { Vector2(center.x - halfW, center.y + halfW), Vector2(center.x + halfW, center.y + armL) },
		Left  = { Vector2(center.x - armL, center.y - halfW), Vector2(center.x - halfW, center.y + halfW) },
		Right = { Vector2(center.x + halfW, center.y - halfW), Vector2(center.x + armL, center.y + halfW) },
	}
	-- Center square
	ui.addRect(Vector2(center.x - halfW, center.y - halfW), Vector2(center.x + halfW, center.y + halfW), fg, 0, ui.RoundCornersNone, stroke)
	for dir, box in pairs(rects) do
		if dir == activeDir then
			ui.addRectFilled(box[1], box[2], colActive, 2, ui.RoundCornersNone)
		else
			ui.addRect(box[1], box[2], fg, 2, ui.RoundCornersNone, stroke)
		end
	end
end

local function drawShoulder(center, size, label, isTrigger, fg, accent)
	local col = accent or fg
	local w = size * 0.92
	local h = isTrigger and (size * 0.72) or (size * 0.52)
	local tl = Vector2(center.x - w * 0.5, center.y - h * 0.5)
	local br = Vector2(center.x + w * 0.5, center.y + h * 0.5)
	local stroke = math.max(1.3, size * 0.06)
	local round = isTrigger and (size * 0.14) or (size * 0.22)
	ui.addRect(tl, br, col, round, ui.RoundCornersAll, stroke)
	local font = { name = "pionillium", size = math.max(9, math.floor(size * 0.36)) }
	ui.addStyledText(center, ui.anchor.center, ui.anchor.center, label, col, font)
end

local function drawStick(center, size, label, pressed, fg, accent)
	local col = pressed and (accent or fg) or fg
	local r = size * 0.38
	local stroke = math.max(1.3, size * 0.06)
	ui.addCircle(center, r, col, 20, stroke)
	if pressed then
		ui.addCircle(center, r + size * 0.10, col, 20, stroke * 0.85)
	end
	local font = { name = "pionillium", size = math.max(9, math.floor(size * 0.34)) }
	ui.addStyledText(center, ui.anchor.center, ui.anchor.center, label, col, font)
end

local function drawSelect(center, size, fg)
	local stroke = math.max(1.2, size * 0.055)
	local w = size * 0.38
	local h = size * 0.30
	-- Back overlapping window
	ui.addRect(Vector2(center.x - w * 0.85, center.y - h * 0.85), Vector2(center.x + w * 0.35, center.y + h * 0.35), fg, 1, ui.RoundCornersNone, stroke)
	-- Front overlapping window
	ui.addRect(Vector2(center.x - w * 0.35, center.y - h * 0.35), Vector2(center.x + w * 0.85, center.y + h * 0.85), fg, 1, ui.RoundCornersNone, stroke)
end

local function drawStart(center, size, fg)
	local stroke = math.max(1.5, size * 0.075)
	local halfW = size * 0.30
	local dy = size * 0.18
	ui.addLine(Vector2(center.x - halfW, center.y - dy), Vector2(center.x + halfW, center.y - dy), fg, stroke)
	ui.addLine(Vector2(center.x - halfW, center.y),      Vector2(center.x + halfW, center.y),      fg, stroke)
	ui.addLine(Vector2(center.x - halfW, center.y + dy), Vector2(center.x + halfW, center.y + dy), fg, stroke)
end

function gamepadGlyphs.draw(pos, size, buttonId, fgColor, accentColor)
	local fg = fgColor or DEFAULT_FG
	local accent = accentColor or DEFAULT_ACCENT
	local center = Vector2(pos.x + size * 0.5, pos.y + size * 0.5)

	if buttonId == "PadSouth" then
		drawDiamond(center, size, "South", fg, accent)
	elseif buttonId == "PadEast" then
		drawDiamond(center, size, "East", fg, accent)
	elseif buttonId == "PadWest" then
		drawDiamond(center, size, "West", fg, accent)
	elseif buttonId == "PadNorth" then
		drawDiamond(center, size, "North", fg, accent)
	elseif buttonId == "PadDpadUp" then
		drawDpad(center, size, "Up", fg, accent)
	elseif buttonId == "PadDpadDown" then
		drawDpad(center, size, "Down", fg, accent)
	elseif buttonId == "PadDpadLeft" then
		drawDpad(center, size, "Left", fg, accent)
	elseif buttonId == "PadDpadRight" then
		drawDpad(center, size, "Right", fg, accent)
	elseif buttonId == "PadL1" then
		drawShoulder(center, size, "L1", false, fg, accent)
	elseif buttonId == "PadR1" then
		drawShoulder(center, size, "R1", false, fg, accent)
	elseif buttonId == "PadL2" or buttonId == "PadTriggerLeft" then
		drawShoulder(center, size, "L2", true, fg, accent)
	elseif buttonId == "PadR2" or buttonId == "PadTriggerRight" then
		drawShoulder(center, size, "R2", true, fg, accent)
	elseif buttonId == "PadL3" then
		drawStick(center, size, "L3", true, fg, accent)
	elseif buttonId == "PadR3" then
		drawStick(center, size, "R3", true, fg, accent)
	elseif buttonId == "PadLeftX" or buttonId == "PadLeftY" then
		drawStick(center, size, "LS", false, fg, accent)
	elseif buttonId == "PadRightX" or buttonId == "PadRightY" then
		drawStick(center, size, "RS", false, fg, accent)
	elseif buttonId == "PadSelect" then
		drawSelect(center, size, fg)
	elseif buttonId == "PadStart" then
		drawStart(center, size, fg)
	else
		local r = size * 0.36
		ui.addCircle(center, r, fg, 16, math.max(1.2, size * 0.06))
	end
end

function gamepadGlyphs.inline(buttonId, size, fgColor, accentColor)
	local sz = size or ui.rescaleUI(22)
	local pos = ui.getCursorScreenPos()
	ui.dummy(Vector2(sz, sz))
	gamepadGlyphs.draw(pos, sz, buttonId, fgColor, accentColor)
end

function gamepadGlyphs.drawChord(pos, size, buttonIds, fgColor, accentColor)
	local fg = fgColor or DEFAULT_FG
	local x = pos.x
	local plusFont = { name = "pionillium", size = math.max(10, math.floor(size * 0.55)) }
	local plusW = size * 0.45
	for i, id in ipairs(buttonIds) do
		if i > 1 then
			ui.addStyledText(Vector2(x + plusW * 0.5, pos.y + size * 0.5), ui.anchor.center, ui.anchor.center, "+", fg, plusFont)
			x = x + plusW
		end
		gamepadGlyphs.draw(Vector2(x, pos.y), size, id, fg, accentColor)
		x = x + size
	end
	return x - pos.x
end

return gamepadGlyphs
