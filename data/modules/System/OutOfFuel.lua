-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Lang = require 'Lang'
local Comms = require 'Comms'
local Event = require 'Event'

local l = Lang.GetResource("module-system")

local onShipFuelChanged = function (ship, state)
	if ship:IsPlayer() then
		if state == "WARNING" then
			Comms.ImportantMessage(l.YOUR_FUEL_TANK_IS_ALMOST_EMPTY)
		elseif state == "EMPTY" then
			Comms.ImportantMessage(l.YOUR_FUEL_TANK_IS_EMPTY)
			Event.Queue('onShipOutOfFuel', ship)
		end
	else
		if state == "EMPTY" then
			local fs = "?"
			if ship.GetFlightState then
				local ok, val = pcall(function() return ship:GetFlightState() end)
				if ok and val then fs = val end
			end
			local cmd = "?"
			if ship.GetCurrentAICommand then
				local ok, val = pcall(function() return ship:GetCurrentAICommand() end)
				if ok and val then cmd = val end
			end
			local nearLbl = ""
			if ship.FindNearestTo then
				local ok, body = pcall(function() return ship:FindNearestTo("PLANET") or ship:FindNearestTo("SPACESTATION") end)
				if ok and body and body.label then
					nearLbl = ", near " .. body.label
				end
			end
			print(('{label} ({id}) out of fuel [{fs}, {cmd}{near}]'):interp({label=ship.label,id=ship.shipId,fs=fs,cmd=cmd,near=nearLbl}))
			Event.Queue('onShipOutOfFuel', ship)
		end
	end
end

Event.Register("onShipFuelChanged", onShipFuelChanged)
