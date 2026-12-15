-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game = require 'Game'
local Format = require 'Format'
local Lang = require 'Lang'
local PlayerState = require 'PlayerState'
local CrossSystemNav = require 'modules.System.CrossSystemNav'
local Gravity = require 'pigui.libs.gravity'
local ui = require 'pigui'
local Vector2 = _G.Vector2
local Color = _G.Color

local lc = Lang.GetResource("core")
local colors = ui.theme.colors
local icons = ui.theme.icons
local styles = ui.theme.styles

local pionillium = ui.fonts.pionillium

-- Local UI selection state (mutually exclusive with C++ surface pin)
local lastBodyKey = nil
local selectedBookmarkId = nil
local selectedStarportIdx = nil

local function getBodyKey(sbody)
	if not sbody or not sbody.path then return nil end
	return string.format("%d_%d_%d_%d_%d",
		sbody.path.sectorX, sbody.path.sectorY, sbody.path.sectorZ,
		sbody.path.systemIndex, sbody.path.bodyIndex or 0)
end

local function isSameBodyPath(p1, p2)
	if not p1 or not p2 then return false end
	return p1.sectorX == p2.sectorX
		and p1.sectorY == p2.sectorY
		and p1.sectorZ == p2.sectorZ
		and p1.systemIndex == p2.systemIndex
		and (p1.bodyIndex or 0) == (p2.bodyIndex or 0)
end

local function clearLuaSelection()
	selectedBookmarkId = nil
	selectedStarportIdx = nil
end

local function formatLatLon(lat, lon)
	local ns = (lat >= 0) and "N" or "S"
	local ew = (lon >= 0) and "E" or "W"
	return string.format("%.2f° %s  |  %.2f° %s", math.abs(lat), ns, math.abs(lon), ew)
end

local function formatElevation(elevM)
	if math.abs(elevM) >= 1000.0 then
		return string.format("%.2f km", elevM / 1000.0)
	end
	return string.format("%.0f m", elevM)
end

local function drawMarkerLabel(pos, text, col)
	if not text or #text == 0 then return end
	local tsize = ui.calcTextSize(text, pionillium.small)
	local padX = ui.rescaleUI(5)
	local padY = ui.rescaleUI(2)
	local boxPos = pos - Vector2(padX, tsize.y * 0.5 + padY)
	local boxEnd = boxPos + Vector2(tsize.x + padX * 2, tsize.y + padY * 2)
	ui.addRectFilled(boxPos, boxEnd, Color(8, 14, 24, 195), 3, ui.RoundCornersAll)
	ui.addStyledText(pos + Vector2(1, 1), ui.anchor.left, ui.anchor.center, text, colors.black, pionillium.small)
	ui.addStyledText(pos, ui.anchor.left, ui.anchor.center, text, col, pionillium.small)
end

local function drawCrosshairPin(pos, col, label)
	local r = ui.rescaleUI(10)
	ui.addCircle(pos, r, col, 24, 2.0)
	ui.addLine(pos - Vector2(r + 5, 0), pos - Vector2(r - 3, 0), col, 2.0)
	ui.addLine(pos + Vector2(r - 3, 0), pos + Vector2(r + 5, 0), col, 2.0)
	ui.addLine(pos - Vector2(0, r + 5), pos - Vector2(0, r - 3), col, 2.0)
	ui.addLine(pos + Vector2(0, r - 3), pos + Vector2(0, r + 5), col, 2.0)
	if label and #label > 0 then
		drawMarkerLabel(pos + Vector2(r + 8, 0), label, col)
	end
end

local function collectPlanetBookmarks(sbody)
	local list = {}
	if not sbody or not sbody.path then return list end
	for bmId, bm in pairs(PlayerState.GetBookmarks()) do
		if bm and bm.kind == "POSITION" and bm.path and bm.offset then
			if isSameBodyPath(bm.path, sbody.path) then
				local proj = Game.ProjectPlanetSurfaceOffset
					and Game.ProjectPlanetSurfaceOffset(bm.offset.x or 0, bm.offset.y or 0, bm.offset.z or 0)
					or nil
				table.insert(list, {
					id = bmId,
					bm = bm,
					proj = proj,
				})
			end
		end
	end
	table.sort(list, function(a, b)
		return (a.bm.label or "") < (b.bm.label or "")
	end)
	return list
end

local function displayOnGlobeMarkers(state, bookmarks)
	local sbody = state.sbody
	if not sbody then return end

	local navTarget = Game.player and Game.player:GetNavTarget()
	local starportIconSize = Vector2(ui.rescaleUI(18), ui.rescaleUI(18))

	-- 1. Surface Starports
	for idx, sp in ipairs(state.starports or {}) do
		if sp.visible then
			local pos = Vector2(sp.screenX, sp.screenY)
			local isNav = (navTarget and sp.sbody and sp.sbody.physicsBody == navTarget) or CrossSystemNav.IsPendingTarget(sp.sbody)
			local isSel = (selectedStarportIdx == idx)
			local col = isNav and Color(120, 255, 160, 255) or Color(255, 210, 95, 240)
			if isSel then
				ui.addCircle(pos, ui.rescaleUI(13), Color(255, 235, 130, 255), 20, 2.0)
			end
			ui.addIcon(pos, icons.starport, col, starportIconSize, ui.anchor.center, ui.anchor.center)
			drawMarkerLabel(pos + Vector2(ui.rescaleUI(12), 0), sp.name or "", col)
		end
	end

	-- 2. Saved Position Bookmarks on this planet
	for _, entry in ipairs(bookmarks) do
		if entry.proj and entry.proj.visible then
			local isActive = CrossSystemNav.IsActivePositionBookmark(entry.id)
			local isSel = (selectedBookmarkId == entry.id)
			local col = isActive and Color(90, 255, 190, 255) or Color(100, 215, 255, 230)
			local p2 = Vector2(entry.proj.x, entry.proj.y)
			if isSel then
				ui.addCircle(p2, ui.rescaleUI(12), Color(130, 235, 255, 255), 20, 2.0)
			end
			ui.addIcon(p2, icons.bookmark, col, starportIconSize * 0.9, ui.anchor.center, ui.anchor.center)
			drawMarkerLabel(p2 + Vector2(ui.rescaleUI(11), 0), entry.bm.label or "Waypoint", col)
		end
	end

	-- 3. Active CrossSystemNav surface waypoint (if not already a saved bookmark)
	local activeWp = CrossSystemNav.GetActivePositionBookmark and CrossSystemNav.GetActivePositionBookmark()
	if activeWp and activeWp.path and activeWp.offset and sbody.path and Game.ProjectPlanetSurfaceOffset then
		if isSameBodyPath(activeWp.path, sbody.path) then
			local proj = Game.ProjectPlanetSurfaceOffset(activeWp.offset.x or 0, activeWp.offset.y or 0, activeWp.offset.z or 0)
			if proj and proj.visible then
				drawCrosshairPin(Vector2(proj.x, proj.y), Color(85, 255, 185, 255), activeWp.label or "NAV WAYPOINT")
			end
		end
	end

	-- 4. Selected Click Pin
	if state.pin and state.pin.valid and state.pin.screenX > -500 then
		drawCrosshairPin(Vector2(state.pin.screenX, state.pin.screenY), Color(255, 190, 65, 255),
			formatLatLon(state.pin.lat, state.pin.lon))
	end

	-- 5. Player ship overhead marker
	if state.shipPos and state.shipPos.visible then
		local p2 = Vector2(state.shipPos.screenX, state.shipPos.screenY)
		local shipCol = Color(130, 255, 145, 255)
		ui.addIcon(p2, icons.ship, shipCol, starportIconSize, ui.anchor.center, ui.anchor.center)
		drawMarkerLabel(p2 + Vector2(ui.rescaleUI(12), 0), "SHIP", shipCol)
	end
end

local function handleGlobeLeftClick(state, bookmarks)
	if not ui.isWindowHovered() or not ui.isMouseClicked(0) then
		return
	end
	local mp = ui.getMousePos()
	local hitRadiusSq = ui.rescaleUI(20) * ui.rescaleUI(20)

	-- 1. Check visible bookmarks first
	for _, entry in ipairs(bookmarks) do
		if entry.proj and entry.proj.visible then
			local dx = mp.x - entry.proj.x
			local dy = mp.y - entry.proj.y
			if (dx * dx + dy * dy) <= hitRadiusSq then
				selectedBookmarkId = entry.id
				selectedStarportIdx = nil
				if Game.ClearPlanetSurfacePin then Game.ClearPlanetSurfacePin() end
				if entry.bm.lat and entry.bm.lon and Game.FocusPlanetSurfaceCoords then
					Game.FocusPlanetSurfaceCoords(entry.bm.lat, entry.bm.lon)
				end
				ui.playSfx("OK")
				return
			end
		end
	end

	-- 2. Check visible starports
	for idx, sp in ipairs(state.starports or {}) do
		if sp.visible then
			local dx = mp.x - sp.screenX
			local dy = mp.y - sp.screenY
			if (dx * dx + dy * dy) <= hitRadiusSq then
				selectedStarportIdx = idx
				selectedBookmarkId = nil
				if Game.ClearPlanetSurfacePin then Game.ClearPlanetSurfacePin() end
				if Game.FocusPlanetSurfaceCoords then
					Game.FocusPlanetSurfaceCoords(sp.lat, sp.lon)
				end
				ui.playSfx("OK")
				return
			end
		end
	end

	-- 3. Drop coordinate pin on rocky unlocked surface
	if state.unlocked and not state.isGasGiant and Game.SelectPlanetSurfaceAtCursor then
		if Game.SelectPlanetSurfaceAtCursor() then
			clearLuaSelection()
			ui.playSfx("OK")
		end
	end
end

local function displayPlanetSurfaceUI()
	if ui.escapeKeyReleased() then
		Game.ClosePlanetSurfaceView()
		return
	end

	if not ui.shouldDrawUI() then return end

	local state = Game.GetPlanetSurfaceViewState and Game.GetPlanetSurfaceViewState()
	if not state or not state.sbody then
		Game.ClosePlanetSurfaceView()
		return
	end

	local sbody = state.sbody
	local system = state.system
	local bodyKey = getBodyKey(sbody)
	if bodyKey ~= lastBodyKey then
		lastBodyKey = bodyKey
		clearLuaSelection()
	end

	local bookmarks = collectPlanetBookmarks(sbody)
	local selectedBmEntry = nil
	if selectedBookmarkId then
		for _, entry in ipairs(bookmarks) do
			if entry.id == selectedBookmarkId then
				selectedBmEntry = entry
				break
			end
		end
		if not selectedBmEntry then
			selectedBookmarkId = nil
		end
	end
	if selectedStarportIdx and not (state.starports and state.starports[selectedStarportIdx]) then
		selectedStarportIdx = nil
	end

	local pad = styles.WindowPadding
	local winW = ui.screenWidth
	local winH = ui.screenHeight

	-- Background globe overlay markers & LMB click selection
	if state.unlocked then
		displayOnGlobeMarkers(state, bookmarks)
		handleGlobeLeftClick(state, bookmarks)
	end

	-- Top-Left Header Bar (avoids overlapping top-center Fx view bar)
	ui.setNextWindowPos(Vector2(pad.x, pad.y), "Always")
	ui.withStyleColors({ WindowBg = Color(10, 16, 26, 220), Border = Color(55, 130, 185, 140) }, function()
		ui.window("PlanetSurfaceHeaderLeft", { "NoTitleBar", "NoResize", "NoMove", "NoScrollbar", "AlwaysAutoResize" }, function()
			if ui.button("<- BACK (ESC)##psv_back", Vector2(0, 0), ui.theme.buttonColors.dark) then
				Game.ClosePlanetSurfaceView()
				ui.playSfx("OK")
			end

			ui.sameLine()
			ui.spacing()
			ui.sameLine()
			ui.withFont(pionillium.heading, function()
				ui.text(string.format("%s | %s", sbody.name or "Planet", (system and system.name) or ""))
			end)

			ui.sameLine()
			local badgeText = state.isKnownAtStart and "KNOWN WORLD"
				or (state.unlocked and (state.isGasGiant and "ORBITAL MAPPED" or "SURFACE MAPPED") or "SURFACE SCAN REQUIRED")
			local badgeCol = state.unlocked and Color(80, 225, 160, 255) or Color(255, 175, 70, 255)
			ui.textColored(badgeCol, " [" .. badgeText .. "]")
		end)
	end)

	-- Top-Right Controls Bar (avoids overlapping top-center Fx view bar)
	ui.setNextWindowPos(Vector2(winW - pad.x, pad.y), "Always", Vector2(1.0, 0.0))
	ui.withStyleColors({ WindowBg = Color(10, 16, 26, 220), Border = Color(55, 130, 185, 140) }, function()
		ui.window("PlanetSurfaceHeaderRight", { "NoTitleBar", "NoResize", "NoMove", "NoScrollbar", "AlwaysAutoResize" }, function()
			if ui.button("-##psv_zoom_out", Vector2(ui.rescaleUI(26), 0), ui.theme.buttonColors.default) then
				if Game.ZoomPlanetSurface then Game.ZoomPlanetSurface(-1.5) end
				ui.playSfx("OK")
			end
			ui.sameLine()
			if ui.button("+##psv_zoom_in", Vector2(ui.rescaleUI(26), 0), ui.theme.buttonColors.default) then
				if Game.ZoomPlanetSurface then Game.ZoomPlanetSurface(1.5) end
				ui.playSfx("OK")
			end

			ui.sameLine()
			local isSurvey = (state.lightMode == "SURVEY")
			local lightLbl = isSurvey and "LIGHT: SURVEY##psv_light" or "LIGHT: LIVE SUN##psv_light"
			if ui.button(lightLbl, Vector2(0, 0), isSurvey and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
				Game.SetPlanetSurfaceLightMode(isSurvey and "LIVE_SUN" or "SURVEY")
				ui.playSfx("OK")
			end

			if state.unlocked then
				ui.sameLine()
				local vMode = state.viewMode or (state.spectralMode and "SPECTRAL" or "OPTICAL")
				if not isSurvey and vMode == "SPECTRAL" then
					vMode = "OPTICAL"
				end
				local modeLbl = (vMode == "SPECTRAL") and "VIEW: SPECTRAL##psv_spec"
					or ((vMode == "ENHANCED") and "VIEW: ENHANCED##psv_spec" or "VIEW: OPTICAL##psv_spec")
				if ui.button(modeLbl, Vector2(0, 0), (vMode ~= "OPTICAL") and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
					local nextMode
					if isSurvey then
						nextMode = (vMode == "OPTICAL") and "SPECTRAL" or ((vMode == "SPECTRAL") and "ENHANCED" or "OPTICAL")
					else
						nextMode = (vMode == "OPTICAL") and "ENHANCED" or "OPTICAL"
					end
					if Game.SetPlanetSurfaceViewMode then
						Game.SetPlanetSurfaceViewMode(nextMode)
					end
					ui.playSfx("OK")
				end
			end

			if state.unlocked and state.hasAtmosphere then
				ui.sameLine()
				local atmoOn = (state.showAtmosphere ~= false)
				if ui.button(atmoOn and "ATMO: ON##psv_atmo" or "ATMO: OFF##psv_atmo", Vector2(0, 0), atmoOn and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
					if Game.SetPlanetSurfaceShowAtmosphere then
						Game.SetPlanetSurfaceShowAtmosphere(not atmoOn)
					end
					ui.playSfx("OK")
				end
			end

			ui.sameLine()
			local gridOn = state.showGraticule == true
			if ui.button(gridOn and "GRID: ON##psv_grid" or "GRID: OFF##psv_grid", Vector2(0, 0), gridOn and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
				Game.SetPlanetSurfaceShowGraticule(not gridOn)
				ui.playSfx("OK")
			end

			ui.sameLine()
			if ui.button("RESET##psv_reset", Vector2(0, 0), ui.theme.buttonColors.default) then
				Game.ResetPlanetSurfaceCamera()
				ui.playSfx("OK")
			end
		end)
	end)

	-- Fixed-Size Left Cartography & Surface Telemetry Sidebar (Planet Info + Cursor Readout ONLY)
	local leftW = ui.rescaleUI(320)
	local leftH = (state.unlocked and not state.isGasGiant) and ui.rescaleUI(355) or ui.rescaleUI(220)
	ui.setNextWindowPos(Vector2(pad.x, pad.y + ui.rescaleUI(54)), "Always")
	ui.setNextWindowSize(Vector2(leftW, leftH), "Always")
	ui.withStyleColors({ WindowBg = Color(10, 16, 26, 215), Border = Color(55, 130, 185, 130) }, function()
		ui.window("PlanetSurfaceTelemetry", { "NoTitleBar", "NoResize", "NoMove", "NoScrollbar" }, function()
			ui.withFont(pionillium.medlarge, function()
				ui.text("Planetary Survey")
			end)
			ui.separator()

			if state.unlocked or state.hasOrbitalScan then
				ui.textWrapped(sbody.astroDescription or "")
				ui.spacing()
				ui.columns(2, "psv_body_stats", false)
				ui.textColored(colors.fontDim, "Radius")
				ui.nextColumn()
				ui.text(ui.Format.Distance(sbody.radius))
				ui.nextColumn()

				ui.textColored(colors.fontDim, "Surface Gravity")
				ui.nextColumn()
				local twrStr = ""
				if Game.player and Gravity and Gravity.GetSurfaceGravity then
					local g = Gravity.GetSurfaceGravity(sbody)
					if g and g > 0 then
						twrStr = string.format(" (TWR %.2f)", Game.player:GetAcceleration("up") / g)
					end
				end
				ui.text(ui.Format.Gravity(sbody.gravity / 9.80665) .. twrStr)
				ui.nextColumn()

				ui.textColored(colors.fontDim, "Pressure")
				ui.nextColumn()
				ui.text(ui.Format.Pressure(sbody.surfacePressure))
				ui.nextColumn()

				ui.textColored(colors.fontDim, "Avg Temp")
				ui.nextColumn()
				ui.text(ui.Format.Temperature(sbody.averageTemp))
				ui.nextColumn()

				ui.textColored(colors.fontDim, "Rotation")
				ui.nextColumn()
				if state.isTidallyLocked then
					ui.text("Tidally Locked")
				else
					ui.text(ui.Format.Duration(sbody.rotationPeriod * 86400, 2))
				end
				ui.nextColumn()
				ui.columns(1)
			else
				ui.textColored(colors.fontDim, "Orbital telemetry locked. Perform an Orbital Scan for atmospheric and physical data.")
			end

			if state.unlocked and not state.isGasGiant then
				ui.spacing()
				ui.separator()
				ui.withFont(pionillium.medlarge, function()
					ui.text("Cursor Surface Readout")
				end)
				local h = (state.hover and state.hover.valid) and state.hover or nil
				ui.columns(2, "psv_hover", false)
				ui.textColored(colors.fontDim, "Coordinates")
				ui.nextColumn()
				ui.text(h and formatLatLon(h.lat, h.lon) or "—")
				ui.nextColumn()

				ui.textColored(colors.fontDim, "Elevation")
				ui.nextColumn()
				ui.text(h and formatElevation(h.elevationM) or "—")
				ui.nextColumn()

				ui.textColored(colors.fontDim, "Terrain Slope")
				ui.nextColumn()
				ui.text(h and string.format("%.1f°", h.slopeDeg) or "—")
				ui.nextColumn()

				ui.textColored(colors.fontDim, "Biome")
				ui.nextColumn()
				ui.text(h and (h.biome or "Unknown") or "—")
				ui.nextColumn()

				ui.textColored(colors.fontDim, "Local Temp")
				ui.nextColumn()
				ui.text(h and (ui.Format.Temperature(h.tempK) .. (h.isDaylight and " (Day)" or " (Night)")) or "—")
				ui.nextColumn()
				ui.columns(1)
			end

			ui.spacing()
			ui.separator()
			ui.withFont(pionillium.small, function()
				ui.textColored(colors.fontDim, "RMB Drag: Rotate | Wheel: Zoom | LMB: Pin / Select")
			end)
		end)
	end)

	-- Fixed-Size Right-Hand Navigation, Starports & Bookmarks Panel
	if state.unlocked or #(state.starports or {}) > 0 or #bookmarks > 0 then
		local rightW = ui.rescaleUI(320)
		local rightH = math.min(ui.rescaleUI(580), winH - ui.rescaleUI(145))
		ui.setNextWindowPos(Vector2(winW - pad.x, pad.y + ui.rescaleUI(54)), "Always", Vector2(1.0, 0.0))
		ui.setNextWindowSize(Vector2(rightW, rightH), "Always")
		ui.withStyleColors({ WindowBg = Color(10, 16, 26, 215), Border = Color(55, 130, 185, 130) }, function()
			ui.window("PlanetSurfaceNavPanel", { "NoTitleBar", "NoResize", "NoMove", "NoScrollbar" }, function()
				ui.withFont(pionillium.medlarge, function()
					ui.text("Surface Navigation")
				end)
				ui.separator()

				-- Fixed-height Selection & Action Block (buttons never jump)
				ui.child("psv_selection", Vector2(0, ui.rescaleUI(155)), {}, function()
					if selectedBmEntry then
						local bm = selectedBmEntry.bm
						ui.withFont(pionillium.medlarge, function()
							ui.textColored(Color(100, 215, 255, 255), bm.label or "Saved Bookmark")
						end)
						if bm.lat and bm.lon then
							ui.text(formatLatLon(bm.lat, bm.lon))
						end
						ui.textColored(colors.fontDim, bm.note or "Saved position bookmark")
						ui.spacing()

						if ui.button("SET AS NAV TARGET##psv_bm_nav", Vector2(-1, 0), ui.theme.buttonColors.selected) then
							CrossSystemNav.SetActivePositionBookmark(selectedBmEntry.id, bm)
							ui.playSfx("OK")
						end
						if ui.button("FOCUS CAMERA##psv_bm_focus", Vector2(-1, 0), ui.theme.buttonColors.default) then
							if bm.lat and bm.lon and Game.FocusPlanetSurfaceCoords then
								Game.FocusPlanetSurfaceCoords(bm.lat, bm.lon)
							end
							ui.playSfx("OK")
						end
						if ui.button("DELETE BOOKMARK##psv_bm_del", Vector2(-1, 0), ui.theme.buttonColors.danger) then
							if CrossSystemNav.IsActivePositionBookmark(selectedBmEntry.id) and CrossSystemNav.ClearActivePositionBookmark then
								CrossSystemNav.ClearActivePositionBookmark()
							end
							PlayerState.RemoveBookmark(selectedBmEntry.id, true)
							selectedBookmarkId = nil
							ui.playSfx("OK")
						end
					elseif selectedStarportIdx and state.starports[selectedStarportIdx] then
						local sp = state.starports[selectedStarportIdx]
						ui.withFont(pionillium.medlarge, function()
							ui.textColored(Color(255, 210, 95, 255), sp.name or "Starport")
						end)
						ui.text(formatLatLon(sp.lat, sp.lon))
						ui.textColored(colors.fontDim, "Surface Starport")
						ui.spacing()

						if ui.button("SET AS NAV TARGET##psv_sp_nav", Vector2(-1, 0), ui.theme.buttonColors.selected) then
							if sp.sbody and sp.sbody.physicsBody and Game.player then
								Game.player:SetNavTarget(sp.sbody.physicsBody)
								CrossSystemNav.ClearPendingTarget()
							elseif sp.sbody and sp.sbody.path then
								CrossSystemNav.SetPendingTarget(sp.sbody)
							end
							ui.playSfx("OK")
						end
						if ui.button("FOCUS CAMERA##psv_sp_focus", Vector2(-1, 0), ui.theme.buttonColors.default) then
							Game.FocusPlanetSurfaceCoords(sp.lat, sp.lon)
							ui.playSfx("OK")
						end
						if ui.button("CLEAR SELECTION##psv_sp_clr", Vector2(-1, 0), ui.theme.buttonColors.dark) then
							selectedStarportIdx = nil
							ui.playSfx("OK")
						end
					elseif state.pin and state.pin.valid then
						local p = state.pin
						ui.withFont(pionillium.medlarge, function()
							ui.textColored(Color(255, 200, 80, 255), "Selected Surface Pin")
						end)
						ui.text(formatLatLon(p.lat, p.lon))
						ui.textColored(colors.fontDim, string.format("%s | Elev %s | Slope %.1f°",
							p.biome or "Surface", formatElevation(p.elevationM), p.slopeDeg or 0))
						ui.spacing()

						if ui.button("SET SURFACE NAV TARGET##psv_nav", Vector2(-1, 0), ui.theme.buttonColors.selected) then
							local wpId = "surface_pin_" .. (bodyKey or "body")
							local label = string.format("%s (%.1f%s, %.1f%s)",
								sbody.name or "Surface",
								math.abs(p.lat), (p.lat >= 0) and "N" or "S",
								math.abs(p.lon), (p.lon >= 0) and "E" or "W")
							CrossSystemNav.SetActivePositionBookmark(wpId, {
								kind = "POSITION",
								path = sbody.path,
								label = label,
								offset = p.offset,
								rotating = true,
								lat = p.lat,
								lon = p.lon,
								alt = p.elevationM,
								isSurface = true,
							})
							ui.playSfx("OK")
						end

						if ui.button("BOOKMARK COORDINATES##psv_bm", Vector2(-1, 0), ui.theme.buttonColors.dark) then
							local label = string.format("%s %.1f%s %.1f%s",
								sbody.name or "Site",
								math.abs(p.lat), (p.lat >= 0) and "N" or "S",
								math.abs(p.lon), (p.lon >= 0) and "E" or "W")
							local newId = PlayerState.AddBookmark(sbody.path, {
								kind = "POSITION",
								label = label,
								offset = p.offset,
								rotating = true,
								lat = p.lat,
								lon = p.lon,
								alt = p.elevationM,
								isSurface = true,
								note = string.format("%s (Elev %s)", p.biome or "Surface", formatElevation(p.elevationM)),
							})
							if newId then
								selectedBookmarkId = newId
								Game.ClearPlanetSurfacePin()
							end
							ui.playSfx("OK")
						end

						if ui.button("CLEAR PIN##psv_clear_pin", Vector2(-1, 0), ui.theme.buttonColors.default) then
							Game.ClearPlanetSurfacePin()
							ui.playSfx("OK")
						end
					else
						ui.withFont(pionillium.medlarge, function()
							ui.textColored(colors.fontDim, "Active Target / Pin")
						end)
						ui.spacing()
						ui.textWrapped(state.isGasGiant
							and "Gas giant surface inspection is orbital-only."
							or "Left-click the planet to drop a coordinate pin, or select a bookmark or starport below.")
					end
				end)

				-- Scrollable Planet Locations List (Starports & Bookmarks)
				ui.spacing()
				ui.separator()
				ui.child("psv_locations", Vector2(0, -1), {}, function()
					if #(state.starports or {}) > 0 then
						ui.withFont(pionillium.small, function()
							ui.textColored(Color(255, 210, 95, 255), "SURFACE STARPORTS")
						end)
						for idx, sp in ipairs(state.starports) do
							local isSel = (selectedStarportIdx == idx)
							if ui.button((sp.name or "Starport") .. "##psv_sp_" .. idx, Vector2(rightW * 0.66, 0),
								isSel and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
								selectedStarportIdx = idx
								selectedBookmarkId = nil
								Game.ClearPlanetSurfacePin()
								Game.FocusPlanetSurfaceCoords(sp.lat, sp.lon)
								ui.playSfx("OK")
							end
							ui.sameLine()
							if ui.button("TGT##psv_sp_tgt_" .. idx, Vector2(-1, 0), ui.theme.buttonColors.dark) then
								if sp.sbody and sp.sbody.physicsBody and Game.player then
									Game.player:SetNavTarget(sp.sbody.physicsBody)
									CrossSystemNav.ClearPendingTarget()
								elseif sp.sbody and sp.sbody.path then
									CrossSystemNav.SetPendingTarget(sp.sbody)
								end
								ui.playSfx("OK")
							end
						end
						ui.spacing()
					end

					if #bookmarks > 0 then
						ui.withFont(pionillium.small, function()
							ui.textColored(Color(100, 215, 255, 255), "SURFACE BOOKMARKS")
						end)
						for idx, entry in ipairs(bookmarks) do
							local bm = entry.bm
							local isSel = (selectedBookmarkId == entry.id)
							if ui.button((bm.label or "Waypoint") .. "##psv_bm_row_" .. idx, Vector2(rightW * 0.56, 0),
								isSel and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
								selectedBookmarkId = entry.id
								selectedStarportIdx = nil
								Game.ClearPlanetSurfacePin()
								if bm.lat and bm.lon then
									Game.FocusPlanetSurfaceCoords(bm.lat, bm.lon)
								end
								ui.playSfx("OK")
							end
							ui.sameLine()
							if ui.button("TGT##psv_bm_tgt_" .. idx, Vector2(rightW * 0.16, 0), ui.theme.buttonColors.dark) then
								CrossSystemNav.SetActivePositionBookmark(entry.id, bm)
								ui.playSfx("OK")
							end
							ui.sameLine()
							if ui.button("X##psv_bm_rm_" .. idx, Vector2(-1, 0), ui.theme.buttonColors.danger) then
								if CrossSystemNav.IsActivePositionBookmark(entry.id) and CrossSystemNav.ClearActivePositionBookmark then
									CrossSystemNav.ClearActivePositionBookmark()
								end
								PlayerState.RemoveBookmark(entry.id, true)
								if selectedBookmarkId == entry.id then
									selectedBookmarkId = nil
								end
								ui.playSfx("OK")
							end
						end
					end

					if #(state.starports or {}) == 0 and #bookmarks == 0 then
						ui.textColored(colors.fontDim, "No surface starports or saved bookmarks on this body.")
					end
				end)
			end)
		end)
	end

	-- Center Locked Overlay when Surface Scan is required
	if not state.unlocked then
		local boxW = ui.rescaleUI(480)
		ui.setNextWindowPos(Vector2((winW - boxW) * 0.5, winH * 0.72), "Always")
		ui.setNextWindowSize(Vector2(boxW, 0), "Always")
		ui.withStyleColors({ WindowBg = Color(12, 20, 34, 230), Border = Color(255, 175, 70, 180) }, function()
			ui.window("PlanetSurfaceLocked", { "NoTitleBar", "NoResize", "NoMove", "AlwaysAutoResize" }, function()
				ui.withFont(pionillium.heading, function()
					ui.textColored(Color(255, 190, 80, 255), state.isGasGiant and "ORBITAL SCAN REQUIRED" or "SURFACE SCAN REQUIRED")
				end)
				ui.spacing()
				ui.textWrapped(state.isGasGiant
					and "Perform an Orbital Scan of this gas giant to resolve atmospheric band structure and cloud telemetry."
					or "Perform a Surface Scan from low orbit to resolve planetary topography, biomes, and surface navigation coordinates.")
			end)
		end)
	end
end

ui.registerHandler("PlanetSurfaceView", displayPlanetSurfaceUI)

return {}
