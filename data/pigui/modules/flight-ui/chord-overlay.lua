-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt
--
-- Modifier-agnostic live hold-chord HUD overlay + global gamepad View/HUD
-- shortcut dispatcher + compact flight mode pills (LANDING OVERRIDE, HEADLOOK,
-- BOOST LATCH).

local Game = require 'Game'
local Input = require 'Input'
local Event = require 'Event'
local bindManager = require 'bind-manager'
local ui = require 'pigui'
local glyph = require 'pigui.libs.gamepad-glyphs'
local gameView = require 'pigui.views.game'
local Vector2 = _G.Vector2
local Color = _G.Color

local colors = ui.theme.colors
local sc = ui.theme.styleColors
local pionillium = ui.fonts.pionillium

-- Helper called by C++ BindFrameShiftDrive (Tap North) to initiate a hyperjump if a
-- distinct target is plotted, or an emergency hyperjump otherwise (never falls back to
-- Supercruise, which is dedicated to Hold North + D-Pad Down).
do
	local Player = require 'Player'
	function Player:TrySmartHyperjump()
		if self:IsDocked() or self:IsLanded() then
			return false
		end
		local Comms = require 'Comms'
		local target = self.GetHyperspaceTarget and self:GetHyperspaceTarget()
		local hasDistinctTarget = target and Game.system and not Game.system.path:IsSameSystem(target)
		if hasDistinctTarget then
			if self:CanHyperjumpTo(target) then
				self:HyperjumpTo(target)
				return true
			else
				Comms.ImportantMessage("HYPERJUMP FAILED: Target out of range or insufficient hyperdrive fuel.", "Flight Computer")
				ui.playSfx("Cancel")
				return false
			end
		end
		local engine = self.GetInstalledHyperdrive and self:GetInstalledHyperdrive() or nil
		if not engine then
			Comms.ImportantMessage("EMERGENCY JUMP FAILED: No hyperdrive installed.", "Flight Computer")
			ui.playSfx("Cancel")
			return false
		end
		if (engine.storedFuel or 0) <= 0.001 then
			Comms.ImportantMessage("EMERGENCY JUMP FAILED: Hyperdrive reservoir empty — transfer fuel via Info [F4].", "Flight Computer")
			ui.playSfx("Cancel")
			return false
		end
		self:EmergencyHyperjumpTo()
		return true
	end
end

-- Global View/HUD shortcut InputFrame (active in-game outside modal binding capture)
local navFrame = Input.CreateInputFrame("GamepadNavShortcuts", false)
local shortcutsBound = false

local function bindNavShortcuts()
	if shortcutsBound then return end
	shortcutsBound = true

	local function connect(id, fn)
		local act = Input.GetActionBinding(id)
		if act then
			navFrame:AddAction(act)
			act:OnPressed(fn)
		end
	end

	connect("BindOpenSectorMap", function()
		if not Game.player or (ui.optionsWindow and ui.optionsWindow.isOpen) then return end
		if Game.CurrentView() == "SectorView" then
			Game.SetView("WorldView")
		else
			Game.SetView("SectorView")
		end
	end)

	connect("BindOpenSystemMap", function()
		if not Game.player or (ui.optionsWindow and ui.optionsWindow.isOpen) then return end
		if Game.CurrentView() == "SystemView" then
			Game.SetView("WorldView")
		else
			if Game.CurrentView() == "SectorView" then
				Game.systemView:SetSystemSelectionMode("SELECTED_SYSTEM")
				Game.systemView:SetDisplayMode("Atlas")
			else
				Game.systemView:SetDisplayMode("Orrery")
			end
			Game.SetView("SystemView")
		end
	end)

	connect("BindOpenSurfaceOrScanner", function()
		if not Game.player or (ui.optionsWindow and ui.optionsWindow.isOpen) then return end
		if Game.CurrentView() == "SystemView" then
			Game.systemView:SetDisplayMode("Atlas")
		else
			Game.systemView:SetDisplayMode("Atlas")
			Game.SetView("SystemView")
		end
	end)

	connect("BindOpenInfoView", function()
		if not Game.player or (ui.optionsWindow and ui.optionsWindow.isOpen) then return end
		if Game.CurrentView() == "InfoView" then
			Game.SetView("WorldView")
		else
			Game.SetView("InfoView")
		end
	end)

	connect("BindOpenCommsOrStation", function()
		if not Game.player or (ui.optionsWindow and ui.optionsWindow.isOpen) then return end
		if Game.player:IsDocked() then
			if Game.CurrentView() == "StationView" then
				Game.SetView("WorldView")
			else
				Game.SetView("StationView")
			end
		else
			if Game.CurrentView() ~= "WorldView" then
				Game.SetView("WorldView")
			elseif gameView.leftSidebar then
				if gameView.leftSidebar:HasOpenModule() then
					gameView.leftSidebar:CloseAll()
				else
					if gameView.rightSidebar then gameView.rightSidebar:CloseAll() end
					local commsMod = nil
					for _, m in ipairs(gameView.leftSidebar.modules or {}) do
						if m.id == "comms" then commsMod = m break end
					end
					gameView.leftSidebar:OpenAndFocus(commsMod)
				end
			end
		end
	end)

	connect("BindSmartAutopilot", function()
		local player = Game.player
		if not player or Game.CurrentView() ~= "WorldView" or (ui.optionsWindow and ui.optionsWindow.isOpen) then
			return
		end
		if player:IsDocked() or player:IsLanded() then
			local okIns, Insurance = pcall(require, 'modules.Insurance.Insurance')
			if okIns and Insurance and Insurance.HasClaim and Insurance.HasClaim() then
				local Comms = require 'Comms'
				Comms.ImportantMessage("Launch denied: settle your open insurance claim at the Insurance & SAR office first.", "Flight Control")
				Game.SetView("StationView")
				local okSv, StationView = pcall(require, 'pigui.views.station-view')
				if okSv and StationView and StationView.SwitchTo then
					StationView:SwitchTo("insurance")
				end
				ui.playSfx("Cancel")
				return
			end
			Game.SetTimeAcceleration("1x")
			local AutoSave = require 'modules.AutoSave.AutoSave'
			AutoSave.Save()
			if player:IsLanded() then player:BlastOff() else player:Undock() end
			ui.playSfx("OK")
			return
		end
		if player.IsSupercruiseAssistActive and player:IsSupercruiseAssistActive() then
			player:SetSupercruiseAssist(false, false)
			ui.playSfx("Cancel")
			return
		end
		local aiCmd = player.GetCurrentAICommand and player:GetCurrentAICommand()
		if player:GetFlightControlState() == "CONTROL_AUTOPILOT" or aiCmd ~= nil then
			if player.CancelAI then player:CancelAI() end
			player:SetFlightControlState("CONTROL_FIXSPEED")
			ui.playSfx("Cancel")
			return
		end
		if (player["autopilot_cap"] or 0) < 1 then
			local lc = require 'Lang'.GetResource("core")
			Game.AddCommsLogLine(lc.NO_AUTOPILOT_INSTALLED)
			ui.playSfx("Cancel")
			return
		end
		local inSC = (player.IsSupercruiseActive and player:IsSupercruiseActive())
			or (player.IsSupercruiseCharging and player:IsSupercruiseCharging())
		local target = player:GetNavTarget()
		if target then
			if target:IsStation() then
				ui.engageAutopilotTo(target, "dock", function(p, t) p:AIDockWith(t) end)
			elseif target:IsShip() then
				ui.engageAutopilotTo(target, "flyto", function(p, t) p:AIFlyTo(t) end)
			elseif target.GetSystemBody and target:GetSystemBody() then
				local sb = target:GetSystemBody()
				if target:isa("Planet") and sb.superType == "ROCKY_PLANET" and target == player.frameBody and not inSC and target:DistanceTo(player) < sb.radius * 4 then
					player:SetFlightControlState("CONTROL_AUTOPILOT")
					player:AILand(target)
					ui.playSfx("OK")
				else
					ui.engageAutopilotTo(target, "orbit", function(p, t) p:AIEnterLowOrbit(t) end)
				end
			else
				ui.engageAutopilotTo(target, "flyto", function(p, t) p:AIFlyTo(t) end)
			end
		elseif not inSC and player.frameBody and player.frameBody:isa("Planet")
			and player.frameBody.GetSystemBody and player.frameBody:GetSystemBody().superType == "ROCKY_PLANET" then
			player:SetFlightControlState("CONTROL_AUTOPILOT")
			player:AILand(player.frameBody)
			ui.playSfx("OK")
		else
			Game.AddCommsLogLine("Autopilot: No navigation target — open Right Sidebar (System Overview) to target a station or planet.")
			ui.playSfx("Cancel")
		end
	end)

	connect("BindTargetRadial", function()
		local player = Game.player
		if not player or Game.CurrentView() ~= "WorldView" or (ui.optionsWindow and ui.optionsWindow.isOpen) then
			return
		end
		if ui.isRadialMenuOpen and ui.isRadialMenuOpen() then return end
		local target = player:GetNavTarget() or player:GetCombatTarget() or player.frameBody
		if not target then
			Game.AddCommsLogLine("No target selected — open Right Sidebar (System Overview) to pick a station or body.")
			ui.playSfx("Cancel")
			return
		end
		local okGn, gn = pcall(require, 'pigui.libs.gamepad-nav')
		local isPad = okGn and gn and gn.isGamepadActive()
		local pos = isPad and Vector2(ui.screenWidth * 0.5, ui.screenHeight * 0.5) or ui.getMousePos()
		ui.openDefaultRadialMenu("game", target, pos, Input.GetActionBinding("BindTargetRadial"), isPad)
	end)

	connect("BindToggleShipInternals", function()
		if not Game.player then return end
		local ok, mod = pcall(require, 'pigui.modules.ship-internals-window')
		if ok and mod and mod.toggle then
			mod.toggle()
		end
	end)

	connect("BindOpenGameMenu", function()
		if ui.optionsWindow then
			ui.optionsWindow:changeState()
		end
	end)

	connect("BindFocusLeftSidebar", function()
		if not Game.player or Game.CurrentView() ~= "WorldView" or not gameView.leftSidebar then return end
		if gameView.leftSidebar:HasOpenModule() then
			gameView.leftSidebar:CloseAll()
		else
			if gameView.rightSidebar then gameView.rightSidebar:CloseAll() end
			gameView.leftSidebar:OpenAndFocus()
		end
	end)

	connect("BindFocusRightSidebar", function()
		if not Game.player or Game.CurrentView() ~= "WorldView" or not gameView.rightSidebar then return end
		if gameView.rightSidebar:HasOpenModule() then
			gameView.rightSidebar:CloseAll()
		else
			if gameView.leftSidebar then gameView.leftSidebar:CloseAll() end
			gameView.rightSidebar:OpenAndFocus()
		end
	end)
end

Event.Register("onGameStart", function()
	bindNavShortcuts()
	navFrame:AddToStack()
end)

Event.Register("onGameEnd", function()
	navFrame:RemoveFromStack()
end)

local SHORT_OVERLAY_LABELS = {
	BindTargetObject          = "Target Ahead",
	BindSublightBoostToggle   = "Sublight Boost",
	BindToggleHardpoints      = "Hardpoints",
	BindFrameShiftDrive       = "Hyperjump / Emerg.",
	BindToggleSupercruise     = "Supercruise",
	BindToggleTransponder     = "Transponder",
	BindToggleRotationDamping = "Rot. Damping",
	BindToggleLandingGear     = "Landing Gear",
	BindRadarZoomIn           = "Radar Zoom In",
	BindRadarZoomOut          = "Radar Zoom Out",
	BindTargetRadial          = "Target Radial",
	BindCycleSubsystemsNext   = "Next Subsystem",
	BindCycleTargetsNext      = "Next Target",
	BindCycleHostiles         = "Next Hostile",
	BindDiscoveryScan         = "Discovery Scan",
	BindOpenSurfaceOrScanner  = "Tree / Scanner",
	BindToggleHudMode         = "Toggle HUD",
	BindCycleCameraMode       = "Cycle Camera",
}

local function labelForAction(actionId)
	if not actionId or actionId == "" then return "" end
	local player = Game.player
	if player then
		if actionId == "BindSmartAutopilot" then
			if player:IsDocked() then return "Undock" end
			if player:IsLanded() then return "Launch" end
			local aiCmd = player.GetCurrentAICommand and player:GetCurrentAICommand()
			if (player.IsSupercruiseAssistActive and player:IsSupercruiseAssistActive())
				or player:GetFlightControlState() == "CONTROL_AUTOPILOT"
				or aiCmd ~= nil then
				return "Cancel Autopilot"
			end
			local nav = player:GetNavTarget()
			if nav and nav:IsStation() then return "Auto-Dock" end
			return "Smart Autopilot"
		elseif actionId == "BindOpenCommsOrStation" then
			return player:IsDocked() and "Station Services" or "Comms Log"
		elseif actionId == "BindThrottleZeroOr75" then
			return (player.IsSupercruiseActive and player:IsSupercruiseActive()) and "Throttle 75%" or "Throttle 0%"
		elseif actionId == "BindFrameShiftDrive" then
			if player.IsHyperspaceActive and player:IsHyperspaceActive() then
				return "Abort Hyperjump"
			end
			local target = player.GetHyperspaceTarget and player:GetHyperspaceTarget()
			if target and Game.system and not Game.system.path:IsSameSystem(target) then
				return "Hyperjump"
			end
			return "Emergency Jump"
		end
	end
	if SHORT_OVERLAY_LABELS[actionId] then
		return SHORT_OVERLAY_LABELS[actionId]
	end
	local suffix = ""
	local base = actionId
	if string.sub(actionId, -1) == "+" then
		base = string.sub(actionId, 1, -2)
		suffix = " +"
	elseif string.sub(actionId, -1) == "-" then
		base = string.sub(actionId, 1, -2)
		suffix = " -"
	end
	local loc = bindManager.localizeBindingId(base)
	if loc and loc ~= "" then
		return loc .. suffix
	end
	local clean = base:gsub("^Bind", ""):gsub("([a-z])([A-Z])", "%1 %2")
	return clean .. suffix
end

local function drawSlotPill(pos, w, h, buttonId, extraModId, label, highlighted, alpha)
	local bg = highlighted and Color(40, 130, 195, math.floor(235 * alpha)) or Color(16, 22, 30, math.floor(225 * alpha))
	local border = highlighted and Color(110, 230, 255, math.floor(255 * alpha)) or Color(70, 150, 210, math.floor(190 * alpha))
	local fg = Color(235, 244, 252, math.floor(250 * alpha))
	local accent = highlighted and Color(255, 220, 90, math.floor(255 * alpha)) or Color(85, 215, 255, math.floor(255 * alpha))

	ui.addRectFilled(pos, pos + Vector2(w, h), bg, 4, ui.RoundCornersAll)
	ui.addRect(pos, pos + Vector2(w, h), border, 4, ui.RoundCornersAll, highlighted and 2.0 or 1.2)

	local gSz = h - 10
	local gX = pos.x + 7
	if extraModId then
		local used = glyph.drawChord(Vector2(gX, pos.y + 5), gSz, { extraModId, buttonId }, fg, accent)
		gX = gX + used + 8
	else
		glyph.draw(Vector2(gX, pos.y + 5), gSz, buttonId, fg, accent)
		gX = gX + gSz + 8
	end

	local txtFont = { name = "pionillium", size = pionillium.small.size }
	ui.withClipRect(Vector2(gX, pos.y), Vector2(pos.x + w - 6, pos.y + h), function()
		ui.addStyledText(Vector2(gX, pos.y + h * 0.5), ui.anchor.left, ui.anchor.center, label, fg, txtFont)
	end)
end

local overlayFlags = ui.WindowFlags {
	"NoDecoration", "NoMove", "NoSavedSettings", "NoFocusOnAppearing",
	"NoBringToFrontOnFocus", "NoInputs", "NoNav", "NoBackground"
}

local function drawFlightModePills()
	local player = Game.player
	if not player or Game.InHyperspace() then return end
	if Game.CurrentView() ~= "WorldView" or not ui.shouldDrawUI() then return end

	local pills = {}
	if player.IsLandingOverrideActive and player:IsLandingOverrideActive() then
		table.insert(pills, { text = "LANDING OVERRIDE", col = Color(255, 195, 65, 240) })
	end
	if player.IsPadHeadlookActive and player:IsPadHeadlookActive() then
		table.insert(pills, { text = "HEADLOOK", col = Color(95, 220, 255, 240) })
	end
	if player.IsBoostLatched and player:IsBoostLatched() then
		table.insert(pills, { text = "BOOST LATCH", col = Color(255, 120, 65, 245) })
	end
	if #pills == 0 then return end

	local font = { name = "orbiteer", size = ui.rescaleUI(13) }
	local y = ui.screenHeight * 0.72
	local gap = ui.rescaleUI(8)
	local totalW = 0
	local widths = {}
	for i, p in ipairs(pills) do
		local w = ui.calcTextSize(p.text, font).x + ui.rescaleUI(18)
		widths[i] = w
		totalW = totalW + w + (i > 1 and gap or 0)
	end

	local x = (ui.screenWidth - totalW) * 0.5
	local h = font.size + ui.rescaleUI(10)
	for i, p in ipairs(pills) do
		local tl = Vector2(x, y)
		local br = Vector2(x + widths[i], y + h)
		ui.addRectFilled(tl, br, Color(14, 18, 24, 210), 4, ui.RoundCornersAll)
		ui.addRect(tl, br, p.col, 4, ui.RoundCornersAll, 1.4)
		ui.addStyledText(Vector2(x + widths[i] * 0.5, y + h * 0.5), ui.anchor.center, ui.anchor.center, p.text, p.col, font)
		x = x + widths[i] + gap
	end
end

local function drawHoldChordOverlay()
	if ui.isGamepadNavEnabled and ui.isGamepadNavEnabled() then return end
	local info = Input.GetHeldChordInfo and Input.GetHeldChordInfo()
	if not info or not info.slots or #info.slots == 0 then return end

	local delay = info.delay or 2.0
	if info.holdDuration < delay then return end

	local alpha = math.clamp((info.holdDuration - delay) / 0.12, 0.0, 1.0)
	local lastFired = Input.GetLastChordFired and Input.GetLastChordFired()
	local flashId = (lastFired and lastFired.age <= 0.18) and lastFired.actionId or nil

	-- Bucket slots dynamically: fixed anatomical L2/R2 triggers, L1/R1 bumpers, d-pad cross, and overflow
	local slotL2, slotR2, slotL1, slotR1 = nil, nil, nil, nil
	local dpad = {}
	local overflow = {}

	local txtFont = { name = "pionillium", size = pionillium.small.size }
	local slotH = ui.rescaleUI(34)
	local gSz = slotH - 10
	local maxNeededW = ui.rescaleUI(210)

	for _, slot in ipairs(info.slots) do
		local lbl = labelForAction(slot.actionId)
		slot._label = lbl
		local extraW = slot.extraModifier and (gSz * 1.45) or 0
		local neededW = 7 + gSz + extraW + 8 + ui.calcTextSize(lbl, txtFont).x + 12
		if neededW > maxNeededW then maxNeededW = neededW end

		if slot.activator == "PadDpadUp" or slot.activator == "PadDpadDown"
			or slot.activator == "PadDpadLeft" or slot.activator == "PadDpadRight" then
			table.insert(dpad, slot)
		elseif slot.activator == "PadL2" then
			slotL2 = slot
		elseif slot.activator == "PadR2" then
			slotR2 = slot
		elseif slot.activator == "PadL1" then
			slotL1 = slot
		elseif slot.activator == "PadR1" then
			slotR1 = slot
		else
			table.insert(overflow, slot)
		end
	end

	local slotW = math.clamp(maxNeededW, ui.rescaleUI(210), ui.rescaleUI(300))
	local gap = ui.rescaleUI(10)
	local centerGap = ui.rescaleUI(72)
	local pad = ui.rescaleUI(16)
	local headerH = ui.rescaleUI(42)

	local hasTriggerRow = (slotL2 ~= nil) or (slotR2 ~= nil)
	local hasBumperRow = (slotL1 ~= nil) or (slotR1 ~= nil)
	local hasDpad = #dpad > 0
	local hasOverflow = #overflow > 0

	local hSz = ui.rescaleUI(30)
	local headerFont = { name = "orbiteer", size = ui.rescaleUI(16) }
	local tapFont = { name = "pionillium", size = pionillium.medlarge.size }
	local headerTxt = "HOLD"
	local headerTW = ui.calcTextSize(headerTxt, headerFont).x
	local tapLabel = (info.tapActionId and info.tapActionId ~= "") and labelForAction(info.tapActionId) or nil
	local sepTxt = "  |  "
	local tapPrefix = "TAP: "
	local sepW = tapLabel and ui.calcTextSize(sepTxt, tapFont).x or 0
	local tapPrefixW = tapLabel and ui.calcTextSize(tapPrefix, tapFont).x or 0
	local tapLabelW = tapLabel and ui.calcTextSize(tapLabel, tapFont).x or 0
	local headerTotalW = hSz + 10 + headerTW + (tapLabel and (sepW + tapPrefixW + tapLabelW) or 0)

	local panelW = math.max(slotW * 2 + centerGap + pad * 2, headerTotalW + pad * 2)
	local panelH = headerH + pad * 2
	if hasTriggerRow then panelH = panelH + slotH + gap end
	if hasBumperRow then panelH = panelH + slotH + gap end
	if hasTriggerRow or hasBumperRow then panelH = panelH + gap * 0.5 end
	if hasDpad then panelH = panelH + slotH * 3 + gap * 2 end
	if hasOverflow then
		local rows = math.ceil(#overflow / 2)
		panelH = panelH + gap * 1.5 + rows * (slotH + gap)
	end

	local cx = ui.screenWidth * 0.5
	local cy = ui.screenHeight * 0.5
	local leftX = cx - centerGap * 0.5 - slotW
	local rightX = cx + centerGap * 0.5
	local tl = Vector2(cx - panelW * 0.5, cy - panelH * 0.5)
	local br = tl + Vector2(panelW, panelH)

	ui.addRectFilled(tl, br, Color(10, 14, 20, math.floor(220 * alpha)), 8, ui.RoundCornersAll)
	ui.addRect(tl, br, Color(72, 195, 255, math.floor(220 * alpha)), 8, ui.RoundCornersAll, 1.8)

	local fg = Color(238, 245, 252, math.floor(250 * alpha))
	local accent = Color(72, 210, 255, math.floor(255 * alpha))
	local tapGold = Color(255, 215, 110, math.floor(255 * alpha))
	local divCol = Color(72, 195, 255, math.floor(110 * alpha))

	-- Header: held modifier positional glyph + HOLD  |  TAP: <solo action>
	local hCenterY = tl.y + pad + headerH * 0.5 - 4
	local hStartX = cx - headerTotalW * 0.5
	glyph.draw(Vector2(hStartX, hCenterY - hSz * 0.5), hSz, info.modifier, fg, accent)
	local hx = hStartX + hSz + 10
	ui.addStyledText(Vector2(hx, hCenterY), ui.anchor.left, ui.anchor.center, headerTxt, accent, headerFont)
	if tapLabel then
		hx = hx + headerTW
		ui.addStyledText(Vector2(hx, hCenterY), ui.anchor.left, ui.anchor.center, sepTxt, divCol, tapFont)
		hx = hx + sepW
		ui.addStyledText(Vector2(hx, hCenterY), ui.anchor.left, ui.anchor.center, tapPrefix, tapGold, tapFont)
		hx = hx + tapPrefixW
		ui.addStyledText(Vector2(hx, hCenterY), ui.anchor.left, ui.anchor.center, tapLabel, fg, tapFont)
	end

	local divY = tl.y + pad + headerH - 6
	ui.addLine(Vector2(tl.x + pad, divY), Vector2(br.x - pad, divY), divCol, 1.0)

	local y = tl.y + pad + headerH

	-- Fixed anatomical Triggers row (L2 always left, R2 always right)
	if hasTriggerRow then
		if slotL2 then
			drawSlotPill(Vector2(leftX, y), slotW, slotH, slotL2.activator, slotL2.extraModifier, slotL2._label, flashId == slotL2.actionId, alpha)
		end
		if slotR2 then
			drawSlotPill(Vector2(rightX, y), slotW, slotH, slotR2.activator, slotR2.extraModifier, slotR2._label, flashId == slotR2.actionId, alpha)
		end
		y = y + slotH + gap
	end

	-- Fixed anatomical Bumpers row (L1 always left, R1 always right)
	if hasBumperRow then
		if slotL1 then
			drawSlotPill(Vector2(leftX, y), slotW, slotH, slotL1.activator, slotL1.extraModifier, slotL1._label, flashId == slotL1.actionId, alpha)
		end
		if slotR1 then
			drawSlotPill(Vector2(rightX, y), slotW, slotH, slotR1.activator, slotR1.extraModifier, slotR1._label, flashId == slotR1.actionId, alpha)
		end
		y = y + slotH + gap
	end

	if hasTriggerRow or hasBumperRow then
		y = y + gap * 0.5
	end

	-- D-Pad Cross region
	if hasDpad then
		local midY = y + slotH + gap
		-- Center mini cross glyph
		glyph.draw(Vector2(cx - 24, midY + (slotH - 48) * 0.5), 48, "PadDpadNone", Color(160, 195, 225, math.floor(210 * alpha)), accent)
		for _, slot in ipairs(dpad) do
			local p
			if slot.activator == "PadDpadUp" then
				p = Vector2(cx - slotW * 0.5, y)
			elseif slot.activator == "PadDpadDown" then
				p = Vector2(cx - slotW * 0.5, y + (slotH + gap) * 2)
			elseif slot.activator == "PadDpadLeft" then
				p = Vector2(leftX, midY)
			else
				p = Vector2(rightX, midY)
			end
			drawSlotPill(p, slotW, slotH, slot.activator, slot.extraModifier, slot._label, flashId == slot.actionId, alpha)
		end
		y = y + slotH * 3 + gap * 2
	end

	-- Overflow row (every remapped non-DPad/non-shoulder/3-button chord)
	if hasOverflow then
		y = y + gap * 1.0
		local cols = 2
		local oW = slotW
		local rowW = cols * oW + gap
		local startX = cx - rowW * 0.5
		for i, slot in ipairs(overflow) do
			local col = (i - 1) % cols
			local row = math.floor((i - 1) / cols)
			local p = Vector2(startX + col * (oW + gap), y + row * (slotH + gap))
			drawSlotPill(p, oW, slotH, slot.activator, slot.extraModifier, slot._label, flashId == slot.actionId, alpha)
		end
	end
end

local function drawChordOverlayModule()
	if ui.optionsWindow and ui.optionsWindow.isOpen then return end
	ui.setNextWindowPos(Vector2(0, 0), "Always")
	ui.setNextWindowSize(Vector2(ui.screenWidth, ui.screenHeight), "Always")
	ui.window("##ChordOverlayLayer", overlayFlags, function()
		drawFlightModePills()
		drawHoldChordOverlay()
	end)
end

gameView.registerModule("chord-overlay", {
	showInHyperspace = true,
	draw = function()
		drawChordOverlayModule()
	end
})

return {
	bindNavShortcuts = bindNavShortcuts,
}
