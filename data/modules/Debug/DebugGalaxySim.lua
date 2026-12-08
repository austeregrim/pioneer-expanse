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
	},
	selectedCrisisIdx = 0,
	spawnStatusMsg = nil,
	crisisCategoryFilter = "ALL",
}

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
	if okInterCast and InterCast and InterCast.ForceGenerateBatch then
		if ui.button("Generate +15 Wire Articles", Vector2(210, 0)) then
			InterCast.ForceGenerateBatch(15)
		end
	end
	if okMacro and MacroEngine and MacroEngine.AdvanceMacroTick then
		ui.sameLine()
		if ui.button("Advance Macro Tick (+1 Day)", Vector2(220, 0)) then
			if MacroEngine.FlushPendingSimulation then
				MacroEngine.FlushPendingSimulation()
			end
			MacroEngine.AdvanceMacroTick(1.0)
		end
	end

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
