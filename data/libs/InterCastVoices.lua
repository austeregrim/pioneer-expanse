-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

-- InterCastVoices: Publication Roster, Unaffiliated Independent Journalists,
-- Editorial Voice Styling & Multi-Perspective Coverage Engine (Plan N, Milestone 5).
--
-- All outlet names, bylines, and headlines are strictly diegetic in-universe
-- journalism. Editorial stance and voice tags remain internal metadata only and
-- are never exposed as meta labels to the player.

local InterCastWriter = require 'libs.InterCastWriter'

local InterCastVoices = {}

-- ---------------------------------------------------------------------------
-- 1. 24 Authentic In-Universe Publications
-- ---------------------------------------------------------------------------
InterCastVoices.AGENCIES = {
	-- Mainstream & Regional Broadsheets (1–8)
	{ id = "sol_observer",      name = "The Sol Observer",              station = "Sol Orbital",           voice = "MAINSTREAM",     badge = "", bias = "Centrist",     cats = { "POLITICS", "FRONTIER", "HUMANITARIAN", "FRONTLINE" } },
	{ id = "tau_ceti_maritime", name = "Tau Ceti Maritime Bulletin",  station = "Tau Ceti Ring",         voice = "MAINSTREAM",     badge = "", bias = "Shipping",     cats = { "MARKET", "FRONTIER", "FRONTLINE" } },
	{ id = "barnards_tribune",  name = "Barnard's Star Tribune",      station = "Barnard's Star Dock",   voice = "MAINSTREAM",     badge = "", bias = "Regional",     cats = { "POLITICS", "HUMANITARIAN", "MARKET" } },
	{ id = "vega_chronicle",    name = "Vega Transit Chronicle",      station = "Vega Port Terminal",    voice = "MAINSTREAM",     badge = "", bias = "Trade",        cats = { "FRONTIER", "MARKET", "POLITICS" } },
	{ id = "epsilon_monitor",   name = "The Epsilon Monitor",         station = "Epsilon Eridani",       voice = "INVESTIGATIVE",  badge = "", bias = "Accountability", cats = { "POLITICS", "HUMANITARIAN", "FRONTLINE" } },
	{ id = "harbor_and_hull",   name = "Harbor & Hull",               station = "Ross 154",              voice = "POPULIST",       badge = "", bias = "Dockside",     cats = { "MARKET", "HUMANITARIAN", "POLITICS" } },
	{ id = "ross_free_press",   name = "Ross 128 Free Press",         station = "Ross 128",              voice = "INVESTIGATIVE",  badge = "", bias = "Civic",        cats = { "POLITICS", "HUMANITARIAN", "FRONTIER" } },
	{ id = "altair_ledger",     name = "Altair Open Ledger",          station = "Altair Exchange",       voice = "INVESTIGATIVE",  badge = "", bias = "Audit",        cats = { "MARKET", "POLITICS" } },

	-- Diplomatic & Official Registers (9–12)
	{ id = "core_chancery",     name = "Core Chancery Herald",        station = "Sol Chancery",          voice = "ESTABLISHMENT",  badge = "", bias = "Diplomatic",   cats = { "POLITICS", "FRONTLINE" } },
	{ id = "meridian_standard", name = "The Meridian Standard",       station = "Meridian Prime",        voice = "ESTABLISHMENT",  badge = "", bias = "Institutional", cats = { "POLITICS", "MARKET", "FRONTIER" } },
	{ id = "imperial_gazette",  name = "Imperial Gazette",            station = "Achenar High Port",     voice = "ESTABLISHMENT",  badge = "", bias = "Sovereign",    cats = { "POLITICS", "FRONTLINE", "FRONTIER" } },
	{ id = "sector_accord",     name = "Sector Accord Journal",       station = "Sirius Diplomatic Hub", voice = "ESTABLISHMENT",  badge = "", bias = "Treaty",       cats = { "POLITICS", "HUMANITARIAN" } },

	-- Financial & Markets Press (13–16)
	{ id = "cygni_ft",          name = "Cygni Financial Times",       station = "Cygni Clearinghouse",   voice = "CORPORATE_HAWK", badge = "", bias = "Pro-Market",   cats = { "MARKET", "POLITICS" } },
	{ id = "beta_hydri_equity", name = "Beta Hydri Equity Review",    station = "Beta Hydri",            voice = "CORPORATE_HAWK", badge = "", bias = "Investors",    cats = { "MARKET", "FRONTIER" } },
	{ id = "sol_exchange_post", name = "The Sol Exchange Post",       station = "Sol Exchange",          voice = "CORPORATE_HAWK", badge = "", bias = "Industrial",   cats = { "MARKET", "POLITICS", "FRONTLINE" } },
	{ id = "altair_capital",    name = "Altair Capital Weekly",       station = "Altair Exchange",       voice = "CORPORATE_HAWK", badge = "", bias = "Capital",      cats = { "MARKET", "FRONTIER" } },

	-- Outer-Rim & Speculative Broadsheets (17–20)
	{ id = "luyten_signal",     name = "Luyten Signal 9",             station = "Luyten 726-8",          voice = "FRINGE",         badge = "", bias = "Skeptical",    cats = { "FRONTIER", "POLITICS", "MARKET" } },
	{ id = "wolf_359_post",     name = "The Wolf 359 Post",           station = "Wolf 359 Outpost",      voice = "FRINGE",         badge = "", bias = "Frontier",     cats = { "FRONTLINE", "FRONTIER", "HUMANITARIAN" } },
	{ id = "lalande_relay",     name = "Lalande Deep Relay",          station = "Lalande 21185",         voice = "FRINGE",         badge = "", bias = "Unverified",   cats = { "POLITICS", "FRONTIER", "MARKET" } },
	{ id = "drift_examiner",    name = "The Drift Examiner",          station = "Luyten Belt Hub",       voice = "POPULIST",       badge = "", bias = "Miner",        cats = { "MARKET", "HUMANITARIAN", "FRONTIER" } },

	-- Satirical & Cultural Columnists (21–24)
	{ id = "airlock_review",    name = "The Airlock Review",          station = "Sol Orbital",           voice = "SATIRE",         badge = "", bias = "Irreverent",   cats = { "POLITICS", "MARKET" } },
	{ id = "ceti_ring_daily",   name = "Ceti Ring Daily",             station = "Tau Ceti Ring",         voice = "SATIRE",         badge = "", bias = "Dry Wit",      cats = { "POLITICS", "HUMANITARIAN" } },
	{ id = "dock_9_almanac",    name = "Dock 9 Almanac",              station = "Barnard's Star Dock",   voice = "SATIRE",         badge = "", bias = "Dock Humor",   cats = { "MARKET", "POLITICS", "FRONTIER" } },
	{ id = "evening_parsec",    name = "The Evening Parsec",          station = "Epsilon Eridani",       voice = "SATIRE",         badge = "", bias = "Columnist",    cats = { "POLITICS", "FRONTLINE", "MARKET" } },
}

-- ---------------------------------------------------------------------------
-- 2. 16 Unaffiliated Independent Journalists (Freelance / Subspace Bylines)
-- ---------------------------------------------------------------------------
InterCastVoices.INDIE_JOURNALISTS = {
	{ id = "indie_vance",     name = "Maren Vance",       byline = "Maren Vance",       station = "Tau Ceti Dock 4",     voice = "INDEPENDENT", badge = "Independent", normalBeat = "Orbital freight tariffs and customs wait-times" },
	{ id = "indie_korsakov",  name = "Ilya Korsakov",     byline = "Ilya Korsakov",     station = "Barnard's Star Dock", voice = "INDEPENDENT", badge = "Independent", normalBeat = "Decommissioned warship salvage auctions" },
	{ id = "indie_okafor",    name = "Nadia Okafor",      byline = "Nadia Okafor",      station = "Sol Lagrange 5",      voice = "INDEPENDENT", badge = "Independent", normalBeat = "Reactor coolant procurement and fleet maintenance" },
	{ id = "indie_chen",      name = "Tessa Chen",        byline = "Tessa Chen",        station = "Vega Port Terminal",  voice = "INDEPENDENT", badge = "Independent", normalBeat = "Bio-dome agriculture and hydroponics yields" },
	{ id = "indie_solis",     name = "Dante Solis",       byline = "Dante Solis",       station = "Epsilon Eridani",     voice = "INDEPENDENT", badge = "Independent", normalBeat = "Long-haul fuel depot safety inspections" },
	{ id = "indie_lindqvist", name = "Freja Lindqvist",   byline = "Freja Lindqvist",   station = "Sirius Orbital",      voice = "INDEPENDENT", badge = "Independent", normalBeat = "Municipal bond auctions and port leases" },
	{ id = "indie_hassan",    name = "Tariq Hassan",      byline = "Tariq Hassan",      station = "Altair Exchange",     voice = "INDEPENDENT", badge = "Independent", normalBeat = "High-frequency commodities arbitrage" },
	{ id = "indie_moreau",    name = "Claire Moreau",     byline = "Claire Moreau",     station = "Achenar High Port",   voice = "INDEPENDENT", badge = "Independent", normalBeat = "Diplomatic courier schedules and visa queues" },
	{ id = "indie_takahashi", name = "Kenji Takahashi",   byline = "Kenji Takahashi",   station = "Cygni Clearinghouse", voice = "INDEPENDENT", badge = "Independent", normalBeat = "Shipyard drydock labor negotiations" },
	{ id = "indie_alvarez",   name = "Mateo Alvarez",     byline = "Mateo Alvarez",     station = "Ross 154",            voice = "INDEPENDENT", badge = "Independent", normalBeat = "Deep-space relay beacon licensing" },
	{ id = "indie_novak",     name = "Zofia Novak",       byline = "Zofia Novak",       station = "Wolf 359 Outpost",    voice = "INDEPENDENT", badge = "Independent", normalBeat = "Asteroid belt claim disputes and refinery quotas" },
	{ id = "indie_brennan",   name = "Callum Brennan",    byline = "Callum Brennan",    station = "Lalande 21185",       voice = "INDEPENDENT", badge = "Independent", normalBeat = "Sub-light tugboat insurance underwriting" },
	{ id = "indie_adebayo",   name = "Sade Adebayo",      byline = "Sade Adebayo",      station = "Beta Hydri",          voice = "INDEPENDENT", badge = "Independent", normalBeat = "Medical supply manifest audits" },
	{ id = "indie_keller",    name = "Lukas Keller",      byline = "Lukas Keller",      station = "Cassiopeia Gate",     voice = "INDEPENDENT", badge = "Independent", normalBeat = "Frontier colony water-ice contracts" },
	{ id = "indie_ortiz",     name = "Helena Ortiz",      byline = "Helena Ortiz",      station = "Luyten Belt Hub",     voice = "INDEPENDENT", badge = "Independent", normalBeat = "Zero-G dockworker union grievances" },
	{ id = "indie_wu",        name = "Marcus Wu",         byline = "Marcus Wu",         station = "Sol Orbital",         voice = "INDEPENDENT", badge = "Independent", normalBeat = "Navigation buoy firmware updates" },
}

for _, j in ipairs(InterCastVoices.INDIE_JOURNALISTS) do
	j.isIndependent = true
end

-- ---------------------------------------------------------------------------
-- 3. Internal Helpers (Distinct Location & 32-Entry Template LRU)
-- ---------------------------------------------------------------------------
local FALLBACK_HUBS = {
	"Tau Ceti Approach",
	"Barnard's Dock 4",
	"the Outer Ring",
	"Vega Transit Lane",
	"Luyten Belt Hub",
	"the Core Concourse",
	"Sector 7 Docks",
	"the Free-Port Exchange",
}

local rngState = 135792468
local function randInt(rand, lo, hi)
	if lo >= hi then return lo end
	if rand and rand.Integer then
		return rand:Integer(lo, hi)
	end
	rngState = (rngState * 1103515245 + 12345) % 2147483648
	return lo + (rngState % (hi - lo + 1))
end

local function trimStr(s)
	if not s then return "" end
	return tostring(s):gsub("^%s+", ""):gsub("%s+$", "")
end

local function distinctLocation(fac, sys, rand)
	local f = trimStr(fac)
	local s = trimStr(sys)
	if s ~= "" and string.lower(s) ~= string.lower(f) and string.lower(s) ~= "galaxy" and string.lower(s) ~= "unknown" then
		return s
	end
	local idx = randInt(rand, 1, #FALLBACK_HUBS)
	return FALLBACK_HUBS[idx]
end

local recentTemplateRing = {}
local MAX_TEMPLATE_LRU = 32

local function pickFreshTemplate(pool, poolTag, rand)
	if not pool or #pool == 0 then return nil end
	if #pool == 1 then return pool[1] end
	local usedSet = {}
	for _, k in ipairs(recentTemplateRing) do
		usedSet[k] = true
	end
	local candidates = {}
	for idx, item in ipairs(pool) do
		local key = poolTag .. ":" .. tostring(idx)
		if not usedSet[key] then
			table.insert(candidates, { idx = idx, item = item, key = key })
		end
	end
	local chosen
	if #candidates > 0 then
		chosen = candidates[randInt(rand, 1, #candidates)]
	else
		local idx = randInt(rand, 1, #pool)
		chosen = { idx = idx, item = pool[idx], key = poolTag .. ":" .. tostring(idx) }
	end
	table.insert(recentTemplateRing, chosen.key)
	while #recentTemplateRing > MAX_TEMPLATE_LRU do
		table.remove(recentTemplateRing, 1)
	end
	return chosen.item
end

local function pickByList(list, rand, excludeIds)
	if not list or #list == 0 then return nil end
	local pool = {}
	for _, item in ipairs(list) do
		if not (excludeIds and excludeIds[item.id]) then
			table.insert(pool, item)
		end
	end
	if #pool == 0 then pool = list end
	local idx = randInt(rand, 1, #pool)
	return pool[idx]
end

-- ---------------------------------------------------------------------------
-- 4. Agency & Journalist Selection
-- ---------------------------------------------------------------------------
function InterCastVoices.PickAgency(categoryOrVoices, voiceHint, rand, excludeIds)
	local matches = {}
	if type(categoryOrVoices) == "table" then
		local wantVoices = {}
		for _, v in ipairs(categoryOrVoices) do wantVoices[v] = true end
		for _, ag in ipairs(InterCastVoices.AGENCIES) do
			if not (excludeIds and excludeIds[ag.id]) and wantVoices[ag.voice] then
				table.insert(matches, ag)
			end
		end
	else
		local cat = string.upper(tostring(categoryOrVoices or "POLITICS"))
		for _, ag in ipairs(InterCastVoices.AGENCIES) do
			if not (excludeIds and excludeIds[ag.id]) then
				if voiceHint and ag.voice == voiceHint then
					table.insert(matches, ag)
				elseif not voiceHint then
					for _, c in ipairs(ag.cats or {}) do
						if c == cat then
							table.insert(matches, ag)
							break
						end
					end
				end
			end
		end
	end
	if #matches == 0 then
		for _, ag in ipairs(InterCastVoices.AGENCIES) do
			if not (excludeIds and excludeIds[ag.id]) then
				table.insert(matches, ag)
			end
		end
	end
	if #matches == 0 then matches = InterCastVoices.AGENCIES end
	local idx = randInt(rand, 1, #matches)
	return matches[idx]
end

function InterCastVoices.PickIndependentJournalist(rand, excludeIds)
	return pickByList(InterCastVoices.INDIE_JOURNALISTS, rand, excludeIds)
end

function InterCastVoices.BuildIndieScoopOpener(journalist, topic)
	if not journalist then return "" end
	local beat = journalist.normalBeat or "regional freight manifests"
	local t = topic or "an undisclosed power struggle"
	local templates = {
		string.format("Freelance correspondent %s, best known for covering %s, spent three weeks cross-referencing leaked docking manifests before uncovering %s.", journalist.byline, beat, t),
		string.format("While auditing routine filings on %s, independent reporter %s stumbled across encrypted correspondence pointing directly to %s.", beat, journalist.byline, t),
		string.format("Operating out of %s without syndicate backing, %s pivoted away from %s after confidential dockside sources shared evidence of %s.", journalist.station, journalist.byline, beat, t),
	}
	return templates[((#t + #beat) % #templates) + 1]
end

function InterCastVoices.StyleBeatText(agency, baseHead, baseSum, baseBody, extraCtx, rand)
	local ctx = extraCtx or {}
	local voice = (agency and agency.voice) or "MAINSTREAM"
	local finalHead = baseHead or ""
	local finalSum = baseSum or ""
	local body = baseBody or ""

	if agency and agency.isIndependent and ctx.indieHeadline and ctx.indieHeadline ~= "" then
		finalHead = ctx.indieHeadline
	elseif voice == "FRINGE" and ctx.fringeHeadline and ctx.fringeHeadline ~= "" then
		finalHead = ctx.fringeHeadline
	elseif voice == "SATIRE" and ctx.satireHeadline and ctx.satireHeadline ~= "" then
		finalHead = ctx.satireHeadline
	end

	if ctx.customOpener and ctx.customOpener ~= "" then
		if body ~= "" then
			body = ctx.customOpener .. " " .. body
		else
			body = ctx.customOpener
		end
	elseif body ~= "" then
		if voice == "SATIRE" then
			local tails = {
				" Officials insisted the situation remains entirely within projected comedy parameters.",
				" Spokespersons declined to clarify whether the policy was drafted before or after lunch.",
				" Analysts awarded the announcement four out of five bewildered shrugs.",
			}
			body = body .. tails[randInt(rand, 1, #tails)]
		elseif voice == "FRINGE" then
			local tails = {
				" Unverified relay chatter suggests far deeper motives behind closed bulkhead doors.",
				" Several independent signal-watchers claim key telemetry logs were quietly scrubbed prior to release.",
			}
			body = body .. tails[randInt(rand, 1, #tails)]
		elseif voice == "CORPORATE_HAWK" then
			local tails = {
				" Institutional desks immediately repriced quarterly margin expectations across the corridor.",
				" Syndicate bondholders signaled cautious approval provided throughput remains uninterrupted.",
			}
			body = body .. tails[randInt(rand, 1, #tails)]
		elseif voice == "INVESTIGATIVE" then
			local tails = {
				" Cross-referenced cargo ledgers indicate the dispute was building weeks before public disclosure.",
				" Registry documents reviewed by this desk contradict earlier ministerial assurances.",
			}
			body = body .. tails[randInt(rand, 1, #tails)]
		end
	end

	return finalHead, finalSum, body
end

-- ---------------------------------------------------------------------------
-- 5. Outlet Enrichment (Zero Meta Labels Exposed)
-- ---------------------------------------------------------------------------
function InterCastVoices.EnrichArticleOutlet(art, rand)
	if not art then return art end
	if not art.agencyId then
		local cat = string.upper(tostring(art.category or "POLITICS"))
		local useIndie = (randInt(rand, 1, 100) <= 14)
		if useIndie then
			local j = InterCastVoices.PickIndependentJournalist(rand)
			art.agencyId = j.id
			art.agencyName = j.byline
			art.agencyStation = j.station
			art.byline = j.byline
			art.editorialVoice = j.voice
			art.editorialBadge = j.badge
			art.isIndependent = true
			art.normalBeat = j.normalBeat
			art.bureau = j.byline .. " (" .. j.station .. ")"
		else
			local ag = InterCastVoices.PickAgency(cat, art.editorialVoice, rand)
			art.agencyId = ag.id
			art.agencyName = ag.name
			art.agencyStation = ag.station
			art.editorialVoice = ag.voice
			art.editorialBadge = ""
			art.isIndependent = false
			art.bureau = ag.name .. " (" .. ag.station .. ")"
		end
	end
	-- Keep stanceLabel unset so player UI never renders meta stance tags
	art.stanceLabel = nil
	return art
end

-- ---------------------------------------------------------------------------
-- 6. Multi-Voice Opposing Perspectives (Natural Newspaper Headlines & Copy)
-- ---------------------------------------------------------------------------
local PRO_TEMPLATES = {
	{
		hl = "%s BACKS %s MEASURES AS CORRIDOR CONFIDENCE FIRMS",
		bd = "Writing from %s, %s argued that %s's latest steps around %s bring overdue predictability to regional shipping. \"Operators have been asking for steady rules all quarter,\" the editorial noted, adding that freight schedules already show calmer berth turnover.",
	},
	{
		hl = "BROKERS AT %s WELCOME %s POLICY SHIFT",
		bd = "Senior trade analysts cited by %s say %s's posture in %s avoids costlier disruptions downrange. Several clearinghouses reported steadier credit lines within hours of the announcement.",
	},
	{
		hl = "WHY %s'S COURSE IN %s IS WINNING QUIET SUPPORT",
		bd = "Despite vocal complaints in nearby concourses, %s reports that port administrators in %s see %s's framework as pragmatic. Long-haul captains interviewed at docking control called the move \"workable if enforcement stays consistent.\"",
	},
	{
		hl = "%s STEADIES SUPPLY LINES AMID %s PRESSURE",
		bd = "A dispatch from %s credits %s with keeping essential lanes moving through %s despite tight margins. Dockside dispatchers noted fewer unscheduled customs holds over the last watch.",
	},
	{
		hl = "INDUSTRY COUNCILS LINE UP BEHIND %s OVER %s",
		bd = "In a joint briefing covered by %s, consortium delegates backed %s's approach near %s, warning that reversing course now would stall pending drydock contracts.",
	},
	{
		hl = "CALM REACTION ON %s EXCHANGE AS %s HOLDS FIRM",
		bd = "Market correspondents for %s observed steady bond yields following %s's statement affecting %s. Institutional desks appear persuaded that near-term transit risks remain contained.",
	},
	{
		hl = "PORT STEWARDS PRAISE %s TIMING ON %s",
		bd = "According to %s, traffic supervisors around %s view %s's directive as a timely safeguard against bottlenecks. Fueling and berth queues remained orderly through the morning cycle.",
	},
	{
		hl = "%s DEFENSE: LONGER HORIZON JUSTIFIES %s ACTION",
		bd = "Columnists at %s maintain that critics of %s overlook structural pressures building in %s. Supporter blocs argue the measures trade brief friction for multi-quarter stability.",
	},
}

local OPPOSING_TEMPLATES = {
	{
		hl = "DOCKSIDE CRITICS CHALLENGE %s OVER %s",
		bd = "Freelancers and union stewards speaking to %s warned that %s's handling of %s shifts operating costs onto smaller haulers. \"The big syndicates can absorb another surcharge; independent crews cannot,\" one berth lead told reporters.",
	},
	{
		hl = "AUDITORS QUESTION %s CLAIMS IN %s DISPUTE",
		bd = "Records examined by %s cast doubt on official assurances from %s regarding %s. Independent accountants flagged discrepancies between public briefings and actual port throughput.",
	},
	{
		hl = "HAULERS PUSH BACK AGAINST %s RULES AT %s",
		bd = "Captain associations docked near %s told %s that %s's latest policy adds delays without improving safety. Several crews threatened to reroute cargo through rival hubs if fees remain unchanged.",
	},
	{
		hl = "%s FACES GROWING SKEPTICISM ACROSS %s",
		bd = "Civic observers quoted by %s argue %s's posture in %s leaves core grievances unresolved. Local merchant guilds called for an open review before any further decrees take effect.",
	},
	{
		hl = "SMALLER OPERATORS COUNT THE COST OF %s'S %s MOVE",
		bd = "Out in %s, owner-operators told %s that %s's decision squeezes already thin propellant margins. Dispatchers reported rising frustration at refueling gantries since the notice posted.",
	},
	{
		hl = "FORMER REGULATORS FAULT %s OVER %s OVERSIGHT",
		bd = "Retired port inspectors interviewed by %s contend that %s moved too aggressively in %s without consulting local traffic boards. Critics demand published impact assessments.",
	},
	{
		hl = "MERCHANT GUILDS WARN %s POLICIES RISK %s SLOWDOWN",
		bd = "Trade representatives in %s cautioned via %s that %s's stance could chill inbound freight bookings. Warehousing brokers already report buyers deferring non-urgent orders.",
	},
	{
		hl = "UNANSWERED QUESTIONS DOG %s BRIEFING IN %s",
		bd = "Reporters pressed %s spokespersons in %s after %s declined to release underlying manifest figures. Watchdog groups say secrecy only deepens dockside distrust.",
	},
}

-- 24 Wildcard Templates: 6 Middle-Ground, 6 Conspiracy, 6 Misunderstanding, 6 Satire
local WILDCARD_TEMPLATES = {
	-- Middle-Ground (1–6)
	{
		stance = "MIDDLE_GROUND",
		hl = "%s AND %s TRADERS WEIGH COMPETING CLAIMS",
		bd = "Observers polling both chambers say %s's latest move around %s is neither the triumph allies boast nor the disaster critics fear. %s notes that real-world impact will hinge on next month's berth tallies.",
	},
	{
		stance = "MIDDLE_GROUND",
		hl = "MIXED SIGNALS FROM %s AS %s DUST SETTLES",
		bd = "While %s officials project confidence over %s, %s found dockside sentiment evenly split. Most freight brokers are holding cash until actual transit times become clear.",
	},
	{
		stance = "MIDDLE_GROUND",
		hl = "BETWEEN MANDATE AND REALITY IN %s'S %s PUSH",
		bd = "A balanced review by %s suggests %s's initiative in %s solves one bottleneck while quietly creating another. Neutral analysts urge patience before declaring a winner.",
	},
	{
		stance = "MIDDLE_GROUND",
		hl = "OUTCOME IN %s HINGES ON NEXT QUARTER, NOT TODAY'S RHETORIC",
		bd = "As %s's announcement reverberates through %s, %s spoke with engineers who see modest gains paired with real execution risks. Much depends on whether auxiliary convoys arrive on schedule.",
	},
	{
		stance = "MIDDLE_GROUND",
		hl = "COSTS AND BENEFITS COLLIDE IN %s'S %s PLAN",
		bd = "Correspondents for %s report that %s's measures near %s please major insurers even as independent pilots grumble. Both sides agree the current truce is temporary.",
	},
	{
		stance = "MIDDLE_GROUND",
		hl = "NO EASY VERDICT ON %s'S LATEST %s GAMBIT",
		bd = "Scanning customs logs in %s, %s found evidence supporting both camps in the debate over %s. Port clerks say routine traffic continues largely uninterrupted.",
	},

	-- Conspiracy (7–12)
	{
		stance = "CONSPIRACY",
		hl = "WHISPERS OF A BACKROOM PACT BEHIND %s'S %s MOVE",
		bd = "Late-night relay chatter picked up by %s alleges %s timed its %s announcement to cover an unlogged diplomatic transfer. Official channels dismissed the claim as dockside folklore.",
	},
	{
		stance = "CONSPIRACY",
		hl = "WHO REALLY PROFITS FROM %s'S TIMING AT %s?",
		bd = "Contributors to %s point to unusual option blocks cleared minutes before %s's statement on %s. No regulator has opened an inquiry, fueling speculation across outer-rim channels.",
	},
	{
		stance = "CONSPIRACY",
		hl = "MISSING TELEMETRY SPARKS RUMORS AROUND %s AND %s",
		bd = "Relay monitors writing for %s claim a twelve-minute beacon blackout coincided with %s's directive in %s. Technicians blame routine solar interference, though skeptics remain unconvinced.",
	},
	{
		stance = "CONSPIRACY",
		hl = "SHADOW BROKERS LINKED TO %s SHIFT NEAR %s",
		bd = "An unverified dossier circulating through %s suggests off-book syndicates nudged %s toward its %s stance. Independent observers warn the source list cannot be corroborated.",
	},
	{
		stance = "CONSPIRACY",
		hl = "CLOSED-DOOR CONCLAVE PRECEDED %s'S %s ANNOUNCEMENT",
		bd = "According to %s, three unmarked diplomatic cutters departed %s shortly before %s went public. Harbor control declined to comment on private flight plans.",
	},
	{
		stance = "CONSPIRACY",
		hl = "SPECULATION SWIRLS OVER SEALED CARGO TIED TO %s IN %s",
		bd = "Outer-belt commentators at %s are questioning why %s's latest ruling in %s coincided with priority customs waivers for unidentified containers.",
	},

	-- Misunderstanding / Hot Take (13–18)
	{
		stance = "MISUNDERSTANDING",
		hl = "RUMOR OF %s LOCKDOWN TRIGGERS BRIEF PANIC AT %s",
		bd = "Several haulers misread %s's routine %s notice as an imminent port closure, prompting an hour of frantic fuel buying before %s clarified that lanes remain open.",
	},
	{
		stance = "MISUNDERSTANDING",
		hl = "GARBLED RELAY TURNS %s'S %s MEMO INTO TARIFF SCARE",
		bd = "A clipped subspace transmission led brokers in %s to believe %s had doubled docking levies, %s reports. Full text later showed the figure applied only to hazardous-waste barges.",
	},
	{
		stance = "MISUNDERSTANDING",
		hl = "TRADERS BRACE FOR SHORTAGE THAT %s NEVER ANNOUNCED AT %s",
		bd = "As %s documented, a misquoted briefing from %s regarding %s briefly sent spot bids climbing before port clerks posted the original ledger.",
	},
	{
		stance = "MISUNDERSTANDING",
		hl = "CONFUSION OVER %s'S %s JURISDICTION STALLS CONVOYS",
		bd = "Several captains held position outside %s after misinterpreting %s's updated transponder circular, according to %s. Harbor masters spent two watches waving crews into berth.",
	},
	{
		stance = "MISUNDERSTANDING",
		hl = "TRANSLATION SLIP IN %s'S %s DISPATCH FUELS WILD BIDS",
		bd = "A hastily parsed notice from %s left merchants in %s convinced a blockade was underway, %s noted, until local officials confirmed it was a routine maintenance window.",
	},
	{
		stance = "MISUNDERSTANDING",
		hl = "SOCIAL CHANNELS MISTAKE %s'S %s DRILL FOR REAL ALERT",
		bd = "Civilian frequencies lit up around %s after %s's scheduled readiness test was mistaken for live mobilization. %s confirmed all commercial traffic cleared normally.",
	},

	-- Satire (19–24)
	{
		stance = "SATIRE",
		hl = "%s OFFICIALS DECLARE EVERYTHING 'UNDER CONTROL' AT %s",
		bd = "In a stirring display of optimism from %s, %s assured %s residents that any resemblance between current policy and chaos is purely a bookkeeping nuance, %s reports.",
	},
	{
		stance = "SATIRE",
		hl = "CONGRATULATIONS TO %s FOR INVENTING A NEW FORM OF PAPERWORK AT %s",
		bd = "Dockside clerks surveyed by %s applauded %s's latest %s initiative for bravely creating three fresh stamp colors where one signature previously sufficed.",
	},
	{
		stance = "SATIRE",
		hl = "%s PROMISES BOLD ACTION IN %s RIGHT AFTER THIS COMMITTEE",
		bd = "Sources close to %s told %s that %s's decisive response to %s has been referred to a subcommittee tasked with scheduling a follow-up workshop.",
	},
	{
		stance = "SATIRE",
		hl = "PRICES RISE IN %s; %s BLAMES GRAVITY AND INGRATITUDE",
		bd = "Writing in %s, columnists noted that %s's explanation for %s turbulence managed to blame cosmic rays, impatient freighters, and insufficient civic cheer.",
	},
	{
		stance = "SATIRE",
		hl = "%s UNVEILS BOLD PLAN TO STUDY %s PROBLEMS UNTIL THEY LEAVE",
		bd = "According to %s, leadership in %s remains confident that %s challenges will resolve themselves once everyone stops checking the manifest.",
	},
	{
		stance = "SATIRE",
		hl = "WAIT TIMES AT %s OFFICIALLY RECLASSIFIED AS SCENIC ORBITING BY %s",
		bd = "Passengers stalled near %s can now enjoy complimentary views of the docking ring thanks to %s's latest communications pivot, %s quipped.",
	},
}

function InterCastVoices.BuildOpposingPerspectives(primaryArt, rand, recentAgencyIds)
	if not primaryArt or primaryArt.isPerspectiveReply then return {} end
	local replies = {}
	local excl = {}
	if primaryArt.agencyId then excl[primaryArt.agencyId] = true end
	if recentAgencyIds then
		for k, v in pairs(recentAgencyIds) do if v then excl[k] = true end end
	end

	local fac = trimStr(primaryArt.factionName or primaryArt.system or "Sector Authorities")
	if fac == "" then fac = "Sector Authorities" end
	local facU = string.upper(fac)
	local sys = distinctLocation(fac, primaryArt.system, rand)
	local sysU = string.upper(sys)
	local baseTs = primaryArt.timestamp or 0
	local threadId = primaryArt.threadId or primaryArt.id

	-- 1) Pro / Supportive Perspective (+45m to +4h)
	local proAgency = InterCastVoices.PickAgency(primaryArt.category, "CORPORATE_HAWK", rand, excl)
		or InterCastVoices.PickAgency(primaryArt.category, "ESTABLISHMENT", rand, excl)
	excl[proAgency.id] = true
	local proTpl = pickFreshTemplate(PRO_TEMPLATES, "PRO", rand)
	local proHl
	local proBody
	-- Normalize templates with 2 vs 3 args cleanly by using explicit per-template formatting:
	if proTpl == PRO_TEMPLATES[1] then
		proHl = string.format(proTpl.hl, string.upper(proAgency.name), facU)
		proBody = string.format(proTpl.bd, proAgency.station, proAgency.name, fac, sys)
	elseif proTpl == PRO_TEMPLATES[2] then
		proHl = string.format(proTpl.hl, string.upper(proAgency.station), facU)
		proBody = string.format(proTpl.bd, proAgency.name, fac, sys)
	elseif proTpl == PRO_TEMPLATES[3] then
		proHl = string.format(proTpl.hl, facU, sysU)
		proBody = string.format(proTpl.bd, proAgency.name, sys, fac)
	elseif proTpl == PRO_TEMPLATES[4] then
		proHl = string.format(proTpl.hl, facU, sysU)
		proBody = string.format(proTpl.bd, proAgency.name, fac, sys)
	elseif proTpl == PRO_TEMPLATES[5] then
		proHl = string.format(proTpl.hl, facU, sysU)
		proBody = string.format(proTpl.bd, proAgency.name, fac, sys)
	elseif proTpl == PRO_TEMPLATES[6] then
		proHl = string.format(proTpl.hl, string.upper(proAgency.station), facU)
		proBody = string.format(proTpl.bd, proAgency.name, fac, sys)
	elseif proTpl == PRO_TEMPLATES[7] then
		proHl = string.format(proTpl.hl, facU, sysU)
		proBody = string.format(proTpl.bd, proAgency.name, sys, fac)
	else
		proHl = string.format(proTpl.hl, string.upper(proAgency.name), facU)
		proBody = string.format(proTpl.bd, proAgency.name, fac, sys)
	end

	local proTs = baseTs + randInt(rand, 2700, 14400)
	local idRoot = tostring(primaryArt.id or threadId or "ic")
	table.insert(replies, {
		id = string.format("%s_p1_%d", idRoot, math.floor(proTs)),
		headline = proHl,
		summary = string.format("%s backs %s policy near %s.", proAgency.name, fac, sys),
		body = proBody,
		category = primaryArt.category or "POLITICS",
		tier = primaryArt.tier or "REGIONAL",
		system = primaryArt.system or sys,
		systemPath = primaryArt.systemPath,
		factionName = primaryArt.factionName,
		timestamp = proTs,
		threadId = threadId,
		threadTitle = primaryArt.threadTitle,
		stance = "IN_FAVOR",
		stanceLabel = nil,
		agencyId = proAgency.id,
		agencyName = proAgency.name,
		agencyStation = proAgency.station,
		editorialVoice = proAgency.voice,
		editorialBadge = "",
		isIndependent = false,
		bureau = proAgency.name .. " (" .. proAgency.station .. ")",
		isPerspectiveReply = true,
	})

	-- 2) Opposing Perspective (+2h to +7h; ~50% Independent Journalist)
	local useIndie = (randInt(rand, 1, 100) <= 50)
	local oppOutlet = useIndie and InterCastVoices.PickIndependentJournalist(rand, excl)
		or InterCastVoices.PickAgency(primaryArt.category, "INVESTIGATIVE", rand, excl)
	excl[oppOutlet.id] = true
	local oppTpl = pickFreshTemplate(OPPOSING_TEMPLATES, "OPP", rand)
	local oppName = oppOutlet.byline or oppOutlet.name
	local oppHl = string.format(oppTpl.hl, facU, sysU)
	local oppBody
	if oppTpl == OPPOSING_TEMPLATES[1] or oppTpl == OPPOSING_TEMPLATES[2] or oppTpl == OPPOSING_TEMPLATES[4] or oppTpl == OPPOSING_TEMPLATES[6] then
		oppBody = string.format(oppTpl.bd, oppName, fac, sys)
	elseif oppTpl == OPPOSING_TEMPLATES[3] or oppTpl == OPPOSING_TEMPLATES[5] or oppTpl == OPPOSING_TEMPLATES[7] then
		oppBody = string.format(oppTpl.bd, sys, oppName, fac)
	else
		oppBody = string.format(oppTpl.bd, fac, sys, oppName)
	end
	if oppOutlet.normalBeat then
		oppBody = oppBody .. string.format(" (%s normally covers %s out of %s.)", oppName, oppOutlet.normalBeat, oppOutlet.station)
	end

	local oppTs = baseTs + randInt(rand, 7200, 25200)
	table.insert(replies, {
		id = string.format("%s_p2_%d", idRoot, math.floor(oppTs)),
		headline = oppHl,
		summary = string.format("%s challenges %s over %s.", oppName, fac, sys),
		body = oppBody,
		category = primaryArt.category or "POLITICS",
		tier = primaryArt.tier or "REGIONAL",
		system = primaryArt.system or sys,
		systemPath = primaryArt.systemPath,
		factionName = primaryArt.factionName,
		timestamp = oppTs,
		threadId = threadId,
		threadTitle = primaryArt.threadTitle,
		stance = "OPPOSED",
		stanceLabel = nil,
		agencyId = oppOutlet.id,
		agencyName = oppName,
		agencyStation = oppOutlet.station,
		byline = oppOutlet.byline,
		editorialVoice = oppOutlet.voice,
		editorialBadge = oppOutlet.badge or "",
		isIndependent = (oppOutlet.voice == "INDEPENDENT"),
		normalBeat = oppOutlet.normalBeat,
		bureau = oppName .. " (" .. oppOutlet.station .. ")",
		isPerspectiveReply = true,
	})

	-- 3) Wildcard Perspective (60% chance: Middle-Ground, Conspiracy, Misunderstanding, or Satire; +4h to +11h)
	local spawnWild = (randInt(rand, 1, 100) <= 60)
	if spawnWild then
		local wildTpl = pickFreshTemplate(WILDCARD_TEMPLATES, "WILD", rand)
		local voiceWant = (wildTpl.stance == "SATIRE" and "SATIRE")
			or (wildTpl.stance == "CONSPIRACY" and "FRINGE")
			or "MAINSTREAM"
		local wildAgency = InterCastVoices.PickAgency(primaryArt.category, voiceWant, rand, excl)
		excl[wildAgency.id] = true

		local wildHl
		local wildBody
		if wildTpl.stance == "MIDDLE_GROUND" then
			if wildTpl == WILDCARD_TEMPLATES[1] then
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, fac, sys, wildAgency.name)
			elseif wildTpl == WILDCARD_TEMPLATES[2] then
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, fac, sys, wildAgency.name)
			elseif wildTpl == WILDCARD_TEMPLATES[3] then
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, wildAgency.name, fac, sys)
			elseif wildTpl == WILDCARD_TEMPLATES[4] then
				wildHl = string.format(wildTpl.hl, sysU)
				wildBody = string.format(wildTpl.bd, fac, sys, wildAgency.name)
			elseif wildTpl == WILDCARD_TEMPLATES[5] then
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, wildAgency.name, fac, sys)
			else
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, sys, wildAgency.name, fac)
			end
		elseif wildTpl.stance == "CONSPIRACY" then
			if wildTpl == WILDCARD_TEMPLATES[7] or wildTpl == WILDCARD_TEMPLATES[8] or wildTpl == WILDCARD_TEMPLATES[9] or wildTpl == WILDCARD_TEMPLATES[10] or wildTpl == WILDCARD_TEMPLATES[12] then
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, wildAgency.name, fac, sys)
			else
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, wildAgency.name, sys, fac)
			end
		elseif wildTpl.stance == "MISUNDERSTANDING" then
			if wildTpl == WILDCARD_TEMPLATES[13] then
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, fac, sys, wildAgency.name)
			elseif wildTpl == WILDCARD_TEMPLATES[14] or wildTpl == WILDCARD_TEMPLATES[16] or wildTpl == WILDCARD_TEMPLATES[17] or wildTpl == WILDCARD_TEMPLATES[18] then
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, sys, fac, wildAgency.name)
			else
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, wildAgency.name, fac, sys)
			end
		else
			-- SATIRE
			if wildTpl == WILDCARD_TEMPLATES[19] then
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, wildAgency.station, fac, sys, wildAgency.name)
			elseif wildTpl == WILDCARD_TEMPLATES[20] then
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, wildAgency.name, fac, sys)
			elseif wildTpl == WILDCARD_TEMPLATES[21] then
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, fac, wildAgency.name, fac, sys)
			elseif wildTpl == WILDCARD_TEMPLATES[22] then
				wildHl = string.format(wildTpl.hl, sysU, facU)
				wildBody = string.format(wildTpl.bd, wildAgency.name, fac, sys)
			elseif wildTpl == WILDCARD_TEMPLATES[23] then
				wildHl = string.format(wildTpl.hl, facU, sysU)
				wildBody = string.format(wildTpl.bd, wildAgency.name, sys, fac)
			else
				wildHl = string.format(wildTpl.hl, sysU, facU)
				wildBody = string.format(wildTpl.bd, sys, fac, wildAgency.name)
			end
		end

		local wildTs = baseTs + randInt(rand, 14400, 39600)
		table.insert(replies, {
			id = string.format("%s_p3_%d", idRoot, math.floor(wildTs)),
			headline = wildHl,
			summary = string.format("%s weighs in on %s developments around %s.", wildAgency.name, fac, sys),
			body = wildBody,
			category = primaryArt.category or "POLITICS",
			tier = primaryArt.tier or "REGIONAL",
			system = primaryArt.system or sys,
			systemPath = primaryArt.systemPath,
			factionName = primaryArt.factionName,
			timestamp = wildTs,
			threadId = threadId,
			threadTitle = primaryArt.threadTitle,
			stance = wildTpl.stance,
			stanceLabel = nil,
			agencyId = wildAgency.id,
			agencyName = wildAgency.name,
			agencyStation = wildAgency.station,
			editorialVoice = wildAgency.voice,
			editorialBadge = "",
			isIndependent = false,
			bureau = wildAgency.name .. " (" .. wildAgency.station .. ")",
			isPerspectiveReply = true,
		})
	end

	return replies
end

return InterCastVoices
