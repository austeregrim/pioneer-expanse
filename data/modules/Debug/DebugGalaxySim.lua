-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Engine    = require 'Engine'
local Game      = require 'Game'
local ui        = require 'pigui'
local debugView = require 'pigui.views.debug'

local colors = ui.theme.colors
local icons  = ui.theme.icons
local Vector2 = _G.Vector2

local DebugGalaxySim = {
	flags = {
		showNewsEffects  = false,
		showStockDrivers = false,
		showFleetDebug   = false,
		expandAllDrivers = true,
		onlyStocksWithDrivers = false,
		showEmergencyJumpReticle = false,
		politicsMajorOnly = false,
	},
	selectedCrisisIdx = 0,
	selectedPolFactionIdx = 0,
	spawnStatusMsg = nil,
	politicsStatusMsg = nil,
	politicsCache = { lastRefresh = -1, allPol = {}, upcomingEvs = {}, strainCount = 0 },
	crisisCategoryFilter = "ALL",
}

local function drawButtonGrid(buttons, btnHeight)
	if not buttons or #buttons == 0 then return end
	local availW = math.max(180, ui.getContentRegion().x)
	local spacing = 6
	local usedW = 0
	for i, b in ipairs(buttons) do
		local lblW = ui.calcTextSize(b.label).x + 20
		local w = math.min(availW, math.max(b.minW or 120, lblW))
		if i > 1 then
			if (usedW + spacing + w) <= availW then
				ui.sameLine(0, spacing)
				usedW = usedW + spacing + w
			else
				usedW = w
			end
		else
			usedW = w
		end
		if ui.button(b.label, Vector2(w, btnHeight or 0)) then
			if b.onClick then b.onClick() end
		end
	end
end

local function drawDebugGalaxySim()
	ui.textColored(colors.uiPrimaryLight, "GALAXY, NEWS & STOCK SIMULATION DEBUGGER")
	ui.separator()
	ui.spacing()

	-- 1. Toggleable Hidden-Detail Overlays
	ui.textColored(colors.alertYellow, "In-Game Hidden Debug Overlays:")
	local changedNews, valNews = ui.checkbox("Show Hidden News Effects in InterCast (Stocks, Commodities, Tax, Piracy)", DebugGalaxySim.flags.showNewsEffects)
	if changedNews then DebugGalaxySim.flags.showNewsEffects = valNews end

	local changedStock, valStock = ui.checkbox("Show Stock Price Driver Breakdown in Stock Exchange", DebugGalaxySim.flags.showStockDrivers)
	if changedStock then DebugGalaxySim.flags.showStockDrivers = valStock end

	local changedFleet, valFleet = ui.checkbox("Show Fleet Market Saturation Details in Fleet Command", DebugGalaxySim.flags.showFleetDebug)
	if changedFleet then DebugGalaxySim.flags.showFleetDebug = valFleet end

	local showAllShips = Engine.GetDebugShowAllShips and Engine.GetDebugShowAllShips() or false
	local changedShips, valShips = ui.checkbox("Show All Ships as Targets (Invisible ships shown in italics)", showAllShips)
	if changedShips and Engine.SetDebugShowAllShips then
		Engine.SetDebugShowAllShips(valShips)
	end

	local inspectorEnabled = Game.IsPlanetInspectorEnabled and Game.IsPlanetInspectorEnabled() or false
	local changedInspector, valInspector = ui.checkbox("Enable Planet Inspector (System Map)", inspectorEnabled)
	if changedInspector and Game.SetPlanetInspectorEnabled then
		Game.SetPlanetInspectorEnabled(valInspector)
	end

	local changedEmergReticle, valEmergReticle = ui.checkbox("Show Emergency Hyperjump Aim-Lock Reticle", DebugGalaxySim.flags.showEmergencyJumpReticle)
	if changedEmergReticle then DebugGalaxySim.flags.showEmergencyJumpReticle = valEmergReticle end

	ui.spacing()
	local okInterCast, InterCast = pcall(require, 'modules.InterCast.InterCast')
	local okMacro, MacroEngine = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
	local okStock, StockExchange = pcall(require, 'modules.Economy.StockExchange')
	local okFleet, PlayerFleet = pcall(require, 'modules.PlayerFleet.PlayerFleet')

	-- 2. Quick Actions
	local topBtns = {}
	if okInterCast and InterCast and InterCast.ForceGenerateBatch then
		table.insert(topBtns, {
			label = "Generate +15 Wire Articles",
			minW = 195,
			onClick = function()
				local gen, maj, reg = InterCast.ForceGenerateBatch(15)
				DebugGalaxySim.spawnStatusMsg = string.format("Generated %d wire articles (%d Front Page, %d Regional).",
					tonumber(gen) or 0, tonumber(maj) or 0, tonumber(reg) or 0)
			end
		})
	end
	if okMacro and MacroEngine and MacroEngine.AdvanceMacroTick then
		table.insert(topBtns, {
			label = "Advance Macro Tick (+1 Day)",
			minW = 205,
			onClick = function()
				if MacroEngine.FlushPendingSimulation then
					MacroEngine.FlushPendingSimulation()
				end
				MacroEngine.AdvanceMacroTick(1.0)
			end
		})
	end
	drawButtonGrid(topBtns)

	if okMacro and MacroEngine and MacroEngine.GetPendingCatchupDays then
		local pendingDays = MacroEngine.GetPendingCatchupDays()
		ui.spacing()
		if pendingDays > 0.02 then
			ui.textColored(colors.alertYellow, string.format("Macro Sim Clock: Catching up (%.2f days pending)", pendingDays))
			if MacroEngine.FlushPendingSimulation then
				ui.sameLine()
				if ui.button("Flush Macro Catch-up", Vector2(180, 0)) then
					MacroEngine.FlushPendingSimulation()
				end
			end
		else
			ui.textColored(colors.econProfit, "Macro Sim Clock: Synced with Game Time")
		end
	end

	ui.spacing()
	ui.separator()
	ui.spacing()

	-- 2b. Game Loop Performance & Spike Profiler (High-Speed Diagnostics)
	local okProf, LoopProfiler = pcall(require, 'LoopProfiler')
	if okProf and LoopProfiler and LoopProfiler.GetStats then
		local spikes = LoopProfiler.GetSpikes() or {}
		local profHeader = string.format("Game Loop Performance & Spike Profiler (%d spikes >= 8ms)##dbg_loop_prof", #spikes)
		if ui.collapsingHeader(profHeader) then
			if ui.button("Reset Profiler##dbg_prof_reset", Vector2(140, 0)) then
				LoopProfiler.Reset()
			end
			ui.sameLine()
			local curAccel = (Game.GetTimeAcceleration and Game.GetTimeAcceleration()) or "1x"
			ui.textColored(colors.fontDim, "Current Time Accel: " .. tostring(curAccel))

			local pStats = LoopProfiler.GetStats() or {}
			if #pStats > 0 and ui.beginTable("##DbgLoopProfTable", 5) then
				ui.tableSetupColumn("Loop", { "WidthStretch" })
				ui.tableSetupColumn("Calls", { "WidthFixed" })
				ui.tableSetupColumn("Last (ms)", { "WidthFixed" })
				ui.tableSetupColumn("Max (ms)", { "WidthFixed" })
				ui.tableSetupColumn("Avg (ms)", { "WidthFixed" })
				ui.tableHeadersRow()
				for _, s in ipairs(pStats) do
					ui.tableNextRow()
					ui.tableNextColumn()
					ui.text(s.label)
					ui.tableNextColumn()
					ui.text(tostring(s.calls))
					ui.tableNextColumn()
					ui.text(string.format("%.2f", s.lastMs or 0))
					ui.tableNextColumn()
					local maxCol = ((s.maxMs or 0) >= 16.0 and colors.alertRed) or (((s.maxMs or 0) >= 8.0 and colors.alertYellow) or colors.econProfit)
					ui.textColored(maxCol, string.format("%.2f", s.maxMs or 0))
					ui.tableNextColumn()
					ui.text(string.format("%.2f", s.avgMs or 0))
				end
				ui.endTable()
			else
				ui.textColored(colors.fontDim, "No profiled loop calls recorded yet.")
			end

			if #spikes > 0 then
				ui.spacing()
				ui.textColored(colors.alertYellow, "Recent Frame Spikes (>= 8.0 ms):")
				for i = 1, math.min(12, #spikes) do
					local sp = spikes[i]
					local col = (sp.ms >= 16.0) and colors.alertRed or colors.alertYellow
					ui.textColored(col, string.format("  • %.1f ms | %s [%s]%s",
						sp.ms, sp.label, sp.accel or "1x",
						(sp.detail and sp.detail ~= "") and (" — " .. sp.detail) or ""))
				end
			end
		end
		ui.spacing()
		ui.separator()
		ui.spacing()
	end

	-- 3. Active Macro Crises & Exact Effects
	local crises = (okMacro and MacroEngine and MacroEngine.GetActiveCrises) and MacroEngine.GetActiveCrises() or {}
	local targetCrises = (okMacro and MacroEngine and MacroEngine.GetTargetGalaxyCrises) and MacroEngine.GetTargetGalaxyCrises() or 50
	local crisisTypes = (okMacro and MacroEngine and MacroEngine.GetCrisisTypes) and MacroEngine.GetCrisisTypes() or {}
	local distinctTypes = {}
	local distinctCount = 0
	for _, c in ipairs(crises) do
		if c.type and not distinctTypes[c.type] then
			distinctTypes[c.type] = true
			distinctCount = distinctCount + 1
		end
	end
	local crisesHeader = (#crisisTypes > 0)
		and string.format("Active Macro Crises (%d / %d target | %d/%d crisis types)##dbg_crises", #crises, targetCrises, distinctCount, #crisisTypes)
		or string.format("Active Macro Crises (%d / %d target)##dbg_crises", #crises, targetCrises)
	if ui.collapsingHeader(crisesHeader) then
		if okMacro and MacroEngine and MacroEngine.ForceSpawnCrisis and #crisisTypes > 0 then
			local comboItems = {}
			for _, ct in ipairs(crisisTypes) do
				table.insert(comboItems, string.format("[%s] %s", ct.category, ct.type))
			end
			if DebugGalaxySim.selectedCrisisIdx >= #comboItems then
				DebugGalaxySim.selectedCrisisIdx = 0
			end
			ui.nextItemWidth(300)
			local changedIdx, newIdx = ui.combo("##dbg_spawn_crisis_type", DebugGalaxySim.selectedCrisisIdx, comboItems)
			if changedIdx then
				DebugGalaxySim.selectedCrisisIdx = newIdx
			end
			local chosenType = crisisTypes[DebugGalaxySim.selectedCrisisIdx + 1].type
			if Game.system and Game.system.name then
				ui.sameLine()
				if ui.button("Spawn in Current System", Vector2(190, 0)) then
					local _, msg = MacroEngine.ForceSpawnCrisis(chosenType, Game.system.name)
					DebugGalaxySim.spawnStatusMsg = msg
				end
			end
			ui.sameLine()
			if ui.button("Spawn Random", Vector2(130, 0)) then
				local _, msg = MacroEngine.ForceSpawnCrisis(chosenType, nil)
				DebugGalaxySim.spawnStatusMsg = msg
			end
			if #crises < targetCrises and MacroEngine.TopUpCrises then
				ui.sameLine()
				if ui.button("Top Up Now", Vector2(120, 0)) then
					local added = MacroEngine.TopUpCrises(targetCrises)
					DebugGalaxySim.spawnStatusMsg = string.format("Topped up +%d crises (%d/%d active)", added, #MacroEngine.GetActiveCrises(), targetCrises)
				end
			end
			if DebugGalaxySim.spawnStatusMsg then
				ui.textColored(colors.alertYellow, DebugGalaxySim.spawnStatusMsg)
			end
		end

		local catFilters = { "ALL", "FRONTLINE", "HUMANITARIAN", "MARKET", "POLITICS" }
		for fIdx, fCat in ipairs(catFilters) do
			if fIdx > 1 then ui.sameLine() end
			local isSel = (DebugGalaxySim.crisisCategoryFilter == fCat)
			local style = isSel and { Button = colors.uiPrimaryLight, Text = colors.black } or {}
			ui.withStyleColors(style, function()
				if ui.button(fCat .. "##dbg_cf_" .. fCat, Vector2(0, 0)) then
					DebugGalaxySim.crisisCategoryFilter = fCat
				end
			end)
		end
		ui.separator()

		for idx, c in ipairs(crises) do
			if DebugGalaxySim.crisisCategoryFilter == "ALL" or c.category == DebugGalaxySim.crisisCategoryFilter then
			local header = string.format("%s — %s (Stage %d, %.1f%%, +%.1f%%/day)##dbg_c_%d",
				c.system or "?", c.type or "?", c.severity or 1, c.progress or 0, c.progressRate or 0, idx)
			if ui.treeNode(header) then
				local stockFx = (okStock and StockExchange and StockExchange.GetCrisisStockImpacts) and StockExchange.GetCrisisStockImpacts(c) or {}
				if #stockFx > 0 then
					ui.textColored(colors.uiPrimaryLight, "Affected Stocks:")
					for _, sf in ipairs(stockFx) do
						local col = (sf.dailyDriftPct >= 0) and colors.econProfit or colors.econLoss
						ui.textColored(col, string.format("  %s (%s): %+.2f%%/day | Price %.2f (Base %.2f)",
							sf.ticker, sf.name, sf.dailyDriftPct or 0, sf.currentPrice or 0, sf.basePrice or 0))
					end
				end

				local commFx = (MacroEngine.GetCommodityEffectsForCrisis) and MacroEngine.GetCommodityEffectsForCrisis(c) or {}
				if #commFx > 0 then
					ui.textColored(colors.uiPrimaryLight, "Commodity Multipliers:")
					for _, cf in ipairs(commFx) do
						ui.textWrapped(string.format("  %s -> Buy %.2fx / Sell %.2fx (%s)",
							cf.label or "Commodities", cf.buyMult or 1.0, cf.sellMult or 1.0, cf.note or ""))
					end
				end

				local taxFx = MacroEngine.GetTaxEffectForCrisis and MacroEngine.GetTaxEffectForCrisis(c) or nil
				if taxFx then
					ui.textColored(colors.alertYellow, "Tax Impact: " .. (taxFx.note or ""))
				end
				local piracyFx = MacroEngine.GetPiracyEffectForCrisis and MacroEngine.GetPiracyEffectForCrisis(c) or nil
				if piracyFx then
					ui.textColored(colors.alertRed, "Piracy / Risk Impact: " .. (piracyFx.note or ""))
				end
				ui.treePop()
			end
			end
		end
	end

	-- 4. Stock Market Live Drivers
	if okStock and StockExchange and StockExchange.GetStockDebugBreakdown then
		if ui.collapsingHeader("Stock Market Live Drivers (Megacorps & Local Enterprises)##dbg_stocks") then
			local chExp, vExp = ui.checkbox("Expand All Drivers", DebugGalaxySim.flags.expandAllDrivers)
			if chExp then DebugGalaxySim.flags.expandAllDrivers = vExp end
			ui.sameLine()
			local chOnly, vOnly = ui.checkbox("Only Stocks With Drivers", DebugGalaxySim.flags.onlyStocksWithDrivers)
			if chOnly then DebugGalaxySim.flags.onlyStocksWithDrivers = vOnly end
			ui.separator()

			local groups = {
				{ title = "Interstellar Megacorps", items = StockExchange.GetMegacorps() or {} },
			}
			if Game.system and Game.system.name and StockExchange.GetLocalEnterprises then
				table.insert(groups, {
					title = "Local Enterprises — " .. Game.system.name,
					items = StockExchange.GetLocalEnterprises(Game.system.name) or {},
				})
			end

			local function drawStockDriverCard(st, idxPrefix)
				local bd = StockExchange.GetStockDebugBreakdown(st.ticker, crises)
				if not bd then return end
				local hasDrivers = bd.drivers and #bd.drivers > 0
				if DebugGalaxySim.flags.onlyStocksWithDrivers and not hasDrivers then
					return
				end

				local vsBaseCol = (bd.pctVsBase >= 0) and colors.econProfit or colors.econLoss
				local crisisCol = (bd.crisisDriftPct >= 0) and colors.econProfit or colors.econLoss
				local newsCol   = (bd.newsDriftPct >= 0) and colors.econProfit or colors.econLoss

				local function drawMetricsRow()
					ui.textColored(colors.uiPrimaryLight, string.format("%-8s", bd.ticker))
					ui.sameLine()
					ui.textColored(colors.fontDim, bd.name or "")
					ui.sameLine()
					ui.text(string.format("  |  Price: %.2f", bd.price or 0))
					ui.sameLine()
					ui.textColored(vsBaseCol, string.format(" (%+.1f%%)", bd.pctVsBase or 0))
					ui.sameLine()
					ui.textColored(crisisCol, string.format("  Crisis: %+.2f%%/d", bd.crisisDriftPct or 0))
					ui.sameLine()
					ui.textColored(newsCol, string.format("  News: %+.2f%%/d", bd.newsDriftPct or 0))
					ui.sameLine()
					ui.textColored(colors.fontDim, string.format("  MeanRev: %+.2f%%/d  [%d drivers]", bd.meanReversionPct or 0, hasDrivers and #bd.drivers or 0))
				end

				local function drawDriversFullWidth()
					if hasDrivers then
						for _, drv in ipairs(bd.drivers) do
							local col = colors.white
							if drv:find("%+") then
								col = colors.econProfit
							elseif drv:find("%-") then
								col = colors.econLoss
							end
							ui.withStyleColors({ Text = col }, function()
								ui.textWrapped("   • " .. drv)
							end)
						end
					else
						ui.textColored(colors.fontDim, "   • Baseline random walk")
					end
				end

				if DebugGalaxySim.flags.expandAllDrivers then
					drawMetricsRow()
					drawDriversFullWidth()
					ui.separator()
				else
					local nodeLabel = string.format("%s — %s  |  %.2f (%+.1f%%)  |  Crisis %+.2f%%/d  |  News %+.2f%%/d  [%d]##%s_%s",
						bd.ticker, bd.name or "", bd.price or 0, bd.pctVsBase or 0, bd.crisisDriftPct or 0, bd.newsDriftPct or 0,
						hasDrivers and #bd.drivers or 0, idxPrefix, bd.ticker)
					if ui.treeNode(nodeLabel) then
						drawDriversFullWidth()
						ui.treePop()
					end
				end
			end

			for gIdx, grp in ipairs(groups) do
				if #grp.items > 0 then
					ui.spacing()
					ui.textColored(colors.alertYellow, grp.title)
					ui.separator()
					for _, st in ipairs(grp.items) do
						drawStockDriverCard(st, "g" .. tostring(gIdx))
					end
				end
			end
		end
	end

	-- 5. Fleet Market Saturation Ledger
	if okFleet and PlayerFleet and PlayerFleet.GetMarketSaturationSnapshot then
		local satList = PlayerFleet.GetMarketSaturationSnapshot()
		if ui.collapsingHeader(string.format("Fleet Market Saturation Ledger (%d)##dbg_sat", #satList)) then
			if #satList == 0 then
				ui.textColored(colors.fontDim, "No active station saturation imbalances.")
			else
				if ui.beginTable("##DbgSatTable", 3) then
					ui.tableSetupColumn("Station", { "WidthStretch" })
					ui.tableSetupColumn("Commodity", { "WidthStretch" })
					ui.tableSetupColumn("Net Supply Delta", { "WidthFixed" })
					ui.tableHeadersRow()
					for i = 1, math.min(40, #satList) do
						local rec = satList[i]
						ui.tableNextRow()
						ui.tableNextColumn()
						ui.text(rec.stationName or rec.stationKey)
						ui.tableNextColumn()
						ui.text(rec.commodity or "?")
						ui.tableNextColumn()
						ui.textColored((rec.netSupply >= 0) and colors.alertYellow or colors.uiPrimaryLight, string.format("%+.1f t", rec.netSupply or 0))
					end
					ui.endTable()
				end
			end
		end
	end

	-- 6. Galactic Politics & Elections (Plan M)
	local okPE, PoliticsEngine = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
	if okPE and PoliticsEngine and PoliticsEngine.GetAllFactionSummaries then
		local peState = PoliticsEngine._GetState and PoliticsEngine._GetState() or {}
		local facCount = 0
		for _ in pairs(peState.factions or {}) do facCount = facCount + 1 end
		local header = string.format("Galactic Politics & Elections (Plan M: %d factions | %d queued events)##dbg_politics",
			facCount, #(peState.eventQueue or {}))

		if ui.collapsingHeader(header) then
			local wallNow = (ui.getTime and ui.getTime()) or os.clock()
			if DebugGalaxySim.politicsCache.lastRefresh < 0 or (wallNow - DebugGalaxySim.politicsCache.lastRefresh) >= 0.5 then
				DebugGalaxySim.politicsCache.lastRefresh = wallNow
				DebugGalaxySim.politicsCache.allPol = PoliticsEngine.GetAllFactionSummaries()
				DebugGalaxySim.politicsCache.upcomingEvs = PoliticsEngine.GetUpcomingEvents and PoliticsEngine.GetUpcomingEvents(25) or {}
				local sc = 0
				for _ in pairs(peState.systemStrain or {}) do sc = sc + 1 end
				DebugGalaxySim.politicsCache.strainCount = sc
			end
			local allPol = DebugGalaxySim.politicsCache.allPol
			local upcomingEvs = DebugGalaxySim.politicsCache.upcomingEvs
			local strainCount = DebugGalaxySim.politicsCache.strainCount

			local pPending = PoliticsEngine.GetPendingCatchupDays and PoliticsEngine.GetPendingCatchupDays() or 0
			if pPending > 0.02 then
				ui.textColored(colors.alertYellow, string.format("Politics Clock: Catching up (%.2f days pending) | Schema v%s | Sparse Strain: %d",
					pPending, tostring(peState.schemaVersion or 1), strainCount))
			else
				ui.textColored(colors.econProfit, string.format("Politics Clock: Synced | Schema v%s | Sparse Strain Entries: %d",
					tostring(peState.schemaVersion or 1), strainCount))
			end

			drawButtonGrid({
				{
					label = "Sync / Migrate Factions",
					minW = 170,
					onClick = function()
						local added = PoliticsEngine.SyncAllFactions and PoliticsEngine.SyncAllFactions(Game.time or 0) or 0
						DebugGalaxySim.politicsCache.lastRefresh = -1
						DebugGalaxySim.politicsStatusMsg = string.format("Synced factions (%d newly initialized).", added)
					end
				},
				{
					label = "Flush Politics Catch-up",
					minW = 170,
					onClick = function()
						if PoliticsEngine.FlushPendingSimulation then PoliticsEngine.FlushPendingSimulation() end
						DebugGalaxySim.politicsCache.lastRefresh = -1
						DebugGalaxySim.politicsStatusMsg = "Flushed pending politics catch-up."
					end
				},
				{
					label = "Advance Politics (+30d)",
					minW = 165,
					onClick = function()
						local tNow = Game.time or 0
						PoliticsEngine.AdvancePoliticsTick(30, tNow + 30 * 86400)
						DebugGalaxySim.politicsCache.lastRefresh = -1
						DebugGalaxySim.politicsStatusMsg = "Advanced PoliticsEngine +30 days."
					end
				},
				{
					label = "Advance Politics (+180d)",
					minW = 170,
					onClick = function()
						local tNow = Game.time or 0
						PoliticsEngine.AdvancePoliticsTick(180, tNow + 180 * 86400)
						DebugGalaxySim.politicsCache.lastRefresh = -1
						DebugGalaxySim.politicsStatusMsg = "Advanced PoliticsEngine +180 days."
					end
				},
			})

			if DebugGalaxySim.politicsStatusMsg then
				ui.textColored(colors.alertYellow, DebugGalaxySim.politicsStatusMsg)
			end

			-- Current System Politics Inspector
			if Game.system then
				ui.spacing()
				ui.separator()
				ui.textColored(colors.uiPrimaryLight, string.format("Current System: %s (%s)", Game.system.name or "?", Game.system.govtype or "NONE"))
				local s = PoliticsEngine.GetSystemStrain(Game.system)
				local o = PoliticsEngine.GetSystemOpinion(Game.system)
				ui.text(string.format("Strain: Fuel %.1f | Food %.1f | Ind %.1f | Civil %.1f  [%s]",
					s.fuel or 0, s.food or 0, s.ind or 0, s.civil or 0, s.perturbed and "PERTURBED (Saved)" or "Baseline (0 bytes)"))
				local maskTxt = o.fearMasked and " [FEAR MASKED]" or ""
				ui.textColored(o.fearMasked and colors.alertYellow or colors.white,
					string.format("Opinion: True %d%% | Reported %d%%%s | Unrest Risk %d%% | Top Issue: %s",
						o.trueSentiment or 50, o.reportedApproval or 50, maskTxt, o.unrestRisk or 0, o.topIssue or "civil"))

				local rep = PoliticsEngine.GetLocalOfficial and PoliticsEngine.GetLocalOfficial(Game.system, 0, "SYSTEM_REP")
				local council = PoliticsEngine.GetLocalOfficial and PoliticsEngine.GetLocalOfficial(Game.system, 1, "PLANET_COUNCIL")
				local port = PoliticsEngine.GetLocalOfficial and PoliticsEngine.GetLocalOfficial(Game.system, 1, "PORT_DIRECTOR")
				if rep then
					ui.text(string.format("  Layer 3: %s (gen %d, pop %d%%)", rep.fullTitleName, rep.gen or 0, rep.popularity or 50))
				end
				if council then
					ui.text(string.format("  Layer 4: %s (gen %d, pop %d%%)", council.fullTitleName, council.gen or 0, council.popularity or 50))
				end
				if port then
					ui.text(string.format("  Layer 5: %s (gen %d, pop %d%%)", port.fullTitleName, port.gen or 0, port.popularity or 50))
				end

				local curFac = (Game.system.faction and Game.system.faction.name) or "Solar Federation"
				drawButtonGrid({
					{
						label = "Spike Fuel Strain (+40)",
						minW = 165,
						onClick = function()
							PoliticsEngine.ApplyStrainDelta(Game.system, { fuel = 40 }, Game.time or 0)
							DebugGalaxySim.politicsStatusMsg = "Applied +40 fuelStrain to " .. (Game.system.name or "system")
						end
					},
					{
						label = "Relieve Strain (-25)",
						minW = 155,
						onClick = function()
							PoliticsEngine.ApplyStrainDelta(Game.system, { fuel = -25, food = -25, ind = -25, civil = -25 }, Game.time or 0)
							DebugGalaxySim.politicsStatusMsg = "Relieved strain (-25 all axes) in " .. (Game.system.name or "system")
						end
					},
					{
						label = "Promote Port Director",
						minW = 165,
						onClick = function()
							local facName = (Game.system.faction and Game.system.faction.name) or "Solar Federation"
							local prom = PoliticsEngine.PromoteLocalOfficial(facName, Game.system, 1, "PORT_DIRECTOR", Game.time or 0)
							DebugGalaxySim.politicsStatusMsg = prom and ("Promoted local Port Director into " .. facName .. " roster (id=" .. tostring(prom.id) .. ").") or "Promotion skipped (ungoverned)."
						end
					},
					{
						label = "Walkout Check (CIW)",
						minW = 165,
						onClick = function()
							local trig = PoliticsEngine.TriggerParliamentaryWalkoutCheck("Commonwealth of Independent Worlds", Game.time or 0, "debug_test")
							DebugGalaxySim.politicsStatusMsg = trig and "Triggered CIW No-Confidence Snap Election! Check InterCast." or "CIW coalition held (>50 seats)."
						end
					},
					{
						label = "Propose Fuel Charter",
						minW = 160,
						onClick = function()
							local res = PoliticsEngine.ProposeDirective and PoliticsEngine.ProposeDirective(curFac, "FUEL_EXTRACTION_CHARTER", Game.time or 0, { force = true })
							DebugGalaxySim.politicsStatusMsg = res and res.directive and ("Fuel Charter: " .. res.directive.status) or "Failed"
						end
					},
					{
						label = "Propose Colony Charter",
						minW = 165,
						onClick = function()
							local res = PoliticsEngine.ProposeDirective and PoliticsEngine.ProposeDirective(curFac, "HABITABLE_COLONY_CHARTER", Game.time or 0, { force = true })
							DebugGalaxySim.politicsStatusMsg = res and res.directive and ("Colony Charter: " .. res.directive.status) or "Failed"
						end
					},
					{
						label = "Open Voting Window",
						minW = 155,
						onClick = function()
							local w = PoliticsEngine.OpenVotingWindow and PoliticsEngine.OpenVotingWindow(curFac, Game.time or 0)
							DebugGalaxySim.politicsStatusMsg = w and ("Opened Early Voting window for " .. curFac) or (curFac .. " does not hold citizen elections.")
						end
					},
					{
						label = "Trigger NPC Assassination",
						minW = 175,
						onClick = function()
							local nl = PoliticsEngine.KillLeader and PoliticsEngine.KillLeader(curFac, "NPC_ASSASSINATION", { killer = "debug" }, Game.time or 0)
							DebugGalaxySim.politicsStatusMsg = nl and ("Killed leader of " .. curFac .. "; caretaker installed.") or "Failed."
						end
					},
					{
						label = "War Surge",
						minW = 105,
						onClick = function()
							local res = PoliticsEngine.ProposeDirective and PoliticsEngine.ProposeDirective(curFac, "WAR_SURGE", Game.time or 0, { force = true })
							DebugGalaxySim.politicsStatusMsg = res and res.directive and ("War Surge: " .. res.directive.status) or "No active war."
						end
					},
					{
						label = "Peace Summit",
						minW = 115,
						onClick = function()
							local res = PoliticsEngine.ProposeDirective and PoliticsEngine.ProposeDirective(curFac, "PEACE_SUMMIT", Game.time or 0, { force = true })
							DebugGalaxySim.politicsStatusMsg = res and res.directive and ("Peace Summit: " .. res.directive.status) or "No active war."
						end
					},
				})
			end

			ui.spacing()
			ui.separator()
			ui.textColored(colors.alertYellow, "Any-Faction & Storyline Inspector (Hidden Meta + Arcs):")
			if PoliticsEngine.GetDebugFactionInspection then
				local comboLabels = { "Current System Faction" }
				local comboValues = { (Game.system and Game.system.faction and Game.system.faction.name) or (allPol[1] and allPol[1].name) or "Solar Federation" }
				for _, f in ipairs(allPol) do
					local tag = f.isMajor and "[MAJOR] " or "[MINOR] "
					table.insert(comboLabels, tag .. f.name)
					table.insert(comboValues, f.name)
				end
				if (DebugGalaxySim.selectedPolFactionIdx or 0) >= #comboLabels then
					DebugGalaxySim.selectedPolFactionIdx = 0
				end
				ui.pushItemWidth(320)
				local chPF, newPFIdx = ui.combo("##dbgPolFactionSel", DebugGalaxySim.selectedPolFactionIdx or 0, comboLabels)
				ui.popItemWidth()
				if chPF then
					DebugGalaxySim.selectedPolFactionIdx = newPFIdx
				end

				local inspectFacName = comboValues[(DebugGalaxySim.selectedPolFactionIdx or 0) + 1]
				local insp = inspectFacName and PoliticsEngine.GetDebugFactionInspection(inspectFacName, Game.system) or nil
				if insp then
					ui.text(string.format("  %s (%s) | Leader: %s (Age %d, d.%s)",
						insp.name, insp.isMajor and "MAJOR" or ("MINOR -> " .. tostring(insp.parentFaction or "Indep")),
						insp.leaderFullName or "?", insp.leaderAge or 45, tostring(insp.deathYear or "?")))
					local sNames = {}
					for _, s in ipairs(insp.strengths or {}) do table.insert(sNames, s.name) end
					ui.textColored(colors.econProfit, "  Strengths: " .. (#sNames > 0 and table.concat(sNames, ", ") or "None"))
					ui.textColored(colors.alertYellow, string.format("  Flaw: %s | Sincerity: %s | Hidden Motive: %s | Scandal: %d",
						insp.flaw and insp.flaw.name or "None", tostring(insp.sincerity), tostring(insp.hiddenMotive), insp.scandalPenalty or 0))
					if insp.rivals and #insp.rivals > 0 then
						local rNames = {}
						for _, r in ipairs(insp.rivals) do table.insert(rNames, r.fullTitleName) end
						ui.text("  Persistent Rivals: " .. table.concat(rNames, " | "))
					end
					if not insp.isMajor and insp.parentAlignment then
						ui.text(string.format("  Parent Alignment: %s (%s, clashScore=%d)",
							insp.parentAlignment.mode or "?", insp.parentAlignment.clashStyle or "NONE", insp.parentAlignment.clashScore or 0))
					end
					local st = insp.strain or {}
					local op = insp.opinion or {}
					ui.text(string.format("  Strain F/Fd/I/C: %.0f / %.0f / %.0f / %.0f | Opinion True:%d%% Rep:%d%%%s",
						st.fuel or 0, st.food or 0, st.ind or 0, st.civil or 0,
						op.trueSentiment or 50, op.reportedApproval or 50, op.fearMasked and " [MASKED]" or ""))
					local ap = insp.activePolicy or {}
					ui.text(string.format("  Active Policy: Tax %+.1f%% | Docking %.2fx | Bounty %.2fx | Fuel %.2fx | Food %.2fx | Ind %.2fx | Customs %s",
						(ap.taxDelta or 0) * 100, ap.dockingFeeMult or 1.0, ap.bountyMult or 1.0,
						ap.fuelPriceMult or 1.0, ap.foodPriceMult or 1.0, ap.indPriceMult or 1.0, ap.contrabandMode or "NORMAL"))

					local arcs = insp.activeArcs or {}
					ui.textColored(colors.uiPrimaryLight, string.format("  Active Story Arcs (%d):", #arcs))
					for _, a in ipairs(arcs) do
						local remD = math.max(0, math.floor(((a.nextBeatAt or 0) - (Game.time or 0)) / 86400 + 0.5))
						ui.text(string.format("    • %s [%s / %s] Prog:%.0f PlayerBoost:%+.0f NextBeat:%dd | Tags:%s",
							a.promiseName or a.promiseId, a.stage, a.branch, a.progress or 0, a.playerBoost or 0, remD, table.concat(a.historyTags or {}, "->")))
					end
					drawButtonGrid({
						{
							label = "Start New Promise",
							minW = 145,
							onClick = function()
								local a = PoliticsEngine.DebugStartPromise and PoliticsEngine.DebugStartPromise(insp.name, nil, Game.time or 0)
								DebugGalaxySim.politicsStatusMsg = a and ("Started arc: " .. (a.promiseName or a.promiseId)) or "Could not start promise."
							end
						},
						{
							label = "Step Active Arc",
							minW = 135,
							onClick = function()
								local r = PoliticsEngine.DebugForceStepArc and PoliticsEngine.DebugForceStepArc(insp.name, nil, nil, Game.time or 0)
								DebugGalaxySim.politicsStatusMsg = r and ("Stepped arc -> " .. tostring(r.outcome or "next beat")) or "No active arc to step."
							end
						},
						{
							label = "Force Leak",
							minW = 105,
							onClick = function()
								local r = PoliticsEngine.DebugForceStepArc and PoliticsEngine.DebugForceStepArc(insp.name, nil, "WHISTLEBLOWER_LEAK", Game.time or 0)
								DebugGalaxySim.politicsStatusMsg = r and "Forced WHISTLEBLOWER_LEAK beat." or "No active arc."
							end
						},
						{
							label = "Force Boycott",
							minW = 115,
							onClick = function()
								local r = PoliticsEngine.DebugForceStepArc and PoliticsEngine.DebugForceStepArc(insp.name, nil, "PORT_BOYCOTT", Game.time or 0)
								DebugGalaxySim.politicsStatusMsg = r and "Forced PORT_BOYCOTT beat." or "No active arc."
							end
						},
						{
							label = "Force Relief",
							minW = 110,
							onClick = function()
								local r = PoliticsEngine.DebugForceStepArc and PoliticsEngine.DebugForceStepArc(insp.name, nil, "SUPPLY_RELIEF", Game.time or 0)
								DebugGalaxySim.politicsStatusMsg = r and "Forced SUPPLY_RELIEF beat." or "No active arc."
							end
						},
					})
					if insp.arcMemory and #insp.arcMemory > 0 then
						local memParts = {}
						for _, m in ipairs(insp.arcMemory) do
							table.insert(memParts, string.format("%s [%s]", m.promiseName or m.promiseId, m.outcome))
						end
						ui.textWrapped("  Prior Term Memory: " .. table.concat(memParts, " | "))
					end
				end
			end

			ui.spacing()
			ui.separator()
			local chMaj, valMaj = ui.checkbox("Show Major Powers Only##dbg_pol_maj", DebugGalaxySim.flags.politicsMajorOnly)
			if chMaj then DebugGalaxySim.flags.politicsMajorOnly = valMaj end

			if ui.beginTable("##DbgPoliticsFactions", 7) then
				ui.tableSetupColumn("Faction", { "WidthStretch" })
				ui.tableSetupColumn("Governance", { "WidthStretch" })
				ui.tableSetupColumn("Leader (Age / Death)", { "WidthStretch" })
				ui.tableSetupColumn("Mandate & Institution", { "WidthStretch" })
				ui.tableSetupColumn("Approval", { "WidthFixed" })
				ui.tableSetupColumn("Next Clock", { "WidthFixed" })
				ui.tableSetupColumn("Scandal", { "WidthFixed" })
				ui.tableHeadersRow()
				for _, f in ipairs(allPol) do
					if not DebugGalaxySim.flags.politicsMajorOnly or f.isMajor then
						ui.tableNextRow()
						ui.tableNextColumn()
						ui.textColored(f.isMajor and colors.alertYellow or colors.white, f.name)
						ui.tableNextColumn()
						ui.text(f.govLabel or "?")
						ui.tableNextColumn()
						ui.text(string.format("%s (%d / d.%s)", f.leaderFullName or "?", f.leaderAge or 0, tostring(f.deathYear or "?")))
						ui.tableNextColumn()
						ui.text(string.format("%s | %s", f.activeMandateName or "?", f.institutionalSummary or "?"))
						ui.tableNextColumn()
						local appTxt = f.fearMasked and string.format("%d%% (T:%d%% MASK)", f.reportedApproval, f.trueSentiment)
							or string.format("%d%% (%s)", f.reportedApproval, f.unrestLabel)
						ui.textColored(f.fearMasked and colors.alertYellow or colors.white, appTxt)
						ui.tableNextColumn()
						local clkTxt = f.nextEventDays and string.format("%s: %dd", f.nextEventLabel, f.nextEventDays) or "Life Tenure"
						if f.nextMidtermDays then
							clkTxt = clkTxt .. string.format(" (Mid:%dd)", f.nextMidtermDays)
						end
						ui.text(clkTxt)
						ui.tableNextColumn()
						ui.text(string.format("%d (Exp:%d)", f.scandalPenalty or 0, math.floor(f.exposureRisk or 0)))
					end
				end
				ui.endTable()
			end

			ui.spacing()
			ui.textColored(colors.uiPrimaryLight, string.format("Upcoming Chronological Event Queue (Next %d):", #upcomingEvs))
			if ui.beginTable("##DbgPoliticsQueue", 3) then
				ui.tableSetupColumn("In Days", { "WidthFixed" })
				ui.tableSetupColumn("Event", { "WidthFixed" })
				ui.tableSetupColumn("Faction", { "WidthStretch" })
				ui.tableHeadersRow()
				for _, ev in ipairs(upcomingEvs) do
					ui.tableNextRow()
					ui.tableNextColumn()
					ui.text(string.format("%d d", ev.daysUntil or 0))
					ui.tableNextColumn()
					ui.text(ev.kind or "?")
					ui.tableNextColumn()
					ui.text(ev.factionName or "?")
				end
				ui.endTable()
			end
		end
	end

	-- Plan N M5: Fast-Turnover Micro-Arcs & Thematic Mega-Trends
	local okFna, FastNewsArcs = pcall(require, 'FastNewsArcs')
	if okFna and FastNewsArcs and FastNewsArcs.GetDebugSnapshot then
		local snap = FastNewsArcs.GetDebugSnapshot()
		if ui.collapsingHeader(string.format("Fast News Micro-Arcs & Thematic Mega-Trends (%d Trends | %d Active Arcs)###DbgFastArcs", #(snap.trends or {}), #(snap.arcs or {})), { "DefaultOpen" }) then
			ui.textColored(colors.alertYellow, "Active Multi-Month Thematic Mega-Trends:")
			for _, tr in ipairs(snap.trends or {}) do
				local cList = {}
				for k, v in pairs(tr.commodities or {}) do
					table.insert(cList, string.format("%s %.2fx", k, v))
				end
				ui.textWrapped(string.format("  • %s (%dd left) | Corps: %s | Commodities: %s",
					tr.name, tr.daysLeft or 0, table.concat(tr.corps or {}, ", "), table.concat(cList, ", ")))
			end
			ui.spacing()
			ui.textColored(colors.uiPrimaryLight, string.format("Active Fast Micro-Arcs (%d | Completed: %d):", #(snap.arcs or {}), snap.completedCount or 0))
			for _, a in ipairs(snap.arcs or {}) do
				local remD = math.max(0, math.floor(((a.nextBeatAt or 0) - (Game.time or 0)) / 86400 + 0.5))
				ui.textWrapped(string.format("  • [%s] %s | Beat %d/%d (Next: %dd) | Twist: %s | Trend: %s",
					a.archetypeId or "?", a.threadTitle or a.id, a.beat or 1, a.maxBeats or 4, remD, a.twistId or "?", a.trendName or "Standalone"))
			end
			drawButtonGrid({
				{
					label = "Spawn Fast Micro-Arc",
					minW = 165,
					onClick = function()
						FastNewsArcs.DebugSpawnMicroArc(Game.time or 0)
					end
				},
				{
					label = "Step First Active Arc",
					minW = 165,
					onClick = function()
						FastNewsArcs.DebugForceStepArc(nil, Game.time or 0)
					end
				},
			})
		end
	end
end

debugView.registerTab("debug-galaxy-sim", {
	label = "News & Galaxy Sim",
	icon = icons.comms or icons.info,
	show = function() return Game.player ~= nil end,
	draw = function()
		drawDebugGalaxySim()
	end
})

return DebugGalaxySim
