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
local okEng, Engine  = pcall(require, 'Engine')

local function getWallSec()
	if okEng and Engine then
		if Engine.nowTime then
			return Engine.nowTime
		end
		if Engine.ticks then
			return Engine.ticks * 0.001
		end
	end
	if os and os.clock then
		return os.clock()
	end
	return 0
end

local PoliticsEngine = {}

PoliticsEngine.SCHEMA_VERSION = 3
PoliticsEngine.NAME_REGISTRY_VERSION = PoliticalNames.NAME_REGISTRY_VERSION

local SECONDS_PER_DAY = 86400
local DAYS_PER_YEAR = 365
local MAX_DAYS_PER_SLICE = 2.0
local MIN_SLICE_INTERVAL_REAL_SEC = 0.08
local MAX_SYSMETA_CACHE = 512
local EARLY_VOTING_DAYS = 50
local POLICY_GRACE_DAYS = 7
local RESIDENCY_TENURE_DAYS = 90

-- Lazily cached modules to avoid circular top-level requires
local cachedInterCast = false
local cachedMacroEngine = false
local cachedStockExchange = false
local cachedTaxAuthority = false
local cachedFactionRoles = false
local cachedFactionStanding = false
local cachedPlayerState = false
local cachedComms = false
local cachedLoopProfiler = false
local cachedInterCastWriter = false
local cachedStoryArcs = false

local function getStoryArcs()
	if cachedStoryArcs == false then
		local ok, mod = pcall(require, 'PoliticalStoryArcs')
		cachedStoryArcs = ok and mod or nil
	end
	return cachedStoryArcs
end

local function getInterCastWriter()
	if cachedInterCastWriter == false then
		local ok, mod = pcall(require, 'InterCastWriter')
		cachedInterCastWriter = ok and mod or nil
	end
	return cachedInterCastWriter
end

local function getLoopProfiler()
	if cachedLoopProfiler == false then
		local ok, mod = pcall(require, 'LoopProfiler')
		cachedLoopProfiler = ok and mod or nil
	end
	return cachedLoopProfiler
end

local function getTaxAuthority()
	if cachedTaxAuthority == false then
		local ok, mod = pcall(require, 'modules.Economy.TaxAuthority')
		cachedTaxAuthority = ok and mod or nil
	end
	return cachedTaxAuthority
end

local function getFactionRoles()
	if cachedFactionRoles == false then
		local ok, mod = pcall(require, 'FactionRoles')
		cachedFactionRoles = ok and mod or nil
	end
	return cachedFactionRoles
end

local function getFactionStanding()
	if cachedFactionStanding == false then
		local ok, mod = pcall(require, 'FactionStanding')
		cachedFactionStanding = ok and mod or nil
	end
	return cachedFactionStanding
end

local function getPlayerState()
	if cachedPlayerState == false then
		local ok, mod = pcall(require, 'PlayerState')
		cachedPlayerState = ok and mod or nil
	end
	return cachedPlayerState
end

local function getComms()
	if cachedComms == false then
		local ok, mod = pcall(require, 'Comms')
		cachedComms = ok and mod or nil
	end
	return cachedComms
end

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
local nextRegionalWireAt = 0
local nextArcSpawnAt = 0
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
		regionalCursor = 1,
		minorArcCursor = 1,
		directiveCursor = 1,
		initialArcsSeeded = false,
		initialized = false,
		factions = {},       -- factionName -> { govModel, isColonial, isMajor, parentFaction, homeworldKey, homeworldMeta, leader, heir, rulingPartyId, inst, platformId, termStartYear, termCount, electionCount, scandalPenalty, exposureRisk, fearMaskBrokenUntil, recentHistory, candidatePool, oppositionPool, nextCycleAt, nextMidtermAt }
		officeState = {},    -- "x,y,z,i:b:slot" -> { gen, termStartYear, ownerFaction }
		systemStrain = {},   -- "x,y,z,i" -> { fuel, food, ind, civil, updatedAt }
		systemOpinion = {},  -- "x,y,z,i" -> { delta, tradeBoost, maskBrokenUntil, updatedAt }
		stanceLedger = {},   -- array of { officialId, factionName, issueAxis, stanceOrLobby, kind, year, breached }
		eventQueue = {},     -- array of { id, dueTime, kind, factionName, payload }
		announcedCommsIds = {}, -- deduplication keys for Station Comms bulletins
	}
end

local function ensureFactionPhase2Fields(fData)
	if not fData then return end
	fData.directives = fData.directives or {}
	fData.reportCard = fData.reportCard or { delivered = 0, blocked = 0, failed = 0 }
	fData.directiveCooldownUntil = fData.directiveCooldownUntil or 0
	fData.activePolicy = fData.activePolicy or {
		taxDelta = 0,
		contrabandMode = "NORMAL",
		extraIllegal = {},
		loosened = {},
		fuelPriceMult = 1.0,
		foodPriceMult = 1.0,
		indPriceMult = 1.0,
		medPriceMult = 1.0,
		dockingFeeMult = 1.0,
		bountyMult = 1.0,
		activePromiseId = nil,
		cartographyBonus = nil,
	}
	fData.activePolicy.extraIllegal = fData.activePolicy.extraIllegal or {}
	fData.activePolicy.loosened = fData.activePolicy.loosened or {}
	fData.activePolicy.indPriceMult = fData.activePolicy.indPriceMult or 1.0
	fData.activePolicy.medPriceMult = fData.activePolicy.medPriceMult or 1.0
	fData.activePolicy.dockingFeeMult = fData.activePolicy.dockingFeeMult or 1.0
	fData.activePolicy.bountyMult = fData.activePolicy.bountyMult or 1.0
	fData.pendingPolicies = fData.pendingPolicies or {}
	fData.lobbyingMods = fData.lobbyingMods or {}
	fData.sabotageState = fData.sabotageState or { active = false, axis = nil, stalledProjectId = nil, priceMarkup = 0 }
	fData.martialLawUntil = fData.martialLawUntil or 0
	fData.removedOfficialIds = fData.removedOfficialIds or {}
	fData.rivals = fData.rivals or {}
	fData.activeArcs = fData.activeArcs or {}
	fData.arcMemory = fData.arcMemory or {}
	fData.arcCooldownUntil = fData.arcCooldownUntil or 0
end

local function recordRemovedOfficial(fData, officialId, cause, newLeader)
	if not fData or not officialId then return end
	ensureFactionPhase2Fields(fData)
	fData.removedOfficialIds[officialId] = true
	local cnt = 0
	for _ in pairs(fData.removedOfficialIds) do cnt = cnt + 1 end
	if cnt > 40 then
		fData.removedOfficialIds = { [officialId] = true }
	end
	if Event and Event.Queue then
		pcall(Event.Queue, "onPoliticalLeaderRemoved", fData.name, officialId, cause or "REMOVED", newLeader)
	end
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

local function getFactionSystemAnchor(fData, overrideSysName, overrideSysPath)
	local sysPathObj = nil
	if overrideSysPath and (overrideSysPath.sectorX ~= nil or overrideSysPath.x ~= nil) then
		if overrideSysPath.sectorX ~= nil then
			sysPathObj = overrideSysPath
		elseif SystemPath and SystemPath.New then
			local okP, sp = pcall(SystemPath.New, overrideSysPath.x, overrideSysPath.y, overrideSysPath.z, overrideSysPath.i or 0)
			if okP then sysPathObj = sp end
		end
	end
	if not sysPathObj and fData then
		if not fData.homeworldPath and Game and Game.GetFaction then
			local okF, fObj = pcall(Game.GetFaction, fData.name)
			if okF and fObj and fObj.hasHomeworld and fObj.homeworld then
				local hw = fObj.homeworld.SystemOnly and fObj.homeworld:SystemOnly() or fObj.homeworld
				if hw and hw.sectorX ~= nil then
					fData.homeworldPath = { x = hw.sectorX, y = hw.sectorY, z = hw.sectorZ, i = hw.systemIndex or 0 }
				end
			end
		end
		if fData.homeworldPath and SystemPath and SystemPath.New then
			local hp = fData.homeworldPath
			local okP, sp = pcall(SystemPath.New, hp.x, hp.y, hp.z, hp.i or 0)
			if okP then sysPathObj = sp end
		end
	end
	local sysName = overrideSysName
	if not sysName or sysName == "" or (fData and sysName == fData.name and fData.homeworldMeta and fData.homeworldMeta.sysName and fData.homeworldMeta.sysName ~= fData.name) then
		sysName = (fData and fData.homeworldMeta and fData.homeworldMeta.sysName) or (fData and fData.name) or overrideSysName or "Galactic Capital"
	end
	return sysName, sysPathObj
end

local function emitPoliticalArticle(opts)
	local ic = getInterCast()
	if not ic or not ic.AddArticle then return end
	local ts = opts.timestamp or (Game and Game.time) or 0
	local dateStr = ic.FormatDate and ic.FormatDate(ts) or nil
	local timeStr = ic.FormatTime and ic.FormatTime(ts) or nil
	local fData = opts.factionName and state.factions[opts.factionName] or (opts.system and state.factions[opts.system]) or nil
	local sysName, sysPathObj = getFactionSystemAnchor(fData, opts.system, opts.systemPath)
	local tier = opts.tier or ((fData and not fData.isMajor) and "REGIONAL" or "MAJOR")
	ic.AddArticle({
		id = opts.id or ("pol_" .. tostring(math.floor(ts)) .. "_" .. tostring(state.nextEventSeq)),
		category = opts.category or "POLITICS",
		tier = tier,
		isAmbient = opts.isAmbient == true,
		factionName = opts.factionName or (fData and fData.name) or nil,
		leaderName = opts.leaderName,
		headline = opts.headline or "POLITICAL DISPATCH",
		system = sysName or "Galactic Capital",
		systemPath = sysPathObj,
		date = dateStr,
		timeStr = timeStr,
		timestamp = ts,
		bureau = opts.bureau or "InterCast Political Desk",
		agencyName = opts.agencyName,
		agencyStation = opts.agencyStation,
		editorialVoice = opts.editorialVoice,
		editorialBadge = opts.editorialBadge,
		byline = opts.byline,
		isIndependent = opts.isIndependent,
		normalBeat = opts.normalBeat,
		threadId = opts.threadId,
		threadTitle = opts.threadTitle,
		beatIndex = opts.beatIndex,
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
			local winOpen = nextCycleAt - EARLY_VOTING_DAYS * SECONDS_PER_DAY
			if winOpen > now then
				scheduleEvent(winOpen, "ELECTION_WINDOW_OPEN", fName, { isSnap = false })
			end
			local midDays = math.max(60, cycleDays - math.floor(DAYS_PER_YEAR * 1.5))
			if midDays < 45 then midDays = cycleDays + DAYS_PER_YEAR * 2 end
			nextMidtermAt = now + midDays * SECONDS_PER_DAY
			scheduleEvent(nextMidtermAt, "MIDTERM", fName)
		elseif govModel == "PARLIAMENTARY" then
			scheduleEvent(nextCycleAt, "ELECTION", fName)
			local winOpen = nextCycleAt - EARLY_VOTING_DAYS * SECONDS_PER_DAY
			if winOpen > now then
				scheduleEvent(winOpen, "ELECTION_WINDOW_OPEN", fName, { isSnap = false })
			end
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

	local hwPath = nil
	if fObj.hasHomeworld and fObj.homeworld then
		local hw = fObj.homeworld.SystemOnly and fObj.homeworld:SystemOnly() or fObj.homeworld
		if hw and hw.sectorX ~= nil then
			hwPath = { x = hw.sectorX, y = hw.sectorY, z = hw.sectorZ, i = hw.systemIndex or 0 }
		end
	end
	local fData = {
		name = fName,
		govModel = govModel,
		isColonial = isColonial,
		isMajor = fObj.isMajor == true,
		parentFaction = (not fObj.isMajor and fObj.parentFaction and fObj.parentFaction ~= "") and fObj.parentFaction or nil,
		homeworldKey = hwKey,
		homeworldPath = hwPath,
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
	ensureFactionPhase2Fields(fData)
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

local function ensureFactionRivals(fData, now)
	if not fData then return {} end
	ensureFactionPhase2Fields(fData)
	if #fData.rivals >= 1 then return fData.rivals end
	local curYear = getYearForTime(now or (Game and Game.time) or 0)
	local parties = PoliticsModel.PARTIES_BY_MODEL[fData.govModel] or PoliticsModel.PARTIES_BY_MODEL.PARLIAMENTARY
	local maxRivals = fData.isMajor and 2 or 1
	local slot = fData.isMajor and "CANDIDATE" or "SYSTEM_REP"
	for i = 1, maxRivals do
		local oppParty = ((fData.rulingPartyId or 1) + i - 1) % math.max(1, #parties) + 1
		local riv = PoliticalNames.ResolveOfficial({
			seedKey = "RIVAL:" .. fData.name .. ":" .. tostring(i),
			bodyIndex = i,
			officeSlot = slot,
			successionGen = 0,
			termStartYear = curYear,
			govModel = fData.govModel,
			maxPartyId = #parties,
			forcedAffil = oppParty,
		})
		assignNewOfficialId(riv)
		riv.fullTitleName = PoliticalNames.GetFullTitleName(riv, fData.govModel, slot)
		table.insert(fData.rivals, riv)
	end
	return fData.rivals
end

local function applyPromisePolicyToActive(ap, promiseId, scale, now)
	local sa = getStoryArcs()
	local def = sa and sa.PROMISE_CATALOG and sa.PROMISE_CATALOG[promiseId]
	if not ap or not def or not def.policy then return end
	local pol = def.policy
	local s = tonumber(scale) or 1.0
	local lerp = function(base, target)
		return base + (target - base) * s
	end
	ap.activePromiseId = promiseId
	if pol.taxDelta then
		ap.taxDelta = math.max(-0.04, math.min(0.06, (ap.taxDelta or 0) + pol.taxDelta * s))
	end
	if pol.fuelPriceMult then
		ap.fuelPriceMult = math.max(0.75, math.min(1.25, lerp(1.0, pol.fuelPriceMult)))
	end
	if pol.foodPriceMult then
		ap.foodPriceMult = math.max(0.75, math.min(1.25, lerp(1.0, pol.foodPriceMult)))
	end
	if pol.indPriceMult then
		ap.indPriceMult = math.max(0.75, math.min(1.25, lerp(1.0, pol.indPriceMult)))
	end
	if pol.medPriceMult then
		ap.medPriceMult = math.max(0.75, math.min(1.25, lerp(1.0, pol.medPriceMult)))
	end
	if pol.dockingFeeMult then
		ap.dockingFeeMult = math.max(0.45, math.min(3.25, lerp(1.0, pol.dockingFeeMult)))
	end
	if pol.bountyMult then
		ap.bountyMult = math.max(0.70, math.min(2.00, lerp(1.0, pol.bountyMult)))
	end
	if pol.contrabandMode then
		ap.contrabandMode = pol.contrabandMode
		if ap.contrabandMode == "STRICT" then
			ap.extraIllegal["hand_weapons"] = now or 0
			ap.extraIllegal["liquor"] = now or 0
			ap.loosened = {}
		elseif ap.contrabandMode == "LOOSE" then
			ap.extraIllegal = {}
			ap.loosened["liquor"] = true
			ap.loosened["narcotics"] = true
		end
	end
	if pol.cartoBonus and pol.cartoTarget then
		ap.cartographyBonus = {
			target = pol.cartoTarget,
			bonusPct = pol.cartoBonus * s,
			label = def.name .. " Finder's Bounty",
			directiveId = def.id,
			expiresAt = (now or 0) + 180 * SECONDS_PER_DAY,
		}
	end
end

local function revertPromisePolicyFromActive(ap)
	if not ap then return end
	ap.fuelPriceMult = 1.0
	ap.foodPriceMult = 1.0
	ap.indPriceMult = 1.0
	ap.medPriceMult = 1.0
	ap.dockingFeeMult = 1.0
	ap.bountyMult = 1.0
	ap.taxDelta = 0
	ap.contrabandMode = "NORMAL"
	ap.extraIllegal = {}
	ap.loosened = {}
	ap.activePromiseId = nil
end

local function emitArcArticles(fData, articleSpecs, ts, rand, arc)
	if not articleSpecs or #articleSpecs == 0 then return end
	local icw = getInterCastWriter()
	if not icw or not icw.Compose then return end
	local defaultThreadId = arc and arc.uid and ("pol_arc_" .. tostring(arc.uid)) or nil
	local defaultThreadTitle = arc and string.format("%s — %s", tostring(fData.name), tostring(arc.promiseName or arc.promiseId or "Initiative")) or nil
	for idx, spec in ipairs(articleSpecs) do
		if defaultThreadId and not spec.threadId then spec.threadId = defaultThreadId end
		if defaultThreadTitle and not spec.threadTitle then spec.threadTitle = defaultThreadTitle end
		if arc and arc.beatCount and not spec.beatIndex then spec.beatIndex = arc.beatCount end
		local composed = icw.Compose(spec, rand)
		emitPoliticalArticle({
			id = string.format("pol_arc_%s_%d_%d", tostring(fData.name):gsub("%s+", "_"), math.floor(ts), idx),
			category = composed.category,
			tier = spec.tier or (fData.isMajor and "MAJOR" or "REGIONAL"),
			isAmbient = false,
			factionName = fData.name,
			leaderName = spec.leaderName,
			headline = composed.headline,
			system = spec.systemName,
			systemPath = spec.systemPath,
			timestamp = ts,
			bureau = composed.bureau,
			agencyName = composed.agencyName,
			agencyStation = composed.agencyStation,
			editorialVoice = composed.editorialVoice,
			editorialBadge = composed.editorialBadge,
			byline = composed.byline,
			isIndependent = composed.isIndependent,
			normalBeat = composed.normalBeat,
			threadId = composed.threadId,
			threadTitle = composed.threadTitle,
			beatIndex = composed.beatIndex,
			summary = composed.summary,
			body = composed.body,
			urgent = composed.urgent,
		})
	end
end

local function stepFactionArc(fData, arc, now, forcedBranch)
	local sa = getStoryArcs()
	if not sa or not fData or not arc then return nil end
	ensureFactionPhase2Fields(fData)
	ensureFactionRivals(fData, now)

	local rand = PoliticalNames.NewRand("STEPARC:" .. fData.name .. ":" .. tostring(arc.uid) .. ":" .. tostring(arc.beatCount or 0))
	local strain = fData.homeworldKey and PoliticsEngine.GetSystemStrain(fData.homeworldKey, now, fData.homeworldMeta) or { fuel = 20, food = 20, ind = 20, civil = 20 }
	local op = fData.homeworldKey and PoliticsEngine.GetSystemOpinion(fData.homeworldKey, now, nil, fData.homeworldMeta) or { reportedApproval = 55, trueSentiment = 55, fearMasked = false, unrestRisk = 20 }
	local tInfo = PoliticalNames.GetTraitInfo(fData.leader)
	local sinc = PoliticalNames.GetSincerityTier(fData.leader)
	local parentData = (not fData.isMajor and fData.parentFaction) and state.factions[fData.parentFaction] or nil
	local pAlign = sa.EvaluateMinorParentAlignment(fData, parentData, PoliticsModel)

	local def = sa.PROMISE_CATALOG[arc.promiseId]
	local lobbyMod = (def and fData.lobbyingMods and fData.lobbyingMods[def.axis] and (fData.lobbyingMods[def.axis].expiresAt or 0) > now)
		and (fData.lobbyingMods[def.axis].mod or 0) or 0
	local voteRes = PoliticsModel.EvaluateInstitutionalVote(fData.govModel, fData.inst, fData.rulingPartyId, {
		strainUrgency = ((strain[def and def.axis or "civil"] or 20) - 25) * 0.45,
		leaderWhipBonus = 8,
		scandalPenalty = (fData.scandalPenalty or 0) * 0.4,
		lobbyingModifier = lobbyMod,
	})

	local sysName, sysPath = getFactionSystemAnchor(fData)
	local leaderFull = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, fData.isMajor and "MAJOR_EXEC" or "MINOR_GOV")
	local rivalName = fData.rivals[1] and fData.rivals[1].fullTitleName or nil
	local localOff = fData.homeworldKey and PoliticsEngine.GetLocalOfficial(fData.homeworldKey, 1, "PORT_DIRECTOR", now) or nil

	local res = sa.StepArc(arc, fData, {
		strain = strain,
		opinion = op,
		voteResult = voteRes,
		traitInfo = tInfo,
		sincerity = sinc,
		parentAlignment = pAlign,
		systemName = sysName,
		systemPath = sysPath,
		leaderName = leaderFull,
		rivalName = rivalName,
		localOfficialName = localOff and localOff.fullTitleName or nil,
	}, rand, now, forcedBranch)

	if (res.scandalDelta or 0) > 0 then
		fData.scandalPenalty = math.min(45, (fData.scandalPenalty or 0) + res.scandalDelta)
	end
	if res.policyAction then
		PoliticsEngine.SchedulePolicyChange(fData.name, res.policyAction.kind, res.policyAction, now)
	end
	if res.outcome then
		table.insert(fData.arcMemory, 1, {
			promiseId = arc.promiseId,
			promiseName = arc.promiseName,
			outcome = res.outcome,
			resolvedAt = now,
		})
		while #fData.arcMemory > 5 do table.remove(fData.arcMemory) end
		if res.outcome == "FULFILLED" then
			fData.reportCard.delivered = (fData.reportCard.delivered or 0) + 1
			if fData.homeworldKey then
				PoliticsEngine.ApplyOpinionShock(fData.homeworldKey, 8, 0, now, fData.homeworldMeta)
			end
		elseif res.outcome == "BLOCKED" then
			fData.reportCard.blocked = (fData.reportCard.blocked or 0) + 1
		else
			fData.reportCard.failed = (fData.reportCard.failed or 0) + 1
			if fData.homeworldKey then
				PoliticsEngine.ApplyOpinionShock(fData.homeworldKey, -7, 0, now, fData.homeworldMeta)
			end
		end
		fData.arcCooldownUntil = now + (fData.isMajor and 18 or 24) * SECONDS_PER_DAY
	end

	emitArcArticles(fData, res.articles, now, rand, arc)
	return res
end

local function seedInitialStoryArcs(now)
	if state.initialArcsSeeded then return end
	local sa = getStoryArcs()
	if not sa then return end
	state.initialArcsSeeded = true

	local majors, minors = {}, {}
	for fName, fData in pairs(state.factions) do
		if fData and fData.leader then
			ensureFactionPhase2Fields(fData)
			ensureFactionRivals(fData, now)
			if fData.isMajor then
				table.insert(majors, fName)
			else
				table.insert(minors, fName)
			end
		end
	end
	table.sort(majors)
	table.sort(minors)

	local targets = {}
	for _, fn in ipairs(majors) do table.insert(targets, fn) end
	for i = 1, math.min(24, #minors) do table.insert(targets, minors[i]) end

	local seedArticlesLeft = 16
	for idx, fName in ipairs(targets) do
		local fData = state.factions[fName]
		local rand = PoliticalNames.NewRand("SEEDARC:" .. fName)
		sa.SeedInitialMemory(fData, now, rand)

		local roll = (idx % 10)
		local startMode = nil
		if roll < 4 then
			startMode = (idx % 2 == 0) and "MID_FRICTION" or "MID_ENACTED"
		elseif roll < 8 then
			startMode = "FRESH"
		end

		if startMode and #fData.activeArcs == 0 then
			local strain = fData.homeworldKey and PoliticsEngine.GetSystemStrain(fData.homeworldKey, now, fData.homeworldMeta) or { fuel = 20, food = 20, ind = 20, civil = 20 }
			local pid = sa.SelectPromiseForFaction(fData, strain, nil, rand)
			if pid then
				local arc = sa.CreateArc(fData, pid, now, rand, startMode)
				if arc then
					table.insert(fData.activeArcs, arc)
					if startMode == "MID_ENACTED" or startMode == "MID_FRICTION" then
						applyPromisePolicyToActive(fData.activePolicy, pid, 1.0, now)
					end
					if seedArticlesLeft > 0 then
						seedArticlesLeft = seedArticlesLeft - 1
						local sysName, sysPath = getFactionSystemAnchor(fData)
						local def = sa.PROMISE_CATALOG[pid]
						local leaderFull = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, fData.isMajor and "MAJOR_EXEC" or "MINOR_GOV")
						local backTs = math.max(0, now - rand:Integer(1, 5) * SECONDS_PER_DAY)
						emitArcArticles(fData, { {
							topic = "PROMISE_ARC_BEAT",
							tier = fData.isMajor and "MAJOR" or "REGIONAL",
							govModel = fData.govModel,
							factionName = fData.name,
							parentFaction = fData.parentFaction,
							systemName = sysName,
							systemPath = sysPath,
							leaderName = leaderFull,
							rivalName = fData.rivals[1] and fData.rivals[1].fullTitleName or nil,
							promiseName = def and def.name or pid,
							benefitDesc = def and def.benefitDesc or nil,
							tradeOffDesc = def and def.tradeOffDesc or nil,
							stage = arc.stage,
							branch = arc.branch,
							dominantBloc = (startMode == "MID_FRICTION") and (def and def.hurtBloc) or (def and def.helpedBloc),
							emotion = (startMode == "MID_FRICTION") and "ANGER" or "DEFAULT",
						} }, backTs, rand, arc)
					end
				end
			end
		end
	end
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
	if state.initialized then
		seedInitialStoryArcs(now)
	end
	return added
end

local function ensureInitialized(now)
	if state.initialized and next(state.factions) ~= nil then
		if not state.initialArcsSeeded then
			seedInitialStoryArcs(now)
		end
		return
	end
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
		local actMap = { fuel = "TRADE_FUEL", food = "TRADE_FOOD", ind = "TRADE_IND", civil = "TRADE_CIVIL" }
		local actKind = actMap[axis] or "TRADE_ANY"
		if meta.factionName and PoliticsEngine.RecordPlayerActionInfluence then
			PoliticsEngine.RecordPlayerActionInfluence(meta.factionName, actKind, math.min(12, math.abs(deltaTons) / 18.0), now)
		end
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

function PoliticsEngine.ApplyOpinionShock(sysOrPath, deltaVal, breakMaskDays, now, hint)
	now = now or (Game and Game.time) or 0
	local meta = resolveSystemMeta(sysOrPath, hint)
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
	if fData.sabotageState then
		fData.sabotageState.active = false
		fData.sabotageState.priceMarkup = 0
		fData.sabotageState.stalledProjectId = nil
	end

	emitPoliticalArticle({
		id = string.format("pol_expose_%s_%d", fData.name, math.floor(now)),
		category = "POLITICS",
		tier = fData.isMajor and "MAJOR" or "REGIONAL",
		factionName = fData.name,
		leaderName = leaderName,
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
			tier = fData.isMajor and "MAJOR" or "REGIONAL",
			factionName = fData.name,
			leaderName = leaderName,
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

local function buildElectionSlate(fData, now, isSnap)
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
	return candidates, referendums, blocs, strain, rand
end

local function openElectionWindow(fData, now, isSnap, closeAt)
	if not fData or not fData.leader then return nil end
	ensureFactionPhase2Fields(fData)
	local gInfo = PoliticsModel.GOV_MODEL_INFO[fData.govModel]
	if not gInfo or not gInfo.hasElections then return nil end
	if fData.activeElection and (fData.activeElection.closesAt or 0) > now then
		return fData.activeElection
	end

	local closesAt = closeAt or fData.nextCycleAt or (now + EARLY_VOTING_DAYS * SECONDS_PER_DAY)
	if closesAt <= now then
		closesAt = now + EARLY_VOTING_DAYS * SECONDS_PER_DAY
	end
	local candidates, referendums = buildElectionSlate(fData, now, isSnap)
	fData.activeElection = {
		id = string.format("elec_%s_%d", fData.name, math.floor(now)),
		openedAt = now,
		closesAt = closesAt,
		isSnap = isSnap == true,
		candidates = candidates,
		referendums = referendums,
		playerVoted = false,
		playerPartyId = nil,
		playerRefVotes = nil,
		donations = {},
	}

	emitPoliticalArticle({
		id = string.format("pol_win_%s_%d", fData.name, math.floor(now)),
		category = "POLITICS",
		tier = fData.isMajor and "MAJOR" or "REGIONAL",
		factionName = fData.name,
		headline = string.format("%s: EARLY & MAIL-IN VOTING OPEN IN %s",
			isSnap and "SNAP ELECTION" or "ELECTION NOTICE", string.upper(fData.name)),
		system = fData.name,
		timestamp = now,
		bureau = "InterCast Electoral Desk",
		summary = string.format("Citizens of %s may cast early ballots for the next %d days.",
			fData.name, math.max(1, math.floor((closesAt - now) / SECONDS_PER_DAY + 0.5))),
		body = string.format("Electoral authorities in %s have opened the Early & Mail-In Voting window ahead of polling close. Registered citizens with 90+ days residency tenure may vote via any Starport Lobby.", fData.name),
		urgent = isSnap == true,
	})
	return fData.activeElection
end

local function handleElection(fData, now, isSnap)
	ensureFactionPhase2Fields(fData)
	local gInfo = PoliticsModel.GOV_MODEL_INFO[fData.govModel]
	local candidates, referendums, blocs, strain, rand

	if fData.activeElection and fData.activeElection.candidates and #fData.activeElection.candidates > 0 then
		candidates = fData.activeElection.candidates
		referendums = fData.activeElection.referendums or {}
		_, _, blocs, strain, rand = buildElectionSlate(fData, now, isSnap)
	else
		candidates, referendums, blocs, strain, rand = buildElectionSlate(fData, now, isSnap)
	end

	local tiebreakerMod = nil
	if fData.activeElection and fData.activeElection.playerVoted and fData.activeElection.playerPartyId then
		tiebreakerMod = {
			partyId = fData.activeElection.playerPartyId,
			refVotes = fData.activeElection.playerRefVotes,
			swing = 0.025,
		}
	end

	local donationBoosts = nil
	if fData.activeElection and fData.activeElection.donations then
		donationBoosts = {}
		for pid, amt in pairs(fData.activeElection.donations) do
			if (amt or 0) > 0 then
				donationBoosts[pid] = math.min(0.10, (amt / 100000.0) * 0.05)
			end
		end
	end

	local rc = fData.reportCard or { delivered = 0, blocked = 0, failed = 0 }
	local reportCardDelta = (rc.delivered or 0) * 12 - ((rc.blocked or 0) + (rc.failed or 0)) * 10

	local result = PoliticsModel.SimulateConstituencyElection({
		blocs = blocs,
		strain = strain,
		candidates = candidates,
		referendums = referendums,
		incumbentPartyId = fData.rulingPartyId,
		scandalPenalty = fData.scandalPenalty or 0,
		tiebreakerMod = tiebreakerMod,
		donationBoosts = donationBoosts,
		reportCardDelta = reportCardDelta,
	})

	local winner = result.winner
	local isReElec = (winner.partyId == fData.rulingPartyId) and (winner.rec.id == fData.leader.id)
	installNewLeader(fData, winner.rec, winner.partyId, winner.platform, now, isReElec)

	if fData.govModel == "PARLIAMENTARY" then
		fData.inst = PoliticsModel.InitialInstitutionalState("PARLIAMENTARY", winner.partyId, rand)
	elseif fData.govModel == "FEDERAL_REPUBLIC" then
		fData.inst = PoliticsModel.InitialInstitutionalState("FEDERAL_REPUBLIC", winner.partyId, rand)
	end

	-- Reward player standing if they backed the winning party with donations
	if fData.activeElection and fData.activeElection.donations and (fData.activeElection.donations[winner.partyId] or 0) > 0 then
		local fs = getFactionStanding()
		if fs and fs.Adjust then
			local amt = fData.activeElection.donations[winner.partyId]
			local gain = math.max(3, math.min(10, math.floor(amt / 15000)))
			pcall(fs.Adjust, fData.name, gain, "Campaign Patronage")
		end
	end

	-- Schedule 7-day grace period policy shifts for passed referendums
	for _, ref in ipairs(result.referendums or {}) do
		if ref.passed then
			if ref.id == "GRAIN_TAX" and PoliticsEngine.SchedulePolicyChange then
				PoliticsEngine.SchedulePolicyChange(fData.name, "TAX_SHIFT", { taxDelta = 0.015, reason = ref.name }, now)
			elseif ref.id == "FUEL_SUBSIDY" and PoliticsEngine.SchedulePolicyChange then
				PoliticsEngine.SchedulePolicyChange(fData.name, "PRICE_SUBSIDY", { axis = "fuel", mult = 0.90, reason = ref.name }, now)
			elseif ref.id == "FREE_PORT_CHARTER" and PoliticsEngine.SchedulePolicyChange then
				PoliticsEngine.SchedulePolicyChange(fData.name, "CONTRABAND_MODE", { mode = "LOOSE", taxDelta = -0.01, reason = ref.name }, now)
			end
		end
	end

	-- Store post-mortem for InterCast Political Status (never exposes internal tiebreaker)
	local actSummary = {}
	for _, ab in ipairs(result.activatedBlocs or {}) do
		table.insert(actSummary, { blocId = ab.blocId, axis = ab.axis, turnout = ab.turnout })
	end
	fData.lastElection = {
		completedAt = now,
		isSnap = isSnap == true,
		winnerName = PoliticalNames.GetFullTitleName(winner.rec, fData.govModel, "MAJOR_EXEC"),
		winnerParty = winner.partyName,
		platformName = winner.platform.name,
		baselineTurnout = result.baselineTurnout,
		actualTurnout = result.actualTurnout,
		activatedBlocs = actSummary,
		referendums = result.referendums,
		debugTiebreakerApplied = (result.tiebreakerApplied or result.refTiebreakerApplied) == true,
	}
	fData.activeElection = nil

	local nextDays = (gInfo.termYears or 4) * DAYS_PER_YEAR
	fData.nextCycleAt = now + nextDays * SECONDS_PER_DAY
	cancelFactionEvents(fData.name, "ELECTION")
	cancelFactionEvents(fData.name, "ELECTION_WINDOW_OPEN")
	scheduleEvent(fData.nextCycleAt, "ELECTION", fData.name)
	if fData.nextCycleAt - EARLY_VOTING_DAYS * SECONDS_PER_DAY > now then
		scheduleEvent(fData.nextCycleAt - EARLY_VOTING_DAYS * SECONDS_PER_DAY, "ELECTION_WINDOW_OPEN", fData.name, { isSnap = false })
	end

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
		tier = fData.isMajor and "MAJOR" or "REGIONAL",
		factionName = fData.name,
		leaderName = leaderName,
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
			tier = fData.isMajor and "MAJOR" or "REGIONAL",
			factionName = fData.name,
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
		tier = fData.isMajor and "MAJOR" or "REGIONAL",
		factionName = fData.name,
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
	local oldLeader = fData.leader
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
	if oldLeader and oldLeader.id then
		recordRemovedOfficial(fData, oldLeader.id, "NATURAL_DEATH", newLeader)
	end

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
	local oldLeader = fData.leader
	local curYear = getYearForTime(now)
	local rand = PoliticalNames.NewRand("COUP:" .. fData.name .. ":" .. tostring(math.floor(now)))
	local newParty = ((fData.rulingPartyId or 1) % 3) + 1
	local newLeader = pickSuccessionCandidate(fData, newParty, curYear)
	local plat = PoliticsModel.GenerateDynamicPlatform(nil, fData.recentHistory, PoliticsModel.GetPartyDef(fData.govModel, newParty), rand)
	fData.fearMaskBrokenUntil = now + 90 * SECONDS_PER_DAY
	installNewLeader(fData, newLeader, newParty, plat, now, false)
	if oldLeader and oldLeader.id then
		recordRemovedOfficial(fData, oldLeader.id, "COUP", newLeader)
	end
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
	elseif ev.kind == "ELECTION_WINDOW_OPEN" then
		openElectionWindow(fData, ev.dueTime, ev.payload and ev.payload.isSnap, fData.nextCycleAt)
	elseif ev.kind == "POLICY_EFFECTIVE" then
		if PoliticsEngine._ApplyPendingPolicy then
			PoliticsEngine._ApplyPendingPolicy(fData, ev.payload, ev.dueTime)
		end
	elseif ev.kind == "ULTIMATUM_EXPIRY" then
		if PoliticsEngine._HandleUltimatumExpiry then
			PoliticsEngine._HandleUltimatumExpiry(fData, ev.payload, ev.dueTime)
		end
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
	local majorCandidates = {}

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
					local leaderFull = PoliticalNames.GetFullTitleName(fData.leader, "MONARCHY", "MAJOR_EXEC")
					emitPoliticalArticle({
						id = string.format("pol_ult_%s_%d", fName, math.floor(now)),
						category = "POLITICS",
						tier = fData.isMajor and "MAJOR" or "REGIONAL",
						factionName = fName,
						leaderName = leaderFull,
						headline = string.format("NOBLE HOUSE ULTIMATUM IN %s", string.upper(fName)),
						system = fName,
						timestamp = now,
						bureau = "InterCast Royal Desk",
						summary = string.format("Great Houses deliver a formal ultimatum to %s over escalating economic pressure and court policy.", leaderFull),
						body = string.format("Regional dukes and hereditary houses across %s have issued a joint ultimatum demanding immediate relief on trade and living costs, signaling deep friction inside the royal court.", fName),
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

			-- Duplicitous / Pragmatist hidden motive actions & M4c Covert Sabotage
			local sinc = PoliticalNames.GetSincerityTier(fData.leader)
			if sinc == "DUPLICITOUS" then
				ensureFactionPhase2Fields(fData)
				local mDef = PoliticalNames.GetHiddenMotiveDef(fData.leader.hiddenMotive)
				local axis = (mDef and mDef.axis) or "fuel"
				fData.sabotageState.active = true
				fData.sabotageState.axis = axis
				if fData.leader.hiddenMotive == 1 then -- ENERGY_CARTEL
					fData.sabotageState.priceMarkup = 0.18
					if fData.homeworldKey then
						PoliticsEngine.ApplyStrainDelta(fData.homeworldKey, { fuel = 6 }, now, fData.homeworldMeta)
						PoliticsEngine.ApplyOpinionShock(fData.homeworldKey, -4, 0, now, fData.homeworldMeta)
					end
				elseif fData.leader.hiddenMotive == 3 then -- TAX_SKIMMER
					if fData.homeworldKey then
						PoliticsEngine.ApplyStrainDelta(fData.homeworldKey, { civil = 5 }, now, fData.homeworldMeta)
						PoliticsEngine.ApplyOpinionShock(fData.homeworldKey, -4, 0, now, fData.homeworldMeta)
					end
				elseif fData.leader.hiddenMotive == 4 then -- POWER_CONSOLIDATOR
					if fData.homeworldKey then
						PoliticsEngine.ApplyStrainDelta(fData.homeworldKey, { civil = 5 }, now, fData.homeworldMeta)
					end
				end
				if rand:Number(0, 1) < 0.34 then
					PoliticsEngine.RecordOfficialAction(fName, axis, -1, true, now)
				end
			elseif sinc == "PRAGMATIST" and avgStrain > 42 and rand:Number(0, 1) < 0.14 then
				local mDef = PoliticalNames.GetHiddenMotiveDef(fData.leader.hiddenMotive)
				local plat = PoliticsModel.PLATFORMS[fData.platformId or "ENERGY_SOVEREIGNTY"]
				local axis = (mDef and mDef.axis) or (plat and plat.triggerAxis) or "fuel"
				PoliticsEngine.RecordOfficialAction(fName, axis, -1, false, now)
			end

			-- M4b: War Surge civilStrain & coup/no-confidence escalation
			ensureFactionPhase2Fields(fData)
			for _, dir in ipairs(fData.directives) do
				if dir.id == "WAR_SURGE" and dir.status == "IN_PROGRESS" then
					if fData.homeworldKey then
						PoliticsEngine.ApplyStrainDelta(fData.homeworldKey, { civil = 6 }, now, fData.homeworldMeta)
					end
					if fData.govModel == "MILITARY_JUNTA" and fData.inst and fData.inst.keys then
						fData.inst.keys.economic = math.max(5, fData.inst.keys.economic - 5)
					end
				end
			end

			-- M4b: Organic NPC Assassination under extreme unrest + weak security
			local opHome = fData.homeworldKey and PoliticsEngine.GetSystemOpinion(fData.homeworldKey, now, nil, fData.homeworldMeta) or { unrestRisk = 15 }
			local secWeak = (fData.govModel ~= "MILITARY_JUNTA") or ((fData.inst and fData.inst.keys and fData.inst.keys.security or 70) < 35)
			if fData.isMajor and (opHome.unrestRisk or 0) >= 72 and (secWeak or (fData.scandalPenalty or 0) >= 30) then
				if rand:Number(0, 1) < 0.04 then
					PoliticsEngine.KillLeader(fName, "NPC_ASSASSINATION", { killer = "dissident cell" }, now)
				end
			end

			-- M4a/M4b: Periodic autonomous Major Power Executive Directive proposal
			-- Capped to at most 1 Major Power per 30-day pulse (rotating cursor)
			if fData.isMajor and now >= (fData.directiveCooldownUntil or 0) then
				majorCandidates = majorCandidates or {}
				table.insert(majorCandidates, { name = fName, data = fData, strain = strain })
			end
		end
	end

	if majorCandidates and #majorCandidates > 0 then
		table.sort(majorCandidates, function(a, b) return a.name < b.name end)
		local cur = ((state.directiveCursor or 1) - 1) % #majorCandidates + 1
		state.directiveCursor = (cur % #majorCandidates) + 1
		local pick = majorCandidates[cur]
		if pick and rand:Number(0, 1) < 0.35 then
			local mg = getMacroEngine()
			local activeCamps = (mg and mg.GetActiveCampaigns) and mg.GetActiveCampaigns(pick.name) or {}
			local warCap = (mg and mg.CountActiveTerritorialWars and mg.GetMaxTerritorialWars)
				and (mg.CountActiveTerritorialWars() >= mg.GetMaxTerritorialWars()) or false
			local propId = PoliticsModel.SelectProposedDirective(pick.data, pick.strain, activeCamps, warCap, rand)
			if propId then
				PoliticsEngine.ProposeDirective(pick.name, propId, now)
			end
		end
	end
end

-- Core simulation step (strict chronological order)
function PoliticsEngine.AdvancePoliticsTick(deltaDays, simTimeOverride)
	if not deltaDays or deltaDays <= 0 then return end
	local lp = getLoopProfiler()
	local profT = lp and lp.Begin()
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

	-- Step due Story Arc beats (Major & Minor factions, capped per slice)
	local arcSteps = 0
	for _, fData in pairs(state.factions) do
		if fData and fData.activeArcs then
			for i = #fData.activeArcs, 1, -1 do
				local arc = fData.activeArcs[i]
				if arc.stage == "RESOLVED" then
					table.remove(fData.activeArcs, i)
				elseif (arc.nextBeatAt or 0) <= targetTime and arcSteps < 6 then
					arcSteps = arcSteps + 1
					stepFactionArc(fData, arc, targetTime)
					if arc.stage == "RESOLVED" then
						table.remove(fData.activeArcs, i)
					end
				end
			end
		end
	end

	-- Periodic 10-day Story Arc spawning for idle Major & rotating Minor factions
	if nextArcSpawnAt == 0 then
		nextArcSpawnAt = targetTime + 10 * SECONDS_PER_DAY
	end
	if targetTime >= nextArcSpawnAt then
		nextArcSpawnAt = targetTime + 10 * SECONDS_PER_DAY
		local sa = getStoryArcs()
		if sa then
			local mg = getMacroEngine()
			local activeCamps = (mg and mg.GetActiveCampaigns) and mg.GetActiveCampaigns() or {}
			local majors, minors = {}, {}
			for fName, fData in pairs(state.factions) do
				if fData and fData.leader and #(fData.activeArcs or {}) == 0 and targetTime >= (fData.arcCooldownUntil or 0) then
					if fData.isMajor then table.insert(majors, fName) else table.insert(minors, fName) end
				end
			end
			table.sort(majors)
			table.sort(minors)
			local randSp = PoliticalNames.NewRand("ARCSPAWN:" .. tostring(math.floor(targetTime / SECONDS_PER_DAY)))
			local spawnList = {}
			for i = 1, math.min(2, #majors) do table.insert(spawnList, majors[i]) end
			if #minors > 0 then
				for i = 1, math.min(3, #minors) do
					local idx = ((state.minorArcCursor or 1) - 1) % #minors + 1
					state.minorArcCursor = (idx % #minors) + 1
					table.insert(spawnList, minors[idx])
				end
			end
			for _, fName in ipairs(spawnList) do
				local fData = state.factions[fName]
				local strain = fData.homeworldKey and PoliticsEngine.GetSystemStrain(fData.homeworldKey, targetTime, fData.homeworldMeta) or { fuel = 20, food = 20, ind = 20, civil = 20 }
				local pid = sa.SelectPromiseForFaction(fData, strain, activeCamps, randSp)
				if pid then
					local arc = sa.CreateArc(fData, pid, targetTime, randSp, "FRESH")
					if arc then
						table.insert(fData.activeArcs, arc)
						local sysName, sysPath = getFactionSystemAnchor(fData)
						local def = sa.PROMISE_CATALOG[pid]
						local leaderFull = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, fData.isMajor and "MAJOR_EXEC" or "MINOR_GOV")
						ensureFactionRivals(fData, targetTime)
						emitArcArticles(fData, { {
							topic = "PROMISE_ARC_BEAT",
							tier = fData.isMajor and "MAJOR" or "REGIONAL",
							govModel = fData.govModel,
							factionName = fName,
							parentFaction = fData.parentFaction,
							systemName = sysName,
							systemPath = sysPath,
							leaderName = leaderFull,
							rivalName = fData.rivals[1] and fData.rivals[1].fullTitleName or nil,
							promiseName = def and def.name or pid,
							benefitDesc = def and def.benefitDesc or nil,
							tradeOffDesc = def and def.tradeOffDesc or nil,
							stage = "PLEDGED",
							branch = "INIT",
							dominantBloc = def and def.helpedBloc or "URBAN",
							emotion = "DEFAULT",
						} }, targetTime, randSp, arc)
					end
				end
			end
		end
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
	if lp and profT then lp.End("Politics.AdvanceTick", profT, string.format("%.2fd", deltaDays)) end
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

	-- Rate-limited polling summary bulletin (rotates across Major Powers every 8 days)
	if now >= nextPollWireAt then
		nextPollWireAt = now + 8 * SECONDS_PER_DAY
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
			local leaderFull = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC")
			local issueMap = { fuel = "propellant prices", food = "food and water costs", ind = "industrial bottlenecks", civil = "public security and taxes" }
			local issueLbl = issueMap[op.topIssue or "civil"] or "cost of living"
			local emo = (op.unrestRisk or 0) >= 55 and "ANGER" or ((op.unrestRisk or 0) >= 35 and "DISTRUST" or "DEFAULT")
			local icw = getInterCastWriter()
			if icw and icw.Compose then
				local sysName, sysPath = getFactionSystemAnchor(fData)
				local randW = PoliticalNames.NewRand("POLLWIRE:" .. fName .. ":" .. tostring(math.floor(now / SECONDS_PER_DAY)))
				local composed = icw.Compose({
					topic = "POLL_AND_CONFIDENCE",
					tier = "MAJOR",
					govModel = fData.govModel,
					factionName = fName,
					systemName = sysName,
					leaderName = leaderFull,
					reportedApproval = op.reportedApproval,
					fearMasked = op.fearMasked,
					issueLabel = issueLbl,
					dominantBloc = op.dominantBloc or "URBAN",
					emotion = emo,
				}, randW)
				emitPoliticalArticle({
					id = string.format("pol_poll_%s_%d", fName, math.floor(now)),
					category = composed.category,
					tier = "MAJOR",
					factionName = fName,
					leaderName = leaderFull,
					headline = composed.headline,
					system = sysName,
					systemPath = sysPath,
					timestamp = now,
					bureau = composed.bureau,
					summary = composed.summary,
					body = composed.body,
					urgent = false,
				})
			end
		end
	end

	-- Regional & Minor Faction Wire (rotates every 4 days across minor powers & outer ports)
	if now >= nextRegionalWireAt then
		nextRegionalWireAt = now + 4 * SECONDS_PER_DAY
		local icw = getInterCastWriter()
		if icw and icw.Compose then
			local randR = PoliticalNames.NewRand("REGWIRE:" .. tostring(math.floor(now / SECONDS_PER_DAY)))
			local ctx = PoliticsEngine.GetWireStoryContext(randR, now, true)
			if ctx then
				local topics = { "POLITICAL_SCANDAL_DISTRUST", "PUBLIC_ANGER_UNREST", "ECONOMIC_FALLOUT", "POLL_AND_CONFIDENCE" }
				local pickTopic = topics[randR:Integer(1, #topics)]
				if ctx.parentFaction and pickTopic == "POLITICAL_SCANDAL_DISTRUST" and randR:Number(0, 1) < 0.55 then
					ctx.subKind = "MINOR_CLASH"
				end
				ctx.topic = pickTopic
				ctx.tier = "REGIONAL"
				local composed = icw.Compose(ctx, randR)
				emitPoliticalArticle({
					id = string.format("pol_reg_%s_%d", tostring(ctx.factionName), math.floor(now)),
					category = composed.category,
					tier = "REGIONAL",
					factionName = ctx.factionName,
					leaderName = ctx.leaderName,
					headline = composed.headline,
					system = ctx.systemName,
					systemPath = ctx.systemPath,
					timestamp = now,
					bureau = composed.bureau,
					summary = composed.summary,
					body = composed.body,
					urgent = composed.urgent,
				})
			end
		end
	end

	PoliticsEngine.AdvancePoliticsTick(deltaDays, now)
end

-- Plan K completion hook: relieve regional strain on homeworld & target system + update Leader Report Card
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

	local dirFac = proj.directiveFaction or proj.parentFaction or proj.factionName
	local fData = dirFac and state.factions[dirFac]
	if fData then
		ensureFactionPhase2Fields(fData)
		if string.find(cat, "SCI") then
			fData.recentHistory.surplus = (fData.recentHistory.surplus or 0) + 1
		end
		if fData.homeworldKey then
			PoliticsEngine.ApplyStrainDelta(fData.homeworldKey, relief, now, fData.homeworldMeta)
			PoliticsEngine.ApplyOpinionShock(fData.homeworldKey, 8, 0, now, fData.homeworldMeta)
		end
		PoliticsEngine.RecordPlayerActionInfluence(dirFac, "EXPANSION_ANY", 12, now)
		if proj.directiveId then
			for _, dir in ipairs(fData.directives) do
				if dir.projectId == proj.id or (dir.id == proj.directiveId and (dir.status == "STAGING" or dir.status == "IN_PROGRESS" or dir.status == "SURVEYING")) then
					dir.status = "DELIVERED"
					dir.completedAt = now
					dir.targetName = proj.targetName or dir.targetName
					fData.reportCard.delivered = (fData.reportCard.delivered or 0) + 1
					if fData.homeworldKey then
						PoliticsEngine.ApplyOpinionShock(fData.homeworldKey, 10, 0, now, fData.homeworldMeta)
					end
					local leaderFull = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC")
					local icw = getInterCastWriter()
					local sysName, sysPath = getFactionSystemAnchor(fData, proj.targetName, proj.targetPath)
					if icw and icw.Compose then
						local randD = PoliticalNames.NewRand("DIRDONE:" .. dirFac .. ":" .. tostring(math.floor(now)))
						local composed = icw.Compose({
							topic = "DIRECTIVE_LIFECYCLE",
							stage = "DELIVERED",
							tier = fData.isMajor and "MAJOR" or "REGIONAL",
							govModel = fData.govModel,
							factionName = dirFac,
							systemName = sysName,
							targetName = proj.targetName or sysName,
							stationName = proj.stationName or "new orbital facility",
							leaderName = leaderFull,
							directiveName = dir.name or "Strategic Charter",
							dominantBloc = "FRONTIER",
							emotion = "RELIEF",
						}, randD)
						emitPoliticalArticle({
							id = string.format("pol_dir_done_%s_%d", dirFac, math.floor(now)),
							category = "POLITICS",
							tier = fData.isMajor and "MAJOR" or "REGIONAL",
							factionName = dirFac,
							leaderName = leaderFull,
							headline = composed.headline,
							system = sysName,
							systemPath = sysPath,
							timestamp = now,
							bureau = composed.bureau,
							summary = composed.summary,
							body = composed.body,
							urgent = false,
						})
					else
						emitPoliticalArticle({
							id = string.format("pol_dir_done_%s_%d", dirFac, math.floor(now)),
							category = "POLITICS",
							tier = fData.isMajor and "MAJOR" or "REGIONAL",
							factionName = dirFac,
							leaderName = leaderFull,
							headline = string.format("CHARTER DELIVERED: %s COMPLETES %s IN %s",
								string.upper(dirFac), string.upper(dir.name or "CHARTER"), string.upper(proj.targetName or "FRONTIER")),
							system = sysName,
							systemPath = sysPath,
							timestamp = now,
							bureau = "InterCast Political Desk",
							summary = string.format("%s fulfilled its %s mandate with the commissioning of %s.",
								leaderFull, dir.name or "directive", proj.stationName or "new station"),
							body = string.format("Supply pressures eased following the completion of %s in %s, lifting public confidence in %s.",
								proj.stationName or "the new facility", proj.targetName or "the frontier", dirFac),
							urgent = false,
						})
					end
					break
				end
			end
		end
	end
	if proj.targetPath and proj.targetPath.x ~= nil then
		local sysKey = string.format("%d,%d,%d,%d", proj.targetPath.x, proj.targetPath.y, proj.targetPath.z, proj.targetPath.i or 0)
		PoliticsEngine.ApplyStrainDelta(sysKey, relief, now, { sysName = proj.targetName, factionName = proj.factionName })
	end
end

function PoliticsEngine.OnDirectiveProjectProgress(proj, now)
	if not proj or not proj.directiveId then return end
	now = now or (Game and Game.time) or 0
	local dirFac = proj.directiveFaction or proj.parentFaction or proj.factionName
	local fData = dirFac and state.factions[dirFac]
	if not fData then return end
	ensureFactionPhase2Fields(fData)
	for _, dir in ipairs(fData.directives) do
		if dir.projectId == proj.id or dir.id == proj.directiveId then
			if proj.status == "CONVOY_TRANSIT" then
				dir.status = "IN_PROGRESS"
			elseif proj.status == "STAGING" then
				dir.status = "STAGING"
			end
			break
		end
	end
end

-- M4c: Staging speed modifier combining leader traits + Duplicitous covert sabotage stall
function PoliticsEngine.GetProjectStagingModifier(proj)
	if not proj then return 1.0 end
	local dirFac = proj.directiveFaction or proj.parentFaction or proj.factionName
	local fData = dirFac and state.factions[dirFac]
	if not fData or not fData.leader then return 1.0 end
	ensureFactionPhase2Fields(fData)

	local mult = 1.0
	local tInfo = PoliticalNames.GetTraitInfo(fData.leader)
	for _, s in ipairs(tInfo.strengths or {}) do
		if s.mods and s.mods.stagingSpeed then
			mult = mult + s.mods.stagingSpeed
		end
	end
	if tInfo.flaw and tInfo.flaw.mods and tInfo.flaw.mods.stagingSpeed then
		mult = mult + tInfo.flaw.mods.stagingSpeed
	end

	-- M4c Covert Sabotage: Duplicitous leaders quietly stall aligned staging depots
	if fData.sabotageState and fData.sabotageState.active then
		local cat = string.upper(tostring(proj.category or ""))
		if fData.leader.hiddenMotive == 1 and (cat == "FUEL" or string.find(cat, "REFIN")) then
			mult = mult * 0.35
		elseif fData.leader.hiddenMotive == 4 then
			mult = mult * 0.50
		end
	end
	return math.max(0.20, math.min(1.60, mult))
end

-- M4a: 7-Day Policy Grace Period & Grandfathering
local function pushStationCommsNotice(factionName, msg, isImportant, dedupKey)
	if not msg then return end
	if dedupKey then
		state.announcedCommsIds = state.announcedCommsIds or {}
		if state.announcedCommsIds[dedupKey] then return end
		state.announcedCommsIds[dedupKey] = true
		local count = 0
		for _ in pairs(state.announcedCommsIds) do count = count + 1 end
		if count > 80 then
			state.announcedCommsIds = { [dedupKey] = true }
		end
	end
	if Game and Game.player and Game.player.GetDockedWith then
		local st = Game.player:GetDockedWith()
		if st and Game.system and Game.system.faction and Game.system.faction.name == factionName then
			local cm = getComms()
			if cm then
				if isImportant and cm.ImportantMessage then
					pcall(cm.ImportantMessage, msg, factionName .. " Civic Authority")
				elseif cm.Message then
					pcall(cm.Message, msg, factionName .. " Civic Authority")
				end
			end
		end
	end
end

function PoliticsEngine.SchedulePolicyChange(factionName, policyKind, payload, now)
	now = now or (Game and Game.time) or 0
	local fData = state.factions[factionName]
	if not fData then return nil end
	ensureFactionPhase2Fields(fData)

	local effectiveAt = now + POLICY_GRACE_DAYS * SECONDS_PER_DAY
	local entry = {
		id = string.format("polchg_%s_%d_%d", factionName, math.floor(now), state.nextEventSeq or 1),
		kind = policyKind,
		payload = payload or {},
		announcedAt = now,
		effectiveAt = effectiveAt,
		reason = (payload and payload.reason) or policyKind,
	}
	table.insert(fData.pendingPolicies, entry)
	while #fData.pendingPolicies > 10 do
		table.remove(fData.pendingPolicies, 1)
	end
	scheduleEvent(effectiveAt, "POLICY_EFFECTIVE", factionName, entry)

	local summaryMsg = string.format("7-Day Policy Notice (%s): %s takes effect in %d days. Active licences & missions remain grandfathered.",
		factionName, tostring(entry.reason), POLICY_GRACE_DAYS)
	emitPoliticalArticle({
		id = "pol_grace_" .. entry.id,
		category = "POLITICS",
		tier = fData.isMajor and "MAJOR" or "REGIONAL",
		factionName = factionName,
		headline = string.format("POLICY GRACE NOTICE IN %s: %s", string.upper(factionName), string.upper(tostring(entry.reason))),
		system = factionName,
		timestamp = now,
		bureau = "InterCast Regulatory Desk",
		summary = summaryMsg,
		body = string.format("%s authorities issued a mandatory 7-day advance notice for %s. Existing Bounty Hunter Licences, Deputy Charters, and active BBS contracts are grandfathered through completion.",
			factionName, tostring(entry.reason)),
		urgent = false,
	})
	pushStationCommsNotice(factionName, summaryMsg, false, "grace_" .. entry.id)
	return entry
end

function PoliticsEngine._ApplyPendingPolicy(fData, entry, now)
	if not fData or not entry then return end
	ensureFactionPhase2Fields(fData)
	local p = entry.payload or {}
	local ap = fData.activePolicy

	if entry.kind == "TAX_SHIFT" then
		ap.taxDelta = math.max(-0.04, math.min(0.06, (ap.taxDelta or 0) + (p.taxDelta or 0)))
	elseif entry.kind == "PRICE_SUBSIDY" then
		if p.axis == "fuel" then
			ap.fuelPriceMult = math.max(0.75, math.min(1.25, p.mult or 0.90))
		elseif p.axis == "food" then
			ap.foodPriceMult = math.max(0.75, math.min(1.25, p.mult or 0.90))
		end
	elseif entry.kind == "CONTRABAND_MODE" then
		ap.contrabandMode = p.mode or "NORMAL"
		if p.taxDelta then
			ap.taxDelta = math.max(-0.04, math.min(0.06, (ap.taxDelta or 0) + p.taxDelta))
		end
		if ap.contrabandMode == "STRICT" then
			ap.extraIllegal["hand_weapons"] = now
			ap.extraIllegal["liquor"] = now
			ap.loosened = {}
		elseif ap.contrabandMode == "LOOSE" then
			ap.extraIllegal = {}
			ap.loosened["liquor"] = true
			ap.loosened["narcotics"] = true
		else
			ap.extraIllegal = {}
			ap.loosened = {}
		end
	elseif entry.kind == "PROMISE_PACKAGE" then
		applyPromisePolicyToActive(ap, p.promiseId, p.scale or 1.0, now)
	elseif entry.kind == "PROMISE_REVERT" then
		revertPromisePolicyFromActive(ap)
	end

	for i = #fData.pendingPolicies, 1, -1 do
		if fData.pendingPolicies[i].id == entry.id then
			table.remove(fData.pendingPolicies, i)
			break
		end
	end
end

function PoliticsEngine.GetFactionTaxDelta(factionName)
	local fData = factionName and state.factions[factionName]
	if not fData or not fData.activePolicy then return 0 end
	return fData.activePolicy.taxDelta or 0
end

function PoliticsEngine.GetDockingFeeMultiplier(factionName)
	local fData = factionName and state.factions[factionName]
	if not fData or not fData.activePolicy then return 1.0 end
	return fData.activePolicy.dockingFeeMult or 1.0
end

function PoliticsEngine.GetBountyMultiplier(factionName)
	local fData = factionName and state.factions[factionName]
	if not fData or not fData.activePolicy then return 1.0 end
	return fData.activePolicy.bountyMult or 1.0
end

function PoliticsEngine.GetPendingPolicies(factionName)
	local fData = factionName and state.factions[factionName]
	if not fData then return {} end
	ensureFactionPhase2Fields(fData)
	local now = (Game and Game.time) or state.lastSimulationTime or 0
	local out = {}
	for _, entry in ipairs(fData.pendingPolicies) do
		if (entry.effectiveAt or 0) > now then
			table.insert(out, {
				id = entry.id,
				kind = entry.kind,
				reason = entry.reason,
				daysLeft = math.max(1, math.ceil((entry.effectiveAt - now) / SECONDS_PER_DAY)),
				effectiveAt = entry.effectiveAt,
				payload = entry.payload,
			})
		end
	end
	return out
end

function PoliticsEngine.GetCommodityPolicyMultiplier(systemName, factionName, commodityId, isBuy)
	if not factionName or not commodityId then return 1.0 end
	local fData = state.factions[factionName]
	if not fData then return 1.0 end
	ensureFactionPhase2Fields(fData)
	local mult = 1.0
	local axis = PoliticsModel.COMMODITY_STRAIN_AXIS[commodityId]
	if axis == "fuel" then
		mult = mult * (fData.activePolicy.fuelPriceMult or 1.0)
		-- M4c Duplicitous Energy Cartel markup (raises fuel prices behind pro-energy rhetoric)
		if fData.sabotageState and fData.sabotageState.active and (fData.sabotageState.priceMarkup or 0) > 0 then
			mult = mult * (1.0 + fData.sabotageState.priceMarkup)
		end
	elseif axis == "food" then
		mult = mult * (fData.activePolicy.foodPriceMult or 1.0)
	elseif axis == "ind" then
		mult = mult * (fData.activePolicy.indPriceMult or 1.0)
	elseif commodityId == "medicines" or commodityId == "air_processors" then
		mult = mult * (fData.activePolicy.medPriceMult or 1.0)
	end
	return mult
end

function PoliticsEngine.GetContrabandPolicy(factionName)
	local fData = factionName and state.factions[factionName]
	if not fData then
		return { mode = "NORMAL", scanChanceMult = 1.0, extraIllegal = {}, loosened = {}, pending = {} }
	end
	ensureFactionPhase2Fields(fData)
	local ap = fData.activePolicy
	local mode = ap.contrabandMode or "NORMAL"
	local scanMult = (mode == "STRICT" and 1.35) or (mode == "LOOSE" and 0.65) or 1.0
	return {
		mode = mode,
		scanChanceMult = scanMult,
		extraIllegal = ap.extraIllegal or {},
		loosened = ap.loosened or {},
		pending = PoliticsEngine.GetPendingPolicies(factionName),
	}
end

function PoliticsEngine.GetCartographyBountyBonus(factionName, rec, payout)
	local fData = factionName and state.factions[factionName]
	if not fData or not fData.activePolicy or not fData.activePolicy.cartographyBonus then
		return 0, nil, nil
	end
	local cb = fData.activePolicy.cartographyBonus
	local now = (Game and Game.time) or 0
	if cb.expiresAt and now > cb.expiresAt then
		fData.activePolicy.cartographyBonus = nil
		return 0, nil, nil
	end
	local basePay = (payout and payout.totalPay) or 0
	if basePay <= 0 then return 0, nil, nil end

	local matched = false
	for _, b in ipairs((payout and payout.bodies) or {}) do
		local bt = string.upper(tostring(b.bodyType or ""))
		if cb.target == "HABITABLE" and (string.find(bt, "TERRESTRIAL") or string.find(bt, "WATER")) then
			matched = true
			break
		elseif cb.target == "EXOTIC" and (string.find(bt, "STAR") or string.find(bt, "BLACK") or string.find(bt, "NEUTRON")) then
			matched = true
			break
		end
	end
	if not matched then return 0, nil, nil end
	local bonus = math.floor(basePay * (cb.bonusPct or 0.35))
	return bonus, cb.label or "State Cartography Charter", cb.directiveId
end

function PoliticsEngine.OnCartographyCharterMatch(factionName, prospect, now)
	if not factionName or not prospect then return end
	now = now or (Game and Game.time) or 0
	local fData = state.factions[factionName]
	if not fData then return end
	ensureFactionPhase2Fields(fData)
	PoliticsEngine.RecordPlayerActionInfluence(factionName, "CARTOGRAPHY", 15, now)
	for _, dir in ipairs(fData.directives) do
		if dir.status == "SURVEYING" and (dir.id == "HABITABLE_COLONY_CHARTER" or dir.id == "DEEP_FRONTIER_SCIENCE") then
			dir.status = "STAGING"
			dir.targetName = prospect.systemName or dir.targetName
			break
		end
	end
end

-- M4a & M4b: Propose & Execute Executive Directives
function PoliticsEngine.ProposeDirective(factionName, directiveId, now, opts)
	opts = opts or {}
	now = now or (Game and Game.time) or 0
	ensureInitialized(now)
	local fData = state.factions[factionName]
	if not fData or not fData.leader then
		return { ok = false, reason = "NO_FACTION" }
	end
	ensureFactionPhase2Fields(fData)

	local def = PoliticsModel.DIRECTIVE_DEFS and PoliticsModel.DIRECTIVE_DEFS[directiveId]
	if not def then
		return { ok = false, reason = "UNKNOWN_DIRECTIVE" }
	end

	local maxConcurrent = fData.isMajor and 2 or 1
	local activeCount = 0
	for _, d in ipairs(fData.directives) do
		if d.status == "SURVEYING" or d.status == "STAGING" or d.status == "IN_PROGRESS" then
			activeCount = activeCount + 1
		end
	end
	if not opts.force and activeCount >= maxConcurrent then
		return { ok = false, reason = "CONCURRENCY_CAP" }
	end
	if not opts.force and now < (fData.directiveCooldownUntil or 0) then
		return { ok = false, reason = "COOLDOWN" }
	end

	local strain = fData.homeworldKey and PoliticsEngine.GetSystemStrain(fData.homeworldKey, now, fData.homeworldMeta) or { fuel = 20, food = 20, ind = 20, civil = 20 }
	local tInfo = PoliticalNames.GetTraitInfo(fData.leader)
	local whipBonus = 8
	for _, s in ipairs(tInfo.strengths or {}) do
		if s.mods and s.mods.whipBonus then whipBonus = whipBonus + s.mods.whipBonus end
	end
	if tInfo.flaw and tInfo.flaw.mods then
		if tInfo.flaw.mods.whipBonus then whipBonus = whipBonus + tInfo.flaw.mods.whipBonus end
		if tInfo.flaw.mods.whipPenalty then whipBonus = whipBonus - tInfo.flaw.mods.whipPenalty end
	end

	local lobbyMod = 0
	local lEntry = fData.lobbyingMods and fData.lobbyingMods[def.axis]
	if lEntry and (lEntry.expiresAt or 0) > now then
		lobbyMod = lEntry.mod or 0
	end

	local strainUrgency = ((strain[def.axis] or 20) - 25) * 0.45
	local vote = PoliticsModel.EvaluateInstitutionalVote(fData.govModel, fData.inst, fData.rulingPartyId, {
		autonomyTarget = def.autonomyTarget,
		orderTarget = def.orderTarget,
		strainUrgency = strainUrgency,
		leaderWhipBonus = whipBonus,
		scandalPenalty = (fData.scandalPenalty or 0) * 0.4,
		lobbyingModifier = lobbyMod,
		isConfidenceVote = def.isConfidence == true,
		roiScore = (fData.govModel == "CORPORATE") and (def.kind == "EXPANSION" and 10 or 4) or nil,
	})

	local dirRecord = {
		uid = string.format("dir_%s_%d_%d", factionName, math.floor(now), state.nextEventSeq or 1),
		id = def.id,
		name = def.name,
		kind = def.kind,
		category = def.category,
		axis = def.axis,
		proposedAt = now,
		status = "SURVEYING",
		targetName = nil,
		projectId = nil,
	}

	if not vote.passed and not opts.force then
		dirRecord.status = "BLOCKED"
		table.insert(fData.directives, 1, dirRecord)
		while #fData.directives > 8 do table.remove(fData.directives) end
		fData.reportCard.blocked = (fData.reportCard.blocked or 0) + 1
		fData.directiveCooldownUntil = now + 20 * SECONDS_PER_DAY

		local leaderFull = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC")
		local icw = getInterCastWriter()
		local sysName, sysPath = getFactionSystemAnchor(fData)
		if icw and icw.Compose then
			local randB = PoliticalNames.NewRand("DIRBLK:" .. factionName .. ":" .. tostring(math.floor(now)))
			local composed = icw.Compose({
				topic = "DIRECTIVE_LIFECYCLE",
				stage = "BLOCKED",
				tier = fData.isMajor and "MAJOR" or "REGIONAL",
				govModel = fData.govModel,
				factionName = factionName,
				systemName = sysName,
				leaderName = leaderFull,
				directiveName = def.name,
				dominantBloc = "URBAN",
				emotion = "DISTRUST",
			}, randB)
			emitPoliticalArticle({
				id = "pol_dir_blk_" .. dirRecord.uid,
				category = "POLITICS",
				tier = fData.isMajor and "MAJOR" or "REGIONAL",
				factionName = factionName,
				leaderName = leaderFull,
				headline = composed.headline,
				system = sysName,
				systemPath = sysPath,
				timestamp = now,
				bureau = composed.bureau,
				summary = composed.summary,
				body = composed.body,
				urgent = false,
			})
		else
			emitPoliticalArticle({
				id = "pol_dir_blk_" .. dirRecord.uid,
				category = "POLITICS",
				tier = fData.isMajor and "MAJOR" or "REGIONAL",
				factionName = factionName,
				leaderName = leaderFull,
				headline = string.format("DIRECTIVE BLOCKED: %s DEFEATS %s", string.upper(factionName), string.upper(def.name)),
				system = sysName,
				systemPath = sysPath,
				timestamp = now,
				bureau = "InterCast Capitol Desk",
				summary = string.format("%s failed to secure institutional backing (%s).", def.name, vote.gridlock and "Senate Gridlock" or "Vote Failed"),
				body = string.format("Lawmakers in %s rejected %s proposed by %s.",
					factionName, def.name, leaderFull),
				urgent = false,
			})
		end

		if vote.snapElection then
			PoliticsEngine.TriggerParliamentaryWalkoutCheck(factionName, now, "confidence_vote_lost")
		end
		return { ok = false, reason = "VOTE_FAILED", directive = dirRecord, vote = vote }
	end

	-- Directive passed institutional gatekeeping
	fData.directiveCooldownUntil = now + (def.cooldownDays or 50) * SECONDS_PER_DAY
	local mg = getMacroEngine()
	local se = getStockExchange()

	if def.kind == "EXPANSION" then
		-- M4a: Check Cartography bounty setup
		if def.cartoTarget and def.cartoBonus then
			fData.activePolicy.cartographyBonus = {
				target = def.cartoTarget,
				bonusPct = def.cartoBonus,
				label = def.name .. " Finder's Bounty",
				directiveId = def.id,
				expiresAt = now + 180 * SECONDS_PER_DAY,
			}
		end
		local res = (mg and mg.LaunchDirectiveExpansion) and mg.LaunchDirectiveExpansion(factionName, def.category, {
			now = now,
			distant = def.distant == true,
			directiveId = def.id,
			stagingSpeedMult = 1.0,
		}) or { ok = false, reason = "NO_MACRO" }

		if res.ok and res.project then
			dirRecord.status = "STAGING"
			dirRecord.projectId = res.project.id
			dirRecord.targetName = res.project.targetName
		else
			dirRecord.status = "SURVEYING"
		end

		if def.id == "FUEL_EXTRACTION_CHARTER" then
			PoliticsEngine.SchedulePolicyChange(factionName, "PRICE_SUBSIDY", { axis = "fuel", mult = 0.90, reason = "Fuel Haulage Subsidy" }, now)
			if se and se.ApplyNewsShock then pcall(se.ApplyNewsShock, "SIRIUS", 0.02, 0.003, 48, def.name) end
		elseif def.id == "HABITABLE_COLONY_CHARTER" then
			PoliticsEngine.SchedulePolicyChange(factionName, "PRICE_SUBSIDY", { axis = "food", mult = 0.90, reason = "Colonial Food Relief" }, now)
			if se and se.ApplyNewsShock then pcall(se.ApplyNewsShock, "AGRICORE", 0.02, 0.003, 48, def.name) end
		elseif def.id == "MINING_FRONTIER_PUSH" then
			if se and se.ApplyNewsShock then pcall(se.ApplyNewsShock, "SIRIUS", 0.025, 0.003, 48, def.name) end
		end
	elseif def.id == "TERRITORIAL_TAKEOVER" then
		local mode = (fData.platformId == "FREE_PORT_DEREGULATION" or fData.platformId == "DEEP_FRONTIER_SCIENCE") and "DIPLOMATIC" or "HOSTILE"
		local res = (mg and mg.TriggerDirectiveTakeover) and mg.TriggerDirectiveTakeover(factionName, mode, now) or { ok = false }
		if res.ok then
			dirRecord.targetName = res.targetName
			dirRecord.campaignId = res.campaignId
			dirRecord.status = (res.mode == "DIPLOMATIC") and "DELIVERED" or "IN_PROGRESS"
			if dirRecord.status == "DELIVERED" then
				fData.reportCard.delivered = (fData.reportCard.delivered or 0) + 1
			end
		else
			dirRecord.status = "FAILED"
			fData.reportCard.failed = (fData.reportCard.failed or 0) + 1
		end
	elseif def.id == "WAR_OF_CHOICE" then
		-- Pick a rival Major Power or neighboring faction
		local targetFac = nil
		for otherName, otherData in pairs(state.factions) do
			if otherName ~= factionName and otherData.isMajor then
				targetFac = otherName
				break
			end
		end
		if targetFac and mg and mg.IssueDiplomaticUltimatum and mg.TriggerWarOfChoice then
			mg.IssueDiplomaticUltimatum(factionName, targetFac, nil, now)
			dirRecord.targetName = targetFac
			dirRecord.status = "IN_PROGRESS"
			scheduleEvent(now + 30 * SECONDS_PER_DAY, "ULTIMATUM_EXPIRY", factionName, { targetFaction = targetFac, directiveUid = dirRecord.uid })
		else
			dirRecord.status = "FAILED"
			fData.reportCard.failed = (fData.reportCard.failed or 0) + 1
		end
	elseif def.id == "WAR_SURGE" then
		-- M4c War Profiteer check: if leader is true believer or profiteer, push war surge
		local res = (mg and mg.ApplyWarSurge) and mg.ApplyWarSurge(factionName, nil, now) or { ok = false }
		if res.ok then
			dirRecord.status = "IN_PROGRESS"
			dirRecord.campaignId = res.campaignId
			dirRecord.targetName = res.campaignName
			PoliticsEngine.SchedulePolicyChange(factionName, "TAX_SHIFT", { taxDelta = 0.025, reason = "Emergency War Levy" }, now)
			PoliticsEngine.SchedulePolicyChange(factionName, "CONTRABAND_MODE", { mode = "STRICT", reason = "Wartime Contraband Order" }, now)
			if se and se.ApplyNewsShock then pcall(se.ApplyNewsShock, "COREDYN", 0.035, 0.005, 72, "War Surge: " .. factionName) end
		else
			dirRecord.status = "FAILED"
			fData.reportCard.failed = (fData.reportCard.failed or 0) + 1
		end
	elseif def.id == "PEACE_SUMMIT" then
		-- M4c: Duplicitous War Profiteer quietly blocks peace summits!
		if PoliticalNames.GetSincerityTier(fData.leader) == "DUPLICITOUS" and fData.leader.hiddenMotive == 2 then
			dirRecord.status = "BLOCKED"
			fData.reportCard.blocked = (fData.reportCard.blocked or 0) + 1
			PoliticsEngine.RecordOfficialAction(factionName, "defense", -1, true, now)
		else
			local res = (mg and mg.TriggerPeaceSummit) and mg.TriggerPeaceSummit(factionName, nil, now) or { ok = false }
			if res.ok then
				dirRecord.status = "DELIVERED"
				dirRecord.targetName = res.campaignName
				fData.reportCard.delivered = (fData.reportCard.delivered or 0) + 1
			else
				dirRecord.status = "FAILED"
				fData.reportCard.failed = (fData.reportCard.failed or 0) + 1
			end
		end
	end

	table.insert(fData.directives, 1, dirRecord)
	while #fData.directives > 8 do table.remove(fData.directives) end

	local leaderFull = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC")
	local icw = getInterCastWriter()
	local sysName, sysPath = getFactionSystemAnchor(fData)
	if icw and icw.Compose then
		local randS = PoliticalNames.NewRand("DIRSTART:" .. factionName .. ":" .. tostring(math.floor(now)))
		local composed = icw.Compose({
			topic = "DIRECTIVE_LIFECYCLE",
			stage = "LAUNCHED",
			tier = fData.isMajor and "MAJOR" or "REGIONAL",
			govModel = fData.govModel,
			factionName = factionName,
			systemName = sysName,
			targetName = dirRecord.targetName or sysName,
			leaderName = leaderFull,
			directiveName = def.name,
			urgent = (def.kind == "WAR"),
			dominantBloc = (def.axis == "fuel" or def.axis == "ind") and "MINERS" or ((def.axis == "defense") and "MILITARY" or "FRONTIER"),
			emotion = (def.kind == "WAR") and "ANXIETY" or "DEFAULT",
		}, randS)
		emitPoliticalArticle({
			id = "pol_dir_start_" .. dirRecord.uid,
			category = "POLITICS",
			tier = fData.isMajor and "MAJOR" or "REGIONAL",
			factionName = factionName,
			leaderName = leaderFull,
			headline = composed.headline,
			system = sysName,
			systemPath = sysPath,
			timestamp = now,
			bureau = composed.bureau,
			summary = composed.summary,
			body = composed.body,
			urgent = (def.kind == "WAR"),
		})
	else
		emitPoliticalArticle({
			id = "pol_dir_start_" .. dirRecord.uid,
			category = "POLITICS",
			tier = fData.isMajor and "MAJOR" or "REGIONAL",
			factionName = factionName,
			leaderName = leaderFull,
			headline = string.format("EXECUTIVE DIRECTIVE: %s LAUNCHES %s", string.upper(factionName), string.upper(def.name)),
			system = sysName,
			systemPath = sysPath,
			timestamp = now,
			bureau = "InterCast Political Desk",
			summary = string.format("%s authorized %s.", leaderFull, def.name),
			body = string.format("%s in %s is now underway. %s", def.name, factionName, def.summary),
			urgent = (def.kind == "WAR"),
		})
	end

	return { ok = (dirRecord.status ~= "FAILED" and dirRecord.status ~= "BLOCKED"), directive = dirRecord }
end

function PoliticsEngine._HandleUltimatumExpiry(fData, payload, now)
	if not fData or not payload or not payload.targetFaction then return end
	local mg = getMacroEngine()
	local res = (mg and mg.TriggerWarOfChoice) and mg.TriggerWarOfChoice(fData.name, payload.targetFaction, now) or { ok = false }
	for _, d in ipairs(fData.directives or {}) do
		if d.uid == payload.directiveUid then
			if res.ok then
				d.campaignId = res.campaignId
				d.targetName = res.targetName or d.targetName
				d.status = "IN_PROGRESS"
			else
				d.status = "FAILED"
				fData.reportCard.failed = (fData.reportCard.failed or 0) + 1
			end
			break
		end
	end
end

-- M4b: Reactive Defense & Campaign Lifecycle Hooks
function PoliticsEngine.OnExternalAttack(defenderFaction, attackerFaction, systemName, now)
	now = now or (Game and Game.time) or 0
	local fData = state.factions[defenderFaction]
	if not fData then return end
	ensureFactionPhase2Fields(fData)

	if fData.govModel == "FEDERAL_REPUBLIC" then
		if fData.homeworldKey then
			PoliticsEngine.ApplyOpinionShock(fData.homeworldKey, 12, 0, now, fData.homeworldMeta) -- Rally 'Round the Flag
		end
	elseif fData.govModel == "PARLIAMENTARY" and fData.inst and fData.inst.coalition then
		-- Form temporary National Unity Coalition
		local parties = PoliticsModel.PARTIES_BY_MODEL.PARLIAMENTARY
		local inCoal = {}
		for _, cid in ipairs(fData.inst.coalition) do inCoal[cid] = true end
		for pid = 1, #parties do
			if not inCoal[pid] then
				table.insert(fData.inst.coalition, pid)
				break
			end
		end
	elseif fData.govModel == "CORPORATE" then
		-- Evaluate ROI: if low-value rim system, consider Peace Summit
		local rand = PoliticalNames.NewRand("ROI:" .. defenderFaction .. ":" .. tostring(math.floor(now)))
		if rand:Number(0, 1) < 0.30 then
			PoliticsEngine.ProposeDirective(defenderFaction, "PEACE_SUMMIT", now, { force = true })
		end
	elseif (fData.govModel == "MILITARY_JUNTA" or fData.govModel == "MONARCHY") and fData.inst then
		if fData.inst.keys then
			fData.inst.keys.military = math.min(98, (fData.inst.keys.military or 70) + 5)
		end
	end
end

function PoliticsEngine.OnCampaignStarted(camp, now)
	if not camp then return end
	if camp.factionName and camp.opponentFaction then
		PoliticsEngine.OnExternalAttack(camp.factionName, camp.opponentFaction, camp.contestedSystem, now)
	end
end

function PoliticsEngine.OnCampaignConcluded(camp, outcome, now)
	if not camp then return end
	now = now or (Game and Game.time) or 0
	for _, fName in ipairs({ camp.factionName, camp.opponentFaction }) do
		local fData = fName and state.factions[fName]
		if fData then
			ensureFactionPhase2Fields(fData)
			local isWinner = (fName == camp.factionName and outcome == "VICTORY") or (fName == camp.opponentFaction and outcome == "DEFEAT")
			local isLoser  = (fName == camp.factionName and outcome == "DEFEAT")  or (fName == camp.opponentFaction and outcome == "VICTORY")
			for _, dir in ipairs(fData.directives) do
				if (dir.campaignId == camp.id or dir.kind == "WAR" or dir.id == "TERRITORIAL_TAKEOVER") and dir.status == "IN_PROGRESS" then
					if isWinner then
						dir.status = "DELIVERED"
						fData.reportCard.delivered = (fData.reportCard.delivered or 0) + 1
					else
						dir.status = "FAILED"
						fData.reportCard.failed = (fData.reportCard.failed or 0) + 1
					end
				end
			end
			if isWinner then
				PoliticsEngine.RecordPlayerActionInfluence(fName, "WAR_SUPPORT", 14, now)
			end
			if isLoser then
				if fData.govModel == "MILITARY_JUNTA" and fData.inst and fData.inst.keys then
					fData.inst.keys.military = math.max(5, fData.inst.keys.military - 18)
				elseif fData.govModel == "MONARCHY" and fData.inst then
					fData.inst.nobleLoyalty = math.max(10, (fData.inst.nobleLoyalty or 70) - 14)
				elseif fData.govModel == "PARLIAMENTARY" then
					PoliticsEngine.TriggerParliamentaryWalkoutCheck(fName, now, "war_defeat")
				end
			end
		end
	end
end

-- M4b & M6: Unified Leader Removal + Official Assassination + Major Unrest Gating
function PoliticsEngine.KillLeader(factionName, cause, opts, now)
	opts = opts or {}
	now = now or (Game and Game.time) or 0
	local fData = state.factions[factionName]
	if not fData or not fData.leader then return nil end
	ensureFactionPhase2Fields(fData)

	local curYear = getYearForTime(now)
	local oldLeader = fData.leader
	local oldName = PoliticalNames.GetFullTitleName(oldLeader, fData.govModel, "MAJOR_EXEC")
	local rand = PoliticalNames.NewRand("KILL:" .. factionName .. ":" .. tostring(math.floor(now)))
	local newLeader
	local newParty = fData.rulingPartyId

	if fData.govModel == "MONARCHY" and fData.heir then
		newLeader = fData.heir
		fData.heir = PoliticalNames.ResolveOfficial({
			seedKey = "HEIR:" .. factionName,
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
		newLeader = pickSuccessionCandidate(fData, newParty, curYear, nil, tostring(math.floor(now)))
	end

	local plat = PoliticsModel.GenerateDynamicPlatform(nil, fData.recentHistory, PoliticsModel.GetPartyDef(fData.govModel, newParty), rand)
	installNewLeader(fData, newLeader, newParty, plat, now, false)
	fData.fearMaskBrokenUntil = now + 90 * SECONDS_PER_DAY

	if cause == "ASSASSINATION" or cause == "NPC_ASSASSINATION" then
		fData.martialLawUntil = now + 45 * SECONDS_PER_DAY
		if fData.homeworldKey then
			PoliticsEngine.ApplyStrainDelta(fData.homeworldKey, { civil = 28 }, now, fData.homeworldMeta)
			PoliticsEngine.ApplyOpinionShock(fData.homeworldKey, -18, 60, now, fData.homeworldMeta)
		end
		local se = getStockExchange()
		if se and se.ApplyNewsShock then
			pcall(se.ApplyNewsShock, nil, -0.06, -0.008, 72, "Head of State Assassination: " .. factionName)
		end
	end

	local newName = PoliticalNames.GetFullTitleName(newLeader, fData.govModel, "MAJOR_EXEC")
	emitPoliticalArticle({
		id = string.format("pol_kill_%s_%d", factionName, math.floor(now)),
		category = "POLITICS",
		tier = fData.isMajor and "MAJOR" or "REGIONAL",
		factionName = factionName,
		leaderName = newName,
		headline = string.format("CRISIS IN %s: %s REMOVED (%s); %s ASSUMES OFFICE",
			string.upper(factionName), string.upper(oldName), string.upper(tostring(cause or "SUCCESSION")), string.upper(newName)),
		system = factionName,
		timestamp = now,
		bureau = "InterCast Security Desk",
		summary = string.format("%s of %s was removed (%s). %s has assumed caretaker leadership.",
			oldName, factionName, tostring(cause or "succession"), newName),
		body = string.format("Emergency constitutional protocols activated in %s following the removal of %s. Martial security advisories are in effect.",
			factionName, oldName),
		urgent = true,
	})

	if oldLeader and oldLeader.id then
		recordRemovedOfficial(fData, oldLeader.id, cause or "REMOVED", newLeader)
	end
	if fData.govModel == "PARLIAMENTARY" then
		openElectionWindow(fData, now, true, now + 21 * SECONDS_PER_DAY)
	end
	return newLeader
end

function PoliticsEngine.OnOfficialAssassinated(factionName, officialId, tier, killerKind, now)
	now = now or (Game and Game.time) or 0
	local fData = state.factions[factionName]
	if not fData then return false end
	ensureFactionPhase2Fields(fData)

	if tier == "MAJOR_EXEC" or (fData.leader and fData.leader.id == officialId) then
		PoliticsEngine.KillLeader(factionName, "ASSASSINATION", { killer = killerKind or "PLAYER" }, now)
		return true
	end

	-- Remove from candidatePool if present
	for i = #(fData.candidatePool or {}), 1, -1 do
		if fData.candidatePool[i].id == officialId then
			table.remove(fData.candidatePool, i)
			break
		end
	end

	if fData.homeworldKey then
		PoliticsEngine.ApplyStrainDelta(fData.homeworldKey, { civil = 22 }, now, fData.homeworldMeta)
		PoliticsEngine.ApplyOpinionShock(fData.homeworldKey, -10, 30, now, fData.homeworldMeta)
	end
	local se = getStockExchange()
	if se and se.ApplyNewsShock then
		pcall(se.ApplyNewsShock, nil, -0.02, -0.003, 48, "Political Assassination: " .. factionName)
	end
	emitPoliticalArticle({
		id = string.format("pol_assass_%s_%d", factionName, math.floor(now)),
		category = "POLITICS",
		tier = fData.isMajor and "MAJOR" or "REGIONAL",
		factionName = factionName,
		headline = string.format("POLITICAL ASSASSINATION IN %s: SENIOR OFFICIAL KILLED", string.upper(factionName)),
		system = factionName,
		timestamp = now,
		bureau = "InterCast Security Desk",
		summary = string.format("A senior %s political figure was assassinated aboard a diplomatic transit convoy.", factionName),
		body = string.format("Security forces in %s have launched a sector-wide manhunt following the targeted assassination of a senior official.", factionName),
		urgent = true,
	})
	recordRemovedOfficial(fData, officialId, "ASSASSINATION", nil)
	return true
end

function PoliticsEngine.IsMajorUnrestActive(factionName, now)
	now = now or (Game and Game.time) or 0
	local fData = state.factions[factionName]
	if not fData then return false end
	ensureFactionPhase2Fields(fData)
	if (fData.martialLawUntil or 0) > now then return true end
	if (fData.fearMaskBrokenUntil or 0) > now then return true end
	if fData.activeElection and fData.activeElection.isSnap then return true end
	local op = fData.homeworldKey and PoliticsEngine.GetSystemOpinion(fData.homeworldKey, now, nil, fData.homeworldMeta) or nil
	if op and (op.unrestRisk or 0) >= 62 then return true end
	if fData.govModel == "MILITARY_JUNTA" and fData.inst and fData.inst.keys then
		local avg = (fData.inst.keys.military + fData.inst.keys.security + fData.inst.keys.economic) / 3.0
		if avg < 45 then return true end
	end
	local mg = getMacroEngine()
	if mg and mg.GetActiveCrises then
		for _, c in ipairs(mg.GetActiveCrises() or {}) do
			if c.factionName == factionName and c.type == "INSURGENCY" then
				return true
			end
		end
	end
	return false
end

function PoliticsEngine.GetAssassinationCandidates(factionName, now)
	now = now or (Game and Game.time) or 0
	ensureInitialized(now)
	local fData = state.factions[factionName]
	if not fData then return {} end
	ensureFactionPhase2Fields(fData)

	local out = {}
	local majorUnrest = PoliticsEngine.IsMajorUnrestActive(factionName, now)
	if majorUnrest and fData.leader then
		table.insert(out, {
			officialId = fData.leader.id,
			factionName = factionName,
			tier = "MAJOR_EXEC",
			title = PoliticalNames.GetTitle(fData.govModel, "MAJOR_EXEC", fData.leader.g),
			fullName = PoliticalNames.FormatName(fData.leader),
			fullTitleName = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, "MAJOR_EXEC"),
			isHeadOfState = true,
			escortCount = 3,
			danger = 5,
		})
	end

	-- Standard high-tier targets (Senators/MPs, Promoted Officials, Candidates)
	for _, c in ipairs(fData.candidatePool or {}) do
		table.insert(out, {
			officialId = c.id,
			factionName = factionName,
			tier = "CANDIDATE",
			title = PoliticalNames.GetTitle(fData.govModel, "CANDIDATE", c.g),
			fullName = PoliticalNames.FormatName(c),
			fullTitleName = PoliticalNames.GetFullTitleName(c, fData.govModel, "CANDIDATE"),
			isHeadOfState = false,
			escortCount = 2,
			danger = 3,
		})
	end
	if #out == 0 or (not majorUnrest and #out < 2) then
		local legRec = PoliticalNames.ResolveOfficial({
			seedKey = "LEG:" .. factionName,
			bodyIndex = 0,
			officeSlot = "MAJOR_BODY",
			successionGen = fData.electionCount or 0,
			termStartYear = getYearForTime(now),
			govModel = fData.govModel,
			maxPartyId = 3,
		})
		table.insert(out, {
			officialId = legRec.id or (900000 + PoliticalNames.HashSeed(factionName) % 10000),
			factionName = factionName,
			tier = "MAJOR_BODY",
			title = PoliticalNames.GetTitle(fData.govModel, "MAJOR_BODY", legRec.g),
			fullName = PoliticalNames.FormatName(legRec),
			fullTitleName = PoliticalNames.GetFullTitleName(legRec, fData.govModel, "MAJOR_BODY"),
			isHeadOfState = false,
			escortCount = 2,
			danger = 3,
		})
	end
	return out
end

function PoliticsEngine.IsOfficialAlive(factionName, officialId)
	local fData = state.factions[factionName]
	if not fData or not officialId then return false end
	if fData.removedOfficialIds and fData.removedOfficialIds[officialId] then
		return false
	end
	if fData.leader and fData.leader.id == officialId then return true end
	for _, c in ipairs(fData.candidatePool or {}) do
		if c.id == officialId then return true end
	end
	return true
end

-- M5: Early/Mail-In Voting, Residency Eligibility, Donations & Lobbying
function PoliticsEngine.OpenVotingWindow(factionName, now)
	now = now or (Game and Game.time) or 0
	ensureInitialized(now)
	local fData = state.factions[factionName]
	if not fData then return nil end
	local closeAt = now + EARLY_VOTING_DAYS * SECONDS_PER_DAY
	local win = openElectionWindow(fData, now, false, closeAt)
	if win then
		fData.nextCycleAt = win.closesAt
		cancelFactionEvents(factionName, "ELECTION")
		scheduleEvent(win.closesAt, "ELECTION", factionName)
	end
	return win
end

function PoliticsEngine.CheckVotingEligibility(factionName, now)
	now = now or (Game and Game.time) or 0
	local fData = state.factions[factionName]
	if not fData then
		return { eligible = false, reason = "Unknown faction." }
	end
	ensureFactionPhase2Fields(fData)
	local gInfo = PoliticsModel.GOV_MODEL_INFO[fData.govModel]
	if not gInfo or not gInfo.hasElections then
		return { eligible = false, reason = string.format("%s does not hold citizen ballots.", gInfo and gInfo.label or "This government") }
	end
	if not fData.activeElection or (fData.activeElection.closesAt or 0) <= now then
		return { eligible = false, reason = "No Early / Mail-In Voting window is currently open." }
	end
	if fData.activeElection.playerVoted then
		return { eligible = false, reason = "Your early ballot has already been recorded for this election." }
	end

	local fr = getFactionRoles()
	local ta = getTaxAuthority()
	local cit = fr and fr.GetCitizenship and fr.GetCitizenship() or nil
	local res = ta and ta.GetResidencyInfo and ta.GetResidencyInfo() or nil

	if not cit or not cit.factionName then
		return { eligible = false, reason = string.format("Active citizenship in %s is required to vote.", factionName) }
	end
	local matchesFaction = (cit.factionName == factionName) or (fData.parentFaction and cit.factionName == fData.parentFaction)
	if not matchesFaction then
		return { eligible = false, reason = string.format("Citizenship is held in %s, not %s.", cit.factionName, factionName) }
	end
	if not res or not res.isResident or res.homeFaction ~= cit.factionName then
		return { eligible = false, reason = string.format("Active civil residency in %s is required.", cit.factionName) }
	end

	local reqSec = RESIDENCY_TENURE_DAYS * SECONDS_PER_DAY
	local citTenure = now - (cit.grantedAt or 0)
	local resTenure = now - (res.residencyTimestamp or 0)
	local activeBeforeWindow = ((cit.grantedAt or 0) <= 0 and (res.residencyTimestamp or 0) <= 0)
	if not activeBeforeWindow and (citTenure < reqSec or resTenure < reqSec) then
		local remSec = math.max(reqSec - citTenure, reqSec - resTenure)
		local remDays = math.max(1, math.ceil(remSec / SECONDS_PER_DAY))
		return {
			eligible = false,
			reason = string.format("90-day residency & citizenship tenure required (%d days remaining).", remDays),
			daysRemaining = remDays,
		}
	end

	return {
		eligible = true,
		reason = "Eligible to cast Early / Mail-In Ballot.",
		daysRemaining = math.max(1, math.ceil((fData.activeElection.closesAt - now) / SECONDS_PER_DAY)),
	}
end

function PoliticsEngine.CastPlayerBallot(factionName, partyId, refVotes, now)
	now = now or (Game and Game.time) or 0
	local elig = PoliticsEngine.CheckVotingEligibility(factionName, now)
	if not elig.eligible then
		return false, elig.reason
	end
	local fData = state.factions[factionName]
	fData.activeElection.playerVoted = true
	fData.activeElection.playerPartyId = partyId
	fData.activeElection.playerRefVotes = refVotes or {}
	return true, string.format("Sealed Early / Mail-In Ballot transmitted to %s Electoral Commission.", factionName)
end

function PoliticsEngine.MakeCampaignDonation(factionName, partyId, amount, now)
	now = now or (Game and Game.time) or 0
	amount = math.floor(tonumber(amount) or 0)
	if amount <= 0 then return false, "Invalid donation amount." end
	local fData = state.factions[factionName]
	if not fData then return false, "Unknown faction." end
	ensureFactionPhase2Fields(fData)
	if not fData.activeElection then
		return false, "Campaign donations are only accepted during an open election window."
	end
	local ps = getPlayerState()
	if not ps or ps.GetMoney() < amount then
		return false, "Insufficient credits for campaign contribution."
	end
	ps.AddMoney(-amount)
	fData.activeElection.donations = fData.activeElection.donations or {}
	fData.activeElection.donations[partyId] = (fData.activeElection.donations[partyId] or 0) + amount
	local pDef = PoliticsModel.GetPartyDef(fData.govModel, partyId)
	return true, string.format("Contributed %d Cr to %s campaign fund.", amount, pDef.name)
end

function PoliticsEngine.LobbyGoverningBody(factionName, axis, amount, isDarkMoney, now)
	now = now or (Game and Game.time) or 0
	amount = math.floor(tonumber(amount) or 0)
	if amount <= 0 then return false, "Invalid lobbying budget." end
	local fData = state.factions[factionName]
	if not fData or not fData.leader then return false, "Unknown faction." end
	ensureFactionPhase2Fields(fData)

	local ps = getPlayerState()
	if not ps or ps.GetMoney() < amount then
		return false, "Insufficient credits for lobbying."
	end
	ps.AddMoney(-amount)

	local sinc = PoliticalNames.GetSincerityTier(fData.leader)
	local receptivity = (sinc == "DUPLICITOUS" and 1.45) or (sinc == "PRAGMATIST" and 1.25) or 0.85
	local boost = math.min(18, (amount / 10000.0) * (isDarkMoney and 5.5 or 3.0) * receptivity)
	fData.lobbyingMods[axis] = {
		mod = math.min(24, ((fData.lobbyingMods[axis] and fData.lobbyingMods[axis].mod) or 0) + boost),
		expiresAt = now + 180 * SECONDS_PER_DAY,
	}
	PoliticsEngine.RecordStance(fData.leader.id, factionName, axis, 1, isDarkMoney and "DARK_LOBBY" or "LOBBY", getYearForTime(now))
	PoliticsEngine.RecordPlayerActionInfluence(factionName, "LOBBY", math.min(12, boost), now)

	local leaked = false
	if isDarkMoney then
		local gInfo = PoliticsModel.GOV_MODEL_INFO[fData.govModel] or PoliticsModel.GOV_MODEL_INFO.PARLIAMENTARY
		local rand = PoliticalNames.NewRand("DARKLOB:" .. factionName .. ":" .. tostring(math.floor(now)))
		local leakProb = 0.22 + 0.18 * (gInfo.freePressWeight or 0.5)
		if rand:Number(0, 1) < leakProb then
			leaked = true
			fData.scandalPenalty = math.min(45, (fData.scandalPenalty or 0) + 15)
			local fs = getFactionStanding()
			if fs and fs.Adjust then
				pcall(fs.Adjust, factionName, -12, "Dark-Money Scandal")
			end
			emitPoliticalArticle({
				id = string.format("pol_darklob_%s_%d", factionName, math.floor(now)),
				category = "POLITICS",
				tier = fData.isMajor and "MAJOR" or "REGIONAL",
				factionName = factionName,
				headline = string.format("DARK-MONEY SCANDAL: %s LOBBYING LEAK ROCKS %s", string.upper(axis), string.upper(factionName)),
				system = factionName,
				timestamp = now,
				bureau = "InterCast Investigative Desk",
				summary = string.format("Unregistered off-ledger %s lobbying funds traced to %s leadership.", axis, factionName),
				body = string.format("Leaked financial records exposed covert %s lobbying inside %s, triggering public backlash and a sharp drop in political trust.", axis, factionName),
				urgent = true,
			})
		end
	end

	if leaked then
		return true, string.format("Lobbying logged, but a DARK-MONEY LEAK hit InterCast! (-12 %s standing)", factionName), true
	end
	return true, string.format("%s lobbying on '%s' registered with %s.", isDarkMoney and "Covert" or "Registered", axis, factionName), false
end

local function formatPublicConfidence(govModel, reportedApproval, fearMasked)
	local app = math.floor((reportedApproval or 55) + 0.5)
	if govModel == "FEDERAL_REPUBLIC" or govModel == "PARLIAMENTARY" then
		return string.format("Public Approval Poll: %d%%", app), string.format("Poll %d%%", app)
	elseif govModel == "CORPORATE" then
		return string.format("Shareholder Sentiment: %d%%", app), string.format("Board %d%%", app)
	elseif govModel == "MILITARY_JUNTA" then
		local msg = (app >= 75) and "State Confidence Bulletin: Overwhelming Backing" or "State Confidence Bulletin: Stable Compliance"
		return msg, "State Media"
	elseif govModel == "MONARCHY" then
		local msg = (app >= 70) and "Royal Court Bulletin: Broad Public Acclaim" or "Royal Court Bulletin: Steady Loyalty"
		return msg, "Court Bulletin"
	elseif govModel == "TECHNOCRACY" then
		local idx = math.max(72, math.min(98, app))
		return string.format("Planning Directorate Index: %d%% Compliance", idx), "State Index"
	elseif govModel == "WARLORD" then
		return "No Public Polling", "No Polling"
	end
	return string.format("Public Confidence: %d%%", app), string.format("%d%%", app)
end

local function formatPublicCivicClimate(strain, op, govModel)
	strain = strain or {}
	op = op or {}
	local axes = {
		{ k = "fuel", v = tonumber(strain.fuel) or 20 },
		{ k = "food", v = tonumber(strain.food) or 20 },
		{ k = "ind",  v = tonumber(strain.ind)  or 20 },
		{ k = "civil", v = tonumber(strain.civil) or 20 },
	}
	table.sort(axes, function(a, b) return a.v > b.v end)
	local top = axes[1]
	local line = "Regional markets and port logistics remain broadly stable."
	if top.v >= 70 then
		if top.k == "fuel" then
			line = "Severe propellant shortages are straining regional depots and berth schedules."
		elseif top.k == "food" then
			line = "Acute food and water supply pressures are reported across outer habitats."
		elseif top.k == "ind" then
			line = "Heavy industrial bottlenecks are slowing yard throughput and freight corridors."
		else
			line = "Widespread dockside protests and civic agitation are disrupting commercial districts."
		end
	elseif top.v >= 45 then
		if top.k == "fuel" then
			line = "Fuel reserves are reported tight across regional starport depots."
		elseif top.k == "food" then
			line = "Agricultural and water imports face noticeable cost pressure."
		elseif top.k == "ind" then
			line = "Manufacturing and freight corridors are operating under noticeable strain."
		else
			line = "Heightened civic debate and labor restlessness are reported near major ports."
		end
	end
	if op.fearMasked and (govModel == "MILITARY_JUNTA" or govModel == "MONARCHY") then
		line = line .. " Official bulletins report calm, while independent haulers note heightened port patrols."
	end
	return line
end

local function formatArcStageBadge(arc)
	if not arc then return "" end
	local st = arc.stage or "PLEDGED"
	local br = arc.branch or "INIT"
	if st == "PLEDGED" then
		return "Announced"
	elseif st == "ENACTED" then
		return (br == "COMPROMISED") and "Compromise Enacted" or "Enacted"
	elseif st == "MID_TERM_FRICTION" then
		if br == "SUPPLY_RELIEF" then return "Gaining Momentum" end
		if br == "WHISTLEBLOWER_LEAK" then return "Under Scrutiny" end
		return "Facing Pushback"
	elseif st == "RESOLVED" then
		if br == "FULFILLED" then return "Delivered" end
		if br == "REPEALED" then return "Repealed" end
		if br == "BLOCKED" then return "Blocked" end
		return "Stalled"
	end
	return st
end

local function buildPilotLawSummary(fData, now)
	local ap = (fData and fData.activePolicy) or {}
	local taxPct = (ap.taxDelta or 0) * 100
	local dockMult = ap.dockingFeeMult or 1.0
	local bountyMult = ap.bountyMult or 1.0
	local contrabandMode = ap.contrabandMode or "NORMAL"

	local commList = {}
	local function addComm(label, mult)
		if mult and math.abs(mult - 1.0) >= 0.03 then
			local pct = math.floor((mult - 1.0) * 100 + 0.5)
			local tag = (pct < 0) and "Subsidy" or "Levy"
			table.insert(commList, string.format("%s %+d%% (%s)", label, pct, tag))
		end
	end
	addComm("Fuel", ap.fuelPriceMult)
	addComm("Food/Water", ap.foodPriceMult)
	addComm("Industrial", ap.indPriceMult)
	addComm("Medical", ap.medPriceMult)

	local parts = {}
	if math.abs(taxPct) >= 0.1 then
		table.insert(parts, string.format("Tax %+.1f%%", taxPct))
	end
	if math.abs(dockMult - 1.0) >= 0.05 then
		table.insert(parts, string.format("Docking %.1fx", dockMult))
	end
	if math.abs(bountyMult - 1.0) >= 0.05 then
		local bpct = math.floor((bountyMult - 1.0) * 100 + 0.5)
		table.insert(parts, string.format("Bounties %+d%%", bpct))
	end
	if contrabandMode ~= "NORMAL" then
		table.insert(parts, "Customs: " .. contrabandMode)
	end
	local compactLine = (#parts > 0) and table.concat(parts, " | ") or "Standard Tariffs & Port Fees"

	return {
		taxDeltaPct = taxPct,
		dockingFeeMult = dockMult,
		bountyMult = bountyMult,
		contrabandMode = contrabandMode,
		commodityPolicies = commList,
		compactLine = compactLine,
	}
end

-- M5: Rich UI snapshot (strictly hides hiddenMotive, integrity, and tiebreaker internals)
function PoliticsEngine.GetFactionFullStatus(factionName, sysOrPath)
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
	ensureFactionPhase2Fields(fData)

	local summary = PoliticsEngine.GetFactionDossierSummary(factionName)
	local tInfo = PoliticalNames.GetTraitInfo(fData.leader)
	local parties = PoliticsModel.PARTIES_BY_MODEL[fData.govModel] or PoliticsModel.PARTIES_BY_MODEL.PARLIAMENTARY
	local seatBreakdown = {}
	local coalSet = {}
	for _, cid in ipairs((fData.inst and fData.inst.coalition) or { fData.rulingPartyId or 1 }) do
		coalSet[cid] = true
	end
	for pid, pDef in ipairs(parties) do
		table.insert(seatBreakdown, {
			id = pid,
			name = pDef.name,
			focus = pDef.focus,
			seats = (fData.inst and fData.inst.seats and fData.inst.seats[pid]) or 0,
			inCoalition = coalSet[pid] == true,
		})
	end

	local targetSys = sysOrPath or fData.homeworldKey
	local strain = targetSys and PoliticsEngine.GetSystemStrain(targetSys, now, fData.homeworldMeta) or { fuel = 20, food = 20, ind = 20, civil = 20 }
	local op = targetSys and PoliticsEngine.GetSystemOpinion(targetSys, now, nil, fData.homeworldMeta) or {
		reportedApproval = 65, unrestRisk = 15, topIssue = "civil", blocs = {},
	}
	local fullConf, _ = formatPublicConfidence(fData.govModel, op.reportedApproval or 65, op.fearMasked)
	local civicClimate = formatPublicCivicClimate(strain, op, fData.govModel)
	local pilotLaw = buildPilotLawSummary(fData, now)
	local arcs = PoliticsEngine.GetActiveStoryArcs(factionName)
	local oppWatch = PoliticsEngine.GetOppositionWatch(factionName, now)
	local rivals = PoliticsEngine.GetFactionRivals(factionName)

	local activeElec = nil
	if fData.activeElection and (fData.activeElection.closesAt or 0) > now then
		local cands = {}
		for _, c in ipairs(fData.activeElection.candidates or {}) do
			table.insert(cands, {
				partyId = c.partyId,
				partyName = c.partyName,
				candidateName = PoliticalNames.GetFullTitleName(c.rec, fData.govModel, "CANDIDATE"),
				platformName = c.platform and c.platform.name or "Stability",
				platformSummary = c.platform and c.platform.summary or "",
			})
		end
		local donCopy = {}
		for k, v in pairs(fData.activeElection.donations or {}) do
			donCopy[k] = v
		end
		activeElec = {
			id = fData.activeElection.id,
			isSnap = fData.activeElection.isSnap == true,
			daysLeft = math.max(1, math.ceil((fData.activeElection.closesAt - now) / SECONDS_PER_DAY)),
			playerVoted = fData.activeElection.playerVoted == true,
			candidates = cands,
			referendums = fData.activeElection.referendums or {},
			donations = donCopy,
			eligibility = PoliticsEngine.CheckVotingEligibility(factionName, now),
		}
	end

	local activeLobbying = {}
	for ax, entry in pairs(fData.lobbyingMods or {}) do
		if entry and (entry.expiresAt or 0) > now and (entry.mod or 0) > 0 then
			table.insert(activeLobbying, {
				axis = ax,
				mod = entry.mod,
				daysLeft = math.max(1, math.ceil((entry.expiresAt - now) / SECONDS_PER_DAY)),
			})
		end
	end
	table.sort(activeLobbying, function(a, b) return a.axis < b.axis end)

	local lastElec = nil
	if fData.lastElection then
		lastElec = {
			isSnap = fData.lastElection.isSnap,
			winnerName = fData.lastElection.winnerName,
			winnerParty = fData.lastElection.winnerParty,
			platformName = fData.lastElection.platformName,
			baselineTurnout = fData.lastElection.baselineTurnout,
			actualTurnout = fData.lastElection.actualTurnout,
			activatedBlocs = fData.lastElection.activatedBlocs,
			referendums = fData.lastElection.referendums,
		}
	end

	local layers = {
		major = factionName,
		minor = (not fData.isMajor) and factionName or nil,
		systemRep = targetSys and PoliticsEngine.GetLocalOfficial(targetSys, 0, "SYSTEM_REP", now) or nil,
		planetCouncil = targetSys and PoliticsEngine.GetLocalOfficial(targetSys, 1, "PLANET_COUNCIL", now) or nil,
		portDirector = targetSys and PoliticsEngine.GetLocalOfficial(targetSys, 1, "PORT_DIRECTOR", now) or nil,
	}

	return {
		name = factionName,
		isMajor = fData.isMajor == true,
		parentFaction = fData.parentFaction,
		summary = summary,
		seats = seatBreakdown,
		inst = fData.inst,
		directives = fData.directives,
		activeArcs = arcs,
		oppositionWatch = oppWatch,
		rivals = rivals,
		pilotLaw = pilotLaw,
		publicConfidenceLine = fullConf,
		civicClimate = civicClimate,
		activePolicy = fData.activePolicy,
		pendingPolicies = PoliticsEngine.GetPendingPolicies(factionName),
		strain = strain,
		opinion = op,
		layers = layers,
		activeElection = activeElec,
		lastElection = lastElec,
		activeLobbying = activeLobbying,
		martialLaw = (fData.martialLawUntil or 0) > now,
	}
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

-- M3a: Read-only dossier summary for map-sector-view.lua (strictly hides hiddenMotive/integrity/meta)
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

	local strain = fData.homeworldKey and PoliticsEngine.GetSystemStrain(fData.homeworldKey, now, fData.homeworldMeta) or { fuel = 20, food = 20, ind = 20, civil = 20 }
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
	elseif fData.govModel == "CORPORATE" and fData.inst and fData.inst.seats then
		local rSeats = fData.inst.seats[fData.rulingPartyId] or 50
		instSummary = string.format("%s (%d/100 Board Votes)", partyDef.name, rSeats)
	elseif fData.govModel == "MILITARY_JUNTA" then
		instSummary = string.format("%s (High Command Council)", partyDef.name)
	elseif fData.govModel == "MONARCHY" then
		instSummary = string.format("%s (Privy Council & Great Houses)", partyDef.name)
	elseif fData.govModel == "TECHNOCRACY" then
		instSummary = string.format("%s (Central Directorate)", partyDef.name)
	elseif fData.govModel == "WARLORD" then
		instSummary = string.format("%s (Command Syndicate)", partyDef.name)
	end

	local unrestLabel = "Calm"
	if (op.unrestRisk or 0) >= 65 then
		unrestLabel = "Critical"
	elseif (op.unrestRisk or 0) >= 40 then
		unrestLabel = "Elevated"
	elseif (op.unrestRisk or 0) >= 22 then
		unrestLabel = "Restless"
	end

	local activeDirSummary = nil
	if fData.directives and #fData.directives > 0 then
		for _, d in ipairs(fData.directives) do
			if d.status == "SURVEYING" or d.status == "STAGING" or d.status == "IN_PROGRESS" then
				activeDirSummary = string.format("%s [%s]", d.name or d.id, d.status)
				break
			end
		end
	end
	local activePledgeSummary = nil
	local arcs = PoliticsEngine.GetActiveStoryArcs(factionName)
	if arcs and arcs[1] then
		activePledgeSummary = string.format("%s [%s]", arcs[1].promiseName or "Civic Initiative", formatArcStageBadge(arcs[1]))
	end

	local ballotOpenDays = nil
	if fData.activeElection and (fData.activeElection.closesAt or 0) > now then
		ballotOpenDays = math.max(1, math.ceil((fData.activeElection.closesAt - now) / SECONDS_PER_DAY))
	end

	local fullConf, shortConf = formatPublicConfidence(fData.govModel, op.reportedApproval or 55, op.fearMasked)
	local civicClimate = formatPublicCivicClimate(strain, op, fData.govModel)
	local pilotLaw = buildPilotLawSummary(fData, now)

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
		publicConfidenceLine = fullConf,
		publicConfidenceShort = shortConf,
		civicClimate = civicClimate,
		pilotLaw = pilotLaw,
		activePledgeSummary = activePledgeSummary,
		unrestLabel = unrestLabel,
		nextEventLabel = nextLabel,
		nextEventDays = nextDays,
		heirName = fData.heir and PoliticalNames.GetFullTitleName(fData.heir, fData.govModel, "HEIR") or nil,
		activeDirectiveSummary = activeDirSummary,
		ballotOpenDays = ballotOpenDays,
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

			local _, shortConf = formatPublicConfidence(fData.govModel, op.reportedApproval or 50, op.fearMasked)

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
				publicConfidenceShort = shortConf,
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

-- Return live faction/leader context for InterCastWriter (zero C++ GetStarSystem calls)
function PoliticsEngine.GetWireStoryContext(rand, now, preferMinor)
	now = now or (Game and Game.time) or state.lastSimulationTime or 0
	ensureInitialized(now)
	local pool = {}
	for fName, fData in pairs(state.factions) do
		if fData and fData.leader then
			if preferMinor == true then
				if not fData.isMajor then table.insert(pool, fName) end
			elseif preferMinor == false then
				if fData.isMajor then table.insert(pool, fName) end
			else
				table.insert(pool, fName)
			end
		end
	end
	if #pool == 0 then
		for fName, fData in pairs(state.factions) do
			if fData and fData.leader then table.insert(pool, fName) end
		end
	end
	if #pool == 0 then return nil end
	table.sort(pool)
	local fName = pool[(rand and rand.Integer) and rand:Integer(1, #pool) or math.random(1, #pool)]
	local fData = state.factions[fName]
	local sysName, sysPath = getFactionSystemAnchor(fData)
	local op = fData.homeworldKey and PoliticsEngine.GetSystemOpinion(fData.homeworldKey, now, nil, fData.homeworldMeta) or {
		reportedApproval = 60,
		unrestRisk = 20,
		topIssue = "civil",
		dominantBloc = "URBAN",
		fearMasked = false,
	}
	local issueMap = { fuel = "propellant prices", food = "food and water costs", ind = "industrial bottlenecks", civil = "public security and taxes" }
	local emotion = "DEFAULT"
	if (op.unrestRisk or 0) >= 55 or (fData.scandalPenalty or 0) >= 20 then
		emotion = "ANGER"
	elseif (op.unrestRisk or 0) >= 35 or (fData.scandalPenalty or 0) >= 10 then
		emotion = "DISTRUST"
	elseif (op.reportedApproval or 60) >= 72 then
		emotion = "RELIEF"
	end
	local leaderFull = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, fData.isMajor and "MAJOR_EXEC" or "MINOR_GOV")
	local localRep = nil
	if fData.homeworldKey then
		local off = PoliticsEngine.GetLocalOfficial(fData.homeworldKey, 1, "PORT_DIRECTOR", now)
		if off then localRep = off.fullTitleName end
	end
	ensureFactionRivals(fData, now)
	local broken, scandal = 0, 0
	for _, m in ipairs(fData.arcMemory or {}) do
		if m.outcome == "SCANDAL_COLLAPSE" then scandal = scandal + 1; broken = broken + 1
		elseif m.outcome == "STALLED" or m.outcome == "REPEALED" or m.outcome == "BLOCKED" then broken = broken + 1 end
	end
	return {
		factionName = fName,
		isMajor = fData.isMajor == true,
		parentFaction = fData.parentFaction,
		govModel = fData.govModel,
		leaderName = leaderFull,
		rivalName = fData.rivals[1] and fData.rivals[1].fullTitleName or nil,
		memory = { brokenPledges = broken, recentScandal = scandal },
		rulingPartyName = PoliticsModel.GetPartyDef(fData.govModel, fData.rulingPartyId).name,
		systemName = sysName,
		systemPath = sysPath,
		dominantBloc = op.dominantBloc or "URBAN",
		topIssue = op.topIssue or "civil",
		issueLabel = issueMap[op.topIssue or "civil"] or "cost of living",
		emotion = emotion,
		fearMasked = op.fearMasked == true,
		reportedApproval = op.reportedApproval or 60,
		localOfficialName = localRep,
		tier = fData.isMajor and "MAJOR" or "REGIONAL",
	}
end

-- Player Action Influence Hooks (Plan N M2)
function PoliticsEngine.RecordPlayerActionInfluence(factionName, actionKind, magnitude, now)
	if not factionName or factionName == "" then return 0 end
	local fData = state.factions[factionName]
	if not fData then return 0 end
	ensureFactionPhase2Fields(fData)
	local sa = getStoryArcs()
	if not sa then return 0 end
	local mag = math.max(1, tonumber(magnitude) or 5)
	local boosted = 0
	for _, arc in ipairs(fData.activeArcs or {}) do
		if arc.stage ~= "RESOLVED" then
			local def = sa.PROMISE_CATALOG[arc.promiseId]
			local match = (actionKind == "LOBBY")
				or (def and def.actions and (def.actions[actionKind] or def.actions.TRADE_ANY))
				or (actionKind == "EXPANSION_ANY" and def and def.axis == "food")
			if match then
				arc.playerBoost = math.min(45, (arc.playerBoost or 0) + mag)
				arc.progress = math.min(100, (arc.progress or 20) + mag * 0.65)
				boosted = boosted + 1
			end
		end
	end
	return boosted
end

function PoliticsEngine.RecordBountyKill(factionName, bountyAmount, now)
	if not factionName or factionName == "" then return 0 end
	local mag = math.max(4, math.min(16, (tonumber(bountyAmount) or 1500) / 350.0))
	return PoliticsEngine.RecordPlayerActionInfluence(factionName, "BOUNTY_KILL", mag, now)
end

function PoliticsEngine.GetFactionRivals(factionName)
	local fData = factionName and state.factions[factionName]
	if not fData then return {} end
	return ensureFactionRivals(fData)
end

function PoliticsEngine.GetActiveStoryArcs(factionName)
	local fData = factionName and state.factions[factionName]
	if not fData then return {} end
	ensureFactionPhase2Fields(fData)
	return fData.activeArcs or {}
end

function PoliticsEngine.GetFactionArcMemory(factionName)
	local fData = factionName and state.factions[factionName]
	if not fData then return {} end
	ensureFactionPhase2Fields(fData)
	return fData.arcMemory or {}
end

function PoliticsEngine.GetOppositionWatch(factionName)
	local fData = factionName and state.factions[factionName]
	if not fData then return nil end
	ensureFactionPhase2Fields(fData)
	ensureFactionRivals(fData)
	local sa = getStoryArcs()
	if not sa or not sa.BuildOppositionWatchBlurb then return nil end
	local rand = PoliticalNames.NewRand("OPPWATCH:" .. factionName .. ":" .. tostring(math.floor(((Game and Game.time) or 0) / (7 * SECONDS_PER_DAY))))
	local blurb = sa.BuildOppositionWatchBlurb(fData, fData.activeArcs, rand)
	if not blurb or blurb == "" then return nil end
	local rival = fData.rivals and fData.rivals[1]
	return {
		rivalName = rival and rival.fullTitleName or nil,
		rivalParty = rival and rival.partyName or nil,
		blurb = blurb,
	}
end

function PoliticsEngine.GetDebugFactionInspection(factionName, sysOrPath)
	local now = (Game and Game.time) or state.lastSimulationTime or 0
	ensureInitialized(now)
	local fData = factionName and state.factions[factionName]
	if not fData then return nil end
	ensureFactionPhase2Fields(fData)
	ensureFactionRivals(fData, now)
	local sa = getStoryArcs()
	local tInfo = PoliticalNames.GetTraitInfo(fData.leader)
	local sinc = PoliticalNames.GetSincerityTier(fData.leader)
	local mDef = PoliticalNames.GetHiddenMotiveDef(fData.leader and fData.leader.hiddenMotive)
	local strain = fData.homeworldKey and PoliticsEngine.GetSystemStrain(fData.homeworldKey, now, fData.homeworldMeta) or { fuel = 20, food = 20, ind = 20, civil = 20 }
	local op = fData.homeworldKey and PoliticsEngine.GetSystemOpinion(fData.homeworldKey, now, nil, fData.homeworldMeta) or { reportedApproval = 55, trueSentiment = 55, fearMasked = false, unrestRisk = 20 }
	local parentData = (not fData.isMajor and fData.parentFaction) and state.factions[fData.parentFaction] or nil
	local pAlign = (sa and sa.EvaluateMinorParentAlignment) and sa.EvaluateMinorParentAlignment(fData, parentData, PoliticsModel) or { mode = "INDEPENDENT", clashStyle = "NONE", clashScore = 0 }
	local full = PoliticsEngine.GetFactionFullStatus(factionName, sysOrPath)
	return {
		name = factionName,
		isMajor = fData.isMajor == true,
		parentFaction = fData.parentFaction,
		govModel = fData.govModel,
		leaderFullName = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, fData.isMajor and "MAJOR_EXEC" or "MINOR_GOV"),
		leaderAge = full and full.summary and full.summary.leaderAge or 45,
		deathYear = fData.leader and fData.leader.deathYear,
		strengths = tInfo.strengths or {},
		flaw = tInfo.flaw,
		sincerity = sinc,
		hiddenMotive = mDef and mDef.label or "None",
		rivals = fData.rivals,
		inst = fData.inst,
		seats = full and full.seats or {},
		strain = strain,
		opinion = op,
		activePolicy = fData.activePolicy,
		activeArcs = fData.activeArcs,
		arcMemory = fData.arcMemory,
		parentAlignment = pAlign,
		scandalPenalty = fData.scandalPenalty or 0,
	}
end

function PoliticsEngine.DebugStartPromise(factionName, promiseId, now)
	now = now or (Game and Game.time) or 0
	local fData = factionName and state.factions[factionName]
	local sa = getStoryArcs()
	if not fData or not sa then return nil end
	ensureFactionPhase2Fields(fData)
	ensureFactionRivals(fData, now)
	local pid = promiseId or sa.SelectPromiseForFaction(fData, nil, nil, PoliticalNames.NewRand("DBGARC:" .. factionName .. ":" .. tostring(math.floor(now))))
	if not pid then return nil end
	local arc = sa.CreateArc(fData, pid, now, PoliticalNames.NewRand("DBGARC2:" .. factionName), "FRESH")
	if arc then
		table.insert(fData.activeArcs, 1, arc)
		local sysName, sysPath = getFactionSystemAnchor(fData)
		local def = sa.PROMISE_CATALOG[pid]
		local leaderFull = PoliticalNames.GetFullTitleName(fData.leader, fData.govModel, fData.isMajor and "MAJOR_EXEC" or "MINOR_GOV")
		emitArcArticles(fData, { {
			topic = "PROMISE_ARC_BEAT",
			tier = fData.isMajor and "MAJOR" or "REGIONAL",
			govModel = fData.govModel,
			factionName = factionName,
			parentFaction = fData.parentFaction,
			systemName = sysName,
			systemPath = sysPath,
			leaderName = leaderFull,
			rivalName = fData.rivals[1] and fData.rivals[1].fullTitleName or nil,
			promiseName = def and def.name or pid,
			benefitDesc = def and def.benefitDesc or nil,
			tradeOffDesc = def and def.tradeOffDesc or nil,
			stage = "PLEDGED",
			branch = "INIT",
			dominantBloc = def and def.helpedBloc or "URBAN",
			emotion = "DEFAULT",
		} }, now, PoliticalNames.NewRand("DBGARC3:" .. factionName), arc)
	end
	return arc
end

function PoliticsEngine.DebugForceStepArc(factionName, arcUid, forcedBranch, now)
	now = now or (Game and Game.time) or 0
	local fData = factionName and state.factions[factionName]
	if not fData or not fData.activeArcs then return nil end
	for i, arc in ipairs(fData.activeArcs) do
		if (not arcUid or arc.uid == arcUid) and arc.stage ~= "RESOLVED" then
			local res = stepFactionArc(fData, arc, now, forcedBranch)
			if arc.stage == "RESOLVED" then
				table.remove(fData.activeArcs, i)
			end
			return res
		end
	end
	return nil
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

			local wallNow = getWallSec()
			if wallNow <= 0 and pigui.getTime then
				wallNow = pigui.getTime() or 0
			end
			local accel = Game.GetTimeAcceleration and Game.GetTimeAcceleration() or "1x"
			local sliceGap = (accel == "1000x" or accel == "10000x") and 0.14 or MIN_SLICE_INTERVAL_REAL_SEC
			if wallNow > 0 and (wallNow - lastParallelSliceClock) < sliceGap then return end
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
				local accel = Game.GetTimeAcceleration and Game.GetTimeAcceleration() or "1x"
				if accel == "1000x" or accel == "10000x" then
					catchupPending = true
				elseif (curTime - state.lastSimulationTime) > MAX_DAYS_PER_SLICE * SECONDS_PER_DAY then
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
	local sysFac = Game and Game.system and Game.system.faction and Game.system.faction.name
	local fData = sysFac and state.factions[sysFac]
	if fData then
		local now = (Game and Game.time) or 0
		ensureFactionPhase2Fields(fData)
		if fData.activeElection and (fData.activeElection.closesAt or 0) > now and not fData.activeElection.playerVoted then
			local rem = math.max(1, math.ceil((fData.activeElection.closesAt - now) / SECONDS_PER_DAY))
			pushStationCommsNotice(sysFac,
				string.format("CIVIC NOTICE: %s Early & Mail-In Voting is OPEN (%d days remaining). Visit Station Lobby -> Civic / Ballot.", sysFac, rem),
				false, "dock_elec_" .. tostring(fData.activeElection.id))
		end
		local pending = PoliticsEngine.GetPendingPolicies(sysFac)
		if #pending > 0 then
			local p0 = pending[1]
			pushStationCommsNotice(sysFac,
				string.format("REGULATORY NOTICE: %s (%s) takes effect in %d days. Active licences & missions remain grandfathered.", sysFac, p0.reason or p0.kind, p0.daysLeft),
				false, "dock_pol_" .. tostring(p0.id))
		end
		if (fData.martialLawUntil or 0) > now then
			pushStationCommsNotice(sysFac,
				string.format("SECURITY ADVISORY: %s is under Martial Security protocols. Expect heightened customs patrols.", sysFac),
				true, "dock_ml_" .. sysFac .. "_" .. tostring(math.floor(fData.martialLawUntil / SECONDS_PER_DAY)))
		end
	end
end)

Event.Register("onGameEnd", function()
	timerActive = false
	catchupPending = false
	lastParallelSliceClock = 0
	nextPollWireAt = 0
	nextRegionalWireAt = 0
	nextArcSpawnAt = 0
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
		state.announcedCommsIds = state.announcedCommsIds or {}
		for _, fData in pairs(state.factions) do
			ensureFactionPhase2Fields(fData)
		end
		state.schemaVersion = PoliticsEngine.SCHEMA_VERSION
		eventQueueDirty = true
	else
		-- Pre-M save migration: clean default state; onGameStart initializes staggered clocks
		state = makeDefaultState()
	end
end

Serializer:Register("PoliticsEngine", serialize, unserialize)

return PoliticsEngine
