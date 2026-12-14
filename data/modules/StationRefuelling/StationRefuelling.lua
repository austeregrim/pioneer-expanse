-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Lang = require 'Lang'
local Game = require 'Game'
local Comms = require 'Comms'
local Event = require 'Event'
local Format = require 'Format'
local PlayerState = require 'PlayerState'

local l = Lang.GetResource("module-stationrefuelling")

local minimum_fee = 1
local maximum_fee = 6

local calculateFee = function ()
	local baseFee = math.clamp(math.ceil(Game.system.population * 3), minimum_fee, maximum_fee)
	local mult = 1.0
	local facName = Game.system and Game.system.faction and Game.system.faction.name
	if facName and facName ~= "" then
		local okPE, PoliticsEngine = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
		if okPE and PoliticsEngine and PoliticsEngine.GetDockingFeeMultiplier then
			local okM, m = pcall(PoliticsEngine.GetDockingFeeMultiplier, facName)
			if okM and type(m) == "number" and m > 0 then
				mult = m
			end
		end
	end
	return math.clamp(math.floor(baseFee * mult + 0.5), 1, 30)
end


local onShipDocked = function (ship, station)
	if not ship:IsPlayer() then
		ship:SetFuelPercent(100) -- refuel NPCs for free.
		local drive = ship.GetInstalledHyperdrive and ship:GetInstalledHyperdrive()
		if drive and drive.SetFuel and drive.GetMaxFuel then
			drive:SetFuel(ship, drive:GetMaxFuel())
		end
		local okSE, StockExchange = pcall(require, 'modules.Economy.StockExchange')
		if okSE and StockExchange and StockExchange.RecordLocalCommerce then
			StockExchange.RecordLocalCommerce({ kind = "REFUEL", tons = 4 })
		end
		return
	end
end

local onPlayerDocked = function(player, station)
	local fee = calculateFee()

	if PlayerState.GetMoney() < fee then
		if station.isGroundStation == true then
			Comms.Message(l.THIS_IS_STATION_YOU_DO_NOT_HAVE_ENOUGH_LANDING:interp({station = station.label,fee = Format.Money(fee)}))
		else
			Comms.Message(l.THIS_IS_STATION_YOU_DO_NOT_HAVE_ENOUGH_DOCKING:interp({station = station.label,fee = Format.Money(fee)}))
		end
		PlayerState.SetMoney(0)
	else
		if station.isGroundStation == true then
			Comms.Message(l.WELCOME_TO_STATION_FEE_DEDUCTED:interp({station = station.label,fee = Format.Money(fee)}))
		else
			Comms.Message(l.WELCOME_ABOARD_STATION_FEE_DEDUCTED:interp({station = station.label,fee = Format.Money(fee)}))
		end
		PlayerState.AddMoney(-fee)
		local okTax, TaxAuthority = pcall(require, 'modules.Economy.TaxAuthority')
		if okTax and TaxAuthority and TaxAuthority.RecordOperatingExpense then
			TaxAuthority.RecordOperatingExpense(fee, "FUEL", "Flagship Refuelling")
		end
		local okSE, StockExchange = pcall(require, 'modules.Economy.StockExchange')
		if okSE and StockExchange and StockExchange.RecordLocalCommerce then
			StockExchange.RecordLocalCommerce({ kind = "REFUEL", tons = math.max(2, fee * 2), isPlayer = true })
		end
	end
end

Event.Register("onShipDocked", onShipDocked)
Event.Register("onPlayerDocked", onPlayerDocked)
