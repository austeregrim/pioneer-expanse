-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Character	= require 'Character'
local Game		= require 'Game'
local Lang		= require 'Lang'
local Space		= require 'Space'

local ui		= require 'pigui'
local textTable	= require 'pigui.libs.text-table'
local PiGuiFace	= require 'pigui.libs.face'
local PageLayout = require 'pigui.libs.page-layout'
local InfoView	= require 'pigui.views.info-view'
local PlayerFleet = require 'modules.PlayerFleet.PlayerFleet'

local pionillium = ui.fonts.pionillium
local orbiteer = ui.fonts.orbiteer
local l = Lang.GetResource("ui-core")

local columnPadding = ui.rescaleUI(Vector2(14, 14), Vector2(1920, 1080))
local itemSpacing = ui.rescaleUI(Vector2(5, 8), Vector2(1920, 1080))
local detailsSpacing = ui.rescaleUI(Vector2(5, 7), Vector2(1920, 1080))
local framePadding = ui.rescaleUI(Vector2(6, 3), Vector2(1920, 1080))
local childFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders' }
local face = nil
local commanderFace = nil

local activeMission = nil

local function setLocationAsTarget(location)
	if location:isa("Body") and location:IsDynamic() then
		Game.player:SetNavTarget(location)
		ui.playSfx("OK")
	elseif Game.system and location:IsSameSystem(Game.system.path) then
		if location.bodyIndex then
			Game.player:SetNavTarget(Space.GetBody(location.bodyIndex))
			ui.playSfx("OK")
		end
	elseif not Game.InHyperspace() then
		-- if a specific systembody is given, set the sector map to the correct star (if the system is multiple)
		Game.sectorView:SwitchToPath(location:IsBodyPath() and location:GetSystemBody().nearestJumpable.path or location:SystemOnly())
		ui.playBoinkNoise()
	end
end

local function shouldShowCustomAction(action)
	if action.enabled == nil then
		return true
	end
	if type(action.enabled) == "function" then
		return action.enabled()
	end
	return action.enabled
end

local function drawMissionDescription(missionDesc)
	PageLayout.drawSinglePanel("MissionDetailsColumn", "MissionGiverFace", function()
		ui.withFont(orbiteer.heading, function() ui.text(l.MISSION_DETAILS) end)
		ui.newLine()

		if missionDesc.description then
			ui.textWrapped(missionDesc.description or "<ERROR> No Description Available.")
			ui.newLine()
		end

		ui.withStyleVars({ItemSpacing=detailsSpacing}, function()
			textTable.draw(missionDesc.details)
		end)
		ui.newLine()

		if missionDesc.customDetails then
			missionDesc:customDetails()
			ui.newLine()
		end

		if ui.button(l.GO_BACK, Vector2(0, 0)) then
			activeMission = nil
		end

		if missionDesc.location then
			ui.sameLine()
			if ui.button(l.SET_AS_TARGET, Vector2(0, 0)) then setLocationAsTarget(missionDesc.location) end
		end

		if missionDesc.returnLocation then
			ui.sameLine()
			if ui.button(l.SET_RETURN_ROUTE, Vector2(0, 0)) then setLocationAsTarget(missionDesc.returnLocation) end
		end

		-- Optional per-mission buttons
		if missionDesc.customActions then
			for i, action in ipairs(missionDesc.customActions) do
				ui.sameLine()
				local show = shouldShowCustomAction(action)
				if ui.button(action.label, Vector2(0, 0), not show and ui.theme.buttonColors.disabled) then
					if show and type(action.onClick) == "function" then
						local needRefresh = action.onClick()
						local mission = activeMission._mission
						if needRefresh and mission then
							local makeForm = mission:GetClick()
							activeMission = makeForm(mission)
							activeMission._mission = mission
							rowCache = nil
						end
					end
				end
			end
		end

		-- Fleet autonomous mission delegation (Plan A)
		local missionObj = activeMission and activeMission._mission
		if missionObj then
			ui.newLine()
			ui.separator()
			ui.spacing()
			ui.withFont(orbiteer.body, function()
				ui.textColored(ui.theme.colors.uiPrimaryLight, "FLEET MISSION DELEGATION")
			end)
			local assignedShip = PlayerFleet.GetMissionAssignedShip(missionObj)
			if assignedShip then
				ui.textColored(ui.theme.colors.econProfit, string.format("Assigned Vessel: %s (%s)", assignedShip.shipName, assignedShip.orderPhase or "In Progress"))
				ui.progressBar(assignedShip.orderProgress or 0, Vector2(-1, ui.rescaleUI(14, Vector2(1920, 1080))), tostring(assignedShip.status or "IN TRANSIT"))
			else
				local eligible, reason = PlayerFleet.GetEligibleShipsForMission(missionObj)
				if #eligible > 0 then
					for _, opt in ipairs(eligible) do
						local e = opt.entry
						if ui.button(string.format("Delegate to %s (%s)##fleet_del_%d", e.shipName, opt.note, e.uid), Vector2(0, 0)) then
							local ok, msg = PlayerFleet.AssignMission(e.uid, missionObj)
							if msg then
								ui.playSfx(ok and "OK" or "Cancel")
							end
						end
					end
				elseif reason then
					ui.textColored(ui.theme.colors.fontDim, reason)
				end
			end
		end
	end, function()
		if not face or face.character ~= missionDesc.client then
			face = PiGuiFace.New(missionDesc.client)
		end

		face:render()
	end)
end

local rowCache = nil

local function makeMissionRows()
	rowCache = {
		separated = true,
		{ l.TYPE, l.CLIENT, l.LOCATION, l.DUE, l.REWARD, l.STATUS, font = orbiteer.heading }
	}

	for _, mission in pairs(Character.persistent.player.missions) do
		local locationName, dist_display

		if type(mission.destination) == "string" then
			locationName = mission.destination
			dist_display = ""
		else
			locationName = mission.destination:GetStarSystem().name -- ui.Format.SystemPath(mission.destination)
			if mission.destination.bodyIndex then
				locationName = mission.destination:GetSystemBody().name .. ", " .. locationName
			end

			local playerSystem = Game.system or Game.player:GetHyperspaceTarget():GetStarSystem()

			-- Use AU for interplanetary, LY for interstellar distances
			local dist
			if mission.destination:IsSameSystem(playerSystem.path) and not Game.InHyperspace() then
				if mission.destination:IsBodyPath() then
					local body = mission.destination:GetSystemBody().body
					dist = Game.player:GetPositionRelTo(body):length()
					dist_display = "\n" .. ui.Format.Distance(dist)
				else
					dist_display = "\n-"
				end
			else
				dist = playerSystem:DistanceTo(mission.destination)
				dist_display = string.format("\n%.2f %s", dist, l.LY)
			end
		end

		local remainingStr = (mission.due > Game.time)
			and (l.D_DAYS_LEFT .. " " .. ui.Format.Duration(mission.due - Game.time, 2))
			or (l.FAILED or "EXPIRED")

		local row = {
			mission:GetTypeDescription(),
			mission.client.name,
			locationName .. dist_display,
			ui.Format.Date(mission.due) .. "\n" .. remainingStr,
			ui.Format.Money(mission.reward),
		}

		local makeForm = mission:GetClick()
		if makeForm then
			row[6] = function()
				ui.text(mission.status and l[mission.status] or l.INACTIVE)
				ui.sameLine(ui.getColumnWidth() - (framePadding.x * 2) - ui.calcTextSize(l.MORE_INFO).x)
				if ui.button(l.MORE_INFO.."##"..tostring(mission), Vector2(0, 0)) then
					activeMission = makeForm(mission)
					activeMission._mission = mission
				end
			end
		end

		table.insert(rowCache, row)
	end
end

InfoView:registerView({
    id = "missions",
    name = l.MISSIONS,
    icon = ui.theme.icons.star,
    showView = true,
	draw = function()
		ui.withFont(pionillium.body, function()
			if activeMission then
				drawMissionDescription(activeMission)
				return
			end
			makeMissionRows()

			PageLayout.drawSinglePanel("MissionsListPane", "CommanderMissionsContact", function()
				ui.withStyleVars({ItemSpacing = itemSpacing, FramePadding = framePadding}, function()
					textTable.drawTable(6, nil, rowCache)
				end)
			end, function()
				commanderFace = commanderFace or PiGuiFace.New(Character.persistent.player, nil, false)
				commanderFace:render()
				ui.spacing()
				ui.separator()
				ui.spacing()
				ui.withFont(orbiteer.heading, function()
					ui.textColored(ui.theme.colors.uiPrimaryLight, "ACTIVE CONTRACTS")
				end)
				ui.spacing()
				local missions = Character.persistent.player.missions or {}
				local count = 0
				local totalReward = 0
				for _, m in pairs(missions) do
					count = count + 1
					totalReward = totalReward + (tonumber(m.reward) or 0)
				end
				ui.text(string.format("Open Missions: %d", count))
				ui.textColored(ui.theme.colors.econProfit, string.format("Pending Payouts: %s", ui.Format.Money(totalReward, false)))
			end)
		end)
	end,
	refresh = function()
		rowCache = nil
		activeMission = nil
	end,
	debugReload = function()
		package.reimport()
	end
})

require 'Event'.Register("onGameEnd", function()
	face = nil
	commanderFace = nil
	rowCache = nil
	activeMission = nil
end)
