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
	local hyperdrive    =  equipSet:GetInstalledOfType("hyperdrive")[1]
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

table.insert(equipmentWidget.tabs, {
	name = "Power & Modules",
	draw = function()
		local player = Game.player
		local okPB, PowerBudget = pcall(require, 'PowerBudget')
		if not player or not okPB or not PowerBudget then return end

		local hp = player.AreHardpointsDeployed and player:AreHardpointsDeployed() or false
		local pb = PowerBudget.Compute(player, hp, player.shipId)
		local pct = pb.capacityMW > 0 and (pb.activeDrawMW / pb.capacityMW * 100) or 0
		local headerCol = pb.overload and ui.theme.colors.alertRed or ui.theme.colors.uiPrimaryLight

		ui.withFont(ui.fonts.pionillium.heading, function()
			ui.textColored(headerCol, string.format("Reactor Output: %.1f MW  |  Active Draw: %.1f MW (%.0f%%)  |  Hardpoints: %s",
				pb.capacityMW, pb.activeDrawMW, pct, hp and "DEPLOYED" or "STOWED"))
		end)
		ui.textColored(ui.theme.colors.fontDim, "Priority 1 = Critical (never shed). When over 100%, Priority 4 -> 3 -> 2 modules shed automatically.")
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

		ui.withFont(ui.fonts.pionillium.body, function()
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

				ui.text(string.format("%-28s  %.2f MW", name:sub(1, 28), m.draw))
				ui.sameLine()
				ui.textColored(statusCol, string.format("[%s]", statusStr))
				ui.sameLine()
				for p = 1, 4 do
					local activePrio = (m.priority == p)
					if ui.button(string.format("%d##prio_%d_%d", p, idx, p), nil, activePrio and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
						eq.powerPriority = p
						PowerBudget.Recalculate(player)
					end
					if p < 4 then ui.sameLine(0, 2) end
				end
				ui.sameLine()
				local toggleLabel = (m.enabled and "ON" or "OFF") .. "##pwr_" .. tostring(idx)
				if ui.button(toggleLabel, nil, m.enabled and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled) then
					eq.powerEnabled = not m.enabled
					PowerBudget.Recalculate(player)
				end
			end
		end)
	end
})

InfoView:registerView({
	id = "shipInfo",
	name = l.SHIP_INFORMATION,
	icon = ui.theme.icons.info,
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
