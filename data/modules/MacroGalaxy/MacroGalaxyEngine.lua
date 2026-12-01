-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Event      = require 'Event'
local Game       = require 'Game'
local Timer      = require 'Timer'
local Format     = require 'Format'
local Serializer = require 'Serializer'
local Rand       = require 'Rand'
local SystemPath      = require 'SystemPath'
local InterCast       = require 'modules.InterCast.InterCast'
local UniverseOptions = require 'UniverseOptions'

local MacroGalaxyEngine = {}
local macroTimerActive = false
local factionNeighborCache = nil
local factionSystemCache = {}

---@class MacroCrisis
---@field id string
---@field system string
---@field category "FRONTLINE"|"HUMANITARIAN"|"MARKET"|"POLITICS"
---@field type "OUTBREAK"|"FAMINE"|"BLOCKADE"|"INSURGENCY"|"MINERAL_RUSH"|"EMBARGO"|"LABOR_STRIKE"|"PEACE_SUMMIT"
---@field severity integer 1 to 4
---@field progress number 0 to 100
---@field progressRate number progress per calendar day
---@field headline string
---@field summary string
---@field body string
---@field urgent boolean
---@field daysActive number

local activeCrises = {}
local activeCampaigns = {}
local campaignOutcomes = {}
local truceMap = {}
local treatyMap = {}
local borderTension = {}
local factionGeoStats = {}
local collapsedFactions = {}
local lastSimulationTime = 0
local frontierExpansionAccum = 0
local SECONDS_PER_DAY = 86400
local LOTTERY_CYCLE_INTERVAL = 7 * SECONDS_PER_DAY -- 7 days per draw

function MacroGalaxyEngine.GetUniverseOptions()
	return UniverseOptions.Get()
end

function MacroGalaxyEngine.SetUniverseOptions(opts)
	UniverseOptions.Set(opts)
end

local function getTargetGalaxyCrises()
	local mult = UniverseOptions.GetValue("crisisIntensity") or 1.0
	return math.max(6, math.min(45, math.floor(20 * mult + 0.5)))
end

local function getMaxTerritorialWars()
	local mult = UniverseOptions.GetValue("crisisIntensity") or 1.0
	return math.max(1, math.min(10, math.floor(4 * mult + 0.5)))
end

-- Core systems in the inhabited bubble that experience dynamic events
local REGIONAL_SYSTEMS = {
	"Sol", "Tau Ceti", "Alpha Centauri", "Barnard's Star", "Sirius",
	"Ross 128", "Lalande 21185", "Procyon", "Epsilon Eridani", "61 Cygni",
	"Groombridge 34", "Wolf 359", "Luyten 726-8", "Kapteyn's Star", "Vega",
	"Altair", "Fomalhaut", "Sigma Draconis", "Delta Pavonis", "Beta Hydri",
	"Epsilon Indi", "Gliese 581", "Ross 154", "Ross 248", "Van Maanen's Star",
	"Groombridge 1618", "HD 219134", "Lacaille 9352", "EZ Aquarii", "Struve 2398",
	"Gliese 876", "Gliese 667", "GJ 1214", "TRAPPIST-1", "Teegarden's Star"
}

local CRISIS_DEFINITIONS = {
	OUTBREAK = {
		category = "HUMANITARIAN",
		stages = {
			[1] = {
				name = "Incipient Outbreak Detected",
				headline = "HEALTH ALERT: UNIDENTIFIED RESPIRATORY STRAIN REPORTED IN %s",
				summary = "Starport medical clinics report an influx of cases presenting with severe pulmonary distress.",
				body = "Planetary health authorities in %s have issued preliminary biosafety guidelines following an elevated cluster of respiratory infections. Epidemiologists are sequencing viral cultures while starport administration stockpiles air scrubbers and broad-spectrum antibiotics.",
				urgent = false,
			},
			[2] = {
				name = "Widespread Epidemic",
				headline = "EPIDEMIC ESCALATION: QUARANTINE PROTOCOLS INITIATED IN %s",
				summary = "Starport authorities declare level 2 medical emergency as local clinics reach capacity.",
				body = "The pathogen in %s has breached initial containment. Commercial docking is restricted to essential transports, and starport directors are offering premium subsidies for bulk shipments of vaccines, synthetic blood, and medical diagnostics.",
				urgent = true,
			},
			[3] = {
				name = "Severe Biosafety Lockdown",
				headline = "CRITICAL BIO-HAZARD: SYSTEM-WIDE CONTAINMENT CORDON IMPOSED ON %s",
				summary = "Naval gunships enforce orbital quarantine; unauthorized departure will be met with lethal interdiction.",
				body = "System traffic control in %s has instituted a complete biosafety blockade. Surface colonies face critical shortages of pharmaceutical supplies. Volunteer relief pilots who break through with relief canisters are granted immediate priority clearance.",
				urgent = true,
			},
			[4] = {
				name = "Containment & Convalescence",
				headline = "OUTBREAK ARRESTED: MEDICAL TEAMS REPORT VIRAL TRANSMISSION HALTED IN %s",
				summary = "Emergency vaccine distribution successfully stems transmission rate; quarantine cordons lifted.",
				body = "Coordinated relief shipments and newly synthesized antigen batches have successfully contained the epidemic in %s. Station traffic control has rescinded orbital quarantine restrictions, and commerce is returning to normal operations.",
				urgent = false,
			},
		}
	},

	FAMINE = {
		category = "HUMANITARIAN",
		stages = {
			[1] = {
				name = "Agricultural Crop Failure",
				headline = "AGRI-CRISIS: GREENHOUSE BLIGHT WIKES OUT HYDRO-YIELDS IN %s",
				summary = "Atmospheric fungal mold destroys prime synthetic harvest domes, triggering early food rationing.",
				body = "Station agricultural monitors in %s confirm a catastrophic loss of grain and legume hydroponic cultures. Colonial authorities have begun drawing upon emergency grain silos and issued urgent tender requests for interstellar food shipments.",
				urgent = false,
			},
			[2] = {
				name = "Severe Food Shortage",
				headline = "FAMINE EMERGENCY DECLARED IN %s; BULK GRAIN AND LIVESTOCK SOUGHT",
				summary = "Starport markets run dry of essential foodstuffs; commodity exchanges quote triple baseline prices.",
				body = "Caloric rationing has failed to prevent widespread food deficits across surface and orbital settlements in %s. Independent haulers carrying synthesized protein, grain, and water are being offered massive purchase premiums at all major docking berths.",
				urgent = true,
			},
			[3] = {
				name = "Relief Mobilization",
				headline = "CONVOYS ARRIVE IN %s AS STARPORT FOOD RESERVES STABILIZE",
				summary = "Interstellar aid convoys replenish orbital granaries, mitigating starvation threat across mining outposts.",
				body = "A coordinated influx of commercial freighters has successfully alleviated the acute caloric crisis in %s. Local agricultural engineers report new bio-resistant seed cultures have been planted in scrubbed greenhouse sectors.",
				urgent = false,
			},
		}
	},

	BLOCKADE = {
		category = "FRONTLINE",
		stages = {
			[1] = {
				name = "Border Tensions Escalate",
				headline = "MILITARY MOBILIZATION: DEFENSE CONTINGENTS MASS ALONG %s BORDER",
				summary = "Naval task forces assemble at outer hyper-relays following disputed territorial claims.",
				body = "Diplomatic breakdown has triggered military posturing near the jump corridors of %s. Patrol gunships are conducting aggressive scans of inbound commercial shipping, searching for unauthorized munitions.",
				urgent = false,
			},
			[2] = {
				name = "Orbital Blockade Imposed",
				headline = "NAVAL BLOCKADE: HEAVY CRUISERS SEAL ORBITAL LANES AROUND %s",
				summary = "All non-military transit interdicted; commercial vessels ordered to clear local space immediately.",
				body = "A naval battle group has declared an exclusion perimeter around all starports in %s. Civilian freight has ground to a halt, with blockade runners risking severe laser fire to deliver high-value contraband and industrial parts.",
				urgent = true,
			},
			[3] = {
				name = "Armistice Accord",
				headline = "CEASEFIRE RATIFIED: NAVAL SQUADRONS STAND DOWN IN %s",
				summary = "Diplomatic envoys broker an interim transit treaty; orbital embargoes dismantled.",
				body = "Following intense diplomatic negotiations at the neutral relay, naval commanders in %s have agreed to withdraw strike wings to pre-crisis borders. Commercial jump routes have officially reopened.",
				urgent = false,
			},
		}
	},

	INSURGENCY = {
		category = "FRONTLINE",
		stages = {
			[1] = {
				name = "Civil Unrest & Sabotage",
				headline = "SECURITY ALERT: DOCKING BAY EXPLOSIONS BLAMED ON INSURGENTS IN %s",
				summary = "Separatist cells claim responsibility for coordinated strikes on orbital fuel conduits.",
				body = "Paramilitary factions in %s have launched an insurgent campaign targeting corporate infrastructure. Starport security has mobilized tactical units to safeguard reactor cores and customs terminals.",
				urgent = false,
			},
			[2] = {
				name = "Full Combat Zone",
				headline = "COMBAT ZONE ACTIVE: HEAVY DOGFIGHTING REPORTED IN %s ORBIT",
				summary = "Security forces and rebel gunships engage in fierce close-quarters skirmishes near orbital rings.",
				body = "Tactical sensors confirm sustained missile and plasma fire across extraction sectors in %s. Station traffic control warns unarmed haulers to steer clear of contested navigation buoys until sector defense prevails.",
				urgent = true,
			},
			[3] = {
				name = "Insurgency Quelled",
				headline = "MARTIAL PACIFICATION: REBEL STRONGHOLDS SECURED IN %s",
				summary = "Defense forces neutralize insurgent command bunkers; curfew restrictions relaxed.",
				body = "Government defense contingents have re-established complete administrative control across the %s system. Starport commercial operations have resumed under enhanced surveillance protocols.",
				urgent = false,
			},
		}
	},

	MINERAL_RUSH = {
		category = "MARKET",
		stages = {
			[1] = {
				name = "Rare Vein Discovery",
				headline = "MINERAL STRIKE: PROSPECTORS UNCOVER ULTRA-PURE PLATINUM VEINS IN %s",
				summary = "Deep space scout drones locate rich asteroid anomalies containing unmined precious metals.",
				body = "An independent exploration vessel in %s has filed assay claims on an asteroid belt fragment yielding unprecedented concentrations of heavy metals. Corporate mining cartels have begun redirecting automated extraction platforms.",
				urgent = false,
			},
			[2] = {
				name = "Mining Rush Peak",
				headline = "ASTRO-RUSH: THOUSANDS OF BELTER DREDGERS FLOOD %s ASTEROID FIELDS",
				summary = "Industrial demand surges as miners compete fiercely for prime claim stakes.",
				body = "A massive gold rush has transformed the outer belt of %s into a bustling hive of dredgers, smelting barges, and mercenary escorts. Starport refiners are purchasing raw ore at record-breaking margins.",
				urgent = false,
			},
			[3] = {
				name = "Claim Exhaustion",
				headline = "VEINS DEPLETED: HEAVY MINING RIGS BEGIN DEPARTING %s AS BOOM COOLS",
				summary = "Strip-mining operations conclude; local market prices stabilize back to galactic baselines.",
				body = "The high-yield veins in %s have been largely extracted by automated factory ships. Belter flotillas are dispersing to survey fresh sectors, leaving established refining stations in steady equilibrium.",
				urgent = false,
			},
		}
	},

	LABOR_STRIKE = {
		category = "POLITICS",
		stages = {
			[1] = {
				name = "General Labor Strike",
				headline = "WALKOUT: ORBITAL DOCKWORKERS GUILD DECLARES GENERAL STRIKE IN %s",
				summary = "Cargo gantries idle and fuel pipelines shut as labor unions protest working hazard quotas.",
				body = "Thousands of maintenance technicians and cargo handlers in %s have laid down tools following a breakdown in collective bargaining. Freighters are facing multi-day docking queues and demurrage fines.",
				urgent = false,
			},
			[2] = {
				name = "Strike Settlement",
				headline = "LABOR ACCORD: DOCKWORKERS RATIFY NEW CHARTER; %s PORT FULLY OPERATIONAL",
				summary = "Corporate directors concede hazard allowances; cargo handling resumes around the clock.",
				body = "A landmark agreement between station governance and the labor syndicate has brought the stoppage in %s to a peaceful end. Gantries are operating at maximum throughput to clear freight backlogs.",
				urgent = false,
			},
		}
	},

	SUPPLY_GLUT = {
		category = "MARKET",
		stages = {
			[1] = {
				name = "Commodity Overproduction",
				headline = "MARKET SLUMP: RUNAWAY SMELTING SURPLUS FLOODS STORAGE DEPOTS IN %s",
				summary = "Automated refining surges produce record commodity stockpiles; spot prices collapse under inventory gluts.",
				body = "A severe supply overhang has struck the industrial commodity exchanges in %s. Automated dredging fleets have oversupplied raw metals and rare ores, leaving commercial warehouses at 120%% capacity. Refiners and mining conglomerates are idling operations as ore prices crater.",
				urgent = false,
			},
			[2] = {
				name = "Production Halts & Price Plunge",
				headline = "COMMODITY CRASH: MINING CONGLOMERATES IDLE DRILL FLOTILLAS IN %s",
				summary = "Industrial cartels enact emergency output quotas as mining and refining margins turn negative.",
				body = "Ore refining facilities across %s have entered an emergency shutdown cycle. With global storage depots saturated, spot prices for titanium, platinum, and minerals have plunged 40%% below extraction costs. Corporate equities in the extraction sector face steep quarterly write-downs.",
				urgent = true,
			},
			[3] = {
				name = "Inventory Rebalance",
				headline = "MARKET EQUILIBRIUM: WAREHOUSE DRAWDOWN STABILIZES COMMODITY FLOWS IN %s",
				summary = "Interstellar freight absorbing excess mineral stock; market spot quotes return to baseline.",
				body = "A sustained drawdown by interstellar manufacturing hubs has finally cleared the severe inventory glut in %s. Spot ore prices have leveled out, and extraction cartels are tentatively re-firing automated drill dredgers.",
				urgent = false,
			},
		}
	},

	ANTITRUST_PROBE = {
		category = "POLITICS",
		stages = {
			[1] = {
				name = "Monopoly Investigation Launched",
				headline = "REGULATORY PROBE: COMMERCE TRIBUNAL INVESTIGATES CARTEL PRICE-FIXING IN %s",
				summary = "Interstellar regulatory authorities subpoena corporate communications following price-gouging complaints.",
				body = "The Pan-Galactic Trade Oversight Bureau in %s has launched a formal antitrust inquiry into dominant aerospace and industrial cartels. Whistleblower dossiers allege collusive margin inflation and predatory hyperlane freight tariffs.",
				urgent = false,
			},
			[2] = {
				name = "Punitive Sanctions & Fines",
				headline = "PUNITIVE BILLIONS: COMMERCE COURT LEVIES MASSIVE ANTITRUST FINES IN %s",
				summary = "Judicial decree orders multi-billion credit restitution and structural breakups of regional subsidiaries.",
				body = "Following an emergency evidentiary ruling, antitrust judges in %s have imposed unprecedented regulatory penalties on dominant market leaders. In addition to stiff monetary fines, court orders mandate open hyperlane access and license forfeiture, wiping out corporate operating margins.",
				urgent = true,
			},
			[3] = {
				name = "Regulatory Settlement",
				headline = "REGULATORY SETTLEMENT: ACCUSED CONGLOMERATES RATIFY REFORM ACCORD IN %s",
				summary = "Restructured compliance charters adopted; antitrust scrutiny shifts to monitor status.",
				body = "Corporate defense counsels in %s have finalized settlement terms with federal trade commissioners. Fines have been placed in escrow and compliance officers installed, bringing an end to the judicial selloff across regional exchanges.",
				urgent = false,
			},
		}
	},

	INDUSTRIAL_DISASTER = {
		category = "HUMANITARIAN",
		stages = {
			[1] = {
				name = "Catastrophic Facility Rupture",
				headline = "DISASTER ALERT: REFINERY CORE BREACH TRIGGERS ORBITAL LOCKDOWN IN %s",
				summary = "Severe explosion and toxic fuel venting cripple prime fuel and propulsion fabrication plants.",
				body = "An industrial catastrophe has rocked the orbital manufacturing ring in %s. A high-energy reactor coolant explosion has damaged propulsion assembly lines and caused major orbital debris hazards. Station safety directors have declared a level-1 industrial hazard perimeter.",
				urgent = true,
			},
			[2] = {
				name = "Fleet Grounding & Massive Recall",
				headline = "MASS RECALL: AVIONICS DEFECT GROUNDS COMMERCIAL STARSHIPS IN %s",
				summary = "Safety inspectors order immediate inspections after propulsion failures linked to tainted fuel and avionics.",
				body = "A galaxy-wide grounding bulletin has been issued for starship chassis manufactured with components from %s. Millions in warranty claims and forensic investigation costs have sparked emergency board meetings and plummeting stock valuations for aerospace and fuel suppliers.",
				urgent = true,
			},
			[3] = {
				name = "Restoration & Safety Certification",
				headline = "FACILITIES CLEARED: RECONSTRUCTED RING RE-CERTIFIED FOR SERVICE IN %s",
				summary = "Industrial scrubbers complete decontamination; flight authorities re-authorize commercial vessel operations.",
				body = "Rigorous recertification protocols have concluded at the damaged manufacturing berths in %s. New fail-safe containment matrices have been brought online, and aerospace supply chains are slowly returning to scheduled throughput.",
				urgent = false,
			},
		}
	},

	TARIFF_WAR = {
		category = "POLITICS",
		stages = {
			[1] = {
				name = "Trade Sanctions Imposed",
				headline = "TRADE FRICTION: RETALIATORY TARIFFS SLAPPED ON INTERSTELLAR FREIGHT IN %s",
				summary = "Escalating diplomatic disputes prompt customs borders to enact 25% import surcharges.",
				body = "Protectionist factions in %s have instituted punitive customs levies targeting foreign starship hulls, heavy machinery, and luxury avionics. Commercial haulers report gridlocked customs checkpoints and surging border tariff bills.",
				urgent = false,
			},
			[2] = {
				name = "Full Trade Embargo",
				headline = "EMBARGO CRACKDOWN: COMMERCIAL BORDERS CLOSED AS TARIFF WAR PEAKS IN %s",
				summary = "Tit-for-tat sanctions result in total commercial embargo; cross-border freight contracts cancelled.",
				body = "The escalating tariff dispute in %s has culminated in a complete commercial embargo. Billions of credits in pending export shipments have been voided, with freight carriers and luxury manufacturers taking severe balance sheet hits.",
				urgent = true,
			},
			[3] = {
				name = "Free-Trade Accords",
				headline = "TARIFF TRUCE: INTER-SYSTEM SUMMIT RATIFIES FREE-TRADE TREATY IN %s",
				summary = "Diplomats repeal punitive tariffs; customs duties normalized across interstellar lanes.",
				body = "A landmark bilateral trade pact signed in %s has dismantled all emergency border tariffs and restored reciprocal most-favored-nation trading status. Commercial shipping schedules are rapidly realigning to clear border backlogs.",
				urgent = false,
			},
		}
	},

	PIRATE_RAID = {
		category = "FRONTLINE",
		stages = {
			[1] = {
				name = "Pirate Incursions Reported",
				headline = "PIRATE ACTIVITY: CORSAIR RAIDS REPORTED IN %s SHIPPING LANES",
				summary = "Armed raider wings harass outer-belt freighters and probe orbital patrol perimeters.",
				body = "Local traffic control in %s has issued a commerce advisory following coordinated pirate ambushes along inbound jump corridors. Naval patrols are sweeping outer beacons while merchant captains are urged to travel in armed convoys.",
				urgent = false,
			},
			[2] = {
				name = "Cartel Raiding Escalation",
				headline = "CORSAIR ESCALATION: ARMED RAIDER FLOTILLAS THREATEN %s TRADE ROUTES",
				summary = "Organized pirate flotillas contest navigation buoys and interdict civilian haulers.",
				body = "Pirate syndicate raiders have established staging anchors across %s, overwhelming routine customs patrols. System command has authorized naval combat patrols, convoy escorts, and priority supply runs to keep starport lifelines open.",
				urgent = true,
			},
			[3] = {
				name = "Trade Lanes Secured",
				headline = "LANES CLEARED: NAVAL PATROLS SUPPRESS PIRATE CELL IN %s",
				summary = "Joint defense wings scatter raider flotillas; commercial shipping lanes reopen.",
				body = "Sustained naval sweeps and escort operations in %s have dismantled the corsair staging network. Surviving raider craft have retreated beyond sensor range, restoring normal hyperlane transit.",
				urgent = false,
			},
		}
	},
}

local function formatCurrentDate()
	local t = Game.time or 0
	if Game.GetPartsFromDateTime then
		local second, minute, hour, day, month, year = Game.GetPartsFromDateTime(t)
		if year then
			return string.format("%04d-%02d-%02d", year, month, day)
		end
	end
	local totalDays = math.floor(t / SECONDS_PER_DAY)
	local year = 3200 + math.floor(totalDays / 365)
	local dayOfYear = (totalDays % 365) + 1
	local month = math.min(12, math.floor(dayOfYear / 30) + 1)
	local day = (dayOfYear % 30) + 1
	return string.format("%04d-%02d-%02d", year, month, day)
end

local function formatSystemText(template, sysName)
	if not template then return "" end
	if string.find(template, "%%s") then
		return (template:gsub("%%s", function() return tostring(sysName) end))
	end
	return template
end

function MacroGalaxyEngine.GetRegionalSystems()
	return REGIONAL_SYSTEMS
end

function MacroGalaxyEngine.GetCommodityEffectsForCrisis(crisis)
	if not crisis then return {} end
	local cType = crisis.type
	local sev = crisis.severity or 1
	local isRes = (sev >= 3)

	if cType == "TARIFF_WAR" then
		local tariffMult = (sev >= 2) and 1.40 or 1.25
		return {
			{
				label = "Machinery, Computers, Robotics, Consumer Goods, Plastics",
				patterns = { "MACHINERY", "COMPUTER", "ROBOT", "CONSUMER", "PLASTIC" },
				buyMult = tariffMult,
				sellMult = 1.0 / tariffMult,
				note = string.format("CUSTOMS TARIFF: +%.0f%% Import Buy Surcharge / -%.0f%% Sell Margin", (tariffMult - 1.0) * 100, (1.0 - 1.0 / tariffMult) * 100),
			}
		}
	elseif cType == "BLOCKADE" then
		local mult = (sev >= 2) and 2.10 or 1.65
		return {
			{
				label = "Weapons, Medicines, Grain, Meat, Air Processors, Fuel",
				patterns = { "WEAPON", "MEDICINE", "GRAIN", "MEAT", "AIR", "FUEL" },
				buyMult = mult,
				sellMult = mult,
				note = string.format("BLOCKADE SHORTAGE: +%.0f%% Runner Relief Premium", (mult - 1.0) * 100),
			}
		}
	elseif cType == "SUPPLY_GLUT" then
		local mult = isRes and 0.85 or 0.45
		return {
			{
				label = "Ores, Metals, Metal Alloys, Minerals",
				patterns = { "ORE", "METAL", "ALLOY", "MINERAL" },
				buyMult = mult,
				sellMult = mult,
				note = isRes and "INVENTORY REBALANCE: -15% Residual Overhang" or "SUPPLY OVERHANG: -55% Smelting Glut Spot Crash",
			}
		}
	elseif cType == "OUTBREAK" then
		local mult = isRes and 0.80 or (1.80 + sev * 0.40)
		return {
			{
				label = "Medicines, Air Processors, Water",
				patterns = { "MEDICINE", "AIR", "WATER" },
				buyMult = mult,
				sellMult = mult,
				note = isRes and "POST-EPIDEMIC COOLING: -20% Medical Stockpile Surfeit" or string.format("OUTBREAK EPIDEMIC: +%.0f%% Vaccine & Medical Premium", (mult - 1.0) * 100),
			}
		}
	elseif cType == "FAMINE" then
		local mult = isRes and 0.85 or (1.80 + sev * 0.40)
		return {
			{
				label = "Grain, Animal Meat, Fruit & Veg, Fertilizer, Live Animals",
				patterns = { "GRAIN", "MEAT", "FRUIT", "FERTILIZER", "ANIMAL" },
				buyMult = mult,
				sellMult = mult,
				note = isRes and "RELIEF STABILIZING: -15% Grain Reserve Normalization" or string.format("FAMINE RELIEF: +%.0f%% Emergency Caloric Subsidy", (mult - 1.0) * 100),
			}
		}
	elseif cType == "MINERAL_RUSH" then
		local mult = isRes and 0.70 or (1.50 + sev * 0.30)
		return {
			{
				label = "Mining Machinery, Precious Metals",
				patterns = { "MINING_MACHINERY", "PRECIOUS_METALS" },
				buyMult = mult,
				sellMult = mult,
				note = isRes and "VEINS DEPLETED: -30% Speculation Retraction" or string.format("MINERAL RUSH: +%.0f%% Extraction Speculation Surge", (mult - 1.0) * 100),
			}
		}
	elseif cType == "LABOR_STRIKE" then
		return {
			{
				label = "Industrial Machinery, Consumer Goods, Metal Alloys",
				patterns = { "INDUSTRIAL_MACHINERY", "CONSUMER", "ALLOY" },
				buyMult = 1.18,
				sellMult = 1.18,
				note = "DOCKWORKERS STRIKE: +18% Port Throughput Bottleneck",
			}
		}
	elseif cType == "INDUSTRIAL_DISASTER" then
		return {
			{
				label = "Hydrogen, Liquid Oxygen, Industrial Machinery",
				patterns = { "HYDROGEN", "OXYGEN", "INDUSTRIAL_MACHINERY" },
				buyMult = isRes and 1.10 or 1.45,
				sellMult = isRes and 1.10 or 1.45,
				note = isRes and "RECERTIFICATION RECOVERY: +10% Supply Tightness" or "REFINERY CORE BREACH: +45% Propellant & Parts Shortage",
			}
		}
	elseif cType == "PIRATE_RAID" then
		return {
			{
				label = "Weapons, Consumer Goods, Metal Alloys",
				patterns = { "WEAPON", "CONSUMER", "ALLOY" },
				buyMult = isRes and 1.05 or 1.35,
				sellMult = isRes and 1.05 or 1.35,
				note = isRes and "LANES REOPENING: +5% Residual Transit Premium" or "CORSAIR RAIDS: +35% Escort & Replacement Parts Premium",
			}
		}
	end
	return {}
end

function MacroGalaxyEngine.GetCommodityMultiplier(systemName, commodityName, isBuy)
	if not systemName or not commodityName then return 1.0, nil end
	local crisis = MacroGalaxyEngine.GetCrisisForSystem(systemName)
	if not crisis then return 1.0, nil end
	local cName = string.upper(commodityName)
	local effects = MacroGalaxyEngine.GetCommodityEffectsForCrisis(crisis)
	for _, eff in ipairs(effects) do
		for _, pat in ipairs(eff.patterns or {}) do
			if cName:find(pat, 1, true) then
				return (isBuy and eff.buyMult or eff.sellMult) or 1.0, eff.note
			end
		end
	end
	return 1.0, nil
end

function MacroGalaxyEngine.GetTaxEffectForCrisis(crisis)
	if not crisis then return nil end
	if crisis.type == "TARIFF_WAR" then
		return { rateDeltaPct = 10.0, note = "Retaliatory Import Customs Surcharge (+10.0% system tax)" }
	elseif crisis.type == "BLOCKADE" then
		return { rateDeltaPct = 5.0, note = "Emergency Naval Blockade Defense Levy (+5.0% system tax)" }
	elseif crisis.type == "SUPPLY_GLUT" then
		return { rateDeltaPct = -2.0, note = "Emergency Trade Stimulus Tax Rebate (-2.0% system tax)" }
	end
	return nil
end

function MacroGalaxyEngine.GetPiracyEffectForCrisis(crisis)
	if not crisis then return nil end
	local base = nil
	if crisis.type == "INSURGENCY" then
		base = { threatDeltaPct = 6.0, note = "Insurgent Raiding Activity (+6% effective lawlessness / interdiction risk)" }
	elseif crisis.type == "BLOCKADE" then
		base = { threatDeltaPct = 6.0, note = "Contested Exclusion Zone (+6% interdiction & hostile patrol risk)" }
	elseif crisis.type == "PIRATE_RAID" then
		base = { threatDeltaPct = 8.0, note = "Active Pirate Cartel Raids (+8% interdiction & hostile patrol risk)" }
	end
	if not base then return nil end
	local mod = crisis.factionName and MacroGalaxyEngine.GetRegionalCampaignModifier(crisis.factionName) or nil
	if mod and (mod.piracyDeltaPct or 0) ~= 0 then
		base.threatDeltaPct = math.max(0.0, base.threatDeltaPct + mod.piracyDeltaPct)
		base.note = string.format("%s [%s campaign: %+.0f%%]", base.note, mod.outcome, mod.piracyDeltaPct)
	end
	return base
end

local function buildCrisisArticleEffects(crisis)
	if not crisis then return nil end
	local stocks = {}
	local okStock, StockExchange = pcall(require, 'modules.Economy.StockExchange')
	if okStock and StockExchange and StockExchange.GetCrisisStockImpacts then
		stocks = StockExchange.GetCrisisStockImpacts(crisis)
	end
	return {
		source = "MacroGalaxy Crisis Engine",
		crisis = {
			id = crisis.id,
			system = crisis.system,
			type = crisis.type,
			severity = crisis.severity,
			progress = crisis.progress,
			progressRate = crisis.progressRate,
		},
		stocks = stocks,
		commodities = MacroGalaxyEngine.GetCommodityEffectsForCrisis(crisis),
		tax = MacroGalaxyEngine.GetTaxEffectForCrisis(crisis),
		piracy = MacroGalaxyEngine.GetPiracyEffectForCrisis(crisis),
	}
end

local TARGET_GALAXY_CRISES = 20

local ALL_CRISIS_TYPES = {
	"OUTBREAK", "FAMINE", "BLOCKADE", "INSURGENCY", "PIRATE_RAID",
	"MINERAL_RUSH", "LABOR_STRIKE", "SUPPLY_GLUT", "ANTITRUST_PROBE",
	"INDUSTRIAL_DISASTER", "TARIFF_WAR"
}

local FRONTLINE_CRISIS_TYPES = { "BLOCKADE", "INSURGENCY", "PIRATE_RAID" }

local CONFLICT_REASON_MAP = {
	BLOCKADE = "BORDER_WAR",
	PIRATE_RAID = "PIRATE_RAID",
	INSURGENCY = "INSURGENCY",
	OUTBREAK = "CIVIL_EMERGENCY",
	FAMINE = "CIVIL_EMERGENCY",
	INDUSTRIAL_DISASTER = "CIVIL_EMERGENCY",
	MINERAL_RUSH = "ECONOMIC",
	SUPPLY_GLUT = "ECONOMIC",
	LABOR_STRIKE = "POLITICAL",
	ANTITRUST_PROBE = "POLITICAL",
	TARIFF_WAR = "POLITICAL",
}

local function getFactionRoles()
	local ok, mod = pcall(require, 'FactionRoles')
	if ok and mod then return mod end
	return nil
end

local function isStatelessFaction(factionName)
	if not factionName or factionName == "" then return true end
	local fr = getFactionRoles()
	if fr and fr.IsStatelessFaction then
		return fr.IsStatelessFaction(factionName)
	end
	return factionName == "Independent" or factionName == "Independent Systems" or factionName == "Local Authority"
end

local function getEnlistedFactionName()
	local fr = getFactionRoles()
	if fr and fr.GetActiveEnlistment then
		return fr.GetActiveEnlistment()
	end
	return nil
end

local function clearGeoCaches()
	factionNeighborCache = nil
	factionSystemCache = {}
end

local function invalidateFactionCache(factionName)
	factionNeighborCache = nil
	if factionName then
		factionSystemCache[factionName] = nil
	else
		factionSystemCache = {}
	end
end

local CORE_RESILIENT_FACTIONS = {
	["Solar Federation"] = 0.25,
	["Commonwealth of Independent Worlds"] = 0.25,
	["Haber Corporation"] = 0.18,
}

local function makeTruceKey(facA, facB)
	local a = tostring(facA or "")
	local b = tostring(facB or "")
	if a <= b then
		return a .. "::" .. b
	end
	return b .. "::" .. a
end

local function isTruceActive(facA, facB)
	if not facA or not facB then return false end
	local key = makeTruceKey(facA, facB)
	local exp = truceMap[key]
	if not exp then return false end
	if (Game.time or 0) >= exp then
		truceMap[key] = nil
		return false
	end
	return true
end

local function setTruce(facA, facB, days)
	if not facA or not facB or facA == facB then return end
	local key = makeTruceKey(facA, facB)
	truceMap[key] = (Game.time or 0) + (days or 90) * SECONDS_PER_DAY
end

local function getFactionTierInfo(factionName)
	if not factionName or factionName == "" or factionName == "Independent" then
		return false, nil, "Independent"
	end
	if Game.GetFaction then
		local okF, f = pcall(Game.GetFaction, factionName)
		if okF and f and f.name then
			local isMaj = (f.isMajor == true)
			local parent = (not isMaj and f.parentFaction and f.parentFaction ~= "") and f.parentFaction or nil
			return isMaj, parent, parent or f.name
		end
	end
	return false, nil, factionName
end

local function isTreatyActive(facA, facB)
	if not facA or not facB or facA == facB then return false end
	local key = makeTruceKey(facA, facB)
	local tr = treatyMap[key]
	if not tr then return false end
	if tr.expires and (Game.time or 0) >= tr.expires then
		treatyMap[key] = nil
		return false
	end
	return true
end

local function setTreaty(facA, facB, days, kind)
	if not facA or not facB or facA == facB then return end
	local key = makeTruceKey(facA, facB)
	treatyMap[key] = {
		expires = (Game.time or 0) + (days or 240) * SECONDS_PER_DAY,
		kind = kind or "NON_AGGRESSION",
	}
end

local function seedMajorPowerTreaties()
	if not Game.GetFactions then return end
	local okF, rawFactions = pcall(Game.GetFactions)
	if not okF or type(rawFactions) ~= "table" then return end

	local majors = {}
	for _, f in ipairs(rawFactions) do
		if f and f.name and f.hasHomeworld and f.homeworld and f.isMajor then
			table.insert(majors, f)
		end
	end
	if #majors < 2 then return end

	local rand = Rand.New(math.floor(Game.time or 0) + 9127)
	for i = 1, #majors do
		for j = i + 1, #majors do
			local a, b = majors[i], majors[j]
			local dx = ((a.homeworld.sectorX or 0) - (b.homeworld.sectorX or 0)) * 8.0
			local dy = ((a.homeworld.sectorY or 0) - (b.homeworld.sectorY or 0)) * 8.0
			local dz = ((a.homeworld.sectorZ or 0) - (b.homeworld.sectorZ or 0)) * 8.0
			local distLy = math.sqrt(dx * dx + dy * dy + dz * dz)
			local reach = (a.radius or 50) + (b.radius or 50) + 45.0
			local key = makeTruceKey(a.name, b.name)
			if distLy <= reach and not treatyMap[key] and rand:Number(0, 1) < 0.70 then
				setTreaty(a.name, b.name, rand:Integer(180, 360), "NON_AGGRESSION")
			end
		end
	end
end

local function raiseBorderTension(blocA, blocB, amount, dateStr)
	if not blocA or not blocB or blocA == blocB then return end
	if blocA == "Independent" or blocB == "Independent" then return end
	local key = makeTruceKey(blocA, blocB)
	local nextVal = math.min(100, (borderTension[key] or 0) + (amount or 20))
	borderTension[key] = nextVal

	if nextVal >= 75 and isTreatyActive(blocA, blocB) then
		treatyMap[key] = nil
		InterCast.AddArticle({
			id = "art_treaty_collapse_" .. key .. "_" .. tostring(math.floor(Game.time or 0)),
			category = "FRONTLINE",
			headline = string.format("TREATY COLLAPSE: BORDER ENCROACHMENT TRIGGERS %s vs %s MOBILIZATION", string.upper(blocA), string.upper(blocB)),
			system = blocA,
			date = dateStr or formatCurrentDate(),
			bureau = "InterCast Diplomatic Desk",
			summary = string.format("Repeated minor-faction border encroachment has shattered the standing Non-Aggression Treaty between %s and %s.", blocA, blocB),
			body = string.format("Following sustained proxy skirmishes and territorial encroachment along their shared frontier, diplomatic envoys from %s and %s have formally dissolved their Non-Aggression Pact. Fleet commands are mobilizing along primary border corridors.", blocA, blocB),
			urgent = true,
		})
	end
end

local function ensureGeoStats(factionName)
	if not factionName then return nil end
	local st = factionGeoStats[factionName]
	if not st then
		st = {
			gains = 0,
			losses = 0,
			threatScore = 0,
			isSplinter = false,
			parentFaction = nil,
			recentHistory = {},
		}
		factionGeoStats[factionName] = st
	end
	return st
end

local function pushGeoHistory(factionName, msg)
	local st = ensureGeoStats(factionName)
	if not st or not msg then return end
	table.insert(st.recentHistory, 1, msg)
	while #st.recentHistory > 6 do
		table.remove(st.recentHistory)
	end
end

local function deserializePath(p)
	if not p then return nil end
	if type(p) == "userdata" and p.SystemOnly then
		return p:SystemOnly()
	elseif type(p) == "table" and p.x ~= nil and p.y ~= nil and p.z ~= nil and p.i ~= nil then
		local ok, sp = pcall(SystemPath.New, p.x, p.y, p.z, p.i)
		if ok and sp then return sp end
	end
	return nil
end

local function ensureNeighborCache()
	if factionNeighborCache then return factionNeighborCache end
	factionNeighborCache = {}
	if not Game.GetFactions then return factionNeighborCache end

	local okF, rawFactions = pcall(Game.GetFactions)
	if not okF or not rawFactions then return factionNeighborCache end

	local valid = {}
	for _, f in ipairs(rawFactions) do
		if f and f.name and not isStatelessFaction(f.name) and f.hasHomeworld and f.homeworld then
			table.insert(valid, {
				name = f.name,
				sx = f.homeworld.sectorX or 0,
				sy = f.homeworld.sectorY or 0,
				sz = f.homeworld.sectorZ or 0,
			})
		end
	end

	for i, a in ipairs(valid) do
		local neighbors = {}
		for j, b in ipairs(valid) do
			if i ~= j then
				local dx = a.sx - b.sx
				local dy = a.sy - b.sy
				local dz = a.sz - b.sz
				local distLy = 8.0 * math.sqrt(dx * dx + dy * dy + dz * dz)
				table.insert(neighbors, { name = b.name, distLy = distLy })
			end
		end
		table.sort(neighbors, function(x, y) return x.distLy < y.distLy end)
		local top = {}
		for k = 1, math.min(3, #neighbors) do
			table.insert(top, neighbors[k])
		end
		factionNeighborCache[a.name] = top
	end

	return factionNeighborCache
end

local function resolveFactionSystems(factionName)
	if not factionName or isStatelessFaction(factionName) then return {} end
	if Game.IsFactionEliminated and Game.IsFactionEliminated(factionName) then
		factionSystemCache[factionName] = {}
		return {}
	end
	if factionSystemCache[factionName] ~= nil then
		return factionSystemCache[factionName]
	end

	local neighborsMap = ensureNeighborCache()
	if not Game.GetFaction then
		factionSystemCache[factionName] = {}
		return {}
	end

	local okF, faction = pcall(Game.GetFaction, factionName)
	if not okF or not faction or not faction.hasHomeworld or not faction.homeworld then
		factionSystemCache[factionName] = {}
		return {}
	end

	local homePath = faction.homeworld:SystemOnly()
	local okHome, homeSys = pcall(function() return homePath:GetStarSystem() end)
	if not okHome or not homeSys then
		factionSystemCache[factionName] = {}
		return {}
	end

	local nearbyPop = {}
	local searchRad = faction.isMajor and 28 or 24
	local okNear, resNear = pcall(function()
		return homeSys:GetNearbySystems(searchRad, function(s)
			return #s:GetStationPaths() > 0
		end)
	end)
	if okNear and resNear then
		nearbyPop = resNear
	end

	local owned = {}
	local foreign = {}
	local seenNames = {}

	local function classifySystem(s)
		if not s or not s.name or seenNames[s.name] then return end
		local stPaths = s:GetStationPaths()
		if not stPaths or #stPaths == 0 then return end
		seenNames[s.name] = true
		local sf = (s.faction and s.faction.name) or "Independent"
		if sf == factionName then
			table.insert(owned, s)
		elseif not isStatelessFaction(sf) then
			table.insert(foreign, { sys = s, factionName = sf })
		end
	end

	classifySystem(homeSys)
	for _, s in ipairs(nearbyPop) do
		classifySystem(s)
	end

	-- Also include conquered/overridden systems outside the 24 ly homeworld radius
	if Game.GetOverriddenSystemsForFaction then
		local okOv, ovPaths = pcall(Game.GetOverriddenSystemsForFaction, factionName)
		if okOv and ovPaths then
			for _, ovPath in ipairs(ovPaths) do
				local okSys, ovSys = pcall(function() return ovPath:GetStarSystem() end)
				if okSys and ovSys then
					classifySystem(ovSys)
					-- Sample immediate neighbors of distant conquered world for border detection
					local okSub, subNear = pcall(function()
						return ovSys:GetNearbySystems(18, function(ns)
							return #ns:GetStationPaths() > 0
						end)
					end)
					if okSub and subNear then
						for _, ns in ipairs(subNear) do
							classifySystem(ns)
						end
					end
				end
			end
		end
	end

	local topNeighbor = neighborsMap[factionName] and neighborsMap[factionName][1] and neighborsMap[factionName][1].name or nil
	local borderThreshold = math.max(8.0, (faction.radius or 24) * 0.45)

	local entries = {}
	for _, s in ipairs(owned) do
		local closestForeign = nil
		local closestForeignDist = math.huge
		for _, fEntry in ipairs(foreign) do
			local okD, d = pcall(function() return s:DistanceTo(fEntry.sys) end)
			if okD and d and d <= 18.0 and d < closestForeignDist then
				closestForeignDist = d
				closestForeign = fEntry.factionName
			end
		end

		local isBorder = (closestForeign ~= nil)
		local neighborFaction = closestForeign
		if not isBorder then
			local okHD, hd = pcall(function() return s:DistanceTo(homeSys) end)
			if okHD and hd and hd >= borderThreshold and topNeighbor then
				isBorder = true
				neighborFaction = topNeighbor
			end
		end

		local sysPath = s.path:SystemOnly()
		table.insert(entries, {
			name = s.name,
			path = sysPath,
			factionName = factionName,
			isBorder = isBorder,
			neighborFaction = neighborFaction or topNeighbor,
			lawlessness = s.lawlessness or 0.20,
			stationCount = #s:GetStationPaths(),
		})
	end

	factionSystemCache[factionName] = entries
	return entries
end

function MacroGalaxyEngine.GetFactionSystems(factionName)
	return resolveFactionSystems(factionName)
end

local function serializePath(sysPath)
	if not sysPath then return nil end
	return {
		x = sysPath.sectorX,
		y = sysPath.sectorY,
		z = sysPath.sectorZ,
		i = sysPath.systemIndex,
	}
end

local function chooseCrisisTypeForCandidate(cand, rand, preferFrontline)
	local isMajA, _, blocA = getFactionTierInfo(cand.factionName)
	local isMajB, _, blocB = getFactionTierInfo(cand.neighborFaction)
	local sameBloc = cand.neighborFaction and (blocA == blocB)
	local majorTreatyBlocked = isMajA and isMajB and cand.neighborFaction and isTreatyActive(cand.factionName, cand.neighborFaction)
	local truceBlocked = (cand.isBorder and cand.neighborFaction and isTruceActive(cand.factionName, cand.neighborFaction))
		or sameBloc
		or majorTreatyBlocked
	local piratesAllowed = (UniverseOptions.GetValue("pirateActivity") or 1.0) > 0.01
	local function pickNonPirate(fallback)
		return piratesAllowed and "PIRATE_RAID" or fallback
	end

	if preferFrontline then
		local roll = rand:Number(0, 1)
		if cand.isBorder and cand.neighborFaction and not truceBlocked then
			if roll < 0.50 then return "BLOCKADE"
			elseif roll < 0.75 then return pickNonPirate("INSURGENCY")
			else return "INSURGENCY" end
		elseif (cand.lawlessness or 0) >= 0.30 then
			if roll < 0.55 then return pickNonPirate("INSURGENCY")
			else return "INSURGENCY" end
		else
			if roll < 0.45 then return pickNonPirate("INSURGENCY")
			elseif roll < 0.75 then return "INSURGENCY"
			elseif cand.neighborFaction and not truceBlocked then return "BLOCKADE"
			else return pickNonPirate("INSURGENCY") end
		end
	end

	if cand.isBorder and cand.neighborFaction and not truceBlocked then
		local pool = {
			"BLOCKADE", "BLOCKADE", pickNonPirate("INSURGENCY"), "INSURGENCY",
			"TARIFF_WAR", "OUTBREAK", "FAMINE", "MINERAL_RUSH",
			"LABOR_STRIKE", "SUPPLY_GLUT", "ANTITRUST_PROBE", "INDUSTRIAL_DISASTER"
		}
		return pool[rand:Integer(1, #pool)]
	end

	if (cand.lawlessness or 0) >= 0.30 then
		local pool = {
			pickNonPirate("INSURGENCY"), pickNonPirate("OUTBREAK"), "INSURGENCY", "OUTBREAK",
			"FAMINE", "MINERAL_RUSH", "LABOR_STRIKE", "SUPPLY_GLUT",
			"ANTITRUST_PROBE", "INDUSTRIAL_DISASTER", "TARIFF_WAR"
		}
		return pool[rand:Integer(1, #pool)]
	end

	local fallbackPool = truceBlocked and {
		pickNonPirate("OUTBREAK"), "INSURGENCY", "OUTBREAK", "FAMINE",
		"MINERAL_RUSH", "LABOR_STRIKE", "SUPPLY_GLUT", "ANTITRUST_PROBE",
		"INDUSTRIAL_DISASTER", "TARIFF_WAR"
	} or ALL_CRISIS_TYPES
	local picked = fallbackPool[rand:Integer(1, #fallbackPool)]
	if picked == "PIRATE_RAID" and not piratesAllowed then
		return "OUTBREAK"
	end
	return picked
end

local function makeCampaignKey(factionName, opponentFaction, crisisType, sysName)
	if crisisType == "INSURGENCY" then
		return tostring(factionName or "") .. "::INSURGENCY::" .. tostring(sysName or "")
	end
	return tostring(factionName or "") .. "::" .. tostring(opponentFaction or "")
end

local function buildCampaignName(factionName, opponentFaction, crisisType, sysName)
	if crisisType == "INSURGENCY" and sysName then
		return string.format("%s Civil War (%s)", sysName, factionName)
	elseif crisisType == "BLOCKADE" or (opponentFaction and opponentFaction ~= "Pirate Cartel" and opponentFaction ~= "Separatist Insurgents") then
		return string.format("%s–%s Border Campaign", factionName, opponentFaction)
	elseif opponentFaction == "Pirate Cartel" then
		return string.format("%s Anti-Corsair Campaign", factionName)
	else
		return string.format("%s Frontier Pacification Campaign", factionName)
	end
end

local function isProtectedHomeworld(factionName, sysPath)
	if not sysPath then return false end
	if sysPath.sectorX == 0 and sysPath.sectorY == 0 and sysPath.sectorZ == 0 and sysPath.systemIndex == 0 then
		return true
	end
	if not Game.GetFaction then return false end
	local okF, fac = pcall(Game.GetFaction, factionName)
	if okF and fac and fac.hasHomeworld and fac.homeworld then
		local hw = fac.homeworld:SystemOnly()
		if hw.sectorX == sysPath.sectorX and hw.sectorY == sysPath.sectorY and hw.sectorZ == sysPath.sectorZ and hw.systemIndex == sysPath.systemIndex then
			return true
		end
	end
	return false
end

local function findContestedTargetForFaction(factionName, excludeHomeworld)
	local entries = resolveFactionSystems(factionName)
	if #entries == 0 then return nil end
	local candidates = {}
	for _, e in ipairs(entries) do
		if not (excludeHomeworld and isProtectedHomeworld(factionName, e.path)) then
			table.insert(candidates, e)
		end
	end
	if #candidates == 0 then return nil end
	for _, e in ipairs(candidates) do
		if e.isBorder then
			return e
		end
	end
	return candidates[1]
end

local function countActiveTerritorialWars()
	local n = 0
	for _, camp in ipairs(activeCampaigns) do
		if camp.territorialWar then
			n = n + 1
		end
	end
	return n
end

local function checkAndApplyFactionCollapse(losingFaction, victorFaction, now)
	if not losingFaction or isStatelessFaction(losingFaction) then return false end
	if collapsedFactions[losingFaction] then return false end
	invalidateFactionCache(losingFaction)
	local remaining = resolveFactionSystems(losingFaction)

	local homeworldLost = false
	if Game.GetFaction then
		local okF, fac = pcall(Game.GetFaction, losingFaction)
		if okF and fac and fac.hasHomeworld and fac.homeworld then
			local okSys, hwSys = pcall(function() return fac.homeworld:SystemOnly():GetStarSystem() end)
			if okSys and hwSys and hwSys.faction and hwSys.faction.name ~= losingFaction then
				homeworldLost = true
			end
		end
	end

	if #remaining > 0 and not homeworldLost then
		return false
	end

	collapsedFactions[losingFaction] = true
	if Game.EliminateFaction then
		pcall(Game.EliminateFaction, losingFaction)
	end
	if Game.RefreshGalaxyBorders then
		pcall(Game.RefreshGalaxyBorders)
	end
	invalidateFactionCache(losingFaction)
	if victorFaction then
		invalidateFactionCache(victorFaction)
	end

	local fr = getFactionRoles()
	if fr and fr.DissolveEnlistmentForCollapsedFaction then
		pcall(fr.DissolveEnlistmentForCollapsedFaction, losingFaction)
	end

	pushGeoHistory(losingFaction, "Faction government collapsed.")
	if victorFaction then
		pushGeoHistory(victorFaction, string.format("Absorbed collapsed territory of %s.", losingFaction))
	end

	InterCast.AddArticle({
		id = "art_collapse_" .. losingFaction .. "_" .. tostring(math.floor(now)),
		category = "POLITICS",
		headline = string.format("HISTORIC COLLAPSE: %s DISSOLVES FOLLOWING TERRITORIAL DEFEAT", string.upper(losingFaction)),
		system = losingFaction,
		date = formatCurrentDate(),
		bureau = "InterCast Galactic Geopolitics Desk",
		summary = string.format("%s has ceased to function as an interstellar power%s.",
			losingFaction, victorFaction and (" following decisive pressure from " .. victorFaction) or ""),
		body = string.format("With its last core worlds lost or overrun, the central administration of %s has formally collapsed. Remaining outer outposts have reverted to independent governance, and galactic star charts have been redrawn.",
			losingFaction),
		urgent = true,
	})
	return true
end

local function buildSplinterName(sysName, rand)
	local patterns = {
		"Free " .. sysName .. " Coalition",
		"New " .. sysName .. " Republic",
		sysName .. " Separatist Pact",
		sysName .. " Sovereign League",
	}
	for _, candidate in ipairs(patterns) do
		local exists = false
		if Game.GetFaction then
			local okF, f = pcall(Game.GetFaction, candidate)
			if okF and f then exists = true end
		end
		if not exists then
			return candidate
		end
	end
	return sysName .. " Vanguard (" .. tostring(rand:Integer(10, 99)) .. ")"
end

local function hsvToRgb(h, s, v)
	local i = math.floor(h * 6)
	local f = h * 6 - i
	local p = v * (1 - s)
	local q = v * (1 - f * s)
	local t = v * (1 - (1 - f) * s)
	local mod = i % 6
	if mod == 0 then return v, t, p
	elseif mod == 1 then return q, v, p
	elseif mod == 2 then return p, v, t
	elseif mod == 3 then return p, q, v
	elseif mod == 4 then return t, p, v
	else return v, p, q end
end

local function concludeCampaign(camp)
	if not camp then return end
	local score = camp.warScore or 50.0
	local now = Game.time or 0
	local isExhaustion = (camp.exhaustionTruce == true)
	local outcome, piracyDeltaPct, tradeBonusPct, patrolIntensity
	if isExhaustion then
		outcome = "ARMISTICE"
		piracyDeltaPct = 0.0
		tradeBonusPct = 0.0
		patrolIntensity = "NORMAL"
	elseif score >= 60.0 then
		outcome = "VICTORY"
		piracyDeltaPct = -4.0
		tradeBonusPct = 8.0
		patrolIntensity = "HIGH"
	elseif score < 40.0 then
		outcome = "DEFEAT"
		piracyDeltaPct = 4.0
		tradeBonusPct = -5.0
		patrolIntensity = "STRAINED"
	else
		outcome = "ARMISTICE"
		piracyDeltaPct = 0.0
		tradeBonusPct = 0.0
		patrolIntensity = "NORMAL"
	end

	campaignOutcomes[camp.factionName] = {
		outcome = outcome,
		campaignName = camp.name,
		opponentFaction = camp.opponentFaction,
		expiresAt = now + 30 * SECONDS_PER_DAY,
		piracyDeltaPct = piracyDeltaPct,
		tradeBonusPct = tradeBonusPct,
		patrolIntensity = patrolIntensity,
	}

	local geoNote = ""
	local allowGeoShift = (UniverseOptions.GetValue("geopoliticsScale") or 1.0) > 0.001 or (camp.playerContributions or 0) > 0

	-- Phase J3: Territorial Border Conquest
	if allowGeoShift and camp.territorialWar and not isExhaustion and Game.SetSystemFaction then
		local victor, loser, targetName, targetPath = nil, nil, nil, nil
		if score <= 25.0 and camp.contestedSystem and camp.contestedSystemPath then
			local sp = deserializePath(camp.contestedSystemPath)
			local defCount = #resolveFactionSystems(camp.factionName)
			if sp and (not isProtectedHomeworld(camp.factionName, sp) or defCount <= 1 or score <= 15.0) then
				victor = camp.opponentFaction
				loser = camp.factionName
				targetName = camp.contestedSystem
				targetPath = sp
			end
		elseif score >= 75.0 and camp.counterTargetSystem and camp.counterTargetSystemPath then
			local sp = deserializePath(camp.counterTargetSystemPath)
			local oppCount = #resolveFactionSystems(camp.opponentFaction)
			if sp and (not isProtectedHomeworld(camp.opponentFaction, sp) or oppCount <= 1 or score >= 85.0) then
				victor = camp.factionName
				loser = camp.opponentFaction
				targetName = camp.counterTargetSystem
				targetPath = sp
			end
		end

		if victor and loser and targetPath and not isStatelessFaction(victor) then
			local okSet = pcall(Game.SetSystemFaction, targetPath, victor)
			if okSet then
				if Game.AdjustFactionRadius then
					pcall(Game.AdjustFactionRadius, victor, 1.2)
					pcall(Game.AdjustFactionRadius, loser, -1.2)
				end
				if Game.RefreshGalaxyBorders then
					pcall(Game.RefreshGalaxyBorders)
				end
				invalidateFactionCache(victor)
				invalidateFactionCache(loser)

				local vStats = ensureGeoStats(victor)
				local lStats = ensureGeoStats(loser)
				if vStats then
					vStats.gains = vStats.gains + 1
					vStats.threatScore = vStats.threatScore + 10
				end
				if lStats then
					lStats.losses = lStats.losses + 1
				end
				pushGeoHistory(victor, string.format("Annexed %s from %s.", targetName, loser))
				pushGeoHistory(loser, string.format("Ceded %s to %s.", targetName, victor))

				geoNote = string.format(" TERRITORIAL SHIFT: %s formally annexed %s from %s; galactic borders redrawn.",
					victor, targetName, loser)

				checkAndApplyFactionCollapse(loser, victor, now)
			end
		end

		setTruce(camp.factionName, camp.opponentFaction, 90)
	elseif camp.territorialWar and isExhaustion then
		setTruce(camp.factionName, camp.opponentFaction, 90)
	end
	if camp.territorialWar and camp.opponentFaction and not isStatelessFaction(camp.opponentFaction) then
		local isMajA, _, blocA = getFactionTierInfo(camp.factionName)
		local isMajB, _, blocB = getFactionTierInfo(camp.opponentFaction)
		if isMajA and isMajB then
			setTreaty(camp.factionName, camp.opponentFaction, 210, "ARMISTICE")
			borderTension[makeTruceKey(blocA, blocB)] = 0
		elseif blocA ~= blocB then
			raiseBorderTension(blocA, blocB, 25, formatCurrentDate())
		end
	end

	-- Phase J3: Civil War Secession or Dynamic Splinter Faction
	if allowGeoShift and camp.isCivilWar and not isExhaustion and score <= 25.0 and camp.contestedSystem and camp.contestedSystemPath then
		local sp = deserializePath(camp.contestedSystemPath)
		if sp and not (sp.sectorX == 0 and sp.sectorY == 0 and sp.sectorZ == 0 and sp.systemIndex == 0) then
			local rand = Rand.New(math.floor(now) + string.len(camp.contestedSystem) * 41)
			local splinterProb = UniverseOptions.GetValue("splinterChance") or 0.55
			local spawnSplinter = Game.CreateDynamicFaction and (rand:Number(0, 1) < splinterProb)
			local createdSplinter = nil
			if spawnSplinter then
				local splinterName = buildSplinterName(camp.contestedSystem, rand)
				local r, g, b = hsvToRgb(rand:Number(0.05, 0.95), 0.72, 0.92)
				local govChoices = { "CISLIBDEM", "SOCDEM", "MILDICT1", "PLUTOCRATIC", "COMMUNIST" }
				local govPick = govChoices[rand:Integer(1, #govChoices)]
				local okCreate, fac = pcall(Game.CreateDynamicFaction, {
					name = splinterName,
					homeworld = sp,
					colour = { r, g, b },
					radius = 3.5,
					govType = govPick,
					militaryName = splinterName .. " Defense Force",
					policeName = splinterName .. " Security",
				})
				if okCreate and fac then
					createdSplinter = splinterName
					if Game.AdjustFactionRadius then
						pcall(Game.AdjustFactionRadius, camp.factionName, -0.8)
					end
					if Game.RefreshGalaxyBorders then
						pcall(Game.RefreshGalaxyBorders)
					end
					invalidateFactionCache(camp.factionName)
					invalidateFactionCache(splinterName)
					local sStats = ensureGeoStats(splinterName)
					if sStats then
						sStats.isSplinter = true
						sStats.parentFaction = camp.factionName
					end
					local pStats = ensureGeoStats(camp.factionName)
					if pStats then
						pStats.losses = pStats.losses + 1
					end
					pushGeoHistory(splinterName, string.format("Declared independence from %s.", camp.factionName))
					pushGeoHistory(camp.factionName, string.format("Lost %s to splinter state %s.", camp.contestedSystem, splinterName))
					geoNote = string.format(" NEW FACTION FORMED: %s declared sovereignty over %s!", splinterName, camp.contestedSystem)
				end
			end

			if not createdSplinter and Game.SetSystemFaction then
				pcall(Game.SetSystemFaction, sp, "Independent")
				if Game.RefreshGalaxyBorders then
					pcall(Game.RefreshGalaxyBorders)
				end
				invalidateFactionCache(camp.factionName)
				local pStats = ensureGeoStats(camp.factionName)
				if pStats then
					pStats.losses = pStats.losses + 1
				end
				pushGeoHistory(camp.factionName, string.format("%s seceded to Independent space.", camp.contestedSystem))
				geoNote = string.format(" SECESSION: %s broke away from %s and declared Independent governance.", camp.contestedSystem, camp.factionName)
			end

			checkAndApplyFactionCollapse(camp.factionName, createdSplinter, now)
		end
	end

	local headline, summary, body
	if isExhaustion then
		headline = string.format("EXHAUSTION ARMISTICE: %s ENDS IN STALEMATE", string.upper(camp.name))
		summary = string.format("%s and %s signed a 90-day exhaustion ceasefire (War Score %.0f%%).",
			camp.factionName, camp.opponentFaction, score)
		body = string.format("With both sides at 100%% war exhaustion across %s, %s and %s agreed to a mandatory 90-day armistice along existing borders.",
			table.concat(camp.systems or {}, ", "), camp.factionName, camp.opponentFaction)
	elseif outcome == "VICTORY" then
		headline = string.format("CAMPAIGN VICTORY: %s SECURES %s", string.upper(camp.factionName), string.upper(camp.name))
		summary = string.format("%s forces prevailed against %s (War Score %.0f%%).%s",
			camp.factionName, camp.opponentFaction, score, geoNote)
		body = string.format("Following decisive theater operations across %s, %s Naval Command announced strategic victory in the %s.%s",
			table.concat(camp.systems or {}, ", "), camp.factionName, camp.name, geoNote)
	elseif outcome == "DEFEAT" then
		headline = string.format("CAMPAIGN SETBACK: %s REGROUPS AFTER %s", string.upper(camp.factionName), string.upper(camp.name))
		summary = string.format("%s suffered strategic setbacks against %s (War Score %.0f%%).%s",
			camp.factionName, camp.opponentFaction, score, geoNote)
		body = string.format("Hostile pressure across %s forced %s squadrons to concede theater initiative at the conclusion of the %s.%s",
			table.concat(camp.systems or {}, ", "), camp.factionName, camp.name, geoNote)
	else
		headline = string.format("THEATER ARMISTICE: %s CONCLUDES IN STALEMATE", string.upper(camp.name))
		summary = string.format("%s and %s signed an interim theater armistice (War Score %.0f%%). Patrol posture normalized.",
			camp.factionName, camp.opponentFaction, score)
		body = string.format("Sustained engagements across %s ended in a negotiated ceasefire between %s and %s forces. Regional shipping and defense patrols are returning to baseline readiness.",
			table.concat(camp.systems or {}, ", "), camp.factionName, camp.opponentFaction)
	end

	InterCast.AddArticle({
		id = "art_" .. tostring(camp.id) .. "_end_" .. tostring(math.floor(now)),
		category = "FRONTLINE",
		headline = headline,
		system = (camp.systems and camp.systems[1]) or camp.factionName,
		date = formatCurrentDate(),
		bureau = string.format("InterCast %s Defense Desk", camp.factionName),
		summary = summary,
		body = body,
		urgent = (outcome ~= "ARMISTICE" or geoNote ~= ""),
	})
end

local function syncCampaignsFromCrises()
	local groups = {}
	for _, c in ipairs(activeCrises) do
		if c.category == "FRONTLINE" and c.factionName and not isStatelessFaction(c.factionName) and c.opponentFaction then
			local key = makeCampaignKey(c.factionName, c.opponentFaction, c.type, c.system)
			local grp = groups[key]
			if not grp then
				grp = {
					key = key,
					factionName = c.factionName,
					opponentFaction = c.opponentFaction,
					firstCrisis = c,
					isCivilWar = (c.type == "INSURGENCY"),
					contestedSystem = c.system,
					contestedSystemPath = c.systemPath,
					systems = {},
					systemSet = {},
					crisisIds = {},
					isBorder = false,
				}
				groups[key] = grp
			end
			if c.system and not grp.systemSet[c.system] then
				grp.systemSet[c.system] = true
				table.insert(grp.systems, c.system)
			end
			if c.id then
				table.insert(grp.crisisIds, c.id)
			end
			if c.isBorder then
				grp.isBorder = true
			end
		end
	end

	local existingByKey = {}
	local keptCampaigns = {}
	for _, camp in ipairs(activeCampaigns) do
		local grp = groups[camp.key]
		local score = camp.warScore or 50.0
		if grp and (not camp.exhaustionTruce) and score > 0.0 and score < 100.0 then
			camp.systems = grp.systems
			camp.crisisIds = grp.crisisIds
			camp.isBorder = grp.isBorder
			existingByKey[camp.key] = camp
			table.insert(keptCampaigns, camp)
		else
			concludeCampaign(camp)
		end
	end
	activeCampaigns = keptCampaigns

	for key, grp in pairs(groups) do
		if not existingByKey[key] then
			local firstType = grp.firstCrisis and grp.firstCrisis.type
			local realOpponent = grp.opponentFaction
				and grp.opponentFaction ~= "Pirate Cartel"
				and grp.opponentFaction ~= "Separatist Insurgents"
				and grp.opponentFaction ~= "Rival Naval Task Force"
				and not isStatelessFaction(grp.opponentFaction)
			local isTerritorial = (firstType == "BLOCKADE") and realOpponent
				and (countActiveTerritorialWars() < getMaxTerritorialWars())
				and (not isTruceActive(grp.factionName, grp.opponentFaction))

			local counterTarget = isTerritorial and findContestedTargetForFaction(grp.opponentFaction, true) or nil

			table.insert(activeCampaigns, {
				id = "camp_" .. tostring(math.floor(Game.time or 0)) .. "_" .. grp.factionName .. "_" .. tostring(grp.opponentFaction),
				key = key,
				name = buildCampaignName(grp.factionName, grp.opponentFaction, firstType, grp.contestedSystem),
				factionName = grp.factionName,
				opponentFaction = grp.opponentFaction,
				warScore = 50.0,
				defenderExhaustion = 0.0,
				attackerExhaustion = 0.0,
				exhaustionTruce = false,
				territorialWar = isTerritorial,
				isCivilWar = grp.isCivilWar == true,
				contestedSystem = grp.contestedSystem,
				contestedSystemPath = grp.contestedSystemPath,
				counterTargetSystem = counterTarget and counterTarget.name or nil,
				counterTargetSystemPath = counterTarget and serializePath(counterTarget.path) or nil,
				systems = grp.systems,
				crisisIds = grp.crisisIds,
				isBorder = grp.isBorder,
				startedAt = Game.time or 0,
				daysActive = 0,
				playerContributions = 0,
				status = "ACTIVE",
			})
		end
	end
end

local function createCrisisFromCandidate(cand, chosenType, rand)
	local def = CRISIS_DEFINITIONS[chosenType]
	if not def or not cand or not cand.name then return nil end

	local stage1 = def.stages[1]
	local dateStr = formatCurrentDate()
	local isFrontline = (def.category == "FRONTLINE")
	local conflictReason = CONFLICT_REASON_MAP[chosenType] or "POLITICAL"

	local opponentFaction = nil
	if chosenType == "BLOCKADE" then
		opponentFaction = cand.neighborFaction or "Rival Naval Task Force"
	elseif chosenType == "PIRATE_RAID" then
		opponentFaction = "Pirate Cartel"
	elseif chosenType == "INSURGENCY" then
		opponentFaction = "Separatist Insurgents"
	end

	local summary = formatSystemText(stage1.summary, cand.name)
	local body = formatSystemText(stage1.body, cand.name)
	if chosenType == "BLOCKADE" and opponentFaction and cand.factionName then
		summary = summary .. string.format(" Belligerents: %s vs. %s.", cand.factionName, opponentFaction)
		body = body .. string.format(" Strategic command identifies %s naval elements contesting %s jurisdiction.", opponentFaction, cand.factionName)
	end

	local progressRate = isFrontline and rand:Number(1.6, 3.2) or rand:Number(3.0, 6.0)

	local crisis = {
		id = "crisis_" .. tostring(math.floor(Game.time or 0)) .. "_" .. cand.name,
		system = cand.name,
		systemPath = serializePath(cand.path),
		factionName = cand.factionName,
		opponentFaction = opponentFaction,
		conflictReason = conflictReason,
		isBorder = cand.isBorder == true,
		category = def.category,
		type = chosenType,
		severity = 1,
		progress = 0.0,
		progressRate = progressRate,
		headline = formatSystemText(stage1.headline, string.upper(cand.name)),
		summary = summary,
		body = body,
		urgent = stage1.urgent or false,
		daysActive = 0,
	}

	table.insert(activeCrises, crisis)

	if chosenType == "BLOCKADE" and cand.factionName and cand.neighborFaction
		and not isStatelessFaction(cand.factionName) and not isStatelessFaction(cand.neighborFaction) then
		local fr = getFactionRoles()
		if fr and fr.RecordFactionConflict then
			pcall(fr.RecordFactionConflict, cand.factionName, cand.neighborFaction)
		end
	end

	-- Publish launch article in InterCast
	InterCast.AddArticle({
		id = "art_" .. crisis.id,
		category = crisis.category,
		headline = crisis.headline,
		system = crisis.system,
		systemPath = cand.path,
		date = dateStr,
		bureau = string.format("InterCast %s Bureau", crisis.system),
		summary = crisis.summary,
		body = crisis.body,
		urgent = crisis.urgent,
		effects = buildCrisisArticleEffects(crisis),
	})

	syncCampaignsFromCrises()

	return crisis
end

local function buildUsedSystemsMap()
	local used = {}
	for _, c in ipairs(activeCrises) do
		if c.system then
			used[string.lower(c.system)] = true
		end
	end
	return used
end

local function seedEmergentCrisis(preferredSystem, opts)
	opts = opts or {}
	local usedSystems = buildUsedSystemsMap()
	local seed = math.floor(Game.time or 98765) + (#activeCrises * 31) + (opts.seedSalt or 0)
	local rand = Rand.New(seed)

	-- Mode 1: Targeted faction seeding (e.g. enlisted faction or current system faction)
	if opts.factionName and not isStatelessFaction(opts.factionName) then
		local entries = resolveFactionSystems(opts.factionName)
		local eligible = {}
		local borderEligible = {}
		for _, e in ipairs(entries) do
			if not usedSystems[string.lower(e.name)] then
				table.insert(eligible, e)
				if e.isBorder then
					table.insert(borderEligible, e)
				end
			end
		end
		if #eligible == 0 then return nil end
		local pool = (opts.preferFrontline and #borderEligible > 0) and borderEligible or eligible
		local cand = pool[rand:Integer(1, #pool)]
		local chosenType = opts.forcedType or chooseCrisisTypeForCandidate(cand, rand, opts.preferFrontline)
		return createCrisisFromCandidate(cand, chosenType, rand)
	end

	-- Mode 2: Galaxy-wide seeding across populated factions (bounded lazy cache warm-up)
	local candidates = {}
	if Game.GetFactions then
		local okF, rawFactions = pcall(Game.GetFactions)
		if okF and rawFactions and #rawFactions > 0 then
			local allNames = {}
			for _, f in ipairs(rawFactions) do
				if f and f.name and not isStatelessFaction(f.name) and f.hasHomeworld then
					table.insert(allNames, f.name)
				end
			end

			-- Always keep current system's faction warmed if applicable
			if Game.system and Game.system.faction and Game.system.faction.name then
				resolveFactionSystems(Game.system.faction.name)
			end

			-- Lazily resolve up to 2 uncached random factions per call so CPU stays tiny
			if #allNames > 0 then
				local resolvedNew = 0
				for _ = 1, math.min(6, #allNames) do
					if resolvedNew >= 2 then break end
					local pickName = allNames[rand:Integer(1, #allNames)]
					if factionSystemCache[pickName] == nil then
						resolveFactionSystems(pickName)
						resolvedNew = resolvedNew + 1
					end
				end
			end

			-- Count active crises per faction to spread conflicts around the galaxy
			local factionCrisisCount = {}
			for _, c in ipairs(activeCrises) do
				if c.factionName then
					factionCrisisCount[c.factionName] = (factionCrisisCount[c.factionName] or 0) + 1
				end
			end

			local lowLoadCandidates = {}
			for fname, entries in pairs(factionSystemCache) do
				local cnt = factionCrisisCount[fname] or 0
				for _, e in ipairs(entries) do
					if not usedSystems[string.lower(e.name)] then
						if preferredSystem and string.lower(e.name) == string.lower(preferredSystem) then
							local chosenType = opts.forcedType or chooseCrisisTypeForCandidate(e, rand, opts.preferFrontline)
							return createCrisisFromCandidate(e, chosenType, rand)
						end
						table.insert(candidates, e)
						if cnt < 2 then
							table.insert(lowLoadCandidates, e)
						end
					end
				end
			end

			if #lowLoadCandidates > 0 then
				candidates = lowLoadCandidates
			end
		end
	end

	if #candidates > 0 then
		local cand = candidates[rand:Integer(1, #candidates)]
		local chosenType = opts.forcedType or chooseCrisisTypeForCandidate(cand, rand, opts.preferFrontline)
		return createCrisisFromCandidate(cand, chosenType, rand)
	end

	-- Fallback to REGIONAL_SYSTEMS if galaxy factions unavailable
	local eligible = {}
	for _, sys in ipairs(REGIONAL_SYSTEMS) do
		if not usedSystems[string.lower(sys)] then
			table.insert(eligible, sys)
		end
	end
	if #eligible == 0 then return nil end

	local targetSys = preferredSystem or eligible[rand:Integer(1, #eligible)]
	local chosenType = opts.forcedType or ALL_CRISIS_TYPES[rand:Integer(1, #ALL_CRISIS_TYPES)]
	local curFaction = nil
	if Game.system and Game.system.name and string.lower(Game.system.name) == string.lower(targetSys) then
		curFaction = Game.system.faction and Game.system.faction.name or nil
	end
	return createCrisisFromCandidate({
		name = targetSys,
		path = nil,
		factionName = curFaction,
		isBorder = false,
		neighborFaction = nil,
		lawlessness = 0.25,
	}, chosenType, rand)
end

function MacroGalaxyEngine.EnsureEnlistedFactionPresence(factionName)
	local targetFaction = factionName or getEnlistedFactionName()
	if not targetFaction or isStatelessFaction(targetFaction) then
		return 0
	end

	local entries = resolveFactionSystems(targetFaction)
	if #entries == 0 then return 0 end

	local totalCount = 0
	local frontlineCount = 0
	for _, c in ipairs(activeCrises) do
		local cFaction = c.factionName
		if cFaction == targetFaction then
			totalCount = totalCount + 1
			if c.category == "FRONTLINE" then
				frontlineCount = frontlineCount + 1
			end
		end
	end

	local seeded = 0
	local salt = 1
	while frontlineCount < 1 do
		local c = seedEmergentCrisis(nil, {
			factionName = targetFaction,
			preferFrontline = true,
			seedSalt = salt,
		})
		if not c then break end
		seeded = seeded + 1
		totalCount = totalCount + 1
		if c.category == "FRONTLINE" then
			frontlineCount = frontlineCount + 1
		end
		salt = salt + 17
		if salt > 100 then break end
	end

	local desiredMin = math.min(2, #entries)
	while totalCount < desiredMin do
		local c = seedEmergentCrisis(nil, {
			factionName = targetFaction,
			preferFrontline = false,
			seedSalt = salt,
		})
		if not c then break end
		seeded = seeded + 1
		totalCount = totalCount + 1
		salt = salt + 17
		if salt > 100 then break end
	end

	return seeded
end

local function maintainGalaxyCrises(maxSeed)
	MacroGalaxyEngine.EnsureEnlistedFactionPresence()
	local target = getTargetGalaxyCrises()
	local seeded = 0
	local limit = maxSeed or target
	while #activeCrises < target and seeded < limit do
		local newC = seedEmergentCrisis()
		if not newC then break end
		seeded = seeded + 1
	end
end

function MacroGalaxyEngine.GetActiveCrises()
	return activeCrises
end

function MacroGalaxyEngine.GetActiveCampaigns(factionFilter)
	local out = {}
	for _, camp in ipairs(activeCampaigns) do
		if not factionFilter or camp.factionName == factionFilter then
			table.insert(out, camp)
		end
	end
	return out
end

function MacroGalaxyEngine.GetCampaignForSystem(systemName)
	if not systemName or systemName == "" then return nil end
	local lower = string.lower(systemName)
	for _, camp in ipairs(activeCampaigns) do
		for _, sysName in ipairs(camp.systems or {}) do
			if string.lower(sysName) == lower then
				return camp
			end
		end
	end
	return nil
end

function MacroGalaxyEngine.GetRegionalCampaignModifier(factionName)
	if not factionName then return nil end
	local entry = campaignOutcomes[factionName]
	if not entry then return nil end
	if entry.expiresAt and (Game.time or 0) > entry.expiresAt then
		campaignOutcomes[factionName] = nil
		return nil
	end
	return entry
end

function MacroGalaxyEngine.GetFactionGeopolitics(factionName)
	if not factionName then return nil end
	local st = factionGeoStats[factionName]
	local sysList = resolveFactionSystems(factionName)
	local sysCount = #sysList
	local now = Game.time or 0

	local truces = {}
	for key, exp in pairs(truceMap) do
		if exp > now then
			local a, b = key:match("^(.-)::(.-)$")
			if a == factionName and b then
				table.insert(truces, { faction = b, daysLeft = math.max(1, math.ceil((exp - now) / SECONDS_PER_DAY)) })
			elseif b == factionName and a then
				table.insert(truces, { faction = a, daysLeft = math.max(1, math.ceil((exp - now) / SECONDS_PER_DAY)) })
			end
		end
	end

	local inWar = false
	for _, camp in ipairs(activeCampaigns) do
		if camp.factionName == factionName or camp.opponentFaction == factionName then
			inWar = true
			break
		end
	end

	local status = "Stable"
	if collapsedFactions[factionName] or (Game.IsFactionEliminated and Game.IsFactionEliminated(factionName)) then
		status = "Collapsed"
	elseif st and st.isSplinter then
		status = inWar and "Emergent Splinter (At War)" or "Emergent Splinter"
	elseif sysCount > 14 then
		status = inWar and "Overextended (At War)" or "Overextended"
	elseif inWar then
		status = "Contested"
	elseif st and (st.gains or 0) > (st.losses or 0) then
		status = "Expanding"
	elseif st and (st.losses or 0) > (st.gains or 0) then
		status = "Strained"
	end

	local isMaj, parentFac = getFactionTierInfo(factionName)
	local treaties = {}
	for key, tr in pairs(treatyMap) do
		if tr and (not tr.expires or tr.expires > now) then
			local a, b = key:match("^(.-)::(.-)$")
			local days = tr.expires and math.max(1, math.ceil((tr.expires - now) / SECONDS_PER_DAY)) or 999
			if a == factionName and b then
				table.insert(treaties, { faction = b, daysLeft = days, kind = tr.kind or "NON_AGGRESSION" })
			elseif b == factionName and a then
				table.insert(treaties, { faction = a, daysLeft = days, kind = tr.kind or "NON_AGGRESSION" })
			end
		end
	end

	local tensions = {}
	for key, val in pairs(borderTension) do
		if val and val >= 25 then
			local a, b = key:match("^(.-)::(.-)$")
			if a == factionName and b then
				table.insert(tensions, { faction = b, tension = val })
			elseif b == factionName and a then
				table.insert(tensions, { faction = a, tension = val })
			end
		end
	end

	return {
		status = status,
		systemCount = sysCount,
		gains = st and st.gains or 0,
		losses = st and st.losses or 0,
		threatScore = st and st.threatScore or 0,
		isSplinter = st and st.isSplinter or false,
		isMajor = isMaj,
		parentFaction = parentFac or (st and st.parentFaction) or nil,
		truces = truces,
		treaties = treaties,
		borderTensions = tensions,
		recentHistory = st and st.recentHistory or {},
	}
end

function MacroGalaxyEngine.GetCrisisForSystem(sysName)
	if not sysName then return nil end
	local lower = string.lower(sysName)
	for _, c in ipairs(activeCrises) do
		if string.lower(c.system) == lower then
			return c
		end
	end
	return nil
end

local function computeFactionMilitaryPower(factionName, sysCount)
	local basePower = 1.0 + 0.52 * math.log(math.max(1, sysCount))
	local coreBonus = UniverseOptions.GetValue("coreResilience") and (CORE_RESILIENT_FACTIONS[factionName] or 0.0) or 0.0
	return basePower + coreBonus
end

local function buildFactionPressureTable()
	local pressure = {}
	local function ensure(fn)
		if not fn then return nil end
		local p = pressure[fn]
		if not p then
			p = {
				borderFronts = 0,
				civilFronts = 0,
				pirateIncursions = 0,
				domesticCrises = 0,
			}
			pressure[fn] = p
		end
		return p
	end

	for _, camp in ipairs(activeCampaigns) do
		if camp.territorialWar then
			local pf = ensure(camp.factionName)
			if pf then pf.borderFronts = pf.borderFronts + 1 end
			if camp.opponentFaction and not isStatelessFaction(camp.opponentFaction) then
				local po = ensure(camp.opponentFaction)
				if po then po.borderFronts = po.borderFronts + 1 end
			end
		elseif camp.isCivilWar then
			local pf = ensure(camp.factionName)
			if pf then pf.civilFronts = pf.civilFronts + 1 end
		end
	end

	for _, cr in ipairs(activeCrises) do
		local pf = ensure(cr.factionName)
		if pf then
			if cr.type == "PIRATE_RAID" then
				pf.pirateIncursions = pf.pirateIncursions + 1
			elseif cr.type == "OUTBREAK" or cr.type == "FAMINE"
				or cr.type == "LABOR_STRIKE" or cr.type == "INDUSTRIAL_DISASTER" then
				pf.domesticCrises = pf.domesticCrises + 1
			end
		end
	end

	return pressure
end

local function computeEffectivePower(factionName, sysCount, camp, pressureTbl)
	local basePower = computeFactionMilitaryPower(factionName, sysCount)
	local p = pressureTbl[factionName]
	if not p then
		return basePower, 0, 0
	end

	local extraBorder = math.max(0, (p.borderFronts or 0) - (camp.territorialWar and 1 or 0))
	local extraCivil = math.max(0, (p.civilFronts or 0) - ((camp.isCivilWar and camp.factionName == factionName) and 1 or 0))
	local isThisPirateCamp = (camp.opponentFaction == "Pirate Cartel" and camp.factionName == factionName)
	local pirates = math.max(0, (p.pirateIncursions or 0) - (isThisPirateCamp and 1 or 0))
	local domestic = math.min(3, p.domesticCrises or 0)

	local rawPenalty = extraBorder * 0.55 + extraCivil * 0.35 + pirates * 0.30 + domestic * 0.10
	local overstretchMult = 1.0 + math.min(0.65, math.max(0.0, (sysCount - 15) * 0.008))
	local effPower = math.max(0.45, basePower - rawPenalty * overstretchMult)
	return effPower, extraBorder + extraCivil, pirates
end

local function tryAdvanceFrontierExpansion(deltaDays, geoScale, pressureTbl, now, dateStr)
	local frontPace = UniverseOptions.GetValue("frontierExpansion") or 1.0
	if frontPace <= 0.001 or geoScale <= 0.001 then return end
	if not Game.GetFactions or not Game.AdjustFactionRadius then return end

	frontierExpansionAccum = frontierExpansionAccum + deltaDays * frontPace
	if frontierExpansionAccum < 90.0 then return end

	local okF, rawFactions = pcall(Game.GetFactions)
	if not okF or type(rawFactions) ~= "table" or #rawFactions == 0 then return end

	local enclave = UniverseOptions.GetDistantEnclave()
	local enclaveName = enclave and enclave.name or nil

	local candidates = {}
	for _, f in ipairs(rawFactions) do
		if f and f.name and not isStatelessFaction(f.name) and f.hasHomeworld and f.homeworld then
			local rad = f.radius or 0
			local p = pressureTbl[f.name]
			local atWar = p and ((p.borderFronts or 0) > 0 or (p.civilFronts or 0) > 0)
			local isCore = CORE_RESILIENT_FACTIONS[f.name] ~= nil
			if not atWar and not isCore and not f.isMajor and rad > 0 and rad < 26.0 then
				local hw = f.homeworld
				local distLy = math.sqrt((hw.sectorX or 0)^2 + (hw.sectorY or 0)^2 + (hw.sectorZ or 0)^2) * 8.0
				local isEnclave = (enclaveName ~= nil and f.name == enclaveName)
				local hasParent = (f.parentFaction ~= nil and f.parentFaction ~= "")
				if isEnclave or hasParent or distLy >= 30.0 then
					table.insert(candidates, {
						name = f.name,
						isEnclave = isEnclave,
						radius = rad,
					})
				end
			end
		end
	end

	while frontierExpansionAccum >= 90.0 do
		frontierExpansionAccum = frontierExpansionAccum - 90.0
		if #candidates > 0 then
			local rand = Rand.New(math.floor(now) + math.floor(frontierExpansionAccum * 100) + 409)
			local picked = nil
			-- Prefer the Distant Frontier Enclave periodically if present
			if enclaveName and rand:Number(0, 1) < 0.35 then
				for _, c in ipairs(candidates) do
					if c.isEnclave and c.radius < 28.0 then
						picked = c
						break
					end
				end
			end
			if not picked then
				picked = candidates[rand:Integer(1, #candidates)]
			end
			if picked and picked.radius < 28.0 then
				local okAdj = pcall(Game.AdjustFactionRadius, picked.name, 0.45)
				if okAdj then
					picked.radius = picked.radius + 0.45
					if Game.RefreshGalaxyBorders then
						pcall(Game.RefreshGalaxyBorders)
					end
					invalidateFactionCache(picked.name)
					pushGeoHistory(picked.name, "Expanded frontier claims into deep space.")
					InterCast.AddArticle({
						id = "art_frontier_" .. picked.name .. "_" .. tostring(math.floor(now)),
						category = "POLITICS",
						headline = string.format("FRONTIER SURVEY: %s EXTENDS OUTER COLONIAL CLAIMS", string.upper(picked.name)),
						system = picked.name,
						date = dateStr,
						bureau = "InterCast Frontier Cartography Desk",
						summary = string.format("%s survey charters have pushed colonial jurisdiction +0.45 ly outward into neighboring frontier sectors.", picked.name),
						body = string.format("Independent beacon-layers and deep-range prospectors operating under %s charter have established new frontier outposts beyond prior patrol perimeters, expanding sovereign navigation claims.", picked.name),
						urgent = false,
					})
				end
			end
		end
	end
end

function MacroGalaxyEngine.AdvanceMacroTick(deltaDays)
	if deltaDays <= 0 then return end

	local dateStr = formatCurrentDate()
	local toRemove = {}

	for idx, crisis in ipairs(activeCrises) do
		crisis.daysActive = (crisis.daysActive or 0) + deltaDays
		crisis.progress = crisis.progress + (crisis.progressRate * deltaDays)

		local def = CRISIS_DEFINITIONS[crisis.type]
		if def and def.stages then
			local numStages = #def.stages
			local stageProgressThreshold = 100.0 / numStages
			local expectedStage = math.min(numStages, math.floor(crisis.progress / stageProgressThreshold) + 1)

			if expectedStage > crisis.severity and expectedStage <= numStages then
				crisis.severity = expectedStage
				local nextStage = def.stages[crisis.severity]
				if nextStage then
					crisis.headline = formatSystemText(nextStage.headline, string.upper(crisis.system))
					local summary = formatSystemText(nextStage.summary, crisis.system)
					local body = formatSystemText(nextStage.body, crisis.system)
					if crisis.type == "BLOCKADE" and crisis.opponentFaction and crisis.factionName then
						summary = summary .. string.format(" Belligerents: %s vs. %s.", crisis.factionName, crisis.opponentFaction)
					end
					crisis.summary = summary
					crisis.body = body
					crisis.urgent = nextStage.urgent or false

					local artPath = nil
					if crisis.systemPath and crisis.systemPath.x then
						artPath = SystemPath.New(crisis.systemPath.x, crisis.systemPath.y, crisis.systemPath.z, crisis.systemPath.i)
					end

					-- Emit InterCast update bulletin
					InterCast.AddArticle({
						id = "art_" .. crisis.id .. "_st" .. tostring(crisis.severity),
						category = crisis.category,
						headline = crisis.headline,
						system = crisis.system,
						systemPath = artPath,
						date = dateStr,
						bureau = string.format("InterCast %s Bureau", crisis.system),
						summary = crisis.summary,
						body = crisis.body,
						urgent = crisis.urgent,
						effects = buildCrisisArticleEffects(crisis),
					})
				end
			end

			-- Crisis has reached 100% completion
			if crisis.progress >= 100.0 then
				table.insert(toRemove, idx)
			end
		end
	end

	-- Remove completed crises in reverse
	for i = #toRemove, 1, -1 do
		table.remove(activeCrises, toRemove[i])
	end

	-- Maintain active crises across the populated galaxy & enlisted faction space
	maintainGalaxyCrises(4)

	-- Update theater campaign durations, asymmetric power + multi-front/pirate pressure, tick-rate-independent swings, and exhaustion
	local now = Game.time or 0
	local geoScale = UniverseOptions.GetValue("geopoliticsScale") or 1.0
	local simScale = (geoScale > 0.001) and geoScale or 0.35
	local pressureTbl = buildFactionPressureTable()

	for campIdx, camp in ipairs(activeCampaigns) do
		camp.daysActive = (camp.daysActive or 0) + deltaDays

		local defSysCount = math.max(1, #resolveFactionSystems(camp.factionName))
		local isRealOpp = camp.opponentFaction
			and camp.opponentFaction ~= "Pirate Cartel"
			and camp.opponentFaction ~= "Separatist Insurgents"
			and camp.opponentFaction ~= "Rival Naval Task Force"
			and not isStatelessFaction(camp.opponentFaction)
		local attSysCount = isRealOpp and math.max(1, #resolveFactionSystems(camp.opponentFaction)) or 4

		local defEffPower, defExtraFronts, defPirates = computeEffectivePower(camp.factionName, defSysCount, camp, pressureTbl)
		local attEffPower, attExtraFronts, attPirates
		if isRealOpp then
			attEffPower, attExtraFronts, attPirates = computeEffectivePower(camp.opponentFaction, attSysCount, camp, pressureTbl)
		elseif camp.isCivilWar then
			attEffPower, attExtraFronts, attPirates = 1.35, 0, 0
		else
			attEffPower, attExtraFronts, attPirates = 1.25, 0, 0
		end

		local powerDiff = defEffPower - attEffPower
		local dailyDrift = math.max(-0.85, math.min(0.85, powerDiff * 0.42)) * simScale

		local battleRand = Rand.New(math.floor(now) + campIdx * 97 + math.floor((camp.daysActive or 0) * 13))
		local noise = battleRand:Number(-1.0, 1.0) * 1.45 * math.sqrt(deltaDays) * math.sqrt(simScale)
		local swing = dailyDrift * deltaDays + noise
		camp.warScore = math.max(5.0, math.min(95.0, (camp.warScore or 50.0) + swing))

		local defExhRate = (0.85 + defExtraFronts * 0.45 + defPirates * 0.25 + ((camp.warScore < 50.0) and 0.35 or 0.0)) * deltaDays
		local attExhRate = (0.85 + attExtraFronts * 0.45 + attPirates * 0.25 + ((camp.warScore > 50.0) and 0.35 or 0.0)) * deltaDays
		camp.defenderExhaustion = math.min(100.0, (camp.defenderExhaustion or 0.0) + defExhRate)
		camp.attackerExhaustion = math.min(100.0, (camp.attackerExhaustion or 0.0) + attExhRate)
		if camp.defenderExhaustion >= 100.0 and camp.attackerExhaustion >= 100.0
			and camp.warScore > 25.0 and camp.warScore < 75.0 then
			camp.exhaustionTruce = true
		end
	end
	for fname, mod in pairs(campaignOutcomes) do
		if mod.expiresAt and now > mod.expiresAt then
			campaignOutcomes[fname] = nil
		end
	end
	for key, exp in pairs(truceMap) do
		if now >= exp then
			truceMap[key] = nil
		end
	end
	syncCampaignsFromCrises()
	tryAdvanceFrontierExpansion(deltaDays, geoScale, pressureTbl, now, dateStr)

	-- Inform Economy & Stock Market of the macro tick
	local okStock, StockExchange = pcall(require, 'modules.Economy.StockExchange')
	if okStock and StockExchange and StockExchange.OnMacroTick then
		StockExchange.OnMacroTick(deltaDays, activeCrises)
	end

	-- Inform Nav-Locus 3D Lottery of the macro tick
	local okLotto, NavLocusLottery = pcall(require, 'modules.Economy.NavLocusLottery')
	if okLotto and NavLocusLottery and NavLocusLottery.OnMacroTick then
		NavLocusLottery.OnMacroTick(Game.time or 0)
	end
end

-- "Player as Catalyst": Player actions (delivering supplies or destroying hostile ships) boost resolution
function MacroGalaxyEngine.ContributeToCrisis(systemName, amount)
	local crisis = MacroGalaxyEngine.GetCrisisForSystem(systemName)
	if crisis then
		local delta = amount or 20.0
		crisis.progress = crisis.progress + delta

		local lowerSys = systemName and string.lower(systemName) or ""
		local matchedCamp = nil
		for _, camp in ipairs(activeCampaigns) do
			for _, sname in ipairs(camp.systems or {}) do
				if string.lower(sname) == lowerSys then
					matchedCamp = camp
					break
				end
			end
			if not matchedCamp and crisis.factionName and crisis.opponentFaction
				and camp.factionName == crisis.factionName and camp.opponentFaction == crisis.opponentFaction then
				matchedCamp = camp
			end
			if matchedCamp then break end
		end
		if matchedCamp then
			matchedCamp.warScore = math.min(100.0, (matchedCamp.warScore or 50.0) + delta * 0.45)
			matchedCamp.playerContributions = (matchedCamp.playerContributions or 0) + 1
		end

		return true
	end
	return false
end

local function checkMacroSimulation(forceAnyElapsed)
	local curTime = Game.time or 0
	if #activeCrises == 0 then
		maintainGalaxyCrises(getTargetGalaxyCrises())
	else
		MacroGalaxyEngine.EnsureEnlistedFactionPresence()
	end
	if lastSimulationTime <= 0 or curTime < lastSimulationTime then
		lastSimulationTime = curTime
		return
	end

	local elapsedSeconds = curTime - lastSimulationTime
	local minInterval = forceAnyElapsed and 1 or 3600
	if elapsedSeconds >= minInterval then
		lastSimulationTime = curTime
		MacroGalaxyEngine.AdvanceMacroTick(elapsedSeconds / SECONDS_PER_DAY)
	end
end

local function onEnterSystem()
	checkMacroSimulation(true)
end

Event.Register("onGameStart", function()
	clearGeoCaches()
	if lastSimulationTime == 0 then
		lastSimulationTime = Game.time or 0
	end
	if next(treatyMap) == nil then
		seedMajorPowerTreaties()
	end
	maintainGalaxyCrises(getTargetGalaxyCrises())
	syncCampaignsFromCrises()
	if not macroTimerActive then
		macroTimerActive = true
		Timer:CallEvery(300, function()
			if not Game.player then return false end
			checkMacroSimulation(false)
			return false
		end)
	end
end)

Event.Register("onEnlistmentChanged", function(factionName, enlisted)
	if enlisted and factionName then
		MacroGalaxyEngine.EnsureEnlistedFactionPresence(factionName)
	end
end)

Event.Register("onEnterSystem", onEnterSystem)

Event.Register("onGameEnd", function()
	macroTimerActive = false
	activeCrises = {}
	activeCampaigns = {}
	campaignOutcomes = {}
	truceMap = {}
	treatyMap = {}
	borderTension = {}
	factionGeoStats = {}
	collapsedFactions = {}
	lastSimulationTime = 0
	frontierExpansionAccum = 0
	clearGeoCaches()
end)

local function serialize()
	return {
		activeCrises = activeCrises,
		activeCampaigns = activeCampaigns,
		campaignOutcomes = campaignOutcomes,
		truceMap = truceMap,
		treatyMap = treatyMap,
		borderTension = borderTension,
		factionGeoStats = factionGeoStats,
		collapsedFactions = collapsedFactions,
		lastSimulationTime = lastSimulationTime,
		frontierExpansionAccum = frontierExpansionAccum,
	}
end

local function unserialize(data)
	if data and data.activeCrises then
		activeCrises = data.activeCrises
		activeCampaigns = data.activeCampaigns or {}
		campaignOutcomes = data.campaignOutcomes or {}
		truceMap = data.truceMap or {}
		treatyMap = data.treatyMap or {}
		borderTension = data.borderTension or {}
		factionGeoStats = data.factionGeoStats or {}
		collapsedFactions = data.collapsedFactions or {}
		lastSimulationTime = data.lastSimulationTime or (Game.time or 0)
		frontierExpansionAccum = data.frontierExpansionAccum or 0
		if type(data.universeOptions) == "table" and data.universeOptions.geopoliticsScale ~= nil then
			local cur = UniverseOptions.Get()
			cur.geopoliticsScale = data.universeOptions.geopoliticsScale
			UniverseOptions.Set(cur)
		end
	else
		activeCrises = {}
		activeCampaigns = {}
		campaignOutcomes = {}
		truceMap = {}
		treatyMap = {}
		borderTension = {}
		factionGeoStats = {}
		collapsedFactions = {}
		lastSimulationTime = Game.time or 0
		frontierExpansionAccum = 0
	end
end

Serializer:Register("MacroGalaxyEngine", serialize, unserialize)

return MacroGalaxyEngine

