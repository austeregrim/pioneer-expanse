-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

--
-- Class: FlightLog
--
-- A flight log, containing the last systems and stations visited by the
-- player. Can be used by scripts to find out where the player has been
-- recently.

local Game = require 'Game'
local Event = require 'Event'
local Format = require 'Format'
local Serializer = require 'Serializer'
local PlayerState= require 'PlayerState'

local utils = require 'utils'

local Character = require 'Character'

local FlightLogEntry = require 'modules.FlightLog.FlightLogEntries'

-- default values (private)
---@type integer
local MaxTotalNonCustomElements = 3000

-- private data - the log itself
---@type FlightLogEntry.Base[]
local FlightLogData = {}
local missionLogSeq = 0

local FlightLog = {}

---How many default (so without custom elements) entries are there?
---@type integer
local NonCustomElementCount = 0

---@praram count integer The amount to alter the count of default elements by
local function AdjustNonCustomElementCount( count )
	NonCustomElementCount = NonCustomElementCount + count
end

FlightLogEntry.Base.non_custom_count_change = AdjustNonCustomElementCount

--- If there are two system events back to back, starting at first_index
--- entering and leaving the same system, it will put them together
--- as a single system event
---
---@param first_index integer The index of the first element in the array (so the latest event) to collapse
---@return boolean true if the two were collapesed.
local function ConsiderCollapseSystemEventPair( first_index )

	if #FlightLogData < 2 then return false end

	local second = FlightLogData[first_index]
	local first = FlightLogData[first_index+1]

	if ( second:IsCustom() ) then return false end
	if ( second:GetType() ~= "System" ) then return false end
	---@cast second SystemLogEntry

	-- is the latest one actually an arrival event, or already collapsed.
	if ( second.arrtime ~= nil ) then return fale end

	if ( first:IsCustom() ) then return false end
	if ( first:GetType() ~= "System" ) then return false end
	---@cast first SystemLogEntry

	-- is the first one actually a departure event or already collapsed
	if ( first.deptime ~= nil ) then return false end

	if ( first.systemp ~= second.systemp ) then return false end

	second.arrtime = first.arrtime
	table.remove( FlightLogData, first_index+1 )

	AdjustNonCustomElementCount( -1 )

	return true
end


-- This will run through the array of events and if there are two system events
-- back to back, entering and leaving the same system, it will put them together
-- as a single system event
local function CollapseSystemEvents()
	for i = #FlightLogData-1, 1, -1 do
		ConsiderCollapseSystemEventPair( i )
	end
end

-- This will run through the array of events and remove any non custom ones
-- if we have exceeded our maximum size, until that maximum size is reattained.
local function TrimLogSize()
	if NonCustomElementCount > MaxTotalNonCustomElements then
		CollapseSystemEvents()

		if NonCustomElementCount > MaxTotalNonCustomElements then
			for i = #FlightLogData, 1, -1 do
				local v = FlightLogData[i]
				if not v:IsCustom() then
					table.remove( FlightLogData, i )
					AdjustNonCustomElementCount( -1 )
					if i > 1 then
						ConsiderCollapseSystemEventPair( i-1 )
					end

					if NonCustomElementCount <= MaxTotalNonCustomElements then
						return
					end
				end
			end
		end
	end
end

--
-- Group: Methods
--
-- Method: AddEntry
--
-- Adds an entry to the flightlog
--
-- Parameters:
--   entry - The entry to add to the list
---@param entry FlightLogEntry.Base
function FlightLog.AddEntry(entry)
	table.insert(FlightLogData, 1, entry )

	if not entry:IsCustom() then
		AdjustNonCustomElementCount( 1 )
	end

	if not ConsiderCollapseSystemEventPair(1) then
		TrimLogSize()
	end
end

-- Method: RemoveEntry
--
-- Removes an entry from the flightlog
--
-- Parameters:
--   entry - The entry to remove from the list
---@param entry FlightLogEntry.Base
function FlightLog:RemoveEntry(entry)
	if not entry:IsCustom() then
		AdjustNonCustomElementCount( -1 )
	end
	local index = utils.remove_elem( FlightLogData, entry )
	if index > 1 then
		ConsiderCollapseSystemEventPair( index-1 )
	end
end

-- Method: MakeCustomEntry
--
-- Create a custom entry. A set of information is automatically
-- compiled, in a header.
--
-- > FlightLog.MakeCustomEntry(text)
--
-- Header:
--
--   path - System path, pointing to player's current sytem
--   time - Game date
--   money - Financial balance at time of record creation
--   location - Array, with two strings: flight state, and relevant additional string
--   manual entry - Free text string
--
-- Parameters:
--
--   text - Text to accompany the log
--
---@param text string?
function FlightLog.MakeCustomEntry(text)
	text = text or ""
	local location = ""
	local state = Game.player:GetFlightState()
	local path = ""

	if state == "DOCKED" then
		local station = Game.player:GetDockedWith()
		local parent_body = station.path:GetSystemBody().parent.name
		location = {station.type, station.label, parent_body}
		path = Game.system.path
	elseif state == "DOCKING" or state == "UNDOCKING" then
		location = {state, Game.player:FindNearestTo("SPACESTATION").label}
		path = Game.system.path
	elseif state == "FLYING" then
		if Game.player.frameBody then
			location = {state, Game.player.frameBody.label}
		else
			location = {state, Game.system.name} -- if orbiting a system barycenter, there will be no frame object
		end
		path = Game.system.path
	elseif state == "LANDED" then
		path = Game.system.path
		local alt, vspd, lat, long = Game.player:GetGPS()
		if not (lat and long) then
			lat, long = "nil", "nil"
		end
		location = {state, Game.player:FindNearestTo("PLANET").label, lat, long}
	elseif state == "JUMPING" or state == "HYPERSPACE" then
		--if in hyperspace, there's no Game.system
		local spath, sysname = Game.player:GetHyperspaceDestination()
		path = spath
		location = {state, sysname}
	end

	FlightLog.AddEntry( FlightLogEntry.Custom.New( path, Game.time, PlayerState.GetMoney(), location, text ) )
end

--
-- Method: InsertCustomEntry
--
-- Insert an element into custom flight log with all required fields
--
-- > FlightLog.InsertCustomEntry(entry)
--
-- Parameters:
--
--   entry - table
--
-- Entry:
--
--   path - System path
--   time - Game date
--   money - Financial balance at time of record creation
--   location - Array, with two strings: flight state, and relevant additional string
--   entry - Free text string
--
---@param entry table
function FlightLog.InsertCustomEntry(entry)
	if entry.path and entry.time and entry.money and entry.location and entry.entry then
		FlightLog.AddEntry( FlightLogEntry.Custom.New( entry.path, entry.time, entry.money, entry.location, entry.entry ) )
		return true
	else
		return false
	end
end

--
-- Method: InsertSystemEntry
--
-- Insert an element into system flight log with all required fields
--
-- > FlightLog.InsertSystemEntry(entry)
--
-- Parameters:
--
--   entry - table
--
-- Entry:
--
--   path - System path, pointing to player's current system
--   arrtime - Game date, arrival
--   deptime - Game date, departure (optional)
--   entry - Free text string (optional)
--
---@param entry table
function FlightLog.InsertSystemEntry(entry)
	if entry.path and (entry.arrtime or entry.deptime) then
		FlightLog.AddEntry( FlightLogEntry.System.New( entry.path, entry.arrtime, entry.deptime, entry.entry or "" ) )
		return true
	else
		return false
	end
end

--
-- Method: InsertStationEntry
--
-- Insert an element into station flight log with all required fields
--
-- > FlightLog.InsertStationEntry(entry)
--
-- Parameters:
--
--   entry - table
--
-- Entry:
--
--   path - System path
--   deptime - Game date, _arrival_
--   money - Financial balance at time of record creation
--   entry - Free text string (optional)
--
---@param entry table
function FlightLog.InsertStationEntry(entry)
	if entry.path and entry.deptime and entry.money then
		FlightLog.AddEntry( FlightLogEntry.Station.New( entry.path, entry.deptime, entry.money, entry.entry or "" ) )
		return true
	else
		return false
	end
end

-- Method: GetLogEntries
--
-- Example:
--
-- > for entry in FlightLog.GetLogEntries( { "Custom", "System", "Station" ) do
-- >   print( entry.GetType(), entry.entry )
-- > end
--
-- Parameters:
--
--    types - A table where keys are log types to include and the value is a boolean, set to true to include that type
--    maximum  - An optional integer, with the maximum number of entries to include
--    earliest_first - An optional boolean to say if the log should be ordered in chronological order or reverse chronological order
--
-- Returns:
--
--    An iterator function that when called repeatedly returns the next entry or nil when complete
--
---@param types table<string,boolean>?
---@param maximum integer?
---@param earliest_first boolean?
---
---@return fun():FlightLogEntry.Base
function FlightLog:GetLogEntries(types, maximum, earliest_first)

	local counter = 0
	maximum = maximum or #FlightLogData
	return function ()
		while counter < maximum do
			counter = counter + 1

			local v
			if earliest_first then
				v = FlightLogData[(#FlightLogData+1) - counter]
			else
				v = FlightLogData[counter]
			end
			-- TODO: Can we map the types to serialization indexes and check these
			-- as they may be faster than the  manipulation comapare stuff.
			if nil == types or types[ v:GetType() ] then
				return v
			end
		end
		return nil
	end
end

-- LOGGING

-- onLeaveSystem
local AddSystemDepartureToLog = function (ship)
	if Game.system and Game.system.isInterstellar then return end
	FlightLog.AddEntry( FlightLogEntry.System.New( Game.system.path, nil, Game.time, nil ) )
end

-- onEnterSystem
local AddSystemArrivalToLog = function (ship)
	if Game.system and Game.system.isInterstellar then return end
	FlightLog.AddEntry( FlightLogEntry.System.New( Game.system.path, Game.time, nil, nil ) )
	FlightLog.SyncActiveMissions()
end

-- onPlayerDocked
local AddStationToLog = function (ship, station)
	FlightLog.AddEntry( FlightLogEntry.Station.New( station.path, Game.time, PlayerState.GetMoney(), nil ) )
	FlightLog.SyncActiveMissions()
end

local function extractOriginInfo()
	local originSystem = (Game.system and Game.system.path) or nil
	local originStation = ""
	if Game.player and Game.player:exists() and Game.player:GetFlightState() == "DOCKED" then
		local st = Game.player:GetDockedWith()
		if st and st:exists() then
			originStation = st.label or ""
		end
	end
	return originSystem, originStation
end

local function extractDestinationLabel(dest)
	if not dest then return "" end
	if type(dest) == "string" then return dest end
	if type(dest) == "userdata" then
		local ok, text = pcall(function()
			local sys = dest:GetStarSystem()
			local sysName = sys and sys.name or ""
			if dest.bodyIndex and dest:IsBodyPath() then
				local sbody = dest:GetSystemBody()
				if sbody and sbody.name then
					return (sysName ~= "") and (sbody.name .. ", " .. sysName) or sbody.name
				end
			end
			return sysName
		end)
		if ok and text then return text end
	end
	return ""
end

---@param logId string
---@return FlightLogEntry.Mission|nil
function FlightLog.FindMissionEntry(logId)
	if not logId or logId == "" then return nil end
	for _, entry in ipairs(FlightLogData) do
		if entry:GetType() == "Mission" and entry.missionId == logId then
			return entry
		end
	end
	return nil
end

---@param mission table
---@return FlightLogEntry.Mission|nil
function FlightLog.RecordMissionAccepted(mission)
	if not mission then return nil end
	if mission._logId then
		local existing = FlightLog.FindMissionEntry(mission._logId)
		if existing then
			existing:SetStatus(mission.status or "ACTIVE", nil, {
				destination = mission.destination or mission.location,
				due = mission.due,
				reward = mission.reward,
			})
			return existing
		end
	end

	missionLogSeq = missionLogSeq + 1
	local logId = string.format("M-%d-%d", math.floor(Game.time or 0), missionLogSeq)
	mission._logId = logId

	local missionType = (mission.GetTypeDescription and mission:GetTypeDescription()) or mission.type or "Mission"
	local status = mission.status or "ACTIVE"
	local clientName = (mission.client and mission.client.name) or ""
	local originSystem, originStation = extractOriginInfo()
	local dest = mission.destination or mission.location
	local destLabel = extractDestinationLabel(dest)

	local entry = FlightLogEntry.Mission.New(
		logId,
		missionType,
		status,
		clientName,
		originSystem,
		originStation,
		dest,
		destLabel,
		Game.time or 0,
		mission.due,
		mission.reward
	)
	FlightLog.AddEntry(entry)
	return entry
end

---@param mission table
---@param newStatus string?
---@param note string?
function FlightLog.UpdateMissionStatus(mission, newStatus, note)
	if not mission then return end
	local entry = mission._logId and FlightLog.FindMissionEntry(mission._logId)
	if not entry then
		entry = FlightLog.RecordMissionAccepted(mission)
	end
	if entry then
		entry:SetStatus(newStatus or mission.status or "ACTIVE", note, {
			destination = mission.destination or mission.location,
			due = mission.due,
			reward = mission.reward,
		})
	end
end

---@param mission table
function FlightLog.RemoveMissionEntry(mission)
	if not mission or not mission._logId then return end
	local entry = FlightLog.FindMissionEntry(mission._logId)
	if entry then
		FlightLog:RemoveEntry(entry)
	end
end

function FlightLog.SyncActiveMissions()
	local player = Character.persistent and Character.persistent.player
	if not player or not player.missions then return end
	for _, mission in pairs(player.missions) do
		local entry = mission._logId and FlightLog.FindMissionEntry(mission._logId)
		if not entry then
			FlightLog.RecordMissionAccepted(mission)
		else
			local curStatus = mission.status or "ACTIVE"
			local curDest = mission.destination or mission.location
			if entry.status ~= curStatus or (curDest ~= nil and entry.destination ~= curDest) then
				FlightLog.UpdateMissionStatus(mission, curStatus)
			end
		end
	end
end

-- Method: RecordTransaction
--
-- Records a financial transaction into the flight log with relative transaction details
--
-- > FlightLog.RecordTransaction(data)
--
---@param data { category: string, title: string, amount: number, details: table, note: string?, stationName: string?, systemp: SystemPath? }
function FlightLog.RecordTransaction(data)
	if not data then return end
	local time = Game.time or 0
	local systemp = data.systemp or (Game.system and Game.system.path) or nil
	local stationName = data.stationName or ""
	if stationName == "" and Game.player and Game.player:exists() and Game.player:GetFlightState() == "DOCKED" then
		local st = Game.player:GetDockedWith()
		if st and st:exists() then
			stationName = st.label
		end
	end
	local balance = PlayerState.GetMoney()
	local entry = FlightLogEntry.Transaction.New(
		time,
		systemp,
		stationName,
		data.category or "TRANSACTION",
		data.title or "Financial Transaction",
		data.amount or 0,
		balance,
		data.details or {},
		data.note or ""
	)
	FlightLog.AddEntry(entry)
end

function FlightLog.OrganizeEntries()

	local function sortf( a, b )
		return a.sort_date > b.sort_date
	end

	table.sort( FlightLogData, sortf )

	CollapseSystemEvents()
end

-- LOADING AND SAVING

local loaded_data

local onGameStart = function ()

	if loaded_data then
		FlightLogData = loaded_data.Data or {}
		missionLogSeq = loaded_data.MissionLogSeq or 0
	end

	if missionLogSeq == 0 then
		for _, e in ipairs(FlightLogData) do
			if e:GetType() == "Mission" and e.missionId then
				local seq = tonumber(string.match(e.missionId, "%-(%d+)$"))
				if seq and seq > missionLogSeq then
					missionLogSeq = seq
				end
			end
		end
	end

	NonCustomElementCount = 0
	for _, e in pairs(FlightLogData) do
		if not e:IsCustom() then
			AdjustNonCustomElementCount( 1 )
		end
	end

	loaded_data = nil
	FlightLog.SyncActiveMissions()
end

local onGameEnd = function ()
	FlightLogData = {}
	NonCustomElementCount = 0
	missionLogSeq = 0
end

local serialize = function ()
	return {
		Data = FlightLogData,
		MissionLogSeq = missionLogSeq,
	}
end

local unserialize = function (data)
	loaded_data = data
end

Event.Register("onEnterSystem", AddSystemArrivalToLog)
Event.Register("onLeaveSystem", AddSystemDepartureToLog)
Event.Register("onPlayerDocked", AddStationToLog)

-- Interdiction Event Listeners
local function getShipDesc(ship)
	if not ship then return "Unknown Contact" end
	local label = ship.label or "Unknown Contact"
	local okDef, ShipDef = pcall(require, 'ShipDef')
	local shipId = ship.shipId
	local def = okDef and ShipDef and shipId and ShipDef[shipId]
	if def and def.name then
		return string.format("%s (%s)", def.name, label)
	end
	return label
end

local onInterdictionDrop = function(attacker, target, submitted)
	local player = Game.player
	if not player then return end
	if attacker ~= player and target ~= player then return end

	local isPlayerTarget = (target == player)
	local title
	local outcome
	local fsdImpact

	if isPlayerTarget then
		if submitted then
			title = "FSD Interdiction: Submitted to Tether"
			outcome = "Voluntary Throttle Submission"
			fsdImpact = "Controlled Safe Drop — Fast FSD Reboot (5s Cooldown)"
		else
			title = "FSD Interdiction: Forced Tether Dropout"
			outcome = "Interdiction Tether Fracture / Evasion Failure"
			fsdImpact = "Emergency Dropout — Severe Frame Stress & FSD Reboot (30s Cooldown)"
		end
	else
		if submitted then
			title = "FSD Interdiction: Target Capitulation"
			outcome = "Target Throttled Down & Submitted"
			fsdImpact = "Controlled Safe Drop — Fast FSD Reboot (5s Cooldown)"
		else
			title = "FSD Interdiction: Successful Interdiction Capture"
			outcome = "Target Vector Snapped — Forced Mutual Dropout"
			fsdImpact = "Frame Stress — Mutual FSD Reboot (30s Cooldown)"
		end
	end

	local details = {
		{ "Engagement Type", "Supercruise FSD Interdiction" },
		{ "Flight Role", isPlayerTarget and "Target Vessel (Interdicted)" or "Attacking Interdictor" },
		{ "Hostile / Opposing Vessel", isPlayerTarget and getShipDesc(attacker) or getShipDesc(target) },
		{ "Resolution Outcome", outcome },
		{ "Drive Core Telemetry", fsdImpact },
	}

	FlightLog.RecordTransaction({
		category = "INTERDICTION",
		title = title,
		amount = 0,
		details = details,
		note = string.format("FSD interdiction encounter resolved in %s. Resolution: %s.",
			(Game.system and Game.system.name) or "Deep Space", outcome)
	})
end

local onInterdictionEvaded = function(attacker, target)
	local player = Game.player
	if not player then return end
	if attacker ~= player and target ~= player then return end

	local isPlayerTarget = (target == player)
	local title = isPlayerTarget and "FSD Interdiction: Escape Vector Achieved" or "FSD Interdiction: Target Evaded"
	local outcome = isPlayerTarget and "Escape Vector Maintained — Attacker Tether Severed" or "Target Maneuvered to Escape Vector — Tether Snapped"

	local details = {
		{ "Engagement Type", "Supercruise FSD Interdiction" },
		{ "Flight Role", isPlayerTarget and "Target Vessel (Defending)" or "Attacking Interdictor" },
		{ "Hostile / Opposing Vessel", isPlayerTarget and getShipDesc(attacker) or getShipDesc(target) },
		{ "Resolution Outcome", outcome },
		{ "Drive Core Telemetry", "Supercruise Velocity Maintained — No FSD Dropout" },
	}

	FlightLog.RecordTransaction({
		category = "INTERDICTION",
		title = title,
		amount = 0,
		details = details,
		note = string.format("Supercruise interdiction evasion in %s. %s.",
			(Game.system and Game.system.name) or "Deep Space", outcome)
	})
end

local onInterdictionNullified = function(attacker, target)
	local player = Game.player
	if not player then return end
	if attacker ~= player and target ~= player then return end

	local isPlayerTarget = (target == player)
	local title = "FSD Interdiction: Tether Nullified"
	local outcome = isPlayerTarget and "Interdiction Nullifier Pulse Disrupted Attacker Tether" or "Target Deployed Interdiction Nullifier Pulse"

	local details = {
		{ "Engagement Type", "Supercruise FSD Interdiction" },
		{ "Flight Role", isPlayerTarget and "Target Vessel (Countermeasures)" or "Attacking Interdictor" },
		{ "Hostile / Opposing Vessel", isPlayerTarget and getShipDesc(attacker) or getShipDesc(target) },
		{ "Resolution Outcome", outcome },
		{ "Drive Core Telemetry", "Tether Field Collapsed — Supercruise Maintained" },
	}

	FlightLog.RecordTransaction({
		category = "INTERDICTION",
		title = title,
		amount = 0,
		details = details,
		note = string.format("Interdiction tether cancelled by tactical nullifier pulse in %s.",
			(Game.system and Game.system.name) or "Deep Space")
	})
end

Event.Register("onInterdictionDrop", onInterdictionDrop)
Event.Register("onInterdictionEvaded", onInterdictionEvaded)
Event.Register("onInterdictionNullified", onInterdictionNullified)
Event.Register("onGameStart", onGameStart)
Event.Register("onGameEnd", onGameEnd)
Serializer:Register("FlightLog", serialize, unserialize)

return FlightLog
