-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game         = require 'Game'
local Economy      = require 'Economy'
local ui           = require 'pigui'
local utils        = require 'utils'
local PlayerState  = require 'PlayerState'
local TradeScanner = require 'TradeScanner'
local Event        = require 'Event'

local lc = require 'Lang'.GetResource('core')
local lui = require 'Lang'.GetResource('ui-core')
local lcomm = require 'Lang'.GetResource('commodity')

local Commodities = Economy.GetCommodities()
local CommodityType = require 'CommodityType'

local icons = ui.theme.icons
local colors = ui.theme.colors
local pionillium = ui.fonts.pionillium

local sidebarStyle = require 'pigui.styles'.sidebar
local childFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders' }

local noScrollbar = ui.WindowFlags{ 'NoScrollbar' }

---@class UI.SystemEconView
---@field New fun(): self
local SystemEconView = utils.class('UI.SystemEconView')

local CompareMode = {
	BySystem = 1,
	ByStation = 2
}

local priceModTab = {
	major_import = { icons.econ_major_import, colors.econMajorImport, lui.MAJOR_IMPORT },
	minor_import = { icons.econ_minor_import, colors.econMinorImport, lui.MINOR_IMPORT },
	major_export = { icons.econ_major_export, colors.econMajorExport, lui.MAJOR_EXPORT },
	minor_export = { icons.econ_minor_export, colors.econMinorExport, lui.MINOR_EXPORT },

	illegal = { icons.alert_generic, colors.econIllegalCommodity, lui.ILLEGAL_IN_SYSTEM },
	minimal_trade = { nil, colors.font, lui.MINIMAL_TRADE },
}

local profitTab = {
	profit = { icons.econ_profit, colors.econProfit, lui.PROFITABLE_TRADE },
	loss = { icons.econ_loss, colors.econLoss, lui.UNPROFITABLE_TRADE },
}

-- break-over price percentage for a commodity to be considered a minor/major export
local minor_export = Economy.MinorExportThreshold
local major_export = Economy.MajorExportThreshold

-- break-over price percentage for a commodity to be considered a minor/major import
local minor_import = Economy.MinorImportThreshold
local major_import = Economy.MajorImportThreshold

-- price percentage difference necessary to make a trade viable
local viable_trade = 4 + Economy.TotalTradeFees

function SystemEconView.ClassifyPrice(pricemod)
	if not pricemod then
		return priceModTab.illegal
	elseif pricemod >= major_import then
		return priceModTab.major_import
	elseif pricemod >= minor_import then
		return priceModTab.minor_import
	elseif pricemod <= major_export then
		return priceModTab.major_export
	elseif pricemod <= minor_export then
		return priceModTab.minor_export
	end
end

function SystemEconView.GetPricemod(item, price)
	return (price / item.price - 1.0) * 100
end

local activeInstances = setmetatable({}, { __mode = "k" })

function SystemEconView:Constructor()
	self.cachedSystems = {}
	self.compareMode = CompareMode.BySystem
	self.selectedCommodity = nil
	self.savedMarkets = {}

	self.mk2Mode = "commodity"
	self.mk2CommodityIdx = 1
	self.mk2Radius = TradeScanner.MK2_MAX_RADIUS
	self.mk2IncludeIllegal = false
	self.mk2Scan = nil
	self.mk2Results = nil

	self.mk3Mode = "from_here"
	self.mk3Radius = TradeScanner.MK3_MAX_RADIUS
	self.mk3SortIdx = 0
	self.mk3IncludeIllegal = false
	self.mk3IncludeSurface = true
	self.mk3Scan = nil
	self.mk3Results = nil
	self.mk3StatusMsg = nil
	self.mk3StatusColor = colors.font

	self.finderOriginPath = nil
	self.finderPending = nil
	self.finderIndex = 1
	self.finderTotal = 0
	self.finderDone = false
	self.finderSystems = nil
	self.finderSortedKey = nil
	self.finderSortedEntries = nil
	self.finderStationSysPath = nil
	self.finderStationKey = nil
	self.finderStationEntries = nil

	self.sysStationSubMode = nil
	self.sysStationCommIdx = 1
	self.sysStationSide = "sell"
	self.sysStationLastTracked = nil
	self.sysStationCacheKey = nil
	self.sysStationCacheData = nil

	activeInstances[self] = true
end

function SystemEconView:ResetFinderCache()
	self.finderOriginPath = nil
	self.finderPending = nil
	self.finderIndex = 1
	self.finderTotal = 0
	self.finderDone = false
	self.finderSystems = nil
	self.finderSortedKey = nil
	self.finderSortedEntries = nil
	self.finderStationSysPath = nil
	self.finderStationKey = nil
	self.finderStationEntries = nil
	self.sysStationCacheKey = nil
	self.sysStationCacheData = nil
end

function SystemEconView:ResetScans()
	self.mk2Scan = nil
	self.mk2Results = nil
	self.mk3Scan = nil
	self.mk3Results = nil
	self.mk3StatusMsg = nil
	self:ResetFinderCache()
end

Event.Register("onGameEnd", function()
	for inst in pairs(activeInstances) do
		inst:ResetScans()
		inst.cachedSystems = {}
		inst.savedMarkets = {}
	end
end)

local function evaluateTradeRoute(commodityId, buyPriceFrom, sellPriceTo, stockFrom)
	if not buyPriceFrom or not sellPriceTo then
		return nil, nil
	end
	if stockFrom ~= nil and stockFrom <= 0 then
		return nil, nil
	end

	local comm = Commodities[commodityId]
	local baseAbs = math.max(math.abs(comm and comm.price or 1), 1.0)
	local netProfit = sellPriceTo - buyPriceFrom

	if netProfit >= math.max(baseAbs * 0.04, 0.50) then
		return profitTab.profit, netProfit
	elseif netProfit <= -math.max(baseAbs * 0.02, 0.25) then
		return profitTab.loss, netProfit
	end

	return nil, netProfit
end

---@param sys StarSystem
---@param otherSys StarSystem?
function SystemEconView.buildCommodityList(sys, otherSys)
	local commodityList = {}
	local illegalList = {}
	local summary = Economy.GetSystemTradeSummary(sys)
	local otherSummary = otherSys and Economy.GetSystemTradeSummary(otherSys)
	local docked = Game.player and Game.player:GetDockedWith()
	local dockedInOther = docked and otherSys and docked.path and docked.path:SystemOnly() == otherSys.path

	for name, info in pairs(Commodities) do
		local legal = sys:IsCommodityLegal(name)
		local otherLegal = otherSys and otherSys:IsCommodityLegal(name)

		local thisSum = legal and summary[name] or nil
		local otherSum = (otherSys and otherLegal) and otherSummary[name] or nil
		local buyFrom, stockFrom
		local sellTo = thisSum and thisSum.bestSellPrice or nil
		local noBuyReason, noSellReason

		if otherSys and otherLegal then
			if dockedInOther then
				local canSellToPlayer, _, sellReason = Economy.GetStationTradePermissions(docked, name)
				buyFrom = canSellToPlayer and Economy.GetStationBuyPrice(docked, name) or nil
				stockFrom = canSellToPlayer and Economy.GetStationAvailableStock(docked, name) or 0
				noBuyReason = sellReason
			elseif otherSum then
				buyFrom = otherSum.bestBuyPrice
				stockFrom = buyFrom and 1 or 0
			end
		end

		if legal and not sellTo then
			noSellReason = "No station purchases this commodity in " .. sys.name
		end

		local profitCls, netProfit = evaluateTradeRoute(name, buyFrom, sellTo, stockFrom)

		local tab = {
			name = name,
			CommodityType.GetCommodity(name):GetProperName(),
			legal and thisSum and thisSum.avgMod,
			otherSys and otherLegal and otherSum and otherSum.avgMod,
			thisSummary = thisSum,
			otherSummary = otherSum,
			buyFrom = buyFrom,
			sellTo = sellTo,
			stockFrom = stockFrom,
			profitCls = profitCls,
			netProfit = netProfit,
			noBuyReason = noBuyReason,
			noSellReason = noSellReason,
			fromLabel = dockedInOther and docked.label or (otherSys and otherSys.name),
			toLabel = (thisSum and thisSum.bestSellStation) or sys.name,
		}

		if legal and (not otherSys or otherLegal) then
			table.insert(commodityList, tab)
		else
			table.insert(illegalList, tab)
		end
	end

	table.sort(commodityList, function(a, b) return a[1] < b[1] end)
	table.sort(illegalList, function(a, b) return a[1] < b[1] end)
	return commodityList, illegalList
end

---@param system StarSystem
---@param selectedSbody SystemBody
---@param currentSbody SystemBody?
function SystemEconView.buildStationCommodityList(system, selectedSbody, currentSbody)
	local commodityList = {}
	local illegalList = {}
	local currentSystem = currentSbody and currentSbody.system

	for name, item in pairs(Commodities) do
		local legal = system:IsCommodityLegal(name)
		local currentLegal = currentSystem and currentSystem:IsCommodityLegal(name)

		local buyFrom, stockFrom, noBuyReason
		if currentSbody and currentLegal then
			local canSellToPlayer, _, sellReason = Economy.GetStationTradePermissions(currentSbody, name)
			buyFrom = canSellToPlayer and Economy.GetStationBuyPrice(currentSbody, name) or nil
			stockFrom = canSellToPlayer and Economy.GetStationAvailableStock(currentSbody, name) or 0
			noBuyReason = sellReason
		end

		local sellTo, noSellReason
		if legal then
			local _, canBuyFromPlayer, _, buyReason = Economy.GetStationTradePermissions(selectedSbody, name)
			sellTo = canBuyFromPlayer and Economy.GetStationSellPrice(selectedSbody, name) or nil
			noSellReason = buyReason
		end

		local profitCls, netProfit = evaluateTradeRoute(name, buyFrom, sellTo, stockFrom)

		local tab = {
			name = name,
			CommodityType.GetCommodity(name):GetProperName(),
			legal and Economy.GetStationTotalPriceMod(selectedSbody, name),
			currentSbody and currentLegal and Economy.GetStationTotalPriceMod(currentSbody, name),
			buyFrom = buyFrom,
			sellTo = sellTo,
			stockFrom = stockFrom,
			profitCls = profitCls,
			netProfit = netProfit,
			noBuyReason = noBuyReason,
			noSellReason = noSellReason,
			fromLabel = currentSbody and currentSbody.name,
			toLabel = selectedSbody and selectedSbody.name,
		}

		table.insert(legal and commodityList or illegalList, tab)
	end

	table.sort(commodityList, function(a, b) return a[1] < b[1] end)
	table.sort(illegalList, function(a, b) return a[1] < b[1] end)
	return commodityList, illegalList
end

local function drawIcon(cls, size)
	if cls then
		ui.icon(cls[1], size, cls[2])
	else
		ui.dummy(size)
	end
end

local function drawExportTooltip(price, summaryEntry)
	local cls = SystemEconView.ClassifyPrice(price) or priceModTab.minimal_trade
	local label = cls[3]
	if type(price) == "number" then
		label = string.format("%s (%+.1f%%)", cls[3], price)
	end
	ui.sameLine()
	ui.textColored(cls[2], label .. (cls[1] and " " .. ui.get_icon_glyph(cls[1]) or ""))
	if summaryEntry and summaryEntry.stationCount and summaryEntry.stationCount > 1
		and summaryEntry.minStation and summaryEntry.maxStation
		and (summaryEntry.maxMod - summaryEntry.minMod) >= 2.0 then
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.fontDim, string.format("  Best buy: %s (%+.1f%%)", summaryEntry.minStation, summaryEntry.minMod))
			ui.textColored(colors.fontDim, string.format("  Best sell: %s (%+.1f%%)", summaryEntry.maxStation, summaryEntry.maxMod))
		end)
	end
end

local function drawCommodityTooltip(info, thisSystem, otherSystem)
	ui.customTooltip(function()
		ui.withFont(pionillium.heading, function() ui.text(info[1]) end)

		local profit = info.profitCls
		if otherSystem and profit then
			ui.textColored(profit[2], profit[3])
		end

		ui.spacing()

		if otherSystem then
			ui.text(lui.TRADING_FROM:interp({system = otherSystem.name}))
			drawExportTooltip(info[3], info.otherSummary)

			ui.text(lui.TRADING_TO:interp({system = thisSystem.name}))
			drawExportTooltip(info[2], info.thisSummary)

			ui.spacing()
			ui.withFont(pionillium.details, function()
				if info.buyFrom and info.sellTo and (info.stockFrom == nil or info.stockFrom > 0) then
					local net = info.netProfit or (info.sellTo - info.buyFrom)
					local netCol = (profit and profit[2]) or colors.fontDim
					local signStr = net >= 0 and "+" or ""
					ui.textColored(netCol, string.format("Buy: %s  ->  Sell: %s  (%s%s/t)",
						ui.Format.Money(info.buyFrom), ui.Format.Money(info.sellTo), signStr, ui.Format.Money(net)))
				elseif not info.buyFrom then
					ui.textColored(colors.fontDim, "Not sold at " .. (info.fromLabel or otherSystem.name))
				elseif info.stockFrom and info.stockFrom <= 0 then
					ui.textColored(colors.fontDim, "Out of stock at " .. (info.fromLabel or otherSystem.name))
				elseif not info.sellTo then
					ui.textColored(colors.fontDim, "Not purchased at " .. (info.toLabel or thisSystem.name))
				end
			end)
		else
			ui.text(lui.TRADING_AT:interp({system = thisSystem.name}))
			drawExportTooltip(info[2], info.thisSummary)
		end
	end)
end

local function add_bookmark(commInfo, thisSystem, otherSystem)
	if commInfo[2] and commInfo[3] and commInfo[2] < commInfo[3] then
		PlayerState.AddBookmark(thisSystem.path, { route_to = otherSystem.path, commodity = commInfo.name })
	else
		PlayerState.AddBookmark(otherSystem.path, { route_to = thisSystem.path, commodity = commInfo.name })
	end
end

---@param thisSystem StarSystem|SystemBody
---@param otherSystem StarSystem|SystemBody?
function SystemEconView:drawCommodityList(commList, illegalList, thisSystem, otherSystem)
	sidebarStyle:push()

	local iconWidth = ui.getTextLineHeight() + 4
	local iconSize = Vector2(iconWidth, iconWidth)

	local spacing = ui.getItemSpacing().x

	ui.child("CommodityList", Vector2(0, 0), noScrollbar, childFlags, function()
		for _, info in ipairs(commList) do
			if otherSystem then
				local bookmark = ui.iconButton("bookmark_" .. info.name, icons.bookmark, lui.ADD_BOOKMARK, nil, iconSize)
				ui.sameLine()

				if bookmark then
					add_bookmark(info, thisSystem, otherSystem)
				end
			end

			ui.horizontalGroup(function()

				ui.alignTextToLineHeight(iconWidth)
				ui.text(info[1])
				ui.sameLine(-iconWidth * 3 -spacing * 2)

				drawIcon(otherSystem and info.profitCls, iconSize)

				if otherSystem then
					drawIcon(SystemEconView.ClassifyPrice(info[3]), iconSize)
				else
					ui.sameLine(-iconWidth)
				end

				drawIcon(SystemEconView.ClassifyPrice(info[2]), iconSize)
			end)

			if ui.isItemHovered("ForTooltip") then
				drawCommodityTooltip(info, thisSystem, otherSystem)
			end
		end

		if not illegalList or #illegalList == 0 then return end

		ui.withStyleColors({ Text = colors.econIllegalCommodity }, function()
			ui.separatorText(lc.ILLEGAL_GOODS)
		end)

		for _, info in ipairs(illegalList) do

			if otherSystem then
				local bookmark = ui.iconButton("bookmark_" .. info[1], icons.bookmark, lui.ADD_BOOKMARK, nil, iconSize)
				ui.sameLine()

				if bookmark then
					add_bookmark(info, thisSystem, otherSystem)
				end
			end

			ui.group(function()
				ui.text(info[1])
				ui.sameLine(-iconWidth * 2)

				-- only display illegal icon if the commodity is actually legal in the other system
				if otherSystem and (info[2] or info[3]) then
					drawIcon(SystemEconView.ClassifyPrice(info[3]), iconSize)
					ui.sameLine(0, 0)
					drawIcon(SystemEconView.ClassifyPrice(info[2]), iconSize)
				end
			end)

			if ui.isItemHovered("ForTooltip") then
				drawCommodityTooltip(info, thisSystem, otherSystem)
			end
		end
	end)

	sidebarStyle:pop()
end

---@param selected StarSystem
---@param current StarSystem
function SystemEconView:drawSystemComparison(selected, current)
	local showComparison = current ~= selected and current and selected.population > 0
		and (Game.player["trade_computer_cap"] or 0) > 0

	local otherSys = showComparison and current or nil

	ui.withFont(pionillium.body, function()
		ui.text(lui.COMMODITY_TRADE_ANALYSIS_SYSTEM)

		local iconSize = Vector2(ui.getTextLineHeight())
		ui.sameLine(ui.getContentRegion().x - iconSize.x + ui.getWindowPadding().x)
		ui.icon(icons.info, iconSize, colors.fontDim)

		if ui.isItemHovered() then
			ui.withFont(pionillium.details, function()
				ui.customTooltip(function()
					ui.pushTextWrapPos(ui.getTextLineHeight() * 20)
					ui.textWrapped(lui.COMMODITY_TRADE_ANALYSIS_TOOLTIP_1)
					ui.spacing()
					ui.textWrapped(lui.COMMODITY_TRADE_ANALYSIS_TOOLTIP_2)
					ui.popTextWrapPos()
				end)
			end)
		end

		ui.spacing()

		ui.withFont(pionillium.heading, function()
			if showComparison then
				ui.text(current.name)
				ui.sameLine(ui.getContentRegion().x - ui.calcTextSize(selected.name).x)
			end

			ui.text(selected.name)
		end)

		if selected.population <= 0 then
			ui.spacing()
			ui.separator()
			ui.spacing()

			ui.icon(icons.alert_generic, Vector2(ui.getTextLineHeight()), ui.theme.colors.font)
			ui.sameLine()
			ui.text(lc.NO_REGISTERED_INHABITANTS)
		else
			local commList, illegalList = SystemEconView.buildCommodityList(selected, otherSys)
			self:drawCommodityList(commList, illegalList, selected, otherSys)
		end
	end)
end

---@param selected SystemBody
---@param current SystemBody?
function SystemEconView:drawStationComparison(selected, current)
	local showComparison = current ~= selected and current
		and (Game.player["trade_computer_cap"] or 0) > 0

	if not showComparison then current = nil end

	local system = selected.system
	local station = selected.body --[[@as SpaceStation]]
	local otherStation = current and current.body --[[@as SpaceStation?]]

	ui.withFont(pionillium.body, function()
		ui.text(lui.COMMODITY_TRADE_ANALYSIS)
		ui.spacing()

		ui.withFont(pionillium.heading, function()
			if current then
				ui.text(current.name)
				ui.sameLine()

				local spacing = ui.getContentRegion().x - ui.calcTextSize(selected.name).x

				if spacing < 0.0 then
					ui.newLine()
				else
					ui.addCursorPos(Vector2(spacing, 0))
				end
			end

			ui.text(selected.name)
		end)

		if not selected then
			ui.spacing()
			ui.separator()
			ui.spacing()

			ui.icon(icons.alert_generic, Vector2(ui.getTextLineHeight()), ui.theme.colors.font)
			ui.sameLine()
			ui.text(lui.NO_AVAILABLE_DATA)
		else
			local commList, illegalList = SystemEconView.buildStationCommodityList(system, selected, current)
			self:drawCommodityList(commList, illegalList, selected, current)
		end
	end)
end

local commodityOptions = {}
for k, v in pairs(Commodities) do
	table.insert(commodityOptions, k)
end
table.sort(commodityOptions)

function SystemEconView:drawPriceList(key, prices)
	local iconSize = Vector2(ui.getTextLineHeight() + 4)
	local out = nil

	if not ui.beginTable("prices", 3) then return end

	ui.tableSetupColumn("Name", { "WidthStretch" })
	ui.tableSetupColumn("Indicators")
	ui.tableSetupColumn("Amount")

	local currentMarket = self.savedMarkets[Game.player:GetDockedWith().path]
	local currentEntry = currentMarket and currentMarket[key]
	local buyFrom = currentEntry and currentEntry.buy
	local stockFrom = currentEntry and currentEntry.stock

	for i, info in ipairs(prices) do
		ui.tableNextRow()

		ui.tableSetColumnIndex(0)
		ui.alignTextToLineHeight(iconSize.y)
		if ui.selectable(info[1], false, { "SpanAllColumns" }) then out = i end

		ui.tableSetColumnIndex(1)

		local sellTo = info[2]
		local price = sellTo and ui.Format.Money(sellTo) or "—"
		local profit = evaluateTradeRoute(key, buyFrom, sellTo, stockFrom)
		drawIcon(profit, iconSize)

		ui.tableSetColumnIndex(2)
		ui.text(price)
	end

	ui.endTable()

	return out
end

function SystemEconView:drawSystemFinder()
	local selectedIndex = self.selectedCommodity or 1
	local key = commodityOptions[selectedIndex]
	local comm = Commodities[key]
	local commName = lcomm[comm.l10n_key]
	local station = Game.player and Game.player:GetDockedWith()

	if not station then
		ui.withFont(pionillium.body, function()
			ui.textColored(colors.fontDim, "Dock at a starport to compare local buy prices against nearby systems.")
		end)
		return
	end

	ui.withFont(pionillium.body, function()

		ui.horizontalGroup(function()
			if self.compareMode == CompareMode.BySystem then
				if ui.button("[Nearby Systems]") then self.compareMode = CompareMode.ByStation end
			elseif self.compareMode == CompareMode.ByStation then
				if ui.button("[Selected System]") then self.compareMode = CompareMode.BySystem end
			end
			if ui.button("Refresh##finderRefresh") then
				self:ResetFinderCache()
				self.savedMarkets[station.path] = nil
			end
		end)

		if station then
			self:loadMarketData(assert(station:GetSystemBody()))
		end

		ui.nextItemWidth(-1)
		local changed, index = ui.combo("##commodityCombo", selectedIndex - 1, commodityOptions)
		ui.spacing()
		if changed then
			self.selectedCommodity = index + 1
			self.finderSortedKey = nil
			self.finderStationKey = nil
		end


		if not self.savedMarkets[station.path] then
			-- Do nothing
		else
			ui.text(lui.COMMODITY_TRADE_ANALYSIS)
			ui.spacing()

			ui.withFont(pionillium.heading, function()
				local entry = self.savedMarkets[station.path][key]
				local price = entry and entry.buy and ui.Format.Money(entry.buy) or "—"
				ui.text(commName)
				ui.sameLine(ui.getContentRegion().x - ui.calcTextSize(price).x)
				ui.text(price)
			end)

			ui.spacing()
			ui.separator()
			ui.spacing()

			if self.compareMode == CompareMode.BySystem then

				if not self.finderSystems or self.finderOriginPath ~= Game.system.path then
					local nearby = Game.system:GetNearbySystems(20, function(s) return s.numberOfStations > 0 end) or {}
					self.finderOriginPath = Game.system.path
					self.finderPending = nearby
					self.finderIndex = 1
					self.finderTotal = #nearby
					self.finderDone = (#nearby == 0)
					self.finderSystems = {}
					self.finderSortedKey = nil
					self.finderSortedEntries = nil
				end

				if not self.finderDone then
					local processed = 0
					while self.finderIndex <= self.finderTotal and processed < 4 do
						local sys = self.finderPending[self.finderIndex]
						if sys then
							local summary = Economy.GetSystemTradeSummary(sys)
							local prices = {}
							for _, ck in ipairs(commodityOptions) do
								prices[ck] = summary[ck] and summary[ck].bestSellPrice or nil
							end
							table.insert(self.finderSystems, {
								name = sys.name,
								path = sys.path,
								prices = prices,
							})
						end
						self.finderIndex = self.finderIndex + 1
						processed = processed + 1
					end
					if self.finderIndex > self.finderTotal then
						self.finderDone = true
						self.finderPending = nil
					end
					local prog = math.clamp((self.finderIndex - 1) / math.max(1, self.finderTotal), 0.0, 1.0)
					ui.progressBar(prog, Vector2(-1, ui.rescaleUI(16, Vector2(1920, 1080))),
						string.format("Scanning %d / %d systems...", math.min(self.finderIndex - 1, self.finderTotal), self.finderTotal))
				else
					if self.finderSortedKey ~= key or not self.finderSortedEntries then
						local entries = {}
						for _, sysRec in ipairs(self.finderSystems) do
							table.insert(entries, { sysRec.name, sysRec.prices[key], sysRec.path })
						end
						table.sort(entries, function(a, b) return (a[2] or -math.huge) > (b[2] or -math.huge) end)
						self.finderSortedKey = key
						self.finderSortedEntries = entries
					end

					local idx = self:drawPriceList(key, self.finderSortedEntries)
					if idx and Game.sectorView then
						Game.sectorView:SwitchToPath(self.finderSortedEntries[idx][3])
					end
				end

			elseif self.compareMode == CompareMode.ByStation then

				local selected = Game.sectorView and Game.sectorView:GetSelectedSystemPath() or Game.system.path ---@type SystemPath

				if not self.finderStationEntries or self.finderStationSysPath ~= selected or self.finderStationKey ~= key then
					local stations = utils.map_array(selected:GetStarSystem():GetStationPaths(), function(path)
						local sbody = path:GetSystemBody()
						self:loadMarketData(sbody)

						local entry = self.savedMarkets[path][key]
						return { sbody.name, entry and entry.sell or nil, path }
					end)

					table.sort(stations, function(a, b) return (a[2] or -math.huge) > (b[2] or -math.huge) end)
					self.finderStationSysPath = selected
					self.finderStationKey = key
					self.finderStationEntries = stations
				end

				self:drawPriceList(key, self.finderStationEntries)

			end

		end

	end)
end

---@param sbody SystemBody
function SystemEconView:loadMarketData(sbody)
	local system = sbody.system

	if not self.cachedSystems[system.path] then
		Economy.PrecacheSystem(system)
		self.cachedSystems[system.path] = true
	end

	if self.savedMarkets[sbody.path] then return end

	local savedMarket = {}

	for name, comm in pairs(Commodities) do
		savedMarket[name] = {
			buy = Economy.GetStationBuyPrice(sbody, name),
			sell = Economy.GetStationSellPrice(sbody, name),
			stock = Economy.GetStationAvailableStock(sbody, name),
		}
	end

	self.savedMarkets[sbody.path] = savedMarket
end

local function invalidateIfSystemChanged(scan)
	if not scan or not Game.system then return nil end
	if scan.originSystemPath ~= Game.system.path then
		return nil
	end
	return scan
end

local function drawMk2DemandTag(modVal)
	local cls = SystemEconView.ClassifyPrice(modVal)
	if cls and cls[1] then
		ui.textColored(cls[2], string.format("%s (%+.0f%%)", cls[3], modVal))
	elseif type(modVal) == "number" then
		ui.textColored(colors.fontDim, string.format("Neutral (%+.0f%%)", modVal))
	else
		ui.textColored(colors.fontDim, "—")
	end
end

function SystemEconView:drawMk2Scanner()
	if not Game.system or not Game.player then return end

	self.mk2Scan = invalidateIfSystemChanged(self.mk2Scan)
	if not self.mk2Scan then
		self.mk2Results = nil
	end

	local tradable = TradeScanner.GetTradableCommodities()
	local commNames = {}
	for i, item in ipairs(tradable) do
		commNames[i] = item.name
	end
	self.mk2CommodityIdx = math.clamp(self.mk2CommodityIdx or 1, 1, math.max(1, #tradable))

	ui.withFont(pionillium.details, function()
		ui.textColored(colors.fontDim, "Regional system leads (inspect starports in F2, plot jumps manually).")
		ui.spacing()

		local function subModeBtn(id, label)
			local active = (self.mk2Mode == id)
			local variant = active and ui.theme.buttonColors.selected or ui.theme.buttonColors.default
			if ui.button(label .. "##mk2Mode_" .. id, Vector2(0, 0), variant) then
				if self.mk2Mode ~= id then
					self.mk2Mode = id
					self.mk2Results = nil
				end
			end
		end

		ui.horizontalGroup(function()
			subModeBtn("commodity", "By Commodity")
			subModeBtn("exports", "Local Exports")
			subModeBtn("hold", "In Hold")
		end)

		if self.mk2Mode == "commodity" and #commNames > 0 then
			ui.nextItemWidth(-1)
			local changed, idx0 = ui.combo("##mk2CommCombo", self.mk2CommodityIdx - 1, commNames)
			if changed then
				self.mk2CommodityIdx = idx0 + 1
				self.mk2Results = nil
			end
		end

		local newRad, radChanged = ui.sliderInt("Radius (ly)##mk2Rad", self.mk2Radius, 5, TradeScanner.MK2_MAX_RADIUS, "%d ly")
		if radChanged then
			self.mk2Radius = newRad
		end

		local legChanged, newLegalOnly = ui.checkbox("Legal Commodities Only##mk2Legal", not self.mk2IncludeIllegal)
		if legChanged then
			self.mk2IncludeIllegal = not newLegalOnly
			self.mk2Results = nil
		end

		local scanning = self.mk2Scan and not self.mk2Scan.done
		if scanning then
			TradeScanner.StepScan(self.mk2Scan)
			ui.progressBar(self.mk2Scan.progress, Vector2(-1, ui.rescaleUI(16, Vector2(1920, 1080))),
				string.format("Scanning %d / %d systems...", math.min(self.mk2Scan.index - 1, self.mk2Scan.total), self.mk2Scan.total))
			if self.mk2Scan.done then
				self.mk2Results = nil
			end
		else
			if ui.button("Scan Region##mk2ScanBtn", Vector2(-1, 0)) then
				self.mk2Scan = TradeScanner.StartRegionalScan({
					tier = 2,
					radius = self.mk2Radius,
					includeCurrentSystem = true,
				})
				self.mk2Results = nil
				if self.mk2Scan then
					TradeScanner.StepScan(self.mk2Scan)
				end
			end
		end
	end)

	ui.spacing()
	ui.separator()
	ui.spacing()

	if not self.mk2Scan then
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.fontDim, "Press 'Scan Region' to search nearby markets.")
		end)
		return
	end

	if not self.mk2Scan.done then return end

	if not self.mk2Results then
		if self.mk2Mode == "commodity" then
			local item = tradable[self.mk2CommodityIdx]
			self.mk2Results = item and TradeScanner.QueryMk2CommodityLeads(self.mk2Scan, item.id, {
				includeIllegal = self.mk2IncludeIllegal,
				excludeCurrent = true,
				maxResults = 20,
			}) or {}
		else
			self.mk2Results = TradeScanner.QueryMk2LocalLeads(self.mk2Scan, self.mk2Mode, {
				includeIllegal = self.mk2IncludeIllegal,
				maxResults = 20,
			})
		end
	end

	local results = self.mk2Results
	if #results == 0 then
		ui.withFont(pionillium.details, function()
			local msg = self.mk2Mode == "hold"
				and "No cargo in hold or no profitable nearby buyers."
				or "No matching regional leads found."
			ui.textColored(colors.fontDim, msg)
		end)
		return
	end

	sidebarStyle:push()
	ui.child("Mk2LeadsList", Vector2(0, 0), noScrollbar, childFlags, function()
		ui.withFont(pionillium.details, function()
			for i, entry in ipairs(results) do
				local header = self.mk2Mode == "commodity"
					and string.format("%s (%.1f ly)##mk2row_%d", entry.name, entry.dist, i)
					or string.format("%s -> %s (%.1f ly)##mk2row_%d", entry.commodityName, entry.name, entry.dist, i)

				if ui.selectable(header, false) then
					local commId = entry.commodityId or (tradable[self.mk2CommodityIdx] and tradable[self.mk2CommodityIdx].id)
					if commId then
						TradeScanner.SetTrackedCommodity(commId)
					end
					if Game.sectorView and Game.sectorView.SwitchToPath then
						Game.sectorView:SwitchToPath(entry.path)
					end
				end
				if ui.isItemHovered() then
					ui.customTooltip(function()
						ui.text(string.format("%s (%.1f ly) - %d station(s)", entry.name, entry.dist, entry.stationCount or 0))
						ui.textColored(colors.fontDim, string.format("Lawlessness: %.0f%%", (entry.lawlessness or 0) * 100))
						if entry.crisisNote then
							ui.textColored(colors.alertYellow, entry.crisisNote)
						end
						ui.textColored(colors.fontDim, "Click to focus system, then open System Map (F2) to inspect starports.")
					end)
				end

				ui.sameLine(ui.getContentRegion().x - ui.calcTextSize("Major Import (+99%)").x)
				drawMk2DemandTag(entry.maxMod or entry.avgMod)

				if not entry.legal then
					ui.textColored(colors.econIllegalCommodity, "  [ILLEGAL IN SYSTEM]")
				end
				if entry.crisisNote then
					ui.textColored(colors.alertYellow, "  [CRISIS] " .. entry.crisisNote)
				end
			end
		end)
	end)
	sidebarStyle:pop()
end

local MK3_SORT_KEYS = { "total", "unit", "per_ly" }
local MK3_SORT_LABELS = { "Total Profit", "Profit / t", "Profit / ly" }

function SystemEconView:drawMk3Router(autoRouteParams)
	if not Game.system or not Game.player then return end

	self.mk3Scan = invalidateIfSystemChanged(self.mk3Scan)
	if not self.mk3Scan then
		self.mk3Results = nil
	end

	ui.withFont(pionillium.details, function()
		ui.textColored(colors.fontDim, "Single-leg station-to-station trade optimizer.")
		ui.spacing()

		local function subModeBtn(id, label)
			local active = (self.mk3Mode == id)
			local variant = active and ui.theme.buttonColors.selected or ui.theme.buttonColors.default
			if ui.button(label .. "##mk3Mode_" .. id, Vector2(0, 0), variant) then
				if self.mk3Mode ~= id then
					self.mk3Mode = id
					self.mk3Results = nil
				end
			end
		end

		ui.horizontalGroup(function()
			subModeBtn("from_here", "From Here")
			subModeBtn("sell_hold", "Sell Hold")
			subModeBtn("regional_pair", "Regional")
		end)

		local newRad, radChanged = ui.sliderInt("Radius (ly)##mk3Rad", self.mk3Radius, 5, TradeScanner.MK3_MAX_RADIUS, "%d ly")
		if radChanged then
			self.mk3Radius = newRad
		end

		ui.nextItemWidth(-1)
		local sortChanged, newSortIdx = ui.combo("##mk3SortCombo", self.mk3SortIdx, MK3_SORT_LABELS)
		if sortChanged then
			self.mk3SortIdx = newSortIdx
			self.mk3Results = nil
		end

		ui.horizontalGroup(function()
			local legChanged, newLegalOnly = ui.checkbox("Legal Only##mk3Legal", not self.mk3IncludeIllegal)
			if legChanged then
				self.mk3IncludeIllegal = not newLegalOnly
				self.mk3Results = nil
			end
			ui.sameLine()
			local surfChanged, newSurf = ui.checkbox("Surface Ports##mk3Surf", self.mk3IncludeSurface)
			if surfChanged then
				self.mk3IncludeSurface = newSurf
				self.mk3Results = nil
			end
		end)

		local scanning = self.mk3Scan and not self.mk3Scan.done
		if scanning then
			TradeScanner.StepScan(self.mk3Scan)
			ui.progressBar(self.mk3Scan.progress, Vector2(-1, ui.rescaleUI(16, Vector2(1920, 1080))),
				string.format("Scanning %d / %d systems...", math.min(self.mk3Scan.index - 1, self.mk3Scan.total), self.mk3Scan.total))
			if self.mk3Scan.done then
				self.mk3Results = nil
			end
		else
			if ui.button("Scan Trade Routes##mk3ScanBtn", Vector2(-1, 0)) then
				self.mk3Scan = TradeScanner.StartRegionalScan({
					tier = 3,
					radius = self.mk3Radius,
					includeCurrentSystem = true,
				})
				self.mk3Results = nil
				self.mk3StatusMsg = nil
				if self.mk3Scan then
					TradeScanner.StepScan(self.mk3Scan)
				end
			end
		end

		if self.mk3StatusMsg then
			ui.spacing()
			ui.textColored(self.mk3StatusColor, self.mk3StatusMsg)
		end
	end)

	ui.spacing()
	ui.separator()
	ui.spacing()

	if not self.mk3Scan then
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.fontDim, "Press 'Scan Trade Routes' to compute single-leg routes.")
		end)
		return
	end

	if not self.mk3Scan.done then return end

	if not self.mk3Results then
		self.mk3Results = TradeScanner.QueryMk3Routes(self.mk3Scan, self.mk3Mode, {
			includeIllegal = self.mk3IncludeIllegal,
			includeSurface = self.mk3IncludeSurface,
			sortBy = MK3_SORT_KEYS[self.mk3SortIdx + 1] or "total",
			maxResults = 25,
		})
	end

	local results = self.mk3Results
	if #results == 0 then
		ui.withFont(pionillium.details, function()
			local msg = self.mk3Mode == "sell_hold"
				and "No cargo in hold or no buyers within scan radius."
				or "No profitable single-leg routes found matching filters."
			ui.textColored(colors.fontDim, msg)
		end)
		return
	end

	local docked = Game.player:GetDockedWith()

	sidebarStyle:push()
	ui.child("Mk3RoutesList", Vector2(0, 0), noScrollbar, childFlags, function()
		ui.withFont(pionillium.details, function()
			for i, r in ipairs(results) do
				local distLabel = r.isSameSystem and "In-System" or string.format("%.1f ly", r.dist)
				local tonsLabel = r.tradableTons > 0
					and string.format("%dt", r.tradableTons)
					or string.format("0t (cap %dt)", r.maxHoldTons)

				ui.textColored(colors.econProfit, string.format("#%d %s  (+%s/t | Est. %s)",
					i, r.commodityName, ui.Format.Money(r.unitProfit), ui.Format.Money(r.estTotalProfit)))

				if self.mk3Mode == "sell_hold" then
					ui.text(string.format("  Sell: %s (%s) - %s", r.sellStationName, r.sellSystemName, distLabel))
					ui.textColored(colors.fontDim, string.format("  Hold: %dt @ %s/t", r.stock, ui.Format.Money(r.sellPrice)))
				else
					ui.text(string.format("  Buy:  %s (%s) @ %s", r.buyStationName, r.buySystemName, ui.Format.Money(r.buyPrice)))
					ui.text(string.format("  Sell: %s (%s) @ %s (%s)", r.sellStationName, r.sellSystemName, ui.Format.Money(r.sellPrice), distLabel))
					ui.textColored(colors.fontDim, string.format("  Stock: %dt | Load: %s", r.stock, tonsLabel))
				end

				if r.isIllegal then
					ui.textColored(colors.econIllegalCommodity, "  [CONTRABAND]")
				end
				if r.crisisNote then
					ui.textColored(colors.alertYellow, "  [CRISIS] " .. r.crisisNote)
				end

				ui.horizontalGroup(function()
					if self.mk3Mode == "regional_pair" and (not docked or docked.path ~= r.buyStationPath) then
						if ui.button("Plot Buy##mk3Buy_" .. i) then
							local ok, msg = TradeScanner.PlotRouteToStation(r.buyStationPath, autoRouteParams)
							self.mk3StatusMsg = msg
							self.mk3StatusColor = ok and colors.econProfit or colors.alertRed
						end
					end

					local sellBtnLabel = (self.mk3Mode == "regional_pair") and "Plot Sell" or "Plot Route"
					if ui.button(sellBtnLabel .. "##mk3Sell_" .. i) then
						local ok, msg = TradeScanner.PlotRouteToStation(r.sellStationPath, autoRouteParams)
						self.mk3StatusMsg = msg
						self.mk3StatusColor = ok and colors.econProfit or colors.alertRed
					end

					if ui.iconButton("mk3Focus_" .. i, icons.view_internal, "Focus destination system on map") then
						if Game.sectorView and Game.sectorView.SwitchToPath then
							Game.sectorView:SwitchToPath(r.sellSystemPath)
						end
					end
				end)

				ui.spacing()
				ui.separator()
				ui.spacing()
			end
		end)
	end)
	sidebarStyle:pop()
end

local function getCargoSignature(tradable)
	local player = Game.player
	local cargoMgr = player and player:GetComponent('CargoManager')
	if not cargoMgr then return "", false end

	local parts = {}
	local hasCargo = false
	for _, item in ipairs(tradable) do
		local c = cargoMgr:CountCommodity(item.comm) or 0
		if c > 0 then
			hasCargo = true
			table.insert(parts, item.id .. "=" .. tostring(c))
		end
	end
	return table.concat(parts, ";"), hasCargo
end

local function isStationNavTargeted(sbody)
	if not sbody or not Game.player then return false end
	local navTarget = Game.player:GetNavTarget()
	if sbody.physicsBody and navTarget == sbody.physicsBody then
		return true
	end
	local okCSN, CrossSystemNav = pcall(require, 'modules.System.CrossSystemNav')
	if okCSN and CrossSystemNav and CrossSystemNav.IsPendingTarget then
		return CrossSystemNav.IsPendingTarget(sbody)
	end
	return false
end

---@param system StarSystem?
---@param onSelectStation fun(sbody: SystemBody)?
---@param onTargetStation fun(sbody: SystemBody)?
function SystemEconView:drawSystemStationFinder(system, onSelectStation, onTargetStation)
	if not system or not Game.player then return end

	if system.population <= 0 or #system:GetStationPaths() == 0 then
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.fontDim, "No starports in this system.")
		end)
		return
	end

	local tradable = TradeScanner.GetTradableCommodities()
	local commNames = {}
	for i, item in ipairs(tradable) do
		commNames[i] = item.name
	end

	local tracked = TradeScanner.GetTrackedCommodity()
	if tracked and tracked ~= self.sysStationLastTracked then
		self.sysStationLastTracked = tracked
		for i, item in ipairs(tradable) do
			if item.id == tracked then
				self.sysStationCommIdx = i
				break
			end
		end
	end
	self.sysStationCommIdx = math.clamp(self.sysStationCommIdx or 1, 1, math.max(1, #tradable))

	local cargoSig, hasCargo = getCargoSignature(tradable)
	if not self.sysStationSubMode then
		self.sysStationSubMode = hasCargo and "hold" or "commodity"
	end

	ui.withFont(pionillium.details, function()
		local function subBtn(id, label)
			local active = (self.sysStationSubMode == id)
			local variant = active and ui.theme.buttonColors.selected or ui.theme.buttonColors.default
			if ui.button(label .. "##sysStMode_" .. id, Vector2(0, 0), variant) then
				self.sysStationSubMode = id
				self.sysStationCacheKey = nil
			end
		end

		ui.horizontalGroup(function()
			subBtn("hold", "Sell Hold")
			subBtn("commodity", "By Commodity")
		end)

		if self.sysStationSubMode == "commodity" and #commNames > 0 then
			ui.nextItemWidth(-1)
			local changed, idx0 = ui.combo("##sysStCommCombo", self.sysStationCommIdx - 1, commNames)
			if changed then
				self.sysStationCommIdx = idx0 + 1
				self.sysStationCacheKey = nil
			end

			ui.horizontalGroup(function()
				local sellVar = (self.sysStationSide == "sell") and ui.theme.buttonColors.selected or ui.theme.buttonColors.default
				local buyVar = (self.sysStationSide == "buy") and ui.theme.buttonColors.selected or ui.theme.buttonColors.default
				if ui.button("Best Sell To##sysStSideSell", Vector2(0, 0), sellVar) then
					self.sysStationSide = "sell"
					self.sysStationCacheKey = nil
				end
				if ui.button("Best Buy From##sysStSideBuy", Vector2(0, 0), buyVar) then
					self.sysStationSide = "buy"
					self.sysStationCacheKey = nil
				end
			end)
		end
	end)

	ui.spacing()
	ui.separator()
	ui.spacing()

	local selectedItem = tradable[self.sysStationCommIdx]
	local cacheKey = string.format("%s|%s|%s|%s|%s",
		tostring(system.path),
		tostring(self.sysStationSubMode),
		tostring(selectedItem and selectedItem.id or ""),
		tostring(self.sysStationSide),
		cargoSig)

	if self.sysStationCacheKey ~= cacheKey or not self.sysStationCacheData then
		self.sysStationCacheKey = cacheKey
		if self.sysStationSubMode == "hold" then
			self.sysStationCacheData = TradeScanner.QuerySystemHoldBuyers(system)
		else
			self.sysStationCacheData = selectedItem
				and TradeScanner.QuerySystemStations(system, selectedItem.id, self.sysStationSide)
				or { legal = true, stations = {} }
		end
	end

	local function drawStationRow(st, i, suffix, heldTons, isBuySide)
		local typeTag = st.isSurface and "[Surface]" or "[Orbital]"
		local isTargeted = isStationNavTargeted(st.sbody)
		local targetLabel = isTargeted and "✓ Target" or "Target"
		local targetVar = isTargeted and ui.theme.buttonColors.selected or ui.theme.buttonColors.default

		if ui.selectable(string.format("%d. %s %s##sysStRow_%s_%d", i, st.name, typeTag, suffix, i), false) then
			if onSelectStation then onSelectStation(st.sbody) end
		end

		local btnW = ui.calcTextSize("✓ Target").x + 16
		if ui.beginTable("##sysStSub_" .. suffix .. "_" .. i, 2) then
			ui.tableSetupColumn("Info", { "WidthStretch" })
			ui.tableSetupColumn("Action", { "WidthFixed" }, btnW)
			ui.tableNextRow()

			ui.tableNextColumn()
			ui.alignTextToButtonPadding()
			if heldTons then
				ui.textColored(colors.econProfit, string.format("  %s/t (Total: %s)",
					ui.Format.Money(st.price), ui.Format.Money(st.price * heldTons)))
			elseif isBuySide then
				ui.textColored(colors.econMinorExport, string.format("  Buy: %s/t (Stock: %dt)",
					ui.Format.Money(st.price), st.stock or 0))
			else
				ui.textColored(colors.econProfit, string.format("  Sell: %s/t", ui.Format.Money(st.price)))
			end

			ui.tableNextColumn()
			if ui.button(targetLabel .. "##sysStTgt_" .. suffix .. "_" .. i, Vector2(btnW, 0), targetVar) then
				if onTargetStation then onTargetStation(st.sbody) end
			end

			ui.endTable()
		end
	end

	sidebarStyle:push()
	ui.child("SysStationFinderList", Vector2(0, 0), noScrollbar, childFlags, function()
		ui.withFont(pionillium.details, function()
			if self.sysStationSubMode == "hold" then
				local groups = self.sysStationCacheData
				if not groups or #groups == 0 then
					ui.textColored(colors.fontDim, "No tradable cargo in hold. Switch to 'By Commodity' to browse all goods.")
					return
				end

				for gIdx, grp in ipairs(groups) do
					ui.textColored(colors.font, string.format("%s (%dt)", grp.commodityName, grp.heldTons))
					if not grp.legal then
						ui.textColored(colors.econIllegalCommodity, "  [ILLEGAL IN SYSTEM]")
					end
					if #grp.stations == 0 then
						ui.textColored(colors.fontDim, "  No purchasing starports in this system.")
					else
						for i, st in ipairs(grp.stations) do
							drawStationRow(st, i, "g" .. gIdx, grp.heldTons, false)
						end
					end
					ui.spacing()
					ui.separator()
					ui.spacing()
				end
			else
				local data = self.sysStationCacheData
				if data and not data.legal then
					ui.textColored(colors.econIllegalCommodity, "[ILLEGAL IN SYSTEM]")
					ui.spacing()
				end
				local stations = data and data.stations or {}
				if #stations == 0 then
					local msg = (self.sysStationSide == "buy")
						and "No starports supply this commodity in this system."
						or "No starports purchase this commodity in this system."
					ui.textColored(colors.fontDim, msg)
				else
					local isBuySide = (self.sysStationSide == "buy")
					for i, st in ipairs(stations) do
						drawStationRow(st, i, "c", nil, isBuySide)
					end
				end
			end
		end)
	end)
	sidebarStyle:pop()
end

return SystemEconView
