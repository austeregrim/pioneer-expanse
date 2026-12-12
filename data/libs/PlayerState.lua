-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Event           = require 'Event'
local Game            = require 'Game'
local Serializer      = require 'Serializer'
local FactionStanding = require 'FactionStanding'
local utils           = require 'utils'

--
-- Interface: Event
--
-- Event: onBookmarkChanged(id)
-- Triggered when the player's bookmarks are modified
--

--
-- Interface: PlayerState
--
-- PlayerState encodes most or all abstract state about the Player as a logical
-- entity. This should represent global state which does not change when the
-- player changes ships, etc.
--
-- For concrete data associated with a specific ship or object, prefer to store
-- the information on the player's current Ship instead.
--

---@alias BookmarkID string

---@class SystemBookmark : table
---@field path SystemPath
---@field route_to SystemPath?
---@field commodity string?
---@field note string?
---@field label string?
---@field favorite boolean?
---@field isHome boolean?
---@field kind string?
---@field offset table?
---@field rotating boolean?
---@field lat number?
---@field lon number?
---@field alt number?
---@field isSurface boolean?

local PlayerState = {}

-- Store player bookmark state:
---@type table<BookmarkID, SystemBookmark>
local bookmarks = {}
local bookmarkIdx = 0
---@type table<string, boolean>
local systemFavorites = {}

-- Store player financial status:
local finances = {
	cash = 0
}

-- container for crimes committed
---@class CrimeRecord
---@field clone fun(): CrimeRecord
local CrimeRecord = utils.proto("CrimeRecord")

local crimetype_mt = {
	__index = function(self, crime)
		local crimetype = { count = 0 }
		rawset(self, crime, crimetype)
		return crimetype
	end
}

function CrimeRecord:__clone()
	-- automagically create empty crimetype records on access
	-- This would be entirely unnecessary if crimetype records weren't tables with a single value set :(
	self.crimetype = setmetatable({}, crimetype_mt)
	self.fine = 0
end

-- Append another crime record's list of crimes. Does not append the fine.
function CrimeRecord:append(other)
	for crime, v in pairs(other.crimetype) do
		local record = self.crimetype[crime]
		record.count = record.count + v.count
	end
end

-- Automagically create empty crime records on access
local automagic_record = {
	__index = function(t, faction)
		local record = CrimeRecord:clone()
		rawset(t, faction, record)
		return record
	end
}

-- Store player legal status:
local crime_record = setmetatable({}, automagic_record)
local past_record = setmetatable({}, automagic_record)

--=============================================================================

-- Function: AddBookmark
--
-- Bookmark a specific body or system with optional data
---@param path SystemPath
---@param data table?
---@return BookmarkID id
function PlayerState.AddBookmark(path, data)
	bookmarkIdx = bookmarkIdx + 1
	local id = tostring(bookmarkIdx) .. (":{sectorX}.{sectorY}.{sectorZ}.{systemIndex}:{bodyIndex}" % path)

	local bookmark = { path = path }

	if data then
		table.merge(bookmark, data)
	end

	bookmarks[id] = bookmark
	Event.Queue("onBookmarkChanged", id, bookmark)
	return id
end

-- Function: RemoveBookmark
--
-- Remove an existing bookmark
---@param id BookmarkID
---@param force boolean?
function PlayerState.RemoveBookmark(id, force)
	local bookmark = bookmarks[id]

	if bookmark then
		if bookmark.isHome and not force then
			return false
		end
		bookmarks[id] = nil
		Event.Queue("onBookmarkChanged", id, bookmark)
		return true
	end
	return false
end

-- Function: ModifyBookmark
--
-- Change the data associated with an existing bookmark
---@param id BookmarkID
---@param bookmark table
function PlayerState.UpdateBookmark(id, bookmark)
	if bookmarks[id] then
		bookmarks[id] = bookmark
	end

	Event.Queue("onBookmarkChanged", id, bookmarks[id])
end

-- Function: GetBookmarks
--
-- Return an iterable table of bookmarks
function PlayerState.GetBookmarks()
	return bookmarks
end

-- Function: GetSystemKey
--
-- Return a stable string key for the star system of a SystemPath
---@param path SystemPath
---@return string?
function PlayerState.GetSystemKey(path)
	if not path then return nil end
	return "{sectorX}.{sectorY}.{sectorZ}.{systemIndex}" % path
end

-- Function: IsSystemFavorite
--
-- Return whether a star system is starred as favorite
---@param path SystemPath
---@return boolean
function PlayerState.IsSystemFavorite(path)
	local key = PlayerState.GetSystemKey(path)
	return key ~= nil and systemFavorites[key] == true
end

-- Function: SetSystemFavorite
--
-- Set favorite status for a star system
---@param path SystemPath
---@param isFav boolean
function PlayerState.SetSystemFavorite(path, isFav)
	local key = PlayerState.GetSystemKey(path)
	if not key then return end
	if isFav then
		systemFavorites[key] = true
	else
		systemFavorites[key] = nil
	end
	Event.Queue("onBookmarkChanged", key, nil)
end

-- Function: ToggleSystemFavorite
--
-- Toggle favorite status for a star system
---@param path SystemPath
---@return boolean
function PlayerState.ToggleSystemFavorite(path)
	local nextState = not PlayerState.IsSystemFavorite(path)
	PlayerState.SetSystemFavorite(path, nextState)
	return nextState
end

-- Function: ToggleBookmarkFavorite
--
-- Toggle favorite status on an individual bookmark
---@param id BookmarkID
---@return boolean
function PlayerState.ToggleBookmarkFavorite(id)
	local bookmark = bookmarks[id]
	if not bookmark then return false end
	bookmark.favorite = not (bookmark.favorite == true)
	Event.Queue("onBookmarkChanged", id, bookmark)
	return bookmark.favorite
end

-- Function: FindBookmarkByPath
--
-- Find the first non-position, non-route bookmark matching a SystemPath
---@param path SystemPath
---@return BookmarkID?, SystemBookmark?
function PlayerState.FindBookmarkByPath(path)
	if not path then return nil, nil end
	for id, b in pairs(bookmarks) do
		if b and b.path == path and b.kind ~= "POSITION" and not b.route_to then
			return id, b
		end
	end
	return nil, nil
end

--=============================================================================

-- Function: AddMoney
--
-- Add money to the player's account. Add a negative amount to remove money.
---@param amt number
function PlayerState.AddMoney(amt)
	finances.cash = math.max(0, finances.cash + amt)
end

-- Function: SetMoney
--
-- Set the money in the player's account.
---@param amt number
function PlayerState.SetMoney(amt)
	finances.cash = math.max(0, amt)
end

-- Function: GetMoney
--
-- Return the amount of money the player currently has.
---@return number money
function PlayerState.GetMoney()
	return finances.cash
end

--=============================================================================

--
-- Function: AddCrime
--
-- Add a crime to the player's criminal record
--
-- > PlayerState.AddCrime(crime, fine, faction)
--
-- Parameters:
--
--   crime - a string constant describing the crime
--
--   fine - an amount to add to the player's fine
--
--   faction - optional argument, defaults to the faction id of the system
--             the player is currently in
--
local CRIME_STANDING_PENALTY = {
	MURDER                = -18,
	HIGH_TREASON          = -45,
	PIRACY                = -10,
	TRADING_ILLEGAL_GOODS = -6,
	CONTRACT_FRAUD        = -5,
	DUMPING               = -4,
	ILLEGAL_JUMP          = -2,
	WEAPONS_DISCHARGE     = -2,
	ECM_DISCHARGE         = -2,
}

function PlayerState.AddCrime (crime, fine, faction)
	local targetFaction = faction or (Game.system and Game.system.faction)
	if not targetFaction or not targetFaction.id then return end
	local forFaction = targetFaction.id
	local record = crime_record[forFaction]

	record.crimetype[crime].count = record.crimetype[crime].count + 1
	record.fine = record.fine + fine

	local penalty = CRIME_STANDING_PENALTY[crime] or -3
	FactionStanding.Adjust(targetFaction, penalty, crime)
end

--
-- Method: ClearCrimeFine
--
-- Clear the current record of outstanding fines and crimes for player
--
-- > PlayerState.ClearCrimeFine()
-- > PlayerState.ClearCrimeFine(faction)
-- > PlayerState.ClearCrimeFine(faction, forget)
--
-- Parameters:
--
--   faction - optional argument, defaults to the faction id of the system
--             the player is currently in
--
--   forget - optional Boolean argument, defaults to false, resulting in the
--            cleared fines to still be moved to the player's crime record
--            over past offences
--
function PlayerState.ClearCrimeFine (faction, forget)
	local forFaction = (faction and faction.id) or (Game.system and Game.system.faction and Game.system.faction.id)
	if not forFaction then return end

	if not forget then
		past_record[forFaction]:append(crime_record[forFaction])
	end

	crime_record[forFaction] = nil
end

--
-- Method: ClearCrimeRecordHistory
--
-- Clear the player's crime record history, excluding current unpayed offences
--
-- > PlayerState.ClearCrimeRecordHistory()
-- > PlayerState.ClearCrimeRecordHistory(faction)
--
-- Parameters:
--
--   faction - optional argument, defaults to the faction if of the system
--             the player is currently in
--
function PlayerState.ClearCrimeRecordHistory (faction)
	local forFaction = (faction and faction.id) or (Game.system and Game.system.faction and Game.system.faction.id)
	if not forFaction then return end
	-- use rawset so we don't create a garbage CrimeRecord
	rawset(past_record, forFaction, nil)
end

--
-- Function: GetCrimeRecord
--
-- Get players past criminal record of and total payed fine for faction
--
-- > criminalRecord, fine = PlayerState.GetCrimeRecord()
-- > criminalRecord, fine = PlayerState.GetCrimeRecord(faction)
--
-- Parameters:
--
--   faction - optional argument, defaults to the faction id of the system
--             the player is in
--
--
-- Return:
--
--   criminalRecord - a table with key being "crime constant" and "count"
--                    for each crime committed
--
--   fine - the total fine of the player in faction
--
function PlayerState.GetCrimeRecord (faction)
	local forFaction = (faction and faction.id) or (Game.system and Game.system.faction and Game.system.faction.id)
	if not forFaction then return {}, 0 end
	local record = rawget(past_record, forFaction)

	if not record then
		return {}, 0
	elseif Game.player.flightState == "HYPERSPACE" then
		return {}, 0
	else
		return record.crimetype, record.fine
	end
end

-- Function: GetCrimeOutstanding
--
-- Get the player's current outstanding criminal record and total unpaid fine for faction
--
-- > criminalRecord, fine = PlayerState.GetCrimeOutstanding()
-- > criminalRecord, fine = PlayerState.GetCrimeOutstanding(faction)
--
-- Parameters:
--
--   faction - optional argument, defaults to the faction id of the system
--             the player is currently in
--
--
-- Return:
--
--   criminalRecord - a table with key being "crime constant" and "count"
--                    for each crime committed
--
--   fine - the total fine of the player in faction
--
function PlayerState.GetCrimeOutstanding (faction)
	local forFaction = (faction and faction.id) or (Game.system and Game.system.faction and Game.system.faction.id)
	if not forFaction then return {}, 0 end
	local record = rawget(crime_record, forFaction)

	if not record then
		return {}, 0
	elseif Game.player.flightState == "HYPERSPACE" then
		return {}, 0
	else
		return record.crimetype, record.fine
	end
end

--
-- Function: GetTotalFinesOutstanding
--
-- Get the player's total outstanding fines across all galactic factions
---@return number
function PlayerState.GetTotalFinesOutstanding()
	local total = 0
	for _, rec in pairs(crime_record) do
		if rec and rec.fine and rec.fine > 0 then
			total = total + rec.fine
		end
	end
	return total
end

--
-- Function: GetLegalStatus
--
-- > local legal_status = PlayerState.GetLegalStatus(faction)
--
-- Parameters:
--
--   faction - optional argument, defaults to the faction player is in.
--
--   legal_status - one of strings "CLEAN", "OFFENDER", "CRIMINAL", "OUTLAW",
--	                or "FUGITIVE", mapping to translated strings in lang/ui-core
--
function PlayerState.GetLegalStatus (faction)
	local _, fine = PlayerState.GetCrimeOutstanding()

	if fine < 1 then
		return('CLEAN')
	elseif fine < 5500 then
		return('OFFENDER')
	elseif fine < 20000 then
		return('CRIMINAL')
	elseif fine < 100000 then
		return('OUTLAW')
	else
		return('FUGITIVE')
	end
end

--=============================================================================

local function onGameStart()
	local player = Game.player

	-- v91 compatibility
	if player and player:hasprop("cash") and player["cash"] ~= 0 then
		finances.cash = player["cash"]
	end
end

local function onGameEnd()
	bookmarkIdx = 0
	bookmarks = {}
	systemFavorites = {}
	finances.cash = 0

	crime_record = setmetatable({}, automagic_record)
	past_record = setmetatable({}, automagic_record)
end

---@return table
local function serialize()
	local data = {
		bookmarkIdx = bookmarkIdx,
		bookmarks = bookmarks,
		systemFavorites = systemFavorites,
		finances = finances,
		crime_record = crime_record,
		past_record = past_record,
	}

	return data
end

---@param data table
local function unserialize(data)
	bookmarkIdx = data.bookmarkIdx
	bookmarks = data.bookmarks or {}
	systemFavorites = data.systemFavorites or {}
	finances = data.finances

	crime_record = setmetatable(data.crime_record, automagic_record)
	past_record = setmetatable(data.past_record, automagic_record)

	local fix_record = function(records)
		for faction, record in pairs(records) do
			setmetatable(record.crimetype, crimetype_mt)
		end
	end

	fix_record(crime_record)
	fix_record(past_record)

end

Event.Register("onGameStart", onGameStart)
Event.Register("onGameEnd", onGameEnd)

Serializer:Register("PlayerStateDB", serialize, unserialize)
Serializer:RegisterClass("CrimeRecord", CrimeRecord)

return PlayerState
