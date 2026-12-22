-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game = require 'Game'
local Event = require 'Event'
local Comms = require 'Comms'
local bindManager = require 'bind-manager'
local AutoSave    = require 'modules.AutoSave.AutoSave'

local Lang = require 'Lang'
local lui = Lang.GetResource("ui-core");

local ui = require 'pigui'
local Vector2 = _G.Vector2
local lc = Lang.GetResource("core");
local colors = ui.theme.colors

local player = nil
local lastDockedTime = -10
local icons = ui.theme.icons

local mainButtonSize = ui.theme.styles.MainButtonSize
local smallButtonSize = ui.theme.styles.SmallButtonSize
local smallButtonPadding = ui.theme.styles.InlineIconPadding
local semi_transp = ui.theme.buttonColors.transparent

local bindings = {
	limiter = bindManager.registerAction('BindToggleSpeedLimiter'),
}

local function button_hyperspace()
	local disabled = false
	local shown = true
	local emergencyMode = false
	local legal = player:IsHyperjumpAllowed()
	local targetpath = player:GetHyperspaceTarget()
	local cooldown = player.GetSupercruiseCooldown and player:GetSupercruiseCooldown() or 0
	local engine = player.GetInstalledHyperdrive and player:GetInstalledHyperdrive() or nil
	local hasDistinctTarget = targetpath and Game.system and not Game.system.path:IsSameSystem(targetpath)

	if player:IsHyperspaceActive() then
		shown = true
	elseif hasDistinctTarget and player:CanHyperjumpTo(targetpath) then
		if player:IsDocked() or player:IsLanded() or cooldown > 0.05 then
			disabled = true
		end
	elseif engine and not player:IsDocked() and not player:IsLanded() and not hasDistinctTarget then
		emergencyMode = true
		if cooldown > 0.05 or (engine.storedFuel or 0) <= 0.001 then
			disabled = true
		end
	else
		shown = false
	end

	if not shown then return false end

	if disabled then
		local tip
		if cooldown > 0.05 then
			tip = string.format("FSD Cooldown Active (%.1fs)", cooldown)
		elseif emergencyMode and (not engine or (engine.storedFuel or 0) <= 0.001) then
			tip = "Emergency Jump [F7] — Hyperdrive reservoir empty (transfer fuel via Info [F4])"
		else
			tip = lui.HUD_BUTTON_HYPERDRIVE_DISABLED
		end
		ui.mainMenuButton(icons.hyperspace, tip, ui.theme.buttonColors.disabled)
		if emergencyMode and (not engine or (engine.storedFuel or 0) <= 0.001) and ui.noModifierHeld() and ui.isKeyReleased(ui.keys.f7) then
			Comms.ImportantMessage("EMERGENCY JUMP FAILED: Hyperdrive reservoir empty — transfer fuel via Info [F4].", "Flight Computer")
		end
	else
		local icon = icons.hyperspace_off
		local tooltip = lui.HUD_BUTTON_INITIATE_ILLEGAL_HYPERJUMP
		if emergencyMode then
			icon = icons.hyperspace
			tooltip = "Emergency Hyperjump [F7] — Jump to aimed star (drops in Interstellar Space if out of range)"
		elseif legal then
			icon = icons.hyperspace
			tooltip = lui.HUD_BUTTON_INITIATE_HYPERJUMP
		end
		local blocker = (not emergencyMode) and player.GetHyperspaceTargetObscuredBy and player:GetHyperspaceTargetObscuredBy(targetpath)
		if blocker then
			tooltip = tooltip .. " — OBSCURED BY " .. blocker:GetLabel()
		end
		if ui.mainMenuButton(icon, tooltip) or (ui.noModifierHeld() and ui.isKeyReleased(ui.keys.f7)) then
			if player:IsHyperspaceActive() then
				player:AbortHyperjump()
			elseif emergencyMode then
				player:EmergencyHyperjumpTo()
			else
				player:HyperjumpTo(player:GetHyperspaceTarget())
			end
		end
	end
	return true
end

local function button_supercruise()
	if player:IsDocked() or player:IsLanded() then
		return false
	end
	local scActive = player:IsSupercruiseActive()
	local scCharging = player:IsSupercruiseCharging()
	local scStatus, scReason = player:GetSupercruiseStatus()
	local state = scActive or scCharging
	if scStatus ~= "READY" and not scActive and not scCharging then
		state = ui.theme.buttonColors.disabled
	end
	local tooltip = scActive and "Disengage Supercruise [J]" or ("Frameshift Drive Supercruise [J] — " .. (scReason or "FSD Ready"))
	if ui.mainMenuButton(icons.ManualControl or icons.hyperspace, tooltip .. "##fsd_supercruise", state) then
		player:ToggleSupercruise()
	end
	if player:HasSupercruiseAssist() then
		ui.sameLine()
		local assistActive = player:IsSupercruiseAssistActive()
		local level = player.GetSupercruiseAssistLevel and player:GetSupercruiseAssistLevel() or 1
		local assistLabel = (level >= 3 and "Autopilot Mk 4: Smart Cruise & Survey Orbit")
			or (level == 2 and "Autopilot Mk 3: Smart Cruise & Planetary Orbit")
			or "Supercruise Assist (Autopilot Mk 2)"
		local assistTip = assistActive and ("Disengage " .. assistLabel) or ("Engage " .. assistLabel)
		if ui.mainMenuButton(icons.autopilot_fly_to, assistTip .. "##sc_assist", assistActive) then
			player:ToggleSupercruiseAssist()
		end
	end
	return true
end

local function button_undock()
	local okIns, Insurance = pcall(require, 'modules.Insurance.Insurance')
	local hasClaim = okIns and Insurance and Insurance.HasClaim and Insurance.HasClaim()

	if player:IsLanded() then
		if hasClaim then
			local clicked = ui.mainMenuButton(icons.autopilot_blastoff, "Launch locked: settle open insurance claim at Insurance & SAR office", ui.theme.buttonColors.disabled)
			if clicked or (ui.noModifierHeld() and ui.isKeyReleased(ui.keys.f5)) then
				Comms.ImportantMessage("Launch denied: settle your open insurance claim at the Insurance & SAR office first.", "Flight Control")
				Game.SetView("StationView")
				local okSv, StationView = pcall(require, 'pigui.views.station-view')
				if okSv and StationView and StationView.SwitchTo then
					StationView:SwitchTo("insurance")
				end
			end
		elseif ui.mainMenuButton(icons.autopilot_blastoff, "Launch from Surface [F5] (or hold Thrust Up)") or (ui.noModifierHeld() and ui.isKeyReleased(ui.keys.f5)) then
			Game.SetTimeAcceleration("1x")
			AutoSave.Save()
			player:BlastOff()
		end
		return true
	elseif player:IsDocked() then
		if hasClaim then
			local clicked = ui.mainMenuButton(icons.autopilot_undock, "Undock locked: settle open insurance claim at Insurance & SAR office", ui.theme.buttonColors.disabled)
			if clicked or (ui.noModifierHeld() and ui.isKeyReleased(ui.keys.f5)) then
				Comms.ImportantMessage("Undock denied: settle your open insurance claim at the Insurance & SAR office first.", "Flight Control")
				Game.SetView("StationView")
				local okSv, StationView = pcall(require, 'pigui.views.station-view')
				if okSv and StationView and StationView.SwitchTo then
					StationView:SwitchTo("insurance")
				end
			end
		elseif ui.mainMenuButton(icons.autopilot_undock, lui.HUD_BUTTON_UNDOCK) or (ui.noModifierHeld() and ui.isKeyReleased(ui.keys.f5) and (Game.time - lastDockedTime >= 0.75)) then
			Game.SetTimeAcceleration("1x")
			AutoSave.Save()
			player:Undock()
		end
		return true
	end
	return false
end

local function button_land()
	if player:IsDocked() or player:IsLanded() or player:IsSupercruiseActive() or player:IsSupercruiseCharging() then
		return false
	end
	if (player["autopilot_cap"] or 0) < 1 then
		return false
	end
	local fb = player.frameBody
	if not fb or not fb:isa("Planet") then
		return false
	end
	local sb = fb.GetSystemBody and fb:GetSystemBody()
	if not sb or sb.superType ~= "ROCKY_PLANET" then
		return false
	end
	local isLanding = player.GetCurrentAICommand and (player:GetCurrentAICommand() == "CMD_LAND") or false
	local tip = isLanding
		and ("Cancel Auto-Land on " .. fb.label)
		or ("Autopilot: Land on " .. fb.label .. " (Nearest Surface)")
	if ui.mainMenuButton(icons.landing_gear_down, tip .. "##auto_land", isLanding) then
		if isLanding then
			player:CancelAI()
		else
			player:SetFlightControlState("CONTROL_AUTOPILOT")
			player:AILand(fb)
		end
		ui.playSfx("OK")
	end
	return true
end

local speed_limiter = (function()
	-- 'const'
	local ANIM_LENGTH = 15 -- frames
	local MAX_SPEED_LIMIT = 300000 -- km/s
	-- init at load / reset
	local speed_limit -- m/s, nil means limiter is off
	local anim_active
	local anim_width
	local init_frame
	-- init at first frame
	local max_width
	local min_width
	local anim_step

	local function runOpenLimiter()
		anim_width = min_width
		anim_active = true
	end

	local function runCloseLimiter()
		anim_width = max_width
		speed_limit = nil
		anim_active = true
	end

	local function reset()
		anim_active = false
		speed_limit = nil
		anim_width = 0
		init_frame = true -- to run first frame init
	end

	local function show()
		-- first frame init
		-- must be inside the ImGui frame to know the correct sizes
		if init_frame then
			local arrow_size = ui.getFrameHeight() -- square icon
			max_width = ui.calcTextSize(string.format("%.2f " .. lc.UNIT_KILOMETERS_PER_SECOND, MAX_SPEED_LIMIT)).x + ui.getItemSpacing().x + arrow_size * 2
			min_width = ui.getItemSpacing().x
			anim_step = (max_width - min_width) / ANIM_LENGTH
			init_frame = false
		end

		local toggle_limiter = not speed_limit ~= not player:GetSpeedLimit() -- convert to bool via not
		speed_limit = player:GetSpeedLimit()

		-- variant == nil means default variant
		local variant = not (speed_limit or anim_active) and ui.theme.buttonColors.disabled
		-- don't show tooltip during animation
		local tooltip = variant and bindings.limiter.tooltip or anim_active and "" or lui.TURN_OFF
		if ui.mainMenuButton(icons.speed_limiter, tooltip .. "##speed_limiter_toggle", variant) then
				bindings.limiter.action:SetPressed()
		end

		if toggle_limiter then
			if speed_limit then
				runOpenLimiter()
			else
				runCloseLimiter()
			end
		end

		-- animation open / close
		local full_width = max_width
		if anim_active then
			if speed_limit then
				if anim_width < max_width then
					anim_width = anim_width + anim_step
					full_width = anim_width
				else
					anim_active = false
				end
			else
				if anim_width > min_width then
					anim_width = anim_width - anim_step
					full_width = anim_width
				else
					anim_active = false
				end
			end
		end

		if not speed_limit and not anim_active then return end

		ui.sameLine()

		-- limiter display

		local cp = ui.getCursorScreenPos() + Vector2(0 - ui.getItemSpacing().x, 0)
		local full_height = mainButtonSize.y
		local txt_shift = full_height / 2 - ui.getFrameHeight() / 2
		ui.addRectFilled(cp, cp + Vector2(full_width, full_height), colors.Button, 0, ui.RoundCornersNone)
		if anim_active then
			ui.addRectFilled(cp + Vector2(0, txt_shift), cp + Vector2(full_width - ui.getItemSpacing().x, full_height - txt_shift), colors.lightBlackBackground, 0, ui.RoundCornersNone)
			ui.dummy(Vector2(full_width, 0))
		else
			-- because of this, the window became larger by <txt_shift> pixels from
			-- the bottom (but this is invisible and it sticks out of the bottom edge
			-- of the screen)
			ui.addCursorPos(Vector2(-ui.getItemSpacing().x, txt_shift))

			-- fixed width for drag
			local drag_width = full_width - ui.getItemSpacing().x
			ui.pushItemWidth(drag_width)

			local step = math.max(0.01, speed_limit / 1000 / 500)
			local value, changed
			ui.withStyleColors( {FrameBg = colors.uiBackground}, function()
				value, changed = ui.dragFloat("##speed_limiter_drag", speed_limit / 1000, step, 0.0, MAX_SPEED_LIMIT, "%.2f " .. lc.UNIT_KILOMETERS_PER_SECOND)
			end)
			if ui.isItemHovered() then
				ui.setTooltip(lc.SET_MAXIMUM_SPEED_LIMIT)
			end
			-- mouse wheel
			if ui.isItemHovered() then
				local wheel = ui.getMouseWheel()
				if wheel ~= 0 then
					local delta = wheel
					changed = true
					value = speed_limit / 1000 + delta * step * 5
				end
			end
			ui.popItemWidth()

			-- arrows
			if not ui.wantTextInput() then
				local tl = ui.getItemRect()
				local size = ui.getFrameHeight()
				ui.addIcon(tl, icons.time_backward_1x, colors.white, Vector2(size, size), ui.anchor.left, ui.anchor.top)
				ui.addIcon(tl + Vector2(drag_width, 0), icons.time_forward_1x, colors.white, Vector2(size, size), ui.anchor.right, ui.anchor.top)
			end

			-- apply value
			if changed then
				value = math.min(math.max(value, 0), MAX_SPEED_LIMIT) * 1000
				speed_limit = value
				player:SetSpeedLimit(value)
			end

			-- aux buttons
			local buttonVOffset = ui.getCursorPos().y - full_height - smallButtonSize.y - txt_shift
			ui.setCursorPos(Vector2(ui.getContentRegion().x - smallButtonSize.x * 3, buttonVOffset))

			ui.group(function()
				if ui.iconButton("##speed_limiter_set_zero", icons.frame_away, lui.SET_TO_ZERO, semi_transp, smallButtonSize, smallButtonPadding) then
					player:SetSpeedLimit(0)
				end
				ui.sameLine(0, 0)
				if ui.iconButton("##speed_limiter_set_current", icons.manual_flight, lui.SET_TO_CURRENT_VELOCITY, semi_transp, smallButtonSize, smallButtonPadding) then
					player:SetSpeedLimit(player:GetVelocity():length())
				end
				ui.sameLine(0, 0)
				if ui.iconButton("##speed_limiter_set_45dv", icons.deltav, lui.SET_TO_45PERCENT_OF_DELTAV, semi_transp, smallButtonSize, smallButtonPadding) then
					player:SetSpeedLimit(player:GetMaxDeltaV() * 0.45)
				end

			end)

		end
	end
	reset() -- reset vars on creation
	return { reset = reset, show = show }
end)()

local function displayAutoPilotWindow()
	if ui.optionsWindow.isOpen then return end
	player = Game.player
	local current_view = Game.CurrentView()
	local window_h = mainButtonSize.y + smallButtonSize.y + ui.getWindowPadding().y * 2
	local shift = smallButtonSize.y
	-- X starting position is the edge of the scanner display.
	local window_posx = ui.screenWidth/2 + ui.reticuleCircleRadius
	local window_posy = ui.screenHeight - window_h
	ui.setNextWindowPos(Vector2(window_posx, window_posy) , "Always")
	ui.window("AutoPilot", {"NoTitleBar", "NoResize", "NoFocusOnAppearing", "NoBringToFrontOnFocus", "NoSavedSettings", "AlwaysAutoResize", "NoNav"},
		function()
			if current_view == "WorldView" then
				ui.addCursorPos(Vector2(0, shift))
				if button_supercruise() then ui.sameLine() end
				if button_hyperspace() then ui.sameLine() end
				if button_undock() then ui.sameLine() end
				if button_land() then ui.sameLine() end
				if not player:IsSupercruiseActive() then
					speed_limiter.show()
				end
			end -- current_view == "WorldView"
		end)
end

ui.registerModule("world-view", { id = "autopilot-window", draw = displayAutoPilotWindow, debugReload = function() package.reimport() end })
Event.Register("onGameStart", function()
	lastDockedTime = -10
	speed_limiter.reset()
end)
Event.Register("onPlayerDocked", function()
	lastDockedTime = Game.time
end)

return {}
