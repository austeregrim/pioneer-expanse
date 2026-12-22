-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game       = require 'Game'
local Lang       = require 'Lang'
local Format     = require 'Format'
local InfoView   = require 'pigui.views.info-view'
local PiGuiFace  = require 'pigui.libs.face'
local PageLayout = require 'pigui.libs.page-layout'
local Character  = require 'Character'
local PlayerState = require 'PlayerState'
local PlayerFleet = require 'modules.PlayerFleet.PlayerFleet'

local ui = require 'pigui'

local l = Lang.GetResource("ui-core")
local lcrew = Lang.GetResource("module-crewcontracts")
local pionillium = ui.fonts.pionillium
local orbiteer = ui.fonts.orbiteer
local colors = ui.theme.colors

local itemSpacing = ui.rescaleUI(Vector2(5, 8), Vector2(1920, 1080))
local childFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders' }
local portraitSize = ui.rescaleUI(Vector2(420, 260), Vector2(1920, 1080))
local profileWinFlags = ui.WindowFlags { 'AlwaysVerticalScrollbar' }

local selectedCrewMember = nil
local lastActionFeedback = ""
local lastFeedbackError = false
local cachedFace = nil
local cachedFaceCrew = nil

local function setFeedback(msg, isErr)
	lastActionFeedback = msg or ""
	lastFeedbackError = isErr == true
end

local function isCrewActive(crew)
	if not crew then return false end
	if Game.player then
		for member in Game.player:EachCrewMember() do
			if member == crew then return true end
		end
	end
	for _, entry in ipairs(PlayerFleet.GetShips() or {}) do
		if entry.status ~= "DESTROYED" then
			for _, member in ipairs(entry.crew or {}) do
				if member == crew then return true end
			end
		end
	end
	return false
end

local function buildCrewRoster()
	local roster = {}
	local seen = {}

	if Game.player then
		for member in Game.player:EachCrewMember() do
			if member and not member.player and not seen[member] then
				seen[member] = true
				table.insert(roster, {
					member = member,
					entry = nil,
					isCaptain = false,
					isFlagship = true,
					shipName = "Flagship",
					locationName = (Game.player:GetDockedWith() and Game.player:GetDockedWith().label) or "In Flight",
				})
			end
		end
	end

	for _, entry in ipairs(PlayerFleet.GetShips() or {}) do
		if entry.status ~= "DESTROYED" then
			for _, member in ipairs(entry.crew or {}) do
				if member and not seen[member] then
					seen[member] = true
					table.insert(roster, {
						member = member,
						entry = entry,
						isCaptain = (entry.captain == member),
						isFlagship = false,
						shipName = entry.shipName or "Fleet Ship",
						locationName = entry.locationName or "Deep Space",
					})
				end
			end
		end
	end

	return roster
end

local function colorForKey(key)
	if key == "GOOD" then return colors.econProfit or Color(90, 220, 120) end
	if key == "WARN" then return colors.alertYellow or Color(240, 195, 65) end
	if key == "DANGER" then return colors.alertRed or Color(235, 85, 85) end
	return colors.font
end

local function drawSkillBar(label, value)
	local v = math.max(0, math.floor(tonumber(value) or 0))
	local frac = math.clamp(v / 65, 0, 1)
	local col = v >= 45 and (colors.econProfit or Color(90, 220, 120))
		or (v >= 25 and (colors.alertYellow or Color(240, 195, 65)) or colors.font)
	ui.text(string.format("%-12s %2d", label .. ":", v))
	ui.sameLine(ui.rescaleUI(135, Vector2(1920, 1080)))
	ui.progressBar(frac, Vector2(-1, ui.rescaleUI(14, Vector2(1920, 1080))), "")
	if col then
		-- small visual indicator next to label handled by bar
	end
end

local function drawCrewListPanel(roster)
	ui.withFont(orbiteer.heading, function()
		ui.text(l.CREW_ROSTER or "CREW ROSTER & OVERSIGHT")
	end)
	ui.sameLine()
	ui.textColored(colors.fontDark, string.format("(%d active)", #roster))
	ui.separator()

	local avail = ui.getContentRegion()
	local commsH = math.max(ui.rescaleUI(155, Vector2(1920, 1080)), avail.y * 0.30)
	local listH = math.max(ui.rescaleUI(160, Vector2(1920, 1080)), avail.y - commsH - ui.rescaleUI(12, Vector2(1920, 1080)))

	-- Top: Selectable Crew List
	ui.child("CrewSelectableList", Vector2(0, listH), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'NavFlattened' }, function()
		if #roster == 0 then
			ui.textWrapped(l.NO_CREW_HIRED or "No crew currently hired. Visit a station Bulletin Board or Shipyard to recruit crew and captains.")
			return
		end

		local now = Game.time or 0
		for idx, item in ipairs(roster) do
			local m = item.member
			local isSelected = (selectedCrewMember == m)
			local morale = PlayerFleet.GetCrewMoraleInfo(m, item.entry)
			local duty = PlayerFleet.GetCrewDutyInfo(m, item.entry, now)
			local wage = PlayerFleet.GetCrewWage(m)
			local age = m.GetAge and m:GetAge(now) or 35

			local badges = {}
			if morale.pendingRequest then table.insert(badges, "[RAISE REQ]") end
			if morale.pendingQuitReason then table.insert(badges, "[LEAVING]") end
			if (morale.owed or 0) > 0 then table.insert(badges, "[OWED]") end
			if duty.isResting then table.insert(badges, "[OFF-DUTY]") end
			local badgeStr = (#badges > 0) and (" " .. table.concat(badges, " ")) or ""

			local roleTag = item.isFlagship and "Flagship" or (item.isCaptain and (item.shipName .. " [Capt]") or item.shipName)
			local header = string.format("%s  |  %s  |  Age %d  |  %s/wk%s##crew_%d",
				m.name or "Unknown", roleTag, age, Format.Money(wage, false), badgeStr, idx)

			if ui.selectable(header, isSelected, {}) then
				selectedCrewMember = m
				setFeedback("", false)
			end

			local subCol = colorForKey(morale.colorKey)
			local awakeMin = math.floor((duty.awakeSec or 0) / 60)
			local awakeH = math.floor(awakeMin / 60)
			local awakeM = awakeMin % 60
			ui.textColored(subCol, string.format("   Morale: %s  |  Duty: %s (%dh %02dm / 8h 00m)  |  Loc: %s",
				morale.label, duty.statusLabel, awakeH, awakeM, item.locationName))
			if idx < #roster then
				ui.separator()
			end
		end
	end)

	ui.spacing()

	-- Bottom: Crew Communications & Requests Log
	ui.child("CrewCommsLogPane", Vector2(0, 0), nil, childFlags, function()
		ui.withFont(orbiteer.body, function()
			ui.text("CREW COMMUNICATIONS & REQUESTS")
		end)
		ui.separator()

		local comms = PlayerFleet.GetCrewComms()
		if #comms == 0 then
			ui.textColored(colors.fontDark, "No recent crew communications, raise requests, or rest notices.")
		else
			for _, c in ipairs(comms) do
				local col = colors.font
				if c.category == "RAISE_REQUEST" or c.category == "NOTICE" then
					col = colors.alertYellow or Color(240, 195, 65)
				elseif c.category == "QUIT" then
					col = colors.alertRed or Color(235, 85, 85)
				elseif c.category == "BONUS" or c.category == "RAISE" then
					col = colors.econProfit or Color(90, 220, 120)
				end
				local ts = (Format and Format.Date) and Format.Date(c.time or 0) or ""
				ui.textColored(col, string.format("[%s] %s (%s): %s",
					ts, c.crewName or "Crew", c.shipName or "Flagship", c.message or ""))
			end
		end
	end)
end

local function drawCrewProfilePanel(roster)
	local selectedItem = nil
	for _, item in ipairs(roster) do
		if item.member == selectedCrewMember then
			selectedItem = item
			break
		end
	end

	local displayChar = selectedItem and selectedItem.member or Character.persistent.player
	if not displayChar then return end

	-- Portrait at top of right panel (original full-size layout)
	if cachedFaceCrew ~= displayChar then
		cachedFaceCrew = displayChar
		cachedFace = PiGuiFace.New(displayChar, { size = portraitSize }, false)
	end

	if cachedFace then
		cachedFace:render()
	end

	ui.separator()

	if not selectedItem then
		ui.withFont(orbiteer.body, function()
			ui.text(displayChar.name or "Commander")
		end)
		ui.textColored(colors.fontDark, "Commander — Flagship")
		ui.spacing()
		ui.textWrapped("Select a crew member from the roster on the left to inspect their dossier, manage pay & morale, review raise requests, or monitor duty rest cycles.")
		return
	end

	local m = selectedItem.member
	local entry = selectedItem.entry
	local now = Game.time or 0
	local age = m.GetAge and m:GetAge(now) or 35
	local wage = PlayerFleet.GetCrewWage(m)
	local expectedWage = PlayerFleet.ComputeExpectedCrewWage(m, selectedItem.isCaptain)
	local owed = PlayerFleet.GetCrewOwed(m)
	local payday = PlayerFleet.GetCrewPayday(m)
	local morale = PlayerFleet.GetCrewMoraleInfo(m, entry)
	local duty = PlayerFleet.GetCrewDutyInfo(m, entry, now)

	-- Details directly under the portrait (CrewProfilePane scrolls naturally)
	ui.withFont(orbiteer.body, function()
		ui.text(m.name or "Crew Member")
	end)
		local roleLine = selectedItem.isFlagship and "Flagship Crew"
			or string.format("%s — %s", selectedItem.isCaptain and "Fleet Captain" or "Fleet Crew", selectedItem.shipName)
		ui.textColored(colors.fontDark, string.format("%s  |  Age: %d yrs  |  Loc: %s", roleLine, age, selectedItem.locationName))

		if lastActionFeedback ~= "" then
			ui.spacing()
			ui.textColored(lastFeedbackError and (colors.alertRed or Color(235, 85, 85)) or (colors.econProfit or Color(90, 220, 120)), lastActionFeedback)
		end

		ui.separator()

		-- Duty & 24h Day (8h Shift / 16h Off-Duty)
		ui.text(string.format("Duty Status: %s  (8h shift / 16h off-duty)", duty.statusLabel))
		local awakeMin = math.floor((duty.awakeSec or 0) / 60)
		local awakeH = math.floor(awakeMin / 60)
		local awakeM = awakeMin % 60
		local shiftText = (duty.statusLabel == "Hyperspace (Paused)")
			and string.format("Shift: %dh %02dm / 8h 00m (Hyperspace - Paused)", awakeH, awakeM)
			or string.format("Shift: %dh %02dm / 8h 00m", awakeH, awakeM)
		ui.progressBar(duty.ratio, Vector2(-1, ui.rescaleUI(16, Vector2(1920, 1080))), shiftText)
		if duty.pirateRestPending then
			ui.textColored(colors.alertYellow or Color(240, 195, 65),
				"Post-Pirate Day Off: Crew will take the rest of the day off upon reaching destination.")
		end
		if duty.isResting and duty.restUntil then
			local rem = math.max(0, duty.restUntil - now)
			ui.textColored(colors.alertYellow or Color(240, 195, 65),
				string.format("Off-duty for %s", (ui.Format and ui.Format.Duration) and ui.Format.Duration(rem, 2) or string.format("%dm", math.ceil(rem / 60))))
		elseif ui.button("Order Off-Duty (16h)##rest_btn", Vector2(-1, 0)) then
			local ok, msg = PlayerFleet.OrderCrewRest(m)
			setFeedback(msg, not ok)
		end

		ui.separator()

		-- Pending Quit Notice
		if morale.pendingQuitReason then
			ui.textColored(colors.alertRed or Color(235, 85, 85), "RESIGNATION NOTICE: " .. morale.pendingQuitReason)
			ui.textColored(colors.fontDark, "Crew member will disembark when docked at a station.")
			ui.separator()
		end

		-- Pending Raise Request
		if morale.pendingRequest then
			local req = morale.pendingRequest
			ui.textColored(colors.alertYellow or Color(240, 195, 65),
				string.format("PAY RAISE REQUEST: %s/wk -> %s/wk",
					Format.Money(wage, false), Format.Money(req.requestedWage or wage, false)))
			ui.textColored(colors.fontDark, "Reason: " .. (req.reason or "Service review"))
			if ui.button("Approve##raise_app") then
				local ok, msg = PlayerFleet.RespondRaiseRequest(m, "APPROVE")
				setFeedback(msg, not ok)
			end
			ui.sameLine()
			if ui.button("Counter +3%##raise_ctr") then
				local ok, msg = PlayerFleet.RespondRaiseRequest(m, "COUNTER")
				setFeedback(msg, not ok)
			end
			ui.sameLine()
			if ui.button("Decline##raise_dec") then
				local ok, msg = PlayerFleet.RespondRaiseRequest(m, "DECLINE")
				setFeedback(msg, not ok)
			end
			ui.separator()
		end

		-- Compensation & Morale
		ui.text("Morale:")
		ui.sameLine()
		ui.textColored(colorForKey(morale.colorKey), string.format("%s (Rel: %+d)", morale.label, morale.relationship or 0))
		ui.text(string.format("Current Wage: %s/wk  (Market: %s/wk)", Format.Money(wage, false), Format.Money(expectedWage, false)))
		if payday and payday > 0 then
			ui.textColored(colors.fontDark, "Next Payday: " .. Format.Date(payday))
		end
		if owed > 0 then
			ui.textColored(colors.alertRed or Color(235, 85, 85), "Wage Arrears Owed: " .. Format.Money(owed, false))
			if ui.button("Pay Arrears##pay_arr_btn", Vector2(-1, 0)) then
				local ok, msg = PlayerFleet.PayCrewArrears(m)
				setFeedback(msg, not ok)
			end
		end

		if ui.button("+10% Raise##wage_up") then
			local nextW = math.max(wage + 10, math.floor(wage * 1.10))
			local ok, msg = PlayerFleet.AdjustCrewWage(m, nextW)
			setFeedback(msg, not ok)
		end
		ui.sameLine()
		if ui.button("-10% Cut##wage_dn") then
			local nextW = math.max(15, math.floor(wage * 0.90))
			local ok, msg = PlayerFleet.AdjustCrewWage(m, nextW)
			setFeedback(msg, not ok)
		end
		ui.sameLine()
		if ui.button("Bonus Cr 500##bonus_btn") then
			local ok, msg = PlayerFleet.GiveCrewBonus(m, 500)
			setFeedback(msg, not ok)
		end

		ui.separator()

		-- Skills
		drawSkillBar(l.PILOTING or "Piloting", m.piloting)
		drawSkillBar(l.NAVIGATION or "Navigation", m.navigation)
		drawSkillBar(l.ENGINEERING or "Engineering", m.engineering)
		drawSkillBar(l.SENSORS or "Sensors", m.sensors)

		ui.separator()

		-- Fleet & Dismissal Management
		local playerDocked = Game.player and Game.player:IsDocked()
		if selectedItem.isFlagship then
			local dockedShips = {}
			local currentStation = playerDocked and Game.player:GetDockedWith() or nil
			if currentStation and currentStation.path then
				for _, sEntry in ipairs(PlayerFleet.GetShips() or {}) do
					if sEntry.status == "DOCKED" and sEntry.locationPath and sEntry.locationPath:IsSameSystem(currentStation.path) then
						table.insert(dockedShips, sEntry)
					end
				end
			end
			if #dockedShips > 0 then
				ui.text("Assign to Docked Fleet Ship:")
				for _, sEntry in ipairs(dockedShips) do
					if ui.button("Assign -> " .. sEntry.shipName .. "##assign_" .. sEntry.uid, Vector2(-1, 0)) then
						local ok, msg = PlayerFleet.AssignCrewFromPlayerShip(sEntry.uid, m, sEntry.captain == nil)
						setFeedback(msg, not ok)
					end
				end
			end
			if playerDocked then
				if ui.button((l.DISMISS or "Dismiss Crew") .. "##dismiss_flag", Vector2(-1, 0)) then
					if Game.player:Dismiss(m) then
						selectedCrewMember = nil
						setFeedback("Dismissed " .. (m.name or "crew member") .. ".", false)
					else
						setFeedback("Cannot dismiss crew member right now.", true)
					end
				end
			else
				ui.textColored(colors.fontDark, l.MUST_BE_DOCKED or "Dock at a station to transfer or dismiss flagship crew.")
			end
		else
			if not selectedItem.isCaptain and entry.status == "DOCKED" then
				if ui.button("Promote to Captain##make_cap", Vector2(-1, 0)) then
					local ok, msg = PlayerFleet.SetCaptain(entry.uid, m)
					setFeedback(msg, not ok)
				end
			end
			if playerDocked and entry.status == "DOCKED" then
				if ui.button("Transfer to Flagship##xfer_flag", Vector2(-1, 0)) then
					local ok, msg = PlayerFleet.TransferCrewToPlayerShip(entry.uid, m)
					setFeedback(msg, not ok)
				end
			end
			if entry.status == "DOCKED" then
				if ui.button((l.DISMISS or "Dismiss Crew") .. "##dismiss_fleet", Vector2(-1, 0)) then
					local ok, msg = PlayerFleet.DismissFleetCrew(entry.uid, m)
					if ok then selectedCrewMember = nil end
					setFeedback(msg, not ok)
				end
			else
				ui.textColored(colors.fontDark, "Ship must be docked at a station to transfer or dismiss crew.")
			end
		end
end

require 'Event'.Register('onGameEnd', function()
	selectedCrewMember = nil
	lastActionFeedback = ""
	lastFeedbackError = false
	cachedFace = nil
	cachedFaceCrew = nil
end)

InfoView:registerView({
	id = "crew",
	name = l.CREW_ROSTER,
	icon = ui.theme.icons.roster,
	showView = true,
	draw = function()
		ui.withStyleVars({ ItemSpacing = itemSpacing }, function()
			ui.withFont(pionillium.body, function()
				local roster = buildCrewRoster()
				if selectedCrewMember and not isCrewActive(selectedCrewMember) then
					selectedCrewMember = nil
				end
				if not selectedCrewMember and #roster > 0 then
					selectedCrewMember = roster[1].member
				end
				PageLayout.drawSinglePanel("CrewListPane", "CrewProfilePane", function()
					drawCrewListPanel(roster)
				end, function()
					drawCrewProfilePanel(roster)
				end, { rightWinFlags = profileWinFlags })
			end)
		end)
	end,
	refresh = function()
		lastActionFeedback = ""
		lastFeedbackError = false
	end,
	debugReload = function()
		package.reimport()
	end
})
