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

function MusicPlayer.playRandomSongFromCategory(category, loop)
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

local playSpaceFallback = function ()
	local player = Game.player
	if (Game.InHyperspace and Game.InHyperspace()) or not Game.system then
		if hasSongs("hyperspace") then
			MusicPlayer.playRandomSongFromCategory("hyperspace", true)
		else
			MusicPlayer.playRandomSongFromCategory("unexplored")
		end
		return
	end

	if player and player.IsSupercruiseActive and player:IsSupercruiseActive() and hasSongs("supercruise") then
		MusicPlayer.playRandomSongFromCategory("supercruise", true)
		return
	end

	local sol = SystemPath.New(0, 0, 0, 0, 0)
	local unexplored_distance = 690
	if Game.system:DistanceTo(sol) > unexplored_distance then
		MusicPlayer.playRandomSongFromCategory("unexplored")
	else
		MusicPlayer.playRandomSongFromCategory("space")
	end
end

-- handle separate planet/station-specific ambient music
local playAmbient = function ()
	local current_song = Music.GetSongName()
	local current_category = MusicPlayer.getCategoryForSong(current_song)
	if current_category == "menu" then
		Music.FadeOut(0.5)
	end
	if Music.IsPlaying() and ONE_SHOT_CUES[current_category] then
		return
	end

	local player = Game.player
	if not player then return end

	if player.IsLanded and player:IsLanded() and hasSongs("landed") then
		MusicPlayer.playRandomSongFromCategory("landed")
		return
	end

	if isPlayerAutoDocking() and hasSongs("auto-dock") then
		MusicPlayer.playRandomSongFromCategory("auto-dock", true)
		return
	end

	if inMappingScan and hasSongs("mapping") then
		MusicPlayer.playRandomSongFromCategory("mapping", true)
		return
	end

	if inStealthWarning and hasSongs("stealth") then
		MusicPlayer.playRandomSongFromCategory("stealth", true)
		return
	end

	if player.IsInPlanetaryRing and player:IsInPlanetaryRing() and hasSongs("planetary-rings") then
		MusicPlayer.playRandomSongFromCategory("planetary-rings")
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
		playSpaceFallback()
		return
	end

	-- switch to the specific music. if the music doesn't start (ie we don't
	-- have any specific music) then fall back to normal space music
	MusicPlayer.playRandomSongFromCategory(category)
	if not Music.IsPlaying() or current_category == "map-core" or current_category == "map-unexplored" then
		playSpaceFallback()
	end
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

local playInterdictionMusic = function (role)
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
	MusicPlayer.playRandomSongFromCategory(category, true)
end

Event.Register("onGameStart", function ()
	inMapView = false
	inMappingScan = false
	inStealthWarning = false
	MusicPlayer.rebuildSongList()
	if Game.player:GetDockedWith() and music["docked"] then
		MusicPlayer.playRandomSongFromCategory("docked")
	elseif Game.player:IsLanded() and hasSongs("landed") then
		MusicPlayer.playRandomSongFromCategory("landed")
	elseif isPlayerInInterdiction() then
		playInterdictionMusic(Game.player:IsInterdicting() and "offensive" or "defensive")
	else
		playAmbient()
	end
end)

-- if a song finishes fall back to ambient music
-- unless the player is in a map view, in which case
-- we start map music instead
Event.Register("onSongFinished", function ()
	if Game.player:GetDockedWith() then
		if music["docked"] then
			MusicPlayer.playRandomSongFromCategory("docked")
		else
			playAmbient()
		end
	elseif Game.player:IsLanded() and hasSongs("landed") then
		MusicPlayer.playRandomSongFromCategory("landed")
	elseif isPlayerInInterdiction() then
		playInterdictionMusic(Game.player:IsInterdicting() and "offensive" or "defensive")
	elseif Game.CurrentView() == "SectorView" or Game.CurrentView() == "SystemView" then
		if Game.system and Game.system:DistanceTo(SystemPath.New(0, 0, 0, 0, 0)) < 1000 then -- farther than where ambient music switches
			if music["map-core"] then
				MusicPlayer.playRandomSongFromCategory("map-core")
			else -- fall back to ambient if category is empty
				playAmbient()
			end
		else
			if music["map-unexplored"] then
				MusicPlayer.playRandomSongFromCategory("map-unexplored")
			else -- fall back to ambient if category is empty
				playAmbient()
			end
		end
		inMapView = true
	else
		playAmbient()
	end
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
			playAmbient()
		end
	else
		playAmbient()
	end
end)

Event.Register("onLeaveSystem", function (ship)
	if not ship or not ship:IsPlayer() then return end
	inMappingScan = false
	inStealthWarning = false
	if (Game.InHyperspace and Game.InHyperspace()) or not Game.system then
		playSpaceFallback()
	end
end)

-- ship or player destruction (aka game over)
Event.Register("onShipDestroyed", function (ship, attacker)
	if ship:IsPlayer() then
		MusicPlayer.playRandomSongFromCategory("player-destroyed")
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
	MusicPlayer.playRandomSongFromCategory("undocked")
end)

-- player landed on planet surface
Event.Register("onShipLanded", function (ship, body)
	if not ship or not ship:IsPlayer() then return end
	if hasSongs("landed") then
		MusicPlayer.playRandomSongFromCategory("landed")
	else
		playAmbient()
	end
end)

-- player launched from planet surface
Event.Register("onShipTakeOff", function (ship, body)
	if not ship or not ship:IsPlayer() then return end
	if hasSongs("undocked") then
		MusicPlayer.playRandomSongFromCategory("undocked")
	else
		playAmbient()
	end
end)

-- ship near the player
Event.Register("onShipAlertChanged", function (ship, alert)
	if not ship:IsPlayer() then return end
	if isPlayerInInterdiction() then return end
	if alert ~= "SHIP_FIRING" and isPlayerAutoDocking() and hasSongs("auto-dock") then
		return
	end
	if alert == "SHIP_NEARBY" and not ship:IsDocked() then
		MusicPlayer.playRandomSongFromCategory("ship-nearby")
	elseif alert == "SHIP_FIRING" then
		if isFrontlineCombatActive() and hasSongs("frontline-combat") then
			MusicPlayer.playRandomSongFromCategory("frontline-combat", true)
		else
			MusicPlayer.playRandomSongFromCategory("ship-firing", true)
		end
	else
		playAmbient()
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
			playAmbient()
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
	local alert = Game.player:GetAlertState()
	if alert == 'ship-firing' or alert == 'ship-nearby' then return end
	playAmbient()
end)

-- interdiction succeeded or target submitted and both ships dropped to normal space
Event.Register("onInterdictionDrop", function (attacker, target, submitted)
	local playerInvolved = (attacker and attacker:IsPlayer()) or (target and target:IsPlayer())
	if not playerInvolved then return end
	local current_category = MusicPlayer.getCategoryForSong(Music.GetSongName())
	if current_category == "interdiction-offensive" or
		current_category == "interdiction-defensive" or
		current_category == "interdiction" then
		MusicPlayer.playRandomSongFromCategory("ship-nearby")
	end
end)

-- Scout orbital/surface mapping
Event.Register("onScanRangeEnter", function (ship, scanId)
	if not ship or not ship:IsPlayer() then return end
	inMappingScan = true
	if hasSongs("mapping") and not isPlayerInInterdiction() then
		local alert = Game.player:GetAlertState()
		if alert ~= 'ship-firing' and alert ~= 'ship-nearby' then
			MusicPlayer.playRandomSongFromCategory("mapping", true)
		end
	end
end)

local onMappingStopped = function (ship)
	if not ship or not ship:IsPlayer() then return end
	if not inMappingScan then return end
	inMappingScan = false
	if not isPlayerInInterdiction() then
		local alert = Game.player:GetAlertState()
		if alert ~= 'ship-firing' and alert ~= 'ship-nearby' then
			playAmbient()
		end
	end
end

Event.Register("onScanRangeExit", onMappingStopped)
Event.Register("onScanPaused", onMappingStopped)
Event.Register("onScanComplete", onMappingStopped)

-- Stealth / police transponder warning
Event.Register("onPoliceTransponderWarning", function ()
	inStealthWarning = true
	if isPlayerInInterdiction() then return end
	local alert = Game.player and Game.player:GetAlertState()
	if alert == 'ship-firing' then return end
	if hasSongs("stealth") then
		MusicPlayer.playRandomSongFromCategory("stealth", true)
	end
end)

Event.Register("onPoliceTransponderWarningCleared", function ()
	inStealthWarning = false
	local current_category = MusicPlayer.getCategoryForSong(Music.GetSongName())
	if current_category == "stealth" then
		playAmbient()
	end
end)

-- Planetary ring drop & Supercruise state transitions
Event.Register("onEnterRing", function (ship, planet)
	if not ship or not ship:IsPlayer() then return end
	if isPlayerInInterdiction() then return end
	if hasSongs("planetary-rings") then
		MusicPlayer.playRandomSongFromCategory("planetary-rings")
	end
end)

Event.Register("onSupercruiseStateChanged", function (ship, active)
	if not ship or not ship:IsPlayer() then return end
	if isPlayerInInterdiction() then return end
	local alert = Game.player:GetAlertState()
	if alert == 'ship-firing' or alert == 'ship-nearby' then return end
	if not inMapView then
		playAmbient()
	end
end)

-- One-shot event cues
local playDiscoveryCue = function ()
	local player = Game.player
	if not player then return end
	local alert = player:GetAlertState()
	if isPlayerInInterdiction() or alert == 'ship-firing' or alert == 'ship-nearby' then
		return
	end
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
	if isPlayerInInterdiction() then return end
	if hasSongs("out-of-fuel") then
		MusicPlayer.playRandomSongFromCategory("out-of-fuel")
	end
end)

Event.Register("onMilitaryRankChanged", function ()
	if isPlayerInInterdiction() then return end
	local alert = Game.player and Game.player:GetAlertState()
	if alert == 'ship-firing' then return end
	if hasSongs("military-promotion") then
		MusicPlayer.playRandomSongFromCategory("military-promotion")
	end
end)

Event.Register("onEnlistmentChanged", function (factionName, isEnlisted)
	if not isEnlisted then return end
	if isPlayerInInterdiction() then return end
	local alert = Game.player and Game.player:GetAlertState()
	if alert == 'ship-firing' then return end
	if hasSongs("military-promotion") then
		MusicPlayer.playRandomSongFromCategory("military-promotion")
	end
end)

-- player changed frame and might be near a planet or orbital station
Event.Register("onFrameChanged", function (body)
	if isPlayerInInterdiction() then return end
	if Game.player:GetAlertState() == 'ship-firing' or Game.player:GetAlertState() == 'ship-nearby' then return end
	if not body:isa("Ship") then return end
	if not body:IsPlayer() then return end

	if not inMapView then
		playAmbient()
	end
end)

-- view has changed, so player might have left the map view
Event.Register("onViewChanged", function()
	if inMapView and Game.CurrentView() == "WorldView" then
		playAmbient()
		inMapView = false
	end
end)

return MusicPlayer
