-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for the details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Engine         = require 'Engine'
local Game           = require 'Game'
local Comms          = require 'Comms'
local Event          = require 'Event'
local Mission        = require 'Mission'
local MissionUtils   = require 'modules.MissionUtils'
local Passengers     = require 'Passengers'
local Format         = require 'Format'
local Serializer     = require 'Serializer'
local Character      = require 'Character'
local Timer          = require 'Timer'
local utils          = require 'utils'
local CrossSystemNav = require 'modules.System.CrossSystemNav'

local MissionTypeName = "Sightseeing"

local flavours = {
	{
		archetype = "tourist",
		adtitle = "SCENIC SIGHTSEEING CHARTER",
		adtext = "Passenger charter to {stops} geological landmark(s) in {system}. Round-trip return to {origin}. Pays {cash}.",
		intro = "We're looking for a pilot with a passenger cabin to take us on a scenic flyby of {stops} surface landmark(s) in {system}, then bring us back to {origin}. We'll pay {cash} on safe return, plus a {bonus} bonus for smooth flying.",
		org = "Independent",
		role = "civilian",
		title = "Charter Tourist",
		preferredKinds = { hogback_formation = true, slot_canyon = true, basalt_pillars = true, geyser_plume = true, crater_monolith = true },
		bonusText = "Zero hull damage bonus",
	},
	{
		archetype = "photographer",
		adtitle = "GEOLOGICAL PHOTO-SURVEY EXPEDITION",
		adtext = "Expedition photographer seeking close-range flybys of {stops} formation(s) in {system}. Pays {cash}.",
		intro = "I'm documenting extreme planetary formations in {system} and need a steady pilot for {stops} surface site(s) before returning to {origin}. Base fee is {cash}, with a {bonus} bonus if you hold within 1.2 km during capture.",
		org = "InterCast",
		role = "press",
		title = "Expedition Photojournalist",
		preferredKinds = { hogback_formation = true, slot_canyon = true, volcanic_caldera = true, crater_monolith = true },
		bonusText = "Close-range (< 1.2 km) capture bonus",
	},
	{
		archetype = "geologist",
		adtitle = "FIELD VOLCANOLOGY & MINERALOGY CHARTER",
		adtext = "Researcher booking field survey transport to {stops} active site(s) in {system}. Round-trip to {origin}. Pays {cash}.",
		intro = "I need low-altitude telemetry passes over {stops} active geological site(s) in {system} and return to {origin}. Fee is {cash}, plus a {bonus} bonus for tight (< 1.0 km) sensor proximity.",
		org = "Science",
		role = "science",
		title = "Planetary Geologist",
		preferredKinds = { geyser_plume = true, fumarole_vent = true, volcanic_caldera = true, diamond_crater = true, precious_metal_crater = true },
		bonusText = "Tight proximity (< 1.0 km) telemetry bonus",
	},
}

local ads = {}
local missions = {}
local loaded_data = nil
local timerStarted = false

local HOLD_SECONDS = 10
local OBSERVE_RANGE_M = 2500

local function buildStopList(system, preferredKinds, maxStops)
	if not system or not Game.GetAllSurfacePOIs then return {} end
	local candidates = {}
	for _, sbody in ipairs(system:GetBodyPaths() or {}) do
		local body = sbody:GetSystemBody()
		if body and body.superType == "ROCKY_PLANET" then
			local pois = Game.GetAllSurfacePOIs(body) or {}
			for _, poi in ipairs(pois) do
				if poi.kind ~= "crashed_wreck" then
					table.insert(candidates, {
						bodyPath = body.path,
						bodyName = body.name or "Planet",
						poiId = poi.id,
						poiName = poi.name,
						poiKind = poi.kind,
						latDeg = poi.exactLatDeg or poi.latDeg,
						lonDeg = poi.exactLonDeg or poi.lonDeg,
						elevationM = poi.exactElevationM or poi.elevationM,
						offsetX = poi.exactOffsetX or poi.offsetX,
						offsetY = poi.exactOffsetY or poi.offsetY,
						offsetZ = poi.exactOffsetZ or poi.offsetZ,
						preferred = preferredKinds[poi.kind] == true,
					})
				end
			end
		end
	end
	if #candidates == 0 then return {} end

	local preferred, others = {}, {}
	for _, c in ipairs(candidates) do
		if c.preferred then table.insert(preferred, c) else table.insert(others, c) end
	end
	local pool = (#preferred > 0) and preferred or others
	local stops = {}
	local count = math.min(maxStops, #pool)
	for _ = 1, count do
		local idx = Engine.rand:Integer(1, #pool)
		local pick = table.remove(pool, idx)
		pick.visited = false
		pick.holdProgress = 0
		table.insert(stops, pick)
	end
	return stops
end

local function setNavToNextStop(mission)
	if not mission or not mission.stops then return end
	for i, stop in ipairs(mission.stops) do
		if not stop.visited then
			local wpId = "sightseeing_" .. tostring(mission.id or "m") .. "_" .. tostring(i)
			CrossSystemNav.SetActivePositionBookmark(wpId, {
				kind = "POSITION",
				path = stop.bodyPath,
				label = stop.poiName .. " (" .. stop.bodyName .. ")",
				offset = { x = stop.offsetX or 0, y = stop.offsetY or 0, z = stop.offsetZ or 0 },
				rotating = true,
				lat = stop.latDeg,
				lon = stop.lonDeg,
				alt = stop.elevationM,
				isSurface = true,
			})
			return
		end
	end
	CrossSystemNav.ClearActivePositionBookmark()
end

local function allStopsVisited(mission)
	for _, stop in ipairs(mission.stops or {}) do
		if not stop.visited then return false end
	end
	return true
end

local function updateMissionStatus(mission)
	if not mission then return end
	local doneCount = 0
	for _, s in ipairs(mission.stops or {}) do
		if s.visited then doneCount = doneCount + 1 end
	end
	local total = #(mission.stops or {})
	if doneCount >= total then
		mission.status = "ACTIVE"
		mission.location = mission.originStationPath
		mission.targetLabel = "Return to " .. (mission.originName or "Origin")
	else
		mission.location = mission.stops[doneCount + 1].bodyPath
		mission.targetLabel = string.format("Stop %d/%d: %s", doneCount + 1, total, mission.stops[doneCount + 1].poiName)
	end
end

local function onChat(form, ref, option)
	local ad = ads[ref]
	if not ad then return end

	form:Clear()
	if option == -1 then
		form:Close()
		return
	end

	local flav = flavours[ad.flavour]
	if option == 0 then
		form:SetFace(ad.client)
		local msg = string.interp(flav.intro, {
			stops = tostring(#ad.stops),
			system = ad.systemName,
			origin = ad.originName,
			cash = Format.Money(ad.reward, false),
			bonus = Format.Money(ad.bonus, false),
		})
		form:SetMessage(msg)
	elseif option == 1 then
		local list = {}
		for i, s in ipairs(ad.stops) do
			table.insert(list, string.format("%d. %s on %s", i, s.poiName, s.bodyName))
		end
		form:SetMessage("Planned itinerary:\n" .. table.concat(list, "\n") .. "\n\nHold within 2.5 km of each site for 10 seconds.")
	elseif option == 2 then
		form:SetMessage(string.format("Just %d passenger(s). Deadline is %s. %s (%s).",
			ad.groupSize, Format.Date(ad.due), flav.bonusText, Format.Money(ad.bonus, false)))
	elseif option == 3 then
		local freeBerths = Passengers.CountFreeBerths(Game.player)
		if freeBerths < ad.groupSize then
			form:SetMessage(string.format("You need at least %d free passenger berth(s) to accept this charter.", ad.groupSize))
			form:AddOption("Understood.", -1)
			return
		end

		form:RemoveAdvertOnClose()
		ads[ref] = nil

		for _, s in ipairs(ad.stops) do
			if Game.MarkSurfacePOIMissionKnown then
				Game.MarkSurfacePOIMissionKnown(s.bodyPath, s.poiId)
			end
		end

		local paxList = { ad.client }
		for i = 2, ad.groupSize do
			table.insert(paxList, Character.New({ role = flav.role, title = flav.title, org = flav.org }))
		end

		local mission = Mission.New({
			type = MissionTypeName,
			id = "ss_" .. tostring(math.floor(Game.time)) .. "_" .. tostring(Engine.rand:Integer(1000, 9999)),
			client = ad.client,
			passengers = paxList,
			flavour = ad.flavour,
			archetype = flav.archetype,
			originStationPath = ad.originStationPath,
			originName = ad.originName,
			systemName = ad.systemName,
			location = ad.stops[1].bodyPath,
			due = ad.due,
			reward = ad.reward,
			bonus = ad.bonus,
			groupSize = ad.groupSize,
			stops = ad.stops,
			startHull = Game.player.GetHullPercent and Game.player:GetHullPercent() or 100,
			bonusEligible = true,
			status = "ACTIVE",
		})
		updateMissionStatus(mission)

		for _, pax in ipairs(paxList) do
			Passengers.EmbarkPassenger(Game.player, pax)
		end

		table.insert(missions, mission)
		MissionUtils.SetupOverdueTimer(mission)
		setNavToNextStop(mission)

		form:SetMessage("Excellent! We're strapped in and ready. Our first landmark is marked on your surface navigation.")
		return
	end

	form:AddOption("What is the itinerary?", 1)
	form:AddOption("How many passengers and what is the deadline?", 2)
	form:AddOption("Accept charter.", 3)
	form:AddOption("Not right now.", -1)
end

local function onDelete(ref)
	ads[ref] = nil
end

local function isEnabled(ref)
	return ads[ref] ~= nil
end

local function placeAdvert(station, ad)
	if not station or not ad or not ad.stops or #ad.stops == 0 then return end
	local flav = flavours[ad.flavour]
	if not flav then return end

	local desc = string.interp(flav.adtext, {
		stops = tostring(#ad.stops),
		system = ad.systemName,
		origin = ad.originName,
		cash = Format.Money(ad.reward, false),
	})

	local ref = station:AddAdvert({
		title = flav.adtitle,
		description = desc,
		icon = "taxi",
		due = ad.due,
		reward = ad.reward,
		location = ad.stops[1].bodyPath,
		onChat = onChat,
		onDelete = onDelete,
		isEnabled = isEnabled,
	})
	ads[ref] = ad
end

local function makeAdvert(station)
	if not Game.system or not station then return end
	local flavIdx = Engine.rand:Integer(1, #flavours)
	local flav = flavours[flavIdx]
	local maxStops = Engine.rand:Integer(1, 3)
	local stops = buildStopList(Game.system, flav.preferredKinds, maxStops)
	if #stops == 0 then return end

	local groupSize = (flav.archetype == "tourist") and Engine.rand:Integer(1, 2) or 1
	local baseReward = (1400 + #stops * 950) * groupSize
	local bonus = math.floor(baseReward * 0.35)
	local travelHours = 4 + #stops * 4
	local due = Game.time + travelHours * 3600

	local client = Character.New({ role = flav.role, title = flav.title, org = flav.org })
	local ad = {
		flavour = flavIdx,
		station = station,
		originStationPath = station.path,
		originName = station.label or "Origin Starport",
		systemName = Game.system.name or "System",
		stops = stops,
		groupSize = groupSize,
		reward = baseReward,
		bonus = bonus,
		due = due,
		client = client,
	}
	placeAdvert(station, ad)
end

local function tickObservation()
	if not Game.player or not Game.system or #missions == 0 then return end
	local player = Game.player
	local curHull = player.GetHullPercent and player:GetHullPercent() or 100

	for _, m in ipairs(missions) do
		if m.status == "ACTIVE" and not allStopsVisited(m) then
			if m.archetype == "tourist" and curHull < (m.startHull or 100) then
				m.bonusEligible = false
			end
			for _, stop in ipairs(m.stops) do
				if not stop.visited and Game.GetAllSurfacePOIs then
					local ok, pois = pcall(Game.GetAllSurfacePOIs, stop.bodyPath)
					if ok and pois then
						for _, poi in ipairs(pois) do
							if poi.id == stop.poiId and poi.playerDistM and poi.playerDistM <= OBSERVE_RANGE_M then
								stop.holdProgress = (stop.holdProgress or 0) + 1
								if m.archetype == "photographer" and poi.playerDistM > 1200 then
									m.bonusEligible = false
								elseif m.archetype == "geologist" and poi.playerDistM > 1000 then
									m.bonusEligible = false
								end
								if stop.holdProgress == 1 then
									Comms.ImportantMessage(string.format("Sightseeing Hold: %s in view. Maintain proximity for %ds.", stop.poiName, HOLD_SECONDS))
								end
								if stop.holdProgress >= HOLD_SECONDS then
									stop.visited = true
									updateMissionStatus(m)
									if allStopsVisited(m) then
										Comms.ImportantMessage(string.format("All sightseeing stops complete! Return passengers to %s.", m.originName))
										CrossSystemNav.ClearActivePositionBookmark()
									else
										Comms.ImportantMessage(string.format("Observation complete: %s. Proceeding to next landmark.", stop.poiName))
										setNavToNextStop(m)
									end
								end
								break
							end
						end
					end
					break
				end
			end
		end
	end
end

local function ensureTimer()
	if timerStarted then return end
	timerStarted = true
	Timer:CallEvery(1, function()
		if not timerStarted then return true end
		tickObservation()
		return false
	end)
end

local function onCreateBB(station)
	local num = Engine.rand:Integer(1, 2)
	for _ = 1, num do
		makeAdvert(station)
	end
end

local function onUpdateBB(station)
	for ref, ad in pairs(ads) do
		if ad.station == station and Game.time > ad.due - 3600 then
			station:RemoveAdvert(ref)
		end
	end
	if Engine.rand:Integer(1, 3) == 1 then
		makeAdvert(station)
	end
end

local function onShipDocked(ship, station)
	if not ship or not ship:IsPlayer() or not station then return end
	for i = #missions, 1, -1 do
		local m = missions[i]
		if m.originStationPath == station.path and allStopsVisited(m) then
			for _, pax in ipairs(m.passengers or {}) do
				pcall(Passengers.DisembarkPassenger, Game.player, pax)
			end
			local payout = m.reward or 0
			if Game.time <= (m.due or 0) then
				if m.bonusEligible then
					payout = payout + (m.bonus or 0)
					Comms.ImportantMessage(string.format("Sightseeing Charter Complete! Paid %s (including %s bonus).",
						Format.Money(payout, false), Format.Money(m.bonus or 0, false)))
				else
					Comms.ImportantMessage(string.format("Sightseeing Charter Complete! Paid %s.", Format.Money(payout, false)))
				end
				Game.player:AddMoney(payout)
			else
				local latePay = math.floor(payout * 0.5)
				Game.player:AddMoney(latePay)
				Comms.ImportantMessage(string.format("Charter returned overdue. Reduced payment: %s.", Format.Money(latePay, false)))
			end
			m:Remove()
			table.remove(missions, i)
		end
	end
end

local function onGameStart()
	ads = {}
	missions = {}
	if loaded_data then
		for _, ad in pairs(loaded_data.ads or {}) do
			if ad.station and ad.station:exists() and not MissionUtils.IsAdExpired(ad, Game.time) then
				placeAdvert(ad.station, ad)
			end
		end
		missions = loaded_data.missions or {}
		for _, m in ipairs(missions) do
			MissionUtils.SetupOverdueTimer(m)
		end
		loaded_data = nil
	end
	ensureTimer()
end

local function onGameEnd()
	ads = {}
	missions = {}
	loaded_data = nil
	timerStarted = false
end

local function buildMissionDescription(m)
	local ui = require 'pigui'
	local stopNames = {}
	for _, s in ipairs(m.stops or {}) do
		local mark = s.visited and "[Done]" or "[Pending]"
		table.insert(stopNames, string.format("%s (%s) %s", s.poiName or "Site", s.bodyName or "Body", mark))
	end
	return {
		description = string.format("Round-trip sightseeing charter in %s returning to %s.\nItinerary:\n- %s",
			m.systemName or "System", m.originName or "Origin", table.concat(stopNames, "\n- ")),
		details = {
			{ "Client", (m.client and m.client.name) or "Passenger" },
			{ "Origin", m.originName or "Origin Starport" },
			{ "Stops", tostring(#(m.stops or {})) },
			{ "Status", m.targetLabel or (allStopsVisited(m) and "Return to Origin" or "En Route") },
			{ "Deadline", ui.Format.Date(m.due or 0) },
			{ "Payout", ui.Format.Money(m.reward or 0, false) },
		},
		location = m.location,
		client = m.client,
	}
end

Event.Register("onCreateBB", onCreateBB)
Event.Register("onUpdateBB", onUpdateBB)
Event.Register("onShipDocked", onShipDocked)
Event.Register("onGameStart", onGameStart)
Event.Register("onGameEnd", onGameEnd)

Mission.RegisterType(MissionTypeName, "Sightseeing Charter", buildMissionDescription)

Serializer:Register("Sightseeing",
	function()
		return { ads = ads, missions = missions }
	end,
	function(data)
		loaded_data = data
	end
)
