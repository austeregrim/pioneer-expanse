-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt
--
-- D-Pad-focusable Right Sidebar tab consolidating HUD tactical equipment,
-- scanners, countermeasures, autopilot actions, and ship system toggles
-- so every flight-view HUD control is reachable with a controller.

local Engine      = require 'Engine'
local Game        = require 'Game'
local Lang        = require 'Lang'
local utils       = require 'utils'
local Cartography = require 'modules.Cartography.Cartography'
local Legal       = require 'Legal'
local ui          = require 'pigui'
local gameView    = require 'pigui.views.game'

local lc     = Lang.GetResource("core")
local colors = ui.theme.colors
local icons  = ui.theme.icons
local pionillium = ui.fonts.pionillium
local Vector2 = _G.Vector2

local TURRET_MODE_NAMES = {
	[0] = "Target Only",
	[1] = "Fire At Will",
	[2] = "Forward Only",
	[3] = "Hold Fire",
}

local function fullButton(label, active, disabled)
	local w = ui.getContentRegion().x
	local h = ui.getButtonHeight()
	local variant = disabled and ui.theme.buttonColors.disabled
		or (active and ui.theme.buttonColors.selected or ui.theme.buttonColors.default)
	local clicked = ui.button(label, Vector2(w, h), variant)
	return clicked and not disabled
end

local function drawAutopilotSection(player, inSC, docked, landed)
	ui.withFont(pionillium.heading, function()
		ui.textColored(colors.uiPrimaryLight, "Autopilot & Flight")
	end)
	ui.spacing()

	if docked or landed then
		local okIns, Insurance = pcall(require, 'modules.Insurance.Insurance')
		local hasClaim = okIns and Insurance and Insurance.HasClaim and Insurance.HasClaim()
		local lbl = landed and "Launch from Surface" or "Undock from Station"
		if hasClaim then
			lbl = lbl .. " (Claim Locked)"
		end
		if fullButton(lbl .. "##ts_launch", false, false) then
			if hasClaim then
				local Comms = require 'Comms'
				Comms.ImportantMessage("Launch denied: settle your open insurance claim at the Insurance & SAR office first.", "Flight Control")
				Game.SetView("StationView")
				local okSv, StationView = pcall(require, 'pigui.views.station-view')
				if okSv and StationView and StationView.SwitchTo then
					StationView:SwitchTo("insurance")
				end
				ui.playSfx("Cancel")
			else
				Game.SetTimeAcceleration("1x")
				local AutoSave = require 'modules.AutoSave.AutoSave'
				AutoSave.Save()
				if landed then player:BlastOff() else player:Undock() end
				ui.playSfx("OK")
			end
		end
		return
	end

	local scAssist = player.IsSupercruiseAssistActive and player:IsSupercruiseAssistActive() or false
	local aiCmd = player.GetCurrentAICommand and player:GetCurrentAICommand()
	local autoActive = scAssist or (player:GetFlightControlState() == "CONTROL_AUTOPILOT") or (aiCmd ~= nil)
	local hasAP = (player["autopilot_cap"] or 0) >= 1
	local navTarget = player:GetNavTarget()

	if autoActive then
		if fullButton("Cancel Autopilot / AI##ts_cancel_ai", true, false) then
			if scAssist then player:SetSupercruiseAssist(false, false) end
			if player.CancelAI then player:CancelAI() end
			player:SetFlightControlState("CONTROL_FIXSPEED")
			ui.playSfx("Cancel")
		end
	elseif navTarget and hasAP then
		local lbl = navTarget:IsStation() and ("Auto-Dock: " .. navTarget.label)
			or ("Fly / Orbit: " .. navTarget.label)
		if fullButton(lbl .. "##ts_auto_nav", false, false) then
			if navTarget:IsStation() then
				ui.engageAutopilotTo(navTarget, "dock", function(p, t) p:AIDockWith(t) end)
			elseif navTarget:IsShip() then
				ui.engageAutopilotTo(navTarget, "flyto", function(p, t) p:AIFlyTo(t) end)
			elseif navTarget.GetSystemBody and navTarget:GetSystemBody() then
				ui.engageAutopilotTo(navTarget, "orbit", function(p, t) p:AIEnterLowOrbit(t) end)
			else
				ui.engageAutopilotTo(navTarget, "flyto", function(p, t) p:AIFlyTo(t) end)
			end
		end
	elseif not hasAP then
		fullButton("No Autopilot Installed##ts_no_ap", false, true)
	else
		ui.textColored(colors.fontDim, "Select a station/body in System Overview.")
	end

	if player.HasSupercruiseAssist and player:HasSupercruiseAssist() then
		local lbl = scAssist and "Disengage Supercruise Assist" or "Engage Supercruise Assist"
		if fullButton(lbl .. "##ts_sc_assist", scAssist, false) then
			player:ToggleSupercruiseAssist()
			ui.playSfx("OK")
		end
	end
end

local function drawScannersSection(player)
	ui.spacing()
	ui.separator()
	ui.spacing()
	ui.withFont(pionillium.heading, function()
		ui.textColored(colors.uiPrimaryLight, "Scanners & Target")
	end)
	ui.spacing()

	if Cartography.IsDiscoveryScanActive and Cartography.IsDiscoveryScanActive() then
		local prog = Cartography.GetDiscoveryScanProgress()
		ui.progressBar(prog, Vector2(ui.getContentRegion().x, 0), string.format("Discovery Scan: %.0f%%", prog * 100))
	elseif Game.system and not Game.system.explored then
		local hasDisco = Cartography.HasDiscoveryScanner and Cartography.HasDiscoveryScanner(player) or false
		if fullButton((hasDisco and "Run Discovery Scan (Honk)" or "No Discovery Scanner") .. "##ts_disco", false, not hasDisco) then
			Cartography.StartDiscoveryScan()
			ui.playSfx("OK")
		end
	elseif Game.system then
		ui.textColored(colors.econMajorImport or colors.uiPrimaryLight, "System Charted: " .. (Game.system.name or ""))
	end

	local target = player:GetCombatTarget() or player:GetNavTarget()
	if target and target:IsShip() then
		local canId = (not player.CanIdentify) or player:CanIdentify(target)
		if canId then
			local status, bounty = Legal.LookupWarrant(target, player)
			local wText = status == "WANTED" and string.format("WANTED (%s)", ui.Format.Money(bounty or 0, false)) or tostring(status)
			ui.text(string.format("Target: %s — %s", target.label, wText))
		else
			ui.textColored(colors.alertYellow, "Target: UNIDENTIFIED (no transponder)")
		end
	elseif target then
		ui.text("Nav Target: " .. target.label)
	end

	if target then
		if fullButton("Open Target Radial Menu##ts_radial", false, false) then
			local okGn, gn = pcall(require, 'pigui.libs.gamepad-nav')
			local isPad = okGn and gn and gn.isGamepadActive()
			local pos = isPad and Vector2(ui.screenWidth * 0.5, ui.screenHeight * 0.5) or ui.getMousePos()
			ui.openDefaultRadialMenu("game", target, pos, nil, isPad)
		end
	end
end

local function drawTacticalSection(player, inSC, docked, landed)
	local equipSet = player:GetComponent("EquipSet")
	if not equipSet then return end

	local weapons = equipSet:GetInstalledOfType("weapon")
	local hasHardpoints = (#weapons > 0) and (player.AreHardpointsDeployed ~= nil)
	local hasTurret = false
	for _, w in ipairs(weapons) do
		if w.mount_mode == 2 then hasTurret = true break end
	end
	local gm = hasTurret and player:GetComponent("GunManager") or nil
	local showTurret = gm and gm.GetTurretMode ~= nil
	local missiles = equipSet:GetInstalledOfType("missile")
	local chaffs = equipSet:GetInstalledOfType("utility.chaff")
	local sinks = equipSet:GetInstalledOfType("utility.heatsink")
	local ecms = equipSet:GetInstalledOfType("utility.ecm")
	local pds = equipSet:GetInstalledOfType("utility.point_defense")

	if not (hasHardpoints or showTurret or #missiles > 0 or #chaffs > 0 or #sinks > 0 or #ecms > 0 or #pds > 0) then
		return
	end

	ui.spacing()
	ui.separator()
	ui.spacing()
	ui.withFont(pionillium.heading, function()
		ui.textColored(colors.uiPrimaryLight, "Weapons & Countermeasures")
	end)
	ui.spacing()

	if hasHardpoints then
		local deployed = player:AreHardpointsDeployed()
		local canToggle = (player:GetFlightState() == "FLYING") and not inSC
		local lbl = deployed and "Retract Hardpoints" or "Deploy Hardpoints"
		if fullButton(lbl .. "##ts_hp", deployed, not canToggle) then
			player:ToggleHardpoints()
			ui.playSfx("OK")
		end
	end

	if showTurret then
		local mode = gm:GetTurretMode()
		if fullButton("Turret Mode: " .. (TURRET_MODE_NAMES[mode] or "Target Only") .. "##ts_turret", mode ~= 3, false) then
			gm:CycleTurretMode()
			ui.playSfx("OK")
		end
	end

	if #missiles > 0 then
		local groups = utils.automagic()
		for i, m in ipairs(missiles) do
			local g = groups[m.id]
			g.count = (g.count or 0) + 1
			g.proto = m:GetPrototype()
			g.index = i
		end
		local list = utils.build_array(pairs(groups))
		for i, g in ipairs(list) do
			local canFire = not Game.paused and not docked and not landed and not inSC
			if fullButton(string.format("Fire %s (%d)##ts_msl_%d", g.proto:GetName(), g.count, i), false, not canFire) then
				local ct = player:GetCombatTarget()
				if not ct then
					Game.AddCommsLogLine(lc.SELECT_A_TARGET, "", 1)
					ui.playSfx("Cancel")
				else
					if player.AreHardpointsDeployed and not player:AreHardpointsDeployed() then
						player:SetHardpointsDeployed(true)
					end
					player:FireMissileAt(missiles[g.index], ct)
					ui.playSfx("OK")
				end
			end
		end
	end

	if #chaffs > 0 and player.GetChaffAmmo then
		local ammo, maxAmmo = player:GetChaffAmmo()
		local cd = player:GetChaffCooldown()
		local off = player.IsChaffPowerOffline and player:IsChaffPowerOffline()
		local dis = ammo <= 0 or cd > 0 or off
		local lbl = off and "Chaff (Offline)" or string.format("Deploy Chaff (%d/%d)", ammo, maxAmmo)
		if fullButton(lbl .. "##ts_chaff", player:IsChaffActive(), dis) then
			player:DeployChaff()
			ui.playSfx("OK")
		end
	end

	if #sinks > 0 and player.GetHeatSinkAmmo then
		local ammo, maxAmmo = player:GetHeatSinkAmmo()
		local cd = player:GetHeatSinkCooldown()
		local off = player.IsHeatSinkPowerOffline and player:IsHeatSinkPowerOffline()
		local dis = ammo <= 0 or cd > 0 or off
		local lbl = off and "Heat Sink (Offline)" or string.format("Eject Heat Sink (%d/%d)", ammo, maxAmmo)
		if fullButton(lbl .. "##ts_hs", player:IsHeatSinkActive(), dis) then
			player:DeployHeatSink()
			ui.playSfx("OK")
		end
	end

	for idx, _ in ipairs(ecms) do
		local off = player.IsEcmPowerOffline and player:IsEcmPowerOffline()
		local ready = player:IsECMReady() and not off
		local lbl = off and ("ECM #" .. idx .. " (Offline)") or ("Trigger ECM #" .. idx)
		if fullButton(lbl .. "##ts_ecm_" .. idx, false, not ready) then
			player:UseECM()
			ui.playSfx("OK")
		end
	end

	if #pds > 0 then
		local pdOff = player.IsPointDefensePowerOffline and player:IsPointDefensePowerOffline()
		if fullButton((pdOff and "Point Defense: OFF" or "Point Defense: ON") .. "##ts_pd", not pdOff, false) then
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
end

local function drawSystemsSection(player, inSC)
	ui.spacing()
	ui.separator()
	ui.spacing()
	ui.withFont(pionillium.heading, function()
		ui.textColored(colors.uiPrimaryLight, "Ship Systems")
	end)
	ui.spacing()

	if player.ToggleTransponder then
		local xpOn = player.GetTransponder and player:GetTransponder() or false
		local xpWarm = player.IsTransponderWarmingUp and player:IsTransponderWarmingUp() or false
		local lbl = xpOn and "Transponder: ON" or (xpWarm and "Transponder: INITIALIZING..." or "Transponder: OFF (Dark)")
		if fullButton(lbl .. "##ts_xp", xpOn, false) then
			player:ToggleTransponder()
			ui.playSfx("OK")
		end
	end

	if not inSC and player.GetBeaconsEnabled then
		local bcn = player:GetBeaconsEnabled()
		if fullButton((bcn and "Beacon Lights: ON" or "Beacon Lights: OFF") .. "##ts_bcn", bcn, false) then
			player:ToggleBeacons()
			ui.playSfx("OK")
		end
		local fwd = player:GetForwardLightsEnabled()
		if fullButton((fwd and "Forward Lights: ON" or "Forward Lights: OFF") .. "##ts_fwd", fwd, false) then
			player:ToggleForwardLights()
			ui.playSfx("OK")
		end
		local ldg = player:GetLandingLightsEnabled()
		if fullButton((ldg and "Landing Lights: ON" or "Landing Lights: OFF") .. "##ts_ldg", ldg, false) then
			player:ToggleLandingLights()
			ui.playSfx("OK")
		end
	end

	if Engine.GetStarWhiteBalance and Engine.SetStarWhiteBalance then
		local wb = Engine.GetStarWhiteBalance()
		if fullButton((wb and "White Balance: ON" or "White Balance: RAW") .. "##ts_wb", wb, false) then
			Engine.SetStarWhiteBalance(not wb)
			ui.playSfx("OK")
		end
	end
end

gameView.registerSidebarModule("tactical-systems", {
	side = "right",
	priority = 40,
	showInHyperspace = false,
	icon = icons.radar_automatic or icons.ecm,
	title = "Tactical & Systems",
	tooltip = "Tactical Equipment, Scanners & Ship Systems",
	exclusive = true,

	debugReload = function() package.reimport() end,

	drawBody = function()
		local player = Game.player
		if not player or not player:exists() then return end

		local flightState = player:GetFlightState()
		local inSC = (flightState == "SUPERCRUISE") or (player.IsSupercruiseActive and player:IsSupercruiseActive())
		local docked = (flightState == "DOCKED") or (player:GetDockedWith() ~= nil)
		local landed = (flightState == "LANDED")

		drawAutopilotSection(player, inSC, docked, landed)
		drawScannersSection(player)
		drawTacticalSection(player, inSC, docked, landed)
		drawSystemsSection(player, inSC)
	end
})

return {}
