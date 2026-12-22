-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt
--
-- Plan Z M3: 3-zone multi-touch flight controls for phones/tablets & touch handhelds.
-- Automatically steps aside when Input.GetLastInputDevice() == "Gamepad" in "auto" mode
-- so hardware handheld controls (Plan P + chord-overlay.lua) stay 100% uncluttered.

local Engine = require 'Engine'
local Game = require 'Game'
local Input = require 'Input'
local ui = require 'pigui'
local gameView = require 'pigui.views.game'

local Vector2 = _G.Vector2
local Color = _G.Color
local pionillium = ui.fonts.pionillium

local MODE_AUTO = "auto"
local MODE_ON   = "on"
local MODE_OFF  = "off"

local state = {
	mode = MODE_AUTO,
	strafeForced = false,
	throttleVal = 0.0,       -- sublight [-1..1]
	throttleFinger = nil,
	stickFinger = nil,
	stickAnchor = nil,
	rollFinger = nil,
	rollStartX = 0.0,
	fireFinger = nil,
	boostFinger = nil,
	sysFinger = nil,
	sysCenter = nil,
	sysHoverIdx = nil,
	prevFingerIds = {},
	prevTouches = {},
}

local function clamp(v, lo, hi)
	if v < lo then return lo end
	if v > hi then return hi end
	return v
end

local function inRect(x, y, x0, y0, x1, y1)
	return x >= x0 and x <= x1 and y >= y0 and y <= y1
end

local function applyCurve(v, deadzone, power)
	local a = math.abs(v)
	if a <= deadzone then return 0.0 end
	local norm = clamp((a - deadzone) / (1.0 - deadzone), 0.0, 1.0)
	local curved = norm ^ power
	return (v < 0) and -curved or curved
end

local function drawPill(pos, size, label, bgCol, borderCol, textCol, font)
	local p1 = pos + size
	ui.addRectFilled(pos, p1, bgCol, 8, ui.RoundCornersAll)
	ui.addRect(pos, p1, borderCol, 8, ui.RoundCornersAll, 1.5)
	ui.addStyledText(pos + size * 0.5, ui.anchor.center, ui.anchor.center, label, textCol, font or pionillium.small)
end

local function isAnyOverlayOpen()
	if ui.optionsWindow and ui.optionsWindow.isOpen then return true end
	if ui.isAnyModalOpen and ui.isAnyModalOpen() then return true end
	if ui.isRadialMenuOpen and ui.isRadialMenuOpen() then return true end
	if gameView.leftSidebar and gameView.leftSidebar:HasOpenModule() then return true end
	if gameView.rightSidebar and gameView.rightSidebar:HasOpenModule() then return true end
	return false
end

local function clearInput(player)
	state.throttleFinger = nil
	state.stickFinger = nil
	state.stickAnchor = nil
	state.rollFinger = nil
	state.fireFinger = nil
	state.boostFinger = nil
	state.sysFinger = nil
	state.sysCenter = nil
	state.sysHoverIdx = nil
	if player and player.ClearTouchFlightInput then
		player:ClearTouchFlightInput()
	end
end

local SYS_SECTORS = {
	{ label = "GEAR", fn = function(p) if p.ToggleWheel then p:ToggleWheel() elseif p.SetWheelDown then p:SetWheelDown(p:GetWheelState() < 0.5) end end },
	{ label = "HPTS", fn = function(p) if p.ToggleHardpoints then p:ToggleHardpoints() end end },
	{ label = "LGHT", fn = function(p) if p.ToggleShipLights then p:ToggleShipLights() end end },
	{ label = "XPDR", fn = function(p) if p.ToggleTransponder then p:ToggleTransponder() end end },
	{ label = "CHAF", fn = function(p) if p.DeployChaff then p:DeployChaff() end end },
	{ label = "SINK", fn = function(p) if p.DeployHeatSink then p:DeployHeatSink() end end },
	{ label = "GRP",  fn = function(p) if p.CycleFireGroup then p:CycleFireGroup(1) end end },
	{ label = "GYRO", fn = function(p) if p.SetGyroAimEnabled and p.IsGyroAimEnabled then p:SetGyroAimEnabled(not p:IsGyroAimEnabled()) end end },
}

local function triggerAutoAction(player, inSupercruise)
	local navTarget = player:GetNavTarget()
	local scAssist = player.IsSupercruiseAssistActive and player:IsSupercruiseAssistActive() or false
	local aiActive = player.GetAICmdName and (player:GetAICmdName() ~= nil and player:GetAICmdName() ~= "") or false

	if scAssist or aiActive then
		if scAssist and player.ToggleSupercruiseAssist then
			player:ToggleSupercruiseAssist()
		end
		if aiActive and player.AIClearInstructions then
			player:AIClearInstructions()
		end
		ui.playSfx("Cancel")
		return
	end

	if inSupercruise then
		if navTarget and player.ToggleSupercruiseAssist then
			player:ToggleSupercruiseAssist()
			ui.playSfx("OK")
		end
	elseif navTarget then
		if navTarget:IsSpaceStation() and player.AIDockWith then
			player:AIDockWith(navTarget)
			ui.playSfx("OK")
		elseif player.AIFlyTo then
			player:AIFlyTo(navTarget)
			ui.playSfx("OK")
		end
	end
end

local function cycleMode()
	if state.mode == MODE_AUTO then
		state.mode = MODE_ON
	elseif state.mode == MODE_ON then
		state.mode = MODE_OFF
	else
		state.mode = MODE_AUTO
	end
	ui.playSfx("OK")
end

local function shouldShowFlightZones()
	if state.mode == MODE_ON then return true end
	if state.mode == MODE_OFF then return false end
	-- MODE_AUTO: hide when a hardware gamepad is the active input device
	local dev = Input.GetLastInputDevice and Input.GetLastInputDevice() or "MouseKeyboard"
	return dev ~= "Gamepad"
end

local function drawTouchControls()
	if not ui.isMobile then return end
	local player = Game.player
	if not player or Game.CurrentView() ~= "WorldView" then
		clearInput(player)
		return
	end

	local flightState = player:GetFlightState()
	local inFlight = (flightState == "FLYING" or flightState == "SUPERCRUISE" or flightState == "LANDED")
	if not inFlight or isAnyOverlayOpen() then
		clearInput(player)
		return
	end

	local screenW = ui.screenWidth
	local screenH = ui.screenHeight
	local touches = (ui.getActiveTouches and ui.getActiveTouches()) or {}

	-- Build fast lookup of current touches & detect just-pressed / just-released fingers
	local curById = {}
	local justDown = {}
	for _, t in ipairs(touches) do
		curById[t.id] = t
		if not state.prevFingerIds[t.id] then
			table.insert(justDown, t)
		end
	end
	local justUp = {}
	for id, oldT in pairs(state.prevTouches) do
		if not curById[id] then
			table.insert(justUp, oldT)
		end
	end

	-- Compact mode toggle pill (top-right below toolbar, clear of top-left comms/status line)
	local modePos = Vector2(screenW - 90, 68)
	local modeSize = Vector2(78, 30)
	local showZones = shouldShowFlightZones()
	local modeLabel = (state.mode == MODE_AUTO and (showZones and "TCH:A" or "PAD:A"))
		or (state.mode == MODE_ON and "TCH:ON")
		or "TCH:OFF"
	local modeBg = showZones and Color(22, 48, 76, 175) or Color(22, 28, 38, 150)
	local modeBorder = showZones and Color(90, 175, 255, 210) or Color(120, 130, 150, 160)
	drawPill(modePos, modeSize, modeLabel, modeBg, modeBorder, Color(235, 245, 255, 240))

	local handledIds = {}
	for _, t in ipairs(justDown) do
		if inRect(t.startX, t.startY, modePos.x, modePos.y, modePos.x + modeSize.x, modePos.y + modeSize.y) then
			cycleMode()
			handledIds[t.id] = true
		end
	end

	if not showZones then
		clearInput(player)
		state.prevFingerIds = {}
		state.prevTouches = {}
		for id, t in pairs(curById) do
			state.prevFingerIds[id] = true
			state.prevTouches[id] = t
		end
		return
	end

	local inSupercruise = (flightState == "SUPERCRUISE")
	local gearDown = (player.GetWheelState and player:GetWheelState() >= 0.05) or false
	local showStrafe = (not inSupercruise) and (gearDown or flightState == "LANDED" or state.strafeForced)

	-- Layout rectangles (keep clear of top toolbar y<100 and bottom bars y>screenH-130)
	local railX0, railX1 = 12, 56
	local railY0, railY1 = 118, screenH - 138
	local railH = math.max(120, railY1 - railY0)

	local strfPillPos = Vector2(screenW - 174, 68)
	local strfPillSize = Vector2(78, 30)
	if not inSupercruise then
		drawPill(
			strfPillPos, strfPillSize,
			"STRF",
			showStrafe and Color(32, 82, 108, 195) or Color(22, 28, 38, 150),
			showStrafe and Color(110, 220, 255, 220) or Color(110, 125, 145, 140),
			Color(235, 245, 255, 240)
		)
	end

	-- Right-thumb button rectangles
	local colR1X = screenW - 90
	local colR2X = screenW - 174
	local fsdRect  = { x0 = colR1X, y0 = 122, w = 78, h = 54 }
	local autoRect = { x0 = colR2X, y0 = 122, w = 78, h = 42 }
	local sysRect  = { x0 = colR1X, y0 = 190, w = 78, h = 48 }
	local fireRect = { x0 = colR1X, y0 = screenH - 200, w = 78, h = 56 }
	local bstRect  = { x0 = colR2X, y0 = screenH - 190, w = 78, h = 46 }
	local mslRect  = { x0 = colR2X, y0 = screenH - 246, w = 64, h = 40 }

	-- Strafe pad buttons (when gear down / landed / toggled)
	local sBtn = 42
	local sGap = 6
	local sBaseX = 76
	local sBaseY = screenH - 242
	local strfUp = { x0 = sBaseX + sBtn + sGap, y0 = sBaseY, w = sBtn, h = sBtn }
	local strfDn = { x0 = sBaseX + sBtn + sGap, y0 = sBaseY + sBtn + sGap, w = sBtn, h = sBtn }
	local strfLt = { x0 = sBaseX, y0 = sBaseY + sBtn + sGap, w = sBtn, h = sBtn }
	local strfRt = { x0 = sBaseX + (sBtn + sGap) * 2, y0 = sBaseY + sBtn + sGap, w = sBtn, h = sBtn }

	-- Assign newly pressed fingers
	for _, t in ipairs(justDown) do
		if not handledIds[t.id] then
			if (not inSupercruise) and inRect(t.startX, t.startY, strfPillPos.x, strfPillPos.y, strfPillPos.x + strfPillSize.x, strfPillPos.y + strfPillSize.y) then
				state.strafeForced = not state.strafeForced
				ui.playSfx("OK")
				handledIds[t.id] = true
			elseif inRect(t.startX, t.startY, fsdRect.x0, fsdRect.y0, fsdRect.x0 + fsdRect.w, fsdRect.y0 + fsdRect.h) then
				if player.TriggerFrameShiftDrive then
					player:TriggerFrameShiftDrive()
					ui.playSfx("OK")
				end
				handledIds[t.id] = true
			elseif inRect(t.startX, t.startY, autoRect.x0, autoRect.y0, autoRect.x0 + autoRect.w, autoRect.y0 + autoRect.h) then
				triggerAutoAction(player, inSupercruise)
				handledIds[t.id] = true
			elseif inRect(t.startX, t.startY, sysRect.x0, sysRect.y0, sysRect.x0 + sysRect.w, sysRect.y0 + sysRect.h) then
				state.sysFinger = t.id
				state.sysCenter = Vector2(sysRect.x0 - 20, sysRect.y0 + sysRect.h + 44)
				state.sysHoverIdx = nil
				handledIds[t.id] = true
			elseif (not inSupercruise) and inRect(t.startX, t.startY, mslRect.x0, mslRect.y0, mslRect.x0 + mslRect.w, mslRect.y0 + mslRect.h) then
				if player.FireMissile then
					player:FireMissile()
				end
				handledIds[t.id] = true
			elseif (not inSupercruise) and inRect(t.startX, t.startY, fireRect.x0, fireRect.y0, fireRect.x0 + fireRect.w, fireRect.y0 + fireRect.h) then
				state.fireFinger = t.id
				handledIds[t.id] = true
			elseif (not inSupercruise) and inRect(t.startX, t.startY, bstRect.x0, bstRect.y0, bstRect.x0 + bstRect.w, bstRect.y0 + bstRect.h) then
				state.boostFinger = t.id
				handledIds[t.id] = true
			elseif inRect(t.startX, t.startY, railX0 - 8, railY0 - 8, railX1 + 12, railY1 + 8) then
				state.throttleFinger = t.id
				handledIds[t.id] = true
			elseif showStrafe and inRect(t.startX, t.startY, strfLt.x0, strfUp.y0, strfRt.x0 + strfRt.w, strfDn.y0 + strfDn.h) then
				-- Handled per-frame by active touch inside each strafe pad
				handledIds[t.id] = true
			elseif (not state.stickFinger) and inRect(t.startX, t.startY, 68, 108, screenW * 0.44, screenH - 120) then
				state.stickFinger = t.id
				state.stickAnchor = Vector2(t.startX, t.startY)
				handledIds[t.id] = true
			elseif (not state.rollFinger) and inRect(t.startX, t.startY, screenW * 0.44, 108, screenW - 190, screenH - 138) then
				state.rollFinger = t.id
				state.rollStartX = t.startX
				handledIds[t.id] = true
			end
		end
	end

	-- Clear released fingers (and fire SYS radial selection on lift)
	for _, oldT in ipairs(justUp) do
		if state.throttleFinger == oldT.id then state.throttleFinger = nil end
		if state.stickFinger == oldT.id then state.stickFinger = nil; state.stickAnchor = nil end
		if state.rollFinger == oldT.id then state.rollFinger = nil end
		if state.fireFinger == oldT.id then state.fireFinger = nil end
		if state.boostFinger == oldT.id then state.boostFinger = nil end
		if state.sysFinger == oldT.id then
			if state.sysHoverIdx and SYS_SECTORS[state.sysHoverIdx] then
				local ok = pcall(SYS_SECTORS[state.sysHoverIdx].fn, player)
				if ok then ui.playSfx("OK") end
			end
			state.sysFinger = nil
			state.sysCenter = nil
			state.sysHoverIdx = nil
		end
	end

	-- ── Zone 1A: Vertical Throttle Rail ─────────────────────────────────────
	local thrFwd = 0.0
	local scThr = (player.GetSupercruiseThrottle and player:GetSupercruiseThrottle()) or 0.0
	if state.throttleFinger and curById[state.throttleFinger] then
		local t = curById[state.throttleFinger]
		local frac = clamp((railY1 - t.y) / railH, 0.0, 1.0)
		if inSupercruise then
			if math.abs(frac - 0.75) < 0.05 then frac = 0.75
			elseif frac < 0.04 then frac = 0.0
			elseif frac > 0.96 then frac = 1.0 end
			scThr = frac
			if player.SetSupercruiseThrottle then
				player:SetSupercruiseThrottle(frac)
			end
		else
			local v = frac * 2.0 - 1.0
			if math.abs(v) < 0.08 then v = 0.0 end
			state.throttleVal = v
		end
	end
	if not inSupercruise then
		thrFwd = state.throttleVal
	end

	ui.addRectFilled(Vector2(railX0, railY0), Vector2(railX1, railY1), Color(12, 20, 32, 130), 8, ui.RoundCornersAll)
	ui.addRect(Vector2(railX0, railY0), Vector2(railX1, railY1), Color(80, 125, 175, 165), 8, ui.RoundCornersAll, 1.5)
	if inSupercruise then
		-- Prominent 75% Blue Zone detent band
		local bzY0 = railY1 - railH * 0.80
		local bzY1 = railY1 - railH * 0.70
		ui.addRectFilled(Vector2(railX0 + 2, bzY0), Vector2(railX1 - 2, bzY1), Color(35, 165, 255, 110), 4, ui.RoundCornersAll)
		ui.addLine(Vector2(railX0 - 2, railY1 - railH * 0.75), Vector2(railX1 + 2, railY1 - railH * 0.75), Color(120, 230, 255, 240), 2.0)
		local knobY = railY1 - railH * clamp(scThr, 0.0, 1.0)
		ui.addRectFilled(Vector2(railX0 - 3, knobY - 9), Vector2(railX1 + 3, knobY + 9), Color(90, 200, 255, 230), 5, ui.RoundCornersAll)
		ui.addStyledText(Vector2((railX0 + railX1) * 0.5, railY0 - 12), ui.anchor.center, ui.anchor.center, string.format("%d%%", math.floor(scThr * 100 + 0.5)), Color(140, 225, 255, 240), pionillium.small)
	else
		local midY = railY0 + railH * 0.5
		ui.addLine(Vector2(railX0 + 2, midY), Vector2(railX1 - 2, midY), Color(180, 205, 230, 170), 1.5)
		local frac = (clamp(state.throttleVal, -1.0, 1.0) + 1.0) * 0.5
		local knobY = railY1 - railH * frac
		local knobCol = (state.throttleVal > 0.01) and Color(90, 200, 255, 220) or ((state.throttleVal < -0.01) and Color(255, 155, 80, 220) or Color(200, 215, 230, 200))
		ui.addRectFilled(Vector2(railX0 - 3, knobY - 9), Vector2(railX1 + 3, knobY + 9), knobCol, 5, ui.RoundCornersAll)
		ui.addStyledText(Vector2((railX0 + railX1) * 0.5, railY0 - 12), ui.anchor.center, ui.anchor.center, "THR", Color(190, 215, 240, 220), pionillium.small)
	end

	-- ── Zone 1B: Floating Virtual Flight Stick ──────────────────────────────
	local pitch, yaw = 0.0, 0.0
	local stickMaxR = 70.0
	if state.stickFinger and curById[state.stickFinger] and state.stickAnchor then
		local t = curById[state.stickFinger]
		local dx = t.x - state.stickAnchor.x
		local dy = t.y - state.stickAnchor.y
		local dist = math.sqrt(dx * dx + dy * dy)
		local cx, cy = t.x, t.y
		if dist > stickMaxR then
			cx = state.stickAnchor.x + dx * (stickMaxR / dist)
			cy = state.stickAnchor.y + dy * (stickMaxR / dist)
			dx = cx - state.stickAnchor.x
			dy = cy - state.stickAnchor.y
		end
		yaw   = -applyCurve(dx / stickMaxR, 0.08, 1.35)
		pitch = -applyCurve(dy / stickMaxR, 0.08, 1.35)
		ui.addCircleFilled(state.stickAnchor, stickMaxR, Color(20, 42, 68, 70), 32)
		ui.addCircle(state.stickAnchor, stickMaxR, Color(100, 190, 255, 175), 32, 2.0)
		ui.addCircleFilled(Vector2(cx, cy), 22, Color(110, 205, 255, 190), 20)
	else
		local idleCenter = Vector2(158, screenH * 0.54)
		ui.addCircle(idleCenter, 54, Color(110, 170, 225, 65), 28, 1.5)
		ui.addCircleFilled(idleCenter, 10, Color(110, 170, 225, 70), 14)
	end

	-- ── Zone 1C: Context Strafe Pad (Gear Down / Landed / STRF) ─────────────
	local thrUp, thrLeft = 0.0, 0.0
	if showStrafe then
		local function checkPad(r, label)
			local held = false
			for _, t in ipairs(touches) do
				if inRect(t.x, t.y, r.x0, r.y0, r.x0 + r.w, r.y0 + r.h) then
					held = true
					break
				end
			end
			drawPill(
				Vector2(r.x0, r.y0), Vector2(r.w, r.h), label,
				held and Color(60, 165, 225, 210) or Color(18, 30, 46, 145),
				Color(110, 200, 245, held and 245 or 140),
				Color(235, 248, 255, 240)
			)
			return held
		end
		if checkPad(strfUp, "UP") then thrUp = 1.0 end
		if checkPad(strfDn, "DN") then thrUp = -1.0 end
		if checkPad(strfLt, "L")  then thrLeft = 1.0 end
		if checkPad(strfRt, "R")  then thrLeft = -1.0 end
	end

	-- ── Zone 2: Center-Right Open Drag = Roll ───────────────────────────────
	local roll = 0.0
	if state.rollFinger and curById[state.rollFinger] then
		local t = curById[state.rollFinger]
		local dx = t.x - state.rollStartX
		if math.abs(dx) > 16.0 then
			roll = -clamp(dx / 90.0, -1.0, 1.0)
			ui.addLine(Vector2(state.rollStartX, t.y), Vector2(t.x, t.y), Color(120, 205, 255, 130), 2.5)
			ui.addCircleFilled(Vector2(t.x, t.y), 12, Color(120, 205, 255, 175), 14)
		end
	end

	-- ── Zone 3: Right-Thumb Context Actions ─────────────────────────────────
	local safeDrop = inSupercruise and player.IsSafeDisengageReady and player:IsSafeDisengageReady()
	local fsdLabel = safeDrop and "SAFE DROP" or (inSupercruise and "DROP" or "SC / FSD")
	local fsdBg = safeDrop and Color(20, 135, 175, 225) or (inSupercruise and Color(135, 85, 25, 205) or Color(28, 65, 110, 195))
	local fsdBorder = safeDrop and Color(120, 250, 255, 255) or (inSupercruise and Color(255, 190, 95, 230) or Color(105, 185, 255, 220))
	drawPill(Vector2(fsdRect.x0, fsdRect.y0), Vector2(fsdRect.w, fsdRect.h), fsdLabel, fsdBg, fsdBorder, Color(245, 250, 255, 250))

	local scAssist = player.IsSupercruiseAssistActive and player:IsSupercruiseAssistActive() or false
	local aiActive = player.GetAICmdName and (player:GetAICmdName() ~= nil and player:GetAICmdName() ~= "") or false
	local navTarget = player:GetNavTarget()
	local autoLabel = (scAssist or aiActive) and "STOP AI"
		or (inSupercruise and "SC AST")
		or (navTarget and navTarget:IsSpaceStation() and "DOCK")
		or (navTarget and "FLY TO" or "AUTO")
	drawPill(
		Vector2(autoRect.x0, autoRect.y0), Vector2(autoRect.w, autoRect.h), autoLabel,
		(scAssist or aiActive) and Color(120, 48, 36, 205) or Color(24, 48, 68, 175),
		Color(125, 195, 240, 190), Color(235, 245, 255, 240)
	)

	drawPill(
		Vector2(sysRect.x0, sysRect.y0), Vector2(sysRect.w, sysRect.h), "SYS",
		state.sysFinger and Color(48, 110, 155, 225) or Color(26, 40, 62, 180),
		Color(120, 200, 255, 200), Color(240, 248, 255, 245)
	)

	local fireHeld = (state.fireFinger ~= nil and curById[state.fireFinger] ~= nil)
	local boostHeld = (state.boostFinger ~= nil and curById[state.boostFinger] ~= nil)
	if not inSupercruise then
		drawPill(
			Vector2(fireRect.x0, fireRect.y0), Vector2(fireRect.w, fireRect.h), "FIRE",
			fireHeld and Color(195, 45, 45, 235) or Color(115, 28, 32, 185),
			Color(255, 115, 105, fireHeld and 255 or 200), Color(255, 240, 240, 250)
		)
		drawPill(
			Vector2(bstRect.x0, bstRect.y0), Vector2(bstRect.w, bstRect.h), "BOOST",
			boostHeld and Color(35, 165, 215, 235) or Color(20, 75, 108, 185),
			Color(115, 235, 255, boostHeld and 255 or 195), Color(240, 250, 255, 250)
		)
		drawPill(
			Vector2(mslRect.x0, mslRect.y0), Vector2(mslRect.w, mslRect.h), "MSL",
			Color(78, 52, 22, 175), Color(240, 175, 85, 190), Color(255, 235, 195, 245)
		)
	end

	-- Hold-and-Slide Radial Wheel for SYS
	if state.sysFinger and curById[state.sysFinger] and state.sysCenter then
		local t = curById[state.sysFinger]
		local c = state.sysCenter
		local rOuter = 92.0
		local dx = t.x - c.x
		local dy = t.y - c.y
		local dist = math.sqrt(dx * dx + dy * dy)
		state.sysHoverIdx = nil
		if dist > 22.0 then
			local ang = math.atan2(dy, dx)
			local norm = (ang + math.pi * 2.0 + math.pi / #SYS_SECTORS) % (math.pi * 2.0)
			state.sysHoverIdx = math.floor(norm / (math.pi * 2.0 / #SYS_SECTORS)) + 1
		end
		ui.addCircleFilled(c, rOuter, Color(12, 20, 32, 210), 32)
		ui.addCircle(c, rOuter, Color(100, 195, 255, 200), 32, 2.0)
		for i, sec in ipairs(SYS_SECTORS) do
			local a = (i - 1) * (math.pi * 2.0 / #SYS_SECTORS)
			local lx = c.x + math.cos(a) * 62.0
			local ly = c.y + math.sin(a) * 62.0
			local active = (state.sysHoverIdx == i)
			if active then
				ui.addCircleFilled(Vector2(lx, ly), 24, Color(45, 145, 220, 210), 18)
			end
			ui.addStyledText(Vector2(lx, ly), ui.anchor.center, ui.anchor.center, sec.label, active and Color(255, 255, 255, 255) or Color(195, 220, 245, 230), pionillium.small)
		end
	end

	-- Push combined virtual axes into PlayerShipController
	if player.SetTouchFlightInput then
		player:SetTouchFlightInput(pitch, yaw, roll, thrFwd, thrUp, thrLeft, fireHeld, boostHeld)
	end

	-- Save touch snapshot for next frame edge detection
	state.prevFingerIds = {}
	state.prevTouches = {}
	for id, t in pairs(curById) do
		state.prevFingerIds[id] = true
		state.prevTouches[id] = t
	end
end

gameView.registerModule("touch-flight-controls", {
	showInHyperspace = false,
	draw = function()
		drawTouchControls()
	end
})
