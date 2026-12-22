-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt
--
-- Plan Z M3: 3-zone multi-touch flight controls for phones/tablets & touch handhelds.
-- Automatically steps aside when Input.GetLastInputDevice() == "Gamepad" in "auto" mode
-- so hardware handheld controls (Plan P + chord-overlay.lua) stay 100% uncluttered.

local Comms = require 'Comms'
local Game = require 'Game'
local Input = require 'Input'
local Lang = require 'Lang'
local lc = Lang.GetResource("core")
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
	throttleVal = 0.0,       -- sublight [-1..1] spring-back lever
	throttleFinger = nil,
	stickFinger = nil,
	stickAnchor = nil,
	rollFinger = nil,
	rollStartX = 0.0,
	fireFinger = nil,
	boostFinger = nil,
	sysFinger = nil,
	sysSticky = false,
	sysStartPos = nil,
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

local function drawPill(pos, size, label, bgCol, borderCol, textCol, font, rounding, borderThickness)
	local p1 = pos + size
	local r = rounding or 8
	local bt = borderThickness or 1.5
	ui.addRectFilled(pos, p1, bgCol, r, ui.RoundCornersAll)
	ui.addRect(pos, p1, borderCol, r, ui.RoundCornersAll, bt)
	ui.addStyledText(pos + size * 0.5, ui.anchor.center, ui.anchor.center, label, textCol, font or pionillium.small)
end

local function isAnyOverlayOpen()
	if ui.optionsWindow and ui.optionsWindow.isOpen then return true end
	if ui.isAnyModalOpen and ui.isAnyModalOpen() then return true end
	if ui.isAnyPopupOpen and ui.isAnyPopupOpen() then return true end
	if ui.isRadialMenuOpen and ui.isRadialMenuOpen() then return true end
	if gameView.leftSidebar and gameView.leftSidebar:HasOpenModule() then return true end
	if gameView.rightSidebar and gameView.rightSidebar:HasOpenModule() then return true end
	return false
end

local function clearInput(player)
	state.throttleFinger = nil
	state.throttleVal = 0.0
	state.stickFinger = nil
	state.stickAnchor = nil
	state.rollFinger = nil
	state.fireFinger = nil
	state.boostFinger = nil
	state.sysFinger = nil
	state.sysSticky = false
	state.sysStartPos = nil
	state.sysCenter = nil
	state.sysHoverIdx = nil
	state.prevFingerIds = {}
	state.prevTouches = {}
	if player and player.ClearTouchFlightInput then
		player:ClearTouchFlightInput()
	end
end

local SYS_SECTORS = {
	{ label = "GEAR", fn = function(p)
		if p.ToggleWheelState then
			p:ToggleWheelState()
			return true
		end
		return false
	end },
	{ label = "HPTS", fn = function(p)
		if p.ToggleHardpoints and p:GetFlightState() == "FLYING" then
			p:ToggleHardpoints()
			return true
		end
		Comms.Message("Hardpoints unavailable in current flight state.", "Flight Computer")
		return false
	end },
	{ label = "LGHT", fn = function(p)
		if p.ToggleShipLights then
			p:ToggleShipLights()
			return true
		end
		return false
	end },
	{ label = "XPDR", fn = function(p)
		if p.ToggleTransponder then
			p:ToggleTransponder()
			return true
		end
		return false
	end },
	{ label = "CHAF", fn = function(p)
		if p.GetChaffAmmo and p.DeployChaff then
			local ammo = p:GetChaffAmmo()
			if ammo and ammo > 0 then
				p:DeployChaff()
				return true
			end
		end
		Comms.Message("No chaff launcher / ammo available.", "Flight Computer")
		return false
	end },
	{ label = "SINK", fn = function(p)
		if p.GetHeatSinkAmmo and p.DeployHeatSink then
			local ammo = p:GetHeatSinkAmmo()
			if ammo and ammo > 0 then
				p:DeployHeatSink()
				return true
			end
		end
		Comms.Message("No heat sink / ammo available.", "Flight Computer")
		return false
	end },
	{ label = "GRP", fn = function(p)
		if p.CycleFireGroup then
			p:CycleFireGroup(1)
			return true
		end
		return false
	end },
	{ label = "GYRO", fn = function(p)
		if p.SetGyroAimEnabled and p.IsGyroAimEnabled then
			local nextState = not p:IsGyroAimEnabled()
			p:SetGyroAimEnabled(nextState)
			Comms.Message("Gyro fine-aim: " .. (nextState and "ON" or "OFF"), "Flight Computer")
			return true
		end
		return false
	end },
}

local function triggerSysSector(player, idx)
	local sec = idx and SYS_SECTORS[idx]
	if not sec then return end
	local ok, result = pcall(sec.fn, player)
	if ok and result ~= false then
		ui.playSfx("OK")
	else
		ui.playSfx("Click")
	end
end

local function triggerAutoAction(player, inSupercruise)
	local navTarget = player:GetNavTarget()
	local scAssist = player.IsSupercruiseAssistActive and player:IsSupercruiseAssistActive() or false
	local aiCmd = player.GetCurrentAICommand and player:GetCurrentAICommand() or nil

	if scAssist then
		if player.SetSupercruiseAssist then
			player:SetSupercruiseAssist(false, false)
		elseif player.ToggleSupercruiseAssist then
			player:ToggleSupercruiseAssist()
		end
		ui.playSfx("Click")
		return
	end

	if player:GetFlightControlState() == "CONTROL_AUTOPILOT" or aiCmd ~= nil then
		if player.CancelAI then
			player:CancelAI()
		end
		player:SetFlightControlState("CONTROL_FIXSPEED")
		ui.playSfx("Click")
		return
	end

	if inSupercruise then
		if player.HasSupercruiseAssist and player:HasSupercruiseAssist() and navTarget and player.ToggleSupercruiseAssist then
			player:ToggleSupercruiseAssist()
			ui.playSfx("OK")
		elseif not navTarget then
			Game.AddCommsLogLine("Supercruise Assist: Select a navigation target first.")
			ui.playSfx("Click")
		else
			Game.AddCommsLogLine("Supercruise Assist module not installed.")
			ui.playSfx("Click")
		end
		return
	end

	if (player["autopilot_cap"] or 0) < 1 then
		Game.AddCommsLogLine(lc.NO_AUTOPILOT_INSTALLED)
		ui.playSfx("Click")
		return
	end

	if not navTarget then
		Game.AddCommsLogLine("Autopilot: No navigation target selected.")
		ui.playSfx("Click")
		return
	end

	if ui.engageAutopilotTo then
		if navTarget:IsStation() then
			ui.engageAutopilotTo(navTarget, "dock", function(p, t) p:AIDockWith(t) end)
		elseif navTarget:IsShip() then
			ui.engageAutopilotTo(navTarget, "flyto", function(p, t) p:AIFlyTo(t) end)
		elseif navTarget.GetSystemBody and navTarget:GetSystemBody() then
			local sb = navTarget:GetSystemBody()
			if navTarget:isa("Planet") and sb.superType == "ROCKY_PLANET" and navTarget == player.frameBody and navTarget:DistanceTo(player) < sb.radius * 4 then
				player:SetFlightControlState("CONTROL_AUTOPILOT")
				player:AILand(navTarget)
				ui.playSfx("OK")
			else
				ui.engageAutopilotTo(navTarget, "orbit", function(p, t) p:AIEnterLowOrbit(t) end)
			end
		else
			ui.engageAutopilotTo(navTarget, "flyto", function(p, t) p:AIFlyTo(t) end)
		end
	elseif navTarget:IsStation() and player.AIDockWith then
		player:AIDockWith(navTarget)
		ui.playSfx("OK")
	elseif player.AIFlyTo then
		player:AIFlyTo(navTarget)
		ui.playSfx("OK")
	end
end

local function triggerLaunchOrFsd(player, flightState)
	if flightState == "LANDED" then
		local okIns, Insurance = pcall(require, 'modules.Insurance.Insurance')
		local hasClaim = okIns and Insurance and Insurance.HasClaim and Insurance.HasClaim()
		if hasClaim then
			Comms.ImportantMessage("Launch denied: settle your open insurance claim at the Insurance & SAR office first.", "Flight Control")
			Game.SetView("StationView")
			local okSv, StationView = pcall(require, 'pigui.views.station-view')
			if okSv and StationView and StationView.SwitchTo then
				StationView:SwitchTo("insurance")
			end
			ui.playSfx("Click")
			return
		end
		Game.SetTimeAcceleration("1x")
		local AutoSave = require 'modules.AutoSave.AutoSave'
		AutoSave.Save()
		if player.BlastOff then
			player:BlastOff()
			ui.playSfx("OK")
		end
		return
	end

	if player.TriggerFrameShiftDrive then
		player:TriggerFrameShiftDrive()
		ui.playSfx("OK")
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
	local inFlight = (flightState == "FLYING" or flightState == "SUPERCRUISE" or flightState == "LANDED" or flightState == "UNDOCKING")
	if not inFlight or isAnyOverlayOpen() then
		clearInput(player)
		return
	end

	local screenW = ui.screenWidth
	local screenH = ui.screenHeight
	local s = math.max(1.0, screenH / 720.0)
	local btnFont = (s >= 1.5) and pionillium.medlarge or pionillium.small
	local rPill = 8.0 * s
	local bThick = 1.5 * s
	local touches = (ui.getActiveTouches and ui.getActiveTouches()) or {}

	-- Build fast lookup of current touches (retaining 1-frame released touches so quick taps never drop)
	local curById = {}
	local heldById = {}
	local justDown = {}
	local justUp = {}
	for _, t in ipairs(touches) do
		curById[t.id] = t
		if not t.released then
			heldById[t.id] = t
		end
		if not state.prevFingerIds[t.id] then
			table.insert(justDown, t)
		end
		if t.released then
			table.insert(justUp, t)
		end
	end
	for id, oldT in pairs(state.prevTouches) do
		if not curById[id] then
			table.insert(justUp, oldT)
		end
	end

	-- Compact mode toggle pill (top-right below toolbar, clear of top-left comms/status line)
	local modePos = Vector2(screenW - 90 * s, 68 * s)
	local modeSize = Vector2(78 * s, 30 * s)
	local showZones = shouldShowFlightZones()
	local modeLabel = (state.mode == MODE_AUTO and (showZones and "TCH:A" or "PAD:A"))
		or (state.mode == MODE_ON and "TCH:ON")
		or "TCH:OFF"
	local modeBg = showZones and Color(22, 48, 76, 175) or Color(22, 28, 38, 150)
	local modeBorder = showZones and Color(90, 175, 255, 210) or Color(120, 130, 150, 160)
	drawPill(modePos, modeSize, modeLabel, modeBg, modeBorder, Color(235, 245, 255, 240), btnFont, rPill, bThick)

	local handledIds = {}
	for _, t in ipairs(justDown) do
		if inRect(t.startX, t.startY, modePos.x, modePos.y, modePos.x + modeSize.x, modePos.y + modeSize.y) then
			cycleMode()
			handledIds[t.id] = true
		end
	end

	if not showZones then
		clearInput(player)
		for id, t in pairs(heldById) do
			state.prevFingerIds[id] = true
			state.prevTouches[id] = t
		end
		return
	end

	local inSupercruise = (flightState == "SUPERCRUISE")
	local gearDown = (player.GetWheelState and player:GetWheelState() >= 0.05) or false
	local showStrafe = (not inSupercruise) and (gearDown or flightState == "LANDED" or state.strafeForced)

	-- Layout rectangles (keep clear of top toolbar and scaled bottom bars on phones & tablets)
	local railX0, railX1 = 12 * s, 56 * s
	local railY0, railY1 = 122 * s, screenH - 178 * s
	local railH = math.max(120 * s, railY1 - railY0)
	local zeroRect = { x0 = railX0 - 2 * s, y0 = railY1 + 8 * s, w = (railX1 - railX0) + 4 * s, h = 28 * s }

	local strfPillPos = Vector2(screenW - 174 * s, 68 * s)
	local strfPillSize = Vector2(78 * s, 30 * s)
	if not inSupercruise then
		drawPill(
			strfPillPos, strfPillSize,
			"STRF",
			showStrafe and Color(32, 82, 108, 195) or Color(22, 28, 38, 150),
			showStrafe and Color(110, 220, 255, 220) or Color(110, 125, 145, 140),
			Color(235, 245, 255, 240),
			btnFont, rPill, bThick
		)
	end

	-- Right-thumb button rectangles
	local colR1X = screenW - 92 * s
	local colR2X = screenW - 178 * s
	local fsdRect  = { x0 = colR1X, y0 = 122 * s, w = 78 * s, h = 54 * s }
	local autoRect = { x0 = colR2X, y0 = 122 * s, w = 78 * s, h = 42 * s }
	local sysRect  = { x0 = colR1X, y0 = 190 * s, w = 78 * s, h = 48 * s }
	local fireRect = { x0 = colR1X, y0 = screenH - 210 * s, w = 78 * s, h = 56 * s }
	local bstRect  = { x0 = colR2X, y0 = screenH - 200 * s, w = 78 * s, h = 46 * s }
	local mslRect  = { x0 = colR2X, y0 = screenH - 256 * s, w = 64 * s, h = 40 * s }

	-- Strafe pad buttons (when gear down / landed / toggled)
	local sBtn = 42 * s
	local sGap = 6 * s
	local sBaseX = 76 * s
	local sBaseY = screenH - 256 * s
	local strfUp = { x0 = sBaseX + sBtn + sGap, y0 = sBaseY, w = sBtn, h = sBtn }
	local strfDn = { x0 = sBaseX + sBtn + sGap, y0 = sBaseY + sBtn + sGap, w = sBtn, h = sBtn }
	local strfLt = { x0 = sBaseX, y0 = sBaseY + sBtn + sGap, w = sBtn, h = sBtn }
	local strfRt = { x0 = sBaseX + (sBtn + sGap) * 2, y0 = sBaseY + sBtn + sGap, w = sBtn, h = sBtn }

	local anyImGuiItemHovered = (ui.isAnyItemHovered and ui.isAnyItemHovered()) or false
	local sysOuterR = 92.0 * s

	-- Assign newly pressed fingers
	for _, t in ipairs(justDown) do
		if not handledIds[t.id] then
			-- Sticky SYS radial menu accepts taps on any sector or dismisses on outside tap
			if state.sysSticky and state.sysCenter then
				local dx = t.startX - state.sysCenter.x
				local dy = t.startY - state.sysCenter.y
				local dist = math.sqrt(dx * dx + dy * dy)
				if dist > 22.0 * s and dist <= sysOuterR + 14.0 * s then
					local ang = math.atan2(dy, dx)
					local norm = (ang + math.pi * 2.0 + math.pi / #SYS_SECTORS) % (math.pi * 2.0)
					local idx = math.floor(norm / (math.pi * 2.0 / #SYS_SECTORS)) + 1
					triggerSysSector(player, idx)
					state.sysSticky = false
					state.sysCenter = nil
					state.sysHoverIdx = nil
					handledIds[t.id] = true
				else
					state.sysSticky = false
					state.sysCenter = nil
					state.sysHoverIdx = nil
					if inRect(t.startX, t.startY, sysRect.x0, sysRect.y0, sysRect.x0 + sysRect.w, sysRect.y0 + sysRect.h) then
						handledIds[t.id] = true
					end
				end
			end
		end

		if not handledIds[t.id] then
			if (not inSupercruise) and inRect(t.startX, t.startY, strfPillPos.x, strfPillPos.y, strfPillPos.x + strfPillSize.x, strfPillPos.y + strfPillSize.y) then
				state.strafeForced = not state.strafeForced
				ui.playSfx("OK")
				handledIds[t.id] = true
			elseif inRect(t.startX, t.startY, fsdRect.x0, fsdRect.y0, fsdRect.x0 + fsdRect.w, fsdRect.y0 + fsdRect.h) then
				triggerLaunchOrFsd(player, flightState)
				handledIds[t.id] = true
			elseif inRect(t.startX, t.startY, autoRect.x0, autoRect.y0, autoRect.x0 + autoRect.w, autoRect.y0 + autoRect.h) then
				triggerAutoAction(player, inSupercruise)
				handledIds[t.id] = true
			elseif inRect(t.startX, t.startY, sysRect.x0, sysRect.y0, sysRect.x0 + sysRect.w, sysRect.y0 + sysRect.h) then
				state.sysFinger = t.id
				state.sysSticky = false
				state.sysStartPos = Vector2(t.startX, t.startY)
				state.sysCenter = Vector2(sysRect.x0 - 20 * s, sysRect.y0 + sysRect.h + 44 * s)
				state.sysHoverIdx = nil
				handledIds[t.id] = true
			elseif inRect(t.startX, t.startY, zeroRect.x0, zeroRect.y0, zeroRect.x0 + zeroRect.w, zeroRect.y0 + zeroRect.h) then
				state.throttleVal = 0.0
				state.throttleFinger = nil
				if player.ThrottleZeroOr75 then
					player:ThrottleZeroOr75()
				elseif inSupercruise and player.SetSupercruiseThrottle then
					player:SetSupercruiseThrottle(0.75)
				end
				ui.playSfx("OK")
				handledIds[t.id] = true
			elseif (not inSupercruise) and inRect(t.startX, t.startY, mslRect.x0, mslRect.y0, mslRect.x0 + mslRect.w, mslRect.y0 + mslRect.h) then
				if player.FireMissile then
					if not player:GetCombatTarget() then
						ui.playSfx("Click")
					else
						ui.playSfx("OK")
					end
					player:FireMissile()
				end
				handledIds[t.id] = true
			elseif (not inSupercruise) and inRect(t.startX, t.startY, fireRect.x0, fireRect.y0, fireRect.x0 + fireRect.w, fireRect.y0 + fireRect.h) then
				state.fireFinger = t.id
				handledIds[t.id] = true
			elseif (not inSupercruise) and inRect(t.startX, t.startY, bstRect.x0, bstRect.y0, bstRect.x0 + bstRect.w, bstRect.y0 + bstRect.h) then
				state.boostFinger = t.id
				handledIds[t.id] = true
			elseif inRect(t.startX, t.startY, railX0 - 10 * s, railY0 - 10 * s, railX1 + 14 * s, railY1 + 6 * s) then
				state.throttleFinger = t.id
				handledIds[t.id] = true
			elseif showStrafe and inRect(t.startX, t.startY, strfLt.x0, strfUp.y0, strfRt.x0 + strfRt.w, strfDn.y0 + strfDn.h) then
				-- Handled per-frame by active touch inside each strafe pad
				handledIds[t.id] = true
			elseif (not anyImGuiItemHovered) and (not state.stickFinger) and inRect(t.startX, t.startY, 68 * s, 110 * s, screenW * 0.44, screenH - 135 * s) then
				state.stickFinger = t.id
				state.stickAnchor = Vector2(t.startX, t.startY)
				handledIds[t.id] = true
			elseif (not anyImGuiItemHovered) and (not state.rollFinger) and inRect(t.startX, t.startY, screenW * 0.44, 110 * s, screenW - 196 * s, screenH - 148 * s) then
				state.rollFinger = t.id
				state.rollStartX = t.startX
				handledIds[t.id] = true
			end
		end
	end

	-- ── Zone 1A: Vertical Throttle Rail & Detent Pill ───────────────────────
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
	elseif not inSupercruise then
		-- Spring-back analog lever: Flight Assist holds the resulting cruise speed on release
		state.throttleVal = 0.0
	end
	if not inSupercruise then
		thrFwd = state.throttleVal
	end

	ui.addRectFilled(Vector2(railX0, railY0), Vector2(railX1, railY1), Color(12, 20, 32, 130), rPill, ui.RoundCornersAll)
	ui.addRect(Vector2(railX0, railY0), Vector2(railX1, railY1), Color(80, 125, 175, 165), rPill, ui.RoundCornersAll, bThick)
	if inSupercruise then
		-- Prominent 75% Blue Zone detent band
		local bzY0 = railY1 - railH * 0.80
		local bzY1 = railY1 - railH * 0.70
		ui.addRectFilled(Vector2(railX0 + 2 * s, bzY0), Vector2(railX1 - 2 * s, bzY1), Color(35, 165, 255, 110), 4 * s, ui.RoundCornersAll)
		ui.addLine(Vector2(railX0 - 2 * s, railY1 - railH * 0.75), Vector2(railX1 + 2 * s, railY1 - railH * 0.75), Color(120, 230, 255, 240), 2.0 * s)
		local knobY = railY1 - railH * clamp(scThr, 0.0, 1.0)
		ui.addRectFilled(Vector2(railX0 - 3 * s, knobY - 9 * s), Vector2(railX1 + 3 * s, knobY + 9 * s), Color(90, 200, 255, 230), 5 * s, ui.RoundCornersAll)
		ui.addStyledText(Vector2((railX0 + railX1) * 0.5, railY0 - 12 * s), ui.anchor.center, ui.anchor.center, string.format("%d%%", math.floor(scThr * 100 + 0.5)), Color(140, 225, 255, 240), btnFont)
	else
		local midY = railY0 + railH * 0.5
		local frac = (clamp(state.throttleVal, -1.0, 1.0) + 1.0) * 0.5
		local knobY = railY1 - railH * frac
		if state.throttleVal > 0.01 then
			ui.addRectFilled(Vector2(railX0 + 4 * s, knobY), Vector2(railX1 - 4 * s, midY), Color(55, 175, 255, 120), 3 * s, ui.RoundCornersAll)
		elseif state.throttleVal < -0.01 then
			ui.addRectFilled(Vector2(railX0 + 4 * s, midY), Vector2(railX1 - 4 * s, knobY), Color(255, 145, 65, 120), 3 * s, ui.RoundCornersAll)
		end
		ui.addLine(Vector2(railX0 + 2 * s, midY), Vector2(railX1 - 2 * s, midY), Color(180, 205, 230, 170), 1.5 * s)
		local knobCol = (state.throttleVal > 0.01) and Color(90, 200, 255, 235) or ((state.throttleVal < -0.01) and Color(255, 155, 80, 235) or Color(200, 215, 230, 205))
		ui.addRectFilled(Vector2(railX0 - 3 * s, knobY - 9 * s), Vector2(railX1 + 3 * s, knobY + 9 * s), knobCol, 5 * s, ui.RoundCornersAll)
		ui.addStyledText(Vector2((railX0 + railX1) * 0.5, railY0 - 12 * s), ui.anchor.center, ui.anchor.center, "THR", Color(190, 215, 240, 220), btnFont)
	end

	drawPill(
		Vector2(zeroRect.x0, zeroRect.y0), Vector2(zeroRect.w, zeroRect.h),
		inSupercruise and "75%" or "0",
		inSupercruise and Color(24, 68, 108, 195) or Color(32, 42, 60, 185),
		inSupercruise and Color(110, 215, 255, 220) or Color(145, 170, 205, 195),
		Color(235, 245, 255, 245),
		btnFont, rPill, bThick
	)

	-- ── Zone 1B: Floating Virtual Flight Stick ──────────────────────────────
	local pitch, yaw = 0.0, 0.0
	local stickMaxR = 70.0 * s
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
		ui.addCircle(state.stickAnchor, stickMaxR, Color(100, 190, 255, 175), 32, 2.0 * s)
		ui.addCircleFilled(Vector2(cx, cy), 22 * s, Color(110, 205, 255, 190), 20)
	else
		local idleCenter = Vector2(158 * s, screenH * 0.54)
		ui.addCircle(idleCenter, 54 * s, Color(110, 170, 225, 65), 28, 1.5 * s)
		ui.addCircleFilled(idleCenter, 10 * s, Color(110, 170, 225, 70), 14)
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
				Color(235, 248, 255, 240),
				btnFont, rPill, bThick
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
		if math.abs(dx) > 16.0 * s then
			roll = -clamp(dx / (90.0 * s), -1.0, 1.0)
			ui.addLine(Vector2(state.rollStartX, t.y), Vector2(t.x, t.y), Color(120, 205, 255, 130), 2.5 * s)
			ui.addCircleFilled(Vector2(t.x, t.y), 12 * s, Color(120, 205, 255, 175), 14)
		end
	end

	-- ── Zone 3: Right-Thumb Context Actions ─────────────────────────────────
	local safeDrop = inSupercruise and player.IsSafeDisengageReady and player:IsSafeDisengageReady()
	local fsdLabel = (flightState == "LANDED" and "LAUNCH")
		or (safeDrop and "SAFE DROP")
		or (inSupercruise and "DROP" or "SC / FSD")
	local fsdBg = safeDrop and Color(20, 135, 175, 225) or (inSupercruise and Color(135, 85, 25, 205) or Color(28, 65, 110, 195))
	local fsdBorder = safeDrop and Color(120, 250, 255, 255) or (inSupercruise and Color(255, 190, 95, 230) or Color(105, 185, 255, 220))
	drawPill(Vector2(fsdRect.x0, fsdRect.y0), Vector2(fsdRect.w, fsdRect.h), fsdLabel, fsdBg, fsdBorder, Color(245, 250, 255, 250), btnFont, rPill, bThick)

	local scAssist = player.IsSupercruiseAssistActive and player:IsSupercruiseAssistActive() or false
	local aiCmd = player.GetCurrentAICommand and player:GetCurrentAICommand() or nil
	local aiActive = scAssist or (player:GetFlightControlState() == "CONTROL_AUTOPILOT") or (aiCmd ~= nil)
	local navTarget = player:GetNavTarget()
	local autoLabel = aiActive and "STOP AI"
		or (inSupercruise and "SC AST")
		or (navTarget and navTarget:IsStation() and "DOCK")
		or (navTarget and "FLY TO" or "AUTO")
	drawPill(
		Vector2(autoRect.x0, autoRect.y0), Vector2(autoRect.w, autoRect.h), autoLabel,
		aiActive and Color(120, 48, 36, 205) or Color(24, 48, 68, 175),
		Color(125, 195, 240, 190), Color(235, 245, 255, 240),
		btnFont, rPill, bThick
	)

	drawPill(
		Vector2(sysRect.x0, sysRect.y0), Vector2(sysRect.w, sysRect.h), "SYS",
		(state.sysFinger or state.sysSticky) and Color(48, 110, 155, 225) or Color(26, 40, 62, 180),
		Color(120, 200, 255, 200), Color(240, 248, 255, 245),
		btnFont, rPill, bThick
	)

	local fireHeld = (state.fireFinger ~= nil and curById[state.fireFinger] ~= nil)
	local boostHeld = (state.boostFinger ~= nil and curById[state.boostFinger] ~= nil)
	if not inSupercruise then
		drawPill(
			Vector2(fireRect.x0, fireRect.y0), Vector2(fireRect.w, fireRect.h), "FIRE",
			fireHeld and Color(195, 45, 45, 235) or Color(115, 28, 32, 185),
			Color(255, 115, 105, fireHeld and 255 or 200), Color(255, 240, 240, 250),
			btnFont, rPill, bThick
		)
		drawPill(
			Vector2(bstRect.x0, bstRect.y0), Vector2(bstRect.w, bstRect.h), "BOOST",
			boostHeld and Color(35, 165, 215, 235) or Color(20, 75, 108, 185),
			Color(115, 235, 255, boostHeld and 255 or 195), Color(240, 250, 255, 250),
			btnFont, rPill, bThick
		)
		drawPill(
			Vector2(mslRect.x0, mslRect.y0), Vector2(mslRect.w, mslRect.h), "MSL",
			Color(78, 52, 22, 175), Color(240, 175, 85, 190), Color(255, 235, 195, 245),
			btnFont, rPill, bThick
		)
	end

	-- Hold-and-Slide OR Sticky-Tap Radial Wheel for SYS
	if (state.sysFinger and curById[state.sysFinger] or state.sysSticky) and state.sysCenter then
		local c = state.sysCenter
		if state.sysFinger and curById[state.sysFinger] then
			local t = curById[state.sysFinger]
			local movedDist = 0.0
			if state.sysStartPos then
				local mx = t.x - state.sysStartPos.x
				local my = t.y - state.sysStartPos.y
				movedDist = math.sqrt(mx * mx + my * my)
			end
			local dx = t.x - c.x
			local dy = t.y - c.y
			local dist = math.sqrt(dx * dx + dy * dy)
			state.sysHoverIdx = nil
			if movedDist >= 28.0 * s and dist > 22.0 * s then
				local ang = math.atan2(dy, dx)
				local norm = (ang + math.pi * 2.0 + math.pi / #SYS_SECTORS) % (math.pi * 2.0)
				state.sysHoverIdx = math.floor(norm / (math.pi * 2.0 / #SYS_SECTORS)) + 1
			end
		end
		ui.addCircleFilled(c, sysOuterR, Color(12, 20, 32, 215), 32)
		ui.addCircle(c, sysOuterR, Color(100, 195, 255, 210), 32, 2.0 * s)
		for i, sec in ipairs(SYS_SECTORS) do
			local a = (i - 1) * (math.pi * 2.0 / #SYS_SECTORS)
			local lx = c.x + math.cos(a) * (62.0 * s)
			local ly = c.y + math.sin(a) * (62.0 * s)
			local active = (state.sysHoverIdx == i)
			if active then
				ui.addCircleFilled(Vector2(lx, ly), 24 * s, Color(45, 145, 220, 210), 18)
			end
			ui.addStyledText(Vector2(lx, ly), ui.anchor.center, ui.anchor.center, sec.label, active and Color(255, 255, 255, 255) or Color(195, 220, 245, 230), btnFont)
		end
	end

	-- Push combined virtual axes into PlayerShipController (including 1-frame taps)
	if player.SetTouchFlightInput then
		player:SetTouchFlightInput(pitch, yaw, roll, thrFwd, thrUp, thrLeft, fireHeld, boostHeld)
	end

	-- Clear released fingers AFTER pushing active inputs (and handle SYS tap-to-stick vs slide-to-fire)
	for _, oldT in ipairs(justUp) do
		if state.throttleFinger == oldT.id then
			state.throttleFinger = nil
			if not inSupercruise then
				state.throttleVal = 0.0
			end
		end
		if state.stickFinger == oldT.id then state.stickFinger = nil; state.stickAnchor = nil end
		if state.rollFinger == oldT.id then state.rollFinger = nil end
		if state.fireFinger == oldT.id then state.fireFinger = nil end
		if state.boostFinger == oldT.id then state.boostFinger = nil end
		if state.sysFinger == oldT.id then
			if state.sysHoverIdx then
				triggerSysSector(player, state.sysHoverIdx)
				state.sysSticky = false
				state.sysCenter = nil
				state.sysHoverIdx = nil
			else
				-- Quick tap opens sticky wheel so player can tap any sector
				state.sysSticky = true
			end
			state.sysFinger = nil
			state.sysStartPos = nil
		end
	end

	-- Save ONLY non-released touches for next frame edge detection
	state.prevFingerIds = {}
	state.prevTouches = {}
	for id, t in pairs(heldById) do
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
