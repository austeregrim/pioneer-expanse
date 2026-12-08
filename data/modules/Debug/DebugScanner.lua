-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game        = require 'Game'
local Event       = require 'Event'
local Format      = require 'Format'
local ui          = require 'pigui'
local debugView   = require 'pigui.views.debug'
local Cartography = require 'modules.Cartography.Cartography'

local colors  = ui.theme.colors
local icons   = ui.theme.icons
local Vector2 = _G.Vector2

local minRes   = 5.0
local coverage = 1.0

local function drawDebugScanner()
	local player = Game.player
	local scanMgr = player and player:GetComponent("ScanManager")
	if not scanMgr then
		ui.textColored(colors.fontDim, "Player ship has no ScanManager component.")
		return
	end

	ui.textColored(colors.uiPrimaryLight, "SCANNER & CARTOGRAPHY DEBUG")
	ui.separator()
	ui.spacing()

	-- 1. Hardware & State
	local autoSurvey = scanMgr.IsAutoSurveyActive and scanMgr:IsAutoSurveyActive() or false
	local hasDisco = Cartography.HasDiscoveryScanner and Cartography.HasDiscoveryScanner(player) or false
	local sysExplored = Game.system and Game.system.explored or false

	ui.text(string.format("State: %s | Auto-Survey: %s", tostring(scanMgr:GetState()), autoSurvey and "ACTIVE" or "off"))
	ui.text(string.format("Discovery Scanner: %s | System Explored: %s", hasDisco and "yes" or "no", sysExplored and "yes" or "no"))

	if Game.system and not sysExplored then
		if ui.button("Explore Current System (Instant)", Vector2(240, 0)) then
			Game.system:Explore()
			Event.Queue("onSystemDiscovered", Game.system)
		end
	end

	local sensors = scanMgr:GetAvailableSensors() or {}
	local activeSensor = scanMgr:GetActiveSensor()
	ui.text(string.format("Installed Sensors: %d", #sensors))
	for i, s in ipairs(sensors) do
		local isAct = (s == activeSensor) and " [ACTIVE]" or ""
		ui.textColored(s == activeSensor and colors.uiPrimaryLight or colors.fontDim,
			string.format("  #%d %s%s | minAlt: %.0fm | minRes: %.1fm | resMs: %.5f | aperture: %.1f",
				i, s.orbital and "Orbital" or "Surface", isAct,
				s.minAltitude or 0, s.minResolution or 0, s.resolutionMs or 0, s.apertureWidth or 0))
	end

	ui.spacing()
	ui.separator()
	ui.spacing()

	-- 2. Active Scan Telemetry
	ui.textColored(colors.uiPrimaryLight, "Active Scan:")
	local active = scanMgr:GetActiveScan()
	if active then
		local sbody = active.bodyPath and active.bodyPath:GetSystemBody()
		local bodyName = sbody and sbody.name or tostring(active.bodyPath)
		local body = scanMgr:GetScanBodyByType(active)

		ui.text(string.format("ID: %s | Body: %s", tostring(active.id), bodyName))
		ui.text(string.format("Type: %s | FreeScan: %s | Complete: %s | In Range: %s",
			active.orbital and "Orbital" or "Surface",
			tostring(active.freeScan == true),
			tostring(active.complete == true),
			tostring(scanMgr.withinParameters == true)))
		ui.text(string.format("Coverage: %.3f / %.3f", active.coverage or 0, active.targetCoverage or 0))
		if active.scannedCells and active.totalCells then
			ui.text(string.format("Surface Cells: %d / %d", active.scannedCells, active.totalCells))
		end

		if body and activeSensor then
			local altitude, resolution = scanMgr:GetBodyState(body, active)
			ui.text(string.format("Current Alt: %.1f m | Current Res: %.2f m", altitude or 0, resolution or 0))
		end

		if ui.button("Complete Active Scan", Vector2(180, 0)) then
			active.coverage = active.targetCoverage
			active.complete = true
			scanMgr.activeScan = nil
			scanMgr.activeCallback = nil
			scanMgr.withinParameters = false
			Game.SetSurfaceScanOverlay(nil)
			if active.freeScan then
				if body then
					Cartography.RecordBodyScan(body, active.orbital)
				end
			else
				table.insert(scanMgr.completedScans, active)
			end
			Event.Queue("onScanComplete", player, active.id)
			scanMgr:AdvanceQueue()
		end
		ui.sameLine()
		if ui.button("Cancel Active Scan", Vector2(170, 0)) then
			scanMgr:CancelScan(active.id)
		end
	else
		ui.textColored(colors.fontDim, "No active scan.")
	end

	ui.spacing()
	ui.separator()
	ui.spacing()

	-- 3. Body Scan Parameters & Test Scans
	ui.textColored(colors.uiPrimaryLight, "Target Body Parameters & Test Scans:")
	local navTarget = player:GetNavTarget()
	local targetBody = nil
	local targetSBody = nil
	if navTarget and navTarget.GetSystemBody then
		local sb = navTarget:GetSystemBody()
		if sb and navTarget.path then
			targetBody = navTarget
			targetSBody = sb
		end
	end
	if not targetBody and player.frameBody and player.frameBody.GetSystemBody then
		local sb = player.frameBody:GetSystemBody()
		if sb and player.frameBody.path then
			targetBody = player.frameBody
			targetSBody = sb
		end
	end

	if targetSBody then
		ui.text("Target Body: " .. tostring(targetSBody.name))
	else
		ui.textColored(colors.fontDim, "No frame or nav target body.")
	end

	minRes = ui.dragFloat("Min Resolution (m)", minRes, 0.5, 0.1, 100.0, "%.1f")
	coverage = ui.dragFloat("Coverage", coverage, 0.5, 0.5, 100.0, "%.1f")

	if targetBody and targetSBody then
		if ui.button("Add Surface Test Scan", Vector2(180, 0)) then
			scanMgr:AddNewSurfaceScan(targetBody.path, minRes, coverage)
		end
		ui.sameLine()
		if ui.button("Add Orbital Test Scan", Vector2(180, 0)) then
			scanMgr:AddNewOrbitalScan(targetBody.path, minRes, coverage)
		end

		if ui.button("Queue Free Orbital", Vector2(180, 0)) then
			scanMgr:StartFreeScan(targetBody, true)
		end
		ui.sameLine()
		if ui.button("Queue Free Surface", Vector2(180, 0)) then
			scanMgr:StartFreeScan(targetBody, false)
		end

		for i, sensor in ipairs(sensors) do
			local params = scanMgr:GetScanParameters(targetSBody, minRes, not not sensor.orbital, i)
			if params then
				ui.text(string.format("Sensor #%d (%s): canScan=%s | alt=%.0f..%.0fm | orbits=%.1f",
					i, sensor.orbital and "Orbital" or "Surface",
					tostring(params.canScan), params.minAltitude or 0, params.maxAltitude or 0, params.orbitsToCover or 0))
			end
		end
	end

	ui.spacing()
	ui.separator()
	ui.spacing()

	-- 4. Queue & Cartography Summary
	ui.text(string.format("Pending scans: %d | Completed mission scans: %d",
		#scanMgr:GetPendingScans(), #scanMgr:GetCompletedScans()))
	ui.text("Unsold cartography: " .. Format.Money(Cartography.GetTotalUnsoldValue()))
end

debugView.registerTab("debug-scanner", {
	label = "Scanner / Survey Debug",
	icon = icons.equip_orbit_scanner,
	show = function() return Game.player ~= nil end,
	draw = function()
		drawDebugScanner()
	end
})
