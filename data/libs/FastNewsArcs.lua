-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt
--
-- Plan N Milestone 5 (Expanded): Fast-Turnover News Cycles (2-14 days),
-- 24 Multi-Month Thematic Mega-Trends, 24 Fast Micro-Arc Archetypes (72 catalysts),
-- 12 Orthogonal Twists, 8 Resolutions, Independent Journalist Scoops & Opposing Coverage.

local Rand            = require 'Rand'
local PoliticalNames  = require 'PoliticalNames'
local InterCastVoices = require 'InterCastVoices'
local InterCastWriter = require 'InterCastWriter'

local FastNewsArcs = {}

local SECONDS_PER_DAY = 86400

-- 24 Multi-Month Thematic Mega-Trends (3 active simultaneously, 90-150d each)
FastNewsArcs.MEGA_TRENDS = {
	{ id = "AI_CONTROL_RACE",         name = "Autonomous Ship-Core AI Race",              summary = "Rival powers and megacorps clash over autonomous ship-core AI, compute stockpiles, and military oversight.", corps = { "ACHILLES", "GUTAMAYA", "COREDYN" }, commodities = { computers = 1.14, robots = 1.16 }, preferredArchetypes = { "EXEC_SCANDAL", "MILITARY_LEAK", "COURT_REGULATORY_RULING", "DRONE_SWARM_MALFUNCTION" } },
	{ id = "COMPUTE_CRUNCH",          name = "Silica & Compute Hardware Crunch",          summary = "Wafer fab bottlenecks and memory hoarding drive steep markups on avionics, storage cores, and robotics.", corps = { "ACHILLES", "GUTAMAYA", "SIRIUS" }, commodities = { computers = 1.18, robots = 1.15, precious_metals = 1.12 }, preferredArchetypes = { "SUPPLY_SHOCK", "EXEC_SCANDAL", "FIRMWARE_LOCKOUT_REVOLT" } },
	{ id = "PROPELLANT_SQUEEZE",      name = "Helium & Propellant Refining Squeeze",      summary = "Skimmer cartel pricing disputes and refinery bottlenecks tighten regional deuterium and fuel reserves.", corps = { "HELIOS", "UNITRANS" }, commodities = { hydrogen = 1.15, military_fuel = 1.14 }, preferredArchetypes = { "SUPPLY_SHOCK", "SYNDICATE_PRICE_FIXING", "FRONTIER_DISCOVERY_DISPUTE" } },
	{ id = "PHARMA_PATENT_WARS",      name = "Orbital Bio-Pharma Patent Wars",           summary = "Habitat health groups and patent tribunals battle over synthetic antiviral pricing and off-world generics.", corps = { "CETIBIO", "AGRICORE" }, commodities = { medicines = 1.16, water = 1.10 }, preferredArchetypes = { "BIO_PATENT_HIJACK", "COURT_REGULATORY_RULING", "INDIE_UNDERGROUND_EXPOSE" } },
	{ id = "AUTOMATION_LABOR_CLASH",  name = "Automated Freight vs. Dockworker Guilds",   summary = "Autonomous gantry rollouts trigger wildcat dockside walkouts and fierce legislative labor hearings.", corps = { "UNITRANS", "ACHILLES", "SIRIUS" }, commodities = { industrial_machinery = 1.12, consumer_goods = 1.10 }, preferredArchetypes = { "PORT_LABOR_FLASHPOINT", "DRONE_SWARM_MALFUNCTION", "COURT_REGULATORY_RULING" } },
	{ id = "SURVEILLANCE_PRIVACY",    name = "Transponder Privacy vs. Naval Surveillance",summary = "Expanded warrant-scanner dragnets ignite constitutional court fights and covert intelligence leaks.", corps = { "COREDYN", "GUTAMAYA", "UNITRANS" }, commodities = { computers = 1.10, hand_weapons = 1.12 }, preferredArchetypes = { "DATA_BROKER_BREACH", "MILITARY_LEAK", "COURT_REGULATORY_RULING" } },
	{ id = "OXYGEN_HABITAT_RENT",     name = "Orbital Air-Scrubber & Habitat Rent Crisis",summary = "Rising atmospheric scrubber tariffs spark tenant unions and safety exposés across crowded orbital rings.", corps = { "HELIOS", "CETIBIO", "SIRIUS" }, commodities = { air_processors = 1.16, water = 1.12 }, preferredArchetypes = { "HABITAT_INFRA_FAILURE", "INDIE_UNDERGROUND_EXPOSE", "PORT_LABOR_FLASHPOINT" } },
	{ id = "ASTEROID_CLAIM_RUSH",     name = "Outer-Belt Mineral Claim Rush",             summary = "Uncharted metallic belt strikes ignite speculative claim wars and mining-rig hijackings.", corps = { "SIRIUS", "ACHILLES", "UNITRANS" }, commodities = { metal_ore = 1.15, precious_metals = 1.14 }, preferredArchetypes = { "FRONTIER_DISCOVERY_DISPUTE", "SYNDICATE_PRICE_FIXING", "MERCENARY_CONTRACT_ROGUE", "FRONTIER_CLAIM_JUMPERS" } },
	{ id = "CRYO_COLONIST_ETHICS",    name = "Deep-Range Cryosleep & Colonist Ethics",    summary = "Long-haul sleeper-liner safety audits and charter disputes fuel outrage across frontier lanes.", corps = { "CETIBIO", "UNITRANS" }, commodities = { medicines = 1.12, consumer_goods = 1.10 }, preferredArchetypes = { "CRYO_CHARTER_SCANDAL", "REFUGEE_BERTH_STANDOFF", "WHISTLEBLOWER_MANHUNT" } },
	{ id = "MERCENARY_DEREG",         name = "Privateer & Security Contractor Deregulation",summary = "Cash-strapped starports lean on privateer wings, sparking turf clashes and accountability probes.", corps = { "COREDYN", "UNITRANS" }, commodities = { hand_weapons = 1.15, battle_weapons = 1.16 }, preferredArchetypes = { "MERCENARY_CONTRACT_ROGUE", "MILITARY_LEAK", "BLACK_SITE_EXPOSURE" } },
	{ id = "ORBITAL_DEBRIS_LEVY",     name = "Kessler Cleanup & Debris Insurance Crunch", summary = "Rising orbital debris collisions force hull underwriters to hike premiums and mandate salvage sweeps.", corps = { "SIRIUS", "GUTAMAYA", "UNITRANS" }, commodities = { metal_alloys = 1.14, industrial_machinery = 1.10 }, preferredArchetypes = { "SHIP_RECALL_DEFECT", "HABITAT_INFRA_FAILURE", "PORT_LABOR_FLASHPOINT" } },
	{ id = "SYNTH_FOOD_CULTURE_WAR",  name = "Vat-Protein vs. Natural Agri-Biome Divide", summary = "Synth-protein subsidies collide with planetary agri-guilds over labeling laws and import tariffs.", corps = { "AGRICORE", "CETIBIO" }, commodities = { grain = 1.14, animal_meat = 1.15, fruit_and_veg = 1.12 }, preferredArchetypes = { "SYNDICATE_PRICE_FIXING", "CUSTOMS_CORRUPTION_RING", "COURT_REGULATORY_RULING" } },
	{ id = "EXOTIC_ISOTOPE_SHORTAGE", name = "Hyperdrive Isotope & Radioactives Crunch",   summary = "Refinery bottlenecks on jump-drive isotopes ripple through long-range courier and naval schedules.", corps = { "HELIOS", "COREDYN", "SIRIUS" }, commodities = { radioactives = 1.18, military_fuel = 1.14 }, preferredArchetypes = { "SUPPLY_SHOCK", "NAVAL_YARD_OVERRUN", "CUSTOMS_CORRUPTION_RING" } },
	{ id = "PENAL_PRIVATIZATION",     name = "Orbital Penal & Detention Privatization",    summary = "Privatized detention contracts trigger whistleblower leaks and legislative ethics hearings.", corps = { "COREDYN", "UNITRANS" }, commodities = { consumer_goods = 1.08, hand_weapons = 1.10 }, preferredArchetypes = { "BLACK_SITE_EXPOSURE", "WHISTLEBLOWER_MANHUNT", "INDIE_UNDERGROUND_EXPOSE" } },
	{ id = "DARKNET_ENCRYPTION",      name = "Sub-Space Contraband Encryption Arms Race", summary = "Next-gen zero-trace courier relays provoke aggressive customs crackdowns and tech raids.", corps = { "GUTAMAYA", "ACHILLES" }, commodities = { computers = 1.12, narcotics = 1.14 }, preferredArchetypes = { "CUSTOMS_CORRUPTION_RING", "DATA_BROKER_BREACH", "COURT_REGULATORY_RULING" } },
	{ id = "LONGEVITY_DIVIDE",        name = "Regenerative Bio-Longevity Class Divide",   summary = "Elite cell-renewal treatments fuel dockside resentment and black-market clinic raids.", corps = { "CETIBIO", "GUTAMAYA" }, commodities = { medicines = 1.15, luxury_goods = 1.14 }, preferredArchetypes = { "BIO_PATENT_HIJACK", "TAX_HAVEN_LEAK", "INDIE_UNDERGROUND_EXPOSE" } },
	{ id = "SOLAR_SHIELD_MEGAPROJECT",name = "Planetary Radiation-Shield Megaprojects",   summary = "Massive orbital sun-shade contracts draw graft allegations and alloy supply bottlenecks.", corps = { "SIRIUS", "HELIOS", "COREDYN" }, commodities = { metal_alloys = 1.16, plastics = 1.12 }, preferredArchetypes = { "NAVAL_YARD_OVERRUN", "SUPPLY_SHOCK", "EXEC_SCANDAL" } },
	{ id = "OUTER_RIM_TAX_HAVENS",    name = "Outer-Rim Free-Port Tax Haven Crackdown",   summary = "Core treasuries target off-ledger outer-rim clearinghouses, triggering capital flight.", corps = { "UNITRANS", "GUTAMAYA", "AGRICORE" }, commodities = { luxury_goods = 1.14, precious_metals = 1.15 }, preferredArchetypes = { "TAX_HAVEN_LEAK", "CLEARINGHOUSE_BANK_RUN", "CUSTOMS_CORRUPTION_RING" } },
	{ id = "AUTONOMOUS_MINING_PIRACY",name = "Drone-Miner Hijacking & Swarm Piracy",      summary = "Hijacked automated ore-dredgers menace outer belts while mining guilds demand naval escorts.", corps = { "ACHILLES", "SIRIUS", "COREDYN" }, commodities = { robots = 1.14, metal_ore = 1.15 }, preferredArchetypes = { "DRONE_SWARM_MALFUNCTION", "MERCENARY_CONTRACT_ROGUE", "FRONTIER_DISCOVERY_DISPUTE" } },
	{ id = "TERRAFORM_WATER_RIGHTS",  name = "Planetary Terraforming & Ice-Hauler Rights",summary = "Cometary ice-harvesting quotas spark clashes between terraforming boards and frontier colonists.", corps = { "HELIOS", "AGRICORE", "UNITRANS" }, commodities = { water = 1.18, fertilizer = 1.14 }, preferredArchetypes = { "TERRAFORM_WATER_SABOTAGE", "REFUGEE_BERTH_STANDOFF", "COURT_REGULATORY_RULING" } },
	{ id = "CARRIER_COST_OVERRUNS",   name = "Naval Battlecruiser Cost Overruns & Audits",summary = "Bloated fleet drydock budgets spark explosive legislative audits and contractor blame games.", corps = { "COREDYN", "SIRIUS", "GUTAMAYA" }, commodities = { battle_weapons = 1.15, metal_alloys = 1.14 }, preferredArchetypes = { "NAVAL_YARD_OVERRUN", "EXEC_SCANDAL", "MILITARY_LEAK" } },
	{ id = "FIRMWARE_JAILBREAK_WAR",  name = "Right-to-Repair Starship Firmware War",     summary = "Independent pilots jailbreak locked avionics suites, prompting megacorp warranty lockouts.", corps = { "GUTAMAYA", "ACHILLES", "UNITRANS" }, commodities = { computers = 1.14, industrial_machinery = 1.12 }, preferredArchetypes = { "FIRMWARE_LOCKOUT_REVOLT", "SHIP_RECALL_DEFECT", "COURT_REGULATORY_RULING" } },
	{ id = "CARTOGRAPHY_MONOPOLY",    name = "Stellar Charting & Jump-Beacon Monopoly",   summary = "Private survey cartels battle independent pathfinders over beacon-toll licensing.", corps = { "UNITRANS", "GUTAMAYA", "HELIOS" }, commodities = { computers = 1.10, hydrogen = 1.10 }, preferredArchetypes = { "FRONTIER_DISCOVERY_DISPUTE", "SYNDICATE_PRICE_FIXING", "INDIE_UNDERGROUND_EXPOSE", "FRONTIER_CLAIM_JUMPERS" } },
	{ id = "CLEARINGHOUSE_LIQUIDITY", name = "Interstellar Clearinghouse Credit Squeeze", summary = "Tightening inter-system credit lines rattle regional banks and freight insurers.", corps = { "AGRICORE", "SIRIUS", "UNITRANS" }, commodities = { precious_metals = 1.16, luxury_goods = 0.90 }, preferredArchetypes = { "CLEARINGHOUSE_BANK_RUN", "TAX_HAVEN_LEAK", "EXEC_SCANDAL" } },
	{ id = "ORBITAL_STATION_BOOM",    name = "Orbital Drydock & Station Prefab Boom",     summary = "Competing colonial charters strain orbital truss foundries, tug fleets, and life-support contractors.", corps = { "SIRIUS", "UNITRANS", "HELIOS" }, commodities = { metal_alloys = 1.16, industrial_machinery = 1.15, air_processors = 1.12 }, preferredArchetypes = { "STATION_CHARTER_BIDDING_WAR", "COLONY_PREFAB_STRIKE", "SUPPLY_SHOCK" } },
	{ id = "FRONTIER_COLONIZATION_RACE", name = "Frontier Settlement & Charter Race",     summary = "Major blocs and regional authorities race to stake uninhabited star systems with new orbital hubs.", corps = { "UNITRANS", "CETIBIO", "SIRIUS" }, commodities = { metal_alloys = 1.14, water = 1.12, grain = 1.10 }, preferredArchetypes = { "FRONTIER_CLAIM_JUMPERS", "STATION_CHARTER_BIDDING_WAR", "COLONY_PREFAB_STRIKE" } },
}

local MEGA_TREND_BY_ID = {}
for _, mt in ipairs(FastNewsArcs.MEGA_TRENDS) do
	MEGA_TREND_BY_ID[mt.id] = mt
end

local DEFAULT_CORPS = {
	{ ticker = "ACHILLES", name = "Achilles Orbital Robotics",      system = "Tau Ceti",        comm = "robots" },
	{ ticker = "COREDYN",  name = "Core Dynamics Aerospace",        system = "Sol",             comm = "hand_weapons" },
	{ ticker = "GUTAMAYA", name = "Gutamaya Advanced Technologies", system = "Beta Hydri",      comm = "computers" },
	{ ticker = "CETIBIO",  name = "Ceti BioPharm & GeneTech",       system = "Tau Ceti",        comm = "medicines" },
	{ ticker = "UNITRANS", name = "Universal Transit & Freight",    system = "Barnard's Star",  comm = "industrial_machinery" },
	{ ticker = "SIRIUS",   name = "Sirius Heavy Industrial",        system = "Sirius",          comm = "metal_alloys" },
	{ ticker = "HELIOS",   name = "Helios Fusion & Energy Cartel",  system = "Barnard's Star",  comm = "hydrogen" },
	{ ticker = "AGRICORE", name = "AgriCore Pan-Galactic",          system = "Epsilon Eridani", comm = "grain" },
}

local CORP_BY_TICKER = {}
for _, c in ipairs(DEFAULT_CORPS) do
	CORP_BY_TICKER[c.ticker] = c
end

-- 24 Fast-Turnover Micro-Arc Archetypes (3 catalysts each = 72 catalysts)
FastNewsArcs.ARCHETYPES = {
	EXEC_SCANDAL = {
		id = "EXEC_SCANDAL", category = "POLITICS", label = "Executive Upheaval", indieChance = 0.30,
		catalysts = {
			{ id = "HONEYPOT_LEAK",    desc = "a foreign intelligence honeypot compromise involving a senior liaison" },
			{ id = "KICKBACK_LEDGER",  desc = "an off-ledger procurement kickback scheme routed through shell freighters" },
			{ id = "INSIDER_SHORT",    desc = "an insider short-selling ring tipped off before a defense contract loss" },
		},
		voices = { "INVESTIGATIVE", "CORPORATE_HAWK", "SATIRE", "FRINGE" },
	},
	SUPPLY_SHOCK = {
		id = "SUPPLY_SHOCK", category = "MARKET", label = "Supply-Chain Shock", indieChance = 0.15,
		catalysts = {
			{ id = "WAFER_FAB_FIRE",   desc = "a clean-room coolant fire across primary memory and compute fabs" },
			{ id = "EXPORT_FREEZE",    desc = "an abrupt export-licensing freeze on high-grade rare-earth wafers" },
			{ id = "TANKER_SABOTAGE",  desc = "suspected valve tampering aboard automated cryogenic cargo haulers" },
		},
		voices = { "FACTUAL", "CORPORATE_HAWK", "FRINGE", "INVESTIGATIVE" },
	},
	MILITARY_LEAK = {
		id = "MILITARY_LEAK", category = "FRONTLINE", label = "Defense & Intel Leak", indieChance = 0.20,
		catalysts = {
			{ id = "AUTO_WEAPONS_TEST", desc = "classified footage of uncrewed strike-drone targeting trials" },
			{ id = "BORDER_PROBE",      desc = "leaked telemetry from an unauthorized stealth reconnaissance probe" },
			{ id = "BLACK_BUDGET_AI",   desc = "unredacted black-budget AI command-override appropriations" },
		},
		voices = { "INVESTIGATIVE", "ESTABLISHMENT", "FRINGE", "FACTUAL" },
	},
	PORT_LABOR_FLASHPOINT = {
		id = "PORT_LABOR_FLASHPOINT", category = "MARKET", label = "Port & Guild Flashpoint", indieChance = 0.25,
		catalysts = {
			{ id = "WILDCAT_WALKOUT",   desc = "a wildcat cargo-loader walkout over autonomous crane replacements" },
			{ id = "DRONE_SCAB_LOCK",   desc = "management deploying uncrewed tugs behind a sudden berth lockout" },
			{ id = "WAGE_CLAWBACK",     desc = "an unannounced overtime clawback across high-traffic orbital docks" },
		},
		voices = { "FACTUAL", "INVESTIGATIVE", "SATIRE", "CORPORATE_HAWK" },
	},
	COURT_REGULATORY_RULING = {
		id = "COURT_REGULATORY_RULING", category = "POLITICS", label = "Tribunal Flashpoint", indieChance = 0.15,
		catalysts = {
			{ id = "AI_LIABILITY",      desc = "a landmark tribunal ruling holding board directors liable for autopilot faults" },
			{ id = "ANTITRUST_STAY",    desc = "an emergency antitrust injunction freezing a megacorp hardware merger" },
			{ id = "SCAN_CHALLENGE",    desc = "a high-court strike-down of warrantless transponder cargo sweeps" },
		},
		voices = { "FACTUAL", "ESTABLISHMENT", "CORPORATE_HAWK", "SATIRE" },
	},
	FRONTIER_DISCOVERY_DISPUTE = {
		id = "FRONTIER_DISCOVERY_DISPUTE", category = "FRONTIER", label = "Frontier Claim Clash", indieChance = 0.25,
		catalysts = {
			{ id = "RARE_VEIN",         desc = "an unverified deep-belt rare-metal assay triggering speculative claims" },
			{ id = "DERELICT_SALVAGE",  desc = "a contested pre-diaspora data-core salvage claim in outer space" },
			{ id = "ICE_BIOSIG",        desc = "competing research beacons over an anomalous sub-glacial biosignature" },
		},
		voices = { "FACTUAL", "FRINGE", "INVESTIGATIVE", "CORPORATE_HAWK" },
	},
	HABITAT_INFRA_FAILURE = {
		id = "HABITAT_INFRA_FAILURE", category = "HUMANITARIAN", label = "Habitat Life-Support Crisis", indieChance = 0.40,
		catalysts = {
			{ id = "SCRUBBER_BYPASS",   desc = "falsified orbital air-scrubber maintenance logs on lower ring decks" },
			{ id = "COOLANT_LEAK",      desc = "an unpublicized thermal radiator failure forcing brownouts in civilian modules" },
			{ id = "RAD_SHIELD_GAP",    desc = "substandard hull plating repairs left uninspected after storm damage" },
		},
		voices = { "INVESTIGATIVE", "FACTUAL", "ESTABLISHMENT" },
	},
	SHIP_RECALL_DEFECT = {
		id = "SHIP_RECALL_DEFECT", category = "MARKET", label = "Shipframe Safety Cover-Up", indieChance = 0.30,
		catalysts = {
			{ id = "THRUSTER_CRACK",    desc = "suppressed metallurgy reports on hairline thruster-bell fractures" },
			{ id = "AUTOPILOT_DRIFT",   desc = "an undisclosed docking-computer guidance fault during high-G approaches" },
			{ id = "CANOPY_SEAL",       desc = "faulty bulk-sourced cockpit pressure seals installed across commercial hulls" },
		},
		voices = { "INVESTIGATIVE", "CORPORATE_HAWK", "FACTUAL", "SATIRE" },
	},
	CUSTOMS_CORRUPTION_RING = {
		id = "CUSTOMS_CORRUPTION_RING", category = "POLITICS", label = "Customs Kickback Ring", indieChance = 0.45,
		catalysts = {
			{ id = "GHOST_MANIFEST",    desc = "altered port customs manifests waving through uninspected luxury freight" },
			{ id = "SEIZURE_AUCTION",   desc = "rigged customs-bay seizure auctions funneling hulls to syndicate buyers" },
			{ id = "BRIBE_TRANSPONDER", desc = "bought-off patrol clearance codes sold to dark-running smugglers" },
		},
		voices = { "INVESTIGATIVE", "FRINGE", "SATIRE" },
	},
	SYNDICATE_PRICE_FIXING = {
		id = "SYNDICATE_PRICE_FIXING", category = "MARKET", label = "Cartel Price-Fixing Sting", indieChance = 0.25,
		catalysts = {
			{ id = "SECRET_QUOTA_CHAT", desc = "leaked encrypted cartel memos fixing regional fuel and ore floor prices" },
			{ id = "HOARDED_SILOS",     desc = "hidden orbital warehouses artificially starving local exchanges" },
			{ id = "BID_COLLUSION",     desc = "coordinated phantom bids inflating public starport supply contracts" },
		},
		voices = { "FACTUAL", "INVESTIGATIVE", "CORPORATE_HAWK" },
	},
	BLACK_SITE_EXPOSURE = {
		id = "BLACK_SITE_EXPOSURE", category = "FRONTLINE", label = "Covert Black-Site Leak", indieChance = 0.40,
		catalysts = {
			{ id = "UNMARKED_TUG",      desc = "unregistered prisoner-transport flight plans linked to an unlisted asteroid rock" },
			{ id = "DARK_LAB_EXHAUST",  desc = "anomalous thermal plumes tracked to an off-charter orbital test platform" },
			{ id = "DETAINEE_SMUGGLE",  desc = "a smuggled micro-drive detailing unrecorded interrogations in outer space" },
		},
		voices = { "INVESTIGATIVE", "FRINGE", "ESTABLISHMENT" },
	},
	WHISTLEBLOWER_MANHUNT = {
		id = "WHISTLEBLOWER_MANHUNT", category = "POLITICS", label = "Whistleblower Manhunt", indieChance = 0.35,
		catalysts = {
			{ id = "ENGINEER_VANISH",   desc = "the sudden disappearance of a senior safety auditor hours before testimony" },
			{ id = "BOUNTY_ABUSE",      desc = "corporate security misusing public warrant networks to hunt an ex-analyst" },
			{ id = "DATA_VAULT_DUMP",   desc = "a dead-man's-switch encryption dump hitting public starport boards" },
		},
		voices = { "INVESTIGATIVE", "FRINGE", "SATIRE" },
	},
	BIO_PATENT_HIJACK = {
		id = "BIO_PATENT_HIJACK", category = "HUMANITARIAN", label = "Bio-Patent & Generics Clash", indieChance = 0.30,
		catalysts = {
			{ id = "EVERGREEN_TRICK",   desc = "a minor molecular tweak used to extend monopoly antiviral pricing" },
			{ id = "CLINIC_RAID",       desc = "armed patent-enforcement marshals seizing generic meds at an outer clinic" },
			{ id = "TRIAL_OMISSION",    desc = "buried clinical side-effect logs from a fast-tracked orbital vaccine" },
		},
		voices = { "INVESTIGATIVE", "CORPORATE_HAWK", "FACTUAL" },
	},
	DRONE_SWARM_MALFUNCTION = {
		id = "DRONE_SWARM_MALFUNCTION", category = "MARKET", label = "Autonomous Drone Incident", indieChance = 0.25,
		catalysts = {
			{ id = "GANTRY_LOCK",       desc = "an autonomous cargo-drone swarm freezing an entire orbital berth ring" },
			{ id = "MINER_SWARM_ROGUE", desc = "hijacked or glitched ore-drones carving into a licensed civilian claim" },
			{ id = "TUG_COLLISION",     desc = "an uncrewed AI tug colliding with a docked bulk freighter" },
		},
		voices = { "FACTUAL", "SATIRE", "CORPORATE_HAWK" },
	},
	TAX_HAVEN_LEAK = {
		id = "TAX_HAVEN_LEAK", category = "POLITICS", label = "Offshore Ledger Leak", indieChance = 0.45,
		catalysts = {
			{ id = "SHELL_TRUSTS",      desc = "leaked clearinghouse registries naming prominent politicians in zero-tax trusts" },
			{ id = "FREEPORT_VAULT",    desc = "secret bullion vaults tied to officials pushing domestic austerity" },
			{ id = "CONSULTING_FEES",   desc = "phantom outer-rim consulting retainers paid to regulatory committee chairs" },
		},
		voices = { "INVESTIGATIVE", "SATIRE", "FRINGE" },
	},
	REFUGEE_BERTH_STANDOFF = {
		id = "REFUGEE_BERTH_STANDOFF", category = "HUMANITARIAN", label = "Convoy Berth Standoff", indieChance = 0.30,
		catalysts = {
			{ id = "BERTH_DENIAL",      desc = "port authorities refusing docking clearance to an overloaded sleeper convoy" },
			{ id = "TRANSIT_TOLL",      desc = "sudden humanitarian escort surcharges stranding displaced families in orbit" },
			{ id = "WATER_RATION",      desc = "emergency ice-cargo diversions leaving transit shelters critically dry" },
		},
		voices = { "FACTUAL", "INVESTIGATIVE", "ESTABLISHMENT" },
	},
	MERCENARY_CONTRACT_ROGUE = {
		id = "MERCENARY_CONTRACT_ROGUE", category = "FRONTLINE", label = "Privateer Wing Rogue", indieChance = 0.25,
		catalysts = {
			{ id = "UNAUTHORIZED_TOLL", desc = "a hired escort squadron extorting protection tolls from neutral traders" },
			{ id = "FRIENDLY_FIRE",     desc = "contract gunships firing on a flagged courier during a disputed sweep" },
			{ id = "PAY_MUTINY",        desc = "unpaid mercenary patrols seizing a frontier fuel depot as collateral" },
		},
		voices = { "FACTUAL", "INVESTIGATIVE", "FRINGE" },
	},
	DATA_BROKER_BREACH = {
		id = "DATA_BROKER_BREACH", category = "POLITICS", label = "Citizen Telemetry Breach", indieChance = 0.30,
		catalysts = {
			{ id = "TRANSPONDER_DUMP",  desc = "millions of private pilot jump logs exposed on an unsecured relay" },
			{ id = "BIO_RECORD_SALE",   desc = "medical and genetic screening records surfaced in a syndicate data auction" },
			{ id = "POLICE_BACKDOOR",   desc = "an undisclosed warrant-scanner backdoor exploited by unknown intruders" },
		},
		voices = { "INVESTIGATIVE", "FRINGE", "FACTUAL" },
	},
	TERRAFORM_WATER_SABOTAGE = {
		id = "TERRAFORM_WATER_SABOTAGE", category = "HUMANITARIAN", label = "Water-Rights Sabotage", indieChance = 0.30,
		catalysts = {
			{ id = "ICE_CONDUIT_BLAST", desc = "saboteurs rupturing a planetary ice-drop receiving conduit" },
			{ id = "AQUIFER_CLAIM",     desc = "corporate hydro-extractors draining a colony's reserve basin overnight" },
			{ id = "CONTAMINATED_TANK", desc = "industrial solvent traces discovered in bulk orbital water deliveries" },
		},
		voices = { "FACTUAL", "INVESTIGATIVE", "FRINGE" },
	},
	NAVAL_YARD_OVERRUN = {
		id = "NAVAL_YARD_OVERRUN", category = "FRONTLINE", label = "Drydock Audit Scandal", indieChance = 0.30,
		catalysts = {
			{ id = "PHANTOM_HULLS",     desc = "naval auditors finding billed battlecruiser hulls nowhere near completion" },
			{ id = "ALLOY_SWAP",        desc = "substandard recycled alloys billed at military-grade titanium rates" },
			{ id = "OVERTIME_PADDING",  desc = "billions in ghost drydock shift invoices flagged by yard clerks" },
		},
		voices = { "INVESTIGATIVE", "SATIRE", "ESTABLISHMENT" },
	},
	FIRMWARE_LOCKOUT_REVOLT = {
		id = "FIRMWARE_LOCKOUT_REVOLT", category = "MARKET", label = "Avionics Lockout Revolt", indieChance = 0.35,
		catalysts = {
			{ id = "REMOTE_BRICK",      desc = "an overnight firmware update disabling third-party ship repair parts" },
			{ id = "JAILBREAK_CRACK",   desc = "megacorp legal teams raiding independent starport avionics shops" },
			{ id = "TELEMETRY_SUB",     desc = "a surprise subscription paywall locked behind basic fuel-scoop diagnostics" },
		},
		voices = { "SATIRE", "CORPORATE_HAWK", "INVESTIGATIVE" },
	},
	CLEARINGHOUSE_BANK_RUN = {
		id = "CLEARINGHOUSE_BANK_RUN", category = "MARKET", label = "Clearinghouse Panic", indieChance = 0.20,
		catalysts = {
			{ id = "WITHDRAWAL_FREEZE", desc = "a regional clearinghouse halting instant credit transfers for 48 hours" },
			{ id = "BOND_DEFAULT",      desc = "a surprise freight-bond default rattling small-hull insurers" },
			{ id = "AUDIT_DELAY",       desc = "abruptly postponed quarterly solvency filings sparking withdrawal queues" },
		},
		voices = { "FACTUAL", "CORPORATE_HAWK", "FRINGE" },
	},
	CRYO_CHARTER_SCANDAL = {
		id = "CRYO_CHARTER_SCANDAL", category = "HUMANITARIAN", label = "Cryo-Charter Misconduct", indieChance = 0.45,
		catalysts = {
			{ id = "BERTH_OVERBOOK",    desc = "sleeper-liner manifests showing twice as many colonists as lifeboats" },
			{ id = "THAW_NEGLIGENCE",   desc = "corrupted cryo-pod monitoring logs uncovered on an inbound colony ship" },
			{ id = "INDENTURE_CLAUSE",  desc = "hidden fine-print binding subsidized colonists to decade-long ore quotas" },
		},
		voices = { "INVESTIGATIVE", "FACTUAL", "SATIRE" },
	},
	INDIE_UNDERGROUND_EXPOSE = {
		id = "INDIE_UNDERGROUND_EXPOSE", category = "POLITICS", label = "Underground Scoop", indieChance = 1.0,
		catalysts = {
			{ id = "UNREDACTED_LOG",    desc = "an unredacted orbital port ledger linking officials to black-market bribes" },
			{ id = "CANTINA_TIPOFF",    desc = "a dockworker's encrypted voice recording exposing a secret cartel merger" },
			{ id = "SCRAP_DRIVE_FIND",  desc = "recovered flight-recorder chips from a supposedly 'lost' freighter" },
		},
		voices = { "INDEPENDENT" },
	},
	STATION_CHARTER_BIDDING_WAR = {
		id = "STATION_CHARTER_BIDDING_WAR", category = "FRONTIER", label = "Station Charter Bidding War", indieChance = 0.35,
		catalysts = {
			{ id = "RIGGED_PREFAB_BID", desc = "leaked tender specs suggesting a rigged orbital prefab contract" },
			{ id = "COST_OVERRUN_AUDIT",desc = "an emergency audit uncovering steep alloy overruns on a frontier outpost hull" },
			{ id = "SHELL_SUBCONTRACT", desc = "a phantom subcontractor drawing staging stipends without docking a single tug" },
		},
		voices = { "INVESTIGATIVE", "CORPORATE_HAWK", "SATIRE" },
	},
	COLONY_PREFAB_STRIKE = {
		id = "COLONY_PREFAB_STRIKE", category = "FRONTIER", label = "Orbital Prefab Yard Dispute", indieChance = 0.25,
		catalysts = {
			{ id = "TRUSS_WELDER_WALK", desc = "a zero-G truss welder walkout halting assembly of outbound habitat rings" },
			{ id = "SEAL_CERT_DISPUTE", desc = "engineers refusing to sign off on uncertified life-support pressure bulkheads" },
			{ id = "DOCK_QUOTA_CLASH",  desc = "rushed docking-ring assembly quotas sparking a staging yard work-to-rule" },
		},
		voices = { "FACTUAL", "INVESTIGATIVE", "CORPORATE_HAWK" },
	},
	FRONTIER_CLAIM_JUMPERS = {
		id = "FRONTIER_CLAIM_JUMPERS", category = "FRONTIER", label = "Frontier Claim Standoff", indieChance = 0.30,
		catalysts = {
			{ id = "COMPETING_BEACONS", desc = "rival prospectors planting overlapping claim beacons in an unsettled system" },
			{ id = "CUTTER_CLAIM_GRAB", desc = "an unmarked survey cutter attempting to lock down an orbital construction site" },
			{ id = "BORDER_ENVOY_WRIT", desc = "a neighboring bloc envoy challenging frontier charter jurisdiction before launch" },
		},
		voices = { "FACTUAL", "FRINGE", "ESTABLISHMENT" },
	},
}

local ARCHETYPE_ORDER = {}
for _, k in ipairs({
	"EXEC_SCANDAL", "SUPPLY_SHOCK", "MILITARY_LEAK", "PORT_LABOR_FLASHPOINT",
	"COURT_REGULATORY_RULING", "FRONTIER_DISCOVERY_DISPUTE", "HABITAT_INFRA_FAILURE",
	"SHIP_RECALL_DEFECT", "CUSTOMS_CORRUPTION_RING", "SYNDICATE_PRICE_FIXING",
	"BLACK_SITE_EXPOSURE", "WHISTLEBLOWER_MANHUNT", "BIO_PATENT_HIJACK",
	"DRONE_SWARM_MALFUNCTION", "TAX_HAVEN_LEAK", "REFUGEE_BERTH_STANDOFF",
	"MERCENARY_CONTRACT_ROGUE", "DATA_BROKER_BREACH", "TERRAFORM_WATER_SABOTAGE",
	"NAVAL_YARD_OVERRUN", "FIRMWARE_LOCKOUT_REVOLT", "CLEARINGHOUSE_BANK_RUN",
	"CRYO_CHARTER_SCANDAL", "INDIE_UNDERGROUND_EXPOSE",
	"STATION_CHARTER_BIDDING_WAR", "COLONY_PREFAB_STRIKE", "FRONTIER_CLAIM_JUMPERS",
}) do
	table.insert(ARCHETYPE_ORDER, k)
end

-- 12 Orthogonal Mid-Arc Twists
FastNewsArcs.TWISTS = {
	{ id = "ATYPICAL_REHIRE",        label = "Shock Rehiring",       summary = "days after being ousted, the embattled executive was unexpectedly reinstated following an engineer and shareholder revolt" },
	{ id = "COUNTER_MEMO",           label = "Counter-Memo Leak",    summary = "a leaked counter-dossier implicated a vocal oversight politician in the very same backchannel deal" },
	{ id = "EMERGENCY_GAG_ORDER",    label = "Gag Order Backfire",   summary = "an emergency judicial gag order leaked within hours, amplifying dockside protests across the sector" },
	{ id = "ASYLUM_FLIGHT",          label = "Whistleblower Flight", summary = "the chief whistleblower slipped past port security and requested protective asylum in a rival jurisdiction" },
	{ id = "SYMPATHY_WALKOUT",       label = "Sympathy Slowdown",    summary = "allied freight crews at neighboring starports launched coordinated slowdowns in solidarity" },
	{ id = "CONGRESSIONAL_SUBPOENA", label = "Emergency Hearing",    summary = "lawmakers convened a televised emergency oversight hearing and issued live subpoenas to top executives" },
	{ id = "HOSTILE_TAKEOVER_BID",   label = "Hostile Buyout Bid",   summary = "a rival megacorp launched an opportunistic hostile takeover bid while shares were reeling" },
	{ id = "INDIE_FOLLOWUP_BOMB",    label = "Independent Dump",     summary = "an unaffiliated dockside journalist published corroborating raw manifest logs that shattered official denials" },
	{ id = "SCAPEGOAT_REBELLION",    label = "Scapegoat Revolt",     summary = "a mid-level director tapped to take the fall refused to resign and testified publicly with receipts" },
	{ id = "INSURANCE_FREEZE",       label = "Underwriter Freeze",   summary = "orbital hull underwriters froze transit bonds overnight, stranding unrelated commercial convoys" },
	{ id = "MISINFORMATION_PANIC",   label = "Viral Misread Panic",  summary = "a sensationalized misreading of a technical filing sparked panic buying across neighboring stations" },
	{ id = "BACKROOM_AMNESTY",       label = "Quiet Amnesty Leak",   summary = "a late-night regulatory waiver granting quiet immunity leaked before dawn, reigniting public fury" },
}

-- 8 Resolutions
FastNewsArcs.RESOLUTIONS = {
	{ id = "REINSTATED_UNDER_OVERSIGHT",    desc = "returned to partial authority under a strict external compliance monitor" },
	{ id = "INDICTED_AND_FINED",            desc = "stepped down permanently as regulators levied steep civil penalties" },
	{ id = "OVERSIGHT_REFORM_PASSED",       desc = "prompted lawmakers to pass sweeping emergency transparency rules" },
	{ id = "EMERGENCY_SETTLEMENT",          desc = "closed out with a mediated settlement restoring normal orbital schedules" },
	{ id = "MARKET_REBALANCED",             desc = "stabilized after reserve releases and emergency third-party contracts" },
	{ id = "MERGER_BLOCKED_BY_COURT",       desc = "ended with an appellate tribunal blocking disputed consolidation moves" },
	{ id = "INDEPENDENT_COMMISSION_FORMED", desc = "triggered a permanent independent port-oversight commission" },
	{ id = "CHARTER_REVOKED_AND_REASSIGNED",desc = "resulted in contested port charters being revoked and re-tendered" },
}

local state = {
	initialized = false,
	lastTickTime = 0,
	nextSeq = 1,
	lastSpawnedArchId = nil,
	activeTrends = {},
	activeArcs = {},
	completedArcs = {},
	cooldowns = {
		archetype = {},
		catalyst = {},
		twist = {},
		actor = {},
	},
	recentAgencyIds = {},
}

local function safeRequire(name)
	local ok, mod = pcall(require, name)
	if ok then return mod end
	return nil
end

local function formatDate(ts)
	local ic = safeRequire('modules.InterCast.InterCast')
	if ic and ic.FormatDate then return ic.FormatDate(ts) end
	local days = math.floor((ts or 0) / SECONDS_PER_DAY)
	return string.format("3228-%02d-%02d", 1 + (math.floor(days / 30) % 12), 1 + (days % 28))
end

local function formatTime(ts)
	local ic = safeRequire('modules.InterCast.InterCast')
	if ic and ic.FormatTime then return ic.FormatTime(ts) end
	local rem = math.floor((ts or 0) % SECONDS_PER_DAY)
	return string.format("%02d:%02d", math.floor(rem / 3600), math.floor((rem % 3600) / 60))
end

local function pushRecentAgency(agencyId)
	if not agencyId then return end
	for i = #state.recentAgencyIds, 1, -1 do
		if state.recentAgencyIds[i] == agencyId then
			table.remove(state.recentAgencyIds, i)
		end
	end
	table.insert(state.recentAgencyIds, 1, agencyId)
	while #state.recentAgencyIds > 10 do
		table.remove(state.recentAgencyIds)
	end
end

local function pickExecName(corpTicker)
	local ok, rec = pcall(PoliticalNames.ResolveOfficial, {
		seedKey = "CORP_CEO:" .. tostring(corpTicker),
		bodyIndex = 0,
		officeSlot = "MAJOR_EXEC",
		successionGen = 0,
		termStartYear = 3228,
		govModel = "CORPORATE",
		maxPartyId = 3,
	})
	if ok and rec then return PoliticalNames.FormatName(rec) end
	return "Director Vance"
end

local function pickFactionContext(rand)
	local pe = safeRequire('modules.MacroGalaxy.PoliticsEngine')
	if pe and pe.GetAllFactionSummaries then
		local sums = pe.GetAllFactionSummaries() or {}
		local majors = {}
		for _, f in ipairs(sums) do
			if f and f.isMajor then table.insert(majors, f) end
		end
		local pool = (#majors > 0) and majors or sums
		if #pool > 0 then
			local picked = pool[rand:Integer(1, #pool)]
			return {
				factionName = picked.name,
				leaderName = picked.leaderFullName or "Regional Leadership",
				govModel = picked.govModel or "PARLIAMENTARY",
			}
		end
	end
	return { factionName = "Solar Federation", leaderName = "Federal Leadership", govModel = "FEDERAL_REPUBLIC" }
end

local function pickLeastRecent(items, idKey, cooldownMap, curDay, minGapDays, rand, excludeSet, strictExclude)
	local fresh, stale, fallback = {}, {}, {}
	for _, it in ipairs(items) do
		local id = idKey and it[idKey] or it
		local isExcl = excludeSet and excludeSet[id]
		local last = cooldownMap[id]
		if not isExcl and (not last or (curDay - last) >= minGapDays) then
			table.insert(fresh, it)
		elseif not isExcl then
			table.insert(stale, it)
		elseif not strictExclude then
			table.insert(fallback, it)
		end
	end
	local pool = (#fresh > 0 and fresh) or (#stale > 0 and stale) or fallback
	if #pool == 0 then return nil end
	return pool[rand:Integer(1, #pool)]
end

local function ensureMegaTrends(now, rand)
	for i = #state.activeTrends, 1, -1 do
		if (state.activeTrends[i].expiresAt or 0) <= now then
			table.remove(state.activeTrends, i)
		end
	end
	local activeSet = {}
	for _, t in ipairs(state.activeTrends) do activeSet[t.id] = true end

	local targetCount = 3
	while #state.activeTrends < targetCount do
		local cands = {}
		for _, mt in ipairs(FastNewsArcs.MEGA_TRENDS) do
			if not activeSet[mt.id] then table.insert(cands, mt) end
		end
		if #cands == 0 then break end
		local picked = cands[rand:Integer(1, #cands)]
		local durDays = rand:Integer(95, 150)
		table.insert(state.activeTrends, {
			id = picked.id,
			startedAt = now,
			expiresAt = now + durDays * SECONDS_PER_DAY,
		})
		activeSet[picked.id] = true
	end
end

local function createMicroArc(now, rand, forcedArchId, startBeat)
	local curDay = now / SECONDS_PER_DAY
	local trendRec = (#state.activeTrends > 0) and state.activeTrends[rand:Integer(1, #state.activeTrends)] or nil
	local trendDef = trendRec and MEGA_TREND_BY_ID[trendRec.id] or nil

	local activeArchSet = {}
	local activeCorpSet = {}
	for _, a in ipairs(state.activeArcs) do
		if a.archetypeId then activeArchSet[a.archetypeId] = true end
		if a.corpTicker then activeCorpSet[a.corpTicker] = true end
	end
	if state.lastSpawnedArchId then
		activeArchSet[state.lastSpawnedArchId] = true
	end

	local archId = forcedArchId
	if not archId then
		local archPool = (trendDef and trendDef.preferredArchetypes) or ARCHETYPE_ORDER
		archId = pickLeastRecent(archPool, nil, state.cooldowns.archetype, curDay, 32, rand, activeArchSet, true)
			or pickLeastRecent(ARCHETYPE_ORDER, nil, state.cooldowns.archetype, curDay, 24, rand, activeArchSet, true)
			or pickLeastRecent(ARCHETYPE_ORDER, nil, state.cooldowns.archetype, curDay, 8, rand, { [state.lastSpawnedArchId or ""] = true }, true)
			or ARCHETYPE_ORDER[1]
	end
	local archDef = FastNewsArcs.ARCHETYPES[archId] or FastNewsArcs.ARCHETYPES.EXEC_SCANDAL

	local catDef = pickLeastRecent(archDef.catalysts, "id", state.cooldowns.catalyst, curDay, 45, rand)
		or archDef.catalysts[1]

	local validTwists = {}
	for _, tw in ipairs(FastNewsArcs.TWISTS) do
		if tw.id == "ATYPICAL_REHIRE" then
			if archId == "EXEC_SCANDAL" then table.insert(validTwists, tw) end
		elseif tw.id == "SYMPATHY_WALKOUT" then
			if archId == "PORT_LABOR_FLASHPOINT" or archId == "SUPPLY_SHOCK" then table.insert(validTwists, tw) end
		else
			table.insert(validTwists, tw)
		end
	end
	local twistDef = pickLeastRecent(validTwists, "id", state.cooldowns.twist, curDay, 45, rand)
		or validTwists[1]

	local validRes = {}
	for _, rs in ipairs(FastNewsArcs.RESOLUTIONS) do
		if not (twistDef.id == "ATYPICAL_REHIRE" and rs.id == "INDICTED_AND_FINED") then
			table.insert(validRes, rs)
		end
	end
	local resDef = validRes[rand:Integer(1, #validRes)]

	local corpPool = {}
	if trendDef and trendDef.corps then
		for _, tk in ipairs(trendDef.corps) do
			if CORP_BY_TICKER[tk] then table.insert(corpPool, CORP_BY_TICKER[tk]) end
		end
	end
	if #corpPool == 0 then corpPool = DEFAULT_CORPS end
	local corp = pickLeastRecent(corpPool, "ticker", state.cooldowns.actor, curDay, 18, rand, activeCorpSet, true)
		or pickLeastRecent(DEFAULT_CORPS, "ticker", state.cooldowns.actor, curDay, 12, rand, activeCorpSet, true)
		or corpPool[rand:Integer(1, #corpPool)]

	local facCtx = pickFactionContext(rand)
	local arcFaction = facCtx.factionName
	local arcLeader = facCtx.leaderName
	local arcGov = facCtx.govModel
	local arcSystem = corp.system
	local threadTitle = string.format("%s — %s", corp.name, archDef.label)

	if archId == "STATION_CHARTER_BIDDING_WAR" or archId == "COLONY_PREFAB_STRIKE" or archId == "FRONTIER_CLAIM_JUMPERS" then
		local mg = safeRequire('modules.MacroGalaxy.MacroGalaxyEngine')
		local projs = mg and mg.GetActiveExpansionProjects and mg.GetActiveExpansionProjects()
		if type(projs) == "table" and #projs > 0 then
			local pickedProj = projs[rand:Integer(1, #projs)]
			if pickedProj then
				arcFaction = pickedProj.factionName or arcFaction
				arcSystem = pickedProj.targetName or pickedProj.stagingSystemName or arcSystem
				threadTitle = string.format("%s Expansion (%s) — %s", tostring(arcFaction), tostring(arcSystem), archDef.label)
			end
		end
	end

	local execName = pickExecName(corp.ticker)
	local seq = state.nextSeq
	state.nextSeq = seq + 1
	state.lastSpawnedArchId = archId

	state.cooldowns.archetype[archId] = curDay
	state.cooldowns.catalyst[catDef.id] = curDay
	state.cooldowns.twist[twistDef.id] = curDay
	state.cooldowns.actor[corp.ticker] = curDay

	local stepDays = rand:Integer(1, 3)
	local beat = math.max(1, math.min(4, startBeat or 1))

	return {
		id = string.format("farc_%d", seq),
		threadId = string.format("thr_%d", seq),
		threadTitle = threadTitle,
		archetypeId = archId,
		category = archDef.category,
		catalystId = catDef.id,
		catalystDesc = catDef.desc,
		twistId = twistDef.id,
		twistLabel = twistDef.label,
		twistSummary = twistDef.summary,
		resolutionId = resDef.id,
		resolutionDesc = resDef.desc,
		trendId = trendDef and trendDef.id or nil,
		trendName = trendDef and trendDef.name or nil,
		corpTicker = corp.ticker,
		corpName = corp.name,
		systemName = arcSystem,
		commodityId = corp.comm,
		execName = execName,
		factionName = arcFaction,
		leaderName = arcLeader,
		govModel = arcGov,
		beat = beat,
		maxBeats = 4,
		startedAt = now,
		lastBeatAt = now,
		nextBeatAt = now + stepDays * SECONDS_PER_DAY,
		commodityShockUntil = 0,
		commodityShockMult = 1.0,
		history = {},
	}
end

local function applyGameplayRipples(arc, beat)
	local se = safeRequire('modules.Economy.StockExchange')
	if se and se.ApplyNewsShock and arc.corpTicker then
		local inst, drift, dur, reason = 0, 0, 48, arc.threadTitle
		if beat == 1 then
			inst = (arc.archetypeId == "FRONTIER_DISCOVERY_DISPUTE") and 6.5 or -7.5
			drift = (arc.archetypeId == "FRONTIER_DISCOVERY_DISPUTE") and 0.6 or -0.7
			reason = arc.threadTitle .. " (Initial Filing)"
		elseif beat == 2 then
			inst = -8.5
			drift = -0.9
			reason = arc.threadTitle .. " (Escalation)"
		elseif beat == 3 then
			if arc.twistId == "ATYPICAL_REHIRE" then
				inst = 11.5
				drift = 0.8
				reason = arc.corpName .. " Surprise Reinstatement Rally"
			else
				inst = -6.0
				drift = -0.6
				reason = arc.threadTitle .. " (" .. arc.twistLabel .. ")"
			end
		else
			inst = 4.5
			drift = 0.35
			dur = 36
			reason = arc.corpName .. " Oversight Settlement"
		end
		pcall(se.ApplyNewsShock, arc.corpTicker, inst, drift, dur, reason)
	end

	if (arc.archetypeId == "SUPPLY_SHOCK" or arc.archetypeId == "PORT_LABOR_FLASHPOINT" or arc.archetypeId == "DRONE_SWARM_MALFUNCTION") and beat <= 3 then
		arc.commodityShockUntil = (arc.lastBeatAt or 0) + 5 * SECONDS_PER_DAY
		arc.commodityShockMult = (beat == 2) and 1.18 or 1.12
	elseif beat >= 4 then
		arc.commodityShockUntil = 0
		arc.commodityShockMult = 1.0
	end
end

local function composeBeatArticle(arc, beat, beatTime, rand)
	local archDef = FastNewsArcs.ARCHETYPES[arc.archetypeId] or FastNewsArcs.ARCHETYPES.EXEC_SCANDAL
	local useIndie = (beat == 1 and rand:Number(0, 1) < (archDef.indieChance or 0.25))
		or (beat == 3 and arc.twistId == "INDIE_FOLLOWUP_BOMB")
	local agency = useIndie
		and InterCastVoices.PickIndependentJournalist(rand, state.recentAgencyIds)
		or InterCastVoices.PickAgency(archDef.voices, arc.govModel, rand, state.recentAgencyIds)
	pushRecentAgency(agency.id)

	local daysSincePrev = math.max(1, math.floor(((beatTime - (arc.lastBeatAt or beatTime)) / SECONDS_PER_DAY) + 0.5))
	local trendHook = arc.trendName and string.format(" amid the ongoing %s", arc.trendName) or ""
	local corpU = string.upper(arc.corpName)
	local execU = string.upper(arc.execName)

	local baseHead, baseSum, baseBody
	local extraCtx = {}
	local urgent = false

	if beat == 1 then
		baseHead = string.format("%s SHAKEN BY %s REPORTS IN %s", corpU, string.upper(archDef.label), string.upper(arc.systemName))
		baseSum = string.format("%s and %s face scrutiny after disclosures of %s%s.", arc.corpName, arc.execName, arc.catalystDesc, trendHook)
		baseBody = string.format("commercial circles in %s reacted sharply after filings surfaced pointing to %s inside %s%s.",
			arc.systemName, arc.catalystDesc, arc.corpName, trendHook)
		if agency.isIndependent then
			extraCtx.customOpener = InterCastVoices.BuildIndieScoopOpener(agency, arc.catalystDesc)
			extraCtx.indieHeadline = string.format("%s UNCOVERS %s AT %s", string.upper(agency.byline), string.upper(archDef.label), corpU)
		end
		extraCtx.satireHeadline = string.format("%s INSISTS %s WAS 'COMPLETELY NORMAL PROCEDURE'", corpU, string.upper(archDef.label))
		extraCtx.fringeHeadline = string.format("FOLLOW THE CREDITS: WHO PLANTED THE %s FILES AT %s?", corpU, string.upper(arc.systemName))
	elseif beat == 2 then
		urgent = true
		if arc.archetypeId == "EXEC_SCANDAL" then
			baseHead = string.format("EMERGENCY BOARD VOTE: %s OUSTS %s", corpU, execU)
			baseSum = string.format("%d day%s after %s broke, %s directors removed %s pending inquiry.",
				daysSincePrev, daysSincePrev == 1 and "" or "s", arc.catalystDesc, arc.corpName, arc.execName)
			baseBody = string.format("just %d day%s after initial reports of %s, %s's board convened an emergency session and stripped %s of executive authority%s.",
				daysSincePrev, daysSincePrev == 1 and "" or "s", arc.catalystDesc, arc.corpName, arc.execName, trendHook)
			extraCtx.satireHeadline = string.format("%s EXEC EXITS WITH PARACHUTE LARGE ENOUGH TO DEORBIT", corpU)
		else
			baseHead = string.format("FALLOUT WIDENS: %s CRISIS STRAINS %s CORRIDORS", corpU, string.upper(arc.systemName))
			baseSum = string.format("Commercial disruption around %s deepened %d day%s after the initial %s disclosure.",
				arc.corpName, daysSincePrev, daysSincePrev == 1 and "" or "s", archDef.label:lower())
			baseBody = string.format("events accelerated %d day%s after initial reports of %s, forcing %s and %s regulators into emergency consultations%s.",
				daysSincePrev, daysSincePrev == 1 and "" or "s", arc.catalystDesc, arc.corpName, arc.factionName, trendHook)
		end
	elseif beat == 3 then
		urgent = true
		if arc.twistId == "ATYPICAL_REHIRE" then
			baseHead = string.format("STUNNING REVERSAL: %s REHIRES %s AFTER REVOLT", corpU, execU)
			baseSum = string.format("In an extraordinary about-face, %s reinstated %s %d day%s after the emergency board vote.",
				arc.corpName, arc.execName, daysSincePrev, daysSincePrev == 1 and "" or "s")
			baseBody = string.format("%s shocked exchange desks %d day%s after ousting %s: %s%s.",
				arc.corpName, daysSincePrev, daysSincePrev == 1 and "" or "s", arc.execName, arc.twistSummary, trendHook)
			extraCtx.satireHeadline = string.format("FIRED TUESDAY, REHIRED THURSDAY: %s WINS EXECUTIVE REVOLVING-DOOR SPEEDRUN", execU)
		elseif arc.twistId == "CONGRESSIONAL_SUBPOENA" then
			baseHead = string.format("SUBPOENAS ISSUED: %s LAWMAKERS SUMMON %s", string.upper(arc.factionName), execU)
			baseSum = string.format("Lawmakers in %s launched televised oversight hearings into %s%s.",
				arc.factionName, arc.corpName, trendHook)
			baseBody = string.format("lawmakers moved %d day%s after the prior escalation: %s, turning %s's turmoil into a broader fight over sector control%s.",
				daysSincePrev, daysSincePrev == 1 and "" or "s", arc.twistSummary, arc.corpName, trendHook)
		else
			baseHead = string.format("TWIST IN %s AFFAIR: %s", corpU, string.upper(arc.twistLabel))
			baseSum = string.format("New twist %d day%s on: %s.", daysSincePrev, daysSincePrev == 1 and "" or "s", arc.twistSummary)
			baseBody = string.format("observers were blindsided %d day%s after the previous developments at %s: %s%s.",
				daysSincePrev, daysSincePrev == 1 and "" or "s", arc.corpName, arc.twistSummary, trendHook)
			if agency.isIndependent then
				extraCtx.customOpener = InterCastVoices.BuildIndieScoopOpener(agency, arc.twistLabel:lower())
			end
		end
		extraCtx.fringeHeadline = string.format("WHO PULLED THE STRINGS IN %s'S %s REVERSAL?", corpU, string.upper(arc.twistLabel))
	else
		baseHead = string.format("%s AFFAIR CLOSES: %s UNDER NEW TERMS", corpU, execU)
		baseSum = string.format("Following the %s twist, %s %s%s.", arc.twistLabel:lower(), arc.execName, arc.resolutionDesc, trendHook)
		baseBody = string.format("the rapid %s cycle at %s concluded %d day%s after the %s twist, as %s %s%s.",
			archDef.label:lower(), arc.corpName, daysSincePrev, daysSincePrev == 1 and "" or "s", arc.twistLabel:lower(), arc.execName, arc.resolutionDesc, trendHook)
		extraCtx.satireHeadline = string.format("EVERYONE DECLARES VICTORY AS %s DUST SETTLES", corpU)
	end

	local finalHead, finalSum, finalBody = InterCastVoices.StyleBeatText(agency, baseHead, baseSum, baseBody, extraCtx, rand)
	if InterCastWriter.HasForbiddenMeta(finalHead .. " " .. finalSum .. " " .. finalBody) then
		finalHead = string.gsub(finalHead, "%%", " pct")
	end

	local ic = safeRequire('modules.InterCast.InterCast')
	local art = {
		id = string.format("art_fast_%s_b%d_%d", arc.id, beat, math.floor(beatTime)),
		category = arc.category,
		tier = (beat >= 2 or arc.archetypeId == "EXEC_SCANDAL" or arc.archetypeId == "MILITARY_LEAK" or arc.archetypeId == "INDIE_UNDERGROUND_EXPOSE") and "MAJOR" or "REGIONAL",
		isAmbient = false,
		factionName = arc.factionName,
		leaderName = arc.execName,
		system = arc.systemName,
		timestamp = beatTime,
		date = formatDate(beatTime),
		timeStr = formatTime(beatTime),
		bureau = string.format("%s (%s)", agency.name, agency.station),
		agencyName = agency.name,
		agencyStation = agency.station,
		editorialVoice = agency.voice,
		editorialBadge = agency.badge,
		byline = agency.byline,
		isIndependent = agency.isIndependent == true,
		normalBeat = agency.normalBeat,
		threadId = arc.threadId,
		threadTitle = arc.threadTitle,
		beatIndex = beat,
		trendId = arc.trendId,
		trendName = arc.trendName,
		headline = finalHead,
		summary = finalSum,
		body = finalBody,
		urgent = urgent,
	}

	if ic and ic.AddArticle then
		ic.AddArticle(art)
	end
	table.insert(arc.history, {
		beat = beat,
		time = beatTime,
		agency = agency.name,
		voice = agency.voice,
		isIndependent = agency.isIndependent == true,
		headline = finalHead,
	})
	return art
end

local function ensureInitialized(now)
	if state.initialized then return end
	state.initialized = true
	now = now or 0
	state.lastTickTime = now
	local rand = Rand.New(math.floor(now) + 9187)
	ensureMegaTrends(now, rand)

	local seedBeats = { 2, 1, 3 }
	for i = 1, 3 do
		local arc = createMicroArc(now, rand, nil, seedBeats[i])
		local backSec = rand:Integer(1, 2) * SECONDS_PER_DAY
		arc.startedAt = math.max(0, now - backSec)
		arc.lastBeatAt = now - math.floor(backSec * 0.5)
		arc.nextBeatAt = now + rand:Integer(1, 2) * SECONDS_PER_DAY
		composeBeatArticle(arc, arc.beat, arc.lastBeatAt, rand)
		applyGameplayRipples(arc, arc.beat)
		table.insert(state.activeArcs, arc)
	end
end

function FastNewsArcs.AdvanceTo(now)
	now = now or 0
	if now <= 0 then return end
	ensureInitialized(now)
	if now <= state.lastTickTime then return end

	local rand = Rand.New(math.floor(now) + state.nextSeq * 73)
	ensureMegaTrends(now, rand)

	local safety = 0
	while safety < 64 do
		safety = safety + 1
		local earliestIdx, earliestT = nil, now + 1
		for idx, arc in ipairs(state.activeArcs) do
			if (arc.nextBeatAt or 0) <= now and arc.nextBeatAt < earliestT then
				earliestT = arc.nextBeatAt
				earliestIdx = idx
			end
		end
		if not earliestIdx then break end

		local arc = state.activeArcs[earliestIdx]
		arc.beat = (arc.beat or 1) + 1
		composeBeatArticle(arc, arc.beat, earliestT, rand)
		arc.lastBeatAt = earliestT
		applyGameplayRipples(arc, arc.beat)

		if arc.beat >= (arc.maxBeats or 4) then
			table.remove(state.activeArcs, earliestIdx)
			table.insert(state.completedArcs, 1, arc)
			while #state.completedArcs > 30 do
				table.remove(state.completedArcs)
			end
		else
			arc.nextBeatAt = earliestT + rand:Integer(1, 3) * SECONDS_PER_DAY
		end
	end

	local targetActive = 5
	local spawnGuard = 0
	while #state.activeArcs < targetActive and spawnGuard < 6 do
		spawnGuard = spawnGuard + 1
		local arc = createMicroArc(now, rand, nil, 1)
		composeBeatArticle(arc, 1, now, rand)
		applyGameplayRipples(arc, 1)
		table.insert(state.activeArcs, arc)
	end

	state.lastTickTime = now
end

function FastNewsArcs.GetCommodityMultiplier(systemName, commodityId)
	if not commodityId then return 1.0 end
	local mult = 1.0
	for _, tr in ipairs(state.activeTrends) do
		local def = MEGA_TREND_BY_ID[tr.id]
		if def and def.commodities and def.commodities[commodityId] then
			mult = mult * def.commodities[commodityId]
		end
	end
	if systemName then
		local now = state.lastTickTime or 0
		local lowerSys = string.lower(systemName)
		for _, arc in ipairs(state.activeArcs) do
			if arc.systemName and string.lower(arc.systemName) == lowerSys
				and arc.commodityId == commodityId
				and (arc.commodityShockUntil or 0) > now then
				mult = mult * (arc.commodityShockMult or 1.0)
			end
		end
	end
	return math.max(0.80, math.min(1.28, mult))
end

function FastNewsArcs.GetActiveMegaTrends()
	local out = {}
	local now = state.lastTickTime or 0
	for _, tr in ipairs(state.activeTrends) do
		local def = MEGA_TREND_BY_ID[tr.id]
		if def then
			table.insert(out, {
				id = def.id,
				name = def.name,
				summary = def.summary,
				corps = def.corps,
				commodities = def.commodities,
				daysLeft = math.max(1, math.ceil(((tr.expiresAt or now) - now) / SECONDS_PER_DAY)),
			})
		end
	end
	return out
end

function FastNewsArcs.GetActiveMicroArcs()
	return state.activeArcs
end

function FastNewsArcs.GetDebugSnapshot()
	return {
		trends = FastNewsArcs.GetActiveMegaTrends(),
		arcs = state.activeArcs,
		completedCount = #state.completedArcs,
		completedArcs = state.completedArcs,
		cooldowns = state.cooldowns,
	}
end

function FastNewsArcs.DebugSpawnMicroArc(now, forcedArchetype)
	now = now or state.lastTickTime or 0
	ensureInitialized(now)
	local rand = Rand.New(math.floor(now) + state.nextSeq * 37)
	local arc = createMicroArc(now, rand, forcedArchetype, 1)
	composeBeatArticle(arc, 1, now, rand)
	applyGameplayRipples(arc, 1)
	table.insert(state.activeArcs, 1, arc)
	return arc
end

function FastNewsArcs.DebugForceStepArc(arcId, now)
	now = now or state.lastTickTime or 0
	for idx, arc in ipairs(state.activeArcs) do
		if not arcId or arc.id == arcId then
			local rand = Rand.New(math.floor(now) + idx * 91)
			arc.beat = (arc.beat or 1) + 1
			composeBeatArticle(arc, arc.beat, now, rand)
			arc.lastBeatAt = now
			applyGameplayRipples(arc, arc.beat)
			if arc.beat >= (arc.maxBeats or 4) then
				table.remove(state.activeArcs, idx)
				table.insert(state.completedArcs, 1, arc)
			else
				arc.nextBeatAt = now + rand:Integer(1, 3) * SECONDS_PER_DAY
			end
			return arc
		end
	end
	return nil
end

function FastNewsArcs.Serialize()
	return {
		initialized = state.initialized,
		lastTickTime = state.lastTickTime,
		nextSeq = state.nextSeq,
		lastSpawnedArchId = state.lastSpawnedArchId,
		activeTrends = state.activeTrends,
		activeArcs = state.activeArcs,
		completedArcs = state.completedArcs,
		cooldowns = state.cooldowns,
		recentAgencyIds = state.recentAgencyIds,
	}
end

function FastNewsArcs.Unserialize(data)
	if type(data) ~= "table" then return end
	state.initialized = data.initialized == true
	state.lastTickTime = data.lastTickTime or 0
	state.nextSeq = data.nextSeq or 1
	state.lastSpawnedArchId = data.lastSpawnedArchId
	state.activeTrends = data.activeTrends or {}
	state.activeArcs = data.activeArcs or {}
	state.completedArcs = data.completedArcs or {}
	state.cooldowns = data.cooldowns or { archetype = {}, catalyst = {}, twist = {}, actor = {} }
	state.recentAgencyIds = data.recentAgencyIds or {}
end

function FastNewsArcs.Reset()
	state.initialized = false
	state.lastTickTime = 0
	state.nextSeq = 1
	state.lastSpawnedArchId = nil
	state.activeTrends = {}
	state.activeArcs = {}
	state.completedArcs = {}
	state.cooldowns = { archetype = {}, catalyst = {}, twist = {}, actor = {} }
	state.recentAgencyIds = {}
end

return FastNewsArcs
