-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Character       = require 'Character'
local Commodities     = require 'Commodities'
local Comms           = require 'Comms'
local Engine          = require 'Engine'
local Event           = require 'Event'
local FactionRoles    = require 'FactionRoles'
local FactionStanding = require 'FactionStanding'
local Format          = require 'Format'
local Game            = require 'Game'
local Mission         = require 'Mission'
local PlayerState     = require 'PlayerState'
local Serializer      = require 'Serializer'
local Space           = require 'Space'
local SystemPath      = require 'SystemPath'

local MissionUtils    = require 'modules.MissionUtils'
local ShipBuilder     = require 'modules.MissionUtils.ShipBuilder'

local ExpansionMissions = {}

local MAX_STATION_ADS = 3
local Hours = 3600

local ads = {}
local missions = {}
local loaded_data = nil

-- Transient combat encounter tracking (never serialized)
local activeEncounters = {} -- [missionIndex] = { constructor = ship, hostiles = { [ship] = true }, spawned = bool }

local function getMacroEngine()
	local ok, mod = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
	if ok and mod then return mod end
	return nil
end

local function deserializePath(p)
	if not p then return nil end
	if type(p) == "userdata" then return p end
	if type(p) == "table" and p.x ~= nil and p.y ~= nil and p.z ~= nil and p.i ~= nil then
		if p.b ~= nil and p.b > 0 then
			return SystemPath.New(p.x, p.y, p.z, p.i, p.b)
		end
		return SystemPath.New(p.x, p.y, p.z, p.i)
	end
	return nil
end

local function serializePath(sp)
	if not sp then return nil end
	if type(sp) == "table" and sp.x ~= nil then return sp end
	return {
		x = sp.sectorX,
		y = sp.sectorY,
		z = sp.sectorZ,
		i = sp.systemIndex,
		b = sp.bodyIndex or 0,
	}
end

local function sameSystem(pA, pB)
	if not pA or not pB then return false end
	local a = deserializePath(pA)
	local b = deserializePath(pB)
	return a and b and a:IsSameSystem(b) or false
end

local function getFactionNameForSystem(sys)
	return (sys and sys.faction and sys.faction.name) or "Independent"
end

local function makeClient(factionName, roleTitle)
	local label = (factionName and not FactionRoles.IsStatelessFaction(factionName))
		and (factionName .. " " .. roleTitle)
		or ("Frontier " .. roleTitle)
	return Character.New({ title = label })
end

local function recordReward(amount, factionName, standingDelta, title, note)
	if amount and amount > 0 then
		PlayerState.AddMoney(amount)
	end
	if factionName and not FactionRoles.IsStatelessFaction(factionName) and standingDelta and standingDelta ~= 0 then
		pcall(FactionStanding.Adjust, factionName, standingDelta)
	end
	local okFL, FlightLog = pcall(require, 'modules.FlightLog.FlightLog')
	if okFL and FlightLog and FlightLog.RecordTransaction and amount and amount > 0 then
		FlightLog.RecordTransaction({
			category = "MISSIONS",
			title = title .. string.format(" (+%s)", Format.Money(amount, false)),
			amount = amount,
			details = {
				{ "Employer", factionName or "Frontier Authority" },
				{ "Contract Payout", Format.Money(amount, false) },
			},
			note = note or title,
		})
	end
end

local function removeMissionAt(idx)
	local m = missions[idx]
	if m then
		MissionUtils.RemoveOverdueTimer(m)
		m:Remove()
	end
	activeEncounters[idx] = nil
	table.remove(missions, idx)
end

local function postAdvert(station, ad)
	local title, desc
	if ad.kind == "EXPANSION_HAUL" then
		title = string.format("[EXPANSION HAUL] %dt %s -> %s", ad.amount, ad.cargotype:GetName(), ad.stagingSystemName)
		desc = string.format("Deliver %dt of %s to Staging Depot %s (%s) for %s expansion. Payout: %s.",
			ad.amount, ad.cargotype:GetName(), ad.stagingStationName, ad.stagingSystemName, ad.targetName, Format.Money(ad.reward, false))
	elseif ad.kind == "CONVOY_ESCORT" then
		title = string.format("[CONVOY ESCORT] Protect %s Builder Convoy -> %s", ad.factionName, ad.targetName)
		desc = string.format("Escort %s constructor convoy in %s against raiders. Payout: %s.",
			ad.factionName, ad.targetName, Format.Money(ad.reward, false))
	elseif ad.kind == "CONVOY_SABOTAGE" then
		title = string.format("[CONVOY SABOTAGE] Raid %s Builder Convoy in %s", ad.targetFaction, ad.targetName)
		desc = string.format("Privateer contract: intercept and destroy %s constructor in %s. Payout: %s.",
			ad.targetFaction, ad.targetName, Format.Money(ad.reward, false))
	elseif ad.kind == "OUTPOST_RECLAMATION" then
		title = string.format("[OUTPOST RECLAMATION] Retake %s (%s)", ad.stationName, ad.targetName)
		desc = string.format("Eliminate rogue garrison occupying %s in %s. Payout: %s.",
			ad.stationName, ad.targetName, Format.Money(ad.reward, false))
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
			form:SetMessage("This frontier expansion contract has expired.")
			return
		end

		form:SetFace(curAd.client)
		local navTarget = deserializePath(curAd.navPath)
		if navTarget then
			form:AddNavButton(navTarget)
		end

		if option == 0 then
			local msg = ""
			if curAd.kind == "EXPANSION_HAUL" then
				msg = string.format(
					"%s is staging construction of %s in %s.\n\nLoad %dt of %s here and deliver to %s (%s) before %s.\n\nContract Payout: %s.",
					curAd.factionName, curAd.stationName, curAd.targetName,
					curAd.amount, curAd.cargotype:GetName(),
					curAd.stagingStationName, curAd.stagingSystemName,
					Format.Date(curAd.due), Format.Money(curAd.reward, false)
				)
			elseif curAd.kind == "CONVOY_ESCORT" then
				msg = string.format(
					"%s Builder Convoy bound for %s faces active raider threats.\n\nProceed to %s and defend the constructor freighter until hostile raiders are neutralized.\n\nDeadline: %s | Payout: %s.",
					curAd.factionName, curAd.targetName, curAd.targetName,
					Format.Date(curAd.due), Format.Money(curAd.reward, false)
				)
			elseif curAd.kind == "CONVOY_SABOTAGE" then
				msg = string.format(
					"Rival power %s is deploying a Builder Convoy in %s.\n\nIntercept the %s constructor in %s and destroy it before deployment completes.\n\nDeadline: %s | Payout: %s.",
					curAd.targetFaction, curAd.targetName, curAd.targetFaction, curAd.targetName,
					Format.Date(curAd.due), Format.Money(curAd.reward, false)
				)
			elseif curAd.kind == "OUTPOST_RECLAMATION" then
				msg = string.format(
					"Deep-space outpost %s in %s has been seized by rogue elements.\n\nJump to %s and eliminate the hostile garrison to restore %s control.\n\nDeadline: %s | Payout: %s.",
					curAd.stationName, curAd.targetName, curAd.targetName, curAd.factionName,
					Format.Date(curAd.due), Format.Money(curAd.reward, false)
				)
			end
			form:SetMessage(msg)
			form:AddOption("Accept frontier expansion contract", 1)

		elseif option == 1 then
			if curAd.kind == "EXPANSION_HAUL" then
				local cargoMgr = Game.player:GetComponent('CargoManager')
				if cargoMgr:GetFreeSpace() < curAd.amount then
					form:SetMessage(string.format("Insufficient free cargo hold (%dt required).", curAd.amount))
					form:RemoveNavButton()
					return
				end
				cargoMgr:AddCommodity(curAd.cargotype, curAd.amount)
			end

			form:RemoveAdvertOnClose()
			ads[ref] = nil

			local mission = Mission.New({
				type              = "ExpansionMission",
				kind              = curAd.kind,
				client            = curAd.client,
				location          = deserializePath(curAd.navPath),
				navPath           = serializePath(curAd.navPath),
				projectId         = curAd.projectId,
				factionName       = curAd.factionName,
				targetFaction     = curAd.targetFaction,
				targetName        = curAd.targetName,
				stationName       = curAd.stationName,
				stagingStationName = curAd.stagingStationName,
				stagingSystemName = curAd.stagingSystemName,
				cargoName         = curAd.cargoName,
				cargotype         = curAd.cargotype,
				amount            = curAd.amount or 0,
				reward            = curAd.reward,
				due               = curAd.due,
				status            = "ACTIVE",
			})

			table.insert(missions, mission)
			MissionUtils.SetupOverdueTimer(mission)
			form:SetMessage(string.format("Contract logged. Proceed to %s before %s.",
				curAd.kind == "EXPANSION_HAUL" and (curAd.stagingStationName .. " (" .. curAd.stagingSystemName .. ")") or curAd.targetName,
				Format.Date(curAd.due)))
		end
	end

	local okRef, ref = pcall(function()
		return station:AddAdvert({
			title       = title,
			description = desc,
			icon        = (ad.kind == "EXPANSION_HAUL") and "haul" or "combat",
			due         = ad.due,
			reward      = ad.reward,
			location    = deserializePath(ad.navPath),
			onChat      = onChat,
			onDelete    = function(r) ads[r] = nil end,
		})
	end)
	if okRef and ref then
		ads[ref] = ad
	end
end

local function populateStationAds(station)
	if not station or not Game.system then return end
	local MacroEngine = getMacroEngine()
	if not MacroEngine or not MacroEngine.GetActiveExpansionProjects then return end

	local existingCount = 0
	for _, ad in pairs(ads) do
		if ad.domicileKey == tostring(station.path) then
			existingCount = existingCount + 1
		end
	end
	if existingCount >= MAX_STATION_ADS then return end

	local curFaction = getFactionNameForSystem(Game.system)
	local projects = MacroEngine.GetActiveExpansionProjects()
	local now = Game.time or 0

	for _, proj in ipairs(projects) do
		if existingCount >= MAX_STATION_ADS then break end

		local stagingSp = deserializePath(proj.stagingStationPath) or deserializePath(proj.stagingSystemPath)
		local targetSp = deserializePath(proj.targetPath)
		local distFromHere = stagingSp and Game.system:DistanceTo(stagingSp) or 999

		-- 1. Staging Haul from nearby stations (within 25 ly)
		if proj.status == "STAGING" and stagingSp and distFromHere <= 25.0 and proj.manifest then
			local pickedComm = nil
			local needed = 0
			for cname, mItem in pairs(proj.manifest) do
				local rem = math.max(0, (mItem.required or 0) - (mItem.delivered or 0))
				if rem > 0 and Commodities[cname] then
					pickedComm = Commodities[cname]
					needed = rem
					break
				end
			end
			if pickedComm and needed > 0 then
				local amount = math.min(needed, Engine.rand:Integer(10, 32))
				local reward = math.floor(amount * (pickedComm.price or 100) * 1.45 + distFromHere * 180 + 1800)
				local haulDur = (distFromHere <= 0.01)
					and (12 * Hours)
					or (MissionUtils.TravelTime(distFromHere, stagingSp, { extraMass = amount }) * 1.25)
				postAdvert(station, {
					kind = "EXPANSION_HAUL",
					domicileKey = tostring(station.path),
					client = makeClient(proj.factionName, "Construction Logistics"),
					navPath = serializePath(stagingSp),
					projectId = proj.id,
					factionName = proj.factionName,
					targetName = proj.targetName,
					stationName = proj.stationName,
					stagingStationName = proj.stagingStationName,
					stagingSystemName = proj.stagingSystemName,
					cargoName = pickedComm.name,
					cargotype = pickedComm,
					amount = amount,
					reward = reward,
					due = now + haulDur,
					expiresAt = MissionUtils.CalcBoardTimeout(now, haulDur, 24),
				})
				existingCount = existingCount + 1
			end
		end

		-- 2. Convoy Escort (when project is in transit or >= 80% staged)
		if existingCount < MAX_STATION_ADS and targetSp and distFromHere <= 30.0
			and (proj.status == "CONVOY_TRANSIT" or (proj.progress or 0) >= 80.0) then
			local reward = 18000 + (proj.tier or 1) * 9500
			local dTarget = Game.system:DistanceTo(targetSp)
			local escortDur = ((dTarget <= 0.01)
				and (24 * Hours)
				or (MissionUtils.TravelTime(dTarget, targetSp) * 1.35)) + 24 * Hours
			postAdvert(station, {
				kind = "CONVOY_ESCORT",
				domicileKey = tostring(station.path),
				client = makeClient(proj.factionName, "Convoy Command"),
				navPath = serializePath(targetSp),
				projectId = proj.id,
				factionName = proj.factionName,
				targetName = proj.targetName,
				stationName = proj.stationName,
				reward = reward,
				due = now + escortDur,
				expiresAt = MissionUtils.CalcBoardTimeout(now, escortDur, 24),
			})
			existingCount = existingCount + 1
		end

		-- 3. Rival Convoy Sabotage
		if existingCount < MAX_STATION_ADS and targetSp and not FactionRoles.IsStatelessFaction(curFaction)
			and curFaction ~= proj.factionName and curFaction ~= proj.parentFaction then
			local dTarget = Game.system:DistanceTo(targetSp)
			if dTarget <= 35.0 and (proj.status == "CONVOY_TRANSIT" or (proj.progress or 0) >= 75.0) then
				local reward = 22000 + (proj.tier or 1) * 11000
				local sabDur = ((dTarget <= 0.01)
					and (24 * Hours)
					or (MissionUtils.TravelTime(dTarget, targetSp) * 1.35)) + 24 * Hours
				postAdvert(station, {
					kind = "CONVOY_SABOTAGE",
					domicileKey = tostring(station.path),
					client = makeClient(curFaction, "Privateer Bureau"),
					navPath = serializePath(targetSp),
					projectId = proj.id,
					factionName = curFaction,
					targetFaction = proj.factionName,
					targetName = proj.targetName,
					stationName = proj.stationName,
					reward = reward,
					due = now + sabDur,
					expiresAt = MissionUtils.CalcBoardTimeout(now, sabDur, 24),
				})
				existingCount = existingCount + 1
			end
		end
	end

	-- 4. Distant Outpost Reclamation
	if existingCount < MAX_STATION_ADS and MacroEngine.GetDistantOutposts then
		for _, outp in ipairs(MacroEngine.GetDistantOutposts()) do
			if outp.flipped and outp.systemPath then
				local osp = deserializePath(outp.systemPath)
				if osp then
					local dOutpost = Game.system:DistanceTo(osp)
					local recDur = ((dOutpost <= 0.01)
						and (48 * Hours)
						or (MissionUtils.TravelTime(dOutpost, osp) * 1.45)) + 48 * Hours
					postAdvert(station, {
						kind = "OUTPOST_RECLAMATION",
						domicileKey = tostring(station.path),
						client = makeClient(outp.ownerFaction, "Deep Range Command"),
						navPath = serializePath(osp),
						factionName = outp.ownerFaction,
						targetName = outp.systemName,
						stationName = outp.stationName,
						reward = 55000,
						due = now + recDur,
						expiresAt = MissionUtils.CalcBoardTimeout(now, recDur, 48),
					})
					existingCount = existingCount + 1
					break
				end
			end
		end
	end
end

local function spawnMissionEncounter(idx, m)
	if activeEncounters[idx] and activeEncounters[idx].spawned then return end
	if not Game.system or Game.InHyperspace() then return end

	local anchor = Game.player
	local bodies = Space.GetBodies("Planet")
	if bodies and #bodies > 0 then
		anchor = bodies[1]
	end
	if not anchor or not anchor:exists() then return end

	local enc = { constructor = nil, hostiles = {}, spawned = true }
	activeEncounters[idx] = enc

	if m.kind == "CONVOY_ESCORT" then
		local okC, cShip = pcall(function() return Space.SpawnShipNear("lodos", anchor, 18, 28) end)
		if okC and cShip then
			cShip:SetLabel((m.factionName or "Builder") .. " Constructor")
			enc.constructor = cShip
		end
		for i = 1, 2 do
			local okH, hShip = pcall(function()
				return ShipBuilder.SpawnHostileNear("kanara", enc.constructor or anchor, 12, 22, 1.0)
			end)
			if okH and hShip then
				hShip:SetLabel("Corsair Raider")
				enc.hostiles[hShip] = true
				pcall(function() hShip:AIKill(enc.constructor or Game.player) end)
			end
		end
		Comms.ImportantMessage(
			string.format("Builder Convoy located in %s! Eliminate the raiders protecting the constructor.", m.targetName),
			(m.factionName or "Convoy") .. " Command"
		)
	elseif m.kind == "CONVOY_SABOTAGE" then
		local okC, cShip = pcall(function() return Space.SpawnShipNear("lodos", anchor, 20, 30) end)
		if okC and cShip then
			cShip:SetLabel((m.targetFaction or "Rival") .. " Constructor")
			enc.constructor = cShip
			enc.hostiles[cShip] = true
		end
		local okE, eShip = pcall(function()
			return ShipBuilder.SpawnHostileNear("pumpkinseed", enc.constructor or anchor, 8, 14, 1.0)
		end)
		if okE and eShip then
			eShip:SetLabel((m.targetFaction or "Rival") .. " Escort")
			enc.hostiles[eShip] = true
			pcall(function() eShip:AIKill(Game.player) end)
		end
		Comms.ImportantMessage(
			string.format("%s Builder Convoy intercepted in %s! Destroy the constructor vessel.", m.targetFaction or "Rival", m.targetName),
			"Privateer Operations"
		)
	elseif m.kind == "OUTPOST_RECLAMATION" then
		for i = 1, 3 do
			local okH, hShip = pcall(function()
				return ShipBuilder.SpawnHostileNear("kanara", anchor, 15, 25, 1.2)
			end)
			if okH and hShip then
				hShip:SetLabel("Rogue Garrison")
				enc.hostiles[hShip] = true
				pcall(function() hShip:AIKill(Game.player) end)
			end
		end
		Comms.ImportantMessage(
			string.format("Rogue garrison detected at %s (%s). Clear all hostiles to reclaim the outpost.", m.stationName, m.targetName),
			(m.factionName or "Deep Range") .. " Command"
		)
	end
end

function ExpansionMissions.IsHostileTarget(ship)
	if not ship then return false end
	for _, enc in pairs(activeEncounters) do
		if enc.hostiles and enc.hostiles[ship] then
			return true
		end
	end
	return false
end

local function checkSystemEncounters()
	if not Game.system or Game.InHyperspace() then return end
	for idx, m in ipairs(missions) do
		if m.status == "ACTIVE" and m.kind ~= "EXPANSION_HAUL" and sameSystem(m.navPath, Game.system.path) then
			spawnMissionEncounter(idx, m)
		end
	end
end

Event.Register("onCreateBB", function(station)
	populateStationAds(station)
end)

Event.Register("onUpdateBB", function(station)
	for ref, ad in pairs(ads) do
		if MissionUtils.IsAdExpired(ad, Game.time) then
			station:RemoveAdvert(ref)
			ads[ref] = nil
		end
	end
	populateStationAds(station)
end)

Event.Register("onEnterSystem", function()
	activeEncounters = {}
	if Game.system and Game.system.isInterstellar then return end
	checkSystemEncounters()
end)

Event.Register("onLeaveSystem", function()
	activeEncounters = {}
end)

Event.Register("onShipDocked", function(ship, station)
	if not ship or not ship:IsPlayer() or not station then return end
	local cargoMgr = Game.player:GetComponent('CargoManager')
	local MacroEngine = getMacroEngine()

	for i = #missions, 1, -1 do
		local m = missions[i]
		if m.kind == "EXPANSION_HAUL" and m.status == "ACTIVE" and sameSystem(m.navPath, station.path) then
			local comm = m.cargotype or (m.cargoName and Commodities[m.cargoName])
			if comm and cargoMgr and cargoMgr:CountCommodity(comm) >= (m.amount or 0) then
				cargoMgr:RemoveCommodity(comm, m.amount)
				if MacroEngine and MacroEngine.DeliverConstructionCommodity then
					pcall(MacroEngine.DeliverConstructionCommodity, station.path, comm.name, m.amount, "Commander Contract")
				end
				recordReward(m.reward, m.factionName, 5, "Expansion Supply Contract: " .. (m.targetName or "Frontier"),
					string.format("Delivered %dt %s to %s.", m.amount, comm:GetName(), m.stagingStationName or "Staging Depot"))
				Comms.ImportantMessage(
					string.format("Staging delivery verified (%dt %s). Payment of %s credited.",
						m.amount, comm:GetName(), Format.Money(m.reward, false)),
					m.factionName .. " Logistics"
				)
				m.status = "COMPLETED"
				removeMissionAt(i)
			end
		end
	end
end)

Event.Register("onShipDestroyed", function(ship, attacker)
	if not ship then return end
	local MacroEngine = getMacroEngine()

	for i = #missions, 1, -1 do
		local m = missions[i]
		local enc = activeEncounters[i]
		if enc and enc.spawned then
			if m.kind == "CONVOY_ESCORT" then
				if enc.constructor == ship then
					Comms.ImportantMessage("Builder Constructor destroyed! Escort contract failed.", m.factionName or "Command")
					if MacroEngine and MacroEngine.ResolveConvoyEscort and m.projectId then
						pcall(MacroEngine.ResolveConvoyEscort, m.projectId, false)
					end
					m.status = "FAILED"
					removeMissionAt(i)
				elseif enc.hostiles[ship] then
					enc.hostiles[ship] = nil
					if next(enc.hostiles) == nil then
						if MacroEngine and MacroEngine.ResolveConvoyEscort and m.projectId then
							pcall(MacroEngine.ResolveConvoyEscort, m.projectId, true)
						end
						recordReward(m.reward, m.factionName, 8, "Convoy Escort: " .. (m.targetName or "Frontier"),
							string.format("Protected %s Builder Convoy.", m.factionName or "Frontier"))
						Comms.ImportantMessage(
							string.format("Raiders neutralized! %s Builder Convoy cleared for deployment. +%s credited.",
								m.targetName, Format.Money(m.reward, false)),
							m.factionName .. " Command"
						)
						m.status = "COMPLETED"
						removeMissionAt(i)
					end
				end
			elseif m.kind == "CONVOY_SABOTAGE" then
				enc.hostiles[ship] = nil
				if enc.constructor == ship then
					if MacroEngine and MacroEngine.ResolveConvoySabotage and m.projectId then
						pcall(MacroEngine.ResolveConvoySabotage, m.projectId)
					end
					recordReward(m.reward, m.factionName, 8, "Convoy Sabotage: " .. (m.targetName or "Frontier"),
						string.format("Disrupted %s expansion convoy.", m.targetFaction or "Rival"))
					Comms.ImportantMessage(
						string.format("Target constructor destroyed! +%s privateer bounty credited.", Format.Money(m.reward, false)),
						(m.factionName or "Privateer") .. " Bureau"
					)
					m.status = "COMPLETED"
					removeMissionAt(i)
				end
			elseif m.kind == "OUTPOST_RECLAMATION" and enc.hostiles[ship] then
				enc.hostiles[ship] = nil
				if next(enc.hostiles) == nil then
					if MacroEngine and MacroEngine.ReclaimDistantOutpost then
						pcall(MacroEngine.ReclaimDistantOutpost, m.targetName, m.factionName)
					end
					recordReward(m.reward, m.factionName, 10, "Outpost Reclamation: " .. (m.stationName or "Outpost"),
						string.format("Reclaimed %s in %s.", m.stationName or "Outpost", m.targetName or "Deep Space"))
					Comms.ImportantMessage(
						string.format("%s reclaimed! +%s bounty credited.", m.stationName or "Outpost", Format.Money(m.reward, false)),
						(m.factionName or "Command") .. " Directorate"
					)
					m.status = "COMPLETED"
					removeMissionAt(i)
				end
			end
		end
	end
end)

Event.Register("onGameStart", function()
	ads = {}
	missions = loaded_data and loaded_data.missions or {}
	loaded_data = nil
	activeEncounters = {}
	for _, m in ipairs(missions) do
		MissionUtils.SetupOverdueTimer(m)
	end
	checkSystemEncounters()
end)

Event.Register("onGameEnd", function()
	ads = {}
	missions = {}
	loaded_data = nil
	activeEncounters = {}
end)

Serializer:Register("ExpansionMissions",
	function()
		return { missions = missions }
	end,
	function(data)
		loaded_data = data
	end
)

return ExpansionMissions
