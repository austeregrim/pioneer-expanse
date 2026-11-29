-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Engine = require 'Engine'
local Game = require 'Game'
local Music = require 'Music'
local Event = require 'Event'
local SystemPath = require 'SystemPath'

local MusicPlayer = {}

local music = {}

local inMapView = false
local inMappingScan = false
local inStealthWarning = false

local ONE_SHOT_CUES = {
	["ship-destroyed"] = true,
	["system-discovered"] = true,
	["discovery"] = true,
	["sar-rescue"] = true,
	["out-of-fuel"] = true,
	["military-promotion"] = true,
}

-- Higher values take precedence over lower values; lower-priority events
-- cannot interrupt an actively playing higher-priority track unless forced.
local CATEGORY_PRIORITY = {
	["player-destroyed"] = 100,
	["frontline-combat"] = 90,
	["ship-firing"] = 90,
	["interdiction-offensive"] = 85,
	["interdiction-defensive"] = 85,
	["interdiction"] = 85,
	["sar-rescue"] = 80,
	["out-of-fuel"] = 78,
	["ship-destroyed"] = 75,
	["military-promotion"] = 72,
	["docked"] = 70,
	["landed"] = 70,
	["undocked"] = 65,
	["auto-dock"] = 62,
	["stealth"] = 55,
	["ship-nearby"] = 50,
	["system-discovered"] = 45,
	["discovery"] = 45,
	["mapping"] = 40,
	["map-core"] = 30,
	["map-unexplored"] = 30,
	["hyperspace"] = 25,
	["planetary-rings"] = 22,
	["near-spacestation"] = 20,
	["near-planet"] = 20,
	["supercruise"] = 15,
	["space"] = 10,
	["unexplored"] = 10,
	["menu"] = 5,
}

local hasSongs = function (category)
	return music[category] and #music[category] > 0
end

local isPlayerInInterdiction = function ()
	local player = Game.player
	if not player then return false end
	return (player.IsInterdicting and player:IsInterdicting()) or
		(player.IsBeingInterdicted and player:IsBeingInterdicted()) or false
end

local isPlayerAutoDocking = function ()
	local player = Game.player
	if not player then return false end
	return player.GetCurrentAICommand and (player:GetCurrentAICommand() == "CMD_DOCK") or false
end

local isFrontlineCombatActive = function ()
	local okCZ, FrontlineCZ = pcall(require, 'modules.FrontlineSupport.FrontlineCombatZones')
	if not (okCZ and FrontlineCZ and FrontlineCZ.GetZoneSummary) then
		return false
	end
	local summary = FrontlineCZ.GetZoneSummary()
	return summary and summary.spawned == true or false
end

function MusicPlayer.getCategoryForSong(name)
	if not name then return "" end
	local _, _, category = string.find(name, "^music/core/([%l-]+)/")
	return category
end

function MusicPlayer.playRandomSongFromCategory(category, loop, force)
	-- if there's no song in the wanted category then do nothing
	if not music[category] then return end

	local current_song = Music.GetSongName()
	local current_category = MusicPlayer.getCategoryForSong(current_song)

	if Music.IsPlaying() then
		-- no category means some other script is playing something and we
		-- don't want to override that
		if not current_category then return end

		-- don't change song if we're already playing something from this category
		if current_category == category then return end

		-- never let a lower-priority category interrupt a higher-priority track
		if not force then
			local curPrio = CATEGORY_PRIORITY[current_category] or 10
			local newPrio = CATEGORY_PRIORITY[category] or 10
			if newPrio < curPrio then return end
		end
	end

	-- choosing a song
	local song = ""

	-- if the category only has one song then the choice is simple
	if #music[category] == 1 then
		song = music[category][1]

	-- more than one so select at random
	-- XXX base on system seed so you get the starting point for the system
	else
		-- don't choose the song currently playing (or last played)
		repeat
			song = music[category][Engine.rand:Integer(1,#music[category])]
		until song ~= current_song
	end

	if Music.IsPlaying() then
		Music.FadeIn(song, 0.5, loop)
	else
		Music.Play(song, loop)
	end
end

local playSpaceFallback = function (force)
	local player = Game.player
	if (Game.InHyperspace and Game.InHyperspace()) or not Game.system then
		if hasSongs("hyperspace") then
			MusicPlayer.playRandomSongFromCategory("hyperspace", true, force)
		else
			MusicPlayer.playRandomSongFromCategory("unexplored", false, force)
		end
		return
	end

	if player and player.IsSupercruiseActive and player:IsSupercruiseActive() and hasSongs("supercruise") then
		MusicPlayer.playRandomSongFromCategory("supercruise", true, force)
		return
	end

	local sol = SystemPath.New(0, 0, 0, 0, 0)
	local unexplored_distance = 690
	if Game.system:DistanceTo(sol) > unexplored_distance then
		MusicPlayer.playRandomSongFromCategory("unexplored", false, force)
	else
		MusicPlayer.playRandomSongFromCategory("space", false, force)
	end
end

-- handle separate planet/station-specific ambient music
local playAmbient = function (force)
	local current_song = Music.GetSongName()
	local current_category = MusicPlayer.getCategoryForSong(current_song)
	if current_category == "menu" then
		Music.FadeOut(0.5)
	end
	if not force and Music.IsPlaying() then
		if ONE_SHOT_CUES[current_category] then
			return
		end
		-- Do not let ambient transitions override active non-ambient states
		if (CATEGORY_PRIORITY[current_category] or 10) > 25 then
			return
		end
	end

	local player = Game.player
	if not player then return end

	if player.IsLanded and player:IsLanded() and hasSongs("landed") then
		MusicPlayer.playRandomSongFromCategory("landed", false, force)
		return
	end

	if isPlayerAutoDocking() and hasSongs("auto-dock") then
		MusicPlayer.playRandomSongFromCategory("auto-dock", true, force)
		return
	end

	if inMappingScan and hasSongs("mapping") then
		MusicPlayer.playRandomSongFromCategory("mapping", true, force)
		return
	end

	if inStealthWarning and hasSongs("stealth") then
		MusicPlayer.playRandomSongFromCategory("stealth", true, force)
		return
	end

	-- Allow bidirectional transitions between ambient categories once non-ambient guards pass
	local allowAmbientSwitch = force or (Music.IsPlaying() and (CATEGORY_PRIORITY[current_category] or 10) <= 25)

	if player.IsInPlanetaryRing and player:IsInPlanetaryRing() and hasSongs("planetary-rings") then
		MusicPlayer.playRandomSongFromCategory("planetary-rings", false, allowAmbientSwitch)
		return
	end

	local category

	-- if we're near a planet or spacestation then choose something specific
	-- player can usually be in a planet's frame but still be so far away that
	-- they'd say they're not near it, so only use its rotating frame (which
	-- only extends to about the radius of the atmosphere). orbital stations
	-- however are tiny so use their whole frame
	local near = player.frameBody
	if near then
		if near:isa("Planet") and player.frameRotating then
			category = "near-planet"
		elseif near:isa("SpaceStation") then
			category = "near-spacestation"
		end
	end

	-- not near anything interesting so just use the normal space music
	if not category then
		playSpaceFallback(allowAmbientSwitch)
		return
	end

	-- switch to the specific music. if the music doesn't start (ie we don't
	-- have any specific music) then fall back to normal space music
	MusicPlayer.playRandomSongFromCategory(category, false, allowAmbientSwitch)
	if not Music.IsPlaying() or current_category == "map-core" or current_category == "map-unexplored" then
		playSpaceFallback(allowAmbientSwitch)
	end
end

local playInterdictionMusic = function (role, force)
	local category
	if role == "offensive" then
		if hasSongs("interdiction-offensive") then
			category = "interdiction-offensive"
		elseif hasSongs("interdiction") then
			category = "interdiction"
		else
			category = "ship-firing"
		end
	else
		if hasSongs("interdiction-defensive") then
			category = "interdiction-defensive"
		elseif hasSongs("interdiction") then
			category = "interdiction"
		else
			category = "ship-firing"
		end
	end
	MusicPlayer.playRandomSongFromCategory(category, true, force)
end

local playHighestPriorityState = function (force)
	local player = Game.player
	if not player then return end

	if player:GetDockedWith() and hasSongs("docked") then
		MusicPlayer.playRandomSongFromCategory("docked", false, force)
		return
	end

	if player.IsLanded and player:IsLanded() and hasSongs("landed") then
		MusicPlayer.playRandomSongFromCategory("landed", false, force)
		return
	end

	if isPlayerInInterdiction() then
		playInterdictionMusic(player:IsInterdicting() and "offensive" or "defensive", force)
		return
	end

	local alert = player:GetAlertState()
	if alert == "ship-firing" then
		if isFrontlineCombatActive() and hasSongs("frontline-combat") then
			MusicPlayer.playRandomSongFromCategory("frontline-combat", true, force)
		else
			MusicPlayer.playRandomSongFromCategory("ship-firing", true, force)
		end
		return
	end

	if isPlayerAutoDocking() and hasSongs("auto-dock") then
		MusicPlayer.playRandomSongFromCategory("auto-dock", true, force)
		return
	end

	if inStealthWarning and hasSongs("stealth") then
		MusicPlayer.playRandomSongFromCategory("stealth", true, force)
		return
	end

	if alert == "ship-nearby" and hasSongs("ship-nearby") then
		MusicPlayer.playRandomSongFromCategory("ship-nearby", false, force)
		return
	end

	if inMappingScan and hasSongs("mapping") then
		MusicPlayer.playRandomSongFromCategory("mapping", true, force)
		return
	end

	local view = Game.CurrentView()
	if inMapView and (view == "SectorView" or view == "SystemView") then
		if Game.system and Game.system:DistanceTo(SystemPath.New(0, 0, 0, 0, 0)) < 1000 then
			if hasSongs("map-core") then
				MusicPlayer.playRandomSongFromCategory("map-core", false, force)
				return
			end
		elseif hasSongs("map-unexplored") then
			MusicPlayer.playRandomSongFromCategory("map-unexplored", false, force)
			return
		end
	end

	playAmbient(force)
end

function MusicPlayer.rebuildSongList()
	music = {}

	-- get all the interesting songs by category
	local songs = Music.GetSongList()
	for n,key in pairs(songs) do
		local category = MusicPlayer.getCategoryForSong(key)
		if category then
			if not music[category] then music[category] = {} end
			table.insert(music[category], key)
		end
	end
end

Event.Register("onGameStart", function ()
	inMapView = false
	inMappingScan = false
	inStealthWarning = false
	MusicPlayer.rebuildSongList()
	playHighestPriorityState(true)
end)

-- if a song finishes fall back to the highest active state
-- or map music when viewing SectorView/SystemView
Event.Register("onSongFinished", function ()
	local view = Game.CurrentView()
	if view == "SectorView" or view == "SystemView" then
		inMapView = true
	end
	playHighestPriorityState(true)
end)

-- play discovery music if player enters an interesting system
-- otherwise, start some ambient music
Event.Register("onEnterSystem", function ()
	inMappingScan = false
	inStealthWarning = false
	local player_body = Game.player.frameBody
	if player_body and not Game.system.explored then
		if player_body.type == 'STAR_SM_BH' then
			MusicPlayer.playRandomSongFromCategory("discovery")
		elseif player_body.type == 'STAR_IM_BH' then
			MusicPlayer.playRandomSongFromCategory("discovery")
		elseif player_body.type == 'STAR_S_BH' then
			MusicPlayer.playRandomSongFromCategory("discovery")
		elseif player_body.type == 'STAR_O_WF' then
			MusicPlayer.playRandomSongFromCategory("discovery")
		elseif player_body.type == 'STAR_B_WF' then
			MusicPlayer.playRandomSongFromCategory("discovery")
		elseif player_body.type == 'STAR_M_WF' then
			MusicPlayer.playRandomSongFromCategory("discovery")
		else
			playHighestPriorityState(false)
		end
	else
		playHighestPriorityState(false)
	end
end)

Event.Register("onLeaveSystem", function (ship)
	if not ship or not ship:IsPlayer() then return end
	inMappingScan = false
	inStealthWarning = false
	if (Game.InHyperspace and Game.InHyperspace()) or not Game.system then
		playSpaceFallback(true)
	end
end)

-- ship or player destruction (aka game over)
Event.Register("onShipDestroyed", function (ship, attacker)
	if ship:IsPlayer() then
		MusicPlayer.playRandomSongFromCategory("player-destroyed", false, true)
	elseif attacker and attacker:isa("Ship") and attacker:IsPlayer() then
		MusicPlayer.playRandomSongFromCategory("ship-destroyed")
	end
end)

-- player docked
Event.Register("onPlayerDocked", function (ship, station)
	inMappingScan = false
	inStealthWarning = false
	MusicPlayer.playRandomSongFromCategory("docked")
end)

-- player undocked
Event.Register("onPlayerUndocked", function (ship, station)
	if hasSongs("undocked") then
		MusicPlayer.playRandomSongFromCategory("undocked", false, true)
	else
		playHighestPriorityState(true)
	end
end)

-- player landed on planet surface
Event.Register("onShipLanded", function (ship, body)
	if not ship or not ship:IsPlayer() then return end
	if hasSongs("landed") then
		MusicPlayer.playRandomSongFromCategory("landed")
	else
		playHighestPriorityState(false)
	end
end)

-- player launched from planet surface
Event.Register("onShipTakeOff", function (ship, body)
	if not ship or not ship:IsPlayer() then return end
	if hasSongs("undocked") then
		MusicPlayer.playRandomSongFromCategory("undocked", false, true)
	else
		playHighestPriorityState(true)
	end
end)

-- ship near the player
Event.Register("onShipAlertChanged", function (ship, alert)
	if not ship or not ship:IsPlayer() then return end
	if isPlayerInInterdiction() then return end
	if alert == "SHIP_FIRING" then
		if isFrontlineCombatActive() and hasSongs("frontline-combat") then
			MusicPlayer.playRandomSongFromCategory("frontline-combat", true)
		else
			MusicPlayer.playRandomSongFromCategory("ship-firing", true)
		end
	elseif alert == "SHIP_NEARBY" then
		if ship:IsDocked() or (ship.IsLanded and ship:IsLanded()) then return end
		MusicPlayer.playRandomSongFromCategory("ship-nearby")
	else
		playHighestPriorityState(true)
	end
end)

-- player auto-docking computer engaged / disengaged
Event.Register("onAutoDockChanged", function (ship, active, station)
	if not ship or not ship:IsPlayer() then return end
	if isPlayerInInterdiction() then return end
	local alert = Game.player:GetAlertState()
	if alert == 'ship-firing' then return end
	if active then
		if hasSongs("auto-dock") then
			MusicPlayer.playRandomSongFromCategory("auto-dock", true)
		end
	elseif not isPlayerAutoDocking() and not Game.player:GetDockedWith() then
		local current_category = MusicPlayer.getCategoryForSong(Music.GetSongName())
		if current_category == "auto-dock" then
			playHighestPriorityState(true)
		end
	end
end)

-- interdiction tether started
Event.Register("onInterdictionStarted", function (attacker, target)
	if attacker and attacker:IsPlayer() then
		playInterdictionMusic("offensive")
	elseif target and target:IsPlayer() then
		playInterdictionMusic("defensive")
	end
end)

-- interdiction ended without normal-space drop (evaded, aborted, nullified)
Event.Register("onInterdictionEnded", function (ship)
	if not ship or not ship:IsPlayer() then return end
	playHighestPriorityState(true)
end)

-- interdiction succeeded or target submitted and both ships dropped to normal space
Event.Register("onInterdictionDrop", function (attacker, target, submitted)
	local playerInvolved = (attacker and attacker:IsPlayer()) or (target and target:IsPlayer())
	if not playerInvolved then return end
	local current_category = MusicPlayer.getCategoryForSong(Music.GetSongName())
	if current_category == "interdiction-offensive" or
		current_category == "interdiction-defensive" or
		current_category == "interdiction" then
		if hasSongs("ship-nearby") then
			MusicPlayer.playRandomSongFromCategory("ship-nearby", false, true)
		else
			playHighestPriorityState(true)
		end
	end
end)

-- Scout orbital/surface mapping
Event.Register("onScanRangeEnter", function (ship, scanId)
	if not ship or not ship:IsPlayer() then return end
	inMappingScan = true
	if hasSongs("mapping") and not isPlayerInInterdiction() then
		MusicPlayer.playRandomSongFromCategory("mapping", true)
	end
end)

local onMappingStopped = function (ship)
	if not ship or not ship:IsPlayer() then return end
	if not inMappingScan then return end
	inMappingScan = false
	local current_category = MusicPlayer.getCategoryForSong(Music.GetSongName())
	if current_category == "mapping" then
		playHighestPriorityState(true)
	end
end

Event.Register("onScanRangeExit", onMappingStopped)
Event.Register("onScanPaused", onMappingStopped)
Event.Register("onScanComplete", onMappingStopped)

-- Stealth / police transponder warning
Event.Register("onPoliceTransponderWarning", function ()
	inStealthWarning = true
	if isPlayerInInterdiction() then return end
	if hasSongs("stealth") then
		MusicPlayer.playRandomSongFromCategory("stealth", true)
	end
end)

Event.Register("onPoliceTransponderWarningCleared", function ()
	inStealthWarning = false
	local current_category = MusicPlayer.getCategoryForSong(Music.GetSongName())
	if current_category == "stealth" then
		playHighestPriorityState(true)
	end
end)

-- Planetary ring drop & Supercruise state transitions
Event.Register("onEnterRing", function (ship, planet)
	if not ship or not ship:IsPlayer() then return end
	if hasSongs("planetary-rings") then
		MusicPlayer.playRandomSongFromCategory("planetary-rings")
	end
end)

Event.Register("onSupercruiseStateChanged", function (ship, active)
	if not ship or not ship:IsPlayer() then return end
	if not inMapView then
		playHighestPriorityState(false)
	end
end)

-- One-shot event cues
local playDiscoveryCue = function ()
	local player = Game.player
	if not player then return end
	if hasSongs("system-discovered") then
		MusicPlayer.playRandomSongFromCategory("system-discovered")
	else
		MusicPlayer.playRandomSongFromCategory("discovery")
	end
end

Event.Register("onSystemDiscovered", playDiscoveryCue)
Event.Register("onSystemExplored", playDiscoveryCue)

Event.Register("onPlayerRescued", function ()
	inMappingScan = false
	inStealthWarning = false
	if hasSongs("sar-rescue") then
		MusicPlayer.playRandomSongFromCategory("sar-rescue")
	end
end)

Event.Register("onShipOutOfFuel", function (ship)
	if not ship or not ship:IsPlayer() then return end
	if hasSongs("out-of-fuel") then
		MusicPlayer.playRandomSongFromCategory("out-of-fuel")
	end
end)

Event.Register("onMilitaryRankChanged", function ()
	if hasSongs("military-promotion") then
		MusicPlayer.playRandomSongFromCategory("military-promotion")
	end
end)

Event.Register("onEnlistmentChanged", function (factionName, isEnlisted)
	if not isEnlisted then return end
	if hasSongs("military-promotion") then
		MusicPlayer.playRandomSongFromCategory("military-promotion")
	end
end)

-- player changed frame and might be near a planet or orbital station
Event.Register("onFrameChanged", function (body)
	if not body:isa("Ship") then return end
	if not body:IsPlayer() then return end

	if not inMapView then
		playHighestPriorityState(false)
	end
end)

-- view has changed, so player might have left the map view
Event.Register("onViewChanged", function()
	if inMapView and Game.CurrentView() == "WorldView" then
		inMapView = false
		local current_category = MusicPlayer.getCategoryForSong(Music.GetSongName())
		local forceSwitch = (current_category == "map-core" or current_category == "map-unexplored")
		playHighestPriorityState(forceSwitch)
	end
end)

return MusicPlayer
