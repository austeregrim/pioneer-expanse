-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game = require 'Game'
local utils = require 'utils'

local Lang = require 'Lang'
local lc = Lang.GetResource("core")
local lec = Lang.GetResource("equipment-core")

local ui = require 'pigui'

local player = nil
local colors = ui.theme.colors
local icons = ui.theme.icons

local mainIconSize = ui.rescaleUI(Vector2(32, 32))
local mainForegroundColor = colors.reticuleCircle
local mainBackgroundColor = colors.lightBlueBackground
local mainHoverColor = colors.lightBlueBackground:tint(0.2)
local mainPressedColor = colors.lightBlueBackground:tint(0.5)
local mainButtonPadding = 3

local TURRET_MODE_LABELS = {
	[0] = "TURRET: TGT",
	[1] = "TURRET: FAW",
	[2] = "TURRET: FWD",
	[3] = "TURRET: HOLD",
}

local function iconEqButton(leftupper, icon, is_wide, icon_size, text, is_disabled, bg_color, fg_color, hover_color, pressed_color, tooltip)
	local textsize = ui.calcTextSize(text)
	local x = icon_size.x + textsize.x + mainButtonPadding * 2
	local y = math.max(icon_size.y, textsize.y)
	local delta = Vector2(x, y)
	local clicked = false
	if is_disabled then
		bg_color = colors.grey
	end
	if ui.isMouseHoveringRect(leftupper, leftupper + delta) and not ui.isAnyWindowHovered() then
		if not is_disabled then
			if ui.isMouseDown(0) then
				bg_color = pressed_color
			else
				bg_color = hover_color
			end
			if ui.isMouseReleased(0) then
				clicked = true
			end
		end
		ui.setTooltip(tooltip)
	end
	ui.addRectFilled(leftupper, leftupper + delta, bg_color, 0.1, ui.RoundCornersAll)
	if is_wide then
		ui.addWideIcon(leftupper + Vector2(mainButtonPadding, mainButtonPadding), icon, fg_color, icon_size, ui.anchor.left, ui.anchor.top)
	else
		ui.addIcon(leftupper + Vector2(mainButtonPadding, mainButtonPadding), icon, fg_color, icon_size, ui.anchor.left, ui.anchor.top)
	end
	ui.addText(leftupper + Vector2(icon_size.x + mainButtonPadding, (icon_size.y - textsize.y) / 2), fg_color, text)
	return delta, clicked
end

local function displayHardpointsAndTurrets(uiPos)
	player = Game.player
	if Game.CurrentView() ~= "WorldView" or not player then return uiPos end
	local equipSet = player:GetComponent("EquipSet")
	if not equipSet then return uiPos end

	local weapons = equipSet:GetInstalledOfType("weapon")
	if #weapons > 0 and player.AreHardpointsDeployed then
		local deployed = player:AreHardpointsDeployed()
		local ready = player.AreHardpointsReady and player:AreHardpointsReady()
		local label = deployed and (ready and "HP: OUT" or "HP: ...") or "HP: IN"
		local tip = deployed and "Hardpoints deployed (blocks FSD). Click or press ' to retract." or "Hardpoints retracted. Click or press ' to deploy."
		local size, clicked = iconEqButton(uiPos, icons.forward, false, mainIconSize, label, false,
			deployed and mainPressedColor or mainBackgroundColor, mainForegroundColor, mainHoverColor, mainPressedColor, tip)
		uiPos.y = uiPos.y + size.y + 8
		if clicked then
			player:ToggleHardpoints()
		end
	end

	local hasTurret = false
	for _, w in ipairs(weapons) do
		if w.mount_mode == 2 then
			hasTurret = true
			break
		end
	end
	if hasTurret then
		local gm = player:GetComponent("GunManager")
		if gm and gm.GetTurretMode then
			local mode = gm:GetTurretMode()
			local label = TURRET_MODE_LABELS[mode] or "TURRET"
			local size, clicked = iconEqButton(uiPos, icons.comms, false, mainIconSize, label, false,
				mainBackgroundColor, mainForegroundColor, mainHoverColor, mainPressedColor,
				"Cycle turret fire-control mode (Shift+R)")
			uiPos.y = uiPos.y + size.y + 8
			if clicked then
				gm:CycleTurretMode()
			end
		end
	end

	return uiPos
end

local function displayCountermeasures(uiPos)
	player = Game.player
	if Game.CurrentView() ~= "WorldView" or not player then return uiPos end
	local equipSet = player:GetComponent("EquipSet")
	if not equipSet then return uiPos end

	local chaffs = equipSet:GetInstalledOfType("utility.chaff")
	if #chaffs > 0 and player.GetChaffAmmo then
		local ammo, maxAmmo = player:GetChaffAmmo()
		local cd = player:GetChaffCooldown()
		local active = player:IsChaffActive()
		local label = active and string.format("CHAFF* (%d)", ammo) or (cd > 0 and string.format("CHAFF %.0fs", cd) or string.format("CHAFF (%d)", ammo))
		local disabled = ammo <= 0 or cd > 0
		local size, clicked = iconEqButton(uiPos, icons.ecm, false, mainIconSize, label, disabled,
			mainBackgroundColor, mainForegroundColor, mainHoverColor, mainPressedColor,
			string.format("Deploy Chaff (%d/%d) — disrupts gimballed & turreted tracking (Shift+C)", ammo, maxAmmo))
		uiPos.y = uiPos.y + size.y + 8
		if clicked then
			player:DeployChaff()
		end
	end

	local sinks = equipSet:GetInstalledOfType("utility.heatsink")
	if #sinks > 0 and player.GetHeatSinkAmmo then
		local ammo, maxAmmo = player:GetHeatSinkAmmo()
		local cd = player:GetHeatSinkCooldown()
		local active = player:IsHeatSinkActive()
		local label = active and string.format("SINK* (%d)", ammo) or (cd > 0 and string.format("SINK %.0fs", cd) or string.format("SINK (%d)", ammo))
		local disabled = ammo <= 0 or cd > 0
		local size, clicked = iconEqButton(uiPos, icons.ecm, false, mainIconSize, label, disabled,
			mainBackgroundColor, mainForegroundColor, mainHoverColor, mainPressedColor,
			string.format("Eject Heat Sink (%d/%d) — cools weapons & hull thermal signature (Shift+V)", ammo, maxAmmo))
		uiPos.y = uiPos.y + size.y + 8
		if clicked then
			player:DeployHeatSink()
		end
	end

	local ecms = equipSet:GetInstalledOfType("utility.ecm")
	for _, ecm in ipairs(ecms) do
		local ready = player:IsECMReady() and not (player.IsEcmPowerOffline and player:IsEcmPowerOffline())
		local size, clicked = iconEqButton(uiPos, icons[ecm.ecm_type], false, mainIconSize, "ECM", not ready,
			mainBackgroundColor, mainForegroundColor, mainHoverColor, mainPressedColor, lec[ecm.hover_message])
		uiPos.y = uiPos.y + size.y + 8
		if clicked then
			player:UseECM()
		end
	end

	local pds = equipSet:GetInstalledOfType("utility.point_defense")
	if #pds > 0 then
		local pdOff = player.IsPointDefensePowerOffline and player:IsPointDefensePowerOffline()
		local label = pdOff and "PD: OFF" or "PD: ON"
		local size = iconEqButton(uiPos, icons.equip_pulsecannon, false, mainIconSize, label, pdOff,
			mainBackgroundColor, mainForegroundColor, mainHoverColor, mainPressedColor,
			"Point Defense Turret — automatically intercepts incoming missiles")
		uiPos.y = uiPos.y + size.y + 8
	end

	return uiPos
end

---@param p Player
---@param missile Equipment.MissileType
local function fireMissile(p, missile)
	if not p:GetCombatTarget() then
		Game.AddCommsLogLine(lc.SELECT_A_TARGET, "", 1)
	else
		if p.AreHardpointsDeployed and not p:AreHardpointsDeployed() then
			p:SetHardpointsDeployed(true)
		end
		p:FireMissileAt(missile, p:GetCombatTarget())
	end
end

local function displayMissiles(uiPos)
	if Game.CurrentView() == "WorldView" then
		local paused = Game.paused
		local docked = Game.player:GetDockedWith()

		local missiles = Game.player:GetComponent("EquipSet"):GetInstalledOfType("missile") --[[@as Equipment.MissileType[] ]]

		local groups = utils.automagic()

		for i, missile in ipairs(missiles) do
			local group = groups[missile.id]

			group.count = (group.count or 0) + 1
			group.size = missile.slot.size
			group.proto = missile:GetPrototype()
			group.index = i
		end

		local display = utils.build_array(pairs(groups))
		table.sort(display, function(a, b) return
			a.size < b.size or (a.size == b.size and (not a.guided and b.guided))
		end)

		for _, group in ipairs(display) do
			local count = tostring(group.count)

			local tooltip = "{} (S{})" % { group.proto:GetName(), group.size }
			local size, clicked = iconEqButton(uiPos, icons[group.proto.icon_name], false, mainIconSize,
				count, false, mainBackgroundColor, mainForegroundColor, mainHoverColor, mainPressedColor, tooltip)
			uiPos.y = uiPos.y + size.y + 8

			if clicked and not paused and not docked then
				fireMissile(Game.player, missiles[group.index])
			end
		end
	end

	return uiPos
end

local function displayEquipment()
	if ui.optionsWindow.isOpen then return end
	local uiPos = Vector2(15, ui.screenHeight / 3 + 10)
	uiPos = displayHardpointsAndTurrets(uiPos)
	uiPos = displayMissiles(uiPos)
	uiPos = displayCountermeasures(uiPos + Vector2(0, 6))
end

ui.registerModule("world-view", displayEquipment)

return {}
