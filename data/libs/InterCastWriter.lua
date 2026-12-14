-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

--
-- InterCastWriter: 5-Block Composable Journalism Engine (Plan N - M1)
-- Generates multi-paragraph, zero-meta InterCast dispatches tailored to
-- governance voice, demographic bloc reactions, emotional climate, and
-- continuity callbacks, with an anti-repetition rolling LRU.
--
-- Pure Lua 5.2.2 compatible.
--

local InterCastWriter = {}

local MAX_LRU = 24
local recentFrames = {}
local recentReactions = {}

local function pushLRU(lru, key)
	table.insert(lru, key)
	if #lru > MAX_LRU then
		table.remove(lru, 1)
	end
end

local function inLRU(lru, key)
	for i = 1, #lru do
		if lru[i] == key then return true end
	end
	return false
end

local function pickFresh(list, lru, rand, prefix)
	if not list or #list == 0 then return nil, 1 end
	local n = #list
	if n == 1 then return list[1], 1 end
	local chosenIdx = 1
	for _ = 1, 6 do
		local idx = rand and rand.Integer and rand:Integer(1, n) or math.random(1, n)
		local key = (prefix or "") .. ":" .. tostring(idx)
		chosenIdx = idx
		if not inLRU(lru, key) then
			pushLRU(lru, key)
			return list[idx], idx
		end
	end
	pushLRU(lru, (prefix or "") .. ":" .. tostring(chosenIdx))
	return list[chosenIdx], chosenIdx
end

local function fmtUpper(s, fallback)
	return string.upper(tostring(s or fallback or "GALACTIC"))
end

-- Bureau Voice Register Selection
local BUREAU_VOICES = {
	DEMOCRATIC_DESK = {
		POLITICS = { "InterCast Capitol Desk", "InterCast Political Bureau", "InterCast Parliamentary Watch" },
		MARKET = { "InterCast Capitol Markets", "InterCast Economic Desk" },
		HUMANITARIAN = { "InterCast Civic Relief Desk", "InterCast Public Health Wire" },
		FRONTLINE = { "InterCast Defense Desk", "InterCast Security Bureau" },
		FRONTIER = { "InterCast Colonial Desk", "InterCast Frontier Governance" },
	},
	STATE_WIRE = {
		POLITICS = { "State Information Directorate", "Imperial Press Chancellery", "Central Planning Press" },
		MARKET = { "State Commerce & Supply Bureau", "Central Logistics Wire" },
		HUMANITARIAN = { "Civilian Welfare Directorate", "State Relief Dispatch" },
		FRONTLINE = { "High Command Information Office", "Strategic Defense Wire" },
		FRONTIER = { "Imperial Expansion Chancellery", "Frontier Directorate Wire" },
	},
	FRONTIER_STRINGER = {
		POLITICS = { "InterCast Frontier Stringer", "InterCast Port Watch", "Outer Rim Civic Wire" },
		MARKET = { "InterCast Freight & Port Desk", "Independent Haulers Wire" },
		HUMANITARIAN = { "InterCast Outer Relief Stringer", "Frontier Habitat Watch" },
		FRONTLINE = { "InterCast Rim Security Wire", "Frontier Corridor Watch" },
		FRONTIER = { "InterCast Prospectors Desk", "InterCast Frontier Expansion Wire" },
	},
	FINANCIAL_DESK = {
		POLITICS = { "InterCast Corporate Governance Desk", "InterCast Shareholder Wire" },
		MARKET = { "InterCast Financial Wire", "InterCast Commodities Exchange" },
		HUMANITARIAN = { "InterCast Supply-Chain Desk", "InterCast Relief Logistics" },
		FRONTLINE = { "InterCast Defense Markets", "InterCast Maritime Risk Wire" },
		FRONTIER = { "InterCast Venture & Expansion Wire", "InterCast Frontier Commerce" },
	},
	DEFENSE_DESK = {
		POLITICS = { "InterCast Security Digest", "InterCast Diplomatic Desk" },
		MARKET = { "InterCast War-Risk & Freight Desk", "InterCast Strategic Supply" },
		HUMANITARIAN = { "InterCast Evacuation Watch", "InterCast Humanitarian Corridor" },
		FRONTLINE = { "InterCast Defense Desk", "InterCast Tactical Wire" },
		FRONTIER = { "InterCast Frontier Security", "InterCast Convoy Watch" },
	},
}

function InterCastWriter.SelectVoiceRegister(govModel, tier, category)
	if category == "FRONTLINE" then
		if tier == "MAJOR" and (govModel == "MILITARY_JUNTA" or govModel == "MONARCHY" or govModel == "TECHNOCRACY") then
			return "STATE_WIRE"
		end
		return "DEFENSE_DESK"
	end
	if tier == "REGIONAL" or govModel == "WARLORD" then
		return "FRONTIER_STRINGER"
	end
	if govModel == "CORPORATE" then
		return "FINANCIAL_DESK"
	end
	if govModel == "MILITARY_JUNTA" or govModel == "MONARCHY" or govModel == "TECHNOCRACY" then
		return "STATE_WIRE"
	end
	return "DEMOCRATIC_DESK"
end

local function pickBureau(voice, category, factionName, rand)
	local tbl = BUREAU_VOICES[voice] or BUREAU_VOICES.DEMOCRATIC_DESK
	local list = tbl[category] or tbl.POLITICS
	local base = pickFresh(list, recentFrames, rand, "bur:" .. voice .. ":" .. (category or "POLITICS"))
	if voice == "STATE_WIRE" and factionName and factionName ~= "" then
		return string.format("%s (%s)", base, factionName)
	end
	return base
end

-- Block 4: Demographic Bloc + Emotion Reaction Library
local BLOC_REACTIONS = {
	URBAN = {
		ANGER = {
			"Commuter unions and habitat councils in %s staged noisy plaza rallies overnight, warning that household budgets cannot absorb another round of administrative price shocks.",
			"Consumer advocacy groups across %s's primary orbital habitats accused leadership of balancing ledgers on the backs of ordinary families.",
		},
		DISTRUST = {
			"Civic watchdogs in %s's urban districts expressed open skepticism over official assurances, pointing to months of unmet municipal commitments.",
			"Public transit and habitat associations in %s are demanding independent audits before accepting the capital's latest projections.",
		},
		RELIEF = {
			"Habitat administrators in %s welcomed the breathing room, noting that steadier food and medical deliveries have begun calming household anxiety.",
		},
		DEFAULT = {
			"Urban representatives in %s urged authorities to keep essential habitat costs predictable as regional markets adjust.",
		},
	},
	MINERS = {
		ANGER = {
			"Orbital dockers and ring-belt miners in %s threatened coordinated slowdowns if propellant costs and gantry fees continue squeezing independent crews.",
			"Refinery stewards across %s's extraction belts warned that patience among shift workers has worn thin over rising living costs and stalled infrastructure.",
		},
		DISTRUST = {
			"Belter syndicates in %s dismissed the capital's announcement as familiar rhetoric, noting that promises of cheaper fuel and safer rings have repeatedly fizzled.",
		},
		RELIEF = {
			"Independent mining outfits in %s reported brisker turnarounds at refinery docks as propellant and ore demand stabilized.",
		},
		DEFAULT = {
			"Heavy-extraction guilds in %s are watching refinery quotes and docking tariffs closely before committing new ore barges.",
		},
	},
	MERCHANTS = {
		ANGER = {
			"Commercial freight brokers in %s warned that sudden tariff shifts and port surcharges are already pushing independent haulers toward neighboring jurisdictions.",
			"Merchant guild spokespersons in %s condemned the policy shift as a direct blow to thin cargo margins along regional trade lanes.",
		},
		DISTRUST = {
			"Logistics houses in %s are hedging freight contracts, citing erratic regulatory signals and unresolved customs bottlenecks.",
		},
		RELIEF = {
			"Starport exchange brokers in %s noted firmer forward bookings as predictable docking rules drew independent haulers back to the corridor.",
		},
		DEFAULT = {
			"Trade syndicates in %s are recalibrating route manifests while monitoring customs inspection queues.",
		},
	},
	FRONTIER = {
		ANGER = {
			"Homesteader councils on %s's outer rim accused central planners of ignoring frontier supply lines while expecting colonies to shoulder higher levies.",
			"Outer-system settlers in %s protested that capital directives rarely survive contact with under-supplied frontier docks.",
		},
		DISTRUST = {
			"Frontier delegates in %s voiced quiet cynicism over the latest pledge, recalling prior charters that stalled before a single hull arrived.",
		},
		RELIEF = {
			"Frontier settlers in %s greeted the news cautiously, saying steady convoy traffic matters more than speeches from the core.",
		},
		DEFAULT = {
			"Outer-colony coordinators in %s are pressing for concrete cargo commitments rather than long-range paper charters.",
		},
	},
	MILITARY = {
		ANGER = {
			"Retired patrol officers and garrison veterans in %s criticized what they called half-measures, warning that corsair wings exploit any sign of hesitation.",
		},
		DISTRUST = {
			"Security veterans in %s questioned whether leadership possesses the political will to back patrol commanders with sustained funding.",
		},
		RELIEF = {
			"Garrison commanders in %s welcomed tighter patrol coordination and stronger warrant incentives along outer shipping lanes.",
		},
		DEFAULT = {
			"Defense analysts in %s continue tracking patrol readiness and commercial convoy escort requests across nearby relays.",
		},
	},
}

local function buildReactionParagraph(ctx, rand)
	local sysLabel = ctx.systemName or ctx.factionName or "the sector"
	local blocKey = BLOC_REACTIONS[ctx.dominantBloc or "URBAN"] and (ctx.dominantBloc or "URBAN") or "URBAN"
	local emoKey = ctx.emotion or "DEFAULT"

	if ctx.fearMasked and ctx.voice == "STATE_WIRE" and ctx.tier == "MAJOR" then
		local spinList = {
			"Official communiques from %s stressed unanimous civic backing and orderly port operations, though independent freight crews reported tighter security cordons around outer docks.",
			"State media in %s praised disciplined public cooperation, even as unverified dockside chatter pointed to quiet discontent over rising living expenses.",
		}
		local spin = pickFresh(spinList, recentReactions, rand, "spin")
		return string.format(spin, sysLabel)
	end

	local blocTbl = BLOC_REACTIONS[blocKey]
	local pool = blocTbl[emoKey] or blocTbl.DEFAULT
	local baseReact = string.format(pickFresh(pool, recentReactions, rand, "react:" .. blocKey .. ":" .. emoKey), sysLabel)

	if ctx.rivalName and ctx.rivalName ~= "" and (emoKey == "ANGER" or emoKey == "DISTRUST" or emoKey == "CYNICISM") then
		local rivalQuotes = {
			" Opposition figure %s seized on the uproar, accusing %s of mismanaging core priorities.",
			" Vocal critic %s warned that public patience in %s is nearing a breaking point.",
			" Rival %s called for an immediate review, arguing that %s's leadership has lost credibility.",
		}
		local rq = pickFresh(rivalQuotes, recentReactions, rand, "rivalq")
		local targetRef = ctx.leaderName or ctx.factionName or "the administration"
		if rq:find("patience in %%s") then
			baseReact = baseReact .. string.format(rq, ctx.rivalName, sysLabel)
		else
			baseReact = baseReact .. string.format(rq, ctx.rivalName, targetRef)
		end
	elseif ctx.localOfficialName and ctx.localOfficialName ~= "" then
		local localNotes = {
			" Local official %s urged haulers and residents to remain patient while port schedules stabilize.",
			" %s confirmed that regional authorities are coordinating with starport traffic control to limit disruptions.",
		}
		local ln = pickFresh(localNotes, recentReactions, rand, "locnote")
		baseReact = baseReact .. string.format(ln, ctx.localOfficialName)
	end

	return baseReact
end

local function buildContinuityClause(ctx, rand)
	if ctx.continuityNote and ctx.continuityNote ~= "" then
		return ctx.continuityNote
	end
	local mem = ctx.memory or {}
	if (mem.brokenPledges or 0) > 0 then
		return string.format("The development unfolds under lingering skepticism following %d stalled or abandoned initiative%s earlier in the current administration.",
			mem.brokenPledges, mem.brokenPledges == 1 and "" or "s")
	elseif (mem.recentScandal or 0) > 0 then
		return "Political observers note that trust in official assurances remains bruised after recent corruption leaks."
	end
	local genericContinuity = {
		"Regional correspondents report that commercial traffic and civic debate have intensified across neighboring corridors over the past week.",
		"Analysts tracking the sector say the move reflects weeks of mounting economic and security pressure on local governance.",
		"Port logs indicate that independent pilots and regional syndicates have been bracing for a policy shift since earlier this month.",
	}
	return pickFresh(genericContinuity, recentFrames, rand, "cont")
end

-- Topic Generators (Block 1 Headline + Block 2 Lead + Block 5 Stakes)
local function composePoliticalScandal(ctx, rand)
	local fUp = fmtUpper(ctx.factionName, "SECTOR")
	local sUp = fmtUpper(ctx.systemName, fUp)
	local leader = ctx.leaderName or "Regional Leadership"
	local rival = ctx.rivalName or "opposition lawmakers"
	local sub = ctx.subKind or "LEAK"

	local heads, leads, stakes
	if sub == "BROKEN_PLEDGE" then
		heads = {
			string.format("BROKEN PLEDGE BACKLASH HITS %s OVER STALLED %s", leader:upper(), fmtUpper(ctx.subjectName, "REFORM")),
			string.format("%s FACES MOUNTING ANGER IN %s AS KEY PROMISE FALTERS", fUp, sUp),
			string.format("CREDIBILITY CRISIS DEEPENS FOR %s IN %s", leader:upper(), fUp),
		}
		leads = {
			string.format("Fresh criticism has engulfed %s in %s after %s failed to clear promised milestones on %s.", leader, ctx.factionName or sUp, leader, ctx.subjectName or "regional relief"),
			string.format("Dockside and civic patience snapped in %s this week as %s's flagship %s initiative stalled without tangible relief.", ctx.systemName or ctx.factionName, leader, ctx.subjectName or "policy"),
		}
		stakes = {
			string.format("%s is now rallying critics ahead of the next political cycle, raising the odds of a sharper showdown.", rival),
			"Brokers warn that prolonged legislative paralysis could rattle regional freight commitments and starport investment.",
		}
	elseif sub == "MINOR_CLASH" then
		local parentName = ctx.parentFaction or "central authorities"
		heads = {
			string.format("%s DEFIES %s OVER REGIONAL TAX & PORT MANDATES", fUp, fmtUpper(parentName)),
			string.format("SPHERE FRICTION: %s PUSHES BACK AGAINST %s", sUp, fmtUpper(parentName)),
			string.format("REGIONAL REVOLT BREWS AS %s CHALLENGES %s", leader:upper(), fmtUpper(parentName)),
		}
		leads = {
			string.format("%s of %s openly challenged %s's latest fiscal directives, warning that outer-system starports are being bled dry.", leader, ctx.factionName or sUp, parentName),
			string.format("A sharp rift has opened between %s and %s after %s refused to rubber-stamp new central levies.", ctx.factionName or sUp, parentName, leader),
		}
		stakes = {
			string.format("If %s refuses to compromise, trade corridors linking %s to core markets could face retaliatory customs delays.", parentName, ctx.systemName or ctx.factionName),
			"Neighboring minor governors are watching closely to see whether central authorities concede or tighten oversight.",
		}
	else
		heads = {
			string.format("BACKROOM LEAK ROCKS %s; %s DEMANDS INQUIRY", fUp, fmtUpper(rival)),
			string.format("WHISTLEBLOWER MEMOS EXPOSE LOBBYING DEAL IN %s", sUp),
			string.format("DISTRUST MOUNTS IN %s AMID PROCUREMENT SCANDAL", fUp),
		}
		leads = {
			string.format("Leaked correspondence circulating in %s alleges that insiders close to %s steered lucrative port contracts toward favored syndicates.", ctx.systemName or ctx.factionName, leader),
			string.format("Investigative reporters in %s uncovered quiet backroom concessions linked to %s, triggering sharp condemnation from %s.", ctx.systemName or ctx.factionName, leader, rival),
		}
		stakes = {
			"Independent auditors and opposition blocs are pressing for emergency hearings, keeping institutional confidence brittle.",
			"Equities tied to regional logistics face choppy trading as pilots await formal regulatory fallout.",
		}
	end

	return {
		category = "POLITICS",
		urgent = (sub == "LEAK" or sub == "BROKEN_PLEDGE"),
		headline = pickFresh(heads, recentFrames, rand, "sc_h"),
		summary = pickFresh(leads, recentFrames, rand, "sc_l"),
		lead = pickFresh(leads, recentFrames, rand, "sc_l2"),
		stakes = pickFresh(stakes, recentFrames, rand, "sc_s"),
	}
end

local function composePublicAnger(ctx, rand)
	local fUp = fmtUpper(ctx.factionName, "SECTOR")
	local sUp = fmtUpper(ctx.systemName, fUp)
	local sysLabel = ctx.systemName or ctx.factionName or "the sector"
	local issueLabel = ctx.issueLabel or "living costs and supply shortages"

	local heads = {
		string.format("MASS PROTESTS ERUPT ACROSS %s OVER %s", sUp, fmtUpper(issueLabel)),
		string.format("DOCKWORKERS & CITIZENS RALLY IN %s AS ANGER BOILS OVER", sUp),
		string.format("CIVIC UNREST GROWS IN %s SECTOR; AUTHORITIES ON ALERT", fUp),
	}
	if ctx.fearMasked and ctx.voice == "STATE_WIRE" and ctx.tier == "MAJOR" then
		heads = {
			string.format("%s SECURITY COMMAND ENFORCES ORDERLY PORT PROTOCOLS", fUp),
			string.format("AUTHORITIES IN %s REAFFIRM STABILITY AMID RUMORS", sUp),
		}
	end

	local leads = {
		string.format("Thousands of habitat residents and port workers in %s rallied outside starport concourses over %s, disrupting routine cargo handling.", sysLabel, issueLabel),
		string.format("Mounting frustration over %s spilled into organized boycotts and picket lines across %s's busiest orbital terminals.", issueLabel, sysLabel),
	}
	local stakes = {
		"Unless supply deliveries accelerate or tariffs ease, regional brokers expect tighter berth queues and higher spot prices.",
		"Security patrols have stepped up perimeter checks around starport approaches as political leaders weigh emergency concessions.",
	}

	return {
		category = (ctx.category == "HUMANITARIAN") and "HUMANITARIAN" or "POLITICS",
		urgent = ctx.urgent == true,
		headline = pickFresh(heads, recentFrames, rand, "ang_h"),
		summary = pickFresh(leads, recentFrames, rand, "ang_l"),
		lead = pickFresh(leads, recentFrames, rand, "ang_l2"),
		stakes = pickFresh(stakes, recentFrames, rand, "ang_s"),
	}
end

local function composeGeopoliticalBrinkmanship(ctx, rand)
	local facA = ctx.factionA or ctx.factionName or "Regional Forces"
	local facB = ctx.factionB or ctx.opponentFaction or "Rival Command"
	local sysLabel = ctx.systemName or facA
	local sub = ctx.subKind or "STANDOFF"

	local heads, leads, stakes
	if sub == "ACTIVE_THEATER" then
		heads = {
			string.format("HEAVY SKIRMISHES SHAKE %s AS %s CLASHES WITH %s", fmtUpper(sysLabel), fmtUpper(facA), fmtUpper(facB)),
			string.format("FRONTLINE DISPATCH: %s–%s FIGHTING INTENSIFIES NEAR %s", fmtUpper(facA), fmtUpper(facB), fmtUpper(sysLabel)),
			string.format("CONTESTED CORRIDOR: PATROLS TRADE FIRE IN %s", fmtUpper(sysLabel)),
		}
		leads = {
			string.format("Combat telemetry from %s confirms sustained naval engagements between %s strike wings and %s forces along orbital transit lanes.", sysLabel, facA, facB),
			string.format("Unarmed freighters are detouring around %s as %s and %s battle for control of key hyperlane approaches.", sysLabel, facA, facB),
		}
		stakes = {
			"Military logistics desks are offering elevated hazard pay for blockade-running haulers and enlisted patrol deputies.",
			"Prolonged fighting is stoking war-weariness in homeworld districts while keeping defense contractors busy.",
		}
	elseif sub == "TREATY" then
		heads = {
			string.format("%s AND %s RENEW FRAGILE BORDER ACCORD", fmtUpper(facA), fmtUpper(facB)),
			string.format("DIPLOMATIC THAW: %s–%s TRADE LANES REMAIN OPEN", fmtUpper(facA), fmtUpper(facB)),
		}
		leads = {
			string.format("Envoys representing %s and %s reaffirmed standing non-aggression protocols, keeping core jump corridors open for commercial haulers.", facA, facB),
		}
		stakes = {
			"Despite calm along major beacons, minor-faction prospectors continue testing unaligned systems along the outer rim.",
		}
	else
		heads = {
			string.format("BORDER BRINKMANSHIP: %s–%s STANDOFF ESCALATES", fmtUpper(facA), fmtUpper(facB)),
			string.format("ENVOYS RECALLED AS %s AND %s MASS PATROLS", fmtUpper(facA), fmtUpper(facB)),
			string.format("SHADOW CONFLICT: PROXY RAIDS STRAIN %s–%s FRONTIER", fmtUpper(facA), fmtUpper(facB)),
		}
		leads = {
			string.format("Diplomatic channels between %s and %s have chilled sharply after overlapping survey patrols and mutual accusations of border encroachment.", facA, facB),
			string.format("Military cutters from %s and %s are shadowing commercial convoys along contested frontier relays, raising fears of an open clash.", facA, facB),
		}
		stakes = {
			"Insurers have quietly raised war-risk premiums on border routes while diplomats scramble to avert a formal blockade.",
			"Hawkish blocs in both capitals are using the standoff to demand emergency defense authorizations.",
		}
	end

	return {
		category = (sub == "ACTIVE_THEATER") and "FRONTLINE" or "POLITICS",
		urgent = (sub == "ACTIVE_THEATER" or sub == "STANDOFF"),
		headline = pickFresh(heads, recentFrames, rand, "geo_h_" .. sub),
		summary = pickFresh(leads, recentFrames, rand, "geo_l_" .. sub),
		lead = pickFresh(leads, recentFrames, rand, "geo_l2_" .. sub),
		stakes = pickFresh(stakes, recentFrames, rand, "geo_s_" .. sub),
	}
end

local function composeFrontierExpansion(ctx, rand)
	local fac = ctx.factionName or "Frontier Authority"
	local tgt = ctx.targetName or ctx.systemName or "Outer Rim"
	local staging = ctx.stagingSystemName or ctx.systemName or "Regional Depot"
	local station = ctx.stationName or "Frontier Station"
	local sub = ctx.subKind or "STAGING"

	local heads, leads, stakes
	if sub == "CONVOY_TRANSIT" then
		heads = {
			string.format("BUILDER CONVOY UNDERWAY: %s PUSHES TOWARD %s", fmtUpper(fac), fmtUpper(tgt)),
			string.format("EXPANSION FLEET ON FINAL APPROACH TO %s", fmtUpper(tgt)),
		}
		leads = {
			string.format("Heavy constructor tugs flying %s colors have cleared %s en route to anchor %s in %s.", fac, staging, station, tgt),
		}
		stakes = {
			"Escort wings and rival privateers alike are converging on the corridor as commissioning nears.",
		}
	elseif sub == "NEW_OUTPOST" then
		heads = {
			string.format("NEW FRONTIER HUB: %s COMMISSIONS %s IN %s", fmtUpper(fac), fmtUpper(station), fmtUpper(tgt)),
			string.format("EXPANSION MILESTONE: %s OPENS DOCKS IN %s", fmtUpper(station), fmtUpper(tgt)),
		}
		leads = {
			string.format("%s formally opened %s in %s to commercial traffic, establishing a fresh foothold for refueling, trade, and local contracts.", fac, station, tgt),
		}
		stakes = {
			"Neighboring powers are reassessing patrol boundaries as settlers and prospectors gravitate toward the new hub.",
		}
	else
		local comm = ctx.topCommodity or "metal alloys"
		local tons = tonumber(ctx.tonsNeeded) or 0
		local tonStr = tons > 0 and string.format("%dt of %s", tons, comm) or comm
		heads = {
			string.format("FRONTIER GOLD RUSH: %s DEPOT SEEKS %s FOR %s", fmtUpper(staging), fmtUpper(comm), fmtUpper(tgt)),
			string.format("%s STAGING DRIVE DRAWS HAULERS TO %s", fmtUpper(fac), fmtUpper(staging)),
			string.format("EXPANSION RACE HEATS UP AS %s CLAIMS %s", fmtUpper(fac), fmtUpper(tgt)),
		}
		leads = {
			string.format("Quartermasters in %s are offering steep scarcity premiums (+35%%–+55%%) for %s to assemble %s destined for %s.", staging, tonStr, station, tgt),
			string.format("Independent freighters are flocking to %s after %s opened priority construction tenders for %s in %s.", staging, fac, station, tgt),
		}
		stakes = {
			"Autonomous fleets and independent haulers delivering manifest cargo can accelerate launch schedules before rival factions contest the sector.",
		}
	end

	return {
		category = (sub == "CONVOY_TRANSIT") and "FRONTLINE" or "FRONTIER",
		urgent = (sub == "CONVOY_TRANSIT"),
		headline = pickFresh(heads, recentFrames, rand, "exp_h_" .. sub),
		summary = pickFresh(leads, recentFrames, rand, "exp_l_" .. sub),
		lead = pickFresh(leads, recentFrames, rand, "exp_l2_" .. sub),
		stakes = pickFresh(stakes, recentFrames, rand, "exp_s_" .. sub),
	}
end

local function composeEconomicFallout(ctx, rand)
	local fac = ctx.factionName or "Regional Authority"
	local sysLabel = ctx.systemName or fac
	local sub = ctx.subKind or "TRADE"

	local heads, leads, stakes
	if sub == "DOCKING_FUEL" then
		heads = {
			string.format("HAULERS SOUND OFF OVER %s DOCKING FEES & FUEL COSTS", fmtUpper(sysLabel)),
			string.format("PORT TARIFF SQUEEZE SPARKS FREIGHT DEBATE IN %s", fmtUpper(fac)),
		}
		leads = {
			string.format("Commercial captains docking in %s face sharper berthing charges even as regional depots adjust hydrogen and propellant pricing.", sysLabel),
		}
		stakes = {
			"Long-haul traders are recalculating route margins, weighing cheaper propellant against elevated starport landing fees.",
		}
	elseif sub == "BOUNTY_CRACKDOWN" then
		heads = {
			string.format("BOUNTY HUNTERS CONVERGE ON %s AS WARRANT PAYOUTS SURGE", fmtUpper(sysLabel)),
			string.format("%s RAISES PIRATE BOUNTIES AMID STRICT CUSTOMS SWEEPS", fmtUpper(fac)),
		}
		leads = {
			string.format("Security commissioners in %s have authorized richer pirate bounties alongside tighter transponder and cargo inspections at orbital approaches.", sysLabel),
		}
		stakes = {
			"Licensed bounty deputies report brisk hunting along outer rings, while smugglers face heightened interdiction risk.",
		}
	else
		heads = {
			string.format("MARKET WATCH: %s TRADERS ADJUST TO SHIFTING %s COSTS", fmtUpper(sysLabel), fmtUpper(ctx.issueLabel or "SUPPLY")),
			string.format("FREIGHT BROKERS EYE ARBITRAGE SWINGS IN %s SECTOR", fmtUpper(sysLabel)),
		}
		leads = {
			string.format("Commodity desks in %s logged brisk cargo turnover as independent haulers responded to changing tax and supply pressures.", sysLabel),
		}
		stakes = {
			"Spot spreads across food, propellant, and industrial metals remain sensitive to incoming bulk deliveries.",
		}
	end

	return {
		category = "MARKET",
		urgent = false,
		headline = pickFresh(heads, recentFrames, rand, "eco_h_" .. sub),
		summary = pickFresh(leads, recentFrames, rand, "eco_l_" .. sub),
		lead = pickFresh(leads, recentFrames, rand, "eco_l2_" .. sub),
		stakes = pickFresh(stakes, recentFrames, rand, "eco_s_" .. sub),
	}
end

local function composePollAndConfidence(ctx, rand)
	local fac = ctx.factionName or "Regional Government"
	local sysLabel = ctx.systemName or fac
	local leader = ctx.leaderName or "Incumbent Leadership"
	local govModel = ctx.govModel or "PARLIAMENTARY"
	local approval = math.floor(tonumber(ctx.reportedApproval) or 55)
	local issueLabel = ctx.issueLabel or "cost of living"

	local heads, leads, stakes
	if govModel == "CORPORATE" then
		heads = {
			string.format("SHAREHOLDER SENTIMENT AT %d%% FOR %s BOARD IN %s", approval, fmtUpper(fac), fmtUpper(sysLabel)),
			string.format("QUARTERLY GOVERNANCE BRIEF: %s INVESTORS WEIGH %s", fmtUpper(fac), fmtUpper(issueLabel)),
		}
		leads = {
			string.format("Institutional desks put shareholder confidence in %s at %d%% ahead of upcoming board reviews, with %s dominating analyst calls.", leader, approval, issueLabel),
		}
		stakes = {
			"Dissident directors warn that persistent freight bottlenecks could trigger sharper executive scrutiny at the next AGM.",
		}
	elseif govModel == "MILITARY_JUNTA" or govModel == "MONARCHY" or govModel == "TECHNOCRACY" then
		heads = {
			string.format("STATE DISPATCH: %s COMMAND REPORTS STEADY PUBLIC ORDER IN %s", fmtUpper(fac), fmtUpper(sysLabel)),
			string.format("OFFICIAL BULLETIN PRAISES %s STEWARDSHIP AMID %s DEBATE", leader:upper(), fmtUpper(issueLabel)),
		}
		leads = {
			string.format("Official channels in %s praised %s for maintaining civic discipline and steady starport throughput despite pressure around %s.", fac, leader, issueLabel),
		}
		stakes = {
			"Independent observers outside the capital note that street sentiment on outer stations often diverges sharply from state bulletins.",
		}
	elseif govModel == "WARLORD" then
		heads = {
			string.format("SYNDICATE WATCH: %s HOLDS GRIP ON %s LANES", leader:upper(), fmtUpper(sysLabel)),
		}
		leads = {
			string.format("With no formal polling in %s, port watchers say %s's authority rests on armed escorts and dockside tribute amid %s.", fac, leader, issueLabel),
		}
		stakes = {
			"Rival captains continue probing outer relays for signs of weakness.",
		}
	else
		heads = {
			string.format("PUBLIC POLLING: %s STANDS AT %d%% IN %s", leader:upper(), approval, fmtUpper(fac)),
			string.format("VOTER TRACKER: %s CONFIDENCE MEASURES %d%% OVER %s", fmtUpper(fac), approval, fmtUpper(issueLabel)),
		}
		leads = {
			string.format("New sector polling places public approval for %s at %d%% across %s, with voters citing %s as their foremost concern.", leader, approval, fac, issueLabel),
		}
		stakes = {
			"Opposition campaigners are already targeting undecided frontier districts ahead of the next ballot window.",
		}
	end

	return {
		category = "POLITICS",
		urgent = false,
		headline = pickFresh(heads, recentFrames, rand, "pol_h"),
		summary = pickFresh(leads, recentFrames, rand, "pol_l"),
		lead = pickFresh(leads, recentFrames, rand, "pol_l2"),
		stakes = pickFresh(stakes, recentFrames, rand, "pol_s"),
	}
end

local function composeDirectiveLifecycle(ctx, rand)
	local fac = ctx.factionName or "Regional Government"
	local sysLabel = ctx.systemName or fac
	local leader = ctx.leaderName or "Executive Leadership"
	local dirName = ctx.directiveName or "Strategic Charter"
	local tgt = ctx.targetName or sysLabel
	local stage = ctx.stage or "LAUNCHED"

	local heads, leads, stakes
	if stage == "DELIVERED" then
		heads = {
			string.format("CHARTER DELIVERED: %s COMPLETES %s IN %s", fmtUpper(fac), fmtUpper(dirName), fmtUpper(tgt)),
			string.format("%s FULFILLS %s PLEDGE AT %s", leader:upper(), fmtUpper(dirName), fmtUpper(tgt)),
		}
		leads = {
			string.format("%s formally delivered on the %s initiative as %s entered service in %s.", leader, dirName, ctx.stationName or "new orbital infrastructure", tgt),
		}
		stakes = {
			"Supporters hail the milestone as proof of executive competence, while rivals question the long-term fiscal cost.",
		}
	elseif stage == "BLOCKED" then
		heads = {
			string.format("LEGISLATIVE REBUFF: %s BLOCKS %s", fmtUpper(fac), fmtUpper(dirName)),
			string.format("%s'S %s DEFEATED IN CAPITOL SHOWDOWN", leader:upper(), fmtUpper(dirName)),
		}
		leads = {
			string.format("Lawmakers and power brokers in %s voted down %s proposed by %s, halting immediate implementation.", fac, dirName, leader),
		}
		stakes = {
			"The defeat exposes fragile coalition math and gives opposition figures fresh ammunition on InterCast.",
		}
	else
		heads = {
			string.format("EXECUTIVE INITIATIVE: %s LAUNCHES %s", fmtUpper(fac), fmtUpper(dirName)),
			string.format("%s COMMITS %s TO %s", leader:upper(), fmtUpper(fac), fmtUpper(dirName)),
		}
		leads = {
			string.format("%s authorized %s in %s, directing regional agencies and port authorities to mobilize resources.", leader, dirName, fac),
		}
		stakes = {
			"Independent haulers and local officials are watching closely to see whether the initiative delivers tangible relief.",
		}
	end

	return {
		category = "POLITICS",
		urgent = (ctx.urgent == true),
		headline = pickFresh(heads, recentFrames, rand, "dir_h_" .. stage),
		summary = pickFresh(leads, recentFrames, rand, "dir_l_" .. stage),
		lead = pickFresh(leads, recentFrames, rand, "dir_l2_" .. stage),
		stakes = pickFresh(stakes, recentFrames, rand, "dir_s_" .. stage),
	}
end

local function composePromiseArcBeat(ctx, rand)
	local fac = ctx.factionName or "Regional Authority"
	local sysLabel = ctx.systemName or fac
	local leader = ctx.leaderName or "Executive Leadership"
	local pName = ctx.promiseName or "Civic Reform Pact"
	local benefit = ctx.benefitDesc or "regional price and security relief"
	local tradeoff = ctx.tradeOffDesc or "adjusted regional levies"
	local rival = ctx.rivalName or "opposition lawmakers"
	local stage = ctx.stage or "PLEDGED"
	local branch = ctx.branch or "INIT"
	local pBoost = tonumber(ctx.playerBoost) or 0

	local playerNote = ""
	if pBoost >= 15 then
		playerNote = " Independent pilots and autonomous freighters operating in the sector have visibly reinforced supply and patrol targets."
	end

	local heads, leads, stakes
	local urgent = (ctx.urgent == true)
	local cat = "POLITICS"

	if stage == "PLEDGED" then
		heads = {
			string.format("%s PLEDGES %s FOR %s", leader:upper(), fmtUpper(pName), fmtUpper(fac)),
			string.format("NEW AGENDA IN %s: %s UNVEILS %s", fmtUpper(sysLabel), leader:upper(), fmtUpper(pName)),
		}
		leads = {
			string.format("%s announced the %s in %s, promising %s paired with %s.", leader, pName, fac, benefit, tradeoff),
			string.format("Speaking from %s, %s committed %s to the %s, pairing %s with %s.", sysLabel, leader, fac, pName, benefit, tradeoff),
		}
		stakes = {
			string.format("The proposal now heads for institutional review, where %s has already signaled stiff scrutiny.", rival),
			"Haulers and local port directors are weighing how the trade-off will alter trade margins across nearby systems.",
		}
	elseif stage == "ENACTED" then
		if branch == "COMPROMISED" then
			heads = {
				string.format("COMPROMISE DEAL: %s PASSES SCALED-BACK %s", fmtUpper(fac), fmtUpper(pName)),
				string.format("%s ACCEPTS WATERED-DOWN %s AFTER %s STANDOFF", leader:upper(), fmtUpper(pName), fmtUpper(sysLabel)),
			}
			leads = {
				string.format("After tense negotiations in %s, %s secured a trimmed version of the %s, delivering partial %s alongside moderated %s.", fac, leader, pName, benefit, tradeoff),
			}
			stakes = {
				"Neither supporters nor critics appear satisfied, leaving the measure vulnerable to mid-term backlash.",
			}
		else
			cat = "MARKET"
			heads = {
				string.format("POLICY ENACTED: %s APPROVES %s", fmtUpper(fac), fmtUpper(pName)),
				string.format("%s TAKES EFFECT IN %s FOLLOWING 7-DAY NOTICE", fmtUpper(pName), fmtUpper(sysLabel)),
			}
			leads = {
				string.format("%s cleared institutional hurdles in %s to enact the %s, bringing %s while introducing %s.", leader, fac, pName, benefit, tradeoff),
			}
			stakes = {
				"Pilots and commercial syndicates are adjusting routes and contracts as the 7-day regulatory transition takes hold.",
			}
		end
	elseif stage == "MID_TERM_FRICTION" then
		if branch == "WHISTLEBLOWER_LEAK" then
			urgent = true
			heads = {
				string.format("SCANDAL LEAK: %s INSIDERS ACCUSED OF EXPLOITING %s", fmtUpper(fac), fmtUpper(pName)),
				string.format("WHISTLEBLOWER FILES ROCK %s OVER %s", leader:upper(), fmtUpper(pName)),
			}
			leads = {
				string.format("Leaked port ledgers in %s allege that well-connected syndicates quietly profited from %s while %s failed to curb %s.", sysLabel, pName, leader, tradeoff),
			}
			stakes = {
				string.format("%s is demanding emergency hearings, threatening to derail %s before the end of the term.", rival, pName),
			}
		elseif branch == "STATE_SPIN_CRACK" then
			if ctx.stateSpin then
				heads = {
					string.format("STATE BULLETIN: %s REPORTS SMOOTH PROGRESS ON %s", fmtUpper(fac), fmtUpper(pName)),
				}
				leads = {
					string.format("Official dispatches from %s praised %s's %s for delivering steady %s across core stations.", fac, leader, pName, benefit),
				}
				stakes = {
					"State planners reaffirmed full confidence in ongoing regional compliance.",
				}
			else
				cat = "POLITICS"
				urgent = true
				heads = {
					string.format("PORT UNREST IN %s: CREWS PROTEST %s FALLOUT", fmtUpper(sysLabel), fmtUpper(pName)),
					string.format("DOCKSIDE ANGER MOUNTS IN %s DESPITE CAPITAL BULLETINS", fmtUpper(sysLabel)),
				}
				leads = {
					string.format("Independent freighters and habitat workers in %s staged noisy pickets over %s, contradicting rosy capital claims around %s.", sysLabel, tradeoff, pName),
				}
				stakes = {
					"Local security cutters have tightened cordons around outer docks as simmering resentment spreads.",
				}
			end
		elseif branch == "MINOR_CLASH" then
			local parentName = ctx.parentFaction or "central authorities"
			heads = {
				string.format("%s CLASHES WITH %s OVER %s", fmtUpper(fac), fmtUpper(parentName), fmtUpper(pName)),
				string.format("REGIONAL FRICTION: %s CHALLENGES %s MANDATE", leader:upper(), fmtUpper(parentName)),
			}
			leads = {
				string.format("%s of %s pushed back sharply against %s pressure over %s, warning that local ports cannot sustain %s.", leader, fac, parentName, pName, tradeoff),
			}
			stakes = {
				string.format("The dispute tests how much autonomy %s will tolerate along its outer sphere.", parentName),
			}
		elseif branch == "SUPPLY_RELIEF" then
			cat = "MARKET"
			heads = {
				string.format("MOMENTUM BUILDS FOR %s IN %s AS SUPPLY QUEUES EASE", fmtUpper(pName), fmtUpper(sysLabel)),
				string.format("%s SEES RELIEF UNDER %s", fmtUpper(sysLabel), fmtUpper(pName)),
			}
			leads = {
				string.format("Regional depots in %s report tangible %s under %s's %s, softening early complaints over %s.%s", sysLabel, benefit, leader, pName, tradeoff, playerNote),
			}
			stakes = {
				"If current delivery and patrol pacing holds, the administration stands to claim a clear policy win.",
			}
		else -- PORT_BOYCOTT
			heads = {
				string.format("PORT PUSHBACK: HAULERS & WORKERS PROTEST %s IN %s", fmtUpper(pName), fmtUpper(sysLabel)),
				string.format("BACKLASH GROWS AGAINST %s OVER %s", fmtUpper(pName), fmtUpper(tradeoff)),
			}
			leads = {
				string.format("Commercial captains and dockside unions in %s organized slowdowns against %s, arguing that %s outweighs the promised %s.", sysLabel, pName, tradeoff, benefit),
			}
			stakes = {
				string.format("%s is pressuring %s to repeal or renegotiate the measure before traffic diverts permanently.", rival, leader),
			}
		end
	else -- RESOLVED / BLOCKED
		if branch == "FULFILLED" then
			heads = {
				string.format("PROMISE DELIVERED: %s COMPLETES %s IN %s", leader:upper(), fmtUpper(pName), fmtUpper(fac)),
				string.format("%s HAILS SUCCESS OF %s", fmtUpper(fac), fmtUpper(pName)),
			}
			leads = {
				string.format("%s formally delivered on the %s pledge in %s, locking in %s across regional starports.%s", leader, pName, fac, benefit, playerNote),
			}
			stakes = {
				"Supporters point to the result as proof of steady governance ahead of the next political cycle.",
			}
		elseif branch == "SCANDAL_COLLAPSE" then
			urgent = true
			heads = {
				string.format("PLEDGE COLLAPSES IN SCANDAL: %s ABANDONS %s", leader:upper(), fmtUpper(pName)),
				string.format("%s FALLS INTO CRISIS AS %s UNRAVELS", fmtUpper(fac), fmtUpper(pName)),
			}
			leads = {
				string.format("Amid mounting ethics fallout in %s, %s was forced to scrap the %s, leaving citizens with lingering distrust.%s", fac, leader, pName, ""),
			}
			stakes = {
				string.format("%s is already campaigning on the collapse, demanding accountability at the next cycle.", rival),
			}
		elseif branch == "REPEALED" then
			heads = {
				string.format("POLICY REPEALED: %s BACKS DOWN ON %s", fmtUpper(fac), fmtUpper(pName)),
			}
			leads = {
				string.format("Sustained port protests and coalition pressure forced %s in %s to roll back the %s and unwind %s.", leader, fac, pName, tradeoff),
			}
			stakes = {
				"Rival blocs claim victory while merchants await normalized port tariffs.",
			}
		elseif branch == "BLOCKED" then
			heads = {
				string.format("INITIATIVE BLOCKED: %s REJECTS %s", fmtUpper(fac), fmtUpper(pName)),
			}
			leads = {
				string.format("Lawmakers and power brokers in %s voted down %s's proposed %s before enactment.", fac, leader, pName),
			}
			stakes = {
				string.format("The defeat leaves %s's agenda stalled while %s presses the advantage.", leader, rival),
			}
		else -- STALLED
			heads = {
				string.format("PROMISE STALLED: %s FAILS TO DELIVER %s", leader:upper(), fmtUpper(pName)),
			}
			leads = {
				string.format("Observers note that %s's %s has quietly stalled in %s without achieving its promised %s.", leader, pName, fac, benefit),
			}
			stakes = {
				"Public cynicism is deepening as regional officials brace for the next political showdown.",
			}
		end
	end

	return {
		category = cat,
		urgent = urgent,
		headline = pickFresh(heads, recentFrames, rand, "arc_h_" .. stage .. "_" .. branch),
		summary = pickFresh(leads, recentFrames, rand, "arc_l_" .. stage .. "_" .. branch),
		lead = pickFresh(leads, recentFrames, rand, "arc_l2_" .. stage .. "_" .. branch),
		stakes = pickFresh(stakes, recentFrames, rand, "arc_s_" .. stage .. "_" .. branch),
	}
end

local TOPIC_COMPOSERS = {
	POLITICAL_SCANDAL_DISTRUST = composePoliticalScandal,
	PUBLIC_ANGER_UNREST        = composePublicAnger,
	GEOPOLITICAL_BRINKMANSHIP  = composeGeopoliticalBrinkmanship,
	FRONTIER_EXPANSION         = composeFrontierExpansion,
	ECONOMIC_FALLOUT           = composeEconomicFallout,
	POLL_AND_CONFIDENCE        = composePollAndConfidence,
	DIRECTIVE_LIFECYCLE        = composeDirectiveLifecycle,
	PROMISE_ARC_BEAT           = composePromiseArcBeat,
}

--- Compose a full 5-block InterCast article table.
--- @param ctx table
--- @param rand any
function InterCastWriter.Compose(ctx, rand)
	ctx = ctx or {}
	local tier = (ctx.tier == "REGIONAL") and "REGIONAL" or "MAJOR"
	local topic = ctx.topic or "POLL_AND_CONFIDENCE"
	local composer = TOPIC_COMPOSERS[topic] or composePollAndConfidence

	local core = composer(ctx, rand)
	local category = ctx.category or core.category or "POLITICS"
	local voice = InterCastWriter.SelectVoiceRegister(ctx.govModel or "PARLIAMENTARY", tier, category)
	ctx.voice = voice
	ctx.tier = tier

	local bureau = ctx.bureau or pickBureau(voice, category, ctx.factionName, rand)
	local continuity = buildContinuityClause(ctx, rand)
	local reaction = buildReactionParagraph(ctx, rand)

	local body = string.format("%s %s\n\n%s\n\n%s",
		core.lead or core.summary or "",
		continuity,
		reaction,
		core.stakes or "")

	local agencyName, agencyStation, editorialVoice, editorialBadge, byline, isIndependent, normalBeat
	local okV, InterCastVoices = pcall(require, 'InterCastVoices')
	if okV and InterCastVoices and InterCastVoices.PickAgency then
		local isScandal = (topic == "POLITICAL_SCANDAL_DISTRUST")
			or (ctx.branch == "WHISTLEBLOWER_LEAK")
			or (ctx.subKind == "BROKEN_PLEDGE")
			or (ctx.subKind == "MINOR_CLASH")
		local useIndie = isScandal and rand and rand.Number and (rand:Number(0, 1) < 0.35)
		local outlet
		if useIndie and InterCastVoices.PickIndependentJournalist then
			outlet = InterCastVoices.PickIndependentJournalist(rand, nil)
			if outlet and outlet.normalBeat and InterCastVoices.BuildIndieScoopOpener then
				body = InterCastVoices.BuildIndieScoopOpener(outlet, ctx.promiseName or ctx.subjectName or "local governance irregularities") .. body
			end
		else
			local prefs = { "FACTUAL", "INVESTIGATIVE" }
			if voice == "STATE_WIRE" then
				prefs = { "ESTABLISHMENT" }
			elseif voice == "CORPORATE_WIRE" then
				prefs = { "CORPORATE_HAWK", "FACTUAL" }
			else
				prefs = { "INVESTIGATIVE", "FACTUAL", "SATIRE", "FRINGE" }
			end
			outlet = InterCastVoices.PickAgency(prefs, ctx.govModel, rand, nil)
		end
		if outlet then
			agencyName = outlet.name
			agencyStation = outlet.station
			editorialVoice = outlet.voice
			editorialBadge = outlet.badge
			byline = outlet.byline
			isIndependent = outlet.isIndependent == true
			normalBeat = outlet.normalBeat
			bureau = string.format("%s (%s)", outlet.name, outlet.station)
		end
	end

	return {
		category = category,
		tier = tier,
		headline = core.headline,
		summary = core.summary,
		body = body,
		bureau = bureau,
		agencyName = agencyName,
		agencyStation = agencyStation,
		editorialVoice = editorialVoice,
		editorialBadge = editorialBadge,
		byline = byline,
		isIndependent = isIndependent,
		normalBeat = normalBeat,
		threadId = ctx.threadId,
		threadTitle = ctx.threadTitle,
		beatIndex = ctx.beatIndex,
		urgent = (ctx.urgent ~= nil) and (ctx.urgent == true) or (core.urgent == true),
		factionName = ctx.factionName,
		leaderName = ctx.leaderName,
	}
end

-- Zero-Meta Validator (for automated tests and QA)
local FORBIDDEN_META_PATTERNS = {
	"war score",
	"tension measures",
	"staging at %d+%%",
	"reaches %d+%% staging",
	"through deployment transit",
	"keys to power",
	"noble loyalty",
	"court loyalty falls to",
	"fuel strain",
	"food strain",
	"civil strain",
	"industrial strain",
	"regional strain",
	"rising strain",
	"strain dominating",
	"unrest risk",
	"report card",
}

function InterCastWriter.HasForbiddenMeta(text)
	local lower = string.lower(tostring(text or ""))
	for _, pat in ipairs(FORBIDDEN_META_PATTERNS) do
		if string.find(lower, pat) then
			return true, pat
		end
	end
	return false, nil
end

return InterCastWriter
