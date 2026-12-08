-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game        = require 'Game'
local Economy     = require 'Economy'
local Commodities = require 'Commodities'
local PlayerState = require 'PlayerState'
local utils       = require 'utils'

local TradeScanner = {}

TradeScanner.MK2_MAX_RADIUS   = 20
TradeScanner.MK3_MAX_RADIUS   = 30
TradeScanner.SYSTEMS_PER_TICK = 4

local function truncateResults(list, maxResults)
	if #list <= maxResults then return list end
	local out = {}
	for i = 1, maxResults do
		out[i] = list[i]
	end
	return out
end
local trackedCommodityId = nil

function TradeScanner.SetTrackedCommodity(commodityId)
	trackedCommodityId = commodityId
end

function TradeScanner.GetTrackedCommodity()
	return trackedCommodityId
end

---Return the highest active Trade Computer tier installed on `ship` (0 if none or unpowered).
---@param ship Ship?
---@return integer
function TradeScanner.GetTier(ship)
	local target = ship or Game.player
	if not target then return 0 end
	return tonumber(target["trade_computer_cap"]) or 0
end

---Return a sorted array of tradable commodities with positive base prices.
---Excludes negative-price / non-purchasable items (e.g. rubbish) so profit/affordability math stays valid.
---@return { id: string, name: string, comm: CommodityType }[]
function TradeScanner.GetTradableCommodities()
	if tradableCommoditiesCache then
		return tradableCommoditiesCache
	end

	local list = {}
	for id, comm in pairs(Commodities) do
		if comm and comm.purchasable ~= false and (comm.price or 0) > 0 then
			table.insert(list, {
				id = id,
				name = comm:GetProperName(),
				comm = comm,
			})
		end
	end

	table.sort(list, function(a, b) return a.name < b.name end)
	tradableCommoditiesCache = list
	return list
end

local function getMacroCrisisInfo(systemName, commodityId, isBuy)
	if not systemName or not commodityId then return 1.0, nil end
	local okMacro, MacroEngine = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
	if okMacro and MacroEngine and MacroEngine.GetCommodityMultiplier then
		local mult, note = MacroEngine.GetCommodityMultiplier(systemName, commodityId, isBuy)
		return mult or 1.0, note
	end
	return 1.0, nil
end

---Start an incremental regional market scan around the player's current system.
---@param opts { tier?: integer, radius?: number, includeCurrentSystem?: boolean }?
---@return table? scanJob
function TradeScanner.StartRegionalScan(opts)
	if not Game.system or not Game.player then return nil end
	opts = opts or {}

	local tier = opts.tier or TradeScanner.GetTier(Game.player)
	if tier < 2 then return nil end

	local maxRadius = tier >= 3 and TradeScanner.MK3_MAX_RADIUS or TradeScanner.MK2_MAX_RADIUS
	local radius = math.clamp(opts.radius or maxRadius, 1, maxRadius)

	local nearby = Game.system:GetNearbySystems(radius, function(s)
		return #s:GetStationPaths() > 0
	end) or {}

	local sysEntries = {}
	local seen = {}

	if opts.includeCurrentSystem ~= false and #Game.system:GetStationPaths() > 0 then
		seen[Game.system.path] = true
		table.insert(sysEntries, {
			system = Game.system,
			dist = 0,
		})
	end

	for _, sys in ipairs(nearby) do
		if sys and sys.path and not seen[sys.path] then
			seen[sys.path] = true
			table.insert(sysEntries, {
				system = sys,
				dist = sys:DistanceTo(Game.system) or 0,
			})
		end
	end

	table.sort(sysEntries, function(a, b) return a.dist < b.dist end)

	local docked = Game.player:GetDockedWith()
	local total = #sysEntries

	return {
		tier = tier,
		radius = radius,
		originSystemPath = Game.system.path,
		originStationPath = docked and docked.path or nil,
		pending = sysEntries,
		index = 1,
		total = total,
		done = (total == 0),
		progress = (total == 0) and 1.0 or 0.0,
		systems = {},
		stations = {},
	}
end

local function processSystemForScan(job, entry)
	local sys = entry.system
	local dist = entry.dist or 0
	local tradable = TradeScanner.GetTradableCommodities()

	if job.tier == 2 then
		-- Tier 2: System-level leads only (no exact station names, exact prices, or stock).
		local summary = Economy.GetSystemTradeSummary(sys)
		local commData = {}
		for _, item in ipairs(tradable) do
			local id = item.id
			local legal = sys:IsCommodityLegal(id)
			local sEntry = summary[id]
			local crisisMult, crisisNote = getMacroCrisisInfo(sys.name, id, false)
			commData[id] = {
				avgMod = sEntry and sEntry.avgMod or nil,
				maxMod = sEntry and sEntry.maxMod or nil,
				minMod = sEntry and sEntry.minMod or nil,
				legal = legal,
				crisisMult = crisisMult,
				crisisNote = crisisNote,
			}
		end

		table.insert(job.systems, {
			path = sys.path,
			name = sys.name,
			dist = dist,
			lawlessness = sys.lawlessness or 0,
			stationCount = #sys:GetStationPaths(),
			commodities = commData,
		})
	else
		-- Tier 3: Full station-level pricing, permissions, and stock.
		local stationPaths = sys:GetStationPaths()
		for _, stPath in ipairs(stationPaths) do
			local sbody = stPath:GetSystemBody()
			if sbody then
				local isSurface = (sbody.type == "STARPORT_SURFACE")
				local commData = {}
				for _, item in ipairs(tradable) do
					local id = item.id
					local legal = sys:IsCommodityLegal(id)
					local canBuyFromStation, canSellToStation = Economy.GetStationTradePermissions(sbody, id)
					local buyPrice = canBuyFromStation and Economy.GetStationBuyPrice(sbody, id) or nil
					local sellPrice = canSellToStation and Economy.GetStationSellPrice(sbody, id) or nil
					local stock = canBuyFromStation and Economy.GetStationAvailableStock(sbody, id) or 0
					local priceMod = Economy.GetStationTotalPriceMod(sbody, id)
					local crisisMult, crisisNote = getMacroCrisisInfo(sys.name, id, false)

					commData[id] = {
						legal = legal,
						canBuy = canBuyFromStation,
						canSell = canSellToStation,
						buyPrice = buyPrice,
						sellPrice = sellPrice,
						stock = stock,
						priceMod = priceMod,
						crisisMult = crisisMult,
						crisisNote = crisisNote,
					}
				end

				table.insert(job.stations, {
					stationPath = stPath,
					stationName = sbody.name,
					systemPath = sys.path,
					systemName = sys.name,
					dist = dist,
					lawlessness = sys.lawlessness or 0,
					isSurface = isSurface,
					commodities = commData,
				})
			end
		end
	end
end

---Advance an incremental scan by up to `maxPerStep` systems.
---@param job table?
---@param maxPerStep integer?
---@return boolean isDone
function TradeScanner.StepScan(job, maxPerStep)
	if not job or job.done then return true end

	local limit = maxPerStep or TradeScanner.SYSTEMS_PER_TICK
	local processed = 0

	while job.index <= job.total and processed < limit do
		local entry = job.pending[job.index]
		if entry and entry.system then
			processSystemForScan(job, entry)
		end
		job.index = job.index + 1
		processed = processed + 1
	end

	if job.index > job.total then
		job.done = true
		job.progress = 1.0
	else
		job.progress = math.clamp((job.index - 1) / math.max(1, job.total), 0.0, 1.0)
	end

	return job.done
end

---Mk 2: Query nearby systems with strong import demand for `commodityId`.
---@param scan table
---@param commodityId string
---@param opts { includeIllegal?: boolean, excludeCurrent?: boolean, maxResults?: integer, minMod?: number }?
---@return table[]
function TradeScanner.QueryMk2CommodityLeads(scan, commodityId, opts)
	if not scan or not commodityId then return {} end
	opts = opts or {}

	local includeIllegal = opts.includeIllegal == true
	local excludeCurrent = opts.excludeCurrent ~= false
	local maxResults = opts.maxResults or 20
	local minMod = opts.minMod or -math.huge

	local results = {}
	for _, sysRec in ipairs(scan.systems or {}) do
		local isCurrent = scan.originSystemPath and sysRec.path == scan.originSystemPath
		if not (excludeCurrent and isCurrent) then
			local c = sysRec.commodities and sysRec.commodities[commodityId]
			if c and (includeIllegal or c.legal) then
				local demandScore = c.maxMod or c.avgMod
				if demandScore and demandScore >= minMod then
					table.insert(results, {
						path = sysRec.path,
						name = sysRec.name,
						dist = sysRec.dist,
						lawlessness = sysRec.lawlessness,
						stationCount = sysRec.stationCount,
						avgMod = c.avgMod,
						maxMod = c.maxMod,
						legal = c.legal,
						crisisMult = c.crisisMult,
						crisisNote = c.crisisNote,
						score = demandScore,
					})
				end
			end
		end
	end

	table.sort(results, function(a, b)
		local sa = a.score or -math.huge
		local sb = b.score or -math.huge
		if sa ~= sb then
			return sa > sb
		end
		if a.dist ~= b.dist then
			return a.dist < b.dist
		end
		return (a.name or "") < (b.name or "")
	end)

	return truncateResults(results, maxResults)
end

---Mk 2: Pair local exported commodities (or cargo in hold) with top nearby importing systems.
---@param scan table
---@param mode "exports"|"hold"
---@param opts { includeIllegal?: boolean, maxResults?: integer }?
---@return table[]
function TradeScanner.QueryMk2LocalLeads(scan, mode, opts)
	if not scan then return {} end
	opts = opts or {}

	local includeIllegal = opts.includeIllegal == true
	local maxResults = opts.maxResults or 20
	local player = Game.player
	local docked = player and player:GetDockedWith()
	local cargoMgr = player and player:GetComponent('CargoManager')
	local tradable = TradeScanner.GetTradableCommodities()

	local candidates = {}

	if mode == "hold" and cargoMgr then
		for _, item in ipairs(tradable) do
			local count = cargoMgr:CountCommodity(item.comm) or 0
			if count > 0 then
				table.insert(candidates, {
					id = item.id,
					name = item.name,
					localMod = nil,
					heldTons = count,
				})
			end
		end
	elseif mode == "exports" then
		local originSbody = docked and docked:GetSystemBody()
		local sysSummary = Game.system and Economy.GetSystemTradeSummary(Game.system)
		for _, item in ipairs(tradable) do
			local id = item.id
			local canBuy = true
			local stock = 1
			local localMod = nil

			if originSbody then
				canBuy = Economy.GetStationTradePermissions(originSbody, id)
				stock = canBuy and Economy.GetStationAvailableStock(originSbody, id) or 0
				localMod = Economy.GetStationTotalPriceMod(originSbody, id)
			elseif sysSummary and sysSummary[id] then
				localMod = sysSummary[id].minMod or sysSummary[id].avgMod
			end

			if canBuy and stock > 0 and localMod and localMod <= -4.0 then
				table.insert(candidates, {
					id = id,
					name = item.name,
					localMod = localMod,
					heldTons = nil,
				})
			end
		end
	end

	local results = {}
	for _, cand in ipairs(candidates) do
		local leads = TradeScanner.QueryMk2CommodityLeads(scan, cand.id, {
			includeIllegal = includeIllegal,
			excludeCurrent = true,
			maxResults = 3,
			minMod = 4.0,
		})
		for _, lead in ipairs(leads) do
			local spread = (lead.maxMod or lead.avgMod or 0) - (cand.localMod or 0)
			table.insert(results, {
				commodityId = cand.id,
				commodityName = cand.name,
				localMod = cand.localMod,
				heldTons = cand.heldTons,
				path = lead.path,
				name = lead.name,
				dist = lead.dist,
				lawlessness = lead.lawlessness,
				stationCount = lead.stationCount,
				avgMod = lead.avgMod,
				maxMod = lead.maxMod,
				legal = lead.legal,
				crisisMult = lead.crisisMult,
				crisisNote = lead.crisisNote,
				spread = spread,
			})
		end
	end

	table.sort(results, function(a, b)
		if a.spread ~= b.spread then
			return a.spread > b.spread
		end
		if a.dist ~= b.dist then
			return a.dist < b.dist
		end
		if a.name ~= b.name then
			return a.name < b.name
		end
		return (a.commodityName or "") < (b.commodityName or "")
	end)

	return truncateResults(results, maxResults)
end

local function computeRouteScore(r, sortBy)
	if sortBy == "unit" then
		return r.unitProfit
	elseif sortBy == "per_ly" then
		return r.profitPerLy
	else
		return r.estTotalProfit
	end
end

---Mk 3: Compute single-leg station-to-station trade routes (no multi-hop).
---@param scan table
---@param mode "from_here"|"sell_hold"|"regional_pair"
---@param opts { includeIllegal?: boolean, includeSurface?: boolean, minStock?: integer, maxLawlessness?: number, sortBy?: "total"|"unit"|"per_ly", maxResults?: integer }?
---@return table[]
function TradeScanner.QueryMk3Routes(scan, mode, opts)
	if not scan then return {} end
	opts = opts or {}

	local includeIllegal = opts.includeIllegal == true
	local includeSurface = opts.includeSurface ~= false
	local minStock = math.max(1, opts.minStock or 1)
	local maxLawlessness = opts.maxLawlessness or 1.0
	local sortBy = opts.sortBy or "total"
	local maxResults = opts.maxResults or 25

	local player = Game.player
	local cargoMgr = player and player:GetComponent('CargoManager')
	local freeCargo = cargoMgr and math.floor(cargoMgr:GetFreeSpace()) or 0
	local money = PlayerState.GetMoney() or 0
	local tradable = TradeScanner.GetTradableCommodities()

	local stations = scan.stations or {}
	local eligibleStations = {}
	for _, st in ipairs(stations) do
		if (includeSurface or not st.isSurface) and (st.lawlessness <= maxLawlessness) then
			table.insert(eligibleStations, st)
		end
	end

	local results = {}
	local distCache = {}
	local function getSysDist(sysA, sysB)
		if sysA == sysB then return 0 end
		local key = tostring(sysA) .. "|" .. tostring(sysB)
		local cached = distCache[key]
		if cached ~= nil then return cached end
		local d = sysA:DistanceTo(sysB) or 0
		distCache[key] = d
		distCache[tostring(sysB) .. "|" .. tostring(sysA)] = d
		return d
	end

	local seenPairs = {}
	local function emitRoute(src, dst, item, cSrc, cDst)
		if dst.stationPath == src.stationPath then return end
		local unitProfit = cDst.sellPrice - cSrc.buyPrice
		if unitProfit < 1.0 then return end

		local pairKey = item.id .. "|" .. tostring(src.stationPath) .. "|" .. tostring(dst.stationPath)
		if seenPairs[pairKey] then return end
		seenPairs[pairKey] = true

		local affordableTons = math.floor(money / cSrc.buyPrice)
		local effectiveHold = math.max(1, freeCargo)
		local maxHoldTons = math.min(cSrc.stock, effectiveHold)
		local tradableTons = (freeCargo > 0) and math.min(cSrc.stock, freeCargo, affordableTons) or 0

		local isSameSystem = (src.systemPath == dst.systemPath)
		local legDist = isSameSystem and 0 or getSysDist(src.systemPath, dst.systemPath)
		local effDist = math.max(legDist, 0.5)
		local totalProfit = (tradableTons > 0 and tradableTons or maxHoldTons) * unitProfit

		table.insert(results, {
			mode = mode,
			commodityId = item.id,
			commodityName = item.name,
			buyStationPath = src.stationPath,
			buyStationName = src.stationName,
			buySystemPath = src.systemPath,
			buySystemName = src.systemName,
			isSurfaceOrigin = src.isSurface,
			sellStationPath = dst.stationPath,
			sellStationName = dst.stationName,
			sellSystemPath = dst.systemPath,
			sellSystemName = dst.systemName,
			isSurfaceDest = dst.isSurface,
			isSameSystem = isSameSystem,
			dist = legDist,
			buyPrice = cSrc.buyPrice,
			sellPrice = cDst.sellPrice,
			unitProfit = unitProfit,
			stock = cSrc.stock,
			tradableTons = tradableTons,
			maxHoldTons = maxHoldTons,
			estTotalProfit = totalProfit,
			profitPerLy = totalProfit / effDist,
			isIllegal = (not cSrc.legal) or (not cDst.legal),
			lawlessness = math.max(src.lawlessness, dst.lawlessness),
			crisisNote = cDst.crisisNote or cSrc.crisisNote,
		})
	end

	if mode == "sell_hold" then
		if not cargoMgr then return {} end
		for _, item in ipairs(tradable) do
			local held = cargoMgr:CountCommodity(item.comm) or 0
			if held > 0 then
				for _, dst in ipairs(eligibleStations) do
					local cDst = dst.commodities[item.id]
					if cDst and cDst.canSell and cDst.sellPrice and cDst.sellPrice > 0 and (includeIllegal or cDst.legal) then
						local isCurrentStation = scan.originStationPath and dst.stationPath == scan.originStationPath
						if not isCurrentStation then
							local unitVal = cDst.sellPrice
							local totalVal = held * unitVal
							local effDist = math.max(dst.dist, 0.5)
							table.insert(results, {
								mode = mode,
								commodityId = item.id,
								commodityName = item.name,
								buyStationPath = scan.originStationPath,
								buyStationName = "Cargo Hold",
								buySystemPath = scan.originSystemPath,
								buySystemName = Game.system and Game.system.name or "",
								sellStationPath = dst.stationPath,
								sellStationName = dst.stationName,
								sellSystemPath = dst.systemPath,
								sellSystemName = dst.systemName,
								isSameSystem = scan.originSystemPath and dst.systemPath == scan.originSystemPath,
								isSurfaceDest = dst.isSurface,
								dist = dst.dist,
								buyPrice = 0,
								sellPrice = unitVal,
								unitProfit = unitVal,
								stock = held,
								tradableTons = held,
								maxHoldTons = held,
								estTotalProfit = totalVal,
								profitPerLy = totalVal / effDist,
								isIllegal = not cDst.legal,
								lawlessness = dst.lawlessness,
								crisisNote = cDst.crisisNote,
							})
						end
					end
				end
			end
		end
	elseif mode == "from_here" then
		local sources = {}
		if scan.originStationPath then
			for _, st in ipairs(stations) do
				if st.stationPath == scan.originStationPath then
					table.insert(sources, st)
					break
				end
			end
		else
			for _, st in ipairs(eligibleStations) do
				if scan.originSystemPath and st.systemPath == scan.originSystemPath then
					table.insert(sources, st)
				end
			end
		end

		for _, src in ipairs(sources) do
			for _, item in ipairs(tradable) do
				local id = item.id
				local cSrc = src.commodities[id]
				if cSrc and cSrc.canBuy and cSrc.buyPrice and cSrc.buyPrice > 0
					and (cSrc.stock or 0) >= minStock and (includeIllegal or cSrc.legal)
				then
					for _, dst in ipairs(eligibleStations) do
						local cDst = dst.commodities[id]
						if cDst and cDst.canSell and cDst.sellPrice and (includeIllegal or cDst.legal) then
							emitRoute(src, dst, item, cSrc, cDst)
						end
					end
				end
			end
		end
	else
		-- regional_pair: O(S * C) commodity-bucketed search to avoid O(S^2 * C) hang
		local minBulkStock = math.max(minStock, math.min(math.max(1, freeCargo), 20))
		for _, item in ipairs(tradable) do
			local id = item.id
			local buyList = {}
			local sellList = {}
			local sysBest = {}

			for _, st in ipairs(eligibleStations) do
				local c = st.commodities[id]
				if c and (includeIllegal or c.legal) then
					if c.canBuy and c.buyPrice and c.buyPrice > 0 and (c.stock or 0) >= minStock then
						table.insert(buyList, { st = st, c = c })
						local sb = sysBest[st.systemPath]
						if not sb then
							sb = { src = st, cSrc = c }
							sysBest[st.systemPath] = sb
						elseif not sb.src or c.buyPrice < sb.cSrc.buyPrice then
							sb.src = st
							sb.cSrc = c
						end
					end
					if c.canSell and c.sellPrice and c.sellPrice > 0 then
						table.insert(sellList, { st = st, c = c })
						local sb = sysBest[st.systemPath]
						if not sb then
							sb = { dst = st, cDst = c }
							sysBest[st.systemPath] = sb
						elseif not sb.dst or c.sellPrice > sb.cDst.sellPrice then
							sb.dst = st
							sb.cDst = c
						end
					end
				end
			end

			if #buyList > 0 and #sellList > 0 then
				table.sort(buyList, function(a, b)
					if a.c.buyPrice ~= b.c.buyPrice then
						return a.c.buyPrice < b.c.buyPrice
					end
					if a.c.stock ~= b.c.stock then
						return a.c.stock > b.c.stock
					end
					return a.st.stationName < b.st.stationName
				end)

				table.sort(sellList, function(a, b)
					if a.c.sellPrice ~= b.c.sellPrice then
						return a.c.sellPrice > b.c.sellPrice
					end
					return a.st.stationName < b.st.stationName
				end)

				local topSrc = {}
				local topSrcSeen = {}
				for i = 1, math.min(8, #buyList) do
					local entry = buyList[i]
					topSrc[#topSrc + 1] = entry
					topSrcSeen[entry.st.stationPath] = true
				end
				if freeCargo > 1 then
					local bulkCount = 0
					for i = 1, #buyList do
						local entry = buyList[i]
						if entry.c.stock >= minBulkStock and not topSrcSeen[entry.st.stationPath] then
							topSrc[#topSrc + 1] = entry
							topSrcSeen[entry.st.stationPath] = true
							bulkCount = bulkCount + 1
							if bulkCount >= 4 then break end
						end
					end
				end

				local dstLimit = math.min(8, #sellList)
				for _, srcEntry in ipairs(topSrc) do
					for j = 1, dstLimit do
						local dstEntry = sellList[j]
						emitRoute(srcEntry.st, dstEntry.st, item, srcEntry.c, dstEntry.c)
					end
				end

				-- Also emit the best intra-system pair per system for high Profit/ly trades
				for _, sb in pairs(sysBest) do
					if sb.src and sb.dst then
						emitRoute(sb.src, sb.dst, item, sb.cSrc, sb.cDst)
					end
				end
			end
		end
	end

	table.sort(results, function(a, b)
		local sa = computeRouteScore(a, sortBy)
		local sb = computeRouteScore(b, sortBy)
		if sa ~= sb then
			return sa > sb
		end
		if a.dist ~= b.dist then
			return a.dist < b.dist
		end
		if a.commodityName ~= b.commodityName then
			return a.commodityName < b.commodityName
		end
		return (a.sellStationName or "") < (b.sellStationName or "")
	end)

	return truncateResults(results, maxResults)
end

---Mk 3: Find the single best buyer station for `commodityId` within the scanned region.
---@param scan table
---@param commodityId string
---@param buyPriceHere number?
---@param opts { includeIllegal?: boolean, includeSurface?: boolean }?
---@return table?
function TradeScanner.QueryMk3BestBuyerForCommodity(scan, commodityId, buyPriceHere, opts)
	if not scan or not commodityId then return nil end
	opts = opts or {}

	local includeIllegal = opts.includeIllegal == true
	local includeSurface = opts.includeSurface ~= false
	local best = nil

	for _, st in ipairs(scan.stations or {}) do
		local isCurrent = scan.originStationPath and st.stationPath == scan.originStationPath
		if not isCurrent and (includeSurface or not st.isSurface) then
			local c = st.commodities and st.commodities[commodityId]
			if c and c.canSell and c.sellPrice and c.sellPrice > 0 and (includeIllegal or c.legal) then
				local unitProfit = buyPriceHere and (c.sellPrice - buyPriceHere) or c.sellPrice
				if not best or c.sellPrice > best.sellPrice then
					best = {
						stationPath = st.stationPath,
						stationName = st.stationName,
						systemPath = st.systemPath,
						systemName = st.systemName,
						dist = st.dist,
						isSameSystem = scan.originSystemPath and st.systemPath == scan.originSystemPath,
						isSurface = st.isSurface,
						sellPrice = c.sellPrice,
						unitProfit = unitProfit,
						legal = c.legal,
						crisisNote = c.crisisNote,
					}
				end
			end
		end
	end

	return best
end

---Plot a hyperspace route (if remote) and queue exact starport auto-lock via CrossSystemNav.
---@param stationPath SystemPath
---@param routeOpts { maxJumpDist?: number, findFuelStar?: boolean, maxLawlessness?: number, factionFilter?: string, switchMap?: boolean }?
---@return boolean ok
---@return string message
function TradeScanner.PlotRouteToStation(stationPath, routeOpts)
	if not stationPath then
		return false, "Invalid destination station."
	end
	routeOpts = routeOpts or {}

	local okSbody, sbody = pcall(function() return stationPath:GetSystemBody() end)
	if not okSbody or not sbody then
		return false, "Unable to resolve destination starport."
	end

	local destSysPath = stationPath:SystemOnly()
	local okCSN, CrossSystemNav = pcall(require, 'modules.System.CrossSystemNav')

	-- Same-system destination: lock directly without invoking hyperspace AutoRoute.
	if Game.system and destSysPath:IsSameSystem(Game.system.path) then
		if okCSN and CrossSystemNav and CrossSystemNav.SetPendingTarget then
			local okSet, msg = CrossSystemNav.SetPendingTarget(sbody)
			if okSet then
				return true, string.format("Nav target locked: %s", sbody.name)
			end
			return false, msg or "Failed to lock local station."
		end
		return false, "CrossSystemNav unavailable."
	end

	local player = Game.player
	if not player or not player:GetInstalledHyperdrive() then
		return false, "No hyperdrive installed."
	end

	local sectorView = Game.sectorView
	if not sectorView then
		return false, "Sector map unavailable."
	end

	local maxJump = routeOpts.maxJumpDist or 0
	local findFuelStar = routeOpts.findFuelStar or false
	local maxLawless = routeOpts.maxLawlessness or 1.0
	local factionFilter = routeOpts.factionFilter or ""

	local result = sectorView:AutoRoute(Game.system.path, destSysPath, maxJump, findFuelStar, maxLawless, factionFilter)
	if result == "NO_DRIVE" then
		return false, "No hyperdrive installed."
	elseif result ~= "OKAY" then
		return false, string.format("No valid jump route found to %s.", sbody.system and sbody.system.name or "system")
	end

	local okPlanner, hyperJumpPlanner = pcall(require, 'pigui.modules.hyperjump-planner')
	if okPlanner and hyperJumpPlanner and hyperJumpPlanner.updateRouteList then
		hyperJumpPlanner.updateRouteList()
	end

	if okCSN and CrossSystemNav and CrossSystemNav.SetPendingTarget then
		CrossSystemNav.SetPendingTarget(sbody)
	end

	if routeOpts.switchMap ~= false and sectorView.SwitchToPath then
		pcall(function() sectorView:SwitchToPath(destSysPath) end)
	end

	local sysName = (sbody.system and sbody.system.name) or "destination"
	return true, string.format("Route plotted to %s (%s). Starport queued for auto-lock.", sbody.name, sysName)
end

---Rank all stations in `system` for a single commodity (`"sell"` = best buyer from player, `"buy"` = cheapest seller to player).
---@param system StarSystem
---@param commodityId string
---@param side "sell"|"buy"?
---@return { legal: boolean, stations: table[] }
function TradeScanner.QuerySystemStations(system, commodityId, side)
	if not system or not commodityId then
		return { legal = true, stations = {} }
	end

	side = (side == "buy") and "buy" or "sell"
	Economy.PrecacheSystem(system)

	local legal = system:IsCommodityLegal(commodityId)
	local stations = {}

	for _, stPath in ipairs(system:GetStationPaths()) do
		local sbody = stPath:GetSystemBody()
		if sbody then
			local canBuyFromStation, canSellToStation = Economy.GetStationTradePermissions(sbody, commodityId)
			local price = nil
			local stock = 0
			local canTrade = false

			if side == "sell" then
				canTrade = canSellToStation == true
				price = canTrade and Economy.GetStationSellPrice(sbody, commodityId) or nil
			else
				stock = canBuyFromStation and (Economy.GetStationAvailableStock(sbody, commodityId) or 0) or 0
				canTrade = (canBuyFromStation == true) and (stock > 0)
				price = canTrade and Economy.GetStationBuyPrice(sbody, commodityId) or nil
			end

			if canTrade and price and price > 0 then
				table.insert(stations, {
					sbody = sbody,
					path = stPath,
					name = sbody.name,
					isSurface = (sbody.type == "STARPORT_SURFACE"),
					price = price,
					stock = stock,
					priceMod = Economy.GetStationTotalPriceMod(sbody, commodityId),
					canTrade = true,
				})
			end
		end
	end

	if side == "sell" then
		table.sort(stations, function(a, b)
			if a.price ~= b.price then
				return a.price > b.price
			end
			return a.name < b.name
		end)
	else
		table.sort(stations, function(a, b)
			if a.price ~= b.price then
				return a.price < b.price
			end
			return a.name < b.name
		end)
	end

	return {
		legal = legal,
		stations = stations,
	}
end

---Rank stations in `system` for every tradable commodity currently in the player's cargo hold.
---@param system StarSystem
---@return table[]
function TradeScanner.QuerySystemHoldBuyers(system)
	if not system or not Game.player then return {} end

	local cargoMgr = Game.player:GetComponent('CargoManager')
	if not cargoMgr then return {} end

	local tradable = TradeScanner.GetTradableCommodities()
	local groups = {}

	for _, item in ipairs(tradable) do
		local held = cargoMgr:CountCommodity(item.comm) or 0
		if held > 0 then
			local res = TradeScanner.QuerySystemStations(system, item.id, "sell")
			local bestPrice = res.stations[1] and res.stations[1].price or 0
			table.insert(groups, {
				commodityId = item.id,
				commodityName = item.name,
				heldTons = held,
				legal = res.legal,
				stations = res.stations,
				bestTotal = held * bestPrice,
			})
		end
	end

	table.sort(groups, function(a, b)
		if a.bestTotal ~= b.bestTotal then
			return a.bestTotal > b.bestTotal
		end
		return a.commodityName < b.commodityName
	end)

	return groups
end

return TradeScanner
