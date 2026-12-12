-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

--
-- PoliticalMissions: Plan M (M5) Political BBS Missions
--   1. CAMPAIGN_COURIER (icon = "delivery_urgent")
--   2. DIPLOMATIC_ENVOY (icon = "taxi_urgent", uses Passengers.EmbarkPassenger)
--   3. BALLOT_LOGISTICS (icon = "haul_fast", sealed frontier ballot pods)
--
-- Includes Mid-Mission Disruption Safety: if a sponsoring candidate/leader dies
-- or the government collapses mid-mission, transfers cleanly or voids with a
-- prorated settlement and ZERO reputation penalty.
--

local Character       = require 'Character'
local Comms           = require 'Comms'
local Engine          = require 'Engine'
local Event           = require 'Event'
local FactionRoles    = require 'FactionRoles'
local FactionStanding = require 'FactionStanding'
local Format          = require 'Format'
local Game            = require 'Game'
local Mission         = require 'Mission'
local Passengers      = require 'Passengers'
local PlayerState     = require 'PlayerState'
local Serializer      = require 'Serializer'
local Space           = require 'Space'
local utils           = require 'utils'

local MissionUtils    = require 'modules.MissionUtils'

local PoliticalMissions = {}

local MAX_STATION_ADS = 2
local ads = {}
local missions = {}
local loaded_data = nil

local function getPoliticsEngine()
	local ok, mod = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
	return ok and mod or nil
end

local function makePoliticalClient(factionName, roleTitle)
	return Character.New({
		title = (factionName and (factionName .. " " .. roleTitle)) or roleTitle,
	})
end

local function removeMissionAt(idx)
	local m = missions[idx]
	if m then
		if m.kind == "DIPLOMATIC_ENVOY" and m.envoyChar then
			pcall(Passengers.DisembarkPassenger, Game.player, m.envoyChar)
		end
		MissionUtils.RemoveOverdueTimer(m)
		m:Remove()
	end
	table.remove(missions, idx)
end

local function payMissionReward(amount, factionName, standingDelta, title, note)
	if amount and amount > 0 then
		PlayerState.AddMoney(amount)
		local okTax, TaxAuthority = pcall(require, 'modules.Economy.TaxAuthority')
		if okTax and TaxAuthority and TaxAuthority.RecordBBSIncome then
			TaxAuthority.RecordBBSIncome(amount, false)
		end
	end
	if factionName and not FactionRoles.IsStatelessFaction(factionName) and standingDelta and standingDelta ~= 0 then
		pcall(FactionStanding.Adjust, factionName, standingDelta, "Political Contract")
	end
	local okFL, FlightLog = pcall(require, 'modules.FlightLog.FlightLog')
	if okFL and FlightLog and FlightLog.RecordTransaction and amount and amount > 0 then
		FlightLog.RecordTransaction({
			category = "MISSIONS",
			title = title .. string.format(" (+%s)", Format.Money(amount, false)),
			amount = amount,
			details = {
				{ "Employer", factionName or "Civic Authority" },
				{ "Payout", Format.Money(amount, false) },
			},
			note = note or title,
		})
	end
end

local function postAdvert(station, ad)
	local title, desc
	if ad.kind == "CAMPAIGN_COURIER" then
		title = string.format("[CAMPAIGN COURIER] %s Dossiers -> %s", ad.sponsorFaction, ad.destSysName)
		desc = string.format("Urgent campaign dispatch for %s to %s (%s). Payout: %s.",
			ad.sponsorFaction, ad.destStationName, ad.destSysName, Format.Money(ad.reward, false))
	elseif ad.kind == "DIPLOMATIC_ENVOY" then
		title = string.format("[DIPLOMATIC ENVOY] VIP %s -> %s", ad.envoyName, ad.destSysName)
		desc = string.format("Transport %s (%s envoy) to %s (%s). Requires 1 passenger cabin. Payout: %s.",
			ad.envoyName, ad.sponsorFaction, ad.destStationName, ad.destSysName, Format.Money(ad.reward, false))
	else
		title = string.format("[BALLOT LOGISTICS] Sealed Ballot Pods -> %s", ad.destSysName)
		desc = string.format("Haul %dt sealed frontier ballot pods to %s (%s) before polling close. Payout: %s.",
			ad.podTons, ad.destStationName, ad.destSysName, Format.Money(ad.reward, false))
	end

	local onChat = function(form, ref, option)
		local curAd = ads[ref]
		form:Clear()
		if option == -1 then
			form:Close()
			return
		end
		if not curAd or MissionUtils.IsAdExpired(curAd, Game.time) then
			form:RemoveAdvertOnClose()
			form:SetMessage("This political dispatch contract has expired.")
			return
		end

		form:SetFace(curAd.client)
		if curAd.location then form:AddNavButton(curAd.location) end

		if option == 0 then
			local msg
			if curAd.kind == "CAMPAIGN_COURIER" then
				msg = string.format(
					"%s Electoral Committee needs encrypted campaign dossiers and polling telemetry delivered to %s (%s) by %s.\n\nPayout: %s.",
					curAd.sponsorFaction, curAd.destStationName, curAd.destSysName, Format.Date(curAd.due), Format.Money(curAd.reward, false))
			elseif curAd.kind == "DIPLOMATIC_ENVOY" then
				msg = string.format(
					"Diplomatic Envoy %s requires secure passage to %s (%s) by %s.\n\nRequires 1 free passenger cabin. Payout: %s.",
					curAd.envoyName, curAd.destStationName, curAd.destSysName, Format.Date(curAd.due), Format.Money(curAd.reward, false))
			else
				msg = string.format(
					"Electoral Commission requires %dt of sealed frontier ballot pods hauled to %s (%s) by %s.\n\nRequires %dt cargo space. Payout: %s.",
					curAd.podTons, curAd.destStationName, curAd.destSysName, Format.Date(curAd.due), curAd.podTons, Format.Money(curAd.reward, false))
			end
			form:SetMessage(msg)
			form:AddOption("Accept Contract", 1)
			form:AddOption("Decline", -1)
		elseif option == 1 then
			if curAd.kind == "DIPLOMATIC_ENVOY" then
				local freeCabins = Passengers.CountFreeBerths and Passengers.CountFreeBerths(Game.player) or (Game.player.cabin_cap or 0)
				if freeCabins < 1 then
					form:SetMessage("You do not have a free passenger cabin available for the diplomatic envoy.")
					return
				end
			elseif curAd.kind == "BALLOT_LOGISTICS" then
				local cargoMgr = Game.player.GetComponent and Game.player:GetComponent('CargoManager')
				local freeCargo = (cargoMgr and cargoMgr.GetFreeSpace and cargoMgr:GetFreeSpace()) or 0
				if freeCargo < (curAd.podTons or 2) then
					form:SetMessage(string.format("Insufficient cargo hold space (%dt required).", curAd.podTons or 2))
					return
				end
			end

			local envoyChar = nil
			if curAd.kind == "DIPLOMATIC_ENVOY" then
				envoyChar = Character.New({ name = curAd.envoyName, title = "Diplomatic Envoy" })
				Passengers.EmbarkPassenger(Game.player, envoyChar)
			end

			local mission = Mission.New({
				type = "PoliticalMission",
				kind = curAd.kind,
				client = curAd.client,
				location = curAd.location,
				destination = curAd.location,
				destSysName = curAd.destSysName,
				destStationName = curAd.destStationName,
				sponsorFaction = curAd.sponsorFaction,
				sponsorOfficialId = curAd.sponsorOfficialId,
				envoyName = curAd.envoyName,
				envoyChar = envoyChar,
				podTons = curAd.podTons,
				due = curAd.due,
				reward = curAd.reward,
				acceptedAt = Game.time,
				status = "ACTIVE",
			})
			table.insert(missions, mission)
			MissionUtils.SetupOverdueTimer(mission)
			ads[ref] = nil
			form:RemoveAdvertOnClose()
			form:SetMessage("Contract accepted. Safe transit, Commander.")
		end
	end

	local ref = station:AddAdvert({
		title = title,
		description = desc,
		icon = ad.icon,
		due = ad.due,
		reward = ad.reward,
		location = ad.location,
		onChat = onChat,
		onDelete = function(r) ads[r] = nil end,
	})
	ads[ref] = ad
end

local function makeAdvert(station)
	if not Game.system or not Game.system.faction then return end
	local facName = Game.system.faction.name
	if not facName or FactionRoles.IsStatelessFaction(facName) then return end

	local nearby = MissionUtils.GetNearbyStationPaths(Game.system, 25)
	if not nearby or #nearby == 0 then return end
	local destPath = nearby[Engine.rand:Integer(1, #nearby)]
	local destSys = destPath:GetStarSystem()
	local destBody = destPath:GetSystemBody()
	if not destSys or not destBody then return end

	local pe = getPoliticsEngine()
	local pol = pe and pe.GetFactionFullStatus and pe.GetFactionFullStatus(facName, Game.system) or nil
	local electionOpen = pol and pol.activeElection ~= nil
	local leaderId = (pe and pe._GetState and pe._GetState().factions[facName] and pe._GetState().factions[facName].leader and pe._GetState().factions[facName].leader.id) or nil

	local roll = Engine.rand:Number(0, 1)
	local kind, icon
	if electionOpen and roll < 0.45 then
		kind = "BALLOT_LOGISTICS"
		icon = "haul_fast"
	elseif roll < 0.72 then
		kind = "CAMPAIGN_COURIER"
		icon = "delivery_urgent"
	else
		kind = "DIPLOMATIC_ENVOY"
		icon = "taxi_urgent"
	end

	local dist = destPath:DistanceTo(Game.system)
	local due = Game.time + MissionUtils.TravelTime(dist, destPath) * Engine.rand:Number(1.3, 1.8) + 24 * 3600
	local timeout = MissionUtils.CalcBoardTimeout(Game.time, due, 36)
	local podTons = (kind == "BALLOT_LOGISTICS") and Engine.rand:Integer(2, 6) or 0
	local reward = utils.round(Engine.rand:Number(3200, 9500) + dist * 220 + podTons * 350, 100)

	local envoyChar = Character.New({ title = "Diplomatic Envoy" })
	local roleTitle = (kind == "BALLOT_LOGISTICS" and "Electoral Commissioner")
		or (kind == "DIPLOMATIC_ENVOY" and "Diplomatic Attaché")
		or "Campaign Director"

	postAdvert(station, {
		kind = kind,
		icon = icon,
		client = makePoliticalClient(facName, roleTitle),
		location = destPath,
		destSysName = destSys.name,
		destStationName = destBody.name,
		sponsorFaction = facName,
		sponsorOfficialId = leaderId,
		envoyName = envoyChar.name,
		podTons = podTons,
		due = utils.round(due, 900),
		timeout = timeout,
		reward = reward,
		station = station,
	})
end

Event.Register("onCreateBB", function(station)
	local count = MissionUtils.CountStationAds(ads, station)
	if count < MAX_STATION_ADS and Engine.rand:Number(0, 1) < 0.65 then
		makeAdvert(station)
	end
end)

Event.Register("onUpdateBB", function(station)
	for ref, ad in pairs(ads) do
		if ad.station == station and MissionUtils.IsAdExpired(ad, Game.time) then
			station:RemoveAdvert(ref)
		end
	end
	if MissionUtils.CountStationAds(ads, station) < MAX_STATION_ADS and Engine.rand:Number(0, 1) < 0.25 then
		makeAdvert(station)
	end
end)

Event.Register("onShipDocked", function(ship, station)
	if not ship:IsPlayer() then return end
	for i = #missions, 1, -1 do
		local m = missions[i]
		if m.status == "ACTIVE" and m.location == station.path then
			if (Game.time or 0) <= (m.due or 0) then
				local title = (m.kind == "BALLOT_LOGISTICS" and "Ballot Pod Delivery")
					or (m.kind == "DIPLOMATIC_ENVOY" and "Diplomatic Envoy Transit")
					or "Campaign Courier Run"
				payMissionReward(m.reward, m.sponsorFaction, 4, title, string.format("Completed %s for %s.", title, m.sponsorFaction))
				Comms.ImportantMessage(
					string.format("%s confirmed at %s. +%s credited.", title, station.label, Format.Money(m.reward, false)),
					m.client and m.client.name or (m.sponsorFaction .. " Desk")
				)
				m.status = "COMPLETED"
				removeMissionAt(i)
			else
				Comms.ImportantMessage(
					string.format("Political dispatch to %s missed the statutory deadline.", station.label),
					m.client and m.client.name or "Civic Desk"
				)
				m.status = "FAILED"
				removeMissionAt(i)
			end
		end
	end
end)

-- Mid-Mission Disruption Safety: zero reputation penalty on leader death / government collapse
Event.Register("onPoliticalLeaderRemoved", function(factionName, officialId, cause, newLeader)
	for i = #missions, 1, -1 do
		local m = missions[i]
		if m.status == "ACTIVE" and m.sponsorFaction == factionName then
			if m.kind == "CAMPAIGN_COURIER" and m.sponsorOfficialId == officialId then
				local settlement = math.floor((m.reward or 2000) * 0.25)
				payMissionReward(settlement, nil, 0, "Voided Campaign Contract Settlement",
					string.format("Sponsor removed (%s); prorated settlement paid with zero penalty.", tostring(cause or "succession")))
				Comms.ImportantMessage(
					string.format("Campaign Courier contract voided due to %s leadership change (%s). Prorated %s settled; zero reputation penalty.",
						factionName, tostring(cause or "succession"), Format.Money(settlement, false)),
					factionName .. " Electoral Desk"
				)
				m.status = "VOIDED"
				removeMissionAt(i)
			else
				-- Diplomatic Envoy & Ballot Logistics transfer cleanly to caretaker/successor
				if newLeader and newLeader.id then
					m.sponsorOfficialId = newLeader.id
				end
				Comms.Message(
					string.format("Caretaker authorities in %s reaffirmed your %s contract following recent leadership transition.",
						factionName, m.kind == "DIPLOMATIC_ENVOY" and "Diplomatic Envoy" or "Ballot Logistics"),
					factionName .. " Caretaker Authority"
				)
			end
		end
	end
end)

Event.Register("onGameStart", function()
	ads = {}
	missions = loaded_data and loaded_data.missions or {}
	loaded_data = nil
	for _, m in ipairs(missions) do
		MissionUtils.SetupOverdueTimer(m)
	end
end)

Event.Register("onGameEnd", function()
	ads = {}
	missions = {}
	loaded_data = nil
end)

Mission.RegisterType('PoliticalMission', 'Political Dispatch', function(m)
	local ui = require 'pigui'
	local dist = Game.system and m.location and string.format("%.2f", Game.system:DistanceTo(m.location)) or "???"
	return {
		description = string.format("%s contract for %s to %s (%s).",
			m.kind == "DIPLOMATIC_ENVOY" and "Diplomatic Envoy" or (m.kind == "BALLOT_LOGISTICS" and "Ballot Logistics" or "Campaign Courier"),
			m.sponsorFaction or "Faction", m.destStationName or "Station", m.destSysName or "System"),
		details = {
			{ "Contract Type", m.kind or "POLITICAL" },
			{ "Sponsor", m.sponsorFaction or "Civic Authority" },
			{ "Destination", string.format("%s (%s)", m.destStationName or "?", m.destSysName or "?") },
			{ "Distance", dist .. " ly" },
			{ "Deadline", ui.Format.Date(m.due) },
			{ "Payout", ui.Format.Money(m.reward or 0, false) },
		},
		location = m.location,
		client = m.client,
	}
end)

Serializer:Register("PoliticalMissions",
	function() return { missions = missions } end,
	function(data) loaded_data = data end
)

return PoliticalMissions
