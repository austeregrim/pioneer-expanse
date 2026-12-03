-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Engine = require 'Engine'
local Lang = require 'Lang'
local Game = require 'Game'
local Space = require 'Space'
local Comms = require 'Comms'
local Event = require 'Event'
local Mission = require 'Mission'
local Format = require 'Format'
local Serializer = require 'Serializer'
local Character = require 'Character'
local utils = require 'utils'
local PlayerState = require 'PlayerState'
local FactionStanding = require 'FactionStanding'

local MissionUtils = require 'modules.MissionUtils'
local ShipBuilder = require 'modules.MissionUtils.ShipBuilder'

local l = Lang.GetResource("module-deliverpackage")
local lc = Lang.GetResource 'core'

-- don't produce missions for further than this many light years away
local max_delivery_dist = 30
-- typical reward for delivery to a system max_delivery_dist away (rebalanced for real-time economy & taxation)
local typical_reward = 120 * max_delivery_dist
-- typical reward for delivery to a local port
local typical_reward_local = 250
-- Minimum amount paid for very close deliveries
local min_local_dist_pay = 75

local num_pirate_taunts = 10
local num_deny = 8


local flavours = {
	{
		urgency = 0,
		risk = 0,
		localdelivery = false,
		role = "civilian",
	}, {
		urgency = 0.1,
		risk = 0,
		localdelivery = false,
		role = "civilian",
	}, {
		urgency = 0.6,
		risk = 0,
		localdelivery = false,
		role = "science",
		org = "Academic Research Grant",
	}, {
		urgency = 0.4,
		risk = 0.75,
		localdelivery = false,
		role = "syndicate",
		org = "Confidential Liaison",
		covert = true,
	}, {
		urgency = 0.1,
		risk = 0.1,
		localdelivery = false,
		role = "logistics",
		org = "Bedford Courier Services",
	}, {
		urgency = 0.1,
		risk = 0,
		localdelivery = true,
		role = "civilian",
	}, {
		urgency = 0.2,
		risk = 0,
		localdelivery = true,
		role = "civilian",
	}, {
		urgency = 0.4,
		risk = 0,
		localdelivery = true,
		role = "logistics",
		org = "Orbital Freight Exchange",
	}, {
		urgency = 0.6,
		risk = 0,
		localdelivery = true,
		role = "civilian",
	}, {
		urgency = 0.8,
		risk = 0,
		localdelivery = true,
		role = "broker",
		org = "Mercantile Distribution",
	}
}

-- add strings to flavours
for i = 1,#flavours do
	local f = flavours[i]
	f.adtitle       = l["FLAVOUR_" .. i-1 .. "_ADTITLE"]
	f.adtext        = l["FLAVOUR_" .. i-1 .. "_ADTEXT"]
	f.introtext     = l["FLAVOUR_" .. i-1 .. "_INTROTEXT"]
	f.whysomuchtext = l["FLAVOUR_" .. i-1 .. "_WHYSOMUCHTEXT"]
	f.successmsg    = l["FLAVOUR_" .. i-1 .. "_SUCCESSMSG"]
	f.failuremsg    = l["FLAVOUR_" .. i-1 .. "_FAILUREMSG"]
end

local ads = {}
local missions = {}

local isQualifiedFor = function(reputation, ad)
	return
		reputation >= 8 or
		ad.localdelivery or
		(ad.risk <  0.1 and ad.urgency <= 0.1) or
		(ad.risk <  0.5 and ad.urgency <= 0.5 and reputation >= 4) or
		false
end

-- Those are the jobs that can be done without reputation
local easyJobs = {}
local easyLocalJobs = {}
local easyNonLocalJobs = {}
for i = 1,#flavours do
	if isQualifiedFor(-1000, flavours[i]) then
		table.insert(easyJobs, i)
		if flavours[i].localdelivery then
			table.insert(easyLocalJobs, i)
		else
			table.insert(easyNonLocalJobs, i)
		end
	end
end

local getRiskMsg = function(risk)
	if risk <= 0.1 then
		return l.I_HIGHLY_DOUBT_IT
	elseif risk > 0.1 and risk <= 0.3 then
		return l.NOT_ANY_MORE_THAN_USUAL
	elseif risk > 0.3 and risk <= 0.6 then
		return l.THIS_IS_A_VALUABLE_PACKAGE_YOU_SHOULD_KEEP_YOUR_EYES_OPEN
	elseif risk > 0.6 and risk <= 0.8 then
		return l.IT_COULD_BE_DANGEROUS_YOU_SHOULD_MAKE_SURE_YOURE_ADEQUATELY_PREPARED
	elseif risk > 0.8 and risk <= 1 then
		return l.THIS_IS_VERY_RISKY_YOU_WILL_ALMOST_CERTAINLY_RUN_INTO_RESISTANCE
	end
end

local onChat = function (form, ref, option)
	local ad = ads[ref]

	form:Clear()

	if option == -1 then
		form:Close()
		return
	end

	if not ad or MissionUtils.IsAdExpired(ad, Game.time) then
		form:RemoveAdvertOnClose()
		form:SetMessage(l.EXPIRED or "This posting has expired.")
		return
	end

	local qualified = isQualifiedFor(Character.persistent.player.reputation, ad)

	form:SetFace(ad.client)

	if not qualified then
		local introtext = l["DENY_"..Engine.rand:Integer(1,num_deny)-1]
		form:SetMessage(introtext)
		return
	end

	form:AddNavButton(ad.location)

	if option == 0 then

		local sys   = ad.location:GetStarSystem()
		local sbody = ad.location:GetSystemBody()

		local introtext = string.interp(flavours[ad.flavour].introtext, {
			name     = ad.client.name,
			cash     = Format.Money(ad.reward,false),
			starport = sbody.name,
			system   = sys.name,
			sectorx  = ad.location.sectorX,
			sectory  = ad.location.sectorY,
			sectorz  = ad.location.sectorZ,
			dist     = string.format("%.2f", ad.dist),
		})
		form:SetMessage(introtext)

	elseif option == 1 then
		form:SetMessage(flavours[ad.flavour].whysomuchtext)

	elseif option == 2 then
		form:SetMessage(l.IT_MUST_BE_DELIVERED_BY..Format.Date(ad.due))

	elseif option == 4 then
		form:SetMessage(getRiskMsg(ad.risk))

	elseif option == 3 then
		form:RemoveAdvertOnClose()

		ads[ref] = nil

		local mission = {
			type	 = "Delivery",
			client	 = ad.client,
			location = ad.location,
			destination = ad.location,
			risk	 = ad.risk,
			reward	 = ad.reward,
			due	 = ad.due,
			flavour	 = ad.flavour,
			factionName     = ad.factionName,
			destFactionName = ad.destFactionName,
		}

		mission = Mission.New(mission)
		table.insert(missions, mission)
		MissionUtils.SetupOverdueTimer(mission)

		form:SetMessage(l.EXCELLENT_I_WILL_LET_THE_RECIPIENT_KNOW_YOU_ARE_ON_YOUR_WAY)

		return
	end

	form:AddOption(l.WHY_SO_MUCH_MONEY, 1)
	form:AddOption(l.HOW_SOON_MUST_IT_BE_DELIVERED, 2)
	form:AddOption(l.WILL_I_BE_IN_ANY_DANGER, 4)
	form:AddOption(l.COULD_YOU_REPEAT_THE_ORIGINAL_REQUEST, 0)
	form:AddOption(l.OK_AGREED, 3)
end

local onDelete = function (ref)
	ads[ref] = nil
end

local isEnabled = function (ref)
	return ads[ref] ~= nil and isQualifiedFor(Character.persistent.player.reputation, ads[ref])
end

local nearbysystems

local findNearbyStations = function (station, minDist, maxDist)
	local nearbystations = {}
	for _,s in ipairs(Game.system:GetStationPaths()) do
		if s ~= station.path then
			local dist = station:DistanceTo(Space.GetBody(s.bodyIndex))
			if dist >= minDist and dist <= maxDist then
				table.insert(nearbystations, { s, dist })
			end
		end
	end
	return nearbystations
end

local placeAdvert = function (station, ad)
	ad.desc = string.interp(flavours[ad.flavour].adtext, {
		system	= ad.location:GetStarSystem().name,
		cash	= Format.Money(ad.reward,false),
		starport = ad.location:GetSystemBody().name,
	})

	local ref = station:AddAdvert({
		title       = flavours[ad.flavour].adtitle,
		description = ad.desc,
		icon        = ad.urgency >=  0.8 and "delivery_urgent" or "delivery",
		due         = ad.due,
		reward      = ad.reward,
		location    = ad.location,
		onChat      = onChat,
		onDelete    = onDelete,
		isEnabled   = isEnabled })
	ads[ref] = ad
end

-- return statement is the created advert or nil
local makeAdvert = function (station, manualFlavour, nearbystations)
	local reward, due, location, dist, timeout
	local issuingFaction = MissionUtils.GetSystemFactionName()

	-- set flavour manually if a second arg is given
	local flavour = manualFlavour or Engine.rand:Integer(1,#flavours)
	if not manualFlavour and flavours[flavour].covert and Engine.rand:Number(0, 1) > math.min(0.95, 0.25 + Game.system.lawlessness) then
		flavour = Engine.rand:Integer(1,#flavours)
	end

	local flav = flavours[flavour]
	local client = Character.New({ role = flav.role, org = flav.org })

	local urgency = flav.urgency
	local risk = flav.risk

	if flav.localdelivery then
		if nearbystations == nil then
			-- discard stations closer than 1000m and further than 20AU
			nearbystations = findNearbyStations(station, 1000, 1.4960e11 * 20)
		end
		if #nearbystations == 0 then return nil end
		location, dist = table.unpack(nearbystations[Engine.rand:Integer(1,#nearbystations)])
		reward = typical_reward_local + math.max(math.sqrt(dist) / 15000, min_local_dist_pay) * (1.5+urgency)
		due = (8*3600 + MissionUtils.TravelTimeLocal(dist)) * (1.4 - 0.5*urgency) * Engine.rand:Number(0.9,1.1)
	else
		if nearbysystems == nil then
			nearbysystems = MissionUtils.GetNearbyStationPaths(Game.system, max_delivery_dist)
		end
		if #nearbysystems == 0 then return nil end
		location = nearbysystems[Engine.rand:Integer(1,#nearbysystems)]
		dist = location:DistanceTo(Game.system)
		reward = ((dist / max_delivery_dist) * typical_reward * (1+risk) * (1.5+urgency) * Engine.rand:Number(0.8,1.2))
		due = MissionUtils.TravelTime(dist, location) * (1.45 - 0.35*urgency) * Engine.rand:Number(0.95, 1.15)
	end
	if not flav.covert then
		reward = MissionUtils.ApplyFactionReward(reward, issuingFaction)
	end
	reward = utils.round(reward, 5)
	timeout = MissionUtils.CalcBoardTimeout(Game.time, due, flav.localdelivery and 12 or 36)
	due = utils.round(due + Game.time, 900)

	local destFaction = MissionUtils.GetSystemFactionName(location)

	local ad = {
		station		= station,
		flavour		= flavour,
		client		= client,
		location	= location,
		localdelivery = flav.localdelivery,
		dist        = dist,
		due			= due,
		timeout     = timeout,
		risk		= risk,
		urgency		= urgency,
		reward		= reward,
		factionName     = issuingFaction,
		destFactionName = destFaction,
		faceseed	= Engine.rand:Integer(),
	}

	placeAdvert(station, ad)

	-- successfully created an advert, return non-nil
	return ad
end

local maxAdsForStation = function ()
	return math.clamp(2 + math.ceil(Game.system.population), 3, 8)
end

local onCreateBB = function (station)
	if nearbysystems == nil then
		nearbysystems = MissionUtils.GetNearbyStationPaths(Game.system, max_delivery_dist)
	end
	local nearbystations = findNearbyStations(station, 1000, 1.4960e11 * 20)
	local num = math.min(maxAdsForStation(), Engine.rand:Integer(0, math.ceil(Game.system.population)))
	local numAchievableJobs = 0
	local reputation = Character.persistent.player.reputation
	local canHyperspace = Game.player.maxHyperspaceRange > 0

	for i = 1,num do
		if MissionUtils.CountStationAds(ads, station) >= maxAdsForStation() then break end
		local ad = makeAdvert(station, nil, nearbystations)
		if ad and isQualifiedFor(reputation, ad) and (ad.localdelivery or canHyperspace) then
			numAchievableJobs = numAchievableJobs + 1
		end
	end

	-- make sure a player with low reputation will have at least one
	-- job that does not require reputation on the BBS
	if numAchievableJobs < 1 and (#nearbystations > 0 or (#nearbysystems > 0 and canHyperspace)) then
		local ad
		if #nearbystations > 0 and #nearbysystems > 0 and canHyperspace then
			ad = makeAdvert(station, easyJobs[Engine.rand:Integer(1,#easyJobs)], nearbystations)
		elseif #nearbystations > 0 then
			ad = makeAdvert(station, easyLocalJobs[Engine.rand:Integer(1,#easyLocalJobs)], nearbystations)
		else
			ad = makeAdvert(station, easyNonLocalJobs[Engine.rand:Integer(1,#easyNonLocalJobs)], nearbystations)
		end
		assert(ad, "Could not create easy job")   -- We checked preconditions, so we should have a job now
	end
end

local onUpdateBB = function (station)
	for ref,ad in pairs(ads) do
		if ad.station == station and MissionUtils.IsAdExpired(ad, Game.time) then
			ad.station:RemoveAdvert(ref)
		end
	end
	if MissionUtils.CountStationAds(ads, station) < maxAdsForStation() and Engine.rand:Integer(12*60*60) < 60*60 then
		makeAdvert(station)
	end
end

local onEnterSystem = function (player)
	local syspath = Game.system.path

	for ref,mission in pairs(missions) do
		if mission.status == "ACTIVE" and mission.location:IsSameSystem(syspath) then
			local risk = flavours[mission.flavour].risk
			local ships = 0

			local riskmargin = Engine.rand:Number(-0.3,0.3) -- Add some random luck
			if risk >= (1 + riskmargin) then ships = 3
			elseif risk >= (0.7 + riskmargin) then ships = 2
			elseif risk >= (0.5 + riskmargin) then ships = 1
			end

			-- if there is some risk and still no ships, flip a tricoin
			if ships < 1 and risk >= 0.2 and Engine.rand:Integer(2) == 1 then ships = 1 end

			local ship

			while ships > 0 do
				ships = ships-1

				if Engine.rand:Number(1) <= risk then
					local threat = 10.0 + mission.risk * 25.0
					ship = ShipBuilder.MakeShipNear(Game.player, MissionUtils.ShipTemplates.WeakPirate, threat, 50, 100)
					assert(ship)

					ship:AIKill(Game.player)
				end
			end

			if ship then
				local pirate_greeting = string.interp(l["PIRATE_TAUNTS_"..Engine.rand:Integer(1,num_pirate_taunts)-1], {
					client = mission.client.name, location = mission.location:GetSystemBody().name,})
				Comms.ImportantMessage(pirate_greeting, ship.label)
			end
		end
	end
end

local onLeaveSystem = function (ship)
	nearbysystems = nil
end

local onPlayerDocked = function (player, station)
	for ref,mission in pairs(missions) do

		if mission.location == station.path then
			local reward
			if flavours[mission.flavour].localdelivery then
				reward = 0.5
			else
				reward = 1
			end

			local oldReputation = Character.persistent.player.reputation
			local flav = flavours[mission.flavour]
			local isLocal = flav and flav.localdelivery
			local isCovert = flav and flav.covert
			if Game.time > mission.due then
				mission.status = "FAILED"
				Comms.ImportantMessage(flav.failuremsg, mission.client.name)
				Character.persistent.player.reputation = Character.persistent.player.reputation - reward
				if not isCovert then
					FactionStanding.Adjust(mission.factionName, -(isLocal and 2 or 3), "Package delivery failed")
				end
			else
				mission.status = "COMPLETED"
				Comms.ImportantMessage(flav.successmsg, mission.client.name)
				PlayerState.AddMoney(mission.reward)
				local okTax, TaxAuthority = pcall(require, 'modules.Economy.TaxAuthority')
				if okTax and TaxAuthority and TaxAuthority.RecordBBSIncome then
					TaxAuthority.RecordBBSIncome(mission.reward, false)
				end
				Character.persistent.player.reputation = Character.persistent.player.reputation + reward
				if not isCovert then
					FactionStanding.ApplyMissionOutcome(mission.factionName, isLocal and 1 or 2, mission.destFactionName, "Package delivery completed")
				end
			end
			Event.Queue("onReputationChanged", oldReputation, Character.persistent.player.killcount,
				Character.persistent.player.reputation, Character.persistent.player.killcount)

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

	if not loaded_data or not loaded_data.ads then return end

	for k,ad in pairs(loaded_data.ads) do
		if ad.station and ad.station:exists() and not MissionUtils.IsAdExpired(ad, Game.time) then
			if MissionUtils.CountStationAds(ads, ad.station) < maxAdsForStation() then
				placeAdvert(ad.station, ad)
			end
		end
	end

	missions = loaded_data.missions

	for _, mission in pairs(missions) do
		MissionUtils.SetupOverdueTimer(mission)
	end

	loaded_data = nil
end

local buildMissionDescription = function(mission)
	local ui = require 'pigui'
	local desc = {}

	local dist = Game.system and string.format("%.2f", Game.system:DistanceTo(mission.location)) or "???"

	desc.description = (flavours[mission.flavour].introtext):interp({
		name		= mission.client.name,
		starport	= mission.location:GetSystemBody().name,
		system		= mission.location:GetStarSystem().name,
		sectorx		= mission.location.sectorX,
		sectory		= mission.location.sectorY,
		sectorz		= mission.location.sectorZ,
		cash		= ui.Format.Money(mission.reward,false),
		dist		= dist})

	desc.details = {
		{ l.SPACEPORT, mission.location:GetSystemBody().name },
		{ l.SYSTEM, ui.Format.SystemPath(mission.location) },
		{ l.DEADLINE, ui.Format.Date(mission.due) },
		{ l.DANGER, getRiskMsg(mission.risk) },
		{ l.DISTANCE, dist.." "..lc.UNIT_LY }
	}

	desc.location = mission.location
	desc.client = mission.client

	return desc;
end

local onGameEnd = function ()
	nearbysystems = nil
end

local serialize = function ()
	return { ads = ads, missions = missions }
end

local unserialize = function (data)
	loaded_data = data
end

Event.Register("onCreateBB", onCreateBB)
Event.Register("onUpdateBB", onUpdateBB)
Event.Register("onEnterSystem", onEnterSystem)
Event.Register("onLeaveSystem", onLeaveSystem)
Event.Register("onPlayerDocked", onPlayerDocked)
Event.Register("onGameStart", onGameStart)
Event.Register("onGameEnd", onGameEnd)
Event.Register("onReputationChanged", onReputationChanged)

Mission.RegisterType('Delivery', l.DELIVERY, buildMissionDescription)

Serializer:Register("DeliverPackage", serialize, unserialize)
