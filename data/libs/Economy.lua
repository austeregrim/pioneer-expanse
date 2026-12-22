-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Rand       = require 'Rand'
local Game       = require 'Game'
local Json       = require 'Json'
local Serializer = require 'Serializer'
local Engine     = require 'Engine'
local utils      = require 'utils'

local Conditions = require 'Economy.Conditions'
local Industry   = require 'Economy.Industry'

--
-- Interface: Economy
--
-- This interface is reponsible for maintaining the game's economic simulation.
-- It models economies at the levels of individual starports, representing them
-- as a collection of <Industries> which inform the supply and demand values
-- of the local economy.
--
-- Any commodities which are not produced at a station are first sourced from
-- the "local neighborhood"; commodities not produced locally are assumed to
-- be imported from distant planets or via interstellar trade.
--
-- It is important that the operations to create an initial equilibrium remain
-- something that can be easily implemented in C++ code. The overall goal of
-- this economy system is to be computable at system generation time to inform
-- system-wide economic data. As such, both the Conditions and Industries
-- abstractions must remain possible to move to C++ without dependencies on Lua-
-- specific operations or concepts.
--

local AU = 149598000000

---@class Economy
local Economy = package.core['Economy']

-- Determines how far a commodity's price can be perturbed from the system-wide
-- average price at an individual station
local kMaxCommodityVariance = 15

-- Amount pricemod is increased for a local surplus or deficit
-- pricemod is computed as pricemod + variance * (ln(supply) - supply_flow)
-- local kSurplusDeficitVariance = 20

-- Stddev of the random walk for commodity supply/demand values, expressed as a fraction of the
-- equilibrium stock/demand.
-- This controls how quickly commodity supply/demand will wander about over a unit of time
-- equal to kSupplyDemandScale * kMarketUpdateTick.
local kSupplyDemandDeviation = 0.16

-- Stddev of the random walk bounds for commodity supply/demand values, expressed as a fraction
-- of the equilibrium supply/demand.
-- Supply/demand values will lie within +-2*kSupplyDemandBound proportions of the mean under 95% of conditions.
-- (For an equilibrium supply of 100, this means commodity supply will almost never dip below 60 nor go above 140.)
local kSupplyDemandBound = 0.3

-- Time period for the deviation value, in multiples of kMarketUpdateTick
-- It is expected for the walk to wander with a std.dev. of kSupplyDemandDeviation
-- over a time period of kSupplyDemandScale * kMarketUpdateTick
local kSupplyDemandScale = 30

-- Stddev of the random walk for commodity stocking values at stations
local kStockDeviation = 0.15

-- Time period for the station commodity stock value, in multiples of kMarketUpdateTick
-- Commodity stock values at a station are expected to wander with a std.dev. of kStockDeviation
-- (relative to the current equilibrium) over this time period.
local kStockUpdateScale = 18

-- Duration of a single "market update" step, primarily used when in-system for regular market updates.
-- When returning to a system, commodity markets will be extrapolated based on the various duration
-- scalars listed above.
local kMarketUpdateTick = 60 * 60 -- 1hr for trade summary cache / seeding
local SECONDS_PER_HOUR  = 3600
local SECONDS_PER_DAY   = 24 * SECONDS_PER_HOUR
local STATION_WAKE_HOUR = 5 -- 05:00 GMT station wake-up / morning pull

local Economies = utils.to_array(Economy.GetEconomies())
local Commodities = Economy.GetCommodities()

local CommodityList = utils.build_array(utils.keys(Commodities))
table.sort(CommodityList)

-- Create a stable iteration order for economies to avoid non-deterministic results
table.sort(Economies, function(a, b) return a.id < b.id end)

-- Percentage modifier applied to buying/selling commodities
-- Prevents buying a commodity at a station and immediately reselling it
Economy.TradeFeeSplit = 2

-- Total trade fee percentage applied to a buy->sell transaction
Economy.TotalTradeFees = 2 * Economy.TradeFeeSplit

-- Price modifier thresholds (%) for Import / Flat / Export classifications
Economy.MajorImportThreshold = 10.0
Economy.MinorImportThreshold = 4.0
Economy.MinorExportThreshold = -4.0
Economy.MajorExportThreshold = -10.0

-- Scalar multiplier applied when reselling "used" equipment items back onto the market
Economy.BaseResellPriceModifier = 0.8

---@class Economy.EconomyDef
---@field industries string[]
---@field tags table<string, boolean>
---@field supply table<string, integer>
---@field demand table<string, integer>

---@class Economy.SupplyGroup
---@field primary SystemPath
---@field supply table<string, integer>
---@field starports SystemPath[]

---@class Economy.StationMarket
--- Station supply values are the instantaneous production rate of the given commodity at this specific station.
---@field supply table<string, number>
--- Station demand values are the instantaneous consumption rate of the given commodity at this specific station.
---@field demand table<string, number>
--- Stock values are the transient, instantaneous available quantity of the commodity for purchase by the player.
--- Commodity stock does not currently inform pricing, as it is just a "window" into the export or import status
--- of the commodity.
---@field stock table<string, number>
---@field history table<string, number>
---@field updated number

-- cache of deterministic station economies
---@type table<SystemPath, Economy.EconomyDef>
local economyCache = {}

-- cache of locally-available supply amounts by starport path
---@type table<SystemPath, Economy.SupplyGroup>
local neighborhoodCache = {}

-- cache of station groups which participate in local supply trading
-- top-level index is path to system, second-level index is body path
---@type table<SystemPath, table<SystemPath, Economy.SupplyGroup>>
local supplyGroupCache = utils.automagic()

-- persistent cache of station economies
---@type table<SystemPath, Economy.StationMarket>
local persistentMarket = {}

-- Bounded cache of remote systems precached for Sector View / System Trade Stats
local MAX_REMOTE_PRECACHED_SYSTEMS = 256
local remotePrecachedQueue = {}
local remotePrecachedSet = {}
local tradeSummaryCache = {}
local systemAvailabilityCache = {}

local cachedPenalSystem = false
local cachedPoliticsEngine = false
local cachedMacroEngine = false
local cachedLoopProfiler = false

local function getPenalSystem()
	if cachedPenalSystem == false then
		local ok, mod = pcall(require, 'modules.Penal.PenalSystem')
		cachedPenalSystem = ok and mod or nil
	end
	return cachedPenalSystem
end

local function getPoliticsEngine()
	if cachedPoliticsEngine == false then
		local ok, mod = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
		cachedPoliticsEngine = ok and mod or nil
	end
	return cachedPoliticsEngine
end

local function getMacroEngine()
	if cachedMacroEngine == false then
		local ok, mod = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
		cachedMacroEngine = ok and mod or nil
	end
	return cachedMacroEngine
end

local function getLoopProfiler()
	if cachedLoopProfiler == false then
		local ok, mod = pcall(require, 'LoopProfiler')
		cachedLoopProfiler = ok and mod or nil
	end
	return cachedLoopProfiler
end

local crisisMultCache = {}
local crisisMultCacheBucket = -1
local crisisMultCacheCount = 0

---@param system StarSystem
local function ensureSystemPrecached(system)
	if not system then return end
	if Game.system and system.path == Game.system.path then
		local paths = system:GetStationPaths()
		if #paths > 0 and not economyCache[paths[1]] then
			Economy.PrecacheSystem(system)
		end
		return
	end

	if remotePrecachedSet[system.path] then
		return
	end

	Economy.PrecacheSystem(system)
	remotePrecachedSet[system.path] = true
	table.insert(remotePrecachedQueue, system)

	while #remotePrecachedQueue > MAX_REMOTE_PRECACHED_SYSTEMS do
		local oldSys = table.remove(remotePrecachedQueue, 1)
		remotePrecachedSet[oldSys.path] = nil
		if not Game.system or oldSys.path ~= Game.system.path then
			Economy.ReleaseCachedSystem(oldSys)
		end
	end
end

---@param systemPath SystemPath?
function Economy.InvalidateSystemTradeSummary(systemPath)
	if systemPath then
		tradeSummaryCache[systemPath] = nil
		systemAvailabilityCache[systemPath] = nil
	else
		tradeSummaryCache = {}
		systemAvailabilityCache = {}
	end
	crisisMultCache = {}
	crisisMultCacheBucket = -1
	crisisMultCacheCount = 0
end

local sEmptyMarket = {
	supply = {},
	demand = {},
	stock = {},
	history = {},
	updated = 0,
}

local populationDef = Industry.NewIndustry("population", Json.LoadJson('economy/population.json'))

--=============================================================================

-- Convert a commodity flow magnitude to a quantity in cargo units
local function flowToAmount(mag)
	return math.ceil(math.exp(2 + mag))
end

-- Convert the inverse (flow magnitude) of a commodity amount in cargo units
local function invFlow(amount)
	return amount > 0 and math.log(amount) - 2 or 0
end

Economy.FlowToAmount = flowToAmount

--=============================================================================
-- Station Economies
--=============================================================================

-- Function: PrecacheSystem
--
-- Generate economies and cached values for the spaceports in the given star system.
-- Use <ReleaseCachedSystem> to retire cached values.
--
---@param system StarSystem
function Economy.PrecacheSystem(system)
	local _end = utils.profile("Economy.PrecacheSystem(\"{name}\")" % system)
	local lp = getLoopProfiler()
	local profT = lp and lp.Begin()

	local starports = utils.map_array(system:GetStationPaths(), function(path) return path:GetSystemBody() end)

	for _, sbody in ipairs(starports) do
		Economy.GenerateStationEconomy(sbody)
	end

	for _, sbody in ipairs(starports) do
		if not neighborhoodCache[sbody.path] then
			Economy.GenerateSupplyNeighborhood(sbody)
		end
	end

	if profT and lp and lp.End then
		lp.End("Economy.PrecacheSystem", profT, system and system.name or "?")
	end
	_end()
end

-- Function: ReleaseCachedSystem
--
-- Remove the starports of the given system from the economy's caches.
-- Should be used when leaving a system or closing a view of a remote system.
--
---@param system StarSystem
function Economy.ReleaseCachedSystem(system)

	local paths = system:GetStationPaths()

	for _, path in ipairs(paths) do
		economyCache[path] = nil
		neighborhoodCache[path] = nil
	end

	supplyGroupCache[system.path] = nil
	tradeSummaryCache[system.path] = nil
	systemAvailabilityCache[system.path] = nil

end

-- Function: Economy.GetStationEconomy
--
-- Return or create the deterministic EconomyDef for the given station.
--
-- Status: Experimental
---@param sbody SystemBody
---@return Economy.EconomyDef
function Economy.GetStationEconomy(sbody)
	if economyCache[sbody.path] then
		return economyCache[sbody.path]
	end

	return Economy.GenerateStationEconomy(sbody)
end

-- Function: GenerateStationEconomy
--
-- Compute the list of station industries for the given station SystemBody,
-- creating and caching the EconomyDef for that station.
---@param sbody SystemBody
---@return Economy.EconomyDef
function Economy.GenerateStationEconomy(sbody)
	-- local _p = utils.profile("Economy.GenerateStationEconomy(\"{name}\")" % sbody)
	assert(sbody.superType == "STARPORT")

	local conditions = Economy.ComputeStationConditions(sbody)
	local size = Economy.GetStationSizeClass(sbody)
	local rand = Rand.New(sbody.seed)

	-- Generate the supply/demand values for the station's population
	-- Each supply/demand number is scaled by the size class of the station.
	local supply, demand = Industry.ComputeModifiers(populationDef, conditions)
	local pop_scale = size - 1

	for comm, amt in pairs(supply) do
		supply[comm] = amt + pop_scale
	end

	for comm, amt in pairs(demand) do
		demand[comm] = amt + pop_scale
	end

	local economy = {}

	economy.tags = conditions
	economy.industries, economy.supply, economy.demand = Industry.GenerateIndustries(sbody, conditions, size, rand, supply, demand)

	economyCache[sbody.path] = economy

	-- _p()
	return economy
end

-- Function: ComputeStationConditions
--
-- Compute the list of condition tags affecting this particular station and
-- return it.
--
-- This function is not particularly fast and the result should be cached if
-- it is intended to be accessed multiple times.
---@param sbody SystemBody
---@return table<string, boolean> tags
function Economy.ComputeStationConditions(sbody)
	local conditions = Conditions.Evaluate(sbody.system)

	Conditions.Evaluate(sbody.parent, conditions)
	Conditions.Evaluate(sbody, conditions)

	return conditions
end

-- Function: GetStationSizeClass
--
-- Compute a station's "size class", AKA the logarithm of its population size.
---@param sbody SystemBody
function Economy.GetStationSizeClass(sbody)
	local popThousands = sbody.population * 1000000
	if popThousands <= 0 then return 1 end
	return math.max(1, math.ceil(math.log(popThousands, 10)))
end

-- Function: GetCommodityFlowParams
--
-- Returns the raw supply and demand flow values for a station's economy,
-- with no effects from transient events or supply neighborhood being applied.
--
---@param sbody SystemBody
---@param commodityId string
---@return number supplyFlow
---@return number demandFlow
function Economy.GetCommodityFlowParams(sbody, commodityId)
	local econ = Economy.GetStationEconomy(sbody)
	return econ.supply[commodityId] or 0, econ.demand[commodityId] or 0
end

-- Function: GetLocalSupply
--
-- Return the flow value of the given commodity present in the local "supply
-- neighborhood" for the given station.
--
---@param path SystemPath
---@param commodityId string
function Economy.GetLocalSupply(path, commodityId)
	if not neighborhoodCache[path] then
		return 0
	end

	return neighborhoodCache[path].supply[commodityId] or 0
end

-- Function: GenerateSupplyNeighborhood
--
-- Traverse the local environs of this system body to determine the "supply
-- neighborhood"; the local network of stations exporting goods to each other.
--
---@param sbody SystemBody
function Economy.GenerateSupplyNeighborhood(sbody)
	local supply = {}
	local starports = {}

	local group = {
		supply = supply,
		starports = starports
	}

	---@param sbody SystemBody
	local function traverse_econ(sbody)

		for _, child in ipairs(sbody.children) do

			if child.superType == "STARPORT" then

				table.insert(starports, child.path)

				local econ = Economy.GetStationEconomy(child)

				for id, produced in pairs(econ.supply) do

					if (econ.demand[id] or 0) <= produced then
						supply[id] = math.max(supply[id] or 0, produced)
					end

				end

				neighborhoodCache[child.path] = group

			elseif (child.apoapsis + child.periapsis) * 0.5 < AU * 0.01 then

				traverse_econ(child)

			end

		end

	end

	-- Start with this station's parent, and go up the tree until the distance to parent is > 0.01 AU
	local primary = assert(sbody.parent)

	while primary.parent and (primary.apoapsis + primary.periapsis) * 0.5 < AU * 0.01 do
		primary = assert(primary.parent)
	end

	group.primary = primary
	traverse_econ(primary)

	supplyGroupCache[sbody.system.path][primary.path] = group
end

-- Function: GetSupplyGroupForStation
--
-- Return the local supply neighborhood for the passed station.
-- Will return nil if the station hasn't been cached with <PrecacheSystem>.
function Economy.GetSupplyGroupForStation(sbody)
	return neighborhoodCache[sbody.path]
end

-- Function: GetSupplyGroups
--
-- Get the set of local "supply neighborhoods" for the passed system.
-- Each supply neighborhood is a group of starports under a primary SystemBody
-- which are within economic export range of each other.
--
-- Interplanetary or interstellar trade is likely to take place between
-- different supply groups, and this information can be used to determine
-- where start and end points are for trade networks.
--
-- Note that no values will be returned unless <PrecacheSystem> has been called
-- prior for the passed system.
function Economy.GetSupplyGroups(system)
	return supplyGroupCache[system.path]
end

--=============================================================================
-- Station Markets
--=============================================================================

-- Function: GetCommodityStockEquilibrium
--
-- Returns the average stock quantity of a commodity at this station under
-- equilibrium conditions. This should be used to compute the initial state
-- of a station, or otherwise determine the nominal condition of the station
-- in absence of any other factors.
--
-- For the current equilibrium stock quantity affected by perturbed supply
-- and demand values, see [GetCommodityStockTargetEquilibrium].
--
-- Parameters:
--
--    sbody - SystemBody, the station for which to compute the equilibrium
--    commodityId - string, the id of the commodity in question
--
-- Returns:
--
--    equilibrium - number, total commodity stock expected to be present at this station
--
---@param sbody SystemBody
---@param commodityId string
function Economy.GetCommodityStockEquilibrium(sbody, commodityId)
	local econ = Economy.GetStationEconomy(sbody)

	-- Supply/demand flow values
	local fS = econ.supply[commodityId] or 0
	local fD = econ.demand[commodityId] or 0

	return Economy.GetCommodityStockTargetEquilibrium(sbody, commodityId, flowToAmount(fS), flowToAmount(fD))
end

-- Function: GetCommodityStockTargetEquilibrium
--
-- Returns the equilibrium stocking of a commodity at this station, given a
-- reference supply and demand for the commodity.
--
-- This computes the expected amount of commodity stock available from station
-- arbitrage brokers under the given conditions, assuming the market is at
-- equilibrium (i.e. has not been perturbed by player activity).
--
-- The result should be modified by a small random factor to determine actual
-- commodity stock numbers to avoid visible "sameness".
--
-- Parameters:
--
--    sbody - SystemBody, the station for which to compute the equilibrium
--    commodityId - string, the id of the commodity in question
--    supply - table mapping commodity IDs to reference integer supply
--    demand - table mapping commodity IDs to reference integer demand
--
-- Returns:
--
--    equilibrium - number, total commodity stock expected to be present at this station
--
-- Pure-math stock equilibrium helper (avoids repeated SystemBody/GetLocalSupply lookups)
local function computeTargetStockEquilibrium(localSupplyFlow, supply, demand)
	local import = flowToAmount(localSupplyFlow or 0)
	local import_avail = math.min(demand * math.exp(-1), import)
	local median = supply * 0.33 + import_avail

	if supply >= demand then
		if supply <= 0 then return import_avail end
		return math.lerp(supply - demand + import_avail, median, demand / supply)
	else
		local avail = (supply + demand + import_avail) * math.exp(-1)
		if demand <= 0 then return avail end
		return math.lerp(avail, median, supply / demand)
	end
end

function Economy.GetCommodityStockTargetEquilibrium(sbody, commodityId, supply, demand)
	local localSupplyFlow = (sbody and sbody.path) and Economy.GetLocalSupply(sbody.path, commodityId) or 0
	return computeTargetStockEquilibrium(localSupplyFlow, supply, demand)
end

-- Function: GetCommodityPriceMod
--
-- Returns the instantaneous price modifier for the given commodity at this station.
-- This price modifier is affected by the player's trade history, as well as local
-- events near the station which affect the supply / demand / import transient modifiers.
--
-- Parameters:
--
--    sbody - SystemBody, the station to compute the price modifier for.
--    commodityId - string, the id of the commodity to compute the price modifier for.
--
-- Returns:
--
--    pricemod - number, percentage modification of the commodity price.
--
-- Compute and cache system-wide live commodity availability & strain (pure read, zero recursion)
local function getSystemAvailabilityRecord(system)
	if not system or not system.path then return nil end
	local now = Game.time or 0
	local cached = systemAvailabilityCache[system.path]
	if cached and math.abs(now - (cached.time or 0)) < kMarketUpdateTick then
		return cached
	end

	ensureSystemPrecached(system)
	local stationPaths = system:GetStationPaths() or {}
	local byComm = {}
	local acc = {}
	for _, id in ipairs(CommodityList) do
		acc[id] = {
			expStock = 0, expEi = 0,
			impStock = 0, impEi = 0,
			totStock = 0, totEi = 0,
		}
	end

	for _, stPath in ipairs(stationPaths) do
		local sbody = stPath:GetSystemBody()
		if sbody then
			local mkt = persistentMarket[stPath]
			local localGroup = neighborhoodCache[stPath]
			local localSupplyMap = localGroup and localGroup.supply or nil
			local econ = nil
			if not mkt then
				econ = Economy.GetStationEconomy(sbody)
			end

			for _, id in ipairs(CommodityList) do
				local localSupplyFlow = (localSupplyMap and localSupplyMap[id]) or 0
				local baseSupply, demand, stock
				if mkt and mkt.supply and mkt.demand then
					baseSupply = mkt.supply[id] or 0
					demand = mkt.demand[id] or 0
					local ei = math.max(10, computeTargetStockEquilibrium(localSupplyFlow, baseSupply, demand))
					stock = (mkt.stock and type(mkt.stock[id]) == "number") and mkt.stock[id] or ei
					local a = acc[id]
					a.totStock = a.totStock + stock
					a.totEi = a.totEi + ei
					if baseSupply > demand then
						a.expStock = a.expStock + stock
						a.expEi = a.expEi + ei
					elseif demand > baseSupply then
						a.impStock = a.impStock + stock
						a.impEi = a.impEi + ei
					end
				elseif econ then
					baseSupply = flowToAmount(econ.supply[id] or 0)
					demand = flowToAmount(econ.demand[id] or 0)
					local ei = math.max(10, computeTargetStockEquilibrium(localSupplyFlow, baseSupply, demand))
					stock = ei
					local a = acc[id]
					a.totStock = a.totStock + stock
					a.totEi = a.totEi + ei
					if baseSupply > demand then
						a.expStock = a.expStock + stock
						a.expEi = a.expEi + ei
					elseif demand > baseSupply then
						a.impStock = a.impStock + stock
						a.impEi = a.impEi + ei
					end
				end
			end
		end
	end

	local strainSum = 0
	local strainCount = 0
	for _, id in ipairs(CommodityList) do
		local a = acc[id]
		local hasLocalExporters = (a.expEi > 0)
		local exporterAvailability = hasLocalExporters and math.clamp(a.expStock / a.expEi, 0.0, 1.5) or 0.0
		local exporterStrain = hasLocalExporters and math.clamp(1.0 - (a.expStock / a.expEi), 0.0, 1.0) or 0.0
		local sysDeficit = (a.totEi > 0) and math.clamp(1.0 - (a.totStock / a.totEi), 0.0, 1.0) or 0.0
		local systemScarcity = hasLocalExporters and math.max(exporterStrain, sysDeficit * 0.85) or sysDeficit
		local impSurplus = (a.impEi > 0) and math.max(0.0, (a.impStock - a.impEi) / math.max(25, a.impEi)) or 0.0
		local systemSaturation = math.clamp(impSurplus / (1.0 + impSurplus * 0.75), 0.0, 1.0)

		byComm[id] = {
			hasLocalExporters = hasLocalExporters,
			exporterAvailability = exporterAvailability,
			exporterStrain = exporterStrain,
			sysDeficit = sysDeficit,
			systemScarcity = systemScarcity,
			systemSaturation = systemSaturation,
			expStock = a.expStock,
			expEi = a.expEi,
			impStock = a.impStock,
			impEi = a.impEi,
		}

		local comm = Commodities[id]
		if comm and comm.purchasable ~= false and (comm.price or 0) > 0 then
			strainSum = strainSum + systemScarcity
			strainCount = strainCount + 1
		end
	end

	local rec = {
		time = now,
		byComm = byComm,
		avgStrain = (strainCount > 0) and (strainSum / strainCount) or 0.0,
	}
	systemAvailabilityCache[system.path] = rec
	return rec
end

---@param systemOrPath StarSystem|SystemPath
---@param commodityId string
---@return table?
function Economy.GetSystemCommodityAvailability(systemOrPath, commodityId)
	if not systemOrPath or not commodityId then return nil end
	local sys = systemOrPath
	if systemOrPath.GetStarSystem then
		local ok, resolved = pcall(function() return systemOrPath:GetStarSystem() end)
		sys = ok and resolved or nil
	end
	if not sys then return nil end
	local rec = getSystemAvailabilityRecord(sys)
	return rec and rec.byComm and rec.byComm[commodityId] or nil
end

---@param systemOrPath StarSystem|SystemPath
---@return number
function Economy.GetSystemStrainIndex(systemOrPath)
	if not systemOrPath then return 0.0 end
	local sys = systemOrPath
	if systemOrPath.GetStarSystem then
		local ok, resolved = pcall(function() return systemOrPath:GetStarSystem() end)
		sys = ok and resolved or nil
	end
	if not sys then return 0.0 end
	local rec = getSystemAvailabilityRecord(sys)
	return (rec and rec.avgStrain) or 0.0
end

local function computeCommodityPriceModAtState(local_supply, baseSupply, demand, stock, hist, commPrice, sysAvail)
	local supply = (baseSupply or 0) + (hist or 0)
	demand = demand or 0

	local imported = math.max(demand - supply, 0)
	local liveLocalFactor = (sysAvail and sysAvail.hasLocalExporters)
		and math.clamp(sysAvail.exporterAvailability or 0.0, 0.0, 1.0)
		or 1.0
	local nearby_import = math.min(imported, flowToAmount(local_supply or 0) * liveLocalFactor)
	local est_max_flow = Economy.GetMaxFlowForPrice(commPrice)

	local basePriceMod
	if supply >= demand then
		basePriceMod = math.clamp(invFlow(supply - demand) / est_max_flow, 0, 2) * -kMaxCommodityVariance
	else
		local pricemod = math.clamp(invFlow(imported) / est_max_flow, 0, 2) * kMaxCommodityVariance
		-- scale price based on proportion of imported goods available nearby; 1x at fully imported,
		-- 0.5x when all demand is sourced from nearby starports
		basePriceMod = pricemod * (1.0 - nearby_import / (imported * 2))
	end

	if type(stock) == "number" then
		local eiStock = math.max(10, computeTargetStockEquilibrium(local_supply, baseSupply or 0, demand))
		local scale = math.max(25, eiStock)
		local stockDelta = (stock - eiStock) / scale
		local stockPressureMod = 0
		if stockDelta > 0 then
			local histSurplus = math.max(0, hist or 0) / scale
			local surplusFrac = stockDelta / (1.0 + stockDelta * 0.45)
			stockPressureMod = -(surplusFrac * 34.0 + math.min(14.0, histSurplus * 9.0))
		elseif stockDelta < 0 then
			local deficit = math.min(1.0, -stockDelta)
			local histDrain = math.max(0, -(hist or 0)) / scale
			local lowRatio = math.clamp(1.0 - stock / math.max(1, eiStock * 0.25), 0.0, 1.0)
			stockPressureMod = deficit * 24.0 + math.min(12.0, histDrain * 8.0) + (lowRatio * lowRatio) * 14.0
		end

		local systemMod = 0
		if sysAvail and (commPrice or 0) > 0 then
			local isExporter = (baseSupply or 0) > demand
			if isExporter then
				local expStrain = sysAvail.exporterStrain or 0
				if expStrain > 0.15 then
					systemMod = systemMod + ((expStrain - 0.15) / 0.85) * 18.0
				end
			else
				local scarcity = sysAvail.systemScarcity or 0
				if scarcity > 0.10 and stockDelta < 0.15 then
					local unfloodedWeight = math.clamp(1.0 - math.max(0, stockDelta) / 0.15, 0.0, 1.0)
					systemMod = systemMod + ((scarcity - 0.10) / 0.90) * 16.0 * unfloodedWeight
				end
				local saturation = sysAvail.systemSaturation or 0
				if saturation > 0.15 then
					systemMod = systemMod - ((saturation - 0.15) / 0.85) * 14.0
				end
			end
		end

		return math.clamp(basePriceMod + stockPressureMod + systemMod, -50.0, 55.0)
	end

	return basePriceMod
end

---@param path SystemPath
---@param commodityId string
---@param market Economy.StationMarket?
function Economy.GetCommodityPriceMod(path, commodityId, market)
	local local_supply = Economy.GetLocalSupply(path, commodityId)
	market = market or persistentMarket[path] or sEmptyMarket

	local baseSupply = market.supply[commodityId] or 0
	local hist = market.history[commodityId] or 0
	local demand = market.demand[commodityId] or 0
	local stock = (market ~= sEmptyMarket and type(market.stock[commodityId]) == "number")
		and market.stock[commodityId] or nil

	local sysAvail = nil
	if type(stock) == "number" and path then
		local sys = nil
		if Game.system and Game.system.path and path.IsSameSystem and path:IsSameSystem(Game.system.path) then
			sys = Game.system
		elseif path.GetStarSystem then
			local ok, resolved = pcall(function() return path:GetStarSystem() end)
			sys = ok and resolved or nil
		end
		if sys then
			local rec = getSystemAvailabilityRecord(sys)
			sysAvail = rec and rec.byComm and rec.byComm[commodityId] or nil
		end
	end

	return computeCommodityPriceModAtState(local_supply, baseSupply, demand, stock, hist, Commodities[commodityId].price, sysAvail)
end

function Economy.GetStationStockEquilibriumFast(path, commodityId, market)
	if not path or not commodityId then return 25 end
	local local_supply = Economy.GetLocalSupply(path, commodityId)
	local mkt = market or persistentMarket[path]
	if mkt and mkt.supply and mkt.demand then
		return math.max(10, computeTargetStockEquilibrium(local_supply, mkt.supply[commodityId] or 0, mkt.demand[commodityId] or 0))
	end
	local sbody = path.GetSystemBody and path:GetSystemBody() or nil
	if sbody then
		return math.max(10, Economy.GetCommodityStockEquilibrium(sbody, commodityId))
	end
	return 25
end

---@param sbody SystemBody
local function isPrisonSbody(sbody)
	local stType = sbody.spaceStationType or ""
	if stType == "orbital_station_penal" then return true end
	local name = sbody.name or ""
	return name:find("Prison") ~= nil or
		name:find("Penal") ~= nil or
		name:find("Correctional") ~= nil or
		name:find("Penitentiary") ~= nil or
		name:find("Detention") ~= nil
end

local function getPolicyCommodityMultiplier(systemName, commodityId, isBuy)
	local PoliticsEngine = getPoliticsEngine()
	if PoliticsEngine and PoliticsEngine.GetCommodityPolicyMultiplier then
		local facName = (Game and Game.system and Game.system.name == systemName and Game.system.faction and Game.system.faction.name) or nil
		if facName then
			local okM, m = pcall(PoliticsEngine.GetCommodityPolicyMultiplier, systemName, facName, commodityId, isBuy)
			if okM and type(m) == "number" and m > 0 then
				return m
			end
		end
	end
	return 1.0
end

---@param systemName string?
---@param commodityId string
local function getCrisisAverageMultiplier(systemName, commodityId)
	if not systemName or not commodityId then return 1.0 end
	local polMult = getPolicyCommodityMultiplier(systemName, commodityId, true)
	local okFna, FastNewsArcs = pcall(require, 'FastNewsArcs')
	local fnaMult = (okFna and FastNewsArcs and FastNewsArcs.GetCommodityMultiplier)
		and (FastNewsArcs.GetCommodityMultiplier(systemName, commodityId) or 1.0) or 1.0
	local MacroEngine = getMacroEngine()
	if MacroEngine and MacroEngine.GetCommodityMultiplier then
		local buyMult = MacroEngine.GetCommodityMultiplier(systemName, commodityId, true) or 1.0
		local sellMult = MacroEngine.GetCommodityMultiplier(systemName, commodityId, false) or 1.0
		return ((buyMult + sellMult) * 0.5) * polMult * fnaMult
	end
	return polMult * fnaMult
end

---@param systemName string?
---@param commodityId string
---@param isBuy boolean
local function getCrisisDirectionalMultiplier(systemName, commodityId, isBuy)
	if not systemName or not commodityId then return 1.0 end
	local bucket = math.floor((Game.time or 0) / 60)
	if bucket ~= crisisMultCacheBucket or crisisMultCacheCount >= 512 then
		crisisMultCache = {}
		crisisMultCacheBucket = bucket
		crisisMultCacheCount = 0
	end
	local key = systemName .. "\0" .. commodityId .. (isBuy and "\0B" or "\0S")
	local cached = crisisMultCache[key]
	if cached ~= nil then
		return cached
	end
	local polMult = getPolicyCommodityMultiplier(systemName, commodityId, isBuy)
	local okFna, FastNewsArcs = pcall(require, 'FastNewsArcs')
	local fnaMult = (okFna and FastNewsArcs and FastNewsArcs.GetCommodityMultiplier)
		and (FastNewsArcs.GetCommodityMultiplier(systemName, commodityId) or 1.0) or 1.0
	local MacroEngine = getMacroEngine()
	local res = polMult * fnaMult
	if MacroEngine and MacroEngine.GetCommodityMultiplier then
		res = (MacroEngine.GetCommodityMultiplier(systemName, commodityId, isBuy) or 1.0) * polMult * fnaMult
	end
	crisisMultCache[key] = res
	crisisMultCacheCount = crisisMultCacheCount + 1
	return res
end

local function resolveStationAndSbody(stationOrSbody)
	if not stationOrSbody then return nil, nil end
	if stationOrSbody.GetSystemBody then
		local ok, sb = pcall(stationOrSbody.GetSystemBody, stationOrSbody)
		return stationOrSbody, (ok and sb or nil)
	elseif stationOrSbody.IsBodyPath and stationOrSbody:IsBodyPath() then
		local sb = stationOrSbody:GetSystemBody()
		return (sb and sb.body or nil), sb
	else
		return stationOrSbody.body, stationOrSbody
	end
end

---@param sbody SystemBody
---@param commodityId string
local function computeEquilibriumPriceMod(sbody, commodityId)
	local fS, fD = Economy.GetCommodityFlowParams(sbody, commodityId)
	local supply = flowToAmount(fS)
	local demand = flowToAmount(fD)
	local local_supply = Economy.GetLocalSupply(sbody.path, commodityId)
	local imported = math.max(demand - supply, 0)
	local nearby_import = math.min(imported, flowToAmount(local_supply))
	local est_max_flow = Economy.GetMaxFlowForPrice(Commodities[commodityId].price)

	if supply >= demand then
		return math.clamp(invFlow(supply - demand) / est_max_flow, 0, 2) * -kMaxCommodityVariance
	else
		local pricemod = math.clamp(invFlow(imported) / est_max_flow, 0, 2) * kMaxCommodityVariance
		return pricemod * (1.0 - nearby_import / (imported * 2))
	end
end

function Economy.NormalizeCommodityPriceMod(basePrice, pricemod)
	if type(pricemod) ~= "number" then return pricemod end
	if (basePrice or 0) < 0 and pricemod < Economy.MinorImportThreshold then
		-- Negative-price waste/rubbish are always at least a Minor Export unless actively imported
		return math.min(pricemod, Economy.MinorExportThreshold)
	end
	return pricemod
end

local TWO_SHIFT_INDUSTRIES = {
	military_industry     = true,
	mil_refinery          = true,
	ore_mine              = true,
	carbon_mine           = true,
	ice_mine              = true,
	ore_refinery          = true,
	telluric_ore_refinery = true,
	heavy_industry        = true,
	plastics_refinery     = true,
	chemical_refinery     = true,
	recycling             = true,
	gas_giant_extraction  = true,
	orbital_gas_refining  = true,
	circuit_fabrication   = true,
	orbital_assembly      = true,
	pharmaceutical_complex = true,
	orbital_lab           = true,
	drug_lab              = true,
}

local SCHEDULE_TWO_SHIFT_16H = {
	mode = "TWO_SHIFT_16H",
	wakeHour = STATION_WAKE_HOUR,
	outputHours = { 13, 21 },
	shiftShare = 0.5,
}

local SCHEDULE_SINGLE_SHIFT_13H = {
	mode = "SINGLE_SHIFT_13H",
	wakeHour = STATION_WAKE_HOUR,
	outputHours = { 18 },
	shiftShare = 1.0,
}

---@param sbody SystemBody
---@return table schedule
function Economy.GetStationMarketSchedule(sbody)
	if not sbody then return SCHEDULE_SINGLE_SHIFT_13H end
	local stType = sbody.spaceStationType or ""
	if stType == "orbital_station_industrial"
		or stType == "orbital_station_siphon"
		or stType == "orbital_station_science"
		or stType == "orbital_station_penal"
		or stType:find("police") ~= nil
	then
		return SCHEDULE_TWO_SHIFT_16H
	end
	if stType == "orbital_station_agri"
		or stType == "orbital_station_2-2k"
		or stType == "orbital_station_2-10k"
	then
		return SCHEDULE_SINGLE_SHIFT_13H
	end

	local parent = sbody.parent
	local parentType = parent and parent.type or ""
	if parentType == "PLANET_GAS_GIANT" or parentType == "PLANET_ASTEROID" then
		return SCHEDULE_TWO_SHIFT_16H
	end

	local lowerName = string.lower(sbody.name or "")
	if lowerName:find("prison") or lowerName:find("penal") or lowerName:find("correctional")
		or lowerName:find("military") or lowerName:find("naval") or lowerName:find("security")
		or lowerName:find("industrial") or lowerName:find("refinery") or lowerName:find("smelting")
		or lowerName:find("siphon") or lowerName:find("research") or lowerName:find("observatory")
		or lowerName:find("science") or lowerName:find("mining") or lowerName:find("foundry")
	then
		return SCHEDULE_TWO_SHIFT_16H
	end

	if sbody.superType == "STARPORT" then
		local econ = Economy.GetStationEconomy(sbody)
		local twoShiftScore = 0
		local singleScore = 0
		for _, indId in ipairs((econ and econ.industries) or {}) do
			if TWO_SHIFT_INDUSTRIES[indId] then
				twoShiftScore = twoShiftScore + 1
			else
				singleScore = singleScore + 1
			end
		end
		if twoShiftScore > singleScore then
			return SCHEDULE_TWO_SHIFT_16H
		end
	end

	return SCHEDULE_SINGLE_SHIFT_13H
end

---@param sbody SystemBody
---@param simNow number?
---@return number
function Economy.GetLatestScheduleEventTime(sbody, simNow)
	local now = simNow or Game.time or 0
	local sched = Economy.GetStationMarketSchedule(sbody)
	local dayIdx = math.floor(now / SECONDS_PER_DAY)
	local dayStart = dayIdx * SECONDS_PER_DAY
	local outs = sched.outputHours
	for i = #outs, 1, -1 do
		local ts = dayStart + outs[i] * SECONDS_PER_HOUR
		if ts <= now then
			return ts
		end
	end
	local wakeTs = dayStart + sched.wakeHour * SECONDS_PER_HOUR
	if wakeTs <= now then
		return wakeTs
	end
	return (dayIdx - 1) * SECONDS_PER_DAY + outs[#outs] * SECONDS_PER_HOUR
end

---@param sbody SystemBody
---@param lastUpdated number?
---@param simNow number?
---@return boolean
function Economy.HasPendingMarketSchedule(sbody, lastUpdated, simNow)
	local now = simNow or Game.time or 0
	local prev = lastUpdated or 0
	if now <= prev then return false end
	return Economy.GetLatestScheduleEventTime(sbody, now) > prev
end

local function getFreshPersistentMarket(sbody, simNow)
	if not sbody or not sbody.path then return nil end
	local mkt = persistentMarket[sbody.path]
	if mkt then
		local now = simNow or Game.time or 0
		if Economy.HasPendingMarketSchedule(sbody, mkt.updated or 0, now) then
			Economy.UpdateStationMarket(sbody, mkt, now)
		end
	end
	return mkt
end

---@param sbody SystemBody
---@param commodityId string
---@return number?
local function getStationStructuralPriceMod(sbody, commodityId)
	if not sbody or not commodityId then return nil end

	if isPrisonSbody(sbody) then
		local PenalSystem = getPenalSystem()
		if PenalSystem then
			if PenalSystem.IsPrisonExport(commodityId) then
				return -10.0
			elseif PenalSystem.IsPrisonImport(commodityId) then
				return 5.0
			end
		end
		return nil
	end

	local system = sbody.system
	ensureSystemPrecached(system)

	local totalMod = nil
	if sbody.body and sbody.body.exists and sbody.body:exists() and sbody.body.GetCommodityPriceOverride then
		local override = sbody.body:GetCommodityPriceOverride(commodityId)
		local comm = Commodities[commodityId]
		if override and comm and comm.price and comm.price ~= 0 then
			totalMod = (override / comm.price - 1.0) * 100.0
		end
	end

	if totalMod == nil then
		totalMod = computeEquilibriumPriceMod(sbody, commodityId) + system:GetCommodityBasePriceAlterations(commodityId)
	end

	local mult = getCrisisAverageMultiplier(system.name, commodityId)
	if mult ~= 1.0 then
		totalMod = ((1.0 + totalMod * 0.01) * mult - 1.0) * 100.0
	end

	local comm = Commodities[commodityId]
	if comm and comm.price then
		totalMod = Economy.NormalizeCommodityPriceMod(comm.price, totalMod)
	end

	return totalMod
end

-- Returns the total effective price modifier percentage for a commodity at a station,
-- including station supply/demand, system base alteration, price overrides, and active crisis/staging effects.
---@param sbody SystemBody
---@param commodityId string
---@return number?
function Economy.GetStationTotalPriceMod(sbody, commodityId)
	if not sbody or not commodityId then return nil end

	if isPrisonSbody(sbody) then
		local PenalSystem = getPenalSystem()
		if PenalSystem then
			if PenalSystem.IsPrisonExport(commodityId) then
				return -10.0
			elseif PenalSystem.IsPrisonImport(commodityId) then
				return 5.0
			end
		end
		return nil
	end

	local system = sbody.system
	ensureSystemPrecached(system)

	local totalMod = nil
	if sbody.body and sbody.body.exists and sbody.body:exists() and sbody.body.GetCommodityPriceOverride then
		local override = sbody.body:GetCommodityPriceOverride(commodityId)
		local comm = Commodities[commodityId]
		if override and comm and comm.price and comm.price ~= 0 then
			totalMod = (override / comm.price - 1.0) * 100.0
		end
	end

	if totalMod == nil then
		local market = getFreshPersistentMarket(sbody)
		if not market and sbody.body and sbody.body.exists and sbody.body:exists() and sbody.body.GetCommodityMarket then
			market = sbody.body:GetCommodityMarket()
		end
		local localMod = market and Economy.GetCommodityPriceMod(sbody.path, commodityId, market) or computeEquilibriumPriceMod(sbody, commodityId)
		totalMod = localMod + system:GetCommodityBasePriceAlterations(commodityId)
	end

	local mult = getCrisisAverageMultiplier(system.name, commodityId)
	if mult ~= 1.0 then
		totalMod = ((1.0 + totalMod * 0.01) * mult - 1.0) * 100.0
	end

	local comm = Commodities[commodityId]
	if comm and comm.price then
		totalMod = Economy.NormalizeCommodityPriceMod(comm.price, totalMod)
	end

	return totalMod
end

local function getStationDemandReserve(station, sbody, commodityId)
	if not sbody or not commodityId then
		return 0, 0, 0, 0, false
	end
	local market = getFreshPersistentMarket(sbody)
	if not market and station and station.exists and station:exists() and station.GetCommodityMarket then
		market = station:GetCommodityMarket()
	end

	local supply, demand, stock
	if market then
		supply = (market.supply and market.supply[commodityId]) or 0
		demand = (market.demand and market.demand[commodityId]) or 0
		stock = (market.stock and market.stock[commodityId]) or 0
	else
		local fS, fD = Economy.GetCommodityFlowParams(sbody, commodityId)
		supply = flowToAmount(fS)
		demand = flowToAmount(fD)
		stock = computeTargetStockEquilibrium(Economy.GetLocalSupply(sbody.path, commodityId), supply, demand)
	end

	local netDemand = math.max(0, demand - supply)
	local hasNetDemand = (netDemand >= 1)
	local eiStock = computeTargetStockEquilibrium(Economy.GetLocalSupply(sbody.path, commodityId), supply, demand)
	local reserveThreshold = math.max(math.ceil(eiStock * 1.15), math.ceil(netDemand))
	return supply, demand, stock, reserveThreshold, hasNetDemand
end

---Determine whether a station sells a commodity to the player and/or buys it from the player.
---@param stationOrSbody SpaceStation|SystemBody|SystemPath
---@param commodityId string
---@return boolean canSellToPlayer
---@return boolean canBuyFromPlayer
---@return string? reasonSellDisabled
---@return string? reasonBuyDisabled
function Economy.GetStationTradePermissions(stationOrSbody, commodityId)
	if not stationOrSbody or not commodityId then
		return true, true, nil, nil
	end

	local station, sbody = resolveStationAndSbody(stationOrSbody)

	-- 1. Penal / Prison Facility check
	local PenalSystem = getPenalSystem()
	local isPrison = (station and PenalSystem and PenalSystem.IsPrisonStation and PenalSystem.IsPrisonStation(station))
		or (sbody and isPrisonSbody(sbody))
	if isPrison and PenalSystem then
		if PenalSystem.IsPrisonImport(commodityId) then
			return false, true, "Facility strictly procures this commodity; does not supply public", nil
		elseif PenalSystem.IsPrisonExport(commodityId) then
			return true, false, nil, "Facility produces this commodity via penal labor; does not purchase from public"
		else
			return false, false, "Commodity trade not authorized at correctional facility", "Contraband/unauthorized commodity at correctional facility"
		end
	end

	-- 2. Police / Security / Military Outposts
	local label = (station and (station.label or (station.GetLabel and station:GetLabel()))) or (sbody and sbody.name) or ""
	local stType = (sbody and sbody.spaceStationType) or ""
	local isPoliceOrSecurity = label:find("Police") ~= nil or
		label:find("Constabulary") ~= nil or
		label:find("Enforcement") ~= nil or
		label:find("Security") ~= nil or
		label:find("Military") ~= nil or
		label:find("Naval") ~= nil or
		stType:find("police") ~= nil

	if isPoliceOrSecurity then
		if commodityId == "animal_meat" or commodityId == "grain" or commodityId == "fruit_and_veg" or commodityId == "water" or commodityId == "medicines" then
			return false, true, "Enforcement post procures provisions for stationed personnel; does not supply public", nil
		end
	end

	-- 3. General Station Economy: strict Importer / Flat Market / Exporter permissions
	if sbody then
		ensureSystemPrecached(sbody.system)
		local totalMod = getStationStructuralPriceMod(sbody, commodityId)
		if totalMod then
			if totalMod <= Economy.MajorExportThreshold then
				return true, false, nil, "Starport is a major exporter of this commodity; does not purchase from haulers"
			elseif totalMod <= Economy.MinorExportThreshold then
				return true, false, nil, "Starport exports this commodity; does not purchase from haulers"
			end
		end

		local _, _, stock, reserveThreshold, hasNetDemand = getStationDemandReserve(station, sbody, commodityId)
		if hasNetDemand or (totalMod and totalMod >= Economy.MinorImportThreshold) then
			if stock > reserveThreshold then
				return true, true, nil, nil
			end
			return false, true, "Starport requires this commodity for local industry demand; stock is not sold until demand is met", nil
		end
	end

	return true, true, nil, nil
end

local function getStationRawMarketPrice(station, sbody, commodityId)
	local comm = Commodities[commodityId]
	if not comm then return nil end

	if station and station.exists and station:exists() and station.GetCommodityPriceOverride then
		local override = station:GetCommodityPriceOverride(commodityId)
		if override then return override end
	end

	local market = sbody and getFreshPersistentMarket(sbody)
	if not market and station and station.exists and station:exists() and station.GetCommodityMarket then
		market = station:GetCommodityMarket()
	end
	local localMod = (market and sbody and Economy.GetCommodityPriceMod(sbody.path, commodityId, market))
		or (sbody and computeEquilibriumPriceMod(sbody, commodityId))
		or 0
	local sysAlter = (sbody and sbody.system and sbody.system:GetCommodityBasePriceAlterations(commodityId)) or 0
	return Economy.GetMarketPrice(comm.price, localMod + sysAlter)
end

---@param stationOrSbody SpaceStation|SystemBody|SystemPath
---@param commodityId string
---@param ignorePermissions boolean?
---@return number?
function Economy.GetStationBuyPrice(stationOrSbody, commodityId, ignorePermissions)
	if not stationOrSbody or not commodityId then return nil end
	local comm = Commodities[commodityId]
	if not comm then return nil end

	if not ignorePermissions then
		local canSellToPlayer = Economy.GetStationTradePermissions(stationOrSbody, commodityId)
		if not canSellToPlayer then return nil end
	end

	local station, sbody = resolveStationAndSbody(stationOrSbody)
	local PenalSystem = getPenalSystem()
	local isPrison = (station and PenalSystem and PenalSystem.IsPrisonStation and PenalSystem.IsPrisonStation(station))
		or (sbody and isPrisonSbody(sbody))
	if isPrison then
		return math.floor(comm.price * 0.90)
	end

	local price = getStationRawMarketPrice(station, sbody, commodityId)
	if not price then return nil end
	local sysName = (sbody and sbody.system and sbody.system.name) or (Game.system and Game.system.name)
	local baseCost = price * (1.0 + math.sign(price) * Economy.TradeFeeSplit * 0.01)
	local mult = getCrisisDirectionalMultiplier(sysName, commodityId, true)
	return math.floor(baseCost * mult * 100) / 100
end

---@param stationOrSbody SpaceStation|SystemBody|SystemPath
---@param commodityId string
---@param ignorePermissions boolean?
---@return number?
function Economy.GetStationSellPrice(stationOrSbody, commodityId, ignorePermissions)
	if not stationOrSbody or not commodityId then return nil end
	local comm = Commodities[commodityId]
	if not comm then return nil end

	if not ignorePermissions then
		local _, canBuyFromPlayer = Economy.GetStationTradePermissions(stationOrSbody, commodityId)
		if not canBuyFromPlayer then return nil end
	end

	local station, sbody = resolveStationAndSbody(stationOrSbody)
	local PenalSystem = getPenalSystem()
	local isPrison = (station and PenalSystem and PenalSystem.IsPrisonStation and PenalSystem.IsPrisonStation(station))
		or (sbody and isPrisonSbody(sbody))
	if isPrison and PenalSystem then
		if PenalSystem.IsPrisonImport(commodityId) then
			return math.floor(comm.price * 1.05)
		end
		return math.floor(comm.price * 0.80)
	end

	local price = getStationRawMarketPrice(station, sbody, commodityId)
	if not price then return nil end
	local sysName = (sbody and sbody.system and sbody.system.name) or (Game.system and Game.system.name)
	local baseCost = price * (1.0 - math.sign(price) * Economy.TradeFeeSplit * 0.01)
	local mult = getCrisisDirectionalMultiplier(sysName, commodityId, false)
	return math.floor(baseCost * mult * 100) / 100
end

local function computeBatchQuote(stationOrSbody, commodityId, qty, isBuy, ignorePermissions)
	if not stationOrSbody or not commodityId or not qty or qty <= 0 then
		return nil, nil
	end
	local comm = Commodities[commodityId]
	if not comm then return nil, nil end

	if not ignorePermissions then
		local canSellToPlayer, canBuyFromPlayer = Economy.GetStationTradePermissions(stationOrSbody, commodityId)
		if isBuy and not canSellToPlayer then return nil, nil end
		if (not isBuy) and not canBuyFromPlayer then return nil, nil end
	end

	local station, sbody = resolveStationAndSbody(stationOrSbody)
	local PenalSystem = getPenalSystem()
	local isPrison = (station and PenalSystem and PenalSystem.IsPrisonStation and PenalSystem.IsPrisonStation(station))
		or (sbody and isPrisonSbody(sbody))
	if isPrison then
		local unitP
		if isBuy then
			unitP = math.floor(comm.price * 0.90)
		elseif PenalSystem and PenalSystem.IsPrisonImport(commodityId) then
			unitP = math.floor(comm.price * 1.05)
		else
			unitP = math.floor(comm.price * 0.80)
		end
		return math.floor(unitP * qty * 100) / 100, unitP
	end

	if station and station.exists and station:exists() and station.GetCommodityPriceOverride then
		local override = station:GetCommodityPriceOverride(commodityId)
		if override then
			local sysName = (sbody and sbody.system and sbody.system.name) or (Game.system and Game.system.name)
			local feeSign = isBuy and 1.0 or -1.0
			local baseCost = override * (1.0 + feeSign * math.sign(override) * Economy.TradeFeeSplit * 0.01)
			local mult = getCrisisDirectionalMultiplier(sysName, commodityId, isBuy)
			local unitP = math.floor(baseCost * mult * 100) / 100
			return math.floor(unitP * qty * 100) / 100, unitP
		end
	end

	if not sbody then
		return nil, nil
	end

	ensureSystemPrecached(sbody.system)
	local market = getFreshPersistentMarket(sbody)
	if not market and station and station.exists and station:exists() and station.GetCommodityMarket then
		market = station:GetCommodityMarket()
	end

	local local_supply = Economy.GetLocalSupply(sbody.path, commodityId)
	local baseSupply, demand, stock0, hist0
	if market then
		baseSupply = market.supply[commodityId] or 0
		demand = market.demand[commodityId] or 0
		stock0 = market.stock[commodityId] or 0
		hist0 = market.history[commodityId] or 0
	else
		local fS, fD = Economy.GetCommodityFlowParams(sbody, commodityId)
		baseSupply = flowToAmount(fS)
		demand = flowToAmount(fD)
		stock0 = computeTargetStockEquilibrium(local_supply, baseSupply, demand)
		hist0 = 0
	end

	local sysAlter = (sbody.system and sbody.system:GetCommodityBasePriceAlterations(commodityId)) or 0
	local sysRec = sbody.system and getSystemAvailabilityRecord(sbody.system) or nil
	local sysAvail = sysRec and sysRec.byComm and sysRec.byComm[commodityId] or nil
	local steps = math.min(4, math.max(1, math.floor(qty)))
	local sumRaw = 0
	local sign = isBuy and -1 or 1

	for i = 1, steps do
		local d = qty * (i - 0.5) / steps
		local s_i = math.max(0, stock0 + sign * d)
		local h_i = hist0 + sign * d
		local mod_i = computeCommodityPriceModAtState(local_supply, baseSupply, demand, s_i, h_i, comm.price, sysAvail)
		sumRaw = sumRaw + Economy.GetMarketPrice(comm.price, mod_i + sysAlter)
	end

	local avgRaw = sumRaw / steps
	local sysName = (sbody.system and sbody.system.name) or (Game.system and Game.system.name)
	local feeSign = isBuy and 1.0 or -1.0
	local effUnit = avgRaw * (1.0 + feeSign * math.sign(avgRaw) * Economy.TradeFeeSplit * 0.01)
	local mult = getCrisisDirectionalMultiplier(sysName, commodityId, isBuy)
	local avgUnit = math.floor(effUnit * mult * 100) / 100
	local total = math.floor(avgUnit * qty * 100) / 100
	return total, avgUnit
end

---@param stationOrSbody SpaceStation|SystemBody|SystemPath
---@param commodityId string
---@param qty number
---@param ignorePermissions boolean?
---@return number? totalCredits
---@return number? avgUnitPrice
function Economy.GetBatchBuyCost(stationOrSbody, commodityId, qty, ignorePermissions)
	return computeBatchQuote(stationOrSbody, commodityId, qty, true, ignorePermissions)
end

---@param stationOrSbody SpaceStation|SystemBody|SystemPath
---@param commodityId string
---@param qty number
---@param ignorePermissions boolean?
---@return number? totalCredits
---@return number? avgUnitPrice
function Economy.GetBatchSellRevenue(stationOrSbody, commodityId, qty, ignorePermissions)
	return computeBatchQuote(stationOrSbody, commodityId, qty, false, ignorePermissions)
end

---@param stationOrSbody SpaceStation|SystemBody|SystemPath
---@param commodityId string
---@return integer
function Economy.GetStationAvailableStock(stationOrSbody, commodityId)
	if not stationOrSbody or not commodityId then return 0 end
	local canSellToPlayer = Economy.GetStationTradePermissions(stationOrSbody, commodityId)
	if not canSellToPlayer then return 0 end

	local station, sbody = resolveStationAndSbody(stationOrSbody)
	local comm = Commodities[commodityId]
	local stock = 0
	local mkt = sbody and getFreshPersistentMarket(sbody) or nil
	if station and station.exists and station:exists() and station.GetCommodityStock and comm then
		stock = station:GetCommodityStock(comm) or 0
	elseif mkt and mkt.stock then
		stock = mkt.stock[commodityId] or 0
	elseif sbody then
		stock = math.max(0, math.ceil(Economy.GetCommodityStockEquilibrium(sbody, commodityId)))
	end

	local PenalSystem = getPenalSystem()
	local isPrison = (station and PenalSystem and PenalSystem.IsPrisonStation and PenalSystem.IsPrisonStation(station))
		or (sbody and isPrisonSbody(sbody))
	if isPrison and PenalSystem and PenalSystem.IsPrisonExport(commodityId) then
		stock = math.max(30, stock)
	elseif sbody and not isPrison then
		local _, _, _, reserveThreshold, hasNetDemand = getStationDemandReserve(station, sbody, commodityId)
		if hasNetDemand then
			stock = math.max(0, math.floor(stock - reserveThreshold))
		end
	end

	return math.max(0, math.floor(stock))
end

---@param stationOrSbody SpaceStation|SystemBody|SystemPath
---@param commodityId string
---@return number? buyPrice
---@return number? sellPrice
---@return integer availStock
function Economy.GetStationCommodityQuote(stationOrSbody, commodityId)
	if not stationOrSbody or not commodityId then return nil, nil, 0 end
	local comm = Commodities[commodityId]
	if not comm then return nil, nil, 0 end

	local station, sbody = resolveStationAndSbody(stationOrSbody)
	local PenalSystem = getPenalSystem()
	local isPrison = (station and PenalSystem and PenalSystem.IsPrisonStation and PenalSystem.IsPrisonStation(station))
		or (sbody and isPrisonSbody(sbody))
	if isPrison and PenalSystem then
		if PenalSystem.IsPrisonExport(commodityId) then
			local stock = 0
			local mkt = sbody and getFreshPersistentMarket(sbody) or nil
			if station and station.exists and station:exists() and station.GetCommodityStock then
				stock = station:GetCommodityStock(comm) or 0
			elseif mkt and mkt.stock then
				stock = mkt.stock[commodityId] or 0
			elseif sbody then
				stock = math.max(0, math.ceil(Economy.GetCommodityStockEquilibrium(sbody, commodityId)))
			end
			return math.floor(comm.price * 0.90), nil, math.max(30, math.floor(stock))
		elseif PenalSystem.IsPrisonImport(commodityId) then
			return nil, math.floor(comm.price * 1.05), 0
		else
			return nil, nil, 0
		end
	end

	local canSellToPlayer, canBuyFromPlayer = true, true
	local label = (station and (station.label or (station.GetLabel and station:GetLabel()))) or (sbody and sbody.name) or ""
	local stType = (sbody and sbody.spaceStationType) or ""
	local isPoliceOrSecurity = label:find("Police") ~= nil or
		label:find("Constabulary") ~= nil or
		label:find("Enforcement") ~= nil or
		label:find("Security") ~= nil or
		label:find("Military") ~= nil or
		label:find("Naval") ~= nil or
		stType:find("police") ~= nil

	if isPoliceOrSecurity then
		if commodityId == "animal_meat" or commodityId == "grain" or commodityId == "fruit_and_veg" or commodityId == "water" or commodityId == "medicines" then
			canSellToPlayer, canBuyFromPlayer = false, true
		end
	end

	local demandStock, reserveThreshold, hasNetDemand = nil, 0, false
	if sbody and (canSellToPlayer or canBuyFromPlayer) and not isPoliceOrSecurity then
		ensureSystemPrecached(sbody.system)
		local totalMod = getStationStructuralPriceMod(sbody, commodityId)
		if totalMod and totalMod <= Economy.MinorExportThreshold then
			canSellToPlayer, canBuyFromPlayer = true, false
		else
			local _, _, stVal, resThresh, netDem = getStationDemandReserve(station, sbody, commodityId)
			demandStock = stVal
			reserveThreshold = resThresh
			hasNetDemand = netDem
			if hasNetDemand or (totalMod and totalMod >= Economy.MinorImportThreshold) then
				canSellToPlayer = (demandStock > reserveThreshold)
				canBuyFromPlayer = true
			end
		end
	end

	if not canSellToPlayer and not canBuyFromPlayer then
		return nil, nil, 0
	end

	local rawPrice = getStationRawMarketPrice(station, sbody, commodityId)
	if not rawPrice then
		return nil, nil, 0
	end

	local sysName = (sbody and sbody.system and sbody.system.name) or (Game.system and Game.system.name)
	local buyPrice = nil
	local availStock = 0
	if canSellToPlayer then
		local baseCost = rawPrice * (1.0 + math.sign(rawPrice) * Economy.TradeFeeSplit * 0.01)
		local mult = getCrisisDirectionalMultiplier(sysName, commodityId, true)
		buyPrice = math.floor(baseCost * mult * 100) / 100

		local stock = 0
		if station and station.exists and station:exists() and station.GetCommodityStock then
			stock = station:GetCommodityStock(comm) or 0
		elseif demandStock ~= nil then
			stock = demandStock
		else
			local mkt = sbody and getFreshPersistentMarket(sbody) or nil
			if mkt and mkt.stock then
				stock = mkt.stock[commodityId] or 0
			elseif sbody then
				stock = math.max(0, math.ceil(Economy.GetCommodityStockEquilibrium(sbody, commodityId)))
			end
		end
		if sbody and not isPrison and demandStock == nil then
			local _, _, _, resThresh, netDem = getStationDemandReserve(station, sbody, commodityId)
			reserveThreshold = resThresh
			hasNetDemand = netDem
		end
		if hasNetDemand then
			stock = math.max(0, math.floor(stock - reserveThreshold))
		end
		availStock = math.max(0, math.floor(stock))
	end

	local sellPrice = nil
	if canBuyFromPlayer then
		local baseCost = rawPrice * (1.0 - math.sign(rawPrice) * Economy.TradeFeeSplit * 0.01)
		local mult = getCrisisDirectionalMultiplier(sysName, commodityId, false)
		sellPrice = math.floor(baseCost * mult * 100) / 100
	end

	return buyPrice, sellPrice, availStock
end

-- Compute and cache a system-wide trade summary aggregated across all stations in the system.
---@param system StarSystem
---@return table<string, { avgMod: number, minMod: number, maxMod: number, minStation: string?, maxStation: string?, stationCount: integer }>
function Economy.GetSystemTradeSummary(system)
	if not system then return {} end

	local cached = tradeSummaryCache[system.path]
	if cached and math.abs((Game.time or 0) - cached.time) < kMarketUpdateTick then
		return cached.summary
	end

	ensureSystemPrecached(system)

	local stationPaths = system:GetStationPaths()
	local stations = {}
	for _, path in ipairs(stationPaths) do
		local sbody = path:GetSystemBody()
		if sbody then
			table.insert(stations, {
				sbody = sbody,
				weight = math.max(1, Economy.GetStationSizeClass(sbody))
			})
		end
	end

	local summary = {}
	for _, name in ipairs(CommodityList) do
		local wSum = 0
		local wTotal = 0
		local count = 0
		local minMod, maxMod
		local minStation, maxStation
		local bestBuyPrice, bestBuyStation, bestBuyPath, bestBuyStock
		local bestSellPrice, bestSellStation, bestSellPath

		for _, st in ipairs(stations) do
			local mod = Economy.GetStationTotalPriceMod(st.sbody, name)
			if mod ~= nil then
				wSum = wSum + mod * st.weight
				wTotal = wTotal + st.weight
				count = count + 1
				if minMod == nil or mod < minMod then
					minMod = mod
					minStation = st.sbody.name
				end
				if maxMod == nil or mod > maxMod then
					maxMod = mod
					maxStation = st.sbody.name
				end
			end

			local buyP = Economy.GetStationBuyPrice(st.sbody, name)
			if buyP ~= nil then
				local avail = Economy.GetStationAvailableStock(st.sbody, name)
				if avail > 0 and (bestBuyPrice == nil or buyP < bestBuyPrice) then
					bestBuyPrice = buyP
					bestBuyStation = st.sbody.name
					bestBuyPath = st.sbody.path
					bestBuyStock = avail
				end
			end

			local sellP = Economy.GetStationSellPrice(st.sbody, name)
			if sellP ~= nil then
				if bestSellPrice == nil or sellP > bestSellPrice then
					bestSellPrice = sellP
					bestSellStation = st.sbody.name
					bestSellPath = st.sbody.path
				end
			end
		end

		if count > 0 then
			summary[name] = {
				avgMod = wSum / wTotal,
				minMod = minMod,
				maxMod = maxMod,
				minStation = minStation,
				maxStation = maxStation,
				bestBuyPrice = bestBuyPrice,
				bestBuyStation = bestBuyStation,
				bestBuyPath = bestBuyPath,
				bestBuyStock = bestBuyStock,
				bestSellPrice = bestSellPrice,
				bestSellStation = bestSellStation,
				bestSellPath = bestSellPath,
				stationCount = count
			}
		else
			local baseMod = system:GetCommodityBasePriceAlterations(name)
			local mult = getCrisisAverageMultiplier(system.name, name)
			if mult ~= 1.0 then
				baseMod = ((1.0 + baseMod * 0.01) * mult - 1.0) * 100.0
			end
			local comm = Commodities[name]
			if comm and comm.price then
				baseMod = Economy.NormalizeCommodityPriceMod(comm.price, baseMod)
			end
			summary[name] = {
				avgMod = baseMod,
				minMod = baseMod,
				maxMod = baseMod,
				minStation = nil,
				maxStation = nil,
				stationCount = 0
			}
		end
	end

	tradeSummaryCache[system.path] = {
		time = Game.time or 0,
		summary = summary
	}

	return summary
end

---@param system StarSystem
---@param commodityId string
---@return number
function Economy.GetSystemCommodityPriceMod(system, commodityId)
	local summary = Economy.GetSystemTradeSummary(system)
	return (summary[commodityId] and summary[commodityId].avgMod) or (system and system:GetCommodityBasePriceAlterations(commodityId)) or 0
end

-- Function: GetMaxFlowForPrice
--
-- Returns the maximum "estimated flow" for a commodity based on its price.
-- This function is used to relate commodity stock/demand values to price modifiers.
--
-- Parameters:
--
--    price - number, price of the commodity to estimate.
--
-- Returns:
--
--    flow - number, estimated maximim flow for the commodity
--
---@param price number
function Economy.GetMaxFlowForPrice(price)
	-- This is a set of magic numbers which relates (most) of our commodity prices
	-- to expected flow values.
	return 30 / math.log(math.abs(price) + 7.38)
end

-- Function: CreateCommodityMarket
--
-- Initialize the starting state of the commodity market for the given
-- {station, commodity} pair. This function returns a deterministic sample
-- of the stochastic equilibrium of the market, and is suitable for seeding
-- market state in distant systems.
--
-- The current time value should be passed when seeding markets for the current
-- system, so as to produce some deterministic variantion on subsequent visits.
--
---@param sbody SystemBody
---@param commodityId string
---@param market Economy.StationMarket for
---@param time number?
function Economy.CreateCommodityMarket(sbody, commodityId, market, time)
	local fS, fD = Economy.GetCommodityFlowParams(sbody, commodityId)
	local equilibrium = Economy.GetCommodityStockEquilibrium(sbody, commodityId)
	local time_id = time % (kSupplyDemandScale * kMarketUpdateTick)
	local rand_init = Rand.New("{}-state-{}-{}" % { sbody.seed, commodityId, time_id })

	market.supply[commodityId] = math.ceil(flowToAmount(fS) * rand_init:Normal(1.0, kSupplyDemandDeviation))
	market.demand[commodityId] = math.ceil(flowToAmount(fD) * rand_init:Normal(1.0, kSupplyDemandDeviation))

	market.stock[commodityId] = math.ceil(equilibrium * rand_init:Normal(1.0, kStockDeviation))
end

-- https://www.gameaipro.com/GameAIPro3/GameAIPro3_Chapter02_Creating_the_Past_Present_and_Future_with_Random_Walks.pdf
---@param rand Rand
---@param x0 number Initial value to extrapolate from
---@param dT number Elapsed time to extrapolate over
---@param stddev number Standard deviation of the random walk, controlling how far it will deviate from x0 over unit time
---@param mean number Mean value to bound the result around
---@param bound_dev number Standard deviation of the result relative to the mean
local function extrapolate_bounded_walk(rand, x0, dT, stddev, mean, bound_dev)
	-- variance of the random walk
	local v = stddev^2
	-- variance of the bounding normal distribution
	local vBound = bound_dev^2

	-- The result will be x0 +-1.96*stddev over dT=1, with a probability of ~95%
	local term_a = (x0 / (dT * v) + mean / vBound)
	local term_b = (1 / (dT * v) + 1 / vBound)

	return rand:Normal(term_a / term_b, math.sqrt(1 / term_b))
end

-- Extrapolate a bounded walk for commodity supply/demand values based on the commodity flow
local function extrapolate_bounded_sd_walk(rand, x0, dT, flow)
	local mean = flowToAmount(flow)
	local stddev = mean * kSupplyDemandDeviation
	local bound = mean * kSupplyDemandBound

	return math.ceil(extrapolate_bounded_walk(rand, x0, dT, stddev, mean, bound))
end

-- Function: UpdateStationMarket
--
-- Perform a 24-hour GMT shift-based market update:
--   - At station wake-up (05:00 GMT): pull/consume excess & operational stock
--     from the market, evolve daily supply/demand, and decay trade history.
--   - At shift-end output (13:00 & 21:00 GMT for 16h two-shift stations;
--     18:00 GMT for 13h single-day stations): release produced stock onto the market.
--
---@param sbody SystemBody
---@param market Economy.StationMarket
---@param simNow number?
function Economy.UpdateStationMarket(sbody, market, simNow)

	if not market then return end

	local now = simNow or Game.time or 0
	local lastUpdate = market.updated or 0
	if now <= lastUpdate then return end
	if not Economy.HasPendingMarketSchedule(sbody, lastUpdate, now) then return end

	local sched = Economy.GetStationMarketSchedule(sbody)
	local econ = Economy.GetStationEconomy(sbody)
	local localGroup = neighborhoodCache[sbody.path]
	local localSupplyMap = localGroup and localGroup.supply or nil

	local startDay = math.floor(lastUpdate / SECONDS_PER_DAY)
	local endDay = math.floor(now / SECONDS_PER_DAY)
	local totalDays = endDay - startDay
	local cursorTime = lastUpdate

	-- Fast-forward very long catch-up spans (> 14 days), then replay final 2 days cleanly
	if totalDays > 14 then
		local skipDays = totalDays - 2
		local randCatchup = Rand.New(sbody.seed .. '-stockMarketCatchup-' .. math.floor(lastUpdate))
		local dT = skipDays / kSupplyDemandScale
		local dR = skipDays / kStockUpdateScale
		local histDecay = 0.5 ^ skipDays
		for _, id in ipairs(CommodityList) do
			local fS = econ.supply[id] or 0
			local fD = econ.demand[id] or 0
			local localSupplyFlow = localSupplyMap and localSupplyMap[id] or 0
			local eStock = computeTargetStockEquilibrium(localSupplyFlow, flowToAmount(fS), flowToAmount(fD))
			market.supply[id] = extrapolate_bounded_sd_walk(randCatchup, market.supply[id], dT, fS)
			market.demand[id] = extrapolate_bounded_sd_walk(randCatchup, market.demand[id], dT, fD)
			local eiStock = computeTargetStockEquilibrium(localSupplyFlow, market.supply[id], market.demand[id])
			local sStock = math.max(1, eStock * kStockDeviation)
			local siStock = math.max(1, eiStock * kStockDeviation)
			market.stock[id] = math.max(0, math.ceil(extrapolate_bounded_walk(randCatchup, market.stock[id], dR, sStock, eiStock, siStock)))
			if market.history[id] then
				local decayed = market.history[id] * histDecay
				market.history[id] = (math.abs(decayed) >= 0.5) and decayed or nil
			end
		end
		cursorTime = (startDay + skipDays) * SECONDS_PER_DAY
	end

	local function applyWakePull(dayIdx)
		local randWake = Rand.New(sbody.seed .. '-marketWake-' .. tostring(dayIdx))
		local dT = 1.0 / kSupplyDemandScale
		for _, id in ipairs(CommodityList) do
			local fS = econ.supply[id] or 0
			local fD = econ.demand[id] or 0
			local localSupplyFlow = localSupplyMap and localSupplyMap[id] or 0

			market.supply[id] = extrapolate_bounded_sd_walk(randWake, market.supply[id], dT, fS)
			market.demand[id] = extrapolate_bounded_sd_walk(randWake, market.demand[id], dT, fD)

			local curSupply = market.supply[id] or 0
			local curDemand = market.demand[id] or 0
			local eiStock = computeTargetStockEquilibrium(localSupplyFlow, curSupply, curDemand)
			local curStock = market.stock[id] or 0
			local netDemand = math.max(0, curDemand - curSupply)

			local excess = math.max(0, curStock - eiStock)
			local excessPull = (excess > 0) and math.min(excess, netDemand + math.max(0, excess - netDemand) * 0.5) or 0
			local opPull = 0
			if netDemand > 0 then
				opPull = math.ceil(netDemand * 0.45)
			elseif curDemand > 0 then
				opPull = math.ceil(curDemand * 0.20)
			end

			local minFloor = 0
			if (id == "hydrogen" or id == "military_fuel") and eiStock > 0 then
				minFloor = math.min(curStock, math.max(5, math.floor(eiStock * 0.15)))
			end

			local maxPullable = math.max(0, curStock - minFloor)
			local pulled = math.min(maxPullable, excessPull + opPull)
			market.stock[id] = math.max(0, math.floor(curStock - pulled + 0.5))

			local hist = market.history[id]
			if hist then
				if hist > 0 and pulled > 0 then
					hist = math.max(0, hist - pulled)
				end
				local decayed = hist * 0.5
				market.history[id] = (math.abs(decayed) >= 0.5) and decayed or nil
			end
		end
	end

	local function applyShiftOutput(eventTime, share)
		local randShift = Rand.New(sbody.seed .. '-marketShift-' .. tostring(math.floor(eventTime)))
		for _, id in ipairs(CommodityList) do
			local localSupplyFlow = localSupplyMap and localSupplyMap[id] or 0
			local curSupply = market.supply[id] or 0
			local curDemand = market.demand[id] or 0
			local eiStock = computeTargetStockEquilibrium(localSupplyFlow, curSupply, curDemand)
			local jitter = math.clamp(randShift:Normal(1.0, kStockDeviation * 0.5), 0.75, 1.25)
			local targetStock = math.max(0, math.ceil(eiStock * jitter))
			local curStock = market.stock[id] or 0

			if curStock < targetStock then
				local dailyOutput
				if curSupply > curDemand then
					dailyOutput = math.max(eiStock * 0.55, (curSupply - curDemand) * 0.75)
				elseif curSupply > 0 or localSupplyFlow > 0 then
					dailyOutput = math.max(1, eiStock * 0.45)
				else
					dailyOutput = eiStock * 0.15
				end
				local addQty = math.min(targetStock - curStock, math.max(0, math.floor(dailyOutput * share + 0.5)))
				if addQty > 0 then
					market.stock[id] = curStock + addQty
					local hist = market.history[id]
					if hist and hist < 0 then
						local nextHist = math.min(0, hist + addQty * 0.5)
						market.history[id] = (math.abs(nextHist) >= 0.5) and nextHist or nil
					end
				end
			end
		end
	end

	local lastFiredTime = lastUpdate
	local loopStartDay = math.floor(cursorTime / SECONDS_PER_DAY)
	for d = loopStartDay, endDay do
		local dayBase = d * SECONDS_PER_DAY
		local wakeTs = dayBase + sched.wakeHour * SECONDS_PER_HOUR
		if wakeTs > cursorTime and wakeTs <= now then
			applyWakePull(d)
			lastFiredTime = wakeTs
		end
		for _, outHour in ipairs(sched.outputHours) do
			local outTs = dayBase + outHour * SECONDS_PER_HOUR
			if outTs > cursorTime and outTs <= now then
				applyShiftOutput(outTs, sched.shiftShare)
				lastFiredTime = outTs
			end
		end
	end

	market.updated = lastFiredTime
	if sbody and sbody.system and sbody.system.path then
		Economy.InvalidateSystemTradeSummary(sbody.system.path)
	end

end

---@param stationPath SystemPath
---@param commodityId string
---@param deltaTons number
---@param simNow number?
---@return number appliedTons
---@return number newStock
function Economy.ApplyStationTrade(stationPath, commodityId, deltaTons, simNow)
	if not stationPath or not commodityId or not deltaTons or deltaTons == 0 then
		return 0, 0
	end
	local okSb, sbody = pcall(function() return stationPath:GetSystemBody() end)
	if not okSb or not sbody or sbody.superType ~= "STARPORT" then
		return 0, 0
	end

	ensureSystemPrecached(sbody.system)
	local market = Economy.InitPersistentMarket(sbody)
	Economy.UpdateStationMarket(sbody, market, simNow)

	local curStock = market.stock[commodityId] or 0
	local applied = deltaTons
	if deltaTons < 0 then
		applied = math.max(0, curStock + deltaTons) - curStock
	end

	local newStock = math.max(0, math.floor(curStock + applied + 0.5))
	market.stock[commodityId] = newStock

	local fS, fD = Economy.GetCommodityFlowParams(sbody, commodityId)
	local eStock = math.max(25, computeTargetStockEquilibrium(Economy.GetLocalSupply(sbody.path, commodityId), flowToAmount(fS), flowToAmount(fD)))
	local histCap = math.max(2000, eStock * 6)
	market.history[commodityId] = math.clamp((market.history[commodityId] or 0) + applied, -histCap, histCap)

	Economy.InvalidateSystemTradeSummary(sbody.system.path)
	if applied ~= 0 then
		local PoliticsEngine = getPoliticsEngine()
		if PoliticsEngine and PoliticsEngine.RecordMarketTrade then
			pcall(PoliticsEngine.RecordMarketTrade, sbody.system.path, commodityId, applied, "FLEET_OR_NPC_TRADE", simNow)
		end
	end
	return applied, newStock
end

-- Function: CreateStationMarket
--
-- Initialize a station market for the given space station.
-- By default, the returned market will not be cached anywhere and will not
-- persist. Use InitPersistentMarket instead.
---@param sbody SystemBody
---@param time number?
---@return Economy.StationMarket
function Economy.CreateStationMarket(sbody, time)
	time = time or 0

	---@type Economy.StationMarket
	local market = {
		supply = {},
		demand = {},
		stock = {},
		history = {},
		updated = Game.time
	}

	for id, _ in pairs(Commodities) do
		Economy.CreateCommodityMarket(sbody, id, market, time)
	end

	return market
end

---@param path SystemPath
---@return Economy.StationMarket
function Economy.GetStationMarket(path)
	return persistentMarket[path] or sEmptyMarket
end

-- Function: InitPersistentMarket
--
-- Initialize and return a persistent market entry for the given system body.
-- If a persistent market is already cached, return the cached market instead.
---@param sbody SystemBody
---@return Economy.StationMarket
function Economy.InitPersistentMarket(sbody)
	if not persistentMarket[sbody.path] then
		persistentMarket[sbody.path] = Economy.CreateStationMarket(sbody, Game.time)
	end

	return persistentMarket[sbody.path]
end

-- Function: GetMaxStockForPrice
--
-- Returns the maximum commodity stocking at any station based on price
-- adjusted for some rarity curve by an exponent.
--
-- The higher the nominal price of the commodity, the exponentially less
-- maximum stock this station will have of it - this models commodity rarity
-- as a function of commodity price.
function Economy.GetMaxStockForPrice(price)
	return 290000 / price^1.217
end

-- Function: GetMarketPrice
--
-- Return a modified price according to the given price modifier factor
function Economy.GetMarketPrice(price, pricemod)
	if (price or 0) >= 0 then
		return price * (1 + pricemod * 0.01)
	end

	local effMod = Economy.NormalizeCommodityPriceMod(price, pricemod)
	local absBase = math.abs(price)
	if effMod >= Economy.MajorImportThreshold then
		-- Major Import: station actively pays positive credits on delivery
		local excess = (effMod - Economy.MajorImportThreshold) * 0.01
		return absBase * math.min(0.80, 0.15 + excess * 1.5)
	elseif effMod >= Economy.MinorImportThreshold then
		-- Minor Import: near zero, still slightly negative (small disposal fee -> profitable arbitrage)
		local span = Economy.MajorImportThreshold - Economy.MinorImportThreshold
		local t = (effMod - Economy.MinorImportThreshold) / span
		return -absBase * (0.22 - 0.18 * t)
	else
		-- Export (effMod <= -4%): larger surplus (more negative effMod) pays a bigger haul-away bounty
		return price * (1.0 - effMod * 0.01)
	end
end

function Economy.OnGameEnd()
	economyCache = {}
	neighborhoodCache = {}
	supplyGroupCache = utils.automagic()

	persistentMarket = {}
	remotePrecachedQueue = {}
	remotePrecachedSet = {}
	tradeSummaryCache = {}
	systemAvailabilityCache = {}
	crisisMultCache = {}
	crisisMultCacheBucket = -1
	crisisMultCacheCount = 0
end

Serializer:Register("Economy",
	function()
		---@type table<SystemPath, Economy.StationMarket>
		local market = utils.filter_table(persistentMarket, function(path, mkt)
			-- Any market which would be observable after a load must be persisted in the savefile.
			-- This is all markets in the current system, and any other persistent markets which
			-- the player has acted upon sufficiently recently that the market state is still perturbed.
			return next(mkt.history) ~= nil or Game.system ~= nil and Game.system.path == path:SystemOnly()
		end)

		-- To save space in the savefile, we convert market data from key-value tables to arrays of values
		-- using a shared commodity index across all markets in the save file.
		-- This eliminates N copies of commodity names, and allows the code to take advantage of a potential
		-- future optimization to compactly store array-tables.
		local commodity_indices = utils.build_array(utils.keys(Commodities))
		table.sort(commodity_indices)

		local map_commodities = function(t)
			local out = {}

			for i = 1, #commodity_indices do
				out[i] = t[commodity_indices[i]]
			end

			return out
		end

		-- Convert market table to arrays of values rather than string tables.
		market = utils.map_table(market, function(k, mkt)
			local new_mkt = {}

			new_mkt.history = map_commodities(mkt.history)
			new_mkt.supply = map_commodities(mkt.supply)
			new_mkt.demand = map_commodities(mkt.demand)
			new_mkt.stock = map_commodities(mkt.stock)
			new_mkt.updated = mkt.updated

			return k, new_mkt
		end)

		return {
			commodities = commodity_indices,
			market = market
		}
	end,
	function(data)
		local commodity_cache = data.commodities

		local map_commodities = function(t)
			local out = {}

			for i, v in pairs(t) do
				out[commodity_cache[i]] = v
			end

			return out
		end

		-- Convert condensed array tables to maps of values
		persistentMarket = utils.map_table(data.market or {}, function(k, mkt)
			local new_mkt = {}

			new_mkt.history = map_commodities(mkt.history)
			new_mkt.supply = map_commodities(mkt.supply)
			new_mkt.demand = map_commodities(mkt.demand)
			new_mkt.stock = map_commodities(mkt.stock)
			new_mkt.updated = mkt.updated

			return k, new_mkt
		end)
	end
)

return Economy
