-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Event      = require 'Event'
local Game       = require 'Game'
local Engine     = require 'Engine'
local Timer      = require 'Timer'
local Serializer = require 'Serializer'
local Rand       = require 'Rand'

local SystemPath = require 'SystemPath'

local InterCast = {}

---@class InterCastArticle
---@field id string
---@field category "FRONTLINE"|"FRONTIER"|"HUMANITARIAN"|"MARKET"|"POLITICS"
---@field headline string
---@field system string
---@field systemPath any
---@field date string
---@field timeStr string
---@field timestamp number
---@field bureau string
---@field summary string
---@field body string
---@field urgent boolean
---@field effects table?

local MAX_ARTICLES = 900
local MAX_MAJOR_ARTICLES = 360
local MAX_REGIONAL_ARTICLES = 540
local WIRE_MIN_STEP_SEC = 1800  -- 30 game min (~1.5/hr avg)
local WIRE_MAX_STEP_SEC = 3600  -- 60 game min
local WIRE_CATCHUP_WINDOW_SEC = 43200 -- Cap backfill to latest 12 game hours
local WIRE_MAX_BATCH_PER_TICK = 12

local articles = {}
local readArticles = {}
local flaggedArticles = {}
local currentHeadlineIndex = 1
local lastHeadlineSwitchTime = 0
local lastWireGenTime = 0
local nextWireAt = 0
local wireSeqCounter = 1
local wireTimerActive = false
local isUpdatingWire = false
local TICKER_CYCLE_INTERVAL = 14.0 -- Cycle headline every 14 seconds

local cachedMacroEngine = false
local cachedStockExchange = false
local cachedLoopProfiler = false
local cachedPoliticsEngine = false
local cachedInterCastWriter = false
local cachedFastNewsArcs = false
local cachedInterCastVoices = false
local spawningPerspectives = false
local lastPerspectiveAtByFac = {}
local lastWireWallClock = 0

local function getInterCastVoices()
	if cachedInterCastVoices == false then
		local ok, mod = pcall(require, 'InterCastVoices')
		cachedInterCastVoices = ok and mod or nil
	end
	return cachedInterCastVoices
end

local function getFastNewsArcs()
	if cachedFastNewsArcs == false then
		local ok, mod = pcall(require, 'FastNewsArcs')
		cachedFastNewsArcs = ok and mod or nil
	end
	return cachedFastNewsArcs
end

local function getPoliticsEngine()
	if cachedPoliticsEngine == false then
		local ok, mod = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
		cachedPoliticsEngine = ok and mod or nil
	end
	return cachedPoliticsEngine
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

local STORY_TEMPLATES = {
	FRONTLINE = {
		{
			headline = "SOL ALLIANCE NAVAL CONTINGENT MOBILIZES NEAR VEGA SECTOR",
			system = "Vega",
			systemPath = SystemPath.New(-3, -1, 1, 0),
			bureau = "InterCast Sol Core Bureau",
			summary = "Alliance naval commanders confirmed high-readiness deployment along the border following reported radar anomalies.",
			body = "In an emergency communique issued from Alliance High Command at Earth, naval forces have mobilized battlegroups to secure perimeter transit lanes bordering Independent space. Civilians and commercial freighters traversing regional hyperlanes are advised to submit flight logs to military checkpoints upon arrival. Border patrols have reported sporadic skirmishes with unidentified strike wings.",
			urgent = true,
		},
		{
			headline = "FEDERATION FORCES IMPOSE NAVAL BLOCKADE ON TAU CETI TRANSIT CORRIDOR",
			system = "Tau Ceti",
			systemPath = SystemPath.New(0, -2, -1, 0),
			bureau = "InterCast Federation Bureau",
			summary = "Federal customs and defense gunships have restricted orbital starport access citing contraband weapon shipments.",
			body = "Federal authorities have established an orbital exclusion zone around major starports in the Tau Ceti system. Commercial transports carrying military ordinance or unregistered commodities are subject to interdiction and impoundment. Independent merchant syndicates have condemned the blockade as an economic strangulation of free trade.",
			urgent = true,
		},
		{
			headline = "CEASEFIRE ACCORD BROKERED BETWEEN COLONIAL FACTIONS IN ROSS 128",
			system = "Ross 128",
			systemPath = SystemPath.New(0, 1, 0, 0),
			bureau = "InterCast Frontier Desk",
			summary = "Diplomatic envoys have signed an interim armistice following three weeks of intensive skirmishing over asteroid claim rights.",
			body = "Following weeks of attrition over contested mining rights in the inner belt, colonial representatives have ratified an initial ceasefire. Demilitarized orbital corridors have been established under mutual supervision, though local commanders warn that underlying treaty disputes remain unresolved.",
			urgent = false,
		},
		{
			headline = "HIGH-INTENSITY COMBAT ZONES DETECTED NEAR EPSILON ERIDANI INNER BELT",
			system = "Epsilon Eridani",
			systemPath = SystemPath.New(1, -1, -1, 0),
			bureau = "InterCast Tactical Recon",
			summary = "Mercenary fleets and syndicate gunships have engaged heavy corporate defense patrols across prime extraction sectors.",
			body = "Tactical telemetry confirms heavy exchanges of thermal beam fire across mining claims near Epsilon Eridani IV. Station traffic control has issued an active hazard notice, warning unarmed haulers to route around orbital insertion lanes until perimeter security is re-established.",
			urgent = true,
		},
	},

	HUMANITARIAN = {
		{
			headline = "OUTBREAK: EMERGENCY MEDICAL QUARANTINE IMPOSED IN BARNARD'S STAR",
			system = "Barnard's Star",
			systemPath = SystemPath.New(-1, 0, 0, 0),
			bureau = "InterCast Medical Wire",
			summary = "Starport health authorities have declared a planetary quarantine following widespread spread of an airborne respiratory strain.",
			body = "Medical authorities have placed planetary surface outposts and orbital colonies under severe medical containment. Local pharmaceutical supplies are critically exhausted, and starport directors are offering premium bounties for urgent shipments of medicines and vaccines. Pilots arriving with medical aid are granted immediate priority docking clearance.",
			urgent = true,
		},
		{
			headline = "SEVERE FAMINE DECLARED IN LALANDE 21185 COLONIES; RELIEF HAULERS DESPERATELY NEEDED",
			system = "Lalande 21185",
			systemPath = SystemPath.New(0, 0, 0, 0),
			bureau = "InterCast Colonial Relief Desk",
			summary = "Hydroponic failure has triggered widespread food shortages, sparking urgent distress calls across neighboring sectors.",
			body = "A cascade failure across atmospheric greenhouse domes has wiped out over 80% of local grain and vegetable harvests in the Lalande 21185 system. Starport governors have released emergency reserve funds to purchase grain, livestock, and synthesized food rations at multiple times standard market value.",
			urgent = true,
		},
		{
			headline = "REFUGEE CONVOYS EVACUATE BORDER MINING OUTPOSTS AMID ESCALATING CRISIS",
			system = "Tau Ceti",
			systemPath = SystemPath.New(0, -2, -1, 0),
			bureau = "InterCast Humanitarian Watch",
			summary = "Hundreds of civilian workers and dependents have boarded evacuation transports bound for central core systems.",
			body = "With regional infrastructure failing and security guarantees collapsing along the outer rim, charter transports have begun evacuating non-combatant populations. Station berths are overwhelmed, and volunteer pilots are assisting in passenger ferrying operations.",
			urgent = false,
		},
	},

	MARKET = {
		{
			headline = "MINING STRIKE TRIGGERS MASSIVE PRECIOUS METALS DEFICIT IN WOLF 359",
			system = "Wolf 359",
			systemPath = SystemPath.New(0, 0, 0, 0),
			bureau = "InterCast Commodities Exchange",
			summary = "A labor dispute across orbital refineries has frozen shipments of titanium, platinum, and industrial alloys.",
			body = "Industrial production lines across the sector face immediate shortages as refinery workers in Wolf 359 halt operations. Commodity brokers report metal prices surging over 300% on regional exchanges, creating unprecedented margins for independent haulers willing to run replacement shipments.",
			urgent = false,
		},
		{
			headline = "HYDROGEN FUEL EXPORT TARIFFS ENACTED ACROSS FEDERATION PORTS",
			system = "Sol",
			systemPath = SystemPath.New(0, 0, 0, 0),
			bureau = "InterCast Economic Analysis",
			summary = "New regional export taxes on liquid hydrogen and military fuel have disrupted long-distance trade routes.",
			body = "Federal trade commissioners have ratified new tariff levies on interstellar fuel exports, citing strategic stockpile preservation. Long-haul freighters and expedition vessels are stockpiling hydrogen at unaligned stations before regional price increases take full effect.",
			urgent = false,
		},
		{
			headline = "BLACK MARKET WEAPONS BOOM EXPANDS IN UNGOVERNED ANARCHY BORDERS",
			system = "Barnard's Star",
			systemPath = SystemPath.New(-1, 0, 0, 0),
			bureau = "InterCast Underworld Syndicate",
			summary = "Lax customs enforcement in unaligned systems has drawn high-stakes weapons cartels and smugglers.",
			body = "Independent investigators report record volumes of military-grade laser components and combat electronics passing through frontier relay stations. Local security forces lack the patrol tonnage to inspect deep-space transfers, leaving corridors wide open for illicit commerce.",
			urgent = false,
		},
	},

	POLITICS = {
		{
			headline = "INTERSTELLAR SUMMIT OPENS: SUPERPOWERS CONVENE OVER HYPERSPACE TRANSIT RIGHTS",
			system = "Sol",
			systemPath = SystemPath.New(0, 0, 0, 0),
			bureau = "InterCast Political Bureau",
			summary = "Diplomats from Earth, the Federation, and Independent leagues have gathered to debate hyperlane navigation treaties.",
			body = "Representatives from major spacefaring civilizations have assembled for a high-stakes legislative session. Key agenda items include the standardization of beacon transponder frequencies, universal search-and-rescue covenants, and freedom-of-navigation guarantees for unarmed commercial shipping.",
			urgent = false,
		},
		{
			headline = "HIGH-VALUE SYNDICATE BOUNTY POSTED FOR CAPTURE OF NOTORIOUS CORSAIR LEADER",
			system = "Tau Ceti",
			systemPath = SystemPath.New(0, -2, -1, 0),
			bureau = "InterCast Security Digest",
			summary = "Regional starport authorities have authorized an unprecedented 250,000 CR bounty for the capture of pirate warlords.",
			body = "Following coordinated raids on commercial fuel convoys, starport security commissioners have authorized lethal interdiction warrants. Licensed bounty hunters and combat-rated mercenaries are mobilizing across neighboring frontier starports.",
			urgent = false,
		},
		{
			headline = "COLONIAL LEAGUE ANNOUNCES SOVEREIGN EXPANSION CHARTER FOR OUTER STARS",
			system = "Vega",
			systemPath = SystemPath.New(-3, -1, 1, 0),
			bureau = "InterCast Frontier Governance",
			summary = "Pioneer exploratory fleets prepare to claim unchartered systems along the Orion-Cygnus arm.",
			body = "Spurred by high mineral yields and new scientific discoveries, colonial authorities have granted land and mineral charters for newly surveyed star systems. Surveyors and explorer vessels are commanding record bounties for planetary cartography data.",
			urgent = false,
		},
	},

	FRONTIER = {
		{
			headline = "UNIVERSAL CARTOGRAPHICS EXPANDS FINDER'S CHARTER ROYALTIES FOR OUTER SURVEYS",
			system = "Sol",
			systemPath = SystemPath.New(0, 0, 0, 0),
			bureau = "InterCast Frontier Cartography Desk",
			summary = "Independent explorers selling high-value system scans can trigger faction-sponsored colony construction.",
			body = "Regional cartographic directorates have streamlined prospecting pipelines across all major and minor powers. Commanders who chart habitable Earth-likes, ring-rich gas giants, or exotic stellar anomalies receive Finder's Charter royalties when stations are commissioned.",
			urgent = false,
		},
		{
			headline = "DEEP-RANGE SCIENCE OUTPOSTS LINKED VIA RELAY TELEMETRY NETWORK",
			system = "Sirius",
			systemPath = SystemPath.New(1, 0, -1, 0),
			bureau = "InterCast Deep Range Intelligence",
			summary = "Compact zero-G observatories hundreds of light-years beyond core borders begin transmitting survey data.",
			body = "Major powers have begun deploying modular zero-G research platforms near neutron stars, white dwarfs, and exotic planetary systems far outside standard patrol spheres.",
			urgent = false,
		},
		{
			headline = "STAGING DEPOTS OPEN PRIORITY COMMODITY TENDERS FOR FRONTIER EXPANSION",
			system = "Epsilon Eridani",
			systemPath = SystemPath.New(1, -1, -1, 0),
			bureau = "InterCast Frontier Logistics Desk",
			summary = "Haulers and autonomous fleet captains earn +35% to +55% scarcity margins supplying active construction manifests.",
			body = "Port quartermasters across frontier staging depots are offering elevated spot premiums for metal alloys, industrial machinery, air processors, and computers to accelerate Builder Convoy launches.",
			urgent = false,
		},
	},
}

local CORP_NEWS_EVENTS = {
	{
		ticker = "SIRIUS", system = "Sirius", category = "MARKET",
		posHead = "SIRIUS HEAVY INDUSTRIAL REPORTS RECORD BELT SMELTING YIELDS",
		posSum = "Automated platinum-group ore dredgers outperform quarterly extraction targets across inner-ring claims.",
		posBody = "Sirius Heavy Industrial engineers confirmed a surge in refined metal throughput following deployment of upgraded plasma kilns. Institutional desks raised near-term margin guidance across metallurgical equities.",
		negHead = "ORE DREDGER POWER COUPLING RECALL HITS SIRIUS HEAVY INDUSTRIAL",
		negSum = "Unplanned maintenance halts 14% of deep-belt extraction barges pending thermal shielding inspection.",
		negBody = "Safety inspectors ordered temporary stand-downs for heavy mineral barges operated by Sirius Heavy Industrial after thruster manifold anomalies surfaced during routine assays. Analysts trimmed near-term output forecasts.",
		instMag = 0.018, driftMag = 0.012,
	},
	{
		ticker = "COREDYN", system = "Sol", category = "FRONTLINE",
		posHead = "CORE DYNAMICS AEROSPACE SECURES MULTI-SECTOR PATROL CORVETTE ORDER",
		posSum = "Federal defense procurement board ratifies expanded escort hull and turret delivery schedule.",
		posBody = "Core Dynamics Aerospace orbital yards locked in an accelerated production tranche for system defense patrol hulls and heavy thermal beam arrays. Defense sector analysts projected stronger quarterly backlog conversion.",
		negHead = "NAVAL ACCEPTANCE TRIALS DELAY COREDYN FRIGATE DELIVERIES",
		negSum = "Fire-control calibration discrepancies push back scheduled fleet handovers at Sol orbital drydocks.",
		negBody = "Core Dynamics Aerospace acknowledged minor telemetry calibration delays during live-fire acceptance trials on its latest cruiser avionics suite, triggering short-term profit-taking among aerospace investors.",
		instMag = 0.020, driftMag = 0.014,
	},
	{
		ticker = "CETIBIO", system = "Tau Ceti", category = "HUMANITARIAN",
		posHead = "CETI BIOPHARM RECEIVES FAST-TRACK CLEARANCE FOR BROAD-SPECTRUM ANTIVIRAL",
		posSum = "Colonial health ministries place bulk reserve orders for cold-chain vaccine canisters.",
		posBody = "Ceti BioPharm & GeneTech announced full regulatory certification for its rapid-synthesis pathogen stabilizer. Starport medical depots across frontier sectors have begun pre-positioning emergency stock.",
		negHead = "PHARMA PRICING AUDIT PRESSURES CETI BIOPHARM MARGINS",
		negSum = "Interstellar medical oversight committee reviews wholesale vaccine contract markups.",
		negBody = "Regulatory auditors issued formal pricing inquiries targeting Ceti BioPharm's emergency distribution contracts, prompting cautious repositioning on pharmaceutical exchanges.",
		instMag = 0.022, driftMag = 0.015,
	},
	{
		ticker = "AGRICORE", system = "Alpha Centauri", category = "HUMANITARIAN",
		posHead = "AGRICORE PAN-GALACTIC EXPANDS HIGH-YIELD HYDROPONIC BIOSPHERES",
		posSum = "Next-generation nutrient synthesis domes boost caloric export capacity by 18%.",
		posBody = "AgriCore Pan-Galactic commissioned six orbital biosphere arrays designed to stabilize grain and synthetic protein reserves for outer colonies. Commodity desks welcomed the additional supply buffer.",
		negHead = "NUTRIENT ALGAE CONTAMINATION FORCES AGRICORE DOME SCRUBBING",
		negSum = "Production yields dip temporarily at major hydroponic hubs during biological filter replacement.",
		negBody = "AgriCore technicians initiated precautionary sterilization across two orbital agro-complexes following trace spore detection. Near-term agricultural export volumes are expected to tighten slightly.",
		instMag = 0.019, driftMag = 0.012,
	},
	{
		ticker = "UNITRANS", system = "Epsilon Eridani", category = "MARKET",
		posHead = "UNIVERSAL TRANSIT & FREIGHT POSTS SURGING HYPERLANE VOLUME",
		posSum = "Automated bulk convoy scheduling cuts orbital turnaround times across core trade corridors.",
		posBody = "Universal Transit & Freight reported strong freight-tonnage growth as independent and corporate haulers increased jump frequency between industrial hubs. Logistics equities rallied on improved utilization.",
		negHead = "HYPERLANE CONGESTION & FUEL SURCHARGES SQUEEZE UNITRANS MARGINS",
		negSum = "Port queuing delays across busy core relays dampen quarterly freight profitability.",
		negBody = "Universal Transit & Freight warned shareholders that heightened customs inspections and hydrogen spot volatility weighed on short-haul corridor margins over the past trading cycle.",
		instMag = 0.017, driftMag = 0.011,
	},
	{
		ticker = "GUTAMAYA", system = "Vega", category = "POLITICS",
		posHead = "GUTAMAYA UNVEILS HARMONIC SHIELD EMITTER UPGRADE FOR LUXURY HULLS",
		posSum = "Strong pre-orders from wealthy private commanders bolster aerospace order books.",
		posBody = "Gutamaya Advanced Technologies showcased next-generation low-signature shield matrices at its Vega showroom, drawing brisk reservation deposits from corporate executives and private fleet owners.",
		negHead = "CUSTOMS EXPORT QUOTAS SLOW GUTAMAYA LUXURY CHASSIS DELIVERIES",
		negSum = "Cross-border tariff paperwork delays high-end avionics shipments to outer markets.",
		negBody = "Gutamaya Advanced Technologies flagged longer customs clearance windows on bespoke shipframe exports, weighing modestly on near-term delivery guidance.",
		instMag = 0.016, driftMag = 0.010,
	},
	{
		ticker = "ACHILLES", system = "Procyon", category = "MARKET",
		posHead = "ACHILLES ORBITAL ROBOTICS WINS STATION GANTRY AUTOMATION CONTRACT",
		posSum = "Twelve regional starports adopt autonomous cargo-handling and repair drone suites.",
		posBody = "Achilles Orbital Robotics finalized a broad infrastructure modernization agreement to install automated cargo cranes and hull-welders across Procyon and neighboring hubs.",
		negHead = "FIRMWARE PATCH MANDATED FOR ACHILLES MINING DRONE CONTROLLERS",
		negSum = "Routine telemetry fix temporarily slows autonomous belt-drone deployment rates.",
		negBody = "Achilles Orbital Robotics issued a mandatory safety patch for industrial drone swarms after minor pathfinding faults were logged in dense asteroid fields.",
		instMag = 0.018, driftMag = 0.011,
	},
	{
		ticker = "HELIOS", system = "Barnard's Star", category = "MARKET",
		posHead = "HELIOS FUSION CARTEL OPENS HIGH-EFFICIENCY DEUTERIUM SKIMMER ARRAY",
		posSum = "Gas-giant atmospheric harvesting expansion lowers internal refining costs.",
		posBody = "Helios Fusion & Energy Cartel brought a new orbital deuterium distillation platform online, strengthening propellant distribution capacity for long-range hyperdrive vessels.",
		negHead = "GAS GIANT STORM DISRUPTS HELIOS ATMOSPHERIC SCOOPING RIGS",
		negSum = "Severe magnetospheric shear forces temporary retraction of hydrogen harvesting tethers.",
		negBody = "Helios Fusion & Energy Cartel suspended atmospheric skimming operations for 36 hours amid intense upper-atmosphere turbulence, tightening local hydrogen spot reserves.",
		instMag = 0.020, driftMag = 0.013,
	},
}

local SECURITY_DISPATCHES = {
	{
		cat = "FRONTLINE", urgent = true,
		head = "CORSAIR WING DETECTED RAIDING HYPERLANE LANES NEAR %s",
		sum = "System traffic control reports heightened FSD interdiction signatures along outer transit corridors.",
		body = "Port telemetry in %s recorded multiple distress beacons from commercial freighters targeted by pirate raiders. Haulers without interdiction nullifiers or defensive escorts are urged to remain vigilant when running distant orbital stations.",
		piracyDelta = 4.0, corpTicker = "COREDYN", corpInst = 0.008, corpDrift = 0.005,
	},
	{
		cat = "FRONTLINE", urgent = false,
		head = "SYSTEM SECURITY LAUNCHES ANTI-PIRACY SWEEP IN %s SECTOR",
		sum = "Patrol wings establish sensor pickets across primary shipping lanes and mining rings.",
		body = "Authorities in %s have stepped up supercruise interdiction patrols following recent freighter harassment reports. Bounty hunters operating in the sector report brisk pirate interdiction activity around planetary rings.",
		piracyDelta = -2.0, corpTicker = "COREDYN", corpInst = 0.005, corpDrift = 0.003,
	},
	{
		cat = "POLITICS", urgent = false,
		head = "CUSTOMS AUTHORITIES TIGHTEN TRANSPONDER COMPLIANCE IN %s",
		sum = "Patrol cruisers conduct random dark-running scans across inbound orbital approaches.",
		body = "Customs officials in %s reminded visiting pilots that active transponder beacons are mandatory inside controlled starport corridors. Unregistered vessels face immediate citation and inspection.",
		piracyDelta = 0.0, corpTicker = nil,
	},
	{
		cat = "FRONTLINE", urgent = false,
		head = "CONVOY ESCORT ADVISORY ISSUED ALONG %s FRONTIER CORRIDORS",
		sum = "Armed corsairs probe unescorted freighter lanes between core hubs and outer colonies.",
		body = "Regional security wings in %s have posted priority escort contracts for independent combat pilots to safeguard construction and commercial convoys.",
		piracyDelta = 3.0, corpTicker = "COREDYN", corpInst = 0.007, corpDrift = 0.004,
	},
	{
		cat = "POLITICS", urgent = false,
		head = "BORDER PATROL SWEEPS INTERDICT SMUGGLING RINGS NEAR %s",
		sum = "Authority cutters seize unregistered armaments and dark-running blockade runners.",
		body = "Joint security task forces operating out of %s dismantled a covert transshipment cell, tightening enforcement across nearby jump relays.",
		piracyDelta = -3.0, corpTicker = nil,
	},
	{
		cat = "FRONTLINE", urgent = false,
		head = "WARRANT SCANNER ENFORCEMENT EXPANDS ACROSS %s SPACEPORT APPROACHES",
		sum = "Licensed bounty deputies authorized to execute cross-jurisdiction warrants.",
		body = "Port authorities in %s confirmed expanded warrant-clearance reciprocity, encouraging deputized hunters to patrol high-traffic supercruise lanes.",
		piracyDelta = -1.5, corpTicker = "COREDYN", corpInst = 0.004, corpDrift = 0.002,
	},
}

local CIVIC_DISPATCHES = {
	{
		cat = "MARKET",
		head = "FREIGHT BROKERS REPORT BRISK ARBITRAGE TRAFFIC THROUGH %s EXCHANGE",
		sum = "Independent haulers and corporate fleets rebalance regional commodity stockpiles.",
		body = "Starport logistics desks in %s logged steady two-way cargo tonnage across alloy, electronics, and agricultural markets. Brokers note that sustained deliveries rapidly compress spot arbitrage spreads.",
		ticker = "UNITRANS", inst = 0.006, drift = 0.004,
	},
	{
		cat = "HUMANITARIAN",
		head = "COLONIAL HABITAT UPGRADES EXPAND HYDRO-RECYCLING CAPACITY IN %s",
		sum = "Orbital life-support engineers complete quarterly atmospheric scrubber overhauls.",
		body = "Civic authorities in %s announced successful commissioning of auxiliary water and air-processing modules across surface domes, improving resilience against supply chain delays.",
		ticker = "CETIBIO", inst = 0.005, drift = 0.003,
	},
	{
		cat = "POLITICS",
		head = "PORT AUTHORITY PUBLISHES QUARTERLY TAX & INFRASTRUCTURE LEDGER IN %s",
		sum = "Commercial docking fees and trade levies support local starport defense grids.",
		body = "The %s Station Treasury released routine quarterly accounting figures, citing healthy commercial trade compliance and continued funding for orbital traffic control.",
		ticker = nil,
	},
	{
		cat = "MARKET",
		head = "BELTER ASSAY OFFICE LOGS STEADY RING EXTRACTION ACTIVITY IN %s",
		sum = "Refinery tenders continue absorbing metallic and rocky asteroid ore deliveries.",
		body = "Mineral brokers at %s report consistent incoming ore shipments from automated and independent mining craft operating in nearby planetary ring systems.",
		ticker = "SIRIUS", inst = 0.006, drift = 0.004,
	},
	{
		cat = "FRONTIER",
		head = "CARTOGRAPHIC GUILD PAYS RECORD SURVEY BOUNTIES AT %s",
		sum = "Independent explorers turn in deep-range planetary and anomaly scans.",
		body = "Universal Cartographics desks in %s logged brisk survey submissions this cycle, feeding fresh frontier prospects into regional expansion queues.",
		ticker = "GUTAMAYA", inst = 0.005, drift = 0.003,
	},
	{
		cat = "FRONTIER",
		head = "FRONTIER SHIPYARD ORDERS SURGE FOR LONG-RANGE HAULERS IN %s",
		sum = "Trade fleet captains outfit bulk freighters for outer-rim staging depot runs.",
		body = "Orbital outfitting bays at %s report strong demand for FSD boosters, cargo racks, and defensive shield emitters from independent logistics outfits.",
		ticker = "ACHILLES", inst = 0.007, drift = 0.004,
	},
	{
		cat = "HUMANITARIAN",
		head = "COLONIAL HABITAT LAUNCHES EXPAND CIVIC BERTHS AROUND %s",
		sum = "Prefabricated pressurized modules accommodate growing frontier workforces.",
		body = "Station planners in %s commissioned new residential rings and hydroponic annexes to support incoming commercial crews and surveyors.",
		ticker = "AGRICORE", inst = 0.006, drift = 0.004,
	},
	{
		cat = "FRONTIER",
		head = "DEEP-RANGE NAVIGATION BEACONS UPGRADED ACROSS %s CORRIDOR",
		sum = "Supercruise telemetry relays improve transit safety for outer-sector pilots.",
		body = "Engineering crews stationed in %s calibrated high-gain subspace transponders, extending reliable navigation locks along frontier trade routes.",
		ticker = "UNITRANS", inst = 0.005, drift = 0.003,
	},
}

function InterCast.FormatDate(t)
	t = t or Game.time or 0
	if Game.GetPartsFromDateTime then
		local _, _, _, day, month, year = Game.GetPartsFromDateTime(t)
		if year then
			return string.format("%04d-%02d-%02d", year, month, day)
		end
	end
	local totalDays = math.floor(t / 86400)
	local year = 3200 + math.floor(totalDays / 365)
	local dayOfYear = (totalDays % 365) + 1
	local month = math.min(12, math.floor(dayOfYear / 30) + 1)
	local day = (dayOfYear % 30) + 1
	return string.format("%04d-%02d-%02d", year, month, day)
end

function InterCast.FormatTime(t)
	t = t or Game.time or 0
	if Game.GetPartsFromDateTime then
		local _, minute, hour = Game.GetPartsFromDateTime(t)
		if hour ~= nil and minute ~= nil then
			return string.format("%02d:%02d", hour, minute)
		end
	end
	local secInDay = math.floor(t) % 86400
	local hour = math.floor(secInDay / 3600)
	local minute = math.floor((secInDay % 3600) / 60)
	return string.format("%02d:%02d", hour, minute)
end

function InterCast.NormalizeDate(rawDate, ts)
	if not rawDate or rawDate == "" then
		return InterCast.FormatDate(ts)
	end
	local y, m, d = tostring(rawDate):match("^(%d%d%d%d)%.(%d%d)%.(%d%d)$")
	if y and m and d then
		return string.format("%s-%s-%s", y, m, d)
	end
	if tostring(rawDate):match("^%d%d%d%d%-%d%d%-%d%d$") then
		return tostring(rawDate)
	end
	return InterCast.FormatDate(ts)
end

local function generateSeedArticles()
	articles = {}
	local articleIdCounter = 1
	local baseTs = Game.time or 0

	for categoryName, templateList in pairs(STORY_TEMPLATES) do
		for _, t in ipairs(templateList) do
			local ts = math.max(0, baseTs - articleIdCounter * 240)
			table.insert(articles, {
				id = "art_" .. tostring(articleIdCounter),
				category = categoryName,
				tier = "MAJOR",
				isAmbient = true,
				headline = t.headline,
				system = t.system or (t.headline:match("IN ([%a%s%d']+)") or t.headline:match("ON ([%a%s%d']+)") or "Sol"),
				systemPath = t.systemPath,
				timestamp = ts,
				date = InterCast.FormatDate(ts),
				timeStr = InterCast.FormatTime(ts),
				bureau = t.bureau,
				summary = t.summary,
				body = t.body,
				urgent = t.urgent or false,
			})
			articleIdCounter = articleIdCounter + 1
		end
	end
end

local function toSystemPath(p)
	if not p then return nil end
	if type(p) == "userdata" then return p end
	if type(p) == "table" and p.x ~= nil and p.y ~= nil and p.z ~= nil and p.i ~= nil then
		local ok, sp = pcall(SystemPath.New, p.x, p.y, p.z, p.i)
		if ok then return sp end
	end
	return nil
end

local function pickDynamicSystemName(MacroEngine, rand, fallbackList)
	if Game.GetFactions and rand:Number(0, 1) < 0.65 then
		local okF, facs = pcall(Game.GetFactions)
		if okF and type(facs) == "table" and #facs > 0 then
			for _ = 1, 4 do
				local f = facs[rand:Integer(1, #facs)]
				if f and f.name and f.hasHomeworld and f.homeworld and not (Game.IsFactionEliminated and Game.IsFactionEliminated(f.name)) then
					if MacroEngine and MacroEngine.GetCachedFactionSystems then
						local entries = MacroEngine.GetCachedFactionSystems(f.name)
						if entries and #entries > 0 then
							local pick = entries[rand:Integer(1, #entries)]
							if pick and pick.name then
								return pick.name, pick.path
							end
						end
					end
					return f.name, f.homeworld.SystemOnly and f.homeworld:SystemOnly() or f.homeworld
				end
			end
		end
	end
	return fallbackList[rand:Integer(1, #fallbackList)], nil
end

local function applyWireStockRipple(StockExchange, ticker, inst, drift, headline, effectsList)
	if not ticker or not StockExchange or not StockExchange.ApplyNewsShock then return end
	pcall(StockExchange.ApplyNewsShock, ticker, inst, drift, 18, headline)
	local stObj = StockExchange.GetStock and StockExchange.GetStock(ticker) or nil
	if stObj and effectsList then
		table.insert(effectsList, {
			ticker = stObj.ticker,
			name = stObj.name,
			instantPct = inst * 100.0,
			dailyDriftPct = drift * 100.0,
			currentPrice = stObj.price,
			basePrice = stObj.basePrice,
			note = string.format("Live Wire Impact (%+.2f%% instant, %+.2f%%/day)", inst * 100.0, drift * 100.0),
		})
	end
end

local function generateSingleWireArticle(ts, rand)
	wireSeqCounter = wireSeqCounter + 1
	local MacroEngine = getMacroEngine()
	local StockExchange = getStockExchange()
	local okMacro = MacroEngine ~= nil
	local okStock = StockExchange ~= nil
	local crises = (MacroEngine and MacroEngine.GetActiveCrises) and MacroEngine.GetActiveCrises() or {}
	local projects = (MacroEngine and MacroEngine.GetActiveExpansionProjects) and MacroEngine.GetActiveExpansionProjects() or {}
	local campaigns = (MacroEngine and MacroEngine.GetActiveCampaigns) and MacroEngine.GetActiveCampaigns() or {}
	local treaties = (MacroEngine and MacroEngine.GetActiveTreaties) and MacroEngine.GetActiveTreaties() or {}
	local tensions = (MacroEngine and MacroEngine.GetBorderTensions) and MacroEngine.GetBorderTensions() or {}
	local outposts = (MacroEngine and MacroEngine.GetDistantOutposts) and MacroEngine.GetDistantOutposts() or {}
	local constructed = (Game.GetConstructedStations) and Game.GetConstructedStations() or {}
	local systems = (okMacro and MacroEngine and MacroEngine.GetRegionalSystems) and MacroEngine.GetRegionalSystems()
		or { "Sol", "Tau Ceti", "Alpha Centauri", "Barnard's Star", "Sirius", "Vega", "Epsilon Eridani", "Procyon" }

	local dateStr = InterCast.FormatDate(ts)
	local timeStr = InterCast.FormatTime(ts)
	local PoliticsEngine = getPoliticsEngine()
	local InterCastWriter = getInterCastWriter()
	local roll = rand:Number(0, 1)

	-- Beat 1 (~20%): Political Distrust, Scandals & Governance (Live PoliticsEngine + InterCastWriter)
	if roll < 0.20 and PoliticsEngine and PoliticsEngine.GetWireStoryContext and InterCastWriter and InterCastWriter.Compose then
		local preferMinor = (rand:Number(0, 1) < 0.55)
		local ctx = PoliticsEngine.GetWireStoryContext(rand, ts, preferMinor)
		if ctx then
			local topicRoll = rand:Number(0, 1)
			if topicRoll < 0.45 then
				ctx.topic = "POLITICAL_SCANDAL_DISTRUST"
				if ctx.parentFaction and rand:Number(0, 1) < 0.50 then
					ctx.subKind = "MINOR_CLASH"
				elseif rand:Number(0, 1) < 0.50 then
					ctx.subKind = "BROKEN_PLEDGE"
				else
					ctx.subKind = "LEAK"
				end
			elseif topicRoll < 0.75 then
				ctx.topic = "POLL_AND_CONFIDENCE"
			else
				ctx.topic = "PUBLIC_ANGER_UNREST"
			end
			local composed = InterCastWriter.Compose(ctx, rand)
			return {
				id = string.format("art_wire_%d_%d", math.floor(ts), wireSeqCounter),
				category = composed.category,
				tier = ctx.tier or (ctx.isMajor and "MAJOR" or "REGIONAL"),
				isAmbient = (ctx.topic == "POLL_AND_CONFIDENCE"),
				factionName = ctx.factionName,
				leaderName = ctx.leaderName,
				headline = composed.headline,
				system = ctx.systemName,
				systemPath = ctx.systemPath,
				timestamp = ts,
				date = dateStr,
				timeStr = timeStr,
				bureau = composed.bureau,
				summary = composed.summary,
				body = composed.body,
				urgent = composed.urgent,
				effects = { source = "Live Political Wire", stocks = {}, commodities = {} },
			}
		end
	end

	-- Beat 2 (~20%): Frontier Gold Rush & Expansion Races (Zero-Meta)
	if roll < 0.40 and (#projects > 0 or #outposts > 0 or #constructed > 0) then
		if #projects > 0 and rand:Number(0, 1) < 0.65 then
			local proj = projects[rand:Integer(1, #projects)]
			local stockEffects = {}
			local sysName = proj.stagingSystemName or proj.targetName or "Frontier"
			local sysPath = toSystemPath(proj.stagingSystemPath) or toSystemPath(proj.targetPath)
			local topComm, topRem = "metal alloys", 0
			for cname, mItem in pairs(proj.manifest or {}) do
				local rem = math.max(0, (mItem.required or 0) - (mItem.delivered or 0))
				if rem > topRem then
					topRem = rem
					topComm = cname:gsub("_", " ")
				end
			end
			local subKind = (proj.status == "CONVOY_TRANSIT") and "CONVOY_TRANSIT" or "STAGING"
			if subKind == "CONVOY_TRANSIT" then
				sysName = proj.targetName
				sysPath = toSystemPath(proj.targetPath)
				applyWireStockRipple(StockExchange, "COREDYN", 0.011, 0.007, "Convoy Dispatch: " .. tostring(proj.targetName), stockEffects)
			else
				applyWireStockRipple(StockExchange, "SIRIUS", 0.011, 0.007, "Staging Demand: " .. tostring(proj.stagingSystemName), stockEffects)
			end
			local artData = (InterCastWriter and InterCastWriter.Compose) and InterCastWriter.Compose({
				topic = "FRONTIER_EXPANSION",
				subKind = subKind,
				tier = (proj.tier and proj.tier >= 3 or subKind == "CONVOY_TRANSIT") and "MAJOR" or "REGIONAL",
				factionName = proj.factionName,
				systemName = sysName,
				targetName = proj.targetName,
				stagingSystemName = proj.stagingSystemName,
				stationName = proj.stationName,
				topCommodity = topComm,
				tonsNeeded = topRem,
				dominantBloc = "FRONTIER",
				emotion = "DEFAULT",
			}, rand) or {
				category = (subKind == "CONVOY_TRANSIT") and "FRONTLINE" or "FRONTIER",
				tier = "REGIONAL",
				headline = string.format("FRONTIER LOGISTICS: %s DEPOT SEEKS %s FOR %s", string.upper(sysName), string.upper(topComm), string.upper(proj.targetName)),
				summary = string.format("%s quartermasters offer scarcity premiums for %s bound for %s.", proj.stagingStationName, topComm, proj.targetName),
				body = string.format("Haulers and fleet captains in %s are supplying %s to assemble %s in %s.", sysName, topComm, proj.stationName, proj.targetName),
				bureau = "InterCast Frontier Expansion Wire",
				urgent = (subKind == "CONVOY_TRANSIT"),
			}
			return {
				id = string.format("art_wire_%d_%d", math.floor(ts), wireSeqCounter),
				category = artData.category,
				tier = artData.tier,
				isAmbient = false,
				factionName = proj.factionName,
				headline = artData.headline,
				system = sysName,
				systemPath = sysPath,
				timestamp = ts,
				date = dateStr,
				timeStr = timeStr,
				bureau = artData.bureau,
				summary = artData.summary,
				body = artData.body,
				urgent = artData.urgent,
				effects = {
					source = "Live Expansion Logistics",
					stocks = stockEffects,
					commodities = {
						{
							label = "Metal Alloys, Industrial Machinery, Mining Machinery, Computers",
							note = string.format("STAGING DEPOT: %s (%s) active manifest", proj.stagingStationName, proj.stagingSystemName),
						}
					},
				},
			}
		elseif #outposts > 0 and (#constructed == 0 or rand:Number(0, 1) < 0.45) then
			local outp = outposts[rand:Integer(1, #outposts)]
			local stockEffects = {}
			local headline = outp.flipped
				and string.format("SECURITY ALERT: %s REMAINS UNDER ROGUE CONTROL IN %s", string.upper(outp.stationName), string.upper(outp.systemName))
				or string.format("SCIENCE WIRE: %s TRANSMITS DEEP-SPACE ASSAYS FROM %s", string.upper(outp.stationName), string.upper(outp.systemName))
			local summary = outp.flipped
				and string.format("%s reclamation contracts remain open for independent combat pilots.", outp.ownerFaction)
				or string.format("%s researchers report uninterrupted zero-G observations far beyond core borders.", outp.ownerFaction)
			local body = outp.flipped
				and string.format("Armed hostiles continue occupying %s in %s following its seizure from %s. Tactical wings are clearing the sector under Deep Range Command bounties.", outp.stationName, outp.systemName, outp.ownerFaction)
				or string.format("Operating as an isolated %s listening post, %s in %s continues logging exotic stellar spectra and deep-space navigation telemetry.", outp.ownerFaction, outp.stationName, outp.systemName)
			applyWireStockRipple(StockExchange, "ACHILLES", 0.008, 0.005, headline, stockEffects)
			return {
				id = string.format("art_wire_%d_%d", math.floor(ts), wireSeqCounter),
				category = outp.flipped and "FRONTLINE" or "FRONTIER",
				tier = "REGIONAL",
				isAmbient = true,
				factionName = outp.ownerFaction,
				headline = headline,
				system = outp.systemName,
				systemPath = toSystemPath(outp.systemPath),
				timestamp = ts,
				date = dateStr,
				timeStr = timeStr,
				bureau = "InterCast Deep Range Intelligence",
				summary = summary,
				body = body,
				urgent = outp.flipped == true,
				effects = { source = "Deep Outpost Telemetry", stocks = stockEffects, commodities = {} },
			}
		elseif #constructed > 0 then
			local rec = constructed[rand:Integer(1, #constructed)]
			local stockEffects = {}
			local sName = rec.stationName or ((rec.ownerFaction or "Frontier") .. " Sector")
			local headline = string.format("NEW COLONY REPORT: %s EXPANDS COMMERCE IN %s", string.upper(rec.stationName or sName), string.upper(rec.ownerFaction or "FRONTIER"))
			applyWireStockRipple(StockExchange, "AGRICORE", 0.009, 0.006, headline, stockEffects)
			return {
				id = string.format("art_wire_%d_%d", math.floor(ts), wireSeqCounter),
				category = "FRONTIER",
				tier = "REGIONAL",
				isAmbient = true,
				factionName = rec.ownerFaction,
				headline = headline,
				system = sName,
				systemPath = rec.systemPath,
				timestamp = ts,
				date = dateStr,
				timeStr = timeStr,
				bureau = "InterCast Frontier Commerce Wire",
				summary = string.format("%s frontier port reports growing trade volume and docking traffic.", rec.ownerFaction),
				body = string.format("Constructed under %s charter, %s in %s now supports active commodity markets, refueling services, and regional bulletin board tenders.",
					rec.ownerFaction, rec.stationName, sName),
				urgent = false,
				effects = { source = "Frontier Settlement Wire", stocks = stockEffects, commodities = {} },
			}
		end
	end

	-- Beat 3 (~20%): Geopolitical Brinkmanship & Frontlines (Zero-Meta)
	if roll < 0.60 and (#campaigns > 0 or #tensions > 0 or #treaties > 0) then
		local stockEffects = {}
		if #campaigns > 0 and rand:Number(0, 1) < 0.50 then
			local camp = campaigns[rand:Integer(1, #campaigns)]
			local sysName = (camp.systems and camp.systems[1]) or camp.contestedSystem or camp.factionName
			local artData = (InterCastWriter and InterCastWriter.Compose) and InterCastWriter.Compose({
				topic = "GEOPOLITICAL_BRINKMANSHIP",
				subKind = "ACTIVE_THEATER",
				tier = "MAJOR",
				factionName = camp.factionName,
				factionA = camp.factionName,
				factionB = camp.opponentFaction,
				systemName = sysName,
				dominantBloc = "MILITARY",
				emotion = "ANXIETY",
				urgent = true,
			}, rand) or {
				category = "FRONTLINE",
				tier = "MAJOR",
				headline = string.format("THEATER SITREP: %s AND %s CLASH NEAR %s", string.upper(camp.factionName), string.upper(camp.opponentFaction or "HOSTILES"), string.upper(sysName)),
				summary = string.format("Active naval operations reported across %s.", table.concat(camp.systems or { sysName }, ", ")),
				body = string.format("Military correspondents report sustained frontline engagements around %s between %s and %s.", sysName, camp.factionName, camp.opponentFaction or "hostile forces"),
				bureau = string.format("InterCast %s Defense Desk", camp.factionName),
				urgent = true,
			}
			applyWireStockRipple(StockExchange, "COREDYN", 0.012, 0.008, artData.headline, stockEffects)
			return {
				id = string.format("art_wire_%d_%d", math.floor(ts), wireSeqCounter),
				category = "FRONTLINE",
				tier = "MAJOR",
				isAmbient = false,
				factionName = camp.factionName,
				headline = artData.headline,
				system = sysName,
				systemPath = toSystemPath(camp.contestedSystemPath),
				timestamp = ts,
				date = dateStr,
				timeStr = timeStr,
				bureau = artData.bureau,
				summary = artData.summary,
				body = artData.body,
				urgent = true,
				effects = { source = "Live Theater Command Wire", stocks = stockEffects, commodities = {} },
			}
		elseif #tensions > 0 and rand:Number(0, 1) < 0.65 then
			local tn = tensions[rand:Integer(1, #tensions)]
			local artData = (InterCastWriter and InterCastWriter.Compose) and InterCastWriter.Compose({
				topic = "GEOPOLITICAL_BRINKMANSHIP",
				subKind = "STANDOFF",
				tier = "MAJOR",
				factionName = tn.factionA,
				factionA = tn.factionA,
				factionB = tn.factionB,
				systemName = tn.factionA,
				dominantBloc = "MERCHANTS",
				emotion = "ANXIETY",
				urgent = (tn.tension or 0) >= 65,
			}, rand) or {
				category = "POLITICS",
				tier = "MAJOR",
				headline = string.format("BORDER BRINKMANSHIP: %s–%s STANDOFF ESCALATES", string.upper(tn.factionA), string.upper(tn.factionB)),
				summary = string.format("Rival prospecting and patrol overlaps keep %s and %s on heightened alert.", tn.factionA, tn.factionB),
				body = string.format("Strategic analysts warn that continued frontier encroachment between %s and %s could trigger formal border skirmishes.", tn.factionA, tn.factionB),
				bureau = "InterCast Diplomatic Desk",
				urgent = (tn.tension or 0) >= 65,
			}
			applyWireStockRipple(StockExchange, "COREDYN", 0.008, 0.005, artData.headline, stockEffects)
			return {
				id = string.format("art_wire_%d_%d", math.floor(ts), wireSeqCounter),
				category = "POLITICS",
				tier = "MAJOR",
				isAmbient = false,
				factionName = tn.factionA,
				headline = artData.headline,
				system = tn.factionA,
				timestamp = ts,
				date = dateStr,
				timeStr = timeStr,
				bureau = artData.bureau,
				summary = artData.summary,
				body = artData.body,
				urgent = artData.urgent,
				effects = { source = "Geopolitical Tension Wire", stocks = stockEffects, commodities = {} },
			}
		elseif #treaties > 0 then
			local tr = treaties[rand:Integer(1, #treaties)]
			local artData = (InterCastWriter and InterCastWriter.Compose) and InterCastWriter.Compose({
				topic = "GEOPOLITICAL_BRINKMANSHIP",
				subKind = "TREATY",
				tier = "MAJOR",
				factionName = tr.factionA,
				factionA = tr.factionA,
				factionB = tr.factionB,
				systemName = tr.factionA,
				dominantBloc = "MERCHANTS",
				emotion = "RELIEF",
			}, rand) or {
				category = "POLITICS",
				tier = "MAJOR",
				headline = string.format("%s AND %s RENEW FRAGILE BORDER ACCORD", string.upper(tr.factionA), string.upper(tr.factionB)),
				summary = string.format("Mutual non-aggression covenant keeps core borders stable between %s and %s.", tr.factionA, tr.factionB),
				body = string.format("Commercial shipping continues flowing across the %s–%s frontier under standing diplomatic guarantees.", tr.factionA, tr.factionB),
				bureau = "InterCast Diplomatic Desk",
				urgent = false,
			}
			applyWireStockRipple(StockExchange, "UNITRANS", 0.007, 0.004, artData.headline, stockEffects)
			return {
				id = string.format("art_wire_%d_%d", math.floor(ts), wireSeqCounter),
				category = "POLITICS",
				tier = "MAJOR",
				isAmbient = true,
				factionName = tr.factionA,
				headline = artData.headline,
				system = tr.factionA,
				timestamp = ts,
				date = dateStr,
				timeStr = timeStr,
				bureau = artData.bureau,
				summary = artData.summary,
				body = artData.body,
				urgent = false,
				effects = { source = "Treaty Compliance Wire", stocks = stockEffects, commodities = {} },
			}
		end
	end

	-- Beat 4 (~20%): Mass Public Anger, Crises & Humanitarian Fallout
	if roll < 0.80 and #crises > 0 then
		local c = crises[rand:Integer(1, #crises)]
		local cSysUpper = string.upper(c.system or "CORE")
		local followHeads = {
			OUTBREAK = {
				"MEDICAL LOGISTICS UPDATE: QUARANTINE CHECKPOINTS ACTIVE IN " .. cSysUpper,
				"Cold-chain pharma transports receive priority docking lanes across affected orbital stations.",
				"Health coordinators in " .. c.system .. " report ongoing demand for vaccines, broad-spectrum medicines, and atmospheric scrubbers as containment protocols continue."
			},
			FAMINE = {
				"CALORIC RELIEF DISPATCH: GRAIN TENDERS REMAIN ELEVATED IN " .. cSysUpper,
				"Starport agricultural directors renew emergency import subsidies for food freighters.",
				"Relief convoys arriving in " .. c.system .. " continue discharging grain and synthesized rations while damaged greenhouse sectors undergo reconstruction."
			},
			BLOCKADE = {
				"BLOCKADE WATCH: PATROL CORRIDORS ENFORCED AROUND " .. cSysUpper .. " PORTS",
				"Customs cutters continue intercepting contraband freighters near orbital exclusion buoys.",
				"Naval task forces stationed in " .. c.system .. " maintain strict cargo manifests and heightened tax surcharges on military and strategic commodities."
			},
			INSURGENCY = {
				"TACTICAL WIRE: SKIRMISHES CONTINUE ALONG " .. cSysUpper .. " OUTER LANES",
				"Mercenary and defense patrols clash with insurgent raiders near orbital installations.",
				"Security advisories remain in force across " .. c.system .. ", with freight captains warned of elevated pirate and insurgent interdiction activity."
			},
			MINERAL_RUSH = {
				"MINING EXCHANGE: SPECULATIVE ORE BIDS HOLD STRONG IN " .. cSysUpper,
				"Belter syndicates expand extraction claims across rich planetary ring belts.",
				"Refineries in " .. c.system .. " report heavy traffic from automated mining barges and mining machinery haulers capitalizing on the assay boom."
			},
			SUPPLY_GLUT = {
				"WAREHOUSE OVERHANG: SMELTING STOCKPILES WEIGH ON " .. cSysUpper .. " QUOTES",
				"Commodity depots struggle to clear surplus raw metals and industrial ores.",
				"Spot prices for ores and refined metals remain deeply discounted in " .. c.system .. " while export freighters gradually draw down excess warehouse stock."
			},
			TARIFF_WAR = {
				"CUSTOMS ALERT: BORDER SURCHARGES SLOW TECH IMPORTS INTO " .. cSysUpper,
				"Commercial haulers absorb higher import levies on machinery and avionics.",
				"Customs inspectors in " .. c.system .. " continue enforcing retaliatory tariff schedules on high-tech cargo, boosting local system tax assessments."
			},
			LABOR_STRIKE = {
				"PORT DISPATCH: DOCKING GANTRIES OPERATE ON SKELETON CREWS IN " .. cSysUpper,
				"Freight turnaround queues persist across major orbital terminals.",
				"Union pickets remain active at starport cargo bays in " .. c.system .. ", tightening local availability of industrial machinery and alloys."
			},
			ANTITRUST_PROBE = {
				"REGULATORY WIRE: TRADE TRIBUNAL CONTINUES HEARINGS IN " .. cSysUpper,
				"Corporate compliance auditors review regional freight and pharma pricing records.",
				"Antitrust investigators in " .. c.system .. " released interim subpoena schedules, keeping aerospace and pharmaceutical equities under pressure."
			},
			INDUSTRIAL_DISASTER = {
				"SAFETY BULLETIN: ORBITAL REPAIR CREWS REBUILD RING PLANTS IN " .. cSysUpper,
				"Propellant and industrial parts remain constrained during containment work.",
				"Engineering salvage barges in " .. c.system .. " continue clearing orbital debris around damaged manufacturing docks."
			},
		}
		local tpl = followHeads[c.type] or {
			"REGIONAL UPDATE: ONGOING SITUATION MONITORED IN " .. cSysUpper,
			c.summary or "Regional authorities continue active response operations.",
			c.body or ("Station authorities in " .. c.system .. " continue monitoring regional developments."),
		}

		local stockFx = (okStock and StockExchange and StockExchange.GetCrisisStockImpacts) and StockExchange.GetCrisisStockImpacts(c) or {}
		local commFx = (okMacro and MacroEngine and MacroEngine.GetCommodityEffectsForCrisis) and MacroEngine.GetCommodityEffectsForCrisis(c) or {}
		local taxFx = (okMacro and MacroEngine and MacroEngine.GetTaxEffectForCrisis) and MacroEngine.GetTaxEffectForCrisis(c) or nil
		local piracyFx = (okMacro and MacroEngine and MacroEngine.GetPiracyEffectForCrisis) and MacroEngine.GetPiracyEffectForCrisis(c) or nil

		return {
			id = string.format("art_wire_%d_%d", math.floor(ts), wireSeqCounter),
			category = c.category or "MARKET",
			tier = ((c.severity or 1) >= 2) and "MAJOR" or "REGIONAL",
			isAmbient = false,
			factionName = c.factionName,
			headline = tpl[1],
			system = c.system,
			systemPath = toSystemPath(c.systemPath),
			timestamp = ts,
			date = dateStr,
			timeStr = timeStr,
			bureau = string.format("InterCast %s Bureau", c.system),
			summary = tpl[2],
			body = tpl[3],
			urgent = (c.severity or 1) >= 2,
			effects = {
				source = "MacroGalaxy Crisis Follow-Up",
				crisis = {
					id = c.id,
					system = c.system,
					type = c.type,
					severity = c.severity,
				},
				stocks = stockFx,
				commodities = commFx,
				tax = taxFx,
				piracy = piracyFx,
			},
		}
	end

	-- Beat 5 (~20%): Street-Level Economic Fallout, Corporate & Security Wire (ambient fallback)
	local subRoll = rand:Number(0, 1)
	if subRoll < 0.45 then
		local tmpl = CORP_NEWS_EVENTS[rand:Integer(1, #CORP_NEWS_EVENTS)]
		local isPositive = rand:Number(0, 1) < 0.52
		local sign = isPositive and 1 or -1
		local instPct = sign * tmpl.instMag * rand:Number(0.65, 1.35)
		local driftPct = sign * tmpl.driftMag * rand:Number(0.65, 1.35)
		local headline = isPositive and tmpl.posHead or tmpl.negHead
		local summary = isPositive and tmpl.posSum or tmpl.negSum
		local body = isPositive and tmpl.posBody or tmpl.negBody

		local stockEffects = {}
		if okStock and StockExchange and StockExchange.ApplyNewsShock then
			StockExchange.ApplyNewsShock(tmpl.ticker, instPct, driftPct, 24, headline)
			local stObj = StockExchange.GetStock(tmpl.ticker)
			if stObj then
				table.insert(stockEffects, {
					ticker = stObj.ticker,
					name = stObj.name,
					instantPct = instPct * 100.0,
					dailyDriftPct = driftPct * 100.0,
					currentPrice = stObj.price,
					basePrice = stObj.basePrice,
					note = string.format("Direct Wire Shock (%+.2f%% instant, %+.2f%%/day for 24h)", instPct * 100.0, driftPct * 100.0),
				})
			end
		end

		return {
			id = string.format("art_wire_%d_%d", math.floor(ts), wireSeqCounter),
			category = tmpl.category,
			tier = "MAJOR",
			isAmbient = true,
			headline = headline,
			system = tmpl.system,
			timestamp = ts,
			date = dateStr,
			timeStr = timeStr,
			bureau = "InterCast Financial Wire",
			summary = summary,
			body = body,
			urgent = math.abs(instPct) >= 0.022,
			effects = {
				source = "Corporate Equity Wire",
				stocks = stockEffects,
				commodities = {},
			},
		}
	elseif subRoll < 0.72 then
		local sysName, sysPath = pickDynamicSystemName(MacroEngine, rand, systems)
		local sec = SECURITY_DISPATCHES[rand:Integer(1, #SECURITY_DISPATCHES)]
		local stockEffects = {}
		if sec.corpTicker and okStock and StockExchange and StockExchange.ApplyNewsShock then
			StockExchange.ApplyNewsShock(sec.corpTicker, sec.corpInst, sec.corpDrift, 12, string.format(sec.head, string.upper(sysName)))
			local stObj = StockExchange.GetStock(sec.corpTicker)
			if stObj then
				table.insert(stockEffects, {
					ticker = stObj.ticker,
					name = stObj.name,
					instantPct = sec.corpInst * 100.0,
					dailyDriftPct = sec.corpDrift * 100.0,
					currentPrice = stObj.price,
					basePrice = stObj.basePrice,
					note = string.format("Security Wire Reaction (%+.2f%% instant, %+.2f%%/day)", sec.corpInst * 100.0, sec.corpDrift * 100.0),
				})
			end
		end
		return {
			id = string.format("art_wire_%d_%d", math.floor(ts), wireSeqCounter),
			category = sec.cat,
			tier = "REGIONAL",
			isAmbient = true,
			headline = string.format(sec.head, string.upper(sysName)),
			system = sysName,
			systemPath = sysPath,
			timestamp = ts,
			date = dateStr,
			timeStr = timeStr,
			bureau = "InterCast Security Wire",
			summary = sec.sum,
			body = string.format(sec.body, sysName),
			urgent = sec.urgent,
			effects = {
				source = "Regional Security Wire",
				stocks = stockEffects,
				commodities = {},
				piracy = (sec.piracyDelta ~= 0) and {
					threatDeltaPct = sec.piracyDelta,
					note = string.format("Reported corridor hazard shift (%+.1f%% regional threat)", sec.piracyDelta)
				} or nil,
			},
		}
	else
		local sysName, sysPath = pickDynamicSystemName(MacroEngine, rand, systems)
		if Game.system and rand:Number(0, 1) < 0.20 then
			sysName = Game.system.name
			sysPath = Game.system.path
		end
		local civ = CIVIC_DISPATCHES[rand:Integer(1, #CIVIC_DISPATCHES)]
		local stockEffects = {}
		if civ.ticker and okStock and StockExchange and StockExchange.ApplyNewsShock then
			local dir = (rand:Number(0, 1) < 0.65) and 1 or -1
			local inst = dir * civ.inst
			local drift = dir * civ.drift
			StockExchange.ApplyNewsShock(civ.ticker, inst, drift, 12, string.format(civ.head, string.upper(sysName)))
			local stObj = StockExchange.GetStock(civ.ticker)
			if stObj then
				table.insert(stockEffects, {
					ticker = stObj.ticker,
					name = stObj.name,
					instantPct = inst * 100.0,
					dailyDriftPct = drift * 100.0,
					currentPrice = stObj.price,
					basePrice = stObj.basePrice,
					note = string.format("Sector Wire Drift (%+.2f%% instant, %+.2f%%/day)", inst * 100.0, drift * 100.0),
				})
			end
		end
		return {
			id = string.format("art_wire_%d_%d", math.floor(ts), wireSeqCounter),
			category = civ.cat,
			tier = "REGIONAL",
			isAmbient = true,
			headline = string.format(civ.head, string.upper(sysName)),
			system = sysName,
			systemPath = sysPath,
			timestamp = ts,
			date = dateStr,
			timeStr = timeStr,
			bureau = string.format("InterCast %s Desk", sysName),
			summary = civ.sum,
			body = string.format(civ.body, sysName),
			urgent = false,
			effects = {
				source = "Regional Commerce Wire",
				stocks = stockEffects,
				commodities = {},
			},
		}
	end
end

function InterCast.UpdateWireToTime(curTime, maxBatch)
	if isUpdatingWire then return 0 end
	curTime = curTime or (Game.time or 0)
	if curTime <= 0 then return 0 end

	if #articles == 0 then
		generateSeedArticles()
	end

	if lastWireGenTime <= 0 or curTime < lastWireGenTime then
		lastWireGenTime = math.max(0, curTime - 3600)
		nextWireAt = lastWireGenTime + WIRE_MIN_STEP_SEC
	end

	if curTime < nextWireAt then
		return 0
	end

	local lp = getLoopProfiler()
	local profT = lp and lp.Begin()

	isUpdatingWire = true
	local fna = getFastNewsArcs()
	if fna and fna.AdvanceTo then
		pcall(fna.AdvanceTo, curTime)
	end
	-- Never backfill years of discarded stories on huge time jumps: jump to the latest 2h window
	if (curTime - lastWireGenTime) > WIRE_CATCHUP_WINDOW_SEC then
		lastWireGenTime = curTime - WIRE_CATCHUP_WINDOW_SEC
		nextWireAt = lastWireGenTime + WIRE_MIN_STEP_SEC
	end

	local limit = maxBatch or WIRE_MAX_BATCH_PER_TICK
	local generated = 0
	local rand = Rand.New(math.floor(curTime) + #articles * 31 + wireSeqCounter)

	while nextWireAt <= curTime and generated < limit do
		local artTs = nextWireAt
		local art = generateSingleWireArticle(artTs, rand)
		if art then
			InterCast.AddArticle(art)
			generated = generated + 1
		end
		lastWireGenTime = artTs
		nextWireAt = artTs + rand:Integer(WIRE_MIN_STEP_SEC, WIRE_MAX_STEP_SEC)
	end

	if nextWireAt <= curTime then
		lastWireGenTime = curTime
		nextWireAt = curTime + WIRE_MIN_STEP_SEC
	end

	isUpdatingWire = false
	if lp and profT then lp.End("InterCast.Wire", profT, string.format("%d art", generated)) end
	return generated
end

function InterCast.ForceGenerateBatch(count)
	local n = math.clamp(tonumber(count) or 12, 1, 40)
	local curTime = Game.time or 0
	local rand = Rand.New(math.floor(curTime) + wireSeqCounter * 17 + 77)
	local generated, majorCount, regionalCount = 0, 0, 0
	for i = 1, n do
		local ts = math.max(0, curTime - (n - i) * 2)
		local art = generateSingleWireArticle(ts, rand)
		if art then
			InterCast.AddArticle(art)
			generated = generated + 1
			if (art.tier or "MAJOR") == "REGIONAL" then
				regionalCount = regionalCount + 1
			else
				majorCount = majorCount + 1
			end
		end
	end
	lastWireGenTime = curTime
	nextWireAt = curTime + WIRE_MIN_STEP_SEC
	return generated, majorCount, regionalCount
end

function InterCast.GetArticleDebugEffects(art)
	if not art then return nil end
	local fx = art.effects and {
		source = art.effects.source,
		crisis = art.effects.crisis,
		stocks = art.effects.stocks or {},
		commodities = art.effects.commodities or {},
		tax = art.effects.tax,
		piracy = art.effects.piracy,
	} or {
		source = "Static / Local Wire",
		stocks = {},
		commodities = {},
	}

	-- Enrich with live crisis state if article references a system with an active crisis and fx has no crisis block
	if (not fx.crisis) and art.system then
		local MacroEngine = getMacroEngine()
		if MacroEngine and MacroEngine.GetCrisisForSystem then
			local c = MacroEngine.GetCrisisForSystem(art.system)
			if c then
				fx.crisis = {
					id = c.id,
					system = c.system,
					type = c.type,
					severity = c.severity,
					progress = c.progress,
					progressRate = c.progressRate,
				}
				if #fx.stocks == 0 then
					local StockExchange = getStockExchange()
					if StockExchange and StockExchange.GetCrisisStockImpacts then
						fx.stocks = StockExchange.GetCrisisStockImpacts(c)
					end
				end
				if #fx.commodities == 0 and MacroEngine.GetCommodityEffectsForCrisis then
					fx.commodities = MacroEngine.GetCommodityEffectsForCrisis(c)
				end
				if not fx.tax and MacroEngine.GetTaxEffectForCrisis then
					fx.tax = MacroEngine.GetTaxEffectForCrisis(c)
				end
				if not fx.piracy and MacroEngine.GetPiracyEffectForCrisis then
					fx.piracy = MacroEngine.GetPiracyEffectForCrisis(c)
				end
			end
		end
	end

	return fx
end

function InterCast.GetArticles(categoryFilter, opts)
	if #articles == 0 then
		generateSeedArticles()
	end
	if Game.player and (Game.time or 0) >= nextWireAt then
		InterCast.UpdateWireToTime(Game.time)
	end

	local tierFilter = opts and opts.tier or "ALL"
	local factionFilter = opts and opts.faction or nil
	local leaderFilter = opts and opts.leader or nil
	local threadFilter = opts and opts.threadId or nil
	local trendFilter = opts and opts.trendId or nil
	local hasCat = categoryFilter and categoryFilter ~= "ALL"
	local hasTier = tierFilter and tierFilter ~= "ALL"
	local hasFac = factionFilter and factionFilter ~= "" and factionFilter ~= "ALL"
	local hasLdr = leaderFilter and leaderFilter ~= ""
	local hasThr = threadFilter and threadFilter ~= ""
	local hasTrd = trendFilter and trendFilter ~= ""

	if not hasCat and not hasTier and not hasFac and not hasLdr and not hasThr and not hasTrd then
		return articles
	end

	local filtered = {}
	for _, art in ipairs(articles) do
		local ok = true
		if hasCat and art.category ~= categoryFilter then ok = false end
		if ok and hasTier and (art.tier or "MAJOR") ~= tierFilter then ok = false end
		if ok and hasFac and art.factionName ~= factionFilter then ok = false end
		if ok and hasLdr and art.leaderName ~= leaderFilter then ok = false end
		if ok and hasThr and art.threadId ~= threadFilter then ok = false end
		if ok and hasTrd and art.trendId ~= trendFilter then ok = false end
		if ok then
			table.insert(filtered, art)
		end
	end
	return filtered
end

function InterCast.GetThreadArticles(threadId)
	local out = {}
	if not threadId or threadId == "" then return out end
	for _, art in ipairs(articles) do
		if art.threadId == threadId then
			table.insert(out, art)
		end
	end
	table.sort(out, function(a, b)
		return (a.timestamp or 0) < (b.timestamp or 0)
	end)
	return out
end

function InterCast.GetFilterOptions()
	local facSet, ldrSet = {}, {}
	local factions, leaders = {}, {}
	for _, art in ipairs(articles) do
		if art.factionName and art.factionName ~= "" and not facSet[art.factionName] then
			facSet[art.factionName] = true
			table.insert(factions, art.factionName)
		end
		if art.leaderName and art.leaderName ~= "" and not ldrSet[art.leaderName] then
			ldrSet[art.leaderName] = true
			table.insert(leaders, art.leaderName)
		end
	end
	table.sort(factions)
	table.sort(leaders)
	return { factions = factions, leaders = leaders }
end

function InterCast.GetLatestHeadline(uiTime)
	if #articles == 0 then
		generateSeedArticles()
	end

	if uiTime and (uiTime - lastHeadlineSwitchTime >= TICKER_CYCLE_INTERVAL) then
		currentHeadlineIndex = currentHeadlineIndex + 1
		if currentHeadlineIndex > #articles then
			currentHeadlineIndex = 1
		end
		lastHeadlineSwitchTime = uiTime
	end

	return articles[currentHeadlineIndex]
end

function InterCast.CycleNextHeadline()
	if #articles == 0 then
		generateSeedArticles()
	end
	currentHeadlineIndex = currentHeadlineIndex + 1
	if currentHeadlineIndex > #articles then
		currentHeadlineIndex = 1
	end
	return articles[currentHeadlineIndex]
end

local function evictOldestFromPool(targetTier, protectId)
	-- Priority 1: evict oldest unflagged ambient filler in the target tier (outside newest 15)
	for i = #articles, 16, -1 do
		local a = articles[i]
		if a.id ~= protectId and not flaggedArticles[a.id] and a.isAmbient == true and (not targetTier or (a.tier or "MAJOR") == targetTier) then
			table.remove(articles, i)
			return true
		end
	end
	-- Priority 2: evict oldest unflagged entry in the target tier (never the just-inserted article)
	for i = #articles, 1, -1 do
		local a = articles[i]
		if a.id ~= protectId and not flaggedArticles[a.id] and (not targetTier or (a.tier or "MAJOR") == targetTier) then
			table.remove(articles, i)
			return true
		end
	end
	return false
end

local function trimArticles(protectId)
	local majCount, regCount = 0, 0
	for _, a in ipairs(articles) do
		if (a.tier or "MAJOR") == "REGIONAL" then
			regCount = regCount + 1
		else
			majCount = majCount + 1
		end
	end
	while majCount > MAX_MAJOR_ARTICLES do
		if evictOldestFromPool("MAJOR", protectId) then
			majCount = majCount - 1
		else
			break
		end
	end
	while regCount > MAX_REGIONAL_ARTICLES do
		if evictOldestFromPool("REGIONAL", protectId) then
			regCount = regCount - 1
		else
			break
		end
	end
	while #articles > MAX_ARTICLES do
		if not evictOldestFromPool(nil, protectId) then
			table.remove(articles)
		end
	end
end

function InterCast.AddArticle(art)
	if not art then return end
	art.timestamp = art.timestamp or (Game.time or 0)
	if not art.id or art.id == "" then
		wireSeqCounter = (wireSeqCounter or 0) + 1
		art.id = string.format("ic_art_%d_%d", math.floor(art.timestamp), wireSeqCounter)
	end
	art.date = InterCast.NormalizeDate(art.date, art.timestamp)
	art.timeStr = art.timeStr or InterCast.FormatTime(art.timestamp)
	art.tier = (art.tier == "REGIONAL") and "REGIONAL" or "MAJOR"
	art.isAmbient = (art.isAmbient == true)
	if type(art.systemPath) == "table" and art.systemPath.x ~= nil then
		art.systemPath = toSystemPath(art.systemPath)
	end

	local rng = Engine and Engine.rand or nil
	local voices = getInterCastVoices()
	if voices and voices.EnrichArticleOutlet then
		pcall(voices.EnrichArticleOutlet, art, rng)
	end

	local shouldSpawnPersp = false
	if (not spawningPerspectives) and voices and voices.BuildOpposingPerspectives
		and (not art.isAmbient) and (not art.isPerspectiveReply) and (not art.skipPerspectives) then
		local idStr = tostring(art.id or "")
		local headStr = tostring(art.headline or "")
		local isGraceNotice = (idStr:find("^pol_grace_") ~= nil) or (headStr:find("^POLICY GRACE NOTICE") ~= nil)
		if not isGraceNotice then
			local pKey = tostring(art.threadId or art.factionName or art.system or "GALAXY")
			local prevT = lastPerspectiveAtByFac[pKey] or -100000
			if (art.timestamp - prevT) >= 43200 then
				lastPerspectiveAtByFac[pKey] = art.timestamp
				shouldSpawnPersp = true
			end
		end
	end

	-- Insert in descending chronological order (newest timestamp first)
	local insIdx = 1
	local n = #articles
	while insIdx <= n and (articles[insIdx].timestamp or 0) > art.timestamp do
		insIdx = insIdx + 1
	end
	table.insert(articles, insIdx, art)
	trimArticles(art.id)

	if shouldSpawnPersp then
		spawningPerspectives = true
		local okP, replies = pcall(voices.BuildOpposingPerspectives, art, rng)
		if okP and type(replies) == "table" then
			for _, rep in ipairs(replies) do
				InterCast.AddArticle(rep)
			end
		end
		spawningPerspectives = false
	end
end

function InterCast.IsRead(artId)
	if not artId then return false end
	return readArticles[artId] == true
end

function InterCast.MarkRead(artId)
	if artId and not readArticles[artId] then
		readArticles[artId] = true
	end
end

function InterCast.IsFlagged(artId)
	if not artId then return false end
	return flaggedArticles[artId] == true
end

function InterCast.ToggleFlagged(artId)
	if not artId then return false end
	if flaggedArticles[artId] then
		flaggedArticles[artId] = nil
		return false
	else
		flaggedArticles[artId] = true
		return true
	end
end

function InterCast.GetFlaggedCount()
	local count = 0
	for _, _ in pairs(flaggedArticles) do count = count + 1 end
	return count
end

function InterCast.GetUniqueDates()
	local dates = {}
	local seen = {}
	for _, art in ipairs(articles) do
		if art.date and not seen[art.date] then
			seen[art.date] = true
			table.insert(dates, art.date)
		end
	end
	return dates
end

local function onEnterSystem()
	if Game.system and #articles > 0 then
		local sysName = Game.system.name
		local ts = Game.time or 0
		local dateStr = InterCast.FormatDate(ts)
		local MacroEngine = getMacroEngine()
		local stagingProj = (MacroEngine and MacroEngine.GetStagingProjectForStation) and MacroEngine.GetStagingProjectForStation(sysName) or nil
		local crisis = (MacroEngine and MacroEngine.GetCrisisForSystem) and MacroEngine.GetCrisisForSystem(sysName) or nil
		local constructedHere = (Game.GetConstructedStations and Game.system.path) and Game.GetConstructedStations(Game.system.path) or {}

		local fac = Game.system.faction
		local facName = (fac and fac.name) or "Independent"
		local tierDesc = facName
		if fac and fac.name and fac.name ~= "Independent" then
			if fac.isMajor then
				tierDesc = facName .. " (Major Power)"
			elseif fac.parentFaction and fac.parentFaction ~= "" then
				tierDesc = string.format("%s (%s sphere)", facName, fac.parentFaction)
			end
		end

		local cat = "MARKET"
		local headline = string.format("LOCAL WIRE: COMMERCE AND TRADE DISPATCH FROM %s", string.upper(sysName))
		local summary = string.format("Station authorities in %s (%s) report steady starport traffic and active bulletin board contracts.", sysName, tierDesc)
		local body = string.format("Vessels arriving in %s (%s) are reminded to maintain active transponders inside starport traffic corridors. Local exchanges are quoting bulk trades across industrial, agricultural, and mineral markets.", sysName, tierDesc)
		local urgent = false

		if stagingProj then
			cat = "FRONTIER"
			local topComm, topRem = "metal alloys", 0
			for cname, mItem in pairs(stagingProj.manifest or {}) do
				local rem = math.max(0, (mItem.required or 0) - (mItem.delivered or 0))
				if rem > topRem then
					topRem = rem
					topComm = cname:gsub("_", " ")
				end
			end
			headline = string.format("LOCAL STAGING WIRE: %s DEPOT SEEKING %s FOR %s", string.upper(sysName), string.upper(topComm), string.upper(stagingProj.targetName))
			summary = string.format("%s staging depot seeks %dt of %s for %s. Scarcity margins (+35%%–+55%%) active.",
				stagingProj.stagingStationName, topRem, topComm, stagingProj.targetName)
			body = string.format("Arriving haulers in %s can accelerate %s's %s expansion by delivering construction commodities directly to %s or accepting [EXPANSION HAUL] contracts on the bulletin board.",
				sysName, stagingProj.factionName, stagingProj.targetName, stagingProj.stagingStationName)
		elseif constructedHere and #constructedHere > 0 then
			cat = "FRONTIER"
			local cs = constructedHere[1]
			headline = string.format("LOCAL FRONTIER WIRE: %s OPERATIONS ACTIVE IN %s", string.upper(cs.stationName), string.upper(sysName))
			summary = string.format("Newly commissioned %s port %s welcomes incoming commercial and exploration traffic.", cs.ownerFaction, cs.stationName)
			body = string.format("Constructed under %s charter, %s provides frontier docking, refueling, and commodity exchange access in %s.",
				cs.ownerFaction, cs.stationName, sysName)
		elseif crisis then
			cat = crisis.category or "FRONTLINE"
			urgent = crisis.urgent == true
			headline = string.format("LOCAL %s WIRE: %s", string.upper(crisis.type or "ALERT"), string.upper(sysName))
			summary = crisis.summary or summary
			body = crisis.body or body
		end

		local localArticle = {
			id = "art_local_" .. tostring(math.floor(ts)) .. "_" .. tostring(wireSeqCounter),
			category = cat,
			tier = "REGIONAL",
			isAmbient = true,
			factionName = (fac and fac.name ~= "Independent") and fac.name or nil,
			headline = headline,
			system = sysName,
			systemPath = Game.system.path,
			timestamp = ts,
			date = dateStr,
			timeStr = InterCast.FormatTime(ts),
			bureau = string.format("InterCast %s Bureau", sysName),
			summary = summary,
			body = body,
			urgent = urgent,
		}
		InterCast.AddArticle(localArticle)
		InterCast.UpdateWireToTime(ts)
	end
end

Event.Register("onGameStart", function()
	if #articles == 0 then
		generateSeedArticles()
	end
	InterCast.UpdateWireToTime(Game.time or 0)
	if not wireTimerActive then
		wireTimerActive = true
		Timer:CallEvery(300, function()
			if not Game.player then
				wireTimerActive = false
				return true
			end
			if Game.InHyperspace and Game.InHyperspace() then
				return false
			end
			local accel = Game.GetTimeAcceleration and Game.GetTimeAcceleration() or "1x"
			local okProf, lp = pcall(require, 'LoopProfiler')
			local profT = (okProf and lp and lp.Begin) and lp.Begin() or nil
			if accel == "1000x" or accel == "10000x" then
				local wallNow = (Engine and (Engine.nowTime or (Engine.ticks and Engine.ticks * 0.001))) or 0
				if wallNow > 0 and (wallNow - lastWireWallClock) < 1.5 then
					return false
				end
				lastWireWallClock = wallNow
				InterCast.UpdateWireToTime(Game.time or 0, 2)
			else
				InterCast.UpdateWireToTime(Game.time or 0)
			end
			if profT and lp and lp.End then
				lp.End("InterCast.Wire", profT, accel)
			end
			return false
		end)
	end
end)

Event.Register("onGameEnd", function()
	wireTimerActive = false
	lastWireWallClock = 0
	lastWireGenTime = 0
	nextWireAt = 0
	articles = {}
	readArticles = {}
	flaggedArticles = {}
	currentHeadlineIndex = 1
	local fna = getFastNewsArcs()
	if fna and fna.Reset then fna.Reset() end
	spawningPerspectives = false
	lastPerspectiveAtByFac = {}
end)

Event.Register("onEnterSystem", onEnterSystem)

local function serialize()
	local fna = getFastNewsArcs()
	return {
		articles = articles,
		currentIndex = currentHeadlineIndex,
		readArticles = readArticles,
		flaggedArticles = flaggedArticles,
		lastWireGenTime = lastWireGenTime,
		nextWireAt = nextWireAt,
		wireSeqCounter = wireSeqCounter,
		fastArcsState = fna and fna.Serialize and fna.Serialize() or nil,
	}
end

local function unserialize(data)
	local fna = getFastNewsArcs()
	if fna and fna.Unserialize and data and data.fastArcsState then
		fna.Unserialize(data.fastArcsState)
	end
	if data and data.articles and #data.articles > 0 then
		articles = data.articles
		for idx, art in ipairs(articles) do
			art.timestamp = art.timestamp or (Game.time or 0)
			if not art.id or art.id == "" then
				art.id = string.format("ic_mig_%d_%d", math.floor(art.timestamp), idx)
			end
			art.stanceLabel = nil
			art.date = InterCast.NormalizeDate(art.date, art.timestamp)
			art.timeStr = art.timeStr or InterCast.FormatTime(art.timestamp)
			art.tier = (art.tier == "REGIONAL") and "REGIONAL" or "MAJOR"
			art.isAmbient = (art.isAmbient == true)
		end
		currentHeadlineIndex = data.currentIndex or 1
		readArticles = data.readArticles or {}
		flaggedArticles = data.flaggedArticles or {}
		lastWireGenTime = data.lastWireGenTime or 0
		nextWireAt = data.nextWireAt or 0
		wireSeqCounter = data.wireSeqCounter or 1
	else
		generateSeedArticles()
	end
end

Serializer:Register("InterCastDB", serialize, unserialize)

return InterCast
