-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Engine = require 'Engine'
local Lang = require 'Lang'
local Game = require 'Game'
local Space = require 'Space'
local Comms = require 'Comms'
local Timer = require 'Timer'
local Event = require 'Event'
local Mission = require 'Mission'
local MissionUtils = require 'modules.MissionUtils'
local NameGen = require 'NameGen'
local Character = require 'Character'
local Format = require 'Format'
local Serializer = require 'Serializer'
local ShipDef = require 'ShipDef'
local Ship = require 'Ship'
local ShipBuilder = require 'modules.MissionUtils.ShipBuilder'
local HullConfig  = require 'HullConfig'
local utils = require 'utils'
local PlayerState = require 'PlayerState'

local lc = Lang.GetResource 'core'
local ls = Lang.GetResource 'ships'
local l = Lang.GetResource("module-assassination")

-- don't produce missions for further than this many light years away
local max_ass_dist = 30

local AssassinationTargetShip = MissionUtils.ShipTemplates.GenericMercenary

local flavours = {}
for i = 0,5 do
	table.insert(flavours, {
		adtitle     = l["FLAVOUR_" .. i .. "_ADTITLE"],
		adtext      = l["FLAVOUR_" .. i .. "_ADTEXT"],
		introtext   = l["FLAVOUR_" .. i .. "_INTROTEXT"],
		successmsg  = l["FLAVOUR_" .. i .. "_SUCCESSMSG"],
		failuremsg  = l["FLAVOUR_" .. i .. "_FAILUREMSG"],
		failuremsg2 = l["FLAVOUR_" .. i .. "_FAILUREMSG2"],
	})
end
local num_titles = 25
local num_deny = 8

local ads = {}
local missions = {}

local function getPoliticsEngine()
	local ok, mod = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
	return ok and mod or nil
end

local function checkPoliticalWitnessed(mission)
	if not Game.player or not Game.player:exists() or not Game.system then return false end
	local okLeg, Legal = pcall(require, 'Legal')
	if okLeg and Legal and Legal.IsTransponderRequired and Legal.IsTransponderRequired(Game.system) then
		local xpOff = Game.player.IsTransponderOff and Game.player:IsTransponderOff()
		if not xpOff then
			return true
		end
	end
	for _, esc in ipairs(mission.escorts or {}) do
		if esc and esc:exists() and (not esc.CanIdentify or esc:CanIdentify(Game.player)) then
			return true
		end
	end
	local nearStation = Game.player:FindNearestTo("SPACESTATION")
	if nearStation and nearStation.lawEnforcedRange and nearStation:DistanceTo(Game.player) <= nearStation.lawEnforcedRange then
		return true
	end
	return false
end

local function applyHighTreasonBounty(mission)
	local facName = mission.polFaction
	if not facName then return end
	local fine = mission.isHeadOfState and 2500000 or 500000
	local facObj = Game.GetFaction and Game.GetFaction(facName) or nil
	if facObj then
		PlayerState.AddCrime("HIGH_TREASON", fine, facObj)
	else
		PlayerState.AddCrime("HIGH_TREASON", fine)
	end
	-- Superpower-wide warrant: propagate to parent Major Power and sister nested factions
	if Game.GetFactions then
		local okF, rawFacs = pcall(Game.GetFactions)
		if okF and type(rawFacs) == "table" then
			local parentName = (facObj and facObj.parentFaction and facObj.parentFaction ~= "") and facObj.parentFaction or facName
			for _, f in ipairs(rawFacs) do
				if f and f.name and f.name ~= facName and (f.name == parentName or f.parentFaction == parentName) then
					pcall(PlayerState.AddCrime, "HIGH_TREASON", math.floor(fine * 0.5), f)
				end
			end
		end
	end
	local okLeg, Legal = pcall(require, 'Legal')
	if okLeg and Legal and Legal.OnCrimeRecorded then
		pcall(Legal.OnCrimeRecorded, Game.player, "HIGH_TREASON", Game.system)
	end
	local _, totalFine = PlayerState.GetCrimeOutstanding()
	if Game.player and Game.player.SetWanted then
		Game.player:SetWanted(true, totalFine)
	end
	Comms.ImportantMessage(
		string.format("HIGH TREASON WARRANT ISSUED across %s space! Bounty: %s.", facName, Format.Money(fine, false)),
		facName .. " Security Directorate"
	)
end

local isQualifiedFor = function(reputation, kills, ad)
	return reputation >= 16 and
		(kills >= 16 or
		 kills >=  4 and ad.danger <= 1 or
		 kills >=  8 and ad.danger <  4 or
		 false)
end

local onDelete = function (ref)
	ads[ref] = nil
end

local isEnabled = function (ref)
	return ads[ref] ~= nil and isQualifiedFor(Character.persistent.player.reputation, Character.persistent.player.killcount, ads[ref])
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

	local target = ad.target
	local gender = ad.target.female and "_FEMALE" or "_MALE"
	local suffix = (Engine.rand:Integer(0,2) < 2) and gender or ""	-- Three way selector. Gender or
																	-- a third option.

	local qualified = isQualifiedFor(Character.persistent.player.reputation, Character.persistent.player.killcount, ad)

	form:SetFace(ad.client)

	if not qualified then
		local introtext = l["DENY_"..Engine.rand:Integer(1,num_deny)-1]
		form:SetMessage(introtext)
		return
	end

	form:AddNavButton(ad.location)

	if option == 0 then
		local sys = ad.location:GetStarSystem()

		local introtext = string.interp(flavours[ad.flavour].introtext, {
			name	= ad.client.name,
			cash	= Format.Money(ad.reward,false),
			target	= target.name,
			title	= target.title,
			system	= sys.name,
		})
		form:SetMessage(introtext)

	elseif option == 1 then
		local sys = ad.location:GetStarSystem()
		local sbody = ad.location:GetSystemBody()
		local shipdef = ShipDef[ad.shipid]
		local ship = shipdef.i18n_key

		form:SetMessage(string.interp(l["X_WILL_BE_LEAVING" .. suffix ], {
		  target    = target.surname,
		  spaceport = sbody.name,
		  system    = sys.name,
		  sectorX   = ad.location.sectorX,
		  sectorY   = ad.location.sectorY,
		  sectorZ   = ad.location.sectorZ,
		  dist      = string.format("%.2f", ad.dist),
		  date      = Format.Date(ad.due),
		  ship_indef  = ls[ship .. "_INDEF"],
		  shipregid = ad.shipregid,
		  })
		)

	elseif option == 2 then
		local sbody = ad.location:GetSystemBody()

		form:SetMessage(string.interp(l["IT_MUST_BE_DONE_AFTER" .. suffix], {
		  target    = target.surname,
		  spaceport = sbody.name,
		}))

	elseif option == 3 then
		local backstation = Game.player:GetDockedWith().path

		form:RemoveAdvertOnClose()

		ads[ref] = nil

		local mission = {
			type		= "Assassination",
			backstation	= backstation,
			client		= ad.client,
			danger		= ad.danger,
			due			= ad.due,
			flavour		= ad.flavour,
			location	= ad.location,
			destination	= ad.location,
			reward		= ad.reward,
			threat		= ad.threat,
			shipid		= ad.shipid,
			shipregid	= ad.shipregid,
			status		= 'ACTIVE',
			target		= ad.target,
			isPolitical = ad.isPolitical,
			polFaction  = ad.polFaction,
			polOfficialId = ad.polOfficialId,
			polTier     = ad.polTier,
			isHeadOfState = ad.isHeadOfState,
			escortCount = ad.escortCount,
			acceptedAt  = Game.time,
		}

		table.insert(missions,Mission.New(mission))

		form:SetMessage(l.EXCELLENT)

		return
	elseif option == 4 then
		form:SetMessage(l.RETURN_HERE_ON_THE_COMPLETION_OF_THE_CONTRACT_AND_YOU_WILL_BE_PAID)
	end
	form:AddOption(string.interp(l.WHERE_CAN_I_FIND_X), 1);
	form:AddOption(l.COULD_YOU_REPEAT_THE_ORIGINAL_REQUEST, 0);
	form:AddOption(l.HOW_SOON_MUST_IT_BE_DONE, 2);
	form:AddOption(l.HOW_WILL_I_BE_PAID, 4);
	form:AddOption(l.OK_AGREED, 3);
end

local placeAdvert = function(station, ad)
	local desc
	if ad.isPolitical then
		desc = string.format("[POLITICAL CONTRACT] %s %s (%s) in %s.%s",
			ad.target.title or "", ad.target.name or "", ad.polFaction or "Faction",
			ad.location:GetStarSystem().name,
			ad.isHeadOfState and " [MAJOR UNREST: HEAD OF STATE — HEAVY ESCORT]" or " [DIPLOMATIC CONVOY]")
	else
		desc = string.interp(flavours[ad.flavour].adtext, {
			target	= ad.target.title .. " " .. ad.target.name,
			system	= ad.location:GetStarSystem().name,
		})
	end

	local ref = station:AddAdvert({
		title       = ad.isPolitical and ("[POLITICAL] " .. flavours[ad.flavour].adtitle) or flavours[ad.flavour].adtitle,
		description = desc,
		icon        = "assassination",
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
	if nearbysystems == nil then
		nearbysystems = MissionUtils.GetNearbyStationPaths(Game.system, max_ass_dist)
	end
	if #nearbysystems == 0 then return end
	local client = Character.New({ role = "syndicate", title = "Covert Operations Broker" })
	local target = Character.New({title = l["TITLE_"..Engine.rand:Integer(1, num_titles)-1]})
	local flavour = Engine.rand:Integer(1, #flavours)
	local location = nearbysystems[Engine.rand:Integer(1,#nearbysystems)]
	local dist = location:DistanceTo(Game.system)
	local time = Engine.rand:Number(1.5*60*60*24, 5*60*60*24)
	local due = time + MissionUtils.TravelTime(dist, location) * Engine.rand:Number(1.1, 1.4)
	local timeout = MissionUtils.CalcBoardTimeout(Game.time, due, 36)
	local danger = Engine.rand:Integer(1,4)
	local reward = Engine.rand:Number(2100, 7000) * danger
	reward = utils.round(reward, 500)
	due = utils.round(due + Game.time, 900)

	local threat = (1.0 + danger) * 10.0
	local hullConfig = ShipBuilder.SelectHull(AssassinationTargetShip, threat)
	assert(hullConfig)

	local ad = {
		client = client,
		target = target,
		danger = danger,
		due = due,
		flavour = flavour,
		location = location,
		dist = dist,
		reward = reward,
		threat = threat,
		shipid = hullConfig.id,
		shipregid = Ship.MakeRandomLabel(),
		station = station,
		timeout = timeout,
	}

	placeAdvert(station, ad)
end

local maxAdsForStation = function ()
	return math.clamp(math.ceil(Game.system.population * Game.system.lawlessness), 1, 4)
end

local makePoliticalAdvert = function(station)
	if nearbysystems == nil then
		nearbysystems = MissionUtils.GetNearbyStationPaths(Game.system, max_ass_dist)
	end
	if #nearbysystems == 0 then return false end
	local pe = getPoliticsEngine()
	if not pe or not pe.GetAssassinationCandidates then return false end

	local location = nearbysystems[Engine.rand:Integer(1, #nearbysystems)]
	local locSys = location:GetStarSystem()
	local facName = locSys and locSys.faction and locSys.faction.name
	if not facName or facName == "Independent" then return false end

	local cands = pe.GetAssassinationCandidates(facName, Game.time or 0)
	if not cands or #cands == 0 then return false end
	local picked = cands[Engine.rand:Integer(1, #cands)]

	local client = Character.New({ role = "syndicate", title = "Shadow Directorate Broker" })
	local target = Character.New({ name = picked.fullName, title = picked.title })
	local flavour = Engine.rand:Integer(1, #flavours)
	local dist = location:DistanceTo(Game.system)
	local due = utils.round(Game.time + Engine.rand:Number(2.0, 5.0) * 86400 + MissionUtils.TravelTime(dist, location) * 1.25, 900)
	local timeout = MissionUtils.CalcBoardTimeout(Game.time, due, 36)
	local danger = picked.danger or 3
	local reward = picked.isHeadOfState and utils.round(Engine.rand:Number(45000, 85000), 1000)
		or utils.round(Engine.rand:Number(15000, 35000), 500)
	local threat = (1.0 + danger) * 10.0
	local hullConfig = ShipBuilder.SelectHull(AssassinationTargetShip, threat)
	if not hullConfig then return false end

	placeAdvert(station, {
		client = client,
		target = target,
		danger = danger,
		due = due,
		flavour = flavour,
		location = location,
		dist = dist,
		reward = reward,
		threat = threat,
		shipid = hullConfig.id,
		shipregid = Ship.MakeRandomLabel(),
		station = station,
		timeout = timeout,
		isPolitical = true,
		polFaction = facName,
		polOfficialId = picked.officialId,
		polTier = picked.tier,
		isHeadOfState = picked.isHeadOfState == true,
		escortCount = picked.escortCount or 2,
	})
	return true
end

local onCreateBB = function (station)
	local num = math.min(maxAdsForStation(), Engine.rand:Integer(math.ceil(Game.system.population * Game.system.lawlessness)))
	local madePolitical = false
	for _ = 1,num do
		if MissionUtils.CountStationAds(ads, station) >= maxAdsForStation() then break end
		if not madePolitical and Engine.rand:Number(0, 1) < 0.35 then
			madePolitical = makePoliticalAdvert(station)
			if not madePolitical then makeAdvert(station) end
		else
			makeAdvert(station)
		end
	end
end

local onShipHit = function (ship, attacker)
	if attacker and not attacker:IsPlayer() then return end -- XX

	-- When the player attacks the target or any convoy escort, make the convoy fight back
	for k,mission in pairs(missions) do
		if mission.status == 'ACTIVE' then
			local hitEscort = false
			for _, esc in ipairs(mission.escorts or {}) do
				if esc == ship then hitEscort = true break end
			end
			if mission.ship == ship or hitEscort then
				if mission.ship and mission.ship:exists() then
					mission.ship:AIKill(attacker)
				end
				for _, esc in ipairs(mission.escorts or {}) do
					if esc and esc:exists() then
						esc:AIKill(attacker)
					end
				end
				return
			end
		end
	end
end

local onShipDestroyed = function (ship, body)
	for ref, mission in pairs(missions) do
		if mission.status == 'ACTIVE' and
		   mission.ship == ship and
		   (mission.due < Game.time or mission.isPolitical) then
			if not body:isa("Ship") or
			   not body:IsPlayer() then
				mission.status = 'FAILED'
				mission.notplayer = 'TRUE'
			else -- well done, comrade
				mission.status = 'COMPLETED'
				mission.destination = mission.backstation
				mission.notplayer = 'FALSE'
				if mission.isPolitical then
					if checkPoliticalWitnessed(mission) then
						applyHighTreasonBounty(mission)
					end
					local pe = getPoliticsEngine()
					if pe and pe.OnOfficialAssassinated then
						pcall(pe.OnOfficialAssassinated, mission.polFaction, mission.polOfficialId, mission.polTier, "PLAYER", Game.time)
					end
				end
			end
			mission.ship = nil
			return
		end
	end
end

local _setupHooksForMission = function (mission)
	if mission.ship:exists() and
	   mission.due > Game.time then
		-- Target hasn't launched yet. set up a timer to do this
		Timer:CallAt(mission.due, function ()
			if mission.ship and mission.ship:exists() then
				mission.ship:Undock()
			end
			for _, esc in ipairs(mission.escorts or {}) do
				if esc and esc:exists() then
					esc:Undock()
				end
			end
			mission.timer = nil
		end)
		mission.timer = 'SET'
	end
end

local planets
local onEnterSystem = function (ship)
	local syspath = Game.system.path
	local pe = getPoliticsEngine()

	for ref,mission in pairs(missions) do
		if mission.status == 'ACTIVE' then
			if mission.isPolitical and pe and pe.IsOfficialAlive and not pe.IsOfficialAlive(mission.polFaction, mission.polOfficialId) then
				mission.status = 'CANCELLED_NPC'
			elseif not mission.ship then
				if mission.due > Game.time then
					if mission.location:IsSameSystem(syspath) then -- spawn our target ship
						local station = Space.GetBody(mission.location.bodyIndex)

						local plan = ShipBuilder.MakePlan(AssassinationTargetShip, HullConfig.GetHullConfig(mission.shipid), mission.threat)
						assert(plan)

						local target = Space.SpawnShipDocked(mission.shipid, station)

						if not target then
							return -- TODO
						end

						ShipBuilder.ApplyPlan(target, plan)
						target:SetLabel(mission.shipregid)
						mission.ship = target

						-- M6: Spawn diplomatic convoy escorts
						if mission.isPolitical and (mission.escortCount or 0) > 0 then
							mission.escorts = {}
							local escPlan = ShipBuilder.MakePlan(MissionUtils.ShipTemplates.GenericPolice or AssassinationTargetShip, HullConfig.GetHullConfig(mission.shipid), mission.threat * 0.85)
							for i = 1, mission.escortCount do
								local esc = Space.SpawnShipDocked(mission.shipid, station)
								if esc then
									if escPlan then ShipBuilder.ApplyPlan(esc, escPlan) end
									esc:SetLabel(string.format("%s-ESC%d", mission.shipregid, i))
									table.insert(mission.escorts, esc)
								end
							end
						end

						_setupHooksForMission(mission)
						mission.shipstate = 'docked'
					end
				else	-- too late
					mission.status = 'FAILED'
				end
			else
				if not mission.ship:exists() then
					mission.ship = nil
					if mission.due < Game.time then
						mission.status = 'FAILED'
					end
				end
			end
		end
	end
end

local onLeaveSystem = function (ship)
	nearbysystems = nil
	planets = nil
end

local onShipDocked = function (ship, station)
	for ref,mission in pairs(missions) do
		if ship:IsPlayer() then
			local oldReputation = Character.persistent.player.reputation
			if mission.status == 'COMPLETED' and
			   mission.backstation == station.path then
				local text = string.interp(flavours[mission.flavour].successmsg, {
					target	= mission.target.name,
					cash	= Format.Money(mission.reward,false),
				})
				Comms.ImportantMessage(text, mission.client.name)
				PlayerState.AddMoney(mission.reward)
				local okTax, TaxAuthority = pcall(require, 'modules.Economy.TaxAuthority')
				if okTax and TaxAuthority and TaxAuthority.RecordBBSIncome then
					TaxAuthority.RecordBBSIncome(mission.reward, false)
				end
				Character.persistent.player.reputation = Character.persistent.player.reputation + 8
				mission:Remove()
				missions[ref] = nil
			elseif mission.status == 'CANCELLED_NPC' then
				Comms.ImportantMessage(
					string.format("Contract Voided: %s (%s) was eliminated by internal faction events prior to your strike. Zero standing penalty assessed.",
						mission.target.name or "Target", mission.polFaction or "Faction"),
					mission.client.name
				)
				mission:Remove()
				missions[ref] = nil
			elseif mission.status == 'FAILED' then
				local text
				if mission.notplayer == 'TRUE' then
					text = string.interp(flavours[mission.flavour].failuremsg2, {
						target	= mission.target.name,
					})
				else
					text = string.interp(flavours[mission.flavour].failuremsg, {
						target	= mission.target.name,
					})
				end
				Comms.ImportantMessage(text, mission.client.name)
				Character.persistent.player.reputation = Character.persistent.player.reputation - 8
				mission:Remove()
				missions[ref] = nil
			end
			Event.Queue("onReputationChanged", oldReputation, Character.persistent.player.killcount,
				Character.persistent.player.reputation, Character.persistent.player.killcount)
		else
			-- Fail occurs when mission ship either lands or jumps,
			-- after taking off at said mission time point. Spawned
			-- docked ship will trigger an onShipDocked event, thus
			-- check mission.due
			if mission.ship == ship and mission.due < Game.time then
				mission.status = 'FAILED'
			end
		end
	end
end

local onShipUndocked = function (ship, station)
	if ship:IsPlayer() then return end -- not interested in player, yet

	for ref,mission in pairs(missions) do
		if mission.status == 'ACTIVE' and
		   mission.ship == ship then
			planets = Space.GetBodies("Planet")
			if #planets == 0 then
				ship:AIFlyTo(station)
				mission.shipstate = 'outbound'
			else
				local planet = Engine.rand:Integer(1,#planets)

				mission.ship:AIEnterMediumOrbit(planets[planet])
				mission.shipstate = 'flying'

				table.remove(planets, planet)
			end
			for _, esc in ipairs(mission.escorts or {}) do
				if esc and esc:exists() then
					esc:AIFlyTo(mission.ship)
				end
			end
			return
		end
	end
end

local onAICompleted = function (ship, ai_error)
	for ref,mission in pairs(missions) do
		if mission.status == 'ACTIVE' and
		   mission.ship == ship then
			if mission.shipstate == 'outbound' then
				local systems = Game.system:GetNearbySystems(ship.hyperspaceRange, function (s) return #s:GetStationPaths() > 0 end)
				if #systems == 0 then return end
				local system = systems[Engine.rand:Integer(1,#systems)]

				mission.shipstate = 'inbound'
				ship:HyperjumpTo(system.path)
			-- the only other states are flying and inbound, and there is no AI to complete for inbound
			elseif ai_error == 'NONE' then
				Timer:CallAt(Game.time + 60 * 60 * 8, function ()
					if mission.ship:exists() then
						local stations = Space.GetBodies("SpaceStation")
						if #stations == 0 then return end
						local station = stations[Engine.rand:Integer(1,#stations)]

						mission.ship:AIDockWith(station)
					end
				end)
			else
				if #planets > 0 then
					local planet = Engine.rand:Integer(1,#planets)

					mission.ship:AIEnterMediumOrbit(planets[planet])

					table.remove(planets, planet)
				else
					mission.ship:AIFlyTo(Space.GetBody(mission.location.bodyIndex))
					mission.shipstate = 'outbound'
				end
			end
		end
	end
end

local onUpdateBB = function (station)
	for ref,ad in pairs(ads) do
		if ad.station == station and MissionUtils.IsAdExpired(ad, Game.time) then
			ad.station:RemoveAdvert(ref)
		end
	end
	if MissionUtils.CountStationAds(ads, station) < maxAdsForStation() and Engine.rand:Integer(4*24*60*60) < 60*60 then
		makeAdvert(station)
	end
end

local onReputationChanged = function (oldRep, oldKills, newRep, newKills)
	for ref,ad in pairs(ads) do
		local oldQualified = isQualifiedFor(oldRep, oldKills, ad)
		if isQualifiedFor(newRep, newKills, ad) ~= oldQualified then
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

	loaded_data = nil
end

local onGameEnd = function ()
	nearbysystems = nil
end

local function buildMissionDescription(mission)
	local ui = require 'pigui'
	local desc = {}
	local dist = Game.system and string.format("%.2f", Game.system:DistanceTo(mission.location)) or "???"
	local shipdef = ShipDef[mission.shipid]

	desc.description = flavours[mission.flavour].introtext:interp({
		name   = mission.client.name,
		target = mission.target.name,
		system = mission.location:GetStarSystem().name,
		cash   = ui.Format.Money(mission.reward,false),
		dist  = dist
	})

	desc.details = {
		{ l.TARGET_NAME, mission.target.title .. " " .. mission.target.name },
		{ l.SPACEPORT, mission.location:GetSystemBody().name },
		{ l.SYSTEM, ui.Format.SystemPath(mission.location) },
		{ l.DISTANCE, dist.." "..lc.UNIT_LY },
		false,
		{ l.SHIP, ls[shipdef.i18n_key] },
		{ l.SHIP_ID, mission.shipregid },
		{ l.TARGET_WILL_BE_LEAVING_SPACEPORT_AT, ui.Format.Date(mission.due) }
	}
	if mission.isPolitical then
		table.insert(desc.details, { "Political Jurisdiction", mission.polFaction or "Unknown" })
		table.insert(desc.details, { "Diplomatic Escorts", string.format("%d armed escort(s)", mission.escortCount or 0) })
		if mission.isHeadOfState then
			table.insert(desc.details, { "Authorization", "MAJOR UNREST — Head of State (High Treason risk)" })
		end
	end

	desc.location = mission.location
	desc.returnLocation = mission.backstation
	desc.client = mission.client

	return desc
end

local serialize = function ()
	return { ads = ads, missions = missions }
end

local unserialize = function (data)
	loaded_data = data
	for k,mission in pairs(loaded_data.missions) do
		if mission.ship and
		   mission.ship:exists() and
		   mission.timer == 'SET' then
			Timer:CallAt(mission.due, function ()
				if mission.ship and mission.ship:exists() then
					mission.ship:Undock()
					mission.timer = nil
				end
			end)
		end
	end
end

Event.Register("onPoliticalLeaderRemoved", function(factionName, officialId, cause)
	for ref, mission in pairs(missions) do
		if mission.status == 'ACTIVE' and mission.isPolitical and mission.polFaction == factionName and mission.polOfficialId == officialId then
			mission.status = 'CANCELLED_NPC'
			Comms.ImportantMessage(
				string.format("Contract Voided: %s (%s) already removed (%s). Zero reputation penalty.",
					mission.target and mission.target.name or "Target", factionName, tostring(cause or "succession")),
				mission.client and mission.client.name or "Contract Desk"
			)
			mission:Remove()
			missions[ref] = nil
		end
	end
end)

Event.Register("onCreateBB", onCreateBB)
Event.Register("onGameStart", onGameStart)
Event.Register("onEnterSystem", onEnterSystem)
Event.Register("onLeaveSystem", onLeaveSystem)
Event.Register("onShipDestroyed", onShipDestroyed)
Event.Register("onShipUndocked", onShipUndocked)
Event.Register("onAICompleted", onAICompleted)
Event.Register("onShipDocked", onShipDocked)
Event.Register("onShipHit", onShipHit)
Event.Register("onUpdateBB", onUpdateBB)
Event.Register("onGameEnd", onGameEnd)
Event.Register("onReputationChanged", onReputationChanged)

Mission.RegisterType('Assassination', l.ASSASSINATION, buildMissionDescription)

Serializer:Register("Assassination", serialize, unserialize)
