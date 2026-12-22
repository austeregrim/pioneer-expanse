-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game        = require 'Game'
local ui          = require 'pigui'
local StationView = require 'pigui.views.station-view'
local InterCast   = require 'modules.InterCast.InterCast'
local Table       = require 'pigui.libs.table'
local Format      = require 'Format'
local Rand        = require 'Rand'
local Character   = require 'Character'
local PiGuiFace   = require 'pigui.libs.face'
local PageLayout  = require 'pigui.libs.page-layout'
local SystemPath  = require 'SystemPath'

local colors = ui.theme.colors
local icons = ui.theme.icons
local pionillium = ui.fonts.pionillium
local orbiteer = ui.fonts.orbiteer
local Vector2 = _G.Vector2

local rescaleVector = ui.rescaleUI(Vector2(1, 1), Vector2(1920, 1080), true)
local widgetSizes = ui.rescaleUI({
	itemSpacing = Vector2(14, ui.isMobile and 6 or 3),
	itemInnerSpacing = Vector2(6, ui.isMobile and 5 or 3),
	rowVerticalSpacing = Vector2(0, ui.isMobile and 8 or 3),
	controlSpacing = Vector2(ui.isMobile and 8 or 6, ui.isMobile and 8 or 6),
	clearButtonWidth = ui.isMobile and 80 or 64,
	faceSize = Vector2(320, 360),
}, Vector2(1920, 1080))

local commsChildFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders' }

local selectedCategory = "ALL"
local selectedTier = "ALL" -- "ALL" | "MAJOR" | "REGIONAL"
local selectedWireFaction = "ALL"
local selectedThreadId = nil
local selectedThreadTitle = nil
local selectedTrendId = nil
local selectedTrendName = nil
local selectedDate = "ALL"
local selectedArticleId = nil
local searchText = ""
local face = nil
local lastFaceArticleId = nil

local polFilterMode = "MAJORS" -- "CURRENT" | "MAJORS" | "ALL"
local polSearchText = ""
local selectedPolFaction = nil
local activeInterCastTab = "WIRE" -- "WIRE" | "POLITICS"

local CATEGORIES = {
	{ id = "ALL", label = "All News" },
	{ id = "FLAGGED", label = "! Important" },
	{ id = "FRONTLINE", label = "Frontline" },
	{ id = "FRONTIER", label = "Frontier" },
	{ id = "HUMANITARIAN", label = "Humanitarian" },
	{ id = "MARKET", label = "Market Watch" },
	{ id = "POLITICS", label = "Politics" },
}

local function getCategoryColor(cat)
	if cat == "FRONTLINE" then
		return colors.alertRed
	elseif cat == "FRONTIER" then
		return Color(80, 235, 165, 255)
	elseif cat == "HUMANITARIAN" then
		return colors.uiPrimaryLight
	elseif cat == "MARKET" then
		return colors.econProfit
	elseif cat == "POLITICS" then
		return colors.white
	end
	return colors.fontDim
end

local function resolveArticleSystemPath(art)
	if not art then return nil end
	if art.systemPath then
		if type(art.systemPath) == "userdata" then return art.systemPath end
		if type(art.systemPath) == "table" and art.systemPath.x ~= nil then
			local ok, sp = pcall(SystemPath.New, art.systemPath.x, art.systemPath.y, art.systemPath.z, art.systemPath.i or 0)
			if ok and sp then return sp end
		end
	end
	local sysName = art.system
	local coreCoordinates = {
		["Sol"] = {0, 0, 0, 0},
		["Barnard's Star"] = {-1, 0, 0, 0},
		["Tau Ceti"] = {0, -2, -1, 0},
		["Wolf 359"] = {0, 0, 0, 0},
		["Ross 128"] = {0, 1, 0, 0},
		["Lalande 21185"] = {0, 0, 0, 0},
		["Epsilon Eridani"] = {1, -1, -1, 0},
		["Vega"] = {-3, -1, 1, 0},
		["Sirius"] = {1, 0, -1, 0},
		["Alpha Centauri"] = {0, 0, 0, 0},
		["Procyon"] = {1, 0, 0, 0},
	}
	local coords = sysName and coreCoordinates[sysName]
	if coords then
		local ok, sp = pcall(SystemPath.New, coords[1], coords[2], coords[3], coords[4])
		if ok and sp then return sp end
	end
	return nil
end

local function truncateToWidth(text, maxWidth)
	text = tostring(text or "")
	if text == "" or maxWidth <= 0 then return text end
	if ui.calcTextSize(text).x <= maxWidth then return text end
	local lo, hi = 1, #text
	local best = ""
	while lo <= hi do
		local mid = math.floor((lo + hi) * 0.5)
		local cand = string.sub(text, 1, mid) .. "..."
		if ui.calcTextSize(cand).x <= maxWidth then
			best = cand
			lo = mid + 1
		else
			hi = mid - 1
		end
	end
	return (best ~= "") and best or "..."
end

local function formatSystemWithDistance(art)
	if not art then return "Unknown" end
	local sysName = art.system or "Core Systems"
	local dist = nil

	if art.systemPath and Game.system then
		local ok, d = pcall(function() return art.systemPath:DistanceTo(Game.system) end)
		if ok and type(d) == "number" then dist = d end
	end

	if dist == nil and Game.system and sysName then
		if sysName == Game.system.name then
			dist = 0.0
		else
			local coreCoordinates = {
				["Sol"] = {0, 0, 0, 0},
				["Barnard's Star"] = {-1, 0, 0, 0},
				["Tau Ceti"] = {0, -2, -1, 0},
				["Wolf 359"] = {0, 0, 0, 0},
				["Ross 128"] = {0, 1, 0, 0},
				["Lalande 21185"] = {0, 0, 0, 0},
				["Epsilon Eridani"] = {1, -1, -1, 0},
				["Vega"] = {-3, -1, 1, 0},
				["Sirius"] = {1, 0, -1, 0},
			}
			local coords = coreCoordinates[sysName]
			if coords then
				local ok, path = pcall(SystemPath.New, coords[1], coords[2], coords[3], coords[4])
				if ok and path then
					local ok2, d = pcall(function() return path:DistanceTo(Game.system) end)
					if ok2 and type(d) == "number" then dist = d end
				end
			end
		end
	end

	if dist ~= nil then
		return string.format("%s (%.1fly)", sysName, dist)
	else
		return sysName
	end
end

local function updateFace(art)
	if not art then return end
	if face and lastFaceArticleId == art.id then return end

	lastFaceArticleId = art.id
	local station = Game.player and Game.player:GetDockedWith()
	local seed = (station and station.seed or "news") .. "-" .. (art.bureau or "bureau")
	local rand = Rand.New(seed)
	face = PiGuiFace.New(
		Character.New({
			name = art.bureau,
			title = "Correspondent",
			org = "InterCast Wire Service",
			role = "journalist"
		}, rand),
		{ itemSpacing = widgetSizes.itemSpacing }
	)
end

local newsTable = Table.New("NewsDispatchTable", false, {
	columnCount = 1,
	iterator = ipairs,
	initTable = function(self)
		ui.setColumnWidth(0, self.style.size.x)
	end,
	renderItem = function(self, art, key)
		if key == 1 then
			ui.dummy(Vector2(0, 0))
		end

		local isSelected = (selectedArticleId == art.id)
		local isRead = InterCast.IsRead(art.id)
		local isFlagged = InterCast.IsFlagged(art.id)
		local region = ui.getContentRegion()

		-- Colors reflecting read vs unread vs selected status
		local headlineColor
		if isSelected then
			headlineColor = colors.white
		elseif not isRead then
			headlineColor = colors.white
		else
			headlineColor = Color(135, 150, 170, 190) -- Dimmed for read dispatches
		end

		local metaColor = isSelected and colors.white or (not isRead and Color(160, 185, 215, 230) or Color(100, 115, 135, 180))
		local iconColor = isSelected and colors.white or (not isRead and colors.uiPrimary or Color(90, 105, 125, 150))

		-- Line 1: Flag button + Status icon + Headline + Category Badge
		ui.withStyleVars({ ItemSpacing = widgetSizes.rowVerticalSpacing }, function()
			-- Exclamation Point Flag Toggle Button
			local flagBtnText = isFlagged and "!" or "·"
			local flagBtnStyle = isFlagged
				and { Button = Color(255, 190, 30, 220), Text = colors.black }
				or { Button = Color(25, 30, 42, 160), Text = not isRead and colors.uiPrimaryLight or Color(90, 105, 125, 160) }

			ui.withStyleColors(flagBtnStyle, function()
				local artId = tostring(art.id or key)
				if ui.button(flagBtnText .. "##flg" .. artId, ui.isMobile and Vector2(34, 30) or Vector2(22, 20)) then
					if art.id then InterCast.ToggleFlagged(art.id) end
				end
			end)
			if ui.isItemHovered() then
				ui.setTooltip(isFlagged and "Flagged as Important (!) — Click to unflag" or "Click to mark as Important (!)")
			end

			ui.sameLine(0, widgetSizes.itemInnerSpacing.x)

			-- Dispatch Comms Icon (Bright for unread, dark for read)
			local commIconSize = ui.getTextLineHeight()
			ui.icon(icons.comms, Vector2(commIconSize), iconColor)
			ui.sameLine(0, widgetSizes.itemInnerSpacing.x)

			-- Compute Category & Tier Badge width first so Headline never collides
			local catColor = getCategoryColor(art.category)
			local tierTag = (art.tier == "REGIONAL") and "[REG] " or "[FP] "
			local catText = tierTag .. "[" .. art.category .. "]"
			if art.urgent then catText = "[FLASH] " .. catText end
			local okDbg, DebugGalaxySim = pcall(require, 'modules.Debug.DebugGalaxySim')
			if okDbg and DebugGalaxySim and DebugGalaxySim.flags and DebugGalaxySim.flags.showNewsEffects then
				local fx = InterCast.GetArticleDebugEffects and InterCast.GetArticleDebugEffects(art)
				if fx and ((fx.stocks and #fx.stocks > 0) or (fx.commodities and #fx.commodities > 0) or fx.tax or fx.piracy) then
					catText = "[FX] " .. catText
				end
			end
			local catW = 0
			ui.withFont(pionillium.details, function()
				catW = ui.calcTextSize(catText).x
			end)

			local prefixW = 22 + widgetSizes.itemInnerSpacing.x * 2 + commIconSize + 8
			local maxHeadW = math.max(80, region.x - prefixW - catW - 14)

			-- Headline Text (truncated cleanly before badge)
			ui.withFont(pionillium.body, function()
				local displayHeadline = truncateToWidth(art.headline or "", maxHeadW)
				ui.textColored(headlineColor, displayHeadline)
				if displayHeadline ~= (art.headline or "") and ui.isItemHovered() then
					ui.setTooltip(art.headline)
				end
			end)

			if region.x > catW + 40 then
				ui.sameLine(math.max(prefixW + 80, region.x - catW - 4))
				ui.withFont(pionillium.details, function()
					ui.textColored(catColor, catText)
				end)
			end

			-- Line 2: Metadata (Clock + Date/Time, Location + System, Bureau)
			ui.withFont(pionillium.details, function()
				local textHeight = ui.getTextLineHeight()
				local iconSize = Vector2(textHeight)

				ui.dummy(Vector2(26, 0))
				ui.sameLine(0, widgetSizes.itemInnerSpacing.x)

				ui.icon(icons.clock, iconSize, metaColor)
				ui.sameLine()
				local dtStr = art.timeStr and (art.date .. " " .. art.timeStr) or art.date
				ui.textColored(metaColor, dtStr)

				ui.sameLine(nil, 10)
				ui.icon(icons.distance, iconSize, metaColor)
				ui.sameLine()
				ui.textColored(metaColor, formatSystemWithDistance(art))

				ui.sameLine(nil, 10)
				ui.textColored(metaColor, "·  " .. (art.bureau or "InterCast Wire"))
			end)

			ui.nextColumn()
		end)

		return isSelected and colors.tableSelection or (isRead and Color(12, 15, 22, 160) or colors.tableHighlight)
	end,
	onClickItem = function(self, item, key)
		selectedArticleId = item.id
		InterCast.MarkRead(item.id)
	end,
})

local function renderFilterBar()
	ui.withStyleVars({ ItemSpacing = widgetSizes.controlSpacing }, function()
		-- Row 1: Search bar + Category tabs
		local iconSize = Vector2(ui.getTextLineHeight())
		ui.icon(icons.search_lens, iconSize, colors.fontDim)
		ui.sameLine()

		local hasSearch = searchText and searchText ~= ""
		local inputWidth = 180 * rescaleVector.x
		ui.pushItemWidth(inputWidth)
		local updatedText, changed = ui.inputText("##newsSearch", searchText, "Search bulletins...", {})
		ui.popItemWidth()
		if changed then
			searchText = updatedText
			newsTable.scrollReset = true
		end

		if hasSearch then
			ui.sameLine()
			if ui.button("Clear", Vector2(widgetSizes.clearButtonWidth, 0)) then
				searchText = ""
				newsTable.scrollReset = true
			end
		end

		ui.sameLine(nil, 8)

		for _, cat in ipairs(CATEGORIES) do
			local label = cat.label
			if cat.id == "FLAGGED" then
				local flgCount = InterCast.GetFlaggedCount()
				label = string.format("! Important (%d)", flgCount)
			end

			local selected = (selectedCategory == cat.id)
			local btnVariant = selected and ui.theme.buttonColors.selected or ui.theme.buttonColors.default
			if ui.button(label .. "##CatBtn", Vector2(0, 0), btnVariant) then
				if cat.id == "ALL" then
					selectedCategory = "ALL"
					selectedWireFaction = "ALL"
					selectedArticleId = nil
					newsTable.scrollReset = true
				elseif selectedCategory ~= cat.id then
					selectedCategory = cat.id
					selectedArticleId = nil
					newsTable.scrollReset = true
				end
			end
			ui.sameLine()
		end
		ui.newLine()

		-- Row 2: Wire Tier Tabs + Faction Filter + Date Navigator Bar
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.fontDim, "WIRE:")
			ui.sameLine(nil, 4)
			for _, tDef in ipairs({ { id = "ALL", lbl = "All Wire" }, { id = "MAJOR", lbl = "Front Page" }, { id = "REGIONAL", lbl = "Regional & Local" } }) do
				local isSelT = (selectedTier == tDef.id)
				if ui.button(tDef.lbl .. "##Tier_" .. tDef.id, Vector2(0, 0), isSelT and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
					selectedTier = tDef.id
					if tDef.id == "ALL" then
						selectedWireFaction = "ALL"
						selectedThreadId = nil
						selectedThreadTitle = nil
						selectedTrendId = nil
						selectedTrendName = nil
						selectedDate = "ALL"
					end
					selectedArticleId = nil
					newsTable.scrollReset = true
				end
				ui.sameLine(nil, 4)
			end

			local filterOpts = InterCast.GetFilterOptions and InterCast.GetFilterOptions() or { factions = {} }
			local facItems = { "All Factions" }
			local curFacIdx = 0
			for i, fn in ipairs(filterOpts.factions or {}) do
				table.insert(facItems, fn)
				if fn == selectedWireFaction then curFacIdx = i end
			end
			ui.sameLine(nil, 8)
			ui.pushItemWidth(175 * rescaleVector.x)
			local chFac, newFacIdx = ui.combo("##wireFactionCombo", curFacIdx, facItems)
			ui.popItemWidth()
			if chFac then
				selectedWireFaction = (newFacIdx == 0) and "ALL" or facItems[newFacIdx + 1]
				selectedArticleId = nil
				newsTable.scrollReset = true
			end

			local hasAnyFilter = (selectedCategory ~= "ALL") or (selectedTier ~= "ALL") or (selectedWireFaction ~= "ALL")
				or (selectedThreadId ~= nil) or (selectedTrendId ~= nil)
				or (selectedDate ~= "ALL") or (searchText and searchText ~= "")
			if hasAnyFilter then
				ui.sameLine(nil, 6)
				if ui.button("Reset##wireResetAll", Vector2(0, 0), ui.theme.buttonColors.default) then
					selectedCategory = "ALL"
					selectedTier = "ALL"
					selectedWireFaction = "ALL"
					selectedThreadId = nil
					selectedThreadTitle = nil
					selectedTrendId = nil
					selectedTrendName = nil
					selectedDate = "ALL"
					searchText = ""
					selectedArticleId = nil
					newsTable.scrollReset = true
				end
			end
		end)

		if selectedThreadId or selectedTrendId then
			ui.withFont(pionillium.details, function()
				if selectedThreadId then
					ui.textColored(colors.uiPrimaryLight, "THREAD: " .. (selectedThreadTitle or selectedThreadId))
					ui.sameLine(nil, 6)
					if ui.button("x##clearThreadFilt", Vector2(0, 0), ui.theme.buttonColors.default) then
						selectedThreadId = nil
						selectedThreadTitle = nil
						newsTable.scrollReset = true
					end
				end
				if selectedTrendId then
					if selectedThreadId then ui.sameLine(nil, 10) end
					ui.textColored(colors.alertYellow, "MEGA-TREND: " .. (selectedTrendName or selectedTrendId))
					ui.sameLine(nil, 6)
					if ui.button("x##clearTrendFilt", Vector2(0, 0), ui.theme.buttonColors.default) then
						selectedTrendId = nil
						selectedTrendName = nil
						newsTable.scrollReset = true
					end
				end
			end)
		end

		-- Row 3: Transmission Date Navigator Bar
		local uniqueDates = InterCast.GetUniqueDates()
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.fontDim, "TRANSMISSION DATE:")
			ui.sameLine(nil, 6)

			local isAllDates = (selectedDate == "ALL")
			local allVariant = isAllDates and ui.theme.buttonColors.selected or ui.theme.buttonColors.default
			if ui.button("ALL DATES##DateAll", Vector2(0, 0), allVariant) then
				selectedDate = "ALL"
				newsTable.scrollReset = true
			end

			for idx, d in ipairs(uniqueDates) do
				if idx <= 6 then -- Show up to 6 most recent unique dates as quick tabs
					ui.sameLine(nil, 4)
					local isSelDate = (selectedDate == d)
					local dVariant = isSelDate and ui.theme.buttonColors.selected or ui.theme.buttonColors.default
					if ui.button(d .. "##Date" .. d, Vector2(0, 0), dVariant) then
						selectedDate = d
						newsTable.scrollReset = true
					end
				end
			end
		end)
	end)
end

local function drawPoliticalStatusView()
	local okPE, PoliticsEngine = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
	if not okPE or not PoliticsEngine or not PoliticsEngine.GetAllFactionSummaries then
		ui.textColored(colors.alertRed, "InterCast Political Status Desk offline.")
		return
	end

	local summaries = PoliticsEngine.GetAllFactionSummaries() or {}
	local curSysFac = Game.system and Game.system.faction and Game.system.faction.name
	if not selectedPolFaction then
		selectedPolFaction = curSysFac or (summaries[1] and summaries[1].name)
	end

	local panelStyleColors = {
		WindowBg = ui.theme.styleColors.panel_900 or colors.windowBackground,
		Border = ui.theme.styleColors.primary_500 or colors.windowFrame,
	}

	ui.withStyleColors(panelStyleColors, function()
		PageLayout.drawTwoPanel("PoliticsFactionList", "PoliticsFactionDossier", function()
			ui.withFont(pionillium.heading, function()
				ui.textColored(colors.white, "Galactic Governance Registry")
			end)
			ui.spacing()

			for _, fBtn in ipairs({ { id = "CURRENT", lbl = "Current System" }, { id = "MAJORS", lbl = "Major Powers" }, { id = "ALL", lbl = "All Factions" } }) do
				local sel = (polFilterMode == fBtn.id)
				if ui.button(fBtn.lbl .. "##polFilt_" .. fBtn.id, Vector2(0, 0), sel and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
					polFilterMode = fBtn.id
				end
				ui.sameLine()
			end
			ui.newLine()

			ui.pushItemWidth(220 * rescaleVector.x)
			local upd, ch = ui.inputText("##polSearch", polSearchText, "Filter factions...", {})
			ui.popItemWidth()
			if ch then polSearchText = upd end
			ui.separator()
			ui.spacing()

			ui.child("PolFactionScroll", Vector2(0, 0), nil, ui.ChildFlags { 'NavFlattened' }, function()
				local q = string.lower(polSearchText or "")
				for _, f in ipairs(summaries) do
					local passFilt = (polFilterMode == "ALL")
						or (polFilterMode == "MAJORS" and f.isMajor)
						or (polFilterMode == "CURRENT" and f.name == curSysFac)
					local passQ = (q == "") or string.find(string.lower(f.name or ""), q, 1, true)
					if passFilt and passQ then
						local isSel = (selectedPolFaction == f.name)
						local tag = isSel and "> " or "  "
						local col = isSel and colors.uiPrimaryLight or (f.isMajor and colors.alertYellow or colors.white)
						if ui.selectable(string.format("%s%s  (%s | %s)##polRow_%s", tag, f.name, f.govLabel or "?", f.publicConfidenceShort or "Civic", f.name), isSel) then
							selectedPolFaction = f.name
						end
					end
				end
			end)
		end, function()
			local st = selectedPolFaction and PoliticsEngine.GetFactionFullStatus and PoliticsEngine.GetFactionFullStatus(selectedPolFaction, Game.system)
			if not st or not st.summary then
				ui.textColored(colors.fontDim, "Select a faction on the left to inspect its 6-Layer Government Tree, Leadership, Directives, and Electoral Status.")
				return
			end

			local sum = st.summary
			ui.child("PolDossierScroll", Vector2(0, 0), nil, ui.ChildFlags { 'NavFlattened' }, function()
				ui.withFont(orbiteer.heading, function()
					ui.textColored(colors.uiPrimaryLight, string.upper(st.name) .. "  —  " .. (sum.govLabel or "Governance"))
				end)
				if st.martialLaw then
					ui.sameLine()
					ui.textColored(colors.alertRed, "  [MARTIAL SECURITY ACTIVE]")
				end
				ui.separator()
				ui.spacing()

				-- 1. Executive Leadership & Governing Body
				ui.textColored(colors.alertYellow, "1. EXECUTIVE LEADERSHIP & GOVERNING BODY")
				ui.text(string.format("Head of State: %s (Age %d, Term %d)", sum.leaderFullName or "?", sum.leaderAge or 45, sum.termNumber or 1))
				if sum.heirName then
					ui.text(string.format("Designated Heir: %s", sum.heirName))
				end
				ui.text(string.format("Active Mandate: %s  |  Ruling Bloc: %s", sum.activeMandateName or "?", sum.rulingPartyName or "?"))
				if st.seats and #st.seats > 0 and (sum.govModel == "FEDERAL_REPUBLIC" or sum.govModel == "PARLIAMENTARY" or sum.govModel == "CORPORATE" or sum.govModel == "TECHNOCRACY") then
					for _, p in ipairs(st.seats) do
						local coalTag = p.inCoalition and " [RULING]" or ""
						ui.textColored(p.inCoalition and colors.uiPrimaryLight or colors.fontDim,
							string.format("  • %s: %d/100%s  (%s)", p.name, p.seats or 0, coalTag, p.focus or ""))
					end
					if st.inst and st.inst.gridlock then
						ui.textColored(colors.alertRed, "  ! Legislative Gridlock: Executive lacks a working majority.")
					end
				elseif sum.institutionalSummary then
					ui.textColored(colors.fontDim, "  Governing Institution: " .. sum.institutionalSummary)
				end
				ui.spacing()

				-- 2. Active Public Pledges & Initiatives
				ui.textColored(colors.alertYellow, "2. ACTIVE PUBLIC PLEDGES & INITIATIVES")
				if st.activeArcs and #st.activeArcs > 0 then
					for _, arc in ipairs(st.activeArcs) do
						local stBadge = "[Announced]"
						local stCol = colors.uiPrimaryLight
						if arc.stage == "ENACTED" then
							stBadge = (arc.branch == "COMPROMISED") and "[Compromise Enacted]" or "[Enacted]"
							stCol = colors.econProfit
						elseif arc.stage == "MID_TERM_FRICTION" then
							if arc.branch == "SUPPLY_RELIEF" then
								stBadge = "[Gaining Momentum]"
								stCol = colors.econProfit
							elseif arc.branch == "WHISTLEBLOWER_LEAK" then
								stBadge = "[Under Scrutiny]"
								stCol = colors.alertRed
							else
								stBadge = "[Facing Pushback]"
								stCol = colors.alertYellow
							end
						elseif arc.stage == "RESOLVED" then
							if arc.branch == "FULFILLED" then
								stBadge = "[Delivered]"
								stCol = colors.econProfit
							elseif arc.branch == "REPEALED" or arc.branch == "BLOCKED" or arc.branch == "SCANDAL_COLLAPSE" then
								stBadge = "[" .. (arc.branch == "REPEALED" and "Repealed" or (arc.branch == "BLOCKED" and "Blocked" or "Collapsed")) .. "]"
								stCol = colors.alertRed
							else
								stBadge = "[Stalled]"
								stCol = colors.alertYellow
							end
						end
						ui.textColored(stCol, string.format("  • %s  %s", arc.promiseName or "Civic Initiative", stBadge))
						if arc.benefitDesc or arc.tradeOffDesc then
							ui.withFont(pionillium.details, function()
								ui.textWrapped(string.format("      Goal: %s  |  Trade-off: %s", arc.benefitDesc or "Regional relief", arc.tradeOffDesc or "Policy adjustment"))
								if (arc.playerBoost or 0) >= 10 then
									ui.textColored(colors.econProfit, "      Independent pilot deliveries and patrols are visibly bolstering this initiative.")
								end
							end)
						end
					end
				else
					ui.textColored(colors.fontDim, "  No active public policy pledges currently underway.")
				end
				if st.directives and #st.directives > 0 then
					for _, d in ipairs(st.directives) do
						local col = (d.status == "DELIVERED" and colors.econProfit)
							or ((d.status == "BLOCKED" or d.status == "FAILED") and colors.alertRed)
							or colors.uiPrimaryLight
						local tgt = d.targetName and (" -> " .. d.targetName) or ""
						ui.textColored(col, string.format("  • Charter [%s]: %s%s", d.status, d.name or d.id, tgt))
					end
				end
				ui.spacing()

				-- 3. Posted Pilot Law & Regulatory Policy
				ui.textColored(colors.alertYellow, "3. POSTED PILOT LAW & REGULATORY POLICY")
				local pl = st.pilotLaw or {}
				local dockMult = pl.dockingFeeMult or 1.0
				local dockLabel = (dockMult > 1.05 or dockMult < 0.95) and string.format("%.1fx Standard", dockMult) or "Standard"
				local bountyMult = pl.bountyMult or 1.0
				local bountyPct = math.floor((bountyMult - 1.0) * 100 + 0.5)
				local bountyLabel = (math.abs(bountyPct) >= 5) and string.format("%+d%%", bountyPct) or "Standard"
				ui.text(string.format("  Tax Rate Delta: %+.1f%%  |  Docking Fees: %s  |  Wanted Bounties: %s  |  Customs: %s",
					pl.taxDeltaPct or 0, dockLabel, bountyLabel, pl.contrabandMode or "NORMAL"))
				if pl.commodityPolicies and #pl.commodityPolicies > 0 then
					ui.textColored(colors.uiPrimaryLight, "  Active Price Directives: " .. table.concat(pl.commodityPolicies, ", "))
				end
				if st.pendingPolicies and #st.pendingPolicies > 0 then
					for _, pp in ipairs(st.pendingPolicies) do
						ui.textColored(colors.alertYellow, string.format("  • [7-Day Grace] %s takes effect in %d days", pp.reason or pp.kind, pp.daysLeft or 1))
					end
				end
				ui.spacing()

				-- 4. Public Confidence, Civic Climate & Opposition Watch
				ui.textColored(colors.alertYellow, "4. PUBLIC CONFIDENCE, CIVIC CLIMATE & OPPOSITION WATCH")
				ui.text("  " .. (st.publicConfidenceLine or sum.publicConfidenceLine or "Public Confidence: Stable"))
				if st.civicClimate then
					ui.textWrapped("  " .. st.civicClimate)
				end
				if st.oppositionWatch and st.oppositionWatch.blurb then
					ui.spacing()
					ui.child("OppWatchBox", Vector2(0, 0), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY', 'NavFlattened' }, function()
						local oppHdr = st.oppositionWatch.rivalName
							and string.format("OPPOSITION WATCH — %s%s", st.oppositionWatch.rivalName, st.oppositionWatch.rivalParty and (" (" .. st.oppositionWatch.rivalParty .. ")") or "")
							or "OPPOSITION WATCH"
						ui.textColored(colors.alertYellow, oppHdr)
						ui.withFont(pionillium.details, function()
							ui.textWrapped(st.oppositionWatch.blurb)
						end)
					end)
				end
				ui.spacing()

				-- 5. Regional Officials & Electoral Calendar
				ui.textColored(colors.alertYellow, "5. REGIONAL OFFICIALS & ELECTORAL CALENDAR")
				local ly = st.layers or {}
				ui.text(string.format("  Jurisdiction: %s", st.parentFaction and (st.parentFaction .. " -> " .. st.name) or st.name))
				if ly.systemRep then ui.text("  System Official: " .. ly.systemRep.fullTitleName) end
				if ly.planetCouncil then ui.text("  Planetary Council: " .. ly.planetCouncil.fullTitleName) end
				if ly.portDirector then ui.text("  Port Authority: " .. ly.portDirector.fullTitleName) end
				if st.activeElection then
					ui.textColored(colors.econProfit, string.format("  EARLY & MAIL-IN VOTING OPEN (%d days left) — Cast ballot in Station Lobby -> Civic / Ballot.", st.activeElection.daysLeft or 1))
				elseif sum.nextEventDays then
					ui.text(string.format("  Next Cycle (%s): %d days", sum.nextEventLabel or "Cycle", sum.nextEventDays))
				end
				if st.lastElection then
					local le = st.lastElection
					ui.text(string.format("  Last Result: %s (%s) on %s | Turnout %.0f%% (Baseline %.0f%%)",
						le.winnerName or "?", le.winnerParty or "?", le.platformName or "?",
						(le.actualTurnout or 0.35) * 100, (le.baselineTurnout or 0.35) * 100))
					for _, ref in ipairs(le.referendums or {}) do
						local flipStr = ref.flippedByTurnout and " [FLIPPED BY TURNOUT SURGE]" or ""
						ui.textColored(ref.flippedByTurnout and colors.alertYellow or colors.fontDim,
							string.format("    · %s: %s (%.1f%% Yes)%s", ref.name, ref.passed and "PASSED" or "DEFEATED", ref.yesPct or 50, flipStr))
					end
				end
				ui.spacing()

				-- 6. Recent Press Clippings
				ui.textColored(colors.alertYellow, "6. RECENT PRESS CLIPPINGS")
				local clippings = InterCast.GetArticles("ALL", { faction = st.name }) or {}
				if #clippings == 0 then
					ui.textColored(colors.fontDim, "  No recent InterCast dispatches archived for this faction.")
				else
					for idx, clip in ipairs(clippings) do
						if idx <= 7 then
							local tierTag = (clip.tier == "REGIONAL") and "REG" or "FP"
							local clipLabel = string.format("  [%s] [%s] %s##clip_%s", clip.date or "?", tierTag, clip.headline or "Dispatch", tostring(clip.id or idx))
							if ui.selectable(clipLabel, false) then
								activeInterCastTab = "WIRE"
								selectedCategory = "ALL"
								selectedTier = "ALL"
								selectedWireFaction = st.name
								selectedDate = "ALL"
								searchText = ""
								selectedArticleId = clip.id
								newsTable.scrollReset = true
							end
						end
					end
				end
			end)
		end)
	end)
end

local function drawWireDispatchesView()
	-- Fetch and filter articles
		local allArticles = InterCast.GetArticles(selectedCategory == "FLAGGED" and "ALL" or selectedCategory, {
			tier = selectedTier,
			faction = (selectedWireFaction ~= "ALL") and selectedWireFaction or nil,
			threadId = selectedThreadId,
			trendId = selectedTrendId,
		})
		local filteredArticles = {}
		local query = searchText and string.lower(searchText) or ""
		for _, art in ipairs(allArticles) do
			local matchesCat = true
			if selectedCategory == "FLAGGED" then
				matchesCat = InterCast.IsFlagged(art.id)
			end

			local matchesDate = true
			if selectedDate ~= "ALL" then
				matchesDate = (art.date == selectedDate)
			end

			local matchesQuery = (query == "")
				or string.find(string.lower(art.headline or ""), query, 1, true)
				or string.find(string.lower(art.summary or ""), query, 1, true)
				or string.find(string.lower(art.bureau or ""), query, 1, true)
				or string.find(string.lower(art.system or ""), query, 1, true)
				or string.find(string.lower(art.factionName or ""), query, 1, true)
				or string.find(string.lower(art.leaderName or ""), query, 1, true)

			if matchesCat and matchesDate and matchesQuery then
				table.insert(filteredArticles, art)
			end
		end

		-- Default selection
		if #filteredArticles > 0 then
			local found = false
			for _, art in ipairs(filteredArticles) do
				if art.id == selectedArticleId then
					found = true
					break
				end
			end
			if not found then
				selectedArticleId = filteredArticles[1].id
			end
		else
			selectedArticleId = nil
		end

		local activeArticle = nil
		for _, art in ipairs(filteredArticles) do
			if art.id == selectedArticleId then
				activeArticle = art
				break
			end
		end

		if activeArticle then
			InterCast.MarkRead(activeArticle.id)
		end

		updateFace(activeArticle)

		local panelStyleColors = {
			WindowBg = ui.theme.styleColors.panel_900 or colors.windowBackground,
			Border = ui.theme.styleColors.primary_500 or colors.windowFrame,
		}

		ui.withStyleColors(panelStyleColors, function()
			PageLayout.drawTwoPanel("NewsListLeft", "NewsDetailsComms", function()
				local screenPos = ui.getCursorScreenPos()
				local font = pionillium.heading
				local frameSize = font.size + widgetSizes.itemSpacing.y * 2
				local iconSize = frameSize - 4
				local iconBg = ui.theme.buttonColors.selected.normal
				local titleBg = ui.theme.styleColors.panel_900 or colors.windowBackground
				local outlineCol = ui.theme.styleColors.primary_500 or colors.windowFrame

				ui.addRectFilled(screenPos, screenPos + Vector2(ui.getContentRegion().x, frameSize), titleBg, 0, ui.RoundCornersNone)
				ui.addRectFilled(screenPos, screenPos + Vector2(frameSize), iconBg, 0, ui.RoundCornersNone)
				ui.addRect(screenPos, screenPos + Vector2(ui.getContentRegion().x, frameSize), outlineCol, 0, ui.RoundCornersNone, 1.0)

				local iconPos = screenPos + Vector2(2, 2)
				ui.addIconSimple(iconPos, icons.bbs or icons.comms, Vector2(iconSize), colors.white)

				ui.withFont(font, function()
					ui.dummy(Vector2(frameSize))
					ui.sameLine()
					ui.alignTextToLineHeight()
					ui.textColored(colors.white, "Wire Dispatches")
				end)
				ui.spacing()
				ui.separator()
				ui.spacing()

				renderFilterBar()
				ui.spacing()
				newsTable.style.size = Vector2(ui.getContentRegion().x, 0)
				newsTable.items = filteredArticles
				newsTable.selectedItem = activeArticle
				newsTable:render()
			end, function()
				local screenPos = ui.getCursorScreenPos()
				local font = pionillium.heading
				local frameSize = font.size + widgetSizes.itemSpacing.y * 2
				local iconSize = frameSize - 4
				local iconBg = ui.theme.buttonColors.selected.normal
				local titleBg = ui.theme.styleColors.panel_900 or colors.windowBackground
				local outlineCol = ui.theme.styleColors.primary_500 or colors.windowFrame

				ui.addRectFilled(screenPos, screenPos + Vector2(ui.getContentRegion().x, frameSize), titleBg, 0, ui.RoundCornersNone)
				ui.addRectFilled(screenPos, screenPos + Vector2(frameSize), iconBg, 0, ui.RoundCornersNone)
				ui.addRect(screenPos, screenPos + Vector2(ui.getContentRegion().x, frameSize), outlineCol, 0, ui.RoundCornersNone, 1.0)

				local iconPos = screenPos + Vector2(2, 2)
				ui.addIconSimple(iconPos, icons.comms, Vector2(iconSize), colors.white)

				if not activeArticle then
					ui.withFont(font, function()
						ui.dummy(Vector2(frameSize))
						ui.sameLine()
						ui.alignTextToLineHeight()
						ui.textColored(colors.white, "InterCast Wire Service Standby")
					end)
					ui.spacing()
					ui.separator()
					ui.spacing()
					ui.textColored(colors.fontDim, "Select a news bulletin from the left dispatch ledger to read the full report.")
					return
				end

				-- Top Comms header line
				ui.withFont(font, function()
					ui.dummy(Vector2(frameSize))
					ui.sameLine()
					ui.alignTextToLineHeight()
					ui.textColored(colors.white, string.format("INTERCAST WIRE SERVICE   ·   [%s BULLETIN]", activeArticle.category))
					if activeArticle.urgent then
						ui.sameLine()
						ui.textColored(colors.alertRed, "·  [FLASH]")
					end

					local rightText = "SUB-SPACE RELAY   ·   " .. activeArticle.date .. (activeArticle.timeStr and (" " .. activeArticle.timeStr) or "")
					local avail = ui.getContentRegion().x
					local rightW = ui.calcTextSize(rightText).x
					if avail > rightW + frameSize + 10 then
						ui.sameLine(avail - rightW)
						ui.textColored(colors.fontDim, rightText)
					end
				end)

				ui.spacing()
				ui.separator()
				ui.spacing()

				-- Reader Body & Face layout
				local availableRegion = ui.getContentRegion()
				local faceWidth = math.min(widgetSizes.faceSize.x, availableRegion.x * 0.36)
				local textWidth = availableRegion.x - faceWidth - widgetSizes.itemSpacing.x

				ui.child("NewsArticleText", Vector2(textWidth, 0), function()
					-- Metadata line + Map / Filter action chips
					ui.withFont(pionillium.details, function()
						local dtHdr = activeArticle.date .. (activeArticle.timeStr and (" " .. activeArticle.timeStr) or "")
						ui.textColored(colors.fontDim, string.format("TRANSMISSION DATE: %s   |   ORIGIN: %s", dtHdr, formatSystemWithDistance(activeArticle)))
						if activeArticle.isIndependent then
							ui.textColored(Color(145, 225, 200, 235), string.format("INDEPENDENT DISPATCH: %s (%s)   |   WIRE: %s",
								activeArticle.agencyName or activeArticle.byline or "Freelance Correspondent",
								activeArticle.agencyStation or activeArticle.system or "Subspace",
								(activeArticle.tier == "REGIONAL") and "REGIONAL & LOCAL" or "FRONT PAGE"))
						else
							ui.textColored(colors.fontDim, string.format("PUBLISHED BY: %s   |   WIRE: %s",
								activeArticle.bureau or activeArticle.agencyName or "InterCast Wire",
								(activeArticle.tier == "REGIONAL") and "REGIONAL & LOCAL" or "FRONT PAGE"))
						end
						if activeArticle.byline then
							ui.textColored(colors.fontDim, "BY " .. string.upper(activeArticle.byline))
						end
						if activeArticle.isIndependent and activeArticle.normalBeat then
							ui.textColored(Color(145, 225, 200, 215), "Independent Contributor — Usually covers " .. activeArticle.normalBeat)
						end

						local navPath = resolveArticleSystemPath(activeArticle)
						local hasChips = (navPath ~= nil) or (activeArticle.factionName and activeArticle.factionName ~= "") or (activeArticle.leaderName and activeArticle.leaderName ~= "")
							or (activeArticle.threadId ~= nil) or (activeArticle.trendId ~= nil)
						if hasChips then
							ui.spacing()
							if navPath then
								if ui.button("Locate on Map##locMapBtn", Vector2(0, 0), ui.theme.buttonColors.default) then
									local okOv, SectorMapOverlays = pcall(require, 'pigui.modules.sector-map-overlays')
									if okOv and SectorMapOverlays and SectorMapOverlays.EnsureNewsDotsVisible then
										SectorMapOverlays.EnsureNewsDotsVisible(activeArticle.category)
									end
									if Game.sectorView and Game.sectorView.SwitchToPath then
										Game.SetView("SectorView")
										Game.sectorView:SwitchToPath(navPath)
									end
								end
								ui.sameLine(nil, 6)
							end
							if activeArticle.factionName and activeArticle.factionName ~= "" then
								if ui.button("Faction: " .. activeArticle.factionName .. "##facChipBtn", Vector2(0, 0), ui.theme.buttonColors.default) then
									selectedWireFaction = activeArticle.factionName
									newsTable.scrollReset = true
								end
								ui.sameLine(nil, 6)
								if ui.button("Faction Dossier##facDossierBtn", Vector2(0, 0), ui.theme.buttonColors.default) then
									selectedPolFaction = activeArticle.factionName
									activeInterCastTab = "POLITICS"
								end
								ui.sameLine(nil, 6)
							end
							if activeArticle.leaderName and activeArticle.leaderName ~= "" then
								if ui.button("Figure: " .. activeArticle.leaderName .. "##ldrChipBtn", Vector2(0, 0), ui.theme.buttonColors.default) then
									searchText = activeArticle.leaderName
									newsTable.scrollReset = true
								end
								ui.sameLine(nil, 6)
							end
							if activeArticle.threadId and activeArticle.threadId ~= "" then
								if ui.button("Thread: " .. (activeArticle.threadTitle or activeArticle.threadId) .. "##thrChipBtn", Vector2(0, 0), ui.theme.buttonColors.default) then
									selectedThreadId = activeArticle.threadId
									selectedThreadTitle = activeArticle.threadTitle
									newsTable.scrollReset = true
								end
								ui.sameLine(nil, 6)
							end
							if activeArticle.trendId and activeArticle.trendId ~= "" then
								if ui.button("Trend: " .. (activeArticle.trendName or activeArticle.trendId) .. "##trdChipBtn", Vector2(0, 0), ui.theme.buttonColors.default) then
									selectedTrendId = activeArticle.trendId
									selectedTrendName = activeArticle.trendName
									newsTable.scrollReset = true
								end
							end
							ui.newLine()
						end
					end)

					ui.spacing()
					ui.separator()
					ui.spacing()

					-- Headline with compact '!' Flag Toggle Button
					local isFlagged = InterCast.IsFlagged(activeArticle.id)
					local flagTooltip = isFlagged and "Flagged as important — Click to unmark" or "Mark important"
					local flagBtnStyle = isFlagged
						and {
							Button = Color(255, 190, 30, 220),
							ButtonHovered = Color(255, 205, 60, 240),
							ButtonActive = Color(220, 160, 20, 255),
							Text = colors.black
						}
						or {
							Button = Color(35, 42, 58, 200),
							ButtonHovered = Color(55, 65, 88, 220),
							ButtonActive = Color(25, 30, 42, 240),
							Text = colors.fontDim
						}

					ui.withStyleColors(flagBtnStyle, function()
						if ui.button("!##detailFlagBtn", Vector2(24, 24), nil, flagTooltip) then
							InterCast.ToggleFlagged(activeArticle.id)
						end
					end)
					ui.sameLine(0, widgetSizes.itemSpacing.x)
					ui.withFont(orbiteer.heading, function()
						ui.textWrapped(activeArticle.headline)
					end)

					ui.spacing()
					ui.separator()
					ui.spacing()

					-- Summary Lead
					ui.withFont(pionillium.heading, function()
						ui.withStyleColors({ Text = colors.uiPrimaryLight }, function()
							ui.textWrapped(activeArticle.summary or "")
						end)
					end)

					ui.spacing()
					ui.separator()
					ui.spacing()

					-- Full Body Text
					ui.withFont(pionillium.body, function()
						ui.textWrapped(activeArticle.body)
					end)

					-- Regional Commodity & Tax Impact Advisory Card if this system has an active crisis
					local okMacro, MacroEngine = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
					if okMacro and MacroEngine and MacroEngine.GetPendingCatchupDays and MacroEngine.FlushPendingSimulation then
						if MacroEngine.GetPendingCatchupDays() > 0.1 then
							MacroEngine.FlushPendingSimulation()
						end
					end
					local sysCrisis = okMacro and MacroEngine and MacroEngine.GetCrisisForSystem(activeArticle.system)
					if sysCrisis then
						ui.spacing()
						ui.spacing()
						ui.child("CrisisEconCard", Vector2(textWidth, 0), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY', 'NavFlattened' }, function()
							ui.textColored(colors.alertYellow, string.format("CURRENT SYSTEM MARKET & TRANSIT BULLETIN — %s SYSTEM:", string.upper(activeArticle.system)))
							ui.separator()
							local commFx = MacroEngine.GetCommodityEffectsForCrisis and MacroEngine.GetCommodityEffectsForCrisis(sysCrisis) or {}
							local taxFx = MacroEngine.GetTaxEffectForCrisis and MacroEngine.GetTaxEffectForCrisis(sysCrisis) or nil
							local piracyFx = MacroEngine.GetPiracyEffectForCrisis and MacroEngine.GetPiracyEffectForCrisis(sysCrisis) or nil
							local hasAny = false
							for _, cf in ipairs(commFx) do
								hasAny = true
								ui.textWrapped(string.format("· %s: %s", cf.label or "Commodities", cf.note or ""))
							end
							if taxFx and taxFx.note then
								hasAny = true
								ui.textWrapped("· System Tax Authority: " .. taxFx.note)
							end
							if piracyFx and piracyFx.note then
								hasAny = true
								ui.textWrapped("· Security & Transit Risk: " .. piracyFx.note)
							end
							if not hasAny then
								ui.textWrapped("· Regional port authorities report heightened operational monitoring across the system.")
							end
						end)
					end

					-- Hidden Debug Details Overlay (toggled from Debug Screen -> News & Galaxy Sim)
					local okDbg, DebugGalaxySim = pcall(require, 'modules.Debug.DebugGalaxySim')
					if okDbg and DebugGalaxySim and DebugGalaxySim.flags and DebugGalaxySim.flags.showNewsEffects then
						local fx = InterCast.GetArticleDebugEffects and InterCast.GetArticleDebugEffects(activeArticle)
						if fx then
							ui.spacing()
							ui.child("NewsDebugEffectsCard", Vector2(textWidth, 0), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY', 'NavFlattened' }, function()
								ui.textColored(colors.alertYellow, "[DEBUG] HIDDEN GALAXY & STOCK EFFECTS")
								ui.separator()
								ui.textColored(colors.fontDim, "Dispatch Source: " .. tostring(fx.source or "InterCast Wire"))
								if fx.crisis then
									ui.textColored(colors.uiPrimaryLight, string.format("Linked Crisis: %s in %s | Stage %d | Progress %.1f%% (+%.1f%%/day)",
										fx.crisis.type or "?", fx.crisis.system or "?", fx.crisis.severity or 1, fx.crisis.progress or 0, fx.crisis.progressRate or 0))
								end
								local hasAny = false
								if fx.stocks and #fx.stocks > 0 then
									hasAny = true
									ui.textColored(colors.white, "Affected Stocks:")
									for _, sf in ipairs(fx.stocks) do
										local dPct = sf.dailyDriftPct or 0
										local iPct = sf.instantPct or 0
										local col = ((dPct + iPct) >= 0) and colors.econProfit or colors.econLoss
										ui.textColored(col, string.format("  • %s (%s): Now %.2f Cr (Base %.2f) | %s",
											sf.ticker, sf.name or "", sf.currentPrice or 0, sf.basePrice or 0, sf.note or string.format("%+.2f%%/day", dPct)))
									end
								end
								if fx.commodities and #fx.commodities > 0 then
									hasAny = true
									ui.textColored(colors.white, "Affected Commodities:")
									for _, cf in ipairs(fx.commodities) do
										ui.textWrapped(string.format("  • %s: Buy %.2fx / Sell %.2fx (%s)",
											cf.label or "Commodities", cf.buyMult or 1.0, cf.sellMult or 1.0, cf.note or ""))
									end
								end
								if fx.tax then
									hasAny = true
									ui.textColored(colors.alertYellow, "Tax Modifier: " .. (fx.tax.note or string.format("%+.1f%%", fx.tax.rateDeltaPct or 0)))
								end
								if fx.piracy then
									hasAny = true
									ui.textColored(colors.alertRed, "Piracy / Security Modifier: " .. (fx.piracy.note or string.format("%+.1f%%", fx.piracy.threatDeltaPct or 0)))
								end
								if not hasAny and not fx.crisis then
									ui.textColored(colors.fontDim, "No mechanical modifiers (atmospheric wire dispatch).")
								end
							end)
						end
					end

					if activeArticle.threadId and InterCast.GetThreadArticles then
						local threadArts = InterCast.GetThreadArticles(activeArticle.threadId)
						if threadArts and #threadArts >= 2 then
							ui.spacing()
							ui.child("StoryThreadBox", Vector2(textWidth, 0), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY', 'NavFlattened' }, function()
								ui.textColored(colors.uiPrimaryLight, "EARLIER & RELATED COVERAGE IN THIS STORY:")
								ui.separator()
								ui.withFont(pionillium.details, function()
									for bIdx, bArt in ipairs(threadArts) do
										local isCur = (bArt.id == activeArticle.id)
										local tag = isCur and " (Reading)" or ""
										local outlet = bArt.agencyName or bArt.bureau or "InterCast"
										local rowTxt = string.format("%d. [%s] [%s] %s%s##thrBeat_%s", bIdx, bArt.date or "?", outlet, bArt.headline or "Dispatch", tag, tostring(bArt.id or bIdx))
										if ui.selectable(rowTxt, isCur) and not isCur then
											selectedArticleId = bArt.id
										end
									end
								end)
							end)
						end
					end

					ui.spacing()
					ui.spacing()
					ui.separator()
					ui.spacing()

					-- InterCast Broadcast Covenant Notice
					ui.withFont(pionillium.details, function()
						ui.textColored(colors.fontDim, "INTERCAST BROADCAST COVENANT:")
						ui.textWrapped("InterCast wire transmissions are broadcast continuously across sub-space transponder relays. Commercial pilots may monitor regional dispatches in-flight via the cockpit telemetry ticker.")
					end)
				end)

				ui.sameLine(0, widgetSizes.itemSpacing.x)

				-- Correspondent Face / Organisation Badge
				ui.child("NewsFaceCol", Vector2(faceWidth, 0), ui.WindowFlags { 'NoNav' }, function()
					if face then
						face:render()
					end
				end)
			end)
		end)
end

local function drawInterCastNews()
	ui.withFont(pionillium.heading, function()
		if ui.button("Wire Dispatches##icTabWire", Vector2(0, 0), activeInterCastTab == "WIRE" and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
			activeInterCastTab = "WIRE"
		end
		ui.sameLine(nil, 6)
		if ui.button("Political Status##icTabPol", Vector2(0, 0), activeInterCastTab == "POLITICS" and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
			activeInterCastTab = "POLITICS"
		end
	end)
	ui.separator()
	ui.spacing()
	ui.withFont(pionillium.body, function()
		if activeInterCastTab == "POLITICS" then
			drawPoliticalStatusView()
		else
			drawWireDispatchesView()
		end
	end)
end

StationView:registerView({
	id = "interCast",
	name = "InterCast News",
	icon = icons.comms or icons.bbs,
	securityMode = "signature",
	tabAlign = "right",
	showView = true,
	draw = drawInterCastNews,
	refresh = function(self)
		local station = Game.player and Game.player:GetDockedWith()
		if station then
			updateFace()
		end
	end,
	debugReload = function()
		package.reimport('pigui.libs.table')
		package.reimport()
	end
})
