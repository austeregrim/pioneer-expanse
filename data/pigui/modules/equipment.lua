-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game = require 'Game'
local utils = require 'utils'
local Vector2 = _G.Vector2

local Lang = require 'Lang'
local lc = Lang.GetResource("core")
local lec = Lang.GetResource("equipment-core")

local ui = require 'pigui'
local gameView = require 'pigui.views.game'

local colors = ui.theme.colors
local sc = ui.theme.styleColors
local icons = ui.theme.icons
local buttonSize = ui.theme.styles.MainButtonSize

local flags = ui.WindowFlags {
	"NoDecoration",
	"NoMove",
	"NoSavedSettings",
	"NoFocusOnAppearing",
	"NoBringToFrontOnFocus",
	"NoBackground",
	"AlwaysAutoResize",
	"NoNav"
}

local offVariant = {
	normal  = sc.panel_800:opacity(0.82),
	hovered = sc.primary_700:opacity(0.92),
	active  = sc.primary_500
}

local activeVariant = {
	normal  = sc.accent_600:opacity(0.90),
	hovered = sc.accent_400:opacity(0.96),
	active  = sc.accent_200
}

local warningVariant = {
	normal  = sc.warning_500:opacity(0.88),
	hovered = sc.warning_300:opacity(0.95),
	active  = sc.warning_100
}

local dangerVariant = {
	normal  = sc.danger_500:opacity(0.88),
	hovered = sc.danger_300:opacity(0.95),
	active  = sc.warning_300
}

local disabledVariant = ui.theme.buttonColors.disabled

local TURRET_MODE_BADGES = {
	[0] = "TGT",
	[1] = "FAW",
	[2] = "FWD",
	[3] = "HLD",
}

local TURRET_MODE_NAMES = {
	[0] = "Target Only",
	[1] = "Fire At Will",
	[2] = "Forward Only",
	[3] = "Hold Fire",
}

local function tacticalButton(id, icon, tooltip, variant, badge, badgeCol)
	local pos = ui.getCursorScreenPos()
	local clicked = ui.iconButton(id, icon, tooltip, variant, buttonSize)
	if badge and badge ~= "" then
		local padX = ui.rescaleUI(3)
		local padY = ui.rescaleUI(1)
		ui.addStyledText(
			pos + buttonSize - Vector2(padX, padY),
			ui.anchor.right,
			ui.anchor.bottom,
			badge,
			(badgeCol or colors.font):opacity(gameView.leftSidebar.hudAlpha),
			ui.fonts.pionillium.tiny
		)
	end
	return clicked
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

local function buildMissileGroups(equipSet)
	local missiles = equipSet:GetInstalledOfType("missile") --[[@as Equipment.MissileType[] ]]
	local groups = utils.automagic()

	for i, missile in ipairs(missiles) do
		local group = groups[missile.id]
		group.count = (group.count or 0) + 1
		group.size = missile.slot.size
		group.proto = missile:GetPrototype()
		group.index = i
	end

	local display = utils.build_array(pairs(groups))
	table.sort(display, function(a, b)
		return a.size < b.size or (a.size == b.size and (not a.guided and b.guided))
	end)
	return missiles, display
end

local function displayEquipment()
	if Game.CurrentView() ~= "WorldView" or not ui.shouldDrawUI() then return end
	if Game.InHyperspace() or ui.optionsWindow.isOpen then return end

	local player = Game.player
	if not player or not player:exists() then return end

	local flightState = player:GetFlightState()
	if flightState == "HYPERSPACE" then return end

	local equipSet = player:GetComponent("EquipSet")
	if not equipSet then return end

	local weapons = equipSet:GetInstalledOfType("weapon")
	local hasHardpoints = (#weapons > 0) and (player.AreHardpointsDeployed ~= nil)

	local hasTurret = false
	for _, w in ipairs(weapons) do
		if w.mount_mode == 2 then
			hasTurret = true
			break
		end
	end
	local gm = hasTurret and player:GetComponent("GunManager") or nil
	local showTurret = gm and gm.GetTurretMode ~= nil

	local missiles, missileGroups = buildMissileGroups(equipSet)
	local chaffs = equipSet:GetInstalledOfType("utility.chaff")
	local sinks = equipSet:GetInstalledOfType("utility.heatsink")
	local ecms = equipSet:GetInstalledOfType("utility.ecm")
	local pds = equipSet:GetInstalledOfType("utility.point_defense")

	local showChaff = (#chaffs > 0) and (player.GetChaffAmmo ~= nil)
	local showSink = (#sinks > 0) and (player.GetHeatSinkAmmo ~= nil)
	local showEcm = (#ecms > 0)
	local showPd = (#pds > 0)

	if not (hasHardpoints or showTurret or #missileGroups > 0 or showChaff or showSink or showEcm or showPd) then
		return
	end

	local inSupercruise = (flightState == "SUPERCRUISE") or (player.IsSupercruiseActive and player:IsSupercruiseActive())
	local docked = (flightState == "DOCKED") or (flightState == "LANDED") or (player:GetDockedWith() ~= nil)
	local paused = Game.paused

	ui.setNextWindowPos(Vector2(ui.rescaleUI(6), ui.screenHeight / 3 + ui.rescaleUI(10)), "Always", Vector2(0, 0))

	ui.window("TacticalEquipmentBar", flags, function()
		if hasHardpoints then
			local deployed = player:AreHardpointsDeployed()
			local ready = player.AreHardpointsReady and player:AreHardpointsReady()
			local canToggle = (flightState == "FLYING") and not inSupercruise
			local badge = deployed and (ready and "OUT" or "...") or "IN"
			local variant = not canToggle and disabledVariant
				or (deployed and (ready and dangerVariant or warningVariant) or offVariant)
			local tip
			if not canToggle then
				tip = inSupercruise
					and "Hardpoints locked in Supercruise (retracted)."
					or "Hardpoints retracted (deployable in normal space flight ['])."
			elseif deployed then
				tip = "Hardpoints: DEPLOYED (blocks FSD). Click or press ['] to retract."
			else
				tip = "Hardpoints: RETRACTED. Click or press ['] to deploy."
			end
			if tacticalButton("##tact_hp", icons.combattarget, tip, variant, badge) and canToggle then
				player:ToggleHardpoints()
				ui.playSfx("OK")
			end
		end

		if showTurret then
			local mode = gm:GetTurretMode()
			local badge = TURRET_MODE_BADGES[mode] or "TGT"
			local variant = (mode == 3) and offVariant or activeVariant
			local tip = string.format("Turret Mode: %s — Click or press [Shift+R] to cycle", TURRET_MODE_NAMES[mode] or "Target Only")
			if tacticalButton("##tact_turret", icons.equip_dual_pulsecannon, tip, variant, badge) then
				gm:CycleTurretMode()
				ui.playSfx("OK")
			end
		end

		for i, group in ipairs(missileGroups) do
			local canFire = not paused and not docked and not inSupercruise
			local variant = canFire and offVariant or disabledVariant
			local tooltip = string.format("%s (S%d) — Click to fire at combat target", group.proto:GetName(), group.size)
			if tacticalButton("##tact_msl_" .. i, icons[group.proto.icon_name], tooltip, variant, tostring(group.count)) and canFire then
				fireMissile(player, missiles[group.index])
				ui.playSfx("OK")
			end
		end

		if showChaff then
			local ammo, maxAmmo = player:GetChaffAmmo()
			local cd = player:GetChaffCooldown()
			local active = player:IsChaffActive()
			local chaffOff = player.IsChaffPowerOffline and player:IsChaffPowerOffline()
			local disabled = ammo <= 0 or cd > 0 or chaffOff
			local badge = chaffOff and "OFF" or (active and "*" or (cd > 0 and string.format("%.0fs", cd) or tostring(ammo)))
			local variant = active and activeVariant or (disabled and disabledVariant or offVariant)
			local tip = chaffOff
				and "Chaff Launcher offline (insufficient reactor power)"
				or string.format("Deploy Chaff (%d/%d) — disrupts gimballed & turreted tracking [Shift+C]", ammo, maxAmmo)
			if tacticalButton("##tact_chaff", icons.ecm, tip, variant, badge) and not disabled then
				player:DeployChaff()
				ui.playSfx("OK")
			end
		end

		if showSink then
			local ammo, maxAmmo = player:GetHeatSinkAmmo()
			local cd = player:GetHeatSinkCooldown()
			local active = player:IsHeatSinkActive()
			local hsOff = player.IsHeatSinkPowerOffline and player:IsHeatSinkPowerOffline()
			local disabled = ammo <= 0 or cd > 0 or hsOff
			local badge = hsOff and "OFF" or (active and "*" or (cd > 0 and string.format("%.0fs", cd) or tostring(ammo)))
			local variant = active and activeVariant or (disabled and disabledVariant or offVariant)
			local tip = hsOff
				and "Heat Sink Launcher offline (insufficient reactor power)"
				or string.format("Eject Heat Sink (%d/%d) — cools weapons & hull thermal signature [Shift+V]", ammo, maxAmmo)
			if tacticalButton("##tact_heatsink", icons.temperature, tip, variant, badge) and not disabled then
				player:DeployHeatSink()
				ui.playSfx("OK")
			end
		end

		for idx, ecm in ipairs(ecms) do
			local ecmOff = player.IsEcmPowerOffline and player:IsEcmPowerOffline()
			local ready = player:IsECMReady() and not ecmOff
			local variant = ready and offVariant or disabledVariant
			local badge = ecmOff and "OFF" or "ECM"
			local tip = ecmOff and "ECM offline (insufficient reactor power)" or (lec[ecm.hover_message] or "Activate ECM")
			if tacticalButton("##tact_ecm_" .. idx, icons[ecm.ecm_type] or icons.ecm, tip, variant, badge) and ready then
				player:UseECM()
				ui.playSfx("OK")
			end
		end

		if showPd then
			local pdOff = player.IsPointDefensePowerOffline and player:IsPointDefensePowerOffline()
			local variant = pdOff and disabledVariant or activeVariant
			local badge = pdOff and "OFF" or "PD"
			local tip = pdOff
				and "Point Defense: OFF — Click to power on"
				or "Point Defense: ON — Automatically intercepts incoming missiles (Click to power off)"
			if tacticalButton("##tact_pd", icons.shield, tip, variant, badge) then
				local enable = pdOff
				for _, pd in ipairs(pds) do
					pd.powerEnabled = enable
				end
				local okPB, PowerBudget = pcall(require, 'PowerBudget')
				if okPB and PowerBudget and PowerBudget.Recalculate then
					PowerBudget.Recalculate(player)
				end
				ui.playSfx("OK")
			end
		end
	end)
end

gameView.registerHudModule("tactical-equipment", {
	side = "left",
	showInHyperspace = false,
	debugReload = function() package.reimport() end,
	draw = function()
		displayEquipment()
	end
})

return {}
