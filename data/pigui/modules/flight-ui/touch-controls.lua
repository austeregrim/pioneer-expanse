-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt
--
-- Plan Z M3 (Two-Thumb Ergonomic Layout):
--   Left thumb  : Sticky Target-Speed Throttle + Auto-Range (500 / 2.5k / RAW,
--                 auto-caps to 100 m/s with gear down) + 0/75% detent pill + Strafe pad.
--   Right thumb : Direct-Drag Aiming (pitch/yaw via native facing vector m_mouseDir)
--                 + outer-right action column + compact < R / R > roll buttons.
-- Automatically steps aside when Input.GetLastInputDevice() == "Gamepad" in "auto" mode.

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

local RANGE_500  = 1
local RANGE_2500 = 2
local RANGE_RAW  = 3

local ZERO_FRAC = 0.22

local state = {
	mode = MODE_AUTO,
	strafeForced = false,
	thrRangeIdx = RANGE_500,
	throttleVal = 0.0,       -- RAW mode [-1..1] spring-back lever
	throttleFinger = nil,
	aimFinger = nil,
	aimStartX = 0.0,
	aimStartY = 0.0,
	aimLastX = 0.0,
	aimLastY = 0.0,
	aimEngaged = false,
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

local function drawPill(pos, size, label, bgCol, borderCol, textCol, font, rounding, borderThickness)
	local p1 = pos + size
	local r = rounding or 8
	local bt = borderThickness or 1.5
	ui.addRectFilled(pos, p1, bgCol, r, ui.RoundCornersAll)
	ui.addRect(pos, p1, borderCol, r, ui.RoundCornersAll, bt)
	ui.addStyledText(pos + size * 0.5, ui.anchor.center, ui.anchor.center, label, textCol, font or pionillium.small)
end

local function formatSpeedShort(spd)
	local a = math.abs(spd)
	if a < 1.0 then return "0" end
	if a >= 1000.0 then
		return string.format("%s%.1fk", spd < 0 and "-" or "", a / 1000.0)
	end
	return string.format("%d", math.floor(spd + (spd >= 0 and 0.5 or -0.5)))
end

local function getSpeedRange(player, gearDown)
	local maxFwd, maxRev, expFwd
	if gearDown then
		maxFwd = 100.0
		maxRev = 40.0
		expFwd = 1.85
	elseif state.thrRangeIdx == RANGE_2500 then
		maxFwd = 2500.0
		maxRev = 250.0
		expFwd = 2.10
	else
		maxFwd = 500.0
		maxRev = 100.0
		expFwd = 1.85
	end
	local speedLimit = player.GetSpeedLimit and player:GetSpeedLimit() or nil
	if speedLimit and speedLimit > 0 then
		maxFwd = math.min(maxFwd, speedLimit)
		maxRev = math.min(maxRev, speedLimit)
	end
	return maxFwd, maxRev, expFwd
end

local function fracToTargetSpeed(frac, maxFwd, maxRev, expFwd)
	if math.abs(frac - ZERO_FRAC) < 0.055 then
		return 0.0
	elseif frac > ZERO_FRAC then
		local t = clamp((frac - ZERO_FRAC) / (1.0 - ZERO_FRAC), 0.0, 1.0)
		return maxFwd * (t ^ expFwd)
	else
		local t = clamp((ZERO_FRAC - frac) / ZERO_FRAC, 0.0, 1.0)
		return -maxRev * (t ^ 1.5)
	end
end

local function targetSpeedToFrac(spd, maxFwd, maxRev, expFwd)
	if not spd or math.abs(spd) < 0.5 then
		return ZERO_FRAC
	elseif spd > 0 then
		local norm = clamp(spd / math.max(maxFwd, 1.0), 0.0, 1.0)
		return ZERO_FRAC + (1.0 - ZERO_FRAC) * (norm ^ (1.0 / expFwd))
	else
		local norm = clamp((-spd) / math.max(maxRev, 1.0), 0.0, 1.0)
		return ZERO_FRAC - ZERO_FRAC * (norm ^ (1.0 / 1.5))
	end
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
	if state.aimEngaged and player and player.SetTouchAimActive then
		player:SetTouchAimActive(false)
	end
	state.aimFinger = nil
	state.aimEngaged = false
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

local function cycleThrottleRange()
	state.thrRangeIdx = (state.thrRangeIdx % 3) + 1
	state.throttleVal = 0.0
	ui.playSfx("OK")
end

local function shouldShowFlightZones()
	if state.mode == MODE_ON then return true end
	if state.mode == MODE_OFF then return false end
	local dev = Input.GetLastInputDevice and Input.GetLastInputDevice() or "mouse_kb"
	return string.lower(tostring(dev)) ~= "gamepad"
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

	-- Build fast lookup (retaining 1-frame released touches so quick taps never drop)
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

	local showZones = shouldShowFlightZones()
	if state.mode == MODE_AUTO and not showZones then
		clearInput(player)
		for id, t in pairs(heldById) do
			state.prevFingerIds[id] = true
			state.prevTouches[id] = t
		end
		return
	end

	-- Top-right utility pills (clear of top toolbar)
	local modePos = Vector2(screenW - 88 * s, 66 * s)
	local modeSize = Vector2(76 * s, 30 * s)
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
	local isRawMode = (not inSupercruise) and (state.thrRangeIdx == RANGE_RAW)

	-- ── Layout Rectangles ────────────────────────────────────────────────────
	-- Left thumb: Range pill + Wide Target-Speed Throttle Rail + 0/75% pill
	local rangeRect = { x0 = 10 * s, y0 = 100 * s, w = 56 * s, h = 26 * s }
	local railX0, railX1 = 12 * s, 64 * s
	local railY0, railY1 = 132 * s, screenH - 178 * s
	local railH = math.max(120 * s, railY1 - railY0)
	local zeroRect = { x0 = 10 * s, y0 = railY1 + 8 * s, w = 56 * s, h = 30 * s }

	-- Left context strafe pad (beside rail)
	local sBtn = 42 * s
	local sGap = 6 * s
	local sBaseX = 78 * s
	local sBaseY = screenH - 256 * s
	local strfUp = { x0 = sBaseX + sBtn + sGap, y0 = sBaseY, w = sBtn, h = sBtn }
	local strfDn = { x0 = sBaseX + sBtn + sGap, y0 = sBaseY + sBtn + sGap, w = sBtn, h = sBtn }
	local strfLt = { x0 = sBaseX, y0 = sBaseY + sBtn + sGap, w = sBtn, h = sBtn }
	local strfRt = { x0 = sBaseX + (sBtn + sGap) * 2, y0 = sBaseY + sBtn + sGap, w = sBtn, h = sBtn }

	-- Top-right STRF toggle pill
	local strfPillPos = Vector2(screenW - 170 * s, 66 * s)
	local strfPillSize = Vector2(74 * s, 30 * s)

	-- Outer-right tidy single action column
	local colR1X = screenW - 88 * s
	local fsdRect  = { x0 = colR1X, y0 = 108 * s, w = 76 * s, h = 50 * s }
	local autoRect = { x0 = colR1X, y0 = 166 * s, w = 76 * s, h = 42 * s }
	local sysRect  = { x0 = colR1X, y0 = 216 * s, w = 76 * s, h = 44 * s }
	local mslRect  = { x0 = colR1X, y0 = screenH - 314 * s, w = 76 * s, h = 38 * s }
	local bstRect  = { x0 = colR1X, y0 = screenH - 268 * s, w = 76 * s, h = 46 * s }
	local fireRect = { x0 = colR1X, y0 = screenH - 214 * s, w = 76 * s, h = 54 * s }

	-- Compact Roll buttons (< R / R >) tucked beside FIRE, clear of ShipLightsBar
	local rollLRect = { x0 = screenW - 196 * s, y0 = screenH - 202 * s, w = 48 * s, h = 42 * s }
	local rollRRect = { x0 = screenW - 142 * s, y0 = screenH - 202 * s, w = 48 * s, h = 42 * s }

	local anyImGuiItemHovered = (ui.isAnyItemHovered and ui.isAnyItemHovered()) or false
	local sysOuterR = 92.0 * s

	-- ── Assign Newly Pressed Fingers ─────────────────────────────────────────
	for _, t in ipairs(justDown) do
		if not handledIds[t.id] then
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
			elseif (not inSupercruise) and inRect(t.startX, t.startY, rangeRect.x0, rangeRect.y0, rangeRect.x0 + rangeRect.w, rangeRect.y0 + rangeRect.h) then
				cycleThrottleRange()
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
				state.sysCenter = Vector2(sysRect.x0 - 36 * s, sysRect.y0 + sysRect.h + 46 * s)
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
			elseif inRect(t.startX, t.startY, rollLRect.x0, rollLRect.y0, rollLRect.x0 + rollLRect.w, rollLRect.y0 + rollLRect.h)
				or inRect(t.startX, t.startY, rollRRect.x0, rollRRect.y0, rollRRect.x0 + rollRRect.w, rollRRect.y0 + rollRRect.h) then
				-- Handled per-frame by active touch inside each roll button
				handledIds[t.id] = true
			elseif inRect(t.startX, t.startY, railX0 - 10 * s, railY0 - 6 * s, railX1 + 14 * s, railY1 + 6 * s) then
				state.throttleFinger = t.id
				handledIds[t.id] = true
			elseif showStrafe and inRect(t.startX, t.startY, strfLt.x0, strfUp.y0, strfRt.x0 + strfRt.w, strfDn.y0 + strfDn.h) then
				-- Handled per-frame by active touch inside each strafe pad
				handledIds[t.id] = true
			elseif (not anyImGuiItemHovered) and (not state.aimFinger)
				and inRect(t.startX, t.startY, screenW * 0.34, 104 * s, screenW - 100 * s, screenH - 156 * s) then
				state.aimFinger = t.id
				state.aimStartX = t.startX
				state.aimStartY = t.startY
				state.aimLastX = t.startX
				state.aimLastY = t.startY
				state.aimEngaged = false
				handledIds[t.id] = true
			end
		end
	end

	-- ── Zone 1A: Left-Hand Throttle Rail, Range Pill & Detent Pill ───────────
	local thrFwd = 0.0
	local scThr = (player.GetSupercruiseThrottle and player:GetSupercruiseThrottle()) or 0.0
	local maxFwd, maxRev, expFwd = getSpeedRange(player, gearDown)
	local cruiseSpd = (player.GetCruiseSpeed and player:GetCruiseSpeed()) or 0.0
	local rangeLabel = inSupercruise and "SC"
		or (isRawMode and "RAW")
		or (gearDown and "GR 100")
		or (state.thrRangeIdx == RANGE_2500 and "2.5k")
		or "500"

	drawPill(
		Vector2(rangeRect.x0, rangeRect.y0), Vector2(rangeRect.w, rangeRect.h),
		rangeLabel,
		isRawMode and Color(82, 56, 22, 195) or (gearDown and not inSupercruise and Color(26, 78, 86, 195) or Color(22, 46, 72, 190)),
		isRawMode and Color(240, 180, 90, 220) or (gearDown and not inSupercruise and Color(110, 230, 220, 220) or Color(100, 185, 245, 200)),
		Color(235, 245, 255, 245),
		btnFont, rPill, bThick
	)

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
		elseif isRawMode then
			local v = frac * 2.0 - 1.0
			if math.abs(v) < 0.08 then v = 0.0 end
			state.throttleVal = v
		else
			local tgtSpd = fracToTargetSpeed(frac, maxFwd, maxRev, expFwd)
			cruiseSpd = tgtSpd
			if player.SetCruiseSpeed then
				player:SetCruiseSpeed(tgtSpd)
			end
		end
	elseif isRawMode then
		state.throttleVal = 0.0
	end
	if isRawMode then
		thrFwd = state.throttleVal
	end

	ui.addRectFilled(Vector2(railX0, railY0), Vector2(railX1, railY1), Color(12, 20, 32, 135), rPill, ui.RoundCornersAll)
	ui.addRect(Vector2(railX0, railY0), Vector2(railX1, railY1), Color(80, 125, 175, 175), rPill, ui.RoundCornersAll, bThick)

	if inSupercruise then
		local bzY0 = railY1 - railH * 0.80
		local bzY1 = railY1 - railH * 0.70
		ui.addRectFilled(Vector2(railX0 + 2 * s, bzY0), Vector2(railX1 - 2 * s, bzY1), Color(35, 165, 255, 110), 4 * s, ui.RoundCornersAll)
		ui.addLine(Vector2(railX0 - 2 * s, railY1 - railH * 0.75), Vector2(railX1 + 2 * s, railY1 - railH * 0.75), Color(120, 230, 255, 240), 2.0 * s)
		local knobY = railY1 - railH * clamp(scThr, 0.0, 1.0)
		ui.addRectFilled(Vector2(railX0 - 3 * s, knobY - 9 * s), Vector2(railX1 + 3 * s, knobY + 9 * s), Color(90, 200, 255, 235), 5 * s, ui.RoundCornersAll)
		ui.addStyledText(Vector2(railX1 + 10 * s, knobY), ui.anchor.left, ui.anchor.center, string.format("%d%%", math.floor(scThr * 100 + 0.5)), Color(145, 230, 255, 240), btnFont)
	elseif isRawMode then
		local midY = railY0 + railH * 0.5
		local frac = (clamp(state.throttleVal, -1.0, 1.0) + 1.0) * 0.5
		local knobY = railY1 - railH * frac
		if state.throttleVal > 0.01 then
			ui.addRectFilled(Vector2(railX0 + 4 * s, knobY), Vector2(railX1 - 4 * s, midY), Color(55, 175, 255, 130), 3 * s, ui.RoundCornersAll)
		elseif state.throttleVal < -0.01 then
			ui.addRectFilled(Vector2(railX0 + 4 * s, midY), Vector2(railX1 - 4 * s, knobY), Color(255, 145, 65, 130), 3 * s, ui.RoundCornersAll)
		end
		ui.addLine(Vector2(railX0 + 2 * s, midY), Vector2(railX1 - 2 * s, midY), Color(220, 205, 180, 180), 1.5 * s)
		local knobCol = (state.throttleVal > 0.01) and Color(90, 200, 255, 235) or ((state.throttleVal < -0.01) and Color(255, 155, 80, 235) or Color(225, 210, 185, 215))
		ui.addRectFilled(Vector2(railX0 - 3 * s, knobY - 9 * s), Vector2(railX1 + 3 * s, knobY + 9 * s), knobCol, 5 * s, ui.RoundCornersAll)
	else
		local zeroY = railY1 - railH * ZERO_FRAC
		local knobFrac = targetSpeedToFrac(cruiseSpd, maxFwd, maxRev, expFwd)
		local knobY = railY1 - railH * knobFrac
		if cruiseSpd > 0.5 then
			ui.addRectFilled(Vector2(railX0 + 4 * s, knobY), Vector2(railX1 - 4 * s, zeroY), Color(45, 165, 255, 135), 3 * s, ui.RoundCornersAll)
		elseif cruiseSpd < -0.5 then
			ui.addRectFilled(Vector2(railX0 + 4 * s, zeroY), Vector2(railX1 - 4 * s, knobY), Color(255, 145, 65, 135), 3 * s, ui.RoundCornersAll)
		end
		ui.addLine(Vector2(railX0 - 2 * s, zeroY), Vector2(railX1 + 2 * s, zeroY), Color(195, 220, 245, 220), 2.0 * s)
		local knobCol = (cruiseSpd > 0.5) and Color(90, 205, 255, 240)
			or ((cruiseSpd < -0.5) and Color(255, 155, 80, 240) or Color(205, 220, 235, 215))
		ui.addRectFilled(Vector2(railX0 - 3 * s, knobY - 10 * s), Vector2(railX1 + 3 * s, knobY + 10 * s), knobCol, 5 * s, ui.RoundCornersAll)
		local spdLabel = formatSpeedShort(cruiseSpd)
		local spdCol = (cruiseSpd > 0.5) and Color(150, 230, 255, 250) or ((cruiseSpd < -0.5) and Color(255, 195, 135, 250) or Color(215, 225, 235, 220))
		ui.addStyledText(Vector2(railX1 + 10 * s, knobY), ui.anchor.left, ui.anchor.center, spdLabel, spdCol, btnFont)
	end

	drawPill(
		Vector2(zeroRect.x0, zeroRect.y0), Vector2(zeroRect.w, zeroRect.h),
		inSupercruise and "75%" or "0",
		inSupercruise and Color(24, 68, 108, 195) or Color(32, 42, 60, 190),
		inSupercruise and Color(110, 215, 255, 220) or Color(145, 170, 205, 200),
		Color(235, 245, 255, 245),
		btnFont, rPill, bThick
	)

	-- ── Zone 1B: Context Strafe Pad (Gear Down / Landed / STRF) ─────────────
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

	-- ── Zone 2: Right-Thumb Direct-Drag Aiming ──────────────────────────────
	if state.aimFinger and curById[state.aimFinger] then
		local t = curById[state.aimFinger]
		if not state.aimEngaged then
			local dx0 = t.x - state.aimStartX
			local dy0 = t.y - state.aimStartY
			if math.sqrt(dx0 * dx0 + dy0 * dy0) >= 6.0 * s then
				state.aimEngaged = true
				if player.SetTouchAimActive then
					player:SetTouchAimActive(true)
				end
				if player.AddTouchAimDelta then
					player:AddTouchAimDelta(dx0 / screenH, dy0 / screenH)
				end
				state.aimLastX = t.x
				state.aimLastY = t.y
			end
		else
			local ddx = t.x - state.aimLastX
			local ddy = t.y - state.aimLastY
			if (ddx ~= 0.0 or ddy ~= 0.0) and player.AddTouchAimDelta then
				player:AddTouchAimDelta(ddx / screenH, ddy / screenH)
			end
			state.aimLastX = t.x
			state.aimLastY = t.y
		end
		-- Subtle active thumb feedback ring
		if state.aimEngaged then
			ui.addCircle(Vector2(t.x, t.y), 24 * s, Color(110, 210, 255, 115), 24, 1.5 * s)
		end
	else
		-- Faint idle crosshair hint so the right aiming zone reads naturally
		local aimHint = Vector2(screenW * 0.72, screenH * 0.56)
		ui.addCircle(aimHint, 38 * s, Color(120, 185, 235, 45), 28, 1.5 * s)
		ui.addLine(aimHint + Vector2(-8 * s, 0), aimHint + Vector2(8 * s, 0), Color(120, 185, 235, 50), 1.5 * s)
		ui.addLine(aimHint + Vector2(0, -8 * s), aimHint + Vector2(0, 8 * s), Color(120, 185, 235, 50), 1.5 * s)
	end

	-- ── Compact < R / R > Roll Buttons ───────────────────────────────────────
	local roll = 0.0
	local function checkRoll(r, label)
		local held = false
		for _, t in ipairs(touches) do
			if inRect(t.x, t.y, r.x0, r.y0, r.x0 + r.w, r.y0 + r.h) then
				held = true
				break
			end
		end
		drawPill(
			Vector2(r.x0, r.y0), Vector2(r.w, r.h), label,
			held and Color(55, 155, 220, 225) or Color(20, 34, 52, 165),
			Color(115, 200, 245, held and 255 or 165),
			Color(235, 245, 255, 245),
			btnFont, rPill, bThick
		)
		return held
	end
	if checkRoll(rollLRect, "< R") then roll = 1.0 end
	if checkRoll(rollRRect, "R >") then roll = -1.0 end

	-- ── Zone 3: Outer-Right Action Column ────────────────────────────────────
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
			Vector2(mslRect.x0, mslRect.y0), Vector2(mslRect.w, mslRect.h), "MSL",
			Color(78, 52, 22, 175), Color(240, 175, 85, 190), Color(255, 235, 195, 245),
			btnFont, rPill, bThick
		)
		drawPill(
			Vector2(bstRect.x0, bstRect.y0), Vector2(bstRect.w, bstRect.h), "BOOST",
			boostHeld and Color(35, 165, 215, 235) or Color(20, 75, 108, 185),
			Color(115, 235, 255, boostHeld and 255 or 195), Color(240, 250, 255, 250),
			btnFont, rPill, bThick
		)
		drawPill(
			Vector2(fireRect.x0, fireRect.y0), Vector2(fireRect.w, fireRect.h), "FIRE",
			fireHeld and Color(195, 45, 45, 235) or Color(115, 28, 32, 185),
			Color(255, 115, 105, fireHeld and 255 or 200), Color(255, 240, 240, 250),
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

	-- Push roll, strafe, RAW thrust, fire & boost into PlayerShipController
	if player.SetTouchFlightInput then
		player:SetTouchFlightInput(0.0, 0.0, roll, thrFwd, thrUp, thrLeft, fireHeld, boostHeld)
	end

	-- Clear released fingers AFTER pushing active inputs
	for _, oldT in ipairs(justUp) do
		if state.throttleFinger == oldT.id then
			state.throttleFinger = nil
			if isRawMode then
				state.throttleVal = 0.0
			end
		end
		if state.aimFinger == oldT.id then
			if state.aimEngaged and player.SetTouchAimActive then
				player:SetTouchAimActive(false)
			end
			state.aimFinger = nil
			state.aimEngaged = false
		end
		if state.fireFinger == oldT.id then state.fireFinger = nil end
		if state.boostFinger == oldT.id then state.boostFinger = nil end
		if state.sysFinger == oldT.id then
			if state.sysHoverIdx then
				triggerSysSector(player, state.sysHoverIdx)
				state.sysSticky = false
				state.sysCenter = nil
				state.sysHoverIdx = nil
			else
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
