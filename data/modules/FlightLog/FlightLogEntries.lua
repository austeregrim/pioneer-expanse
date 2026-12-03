-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

-- Entries for the FlightLog

local Game = require 'Game'
local Format = require 'Format'

local utils = require 'utils'
local Serializer = require 'Serializer'

local Character = require 'Character'

-- required for formatting / localisation
local ui = require 'pigui'
local Lang = require 'Lang'
local l = Lang.GetResource("ui-core")
-- end of formating / localisation stuff

FlightLogEntry = {}

-- how many default (so not custom) elements do we have
---@type integer
FlightLogEntry.TotalDefaultElements = 0

---@class FlightLogEntry.Base
---A generic log entry:
---@field protected sort_date number 			Seconds since the epoch in game time, used to sort when loading old style
---@field protected entry string 				User entered text associated with the entry
---@field protected always_custom boolean?	 	Is this always treated as a custom entry (so not auto deleted)
FlightLogEntry.Base = utils.class("FlightLogEntry")

---@return string Description of this type
function FlightLogEntry.Base:GetType() end

---@return boolean true if this is considered to have an entry
function FlightLogEntry.Base:CanHaveEntry()
	return true
end

---@return boolean true if this has an entry
function FlightLogEntry.Base:HasEntry()
	return self.entry and #self.entry > 0
end

---@return string The user provided entry or an empty string if there isn't one.
function FlightLogEntry.Base:GetEntry()
	if not self.entry then return "" end
	return self.entry
end

---@return boolean true if this can be removed from the flightlog method
function FlightLogEntry.Base:CanBeRemoved()
	return false
end


---@return boolean True if this log entry should be considered custom and so not auto deleted
function FlightLogEntry.Base:IsCustom()
	return self.always_custom or self.entry and self.entry ~= ""
end

---@return string The name for this log entry type
function FlightLogEntry.Base:GetLocalizedName()
	return "Error"
end

---@param earliest_first boolean set to true if your sort order is to show the earlist first dates
---@return table<string, string>[] An array of key value pairs, the key being localized and the value being formatted appropriately.
function FlightLogEntry.Base:GetDataPairs( earliest_first )
	return { { "ERROR", "This should never be seen" } }
end

---@param entry string A user provided description of the event.
---If non nil/empty this will cause the entry to be considered custom and not automatically deleted
---@return nil
function FlightLogEntry.Base:UpdateEntry( entry )

	if self:IsCustom() then
		FlightLogEntry.TotalDefaultElements = FlightLogEntry.TotalDefaultElements-1
	end

	if entry and #entry == 0 then entry = nil end
	self.entry = entry

	if self:IsCustom() then
		FlightLogEntry.TotalDefaultElements = FlightLogEntry.TotalDefaultElements+1
	end

end

---@param sort_date number The date to sort by (from epoch)
---@param entry string|nil The user entered custom test for this entry
---@param always_custom boolean Is this always treated as a custom entry
function FlightLogEntry.Base:Constructor( sort_date, entry, always_custom )
	-- a date that can be used to sort entries on TODO: remove this
	self.sort_date = sort_date
	-- the entry text associated with this log entry
	if entry and #entry == 0 then entry = nil end
	self.entry = entry
	self.always_custom = always_custom
	if self:IsCustom() then
		FlightLogEntry.TotalDefaultElements = FlightLogEntry.TotalDefaultElements+1
	end
end


--- convenience helper function
--- Sometimes date is empty, e.g. departure date prior to departure
--- TODO: maybe not return this at all then!
---
---@param date number The date since the epoch
---
---@return string  The date formatted
function FlightLogEntry.Base.formatDate(date)
	return date and Format.Date(date) or nil
end

--- Based on flight state, compose a reasonable string for location
--- TODO: consider a class to represent, construct, store and format this
---@param location string[] Array of string info, the first one is the
---@return string The formatted composite location.
function FlightLogEntry.Base.composeLocationString(location)
	return string.interp(l["FLIGHTLOG_"..location[1]],
		{ primary_info = location[2],
			secondary_info = location[3] or "",
			tertiary_info = location[4] or "",})
end

---@class CurrentStatusLogEngtry : FlightLogEntry.Base
--- Does not have any members, it grabs the current status live whenever requested
FlightLogEntry.CurrentStatus = utils.class("FlightLogEntry.CurrentStatus", FlightLogEntry.Base )

---@return boolean true if this is considered to have an entry
function FlightLogEntry.CurrentStatus:CanHaveEntry()
	return false
end

function FlightLogEntry.CurrentStatus:Constructor()
	FlightLogEntry.Base.Constructor( self, Game.time, nil, true )
end

---@return string The name for this log entry type
function FlightLogEntry.CurrentStatus:GetLocalizedName()
	return l.PERSONAL_INFORMATION;
end

---@param earliest_first boolean set to true if your sort order is to show the earlist first dates
---@return table<string, string>[] An array of key value pairs, the key being localized and the value being formatted appropriately.
function FlightLogEntry.CurrentStatus:GetDataPairs( earliest_first )
    local player = Character.persistent.player

	return {
		{ l.NAME_PERSON, player.name },
		-- TODO: localize
		{ "Title", player.title },
		{ l.RATING, l[player:GetCombatRating()] },
		{ l.KILLS,  string.format('%d',player.killcount) }
	}
end

---@class FlightLogEntry.System : FlightLogEntry.Base
---@field systemp SystemPath 	The system in question
---@field arrtime number|nil	The time of arrival in the system, nil if this is an exit log
---@field depime number|nil	The time of leaving the system, nil if this is an entry log
FlightLogEntry.System = utils.class("FlightLogEntry.System", FlightLogEntry.Base)

---@return string Description of this type
function FlightLogEntry.System:GetType()
	return "System"
end


---@param systemp SystemPath 	The system in question
---@param arrtime number|nil	The time of arrival in the system, nil if this is an exit log
---@param depime number|nil	The time of leaving the system, nil if this is an entry log
---@param entry string The user entered custom test for this entry
function FlightLogEntry.System:Constructor( systemp, arrtime, deptime, entry )

	local sort_date
	if nil == arrtime then
		sort_date = deptime
	else
		sort_date = arrtime
	end

	FlightLogEntry.Base.Constructor( self, sort_date, entry )

	self.systemp = systemp
	self.arrtime = arrtime
	self.deptime = deptime

end

function FlightLogEntry.System:Serialize()
	return { systemp = self.systemp, arrtime = self.arrtime, deptime = self.deptime, entry = self.entry }
end

function FlightLogEntry.System.Unserialize( data )
	return FlightLogEntry.System.New(data.systemp, data.arrtime, data.deptime, data.entry )
end

Serializer:RegisterClass("FlightLogEntry.System", FlightLogEntry.System)

---@return string The name for this log entry type
function FlightLogEntry.System:GetLocalizedName()
	return l.LOG_SYSTEM;
end

local function asFaction(path)
	if path:IsSectorPath() then return l.UNKNOWN_FACTION end
	return path:GetStarSystem().faction.name
end

local function asStation(path)
	if not path:IsBodyPath() then return l.NO_AVAILABLE_DATA end
	local system = path:GetStarSystem()
	local systembody = system:GetBodyByPath(path)
	local station_type = "FLIGHTLOG_" .. systembody.type
	return string.interp(l[station_type], {
		primary_info = systembody.name,
		secondary_info = systembody.parent.name
	})
end

---@param earliest_first boolean set to true if your sort order is to show the earlist first dates
---@return table<string, string>[] An array of key value pairs, the key being localized and the value being formatted appropriately.
function FlightLogEntry.System:GetDataPairs( earliest_first )
	local o = {} ---@type table<string, string>[]

	if ( earliest_first ) then
		if self.arrtime then
			table.insert(o, { l.ARRIVAL_DATE, self.formatDate(self.arrtime) })
		end
		if self.deptime then
			table.insert(o, { l.DEPARTURE_DATE, self.formatDate(self.deptime) })
		end
	else
		if self.deptime then
			table.insert(o, { l.DEPARTURE_DATE, self.formatDate(self.deptime) })
		end
		if self.arrtime then
			table.insert(o, { l.ARRIVAL_DATE, self.formatDate(self.arrtime) })
		end
	end
	table.insert(o, { l.IN_SYSTEM, ui.Format.SystemPath(self.systemp) })
	table.insert(o, { l.ALLEGIANCE, asFaction(self.systemp) })

	return o
end

---@class FlightLogEntry.Custom : FlightLogEntry.Base
---@field systemp 	SystemPath	The system the player is in when the log was written
---@field time		number		The game time the log was made, relative to the epoch
---@field money		integer		The amount of money the player has
---@field location	string[]	A number of string elements that can be compsed to create a localized description of the location.  See composeLocationString
FlightLogEntry.Custom = utils.class("FlightLogEntry.Custom", FlightLogEntry.Base)

---@return string Description of this type
function FlightLogEntry.Custom:GetType()
	return "Custom"
end

---@param systemp SystemPath 	The system in question
---@param time		number		The game time the log was made, relative to the epoch
---@param money		integer		The amount of money the player has
---@param location	string[]	A number of string elements that can be compsed to create a localized description of the location.  See composeLocationString
---@param entry string The user entered custom test for this entry
function FlightLogEntry.Custom:Constructor( systemp, time, money, location, entry )
	FlightLogEntry.Base.Constructor( self, time, entry, true )

	self.systemp = systemp
	self.time = time
	self.money = money
	self.location = location
end

function FlightLogEntry.Custom:Serialize()
	return { systemp = self.systemp, time = self.time, money = self.money, location = self.location, entry = self.entry }
end

function FlightLogEntry.Custom.Unserialize( data )
	return FlightLogEntry.Custom.New( data.systemp, data.time, data.money, data.location, data.entry )
end

Serializer:RegisterClass("FlightLogEntry.Custom", FlightLogEntry.Custom)

---@return string The name for this log entry type
function FlightLogEntry.Custom:GetLocalizedName()
	return l.LOG_CUSTOM;
end

---@param earliest_first boolean set to true if your sort order is to show the earlist first dates
---@return table<string, string>[] An array of key value pairs, the key being localized and the value being formatted appropriately.
function FlightLogEntry.Custom:GetDataPairs( earliest_first )
	return {
		{ l.DATE, self.formatDate(self.time) },
		{ l.LOCATION, self.composeLocationString(self.location) },
		{ l.IN_SYSTEM, ui.Format.SystemPath(self.systemp) },
		{ l.ALLEGIANCE, asFaction(self.systemp) },
		{ l.CASH, Format.Money(self.money) }
	}
end

---@return boolean true if this has a Delete() method
function FlightLogEntry.Custom:CanBeRemoved()
	return true
end

---@class FlightLogEntry.Station : FlightLogEntry.Base
---@field systemp 	SystemPath	The system the player is in when the log was written
---@field time		deptime		The game time the log was made, on departure from teh system, relative to the epoch
---@field money		integer		The amount of money the player has
FlightLogEntry.Station = utils.class("FlightLogEntry.Station", FlightLogEntry.Base)

---@return string Description of this type
function FlightLogEntry.Station:GetType()
	return "Station"
end

---@param systemp 	SystemPath	The system the player is in when the log was written
---@param time		deptime		The game time the log was made, on departure from teh system, relative to the epoch
---@param money		integer		The amount of money the player has
---@param entry string The user entered custom test for this entry
function FlightLogEntry.Station:Constructor( systemp, deptime, money, entry )
	FlightLogEntry.Base.Constructor( self, deptime, entry )

	self.systemp = systemp
	self.deptime = deptime
	self.money = money
end

function FlightLogEntry.Station:Serialize()
	return { systemp = self.systemp, deptime = self.deptime, money = self.money, entry = self.entry }
end

function FlightLogEntry.Station.Unserialize( data )
	return FlightLogEntry.Station.New( data.systemp, data.deptime, data.money, data.entry )
end

Serializer:RegisterClass("FlightLogEntry.Station", FlightLogEntry.Station)


---@return string The name for this log entry type
function FlightLogEntry.Station:GetLocalizedName()
	return l.LOG_STATION;
end

---@param earliest_first boolean set to true if your sort order is to show the earlist first dates
---@return table<string, string>[] An array of key value pairs, the key being localized and the value being formatted appropriately.
function FlightLogEntry.Station:GetDataPairs( earliest_first )

	return {
		{ l.DATE, self.formatDate(self.deptime) },
		{ l.STATION, asStation(self.systemp) },
		{ l.IN_SYSTEM, ui.Format.SystemPath(self.systemp) },
		{ l.ALLEGIANCE, asFaction(self.systemp) },
		{ l.CASH, Format.Money(self.money) },
	}
end

---@class FlightLogEntry.Transaction : FlightLogEntry.Base
---@field time number The game time the transaction occurred
---@field systemp SystemPath|nil The star system where transaction occurred
---@field stationName string Starport or facility where transaction occurred
---@field category string Category (TAX, FINE, TRADE, STOCK, LOTTERY, etc.)
---@field title string Short headline for the transaction
---@field amount number Signed credits amount
---@field balance number Player account balance after transaction
---@field details table<string, string>[] Array of key-value pairs with contextual metadata
FlightLogEntry.Transaction = utils.class("FlightLogEntry.Transaction", FlightLogEntry.Base)

function FlightLogEntry.Transaction:GetType()
	return "Transaction"
end

function FlightLogEntry.Transaction:Constructor(time, systemp, stationName, category, title, amount, balance, details, entry)
	FlightLogEntry.Base.Constructor(self, time, entry, true)
	self.time = time
	self.systemp = systemp
	self.stationName = stationName or ""
	self.category = category or "TRANSACTION"
	self.title = title or "Financial Transaction"
	self.amount = amount or 0
	self.balance = balance or 0
	self.details = details or {}
end

function FlightLogEntry.Transaction:Serialize()
	return {
		time = self.time,
		systemp = self.systemp,
		stationName = self.stationName,
		category = self.category,
		title = self.title,
		amount = self.amount,
		balance = self.balance,
		details = self.details,
		entry = self.entry,
	}
end

function FlightLogEntry.Transaction.Unserialize(data)
	return FlightLogEntry.Transaction.New(
		data.time,
		data.systemp,
		data.stationName,
		data.category,
		data.title,
		data.amount,
		data.balance,
		data.details,
		data.entry
	)
end

Serializer:RegisterClass("FlightLogEntry.Transaction", FlightLogEntry.Transaction)

function FlightLogEntry.Transaction:GetLocalizedName()
	return "Financial Transaction"
end

function FlightLogEntry.Transaction:CanBeRemoved()
	return true
end

function FlightLogEntry.Transaction:GetDataPairs(earliest_first)
	local o = {}
	table.insert(o, { l.DATE or "Date", self.formatDate(self.time) })
	if self.stationName and self.stationName ~= "" then
		table.insert(o, { l.STATION or "Starport", self.stationName })
	end
	if self.systemp then
		table.insert(o, { l.IN_SYSTEM or "System", ui.Format.SystemPath(self.systemp) })
		table.insert(o, { l.ALLEGIANCE or "Allegiance", asFaction(self.systemp) })
	end
	table.insert(o, { "Transaction Type", self.category or "General" })
	local amtStr = (self.amount >= 0 and "+" or "") .. Format.Money(self.amount)
	table.insert(o, { "Transaction Amount", amtStr })
	if self.balance then
		table.insert(o, { "Account Balance", Format.Money(self.balance) })
	end
	if self.details and #self.details > 0 then
		for _, d in ipairs(self.details) do
			if d[1] and d[2] then
				table.insert(o, { d[1], tostring(d[2]) })
			end
		end
	end
	return o
end

local function isSentinelPath(p)
	if type(p) ~= "userdata" then return false end
	local ok, sx, sy, sz = pcall(function()
		return p.sectorX, p.sectorY, p.sectorZ
	end)
	if not ok or not sx then return false end
	return math.abs(sx) >= 90000 or math.abs(sy or 0) >= 90000 or math.abs(sz or 0) >= 90000
end

local function resolveMissionSystemPath(destination, originSystem)
	if type(destination) == "userdata" and not isSentinelPath(destination) then
		return destination
	end
	if type(originSystem) == "userdata" and not isSentinelPath(originSystem) then
		return originSystem
	end
	return nil
end

local function formatMissionDestination(dest, fallbackLabel)
	if type(dest) == "string" and dest ~= "" then
		return dest
	end
	if type(dest) == "userdata" and not isSentinelPath(dest) then
		local ok, text = pcall(function()
			local sys = dest:GetStarSystem()
			local sysName = sys and sys.name or ui.Format.SystemPath(dest)
			if dest.bodyIndex and dest:IsBodyPath() then
				local sbody = dest:GetSystemBody()
				if sbody and sbody.name then
					return string.format("%s, %s", sbody.name, sysName)
				end
			end
			return sysName
		end)
		if ok and text and text ~= "" then
			return text
		end
	end
	return fallbackLabel or ""
end

---@class FlightLogEntry.Mission : FlightLogEntry.Base
---@field missionId string
---@field missionType string
---@field status string
---@field clientName string
---@field originSystem SystemPath|nil
---@field originStation string
---@field destination SystemPath|string|nil
---@field destinationLabel string
---@field systemp SystemPath|nil
---@field time number
---@field due number|nil
---@field reward number|nil
---@field updatedTime number
---@field resolvedTime number|nil
---@field statusHistory table[]
FlightLogEntry.Mission = utils.class("FlightLogEntry.Mission", FlightLogEntry.Base)

function FlightLogEntry.Mission:GetType()
	return "Mission"
end

function FlightLogEntry.Mission:GetLocalizedName()
	return l.MISSIONS or "Mission"
end

function FlightLogEntry.Mission:CanBeRemoved()
	return true
end

function FlightLogEntry.Mission:Constructor(missionId, missionType, status, clientName, originSystem, originStation, destination, destinationLabel, acceptedTime, due, reward, updatedTime, resolvedTime, statusHistory, entry)
	local t = acceptedTime or Game.time or 0
	FlightLogEntry.Base.Constructor(self, t, entry, true)

	self.missionId = missionId or ""
	self.missionType = missionType or "Mission"
	self.status = status or "ACTIVE"
	self.clientName = clientName or ""
	self.originSystem = (type(originSystem) == "userdata" and not isSentinelPath(originSystem)) and originSystem or nil
	self.originStation = originStation or ""
	self.destination = (not isSentinelPath(destination)) and destination or nil
	self.destinationLabel = destinationLabel or formatMissionDestination(self.destination, "")
	self.systemp = resolveMissionSystemPath(self.destination, self.originSystem)
	self.time = t
	self.due = (type(due) == "number" and due > 0 and due < t + 100 * 365 * 86400) and due or nil
	self.reward = type(reward) == "number" and reward or nil
	self.updatedTime = updatedTime or t
	self.resolvedTime = resolvedTime
	if type(statusHistory) == "table" and #statusHistory > 0 then
		self.statusHistory = statusHistory
	else
		self.statusHistory = {
			{ status = self.status, time = t, note = "Mission accepted" }
		}
	end
end

function FlightLogEntry.Mission:GetStatusLabel()
	local st = self.status or "ACTIVE"
	if st == "ACTIVE" then
		return l.ACTIVE or "Active"
	elseif st == "PENDING_RETURN" then
		return l.PENDING_RETURN or "Pending Return"
	elseif st == "COMPLETED" then
		return l.COMPLETED or "Completed"
	elseif st == "FAILED" then
		return l.FAILED or "Failed"
	elseif st == "CANCELLED" then
		return l.CANCELLED or "Cancelled"
	elseif st == "ABANDONED" then
		return l.ABANDONED or "Abandoned"
	end
	return tostring(st)
end

function FlightLogEntry.Mission:GetHeadline()
	local destStr = formatMissionDestination(self.destination, self.destinationLabel)
	if destStr ~= "" then
		return string.format("%s — %s", self.missionType, destStr)
	end
	return self.missionType
end

function FlightLogEntry.Mission:SetStatus(newStatus, note, extra)
	local now = Game.time or self.updatedTime or 0
	newStatus = newStatus or self.status

	if type(extra) == "table" then
		if extra.destination ~= nil and not isSentinelPath(extra.destination) then
			self.destination = extra.destination
			local formatted = formatMissionDestination(extra.destination, "")
			if formatted ~= "" then
				self.destinationLabel = formatted
			end
			self.systemp = resolveMissionSystemPath(self.destination, self.originSystem)
		end
		if type(extra.due) == "number" and extra.due > 0 and extra.due < now + 100 * 365 * 86400 then
			self.due = extra.due
		end
		if type(extra.reward) == "number" then
			self.reward = extra.reward
		end
	end

	local last = self.statusHistory and self.statusHistory[#self.statusHistory]
	local hasNewNote = note and note ~= "" and (not last or last.note ~= note or last.status ~= newStatus)
	local statusChanged = (newStatus ~= self.status)

	if statusChanged or hasNewNote then
		self.status = newStatus
		self.updatedTime = now
		if newStatus == "COMPLETED" or newStatus == "FAILED" or newStatus == "CANCELLED" or newStatus == "ABANDONED" then
			self.resolvedTime = self.resolvedTime or now
		end
		if not self.statusHistory then
			self.statusHistory = {}
		end
		if not last or last.status ~= newStatus or last.note ~= note then
			table.insert(self.statusHistory, {
				status = newStatus,
				time = now,
				note = note,
			})
		end
	end
end

function FlightLogEntry.Mission:GetDataPairs(earliest_first)
	local o = {}
	table.insert(o, { l.STATUS or "Status", self:GetStatusLabel() })
	table.insert(o, { l.TYPE or "Mission Type", self.missionType })
	if self.clientName and self.clientName ~= "" then
		table.insert(o, { l.CLIENT or "Client", self.clientName })
	end
	local originSysName = ""
	if self.originSystem then
		local ok, s = pcall(function() return ui.Format.SystemPath(self.originSystem) end)
		if ok and s then originSysName = s end
	end
	if self.originStation and self.originStation ~= "" then
		local originStr = (originSysName ~= "") and (self.originStation .. ", " .. originSysName) or self.originStation
		table.insert(o, { "Origin", originStr })
	elseif originSysName ~= "" then
		table.insert(o, { "Origin", originSysName })
	end

	local destStr = formatMissionDestination(self.destination, self.destinationLabel)
	if destStr ~= "" then
		table.insert(o, { "Destination", destStr })
	end
	table.insert(o, { "Accepted", self.formatDate(self.time) })
	if type(self.due) == "number" and self.due > 0 then
		table.insert(o, { l.DEADLINE or "Deadline", self.formatDate(self.due) })
	end
	if self.resolvedTime then
		table.insert(o, { "Resolved", self.formatDate(self.resolvedTime) })
	end
	if type(self.reward) == "number" and self.reward > 0 then
		table.insert(o, { l.REWARD or "Reward", Format.Money(self.reward) })
	end
	if self.statusHistory and #self.statusHistory > 0 then
		for idx, h in ipairs(self.statusHistory) do
			local statusLabel = h.status
			if statusLabel == "ACTIVE" then statusLabel = l.ACTIVE or "Active"
			elseif statusLabel == "PENDING_RETURN" then statusLabel = l.PENDING_RETURN or "Pending Return"
			elseif statusLabel == "COMPLETED" then statusLabel = l.COMPLETED or "Completed"
			elseif statusLabel == "FAILED" then statusLabel = l.FAILED or "Failed"
			elseif statusLabel == "CANCELLED" then statusLabel = l.CANCELLED or "Cancelled"
			elseif statusLabel == "ABANDONED" then statusLabel = l.ABANDONED or "Abandoned"
			end
			local dateStr = self.formatDate(h.time) or "---"
			local line = string.format("%s — %s", dateStr, statusLabel)
			if h.note and h.note ~= "" then
				line = line .. " (" .. h.note .. ")"
			end
			table.insert(o, { idx == 1 and "Status History" or " ", line })
		end
	end
	return o
end

function FlightLogEntry.Mission:Serialize()
	return {
		missionId = self.missionId,
		missionType = self.missionType,
		status = self.status,
		clientName = self.clientName,
		originSystem = self.originSystem,
		originStation = self.originStation,
		destination = self.destination,
		destinationLabel = self.destinationLabel,
		time = self.time,
		due = self.due,
		reward = self.reward,
		updatedTime = self.updatedTime,
		resolvedTime = self.resolvedTime,
		statusHistory = self.statusHistory,
		entry = self.entry,
	}
end

function FlightLogEntry.Mission.Unserialize(data)
	return FlightLogEntry.Mission.New(
		data.missionId,
		data.missionType,
		data.status,
		data.clientName,
		data.originSystem,
		data.originStation,
		data.destination,
		data.destinationLabel,
		data.time,
		data.due,
		data.reward,
		data.updatedTime,
		data.resolvedTime,
		data.statusHistory,
		data.entry
	)
end

Serializer:RegisterClass("FlightLogEntry.Mission", FlightLogEntry.Mission)

return FlightLogEntry
