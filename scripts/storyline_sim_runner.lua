-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

--
-- Headless Storyline & InterCast News Simulator Runner (Plan N)
-- Executed via: lua scripts/storyline_sim_runner.lua <snapshot.lua> <config.lua>
-- Pure Lua 5.2.2+ compatible.
--

package.path = "./data/libs/?.lua;./data/?.lua;./data/modules/?.lua;./data/modules/MacroGalaxy/?.lua;" .. package.path

local snapshotPath = arg[1]
local configPath   = arg[2]

assert(snapshotPath and configPath, "Usage: lua scripts/storyline_sim_runner.lua <snapshot.lua> <config.lua>")

local snapshot = dofile(snapshotPath)
local cfg      = dofile(configPath)

local mockTime = tonumber(snapshot.time) or 900000000
local registeredSerializers = {}

if not math.clamp then
	function math.clamp(v, lo, hi)
		if v < lo then return lo end
		if v > hi then return hi end
		return v
	end
end

package.preload['Event'] = function()
	return { Register = function() end, Queue = function() end }
end
package.preload['Engine'] = function()
	return { nowTime = 1.0, ticks = 1000 }
end
package.preload['Timer'] = function()
	return { CallEvery = function() end }
end
package.preload['Serializer'] = function()
	return {
		Register = function(_, name, ser, unser)
			registeredSerializers[name] = { serialize = ser, unserialize = unser }
		end
	}
end
package.preload['Comms'] = function()
	return { Message = function() end, ImportantMessage = function() end }
end
package.preload['PlayerState'] = function()
	return { GetMoney = function() return 1000000 end, AddMoney = function() end }
end
package.preload['SystemPath'] = function()
	return {
		New = function(x, y, z, i)
			return { sectorX = x, sectorY = y, sectorZ = z, systemIndex = i or 0 }
		end
	}
end
package.preload['Rand'] = function()
	local Rand = {}
	function Rand.New(seed)
		local s = math.abs(tonumber(seed) or 1) % 2147483647
		if s == 0 then s = 1 end
		local obj = { _s = s }
		function obj:Number(lo, hi)
			self._s = (self._s * 48271) % 2147483647
			local u = self._s / 2147483647
			if lo and hi then return lo + u * (hi - lo) end
			return u
		end
		function obj:Integer(lo, hi)
			local n = self:Number(0, 1)
			return lo + math.floor(n * (hi - lo + 1)) % (hi - lo + 1)
		end
		return obj
	end
	return Rand
end

local mockFactions = snapshot.factions or {}
local mockFactionMap = {}
for _, f in ipairs(mockFactions) do
	if f.name then mockFactionMap[f.name] = f end
end

local GameMock = {
	time = mockTime,
	player = nil,
	system = nil,
	GetPartsFromDateTime = function(t)
		local days = math.floor(t / 86400)
		local yr = 3200 + math.floor(days / 365)
		local doy = days % 365
		local mo = math.min(12, math.floor(doy / 30) + 1)
		local dy = (doy % 30) + 1
		local sec = math.floor(t) % 86400
		local hr = math.floor(sec / 3600)
		local mn = math.floor((sec % 3600) / 60)
		return sec % 60, mn, hr, dy, mo, yr
	end,
	GetTimeAcceleration = function() return "1x" end,
	InHyperspace = function() return false end,
	GetFactions = function() return mockFactions end,
	GetFaction = function(name) return mockFactionMap[name] end,
	GetConstructedStations = function() return {} end,
}
package.preload['Game'] = function() return GameMock end

local InterCast       = require 'modules.InterCast.InterCast'
local FastNewsArcs    = require 'FastNewsArcs'
local InterCastWriter = require 'InterCastWriter'
local PoliticsEngine  = require 'modules.MacroGalaxy.PoliticsEngine'

-- Hydrate PoliticsEngine from save state if present
if snapshot.politicsState and registeredSerializers["PoliticsEngine"] and registeredSerializers["PoliticsEngine"].unserialize then
	registeredSerializers["PoliticsEngine"].unserialize(snapshot.politicsState)
end
PoliticsEngine.SyncAllFactions(mockTime)

if cfg.listFactions then
	local allPol = PoliticsEngine.GetAllFactionSummaries()
	print(string.format("Found %d factions in %s:", #allPol, snapshot.sourceLabel or "snapshot"))
	for _, f in ipairs(allPol) do
		local tier = f.isMajor and "[MAJOR]" or ("[MINOR -> " .. tostring(f.parentFaction or "Indep") .. "]")
		print(string.format("  %-28s %-26s | %-34s | %s",
			f.name, tier, f.leaderFullName or "?", f.govLabel or "?"))
	end
	return
end

-- Trace ledger capturing every emitted article + optional meta snapshot
local traceLog = {}
local seqCounter = 0
local origAdd = InterCast.AddArticle
InterCast.AddArticle = function(art)
	if art then
		seqCounter = seqCounter + 1
		local snap = nil
		if cfg.showMeta and art.factionName then
			snap = PoliticsEngine.GetDebugFactionInspection(art.factionName)
		end
		table.insert(traceLog, {
			seq = seqCounter,
			id = art.id,
			timestamp = art.timestamp or GameMock.time,
			date = art.date or InterCast.FormatDate(art.timestamp or GameMock.time),
			timeStr = art.timeStr or InterCast.FormatTime(art.timestamp or GameMock.time),
			category = art.category or "POLITICS",
			tier = art.tier or "MAJOR",
			factionName = art.factionName,
			leaderName = art.leaderName,
			system = art.system or "Galactic Capital",
			bureau = art.bureau or "InterCast Wire",
			editorialBadge = art.editorialBadge,
			editorialVoice = art.editorialVoice,
			byline = art.byline,
			isIndependent = art.isIndependent == true,
			normalBeat = art.normalBeat,
			stanceLabel = art.stanceLabel,
			threadId = art.threadId,
			threadTitle = art.threadTitle,
			beatIndex = art.beatIndex,
			trendId = art.trendId,
			trendName = art.trendName,
			headline = art.headline or "",
			summary = art.summary or "",
			body = art.body or "",
			urgent = art.urgent == true,
			isAmbient = art.isAmbient == true,
			meta = snap,
		})
	end
	return origAdd(art)
end

-- Seed initial wire + step simulation
local simDays = tonumber(cfg.days) or 120
local curT = mockTime
local stepDays = 2
local totalSteps = math.max(1, math.floor(simDays / stepDays))

for step = 1, totalSteps do
	curT = curT + stepDays * 86400
	GameMock.time = curT

	-- Optional simulated player action support
	if cfg.playerHelpFaction and cfg.playerHelpFaction ~= "" and (step % 3 == 0) then
		PoliticsEngine.RecordPlayerActionInfluence(cfg.playerHelpFaction, "TRADE_FOOD", 10, curT)
		PoliticsEngine.RecordPlayerActionInfluence(cfg.playerHelpFaction, "TRADE_FUEL", 10, curT)
		PoliticsEngine.RecordPlayerActionInfluence(cfg.playerHelpFaction, "TRADE_IND", 10, curT)
		PoliticsEngine.RecordPlayerActionInfluence(cfg.playerHelpFaction, "CARTOGRAPHY", 10, curT)
		PoliticsEngine.RecordBountyKill(cfg.playerHelpFaction, 3500, curT)
	end

	PoliticsEngine.OnMacroTick(stepDays, {}, curT, {})
	FastNewsArcs.AdvanceTo(curT)
	if step % 2 == 0 then
		InterCast.UpdateWireToTime(curT, 4)
	end
end

-- Zero-Meta Audit across all captured articles
local metaViolations = {}
local majCount, regCount = 0, 0
local factionSet = {}
for _, item in ipairs(traceLog) do
	if item.tier == "REGIONAL" then regCount = regCount + 1 else majCount = majCount + 1 end
	if item.factionName then factionSet[item.factionName] = true end
	for _, fld in ipairs({ item.headline, item.summary, item.body }) do
		local bad, pat = InterCastWriter.HasForbiddenMeta(fld)
		if bad then
			table.insert(metaViolations, string.format("%s (%s): %s", tostring(item.id), tostring(pat), tostring(item.headline)))
		end
	end
end
local facCount = 0
for _ in pairs(factionSet) do facCount = facCount + 1 end

local function matchesFactionFilter(fName)
	if not cfg.factionFilter or cfg.factionFilter == "" then return true end
	if not fName then return false end
	return string.find(string.lower(fName), string.lower(cfg.factionFilter), 1, true) ~= nil
end

local lines = {}
local function addLine(s) table.insert(lines, s or "") end

addLine("# InterCast & Storyline Simulation Report")
addLine("")
addLine(string.format("- **Source**: `%s`", tostring(snapshot.sourceLabel or "Synthetic Galaxy")))
addLine(string.format("- **Simulated Window**: %d in-game days (%s -> %s)",
	simDays, InterCast.FormatDate(mockTime), InterCast.FormatDate(curT)))
addLine(string.format("- **Total Articles Captured**: %d (`%d` Front Page / MAJOR, `%d` Regional & Local / REGIONAL across `%d` factions)",
	#traceLog, majCount, regCount, facCount))
if cfg.playerHelpFaction and cfg.playerHelpFaction ~= "" then
	addLine(string.format("- **Simulated Player Support**: `%s` (trade, cartography & bounty kills)", cfg.playerHelpFaction))
end
addLine(string.format("- **Zero-Meta Audit**: %s",
	(#metaViolations == 0) and "PASS (0 forbidden meta strings)" or ("FAIL (" .. #metaViolations .. " violations)")))
for _, v in ipairs(metaViolations) do
	addLine("  - VIOLATION: " .. v)
end
addLine("")

local mode = cfg.mode or "both"

-- Section A: Complete Storyline Traces by Faction
if mode == "arcs" or mode == "both" then
	addLine("---")
	addLine("## Section A — Storyline Arc Traces (Top to Bottom)")
	addLine("")

	local byFaction = {}
	local facOrder = {}
	for _, item in ipairs(traceLog) do
		local fn = item.factionName
		if fn and matchesFactionFilter(fn) then
			if not byFaction[fn] then
				byFaction[fn] = {}
				table.insert(facOrder, fn)
			end
			table.insert(byFaction[fn], item)
		end
	end

	-- Sort factions: filtered or richest multi-chapter storylines first
	table.sort(facOrder, function(a, b)
		return #byFaction[a] > #byFaction[b]
	end)

	local maxFactionsToShow = (cfg.factionFilter and cfg.factionFilter ~= "") and #facOrder or math.min(12, #facOrder)
	if maxFactionsToShow == 0 then
		addLine("_No faction-specific storylines matched the filter._")
		addLine("")
	end

	for fi = 1, maxFactionsToShow do
		local fn = facOrder[fi]
		local items = byFaction[fn]
		local insp = PoliticsEngine.GetDebugFactionInspection(fn)
		addLine(string.format("### %s (%s)", fn, (insp and insp.isMajor) and "Major Power" or ("Minor Faction -> " .. tostring(insp and insp.parentFaction or "Indep"))))
		if insp then
			local rivNames = {}
			for _, r in ipairs(insp.rivals or {}) do table.insert(rivNames, r.fullTitleName) end
			addLine(string.format("- **Leader**: %s | **Rivals**: %s",
				insp.leaderFullName or "?", (#rivNames > 0) and table.concat(rivNames, ", ") or "None"))
			local ap = insp.activePolicy or {}
			addLine(string.format("- **End-of-Run Policy Levers**: Tax %+.1f%% | Docking %.2fx | Bounty %.2fx | Fuel %.2fx | Food %.2fx | Customs %s",
				(ap.taxDelta or 0) * 100, ap.dockingFeeMult or 1.0, ap.bountyMult or 1.0,
				ap.fuelPriceMult or 1.0, ap.foodPriceMult or 1.0, ap.contrabandMode or "NORMAL"))
			if insp.arcMemory and #insp.arcMemory > 0 then
				local memStrs = {}
				for _, m in ipairs(insp.arcMemory) do
					table.insert(memStrs, string.format("%s [%s]", m.promiseName or m.promiseId, m.outcome))
				end
				addLine("- **Arc Memory**: " .. table.concat(memStrs, " | "))
			end
			if cfg.showMeta then
				local sNames = {}
				for _, s in ipairs(insp.strengths or {}) do table.insert(sNames, s.name) end
				addLine(string.format("- **[META] Hidden Profile**: Strengths=[%s] | Flaw=%s | Sincerity=%s | Motive=%s | Scandal=%d",
					table.concat(sNames, ", "), insp.flaw and insp.flaw.name or "None",
					tostring(insp.sincerity), tostring(insp.hiddenMotive), insp.scandalPenalty or 0))
				if not insp.isMajor and insp.parentAlignment then
					addLine(string.format("- **[META] Parent Alignment**: %s (%s, clashScore=%d)",
						insp.parentAlignment.mode, insp.parentAlignment.clashStyle, insp.parentAlignment.clashScore))
				end
			end
		end
		addLine("")

		for idx, art in ipairs(items) do
			local tagStr = string.format("[%s] [%s]%s", (art.tier == "REGIONAL") and "REGIONAL" or "FRONT PAGE", art.category, art.urgent and " [FLASH]" or "")
			addLine(string.format("#### %d. %s — `%s` %s", idx, art.headline, art.date, tagStr))
			addLine(string.format("*Origin: %s | Bureau: %s*", art.system, art.bureau))
			addLine("")
			addLine(art.body ~= "" and art.body or art.summary)
			if cfg.showMeta and art.meta then
				local st = art.meta.strain or {}
				local op = art.meta.opinion or {}
				local a0 = art.meta.activeArcs and art.meta.activeArcs[1]
				local arcTxt = a0 and string.format(" | Arc: %s [%s/%s] Prog:%.0f Boost:%+.0f",
					a0.promiseName or a0.promiseId, a0.stage, a0.branch, a0.progress or 0, a0.playerBoost or 0) or ""
				addLine(string.format("\n> `[META]` Strain(F/Fd/I/C)=%.0f/%.0f/%.0f/%.0f | True=%d%% Rep=%d%%%s%s",
					st.fuel or 0, st.food or 0, st.ind or 0, st.civil or 0,
					op.trueSentiment or 50, op.reportedApproval or 50, op.fearMasked and " [MASKED]" or "", arcTxt))
			end
			addLine("")
		end
	end
end

-- Section B: Chronological Wire Feed
if mode == "wire" or mode == "both" then
	addLine("---")
	addLine("## Section B — Chronological InterCast Wire Feed (Latest 40)")
	addLine("")
	local shown = 0
	for i = #traceLog, 1, -1 do
		local art = traceLog[i]
		if matchesFactionFilter(art.factionName) then
			shown = shown + 1
			addLine(string.format("- **%s %s** `[%s]` `[%s]`%s **%s** — *%s* (%s)",
				art.date, art.timeStr, (art.tier == "REGIONAL") and "REG" or "FP",
				art.category, art.urgent and " `[FLASH]`" or "",
				art.headline, art.system, art.bureau))
			addLine(string.format("  > %s", art.summary))
			if shown >= 40 then break end
		end
	end
	if shown == 0 then
		addLine("_No wire articles matched the filter._")
	end
	addLine("")
end

-- Section C: Fast-Turnover Micro-Arcs & Anti-Repetition Audit (Plan N M5)
if mode == "arcs" or mode == "both" then
	local fSnap = FastNewsArcs.GetDebugSnapshot()
	addLine("---")
	addLine("## Section C — Fast-Turnover Micro-Arcs & Thematic Mega-Trends")
	addLine("")
	addLine("### Active Thematic Mega-Trends")
	for _, tr in ipairs(fSnap.trends or {}) do
		addLine(string.format("- **%s** (`%dd` left) — %s", tr.name, tr.daysLeft or 0, tr.summary or ""))
	end
	addLine("")

	local byThread = {}
	local thrOrder = {}
	for _, item in ipairs(traceLog) do
		if item.threadId then
			if not byThread[item.threadId] then
				byThread[item.threadId] = { title = item.threadTitle or item.threadId, trend = item.trendName, items = {} }
				table.insert(thrOrder, item.threadId)
			end
			table.insert(byThread[item.threadId].items, item)
		end
	end

	local prevArch, backToBackArch = nil, 0
	local archSeen, indieCount, multiPerspThreads = {}, 0, 0
	for _, a in ipairs(fSnap.completedArcs or {}) do
		if prevArch and prevArch == a.archetypeId then backToBackArch = backToBackArch + 1 end
		prevArch = a.archetypeId
		if a.archetypeId then archSeen[a.archetypeId] = true end
	end
	for _, item in ipairs(traceLog) do
		if item.isIndependent then indieCount = indieCount + 1 end
	end
	for _, tid in ipairs(thrOrder) do
		if #byThread[tid].items >= 3 then multiPerspThreads = multiPerspThreads + 1 end
	end
	local uniqueArchCount = 0
	for _ in pairs(archSeen) do uniqueArchCount = uniqueArchCount + 1 end

	addLine(string.format("- **Fast Micro-Arc Threads Captured**: `%d` (`%d` Multi-Perspective) | **Unique Archetypes Completed**: `%d` | **Independent Journalist Scoops**: `%d` | **Back-to-Back Archetype Repeats**: `%d`",
		#thrOrder, multiPerspThreads, uniqueArchCount, indieCount, backToBackArch))
	addLine("")

	local shownThr = 0
	for _, tid in ipairs(thrOrder) do
		shownThr = shownThr + 1
		if shownThr > 8 then break end
		local grp = byThread[tid]
		addLine(string.format("### Thread: %s%s", grp.title, grp.trend and (" *(Mega-Trend: " .. grp.trend .. ")*") or ""))
		for _, art in ipairs(grp.items) do
			local stStr = art.stanceLabel and (" " .. art.stanceLabel) or ""
			local beatStr = (art.isIndependent and art.normalBeat) and (" *(Beat: " .. art.normalBeat .. ")*") or ""
			addLine(string.format("- **Beat %s** (`%s`) %s%s **%s** — *%s*%s",
				tostring(art.beatIndex or "Reply"), art.date, art.editorialBadge or "[WIRE]", stStr, art.headline, art.bureau, beatStr))
			addLine(string.format("  > %s", art.summary))
		end
		addLine("")
	end
end

local outputText = table.concat(lines, "\n")
if cfg.outPath and cfg.outPath ~= "" then
	local f = assert(io.open(cfg.outPath, "w"))
	f:write(outputText)
	f:close()
	print(string.format("Wrote %d lines (%d articles, %d meta violations) to %s", #lines, #traceLog, #metaViolations, cfg.outPath))
else
	print(outputText)
end
