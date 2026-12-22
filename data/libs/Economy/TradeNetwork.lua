-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Commodities = require 'Commodities'
local Economy     = require 'Economy'
local Engine      = require 'Engine'
local Game        = require 'Game'

local TradeNetwork = {}

local MAX_CACHED_SYSTEMS = 4
local networkCache = {}
local networkCacheOrder = {}

local function sysPathKey(path)
	if not path then return "" end
	return string.format("%d,%d,%d,%d", path.sectorX or 0, path.sectorY or 0, path.sectorZ or 0, path.systemIndex or 0)
end

local function stationPathKey(path)
	if not path then return "" end
	return string.format("%d,%d,%d,%d,%d", path.sectorX or 0, path.sectorY or 0, path.sectorZ or 0, path.systemIndex or 0, path.bodyIndex or 0)
end

local function getTradableCommodities()
	local out = {}
	for id, comm in pairs(Commodities) do
		if comm and comm.purchasable ~= false and (comm.price or 0) > 0 then
			table.insert(out, { id = id, comm = comm })
		end
	end
	table.sort(out, function(a, b) return a.id < b.id end)
	return out
end

local function minProfitMargin(basePrice)
	return math.max(6, (basePrice or 20) * 0.03)
end

local function chooseWeightedSample(list, maxSamples, filterFn)
	if not list or #list == 0 then return nil end
	local n = #list
	local sampleCount = math.min(n, maxSamples or 5)
	local candidates = {}
	local totalWeight = 0

	if n <= sampleCount then
		for i = 1, n do
			local item = list[i]
			local ok, scoreMult = filterFn(item)
			if ok then
				local w = math.max(0.01, (item.weight or 1) * (scoreMult or 1))
				table.insert(candidates, { item = item, w = w })
				totalWeight = totalWeight + w
			end
		end
	else
		local pickedIdx = {}
		local tries = 0
		local maxTries = sampleCount * 3
		while #candidates < sampleCount and tries < maxTries do
			tries = tries + 1
			-- Bias slightly toward higher-ranked routes (first half) while preserving diversity
			local idx = (tries <= sampleCount and Engine.rand:Number(1) < 0.65)
				and Engine.rand:Integer(1, math.max(1, math.ceil(n * 0.5)))
				or Engine.rand:Integer(1, n)
			if not pickedIdx[idx] then
				pickedIdx[idx] = true
				local item = list[idx]
				local ok, scoreMult = filterFn(item)
				if ok then
					local w = math.max(0.01, (item.weight or 1) * (scoreMult or 1))
					table.insert(candidates, { item = item, w = w })
					totalWeight = totalWeight + w
				end
			end
		end
	end

	if #candidates == 0 then return nil end
	if #candidates == 1 then return candidates[1].item end

	local r = Engine.rand:Number(0, totalWeight)
	local acc = 0
	for _, c in ipairs(candidates) do
		acc = acc + c.w
		if r <= acc then
			return c.item
		end
	end
	return candidates[#candidates].item
end

---@param stationPath SystemPath
---@param commId string
---@return boolean
function TradeNetwork.IsDestinationFlooded(stationPath, commId)
	if not stationPath or not commId then return false end
	local mkt = Economy.GetStationMarket(stationPath)
	if not mkt or not mkt.stock or type(mkt.stock[commId]) ~= "number" then
		return false
	end
	local eiStock = Economy.GetStationStockEquilibriumFast(stationPath, commId, mkt)
	return mkt.stock[commId] > (eiStock * 1.35)
end

---@param system StarSystem
---@param neighborSystemPaths SystemPath[]?
---@param opts table?
---@return table? network
function TradeNetwork.BuildForSystem(system, neighborSystemPaths, opts)
	if not system or not system.path then return nil end
	opts = opts or {}

	local sysKey = sysPathKey(system.path)
	local now = Game.time or 0
	local cached = networkCache[sysKey]
	if not opts.forceRebuild and cached and math.abs(now - (cached.builtAt or 0)) < 1800 then
		return cached
	end

	local stationPaths = system:GetStationPaths() or {}
	if #stationPaths == 0 then return nil end

	Economy.PrecacheSystem(system)

	local tradable = getTradableCommodities()
	local exporters = {}
	local importers = {}
	for _, item in ipairs(tradable) do
		exporters[item.id] = {}
		importers[item.id] = {}
	end

	local legalLocal = {}
	for _, item in ipairs(tradable) do
		local okL, isLeg = pcall(function() return system:IsCommodityLegal(item.id) end)
		legalLocal[item.id] = (not okL) or (isLeg ~= false)
	end

	-- Step A: Classify local stations into exporters and importers per commodity
	for _, stPath in ipairs(stationPaths) do
		local sbody = stPath:GetSystemBody()
		if sbody then
			for _, item in ipairs(tradable) do
				local id = item.id
				if legalLocal[id] then
					local canSellToPlayer, canBuyFromPlayer = Economy.GetStationTradePermissions(sbody, id)
					if canSellToPlayer then
						local buyP = Economy.GetStationBuyPrice(sbody, id)
						local stock = Economy.GetStationAvailableStock(sbody, id)
						if buyP and stock > 0 then
							table.insert(exporters[id], {
								path = stPath,
								sbody = sbody,
								buyPrice = buyP,
								stock = stock,
							})
						end
					end
					if canBuyFromPlayer then
						local sellP = Economy.GetStationSellPrice(sbody, id)
						if sellP then
							table.insert(importers[id], {
								path = stPath,
								sbody = sbody,
								sellPrice = sellP,
							})
						end
					end
				end
			end
		end
	end

	-- Step B: In-system arbitrage routes
	local localRoutes = {}
	local localRoutesByOrigin = {}
	for _, item in ipairs(tradable) do
		local id = item.id
		local minMargin = minProfitMargin(item.comm.price)
		local exList = exporters[id]
		local imList = importers[id]
		if #exList > 0 and #imList > 0 then
			for _, ex in ipairs(exList) do
				for _, im in ipairs(imList) do
					if ex.path ~= im.path then
						local margin = im.sellPrice - ex.buyPrice
						if margin >= minMargin then
							local w = margin * math.sqrt(math.max(10, ex.stock))
							local route = {
								kind = "local",
								commodityId = id,
								basePrice = item.comm.price,
								fromStationPath = ex.path,
								toStationPath = im.path,
								fromSystemPath = system.path,
								toSystemPath = system.path,
								baseMargin = margin,
								distLy = 0,
								weight = w,
							}
							table.insert(localRoutes, route)
							local oKey = stationPathKey(ex.path)
							localRoutesByOrigin[oKey] = localRoutesByOrigin[oKey] or {}
							table.insert(localRoutesByOrigin[oKey], route)
						end
					end
				end
			end
		end
	end

	table.sort(localRoutes, function(a, b) return a.weight > b.weight end)
	if #localRoutes > 64 then
		for i = #localRoutes, 65, -1 do
			localRoutes[i] = nil
		end
	end
	for oKey, list in pairs(localRoutesByOrigin) do
		table.sort(list, function(a, b) return a.weight > b.weight end)
		if #list > 12 then
			for i = #list, 13, -1 do
				list[i] = nil
			end
		end
	end

	-- Step C: Dedicated Interstellar Corridors (up to 14 closest populated neighbors)
	local neighbors = {}
	local rawPaths = neighborSystemPaths
	if not rawPaths then
		local okN, nearP = pcall(function() return system:GetNearbySystemPaths(22, true, 16) end)
		rawPaths = okN and nearP or {}
	end

	for _, np in ipairs(rawPaths or {}) do
		if np and np ~= system.path then
			local okS, nsys = pcall(function() return np:GetStarSystem() end)
			if okS and nsys and #(nsys:GetStationPaths() or {}) > 0 then
				local okD, distLy = pcall(function() return system.path:DistanceTo(nsys.path) end)
				table.insert(neighbors, {
					system = nsys,
					sysPath = nsys.path,
					distLy = (okD and distLy) or 10.0,
					summary = Economy.GetSystemTradeSummary(nsys),
				})
			end
		end
		if #neighbors >= 14 then break end
	end
	table.sort(neighbors, function(a, b) return a.distLy < b.distLy end)

	local importCorridors = {}
	local exportCorridors = {}
	local exportCorridorsByOrigin = {}

	for _, item in ipairs(tradable) do
		local id = item.id
		if legalLocal[id] then
			local minMargin = minProfitMargin(item.comm.price)
			local isExclusiveImport = (#exporters[id] == 0)

			-- Dedicated Import Corridors: External Supplier -> Local Importing Station
			if #importers[id] > 0 then
				-- Find best external supplier for this commodity
				local bestSup = nil
				local bestSupScore = -math.huge
				for _, nb in ipairs(neighbors) do
					local okLeg, nbLegal = pcall(function() return nb.system:IsCommodityLegal(id) end)
					if (not okLeg) or (nbLegal ~= false) then
						local sumEntry = nb.summary and nb.summary[id]
						if sumEntry and sumEntry.bestBuyPath and sumEntry.bestBuyPrice and (sumEntry.bestBuyStock or 0) > 0 then
							local score = -sumEntry.bestBuyPrice - nb.distLy * 1.5
							if score > bestSupScore then
								bestSupScore = score
								bestSup = {
									sysPath = nb.sysPath,
									stationPath = sumEntry.bestBuyPath,
									buyPrice = sumEntry.bestBuyPrice,
									stock = sumEntry.bestBuyStock,
									distLy = nb.distLy,
								}
							end
						end
					end
				end

				if bestSup then
					for _, im in ipairs(importers[id]) do
						local margin = im.sellPrice - bestSup.buyPrice
						if margin >= minMargin then
							local exclusivityBoost = isExclusiveImport and 2.5 or 1.0
							local w = margin * exclusivityBoost * math.sqrt(math.max(10, bestSup.stock)) / (1.0 + bestSup.distLy * 0.08)
							table.insert(importCorridors, {
								kind = "import",
								commodityId = id,
								basePrice = item.comm.price,
								fromSystemPath = bestSup.sysPath,
								fromStationPath = bestSup.stationPath,
								toSystemPath = system.path,
								toStationPath = im.path,
								baseMargin = margin,
								distLy = bestSup.distLy,
								isExclusiveImport = isExclusiveImport,
								weight = w,
							})
						end
					end
				end
			end

			-- Dedicated Export Corridors: Local Exporting Station -> External Importing Station
			if #exporters[id] > 0 then
				local bestDest = nil
				local bestDestScore = -math.huge
				for _, nb in ipairs(neighbors) do
					local okLeg, nbLegal = pcall(function() return nb.system:IsCommodityLegal(id) end)
					if (not okLeg) or (nbLegal ~= false) then
						local sumEntry = nb.summary and nb.summary[id]
						if sumEntry and sumEntry.bestSellPath and sumEntry.bestSellPrice then
							local score = sumEntry.bestSellPrice - nb.distLy * 1.5
							if score > bestDestScore then
								bestDestScore = score
								bestDest = {
									sysPath = nb.sysPath,
									stationPath = sumEntry.bestSellPath,
									sellPrice = sumEntry.bestSellPrice,
									distLy = nb.distLy,
								}
							end
						end
					end
				end

				if bestDest then
					for _, ex in ipairs(exporters[id]) do
						local margin = bestDest.sellPrice - ex.buyPrice
						if margin >= minMargin then
							local w = margin * math.sqrt(math.max(10, ex.stock)) / (1.0 + bestDest.distLy * 0.08)
							local corr = {
								kind = "export",
								commodityId = id,
								basePrice = item.comm.price,
								fromSystemPath = system.path,
								fromStationPath = ex.path,
								toSystemPath = bestDest.sysPath,
								toStationPath = bestDest.stationPath,
								baseMargin = margin,
								distLy = bestDest.distLy,
								weight = w,
							}
							table.insert(exportCorridors, corr)
							local oKey = stationPathKey(ex.path)
							exportCorridorsByOrigin[oKey] = exportCorridorsByOrigin[oKey] or {}
							table.insert(exportCorridorsByOrigin[oKey], corr)
						end
					end
				end
			end
		end
	end

	table.sort(importCorridors, function(a, b) return a.weight > b.weight end)
	if #importCorridors > 96 then
		-- Preserve at least the top 2 corridors per commodity for diversity before filling remaining slots
		local kept = {}
		local selected = {}
		local perCommCount = {}
		for _, corr in ipairs(importCorridors) do
			local cnt = perCommCount[corr.commodityId] or 0
			if cnt < 2 then
				perCommCount[corr.commodityId] = cnt + 1
				table.insert(kept, corr)
				selected[corr] = true
			end
		end
		for _, corr in ipairs(importCorridors) do
			if #kept >= 96 then break end
			if not selected[corr] then
				table.insert(kept, corr)
				selected[corr] = true
			end
		end
		importCorridors = kept
	end

	table.sort(exportCorridors, function(a, b) return a.weight > b.weight end)
	for oKey, list in pairs(exportCorridorsByOrigin) do
		table.sort(list, function(a, b) return a.weight > b.weight end)
		if #list > 10 then
			for i = #list, 11, -1 do
				list[i] = nil
			end
		end
	end

	local network = {
		sysPath = system.path,
		sysKey = sysKey,
		builtAt = now,
		localRoutes = localRoutes,
		localRoutesByOrigin = localRoutesByOrigin,
		importCorridors = importCorridors,
		exportCorridors = exportCorridors,
		exportCorridorsByOrigin = exportCorridorsByOrigin,
	}

	networkCache[sysKey] = network
	table.insert(networkCacheOrder, sysKey)
	while #networkCacheOrder > MAX_CACHED_SYSTEMS do
		local oldKey = table.remove(networkCacheOrder, 1)
		if oldKey ~= sysKey then
			networkCache[oldKey] = nil
		end
	end

	return network
end

---@param network table?
---@param originStationPath SystemPath
---@param acceptablePortFn fun(path: SystemPath): boolean?
---@return table? route
---@return integer availStock
function TradeNetwork.PickLiveLocalRoute(network, originStationPath, acceptablePortFn)
	if not network or not originStationPath then return nil, 0 end
	local list = network.localRoutesByOrigin and network.localRoutesByOrigin[stationPathKey(originStationPath)]
	if not list or #list == 0 then return nil, 0 end

	local bestStockByComm = {}
	local picked = chooseWeightedSample(list, 5, function(route)
		if acceptablePortFn and not acceptablePortFn(route.toStationPath) then
			return false
		end
		if TradeNetwork.IsDestinationFlooded(route.toStationPath, route.commodityId) then
			return false
		end
		local avail = Economy.GetStationAvailableStock(originStationPath, route.commodityId)
		if avail < 4 then
			return false
		end
		local buyP = Economy.GetStationBuyPrice(originStationPath, route.commodityId)
		local sellP = Economy.GetStationSellPrice(route.toStationPath, route.commodityId)
		if not buyP or not sellP then return false end
		local margin = sellP - buyP
		if margin < minProfitMargin(route.basePrice) then
			return false
		end
		bestStockByComm[route] = avail
		return true, math.max(0.25, margin / math.max(1, route.baseMargin or margin))
	end)

	if picked then
		return picked, (bestStockByComm[picked] or 0)
	end
	return nil, 0
end

---@param network table?
---@param acceptablePortFn fun(path: SystemPath): boolean?
---@param allowedFromSystemsSet table<string, boolean>?
---@return table? corridor
---@return integer remoteStock
function TradeNetwork.PickLiveImportCorridor(network, acceptablePortFn, allowedFromSystemsSet)
	if not network or not network.importCorridors or #network.importCorridors == 0 then
		return nil, 0
	end

	local stockByCorr = {}
	local picked = chooseWeightedSample(network.importCorridors, 5, function(corr)
		if allowedFromSystemsSet and not allowedFromSystemsSet[sysPathKey(corr.fromSystemPath)] then
			return false
		end
		if acceptablePortFn and not acceptablePortFn(corr.toStationPath) then
			return false
		end
		if TradeNetwork.IsDestinationFlooded(corr.toStationPath, corr.commodityId) then
			return false
		end
		local avail = Economy.GetStationAvailableStock(corr.fromStationPath, corr.commodityId)
		if avail < 4 then
			return false
		end
		local buyP = Economy.GetStationBuyPrice(corr.fromStationPath, corr.commodityId)
		local sellP = Economy.GetStationSellPrice(corr.toStationPath, corr.commodityId)
		if not buyP or not sellP then return false end
		local margin = sellP - buyP
		if margin < minProfitMargin(corr.basePrice) then
			return false
		end
		stockByCorr[corr] = avail
		local availRec = Economy.GetSystemCommodityAvailability and Economy.GetSystemCommodityAvailability(network.sysPath, corr.commodityId) or nil
		local scarcity = (availRec and availRec.systemScarcity) or 0.0
		local strainBoost = 1.0 + scarcity * 3.5
		return true, math.max(0.25, (margin / math.max(1, corr.baseMargin or margin)) * strainBoost)
	end)

	if picked then
		return picked, (stockByCorr[picked] or 0)
	end
	return nil, 0
end

---@param network table?
---@param originStationPath SystemPath
---@param maxJumpRangeLy number?
---@return table? corridor
---@return integer availStock
function TradeNetwork.PickLiveExportCorridor(network, originStationPath, maxJumpRangeLy)
	if not network or not originStationPath then return nil, 0 end
	local list = network.exportCorridorsByOrigin and network.exportCorridorsByOrigin[stationPathKey(originStationPath)]
	if not list or #list == 0 then return nil, 0 end

	local stockByCorr = {}
	local picked = chooseWeightedSample(list, 4, function(corr)
		if maxJumpRangeLy and corr.distLy > maxJumpRangeLy then
			return false
		end
		if TradeNetwork.IsDestinationFlooded(corr.toStationPath, corr.commodityId) then
			return false
		end
		local avail = Economy.GetStationAvailableStock(originStationPath, corr.commodityId)
		if avail < 4 then
			return false
		end
		local buyP = Economy.GetStationBuyPrice(originStationPath, corr.commodityId)
		local sellP = Economy.GetStationSellPrice(corr.toStationPath, corr.commodityId)
		if not buyP or not sellP then return false end
		local margin = sellP - buyP
		if margin < minProfitMargin(corr.basePrice) then
			return false
		end
		stockByCorr[corr] = avail
		local availRec = Economy.GetSystemCommodityAvailability and Economy.GetSystemCommodityAvailability(network.sysPath, corr.commodityId) or nil
		local scarcity = (availRec and availRec.systemScarcity) or 0.0
		local strainBoost = 1.0 + scarcity * 3.5
		return true, math.max(0.25, (margin / math.max(1, corr.baseMargin or margin)) * strainBoost)
	end)

	if picked then
		return picked, (stockByCorr[picked] or 0)
	end
	return nil, 0
end

function TradeNetwork.ClearCache()
	networkCache = {}
	networkCacheOrder = {}
end

return TradeNetwork
