-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Engine = require 'Engine'
local Lang = require 'Lang'
local Game = require 'Game'
local Comms = require 'Comms'
local Event = require 'Event'
local Mission = require 'Mission'
local MissionUtils = require 'modules.MissionUtils'
local Passengers = require 'Passengers'
local Format = require 'Format'
local Serializer = require 'Serializer'
local Character = require 'Character'
local ShipBuilder = require 'modules.MissionUtils.ShipBuilder'
local ShipDef = require 'ShipDef'
local utils = require 'utils'
local PlayerState = require 'PlayerState'
local FactionStanding = require 'FactionStanding'

local PirateTemplate = MissionUtils.ShipTemplates.GenericPirate

-- Get the language resource
local l = Lang.GetResource("module-taxi")
local lc = Lang.GetResource 'core'

-- don't produce missions for further than this many light years away
local max_taxi_dist = 40
-- typical reward for taxi service to a system max_taxi_dist away (rebalanced for real-time economy & taxation)
local typical_reward = 200 * max_taxi_dist
-- max number of passengers per trip
local max_group = 10

local num_corporations = 12
local num_pirate_taunts = 4
local num_deny = 8

local flavours = {
	{
		single = false,  -- flavour 0-2 are for groups
		urgency = 0,
		risk = 0.001,
		role = "civilian",
	}, {
		single = false,
		urgency = 0,
		risk = 0,
		role = "logistics",
		useCorp = true,
	}, {
		single = false,
		urgency = 0,
		risk = 0,
		role = "logistics",
		org = "Corporate Travel",
	}, {
		single = true,  -- flavour 3- are for single persons
		urgency = 0.13,
		risk = 0.73,
		role = "civilian",
	}, {
		single = true,
		urgency = 0.3,
		risk = 0.02,
		role = "broker",
		org = "Independent Trade",
	}, {
		single = true,
		urgency = 0.1,
		risk = 0.05,
		role = "civilian",
		org = "Private Charter",
	}, {
		single = true,
		urgency = 0.02,
		risk = 0.07,
		role = "journalist",
		org = "Galactic Press Freelance",
	}, {
		single = true,
		urgency = 0.15,
		risk = 1,
		role = "syndicate",
		org = "Private Security Detail",
		covert = true,
	}, {
		single = true,
		urgency = 0.5,
		risk = 0.001,
		role = "civilian",
	}, {
		single = true,
		urgency = 0.85,
		risk = 0.20,
		role = "syndicate",
		org = "Private Charter",
		covert = true,
	}, {
		single = true,
		urgency = 0.9,
		risk = 0.40,
		role = "syndicate",
		org = "Confidential Charter",
		covert = true,
	}, {
		single = true,
		urgency = 1,
		risk = 0.31,
		role = "logistics",
		org = "Industrial Inspectorate",
	}, {
		single = true,
		urgency = 0,
		risk = 0.17,
		role = "civilian",
	}
}

-- add strings to flavours
for i = 1,#flavours do
	local f = flavours[i]
	f.adtitle    = l["FLAVOUR_" .. i-1 .. "_ADTITLE"]
	f.adtext     = l["FLAVOUR_" .. i-1 .. "_ADTEXT"]
	f.introtext  = l["FLAVOUR_" .. i-1 .. "_INTROTEXT"]
	f.whysomuch  = l["FLAVOUR_" .. i-1 .. "_WHYSOMUCH"]
	f.howmany    = l["FLAVOUR_" .. i-1 .. "_HOWMANY"]
	f.danger     = l["FLAVOUR_" .. i-1 .. "_DANGER"]
	f.successmsg = l["FLAVOUR_" .. i-1 .. "_SUCCESSMSG"]
	f.failuremsg = l["FLAVOUR_" .. i-1 .. "_FAILUREMSG"]
	f.wherearewe = l["FLAVOUR_" .. i-1 .. "_WHEREAREWE"]
end

local ads = {}
local missions = {}
local passengers = 0

local add_passengers = function (group)
	for i = 1, #group do
		Passengers.EmbarkPassenger(Game.player, group[i])
	end
	passengers = passengers + #group
end

local remove_passengers = function (group)
	for i = 1, #group do
		Passengers.DisembarkPassenger(Game.player, group[i])
	end
	passengers = passengers - #group
end

local isQualifiedFor = function(reputation, ad)
	return reputation >= 16 or
		(ad.risk <  0.002 and ad.urgency < 0.3 and reputation >= 0) or
		(ad.risk <  0.2   and ad.urgency < 0.5 and reputation >= 4) or
		(ad.risk <= 0.6   and ad.urgency < 0.6 and reputation >= 8) or
		false
end

local onChat = function (form, ref, option)
	local ad = ads[ref]

	form:Clear()

	if option == -1 then
		form:Close()
		return
	end

	local qualified = isQualifiedFor(Character.persistent.player.reputation, ad)

	if not ad or MissionUtils.IsAdExpired(ad, Game.time) then
		form:RemoveAdvertOnClose()
		form:SetMessage(l.EXPIRED or "This posting has expired.")
		return
	end

	form:SetFace(ad.client)

	if not qualified then
		local introtext = l["DENY_"..Engine.rand:Integer(1,num_deny)-1]
		form:SetMessage(introtext)
		return
	end

	form:AddNavButton(ad.location)

	if option == 0 then
		local sys   = ad.location:GetStarSystem()

		local introtext = string.interp(flavours[ad.flavour].introtext, {
			name     = ad.client.name,
			cash     = Format.Money(ad.reward,false),
			system   = sys.name,
			sectorx  = ad.location.sectorX,
			sectory  = ad.location.sectorY,
			sectorz  = ad.location.sectorZ,
			dist     = string.format("%.2f", ad.dist),
		})

		form:SetMessage(introtext)

	elseif option == 1 then
		local corporation = ad.corporation or l["CORPORATIONS_"..Engine.rand:Integer(1,num_corporations)-1]
		local whysomuch = string.interp(flavours[ad.flavour].whysomuch, {
			corp     = corporation,
		})

		form:SetMessage(whysomuch)

	elseif option == 2 then
		local howmany = string.interp(flavours[ad.flavour].howmany, {
			group  = ad.group,
		})

		form:SetMessage(howmany)

	elseif option == 3 then
		if Passengers.CountFreeBerths(Game.player) < ad.group then
			form:SetMessage(l.YOU_DO_NOT_HAVE_ENOUGH_CABIN_SPACE_ON_YOUR_SHIP)
			form:RemoveNavButton()
			return
		end

		form:RemoveAdvertOnClose()

		ads[ref] = nil

		local group = {}

		local passengerOpts = { role = flavours[ad.flavour].role, org = ad.corporation or flavours[ad.flavour].org }
		for i = 1, ad.group do
			table.insert(group, Character.New(passengerOpts))
		end

		add_passengers(group)

		local mission = {
			type	 = "Taxi",
			client	 = ad.client,
			start    = ad.station.path,
			location = ad.location,
			destination = ad.location,
			risk	 = ad.risk,
			reward	 = ad.reward,
			due      = ad.due,
			group	 = group,
			flavour	 = ad.flavour,
			factionName     = ad.factionName,
			destFactionName = ad.destFactionName,
		}

		mission = Mission.New(mission)
		table.insert(missions, mission)
		MissionUtils.SetupOverdueTimer(mission)

		form:SetMessage(l.EXCELLENT)

		return
	elseif option == 4 then
		if flavours[ad.flavour].single then
			form:SetMessage(l.I_MUST_BE_THERE_BEFORE..Format.Date(ad.due))
		else
			form:SetMessage(l.WE_WANT_TO_BE_THERE_BEFORE..Format.Date(ad.due))
		end

	elseif option == 5 then
		form:SetMessage(flavours[ad.flavour].danger)
	end

	form:AddOption(l.WHY_SO_MUCH_MONEY, 1)
	form:AddOption(l.HOW_MANY_OF_YOU_ARE_THERE, 2)
	form:AddOption(l.HOW_SOON_YOU_MUST_BE_THERE, 4)
	form:AddOption(l.WILL_I_BE_IN_ANY_DANGER, 5)
	form:AddOption(l.COULD_YOU_REPEAT_THE_ORIGINAL_REQUEST, 0)
	form:AddOption(l.OK_AGREED, 3)
end

local onDelete = function (ref)
	ads[ref] = nil
end

local isEnabled = function (ref)
	return ads[ref] ~= nil and isQualifiedFor(Character.persistent.player.reputation, ads[ref])
end

local placeAdvert = function (station, ad)
	local desc = string.interp(flavours[ad.flavour].adtext, {
		system	= ad.location:GetStarSystem().name,
		cash	= Format.Money(ad.reward,false),
	})

	local ref = station:AddAdvert({
		title = flavours[ad.flavour].adtitle,
		description = desc,
		icon        = ad.urgency >=  0.8 and "taxi_urgent" or "taxi",
		due         = ad.due,
		reward      = ad.reward,
		location    = ad.location,
		onChat      = onChat,
		onDelete    = onDelete,
		isEnabled   = isEnabled})
	ads[ref] = ad
end

local nearbysystems
local makeAdvert = function (station)
	local reward, due, location, timeout
	local issuingFaction = MissionUtils.GetSystemFactionName()
	local flavour = Engine.rand:Integer(1,#flavours)
	if flavours[flavour].covert and Engine.rand:Number(0, 1) > math.min(0.95, 0.25 + Game.system.lawlessness) then
		flavour = Engine.rand:Integer(1,#flavours)
	end
	local flav = flavours[flavour]
	local corporation = flav.useCorp and l["CORPORATIONS_"..Engine.rand:Integer(1,num_corporations)-1] or nil
	local client = Character.New({ role = flav.role, org = corporation or flav.org })
	local urgency = flav.urgency
	local risk = flav.risk
	local group = 1
	if not flav.single then
		group = Engine.rand:Integer(2,max_group)
	end

	if nearbysystems == nil then
		nearbysystems = Game.system:GetNearbySystems(max_taxi_dist, function (s) return #s:GetStationPaths() > 0 end)
	end
	if #nearbysystems == 0 then return end
	location = nearbysystems[Engine.rand:Integer(1,#nearbysystems)]
	local dist = location:DistanceTo(Game.system)
	reward = ((dist / max_taxi_dist) * typical_reward * (group / 2) * (1+risk) * (1+3*urgency) * Engine.rand:Number(0.8,1.2))
	if not flav.covert then
		reward = MissionUtils.ApplyFactionReward(reward, issuingFaction)
	end
	reward = utils.round(reward, 50)
	due = MissionUtils.TravelTime(dist) * (1.40 - 0.30 * urgency) * Engine.rand:Number(0.95, 1.15)
	timeout = MissionUtils.CalcBoardTimeout(Game.time, due, 36)
	due = utils.round(due + Game.time, 900)

	local destFaction = MissionUtils.GetSystemFactionName(location)

	local ad = {
		station		= station,
		flavour		= flavour,
		client		= client,
		corporation = corporation,
		location	= location.path,
		dist        = dist,
		due		    = due,
		timeout     = timeout,
		group		= group,
		risk		= risk,
		urgency		= urgency,
		reward		= reward,
		factionName     = issuingFaction,
		destFactionName = destFaction,
		faceseed	= Engine.rand:Integer(),
	}

	placeAdvert(station, ad)
end

local maxAdsForStation = function ()
	return math.clamp(1 + math.ceil(Game.system.population * 0.8), 2, 6)
end

local onCreateBB = function (station)
	local num = math.min(maxAdsForStation(), Engine.rand:Integer(0, math.ceil(Game.system.population)))
	for i = 1,num do
		if MissionUtils.CountStationAds(ads, station) >= maxAdsForStation() then break end
		makeAdvert(station)
	end
end

local onUpdateBB = function (station)
	for ref,ad in pairs(ads) do
		if ad.station == station and MissionUtils.IsAdExpired(ad, Game.time) then
			ad.station:RemoveAdvert(ref)
		end
	end
	if MissionUtils.CountStationAds(ads, station) < maxAdsForStation() and Engine.rand:Integer(24*60*60) < 60*60 then
		makeAdvert(station)
	end
end

local onEnterSystem = function (player)
	local syspath = Game.system.path

	for ref,mission in pairs(missions) do

		-- Since system names are not unique, player might jump into
		-- system with right name, but wrong coordinates
		if mission.status == "ACTIVE" and not mission.location:IsSameSystem(syspath) then
			local mission_system = mission.location:GetStarSystem()
			local current_system = syspath:GetStarSystem()
			if mission_system.name == current_system.name then
				Comms.ImportantMessage(l.WRONG_SYSTEM, mission.client.name)
			end
		end

		if mission.status == "ACTIVE" and mission.location:IsSameSystem(syspath) then

			local risk = flavours[mission.flavour].risk
			local ships = 0

			local riskmargin = Engine.rand:Number(-0.3,0.3) -- Add some random luck
			if risk >= (1 + riskmargin) then ships = 3
			elseif risk >= (0.7 + riskmargin) then ships = 2
			elseif risk >= (0.5 + riskmargin) then ships = 1
			end

			if ships < 1 and risk > 0 and Engine.rand:Integer(math.ceil(1/risk)) == 1 then ships = 1 end

			local shipdefs = utils.build_array(utils.filter(function (k,def) return def.tag == 'SHIP'
				and def.hyperdriveClass > 0 and def.roles.pirate end, pairs(ShipDef)))
			if #shipdefs == 0 then return end

			local ship

			while ships > 0 do
				ships = ships-1

				if Engine.rand:Number(1) <= risk then
					local threat = utils.round(10 + 25.0 * risk, 0.1)
					ship = ShipBuilder.MakeShipNear(Game.player, PirateTemplate, threat, 50, 100)
					assert(ship)

					ship:AIKill(Game.player)
				end
			end

			if ship then
				local pirate_greeting = string.interp(l["PIRATE_TAUNTS_"..Engine.rand:Integer(1,num_pirate_taunts)-1], { client = mission.client.name,})
				Comms.ImportantMessage(pirate_greeting, ship.label)
			end
		end

		if Game.time > mission.due then
			Comms.ImportantMessage(flavours[mission.flavour].wherearewe, mission.client.name)
		end
	end
end

local onLeaveSystem = function (ship)
	nearbysystems = nil
end

local onPlayerDocked = function (player, station)
	for ref,mission in pairs(missions) do
		if mission.location == Game.system.path or Game.time > mission.due then
			local oldReputation = Character.persistent.player.reputation
			local isCovert = flavours[mission.flavour] and flavours[mission.flavour].covert
			if Game.time > mission.due then
				mission.status = "FAILED"
				Comms.ImportantMessage(flavours[mission.flavour].failuremsg, mission.client.name)
				Character.persistent.player.reputation = Character.persistent.player.reputation - 2
				if not isCovert then
					FactionStanding.Adjust(mission.factionName, -3, "Passenger transport failed")
				end
			else
				mission.status = "COMPLETED"
				Comms.ImportantMessage(flavours[mission.flavour].successmsg, mission.client.name)
				PlayerState.AddMoney(mission.reward)
				local okTax, TaxAuthority = pcall(require, 'modules.Economy.TaxAuthority')
				if okTax and TaxAuthority and TaxAuthority.RecordBBSIncome then
					TaxAuthority.RecordBBSIncome(mission.reward, false)
				end
				Character.persistent.player.reputation = Character.persistent.player.reputation + 2
				if not isCovert then
					FactionStanding.ApplyMissionOutcome(mission.factionName, 2, mission.destFactionName, "Passenger transport completed")
				end
			end
			Event.Queue("onReputationChanged", oldReputation, Character.persistent.player.killcount,
				Character.persistent.player.reputation, Character.persistent.player.killcount)

			remove_passengers(mission.group)

			mission:Remove()
			missions[ref] = nil
		end
	end
end

---@param player Player
local onPlayerUndocked = function (player, station)
	for ref,mission in pairs(missions) do
        local numPassengers = Passengers.CheckEmbarked(player, mission.group)

        -- Lost a passenger somewhere along the way
        -- maybe we sold the equipment module with them inside?
        if numPassengers < #mission.group then
            remove_passengers(mission.group)

            mission.status = "FAILED"
            Comms.ImportantMessage(l.HEY_YOU_ARE_GOING_TO_PAY_FOR_THIS, mission.client.name)
            mission:Remove()
            missions[ref] = nil
        end
	end
end

local onReputationChanged = function (oldRep, oldKills, newRep, newKills)
	for ref,ad in pairs(ads) do
		local oldQualified = isQualifiedFor(oldRep, ad)
		if isQualifiedFor(newRep, ad) ~= oldQualified then
			Event.Queue("onAdvertChanged", ad.station, ref);
		end
	end
end

local loaded_data

local onGameStart = function ()
	ads = {}
	missions = {}
	passengers = 0

	if not loaded_data or not loaded_data.ads then return end

	for k,ad in pairs(loaded_data.ads) do
		if ad.station and ad.station:exists() and not MissionUtils.IsAdExpired(ad, Game.time) then
			if MissionUtils.CountStationAds(ads, ad.station) < maxAdsForStation() then
				placeAdvert(ad.station, ad)
			end
		end
	end

	missions = loaded_data.missions
	passengers = loaded_data.passengers

	for _, mission in pairs(missions) do
		MissionUtils.SetupOverdueTimer(mission)
	end

	loaded_data = nil
end

local onGameEnd = function ()
	nearbysystems = nil
end

local buildMissionDescription = function(mission)
	local ui = require 'pigui'

	local desc = {}
	local dist = Game.system and string.format("%.2f", Game.system:DistanceTo(mission.location)) or "???"

	desc.description = flavours[mission.flavour].introtext:interp({
		name   = mission.client.name,
		system = mission.location:GetStarSystem().name,
		sectorx = mission.location.sectorX,
		sectory = mission.location.sectorY,
		sectorz = mission.location.sectorZ,
		cash   = Format.Money(mission.reward,false),
		dist  = dist
	})

	desc.client = mission.client
	desc.location = mission.location

	desc.details = {
		{ l.FROM, ui.Format.SystemPath(mission.start) },
		{ l.TO, ui.Format.SystemPath(mission.location) },
		{ l.GROUP_DETAILS, string.interp(flavours[mission.flavour].howmany, {group = #mission.group}) },
		{ l.DEADLINE, ui.Format.Date(mission.due) },
		{ l.DANGER, flavours[mission.flavour].danger },
		{ l.DISTANCE, dist.." "..lc.UNIT_LY }
	}

	return desc
end

local serialize = function ()
	return { ads = ads, missions = missions, passengers = passengers }
end

local unserialize = function (data)
	loaded_data = data
end

Event.Register("onCreateBB", onCreateBB)
Event.Register("onUpdateBB", onUpdateBB)
Event.Register("onEnterSystem", onEnterSystem)
Event.Register("onLeaveSystem", onLeaveSystem)
Event.Register("onPlayerUndocked", onPlayerUndocked)
Event.Register("onPlayerDocked", onPlayerDocked)
Event.Register("onGameStart", onGameStart)
Event.Register("onGameEnd", onGameEnd)
Event.Register("onReputationChanged", onReputationChanged)

Mission.RegisterType('Taxi',l.TAXI, buildMissionDescription)

Serializer:Register("Taxi", serialize, unserialize)
