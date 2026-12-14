-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

--
-- PoliticalStoryArcs: Pure Lua 5.2.2 Branching Story Arc & Promise Engine (Plan N - M2)
-- Zero C++ engine dependencies so it can be unit-tested standalone or inside PoliticsEngine.
--

local PoliticalStoryArcs = {}

local SECONDS_PER_DAY = 86400

local function clamp(v, lo, hi)
	if v < lo then return lo end
	if v > hi then return hi end
	return v
end

-- 8 Concrete Political Promises with real, noticeable gameplay trade-offs
PoliticalStoryArcs.PROMISE_CATALOG = {
	WATER_FOOD_PACT = {
		id = "WATER_FOOD_PACT",
		name = "Affordable Water & Food Pact",
		axis = "food",
		helpedBloc = "URBAN",
		hurtBloc = "MERCHANTS",
		benefitDesc = "subsidized water, grain, and fresh produce across regional markets",
		tradeOffDesc = "a +3.0% regional tax increase to fund agricultural rebates",
		policy = { foodPriceMult = 0.80, taxDelta = 0.03 },
		actions = { TRADE_FOOD = true, EXPANSION_HABITABLE = true },
	},
	CHEAP_PROPELLANT_PACT = {
		id = "CHEAP_PROPELLANT_PACT",
		name = "Cheap Propellant Initiative",
		axis = "fuel",
		helpedBloc = "MINERS",
		hurtBloc = "MERCHANTS",
		benefitDesc = "lower hydrogen and military fuel prices for regional vessels",
		tradeOffDesc = "sharply higher starport docking and berthing fees (2.4x standard)",
		policy = { fuelPriceMult = 0.80, dockingFeeMult = 2.40 },
		actions = { TRADE_FUEL = true, EXPANSION_FUEL = true },
	},
	CRIME_BOUNTY_CRACKDOWN = {
		id = "CRIME_BOUNTY_CRACKDOWN",
		name = "Law & Order Bounty Drive",
		axis = "civil",
		helpedBloc = "MILITARY",
		hurtBloc = "MERCHANTS",
		benefitDesc = "55% higher pirate bounties and reinforced patrol sweeps",
		tradeOffDesc = "strict customs contraband inspections and a +1.5% security levy",
		policy = { bountyMult = 1.55, contrabandMode = "STRICT", taxDelta = 0.015 },
		actions = { BOUNTY_KILL = true },
	},
	FREE_PORT_COMMERCE = {
		id = "FREE_PORT_COMMERCE",
		name = "Free-Port Commerce Drive",
		axis = "ind",
		helpedBloc = "MERCHANTS",
		hurtBloc = "MILITARY",
		benefitDesc = "halved docking fees (0.5x) and a -2.0% commercial tax cut",
		tradeOffDesc = "looser customs enforcement and trimmed patrol bounty budgets",
		policy = { dockingFeeMult = 0.50, taxDelta = -0.02, contrabandMode = "LOOSE", bountyMult = 0.85 },
		actions = { TRADE_IND = true, TRADE_ANY = true },
	},
	INDUSTRIAL_REFINERY_PUSH = {
		id = "INDUSTRIAL_REFINERY_PUSH",
		name = "Industrial & Refinery Push",
		axis = "ind",
		helpedBloc = "FRONTIER",
		hurtBloc = "MINERS",
		benefitDesc = "18% lower ore, alloy, and industrial machinery prices",
		tradeOffDesc = "tighter shift quotas that raise dockworker and refinery labor friction",
		policy = { indPriceMult = 0.82, laborFriction = true },
		actions = { TRADE_IND = true, EXPANSION_MINING = true },
	},
	FRONTIER_HOMESTEAD_CHARTER = {
		id = "FRONTIER_HOMESTEAD_CHARTER",
		name = "Frontier Homestead Charter",
		axis = "food",
		helpedBloc = "FRONTIER",
		hurtBloc = "URBAN",
		benefitDesc = "a +45% Cartography Finder's Bounty on habitable outer surveys",
		tradeOffDesc = "a +2.0% core tax levy and heightened frontier border friction",
		policy = { cartoBonus = 0.45, cartoTarget = "HABITABLE", taxDelta = 0.02, borderFriction = true },
		actions = { CARTOGRAPHY = true, EXPANSION_ANY = true },
	},
	BORDER_FORTIFICATION = {
		id = "BORDER_FORTIFICATION",
		name = "Border Reclamation & Garrison Surge",
		axis = "defense",
		helpedBloc = "MILITARY",
		hurtBloc = "URBAN",
		benefitDesc = "35% higher security bounties and reinforced frontier garrisons",
		tradeOffDesc = "an emergency +2.5% defense tax levy on commercial hubs",
		policy = { bountyMult = 1.35, taxDelta = 0.025, civilDrain = true },
		actions = { BOUNTY_KILL = true, WAR_SUPPORT = true },
	},
	MEDICAL_HABITAT_RELIEF = {
		id = "MEDICAL_HABITAT_RELIEF",
		name = "Medical & Habitat Relief Pact",
		axis = "civil",
		helpedBloc = "URBAN",
		hurtBloc = "MERCHANTS",
		benefitDesc = "22% lower medicine and atmospheric processor costs",
		tradeOffDesc = "a +16% tariff surcharge on heavy industrial and luxury freight",
		policy = { medPriceMult = 0.78, indPriceMult = 1.16 },
		actions = { TRADE_CIVIL = true, CRISIS_RELIEF = true },
	},
}

PoliticalStoryArcs.PROMISE_ORDER = {
	"WATER_FOOD_PACT",
	"CHEAP_PROPELLANT_PACT",
	"CRIME_BOUNTY_CRACKDOWN",
	"FREE_PORT_COMMERCE",
	"INDUSTRIAL_REFINERY_PUSH",
	"FRONTIER_HOMESTEAD_CHARTER",
	"BORDER_FORTIFICATION",
	"MEDICAL_HABITAT_RELIEF",
}

local FRICTION_BRANCHES = { "PORT_BOYCOTT", "WHISTLEBLOWER_LEAK", "STATE_SPIN_CRACK", "MINOR_CLASH", "SUPPLY_RELIEF" }

--- Evaluate Minor-vs-Parent ideological & governance alignment.
function PoliticalStoryArcs.EvaluateMinorParentAlignment(minorData, parentData, PoliticsModel)
	if not minorData or not parentData or minorData.isMajor then
		return { mode = "INDEPENDENT", clashStyle = "NONE", clashScore = 0 }
	end
	local mParty = (PoliticsModel and PoliticsModel.GetPartyDef) and PoliticsModel.GetPartyDef(minorData.govModel, minorData.rulingPartyId) or { autonomy = 0, order = 0 }
	local pParty = (PoliticsModel and PoliticsModel.GetPartyDef) and PoliticsModel.GetPartyDef(parentData.govModel, parentData.rulingPartyId) or { autonomy = 0, order = 0 }

	local dAuto = math.abs((mParty.autonomy or 0) - (pParty.autonomy or 0))
	local dOrd  = math.abs((mParty.order or 0) - (pParty.order or 0))
	local clashScore = clamp(math.floor((dAuto + dOrd) * 0.42 + (minorData.scandalPenalty or 0) * 0.25 + 0.5), 0, 100)

	local pGov = parentData.govModel or "PARLIAMENTARY"
	local clashStyle = "OPEN_PUSHBACK"
	if pGov == "MILITARY_JUNTA" or pGov == "TECHNOCRACY" then
		clashStyle = "COVERT_FRICTION"
	elseif pGov == "MONARCHY" then
		clashStyle = "NOBLE_ULTIMATUM"
	elseif pGov == "CORPORATE" then
		clashStyle = "SUBSIDIARY_DISPUTE"
	end

	return {
		mode = (clashScore >= 52) and "CLASH" or "ALIGNED",
		clashStyle = clashStyle,
		clashScore = clashScore,
	}
end

--- Choose a promise matched to local strain, active wars, or platform.
function PoliticalStoryArcs.SelectPromiseForFaction(fData, strain, activeCampaigns, rand)
	strain = strain or { fuel = 20, food = 20, ind = 20, civil = 20 }
	local activeSet = {}
	for _, a in ipairs((fData and fData.activeArcs) or {}) do
		if a.stage ~= "RESOLVED" and a.promiseId then
			activeSet[a.promiseId] = true
		end
	end

	local inWar = false
	local fName = fData and fData.name or ""
	for _, c in ipairs(activeCampaigns or {}) do
		if c.factionName == fName or c.opponentFaction == fName then
			inWar = true
			break
		end
	end

	local preferred = {}
	if (strain.fuel or 0) >= 38 then table.insert(preferred, "CHEAP_PROPELLANT_PACT") end
	if (strain.food or 0) >= 38 then table.insert(preferred, "WATER_FOOD_PACT") end
	if (strain.ind or 0) >= 38 then table.insert(preferred, "INDUSTRIAL_REFINERY_PUSH") end
	if (strain.civil or 0) >= 42 then table.insert(preferred, "CRIME_BOUNTY_CRACKDOWN") end
	if (strain.civil or 0) >= 48 then table.insert(preferred, "MEDICAL_HABITAT_RELIEF") end
	if inWar then table.insert(preferred, "BORDER_FORTIFICATION") end
	if fData and (fData.govModel == "CORPORATE" or fData.platformId == "FREE_PORT_DEREGULATION") then
		table.insert(preferred, "FREE_PORT_COMMERCE")
	end
	if fData and (fData.platformId == "DEEP_FRONTIER_SCIENCE" or fData.platformId == "BREADBASKET_RENEWAL") then
		table.insert(preferred, "FRONTIER_HOMESTEAD_CHARTER")
	end

	for _, pid in ipairs(preferred) do
		if not activeSet[pid] then return pid end
	end

	local pool = {}
	for _, pid in ipairs(PoliticalStoryArcs.PROMISE_ORDER) do
		if not activeSet[pid] then table.insert(pool, pid) end
	end
	if #pool == 0 then return nil end
	local idx = (rand and rand.Integer) and rand:Integer(1, #pool) or math.random(1, #pool)
	return pool[idx]
end

local function makePublicStatusForStage(stage, branch)
	if stage == "PLEDGED" then return "Announced" end
	if stage == "ENACTED" then
		return (branch == "COMPROMISED") and "Compromised" or "Enacted"
	end
	if stage == "MID_TERM_FRICTION" then
		if branch == "SUPPLY_RELIEF" then return "Gaining Momentum" end
		return "Facing Pushback"
	end
	if branch == "FULFILLED" then return "Delivered" end
	if branch == "BLOCKED" then return "Blocked" end
	if branch == "REPEALED" then return "Repealed" end
	if branch == "SCANDAL_COLLAPSE" then return "Collapsed" end
	return "Stalled"
end

function PoliticalStoryArcs.CreateArc(fData, promiseId, now, rand, startMode)
	local def = PoliticalStoryArcs.PROMISE_CATALOG[promiseId]
	if not def then return nil end
	now = now or 0
	startMode = startMode or "FRESH"
	local rInt = function(lo, hi)
		return (rand and rand.Integer) and rand:Integer(lo, hi) or math.random(lo, hi)
	end

	local arc = {
		uid = string.format("arc_%s_%s_%d", tostring(fData and fData.name or "fac"):gsub("%s+", "_"), promiseId, math.floor(now)),
		promiseId = promiseId,
		promiseName = def.name,
		axis = def.axis,
		stage = "PLEDGED",
		branch = "INIT",
		beatCount = 0,
		startedAt = now,
		nextBeatAt = now + rInt(5, 14) * SECONDS_PER_DAY,
		progress = 20,
		playerBoost = 0,
		lastPublicStatus = "Announced",
		historyTags = {},
	}

	if startMode == "MID_ENACTED" then
		arc.stage = "ENACTED"
		arc.branch = "PASSED"
		arc.beatCount = 1
		arc.startedAt = now - rInt(16, 32) * SECONDS_PER_DAY
		arc.nextBeatAt = now + rInt(6, 15) * SECONDS_PER_DAY
		arc.progress = rInt(35, 58)
		arc.lastPublicStatus = "Enacted"
		table.insert(arc.historyTags, "ENACTED")
	elseif startMode == "MID_FRICTION" then
		local fb = (fData and not fData.isMajor and fData.parentFaction) and "MINOR_CLASH"
			or ((fData and (fData.govModel == "MILITARY_JUNTA" or fData.govModel == "MONARCHY" or fData.govModel == "TECHNOCRACY")) and "STATE_SPIN_CRACK" or "PORT_BOYCOTT")
		arc.stage = "MID_TERM_FRICTION"
		arc.branch = fb
		arc.beatCount = 2
		arc.startedAt = now - rInt(34, 58) * SECONDS_PER_DAY
		arc.nextBeatAt = now + rInt(5, 14) * SECONDS_PER_DAY
		arc.progress = rInt(40, 68)
		arc.lastPublicStatus = "Facing Pushback"
		table.insert(arc.historyTags, "ENACTED")
		table.insert(arc.historyTags, fb)
	end

	return arc
end

function PoliticalStoryArcs.SeedInitialMemory(fData, now, rand)
	if not fData then return end
	fData.arcMemory = fData.arcMemory or {}
	if #fData.arcMemory > 0 then return end
	local rInt = function(lo, hi)
		return (rand and rand.Integer) and rand:Integer(lo, hi) or math.random(lo, hi)
	end
	local count = rInt(1, 2)
	local outcomes = { "FULFILLED", "STALLED", "REPEALED", "FULFILLED" }
	for i = 1, count do
		local pid = PoliticalStoryArcs.PROMISE_ORDER[rInt(1, #PoliticalStoryArcs.PROMISE_ORDER)]
		local def = PoliticalStoryArcs.PROMISE_CATALOG[pid]
		local outc = outcomes[rInt(1, #outcomes)]
		table.insert(fData.arcMemory, {
			promiseId = pid,
			promiseName = def and def.name or pid,
			outcome = outc,
			resolvedAt = now - rInt(55, 220) * SECONDS_PER_DAY,
		})
	end
end

local function summarizeMemory(arcMemory)
	local broken, scandal, delivered = 0, 0, 0
	for _, m in ipairs(arcMemory or {}) do
		if m.outcome == "SCANDAL_COLLAPSE" then
			scandal = scandal + 1
			broken = broken + 1
		elseif m.outcome == "STALLED" or m.outcome == "REPEALED" or m.outcome == "BLOCKED" then
			broken = broken + 1
		elseif m.outcome == "FULFILLED" then
			delivered = delivered + 1
		end
	end
	return { brokenPledges = broken, recentScandal = scandal, deliveredCount = delivered }
end

local function hasTrait(traitInfo, nameSub)
	if not traitInfo then return false end
	for _, s in ipairs(traitInfo.strengths or {}) do
		if s.name and string.find(s.name, nameSub, 1, true) then return true end
	end
	if traitInfo.flaw and traitInfo.flaw.name and string.find(traitInfo.flaw.name, nameSub, 1, true) then
		return true
	end
	return false
end

--- Advance a Story Arc by one beat, returning { articles = {...}, policyAction = ..., outcome = ... }.
function PoliticalStoryArcs.StepArc(arc, fData, worldCtx, rand, now, forcedBranch)
	if not arc or arc.stage == "RESOLVED" then
		return { articles = {} }
	end
	now = now or 0
	worldCtx = worldCtx or {}
	local def = PoliticalStoryArcs.PROMISE_CATALOG[arc.promiseId]
	if not def then
		arc.stage = "RESOLVED"
		return { articles = {} }
	end

	local rInt = function(lo, hi)
		return (rand and rand.Integer) and rand:Integer(lo, hi) or math.random(lo, hi)
	end
	local rNum = function(lo, hi)
		return (rand and rand.Number) and rand:Number(lo, hi) or (lo + math.random() * (hi - lo))
	end

	local strain = worldCtx.strain or { fuel = 20, food = 20, ind = 20, civil = 20 }
	local op = worldCtx.opinion or { reportedApproval = 55, trueSentiment = 55, fearMasked = false, unrestRisk = 20 }
	local vote = worldCtx.voteResult or { passed = true, margin = 12 }
	local tInfo = worldCtx.traitInfo or {}
	local sincerity = worldCtx.sincerity or "TRUE_BELIEVER"
	local pAlign = worldCtx.parentAlignment or { mode = "INDEPENDENT", clashStyle = "NONE", clashScore = 0 }
	local memSummary = summarizeMemory(fData and fData.arcMemory)

	local baseCtx = {
		topic = "PROMISE_ARC_BEAT",
		tier = (fData and fData.isMajor) and "MAJOR" or "REGIONAL",
		govModel = fData and fData.govModel or "PARLIAMENTARY",
		factionName = fData and fData.name or "Regional Authority",
		parentFaction = fData and fData.parentFaction or nil,
		systemName = worldCtx.systemName or (fData and fData.name) or "Capital",
		systemPath = worldCtx.systemPath,
		leaderName = worldCtx.leaderName,
		rivalName = worldCtx.rivalName,
		localOfficialName = worldCtx.localOfficialName,
		promiseName = def.name,
		benefitDesc = def.benefitDesc,
		tradeOffDesc = def.tradeOffDesc,
		memory = memSummary,
		fearMasked = op.fearMasked == true,
		reportedApproval = op.reportedApproval or 55,
		playerBoost = arc.playerBoost or 0,
	}

	local out = { articles = {}, policyAction = nil, outcome = nil, scandalDelta = 0 }

	if arc.stage == "PLEDGED" then
		local branch = "PASSED"
		if forcedBranch == "BLOCKED" or forcedBranch == "COMPROMISED" or forcedBranch == "PASSED" then
			branch = forcedBranch
		elseif not vote.passed and (arc.playerBoost or 0) < 25 then
			branch = "BLOCKED"
		elseif (vote.margin or 12) <= 6 or hasTrait(tInfo, "Coalition Fracturer") or (not vote.passed and (arc.playerBoost or 0) >= 25) then
			branch = "COMPROMISED"
		end

		arc.beatCount = arc.beatCount + 1
		table.insert(arc.historyTags, branch)

		if branch == "BLOCKED" then
			arc.stage = "RESOLVED"
			arc.branch = "BLOCKED"
			arc.lastPublicStatus = "Blocked"
			out.outcome = "BLOCKED"
			baseCtx.stage = "BLOCKED"
			baseCtx.branch = "BLOCKED"
			baseCtx.dominantBloc = def.hurtBloc
			baseCtx.emotion = "DISTRUST"
			table.insert(out.articles, baseCtx)
		else
			arc.stage = "ENACTED"
			arc.branch = branch
			arc.progress = (branch == "PASSED") and 45 or 32
			arc.nextBeatAt = now + rInt(10, 20) * SECONDS_PER_DAY
			arc.lastPublicStatus = makePublicStatusForStage(arc.stage, branch)
			out.policyAction = {
				kind = "PROMISE_PACKAGE",
				promiseId = def.id,
				scale = (branch == "COMPROMISED") and 0.60 or 1.0,
				reason = def.name,
			}
			baseCtx.stage = "ENACTED"
			baseCtx.branch = branch
			baseCtx.dominantBloc = (branch == "COMPROMISED") and def.hurtBloc or def.helpedBloc
			baseCtx.emotion = (branch == "COMPROMISED") and "DISTRUST" or "RELIEF"
			table.insert(out.articles, baseCtx)
		end
		return out
	end

	if arc.stage == "ENACTED" then
		local branch = "PORT_BOYCOTT"
		if forcedBranch and (forcedBranch == "WHISTLEBLOWER_LEAK" or forcedBranch == "STATE_SPIN_CRACK"
			or forcedBranch == "MINOR_CLASH" or forcedBranch == "SUPPLY_RELIEF" or forcedBranch == "PORT_BOYCOTT") then
			branch = forcedBranch
		elseif (arc.playerBoost or 0) >= 18 or (hasTrait(tInfo, "Logistics Architect") and rNum(0, 1) < 0.65) then
			branch = "SUPPLY_RELIEF"
		elseif sincerity == "DUPLICITOUS" or ((hasTrait(tInfo, "Cartel Entangled") or hasTrait(tInfo, "Scandal Prone")) and rNum(0, 1) < 0.55) then
			branch = "WHISTLEBLOWER_LEAK"
		elseif op.fearMasked and (op.trueSentiment or 55) <= 48 then
			branch = "STATE_SPIN_CRACK"
		elseif fData and not fData.isMajor and pAlign.mode == "CLASH" then
			branch = "MINOR_CLASH"
		elseif (strain[def.axis] or 20) < 30 and rNum(0, 1) < 0.45 then
			branch = "SUPPLY_RELIEF"
		end

		arc.stage = "MID_TERM_FRICTION"
		arc.branch = branch
		arc.beatCount = arc.beatCount + 1
		arc.nextBeatAt = now + rInt(12, 22) * SECONDS_PER_DAY
		arc.lastPublicStatus = makePublicStatusForStage(arc.stage, branch)
		table.insert(arc.historyTags, branch)

		if branch == "SUPPLY_RELIEF" then
			arc.progress = clamp((arc.progress or 40) + 28, 0, 100)
			baseCtx.stage = "MID_TERM_FRICTION"
			baseCtx.branch = "SUPPLY_RELIEF"
			baseCtx.dominantBloc = def.helpedBloc
			baseCtx.emotion = "RELIEF"
			table.insert(out.articles, baseCtx)
		elseif branch == "WHISTLEBLOWER_LEAK" then
			arc.progress = clamp((arc.progress or 40) - 26, 0, 100)
			out.scandalDelta = 18
			baseCtx.stage = "MID_TERM_FRICTION"
			baseCtx.branch = "WHISTLEBLOWER_LEAK"
			baseCtx.dominantBloc = def.hurtBloc
			baseCtx.emotion = "DISTRUST"
			baseCtx.urgent = true
			table.insert(out.articles, baseCtx)
		elseif branch == "STATE_SPIN_CRACK" then
			arc.progress = clamp((arc.progress or 40) - 10, 0, 100)
			-- Two-perspective reporting: MAJOR State Wire spin + REGIONAL port-level unrest
			local spinCtx = {}
			for k, v in pairs(baseCtx) do spinCtx[k] = v end
			spinCtx.tier = "MAJOR"
			spinCtx.stage = "MID_TERM_FRICTION"
			spinCtx.branch = "STATE_SPIN_CRACK"
			spinCtx.stateSpin = true
			spinCtx.dominantBloc = def.helpedBloc
			spinCtx.emotion = "RELIEF"
			table.insert(out.articles, spinCtx)

			local regCtx = {}
			for k, v in pairs(baseCtx) do regCtx[k] = v end
			regCtx.tier = "REGIONAL"
			regCtx.stage = "MID_TERM_FRICTION"
			regCtx.branch = "STATE_SPIN_CRACK"
			regCtx.stateSpin = false
			regCtx.dominantBloc = def.hurtBloc
			regCtx.emotion = "ANGER"
			regCtx.urgent = true
			table.insert(out.articles, regCtx)
		elseif branch == "MINOR_CLASH" then
			arc.progress = clamp((arc.progress or 40) - 14, 0, 100)
			baseCtx.stage = "MID_TERM_FRICTION"
			baseCtx.branch = "MINOR_CLASH"
			baseCtx.clashStyle = pAlign.clashStyle
			baseCtx.dominantBloc = def.hurtBloc
			baseCtx.emotion = "ANGER"
			table.insert(out.articles, baseCtx)
		else -- PORT_BOYCOTT
			arc.progress = clamp((arc.progress or 40) - 16, 0, 100)
			baseCtx.stage = "MID_TERM_FRICTION"
			baseCtx.branch = "PORT_BOYCOTT"
			baseCtx.dominantBloc = def.hurtBloc
			baseCtx.emotion = "ANGER"
			table.insert(out.articles, baseCtx)
		end
		return out
	end

	-- Stage MID_TERM_FRICTION -> RESOLVED
	local score = (arc.progress or 40) + (arc.playerBoost or 0) * 1.15
	if hasTrait(tInfo, "Logistics Architect") or hasTrait(tInfo, "Civic Unifier") or hasTrait(tInfo, "Fiscal Disciplinarian") then
		score = score + 12
	end
	if hasTrait(tInfo, "Bureaucratic Rigid") or hasTrait(tInfo, "Populist Spender") then
		score = score - 12
	end
	score = score - (fData and (fData.scandalPenalty or 0) * 0.45 or 0)

	local outcome = "STALLED"
	if forcedBranch == "FULFILLED" or forcedBranch == "REPEALED" or forcedBranch == "SCANDAL_COLLAPSE" or forcedBranch == "STALLED" then
		outcome = forcedBranch
	elseif arc.branch == "WHISTLEBLOWER_LEAK" and score < 55 then
		outcome = "SCANDAL_COLLAPSE"
	elseif score >= 52 then
		outcome = "FULFILLED"
	elseif arc.branch == "PORT_BOYCOTT" or arc.branch == "MINOR_CLASH" then
		outcome = (rNum(0, 1) < 0.55) and "REPEALED" or "STALLED"
	else
		outcome = "STALLED"
	end

	arc.stage = "RESOLVED"
	arc.branch = outcome
	arc.beatCount = arc.beatCount + 1
	arc.resolvedAt = now
	arc.lastPublicStatus = makePublicStatusForStage("RESOLVED", outcome)
	table.insert(arc.historyTags, outcome)
	out.outcome = outcome

	if outcome ~= "FULFILLED" then
		out.policyAction = {
			kind = "PROMISE_REVERT",
			promiseId = def.id,
			reason = def.name .. " (" .. outcome:lower() .. ")",
		}
	end

	baseCtx.stage = "RESOLVED"
	baseCtx.branch = outcome
	baseCtx.dominantBloc = (outcome == "FULFILLED") and def.helpedBloc or def.hurtBloc
	baseCtx.emotion = (outcome == "FULFILLED") and "RELIEF" or ((outcome == "SCANDAL_COLLAPSE") and "DISTRUST" or "ANGER")
	baseCtx.urgent = (outcome == "SCANDAL_COLLAPSE")
	table.insert(out.articles, baseCtx)

	return out
end

--- Synthesize a zero-meta Opposition Watch blurb from persistent rival & active arc/memory state.
function PoliticalStoryArcs.BuildOppositionWatchBlurb(fData, activeArcs, rand)
	if not fData then return nil end
	local rival = fData.rivals and fData.rivals[1]
	local rivalName = (rival and rival.fullTitleName) or "Opposition critics"
	local mem = summarizeMemory(fData.arcMemory)
	local active = activeArcs and activeArcs[1] or nil

	if active then
		local def = PoliticalStoryArcs.PROMISE_CATALOG[active.promiseId]
		if active.stage == "MID_TERM_FRICTION" and active.branch == "WHISTLEBLOWER_LEAK" then
			return string.format("%s: \"The leaked memos on %s confirm what dockside auditors suspected all along—insiders are cashing in while citizens pay the bill.\"",
				rivalName, def and def.name or active.promiseName)
		elseif active.stage == "MID_TERM_FRICTION" then
			return string.format("%s: \"Leadership promised %s, yet %s is pushing ordinary crews to the breaking point.\"",
				rivalName, def and def.benefitDesc or "relief", def and def.tradeOffDesc or "the surcharge")
		else
			return string.format("%s: \"We will hold this administration to every word of %s—no quiet reversals behind closed doors.\"",
				rivalName, def and def.name or active.promiseName)
		end
	elseif mem.brokenPledges > 0 then
		return string.format("%s: \"After %d stalled or abandoned commitment%s, voters have every reason to demand proof instead of fresh slogans.\"",
			rivalName, mem.brokenPledges, mem.brokenPledges == 1 and "" or "s")
	end

	local pool = {
		string.format("%s: \"Behind the capital's polished bulletins, port operators are bracing for another round of unannounced levies.\"", rivalName),
		string.format("%s: \"Outer stations need reliable freight corridors and predictable law, not backroom favors.\"", rivalName),
	}
	local idx = (rand and rand.Integer) and rand:Integer(1, #pool) or math.random(1, #pool)
	return pool[idx]
end

return PoliticalStoryArcs
