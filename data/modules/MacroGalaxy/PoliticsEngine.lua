-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

--
-- PoliticsEngine: Plan M Galactic Politics, Governance & Living Elections
-- Phase 1 (Milestones M1-M3d):
--   - M1: Sparse storage, versioned save schema, pre-M save migration,
--         chronological catch-up queue, border-shift office reset.
--   - M2: 4-axis sparse per-system Strain & 5-bloc True vs. Reported Opinion
--         (with Repression Fear Mask), lazy mean-reversion & pruning.
--   - M3a: 6 Governance Models + WARLORD, staggered clocks, pre-rolled
--          mortality + InterCast health foreshadowing, local->national promotion.
--   - M3b: Two-axis Ideological Compass, party/coalition/clique/court/wing
--          seats & institutional vote math.
--   - M3c: History-driven Dynamic Platforms, 2 Strengths + 1 Flaw traits,
--          issue-activated bundled voting, Midterms/AGMs/Congresses/Snap Elections.
--   - M3d: Hidden Motives, Stance & Lobbying Ledger, Career Reversal &
--          Scandal Exposé InterCast coverage.
--
-- Pure Lua 5.2.2 compatible.
--

local Event          = require 'Event'
local Game           = require 'Game'
local Timer          = require 'Timer'
local Serializer     = require 'Serializer'
local SystemPath     = require 'SystemPath'
local PoliticalNames = require 'PoliticalNames'
local PoliticsModel  = require 'PoliticsModel'

local PoliticsEngine = {}

PoliticsEngine.SCHEMA_VERSION = 1
PoliticsEngine.NAME_REGISTRY_VERSION = PoliticalNames.NAME_REGISTRY_VERSION

local SECONDS_PER_DAY = 86400
local DAYS_PER_YEAR = 365
local MAX_DAYS_PER_SLICE = 2.0
local MIN_SLICE_INTERVAL_REAL_SEC = 0.08
local MAX_SYSMETA_CACHE = 512

-- Lazily cached modules to avoid circular top-level requires
local cachedInterCast = false
local cachedMacroEngine = false
local cachedStockExchange = false
local cachedTaxAuthority = false

local function getInterCast()
	if cachedInterCast == false then
		local ok, mod = pcall(require, 'modules.InterCast.InterCast')
		cachedInterCast = ok and mod or nil
	end
	return cachedInterCast
end

local function getMacroEngine()
	if cachedMacroEngine == false then
		local ok, mod = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
		cachedMacroEngine = ok and mod or nil
	end
	return cachedMacroEngine
end

local function getStockExchange()
	if cachedStockExchange == false then
		local ok, mod = pcall(require, 'modules.Economy.StockExchange')
		cachedStockExchange = ok and mod or nil
	end
	return cachedStockExchange
end

local function getTaxAuthority()
	if cachedTaxAuthority == false then
		local ok, mod = pcall(require, 'modules.Economy.TaxAuthority')
		cachedTaxAuthority = ok and mod or nil
	end
	return cachedTaxAuthority
end

-- Runtime & serialized state
local state = {}
local timerActive = false
local catchupPending = false
local lastParallelSliceClock = 0
local nextPollWireAt = 0
local nextSweepAt = 0
local nextInstPulseAt = 0
local nextWarlordWireAt = 0
local eventQueueDirty = false
local sysMetaCache = {}
local sysMetaCacheCount = 0

local function makeDefaultState()
	return {
		schemaVersion = PoliticsEngine.SCHEMA_VERSION,
		nameRegistryVersion = PoliticsEngine.NAME_REGISTRY_VERSION,
		lastSimulationTime = 0,
		nextEventSeq = 1,
		nextOfficialSeq = 1,
		pollCursor = 1,
		initialized = false,
		factions = {},       -- factionName -> { govModel, isColonial, isMajor, parentFaction, homeworldKey, homeworldMeta, leader, heir, rulingPartyId, inst, platformId, termStartYear, termCount, electionCount, scandalPenalty, exposureRisk, fearMaskBrokenUntil, recentHistory, candidatePool, oppositionPool, nextCycleAt, nextMidtermAt }
		officeState = {},    -- "x,y,z,i:b:slot" -> { gen, termStartYear, ownerFaction }
		systemStrain = {},   -- "x,y,z,i" -> { fuel, food, ind, civil, updatedAt }
		systemOpinion = {},  -- "x,y,z,i" -> { delta, tradeBoost, maskBrokenUntil, updatedAt }
		stanceLedger = {},   -- array of { officialId, factionName, issueAxis, stanceOrLobby, kind, year, breached }
		eventQueue = {},     -- array of { id, dueTime, kind, factionName, payload }
	}
end

state = makeDefaultState()

-- Calendar helpers (Game.GetPartsFromDateTime returns sec, min, hour, day, month, year)
local function getYearForTime(t)
	t = t or (Game and Game.time) or 0
	if Game and Game.GetPartsFromDateTime then
		local ok, _, _, _, _, _, yr = pcall(Game.GetPartsFromDateTime, t)
		if ok and type(yr) == "number" then
			return yr
		end
	end
	return 3200 + math.floor(t / (DAYS_PER_YEAR * SECONDS_PER_DAY))
end

local function yearToSimTime(year, refTime)
	local curT = refTime or (Game and Game.time) or 0
	local curYr = getYearForTime(curT)
	return curT + (year - curYr) * DAYS_PER_YEAR * SECONDS_PER_DAY
end

local function canonicalSysKey(sysOrPath)
	if not sysOrPath then return nil end
	if type(sysOrPath) == "string" then return sysOrPath end
	local sp = sysOrPath.path or sysOrPath
	if sp and sp.sectorX ~= nil then
		return string.format("%d,%d,%d,%d", sp.sectorX, sp.sectorY, sp.sectorZ, sp.systemIndex or 0)
	end
	return nil
end

local function makeOfficeSlotKey(sysKey, bodyIndex, officeSlot)
	return string.format("%s:%d:%s", tostring(sysKey or "0,0,0,0"), tonumber(bodyIndex) or 0, tostring(officeSlot or "SYSTEM_REP"))
end

local function emitPoliticalArticle(opts)
	local ic = getInterCast()
	if not ic or not ic.AddArticle then return end
	local ts = opts.timestamp or (Game and Game.time) or 0
	local dateStr = ic.FormatDate and ic.FormatDate(ts) or nil
	local timeStr = ic.FormatTime and ic.FormatTime(ts) or nil
	local sysPathObj = nil
	if opts.systemPath and opts.systemPath.sectorX ~= nil then
		sysPathObj = opts.systemPath
	end
	ic.AddArticle({
		id = opts.id or ("pol_" .. tostring(math.floor(ts)) .. "_" .. tostring(state.nextEventSeq)),
		category = opts.category or "POLITICS",
		headline = opts.headline or "POLITICAL DISPATCH",
		system = opts.system or "Galactic Capital",
		systemPath = sysPathObj,
		date = dateStr,
		timeStr = timeStr,
		timestamp = ts,
		bureau = opts.bureau or "InterCast Political Desk",
		summary = opts.summary or "",
		body = opts.body or "",
		urgent = opts.urgent == true,
	})
end

-- Event queue helpers (strict chronological order by dueTime, then id; lazy sort)
local function ensureQueueSorted()
	if not eventQueueDirty then return end
	eventQueueDirty = false
	table.sort(state.eventQueue, function(a, b)
		if a.dueTime == b.dueTime then
			return a.id < b.id
		end
		return a.dueTime < b.dueTime
	end)
end

local function scheduleEvent(dueTime, kind, factionName, payload)
	if not dueTime or not kind then return nil end
	local seq = state.nextEventSeq or 1
	state.nextEventSeq = seq + 1
	local ev = {
		id = seq,
		dueTime = dueTime,
		kind = kind,
		factionName = factionName,
		payload = payload,
	}
	table.insert(state.eventQueue, ev)
	eventQueueDirty = true
	return ev
end

local function cancelFactionEvents(factionName, kindFilter)
	if not factionName then return end
	for i = #state.eventQueue, 1, -1 do
		local ev = state.eventQueue[i]
		if ev.factionName == factionName and (not kindFilter or ev.kind == kindFilter) then
			table.remove(state.eventQueue, i)
		end
	end
end

local function cacheSysMeta(sysKey, meta)
	if not sysKey or not meta then return end
	if not sysMetaCache[sysKey] then
		if sysMetaCacheCount >= MAX_SYSMETA_CACHE then
			sysMetaCache = {}
			sysMetaCacheCount = 0
		end
		sysMetaCacheCount = sysMetaCacheCount + 1
	end
	sysMetaCache[sysKey] = meta
end

local function resolveSystemMeta(sysOrPath, hint)
	local sysKey = canonicalSysKey(sysOrPath)
	if sysKey and sysMetaCache[sysKey] and (type(sysOrPath) == "string" or not (type(sysOrPath) == "table" and sysOrPath.govtype ~= nil)) then
		local cached = sysMetaCache[sysKey]
		if not cached.sysKey then cached.sysKey = sysKey end
		return cached
	end

	local sysObj = nil
	if type(sysOrPath) == "table" or type(sysOrPath) == "userdata" then
		if sysOrPath.govtype ~= nil then
			sysObj = sysOrPath
		elseif sysOrPath.GetStarSystem then
			local ok, s = pcall(function() return sysOrPath:GetStarSystem() end)
			if ok and s then sysObj = s end
		end
	end

	-- Never call GetStarSystem() on string sysKey; build lightweight metadata from hint + seed
	if not sysObj then
		local h = hint or {}
		local fName = h.factionName or "Independent"
		local fData = state.factions[fName]
		local govModel = h.govModel or (fData and fData.govModel) or "PARLIAMENTARY"
		local meta = {
			sysKey = sysKey or "0,0,0,0",
			sysName = h.sysName or sysKey or "Unknown",
			factionName = fName,
			govType = h.govType or "CISLIBDEM",
			govModel = govModel,
			isUngoverned = false,
			isColonial = (h.isColonial == true) or (fData and fData.isColonial == true) or false,
			seed = h.seed or PoliticalNames.HashSeed(sysKey or "sys"),
			lawlessness = h.lawlessness or 0.20,
			population = h.population or 0.25,
		}
		if sysKey and (h.factionName or h.seed) then
			cacheSysMeta(sysKey, meta)
		end
		return meta
	end

	local factionName = (sysObj.faction and sysObj.faction.name) or "Independent"
	local govType = sysObj.govtype or "CISLIBDEM"
	local govModel, isColonial = PoliticsModel.MapGovType(govType, factionName)
	local meta = {
		sysKey = sysKey or "0,0,0,0",
		sysName = sysObj.name or sysKey or "Unknown",
		factionName = factionName,
		govType = govType,
		govModel = govModel or "PARLIAMENTARY",
		isUngoverned = (govModel == nil),
		isColonial = isColonial,
		seed = sysObj.seed or PoliticalNames.HashSeed(sysKey or "sys"),
		lawlessness = sysObj.lawlessness or 0.20,
		population = sysObj.population or 0.25,
	}
	if sysKey then
		cacheSysMeta(sysKey, meta)
	end
	return meta
end

local function assignNewOfficialId(rec)
	local oid = state.nextOfficialSeq or 1
	state.nextOfficialSeq = oid + 1
	rec.id = oid
	return rec
end

local function scheduleLeaderMortality(factionName, leader, now)
	if not leader or not leader.deathYear then return end
	cancelFactionEvents(factionName, "HEALTH_FORESHADOW")
	cancelFactionEvents(factionName, "NATURAL_DEATH")

	local deathTime = yearToSimTime(leader.deathYear, now)
	if deathTime <= now + 30 * SECONDS_PER_DAY then
		deathTime = now + 90 * SECONDS_PER_DAY
	end
	local rand = PoliticalNames.NewRand("MORT:" .. tostring(factionName) .. ":" .. tostring(leader.id or leader.f))
	local leadDays = rand:Integer(60, 180)
	local foreTime = deathTime - leadDays * SECONDS_PER_DAY
	if foreTime > now + 5 * SECONDS_PER_DAY then
		scheduleEvent(foreTime, "HEALTH_FORESHADOW", factionName, { officialId = leader.id })
	end
	scheduleEvent(deathTime, "NATURAL_DEATH", factionName, { officialId = leader.id })
end

local function recordLeaderPledge(fData, axis, stanceVal, curYear)
	if not fData or not fData.leader or not axis then return end
	PoliticsEngine.RecordStance(fData.leader.id, fData.name, axis, stanceVal, "PLEDGE", curYear)
end

local function inferFallbackGovType(factionName)
	local lower = string.lower(tostring(factionName or ""))
	if string.find(lower, "empire") or string.find(lower, "kingdom") then
		return "EMPIRERULE"
	elseif string.find(lower, "corp") or string.find(lower, "syndicate") then
		return "CORPORATE"
	elseif string.find(lower, "scientific") or string.find(lower, "technoc") or string.find(lower, "academy") then
		return "COMMUNIST"
	elseif string.find(lower, "junta") or string.find(lower, "dictat") then
		return "MILDICT1"
	elseif string.find(lower, "horde") or string.find(lower, "pirate") or string.find(lower, "obsidian")
		or string.find(lower, "blood") or string.find(lower, "dagger") then
		return "DISORDER"
	elseif string.find(lower, "federation") or string.find(lower, "republic") then
		return "EARTHDEMOC"
	end
	return "CISLIBDEM"
end

local function initFactionRecord(fObj, now, staggerIdx)
	local fName = fObj.name
	if not fName or fName == "" then return nil end

	local curYear = getYearForTime(now)
	local hwKey = canonicalSysKey(fObj.homeworld)
	local hwSys = nil
	-- Only resolve C++ StarSystem for Major Powers during init to avoid 100-system generation stalls
	if fObj.isMajor == true and fObj.hasHomeworld and fObj.homeworld then
		local ok, s = pcall(function()
			local sp = fObj.homeworld.SystemOnly and fObj.homeworld:SystemOnly() or fObj.homeworld
			return sp:GetStarSystem()
		end)
		if ok and s then hwSys = s end
	end
	local rawGov = (hwSys and hwSys.govtype) or (type(fObj) == "table" and fObj.govtype) or nil
	if not rawGov or rawGov == "NONE" or rawGov == "INVALID" then
		rawGov = inferFallbackGovType(fName)
	end
	local govModel, isColonial = PoliticsModel.MapGovType(rawGov, fName)
	if not govModel then
		govModel, isColonial = PoliticsModel.MapGovType(inferFallbackGovType(fName), fName)
	end
	local hwMeta = {
		sysKey = hwKey,
		sysName = (hwSys and hwSys.name) or fName,
		factionName = fName,
		govType = rawGov,
		govModel = govModel,
		isColonial = isColonial,
		seed = (hwSys and hwSys.seed) or PoliticalNames.HashSeed(hwKey or fName),
		lawlessness = (hwSys and hwSys.lawlessness) or 0.18,
		population = (hwSys and hwSys.population) or (fObj.isMajor and 2.4 or 0.35),
	}
	if hwKey then
		cacheSysMeta(hwKey, hwMeta)
	end

	local parties = PoliticsModel.PARTIES_BY_MODEL[govModel] or PoliticsModel.PARTIES_BY_MODEL.PARLIAMENTARY
	local rand = PoliticalNames.NewRand("FAC:" .. fName)
	local rulingPartyId = rand:Integer(1, #parties)

	local leader = PoliticalNames.ResolveOfficial({
		seedKey = "LEADER:" .. fName,
		bodyIndex = 0,
		officeSlot = "MAJOR_EXEC",
		successionGen = 0,
		termStartYear = curYear,
		govModel = govModel,
		maxPartyId = #parties,
		forcedAffil = rulingPartyId,
	})
	assignNewOfficialId(leader)

	local heir = nil
	if govModel == "MONARCHY" then
		heir = PoliticalNames.ResolveOfficial({
			seedKey = "HEIR:" .. fName,
			bodyIndex = 0,
			officeSlot = "HEIR",
			successionGen = 0,
			termStartYear = curYear,
			govModel = govModel,
			dynastySurnameIdx = leader.l,
			maxPartyId = #parties,
			forcedAffil = rulingPartyId,
		})
		assignNewOfficialId(heir)
	end

	local inst = PoliticsModel.InitialInstitutionalState(govModel, rulingPartyId, rand)
	local partyDef = PoliticsModel.GetPartyDef(govModel, rulingPartyId)
	local baseStrain = PoliticsModel.GetBaselineStrain(PoliticalNames.HashSeed(fName), govModel, 0.2)
	local platform = PoliticsModel.GenerateDynamicPlatform(baseStrain, nil, partyDef, rand)

	local gInfo = PoliticsModel.GOV_MODEL_INFO[govModel]
	local staggerDays = ((staggerIdx or 1) * 53 + rand:Integer(15, 75)) % 360 + 45
	local nextCycleAt = nil
	local nextMidtermAt = nil

	if gInfo.termYears and gInfo.termYears > 0 then
		local cycleDays = math.max(90, math.floor(gInfo.termYears * DAYS_PER_YEAR * 0.55) + staggerDays)
		nextCycleAt = now + cycleDays * SECONDS_PER_DAY
		if govModel == "FEDERAL_REPUBLIC" then
			scheduleEvent(nextCycleAt, "ELECTION", fName)
			local midDays = math.max(60, cycleDays - math.floor(DAYS_PER_YEAR * 1.5))
			if midDays < 45 then midDays = cycleDays + DAYS_PER_YEAR * 2 end
			nextMidtermAt = now + midDays * SECONDS_PER_DAY
			scheduleEvent(nextMidtermAt, "MIDTERM", fName)
		elseif govModel == "PARLIAMENTARY" then
			scheduleEvent(nextCycleAt, "ELECTION", fName)
		elseif govModel == "CORPORATE" then
			nextCycleAt = now + (90 + (staggerDays % 240)) * SECONDS_PER_DAY
			scheduleEvent(nextCycleAt, "AGM", fName)
		elseif govModel == "TECHNOCRACY" then
			scheduleEvent(nextCycleAt, "PARTY_CONGRESS", fName)
		end
	elseif govModel == "WARLORD" then
		local wDays = rand:Integer(540, 880) + (staggerDays % 120)
		nextCycleAt = now + wDays * SECONDS_PER_DAY
		scheduleEvent(nextCycleAt, "WARLORD_CHALLENGE", fName)
	end

	local fData = {
		name = fName,
		govModel = govModel,
		isColonial = isColonial,
		isMajor = fObj.isMajor == true,
		parentFaction = (not fObj.isMajor and fObj.parentFaction and fObj.parentFaction ~= "") and fObj.parentFaction or nil,
		homeworldKey = hwKey,
		homeworldMeta = hwMeta,
		leader = leader,
		heir = heir,
		rulingPartyId = rulingPartyId,
		inst = inst,
		platformId = platform.id,
		termStartYear = curYear,
		termCount = 1,
		electionCount = 0,
		scandalPenalty = 0,
		exposureRisk = 0,
		fearMaskBrokenUntil = 0,
		recentHistory = {
			fuelCrises = 0,
			famineCount = 0,
			borderLosses = 0,
			borderGains = 0,
			piracy = 0,
			stagnation = 0,
			surplus = 0,
		},
		candidatePool = {},
		oppositionPool = {},
		nextCycleAt = nextCycleAt,
		nextMidtermAt = nextMidtermAt,
	}

	state.factions[fName] = fData
	scheduleLeaderMortality(fName, leader, now)
	recordLeaderPledge(fData, platform.triggerAxis, 1, curYear)
	if leader.hiddenMotive and leader.hiddenMotive > 0 then
		local mDef = PoliticalNames.GetHiddenMotiveDef(leader.hiddenMotive)
		if mDef and mDef.axis and mDef.axis ~= platform.triggerAxis then
			recordLeaderPledge(fData, mDef.axis, 1, curYear)
		end
	end
	return fData
end

function PoliticsEngine.SyncAllFactions(now)
	now = now or (Game and Game.time) or 0
	if state.lastSimulationTime == 0 then
		state.lastSimulationTime = now
	end

	local rawFactions = nil
	if Game and Game.GetFactions then
		local ok, list = pcall(Game.GetFactions)
		if ok and type(list) == "table" then
			rawFactions = list
		end
	end

	local added = 0
	if rawFactions and #rawFactions > 0 then
		local idx = 0
		for _, fObj in ipairs(rawFactions) do
			if fObj and fObj.name and not state.factions[fObj.name] then
				idx = idx + 1
				local okInit, rec = pcall(initFactionRecord, fObj, now, idx)
				if okInit and rec then
					added = added + 1
				end
			end
		end
	end

	state.initialized = (next(state.factions) ~= nil)
	return added
end

local function ensureInitialized(now)
	if state.initialized and next(state.factions) ~= nil then return end
	PoliticsEngine.SyncAllFactions(now)
end

-- Public helper to register/ensure a faction (useful in tests or dynamic splinters)
function PoliticsEngine.EnsureFaction(factionInput, now)
	now = now or (Game and Game.time) or 0
	local fObj = factionInput
	if type(factionInput) == "string" then
		if state.factions[factionInput] then return state.factions[factionInput] end
		if Game and Game.GetFaction then
			local ok, gf = pcall(Game.GetFaction, factionInput)
			if ok and gf then fObj = gf end
		end
		if type(fObj) == "string" then
			fObj = { name = factionInput, govtype = "CISLIBDEM", isMajor = false }
		end
	end
	if not fObj or not fObj.name then return nil end
	if state.factions[fObj.name] then return state.factions[fObj.name] end
	return initFactionRecord(fObj, now, 1)
end

-- M2: Sparse System Strain with lazy mean-reversion & baseline pruning
function PoliticsEngine.GetSystemStrain(sysOrPath, now, hint)
	now = now or (Game and Game.time) or 0
	local meta = resolveSystemMeta(sysOrPath, hint)
	local baseline = PoliticsModel.GetBaselineStrain(meta.seed, meta.govModel, meta.lawlessness)
	local rec = state.systemStrain[meta.sysKey]
	if not rec then
		return {
			fuel = baseline.fuel,
			food = baseline.food,
			ind = baseline.ind,
			civil = baseline.civil,
			baseline = baseline,
			perturbed = false,
			sysKey = meta.sysKey,
			sysName = meta.sysName,
			factionName = meta.factionName,
			govModel = meta.govModel,
		}
	end

	local fData = state.factions[meta.factionName]
	local halfLife = 28.0
	if fData and fData.leader then
		local tInfo = PoliticalNames.GetTraitInfo(fData.leader)
		local decayBonus = (tInfo.strengths[1] and tInfo.strengths[1].mods and tInfo.strengths[1].mods.strainDecay or 0)
			+ (tInfo.strengths[2] and tInfo.strengths[2].mods and tInfo.strengths[2].mods.strainDecay or 0)
		if decayBonus > 0 then
			halfLife = halfLife / (1.0 + decayBonus)
		end
	end

	local decayed, shouldPrune = PoliticsModel.DecayStrainRecord(rec, baseline, now, halfLife)
	if shouldPrune then
		state.systemStrain[meta.sysKey] = nil
	else
		rec.fuel = decayed.fuel
		rec.food = decayed.food
		rec.ind = decayed.ind
		rec.civil = decayed.civil
		rec.updatedAt = now
	end

	return {
		fuel = decayed.fuel,
		food = decayed.food,
		ind = decayed.ind,
		civil = decayed.civil,
		baseline = baseline,
		perturbed = not shouldPrune,
		sysKey = meta.sysKey,
		sysName = meta.sysName,
		factionName = meta.factionName,
		govModel = meta.govModel,
	}
end

function PoliticsEngine.ApplyStrainDelta(sysOrPath, deltas, now, hint)
	if not sysOrPath or not deltas then return nil end
	now = now or (Game and Game.time) or 0
	local meta = resolveSystemMeta(sysOrPath, hint)
	if meta.isUngoverned then return nil end

	local cur = PoliticsEngine.GetSystemStrain(meta.sysKey, now, meta)
	local f = math.max(0, math.min(100, cur.fuel + (deltas.fuel or 0)))
	local fd = math.max(0, math.min(100, cur.food + (deltas.food or 0)))
	local ind = math.max(0, math.min(100, cur.ind + (deltas.ind or 0)))
	local civ = math.max(0, math.min(100, cur.civil + (deltas.civil or 0)))

	local maxDiff = math.max(
		math.abs(f - cur.baseline.fuel),
		math.abs(fd - cur.baseline.food),
		math.abs(ind - cur.baseline.ind),
		math.abs(civ - cur.baseline.civil)
	)
	if maxDiff < 0.75 then
		state.systemStrain[meta.sysKey] = nil
	else
		state.systemStrain[meta.sysKey] = {
			fuel = f,
			food = fd,
			ind = ind,
			civil = civ,
			updatedAt = now,
		}
	end
	return state.systemStrain[meta.sysKey]
end

-- Market trade hook (deltaTons > 0 = delivery/relief; deltaTons < 0 = purchase/extraction)
function PoliticsEngine.RecordMarketTrade(sysOrPath, commodityId, deltaTons, _sourceKind, simTime)
	if not sysOrPath or not commodityId or not deltaTons or deltaTons == 0 then return end
	local axis = PoliticsModel.COMMODITY_STRAIN_AXIS[commodityId]
	if not axis then return end
	local now = simTime or (Game and Game.time) or 0
	local meta = resolveSystemMeta(sysOrPath)
	if meta.isUngoverned then return end

	-- Population damping so 100t moves a frontier outpost strongly and a core world modestly
	local popDamp = 1.0 / (1.0 + math.sqrt(math.max(0.05, meta.population)) * 0.85)
	local mag = math.min(18.0, (math.abs(deltaTons) / 14.0) * popDamp)
	-- Negative deltaTons (bought from station) drains stock -> raises strain; positive relieves strain
	local delta = (deltaTons < 0) and mag or (-mag * 0.85)
	PoliticsEngine.ApplyStrainDelta(meta.sysKey, { [axis] = delta }, now, meta)

	-- Track positive trade volume boost for Layer 3-5 local official popularity
	if deltaTons > 0 then
		local opRec = state.systemOpinion[meta.sysKey] or { delta = 0, tradeBoost = 0, maskBrokenUntil = 0, updatedAt = now }
		opRec.tradeBoost = math.min(15, (opRec.tradeBoost or 0) + math.min(6, math.abs(deltaTons) / 25.0))
		opRec.updatedAt = now
		state.systemOpinion[meta.sysKey] = opRec
	end
end

-- M2: Sparse System Opinion & Fear Mask
function PoliticsEngine.GetSystemOpinion(sysOrPath, now, blocsOverride, hint)
	now = now or (Game and Game.time) or 0
	local meta = resolveSystemMeta(sysOrPath, hint)
	local strain = PoliticsEngine.GetSystemStrain(meta.sysKey, now, meta)

	local opRec = state.systemOpinion[meta.sysKey]
	local delta = 0
	local tradeBoost = 0
	local maskBroken = false
	if opRec then
		local dtDays = math.max(0, (now - (opRec.updatedAt or now)) / SECONDS_PER_DAY)
		local decay = math.pow(0.5, dtDays / 25.0)
		delta = (opRec.delta or 0) * decay
		tradeBoost = (opRec.tradeBoost or 0) * decay
		maskBroken = (opRec.maskBrokenUntil or 0) > now
		if math.abs(delta) < 0.5 and tradeBoost < 0.3 and not maskBroken then
			state.systemOpinion[meta.sysKey] = nil
		else
			opRec.delta = delta
			opRec.tradeBoost = tradeBoost
			opRec.updatedAt = now
		end
	end

	local fData = state.factions[meta.factionName]
	if fData and (fData.fearMaskBrokenUntil or 0) > now then
		maskBroken = true
	end
	if fData and fData.leader then
		local tInfo = PoliticalNames.GetTraitInfo(fData.leader)
		for _, s in ipairs(tInfo.strengths or {}) do
			if s.mods and s.mods.approvalBonus then
				delta = delta + s.mods.approvalBonus * 0.5
			end
		end
		if tInfo.flaw and tInfo.flaw.mods and tInfo.flaw.mods.approvalBonus then
			delta = delta + tInfo.flaw.mods.approvalBonus * 0.5
		end
	end

	local taxRate = 0.08
	local ta = getTaxAuthority()
	if ta and ta.GetFactionTaxRate then
		local ok, tr = pcall(ta.GetFactionTaxRate, meta.factionName, meta.sysName)
		if ok and type(tr) == "number" then taxRate = tr end
	end

	local blocs = blocsOverride or PoliticsModel.DeriveSystemBlocs({
		population = meta.population,
		govModel = meta.govModel,
		hasGasGiant = (meta.seed % 3 == 0),
		hasRings = (meta.seed % 2 == 0),
		hasEarthLike = (meta.population > 0.5),
		stationCount = 1,
		isBorder = false,
	})

	local res = PoliticsModel.ComputeSystemOpinion(strain, blocs, meta.govModel, taxRate, delta, maskBroken, meta.seed)
	res.sysKey = meta.sysKey
	res.sysName = meta.sysName
	res.factionName = meta.factionName
	res.govModel = meta.govModel
	res.blocs = blocs
	res.strain = strain
	res.tradeBoost = tradeBoost
	return res
end

function PoliticsEngine.ApplyOpinionShock(sysOrPath, deltaVal, breakMaskDays, now)
	now = now or (Game and Game.time) or 0
	local meta = resolveSystemMeta(sysOrPath)
	local rec = state.systemOpinion[meta.sysKey] or { delta = 0, maskBrokenUntil = 0, updatedAt = now }
	rec.delta = math.max(-60, math.min(40, (rec.delta or 0) + (deltaVal or 0)))
	if breakMaskDays and breakMaskDays > 0 then
		rec.maskBrokenUntil = math.max(rec.maskBrokenUntil or 0, now + breakMaskDays * SECONDS_PER_DAY)
	end
	rec.updatedAt = now
	state.systemOpinion[meta.sysKey] = rec
	return rec
end

-- Layers 3-5: Zero-byte lazy local official resolution + derived popularity
function PoliticsEngine.GetLocalOfficial(sysOrPath, bodyIndex, officeSlot, now)
	now = now or (Game and Game.time) or 0
	local meta = resolveSystemMeta(sysOrPath)
	if meta.isUngoverned then return nil end

	local slot = officeSlot or "SYSTEM_REP"
	if meta.isColonial and slot == "SYSTEM_REP" then
		slot = "COLONIAL_GOV"
	end
	local bIdx = tonumber(bodyIndex) or 0
	local slotKey = makeOfficeSlotKey(meta.sysKey, bIdx, slot)
	local sparse = state.officeState[slotKey]
	local gen = sparse and sparse.gen or 0
	local termStartYear = (sparse and sparse.termStartYear) or 3200
	local govModel = meta.govModel
	if sparse and sparse.ownerFaction and state.factions[sparse.ownerFaction] then
		govModel = state.factions[sparse.ownerFaction].govModel
	end

	local parties = PoliticsModel.PARTIES_BY_MODEL[govModel] or PoliticsModel.PARTIES_BY_MODEL.PARLIAMENTARY
	local rec = PoliticalNames.ResolveOfficial({
		seedKey = meta.sysKey,
		bodyIndex = bIdx,
		officeSlot = slot,
		successionGen = gen,
		termStartYear = termStartYear,
		govModel = govModel,
		maxPartyId = #parties,
	})

	local strain = PoliticsEngine.GetSystemStrain(meta.sysKey, now, meta)
	local avgStrain = (strain.fuel + strain.food + strain.ind + strain.civil) * 0.25
	local opRec = state.systemOpinion[meta.sysKey]
	local tradeBoost = (opRec and opRec.tradeBoost) or 0
	local popularity = math.max(5, math.min(98, math.floor(84 - avgStrain * 0.72 + tradeBoost + ((rec.f % 9) - 4) + 0.5)))

	return {
		rec = rec,
		slotKey = slotKey,
		gen = gen,
		termStartYear = termStartYear,
		govModel = govModel,
		tier = slot,
		title = PoliticalNames.GetTitle(govModel, slot, rec.g),
		fullName = PoliticalNames.FormatName(rec),
		fullTitleName = PoliticalNames.GetFullTitleName(rec, govModel, slot),
		popularity = popularity,
		sysKey = meta.sysKey,
		sysName = meta.sysName,
		factionName = (sparse and sparse.ownerFaction) or meta.factionName,
	}
end

-- M3a: Local-to-National Promotion Ladder (Layers 3-5 -> Active Roster candidatePool)
function PoliticsEngine.PromoteLocalOfficial(factionName, sysOrPath, bodyIndex, officeSlot, now)
	now = now or (Game and Game.time) or 0
	local fData = PoliticsEngine.EnsureFaction(factionName, now)
	if not fData then return nil end

	local localInfo = PoliticsEngine.GetLocalOfficial(sysOrPath, bodyIndex, officeSlot, now)
	if not localInfo then return nil end

	local promoted = {}
	for k, v in pairs(localInfo.rec) do
		promoted[k] = v
	end
	assignNewOfficialId(promoted)
	promoted.originSysKey = localInfo.sysKey
	promoted.promotedFrom = localInfo.tier

	table.insert(fData.candidatePool, promoted)

	-- Increment local office successionGen so the local post spawns a fresh replacement
	state.officeState[localInfo.slotKey] = {
		gen = (localInfo.gen or 0) + 1,
		termStartYear = getYearForTime(now),
		ownerFaction = fData.name,
	}

	return promoted
end

-- M1: Border-Shift Office Reset (Plan K adaptive borders / Plan J3 conquest)
function PoliticsEngine.OnSystemOwnershipChanged(systemPath, newFactionName, oldFactionName, simTime)
	local now = simTime or (Game and Game.time) or 0
	local curYear = getYearForTime(now)
	local sysKey = canonicalSysKey(systemPath)
	if not sysKey then return end

	local prefix = sysKey .. ":"
	local touchedSysRep = false
	for slotKey, entry in pairs(state.officeState) do
		if string.sub(slotKey, 1, #prefix) == prefix then
			entry.gen = (entry.gen or 0) + 1
			entry.termStartYear = curYear
			entry.ownerFaction = newFactionName or "Independent"
			if string.sub(slotKey, -#(":SYSTEM_REP")) == ":SYSTEM_REP" then
				touchedSysRep = true
			end
		end
	end
	if not touchedSysRep then
		local repKey = makeOfficeSlotKey(sysKey, 0, "SYSTEM_REP")
		state.officeState[repKey] = {
			gen = 1,
			termStartYear = curYear,
			ownerFaction = newFactionName or "Independent",
		}
	end

	-- Clean up displaced Active Roster officials from the old faction
	if oldFactionName and state.factions[oldFactionName] then
		local oldF = state.factions[oldFactionName]
		oldF.recentHistory.borderLosses = (oldF.recentHistory.borderLosses or 0) + 1
		for i = #oldF.candidatePool, 1, -1 do
			local c = oldF.candidatePool[i]
			if c.originSysKey == sysKey then
				table.remove(oldF.candidatePool, i)
				c.exiledFrom = sysKey
				table.insert(oldF.oppositionPool, c)
			end
		end
	end

	if newFactionName and state.factions[newFactionName] then
		local newF = state.factions[newFactionName]
		newF.recentHistory.borderGains = (newF.recentHistory.borderGains or 0) + 1
	end

	PoliticsEngine.ApplyOpinionShock(systemPath, -12, 30, now)
end

-- M3d: Stance & Lobbying Ledger + Career Reversals / Scandal Exposés
function PoliticsEngine.RecordStance(officialId, factionName, issueAxis, stanceOrLobby, kind, year)
	if not officialId or not issueAxis then return end
	table.insert(state.stanceLedger, {
		officialId = officialId,
		factionName = factionName,
		issueAxis = issueAxis,
		stanceOrLobby = stanceOrLobby,
		kind = kind or "PLEDGE",
		year = year or getYearForTime(),
		breached = false,
	})
	if #state.stanceLedger > 400 then
		table.remove(state.stanceLedger, 1)
	end
end

function PoliticsEngine.TriggerScandalExpose(factionName, breachedEntry, simTime)
	local now = simTime or (Game and Game.time) or 0
	local fData = state.factions[factionName]
	if not fData or not fData.leader then return end

	local leaderName = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC")
	local axisLabel = (breachedEntry and breachedEntry.issueAxis) or "policy"
	fData.scandalPenalty = math.min(45, (fData.scandalPenalty or 0) + 18)
	fData.exposureRisk = 0
	fData.fearMaskBrokenUntil = now + 90 * SECONDS_PER_DAY

	emitPoliticalArticle({
		id = string.format("pol_expose_%s_%d", fData.name, math.floor(now)),
		category = "POLITICS",
		headline = string.format("SCANDAL EXPOSÉ: %s IMPLICATED IN %s REVERSAL", string.upper(leaderName), string.upper(axisLabel)),
		system = fData.name,
		timestamp = now,
		bureau = "InterCast Investigative Desk",
		summary = string.format("Leaked ledger records reveal %s acted covertly against prior %s commitments.", leaderName, axisLabel),
		body = string.format("Investigative journalists have published authenticated records showing %s of %s quietly undermined their stated %s mandate. Opposition blocs are demanding immediate accountability.", leaderName, fData.name, axisLabel),
		urgent = true,
	})

	local se = getStockExchange()
	if se and se.ApplyNewsShock then
		pcall(se.ApplyNewsShock, nil, -0.035, -0.005, 48, "Political Scandal Exposé: " .. fData.name)
	end

	-- Institutional fallout
	if fData.govModel == "PARLIAMENTARY" then
		PoliticsEngine.TriggerParliamentaryWalkoutCheck(fData.name, now, "scandal_expose")
	elseif fData.govModel == "MILITARY_JUNTA" and fData.inst and fData.inst.keys then
		fData.inst.keys.security = math.max(5, fData.inst.keys.security - 22)
		fData.inst.keys.economic = math.max(5, fData.inst.keys.economic - 18)
	elseif fData.govModel == "CORPORATE" and fData.inst then
		fData.inst.badQuarters = (fData.inst.badQuarters or 0) + 2
	end
end

function PoliticsEngine.RecordOfficialAction(factionName, issueAxis, actionDirection, isCovert, simTime)
	local now = simTime or (Game and Game.time) or 0
	local fData = state.factions[factionName]
	if not fData or not fData.leader then return false end

	local breached = nil
	for i = #state.stanceLedger, 1, -1 do
		local entry = state.stanceLedger[i]
		if entry.officialId == fData.leader.id and entry.issueAxis == issueAxis and not entry.breached then
			if (entry.stanceOrLobby or 1) * (actionDirection or 1) < 0 then
				breached = entry
				break
			end
		end
	end
	if not breached then return false end

	local leaderName = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC")
	if not isCovert then
		breached.breached = true
		fData.scandalPenalty = math.min(45, (fData.scandalPenalty or 0) + 12)
		emitPoliticalArticle({
			id = string.format("pol_reversal_%s_%d", fData.name, math.floor(now)),
			category = "POLITICS",
			headline = string.format("CAREER REVERSAL: %s BREAKS %s PLEDGE IN %s", string.upper(leaderName), string.upper(issueAxis), string.upper(fData.name)),
			system = fData.name,
			timestamp = now,
			bureau = "InterCast Political Desk",
			summary = string.format("%s reversed course on %s despite explicit campaign commitments.", leaderName, issueAxis),
			body = string.format("Voters and coalition partners in %s reacted sharply after %s abandoned their earlier %s pledge.", fData.name, leaderName, issueAxis),
			urgent = false,
		})
		return true
	else
		local gInfo = PoliticsModel.GOV_MODEL_INFO[fData.govModel] or PoliticsModel.GOV_MODEL_INFO.PARLIAMENTARY
		local traitInfo = PoliticalNames.GetTraitInfo(fData.leader)
		local expMult = (traitInfo.flaw and traitInfo.flaw.mods and traitInfo.flaw.mods.exposureMult) or 1.0
		local riskGain = (18 + 22 * (gInfo.freePressWeight or 0.5)) * expMult
		fData.exposureRisk = (fData.exposureRisk or 0) + riskGain
		if fData.exposureRisk >= 55 then
			breached.breached = true
			PoliticsEngine.TriggerScandalExpose(factionName, breached, now)
			return true
		end
	end
	return false
end

-- Succession & Turnover Handlers
local function tryAutoPromoteLocal(fData, now)
	if not fData or not fData.homeworldKey then return end
	if #(fData.candidatePool or {}) >= 2 then return end
	local slots = {
		{ b = 1, s = "PORT_DIRECTOR" },
		{ b = 1, s = "PLANET_COUNCIL" },
		{ b = 0, s = "SYSTEM_REP" },
	}
	local pick = slots[((fData.electionCount or 0) % #slots) + 1]
	local loc = PoliticsEngine.GetLocalOfficial(fData.homeworldKey, pick.b, pick.s, now)
	if loc and loc.popularity >= 55 then
		PoliticsEngine.PromoteLocalOfficial(fData.name, fData.homeworldKey, pick.b, pick.s, now)
	end
end

local function pickSuccessionCandidate(fData, partyId, curYear, dynastySurnameIdx, slotSalt)
	if fData.candidatePool and #fData.candidatePool > 0 then
		local idx = 1
		local cand = table.remove(fData.candidatePool, idx)
		cand.affil = partyId or cand.affil
		return cand
	end
	local parties = PoliticsModel.PARTIES_BY_MODEL[fData.govModel] or PoliticsModel.PARTIES_BY_MODEL.PARLIAMENTARY
	local pId = partyId or 1
	local gen = ((fData.electionCount or 0) * 16) + pId
	local rec = PoliticalNames.ResolveOfficial({
		seedKey = string.format("SUCC:%s:P%d:%s", fData.name, pId, tostring(slotSalt or curYear)),
		bodyIndex = 0,
		officeSlot = "MAJOR_EXEC",
		successionGen = gen,
		termStartYear = curYear,
		govModel = fData.govModel,
		dynastySurnameIdx = dynastySurnameIdx,
		maxPartyId = #parties,
		forcedAffil = pId,
	})
	assignNewOfficialId(rec)
	return rec
end

local function installNewLeader(fData, newLeader, newPartyId, platform, now, isReElection)
	local curYear = getYearForTime(now)
	fData.electionCount = (fData.electionCount or 0) + 1
	if isReElection then
		fData.termCount = (fData.termCount or 1) + 1
	else
		fData.leader = newLeader
		fData.rulingPartyId = newPartyId
		fData.termStartYear = curYear
		fData.termCount = 1
		fData.scandalPenalty = math.max(0, (fData.scandalPenalty or 0) * 0.25)
		fData.exposureRisk = 0
		scheduleLeaderMortality(fData.name, newLeader, now)
	end
	fData.platformId = platform.id
	recordLeaderPledge(fData, platform.triggerAxis, 1, curYear)
	if not isReElection and newLeader and newLeader.hiddenMotive and newLeader.hiddenMotive > 0 then
		local mDef = PoliticalNames.GetHiddenMotiveDef(newLeader.hiddenMotive)
		if mDef and mDef.axis and mDef.axis ~= platform.triggerAxis then
			recordLeaderPledge(fData, mDef.axis, 1, curYear)
		end
	end
end

local function handleElection(fData, now, isSnap)
	local curYear = getYearForTime(now)
	local parties = PoliticsModel.PARTIES_BY_MODEL[fData.govModel] or PoliticsModel.PARTIES_BY_MODEL.PARLIAMENTARY
	local rand = PoliticalNames.NewRand("ELEC:" .. fData.name .. ":" .. tostring(math.floor(now)))
	local gInfo = PoliticsModel.GOV_MODEL_INFO[fData.govModel]

	tryAutoPromoteLocal(fData, now)

	local strain = fData.homeworldKey and PoliticsEngine.GetSystemStrain(fData.homeworldKey, now, fData.homeworldMeta) or PoliticsModel.GetBaselineStrain(1, fData.govModel, 0.2)
	local hwMeta = fData.homeworldMeta or {}
	local hwSeed = hwMeta.seed or PoliticalNames.HashSeed(fData.name)
	local blocs = PoliticsModel.DeriveSystemBlocs({
		population = hwMeta.population or (fData.isMajor and 2.4 or 0.35),
		govModel = fData.govModel,
		hasEarthLike = (hwMeta.population or 0.5) > 0.5,
		hasRings = (hwSeed % 2 == 0),
		hasGasGiant = (hwSeed % 3 == 0),
		stationCount = fData.isMajor and 3 or 1,
		isBorder = (fData.recentHistory.borderLosses or 0) > 0,
	})

	local candidates = {}
	local canRunIncumbent = (gInfo.maxTerms == 0) or ((fData.termCount or 1) < gInfo.maxTerms)
	for pid, pDef in ipairs(parties) do
		local candRec
		if pid == fData.rulingPartyId and canRunIncumbent and not isSnap then
			candRec = fData.leader
		else
			candRec = pickSuccessionCandidate(fData, pid, curYear, nil, curYear .. ":" .. pid)
		end
		local plat = PoliticsModel.GenerateDynamicPlatform(strain, fData.recentHistory, pDef, rand)
		table.insert(candidates, {
			partyId = pid,
			partyName = pDef.name,
			rec = candRec,
			platform = plat,
		})
	end

	local referendums = PoliticsModel.BuildBundledReferendums(strain, fData.recentHistory, rand)
	local result = PoliticsModel.SimulateConstituencyElection({
		blocs = blocs,
		strain = strain,
		candidates = candidates,
		referendums = referendums,
		incumbentPartyId = fData.rulingPartyId,
		scandalPenalty = fData.scandalPenalty or 0,
	})

	local winner = result.winner
	local isReElec = (winner.partyId == fData.rulingPartyId) and (winner.rec.id == fData.leader.id)
	installNewLeader(fData, winner.rec, winner.partyId, winner.platform, now, isReElec)

	if fData.govModel == "PARLIAMENTARY" then
		fData.inst = PoliticsModel.InitialInstitutionalState("PARLIAMENTARY", winner.partyId, rand)
	elseif fData.govModel == "FEDERAL_REPUBLIC" then
		fData.inst = PoliticsModel.InitialInstitutionalState("FEDERAL_REPUBLIC", winner.partyId, rand)
	end

	local nextDays = (gInfo.termYears or 4) * DAYS_PER_YEAR
	fData.nextCycleAt = now + nextDays * SECONDS_PER_DAY
	cancelFactionEvents(fData.name, "ELECTION")
	scheduleEvent(fData.nextCycleAt, "ELECTION", fData.name)

	local leaderName = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC")
	local flipNote = ""
	for _, ref in ipairs(result.referendums or {}) do
		if ref.flippedByTurnout then
			flipNote = string.format(" Turnout surged from %.0f%% to %.0f%%, flipping %s against baseline polls.",
				result.baselineTurnout * 100, result.actualTurnout * 100, ref.name)
			break
		end
	end

	emitPoliticalArticle({
		id = string.format("pol_elec_%s_%d", fData.name, math.floor(now)),
		category = "POLITICS",
		headline = string.format("%s: %s WINS %s ON %s MANDATE",
			isSnap and "SNAP ELECTION" or "ELECTION RESULT",
			string.upper(leaderName), string.upper(fData.name), string.upper(winner.platform.name)),
		system = fData.name,
		timestamp = now,
		bureau = "InterCast Electoral Desk",
		summary = string.format("%s (%s) secured office in %s with %.0f%% voter turnout.%s",
			leaderName, winner.partyName, fData.name, result.actualTurnout * 100, flipNote),
		body = string.format("%s will govern %s under the %s mandate (%s).%s",
			leaderName, fData.name, winner.platform.name, winner.platform.summary, flipNote),
		urgent = isSnap == true,
	})
end

function PoliticsEngine.TriggerParliamentaryWalkoutCheck(factionName, now, forceReason)
	now = now or (Game and Game.time) or 0
	local fData = state.factions[factionName]
	if not fData or fData.govModel ~= "PARLIAMENTARY" or not fData.inst then return false end

	local coal = fData.inst.coalition or {}
	if #coal < 2 then return false end

	local strain = fData.homeworldKey and PoliticsEngine.GetSystemStrain(fData.homeworldKey, now, fData.homeworldMeta) or { fuel = 20, food = 20, ind = 20, civil = 20 }
	local avgStrain = (strain.fuel + strain.food + strain.ind + strain.civil) * 0.25
	local tInfo = fData.leader and PoliticalNames.GetTraitInfo(fData.leader)
	local walkRisk = (tInfo and tInfo.flaw and tInfo.flaw.mods and tInfo.flaw.mods.walkoutRisk) or 0

	local shouldWalk = (forceReason ~= nil)
		or ((fData.scandalPenalty or 0) >= 18)
		or ((fData.recentHistory.borderLosses or 0) >= 2)
		or ((fData.recentHistory.famineCount or 0) >= 2 and avgStrain >= 45)
		or (avgStrain >= 58 and walkRisk >= 0)
	if not shouldWalk then return false end

	-- Junior coalition partner walks out
	local juniorId = table.remove(coal, #coal)
	local seats = fData.inst.seats or {}
	local remainingSeats = 0
	for _, pid in ipairs(coal) do
		remainingSeats = remainingSeats + (seats[pid] or 0)
	end

	if remainingSeats <= 50 then
		local juniorDef = PoliticsModel.GetPartyDef("PARLIAMENTARY", juniorId)
		emitPoliticalArticle({
			id = string.format("pol_noconf_%s_%d", fData.name, math.floor(now)),
			category = "POLITICS",
			headline = string.format("GOVERNMENT FALLS: %s NO-CONFIDENCE VOTE IN %s", string.upper(juniorDef.name), string.upper(fData.name)),
			system = fData.name,
			timestamp = now,
			bureau = "InterCast Parliamentary Desk",
			summary = string.format("%s bolted the ruling coalition, dropping government support to %d/100 seats and forcing a Snap Election.",
				juniorDef.name, remainingSeats),
			body = string.format("Following a walkout by %s, Parliament in %s passed a Vote of No Confidence. Emergency Snap Elections are underway.",
				juniorDef.name, fData.name),
			urgent = true,
		})
		handleElection(fData, now, true)
		return true
	end
	return false
end

local function handleMidterm(fData, now)
	if fData.govModel ~= "FEDERAL_REPUBLIC" or not fData.inst then return end
	local rand = PoliticalNames.NewRand("MID:" .. fData.name .. ":" .. tostring(math.floor(now)))
	local shift = rand:Integer(-9, 9) - math.floor((fData.scandalPenalty or 0) * 0.25)
	local seats = fData.inst.seats or { 50, 44, 6 }
	local rId = fData.rulingPartyId or 1
	local oppId = (rId == 1) and 2 or 1
	local newR = math.max(28, math.min(68, (seats[rId] or 50) + shift))
	local diff = newR - (seats[rId] or 50)
	seats[rId] = newR
	seats[oppId] = math.max(24, (seats[oppId] or 44) - diff)
	fData.inst.gridlock = (newR <= 50)

	fData.nextMidtermAt = now + 4 * DAYS_PER_YEAR * SECONDS_PER_DAY
	scheduleEvent(fData.nextMidtermAt, "MIDTERM", fData.name)

	local partyDef = PoliticsModel.GetPartyDef("FEDERAL_REPUBLIC", rId)
	emitPoliticalArticle({
		id = string.format("pol_mid_%s_%d", fData.name, math.floor(now)),
		category = "POLITICS",
		headline = string.format("MIDTERM RESULTS IN %s: %s",
			string.upper(fData.name), fData.inst.gridlock and "DIVIDED SENATE GRIDLOCK" or "RULING PARTY HOLDS SENATE"),
		system = fData.name,
		timestamp = now,
		bureau = "InterCast Capitol Bureau",
		summary = string.format("%s now holds %d/100 Senate seats.", partyDef.name, newR),
		body = string.format("Midterm legislative ballots in %s left the %s with %d seats.%s",
			fData.name, partyDef.name, newR, fData.inst.gridlock and " Executive directives now face divided-Senate gridlock." or ""),
		urgent = false,
	})
end

local function handleCorporateAGM(fData, now)
	local curYear = getYearForTime(now)
	local rand = PoliticalNames.NewRand("AGM:" .. fData.name .. ":" .. tostring(math.floor(now)))
	local badQ = (fData.inst and fData.inst.badQuarters) or 0
	if badQ >= 2 or (fData.scandalPenalty or 0) >= 20 then
		local newParty = (fData.rulingPartyId % 3) + 1
		local newCeo = pickSuccessionCandidate(fData, newParty, curYear)
		local plat = PoliticsModel.GenerateDynamicPlatform(nil, fData.recentHistory, PoliticsModel.GetPartyDef("CORPORATE", newParty), rand)
		installNewLeader(fData, newCeo, newParty, plat, now, false)
		if fData.inst then fData.inst.badQuarters = 0 end
		emitPoliticalArticle({
			id = string.format("pol_coup_corp_%s_%d", fData.name, math.floor(now)),
			category = "POLITICS",
			headline = string.format("BOARDROOM COUP AT %s: NEW CEO %s APPOINTED",
				string.upper(fData.name), string.upper(PoliticalNames.FormatName(newCeo))),
			system = fData.name,
			timestamp = now,
			bureau = "InterCast Corporate Wire",
			summary = string.format("Shareholder blocs ousted the incumbent executive after consecutive weak quarters."),
			body = string.format("Directors of %s voted to install %s on a %s mandate.",
				fData.name, PoliticalNames.GetFullTitleName(newCeo, "CORPORATE", "MAJOR_EXEC"), plat.name),
			urgent = true,
		})
	end
	fData.nextCycleAt = now + DAYS_PER_YEAR * SECONDS_PER_DAY
	scheduleEvent(fData.nextCycleAt, "AGM", fData.name)
end

local function handlePartyCongress(fData, now)
	local curYear = getYearForTime(now)
	local rand = PoliticalNames.NewRand("CONG:" .. fData.name .. ":" .. tostring(math.floor(now)))
	local wingId = rand:Integer(1, 3)
	local pDef = PoliticsModel.GetPartyDef("TECHNOCRACY", wingId)
	local plat = PoliticsModel.GenerateDynamicPlatform(nil, fData.recentHistory, pDef, rand)
	if wingId ~= fData.rulingPartyId then
		local newDir = pickSuccessionCandidate(fData, wingId, curYear)
		installNewLeader(fData, newDir, wingId, plat, now, false)
	else
		installNewLeader(fData, fData.leader, wingId, plat, now, true)
	end
	fData.nextCycleAt = now + 5 * DAYS_PER_YEAR * SECONDS_PER_DAY
	scheduleEvent(fData.nextCycleAt, "PARTY_CONGRESS", fData.name)
end

local function handleNaturalDeath(fData, now, payload)
	if not fData or not fData.leader then return end
	if payload and payload.officialId and fData.leader.id ~= payload.officialId then
		return
	end
	local curYear = getYearForTime(now)
	local oldName = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC")
	local rand = PoliticalNames.NewRand("DEATH:" .. fData.name .. ":" .. tostring(math.floor(now)))
	local newLeader
	local newParty = fData.rulingPartyId

	if fData.govModel == "MONARCHY" and fData.heir then
		newLeader = fData.heir
		local heirAge = curYear - (newLeader.birthYear or (curYear - 30))
		if heirAge < 26 and fData.inst then
			fData.inst.nobleLoyalty = math.max(15, (fData.inst.nobleLoyalty or 70) - 14)
		end
		fData.heir = PoliticalNames.ResolveOfficial({
			seedKey = "HEIR:" .. fData.name,
			bodyIndex = 0,
			officeSlot = "HEIR",
			successionGen = (newLeader.id or 1),
			termStartYear = curYear,
			govModel = "MONARCHY",
			dynastySurnameIdx = newLeader.l,
			maxPartyId = 3,
			forcedAffil = newParty,
		})
		assignNewOfficialId(fData.heir)
	else
		newLeader = pickSuccessionCandidate(fData, newParty, curYear)
	end

	local plat = PoliticsModel.GenerateDynamicPlatform(nil, fData.recentHistory, PoliticsModel.GetPartyDef(fData.govModel, newParty), rand)
	installNewLeader(fData, newLeader, newParty, plat, now, false)

	local newName = PoliticalNames.GetFullTitleName(newLeader, fData.govModel, "MAJOR_EXEC")
	emitPoliticalArticle({
		id = string.format("pol_succ_%s_%d", fData.name, math.floor(now)),
		category = "POLITICS",
		headline = string.format("STATE SUCCESSION IN %s: %s PASSES; %s ASSUMES OFFICE",
			string.upper(fData.name), string.upper(oldName), string.upper(newName)),
		system = fData.name,
		timestamp = now,
		bureau = "InterCast Capital Desk",
		summary = string.format("%s passed away; %s has assumed leadership of %s.", oldName, newName, fData.name),
		body = string.format("Following the passing of %s, constitutional succession in %s has elevated %s under the %s mandate.",
			oldName, fData.name, newName, plat.name),
		urgent = true,
	})
end

local function handleCoup(fData, now, reason)
	local curYear = getYearForTime(now)
	local rand = PoliticalNames.NewRand("COUP:" .. fData.name .. ":" .. tostring(math.floor(now)))
	local newParty = ((fData.rulingPartyId or 1) % 3) + 1
	local newLeader = pickSuccessionCandidate(fData, newParty, curYear)
	local plat = PoliticsModel.GenerateDynamicPlatform(nil, fData.recentHistory, PoliticsModel.GetPartyDef(fData.govModel, newParty), rand)
	fData.fearMaskBrokenUntil = now + 90 * SECONDS_PER_DAY
	installNewLeader(fData, newLeader, newParty, plat, now, false)
	if fData.govModel == "MILITARY_JUNTA" and fData.inst and fData.inst.keys then
		fData.inst.keys = { military = 68, security = 64, economic = 60 }
	elseif fData.govModel == "MONARCHY" and fData.inst then
		-- Dynasty overthrown: new surname already rolled by pickSuccessionCandidate
		fData.inst.nobleLoyalty = 65
	elseif fData.govModel == "CORPORATE" and fData.inst then
		fData.inst.badQuarters = 0
	end
	local newName = PoliticalNames.GetFullTitleName(newLeader, fData.govModel, "MAJOR_EXEC")
	if fData.govModel ~= "WARLORD" or now >= nextWarlordWireAt then
		if fData.govModel == "WARLORD" then
			nextWarlordWireAt = now + 120 * SECONDS_PER_DAY
		end
		emitPoliticalArticle({
			id = string.format("pol_coup_%s_%d", fData.name, math.floor(now)),
			category = "POLITICS",
			headline = string.format("REGIME CHANGE IN %s: %s SEIZES POWER", string.upper(fData.name), string.upper(newName)),
			system = fData.name,
			timestamp = now,
			bureau = "InterCast Security Desk",
			summary = string.format("Collapse of regime support (%s) triggered an abrupt coup in %s.", tostring(reason or "unrest"), fData.name),
			body = string.format("%s has assumed control of %s after the previous leadership lost the backing of state power centers.", newName, fData.name),
			urgent = true,
		})
	end
end

local function processDueEvent(ev)
	local fData = ev.factionName and state.factions[ev.factionName]
	if not fData then return end

	if ev.kind == "ELECTION" then
		handleElection(fData, ev.dueTime, false)
	elseif ev.kind == "MIDTERM" then
		handleMidterm(fData, ev.dueTime)
	elseif ev.kind == "AGM" then
		handleCorporateAGM(fData, ev.dueTime)
	elseif ev.kind == "PARTY_CONGRESS" then
		handlePartyCongress(fData, ev.dueTime)
	elseif ev.kind == "WARLORD_CHALLENGE" then
		local randW = PoliticalNames.NewRand("WCH:" .. fData.name .. ":" .. tostring(math.floor(ev.dueTime)))
		if randW:Number(0, 1) < 0.45 then
			handleCoup(fData, ev.dueTime, "warlord challenge")
		end
		fData.nextCycleAt = ev.dueTime + randW:Integer(540, 880) * SECONDS_PER_DAY
		scheduleEvent(fData.nextCycleAt, "WARLORD_CHALLENGE", fData.name)
	elseif ev.kind == "HEALTH_FORESHADOW" then
		if fData.leader and (not ev.payload or ev.payload.officialId == fData.leader.id) then
			local lName = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC")
			local hName = PoliticalNames.GetHealthTraitName(fData.leader.health)
			emitPoliticalArticle({
				id = string.format("pol_health_%s_%d", fData.name, math.floor(ev.dueTime)),
				category = "POLITICS",
				headline = string.format("SUCCESSION SPECULATION: %s HEALTH CONCERNS IN %s", string.upper(lName), string.upper(fData.name)),
				system = fData.name,
				timestamp = ev.dueTime,
				bureau = "InterCast Capital Desk",
				summary = string.format("Observers note declining %s condition for %s as succession contingency talks begin.", string.lower(hName), lName),
				body = string.format("Senior aides in %s downplayed rumors regarding %s's %s health profile, though faction whips have quietly begun succession preparations.", fData.name, lName, string.lower(hName)),
				urgent = false,
			})
		end
	elseif ev.kind == "NATURAL_DEATH" then
		handleNaturalDeath(fData, ev.dueTime, ev.payload)
	end
end

-- 30-day Institutional & Hidden-Motive Pulse (pure Lua math, zero GetStarSystem calls)
local function runInstitutionalAndMotivePulse(now)
	local curYear = getYearForTime(now)
	local ta = getTaxAuthority()
	local rand = PoliticalNames.NewRand("PULSE:" .. tostring(math.floor(now / (30 * SECONDS_PER_DAY))))

	for fName, fData in pairs(state.factions) do
		if fData and fData.leader then
			local strain = fData.homeworldKey and PoliticsEngine.GetSystemStrain(fData.homeworldKey, now, fData.homeworldMeta) or { fuel = 20, food = 20, ind = 20, civil = 20 }
			local avgStrain = (strain.fuel + strain.food + strain.ind + strain.civil) * 0.25
			local tInfo = PoliticalNames.GetTraitInfo(fData.leader)

			-- Tax pressure + Populist Spender flaw -> mild civil strain
			local taxRate = 0.08
			if ta and ta.GetFactionTaxRate then
				local okT, tr = pcall(ta.GetFactionTaxRate, fName, fName)
				if okT and type(tr) == "number" then taxRate = tr end
			end
			local taxPress = (tInfo.flaw and tInfo.flaw.mods and tInfo.flaw.mods.taxPressure) or 0
			if (taxRate + taxPress) > 0.13 and fData.homeworldKey then
				PoliticsEngine.ApplyStrainDelta(fData.homeworldKey, { civil = (taxRate + taxPress - 0.12) * 28 }, now, fData.homeworldMeta)
			end

			-- Governance-specific institutional drift (M3b)
			if fData.govModel == "CORPORATE" and fData.inst then
				local qCounter = (fData.inst.pulseCount or 0) + 1
				fData.inst.pulseCount = qCounter
				if qCounter % 3 == 0 then
					if avgStrain > 42 or (fData.scandalPenalty or 0) >= 15 then
						fData.inst.badQuarters = (fData.inst.badQuarters or 0) + 1
					elseif (fData.inst.badQuarters or 0) > 0 and avgStrain < 30 then
						fData.inst.badQuarters = fData.inst.badQuarters - 1
					end
					if (fData.inst.badQuarters or 0) >= 3 then
						handleCoup(fData, now, "Boardroom Coup (3 negative quarters)")
					end
				end
			elseif fData.govModel == "MONARCHY" and fData.inst then
				local loyDrain = (tInfo.flaw and tInfo.flaw.mods and tInfo.flaw.mods.loyaltyDrain) or 0
				local deltaLoy = (avgStrain > 45 and -3 or 1) - (fData.recentHistory.borderLosses or 0) * 2 - loyDrain * 0.5
				fData.inst.nobleLoyalty = math.max(5, math.min(98, (fData.inst.nobleLoyalty or 70) + deltaLoy))
				if fData.inst.nobleLoyalty < 18 then
					handleCoup(fData, now, "Noble House rebellion")
				elseif fData.inst.nobleLoyalty < 35 and not fData.inst.ultimatumSent then
					fData.inst.ultimatumSent = true
					emitPoliticalArticle({
						id = string.format("pol_ult_%s_%d", fName, math.floor(now)),
						category = "POLITICS",
						headline = string.format("NOBLE HOUSE ULTIMATUM IN %s", string.upper(fName)),
						system = fName,
						timestamp = now,
						bureau = "InterCast Royal Desk",
						summary = string.format("Great Houses warn %s as court loyalty falls to %d%%.", PoliticalNames.GetFullTitleName(fData.leader, "MONARCHY", "MAJOR_EXEC"), math.floor(fData.inst.nobleLoyalty)),
						body = string.format("Regional dukes in %s have issued a formal ultimatum over rising strain and royal policy.", fName),
						urgent = true,
					})
				elseif fData.inst.nobleLoyalty >= 45 then
					fData.inst.ultimatumSent = false
				end
			elseif fData.govModel == "MILITARY_JUNTA" and fData.inst and fData.inst.keys then
				local keys = fData.inst.keys
				local milBonus = 0
				for _, s in ipairs(tInfo.strengths or {}) do
					if s.mods and s.mods.militaryKey then milBonus = milBonus + 1.5 end
				end
				keys.military = math.max(5, math.min(98, keys.military + (avgStrain > 48 and -4 or 1) - (fData.recentHistory.borderLosses or 0) * 3 + milBonus))
				keys.security = math.max(5, math.min(98, keys.security + (strain.civil > 50 and -4 or 1) - (fData.scandalPenalty or 0) * 0.25))
				keys.economic = math.max(5, math.min(98, keys.economic + ((strain.fuel + strain.ind) * 0.5 > 48 and -4 or 1)))
				local vote = PoliticsModel.EvaluateInstitutionalVote("MILITARY_JUNTA", fData.inst, fData.rulingPartyId, {})
				if vote.coupRisk then
					handleCoup(fData, now, "Junta Keys to Power collapsed")
				end
			elseif fData.govModel == "PARLIAMENTARY" then
				PoliticsEngine.TriggerParliamentaryWalkoutCheck(fName, now)
			end

			-- Duplicitous / Pragmatist hidden motive actions -> Career Reversals & Exposés (M3d)
			local sinc = PoliticalNames.GetSincerityTier(fData.leader)
			local actChance = (sinc == "DUPLICITOUS" and 0.32) or (sinc == "PRAGMATIST" and avgStrain > 42 and 0.14) or 0
			if actChance > 0 and rand:Number(0, 1) < actChance then
				local mDef = PoliticalNames.GetHiddenMotiveDef(fData.leader.hiddenMotive)
				local plat = PoliticsModel.PLATFORMS[fData.platformId or "ENERGY_SOVEREIGNTY"]
				local axis = (mDef and mDef.axis) or (plat and plat.triggerAxis) or "fuel"
				local isCovert = (sinc == "DUPLICITOUS") and (rand:Number(0, 1) < 0.72)
				PoliticsEngine.RecordOfficialAction(fName, axis, -1, isCovert, now)
			end
		end
	end
end

-- Core simulation step (strict chronological order)
function PoliticsEngine.AdvancePoliticsTick(deltaDays, simTimeOverride)
	if not deltaDays or deltaDays <= 0 then return end
	local targetTime = simTimeOverride or (Game and Game.time) or 0
	ensureInitialized(targetTime)

	if state.lastSimulationTime <= 0 or targetTime < state.lastSimulationTime then
		state.lastSimulationTime = targetTime
	end

	-- Pop and execute every due event in strict ascending dueTime order
	ensureQueueSorted()
	while #state.eventQueue > 0 and state.eventQueue[1].dueTime <= targetTime do
		local ev = table.remove(state.eventQueue, 1)
		processDueEvent(ev)
		ensureQueueSorted()
	end

	-- Periodic 30-day Institutional & Motive Pulse
	if nextInstPulseAt == 0 then
		nextInstPulseAt = targetTime + 30 * SECONDS_PER_DAY
	end
	if targetTime >= nextInstPulseAt then
		nextInstPulseAt = targetTime + 30 * SECONDS_PER_DAY
		runInstitutionalAndMotivePulse(targetTime)
	end

	-- Periodic sparse sweep pruning (every 14 game days)
	if targetTime >= nextSweepAt then
		nextSweepAt = targetTime + 14 * SECONDS_PER_DAY
		for sysKey, _ in pairs(state.systemStrain) do
			PoliticsEngine.GetSystemStrain(sysKey, targetTime)
		end
		for sysKey, _ in pairs(state.systemOpinion) do
			PoliticsEngine.GetSystemOpinion(sysKey, targetTime)
		end
	end

	state.lastSimulationTime = targetTime
end

-- Called by MacroGalaxyEngine.AdvanceMacroTick (zero GetStarSystem calls)
function PoliticsEngine.OnMacroTick(deltaDays, activeCrises, now, activeCampaigns)
	now = now or (Game and Game.time) or 0
	ensureInitialized(now)

	-- Apply crisis strain pressure
	if type(activeCrises) == "table" then
		for _, crisis in ipairs(activeCrises) do
			local fx = PoliticsModel.CRISIS_STRAIN_EFFECTS[crisis.type]
			if fx and crisis.systemPath and crisis.systemPath.x ~= nil then
				local sysKey = string.format("%d,%d,%d,%d",
					crisis.systemPath.sectorX or crisis.systemPath.x,
					crisis.systemPath.sectorY or crisis.systemPath.y,
					crisis.systemPath.sectorZ or crisis.systemPath.z,
					crisis.systemPath.systemIndex or crisis.systemPath.i or 0)
				local fData = crisis.factionName and state.factions[crisis.factionName]
				local hint = {
					sysName = crisis.system,
					factionName = crisis.factionName or "Independent",
					govModel = fData and fData.govModel or nil,
				}
				local sev = math.max(1, tonumber(crisis.severity) or 1) * 0.45
				PoliticsEngine.ApplyStrainDelta(sysKey, {
					fuel  = (fx.fuel or 0) * deltaDays * sev,
					food  = (fx.food or 0) * deltaDays * sev,
					ind   = (fx.ind or 0) * deltaDays * sev,
					civil = (fx.civil or 0) * deltaDays * sev,
				}, now, hint)

				if fData and fData.recentHistory then
					if crisis.type == "FAMINE" then
						fData.recentHistory.famineCount = math.min(5, (fData.recentHistory.famineCount or 0) + 0.05 * deltaDays)
					elseif crisis.type == "BLOCKADE" then
						fData.recentHistory.fuelCrises = math.min(5, (fData.recentHistory.fuelCrises or 0) + 0.05 * deltaDays)
					end
				end

				-- Check Fear Mask collapse in autocracies
				local op = PoliticsEngine.GetSystemOpinion(sysKey, now, nil, hint)
				if op.fearMasked and op.trueSentiment <= 22 and sev >= 0.9 then
					PoliticsEngine.ApplyOpinionShock(sysKey, -10, 45, now, hint)
					if fData and fData.govModel == "MILITARY_JUNTA" and fData.inst and fData.inst.keys then
						fData.inst.keys.military = math.max(5, fData.inst.keys.military - 12 * deltaDays)
						fData.inst.keys.security = math.max(5, fData.inst.keys.security - 15 * deltaDays)
						local vote = PoliticsModel.EvaluateInstitutionalVote("MILITARY_JUNTA", fData.inst, fData.rulingPartyId, {})
						if vote.coupRisk then
							handleCoup(fData, now, "Fear Mask collapse")
						end
					else
						local mg = getMacroEngine()
						if mg and mg.ForceSpawnCrisis then
							pcall(mg.ForceSpawnCrisis, "INSURGENCY", crisis.system)
						end
					end
				end
			end
		end
	end

	-- War exhaustion -> civil strain on belligerent factions
	if type(activeCampaigns) == "table" then
		for _, camp in ipairs(activeCampaigns) do
			local defF = camp.factionName and state.factions[camp.factionName]
			if defF and defF.homeworldKey and (camp.defenderExhaustion or 0) > 35 then
				PoliticsEngine.ApplyStrainDelta(defF.homeworldKey, { civil = deltaDays * 0.45 }, now, defF.homeworldMeta)
			end
			local attF = camp.opponentFaction and state.factions[camp.opponentFaction]
			if attF and attF.homeworldKey and (camp.attackerExhaustion or 0) > 35 then
				PoliticsEngine.ApplyStrainDelta(attF.homeworldKey, { civil = deltaDays * 0.45 }, now, attF.homeworldMeta)
			end
		end
	end

	-- Rate-limited polling summary bulletin (rotates across Major Powers)
	if now >= nextPollWireAt then
		nextPollWireAt = now + 21 * SECONDS_PER_DAY
		local majors = {}
		for fName, fData in pairs(state.factions) do
			if fData.isMajor and fData.homeworldKey then
				table.insert(majors, fName)
			end
		end
		table.sort(majors)
		if #majors > 0 then
			local idx = ((state.pollCursor or 1) - 1) % #majors + 1
			state.pollCursor = (idx % #majors) + 1
			local fName = majors[idx]
			local fData = state.factions[fName]
			local op = PoliticsEngine.GetSystemOpinion(fData.homeworldKey, now, nil, fData.homeworldMeta)
			emitPoliticalArticle({
				id = string.format("pol_poll_%s_%d", fName, math.floor(now)),
				category = "POLITICS",
				headline = string.format("PUBLIC CONFIDENCE POLL: %s AT %d%% IN %s",
					string.upper(PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC")),
					op.reportedApproval, string.upper(fName)),
				system = fName,
				timestamp = now,
				bureau = "InterCast Polling Desk",
				summary = string.format("Reported approval stands at %d%%; top civic concern: %s.", op.reportedApproval, op.topIssue),
				body = string.format("Latest sector polling for %s shows %d%% confidence in current leadership, with %s strain dominating public debate.",
					fName, op.reportedApproval, op.topIssue),
				urgent = false,
			})
		end
	end

	PoliticsEngine.AdvancePoliticsTick(deltaDays, now)
end

-- Plan K completion hook: relieve regional strain on homeworld & target system
function PoliticsEngine.OnExpansionCompleted(proj, now)
	if not proj then return end
	now = now or (Game and Game.time) or 0
	local cat = string.upper(tostring(proj.category or ""))
	local relief = { fuel = -6, food = -6, ind = -6, civil = -8 }
	if string.find(cat, "FUEL") or string.find(cat, "REFIN") then
		relief.fuel = -22
	elseif string.find(cat, "AGRI") or string.find(cat, "HABIT") or string.find(cat, "COLON") then
		relief.food = -22
	elseif string.find(cat, "MIN") or string.find(cat, "IND") then
		relief.ind = -22
	elseif string.find(cat, "SCI") then
		relief.civil = -14
	end

	local fData = proj.factionName and state.factions[proj.factionName]
	if fData then
		if string.find(cat, "SCI") then
			fData.recentHistory.surplus = (fData.recentHistory.surplus or 0) + 1
		end
		if fData.homeworldKey then
			PoliticsEngine.ApplyStrainDelta(fData.homeworldKey, relief, now, fData.homeworldMeta)
			PoliticsEngine.ApplyOpinionShock(fData.homeworldKey, 8, 0, now, fData.homeworldMeta)
		end
	end
	if proj.targetPath and proj.targetPath.x ~= nil then
		local sysKey = string.format("%d,%d,%d,%d", proj.targetPath.x, proj.targetPath.y, proj.targetPath.z, proj.targetPath.i or 0)
		PoliticsEngine.ApplyStrainDelta(sysKey, relief, now, { sysName = proj.targetName, factionName = proj.factionName })
	end
end

function PoliticsEngine.OnCrisisResolved(crisis, now)
	if not crisis or not crisis.systemPath then return end
	now = now or (Game and Game.time) or 0
	local sysKey = string.format("%d,%d,%d,%d",
		crisis.systemPath.sectorX or crisis.systemPath.x or 0,
		crisis.systemPath.sectorY or crisis.systemPath.y or 0,
		crisis.systemPath.sectorZ or crisis.systemPath.z or 0,
		crisis.systemPath.systemIndex or crisis.systemPath.i or 0)
	PoliticsEngine.ApplyStrainDelta(sysKey, { fuel = -12, food = -12, ind = -12, civil = -15 }, now)
	PoliticsEngine.ApplyOpinionShock(sysKey, 10, 0, now)
end

-- M3a: Read-only dossier summary for map-sector-view.lua (strictly hides hiddenMotive/integrity)
function PoliticsEngine.GetFactionDossierSummary(factionName)
	if not factionName or factionName == "" or factionName == "Independent" or factionName == "No faction" then
		return nil
	end
	local now = (Game and Game.time) or state.lastSimulationTime or 0
	ensureInitialized(now)
	local fData = state.factions[factionName]
	if not fData then
		PoliticsEngine.EnsureFaction(factionName, now)
		fData = state.factions[factionName]
	end
	if not fData or not fData.leader then return nil end

	local curYear = getYearForTime(now)
	local gInfo = PoliticsModel.GOV_MODEL_INFO[fData.govModel] or PoliticsModel.GOV_MODEL_INFO.PARLIAMENTARY
	local partyDef = PoliticsModel.GetPartyDef(fData.govModel, fData.rulingPartyId)
	local plat = PoliticsModel.PLATFORMS[fData.platformId or "ENERGY_SOVEREIGNTY"] or PoliticsModel.PLATFORMS.ENERGY_SOVEREIGNTY

	local op = fData.homeworldKey and PoliticsEngine.GetSystemOpinion(fData.homeworldKey, now, nil, fData.homeworldMeta) or {
		reportedApproval = 65,
		unrestRisk = 15,
	}

	local nextLabel = "Succession / Tenure"
	local nextDays = nil
	if fData.nextCycleAt and fData.nextCycleAt > now then
		nextDays = math.max(1, math.floor((fData.nextCycleAt - now) / SECONDS_PER_DAY + 0.5))
		if fData.govModel == "CORPORATE" then
			nextLabel = "Next AGM"
		elseif fData.govModel == "TECHNOCRACY" then
			nextLabel = "Party Congress"
		elseif fData.govModel == "WARLORD" then
			nextLabel = "Stability Check"
		else
			nextLabel = "Next Election"
		end
	end

	local instSummary = partyDef.name
	if fData.inst and fData.inst.seats and (fData.govModel == "FEDERAL_REPUBLIC" or fData.govModel == "PARLIAMENTARY") then
		local rSeats = fData.inst.seats[fData.rulingPartyId] or 50
		instSummary = string.format("%s (%d/100 %s)", partyDef.name, rSeats, fData.inst.gridlock and "Gridlock" or "Seats")
	elseif fData.govModel == "MILITARY_JUNTA" and fData.inst and fData.inst.keys then
		local avgK = math.floor((fData.inst.keys.military + fData.inst.keys.security + fData.inst.keys.economic) / 3 + 0.5)
		instSummary = string.format("%s (Keys: %d%%)", partyDef.name, avgK)
	elseif fData.govModel == "MONARCHY" and fData.inst then
		instSummary = string.format("%s (Houses: %d%%)", partyDef.name, fData.inst.nobleLoyalty or 70)
	end

	local unrestLabel = "Calm"
	if (op.unrestRisk or 0) >= 65 then
		unrestLabel = "Critical"
	elseif (op.unrestRisk or 0) >= 40 then
		unrestLabel = "Elevated"
	elseif (op.unrestRisk or 0) >= 22 then
		unrestLabel = "Restless"
	end

	return {
		govModel = fData.govModel,
		govLabel = fData.isColonial and (gInfo.label .. " (Colonial)") or gInfo.label,
		leaderFullName = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC"),
		leaderAge = math.max(20, curYear - (fData.leader.birthYear or (curYear - 45))),
		termNumber = fData.termCount or 1,
		rulingPartyName = partyDef.name,
		institutionalSummary = instSummary,
		activeMandateName = plat.name,
		reportedApproval = op.reportedApproval,
		unrestLabel = unrestLabel,
		nextEventLabel = nextLabel,
		nextEventDays = nextDays,
		heirName = fData.heir and PoliticalNames.GetFullTitleName(fData.heir, fData.govModel, "HEIR") or nil,
	}
end

function PoliticsEngine.GetAllFactionSummaries()
	local now = (Game and Game.time) or state.lastSimulationTime or 0
	ensureInitialized(now)
	local curYear = getYearForTime(now)
	local out = {}
	for fName, fData in pairs(state.factions) do
		if fData and fData.leader then
			local gInfo = PoliticsModel.GOV_MODEL_INFO[fData.govModel] or PoliticsModel.GOV_MODEL_INFO.PARLIAMENTARY
			local partyDef = PoliticsModel.GetPartyDef(fData.govModel, fData.rulingPartyId)
			local plat = PoliticsModel.PLATFORMS[fData.platformId or "ENERGY_SOVEREIGNTY"] or PoliticsModel.PLATFORMS.ENERGY_SOVEREIGNTY
			local op = fData.homeworldKey and PoliticsEngine.GetSystemOpinion(fData.homeworldKey, now, nil, fData.homeworldMeta) or {
				reportedApproval = 65,
				trueSentiment = 65,
				fearMasked = false,
				unrestRisk = 15,
			}
			local nextLabel = "Tenure / Succession"
			local nextDays = nil
			if fData.nextCycleAt and fData.nextCycleAt > now then
				nextDays = math.max(1, math.floor((fData.nextCycleAt - now) / SECONDS_PER_DAY + 0.5))
				if fData.govModel == "CORPORATE" then
					nextLabel = "AGM"
				elseif fData.govModel == "TECHNOCRACY" then
					nextLabel = "Congress"
				elseif fData.govModel == "WARLORD" then
					nextLabel = "Challenge"
				else
					nextLabel = "Election"
				end
			end
			local nextMidDays = nil
			if fData.nextMidtermAt and fData.nextMidtermAt > now then
				nextMidDays = math.max(1, math.floor((fData.nextMidtermAt - now) / SECONDS_PER_DAY + 0.5))
			end

			local instSummary = partyDef.name
			if fData.inst and fData.inst.seats and (fData.govModel == "FEDERAL_REPUBLIC" or fData.govModel == "PARLIAMENTARY") then
				local rSeats = fData.inst.seats[fData.rulingPartyId] or 50
				instSummary = string.format("%s (%d/100%s)", partyDef.name, rSeats, fData.inst.gridlock and " Gridlock" or "")
			elseif fData.govModel == "MILITARY_JUNTA" and fData.inst and fData.inst.keys then
				local avgK = math.floor((fData.inst.keys.military + fData.inst.keys.security + fData.inst.keys.economic) / 3 + 0.5)
				instSummary = string.format("%s (Keys %d%%)", partyDef.name, avgK)
			elseif fData.govModel == "MONARCHY" and fData.inst then
				instSummary = string.format("%s (Houses %d%%)", partyDef.name, fData.inst.nobleLoyalty or 70)
			end

			local unrestLabel = "Calm"
			if (op.unrestRisk or 0) >= 65 then
				unrestLabel = "Critical"
			elseif (op.unrestRisk or 0) >= 40 then
				unrestLabel = "Elevated"
			elseif (op.unrestRisk or 0) >= 22 then
				unrestLabel = "Restless"
			end

			table.insert(out, {
				name = fName,
				isMajor = fData.isMajor == true,
				parentFaction = fData.parentFaction,
				govModel = fData.govModel,
				govLabel = fData.isColonial and (gInfo.label .. " (Colonial)") or gInfo.label,
				leaderFullName = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC"),
				leaderAge = math.max(20, curYear - (fData.leader.birthYear or (curYear - 45))),
				deathYear = fData.leader.deathYear,
				termNumber = fData.termCount or 1,
				rulingPartyName = partyDef.name,
				institutionalSummary = instSummary,
				activeMandateName = plat.name,
				reportedApproval = op.reportedApproval or 50,
				trueSentiment = op.trueSentiment or 50,
				fearMasked = op.fearMasked == true,
				unrestLabel = unrestLabel,
				nextEventLabel = nextLabel,
				nextEventDays = nextDays,
				nextMidtermDays = nextMidDays,
				heirName = fData.heir and PoliticalNames.GetFullTitleName(fData.heir, fData.govModel, "HEIR") or nil,
				scandalPenalty = fData.scandalPenalty or 0,
				exposureRisk = fData.exposureRisk or 0,
			})
		end
	end
	table.sort(out, function(a, b)
		if a.isMajor ~= b.isMajor then
			return a.isMajor
		end
		return a.name < b.name
	end)
	return out
end

function PoliticsEngine.GetUpcomingEvents(limit)
	local now = (Game and Game.time) or state.lastSimulationTime or 0
	ensureInitialized(now)
	ensureQueueSorted()
	local maxCount = limit or 25
	local out = {}
	for i = 1, math.min(maxCount, #state.eventQueue) do
		local ev = state.eventQueue[i]
		table.insert(out, {
			id = ev.id,
			dueTime = ev.dueTime,
			daysUntil = math.max(0, math.floor((ev.dueTime - now) / SECONDS_PER_DAY + 0.5)),
			kind = ev.kind,
			factionName = ev.factionName or "Galaxy",
		})
	end
	return out
end

-- Incremental Time-Slicing (mirrors MacroGalaxyEngine.lua)
local function stepPoliticsSlice(maxDays)
	local curTime = (Game and Game.time) or 0
	if state.lastSimulationTime <= 0 or curTime < state.lastSimulationTime then
		state.lastSimulationTime = curTime
		catchupPending = false
		return false
	end
	local elapsedSec = curTime - state.lastSimulationTime
	if elapsedSec <= 0 then
		catchupPending = false
		return false
	end
	local sliceDays = maxDays or MAX_DAYS_PER_SLICE
	local stepSec = math.min(elapsedSec, sliceDays * SECONDS_PER_DAY)
	local targetTime = state.lastSimulationTime + stepSec
	PoliticsEngine.AdvancePoliticsTick(stepSec / SECONDS_PER_DAY, targetTime)
	if (curTime - state.lastSimulationTime) < 1.0 then
		state.lastSimulationTime = curTime
		catchupPending = false
	end
	return true
end

function PoliticsEngine.FlushPendingSimulation()
	local curTime = (Game and Game.time) or 0
	if state.lastSimulationTime <= 0 or curTime < state.lastSimulationTime then
		state.lastSimulationTime = curTime
		catchupPending = false
		return false
	end
	local guard = 0
	local stepped = false
	while (curTime - state.lastSimulationTime) >= 1.0 and guard < 200 do
		guard = guard + 1
		if not stepPoliticsSlice(MAX_DAYS_PER_SLICE) then break end
		stepped = true
	end
	if (curTime - state.lastSimulationTime) >= 1.0 and guard >= 200 then
		local remSec = curTime - state.lastSimulationTime
		PoliticsEngine.AdvancePoliticsTick(remSec / SECONDS_PER_DAY, curTime)
		stepped = true
	end
	catchupPending = false
	return stepped
end

function PoliticsEngine.GetPendingCatchupDays()
	local curTime = (Game and Game.time) or 0
	if state.lastSimulationTime <= 0 or curTime <= state.lastSimulationTime then return 0.0 end
	return (curTime - state.lastSimulationTime) / SECONDS_PER_DAY
end

-- Debug / Test inspection helpers
function PoliticsEngine._GetState()
	return state
end

function PoliticsEngine._ForceScheduleEvent(dueTime, kind, factionName, payload)
	return scheduleEvent(dueTime, kind, factionName, payload)
end

local okUi, pigui = pcall(require, 'pigui')
if okUi and pigui and pigui.registerModule then
	pigui.registerModule("game", {
		id = "politics-sim-parallel-stepper",
		draw = function()
			if not Game.player or (Game.InHyperspace and Game.InHyperspace()) then return end
			if Game.IsPaused and Game.IsPaused() then return end

			local curTime = Game.time or 0
			local hasCatchup = (state.lastSimulationTime > 0 and curTime > state.lastSimulationTime)
				and (catchupPending or (curTime - state.lastSimulationTime) >= 3600)
			if not hasCatchup then return end

			local wallNow = (pigui.getTime and pigui.getTime()) or 0
			if wallNow > 0 and (wallNow - lastParallelSliceClock) < MIN_SLICE_INTERVAL_REAL_SEC then return end
			lastParallelSliceClock = wallNow
			stepPoliticsSlice(MAX_DAYS_PER_SLICE)
		end
	})
end

Event.Register("onGameStart", function()
	local now = (Game and Game.time) or 0
	ensureInitialized(now)
	if not timerActive then
		timerActive = true
		Timer:CallEvery(1800, function()
			if not Game.player then
				timerActive = false
				return true
			end
			if Game.InHyperspace and Game.InHyperspace() then return false end
			local curTime = Game.time or 0
			if (curTime - state.lastSimulationTime) >= 7200 then
				if (curTime - state.lastSimulationTime) > MAX_DAYS_PER_SLICE * SECONDS_PER_DAY then
					catchupPending = true
					stepPoliticsSlice(MAX_DAYS_PER_SLICE)
				else
					PoliticsEngine.AdvancePoliticsTick((curTime - state.lastSimulationTime) / SECONDS_PER_DAY, curTime)
				end
			end
			return false
		end)
	end
end)

Event.Register("onEnterSystem", function()
	local curTime = (Game and Game.time) or 0
	if state.lastSimulationTime > 0 and (curTime - state.lastSimulationTime) >= 1.0 then
		catchupPending = true
	end
end)

Event.Register("onPlayerDocked", function()
	if PoliticsEngine.GetPendingCatchupDays() > 0.01 then
		PoliticsEngine.FlushPendingSimulation()
	end
end)

Event.Register("onGameEnd", function()
	timerActive = false
	catchupPending = false
	lastParallelSliceClock = 0
	nextPollWireAt = 0
	nextSweepAt = 0
	nextInstPulseAt = 0
	nextWarlordWireAt = 0
	eventQueueDirty = false
	sysMetaCache = {}
	sysMetaCacheCount = 0
	state = makeDefaultState()
end)

local function serialize()
	if Game and Game.player and not (Game.InHyperspace and Game.InHyperspace()) then
		PoliticsEngine.FlushPendingSimulation()
	end
	return state
end

local function unserialize(data)
	if data and type(data) == "table" and data.schemaVersion then
		state = data
		state.schemaVersion = state.schemaVersion or PoliticsEngine.SCHEMA_VERSION
		state.nameRegistryVersion = state.nameRegistryVersion or PoliticsEngine.NAME_REGISTRY_VERSION
		state.factions = state.factions or {}
		state.officeState = state.officeState or {}
		state.systemStrain = state.systemStrain or {}
		state.systemOpinion = state.systemOpinion or {}
		state.stanceLedger = state.stanceLedger or {}
		state.eventQueue = state.eventQueue or {}
		eventQueueDirty = true
	else
		-- Pre-M save migration: clean default state; onGameStart initializes staggered clocks
		state = makeDefaultState()
	end
end

Serializer:Register("PoliticsEngine", serialize, unserialize)

return PoliticsEngine
