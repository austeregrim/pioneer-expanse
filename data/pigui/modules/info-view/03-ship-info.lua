-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Event = require 'Event'
local Game = require 'Game'
local Lang = require 'Lang'
local ShipDef = require 'ShipDef'
local HullConfig = require 'HullConfig'
local InfoView = require 'pigui.views.info-view'
local Passengers = require 'Passengers'
local Gravity = require 'pigui.libs.gravity'
local Vector2 = Vector2

local ui = require 'pigui'
local l = Lang.GetResource("ui-core")

local textTable = require 'pigui.libs.text-table'

local equipmentWidget = require 'pigui.libs.ship-equipment'.New("ShipInfo")

local function shipStats()
	local player = Game.player
	local equipSet = player:GetComponent("EquipSet")

	-- Taken directly from ShipInfo.lua.
	local shipDef       =  ShipDef[player.shipId]
	local hullConfig    =  HullConfig.GetHullConfig(player.shipId)
	local shipLabel     =  player:GetLabel()
	local hyperdrive    =  player:GetInstalledHyperdrive()
	local frontWeapon   =  equipSet:GetInstalledOfType("weapon")[1]
	local rearWeapon    =  equipSet:GetInstalledOfType("weapon")[2]
	local cabinEmpty    =  Passengers.CountFreeBerths(player)
	local cabinOccupied =  Passengers.CountOccupiedBerths(player)
	local cabinMaximum  =  Passengers.GetMaxPassengersForHull(hullConfig)

	hyperdrive =  hyperdrive  or nil
	frontWeapon = frontWeapon or nil
	rearWeapon =  rearWeapon  or nil

	local mass_with_fuel = player.staticMass + player.fuelMassLeft

	local fwd_acc = player:GetAcceleration("forward")
	local bwd_acc = player:GetAcceleration("reverse")
	local up_acc = player:GetAcceleration("up")

	local atmo_shield = equipSet:GetInstalledOfType("hull.atmo_shield")[1]
	local atmo_shield_cap = math.max(player["atmo_shield_cap"] or 0, 1)

	local okPB, PowerBudget = pcall(require, 'PowerBudget')
	local pb = (okPB and PowerBudget and PowerBudget.Compute) and PowerBudget.Compute(player, player.AreHardpointsDeployed and player:AreHardpointsDeployed() or false, player.shipId) or nil
	local powerStr = pb and string.format("%.1f / %.1f MW (Deployed %.1f MW)", pb.retractedDrawMW, pb.capacityMW, pb.deployedDrawMW) or "N/A"
	local hpStr = (player.AreHardpointsDeployed and player:AreHardpointsDeployed()) and "DEPLOYED" or "RETRACTED"

	textTable.draw({
		{ l.REGISTRATION_NUMBER..":",	shipLabel},
		{ l.HYPERDRIVE..":",			hyperdrive and hyperdrive:GetName() or l.NONE },
		{
			l.HYPERSPACE_RANGE..":",
			string.interp( l.N_LIGHT_YEARS_N_MAX, {
				range    = string.format("%.1f",player:GetHyperspaceRange()),
				maxRange = string.format("%.1f",player.maxHyperspaceRange)
			})
		},
		false,
		{ l.WEIGHT_EMPTY..":",     string.format("%d t", player.staticMass - player.loadedMass) },
		{ l.FUEL_WEIGHT..":",      string.format("%.1f t (%.1f t "..l.MAX..")", player.fuelMassLeft, shipDef.fuelTankMass ) },
		{ l.ALL_UP_WEIGHT..":",    string.format("%d t", mass_with_fuel ) },
		{ l.EQUIPMENT_USED..":",   string.format("%s (%s "..l.MAX..")", ui.Format.Volume(player.equipVolume), ui.Format.Volume(player.totalVolume) ) },
		{ l.CARGO_SPACE_USED..":", string.format("%s (%s %s)", ui.Format.Cargo(player.usedCargo), ui.Format.Cargo(player.cargo_cap), l.MAX) },
		false,
		{ l.FRONT_WEAPON..":", frontWeapon and frontWeapon:GetName() or l.NONE },
		{ l.REAR_WEAPON..":",  rearWeapon and rearWeapon:GetName() or l.NONE },
		{ "Hardpoints:",       hpStr },
		{ "Reactor Power:",    powerStr },
		{ l.FUEL..":",         string.format("%d%%", player.fuel) },
		{ l.DELTA_V..":",      string.format("%d km/s", player:GetRemainingDeltaV() / 1000) },
		false,
		{ l.FORWARD_ACCEL..":",  string.format("%.2f m/s² (%.1f g)", fwd_acc, fwd_acc / 9.81) },
		{ l.BACKWARD_ACCEL..":", string.format("%.2f m/s² (%.1f g)", bwd_acc, bwd_acc / 9.81) },
		{ l.UP_ACCEL..":",       string.format("%.2f m/s² (%.1f g)", up_acc, up_acc / 9.81) },
		{ l.TWR_CURRENT..":",    ui.Format.TWR(up_acc / (Gravity.GetGravityAtBody(player) or math.huge), 2) },
		false,
		{ l.MINIMUM_CREW..":",                shipDef.minCrew },
		{ l.CREW_CABINS..":",                 shipDef.maxCrew },
		{ l.UNOCCUPIED_PASSENGER_CABINS..":", cabinEmpty },
		{ l.OCCUPIED_PASSENGER_CABINS..":",   cabinOccupied },
		{ l.PASSENGER_CABIN_CAPACITY..":",    cabinMaximum },
		false,
		{ l.ATMOSPHERIC_SHIELDING..":", atmo_shield and l.YES or l.NO },
		{ l.ATMO_PRESS_LIMIT..":",      string.format("%d atm", shipDef.atmosphericPressureLimit * atmo_shield_cap) },
	})
end

table.insert(equipmentWidget.tabs, 1, {
	name = l.SHIP_INFORMATION,
	draw = function()
		ui.withStyleVars({ ItemSpacing = Vector2(8, 6) }, function()
			shipStats()
		end)
	end
})

local TURRET_MODE_NAMES = {
	[0] = "Target Only",
	[1] = "Fire At Will",
	[2] = "Forward Only",
	[3] = "Hold Fire",
}

table.insert(equipmentWidget.tabs, {
	name = "Power & Modules",
	draw = function()
		local player = Game.player
		local okPB, PowerBudget = pcall(require, 'PowerBudget')
		if not player or not okPB or not PowerBudget then return end

		local hp = player.AreHardpointsDeployed and player:AreHardpointsDeployed() or false
		local pb = PowerBudget.Compute(player, hp, player.shipId)
		local cap = math.max(0.1, pb.capacityMW)
		local activePct = pb.activeDrawMW / cap * 100
		local retractedPct = pb.retractedDrawMW / cap * 100
		local deployedPct = pb.deployedDrawMW / cap * 100
		local headerCol = (pb.overload or pb.retractedOverload) and ui.theme.colors.alertRed
			or (pb.deployedOverload and ui.theme.colors.alertYellow or ui.theme.colors.uiPrimaryLight)

		ui.withFont(ui.fonts.pionillium.heading, function()
			ui.textColored(headerCol, string.format(
				"Reactor: %.1f MW  |  Retracted: %.1f MW (%.0f%%)  |  Deployed: %.1f MW (%.0f%%)",
				pb.capacityMW, pb.retractedDrawMW, retractedPct, pb.deployedDrawMW, deployedPct))
		end)

		ui.withFont(ui.fonts.pionillium.details, function()
			ui.textColored(ui.theme.colors.uiPrimaryLight, string.format(
				"Active Draw: %.1f MW (%.0f%%)  |  Hardpoints: %s",
				pb.activeDrawMW, activePct, hp and "DEPLOYED" or "STOWED"))

			if player:GetFlightState() == "FLYING" and player.ToggleHardpoints then
				ui.sameLine(0, 12)
				local hpBtnLabel = (hp and "Retract Hardpoints" or "Deploy Hardpoints") .. "##pwr_hp_toggle"
				if ui.button(hpBtnLabel, nil, hp and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
					player:ToggleHardpoints()
					ui.playSfx("OK")
				end
			end

			local equipSet = player:GetComponent("EquipSet")
			local hasTurret = false
			if equipSet then
				for _, w in ipairs(equipSet:GetInstalledOfType("weapon")) do
					if w.mount_mode == 2 then
						hasTurret = true
						break
					end
				end
			end
			if hasTurret then
				local gm = player:GetComponent("GunManager")
				if gm and gm.GetTurretMode and gm.CycleTurretMode then
					local tMode = gm:GetTurretMode()
					ui.sameLine(0, 10)
					if ui.button(string.format("Turret Mode: %s##pwr_turret_mode", TURRET_MODE_NAMES[tMode] or "Target Only")) then
						gm:CycleTurretMode()
						ui.playSfx("OK")
					end
				end
			end
		end)

		ui.textColored(ui.theme.colors.fontDim, "Reactor output drops with wear/damage. Priority 1 = Critical (never shed); exceeding 100% (e.g. deploying weapons) sheds P4 -> P3 -> P2 automatically.")
		if player.IsThrustersPowerOffline and player:IsThrustersPowerOffline() then
			ui.textColored(ui.theme.colors.alertRed, "WARNING: Thrusters unpowered — propulsion disabled.")
		end
		ui.separator()

		local mods = {}
		for _, m in ipairs(pb.modules) do
			if m.draw > 0 then
				table.insert(mods, m)
			end
		end
		table.sort(mods, function(a, b)
			if a.priority ~= b.priority then return a.priority < b.priority end
			return tostring(a.slotId) < tostring(b.slotId)
		end)

		if #mods == 0 then
			ui.textColored(ui.theme.colors.fontDim, "No power-drawing modules installed.")
			return
		end

		ui.withFont(ui.fonts.pionillium.body, function()
			if ui.beginTable("##PowerModulesTable", 5, { "BordersInnerH", "RowBg", "ScrollY" }) then
				local rescale = ui.rescaleUI(Vector2(1, 1))
				ui.tableSetupColumn("Module", { "WidthStretch" })
				ui.tableSetupColumn("Draw", { "WidthFixed" }, 76 * rescale.x)
				ui.tableSetupColumn("Status", { "WidthFixed" }, 96 * rescale.x)
				ui.tableSetupColumn("Priority", { "WidthFixed" }, 120 * rescale.x)
				ui.tableSetupColumn("Power", { "WidthFixed" }, 62 * rescale.x)
				ui.tableHeadersRow()

				for idx, m in ipairs(mods) do
					local eq = m.equip
					local name = (eq and eq.GetName and eq:GetName()) or tostring(m.slotId)
					local statusStr = "ONLINE"
					local statusCol = ui.theme.colors.alertGreen or ui.theme.colors.uiPrimaryLight
					if not m.enabled then
						statusStr = "DISABLED"
						statusCol = ui.theme.colors.fontDim
					elseif m.standby then
						statusStr = "STANDBY"
						statusCol = ui.theme.colors.fontDim
					elseif m.offline then
						statusStr = string.format("SHED (P%d)", m.priority)
						statusCol = ui.theme.colors.alertRed
					end

					ui.tableNextRow()
					ui.tableNextColumn()
					ui.text(name)

					ui.tableNextColumn()
					ui.text(string.format("%.2f MW", m.draw))

					ui.tableNextColumn()
					ui.textColored(statusCol, statusStr)

					ui.tableNextColumn()
					for p = 1, 4 do
						local activePrio = (m.priority == p)
						if ui.button(string.format("%d##prio_%d_%d", p, idx, p), Vector2(24 * rescale.x, 0),
							activePrio and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
							eq.powerPriority = p
							PowerBudget.Recalculate(player)
							ui.playSfx("OK")
						end
						if p < 4 then ui.sameLine(0, 2) end
					end

					ui.tableNextColumn()
					local toggleLabel = (m.enabled and "ON" or "OFF") .. "##pwr_" .. tostring(idx)
					if ui.button(toggleLabel, Vector2(52 * rescale.x, 0),
						m.enabled and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled) then
						eq.powerEnabled = not m.enabled
						PowerBudget.Recalculate(player)
						ui.playSfx("OK")
					end
				end

				ui.endTable()
			end
		end)
	end
})

InfoView:registerView({
	id = "shipInfo",
	name = l.SHIP_INFORMATION,
	icon = ui.theme.icons.info,
	tabAlign = "right",
	showView = true,
	draw = function()
		equipmentWidget:draw()
	end,
	refresh = function()
		equipmentWidget.ship = Game.player
		equipmentWidget.showShipNameEdit = true
		equipmentWidget.showEmptySlots = false
		equipmentWidget:refresh()
	end,
	debugReload = function()
		equipmentWidget:debugReload()
		package.reimport()
	end
})

Event.Register("onShipTypeChanged", function(ship)
	if ship == Game.player then
		equipmentWidget.ship = Game.player
		equipmentWidget:refresh()
	end
end)
