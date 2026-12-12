-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game = require 'Game'
local Lang = require 'Lang'
local Format = require 'Format'
local Commodities = require 'Commodities'
local Economy     = require 'Economy'
local PlayerState = require 'PlayerState'
local StationStorage = require 'modules.StationStorage.StationStorage'

local ui = require 'pigui'
local pionillium = ui.fonts.pionillium
local orbiteer = ui.fonts.orbiteer
local PiImage = require 'pigui.libs.image'

local ModalWindow = require 'pigui.libs.modal-win'
local TableWidget = require 'pigui.libs.table'
local SortBar     = require 'pigui.libs.sort-bar'
local PageLayout  = require 'pigui.libs.page-layout'
local EconView    = require 'pigui.modules.system-econ-view'
local TradeScanner = require 'TradeScanner'

local l = Lang.GetResource("ui-core")

local COMMODITY_SORT_KEYS = {
	{ id = "name",  label = l.COMMODITY,  defaultDir = 1 },
	{ id = "buy",   label = l.BUY_PRICE,  defaultDir = 1 },
	{ id = "sell",  label = l.SELL_PRICE, defaultDir = -1 },
	{ id = "stock", label = l.IN_STOCK,   defaultDir = -1 },
	{ id = "hold",  label = l.IN_HOLD,    defaultDir = -1 },
}

local Vector2 = _G.Vector2
local Color = _G.Color

local baseWidgetSizes = {
	rescaleVector = Vector2(1, 1),
	buySellSize = Vector2(160, 36),
	fontSizeLarge = 22.5, -- pionillium.large.size,
	fontSizeXLarge = 27, -- pionillium.xlarge.size,
	iconSize = Vector2(0, 22.5 * 1.5),
	smallButton = Vector2(80, 44),
	bigButton = Vector2(100, 44),
	confirmButtonSize = Vector2(384, 48),
	windowGutter = 16
}

local commodityIconSize = Vector2(24.0, 20.0)

local vZero = Vector2(0, 0)
local textColorDefault = Color(255, 255, 255)
local textColorWarning = Color(255, 255, 0)
local textColorError = Color(255, 0, 0)

local colorVariant = {
	[true] = ui.theme.buttonColors.selected,
	[false] = ui.theme.buttonColors.default
}

local function get_pricemod(itemType, price)
	return (price / itemType.price - 1) * 100
end

local function getCrisisCommodityMultiplier(commodityName, isBuy)
	if not Game.system or not Game.system.name then return 1.0, nil end
	local okMacro, MacroEngine = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
	if not okMacro or not MacroEngine then return 1.0, nil end
	if MacroEngine.GetCommodityMultiplier then
		return MacroEngine.GetCommodityMultiplier(Game.system.name, commodityName, isBuy)
	end
	return 1.0, nil
end

local function GetStationTradePermissions(station, commodityName)
	return Economy.GetStationTradePermissions(station, commodityName)
end

local CommodityMarketWidget = {}

function CommodityMarketWidget.New(id, title, config)
	config = config or {}
	config.style = config.style or {}
	config.style.size = config.style.size or Vector2(0,0)
	config.itemTypes = config.itemTypes or { Commodities }
	config.columnCount = config.columnCount or 6

	config.initTable = config.initTable or function(self)
		local scrollbarPad = 16
		local tableW = self.style.size.x - scrollbarPad
		local col0W = math.floor(commodityIconSize.x + 8)
		local col2W = 95
		local col3W = 95
		local col4W = 70
		local col5W = 105
		local col6W = 1
		local col1W = math.max(120, tableW - (col0W + col2W + col3W + col4W + col5W + col6W))

		ui.setColumnWidth(0, col0W)
		ui.setColumnWidth(1, col1W)
		ui.setColumnWidth(2, col2W)
		ui.setColumnWidth(3, col3W)
		ui.setColumnWidth(4, col4W)
		ui.setColumnWidth(5, col5W)
		ui.setColumnWidth(6, col6W)
	end

	-- Adds a text column to the UI table with the given alignment
	--  - txt - the text to display
	--  - align - the horizontal alignment the text should have:
	--          - "LEFT" (default if not specified)
	--          - "MIDDLE", useful for table heading row
	--          - "RIGHT", best for numbers
	config.columnText = config.columnText or function(txt, align)
		local posX = 0
		txt = txt or ''
		align = align or "LEFT"

		if align == "RIGHT" then
			posX = ui.getColumnWidth() - ui.calcTextSize(txt).x - ui.getItemSpacing().x
		elseif align == "MIDDLE" then
			posX = (ui.getColumnWidth() - ui.calcTextSize(txt).x - ui.getItemSpacing().x) / 2
		else -- default alignment is "LEFT"
			-- no need to adjust the position
		end
		ui.addCursorPos(Vector2(posX, 0))
		ui.text(txt)
		ui.nextColumn()
	end

	config.renderHeaderRow = config.renderHeaderRow or function(_)
		config.columnText('')
		config.columnText(l.COMMODITY, "MIDDLE")
		config.columnText(l.BUY_PRICE, "MIDDLE")
		config.columnText(l.SELL_PRICE, "MIDDLE")
		config.columnText(l.IN_STOCK, "MIDDLE")
		config.columnText(l.IN_HOLD, "MIDDLE")
	end

	config.renderItem = config.renderItem or function(self, item)
		if(self.icons[item.icon_name] == nil) then
			self.icons[item.icon_name] = PiImage.New("icons/goods/".. item.icon_name ..".png")
		end
		self.icons[item.icon_name]:Draw(commodityIconSize)
		ui.nextColumn()

		ui.withStyleVars({ItemSpacing = (self.style.itemSpacing / 2)}, function()
			local sbody = self.station and self.station:GetSystemBody()
			local pricemod = (sbody and Economy.GetStationTotalPriceMod(sbody, item.name))
				or Economy.NormalizeCommodityPriceMod(item.price, Economy.GetCommodityPriceMod(self.station.path, item.name, self.station:GetCommodityMarket()))

			ui.text(item:GetProperName())

			local cls = EconView.ClassifyPrice(pricemod)

			if cls then
				ui.sameLine()
				ui.addCursorPos(Vector2(ui.getContentRegion().x - ui.getTextLineHeightWithSpacing(), 0))

				ui.icon(cls[1], Vector2(ui.getTextLineHeight()), cls[2])
				ui.setItemTooltip(string.format("%s (%+.1f%% avg)", cls[3], pricemod))
			end

			ui.nextColumn()

			local canSellToPlayer, canBuyFromPlayer = GetStationTradePermissions(self.station, item.name)

			local buyPriceText = canSellToPlayer and Format.Money(config.getBuyPrice(self, item)) or "—"
			local sellPriceText = canBuyFromPlayer and Format.Money(config.getSellPrice(self, item)) or "—"
			local stockVal = config.getStock(self, item)
			local stockText = canSellToPlayer and tostring(stockVal) or "—"

			config.columnText(buyPriceText, "RIGHT")
			config.columnText(sellPriceText, "RIGHT")
			config.columnText(stockText, "RIGHT")
			local n = self.cargoMgr:CountCommodity(item)
			local vault = self.station and StationStorage.GetVault(self.station)
			local vQty = (vault and vault.cargo and vault.cargo[item.name]) or 0
			local holdStr = ""
			if n > 0 and vQty > 0 then
				holdStr = string.format("%d [V:%d]", n, vQty)
			elseif n > 0 then
				holdStr = tostring(n)
			elseif vQty > 0 then
				holdStr = string.format("[V:%d]", vQty)
			end
			config.columnText(holdStr, "RIGHT")
		end)
	end

	config.canDisplayItem = config.canDisplayItem or function (self, commodity)
		local vault = self.station and StationStorage.GetVault(self.station)
		if vault and vault.cargo and (vault.cargo[commodity.name] or 0) > 0 then
			return true
		end
		local okPenal, PenalSystem = pcall(require, 'modules.Penal.PenalSystem')
		if okPenal and PenalSystem and PenalSystem.IsPrisonStation(self.station) then
			return PenalSystem.IsPrisonCommodity(commodity.name)
		end
		local isLegal = Game.system:IsCommodityLegal(commodity.name)
		local facName = Game.system and Game.system.faction and Game.system.faction.name
		if facName then
			local okPE, PoliticsEngine = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
			if okPE and PoliticsEngine and PoliticsEngine.GetContrabandPolicy then
				local okP, pol = pcall(PoliticsEngine.GetContrabandPolicy, facName)
				if okP and pol then
					if pol.extraIllegal and pol.extraIllegal[commodity.name] then
						isLegal = false
					elseif pol.loosened and pol.loosened[commodity.name] then
						isLegal = true
					end
				end
			end
		end
		return commodity.purchasable and isLegal
	end
	config.borders = false

	-- how much of this item do we have in stock?
    config.getStock = config.getStock or function (self, commodity)
		if not self.station or (self.station.exists and not self.station:exists()) then return 0 end
		return Economy.GetStationAvailableStock(self.station, commodity.name)
    end

	local usesDefaultPricing = (config.getBuyPrice == nil and config.getSellPrice == nil)

    -- what do we charge for this item if we are buying
    config.getBuyPrice = config.getBuyPrice or function (self, commodity)
		if not self.station or (self.station.exists and not self.station:exists()) then return commodity.price end
		return Economy.GetStationBuyPrice(self.station, commodity.name, true) or commodity.price
    end

    -- what do we get for this item if we are selling
    config.getSellPrice = config.getSellPrice or function (self, commodity)
		if not self.station or (self.station.exists and not self.station:exists()) then return commodity.price end
		return Economy.GetStationSellPrice(self.station, commodity.name, true) or commodity.price
    end

	config.onClickBuy = config.onClickBuy or function(self, commodity)
		local canSellToPlayer = GetStationTradePermissions(self.station, commodity.name)
		return canSellToPlayer
	end

	config.onClickSell = config.onClickSell or function(self, commodity)
		local _, canBuyFromPlayer = GetStationTradePermissions(self.station, commodity.name)
		return canBuyFromPlayer
	end

	config.bought = config.bought or function (self, commodity, tradeamount)
		local count = tradeamount or 1
        self.station:AddCommodityStock(commodity, -count)
		local okSE, StockExchange = pcall(require, 'modules.Economy.StockExchange')
		if okSE and StockExchange and StockExchange.RecordLocalCommerce then
			StockExchange.RecordLocalCommerce({
				kind = "PLAYER_TRADE",
				commodity = commodity and commodity.name,
				tons = count,
				signedTons = count,
			})
		end
		local okPE, PoliticsEngine = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
		if okPE and PoliticsEngine and PoliticsEngine.RecordMarketTrade and self.station and self.station.path then
			pcall(PoliticsEngine.RecordMarketTrade, self.station.path:SystemOnly(), commodity and commodity.name, -count, "PLAYER_TRADE")
		end
    end

    config.sold = config.sold or function (self, commodity, tradeamount)
		local count = tradeamount or 1
        self.station:AddCommodityStock(commodity, count)
		local okSE, StockExchange = pcall(require, 'modules.Economy.StockExchange')
		if okSE and StockExchange and StockExchange.RecordLocalCommerce then
			StockExchange.RecordLocalCommerce({
				kind = "PLAYER_TRADE",
				commodity = commodity and commodity.name,
				tons = count,
				signedTons = -count,
			})
		end
		local okPE, PoliticsEngine = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
		if okPE and PoliticsEngine and PoliticsEngine.RecordMarketTrade and self.station and self.station.path then
			pcall(PoliticsEngine.RecordMarketTrade, self.station.path:SystemOnly(), commodity and commodity.name, count, "PLAYER_TRADE")
		end
    end

	config.onClickItem = config.onClickItem or function(s,e,_)
		s.selectedItem = e
		s.tradeModeBuy = true
		s:ChangeTradeAmount(-s.tradeAmount)
		s:Refresh()
	end

	config.sortingFunction = config.sortingFunction or function (c1, c2)
		return c1:GetName() < c2:GetName()
	end

	local self = TableWidget.New(id, title, config)

	self.popup = config.popup or ModalWindow.New('popupMsg' .. id, function()
        ui.text(self.popup.msg)
        ui.dummy(Vector2((ui.getContentRegion().x - 100) / 2, 0))
        ui.sameLine()
        if ui.button("OK", Vector2(100, 0)) then
            self.popup:close()
        end
    end)

	self.icons = {}
	self._usesDefaultPricing = usesDefaultPricing
	self.tradeModeBuy = true
	self.selectedItem = nil
	self.tradeAmount = 0
	self.tradeText = ''
	self.textColorDefault = Color(255, 255, 255)
	self.textColorWarning = Color(255, 255, 0)
	self.textColorError = Color(255, 0, 0)
	self.tradeTextColor = textColorDefault

	self.cargoMgr = nil
	self.station = nil
	self.sortId = "name"
	self.sortDir = 1

	self.funcs.getStock = config.getStock
	self.funcs.getBuyPrice = config.getBuyPrice
	self.funcs.getSellPrice = config.getSellPrice
	self.funcs.onClickBuy = config.onClickBuy
	self.funcs.onClickSell = config.onClickSell
	self.funcs.bought = config.bought
	self.funcs.sold = config.sold

	self.style.defaults = {
		itemSpacing = self.itemSpacing
	}

	setmetatable(self, {
		__index = CommodityMarketWidget,
		class = "UI.CommodityMarketWidget",
	})

	self:SetSize(self.style.size)
	return self
end

local function getBatchBuyTotal(self, item, qty)
	if qty <= 0 then return 0, 0 end
	if self._usesDefaultPricing and self.station and (not self.station.exists or self.station:exists()) and Economy.GetBatchBuyCost then
		local tot, avg = Economy.GetBatchBuyCost(self.station, item.name, qty, true)
		if tot then return tot, avg end
	end
	local unitP = self.funcs.getBuyPrice(self, item)
	return unitP * qty, unitP
end

local function getBatchSellTotal(self, item, qty)
	if qty <= 0 then return 0, 0 end
	if self._usesDefaultPricing and self.station and (not self.station.exists or self.station:exists()) and Economy.GetBatchSellRevenue then
		local tot, avg = Economy.GetBatchSellRevenue(self.station, item.name, qty, true)
		if tot then return tot, avg end
	end
	local unitP = self.funcs.getSellPrice(self, item)
	return unitP * qty, unitP
end

function CommodityMarketWidget:ChangeTradeAmount(delta)
	if self.selectedItem == nil then
		return
	end

	--get price of commodity after applying local effects of import/export modifiers
	local price = 0

	--do you have any money?
	local playerCash = PlayerState.GetMoney()

	--blank value, needs to be initialized or later on lua will complain
	local stock

	if self.tradeModeBuy then
		price = self.funcs.getBuyPrice(self, self.selectedItem)
		stock = self.funcs.getStock(self, self.selectedItem)

		if stock == 0 then
			self.tradeText = l.NONE_FOR_SALE_IN_THIS_STATION
			self.tradeTextColor = textColorError
			return
		end

		if price > playerCash then
			self.tradeText = l.INSUFFICIENT_FUNDS
			self.tradeTextColor = textColorWarning
			return
		end
	else
		price = self.funcs.getSellPrice(self, self.selectedItem)
		stock = self.cargoMgr:CountCommodity(self.selectedItem)
	end

	--we cant trade more units than we have in stock
	--we dont trade in negative quantities
	local wantamount = math.clamp(self.tradeAmount + delta, 0, stock)

	--how much would the desired amount of merchandise cost?
	local tradecost = self.tradeModeBuy
		and getBatchBuyTotal(self, self.selectedItem, wantamount)
		or getBatchSellTotal(self, self.selectedItem, wantamount)

	--another empty initialized
	self.tradeText = ''
	if self.tradeModeBuy then
		-- TODO: use a volume-based metric rather than a mass-based metric
		local playerfreecargo = self.cargoMgr:GetFreeSpace()

		local tradecargo = (self.selectedItem.mass or 1) * wantamount
		if playerfreecargo < tradecargo then
			wantamount = math.min(wantamount, math.floor(playerfreecargo / self.selectedItem.mass))
			tradecost = getBatchBuyTotal(self, self.selectedItem, wantamount)
		end

		if tradecost > playerCash then
			for _ = 1, 3 do
				if wantamount <= 0 or tradecost <= playerCash then break end
				local estUnit = math.max(1, tradecost / math.max(1, wantamount))
				wantamount = math.min(wantamount - 1, math.floor(playerCash / estUnit))
				tradecost = getBatchBuyTotal(self, self.selectedItem, wantamount)
			end
			if tradecost > playerCash and wantamount > 0 then
				wantamount = math.max(0, wantamount - 1)
			end
		end
		self.tradeText = l.MARKET_BUYLINE
	else --mode = sell
		--if market price is negative make sure player wont go below zero credits after the deal
		if (playerCash + tradecost) < 0 then
			wantamount = self.tradeAmount --kludge, ignore the delta unless player has finances to cover the deal
			--if player starts at 0 quantity, presses +100 to "sell" radioactives but only has
			--enough credits to sell 5, this kludge will ignore the +100 completely
			--todo: change amount to 5 instead
		end

		self.tradeText = l.MARKET_SELLINE
	end
	--wantamount is now checked and modified to a safe bounded amount
	self.tradeAmount = wantamount

	--current cost of market order if user confirms the deal
	tradecost = self.tradeModeBuy
		and getBatchBuyTotal(self, self.selectedItem, self.tradeAmount)
		or getBatchSellTotal(self, self.selectedItem, self.tradeAmount)

	--its possible to get to this line without tradetext being initialized unless done 30 rows up
	self.tradeText = string.interp(self.tradeText,{ amount = string.format("%d", self.tradeAmount), price = Format.Money(tradecost)})
	self.tradeTextColor = self.textColorDefault
end

-- Player confirmed purchase order
function CommodityMarketWidget:DoBuy(customQty)
	local qty = customQty or self.tradeAmount
	if qty <= 0 then return end
	local orderAmount, price = getBatchBuyTotal(self, self.selectedItem, qty)
	local stock = self.funcs.getStock(self, self.selectedItem)
	local playerfreecargo = self.cargoMgr:GetFreeSpace()

	if orderAmount > PlayerState.GetMoney() then
		self.popup.msg = l.YOU_NOT_ENOUGH_MONEY
		self.popup:open()
		return
	end

	if qty > stock then
		self.popup.msg = l.ITEM_IS_OUT_OF_STOCK
		self.popup:open()
		return
	end

	local tradecargo = (self.selectedItem.mass or 1) * qty
	if playerfreecargo < tradecargo then
		self.popup.msg = l.SHIP_IS_FULLY_LADEN
		self.popup:open()
		return
	end

	if not self.funcs.onClickBuy(self, self.selectedItem) then
		return
	end

	assert(self.cargoMgr:AddCommodity(self.selectedItem, qty))
	PlayerState.AddMoney(-orderAmount)

	local cName = self.selectedItem.name or tostring(self.selectedItem)
	local okTax, TaxAuthority = pcall(require, 'modules.Economy.TaxAuthority')
	if okTax and TaxAuthority and TaxAuthority.RecordCommodityPurchase then
		TaxAuthority.RecordCommodityPurchase(cName, qty, price)
	end

	local okFlightLog, FlightLog = pcall(require, 'modules.FlightLog.FlightLog')
	if okFlightLog and FlightLog and FlightLog.RecordTransaction then
		FlightLog.RecordTransaction({
			category = "TRADE",
			title = string.format("Procured %dt %s (%s)", qty, cName, Format.Money(-orderAmount)),
			amount = -orderAmount,
			details = {
				{ "Commodity Item", cName },
				{ "Order Action", "BUY" },
				{ "Quantity", string.format("%d tons", qty) },
				{ "Unit Price", Format.Money(price) },
				{ "Total Consideration", Format.Money(orderAmount) },
			},
			note = string.format("Purchased %dt %s at %s/ton from starport market.", qty, cName, Format.Money(price))
		})
	end

	self.funcs.bought(self, self.selectedItem, qty)
	self.tradeAmount = 0
	self:Refresh()
end

-- Player confirmed sale order
function CommodityMarketWidget:DoSell(customQty)
	local qty = customQty or self.tradeAmount
	if qty <= 0 then return end
	local owned = self.cargoMgr:CountCommodity(self.selectedItem)
	qty = math.min(qty, owned)
	if qty <= 0 then return end

	local orderamount, price = getBatchSellTotal(self, self.selectedItem, qty)

	if orderamount < 0 and (PlayerState.GetMoney() + orderamount) < 0 then
		self.popup.msg = l.YOU_NOT_ENOUGH_MONEY
		self.popup:open()
		return
	end

	if not self.funcs.onClickSell(self, self.selectedItem) then
		return
	end

	assert(self.cargoMgr:RemoveCommodity(self.selectedItem, qty) == qty)
	PlayerState.AddMoney(orderamount)

	local cName = self.selectedItem.name or tostring(self.selectedItem)
	local okTax, TaxAuthority = pcall(require, 'modules.Economy.TaxAuthority')
	if okTax and TaxAuthority and TaxAuthority.RecordCommoditySale then
		TaxAuthority.RecordCommoditySale(cName, qty, price)
	end

	local okFlightLog, FlightLog = pcall(require, 'modules.FlightLog.FlightLog')
	if okFlightLog and FlightLog and FlightLog.RecordTransaction then
		FlightLog.RecordTransaction({
			category = "TRADE",
			title = string.format("Sold %dt %s (%s%s)", qty, cName, orderamount >= 0 and "+" or "", Format.Money(orderamount)),
			amount = orderamount,
			details = {
				{ "Commodity Item", cName },
				{ "Order Action", "SELL" },
				{ "Quantity", string.format("%d tons", qty) },
				{ "Unit Price", Format.Money(price) },
				{ "Gross Sale Proceeds", Format.Money(orderamount) },
			},
			note = string.format("Sold %dt %s at %s/ton to starport market.", qty, cName, Format.Money(price))
		})
	end

	self.funcs.sold(self, self.selectedItem, qty)

	local okMacro, MacroEngine = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
	if okMacro and MacroEngine and MacroEngine.DeliverConstructionCommodity then
		local stTarget = (self.station and self.station.path) or (Game.system and Game.system.name)
		local okDel, accepted, deltaPct, proj = pcall(MacroEngine.DeliverConstructionCommodity, stTarget, cName, qty, "Commander")
		if okDel and accepted and accepted > 0 and proj then
			local okComms, Comms = pcall(require, 'Comms')
			if okComms and Comms and Comms.Message then
				Comms.Message(
					string.format("Staging Depot credited %dt %s toward %s (%s: %.1f%%).",
						accepted, cName, proj.targetName or "Frontier", proj.status == "CONVOY_TRANSIT" and "Convoy Launched" or "Staging", proj.progress or 0),
					proj.factionName .. " Logistics"
				)
			end
		end
	end

	self.tradeAmount = 0
	self:Refresh()
end

function CommodityMarketWidget:TradeMenu()
	if not self.selectedItem then
		ui.withFont(orbiteer.heading, function()
			ui.textColored(ui.theme.colors.uiPrimaryLight, "COMMODITY TRANSACTION DESK")
		end)
		ui.separator()
		ui.spacing()
		ui.textColored(ui.theme.colors.fontDim, "Select a commodity from the market exchange list to inspect local demand, unit pricing, and execute trade orders.")
		return
	end

	do
		local panelW = ui.getContentRegion().x
		local item = self.selectedItem
		local canSellToPlayer, canBuyFromPlayer, reasonSellDisabled, reasonBuyDisabled = GetStationTradePermissions(self.station, item.name)
		local stock = canSellToPlayer and self.funcs.getStock(self, item) or 0
		local owned = self.cargoMgr:CountCommodity(item)
		local buyPrice = self.funcs.getBuyPrice(self, item)
		local sellPrice = self.funcs.getSellPrice(self, item)
		local playerMoney = PlayerState.GetMoney()
		local freeCargo = self.cargoMgr:GetFreeSpace()

		-- 1. Commodity Title Header Row
		if self.icons[item.icon_name] == nil then
			self.icons[item.icon_name] = PiImage.New("icons/goods/" .. item.icon_name .. ".png")
		end

		ui.columns(2, "tradeMenuItemTitle", false)
		ui.setColumnWidth(0, commodityIconSize.x + 12)
		self.icons[item.icon_name]:Draw(commodityIconSize)
		ui.nextColumn()
		ui.withFont(orbiteer.heading, function()
			ui.textColored(ui.theme.colors.uiPrimaryLight, item:GetProperName())
		end)
		ui.columns(1, "", false)
		ui.spacing()

		-- Crisis / Price Trend alerts
		local sbody = self.station and self.station:GetSystemBody()
		local pricemod = (sbody and Economy.GetStationTotalPriceMod(sbody, item.name))
			or get_pricemod(item, self.station:GetCommodityPrice(item))
		local cls = EconView.ClassifyPrice(pricemod)
		if cls and self.tradeComputer > 0 then
			ui.textColored(ui.theme.colors.fontDim, l.INTERSTELLAR_TRADE_AVG .. ": ")
			ui.sameLine()
			ui.icon(cls[1], Vector2(ui.getTextLineHeight()), cls[2])
			ui.sameLine()
			ui.textColored(cls[2], string.format("%s (%+.1f%% avg)", cls[3], pricemod))
		end

		if self.tradeComputer >= 2 and (item.price or 0) ~= 0 then
			if not self.regionalScan then
				self.regionalScan = TradeScanner.StartRegionalScan({
					tier = self.tradeComputer,
					includeCurrentSystem = true,
				})
			end
			if self.regionalScan and not self.regionalScan.done then
				TradeScanner.StepScan(self.regionalScan, 3)
				ui.withFont(pionillium.details, function()
					ui.textColored(ui.theme.colors.fontDim, "Scanning regional markets...")
				end)
			elseif self.regionalScan and self.regionalScan.done then
				ui.withFont(pionillium.details, function()
					if self.tradeComputer == 2 then
						local leads = TradeScanner.QueryMk2CommodityLeads(self.regionalScan, item.name, {
							includeIllegal = false,
							excludeCurrent = true,
							maxResults = 2,
							minMod = 4.0,
						})
						if #leads > 0 then
							local parts = {}
							for _, lead in ipairs(leads) do
								local tag = (lead.maxMod or lead.avgMod or 0) >= 10 and "Major Import" or "Minor Import"
								table.insert(parts, string.format("%s (%.1f ly, %s)", lead.name, lead.dist, tag))
							end
							ui.textColored(ui.theme.colors.econMinorImport, "Regional Lead (Mk 2): " .. table.concat(parts, " | "))
						else
							ui.textColored(ui.theme.colors.fontDim, "Regional Lead (Mk 2): No strong regional buyers within 20 ly")
						end
					elseif self.tradeComputer >= 3 then
						local best = TradeScanner.QueryMk3BestBuyerForCommodity(
							self.regionalScan, item.name, canSellToPlayer and buyPrice or nil, {
								includeIllegal = false,
								includeSurface = true,
							})
						if best then
							local distStr = best.isSameSystem and "In-System" or string.format("%.1f ly", best.dist)
							local profitStr = canSellToPlayer and buyPrice
								and string.format(" (%s%s/t)", best.unitProfit >= 0 and "+" or "", Format.Money(best.unitProfit))
								or ""
							ui.textColored(ui.theme.colors.econProfit, string.format("Best Buyer (Mk 3): %s (%s, %s) @ %s%s",
								best.stationName, best.systemName, distStr, Format.Money(best.sellPrice), profitStr))
							ui.sameLine()
							if ui.button("Plot Sell Route##mktPlotBtn") then
								local ok, msg = TradeScanner.PlotRouteToStation(best.stationPath, { switchMap = false })
								self.plotStatusMsg = msg
								self.plotStatusColor = ok and ui.theme.colors.econProfit or ui.theme.colors.alertRed
							end
							if self.plotStatusMsg then
								ui.textColored(self.plotStatusColor or ui.theme.colors.font, self.plotStatusMsg)
							end
						else
							ui.textColored(ui.theme.colors.fontDim, "Best Buyer (Mk 3): No legal buyer within 30 ly")
						end
					end
				end)
			end
		end

		local okMacro, MacroEngine = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
		if okMacro and MacroEngine and MacroEngine.GetStagingProjectForStation and Game.system then
			local proj = MacroEngine.GetStagingProjectForStation((self.station and self.station.path) or Game.system.name)
			local mItem = proj and proj.manifest and proj.manifest[item.name]
			if mItem and (mItem.delivered or 0) < (mItem.required or 0) then
				local rem = (mItem.required or 0) - (mItem.delivered or 0)
				ui.textColored(ui.theme.colors.econMajorImport,
					string.format("STAGING DEPOT MANIFEST: %dt needed for %s (%.1f%% staged)",
						rem, proj.targetName or "Frontier", proj.progress or 0))
			end
		end

		local mult, cNote = getCrisisCommodityMultiplier(item.name, true)
		if cNote then
			ui.textColored(ui.theme.colors.alertYellow, cNote)
		end

		ui.spacing()
		ui.withFont(pionillium.body, function()
			ui.textWrapped(item:GetDescription())
		end)

		ui.spacing()
		ui.separator()
		ui.spacing()

		-- 2. Market Inventory & Cargo Summary
		ui.textColored(ui.theme.colors.uiPrimaryLight, "MARKET INVENTORY & CARGO HOLD STATUS:")
		ui.columns(2, "##commStatusCols", false)
		ui.textColored(ui.theme.colors.fontDim, "Station Market Stock:")
		if canSellToPlayer then
			ui.text(string.format("%d tons in stock @ %s / ton", stock, Format.Money(buyPrice)))
		else
			ui.textColored(ui.theme.colors.alertYellow, "Station does not supply this commodity")
			if reasonSellDisabled then
				ui.withFont(pionillium.details, function()
					ui.textColored(ui.theme.colors.fontDim, reasonSellDisabled)
				end)
			end
		end
		ui.nextColumn()

		ui.textColored(ui.theme.colors.fontDim, "In Your Cargo Hold:")
		if owned > 0 then
			if canBuyFromPlayer then
				local totalVal = owned * sellPrice
				local valCol = totalVal >= 0 and ui.theme.colors.econProfit or ui.theme.colors.alertYellow
				ui.textColored(valCol, string.format("%d tons owned (@ %s = %s)", owned, Format.Money(sellPrice), Format.Money(totalVal)))
			else
				ui.textColored(ui.theme.colors.alertYellow, string.format("%d tons owned (Station does not buy this)", owned))
				if reasonBuyDisabled then
					ui.withFont(pionillium.details, function()
						ui.textColored(ui.theme.colors.fontDim, reasonBuyDisabled)
					end)
				end
			end
		else
			ui.textColored(ui.theme.colors.fontDim, string.format("0 tons (Hold Free: %d tons)", freeCargo))
		end
		ui.columns(1)

		ui.spacing()
		ui.separator()
		ui.spacing()

		-- 3. Dedicated Owned Cargo Liquidation (Quick Sell)
		if owned > 0 then
			ui.textColored(Color(255, 170, 50, 255), "OWNED CARGO LIQUIDATION:")
			if canBuyFromPlayer then
				ui.textColored(ui.theme.colors.fontDim, "Instant liquidation of cargo currently loaded in your vessel's hold:")

				local qSellBtns = {
					{ frac = 0.25, label = "25%" },
					{ frac = 0.50, label = "50%" },
					{ frac = 1.00, label = string.format("SELL ALL (%d TONS)", owned) },
				}
				local qSp = 6
				local qW = math.floor((panelW - (#qSellBtns - 1) * qSp) / #qSellBtns)
				for i, sb in ipairs(qSellBtns) do
					local sQty = math.max(1, math.floor(owned * sb.frac + 0.0001))
					if sb.frac >= 0.99 then sQty = owned end
					local sProceeds = sQty * sellPrice
					local canAffordFee = (sProceeds >= 0) or ((playerMoney + sProceeds) >= 0)
					local bLabel = canAffordFee
						and string.format("%s (%s)##qSell%d", sb.label, Format.Money(sProceeds), i)
						or string.format("%s (INSUFFICIENT FUNDS)##qSell%d", sb.label, i)
					local qVariant = canAffordFee and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled
					if ui.button(bLabel, Vector2(qW, 28), qVariant) and canAffordFee then
						self:DoSell(sQty)
					end
					if i < #qSellBtns then ui.sameLine(nil, qSp) end
				end
				ui.newLine()
			else
				ui.withStyleColors({
					Button = ui.theme.buttonColors.disabled.normal,
					ButtonHovered = ui.theme.buttonColors.disabled.normal,
					ButtonActive = ui.theme.buttonColors.disabled.normal,
					Text = ui.theme.colors.fontDim
				}, function()
					ui.button("STATION DOES NOT PURCHASE THIS COMMODITY##disSellAll", Vector2(panelW, 28), nil, reasonBuyDisabled or "Local starport authority does not purchase this commodity")
				end)
			end
			ui.spacing()
			ui.separator()
			ui.spacing()
		end

		-- 3b. Resident Storage Vault Transfer (Home Port or Withdraw-Only Former Residency)
		local depositAllowed = StationStorage.IsDepositAllowed(self.station)
		local vault = self.station and StationStorage.GetVault(self.station)
		local vaultQty = (vault and vault.cargo and vault.cargo[item.name]) or 0
		if depositAllowed or vaultQty > 0 then
			local maxVaultCargo = StationStorage.GetLimits()
			local usedVaultCargo = StationStorage.GetVaultCargoUsed(vault)
			ui.textColored(ui.theme.colors.uiPrimaryLight, "RESIDENT STORAGE VAULT TRANSFER:")
			ui.text(string.format("Stored in Vault: %d tons  |  Vault Capacity: %dt / %dt%s",
				vaultQty, usedVaultCargo, maxVaultCargo,
				depositAllowed and "" or "  (Withdraw Only)"))

			local vSp = 6
			local vBtnW = math.floor((panelW - 2 * vSp) / 3)
			if depositAllowed and owned > 0 then
				local freeVault = math.max(0, maxVaultCargo - usedVaultCargo)
				local s1 = math.min(1, owned, freeVault)
				local s10 = math.min(10, owned, freeVault)
				local sAll = math.min(owned, freeVault)
				if ui.button(string.format("STORE %dt##commVaultStore1", s1), Vector2(vBtnW, 28), s1 > 0 and ui.theme.buttonColors.dark or ui.theme.buttonColors.disabled) and s1 > 0 then
					StationStorage.DepositCargoFromFlagship(self.station, item.name, s1)
					self:Refresh()
				end
				ui.sameLine(nil, vSp)
				if ui.button(string.format("STORE %dt##commVaultStore10", s10), Vector2(vBtnW, 28), s10 > 0 and ui.theme.buttonColors.dark or ui.theme.buttonColors.disabled) and s10 > 0 then
					StationStorage.DepositCargoFromFlagship(self.station, item.name, s10)
					self:Refresh()
				end
				ui.sameLine(nil, vSp)
				if ui.button(string.format("STORE ALL (%dt)##commVaultStoreAll", sAll), Vector2(vBtnW, 28), sAll > 0 and ui.theme.buttonColors.dark or ui.theme.buttonColors.disabled) and sAll > 0 then
					StationStorage.DepositCargoFromFlagship(self.station, item.name, sAll)
					self:Refresh()
				end
			end

			if vaultQty > 0 then
				local unitMass = item.mass or 1
				local maxTake = math.min(vaultQty, math.floor(freeCargo / unitMass))
				local t1 = math.min(1, maxTake)
				local t10 = math.min(10, maxTake)
				local tAll = maxTake
				if ui.button(string.format("TAKE %dt##commVaultTake1", t1), Vector2(vBtnW, 28), t1 > 0 and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled) and t1 > 0 then
					StationStorage.WithdrawCargoToFlagship(self.station, item.name, t1)
					self:Refresh()
				end
				ui.sameLine(nil, vSp)
				if ui.button(string.format("TAKE %dt##commVaultTake10", t10), Vector2(vBtnW, 28), t10 > 0 and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled) and t10 > 0 then
					StationStorage.WithdrawCargoToFlagship(self.station, item.name, t10)
					self:Refresh()
				end
				ui.sameLine(nil, vSp)
				if ui.button(string.format("TAKE ALL (%dt)##commVaultTakeAll", tAll), Vector2(vBtnW, 28), tAll > 0 and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled) and tAll > 0 then
					StationStorage.WithdrawCargoToFlagship(self.station, item.name, tAll)
					self:Refresh()
				end
			end

			ui.spacing()
			ui.separator()
			ui.spacing()
		end

		-- 4. Order Quantity Counter
		ui.textColored(ui.theme.colors.uiPrimaryLight, "CUSTOM TRANSACTION ORDER DESK:")
		local maxBuy = canSellToPlayer and math.max(0, math.min(stock, freeCargo, buyPrice > 0 and math.floor(playerMoney / buyPrice) or stock)) or 0
		local maxLimit = math.max(maxBuy, canBuyFromPlayer and owned or 0)
		if maxLimit <= 0 then maxLimit = 1 end

		local qSp = 6
		local qNudge = { -100, -10, -1, 0, 1, 10, 100 }
		local qBtnW = math.floor((panelW - (#qNudge - 1) * qSp) / #qNudge)
		for i, nVal in ipairs(qNudge) do
			if nVal == 0 then
				if ui.button(l.RESET .. "##CommReset", Vector2(qBtnW, 26)) then
					self.tradeAmount = 0
				end
			else
				local signStr = nVal > 0 and "+" or ""
				if ui.button(signStr .. tostring(nVal) .. "##CommNudge", Vector2(qBtnW, 26)) then
					self.tradeAmount = math.clamp(self.tradeAmount + nVal, 0, maxLimit)
				end
			end
			if i < #qNudge then ui.sameLine(nil, qSp) end
		end
		ui.newLine()

		ui.spacing()
		local buyTotal = self.tradeAmount * buyPrice
		local sellTotal = self.tradeAmount * sellPrice
		ui.text(string.format("Order Quantity: %d tons  |  Purchase Cost: %s  |  Sale Proceeds: %s",
			self.tradeAmount,
			canSellToPlayer and Format.Money(buyTotal) or "N/A",
			canBuyFromPlayer and Format.Money(sellTotal) or "N/A"))
		ui.spacing()

		-- 5. Direct Action Buttons
		if owned > 0 then
			local actW = math.floor((panelW - 12) / 2)

			-- BUY BUTTON
			if not canSellToPlayer then
				ui.withStyleColors({
					Button = ui.theme.buttonColors.disabled.normal,
					ButtonHovered = ui.theme.buttonColors.disabled.normal,
					ButtonActive = ui.theme.buttonColors.disabled.normal,
					Text = ui.theme.colors.fontDim
				}, function()
					ui.button("NOT SUPPLIED##DoBuyDis", Vector2(actW, 36), nil, reasonSellDisabled or "Station does not supply this commodity")
				end)
			else
				local canBuy = (self.tradeAmount > 0 and self.tradeAmount <= maxBuy and buyTotal <= playerMoney)
				local buyText = string.format("BUY %d TONS (%s)##DoBuyBtn", self.tradeAmount, Format.Money(buyTotal))
				if not canBuy and self.tradeAmount > 0 then
					if buyTotal > playerMoney then buyText = "INSUFFICIENT FUNDS"
					elseif self.tradeAmount > freeCargo then buyText = "HOLD FULL"
					elseif self.tradeAmount > stock then buyText = "OUT OF STOCK" end
				end
				local buyVariant = canBuy and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled
				if ui.button(buyText, Vector2(actW, 36), buyVariant) then
					if canBuy then self:DoBuy(self.tradeAmount) end
				end
			end
			ui.sameLine(nil, 12)

			-- SELL BUTTON
			if not canBuyFromPlayer then
				ui.withStyleColors({
					Button = ui.theme.buttonColors.disabled.normal,
					ButtonHovered = ui.theme.buttonColors.disabled.normal,
					ButtonActive = ui.theme.buttonColors.disabled.normal,
					Text = ui.theme.colors.fontDim
				}, function()
					ui.button("NOT PURCHASED##DoSellDis", Vector2(actW, 36), nil, reasonBuyDisabled or "Station does not purchase this commodity")
				end)
			else
				local canSell = (self.tradeAmount > 0 and self.tradeAmount <= owned) and (sellTotal >= 0 or (playerMoney + sellTotal) >= 0)
				local sellText = string.format("SELL %d TONS (%s)##DoSellBtn", self.tradeAmount, Format.Money(sellTotal))
				if self.tradeAmount > 0 and not canSell then
					if self.tradeAmount > owned then
						sellText = "EXCEEDS HOLD QUANTITY"
					else
						sellText = "INSUFFICIENT FUNDS"
					end
				end
				local sellVariant = canSell and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled
				if ui.button(sellText, Vector2(actW, 36), sellVariant) then
					if canSell then self:DoSell(self.tradeAmount) end
				end
			end
		else
			-- BUY BUTTON ONLY (HOLD EMPTY)
			if not canSellToPlayer then
				ui.withStyleColors({
					Button = ui.theme.buttonColors.disabled.normal,
					ButtonHovered = ui.theme.buttonColors.disabled.normal,
					ButtonActive = ui.theme.buttonColors.disabled.normal,
					Text = ui.theme.colors.fontDim
				}, function()
					ui.button("STATION DOES NOT SUPPLY THIS COMMODITY##DoBuyDisFull", Vector2(panelW, 36), nil, reasonSellDisabled or "Station does not supply this commodity")
				end)
			else
				local canBuy = (self.tradeAmount > 0 and self.tradeAmount <= maxBuy and buyTotal <= playerMoney)
				local buyText = string.format("BUY %d TONS (%s)##DoBuyBtn", self.tradeAmount, Format.Money(buyTotal))
				if self.tradeAmount == 0 then
					buyText = "SELECT QUANTITY ABOVE TO PURCHASE"
				elseif not canBuy then
					if buyTotal > playerMoney then buyText = "INSUFFICIENT FUNDS"
					elseif self.tradeAmount > freeCargo then buyText = "CARGO HOLD FULL"
					elseif self.tradeAmount > stock then buyText = "STATION OUT OF STOCK" end
				end
				local buyVariant = canBuy and ui.theme.buttonColors.default or ui.theme.buttonColors.disabled
				if ui.button(buyText, Vector2(panelW, 36), buyVariant) then
					if canBuy then self:DoBuy(self.tradeAmount) end
				end
			end
		end
	end
end

function CommodityMarketWidget:SetSize(size)
	size = Vector2(math.max(size.x, 100), math.max(size.y, 100))
	if self.style.widgetSize ~= size then
		self.style.widgetSize = size
		self.style.size = Vector2(math.floor(size.x * 0.45), size.y)

		self.style.widgetSizes = ui.rescaleUI(
			baseWidgetSizes,
			Vector2(1592, 654), --Size the Commodity Market was scaled to during design
			true,
			size
		)

		self.itemSpacing = ui.rescaleUI(
			self.style.defaults.itemSpacing,
			Vector2(1592, 654), --Size the Commodity Market was scaled to during design
			true,
			size
		)
	end
end

function CommodityMarketWidget:SortItems()
	if not self.items or #self.items <= 1 then return end
	local sortId = self.sortId or "name"
	local sortDir = self.sortDir or 1
	local values = {}
	local names = {}

	for _, item in ipairs(self.items) do
		names[item] = item:GetProperName()
		if sortId == "name" then
			values[item] = names[item]
		elseif sortId == "buy" then
			local canSellToPlayer = GetStationTradePermissions(self.station, item.name)
			values[item] = canSellToPlayer and self.funcs.getBuyPrice(self, item) or nil
		elseif sortId == "sell" then
			local _, canBuyFromPlayer = GetStationTradePermissions(self.station, item.name)
			values[item] = canBuyFromPlayer and self.funcs.getSellPrice(self, item) or nil
		elseif sortId == "stock" then
			local canSellToPlayer = GetStationTradePermissions(self.station, item.name)
			values[item] = canSellToPlayer and self.funcs.getStock(self, item) or nil
		elseif sortId == "hold" then
			values[item] = self.cargoMgr and self.cargoMgr:CountCommodity(item) or 0
		end
	end

	table.sort(self.items, function(a, b)
		local cmp = SortBar.compareValues(values[a], values[b], sortDir)
		if cmp ~= nil then return cmp end
		local tie = SortBar.compareValues(names[a], names[b], 1)
		if tie ~= nil then return tie end
		return false
	end)
end

function CommodityMarketWidget:Refresh()
	---@type CargoManager
	self.cargoMgr = Game.player:GetComponent('CargoManager')
	self.station = Game.player:GetDockedWith()
	self.tradeComputer = TradeScanner.GetTier(Game.player)
	self.plotStatusMsg = nil

	local stationPath = self.station and self.station.path or nil
	if self.tradeComputer < 2 then
		self.regionalScan = nil
	elseif not self.regionalScan
		or self.regionalScan.tier ~= self.tradeComputer
		or self.regionalScan.originStationPath ~= stationPath
	then
		self.regionalScan = TradeScanner.StartRegionalScan({
			tier = self.tradeComputer,
			includeCurrentSystem = true,
		})
	end

	self.items = {}

	for k, comm in pairs(Commodities) do
		if self.funcs.canDisplayItem(self, comm) then
			table.insert(self.items, comm)
		end
	end

	self:SortItems()
end

function CommodityMarketWidget:DrawMarketKey()
	ui.withFont(pionillium.details, function()
		local iconSize = Vector2(ui.getTextLineHeight())
		local keys = {
			{ ui.theme.icons.econ_major_import, ui.theme.colors.econMajorImport, "Major Import",
				"High Demand (+10% or more): Station buys at premium prices; does not sell to haulers" },
			{ ui.theme.icons.econ_minor_import, ui.theme.colors.econMinorImport, "Minor Import",
				"In Demand (+4% to +10%): Station buys at above-average prices; does not sell to haulers" },
			{ ui.theme.icons.econ_minor_export, ui.theme.colors.econMinorExport, "Minor Export",
				"Surplus / Production (-4% to -10%): Station sells at below-average prices; does not buy from haulers" },
			{ ui.theme.icons.econ_major_export, ui.theme.colors.econMajorExport, "Major Export",
				"High Production (-10% or lower): Station sells at discount prices; does not buy from haulers" },
		}
		local availW = ui.getContentRegion().x
		local curX = 0
		for i, k in ipairs(keys) do
			local itemW = iconSize.x + 4 + ui.calcTextSize(k[3]).x + 12
			if curX > 0 and (curX + itemW) > availW then
				ui.newLine()
				curX = 0
			elseif i > 1 and curX > 0 then
				ui.sameLine(0, 10)
			end
			ui.icon(k[1], iconSize, k[2])
			ui.sameLine(0, 4)
			ui.textColored(k[2], k[3])
			ui.setItemTooltip(k[4])
			curX = curX + itemW
		end
	end)
end

function CommodityMarketWidget:Render(size)
	local docked = Game.player and Game.player:GetDockedWith()
	if not self.items or #self.items == 0 or self.station ~= docked then
		self:Refresh()
	end

	local fullSize = size or ui.getContentRegion()
	self:SetSize(fullSize)

	ui.withStyleVars({ItemSpacing = self.style.itemSpacing}, function()
		PageLayout.drawTwoPanel("MarketListPane##" .. self.id, self.id .. "TradeMenu", function()
			self:DrawMarketKey()
			ui.spacing()
			local newId, newDir, changed = SortBar.draw("CommSort##" .. self.id, COMMODITY_SORT_KEYS, self.sortId, self.sortDir)
			if changed then
				self.sortId = newId
				self.sortDir = newDir
				self:SortItems()
			end
			ui.spacing()
			self.style.size = Vector2(ui.getContentRegion().x, math.max(100, ui.getContentRegion().y))
			ui.withFont(pionillium.body, function()
				TableWidget.render(self)
			end)
		end, function()
			self:TradeMenu()
		end, { leftWinFlags = PageLayout.NO_SCROLL_FLAGS, height = size and size.y or 0 })
	end)
end

return CommodityMarketWidget
