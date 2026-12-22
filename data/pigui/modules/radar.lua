-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Engine = require 'Engine'
local Game = require 'Game'
local Event = require 'Event'
local Input = require 'Input'

local Lang = require 'Lang'
local lui = Lang.GetResource("ui-core");

local ui = require 'pigui'

local player = nil
local pionillium = ui.fonts.pionillium
local pionillium_italic = ui.fonts.pionillium_italic
local colors = ui.theme.colors
local icons = ui.theme.icons

local SCREEN_BORDER = 6

local MAX_RADAR_SIZE = 1000000000
local MAX_SC_RADAR_SIZE = 1500000000000 -- 1.5e12 m (~5,000 ls) for Supercruise contacts
local MIN_RADAR_SIZE = 50
local DEFAULT_RADAR_SIZE = 10000

local shouldDisplay2DRadar = false
local landingRadarOverride = false
local wasGearExtended = false
local cachedTerrainScan = nil
local cachedTerrainTime = -1.0
local cachedTerrainSpan = -1.0
local blobSize = 6.0

local VEC_ZERO = Vector2(0)
local VEC_ONE = Vector2(1)
local VEC_ICON_12 = Vector2(12, 12)
local VEC_BLOB_HALF = Vector2(blobSize / 2)
local VEC_UP = Vector2(0, 1)
local VEC_RIGHT = Vector2(1, 0)
local VEC_DOWN = Vector2(0, -1)
local VEC_LEFT = Vector2(-1, 0)

-- These variable needs to be outside the draw function in order to capture the
-- current state between frames. We are trying to ensure that a mouse
-- click started and finished inside the radar area in order to trigger
-- the popups and actions.
local click_on_radar = false
local radar_popup_displayed = false
local popup_targets = {}

-- Current set of targets hovered over by the mouse
local mouseTargets = {}

local input_group = 'ShipHUD.RadarControl'
local keys = {
	radar_reset = Input.RegisterActionBinding('BindRadarZoomReset', input_group, { activator = { key = Input.keys.slash } } ),
	radar_toggle_mode = Input.RegisterActionBinding('BindRadarToggleMode', input_group, { activator = { key = Input.keys.semicolon } } ),
	-- TODO: Add axis
	radar_zoom_in = Input.RegisterActionBinding('BindRadarZoomIn', input_group, { activator = { key = Input.keys.comma } }, {}, { activator = { padButton = "PadL1" }, modifier1 = { padButton = "PadSouth" } } ),
	radar_zoom_out = Input.RegisterActionBinding('BindRadarZoomOut', input_group, { activator = { key = Input.keys.period } }, {}, { activator = { padButton = "PadR1" }, modifier1 = { padButton = "PadSouth" } } ),
}
local input_frame = Input.CreateInputFrame("ShipHudRadar", false)
input_frame:AddAction(keys.radar_reset)
input_frame:AddAction(keys.radar_toggle_mode)
input_frame:AddAction(keys.radar_zoom_in)
input_frame:AddAction(keys.radar_zoom_out)

local function getColorFor(item)
	local body = item.body
	if body == player:GetNavTarget() then
		return colors.radarNavTarget
	elseif body == player:GetCombatTarget() then
		return colors.radarCombatTarget
	elseif item.is_hostile then
		return colors.radarCombatTarget
	elseif body:IsShip() then
		return colors.radarShip
	elseif body:IsHyperspaceCloud() then
		return colors.radarCloud
	elseif body.IsBeltCluster and body:IsBeltCluster() then
		return colors.radarStation
	elseif body:IsMissile() then
		return colors.radarMissile
	elseif body:IsStation() then
		return colors.radarStation
	elseif body:IsCargoContainer() then
		return colors.radarCargo
	end
	return colors.radarUnknown
end

-- Creates a sequence 1, 2, 5, 10, ...
local zoomSeq = {
	0.0,
	math.log(2, 10),
	math.log(5, 10),
	1.0
}

-- Given a number in log10 form, return the next number in the above sequence
-- also in log10 form.
-- Because we're using the logarithm of base 10, each whole number increment is
-- an order of magnitude, allowing the above sequence to easily map to 1, 2, 5, 10
-- regardless of how many zeros follow, simply by changing the fractional part
-- of the logarithm form of the number.
local function findSeq(log10, up)
	local whole, frac = math.floor(log10), log10 % 1.0

	for i, step in ipairs(zoomSeq) do
		if step > frac then
			-- find the first step which is greater than our input value and snap
			-- up or down based on the function inputs
			return up and whole + step or whole + zoomSeq[i - 1]
		end
	end
end

-- Generate the next in a sequence of 1 2 5 10 20 ...
local function nextZoomSeq(currZoom, maxZoom)
	local log10 = math.log(currZoom, 10) + 0.1
	return math.min(10 ^ findSeq(log10, true), maxZoom)
end

-- Generate the previous in a sequence of 1 2 5 10 20 ...
local function prevZoomSeq(currZoom, minZoom)
	local log10 = math.log(currZoom, 10) - 0.1
	return math.max(10 ^ findSeq(log10, false), minZoom)
end

-- Normalize a number into the zoom sequence (1, 2, 5, 10, 20, ...), rounding
-- it up or down to the next item in the sequence (default: down).
local function normalizeToZoomSeq(number, up)
	return 10 ^ findSeq(math.log(number, 10), up)
end

local radar2d = {
	icon = icons.radar_2d,
	zoom = DEFAULT_RADAR_SIZE,
	size = ui.reticuleCircleRadius * 0.66,
	getRadius = function(self) return self.size end,
	zoomIn = function(self)
		self.zoom = prevZoomSeq(self.zoom, MIN_RADAR_SIZE)
	end,
	zoomOut = function(self)
		local inSC = player and player:GetFlightState() == "SUPERCRUISE"
		local maxZ = inSC and MAX_SC_RADAR_SIZE or MAX_RADAR_SIZE
		self.zoom = nextZoomSeq(self.zoom, maxZ)
	end,
	resetZoom = function(self)
		self.zoom = DEFAULT_RADAR_SIZE
	end,
	getZoom = function(self) return self.zoom end,
	isAutoZoom = function(self) return false end,
}

local radar = require 'PiGui.Modules.RadarWidget'()
radar.minZoom = MIN_RADAR_SIZE
radar.maxZoom = MAX_RADAR_SIZE
radar.zoom = DEFAULT_RADAR_SIZE
local radar3d = {
	icon = icons.radar_3d,
	auto_zoom = true,
	size = Vector2(ui.reticuleCircleRadius * 1.8, ui.reticuleCircleRadius * 1.4),
	getRadius = function(self) return self.size.x end,
	zoomIn = function(self)
		if self.auto_zoom then
			radar.zoom = normalizeToZoomSeq(radar.zoom, false)
		else
			radar.zoom = prevZoomSeq(radar.zoom, MIN_RADAR_SIZE)
		end
		self.auto_zoom = false
	end,
	zoomOut = function(self)
		local inSC = player and player:GetFlightState() == "SUPERCRUISE"
		local maxZ = inSC and MAX_SC_RADAR_SIZE or MAX_RADAR_SIZE
		if self.auto_zoom then
			radar.zoom = normalizeToZoomSeq(radar.zoom, true)
		else
			radar.zoom = nextZoomSeq(radar.zoom, maxZ)
		end
		self.auto_zoom = false
	end,
	resetZoom = function(self)
		radar.zoom = DEFAULT_RADAR_SIZE
		self.auto_zoom = true
	end,
	getZoom = function(self) return radar.zoom end,
	isAutoZoom = function(self) return self.auto_zoom end,
}

local landingTerrain = {
	icon = icons.radar_landing_loc,
	auto_zoom = true,
	manual_span = 200,
	min_span = 50,
	max_span = 2500,
	zoomIn = function(self)
		local cur = self.auto_zoom and (cachedTerrainScan and cachedTerrainScan.halfSpanM or 200) or self.manual_span
		self.manual_span = math.max(self.min_span, cur * 0.7)
		self.auto_zoom = false
		cachedTerrainTime = -1.0
	end,
	zoomOut = function(self)
		local cur = self.auto_zoom and (cachedTerrainScan and cachedTerrainScan.halfSpanM or 200) or self.manual_span
		self.manual_span = math.min(self.max_span, cur * 1.4)
		self.auto_zoom = false
		cachedTerrainTime = -1.0
	end,
	resetZoom = function(self)
		self.auto_zoom = true
		cachedTerrainTime = -1.0
	end,
	getZoom = function(self)
		if self.auto_zoom and cachedTerrainScan then
			return cachedTerrainScan.halfSpanM * 2
		end
		return self.manual_span * 2
	end,
	isAutoZoom = function(self) return self.auto_zoom end,
}

landingTerrain.draw = function(self, center, window_pos, window_size, scan)
	local wpos = window_pos
	local wsize = window_size
	local halfSpan = math.max(scan.halfSpanM, 1.0)
	local gridN = scan.gridN
	local heights = scan.heights

	-- Determine overall touchdown safety color
	local safeCol = Color(70, 235, 140, 255)
	local warnCol = Color(255, 195, 65, 255)
	local dangerCol = Color(255, 80, 70, 255)
	local statusCol = dangerCol
	if scan.landed or (scan.levelOk and scan.speedOk and scan.slopeOk) then
		statusCol = safeCol
	elseif scan.speedOk and scan.tiltDeg < 20.0 and scan.centerSlopeDeg < 25.0 then
		statusCol = warnCol
	end

	-- 1. Tactical beveled frame & dark cockpit backing
	local bgCol = colors.radarBackground or colors.uiBackground:opacity(0.68)
	local borderCol = colors.radarFrame or colors.uiPrimaryDark
	ui.addRectFilled(wpos, wpos + wsize, bgCol:opacity(0.78), 4, ui.RoundCornersAll)
	ui.addRect(wpos, wpos + wsize, borderCol:opacity(0.65), 4, ui.RoundCornersAll, 1.5)

	local bLen = 10
	local x0, y0 = wpos.x + 2, wpos.y + 2
	local x1, y1 = wpos.x + wsize.x - 2, wpos.y + wsize.y - 2
	local bracketCol = statusCol:opacity(0.85)
	ui.addLine(Vector2(x0, y0 + bLen), Vector2(x0, y0), bracketCol, 2)
	ui.addLine(Vector2(x0, y0), Vector2(x0 + bLen, y0), bracketCol, 2)
	ui.addLine(Vector2(x1 - bLen, y0), Vector2(x1, y0), bracketCol, 2)
	ui.addLine(Vector2(x1, y0), Vector2(x1, y0 + bLen), bracketCol, 2)
	ui.addLine(Vector2(x0, y1 - bLen), Vector2(x0, y1), bracketCol, 2)
	ui.addLine(Vector2(x0, y1), Vector2(x0 + bLen, y1), bracketCol, 2)
	ui.addLine(Vector2(x1 - bLen, y1), Vector2(x1, y1), bracketCol, 2)
	ui.addLine(Vector2(x1, y1), Vector2(x1, y1 - bLen), bracketCol, 2)

	-- 2. 3D tilted projection helper (ship nose +Z up-screen, starboard +X right, elevation +h up)
	local maxRelief = math.max(math.abs(scan.minH), math.abs(scan.maxH), 1.0)
	local reliefScaleM = math.max(12.0, math.min(halfSpan * 0.45, maxRelief * 1.4))
	local meshCenter = Vector2(center.x, center.y + wsize.y * 0.08)
	local scaleX = wsize.x * 0.41
	local scaleZ = wsize.y * 0.27
	local scaleY = wsize.y * 0.16

	local function project(nx, nz, hM)
		local persp = 1.0 / (1.0 + nz * 0.26)
		local sx = meshCenter.x + nx * scaleX * persp
		local sy = meshCenter.y - nz * scaleZ * persp - (hM / reliefScaleM) * scaleY * persp
		return Vector2(sx, sy)
	end

	-- Pre-project all grid vertices
	local proj = {}
	for iz = 1, gridN do
		local nz = ((iz - 1) / (gridN - 1)) * 2.0 - 1.0
		for ix = 1, gridN do
			local nx = ((ix - 1) / (gridN - 1)) * 2.0 - 1.0
			local idx = (iz - 1) * gridN + ix
			proj[idx] = project(nx, nz, heights[idx] or 0.0)
		end
	end

	-- 3. Draw shaded topographic terrain cells back-to-front (iz = gridN-1 down to 1)
	local cellStepM = (2.0 * halfSpan) / (gridN - 1)
	local midIdx = math.ceil(gridN * 0.5)
	for iz = gridN - 1, 1, -1 do
		local nzMid = (((iz - 0.5) / (gridN - 1)) * 2.0 - 1.0)
		for ix = 1, gridN - 1 do
			local nxMid = (((ix - 0.5) / (gridN - 1)) * 2.0 - 1.0)
			local edgeFade = math.max(0.18, 1.0 - 0.55 * math.max(math.abs(nxMid), math.abs(nzMid)))

			local i00 = (iz - 1) * gridN + ix
			local i10 = i00 + 1
			local i01 = iz * gridN + ix
			local i11 = i01 + 1

			local h00, h10 = heights[i00] or 0, heights[i10] or 0
			local h01, h11 = heights[i01] or 0, heights[i11] or 0
			local maxDH = math.max(math.abs(h10 - h00), math.abs(h01 - h00), math.abs(h11 - h10), math.abs(h11 - h01))
			local slopeDeg = math.deg(math.atan(maxDH / math.max(cellStepM, 1.0)))
			local avgH = (h00 + h10 + h01 + h11) * 0.25

			local cellCol
			if slopeDeg > 20.0 or avgH > math.max(8.0, scan.altAGL + 2.0) then
				cellCol = Color(235, 75, 65, math.floor(52 * edgeFade))
			elseif slopeDeg > 10.0 then
				cellCol = Color(240, 185, 55, math.floor(44 * edgeFade))
			else
				cellCol = Color(45, 200, 165, math.floor(34 * edgeFade))
			end

			local p00, p10, p11, p01 = proj[i00], proj[i10], proj[i11], proj[i01]
			ui.addTriangleFilled(p00, p10, p11, cellCol)
			ui.addTriangleFilled(p00, p11, p01, cellCol)
		end
	end

	-- 4. Draw crisp wireframe contour lines (highlight center cross-sections)
	for iz = 1, gridN do
		local isCenterZ = (iz == midIdx)
		for ix = 1, gridN do
			local isCenterX = (ix == midIdx)
			local i0 = (iz - 1) * gridN + ix
			if ix < gridN then
				local col = isCenterZ and Color(110, 240, 205, 160) or Color(75, 195, 175, 75)
				ui.addLine(proj[i0], proj[i0 + 1], col, isCenterZ and 1.4 or 1.0)
			end
			if iz < gridN then
				local col = isCenterX and Color(110, 240, 205, 160) or Color(75, 195, 175, 75)
				ui.addLine(proj[i0], proj[i0 + gridN], col, isCenterX and 1.4 or 1.0)
			end
		end
	end

	-- 5. Optional station landing pad navaid projected onto terrain plane
	local navTarget = player:GetNavTarget()
	if navTarget and navTarget:IsStation() and navTarget:GetAssignedBayNumber(Game.player) >= 0 then
		local pos_err = navTarget:GetAssignedBayNavError(Game.player)
		local pnx = math.clamp(pos_err.x / halfSpan, -0.95, 0.95)
		local pnz = math.clamp(-pos_err.z / halfSpan, -0.95, 0.95)
		local padPos = project(pnx, pnz, 0.0)
		local padCol = colors.radarStation or Color(120, 210, 255, 220)
		ui.addCircle(padPos, 6, padCol, 12, 1.5)
		ui.addLine(padPos + Vector2(-9, 0), padPos + Vector2(9, 0), padCol, 1.2)
		ui.addLine(padPos + Vector2(0, -9), padPos + Vector2(0, 9), padCol, 1.2)
	end

	-- 6. Ground touchdown ring + crosshair directly beneath ship (0, 0, h=0)
	local groundPt = project(0.0, 0.0, 0.0)
	local ringRx = math.max(10.0, math.min(26.0, (scan.shipRadius / halfSpan) * scaleX * 1.4))
	local ringRy = ringRx * 0.56
	local segs = 20
	for s = 0, segs - 1 do
		local a0 = (s / segs) * math.pi * 2.0
		local a1 = ((s + 1) / segs) * math.pi * 2.0
		ui.addLine(
			groundPt + Vector2(math.cos(a0) * ringRx, math.sin(a0) * ringRy),
			groundPt + Vector2(math.cos(a1) * ringRx, math.sin(a1) * ringRy),
			statusCol, 1.8)
	end
	ui.addLine(groundPt + Vector2(-ringRx - 6, 0), groundPt + Vector2(-ringRx + 3, 0), statusCol, 1.5)
	ui.addLine(groundPt + Vector2(ringRx - 3, 0), groundPt + Vector2(ringRx + 6, 0), statusCol, 1.5)
	ui.addLine(groundPt + Vector2(0, -ringRy - 4), groundPt + Vector2(0, -ringRy + 2), statusCol, 1.5)
	ui.addLine(groundPt + Vector2(0, ringRy - 2), groundPt + Vector2(0, ringRy + 4), statusCol, 1.5)

	-- 7. Horizontal drift velocity vector on the ground plane
	local driftSpeed = math.sqrt(scan.horizRight * scan.horizRight + scan.horizFwd * scan.horizFwd)
	if driftSpeed > 0.3 then
		local dLen = math.clamp(driftSpeed / 25.0, 0.08, 0.85)
		local dirX = scan.horizRight / driftSpeed
		local dirZ = scan.horizFwd / driftSpeed
		local driftEnd = project(dirX * dLen, dirZ * dLen, 0.0)
		local driftCol = driftSpeed < 8.0 and Color(110, 225, 255, 220) or warnCol
		ui.addLine(groundPt, driftEnd, driftCol, 2.0)
		ui.addCircleFilled(driftEnd, 2.5, driftCol, 8)
	end

	-- 8. Vertical plumb line + ship attitude marker (roll/pitch)
	local altFrac = math.clamp(scan.altAGL / (halfSpan * 0.8), 0.0, 1.0)
	local shipPt = Vector2(groundPt.x, groundPt.y - altFrac * (wsize.y * 0.30))
	if altFrac > 0.03 then
		ui.addLine(shipPt, groundPt, statusCol:opacity(0.65), 1.3)
	end
	local rollRad = math.rad(scan.rollDeg)
	local cr, sr = math.cos(rollRad), math.sin(rollRad)
	local wSpan = 10.0
	local wingL = shipPt + Vector2(-wSpan * cr, -wSpan * sr)
	local wingR = shipPt + Vector2(wSpan * cr, wSpan * sr)
	local pitchTick = shipPt + Vector2(0, -math.clamp(scan.pitchDeg / 30.0, -1.0, 1.0) * 6.0)
	ui.addLine(wingL, shipPt, statusCol, 2.2)
	ui.addLine(shipPt, wingR, statusCol, 2.2)
	ui.addLine(shipPt, pitchTick, statusCol, 1.6)
	ui.addCircleFilled(shipPt, 2.5, statusCol, 8)

	-- 9. Avionics telemetry readouts
	local modeLabel = scan.landed and "TOUCHDOWN" or (scan.gearState < 0.99 and "GEAR DEPLOY" or "TERRAIN LANDING")
	local modeCol = scan.landed and safeCol or (scan.gearState < 0.99 and warnCol or statusCol)
	ui.addStyledText(wpos + Vector2(6, 4), ui.anchor.left, ui.anchor.top,
		modeLabel, modeCol, pionillium.small, nil, colors.lightBlackBackground)

	local altStr = scan.altAGL >= 1000 and string.format("%.1fkm", scan.altAGL / 1000.0) or string.format("%.0fm", math.max(0.0, scan.altAGL))
	local vsCol = math.abs(scan.vertSpeed) < 12.0 and safeCol or (math.abs(scan.vertSpeed) < 25.0 and warnCol or dangerCol)
	ui.addStyledText(wpos + Vector2(wsize.x - 6, 4), ui.anchor.right, ui.anchor.top,
		string.format("ALT %s  V/S %+.1f", altStr, scan.vertSpeed), vsCol, pionillium.small, nil, colors.lightBlackBackground)

	local lvlSlpCol = (scan.levelOk and scan.slopeOk) and safeCol or ((scan.tiltDeg < 20.0 and scan.centerSlopeDeg < 25.0) and warnCol or dangerCol)
	ui.addStyledText(Vector2(center.x, wpos.y + wsize.y - 3), ui.anchor.center, ui.anchor.bottom,
		string.format("LVL %.0f°  SLP %.0f°", scan.tiltDeg, scan.centerSlopeDeg), lvlSlpCol, pionillium.small, nil, colors.lightBlackBackground)
end

local function showRadarTooltip(entries)
	if #entries == 0 then return end
	local hasDebugOnly = false
	for _, t in ipairs(entries) do
		if t.debug_only then
			hasDebugOnly = true
			break
		end
	end
	if not hasDebugOnly then
		local labels = {}
		for _, t in ipairs(entries) do
			table.insert(labels, t.label)
		end
		ui.setTooltip(table.concat(labels, "\n"))
	else
		ui.customTooltip(function()
			for _, t in ipairs(entries) do
				local font = t.debug_only and pionillium_italic.small or pionillium.small
				ui.withFont(font, function()
					ui.text(t.label)
				end)
			end
		end)
	end
end

-- display the 2D radar
radar2d.draw = function(self, center)
	local inSC = player and player:GetFlightState() == "SUPERCRUISE"
	local maxZoomLimit = inSC and MAX_SC_RADAR_SIZE or MAX_RADAR_SIZE
	local targets = ui.getTargetsNearby(math.min(self.zoom, maxZoomLimit))
	local lineThickness = 1.5
	local size = self.size - lineThickness
	local halfsize = size * 0.5
	local thirdsize = size * 0.3
	local twothirdsize = size * 0.7
	local fgColor = colors.uiPrimary
	local bgColor = colors.uiBackground:opacity(0.54)

	local function line(x,y)
		-- Uncomment to extend the radial line all the way to the outer circle
		-- ui.addLine(center + Vector2(x, y) * halfsize, center + Vector2(x,y) * size, colors.uiPrimaryDark, lineThickness)
		ui.addLine(center + Vector2(x, y) * thirdsize, center + Vector2(x,y) * twothirdsize, fgColor, lineThickness)
	end

	-- radar background and border
	ui.addCircleFilled(center, size, bgColor, ui.circleSegments(size), 1)
	ui.addCircle(center, size, fgColor, ui.circleSegments(size), lineThickness * 2)

	-- inner circles
	-- Uncomment to add an additional circle dividing the 2D radar display
	--	ui.addCircle(center, halfsize, fgColor, ui.circleSegments(halfsize), lineThickness)
	ui.addCircle(center, thirdsize, fgColor, ui.circleSegments(thirdsize), lineThickness)
	ui.addCircle(center, twothirdsize, fgColor, ui.circleSegments(twothirdsize), lineThickness)
	local l = ui.oneOverSqrtTwo
	-- cross-lines
	line(-l, l)
	line(-l, -l)
	line(l, -l)
	line(l, l)

	-- Draw target markers
	local combatTarget = player:GetCombatTarget()
	local navTarget = player:GetNavTarget()
	local tooltip = {}
	mouseTargets = {}
	for k,v in pairs(targets) do
		if v.distance < self.zoom then
			local halfRadarSize = self.zoom / 2
			local alpha = 255
			if v.distance > halfRadarSize then
				alpha = 255 * (1 - (v.distance - halfRadarSize) / halfRadarSize)
			end
			local position = center + v.aep * size * 2
			if v.body == navTarget then
				local color = Color(colors.navTarget.r, colors.navTarget.g, colors.navTarget.b, alpha)
				ui.addIcon(position, icons.square, color, VEC_ICON_12, ui.anchor.center, ui.anchor.center)
			elseif v.body == combatTarget then
				local color = Color(colors.combatTarget.r, colors.combatTarget.g, colors.combatTarget.b, alpha)
				ui.addIcon(position, icons.square, color, VEC_ICON_12, ui.anchor.center, ui.anchor.center)
			else
				local color = getColorFor(v)
				ui.addCircleFilled(position, 2, color, 4, 1)
			end
			local mouse_position = ui.getMousePos()
			if (mouse_position - position):length() < 4 then
				table.insert(tooltip, { label = v.label, debug_only = v.debug_only })
				table.insert(mouseTargets, v)
			end
		end
	end
	if not radar_popup_displayed and #tooltip > 0 then
		showRadarTooltip(tooltip)
	end
end

-- Return tooltip for target
local function drawTarget(target, scale, center, color)
	local pos = target.rel_position
	local basePos = Vector2(pos.x * scale.x + center.x, pos.z * scale.y + center.y)
	local blobPos = Vector2(basePos.x, basePos.y - pos.y * scale.y);
	local blobHalfSize = VEC_BLOB_HALF
	local tooltip = {}

	ui.addLine(basePos, blobPos, color:shade(0.1), 2)
	ui.addRectFilled(blobPos - blobHalfSize, blobPos + blobHalfSize, color, 0, ui.RoundCornersNone)
	local mouse_position = ui.getMousePos()
	if (mouse_position - blobPos):length() < 4 then
		table.insert(tooltip, { label = target.label, debug_only = target.debug_only })
	end
	return tooltip
end

-- Return distance of line-circle intersection.
local function line_circle_clip(origin, dir, radius)
	local c_sqr = origin:lengthSqr()
	local b = -dir:dot(origin)
	local d = b * b - c_sqr + (radius * radius)
	return b + math.sqrt(d)
end

local function locating_line(center, pos, dir, offset)
	local inv_radius = VEC_ONE / radar.radius

	local pos_start = pos + dir * offset * inv_radius
	local line_a_len = line_circle_clip(pos_start, dir, 1)

	if line_a_len > 0 then
		ui.addLine(
			pos_start * radar.radius + center,
			(pos_start + dir * line_a_len) * radar.radius + center,
			colors.radarLandingGuide, 2)
	end
end

radar3d.draw = function(self, center)
	local inSC = player:GetFlightState() == "SUPERCRUISE"
	local maxZoomLimit = inSC and MAX_SC_RADAR_SIZE or MAX_RADAR_SIZE
	local targets = ui.getTargetsNearby(maxZoomLimit)
	local tooltip = {}

	local combatTarget = player:GetCombatTarget()
	local navTarget = player:GetNavTarget()
	local maxBodyDist = 0.0
	local maxShipDist = 0.0
	local nearestHostileDist = nil
	local nearestShipDist = nil
	local maxCargoDist = 0.0

	radar.maxZoom = maxZoomLimit
	radar.size = self.size
	radar.zoom = radar.zoom or DEFAULT_RADAR_SIZE
	local scale = radar.radius / radar.zoom
	ui.setCursorScreenPos(center - self.size / 2.0)

	mouseTargets = {}

	-- draw targets below the plane
	for k, v in pairs(targets) do
		-- collect some values for zoom updates later
		maxBodyDist = math.max(maxBodyDist, v.distance)
		local shipSnapRange = inSC and MAX_SC_RADAR_SIZE or 50000
		if v.body:IsShip() and v.distance < shipSnapRange then
			maxShipDist = math.max(maxShipDist, v.distance)
			if not nearestShipDist or v.distance < nearestShipDist then
				nearestShipDist = v.distance
			end
			if v.is_hostile and (not nearestHostileDist or v.distance < nearestHostileDist) then
				nearestHostileDist = v.distance
			end
		end

		-- only snap to cargo containers if they're less than 25km away (arbitrary)
		if v.body:IsCargoContainer() and v.distance < 25000 then
			maxCargoDist = math.max(maxCargoDist, v.distance)
		end

		if v.distance < radar.zoom and v.rel_position.y < 0.0 then
			local color = (v.body == navTarget and colors.navTarget) or
			              (v.body == combatTarget and colors.combatTarget) or
						  getColorFor(v)
			local radarTarget = drawTarget(v, scale, center, color)
			if #radarTarget > 0 then
				table.append(tooltip, radarTarget)
				table.insert(mouseTargets, v)
			end
		end
	end

	-- draw the radar plane itself
	ui.withStyleColors({
		FrameBg = colors.radarBackground,
		FrameBgActive = colors.radarFrame,
	}, function()
		radar:Draw()
	end)

	-- Display landing navaid
	if navTarget and navTarget:IsStation() and navTarget:GetAssignedBayNumber(Game.player) >= 0 then

		local pos_err = navTarget:GetAssignedBayNavError(Game.player)

		local rel_pos = Vector2(pos_err.x / radar.zoom, pos_err.z / radar.zoom)

		if rel_pos:lengthSqr() < 1.0 then

			local pos = rel_pos * radar.radius + center

			local offset = Vector2(ui.getTextLineHeight() * 0.6)
			locating_line(center, rel_pos, VEC_UP, offset)
			locating_line(center, rel_pos, VEC_RIGHT, offset)
			locating_line(center, rel_pos, VEC_DOWN, offset)
			locating_line(center, rel_pos, VEC_LEFT, offset)

			local font = ui.fonts.pionicons.medium
			ui.withFont(font, function()
				local offset = Vector2(-font.size * 0.5)
				ui.addText(pos + offset, colors.radarStation, ui.get_icon_glyph(icons.radar_landing_loc))
			end)

		end

	end

	-- draw targets above the plane
	for k, v in pairs(targets) do
		if v.distance < radar.zoom and v.rel_position.y >= 0.0 then
			local color = (v.body == navTarget and colors.navTarget) or
			              (v.body == combatTarget and colors.combatTarget) or
						  getColorFor(v)
			local radarTarget = drawTarget(v, scale, center, color)
			if #radarTarget > 0 then
				table.append(tooltip, radarTarget)
				table.insert(mouseTargets, v)
			end
		end
	end

	-- display tooltip if mouse is over a target pip
	if not radar_popup_displayed and #tooltip > 0 then
		showRadarTooltip(tooltip)
	end

	-- handle automatic radar zoom based on player surroundings
	if self.auto_zoom then
		local maxDist = maxBodyDist
		if inSC then
			if combatTarget then
				maxDist = combatTarget:GetPositionRelTo(player):length() * 1.4
			elseif nearestHostileDist then
				maxDist = math.max(nearestHostileDist * 1.8, 3000000)
			elseif navTarget then
				local dist = navTarget:GetPositionRelTo(player):length()
				maxDist = dist > maxZoomLimit and maxBodyDist or dist * 1.4
			elseif nearestShipDist and nearestShipDist <= 4.5e10 then
				maxDist = math.max(nearestShipDist * 2.0, 5000000)
			end
		else
			if combatTarget then
				maxDist = combatTarget:GetPositionRelTo(player):length() * 1.4
			elseif maxShipDist > 0 then
				maxDist = maxShipDist * 1.4
			elseif maxCargoDist > 0 then
				maxDist = maxCargoDist * 1.4
			elseif navTarget then
				local dist = navTarget:GetPositionRelTo(player):length()
				maxDist = dist > maxZoomLimit and maxBodyDist or dist * 1.4
			end
		end
		radar.zoom = math.clamp(radar.zoom + (maxDist - radar.zoom) * 0.03, MIN_RADAR_SIZE, maxZoomLimit)
	end
end

local function onTargetClicked(target)
	if target.body:IsShip() then
		if Game.player:GetCombatTarget() == target.body then
			Game.player:SetCombatTarget(nil)
		else
			Game.player:SetCombatTarget(target.body)
		end
	else
		if Game.player:GetNavTarget() == target.body then
			Game.player:SetNavTarget(nil)
		else
			Game.player:SetNavTarget(target.body)
		end
	end
end

-- display either the 3D or the 2D radar, show a popup on right click to select
local function displayRadar()
	if ui.optionsWindow.isOpen or Game.CurrentView() ~= "WorldView" then return end
	player = player or Game.player

	-- only display if there actually *is* a radar installed
	local equipped_radar = player:GetComponent("EquipSet"):GetInstalledOfType("sensor.radar")
	-- TODO: get ship radar capability and determine functionality based on level of radar installed
	if #equipped_radar == 0 then return end

	local center = Vector2(ui.screenWidth / 2, ui.screenHeight - radar2d.size - SCREEN_BORDER)
	if (player["radar_cap"] or 0) <= 0 or (player.AreSensorsDisabled and player:AreSensorsDisabled()) then
		ui.addStyledText(center, ui.anchor.center, ui.anchor.center,
			"RADAR / SENSORS OFFLINE", colors.alertRed, pionillium.small, nil, colors.lightBlackBackground)
		return
	end

	local gearExtended = (player:GetWheelState() or 0) > 0.05
	if gearExtended and not wasGearExtended then
		landingRadarOverride = false
		cachedTerrainTime = -1.0
	end
	wasGearExtended = gearExtended

	if gearExtended and not landingRadarOverride then
		local now = ui.getTime()
		local reqSpan = landingTerrain.auto_zoom and 0 or landingTerrain.manual_span
		if not cachedTerrainScan or (now - cachedTerrainTime) >= 0.05 or reqSpan ~= cachedTerrainSpan then
			cachedTerrainScan = ui.getLandingTerrainScan(15, reqSpan)
			cachedTerrainTime = now
			cachedTerrainSpan = reqSpan
		end
	else
		cachedTerrainScan = nil
	end

	local inLandingMode = gearExtended and not landingRadarOverride and cachedTerrainScan ~= nil
	local instrument = inLandingMode and landingTerrain or (shouldDisplay2DRadar and radar2d or radar3d)
	local zoom = 0
	local toggle_radar = false

	local window_width = ui.reticuleCircleRadius * 1.8
	local window_height = radar2d.size * 2
	local window_pos = Vector2(center.x - window_width / 2, center.y - window_height / 2)
	local windowFlags = ui.WindowFlags {"NoTitleBar", "NoResize", "NoFocusOnAppearing", "NoBringToFrontOnFocus", "NoSavedSettings", "NoNav"}

	--
	-- keyboard handling
	--
	if keys.radar_zoom_in:IsJustActive() then
		zoom = 1
	elseif keys.radar_zoom_out:IsJustActive() then
		zoom = -1
	end
	if keys.radar_reset:IsJustActive() then
		zoom = 0
		instrument:resetZoom()
	end
	if keys.radar_toggle_mode:IsJustActive() then
		toggle_radar = true
	end

	--
	-- popup functions
	--
	ui.popup("radartargetselector", function()
		for k,v in pairs(popup_targets) do
			ui.withFont(v.debug_only and pionillium_italic.medium or pionillium.medium, function()
				if ui.selectable(v.label) then
					onTargetClicked(v)
					radar_popup_displayed = false
				end
			end)
		end
	end)

	--
	-- mouse handling
	--
	local isMouseOverRadar = function()
		if not inLandingMode and shouldDisplay2DRadar then
			local mp = ui.getMousePos()
			return (mp - center):length() < radar2d.getRadius(radar2d)
		end
		return ui.isMouseHoveringRect(
			Vector2(center.x - window_width/2,
			        center.y - window_height/2),
			Vector2(center.x + window_width/2,
			        center.y + window_height/2))
	end

	if radar_popup_displayed then
		if ui.isMouseReleased(0) then
			radar_popup_displayed = false
			click_on_radar = false
		end
	elseif isMouseOverRadar() then
		if not inLandingMode then
			if not click_on_radar and ui.isMouseClicked(0) then
				click_on_radar = true
			end
			if click_on_radar and ui.isMouseReleased(0) then
				-- check if we are on a pip and if so, set it as the target
				popup_targets = mouseTargets
				if #popup_targets > 1 then
					ui.openPopup("radartargetselector")
					radar_popup_displayed = true
				elseif #popup_targets > 0 then
					onTargetClicked(popup_targets[1])
				end
				click_on_radar = false
			end
		end
		if zoom == 0 then
			zoom = ui.getMouseWheel()
		end
	end

	-- Update the zoom level
	if zoom > 0 then
		instrument:zoomIn()
	elseif zoom < 0 then
		instrument:zoomOut()
	end

	--
	-- drawing functionality
	--
	-- This is in a window so the buttons work and the mouse-wheel is captured
	ui.setNextWindowPos(window_pos, "Always")
	ui.setNextWindowPadding(VEC_ZERO)
	ui.setNextWindowSize(Vector2(window_width, window_height), "Always")
	ui.window("radar", windowFlags, function()

		-- Draw the actual radar or landing terrain view
		if inLandingMode then
			instrument:draw(center, window_pos, Vector2(window_width, window_height), cachedTerrainScan)
		else
			instrument:draw(center)
		end

		-- Draw radar mode toggle button
		local toggle_button_size = radar2d.size / 3.5
		ui.setCursorPos(Vector2(0, window_height - toggle_button_size))
		local icon = inLandingMode and (shouldDisplay2DRadar and radar2d.icon or radar3d.icon) or (shouldDisplay2DRadar and radar3d.icon or radar2d.icon)
		local clicked = ui.mainMenuButton(icon, lui.HUD_RADAR_TOGGLE_MODE, false, Vector2(toggle_button_size))
		if toggle_radar or clicked then
			if inLandingMode then
				landingRadarOverride = true
			else
				shouldDisplay2DRadar = not shouldDisplay2DRadar
			end
		end

		-- Draw zoom mode indicator (for 3D radar and landing terrain view)
		if inLandingMode or not shouldDisplay2DRadar then
			local button_size = toggle_button_size / 1.5
			local tt = instrument:isAutoZoom() and lui.HUD_RADAR_ZOOM_MODE_AUTOMATIC or lui.HUD_RADAR_ZOOM_MODE_MANUAL
			ui.sameLine()
			ui.addCursorPos(Vector2(0, toggle_button_size - button_size))
			icon = instrument:isAutoZoom() and icons.radar_automatic or icons.radar_manual
			local theme = instrument:isAutoZoom() and ui.theme.buttonColors.disabled or ui.theme.buttonColors.default
			local clicked = ui.mainMenuButton(icon, tt, theme, Vector2(button_size))
			if clicked then
				if instrument:isAutoZoom() then
					instrument:zoomOut()
				else
					instrument:resetZoom()
				end
			end
		end

		-- Quick button to return to Landing Terrain View if user overrode it while gear is extended
		if not inLandingMode and gearExtended and landingRadarOverride then
			local button_size = toggle_button_size / 1.5
			ui.sameLine()
			ui.addCursorPos(Vector2(0, toggle_button_size - button_size))
			if ui.mainMenuButton(landingTerrain.icon, "Landing Terrain View", ui.theme.buttonColors.default, Vector2(button_size)) then
				landingRadarOverride = false
				cachedTerrainTime = -1.0
			end
		end

		-- Draw radar range
		local distance = ui.Format.Distance(instrument:getZoom())
		local textpos = ui.getWindowPos() + Vector2(window_width, window_height)
		ui.addStyledText(textpos, ui.anchor.right, ui.anchor.bottom, distance, colors.frame, pionillium.small, lui.HUD_RADAR_DISTANCE, colors.lightBlackBackground)

	end) -- radar window

end -- function displayRadar()

-- view has changed, update input frame
Event.Register("onViewChanged", function(newView, previousView)
	if newView == "WorldView" then
		input_frame:AddToStack()
	elseif previousView == "WorldView" then
		input_frame:RemoveFromStack()
	end
end)

-- reset radar to default at game end
Event.Register("onGameEnd", function()
	player = nil
	shouldDisplay2DRadar = false
	landingRadarOverride = false
	wasGearExtended = false
	cachedTerrainScan = nil
	cachedTerrainTime = -1.0
	cachedTerrainSpan = -1.0
	radar2d:resetZoom()
	radar3d:resetZoom()
	landingTerrain:resetZoom()
end)

-- save/load preference
require 'Serializer':Register("PiguiRadar",
	function () return { shouldDisplay2DRadar = shouldDisplay2DRadar } end,
	function (data) shouldDisplay2DRadar = data.shouldDisplay2DRadar end)

ui.registerModule("world-view", {
	id = "game-view-radar-module",
	draw = displayRadar,
	debugReload = function()
		package.reimport()
	end
})

return {}
