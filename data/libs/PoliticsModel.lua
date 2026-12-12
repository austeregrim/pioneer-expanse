-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

--
-- PoliticsModel: Pure stateless domain logic for Plan M (Governance Models,
-- Sparse Resource Strain & Decay, 5 Demographic Blocs, True vs. Reported Opinion
-- with Repression Fear Mask, Two-Axis Ideological Compass, Institutional Vote Math,
-- Dynamic Platforms, and Issue-Activated Bundled Voting).
--
-- Pure Lua 5.2.2 compatible.
--

local PoliticalNames = require 'PoliticalNames'

local PoliticsModel = {}

local SECONDS_PER_DAY = 86400
PoliticsModel.SECONDS_PER_DAY = SECONDS_PER_DAY

-- Governance models mapping Pioneer Polit::GovType -> 6 playable models + WARLORD
PoliticsModel.GOV_MODEL_INFO = {
	FEDERAL_REPUBLIC = {
		id = "FEDERAL_REPUBLIC",
		label = "Federal Republic",
		execBodyLabel = "Senate",
		termYears = 4,
		maxTerms = 2,
		midtermYears = 2,
		hasElections = true,
		hasFearMask = false,
		freePressWeight = 1.0,
		baseSeats = 100,
	},
	PARLIAMENTARY = {
		id = "PARLIAMENTARY",
		label = "Parliamentary Confederation",
		execBodyLabel = "Parliament",
		termYears = 5,
		maxTerms = 0, -- unlimited
		midtermYears = 0,
		hasElections = true,
		hasFearMask = false,
		freePressWeight = 1.0,
		baseSeats = 100,
	},
	CORPORATE = {
		id = "CORPORATE",
		label = "Corporate Board",
		execBodyLabel = "Board of Directors",
		termYears = 1, -- Annual AGM
		maxTerms = 0,
		midtermYears = 0,
		hasElections = false,
		hasFearMask = true,
		fearMaskFloor = 66,
		freePressWeight = 0.55,
		baseSeats = 100, -- voting shares
	},
	MILITARY_JUNTA = {
		id = "MILITARY_JUNTA",
		label = "Military Junta",
		execBodyLabel = "High Command Council",
		termYears = 0, -- for life
		maxTerms = 0,
		midtermYears = 0,
		hasElections = false,
		hasFearMask = true,
		fearMaskFloor = 82,
		freePressWeight = 0.25,
		baseSeats = 0,
	},
	MONARCHY = {
		id = "MONARCHY",
		label = "Hereditary Monarchy",
		execBodyLabel = "Privy Council",
		termYears = 0, -- for life -> Heir
		maxTerms = 0,
		midtermYears = 0,
		hasElections = false,
		hasFearMask = true,
		fearMaskFloor = 72,
		freePressWeight = 0.45,
		baseSeats = 0,
	},
	TECHNOCRACY = {
		id = "TECHNOCRACY",
		label = "Planned Technocracy",
		execBodyLabel = "Central Committee",
		termYears = 5, -- 5-Year Party Congress
		maxTerms = 0,
		midtermYears = 0,
		hasElections = false,
		hasFearMask = true,
		fearMaskFloor = 74,
		freePressWeight = 0.35,
		baseSeats = 100,
	},
	WARLORD = {
		id = "WARLORD",
		label = "Syndicate / Warlord Rule",
		execBodyLabel = "War Council",
		termYears = 0, -- violent challenge turnover
		maxTerms = 0,
		midtermYears = 0,
		hasElections = false,
		hasFearMask = true,
		fearMaskFloor = 62,
		freePressWeight = 0.20,
		baseSeats = 0,
	},
}

local GOVTYPE_MAP = {
	EARTHDEMOC    = { model = "FEDERAL_REPUBLIC", isColonial = false },
	LIBDEM        = { model = "FEDERAL_REPUBLIC", isColonial = false },
	EARTHCOLONIAL = { model = "FEDERAL_REPUBLIC", isColonial = true  },
	CISSOCDEM     = { model = "PARLIAMENTARY",    isColonial = false },
	CISLIBDEM     = { model = "PARLIAMENTARY",    isColonial = false },
	SOCDEM        = { model = "PARLIAMENTARY",    isColonial = false },
	CORPORATE     = { model = "CORPORATE",        isColonial = false },
	PLUTOCRATIC   = { model = "CORPORATE",        isColonial = false },
	EARTHMILDICT  = { model = "MILITARY_JUNTA",   isColonial = false },
	MILDICT1      = { model = "MILITARY_JUNTA",   isColonial = false },
	MILDICT2      = { model = "MILITARY_JUNTA",   isColonial = false },
	EMPIREMILDICT = { model = "MILITARY_JUNTA",   isColonial = false },
	EMPIRERULE    = { model = "MONARCHY",         isColonial = false },
	COMMUNIST     = { model = "TECHNOCRACY",      isColonial = false },
	DISORDER      = { model = "WARLORD",          isColonial = false },
	NONE          = { model = nil,                isColonial = false },
	INVALID       = { model = nil,                isColonial = false },
}

function PoliticsModel.MapGovType(govType, factionName)
	local gt = govType and string.upper(tostring(govType)) or "NONE"
	if gt == "NONE" or gt == "INVALID" then
		return nil, false
	end
	if factionName then
		local lower = string.lower(tostring(factionName))
		if string.find(lower, "scientific") or string.find(lower, "technoc") or string.find(lower, "academy") then
			return "TECHNOCRACY", false
		end
	end
	local entry = GOVTYPE_MAP[gt]
	if entry then
		return entry.model, entry.isColonial
	end
	return "PARLIAMENTARY", false
end

-- Commodity -> Strain Axis mapping
PoliticsModel.COMMODITY_STRAIN_AXIS = {
	hydrogen             = "fuel",
	military_fuel        = "fuel",
	liquid_oxygen        = "fuel",
	grain                = "food",
	animal_meat          = "food",
	fruit_and_veg        = "food",
	water                = "food",
	live_animals         = "food",
	fertilizer           = "food",
	carbon_ore           = "ind",
	metal_ore            = "ind",
	metal_alloys         = "ind",
	precious_metals      = "ind",
	industrial_machinery = "ind",
	mining_machinery     = "ind",
	farm_machinery       = "ind",
	computers            = "ind",
	plastics             = "ind",
	robots               = "ind",
	chemicals            = "ind",
	medicines            = "civil",
	consumer_goods       = "civil",
	air_processors       = "civil",
	textiles             = "civil",
	liquor               = "civil",
	hand_weapons         = "civil",
	battle_weapons       = "civil",
	nerve_gas            = "civil",
	narcotics            = "civil",
	slaves               = "civil",
}

-- Crisis type -> daily strain delta across the 4 axes
PoliticsModel.CRISIS_STRAIN_EFFECTS = {
	FAMINE        = { fuel = 0.2, food = 2.2, ind = 0.2, civil = 1.1 },
	OUTBREAK      = { fuel = 0.1, food = 0.7, ind = 0.3, civil = 1.8 },
	BLOCKADE      = { fuel = 1.4, food = 1.2, ind = 1.4, civil = 1.1 },
	EMBARGO       = { fuel = 0.9, food = 0.8, ind = 1.3, civil = 0.6 },
	LABOR_STRIKE  = { fuel = 0.7, food = 0.3, ind = 2.0, civil = 1.0 },
	INSURGENCY    = { fuel = 0.4, food = 0.4, ind = 0.6, civil = 2.2 },
	PIRATE_RAID   = { fuel = 0.6, food = 0.3, ind = 0.5, civil = 1.2 },
	TARIFF_WAR    = { fuel = 0.4, food = 0.4, ind = 1.1, civil = 0.5 },
	MINERAL_RUSH  = { fuel = 0.5, food = 0.2, ind = -0.6, civil = 0.2 },
	SUPPLY_GLUT   = { fuel = -0.5, food = -0.6, ind = -0.5, civil = -0.3 },
	PEACE_SUMMIT  = { fuel = -0.2, food = -0.2, ind = -0.2, civil = -0.6 },
}

local function clamp(v, lo, hi)
	if v < lo then return lo end
	if v > hi then return hi end
	return v
end

-- Deterministic baseline strain from system seed + governance + lawlessness (0 bytes saved)
function PoliticsModel.GetBaselineStrain(sysSeed, govModel, lawlessness)
	local rand = PoliticalNames.NewRand("STRAIN:" .. tostring(sysSeed or 1))
	local law = clamp(tonumber(lawlessness) or 0.25, 0, 1)
	local base = 12 + law * 18
	if govModel == "WARLORD" then
		base = base + 10
	elseif govModel == "TECHNOCRACY" then
		base = base + 3
	end
	return {
		fuel  = clamp(math.floor(base + rand:Number(-5, 9) + 0.5), 4, 48),
		food  = clamp(math.floor(base + rand:Number(-5, 9) + 0.5), 4, 48),
		ind   = clamp(math.floor(base + rand:Number(-5, 9) + 0.5), 4, 48),
		civil = clamp(math.floor(base + rand:Number(-5, 11) + 0.5), 4, 52),
	}
end

-- Lazy exponential decay toward baseline; returns decayed table + shouldPrune boolean
function PoliticsModel.DecayStrainRecord(rec, baseline, now, halfLifeDays)
	if not rec then
		return { fuel = baseline.fuel, food = baseline.food, ind = baseline.ind, civil = baseline.civil }, true
	end
	local hl = halfLifeDays or 28.0
	local dtDays = math.max(0, ((now or 0) - (rec.updatedAt or (now or 0))) / SECONDS_PER_DAY)
	local factor = (dtDays > 0) and math.pow(0.5, dtDays / hl) or 1.0

	local fuel  = clamp(baseline.fuel  + ((rec.fuel  or baseline.fuel)  - baseline.fuel)  * factor, 0, 100)
	local food  = clamp(baseline.food  + ((rec.food  or baseline.food)  - baseline.food)  * factor, 0, 100)
	local ind   = clamp(baseline.ind   + ((rec.ind   or baseline.ind)   - baseline.ind)   * factor, 0, 100)
	local civil = clamp(baseline.civil + ((rec.civil or baseline.civil) - baseline.civil) * factor, 0, 100)

	local maxDiff = math.max(
		math.abs(fuel - baseline.fuel),
		math.abs(food - baseline.food),
		math.abs(ind - baseline.ind),
		math.abs(civil - baseline.civil)
	)
	return { fuel = fuel, food = food, ind = ind, civil = civil }, (maxDiff < 0.75)
end

-- 5 Demographic Blocs (Layer 6)
-- Two-axis compass: autonomy (-100 Collectivist .. +100 Autonomist), order (-100 Open/Market .. +100 Order/Security)
PoliticsModel.BLOC_DEFS = {
	URBAN = {
		id = "URBAN",
		label = "Urban Core & Habitat Citizens",
		autonomy = -55,
		order = 15,
		alwaysVoterFrac = 0.36,
		conditionalVoterFrac = 0.44,
		apatheticFrac = 0.20,
		activationAxes = { food = 52, civil = 58 },
		strainWeights = { fuel = 0.15, food = 0.45, ind = 0.10, civil = 0.30 },
		stances = {
			fuel_subsidy = 15,
			food_tax = 35,          -- backs shared food/relief funding when strain is low
			border_defense = 5,
			expansion_focus = 10,
			trade_deregulation = -15,
		},
	},
	MINERS = {
		id = "MINERS",
		label = "Industrial Miners & Orbital Dockers",
		autonomy = 45,
		order = -10,
		alwaysVoterFrac = 0.35,
		conditionalVoterFrac = 0.48,
		apatheticFrac = 0.17,
		activationAxes = { fuel = 55, ind = 60 },
		strainWeights = { fuel = 0.45, food = 0.15, ind = 0.30, civil = 0.10 },
		stances = {
			fuel_subsidy = 85,
			food_tax = -80,         -- strongly opposes Grain/Food taxes (they import food)
			border_defense = 10,
			expansion_focus = 35,
			trade_deregulation = 20,
		},
	},
	MERCHANTS = {
		id = "MERCHANTS",
		label = "Merchants & Port Operators",
		autonomy = 30,
		order = -50,
		alwaysVoterFrac = 0.38,
		conditionalVoterFrac = 0.42,
		apatheticFrac = 0.20,
		activationAxes = { ind = 55, civil = 55 },
		strainWeights = { fuel = 0.25, food = 0.15, ind = 0.35, civil = 0.25 },
		stances = {
			fuel_subsidy = 25,
			food_tax = -40,
			border_defense = -10,
			expansion_focus = 45,
			trade_deregulation = 85,
		},
	},
	FRONTIER = {
		id = "FRONTIER",
		label = "Frontier Colonists & Homesteaders",
		autonomy = 75,
		order = -20,
		alwaysVoterFrac = 0.32,
		conditionalVoterFrac = 0.48,
		apatheticFrac = 0.20,
		activationAxes = { fuel = 58, food = 58, civil = 62 },
		strainWeights = { fuel = 0.30, food = 0.35, ind = 0.15, civil = 0.20 },
		stances = {
			fuel_subsidy = 55,
			food_tax = -60,
			border_defense = 25,
			expansion_focus = 80,
			trade_deregulation = 40,
		},
	},
	MILITARY = {
		id = "MILITARY",
		label = "Military & Security Veterans",
		autonomy = -20,
		order = 80,
		alwaysVoterFrac = 0.40,
		conditionalVoterFrac = 0.42,
		apatheticFrac = 0.18,
		activationAxes = { civil = 52, fuel = 65 },
		strainWeights = { fuel = 0.25, food = 0.15, ind = 0.20, civil = 0.40 },
		stances = {
			fuel_subsidy = 30,
			food_tax = 10,
			border_defense = 90,
			expansion_focus = 20,
			trade_deregulation = -45,
		},
	},
}

-- Derive normalized 5-bloc weights summing to 1.0 from system properties
function PoliticsModel.DeriveSystemBlocs(sysInfo)
	sysInfo = sysInfo or {}
	local pop = tonumber(sysInfo.population) or 0.1 -- in billions (Pioneer convention)
	local hasRings = sysInfo.hasRings == true
	local hasGasGiant = sysInfo.hasGasGiant == true
	local hasEarthLike = sysInfo.hasEarthLike == true
	local stationCount = math.max(1, tonumber(sysInfo.stationCount) or 1)
	local isBorder = sysInfo.isBorder == true
	local govModel = sysInfo.govModel or "PARLIAMENTARY"

	local w = {
		URBAN     = 0.15 + math.min(0.45, pop * 0.12) + (hasEarthLike and 0.15 or 0),
		MINERS    = 0.15 + (hasRings and 0.22 or 0) + (hasGasGiant and 0.12 or 0) + ((pop < 0.5) and 0.10 or 0),
		MERCHANTS = 0.12 + math.min(0.25, stationCount * 0.05),
		FRONTIER  = 0.10 + ((pop < 0.15) and 0.30 or ((pop < 1.0) and 0.12 or 0)),
		MILITARY  = 0.10 + (isBorder and 0.18 or 0) + ((govModel == "MILITARY_JUNTA") and 0.18 or 0),
	}

	local sum = w.URBAN + w.MINERS + w.MERCHANTS + w.FRONTIER + w.MILITARY
	if sum <= 0 then sum = 1 end
	for k, v in pairs(w) do
		w[k] = v / sum
	end
	return w
end

-- Compute True Private Sentiment vs. Reported Public Approval (including Fear Mask)
function PoliticsModel.ComputeSystemOpinion(strain, blocs, govModel, taxRate, opinionDelta, maskBroken, sysSeed)
	strain = strain or { fuel = 15, food = 15, ind = 15, civil = 15 }
	blocs = blocs or { URBAN = 0.25, MINERS = 0.25, MERCHANTS = 0.20, FRONTIER = 0.15, MILITARY = 0.15 }
	local weightedStrain = 0
	for blocId, share in pairs(blocs) do
		local def = PoliticsModel.BLOC_DEFS[blocId]
		if def and share > 0 then
			local bs = (strain.fuel or 0) * def.strainWeights.fuel
				+ (strain.food or 0) * def.strainWeights.food
				+ (strain.ind or 0) * def.strainWeights.ind
				+ (strain.civil or 0) * def.strainWeights.civil
			weightedStrain = weightedStrain + bs * share
		end
	end

	local taxPenalty = math.max(0, ((tonumber(taxRate) or 0.08) - 0.10) * 140)
	local rawTrue = 84.0 - (weightedStrain * 0.92) - taxPenalty + (tonumber(opinionDelta) or 0)
	local trueSentiment = clamp(math.floor(rawTrue + 0.5), 0, 100)

	local topIssue = "civil"
	local topVal = -1
	for _, ax in ipairs({ "fuel", "food", "ind", "civil" }) do
		if (strain[ax] or 0) > topVal then
			topVal = strain[ax] or 0
			topIssue = ax
		end
	end

	local gInfo = PoliticsModel.GOV_MODEL_INFO[govModel or "PARLIAMENTARY"] or PoliticsModel.GOV_MODEL_INFO.PARLIAMENTARY
	local rand = PoliticalNames.NewRand("OPIN:" .. tostring(sysSeed or 1))
	local reportedApproval
	local fearMasked = false

	if gInfo.hasFearMask and not maskBroken then
		local floor = gInfo.fearMaskFloor or 72
		if trueSentiment < floor then
			fearMasked = true
			local maskSpread = (govModel == "MILITARY_JUNTA") and 14 or 10
			reportedApproval = clamp(math.floor(floor + (trueSentiment * 0.14) + rand:Number(-2, maskSpread * 0.5) + 0.5), floor, 96)
		else
			reportedApproval = clamp(math.floor(trueSentiment + rand:Number(-2, 4) + 0.5), 0, 100)
		end
	else
		-- Democracies/Confederations: realistic polling noise + shy frontier populist error
		local frontierShare = blocs.FRONTIER or 0
		local shyBias = frontierShare * 8.5
		local noise = rand:Number(-4, 4)
		reportedApproval = clamp(math.floor(trueSentiment + shyBias + noise + 0.5), 0, 100)
	end

	local maskGap = math.max(0, reportedApproval - trueSentiment)
	local unrestRisk = clamp(math.floor((100 - trueSentiment) * 0.85 + ((strain.civil or 0) * 0.25) - 10 + 0.5), 0, 100)

	return {
		trueSentiment = trueSentiment,
		reportedApproval = reportedApproval,
		fearMasked = fearMasked,
		maskGap = maskGap,
		unrestRisk = unrestRisk,
		topIssue = topIssue,
	}
end

-- Parties / Coalitions / Cliques / Court Factions / Wings by Governance Model (Section 7.2)
PoliticsModel.PARTIES_BY_MODEL = {
	FEDERAL_REPUBLIC = {
		{ id = 1, name = "Federal Union Party",       autonomy = -55, order = 15,  focus = "Core Stability & Science" },
		{ id = 2, name = "Frontier Sovereignty Party", autonomy = 65,  order = 25,  focus = "Low Tax, Energy & Defense" },
		{ id = 3, name = "Frontier Independents",     autonomy = 80,  order = -20, focus = "Regional Autonomy" },
	},
	PARLIAMENTARY = {
		{ id = 1, name = "Social Democratic Alliance", autonomy = -50, order = 5,   focus = "Welfare & Relief" },
		{ id = 2, name = "Free Worlds Liberals",       autonomy = 25,  order = -55, focus = "Open Trade & Deregulation" },
		{ id = 3, name = "Industrial Labor Bloc",      autonomy = -25, order = -10, focus = "Miners, Dockers & Fuel" },
		{ id = 4, name = "Colonial Heritage",          autonomy = 55,  order = 50,  focus = "Defense & Tradition" },
		{ id = 5, name = "Science Caucus",             autonomy = -40, order = -25, focus = "Deep Frontier Research" },
	},
	CORPORATE = {
		{ id = 1, name = "Extraction Hardliners",      autonomy = 40,  order = 20,  focus = "Ore, Fuel & Margin Expansion" },
		{ id = 2, name = "Dividend Hawks",             autonomy = 20,  order = -45, focus = "Quarterly ROI & Tax Cuts" },
		{ id = 3, name = "Acquisitions Division",      autonomy = -15, order = 35,  focus = "Mergers & Frontier Takeovers" },
	},
	MILITARY_JUNTA = {
		{ id = 1, name = "Fleet Hardliners",           autonomy = -30, order = 85,  focus = "Naval Readiness & Borders" },
		{ id = 2, name = "Internal Security",          autonomy = -65, order = 90,  focus = "Contraband & Surveillance" },
		{ id = 3, name = "State Oligarchs",            autonomy = 25,  order = 45,  focus = "Resource Monopolies" },
	},
	MONARCHY = {
		{ id = 1, name = "Crown Centralists",          autonomy = -60, order = 65,  focus = "Imperial Authority" },
		{ id = 2, name = "Ducal Autonomists",          autonomy = 65,  order = 35,  focus = "Noble House Privileges" },
		{ id = 3, name = "Chartered Guilds",           autonomy = 20,  order = -30, focus = "Royal Trade Monopolies" },
	},
	TECHNOCRACY = {
		{ id = 1, name = "Orthodox Planners",          autonomy = -75, order = 45,  focus = "Central Quotas & Stability" },
		{ id = 2, name = "Pragmatic Reformers",        autonomy = -10, order = -20, focus = "Supply Efficiency & Trade" },
		{ id = 3, name = "Frontier Visionaries",       autonomy = 20,  order = -15, focus = "Deep Space Megaprojects" },
	},
	WARLORD = {
		{ id = 1, name = "Raider Captains",            autonomy = 80,  order = -40, focus = "Plunder & Convoy Raids" },
		{ id = 2, name = "Black-Market Brokers",       autonomy = 60,  order = -75, focus = "Free-Port Contraband" },
		{ id = 3, name = "Enforcer Cadre",             autonomy = 35,  order = 40,  focus = "Turf Control & Tribute" },
	},
}

function PoliticsModel.GetPartyDef(govModel, partyId)
	local list = PoliticsModel.PARTIES_BY_MODEL[govModel or "FEDERAL_REPUBLIC"] or PoliticsModel.PARTIES_BY_MODEL.FEDERAL_REPUBLIC
	return list[partyId or 1] or list[1]
end

-- Build initial institutional seat/share/Key-to-Power state for a faction
function PoliticsModel.InitialInstitutionalState(govModel, rulingPartyId, rand)
	local parties = PoliticsModel.PARTIES_BY_MODEL[govModel] or PoliticsModel.PARTIES_BY_MODEL.FEDERAL_REPUBLIC
	local n = #parties
	local rId = clamp(rulingPartyId or 1, 1, n)

	if govModel == "FEDERAL_REPUBLIC" then
		local p1 = rand:Integer(38, 56)
		local p3 = rand:Integer(3, 10)
		local p2 = 100 - p1 - p3
		if rId == 2 then
			p1, p2 = p2, p1
		end
		local seats = { p1, p2, p3 }
		return {
			seats = seats,
			coalition = { rId },
			gridlock = (seats[rId] or p1) <= 50,
		}
	elseif govModel == "PARLIAMENTARY" then
		-- Multi-party coalition: no single party > 50 seats
		local seats = {}
		local lead = rand:Integer(30, 41)
		seats[rId] = lead
		local rem = 100 - lead
		local otherIds = {}
		for i = 1, n do
			if i ~= rId then table.insert(otherIds, i) end
		end
		for idx, pid in ipairs(otherIds) do
			if idx == #otherIds then
				seats[pid] = math.max(4, rem)
			else
				local take = clamp(math.floor(rem / (#otherIds - idx + 1) + rand:Integer(-4, 4)), 5, rem - (#otherIds - idx) * 4)
				seats[pid] = take
				rem = rem - take
			end
		end
		-- Pick junior partner(s) until coalition > 50
		local coalition = { rId }
		local total = seats[rId]
		for _, pid in ipairs(otherIds) do
			if total <= 50 then
				table.insert(coalition, pid)
				total = total + (seats[pid] or 0)
			end
		end
		return {
			seats = seats,
			coalition = coalition,
			gridlock = false,
		}
	elseif govModel == "CORPORATE" or govModel == "TECHNOCRACY" then
		local lead = rand:Integer(42, 58)
		local rem = 100 - lead
		local sA = math.floor(rem * 0.55)
		local sB = rem - sA
		local seats = { sA, sB, sB }
		seats[rId] = lead
		local other1 = (rId % 3) + 1
		local other2 = ((rId + 1) % 3) + 1
		seats[other1] = sA
		seats[other2] = sB
		return {
			seats = seats,
			coalition = { rId },
			badQuarters = 0,
		}
	elseif govModel == "MILITARY_JUNTA" then
		return {
			keys = {
				military = rand:Integer(62, 82),
				security = rand:Integer(60, 80),
				economic = rand:Integer(55, 78),
			},
			seats = { 40, 35, 25 },
			coalition = { rId },
		}
	elseif govModel == "MONARCHY" then
		return {
			nobleLoyalty = rand:Integer(64, 86),
			seats = { 45, 30, 25 },
			coalition = { rId },
		}
	else
		return {
			warlordDominance = rand:Integer(55, 80),
			seats = { 45, 30, 25 },
			coalition = { rId },
		}
	end
end

-- Section 9: Institutional Gatekeeping & Vote Math
function PoliticsModel.EvaluateInstitutionalVote(govModel, inst, rulingPartyId, proposal)
	proposal = proposal or {}
	inst = inst or {}
	local parties = PoliticsModel.PARTIES_BY_MODEL[govModel] or PoliticsModel.PARTIES_BY_MODEL.FEDERAL_REPUBLIC
	local autTarget = proposal.autonomyTarget or 0
	local ordTarget = proposal.orderTarget or 0
	local strainUrgency = proposal.strainUrgency or 0
	local whip = proposal.leaderWhipBonus or 8
	local scandal = proposal.scandalPenalty or 0
	local lobby = proposal.lobbyingModifier or 0

	if govModel == "FEDERAL_REPUBLIC" or govModel == "PARLIAMENTARY" or govModel == "CORPORATE" or govModel == "TECHNOCRACY" then
		local seats = inst.seats or { 55, 45 }
		local yesVotes = 0
		local coalSet = {}
		for _, cid in ipairs(inst.coalition or { rulingPartyId or 1 }) do
			coalSet[cid] = true
		end
		for pid, pDef in ipairs(parties) do
			local pSeats = seats[pid] or 0
			if pSeats > 0 then
				local dist = math.abs((pDef.autonomy or 0) - autTarget) + math.abs((pDef.order or 0) - ordTarget)
				local align = 32 - (dist * 0.25)
				local isCoal = coalSet[pid] == true
				local score = align + strainUrgency + (isCoal and whip or -6) - scandal + lobby
				if govModel == "CORPORATE" and proposal.roiScore then
					score = score + proposal.roiScore
				end
				if score >= 12 then
					yesVotes = yesVotes + pSeats
				end
			end
		end
		local passed = (yesVotes > 50)
		local snapTriggered = (govModel == "PARLIAMENTARY") and (not passed) and (proposal.isConfidenceVote == true)
		return {
			passed = passed,
			yesVotes = yesVotes,
			totalVotes = 100,
			gridlock = (govModel == "FEDERAL_REPUBLIC") and (not passed),
			snapElection = snapTriggered,
		}
	elseif govModel == "MILITARY_JUNTA" then
		local keys = inst.keys or { military = 70, security = 70, economic = 70 }
		local avg = (keys.military + keys.security + keys.economic) / 3.0
		local minK = math.min(keys.military, keys.security, keys.economic)
		return {
			passed = true, -- decrees pass immediately
			decree = true,
			coupRisk = (avg < 40 or minK < 20),
			avgKeys = avg,
		}
	elseif govModel == "MONARCHY" then
		local loy = inst.nobleLoyalty or 70
		return {
			passed = loy >= 35,
			decree = loy >= 35,
			ultimatum = loy < 35,
			nobleLoyalty = loy,
		}
	else
		return { passed = true, decree = true }
	end
end

-- Dynamic Platforms (Section 8)
PoliticsModel.PLATFORMS = {
	ENERGY_SOVEREIGNTY = {
		id = "ENERGY_SOVEREIGNTY",
		name = "Energy Sovereignty",
		summary = "Prioritizes gas-giant refinery charters and fuel haulage subsidies.",
		triggerAxis = "fuel",
		autonomy = 40,
		order = 10,
		stances = { fuel_subsidy = 85, food_tax = -30, border_defense = 15, expansion_focus = 40, trade_deregulation = 10 },
	},
	BREADBASKET_RENEWAL = {
		id = "BREADBASKET_RENEWAL",
		name = "Breadbasket Renewal",
		summary = "Prioritizes habitable agri-colonies, relief payouts, and tariff-free food lanes.",
		triggerAxis = "food",
		autonomy = -35,
		order = 5,
		stances = { fuel_subsidy = 20, food_tax = -55, border_defense = 0, expansion_focus = 35, trade_deregulation = 30 },
	},
	DEEP_FRONTIER_SCIENCE = {
		id = "DEEP_FRONTIER_SCIENCE",
		name = "Deep Frontier Science",
		summary = "Funds distant science outposts and Cartography Finder's Charters.",
		triggerAxis = "science",
		autonomy = -25,
		order = -20,
		stances = { fuel_subsidy = 10, food_tax = 25, border_defense = -15, expansion_focus = 80, trade_deregulation = 20 },
	},
	REVANCHIST_SECURITY = {
		id = "REVANCHIST_SECURITY",
		name = "Revanchist Security",
		summary = "Tightens contraband scans, naval readiness, and border reclamation.",
		triggerAxis = "civil",
		autonomy = 10,
		order = 80,
		stances = { fuel_subsidy = 15, food_tax = 15, border_defense = 90, expansion_focus = 10, trade_deregulation = -60 },
	},
	FREE_PORT_DEREGULATION = {
		id = "FREE_PORT_DEREGULATION",
		name = "Free-Port Deregulation",
		summary = "Cuts faction tax rates, loosens customs checks, and boosts ISX trade.",
		triggerAxis = "ind",
		autonomy = 50,
		order = -65,
		stances = { fuel_subsidy = 10, food_tax = -45, border_defense = -20, expansion_focus = 30, trade_deregulation = 90 },
	},
}

function PoliticsModel.GenerateDynamicPlatform(strain, recentHistory, partyDef, rand)
	strain = strain or { fuel = 20, food = 20, ind = 20, civil = 20 }
	recentHistory = recentHistory or {}

	local scores = {
		ENERGY_SOVEREIGNTY     = (strain.fuel or 0) * 1.25 + (recentHistory.fuelCrises or 0) * 18,
		BREADBASKET_RENEWAL    = (strain.food or 0) * 1.25 + (recentHistory.famineCount or 0) * 20,
		REVANCHIST_SECURITY    = (strain.civil or 0) * 0.95 + (recentHistory.borderLosses or 0) * 26 + (recentHistory.piracy or 0) * 12,
		FREE_PORT_DEREGULATION = (strain.ind or 0) * 1.05 + (recentHistory.stagnation or 0) * 16,
		DEEP_FRONTIER_SCIENCE  = 34 - math.max(0, (strain.civil or 0) - 35) * 0.6 + (recentHistory.surplus or 0) * 18,
	}

	if partyDef then
		for pid, p in pairs(PoliticsModel.PLATFORMS) do
			local dist = math.abs((partyDef.autonomy or 0) - p.autonomy) + math.abs((partyDef.order or 0) - p.order)
			scores[pid] = scores[pid] + math.max(-15, 25 - dist * 0.22)
		end
	end

	local bestId = "ENERGY_SOVEREIGNTY"
	local bestScore = -1e9
	for pid, sc in pairs(scores) do
		local jitter = rand and rand:Number(-4, 4) or 0
		if (sc + jitter) > bestScore then
			bestScore = sc + jitter
			bestId = pid
		end
	end
	return PoliticsModel.PLATFORMS[bestId]
end

function PoliticsModel.BuildBundledReferendums(strain, recentHistory, rand)
	strain = strain or {}
	local refs = {}
	if (strain.food or 0) >= 28 or (strain.fuel or 0) >= 40 or (recentHistory and recentHistory.fiscalDeficit) then
		table.insert(refs, {
			id = "GRAIN_TAX",
			name = "Interstellar Grain & Food Levy",
			axis = "food_tax",
			direction = 1, -- +1 = Yes votes for higher food tax
		})
	end
	if (strain.fuel or 0) >= 45 then
		table.insert(refs, {
			id = "FUEL_SUBSIDY",
			name = "Hydrogen & Refinery Subsidy Act",
			axis = "fuel_subsidy",
			direction = 1,
		})
	else
		table.insert(refs, {
			id = "FREE_PORT_CHARTER",
			name = "Commercial Port Deregulation",
			axis = "trade_deregulation",
			direction = 1,
		})
	end
	return refs
end

-- Issue-Salience Voter Activation & Bundled Ballot Counting (Section 6)
function PoliticsModel.SimulateConstituencyElection(opts)
	opts = opts or {}
	local blocs = opts.blocs or { URBAN = 0.25, MINERS = 0.25, MERCHANTS = 0.20, FRONTIER = 0.15, MILITARY = 0.15 }
	local strain = opts.strain or { fuel = 20, food = 20, ind = 20, civil = 20 }
	local candidates = opts.candidates or {}
	local referendums = opts.referendums or {}
	local activeCrises = opts.activeCrises or {}
	local incumbentPartyId = opts.incumbentPartyId
	local scandalPenalty = opts.scandalPenalty or 0
	local tiebreakerMod = opts.tiebreakerMod -- { partyId = id, swing = 0.025 }

	local crisisSet = {}
	for _, c in ipairs(activeCrises) do
		if c and c.type then crisisSet[c.type] = true end
	end

	local candVotes = {}
	local baselineCandVotes = {}
	for i = 1, #candidates do
		candVotes[i] = 0
		baselineCandVotes[i] = 0
	end

	local refYes, refNo = {}, {}
	local baseRefYes, baseRefNo = {}, {}
	for _, r in ipairs(referendums) do
		refYes[r.id] = 0
		refNo[r.id] = 0
		baseRefYes[r.id] = 0
		baseRefNo[r.id] = 0
	end

	local totalWeight = 0
	local totalTurnout = 0
	local baselineTurnout = 0
	local activatedBlocs = {}

	for blocId, share in pairs(blocs) do
		local def = PoliticsModel.BLOC_DEFS[blocId]
		if def and share > 0 then
			totalWeight = totalWeight + share
			local baseT = def.alwaysVoterFrac
			local isActivated = false
			local triggerAxis = nil
			for ax, thresh in pairs(def.activationAxes) do
				if (strain[ax] or 0) >= thresh then
					isActivated = true
					triggerAxis = ax
					break
				end
			end
			if not isActivated then
				if blocId == "URBAN" and (crisisSet.FAMINE or crisisSet.OUTBREAK) then
					isActivated = true
					triggerAxis = "food"
				elseif blocId == "MINERS" and (crisisSet.LABOR_STRIKE or crisisSet.BLOCKADE) then
					isActivated = true
					triggerAxis = "fuel"
				end
			end

			local actualT = baseT + (isActivated and (def.conditionalVoterFrac * 0.92) or 0)
			if isActivated then
				table.insert(activatedBlocs, { blocId = blocId, axis = triggerAxis, turnout = actualT })
			end

			baselineTurnout = baselineTurnout + share * baseT
			totalTurnout = totalTurnout + share * actualT

			-- Score candidates for this bloc
			local expScores = {}
			local scoreSum = 0
			for i, cand in ipairs(candidates) do
				local plat = cand.platform or PoliticsModel.PLATFORMS.ENERGY_SOVEREIGNTY
				local dist = math.abs(def.autonomy - (plat.autonomy or 0)) + math.abs(def.order - (plat.order or 0))
				local align = 100 - dist * 0.45
				-- Strong issue salience bonus when bloc is activated on candidate's trigger axis
				if isActivated and plat.triggerAxis == triggerAxis then
					align = align + 65
				end
				if incumbentPartyId and cand.partyId == incumbentPartyId then
					align = align - scandalPenalty * 1.4
					if (strain[triggerAxis or "civil"] or 0) > 55 then
						align = align - 22
					end
				end
				local wScore = math.exp(clamp(align / 28.0, -6, 6))
				expScores[i] = wScore
				scoreSum = scoreSum + wScore
			end
			if scoreSum <= 0 then scoreSum = 1 end

			for i = 1, #candidates do
				local frac = expScores[i] / scoreSum
				candVotes[i] = candVotes[i] + share * actualT * frac
				baselineCandVotes[i] = baselineCandVotes[i] + share * baseT * frac
			end

			-- Cast bundled referendum ballots using the SAME voter pool (actualT vs baseT)
			for _, ref in ipairs(referendums) do
				local stance = (def.stances and def.stances[ref.axis]) or 0
				local dirStance = stance * (ref.direction or 1)
				-- Baseline poll model assumes shy frontier/miner under-reporting on taxes
				local yesProb = clamp(0.5 + (dirStance / 210.0), 0.05, 0.95)
				local pollBias = (blocId == "MINERS" or blocId == "FRONTIER") and 0.12 or 0.0
				local pollYesProb = clamp(yesProb + pollBias, 0.05, 0.95)

				refYes[ref.id] = refYes[ref.id] + share * actualT * yesProb
				refNo[ref.id]  = refNo[ref.id]  + share * actualT * (1.0 - yesProb)

				baseRefYes[ref.id] = baseRefYes[ref.id] + share * baseT * pollYesProb
				baseRefNo[ref.id]  = baseRefNo[ref.id]  + share * baseT * (1.0 - pollYesProb)
			end
		end
	end

	-- Optional hidden player tiebreaker swing (+2% to +3% in close margins)
	local tiebreakerApplied = false
	if tiebreakerMod and tiebreakerMod.partyId and totalTurnout > 0 then
		local bestIdx, secondIdx = 1, 2
		for i = 1, #candidates do
			if candVotes[i] > candVotes[bestIdx] then
				secondIdx = bestIdx
				bestIdx = i
			elseif i ~= bestIdx and candVotes[i] > (candVotes[secondIdx] or -1) then
				secondIdx = i
			end
		end
		if #candidates >= 2 then
			local margin = math.abs(candVotes[bestIdx] - candVotes[secondIdx]) / totalTurnout
			local swing = clamp(tonumber(tiebreakerMod.swing) or 0.025, 0.02, 0.03)
			if margin <= swing then
				for i, c in ipairs(candidates) do
					if c.partyId == tiebreakerMod.partyId then
						candVotes[i] = candVotes[i] + totalTurnout * swing
						tiebreakerApplied = true
						break
					end
				end
			end
		end
	end

	local winnerIdx = 1
	local bestVotes = -1
	for i = 1, #candidates do
		if candVotes[i] > bestVotes then
			bestVotes = candVotes[i]
			winnerIdx = i
		end
	end

	local referendumResults = {}
	for _, ref in ipairs(referendums) do
		local tot = (refYes[ref.id] or 0) + (refNo[ref.id] or 0)
		local bTot = (baseRefYes[ref.id] or 0) + (baseRefNo[ref.id] or 0)
		local yesPct = (tot > 0) and (refYes[ref.id] / tot * 100.0) or 50.0
		local basePct = (bTot > 0) and (baseRefYes[ref.id] / bTot * 100.0) or 50.0
		local passed = yesPct > 50.0
		local pollProjectedPass = basePct > 50.0
		table.insert(referendumResults, {
			id = ref.id,
			name = ref.name,
			axis = ref.axis,
			yesPct = yesPct,
			pollProjectedYesPct = basePct,
			passed = passed,
			pollProjectedPass = pollProjectedPass,
			flippedByTurnout = (passed ~= pollProjectedPass),
		})
	end

	local normTot = (totalWeight > 0) and totalWeight or 1
	local donationBoosts = opts.donationBoosts
	local reportCardDelta = tonumber(opts.reportCardDelta) or 0
	if donationBoosts or reportCardDelta ~= 0 then
		for i, c in ipairs(candidates) do
			local extra = 0
			if donationBoosts and donationBoosts[c.partyId] then
				extra = extra + clamp(donationBoosts[c.partyId], 0, 0.12)
			end
			if incumbentPartyId and c.partyId == incumbentPartyId and reportCardDelta ~= 0 then
				extra = extra + clamp(reportCardDelta * 0.004, -0.10, 0.10)
			end
			if extra ~= 0 and totalTurnout > 0 then
				candVotes[i] = math.max(0.001, candVotes[i] + totalTurnout * extra)
			end
		end
		-- Re-evaluate winner after donation/report-card adjustments
		bestVotes = -1
		for i = 1, #candidates do
			if candVotes[i] > bestVotes then
				bestVotes = candVotes[i]
				winnerIdx = i
			end
		end
	end

	-- Optional hidden player referendum tiebreaker (+2% to +3% in close margins)
	local refTiebreakerApplied = false
	if tiebreakerMod and tiebreakerMod.refVotes then
		local swing = clamp(tonumber(tiebreakerMod.swing) or 0.025, 0.02, 0.03)
		for _, res in ipairs(referendumResults) do
			local voteYes = tiebreakerMod.refVotes[res.id]
			if voteYes ~= nil then
				local margin = math.abs((res.yesPct or 50.0) - 50.0) / 100.0
				if margin <= swing then
					if voteYes then
						res.yesPct = math.min(99.0, res.yesPct + swing * 100.0)
					else
						res.yesPct = math.max(1.0, res.yesPct - swing * 100.0)
					end
					res.passed = res.yesPct > 50.0
					res.flippedByTurnout = (res.passed ~= res.pollProjectedPass)
					refTiebreakerApplied = true
				end
			end
		end
	end

	return {
		winnerIdx = winnerIdx,
		winner = candidates[winnerIdx],
		candidateVotes = candVotes,
		baselineTurnout = baselineTurnout / normTot,
		actualTurnout = totalTurnout / normTot,
		activatedBlocs = activatedBlocs,
		referendums = referendumResults,
		tiebreakerApplied = tiebreakerApplied,
		refTiebreakerApplied = refTiebreakerApplied,
	}
end

-- Section 9: Executive Directives Catalog (M4a & M4b)
PoliticsModel.DIRECTIVE_DEFS = {
	FUEL_EXTRACTION_CHARTER = {
		id = "FUEL_EXTRACTION_CHARTER",
		name = "Fuel Extraction Charter",
		kind = "EXPANSION",
		category = "FUEL",
		axis = "fuel",
		autonomyTarget = 35,
		orderTarget = 10,
		cooldownDays = 50,
		isConfidence = false,
		summary = "Survey and construct a Fuel Refinery Outpost in a gas-giant or ringed system.",
	},
	HABITABLE_COLONY_CHARTER = {
		id = "HABITABLE_COLONY_CHARTER",
		name = "Habitable Colony Charter",
		kind = "EXPANSION",
		category = "COLONIAL",
		axis = "food",
		autonomyTarget = -20,
		orderTarget = 5,
		cooldownDays = 60,
		isConfidence = false,
		cartoTarget = "HABITABLE",
		cartoBonus = 0.50,
		summary = "Commission a Tier 3 Colonial Starport and fund Earth-like/Water Cartography bounties.",
	},
	DEEP_FRONTIER_SCIENCE = {
		id = "DEEP_FRONTIER_SCIENCE",
		name = "Deep Frontier Science Expedition",
		kind = "EXPANSION",
		category = "SCIENCE",
		axis = "science",
		autonomyTarget = -25,
		orderTarget = -15,
		cooldownDays = 60,
		isConfidence = false,
		distant = true,
		cartoTarget = "EXOTIC",
		cartoBonus = 0.35,
		summary = "Commission a Distant Science Outpost 80-350 ly beyond borders.",
	},
	MINING_FRONTIER_PUSH = {
		id = "MINING_FRONTIER_PUSH",
		name = "Industrial & Mining Frontier Push",
		kind = "EXPANSION",
		category = "MINING",
		axis = "ind",
		autonomyTarget = 30,
		orderTarget = -10,
		cooldownDays = 50,
		isConfidence = false,
		summary = "Commission a Tier 2 Mining Hub to relieve ore and industrial bottlenecks.",
	},
	TERRITORIAL_TAKEOVER = {
		id = "TERRITORIAL_TAKEOVER",
		name = "Territorial Incorporation / Annexation",
		kind = "DIPLOMACY",
		axis = "defense",
		autonomyTarget = 10,
		orderTarget = 65,
		cooldownDays = 90,
		isConfidence = true,
		summary = "Bring a neighboring Independent or frontier system under faction sovereignty.",
	},
	WAR_OF_CHOICE = {
		id = "WAR_OF_CHOICE",
		name = "Border Reclamation Campaign",
		kind = "WAR",
		axis = "defense",
		autonomyTarget = 15,
		orderTarget = 80,
		cooldownDays = 105,
		isConfidence = true,
		summary = "Launch a targeted blockade campaign to reclaim contested border territory.",
	},
	WAR_SURGE = {
		id = "WAR_SURGE",
		name = "Emergency War Surge Directive",
		kind = "WAR",
		axis = "defense",
		autonomyTarget = 5,
		orderTarget = 85,
		cooldownDays = 90,
		isConfidence = true,
		summary = "Levy emergency war taxes and extend frontline operations (+40% exhaustion cap, max 90d).",
	},
	PEACE_SUMMIT = {
		id = "PEACE_SUMMIT",
		name = "Executive Peace Summit",
		kind = "DIPLOMACY",
		axis = "civil",
		autonomyTarget = -20,
		orderTarget = -45,
		cooldownDays = 60,
		isConfidence = false,
		summary = "Convene an armistice summit to end a costly border war and reopen trade lanes.",
	},
}

-- Select a concrete directive driven by real faction strain, platform, and active wars
function PoliticsModel.SelectProposedDirective(fData, strain, activeCampaigns, warCapReached, rand)
	strain = strain or { fuel = 20, food = 20, ind = 20, civil = 20 }
	local fName = fData and fData.name or ""
	local platId = fData and fData.platformId or "ENERGY_SOVEREIGNTY"
	local govModel = fData and fData.govModel or "PARLIAMENTARY"

	-- Check if faction is currently in an active territorial war
	local inWar = false
	local losingOrStalled = false
	for _, camp in ipairs(activeCampaigns or {}) do
		if camp.factionName == fName or camp.opponentFaction == fName then
			inWar = true
			local exh = (camp.factionName == fName) and (camp.defenderExhaustion or 0) or (camp.attackerExhaustion or 0)
			if exh >= 45 or (camp.warScore or 50) < 48 then
				losingOrStalled = true
			end
			break
		end
	end

	if inWar then
		if platId == "REVANCHIST_SECURITY" and losingOrStalled then
			return "WAR_SURGE"
		elseif (platId == "FREE_PORT_DEREGULATION" or platId == "BREADBASKET_RENEWAL") and losingOrStalled then
			return "PEACE_SUMMIT"
		end
	end

	if (strain.fuel or 0) >= 42 or platId == "ENERGY_SOVEREIGNTY" then
		return "FUEL_EXTRACTION_CHARTER"
	elseif (strain.food or 0) >= 42 or platId == "BREADBASKET_RENEWAL" then
		return "HABITABLE_COLONY_CHARTER"
	elseif (strain.ind or 0) >= 42 or govModel == "CORPORATE" then
		return "MINING_FRONTIER_PUSH"
	elseif platId == "REVANCHIST_SECURITY" and not warCapReached then
		if rand and rand:Number(0, 1) < 0.5 then
			return "TERRITORIAL_TAKEOVER"
		end
		return "WAR_OF_CHOICE"
	elseif (strain.civil or 0) < 35 and (platId == "DEEP_FRONTIER_SCIENCE" or govModel == "TECHNOCRACY") then
		return "DEEP_FRONTIER_SCIENCE"
	end

	local pool = { "FUEL_EXTRACTION_CHARTER", "HABITABLE_COLONY_CHARTER", "MINING_FRONTIER_PUSH", "DEEP_FRONTIER_SCIENCE" }
	if not warCapReached then
		table.insert(pool, "TERRITORIAL_TAKEOVER")
	end
	local idx = rand and rand:Integer(1, #pool) or 1
	return pool[idx]
end

return PoliticsModel
