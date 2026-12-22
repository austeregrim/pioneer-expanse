-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt
local Lang = require 'Lang'
local Engine = require 'Engine'
local Event = require 'Event'
local pigui = Engine.pigui
local Game = require 'Game'
local ui = require 'pigui.baseui'

local lc = Lang.GetResource("core")
local Vector2 = _G.Vector2

local radialMenu = {}
local defaultRadialMenuIconSize = ui.theme.styles.MainButtonSize.x
local defaultRadialMenuPadding = ui.theme.styles.MainButtonPadding

--
-- Function: ui.openRadialMenu
--
-- ui.openRadialMenu(id, target, mouse_button, size, actions, padding, pos, action_binding)
--
-- Show a radial menu
--
--
-- Example:
--
-- >
--
-- Parameters:
--
--   id - any value, the value with which the radialMenu function will subsequently be launched
--   target - object that will be passed as an argument to the procedure of the
--            selected action
--   mouse_button - imgui id of the mouse button that caused the radial menu to open.
--                  ignored, if action_binding is not nil
--   size - icon size
--   actions - array of type:
--       icon - id of the icon from the theme
--       tooltip - string
--       action - function of one argument (target)
--   padding - number
--   pos - position of the center of the radial menu, if it is nil, the mouse
--         position is taken
--   action_binding - LuaInputAction, the input action that brought up the menu.
--
-- Returns:
--
--   nil
--
function ui.openRadialMenu(id, target, mouse_button, size, actions, padding, pos, action_binding)
	ui.openPopup("##radialmenupopup")
	local openMousePos = ui.getMousePos()
	local rawPos = pos or openMousePos
	local clampedPos = Vector2(
		math.min(math.max(rawPos.x, size*3), ui.screenWidth - size*3),
		math.min(math.max(rawPos.y, size*3), ui.screenHeight - size*3)
	)
	radialMenu = {
		id = id,
		target = target,
		pos = clampedPos,
		openMousePos = openMousePos,
		posClamped = (clampedPos.x ~= rawPos.x or clampedPos.y ~= rawPos.y),
		size = size,
		iconSize = Vector2(size),
		actions = actions,
		padding = padding or 0,
		actionBinding = action_binding,
		sticky = (mouse_button < 0 and not action_binding),
	}
	-- ignore mouse button if input action passed
	radialMenu.mouseButton = action_binding and -1 or mouse_button
	if not action_binding and mouse_button >= 0 then
		ui.clearMouse()
	end
	pigui.DisableMouseFacing(true)
end

local hasAutopilotLevel = function(level)
	return (Game.player["autopilot_cap"] or 0) >= level
end

local radial_menu_actions_hyperspace_cloud = {
	{
		icon = ui.theme.icons.hyperspace,
		tooltip = lc.SET_HYPERSPACE_TARGET_TO_FOLLOW_THIS_DEPARTURE,
		action = function(target)
			local hypercloud_level = (Game.player["hypercloud_analyzer_cap"] or 0)
			local ship = not target:IsArrival() and target:GetShip()
			if hypercloud_level > 0 then
				-- implicitly drops second return value of GetHyperspaceDestination() when using this "and" construct
				local destPath = ship and ship:GetHyperspaceDestination()
				if destPath then
					local target = destPath:IsBodyPath() and destPath:GetSystemBody().nearestJumpable.path or destPath:SystemOnly()
					Game.player:SetHyperspaceTarget(target)
					Game.sectorView:ClearRoute()
					Game.sectorView:AddToRoute(target)
					-- FIXME: lazy-require here due to insufficient event handling around hyperjump route management.
					require 'pigui.modules.hyperjump-planner'.updateRouteList()
					Game.sectorView:SwitchToPath(target)
					ui.playSfx("OK")
				end
			else
				Game.AddCommsLogLine(lc.NO_HYPERCLOUD_ANALYZER_INSTALLED)
			end
		end

	}
}

local function engageAutopilotTo(target, mode, sublightFn)
	local player = Game.player
	if not hasAutopilotLevel(1) then
		Game.AddCommsLogLine(lc.NO_AUTOPILOT_INSTALLED)
		return
	end

	player:SetNavTarget(target)

	local inSC = (player.IsSupercruiseActive and player:IsSupercruiseActive())
		or (player.IsSupercruiseCharging and player:IsSupercruiseCharging())
	local hasSCAssist = player.HasSupercruiseAssist and player:HasSupercruiseAssist()
	local dist = target:DistanceTo(player)

	local useSCAssist = false
	if mode == "dock" then
		useSCAssist = inSC or (hasSCAssist and dist > 50000)
	elseif mode == "flyto" then
		useSCAssist = inSC or (hasSCAssist and dist > 100000)
	elseif mode == "orbit" then
		local sbody = target.GetSystemBody and target:GetSystemBody() or nil
		local orbThreshold = math.max(2500000, (sbody and sbody.radius or 0) * 6)
		useSCAssist = inSC or (hasSCAssist and dist > orbThreshold)
	end

	if useSCAssist then
		if not hasSCAssist then
			Game.AddCommsLogLine("Supercruise Assist requires Autopilot Mk 2+ (drop to normal space for sublight autopilot)")
			return
		end
		if player.CancelAI then
			player:CancelAI()
		end
		player:SetSupercruiseAssist(true, mode == "dock")
		ui.playSfx("OK")
	else
		if player.IsSupercruiseAssistActive and player:IsSupercruiseAssistActive() then
			player:SetSupercruiseAssist(false, false)
		end
		player:SetFlightControlState("CONTROL_AUTOPILOT")
		sublightFn(player, target)
		ui.playSfx("OK")
	end
end

local radial_menu_actions_station = {
	{
		icon=ui.theme.icons.comms, tooltip=lc.REQUEST_DOCKING_CLEARANCE,
		action=function(target)
			target:RequestDockingClearance(Game.player)
			-- TODO: play a negative sound if clearance is refused
			Game.player:SetNavTarget(target)
			ui.playSfx("OK")
		end
	},
	{
		icon=ui.theme.icons.autopilot_dock, tooltip=lc.AUTOPILOT_DOCK_WITH_STATION,
		action=function(target)
			engageAutopilotTo(target, "dock", function(p, t)
				p:AIDockWith(t)
			end)
		end
	},
}

local radial_menu_actions_ship = {
	{
		icon = ui.theme.icons.combattarget,
		tooltip = lc.SET_AS_COMBAT_TARGET or "Target {target}",
		action = function(target)
			Game.player:SetCombatTarget(target)
			ui.playSfx("OK")
		end
	},
	{
		icon = ui.theme.icons.navtarget,
		tooltip = lc.SET_AS_TARGET or "Set {target} as Navigation Target",
		action = function(target)
			Game.player:SetNavTarget(target)
			ui.playSfx("OK")
		end
	},
	{
		icon = ui.theme.icons.follow_pos,
		tooltip = "Follow / Match Velocity with {target}",
		action = function(target)
			local player = Game.player
			player:SetFollowTarget(target)
			local inSC = player.IsSupercruiseActive and player:IsSupercruiseActive()
			local hasSCAssist = player.HasSupercruiseAssist and player:HasSupercruiseAssist()
			if inSC or (hasSCAssist and target:DistanceTo(player) > 100000) then
				engageAutopilotTo(target, "flyto", function(p, t)
					p:AIFlyTo(t)
				end)
			else
				player:SetFlightControlState("CONTROL_FIXSPEED")
				ui.playSfx("OK")
			end
		end
	},
	{
		icon = ui.theme.icons.autopilot_fly_to,
		tooltip = lc.AUTOPILOT_FLY_TO_VICINITY_OF,
		action = function(target)
			engageAutopilotTo(target, "flyto", function(p, t)
				p:AIFlyTo(t)
			end)
		end
	},
}

local radial_menu_action_interdict = {
	icon = ui.theme.icons.bullseye,
	tooltip = "Interdict {target}",
	action = function(target)
		Game.player:SetCombatTarget(target)
		if Game.player.StartInterdiction then
			Game.player:StartInterdiction(target)
		end
		ui.playSfx("OK")
	end
}

local radial_menu_actions_all_bodies = {
	{
		icon=ui.theme.icons.autopilot_fly_to, tooltip=lc.AUTOPILOT_FLY_TO_VICINITY_OF,
		action=function(target)
			engageAutopilotTo(target, "flyto", function(p, t)
				p:AIFlyTo(t)
			end)
		end
	},
}

local radial_menu_actions_systembody = {
	{
		icon=ui.theme.icons.autopilot_low_orbit, tooltip=lc.AUTOPILOT_ENTER_LOW_ORBIT_AROUND,
		action=function(target)
			engageAutopilotTo(target, "orbit", function(p, t)
				p:AIEnterLowOrbit(t)
			end)
		end
	},
	{
		icon=ui.theme.icons.autopilot_medium_orbit, tooltip=lc.AUTOPILOT_ENTER_MEDIUM_ORBIT_AROUND,
		action=function(target)
			engageAutopilotTo(target, "orbit", function(p, t)
				p:AIEnterMediumOrbit(t)
			end)
		end
	},
	{
		icon=ui.theme.icons.autopilot_high_orbit, tooltip=lc.AUTOPILOT_ENTER_HIGH_ORBIT_AROUND,
		action=function(target)
			engageAutopilotTo(target, "orbit", function(p, t)
				p:AIEnterHighOrbit(t)
			end)
		end
	},
}

local radial_menu_action_land = {
	icon = ui.theme.icons.landing_gear_down,
	tooltip = "Autopilot: Land on Surface (Nearest) of {target}",
	action = function(target)
		engageAutopilotTo(target, "orbit", function(p, t)
			p:AILand(t)
		end)
	end
}

ui.engageAutopilotTo = engageAutopilotTo

function ui.isRadialMenuOpen()
	return radialMenu.id ~= nil
end

function ui.openDefaultRadialMenu(id, body, pos, action_binding, useGamepad)
	if body then
		local actions = {}
		if body:IsShip() then
			table.append(actions, radial_menu_actions_ship)
			if Game.player and Game.player.IsSupercruiseActive and Game.player:IsSupercruiseActive()
				and Game.player.HasFSDInterdictor and Game.player:HasFSDInterdictor()
				and body:GetFlightState() == "SUPERCRUISE" then
				table.insert(actions, radial_menu_action_interdict)
			end
		else
			table.append(actions, radial_menu_actions_all_bodies)
			if body:IsStation() then
				table.append(actions, radial_menu_actions_station)
			elseif body:IsHyperspaceCloud() then
				table.append(actions, radial_menu_actions_hyperspace_cloud)
			elseif body:GetSystemBody() then
				table.append(actions, radial_menu_actions_systembody)
				if body:isa("Planet") and body:GetSystemBody().superType == "ROCKY_PLANET" then
					table.insert(actions, radial_menu_action_land)
				end
			end
		end
		local okGn, gn = pcall(require, 'pigui.libs.gamepad-nav')
		local isPad = useGamepad or (okGn and gn and gn.isGamepadActive())
		if isPad and not pos then
			pos = Vector2(ui.screenWidth * 0.5, ui.screenHeight * 0.5)
		end
		ui.openRadialMenu(id, body, isPad and -1 or 1, defaultRadialMenuIconSize, actions, defaultRadialMenuPadding, pos, action_binding)
	end
end

function ui.radialMenu(id)
	if radialMenu.id ~= id then return end
	if not radialMenu.actions or #radialMenu.actions == 0 then
		return
 	end
	local icons = {}
	local tooltips = {}
	local colors = {}
	for _,action in pairs(radialMenu.actions) do
		local uv0, uv1 = ui.get_icon_tex_coords(action.icon)
		table.insert(icons, { id = ui.get_icons_texture(radialMenu.iconSize), uv0 = uv0, uv1 = uv1 })
		-- TODO: don't just assume that radialMenu.Target is a Body
		table.insert(tooltips, string.interp(action.tooltip, { target = radialMenu.target and radialMenu.target.label or "UNKNOWN" }))
		table.insert(colors, action.color or ui.theme.colors.white);
	end
	local n = pigui.RadialMenu(radialMenu.pos, "##radialmenupopup", radialMenu.mouseButton, icons, colors, tooltips, radialMenu.size, radialMenu.padding)

	if n < 0 then
		pigui.DisableMouseFacing(false)
		radialMenu.id = nil
		radialMenu.sticky = false
		return 0
	end

	pigui.DisableMouseFacing(true)

	local closeMenu = false
	local selectedItem = 0

	local okGn, gn = pcall(require, 'pigui.libs.gamepad-nav')
	local isPadActive = okGn and gn and gn.isGamepadActive()

	if radialMenu.actionBinding then
		-- Keyboard or controller action binding: held to display, fires on release.
		-- If released with no slice hovered while using a gamepad, enter sticky mode
		-- so the player can tap the chord and aim with Left Stick.
		if radialMenu.actionBinding:IsActive() then
			if isPadActive and gn.drawPromptBar then
				gn.drawPromptBar({
					{ action = "BindUiConfirm", label = "Execute" },
					{ action = "BindUiCancel", label = "Cancel" },
				})
			end
			return n
		elseif n == 0 and isPadActive then
			radialMenu.actionBinding = nil
			radialMenu.mouseButton = -1
			radialMenu.sticky = true
			return n
		else
			closeMenu = true
			selectedItem = n
		end
	else
		local btn = radialMenu.mouseButton
		local isDown = (btn >= 0) and ui.isMouseDown(btn)

		if not radialMenu.sticky then
			if isDown then
				-- Holding mouse button (gesture hold-and-drag mode)
				return n
			else
				-- Mouse button was released
				local movedEnough = (not radialMenu.posClamped) or ((ui.getMousePos() - radialMenu.openMousePos):length() >= 8)
				if n > 0 and movedEnough then
					-- Dragged to an option and released: fire selected action!
					closeMenu = true
					selectedItem = n
				else
					-- Released without selecting an item: enter sticky mode so user can browse and click!
					radialMenu.sticky = true
					return n
				end
			end
		else
			-- Sticky mode: menu stays open until clicked, confirmed, or dismissed
			if isPadActive then
				if gn.consumeCancel() then
					closeMenu = true
					selectedItem = 0
				elseif gn.consumeConfirm() then
					if n > 0 then
						closeMenu = true
						selectedItem = n
					else
						return n
					end
				elseif ui.escapeKeyReleased(true) then
					closeMenu = true
					selectedItem = 0
				elseif ui.isMouseClicked(0) or (btn >= 0 and ui.isMouseClicked(btn)) then
					closeMenu = true
					selectedItem = n
				else
					if gn.drawPromptBar then
						gn.drawPromptBar({
							{ action = "BindUiConfirm", label = "Execute" },
							{ action = "BindUiCancel", label = "Cancel" },
						})
					end
					return n
				end
			elseif ui.escapeKeyReleased(true) then
				closeMenu = true
				selectedItem = 0
			elseif ui.isMouseClicked(0) or (btn >= 0 and ui.isMouseClicked(btn)) then
				closeMenu = true
				selectedItem = n
			else
				return n
			end
		end
	end

	-- closing radial
	if ui.closePopup then
		ui.closePopup("##radialmenupopup")
	end
	if not radialMenu.actionBinding then
		ui.clearMouse()
	end
	pigui.DisableMouseFacing(false)
	local target = radialMenu.target
	local actions = radialMenu.actions
	radialMenu.id = nil
	radialMenu.sticky = false

	if closeMenu and selectedItem > 0 and actions[selectedItem] then
		actions[selectedItem].action(target)
	end

	return selectedItem
end

local function resetRadialMenu()
	if radialMenu.id ~= nil then
		radialMenu.id = nil
		radialMenu.sticky = false
		if Game.player then
			pigui.DisableMouseFacing(false)
		end
	end
end

Event.Register("onViewChanged", resetRadialMenu)
Event.Register("onGameEnd", resetRadialMenu)
Event.Register("onEnterMainMenu", resetRadialMenu)
