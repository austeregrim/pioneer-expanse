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
local okEng, Engine   = pcall(require, 'Engine')

local MacroGalaxyEngine = {}
local macroTimerActive = false
local factionNeighborCache = nil
local factionSystemCache = {}
local cachedPoliticsEngine = false
local cachedLoopProfiler = false

local function getPoliticsEngine()
	if cachedPoliticsEngine == false then
		local ok, mod = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
		cachedPoliticsEngine = ok and mod or nil
	end
	return cachedPoliticsEngine
end

local function getLoopProfiler()
	if cachedLoopProfiler == false then
		local ok, mod = pcall(require, 'LoopProfiler')
		cachedLoopProfiler = ok and mod or nil
	end
	return cachedLoopProfiler
end

local lastHeavySectorProbeWall = 0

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

local function isHighTimeAccel()
	local accel = Game and Game.GetTimeAcceleration and Game.GetTimeAcceleration() or "1x"
	return (accel == "1000x" or accel == "10000x")
end

local function canRunHeavyProbe(minRealSec)
	if not isHighTimeAccel() then return true end
	local wallNow = getWallSec()
	if wallNow > 0 and (wallNow - lastHeavySectorProbeWall) < (minRealSec or 3.0) then
		return false
	end
	lastHeavySectorProbeWall = wallNow
	return true
end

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
local expansionProspects = {}
local expansionProjects = {}
local distantOutposts = {}
local lastSimulationTime = 0
local catchupPending = false
local lastParallelSliceClock = 0
local debugSpawnSeq = 0
local MAX_DAYS_PER_SLICE = 2.0
local MIN_SLICE_INTERVAL_REAL_SEC = 0.04
local frontierExpansionAccum = 0
local surveyorAccum = 0
local diplomacyAccum = 0
local outpostIncidentAccum = 0
local livingEventAccum = 0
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
	return math.max(15, math.min(125, math.floor(50 * mult + 0.5)))
end

local function getMaxTerritorialWars()
	local mult = UniverseOptions.GetValue("crisisIntensity") or 1.0
	return math.max(2, math.min(18, math.floor(8 * mult + 0.5)))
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
				headline = "AGRI-CRISIS: GREENHOUSE BLIGHT WIPES OUT HYDRO-YIELDS IN %s",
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

	PEACE_SUMMIT = {
		category = "POLITICS",
		stages = {
			[1] = {
				name = "Ceasefire Talks Convened",
				headline = "DIPLOMATIC SUMMIT: INTERSTELLAR ENVOYS CONVENE FOR PEACE TALKS IN %s",
				summary = "High-level delegations gather at neutral orbital halls to negotiate de-escalation and trade corridors.",
				body = "Plenipotentiary envoys have arrived in %s under strict neutral-zone security guarantees. Preliminary agenda items focus on naval stand-downs, mutual customs reductions, and reopening civilian hyperlane transit.",
				urgent = false,
			},
			[2] = {
				name = "Historic Disarmament & Trade Accord",
				headline = "PEACE ACCORD SIGNED: %s SUMMIT RATIFIES DISARMAMENT & FREE TRANSIT",
				summary = "Defense contracts face cancellations while commercial logistics and luxury markets rally.",
				body = "Delegations in %s have signed a landmark bilateral disarmament and commerce charter. Military procurement orders are being scaled back as regional exchanges price in a sustained peace dividend.",
				urgent = false,
			},
			[3] = {
				name = "Post-Summit Normalization",
				headline = "SUMMIT CONCLUDES: DEMOBILIZATION SCHEDULE BEGINS ACROSS %s",
				summary = "Envoys depart; regional markets digest post-treaty defense cuts and rising consumer trade.",
				body = "Following ratification of the %s accords, naval garrisons are transitioning to peacetime patrol postures and commercial freight traffic is steadily expanding.",
				urgent = false,
			},
		}
	},

	FUEL_SHORTAGE = {
		category = "MARKET",
		stages = {
			[1] = {
				name = "Deuterium Refinery Bottleneck",
				headline = "FUEL ADVISORY: DEUTERIUM CRACKING BOTTLENECK TIGHTENS SUPPLY IN %s",
				summary = "Gas-giant scooping outages and refinery maintenance reduce regional propellant reserves.",
				body = "Orbital fuel depots in %s report tightening hydrogen and liquid oxygen inventories after unscheduled condenser shutdowns at primary scooping platforms. Independent haulers are advised to monitor refueling surcharges.",
				urgent = false,
			},
			[2] = {
				name = "System-Wide Propellant Rationing",
				headline = "PROPELLANT CRISIS: STARPORTS ENACT FUEL RATIONING ACROSS %s",
				summary = "Commercial freighters face steep fuel surcharges; priority tankers dispatched to replenish depots.",
				body = "Critical fuel deficits have forced %s traffic control to ration deuterium and oxidizer allocations. Energy cartels are commanding record spot margins while logistics carriers absorb sharp operating cost increases.",
				urgent = true,
			},
			[3] = {
				name = "Scooping Reserves Restored",
				headline = "FUEL NORMALIZATION: TANKER CONVOYS RESTORE DEPOT RESERVES IN %s",
				summary = "Automated scooping platforms resume full output; rationing protocols lifted.",
				body = "Newly repaired condenser arrays and inbound bulk tanker deliveries have replenished orbital fuel silos in %s, easing propellant spot prices back toward galactic averages.",
				urgent = false,
			},
		}
	},

	SOLAR_STORM = {
		category = "HUMANITARIAN",
		stages = {
			[1] = {
				name = "Coronal Mass Ejection Warning",
				headline = "SPACE WEATHER ALERT: MASSIVE CORONAL FLARE DETECTED IN %s",
				summary = "Solar observatories track high-energy plasma front sweeping toward inhabited orbital lanes.",
				body = "Astrophysical monitors in %s have issued a Class-X flare advisory. Unshielded stations and surface grids are bracing for severe geomagnetic induction and sensor interference.",
				urgent = false,
			},
			[2] = {
				name = "Severe Geomagnetic Blackout",
				headline = "RADIATION EMERGENCY: SOLAR STORM DISRUPTS COMMS & GRIDS IN %s",
				summary = "Charged particle surges damage avionics, comms relays, and atmospheric scrubbers.",
				body = "An intense geomagnetic storm has struck %s, knocking out secondary relay satellites and overloading orbital power buses. Starports are paying emergency premiums for replacement computers, robotics, and radiation medicine.",
				urgent = true,
			},
			[3] = {
				name = "Magnetosphere Recovery",
				headline = "FLARE SUBSIDING: REPAIR CREWS RESTORE RELAY NETWORKS IN %s",
				summary = "Radiation flux returns to baseline; orbital communications and power grids stabilize.",
				body = "Solar particle density in %s has fallen below hazard thresholds. Engineering teams are replacing fried relay transponders and restoring normal traffic telemetry.",
				urgent = false,
			},
		}
	},

	TECH_BOOM = {
		category = "MARKET",
		stages = {
			[1] = {
				name = "Prototype Breakthrough Announced",
				headline = "TECH BREAKTHROUGH: NEXT-GEN AVIONICS & AI PROTOTYPES UNVEILED IN %s",
				summary = "Research consortia demonstrate high-efficiency neural cores and harmonic shield matrices.",
				body = "Laboratories in %s have published validated benchmarks for next-generation quantum navigation and autonomous manufacturing systems, sparking intense venture capital inflows.",
				urgent = false,
			},
			[2] = {
				name = "Hyper-Industrial Investment Frenzy",
				headline = "INNOVATION SURGE: CAPITAL FLOODS %s TECH & ROBOTICS EXCHANGES",
				summary = "Manufacturers race to retool orbital assembly lines; rare metals and computers surge.",
				body = "Industrial expansion across %s has accelerated as shipyards and robotics foundries license the new designs. Demand for computers, precision robotics, and precious metals has driven prices sharply higher.",
				urgent = false,
			},
			[3] = {
				name = "Sector Maturation",
				headline = "TECH EXPANSION STABILIZES AS NEW FAB LINES COME ONLINE IN %s",
				summary = "Mass production catches up with orders; component markets settle into higher output equilibrium.",
				body = "Expanded fabrication capacity in %s has absorbed the initial order backlog, moderating component spot prices while sustaining elevated regional productivity.",
				urgent = false,
			},
		}
	},

	FINANCIAL_CRASH = {
		category = "MARKET",
		stages = {
			[1] = {
				name = "Credit Liquidity Warning",
				headline = "MARKET TREMORS: INTERSTELLAR CREDIT CLEARINGHOUSE FLAGS DEFAULTS IN %s",
				summary = "Regional merchant banks tighten margin lending amid rising corporate bond delinquencies.",
				body = "Financial regulators in %s have opened an emergency liquidity window after several mid-tier shipping syndicates missed debt covenants. Speculative equities and luxury orders are pulling back.",
				urgent = false,
			},
			[2] = {
				name = "Interstellar Liquidity Crunch",
				headline = "CREDIT CRASH: BANKING FREEZE HALTS LUXURY & INDUSTRIAL ORDERS IN %s",
				summary = "Capital flight triggers steep equity sell-offs and safe-haven demand for precious metals.",
				body = "A severe credit contraction has gripped %s exchanges. Commercial lending has frozen, forcing starports to impose emergency transaction levies while investors flee into hard precious-metal bullion.",
				urgent = true,
			},
			[3] = {
				name = "Central Bank Stabilization",
				headline = "CREDIT BACKSTOP: CENTRAL CLEARING RESERVE STABILIZES %s MARKETS",
				summary = "Emergency liquidity injections restore interbank settlements and commercial trade.",
				body = "Coordinated central bank guarantees in %s have halted the credit spiral. Merchant clearinghouses have resumed normal trade financing and equity volatility is subsiding.",
				urgent = false,
			},
		}
	},

	REFUGEE_INFLUX = {
		category = "HUMANITARIAN",
		stages = {
			[1] = {
				name = "Displaced Convoy Arrivals",
				headline = "HUMANITARIAN INFLOW: DISPLACED COLONIST CONVOYS ARRIVE IN %s",
				summary = "Civilian transport flotillas request emergency berthing and life-support provisions.",
				body = "Traffic control in %s is coordinating docking slots for hundreds of civilian sleeper ships displaced by outer-rim instability. Relief agencies are mobilizing food, water, and atmospheric consumables.",
				urgent = false,
			},
			[2] = {
				name = "Habitat Overcrowding Emergency",
				headline = "RELIEF EMERGENCY: %s HABITATS STRAINED BY MASSIVE REFUGEE INFLUX",
				summary = "Starport life-support and food reserves under acute pressure; top subsidies offered for relief cargo.",
				body = "Temporary orbital habitats in %s have exceeded rated capacity. Local authorities have enacted a modest relief levy and are paying premium spot rates for grain, meat, water, air processors, and medicine.",
				urgent = true,
			},
			[3] = {
				name = "Resettlement Integration",
				headline = "RESETTLEMENT PROGRESS: NEW SURFACE DOMES ABSORB DISPLACED POPULACE IN %s",
				summary = "Prefabricated colony modules relieve orbital crowding; supply demand eases.",
				body = "Newly erected surface settlements and expanded orbital rings in %s have successfully housed incoming families, allowing emergency commodity subsidies to wind down.",
				urgent = false,
			},
		}
	},

	CYBER_WARFARE = {
		category = "POLITICS",
		stages = {
			[1] = {
				name = "Telemetry Intrusion Detected",
				headline = "CYBER ALERT: ANOMALOUS INTRUSIONS PROBE %s TRAFFIC & EXCHANGE NODES",
				summary = "Automated customs and docking relays report spoofed manifests and packet-injection attacks.",
				body = "Information security teams in %s have isolated compromised hyper-comm buoys after coordinated cyber intrusions targeted automated cargo routing and financial telemetry.",
				urgent = false,
			},
			[2] = {
				name = "Automated Grid & Exchange Disruption",
				headline = "CYBER BLACKOUT: WORM DISABLES AUTOMATED ROBOTICS & TRADING IN %s",
				summary = "Port automation reverts to manual override; severe demand for clean computers and security.",
				body = "A polymorphic worm has disrupted automated cargo gantries, robotics swarms, and market terminals across %s. Authorities warn of elevated piracy risk under degraded sensor coverage.",
				urgent = true,
			},
			[3] = {
				name = "Cryptographic Hardening Complete",
				headline = "NETWORKS PURGED: CLEAN QUANTUM KEYS RESTORE %s PORT SYSTEMS",
				summary = "Replaced core hardware and patched firmware bring automated systems back online.",
				body = "Fleet cyber-defense specialists in %s have purged infected nodes and deployed air-gapped cryptographic keys, restoring full automated port and market operations.",
				urgent = false,
			},
		}
	},

	SMUGGLING_CRACKDOWN = {
		category = "POLITICS",
		stages = {
			[1] = {
				name = "Customs Inspection Surge",
				headline = "CUSTOMS SWEEP: SYSTEM AUTHORITIES EXPAND CARGO SCANS IN %s",
				summary = "Patrol cutters establish mandatory inspection checkpoints along inbound approach vectors.",
				body = "Revenue and customs enforcement in %s has launched a high-tempo anti-smuggling operation targeting untaxed narcotics, illicit arms, and black-market manifests.",
				urgent = false,
			},
			[2] = {
				name = "Total Contraband Dragnet",
				headline = "DRAGNET ACTIVE: HEAVY CUSTOMS BLOCKS & SEIZURES SWEEP %s",
				summary = "Strict cargo lockdowns drive black-market premiums skyward and raise port inspection delays.",
				body = "System security in %s has instituted zero-tolerance manifest audits and 6%% customs surcharges. Illicit goods have become scarce across local markets while patrols aggressively interdict suspect hulls.",
				urgent = true,
			},
			[3] = {
				name = "Routine Patrol Resumption",
				headline = "DRAGNET CONCLUDES: %s CUSTOMS RETURNS TO STANDARD INSPECTION CADENCE",
				summary = "Task force stands down following major syndicate seizures; transit queues clear.",
				body = "Customs command in %s has declared the anti-smuggling sweep a success and stood down emergency checkpoints, normalizing commercial docking times.",
				urgent = false,
			},
		}
	},

	PROXY_SKIRMISH = {
		category = "FRONTLINE",
		stages = {
			[1] = {
				name = "Unmarked Gunship Sightings",
				headline = "BORDER INCIDENT: UNMARKED PRIVATEER WINGS PROBE %s RELAYS",
				summary = "Denial-plausible mercenary squadrons harass outer mining beacons and sensor buoys.",
				body = "Defense telemetry in %s has logged repeated incursions by unmarked heavy fighters operating near disputed outer-system relays. Local patrols have been placed on elevated combat readiness.",
				urgent = false,
			},
			[2] = {
				name = "Contested Outer-Relay Firefights",
				headline = "PROXY CLASH: MERCENARY PRIVATEERS ENGAGE DEFENSE WINGS IN %s",
				summary = "Active combat zones erupt around outer beacons; munitions and alloy demand spikes.",
				body = "Heavily armed privateer squadrons have launched coordinated strikes across %s extraction lanes. Defense forces are requesting volunteer combat pilots and priority munitions resupply.",
				urgent = true,
			},
			[3] = {
				name = "Mercenary Disengagement",
				headline = "PRIVATEERS WITHDRAW: PROXY HOSTILITIES COOL ACROSS %s",
				summary = "Mercenary wings break contact and jump out-system; defense patrols secure relays.",
				body = "Sustained defensive sorties in %s have forced unmarked privateer formations to abandon their forward staging anchors, restoring security along outer shipping corridors.",
				urgent = false,
			},
		}
	},
}

local function formatCurrentDate(simTime)
	local t = simTime or Game.time or 0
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
				note = string.format("Customs tariffs adding ~%.0f%% to import buy prices (sell margins ~%.0f%% lower)", (tariffMult - 1.0) * 100, (1.0 - 1.0 / tariffMult) * 100),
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
				note = string.format("Blockade shortages pushing relief cargo ~%.0f%% above normal", (mult - 1.0) * 100),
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
				note = isRes and "Warehouse metal surplus easing (~15% below normal spot prices)" or "Heavy smelting oversupply depressing ore & alloy spot prices (~55% below normal)",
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
				note = isRes and "Post-outbreak medical stockpile surplus (~20% below normal prices)" or string.format("Emergency medical & water demand (~%.0f%% above normal)", (mult - 1.0) * 100),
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
				note = isRes and "Emergency food reserves easing (~15% below normal prices)" or string.format("Severe food shortages pushing staple prices ~%.0f%% above normal", (mult - 1.0) * 100),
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
				note = isRes and "Mining boom fading as local veins thin (~30% below normal)" or string.format("Prospecting boom lifting equipment & precious metals ~%.0f%%", (mult - 1.0) * 100),
			}
		}
	elseif cType == "LABOR_STRIKE" then
		return {
			{
				label = "Industrial Machinery, Consumer Goods, Metal Alloys",
				patterns = { "INDUSTRIAL_MACHINERY", "CONSUMER", "ALLOY" },
				buyMult = 1.18,
				sellMult = 1.18,
				note = "Dockworker slowdowns adding ~18% port handling premium",
			}
		}
	elseif cType == "INDUSTRIAL_DISASTER" then
		return {
			{
				label = "Hydrogen, Liquid Oxygen, Industrial Machinery",
				patterns = { "HYDROGEN", "OXYGEN", "INDUSTRIAL_MACHINERY" },
				buyMult = isRes and 1.10 or 1.45,
				sellMult = isRes and 1.10 or 1.45,
				note = isRes and "Refinery restarts keeping fuel & parts ~10% above normal" or "Refinery breach causing ~45% propellant & industrial parts premium",
			}
		}
	elseif cType == "PIRATE_RAID" then
		return {
			{
				label = "Weapons, Consumer Goods, Metal Alloys",
				patterns = { "WEAPON", "CONSUMER", "ALLOY" },
				buyMult = isRes and 1.05 or 1.35,
				sellMult = isRes and 1.05 or 1.35,
				note = isRes and "Shipping lanes reopening (~5% lingering transit premium)" or "Corsair raids pushing defense & repair cargo ~35% above normal",
			}
		}
	elseif cType == "PEACE_SUMMIT" then
		return {
			{
				label = "Consumer Goods, Computers",
				patterns = { "CONSUMER", "COMPUTER" },
				buyMult = isRes and 1.10 or 1.28,
				sellMult = isRes and 1.10 or 1.28,
				note = isRes and "Post-accord trade uptick (~10% above normal)" or "Peace accord boosting civil commerce (~28% above normal)",
			},
			{
				label = "Weapons",
				patterns = { "WEAPON" },
				buyMult = isRes and 0.90 or 0.75,
				sellMult = isRes and 0.90 or 0.75,
				note = isRes and "Regional demobilization easing ordnance prices (~10% below normal)" or "Disarmament accord creating arms surplus (~25% below normal)",
			}
		}
	elseif cType == "FUEL_SHORTAGE" then
		local mult = isRes and 1.10 or (1.55 + sev * 0.25)
		return {
			{
				label = "Hydrogen, Liquid Oxygen, Military Fuel, Water",
				patterns = { "HYDROGEN", "OXYGEN", "FUEL", "WATER" },
				buyMult = mult,
				sellMult = mult,
				note = isRes and "Propellant depots refilling (~10% lingering tightness)" or string.format("Propellant rationing pushing fuel & oxidizer ~%.0f%% above normal", (mult - 1.0) * 100),
			}
		}
	elseif cType == "SOLAR_STORM" then
		local mult = isRes and 1.08 or (1.45 + sev * 0.20)
		return {
			{
				label = "Computers, Robotics, Medicines, Air Processors",
				patterns = { "COMPUTER", "ROBOT", "MEDICINE", "AIR" },
				buyMult = mult,
				sellMult = mult,
				note = isRes and "Relay repairs keeping electronics ~8% above normal" or string.format("Solar flare damage pushing avionics & rad-meds ~%.0f%% above normal", (mult - 1.0) * 100),
			}
		}
	elseif cType == "TECH_BOOM" then
		local mult = isRes and 0.90 or (1.40 + sev * 0.20)
		return {
			{
				label = "Computers, Robotics, Machinery, Precious Metals",
				patterns = { "COMPUTER", "ROBOT", "MACHINERY", "PRECIOUS_METALS" },
				buyMult = mult,
				sellMult = mult,
				note = isRes and "Fab capacity catching up with demand (~10% below normal)" or string.format("High-tech investment surge lifting fab goods ~%.0f%%", (mult - 1.0) * 100),
			}
		}
	elseif cType == "FINANCIAL_CRASH" then
		return {
			{
				label = "Consumer Goods, Robotics, Machinery",
				patterns = { "CONSUMER", "ROBOT", "MACHINERY" },
				buyMult = isRes and 0.90 or 0.65,
				sellMult = isRes and 0.90 or 0.65,
				note = isRes and "Credit markets stabilizing (~10% sluggish demand)" or "Liquidity crunch depressing industrial & consumer demand (~35% below normal)",
			},
			{
				label = "Precious Metals",
				patterns = { "PRECIOUS_METALS" },
				buyMult = isRes and 1.05 or 1.30,
				sellMult = isRes and 1.05 or 1.30,
				note = isRes and "Safe-haven bullion demand easing (~5% above normal)" or "Investors flocking to bullion (~30% precious metals premium)",
			}
		}
	elseif cType == "REFUGEE_INFLUX" then
		local mult = isRes and 1.05 or (1.45 + sev * 0.22)
		return {
			{
				label = "Grain, Animal Meat, Fruit & Veg, Water, Air Processors, Medicines",
				patterns = { "GRAIN", "MEAT", "FRUIT", "WATER", "AIR", "MEDICINE" },
				buyMult = mult,
				sellMult = mult,
				note = isRes and "Resettlement camps stabilizing (~5% elevated provisioning demand)" or string.format("Habitat crowding pushing food, water & medical supplies ~%.0f%% higher", (mult - 1.0) * 100),
			}
		}
	elseif cType == "CYBER_WARFARE" then
		local mult = isRes and 1.08 or (1.45 + sev * 0.20)
		return {
			{
				label = "Computers, Robotics",
				patterns = { "COMPUTER", "ROBOT" },
				buyMult = mult,
				sellMult = mult,
				note = isRes and "Network hardening keeping clean hardware ~8% above normal" or string.format("Cyber attacks pushing air-gapped hardware ~%.0f%% above normal", (mult - 1.0) * 100),
			}
		}
	elseif cType == "SMUGGLING_CRACKDOWN" then
		local mult = isRes and 1.15 or (1.55 + sev * 0.25)
		return {
			{
				label = "Narcotics, Liquor, Weapons, Slaves",
				patterns = { "NARCOTIC", "LIQUOR", "WEAPON", "SLAVE" },
				buyMult = mult,
				sellMult = mult,
				note = isRes and "Tightened port audits keeping restricted goods ~15% higher" or string.format("Customs dragnet creating ~%.0f%% scarcity on restricted goods", (mult - 1.0) * 100),
			}
		}
	elseif cType == "PROXY_SKIRMISH" then
		local mult = isRes and 1.08 or (1.40 + sev * 0.20)
		return {
			{
				label = "Weapons, Military Fuel, Metal Alloys, Medicines",
				patterns = { "WEAPON", "FUEL", "ALLOY", "MEDICINE" },
				buyMult = mult,
				sellMult = mult,
				note = isRes and "Post-skirmish fleet repairs keeping hull & munition parts ~8% higher" or string.format("Border clashes lifting ordnance, fuel & repair parts ~%.0f%%", (mult - 1.0) * 100),
			}
		}
	end
	return {}
end

function MacroGalaxyEngine.GetCommodityMultiplier(systemName, commodityName, isBuy)
	if not systemName or not commodityName then return 1.0, nil end
	local mult = 1.0
	local notes = {}

	local crisis = MacroGalaxyEngine.GetCrisisForSystem(systemName)
	if crisis then
		local cName = string.upper(commodityName)
		local effects = MacroGalaxyEngine.GetCommodityEffectsForCrisis(crisis)
		for _, eff in ipairs(effects) do
			for _, pat in ipairs(eff.patterns or {}) do
				if cName:find(pat, 1, true) then
					mult = (isBuy and eff.buyMult or eff.sellMult) or 1.0
					if eff.note then table.insert(notes, eff.note) end
					break
				end
			end
		end
	end

	local lowerSys = string.lower(systemName)
	for _, proj in ipairs(expansionProjects) do
		if proj.status == "STAGING" and proj.stagingSystemName and string.lower(proj.stagingSystemName) == lowerSys then
			local mItem = proj.manifest and proj.manifest[commodityName]
			if mItem and (mItem.delivered or 0) < (mItem.required or 0) then
				local tierMult = (proj.tier == 3 and 1.55) or (proj.tier == 2 and 1.45) or 1.35
				mult = math.min(2.6, mult * tierMult)
				table.insert(notes, string.format("STAGING DEPOT PRIORITY: +%d%% Construction Manifest (%s)", math.floor((tierMult - 1.0) * 100 + 0.5), proj.targetName or "Frontier"))
				break
			end
		end
	end

	return mult, (#notes > 0 and table.concat(notes, " | ") or nil)
end

function MacroGalaxyEngine.GetTaxEffectForCrisis(crisis)
	if not crisis then return nil end
	if crisis.type == "TARIFF_WAR" then
		return { rateDeltaPct = 10.0, note = "Retaliatory Import Customs Surcharge (+10.0% system tax)" }
	elseif crisis.type == "BLOCKADE" then
		return { rateDeltaPct = 5.0, note = "Emergency Naval Blockade Defense Levy (+5.0% system tax)" }
	elseif crisis.type == "SUPPLY_GLUT" then
		return { rateDeltaPct = -2.0, note = "Emergency Trade Stimulus Tax Rebate (-2.0% system tax)" }
	elseif crisis.type == "PEACE_SUMMIT" then
		return { rateDeltaPct = -1.5, note = "Peace Accord Customs Duty Reduction (-1.5% system tax)" }
	elseif crisis.type == "FUEL_SHORTAGE" then
		return { rateDeltaPct = 3.0, note = "Propellant Reserve Conservation Levy (+3.0% system tax)" }
	elseif crisis.type == "TECH_BOOM" then
		return { rateDeltaPct = -1.5, note = "High-Tech Industrial Investment Tax Credit (-1.5% system tax)" }
	elseif crisis.type == "FINANCIAL_CRASH" then
		return { rateDeltaPct = 4.0, note = "Emergency Clearinghouse Stabilization Levy (+4.0% system tax)" }
	elseif crisis.type == "REFUGEE_INFLUX" then
		return { rateDeltaPct = 2.5, note = "Humanitarian Habitat Relief Surcharge (+2.5% system tax)" }
	elseif crisis.type == "SMUGGLING_CRACKDOWN" then
		return { rateDeltaPct = 6.0, note = "Customs Dragnet Inspection Surcharge (+6.0% system tax)" }
	elseif crisis.type == "PROXY_SKIRMISH" then
		return { rateDeltaPct = 3.5, note = "Sector Defense Mercenary Deterrence Levy (+3.5% system tax)" }
	end
	return nil
end

function MacroGalaxyEngine.GetPiracyEffectForCrisis(crisis)
	if not crisis then return nil end
	local base = nil
	if crisis.type == "INSURGENCY" then
		base = { threatDeltaPct = 6.0, note = "Flight Warning: Insurgent raiding reported along outer shipping lanes." }
	elseif crisis.type == "BLOCKADE" then
		base = { threatDeltaPct = 6.0, note = "Naval Advisory: Contested orbital exclusion zone; expect aggressive patrol stops." }
	elseif crisis.type == "PIRATE_RAID" then
		base = { threatDeltaPct = 8.0, note = "Security Alert: Heavy pirate cartel raiding reported across transit corridors." }
	elseif crisis.type == "PROXY_SKIRMISH" then
		base = { threatDeltaPct = 7.0, note = "Flight Warning: Privateer wings active along contested hyperlanes." }
	elseif crisis.type == "CYBER_WARFARE" then
		base = { threatDeltaPct = 5.0, note = "Navigational Advisory: Sensor interference increasing ambush risk in-system." }
	elseif crisis.type == "FINANCIAL_CRASH" then
		base = { threatDeltaPct = 4.0, note = "Security Notice: Opportunistic piracy elevated amid regional downturn." }
	elseif crisis.type == "SMUGGLING_CRACKDOWN" then
		base = { threatDeltaPct = 4.0, note = "Port Advisory: Heightened customs interdictions and syndicate clashes." }
	end
	if not base then return nil end
	local mod = crisis.factionName and MacroGalaxyEngine.GetRegionalCampaignModifier(crisis.factionName) or nil
	if mod and (mod.piracyDeltaPct or 0) ~= 0 then
		base.threatDeltaPct = math.max(0.0, base.threatDeltaPct + mod.piracyDeltaPct)
		if mod.piracyDeltaPct < 0 then
			base.note = base.note .. " Allied patrol sweeps are helping contain threats."
		else
			base.note = base.note .. " Stretched local garrisons have widened patrol gaps."
		end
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

local TARGET_GALAXY_CRISES = 50

local ALL_CRISIS_TYPES = {
	"OUTBREAK", "FAMINE", "BLOCKADE", "INSURGENCY", "PIRATE_RAID",
	"MINERAL_RUSH", "LABOR_STRIKE", "SUPPLY_GLUT", "ANTITRUST_PROBE",
	"INDUSTRIAL_DISASTER", "TARIFF_WAR",
	"PEACE_SUMMIT", "FUEL_SHORTAGE", "SOLAR_STORM", "TECH_BOOM",
	"FINANCIAL_CRASH", "REFUGEE_INFLUX", "CYBER_WARFARE",
	"SMUGGLING_CRACKDOWN", "PROXY_SKIRMISH"
}

local FRONTLINE_CRISIS_TYPES = { "BLOCKADE", "INSURGENCY", "PIRATE_RAID", "PROXY_SKIRMISH" }

local CONFLICT_REASON_MAP = {
	BLOCKADE = "BORDER_WAR",
	PROXY_SKIRMISH = "BORDER_WAR",
	PIRATE_RAID = "PIRATE_RAID",
	INSURGENCY = "INSURGENCY",
	OUTBREAK = "CIVIL_EMERGENCY",
	FAMINE = "CIVIL_EMERGENCY",
	INDUSTRIAL_DISASTER = "CIVIL_EMERGENCY",
	SOLAR_STORM = "CIVIL_EMERGENCY",
	REFUGEE_INFLUX = "CIVIL_EMERGENCY",
	MINERAL_RUSH = "ECONOMIC",
	SUPPLY_GLUT = "ECONOMIC",
	FUEL_SHORTAGE = "ECONOMIC",
	TECH_BOOM = "ECONOMIC",
	FINANCIAL_CRASH = "ECONOMIC",
	LABOR_STRIKE = "POLITICAL",
	ANTITRUST_PROBE = "POLITICAL",
	TARIFF_WAR = "POLITICAL",
	PEACE_SUMMIT = "POLITICAL",
	CYBER_WARFARE = "POLITICAL",
	SMUGGLING_CRACKDOWN = "POLITICAL",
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
			tier = "MAJOR",
			factionName = blocA,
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

	local lp = getLoopProfiler()
	local profT = lp and lp.Begin()

	local neighborsMap = ensureNeighborCache()
	if not Game.GetFaction then
		factionSystemCache[factionName] = {}
		if lp and profT then lp.End("MacroGalaxy.ResolveFaction", profT, factionName) end
		return {}
	end

	local okF, faction = pcall(Game.GetFaction, factionName)
	if not okF or not faction or not faction.hasHomeworld or not faction.homeworld then
		factionSystemCache[factionName] = {}
		if lp and profT then lp.End("MacroGalaxy.ResolveFaction", profT, factionName) end
		return {}
	end

	local homePath = faction.homeworld:SystemOnly()
	local okHome, homeSys = pcall(function() return homePath:GetStarSystem() end)
	if not okHome or not homeSys then
		factionSystemCache[factionName] = {}
		if lp and profT then lp.End("MacroGalaxy.ResolveFaction", profT, factionName) end
		return {}
	end

	local nearbyPop = {}
	local searchRad = faction.isMajor and 28 or 24
	local okNear, resPaths = pcall(function()
		return homeSys:GetNearbySystemPaths(searchRad, true)
	end)
	if okNear and resPaths and #resPaths > 0 then
		local maxSamples = 16
		local step = math.max(1, math.floor(#resPaths / maxSamples))
		local count = 0
		for idx = 1, #resPaths, step do
			if count >= maxSamples then break end
			local sp = resPaths[idx]
			local okS, s = pcall(function() return sp:GetStarSystem() end)
			if okS and s and #s:GetStationPaths() > 0 then
				table.insert(nearbyPop, s)
				count = count + 1
			end
		end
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
					local okSub, subPaths = pcall(function()
						return ovSys:GetNearbySystemPaths(18, true)
					end)
					if okSub and subPaths then
						local subCount = 0
						for _, nsp in ipairs(subPaths) do
							if subCount >= 6 then break end
							local okNS, ns = pcall(function() return nsp:GetStarSystem() end)
							if okNS and ns and #ns:GetStationPaths() > 0 then
								classifySystem(ns)
								subCount = subCount + 1
							end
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
	if lp and profT then lp.End("MacroGalaxy.ResolveFaction", profT, factionName) end
	return entries
end

-- Cache-only lookup: never triggers procedural C++ GetStarSystem() generation
function MacroGalaxyEngine.GetCachedFactionSystems(factionName)
	if not factionName or isStatelessFaction(factionName) then return nil end
	return factionSystemCache[factionName]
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

	local function pickDiverseFromPool(pool)
		local counts = {}
		for _, cr in ipairs(activeCrises) do
			if cr.type then
				counts[cr.type] = (counts[cr.type] or 0) + 1
			end
		end
		local minCount = math.huge
		for _, t in ipairs(pool) do
			local c = counts[t] or 0
			if c < minCount then minCount = c end
		end
		local leastUsed = {}
		for _, t in ipairs(pool) do
			if (counts[t] or 0) <= minCount then
				table.insert(leastUsed, t)
			end
		end
		if #leastUsed > 0 and rand:Number(0, 1) < 0.78 then
			return leastUsed[rand:Integer(1, #leastUsed)]
		end
		return pool[rand:Integer(1, #pool)]
	end

	if preferFrontline then
		local roll = rand:Number(0, 1)
		if cand.isBorder and cand.neighborFaction and not truceBlocked then
			if roll < 0.42 then return "BLOCKADE"
			elseif roll < 0.62 then return "PROXY_SKIRMISH"
			elseif roll < 0.82 then return pickNonPirate("INSURGENCY")
			else return "INSURGENCY" end
		elseif (cand.lawlessness or 0) >= 0.30 then
			if roll < 0.45 then return pickNonPirate("INSURGENCY")
			elseif roll < 0.72 then return "PROXY_SKIRMISH"
			else return "INSURGENCY" end
		else
			if roll < 0.35 then return pickNonPirate("INSURGENCY")
			elseif roll < 0.60 then return "INSURGENCY"
			elseif roll < 0.80 then return "PROXY_SKIRMISH"
			elseif cand.neighborFaction and not truceBlocked then return "BLOCKADE"
			else return pickNonPirate("INSURGENCY") end
		end
	end

	if cand.isBorder and cand.neighborFaction and not truceBlocked then
		local pool = {
			"BLOCKADE", "PROXY_SKIRMISH", pickNonPirate("INSURGENCY"), "INSURGENCY",
			"TARIFF_WAR", "PEACE_SUMMIT", "OUTBREAK", "FAMINE", "MINERAL_RUSH",
			"LABOR_STRIKE", "SUPPLY_GLUT", "ANTITRUST_PROBE", "INDUSTRIAL_DISASTER",
			"FUEL_SHORTAGE", "SOLAR_STORM", "TECH_BOOM", "FINANCIAL_CRASH",
			"REFUGEE_INFLUX", "CYBER_WARFARE", "SMUGGLING_CRACKDOWN"
		}
		return pickDiverseFromPool(pool)
	end

	if (cand.lawlessness or 0) >= 0.30 then
		local pool = {
			pickNonPirate("INSURGENCY"), "PROXY_SKIRMISH", "INSURGENCY", "OUTBREAK",
			"FAMINE", "MINERAL_RUSH", "LABOR_STRIKE", "SUPPLY_GLUT",
			"ANTITRUST_PROBE", "INDUSTRIAL_DISASTER", "TARIFF_WAR",
			"FUEL_SHORTAGE", "SOLAR_STORM", "TECH_BOOM", "FINANCIAL_CRASH",
			"REFUGEE_INFLUX", "CYBER_WARFARE", "SMUGGLING_CRACKDOWN"
		}
		return pickDiverseFromPool(pool)
	end

	local fallbackPool = truceBlocked and {
		pickNonPirate("OUTBREAK"), "INSURGENCY", "PROXY_SKIRMISH", "OUTBREAK", "FAMINE",
		"MINERAL_RUSH", "LABOR_STRIKE", "SUPPLY_GLUT", "ANTITRUST_PROBE",
		"INDUSTRIAL_DISASTER", "TARIFF_WAR", "PEACE_SUMMIT",
		"FUEL_SHORTAGE", "SOLAR_STORM", "TECH_BOOM", "FINANCIAL_CRASH",
		"REFUGEE_INFLUX", "CYBER_WARFARE", "SMUGGLING_CRACKDOWN"
	} or ALL_CRISIS_TYPES
	local picked = pickDiverseFromPool(fallbackPool)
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
	elseif crisisType == "PROXY_SKIRMISH" then
		return string.format("%s Privateer Containment (%s)", sysName or factionName, factionName)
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
		tier = "MAJOR",
		factionName = losingFaction,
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
				local pe = getPoliticsEngine()
				if pe and pe.OnSystemOwnershipChanged then
					pcall(pe.OnSystemOwnershipChanged, targetPath, victor, loser, now)
				end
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
					local pe = getPoliticsEngine()
					if pe and pe.OnSystemOwnershipChanged then
						pcall(pe.OnSystemOwnershipChanged, sp, splinterName, camp.factionName, now)
					end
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
				local pe = getPoliticsEngine()
				if pe and pe.OnSystemOwnershipChanged then
					pcall(pe.OnSystemOwnershipChanged, sp, "Independent", camp.factionName, now)
				end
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
		body = string.format("With depleted fleets and stretched supply lines across %s, %s and %s agreed to a 90-day armistice along existing borders.",
			table.concat(camp.systems or {}, ", "), camp.factionName, camp.opponentFaction)
	elseif outcome == "VICTORY" then
		headline = string.format("CAMPAIGN VICTORY: %s SECURES %s", string.upper(camp.factionName), string.upper(camp.name))
		summary = string.format("%s forces prevailed against %s across contested border lanes.%s",
			camp.factionName, camp.opponentFaction, geoNote)
		body = string.format("Following decisive theater operations across %s, %s Naval Command announced strategic victory in the %s.%s",
			table.concat(camp.systems or {}, ", "), camp.factionName, camp.name, geoNote)
	elseif outcome == "DEFEAT" then
		headline = string.format("CAMPAIGN SETBACK: %s REGROUPS AFTER %s", string.upper(camp.factionName), string.upper(camp.name))
		summary = string.format("%s suffered strategic setbacks against %s and withdrew from contested sectors.%s",
			camp.factionName, camp.opponentFaction, geoNote)
		body = string.format("Hostile pressure across %s forced %s squadrons to concede theater initiative at the conclusion of the %s.%s",
			table.concat(camp.systems or {}, ", "), camp.factionName, camp.name, geoNote)
	else
		headline = string.format("THEATER ARMISTICE: %s CONCLUDES IN STALEMATE", string.upper(camp.name))
		summary = string.format("%s and %s signed an interim theater armistice. Patrol posture normalized.",
			camp.factionName, camp.opponentFaction)
		body = string.format("Sustained engagements across %s ended in a negotiated ceasefire between %s and %s forces. Regional shipping and defense patrols are returning to baseline readiness.",
			table.concat(camp.systems or {}, ", "), camp.factionName, camp.opponentFaction)
	end

	InterCast.AddArticle({
		id = "art_" .. tostring(camp.id) .. "_end_" .. tostring(math.floor(now)),
		category = "FRONTLINE",
		tier = "MAJOR",
		factionName = camp.factionName,
		threadId = "war_" .. tostring(camp.id),
		threadTitle = camp.name,
		headline = headline,
		system = (camp.systems and camp.systems[1]) or camp.factionName,
		systemPath = deserializePath(camp.contestedSystemPath),
		date = formatCurrentDate(),
		bureau = string.format("InterCast %s Defense Desk", camp.factionName),
		summary = summary,
		body = body,
		urgent = (outcome ~= "ARMISTICE" or geoNote ~= ""),
	})

	local peCon = getPoliticsEngine()
	if peCon and peCon.OnCampaignConcluded then
		pcall(peCon.OnCampaignConcluded, camp, outcome, now)
	end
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

			local newCamp = {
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
			}
			table.insert(activeCampaigns, newCamp)
			if isTerritorial then
				local peStart = getPoliticsEngine()
				if peStart and peStart.OnCampaignStarted then
					pcall(peStart.OnCampaignStarted, newCamp, Game.time or 0)
				end
			end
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
	elseif chosenType == "PROXY_SKIRMISH" then
		opponentFaction = "Privateer Mercenaries"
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
		tier = ((crisis.severity or 1) >= 2) and "MAJOR" or "REGIONAL",
		factionName = crisis.factionName,
		threadId = "cr_" .. tostring(crisis.id),
		threadTitle = string.format("%s — %s", tostring(crisis.system), tostring(crisis.type or "Crisis"):gsub("_", " ")),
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

			-- Lazily resolve up to resolveBudget uncached random factions per call so CPU stays tiny
			local resolveBudget = opts.resolveBudget
			local remBudget = resolveBudget and resolveBudget.remaining or 2
			if #allNames > 0 and remBudget > 0 and (not isHighTimeAccel() or canRunHeavyProbe(2.0)) then
				local resolvedNew = 0
				for _ = 1, math.min(6, #allNames) do
					if resolvedNew >= remBudget then break end
					local pickName = allNames[rand:Integer(1, #allNames)]
					if factionSystemCache[pickName] == nil then
						resolveFactionSystems(pickName)
						resolvedNew = resolvedNew + 1
						if resolveBudget then
							resolveBudget.remaining = math.max(0, resolveBudget.remaining - 1)
						end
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

			local maxPerFactionLow = (#activeCrises >= 40) and 3 or 2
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
						if cnt < maxPerFactionLow then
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

function MacroGalaxyEngine.GetCrisisTypes()
	local out = {}
	for _, k in ipairs(ALL_CRISIS_TYPES) do
		local def = CRISIS_DEFINITIONS[k]
		if def then
			table.insert(out, {
				type = k,
				category = def.category,
				stages = def.stages and #def.stages or 0,
			})
		end
	end
	table.sort(out, function(a, b)
		if a.category ~= b.category then
			return a.category < b.category
		end
		return a.type < b.type
	end)
	return out
end

function MacroGalaxyEngine.ForceSpawnCrisis(crisisType, preferredSystemName)
	local cType = crisisType or ALL_CRISIS_TYPES[1]
	if not CRISIS_DEFINITIONS[cType] then
		return false, "Unknown crisis type: " .. tostring(cType)
	end

	local sysName = preferredSystemName
	if sysName and sysName ~= "" then
		if MacroGalaxyEngine.GetCrisisForSystem(sysName) then
			return false, string.format("%s already has an active crisis", sysName)
		end
	end

	debugSpawnSeq = debugSpawnSeq + 1
	local created = seedEmergentCrisis(sysName, {
		forcedType = cType,
		seedSalt = math.floor(Game.time or 0) % 100000 + #activeCrises * 31 + debugSpawnSeq * 19,
	})
	if not created then
		return false, "No eligible system available to spawn " .. tostring(cType)
	end
	syncCampaignsFromCrises()
	return true, string.format("Spawned %s in %s", created.type, created.system)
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
	local resolveBudget = { remaining = isHighTimeAccel() and 1 or 2 }
	while #activeCrises < target and seeded < limit do
		local newC = seedEmergentCrisis(nil, { resolveBudget = resolveBudget })
		if not newC then break end
		seeded = seeded + 1
	end
end

function MacroGalaxyEngine.GetActiveCrises()
	return activeCrises
end

function MacroGalaxyEngine.GetTargetGalaxyCrises()
	return getTargetGalaxyCrises()
end

function MacroGalaxyEngine.TopUpCrises(maxSeed)
	local before = #activeCrises
	maintainGalaxyCrises(maxSeed or getTargetGalaxyCrises())
	syncCampaignsFromCrises()
	return #activeCrises - before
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
			if cr.type == "PIRATE_RAID" or cr.type == "PROXY_SKIRMISH" then
				pf.pirateIncursions = pf.pirateIncursions + 1
			elseif cr.type == "OUTBREAK" or cr.type == "FAMINE"
				or cr.type == "LABOR_STRIKE" or cr.type == "INDUSTRIAL_DISASTER"
				or cr.type == "SOLAR_STORM" or cr.type == "REFUGEE_INFLUX"
				or cr.type == "FUEL_SHORTAGE" or cr.type == "FINANCIAL_CRASH"
				or cr.type == "CYBER_WARFARE" then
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

	local hasActiveExpansion = {}
	for _, proj in ipairs(expansionProjects) do
		if proj.factionName then
			hasActiveExpansion[proj.factionName] = true
		end
	end

	local candidates = {}
	for _, f in ipairs(rawFactions) do
		if f and f.name and not isStatelessFaction(f.name) and f.hasHomeworld and f.homeworld and not hasActiveExpansion[f.name] then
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
						category = "FRONTIER",
						tier = "REGIONAL",
						factionName = picked.name,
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

-- ============================================================================
-- Plan K: Living Galaxy Expansion, Cartography Prospecting & Station Construction
-- ============================================================================

local MAX_ACTIVE_EXPANSION_PROJECTS = 12
local MAX_DISTANT_OUTPOST_PROJECTS = 2

local TIER_MANIFEST_TEMPLATES = {
	[1] = {
		{ commodity = "computers", required = 60 },
		{ commodity = "metal_alloys", required = 80 },
		{ commodity = "air_processors", required = 40 },
		{ commodity = "plastics", required = 40 },
	},
	[2] = {
		{ commodity = "metal_alloys", required = 180 },
		{ commodity = "mining_machinery", required = 120 },
		{ commodity = "industrial_machinery", required = 100 },
		{ commodity = "robots", required = 60 },
	},
	[3] = {
		{ commodity = "metal_alloys", required = 320 },
		{ commodity = "industrial_machinery", required = 220 },
		{ commodity = "air_processors", required = 160 },
		{ commodity = "computers", required = 120 },
		{ commodity = "plastics", required = 140 },
		{ commodity = "water", required = 120 },
	},
}

local EXOTIC_STAR_TYPES = {
	STAR_WHITE_DWARF = true,
	STAR_NEUTRON = true,
	STAR_BLACK_HOLE = true,
	STAR_S_BH = true,
	STAR_IM_BH = true,
	STAR_SM_BH = true,
	STAR_M_WF = true,
	STAR_B_WF = true,
	STAR_O_WF = true,
	STAR_M_HYPER_GIANT = true,
	STAR_K_HYPER_GIANT = true,
	STAR_G_HYPER_GIANT = true,
	STAR_F_HYPER_GIANT = true,
	STAR_A_HYPER_GIANT = true,
	STAR_B_HYPER_GIANT = true,
	STAR_O_HYPER_GIANT = true,
}

local function sameSystemKey(p)
	if not p then return nil end
	local sx = p.sectorX or p.x
	local sy = p.sectorY or p.y
	local sz = p.sectorZ or p.z
	local si = p.systemIndex or p.i
	if sx == nil or sy == nil or sz == nil or si == nil then return nil end
	return string.format("%d,%d,%d,%d", sx, sy, sz, si)
end

local function distanceBetweenPathsLy(pA, pB)
	local spA = deserializePath(pA)
	local spB = deserializePath(pB)
	if not spA or not spB then return math.huge end
	local okS, sA = pcall(function() return spA:GetStarSystem() end)
	if okS and sA and sA.DistanceTo then
		local okD, d = pcall(function() return sA:DistanceTo(spB) end)
		if okD and type(d) == "number" then
			return d
		end
	end
	local dx = ((spA.sectorX or 0) - (spB.sectorX or 0)) * 8.0
	local dy = ((spA.sectorY or 0) - (spB.sectorY or 0)) * 8.0
	local dz = ((spA.sectorZ or 0) - (spB.sectorZ or 0)) * 8.0
	return math.sqrt(dx * dx + dy * dy + dz * dz)
end

local function isSystemTargetedByProject(sysKey)
	if not sysKey then return false end
	for _, proj in ipairs(expansionProjects) do
		if sameSystemKey(proj.targetPath) == sysKey then
			return true
		end
	end
	return false
end

local function factionHasActiveProject(factionName)
	for _, proj in ipairs(expansionProjects) do
		if proj.factionName == factionName then
			return true
		end
	end
	return false
end

local function buildStationNameForProspect(sysName, tier, category, isDistantOutpost)
	if isDistantOutpost or category == "SCIENCE" then
		return (sysName or "Frontier") .. " Deep Observatory"
	elseif category == "FUEL" then
		return (sysName or "Frontier") .. " Refinery"
	elseif category == "MINING" or tier == 2 then
		return (sysName or "Frontier") .. " Extraction Hub"
	elseif tier == 3 then
		return (sysName or "Frontier") .. " Colonial Port"
	end
	return (sysName or "Frontier") .. " Outpost"
end

function MacroGalaxyEngine.IsSiteClaimedOrExcluded(sysOrPath)
	if not sysOrPath then return true end
	local sys = nil
	local sp = nil
	if type(sysOrPath) == "userdata" or (type(sysOrPath) == "table" and (sysOrPath.GetStationPaths or sysOrPath.GetStarSystem)) then
		if sysOrPath.GetStationPaths then
			sys = sysOrPath
			sp = sys.path
		elseif sysOrPath.GetStarSystem then
			sp = sysOrPath
			local okS, resS = pcall(function() return sysOrPath:GetStarSystem() end)
			if okS then sys = resS end
		end
	elseif type(sysOrPath) == "table" and sysOrPath.x ~= nil then
		sp = deserializePath(sysOrPath)
		if sp then
			local okS, resS = pcall(function() return sp:GetStarSystem() end)
			if okS then sys = resS end
		end
	end
	if not sp and sys then sp = sys.path end
	if not sp then return true end

	if sys and sys.GetStationPaths then
		local okSt, stPaths = pcall(function() return sys:GetStationPaths() end)
		if okSt and stPaths and #stPaths > 0 then
			return true
		end
	end
	if Game.GetConstructedStations then
		local sysOnly = sp.SystemOnly and sp:SystemOnly() or sp
		local okCs, csList = pcall(Game.GetConstructedStations, sysOnly)
		if okCs and csList and #csList > 0 then
			return true
		end
	end
	local sysKey = sameSystemKey(sp)
	if sysKey and isSystemTargetedByProject(sysKey) then
		return true
	end
	return false
end

function MacroGalaxyEngine.ScoreExpansionProspect(sysOrPath, preferredCategory)
	if not sysOrPath then return nil end
	local sys = sysOrPath
	if (type(sysOrPath) == "userdata" or type(sysOrPath) == "table") and sysOrPath.GetStarSystem then
		local okS, resS = pcall(function() return sysOrPath:GetStarSystem() end)
		if not okS or not resS then return nil end
		sys = resS
	elseif type(sysOrPath) == "table" and sysOrPath.x ~= nil then
		local sp = deserializePath(sysOrPath)
		if not sp then return nil end
		local okS, resS = pcall(function() return sp:GetStarSystem() end)
		if not okS or not resS then return nil end
		sys = resS
	end

	if not sys or not sys.path then return nil end
	if MacroGalaxyEngine.IsSiteClaimedOrExcluded(sys) then
		return nil
	end

	local okBodies, bodyPaths = pcall(function() return sys:GetBodyPaths() end)
	if not okBodies or not bodyPaths or #bodyPaths == 0 then
		return nil
	end

	local colonialScore, colonialBodyIdx, colonialLandable = 0, 0, false
	local miningScore, miningBodyIdx = 0, 0
	local fuelScore, fuelBodyIdx = 0, 0
	local scienceScore, scienceBodyIdx = 0, 0
	local starCount = 0

	for _, bp in ipairs(bodyPaths) do
		local okB, sb = pcall(function() return bp:GetSystemBody() end)
		if okB and sb then
			local bType = sb.type or ""
			local sType = sb.superType or ""
			local bi = (bp.bodyIndex or 0)
			if sType == "STAR" then
				starCount = starCount + 1
				if EXOTIC_STAR_TYPES[bType] then
					if 85 > scienceScore then
						scienceScore = 85
						scienceBodyIdx = bi
					end
				end
			elseif bType == "PLANET_TERRESTRIAL" then
				local life = sb.life or 0
				local water = sb.volatileLiquid or 0
				local atmos = sb.volatileGas or 0
				local temp = sb.averageTemp or 0
				local grav = sb.gravity or 9.8
				local met = sb.metallicity or 0
				local canLand = grav <= 22.0

				local cScore = 0
				if life > 0.1 then
					cScore = 100
				elseif water > 0.1 and atmos > 0.05 then
					cScore = 70
				elseif temp >= 200 and temp <= 370 and canLand then
					cScore = 35
				end
				if cScore > colonialScore then
					colonialScore = cScore
					colonialBodyIdx = bi
					colonialLandable = canLand
				end

				if sb.hasRings and 30 > miningScore then
					miningScore = 30
					miningBodyIdx = bi
				elseif met > 0.35 and 25 > miningScore then
					miningScore = 25
					miningBodyIdx = bi
				end
				if (temp > 650 or atmos > 2.5) and 25 > scienceScore then
					scienceScore = 25
					scienceBodyIdx = bi
				end
			elseif bType == "PLANET_GAS_GIANT" then
				local fSc = sb.hasRings and 75 or 55
				if fSc > fuelScore then
					fuelScore = fSc
					fuelBodyIdx = bi
				end
				if sb.hasRings and 35 > miningScore then
					miningScore = 35
					miningBodyIdx = bi
				elseif 20 > miningScore then
					miningScore = 20
					miningBodyIdx = bi
				end
			elseif bType == "PLANET_ASTEROID" then
				local met = sb.metallicity or 0
				if met > 0.30 and 28 > miningScore then
					miningScore = 28
					miningBodyIdx = bi
				end
			end
		end
	end

	if starCount >= 2 then
		scienceScore = scienceScore + 15
	end

	local bestScore = math.max(colonialScore, miningScore, scienceScore, fuelScore)
	if bestScore < 25 then
		return nil
	end

	local chosenCat = preferredCategory
	if chosenCat == "FUEL" and fuelScore < 40 then chosenCat = nil end
	if chosenCat == "COLONIAL" and colonialScore < 25 then chosenCat = nil end
	if chosenCat == "MINING" and miningScore < 25 then chosenCat = nil end
	if chosenCat == "SCIENCE" and scienceScore < 25 then chosenCat = nil end

	local tier, category, bodyIdx, stType, modelName, summary
	if chosenCat == "FUEL" then
		tier = 2
		category = "FUEL"
		bodyIdx = fuelBodyIdx
		stType = "orbital"
		modelName = "orbital_station_industrial"
		summary = "Gas Giant Hydrogen / Fuel Refinery Site"
		bestScore = fuelScore
	elseif (chosenCat == "COLONIAL") or (not chosenCat and colonialScore >= miningScore and colonialScore >= scienceScore) then
		tier = 3
		category = "COLONIAL"
		bodyIdx = colonialBodyIdx
		if colonialLandable then
			stType = "surface"
			modelName = ""
		else
			stType = "orbital"
			modelName = "orbital_station_2-5k"
		end
		summary = (colonialScore >= 90) and "Habitable Biosphere World" or "Temperate Colonial Candidate"
	elseif (chosenCat == "MINING") or (not chosenCat and miningScore >= scienceScore) then
		tier = 2
		category = "MINING"
		bodyIdx = miningBodyIdx
		stType = "orbital"
		modelName = "orbital_station_industrial"
		summary = "High-Yield Ring / Ore Extraction Site"
	else
		tier = 1
		category = "SCIENCE"
		bodyIdx = scienceBodyIdx
		stType = "orbital"
		modelName = "orbital_station_outpost"
		summary = (scienceScore >= 80) and "Exotic Stellar Anomaly" or "Frontier Scientific Survey Site"
	end

	return {
		systemPath = serializePath(sys.path:SystemOnly()),
		systemName = sys.name or "Unknown System",
		score = bestScore,
		tier = tier,
		category = category,
		bestBodyIndex = bodyIdx or 0,
		stationType = stType,
		modelName = modelName,
		summary = summary,
	}
end

local function findNearestFactionEntity(factionName, targetPath)
	if not Game.GetFactions then return factionName, math.huge end
	local okF, rawFactions = pcall(Game.GetFactions)
	if not okF or type(rawFactions) ~= "table" then return factionName, math.huge end

	local isMaj = getFactionTierInfo(factionName)
	local bestMinor, bestMinorDist = nil, math.huge
	local ownDist = math.huge

	for _, f in ipairs(rawFactions) do
		if f and f.name and f.hasHomeworld and f.homeworld and not isStatelessFaction(f.name) then
			if not (Game.IsFactionEliminated and Game.IsFactionEliminated(f.name)) then
				local d = distanceBetweenPathsLy(f.homeworld, targetPath)
				if f.name == factionName then
					ownDist = d
				elseif isMaj and f.parentFaction == factionName and d < bestMinorDist then
					bestMinorDist = d
					bestMinor = f.name
				end
			end
		end
	end

	return bestMinor, bestMinorDist, ownDist
end

local function findNearestStagingDepot(factionName, targetPath)
	local entries = resolveFactionSystems(factionName)
	if #entries == 0 then
		local _, parentFac = getFactionTierInfo(factionName)
		if parentFac then
			entries = resolveFactionSystems(parentFac)
		end
	end
	if #entries == 0 then return nil end

	local bestEntry = nil
	local bestDist = math.huge
	for _, e in ipairs(entries) do
		if e.path then
			local d = distanceBetweenPathsLy(e.path, targetPath)
			if d < bestDist then
				bestDist = d
				bestEntry = e
			end
		end
	end
	if not bestEntry or not bestEntry.path then return nil end

	local okSys, sys = pcall(function() return bestEntry.path:GetStarSystem() end)
	if not okSys or not sys then return nil end
	local okSt, stPaths = pcall(function() return sys:GetStationPaths() end)
	if not okSt or not stPaths or #stPaths == 0 then return nil end

	local stPath = stPaths[1]
	local okB, stBody = pcall(function() return stPath:GetSystemBody() end)
	return {
		systemName = bestEntry.name,
		systemPath = serializePath(bestEntry.path),
		stationPath = {
			x = stPath.sectorX,
			y = stPath.sectorY,
			z = stPath.sectorZ,
			i = stPath.systemIndex,
			b = stPath.bodyIndex or 0,
		},
		stationName = (okB and stBody and stBody.name) or (bestEntry.name .. " Depot"),
		distanceLy = bestDist,
	}
end

function MacroGalaxyEngine.SubmitCartographyProspect(factionName, sysPath, sysName, opts)
	opts = opts or {}
	if not factionName or isStatelessFaction(factionName) then return false, nil, "Stateless faction" end
	if collapsedFactions[factionName] or (Game.IsFactionEliminated and Game.IsFactionEliminated(factionName)) then
		return false, nil, "Faction collapsed"
	end

	local sp = deserializePath(sysPath)
	if not sp then return false, nil, "Invalid system path" end

	local prospect = MacroGalaxyEngine.ScoreExpansionProspect(sp)
	if not prospect then
		return false, nil, "System already inhabited or low strategic value"
	end

	local sysKey = sameSystemKey(prospect.systemPath)
	if isSystemTargetedByProject(sysKey) then
		return false, nil, "Expansion project already active"
	end

	local isMaj = getFactionTierInfo(factionName)
	local bestMinor, minorDist, ownDist = findNearestFactionEntity(factionName, sp)

	local targetFaction = factionName
	local isDistantOutpost = false
	if isMaj then
		if bestMinor and minorDist <= 45.0 then
			targetFaction = bestMinor
		elseif ownDist >= 80.0 and ownDist <= 350.0 and (prospect.category == "SCIENCE" or prospect.score >= 60) then
			targetFaction = factionName
			isDistantOutpost = true
			prospect.tier = 1
			prospect.category = "SCIENCE"
			prospect.stationType = "orbital"
			prospect.modelName = "orbital_station_outpost"
		elseif ownDist > 65.0 then
			return false, nil, "System outside regional expansion range"
		end
	else
		if ownDist > 65.0 then
			return false, nil, "System outside frontier expansion range"
		end
	end

	prospect.isDistantOutpost = isDistantOutpost
	prospect.playerSurveyed = opts.playerSurveyed == true
	prospect.submittedAt = Game.time or 0

	expansionProspects[targetFaction] = expansionProspects[targetFaction] or {}
	local q = expansionProspects[targetFaction]
	for _, existing in ipairs(q) do
		if sameSystemKey(existing.systemPath) == sysKey then
			if prospect.playerSurveyed then
				existing.playerSurveyed = true
			end
			return true, targetFaction, existing
		end
	end

	table.insert(q, prospect)
	table.sort(q, function(a, b)
		if (a.playerSurveyed == true) ~= (b.playerSurveyed == true) then
			return a.playerSurveyed == true
		end
		return (a.score or 0) > (b.score or 0)
	end)
	while #q > 6 do
		table.remove(q)
	end

	return true, targetFaction, prospect
end

local function launchExpansionProject(factionName, prospect, now, dateStr)
	if not factionName or not prospect or not prospect.systemPath then return nil end
	local sysKey = sameSystemKey(prospect.systemPath)
	if not sysKey or isSystemTargetedByProject(sysKey) then return nil end

	local targetSp = deserializePath(prospect.systemPath)
	if not targetSp or MacroGalaxyEngine.IsSiteClaimedOrExcluded(targetSp) then return nil end

	local depot = findNearestStagingDepot(factionName, targetSp)
	if not depot then return nil end

	local tier = math.max(1, math.min(3, prospect.tier or 1))
	local template = TIER_MANIFEST_TEMPLATES[tier] or TIER_MANIFEST_TEMPLATES[1]
	local manifest = {}
	local totalRequired = 0
	for _, item in ipairs(template) do
		manifest[item.commodity] = {
			commodity = item.commodity,
			required = item.required,
			delivered = 0,
		}
		totalRequired = totalRequired + item.required
	end

	local _, parentFac = getFactionTierInfo(factionName)
	local stationName = buildStationNameForProspect(prospect.systemName, tier, prospect.category, prospect.isDistantOutpost)
	local proj = {
		id = string.format("exp_%d_%s_%s", math.floor(now), factionName:gsub("%s+", "_"), sysKey),
		factionName = factionName,
		parentFaction = parentFac,
		targetName = prospect.systemName,
		targetPath = prospect.systemPath,
		targetSummary = prospect.summary or "Frontier Prospect",
		parentBodyIndex = prospect.bestBodyIndex or 0,
		tier = tier,
		category = prospect.category or "SCIENCE",
		stationType = prospect.stationType or "orbital",
		modelName = prospect.modelName or "orbital_station_outpost",
		stationName = stationName,
		isDistantOutpost = prospect.isDistantOutpost == true,
		playerSurveyed = prospect.playerSurveyed == true,
		stagingSystemName = depot.systemName,
		stagingSystemPath = depot.systemPath,
		stagingStationPath = depot.stationPath,
		stagingStationName = depot.stationName,
		distanceLy = depot.distanceLy or 12.0,
		manifest = manifest,
		totalRequiredTons = totalRequired,
		playerDeliveredTons = 0,
		status = "STAGING",
		progress = 0.0,
		convoyProgress = 0.0,
		convoyHealth = 100.0,
		startedAt = now,
	}

	table.insert(expansionProjects, proj)

	local tierLabel = proj.isDistantOutpost and "Distant Science Outpost"
		or (tier == 3 and "Colonial Starport" or (tier == 2 and "Mining Hub" or "Frontier Outpost"))
	InterCast.AddArticle({
		id = "art_exp_start_" .. proj.id,
		category = "FRONTIER",
		tier = (tier >= 3 or proj.isDistantOutpost) and "MAJOR" or "REGIONAL",
		factionName = factionName,
		threadId = "exp_" .. tostring(proj.id),
		threadTitle = string.format("%s Expansion: %s", tostring(factionName), tostring(proj.targetName)),
		beatIndex = 1,
		headline = string.format("EXPANSION CHARTER: %s COMMISSIONS %s IN %s", string.upper(factionName), string.upper(tierLabel), string.upper(proj.targetName)),
		system = proj.stagingSystemName,
		systemPath = deserializePath(proj.stagingSystemPath),
		date = dateStr or formatCurrentDate(),
		bureau = "InterCast Frontier Cartography Desk",
		summary = string.format("%s opened a %s construction staging depot at %s (%s) to settle %s.",
			factionName, tierLabel, proj.stagingStationName, proj.stagingSystemName, proj.targetName),
		body = string.format("Chartered surveyors have approved %s (%s) for permanent %s construction. %s logistics has designated %s in %s as the primary Construction Staging Depot, opening high-margin supply tenders for structural alloys, machinery, and life-support hardware.%s",
			proj.targetName, proj.targetSummary, tierLabel, factionName, proj.stagingStationName, proj.stagingSystemName,
			proj.playerSurveyed and " Independent Commander cartography data was credited with identifying the site." or ""),
		urgent = false,
	})

	return proj
end

local function completeExpansionProject(proj, now, dateStr)
	if not proj or not proj.targetPath then return false end
	local targetSp = deserializePath(proj.targetPath)
	if not targetSp then return false end

	if Game.RegisterConstructedStation then
		pcall(Game.RegisterConstructedStation, {
			systemPath = targetSp,
			parentBodyIndex = proj.parentBodyIndex or 0,
			stationType = proj.stationType or "orbital",
			modelName = proj.modelName or "",
			stationName = proj.stationName,
			ownerFaction = proj.factionName,
			createdTime = now,
		})
	end

	local pe = getPoliticsEngine()
	if pe and pe.OnExpansionCompleted then
		pcall(pe.OnExpansionCompleted, proj, now)
	end

	local borderNote = ""
	if proj.isDistantOutpost then
		table.insert(distantOutposts, {
			systemName = proj.targetName,
			systemPath = proj.targetPath,
			stationName = proj.stationName,
			ownerFaction = proj.factionName,
			createdAt = now,
			flipped = false,
		})
	else
		local boost = (proj.tier == 3 and 1.15) or (proj.tier == 2 and 0.75) or 0.45
		if Game.AdjustFactionRadius then
			pcall(Game.AdjustFactionRadius, proj.factionName, boost)
		end

		local isMajSelf, parentFac, ownBloc = getFactionTierInfo(proj.factionName)
		if parentFac and not isMajSelf then
			-- Check if near a rival bloc; raise border tension or grow parent Major Power
			local treatyBlocked = false
			local rivalNear = nil
			if Game.GetFactions then
				local okF, rawFactions = pcall(Game.GetFactions)
				if okF and type(rawFactions) == "table" then
					for _, f in ipairs(rawFactions) do
						if f and f.name and f.hasHomeworld and f.homeworld and not isStatelessFaction(f.name) then
							local _, _, theirBloc = getFactionTierInfo(f.name)
							if theirBloc ~= ownBloc and theirBloc ~= "Independent" then
								local d = distanceBetweenPathsLy(targetSp, f.homeworld)
								if d <= (f.radius or 25.0) + 28.0 then
									rivalNear = theirBloc
									if isTreatyActive(ownBloc, theirBloc) then
										treatyBlocked = true
									end
									raiseBorderTension(ownBloc, theirBloc, 22, dateStr)
									break
								end
							end
						end
					end
				end
			end

			if rivalNear and not isTreatyActive(ownBloc, rivalNear) then
				local tVal = borderTension[makeTruceKey(ownBloc, rivalNear)] or 0
				if tVal >= 60 and countActiveTerritorialWars() < getMaxTerritorialWars() then
					seedEmergentCrisis(nil, { factionName = proj.factionName, preferFrontline = true, forcedType = "BLOCKADE", seedSalt = 71 })
					borderNote = string.format(" Frontier encroachment sparked a Border War standoff with %s!", rivalNear)
				end
			end

			if not treatyBlocked and Game.AdjustFactionRadius then
				pcall(Game.AdjustFactionRadius, parentFac, boost * 0.45)
				invalidateFactionCache(parentFac)
			end
		end
	end

	if Game.RefreshGalaxyBorders then
		pcall(Game.RefreshGalaxyBorders)
	end
	invalidateFactionCache(proj.factionName)

	local st = ensureGeoStats(proj.factionName)
	if st then
		st.gains = st.gains + 1
	end
	pushGeoHistory(proj.factionName, string.format("Constructed %s in %s.", proj.stationName, proj.targetName))

	-- Finder's Charter Royalty Payout
	local charterNote = ""
	if proj.playerSurveyed then
		local royalty = (proj.tier == 3 and 75000) or (proj.tier == 2 and 35000) or 15000
		local okPS, PlayerState = pcall(require, 'PlayerState')
		if okPS and PlayerState and PlayerState.AddMoney then
			PlayerState.AddMoney(royalty)
		end
		local okFS, FactionStanding = pcall(require, 'FactionStanding')
		if okFS and FactionStanding and FactionStanding.Adjust then
			pcall(FactionStanding.Adjust, proj.factionName, 10)
		end
		local okFL, FlightLog = pcall(require, 'modules.FlightLog.FlightLog')
		if okFL and FlightLog and FlightLog.RecordTransaction then
			FlightLog.RecordTransaction({
				category = "CARTOGRAPHY",
				title = string.format("Finder's Charter Royalty: %s (+%s)", proj.targetName, Format.Money(royalty, false)),
				amount = royalty,
				details = {
					{ "Commissioned Station", proj.stationName },
					{ "System", proj.targetName },
					{ "Sponsor Faction", proj.factionName },
					{ "Charter Bonus", Format.Money(royalty, false) },
				},
				note = string.format("Finder's Charter royalty paid for charting %s.", proj.targetName)
			})
		end
		local okComms, Comms = pcall(require, 'Comms')
		if okComms and Comms and Comms.ImportantMessage then
			Comms.ImportantMessage(
				string.format("Finder's Charter Royalty: +%s credited for %s (%s).", Format.Money(royalty, false), proj.stationName, proj.targetName),
				proj.factionName .. " Cartographic Directorate"
			)
		end
		charterNote = " First-surveyor Finder's Charter credits awarded to independent Commander."
	end

	InterCast.AddArticle({
		id = "art_exp_done_" .. proj.id .. "_" .. tostring(math.floor(now)),
		category = "FRONTIER",
		tier = (proj.tier and proj.tier >= 3 or proj.isDistantOutpost) and "MAJOR" or "REGIONAL",
		factionName = proj.factionName,
		threadId = "exp_" .. tostring(proj.id),
		threadTitle = string.format("%s Expansion: %s", tostring(proj.factionName), tostring(proj.targetName)),
		beatIndex = 6,
		headline = string.format("NEW STATION COMMISSIONED: %s OPENS IN %s", string.upper(proj.stationName), string.upper(proj.targetName)),
		system = proj.targetName,
		systemPath = targetSp,
		date = dateStr or formatCurrentDate(),
		bureau = "InterCast Galactic Expansion Desk",
		summary = string.format("%s successfully deployed %s in %s.%s%s",
			proj.factionName, proj.stationName, proj.targetName, borderNote, charterNote),
		body = string.format("Following the arrival of the %s Builder Convoy from %s, %s is now operational in %s (%s). Docking berths, navigation beacons, and frontier commodity exchanges are live.%s%s",
			proj.factionName, proj.stagingSystemName, proj.stationName, proj.targetName, proj.targetSummary, borderNote, charterNote),
		urgent = (borderNote ~= ""),
	})

	return true
end

local function getSectorEntries(sx, sy, sz)
	if Game.GetSectorPaths then
		local ok, entries = pcall(Game.GetSectorPaths, sx, sy, sz)
		if ok and type(entries) == "table" then
			return entries
		end
	elseif Game.GetSector then
		local okSec, sec = pcall(function() return Game.GetSector(SystemPath.New(sx, sy, sz)) end)
		if okSec and sec and sec.m_systems then
			local entries = {}
			for idx = 0, #sec.m_systems - 1 do
				local sysObj = sec.m_systems[idx]
				local sp = SystemPath.New(sx, sy, sz, idx)
				local pop = (sysObj and sysObj.population) or 0
				table.insert(entries, {
					path = sp,
					name = sysObj and sysObj.name or nil,
					inhabited = (pop > 0),
				})
			end
			return entries
		end
	end
	return nil
end

local function sampleNearbyUninhabitedSystems(anchorPath, maxDistSec, maxCandidates, rand)
	local out = {}
	if not anchorPath or (not Game.GetSectorPaths and not Game.GetSector) then return out end
	local ax = anchorPath.sectorX or 0
	local ay = anchorPath.sectorY or 0
	local az = anchorPath.sectorZ or 0
	local rad = math.max(1, maxDistSec or 3)
	for _ = 1, 8 do
		if #out >= maxCandidates then break end
		local sx = ax + rand:Integer(-rad, rad)
		local sy = ay + rand:Integer(-rad, rad)
		local sz = math.max(-6, math.min(6, az + rand:Integer(-1, 1)))
		local entries = getSectorEntries(sx, sy, sz)
		if entries and #entries > 0 then
			local uninhabited = {}
			for _, ent in ipairs(entries) do
				if ent and ent.path and not ent.inhabited then
					table.insert(uninhabited, ent.path)
				end
			end
			local tries = math.min(4, #uninhabited)
			for _ = 1, tries do
				if #out >= maxCandidates or #uninhabited == 0 then break end
				local pickIdx = rand:Integer(1, #uninhabited)
				local sp = table.remove(uninhabited, pickIdx)
				local okSys, sys = pcall(function() return sp:GetStarSystem() end)
				if okSys and sys and #sys:GetStationPaths() == 0 then
					table.insert(out, sys)
				end
			end
		end
	end
	return out
end

local function countQueuedProspects()
	local total = 0
	for _, q in pairs(expansionProspects or {}) do
		if type(q) == "table" then
			total = total + #q
		end
	end
	return total
end

local function seedIntendedExpansionProspects(targetTotal, now, dateStr, rand)
	targetTotal = targetTotal or 5
	if countQueuedProspects() >= targetTotal then return 0 end
	if not Game.GetFactions or (not Game.GetSectorPaths and not Game.GetSector) then return 0 end
	local okF, rawFactions = pcall(Game.GetFactions)
	if not okF or type(rawFactions) ~= "table" or #rawFactions == 0 then return 0 end

	local candidates = {}
	for _, f in ipairs(rawFactions) do
		if f and f.name and not isStatelessFaction(f.name) and f.hasHomeworld and f.homeworld
			and not collapsedFactions[f.name]
			and not (Game.IsFactionEliminated and Game.IsFactionEliminated(f.name)) then
			local q = expansionProspects[f.name]
			if not q or #q == 0 then
				table.insert(candidates, f)
			end
		end
	end
	if #candidates == 0 then return 0 end

	local added = 0
	local articlesSent = 0
	local attempts = math.min(#candidates, 10)
	for _ = 1, attempts do
		if countQueuedProspects() >= targetTotal or #candidates == 0 then break end
		local picked = table.remove(candidates, rand:Integer(1, #candidates))
		local entries = resolveFactionSystems(picked.name)
		local anchorPath = (#entries > 0 and entries[rand:Integer(1, #entries)].path) or picked.homeworld:SystemOnly()
		local nearUninhabited = sampleNearbyUninhabitedSystems(anchorPath, 3, 6, rand)
		local bestProspect = nil
		for _, candSys in ipairs(nearUninhabited) do
			if candSys and not isSystemTargetedByProject(sameSystemKey(candSys.path)) then
				local sc = MacroGalaxyEngine.ScoreExpansionProspect(candSys)
				if sc and (not bestProspect or sc.score > bestProspect.score) then
					bestProspect = sc
				end
			end
		end
		if bestProspect then
			bestProspect.playerSurveyed = false
			bestProspect.submittedAt = now or (Game.time or 0)
			expansionProspects[picked.name] = expansionProspects[picked.name] or {}
			table.insert(expansionProspects[picked.name], bestProspect)
			added = added + 1
			if dateStr and articlesSent < 2 then
				articlesSent = articlesSent + 1
				local tierLabel = (bestProspect.tier == 3 and "Colonial Starport")
					or (bestProspect.tier == 2 and "Mining Hub") or "Frontier Outpost"
				local sysKey = sameSystemKey(bestProspect.systemPath) or tostring(bestProspect.systemName or "frontier")
				InterCast.AddArticle({
					id = string.format("art_exp_prosp_%s_%d", sysKey, math.floor(now or 0)),
					category = "FRONTIER",
					tier = (bestProspect.tier and bestProspect.tier >= 2) and "MAJOR" or "REGIONAL",
					factionName = picked.name,
					threadId = "exp_prospect_" .. tostring(sysKey),
					threadTitle = string.format("%s Survey: %s", tostring(picked.name), tostring(bestProspect.systemName)),
					beatIndex = 1,
					headline = string.format("SURVEY CHARTER FILED: %s TARGETS %s FOR NEW %s",
						string.upper(picked.name), string.upper(bestProspect.systemName), string.upper(tierLabel)),
					system = bestProspect.systemName,
					systemPath = deserializePath(bestProspect.systemPath),
					date = dateStr,
					bureau = "InterCast Frontier Cartography Desk",
					summary = string.format("%s cartography teams registered an intended %s claim in uninhabited %s.",
						picked.name, tierLabel, bestProspect.systemName),
					body = string.format("Official beacon filings show %s intends to establish a %s in %s (%s). Regional logistics brokers expect staging tenders to open once preliminary site telemetry clears review.",
						picked.name, tierLabel, bestProspect.systemName, bestProspect.summary or "Frontier Prospect"),
					urgent = false,
				})
			end
		end
	end
	return added
end

local function tryRunBackgroundSurveyors(deltaDays, frontPace, now, dateStr, bypassProbeThrottle)
	if frontPace <= 0.001 then return end
	if #expansionProjects >= MAX_ACTIVE_EXPANSION_PROJECTS then return end

	if not bypassProbeThrottle then
		surveyorAccum = surveyorAccum + deltaDays * math.max(0.25, frontPace)
		if surveyorAccum < 10.0 and #expansionProjects >= 2 then return end
		if surveyorAccum >= 10.0 then
			surveyorAccum = surveyorAccum - 10.0
		end
		if not canRunHeavyProbe(3.0) then return end
	end

	if not Game.GetFactions then return end
	local okF, rawFactions = pcall(Game.GetFactions)
	if not okF or type(rawFactions) ~= "table" or #rawFactions == 0 then return end

	local rand = Rand.New(math.floor(now) + #expansionProjects * 73 + 503)

	-- First prioritize factions with queued player-sold Cartography prospects
	for fname, q in pairs(expansionProspects) do
		if #q > 0 and not factionHasActiveProject(fname) and not collapsedFactions[fname] then
			if not (Game.IsFactionEliminated and Game.IsFactionEliminated(fname)) then
				local prospect = table.remove(q, 1)
				if prospect and not isSystemTargetedByProject(sameSystemKey(prospect.systemPath)) then
					local proj = launchExpansionProject(fname, prospect, now, dateStr)
					if proj then return end
				end
			end
		end
	end

	-- Otherwise pick a random eligible Minor Faction (or Major Power for a Distant Science Outpost)
	local minors = {}
	local majors = {}
	for _, f in ipairs(rawFactions) do
		if f and f.name and not isStatelessFaction(f.name) and f.hasHomeworld and f.homeworld
			and not collapsedFactions[f.name] and not factionHasActiveProject(f.name) then
			if not (Game.IsFactionEliminated and Game.IsFactionEliminated(f.name)) then
				if f.isMajor then
					table.insert(majors, f)
				elseif f.parentFaction and f.parentFaction ~= "" then
					table.insert(minors, f)
				end
			end
		end
	end

	local distantCount = 0
	for _, proj in ipairs(expansionProjects) do
		if proj.isDistantOutpost then distantCount = distantCount + 1 end
	end

	if #minors > 0 and (distantCount >= MAX_DISTANT_OUTPOST_PROJECTS or #majors == 0 or rand:Number(0, 1) < 0.80) then
		local picked = minors[rand:Integer(1, #minors)]
		local entries = resolveFactionSystems(picked.name)
		local anchorPath = (#entries > 0 and entries[rand:Integer(1, #entries)].path) or picked.homeworld:SystemOnly()
		local nearUninhabited = sampleNearbyUninhabitedSystems(anchorPath, 3, 10, rand)
		if #nearUninhabited > 0 then
			local bestProspect = nil
			for _, candSys in ipairs(nearUninhabited) do
				if candSys and not isSystemTargetedByProject(sameSystemKey(candSys.path)) then
					local sc = MacroGalaxyEngine.ScoreExpansionProspect(candSys)
					if sc and (not bestProspect or sc.score > bestProspect.score) then
						bestProspect = sc
					end
				end
			end
			if bestProspect then
				launchExpansionProject(picked.name, bestProspect, now, dateStr)
				return
			end
		end
	end

	-- Distant Science Outpost seeding (80–320 ly beyond Major Power borders)
	if #majors > 0 and distantCount < MAX_DISTANT_OUTPOST_PROJECTS and (Game.GetSectorPaths or Game.GetSector) then
		local pickedMaj = majors[rand:Integer(1, #majors)]
		local hw = pickedMaj.homeworld
		local ang = rand:Number(0, math.pi * 2)
		local distSec = rand:Integer(14, 34) -- ~112 to 272 ly
		local sx = math.floor((hw.sectorX or 0) + math.cos(ang) * distSec)
		local sy = math.floor((hw.sectorY or 0) + math.sin(ang) * distSec)
		local sz = math.max(-6, math.min(6, (hw.sectorZ or 0) + rand:Integer(-2, 2)))
		local entries = getSectorEntries(sx, sy, sz)
		if entries and #entries > 0 then
			local uninhabited = {}
			for _, ent in ipairs(entries) do
				if ent and ent.path and not ent.inhabited then
					table.insert(uninhabited, ent.path)
				end
			end
			local bestDistant = nil
			for i = 1, math.min(6, #uninhabited) do
				local pickIdx = rand:Integer(1, #uninhabited)
				local sp = table.remove(uninhabited, pickIdx)
				if not isSystemTargetedByProject(sameSystemKey(sp)) then
					local sc = MacroGalaxyEngine.ScoreExpansionProspect(sp)
					if sc and sc.score >= 30 and (not bestDistant or sc.score > bestDistant.score) then
						bestDistant = sc
					end
				end
			end
			if bestDistant then
				bestDistant.isDistantOutpost = true
				bestDistant.tier = 1
				bestDistant.category = "SCIENCE"
				bestDistant.stationType = "orbital"
				bestDistant.modelName = "orbital_station_outpost"
				launchExpansionProject(pickedMaj.name, bestDistant, now, dateStr)
			end
		end
	end

	if countQueuedProspects() < 3 then
		seedIntendedExpansionProspects(4, now, dateStr, rand)
	end
end

local function emitStagingEarlyBeat(proj, now, dateStr)
	if not proj or proj.milestone25Sent or (proj.progress or 0) < 25.0 or (proj.progress or 0) >= 50.0 then
		return
	end
	proj.milestone25Sent = true
	local seed = string.len(proj.id or "exp") + math.floor(proj.progress or 0)
	local angle = (seed % 3) + 1
	local hl, sum, body
	if angle == 1 then
		hl = string.format("CONTRACTOR BIDDING HEATS UP FOR %s %s", string.upper(proj.factionName), string.upper(proj.targetName))
		sum = string.format("Regional alloy syndicates compete for %s orbital construction tenders at %s.", proj.factionName, proj.stagingStationName)
		body = string.format("Procurement officers at %s (%s) opened competitive hull-truss tenders for %s in %s. Independent haulers report brisk spot demand for metal alloys and industrial machinery along the staging corridor.",
			proj.stagingStationName, proj.stagingSystemName, proj.stationName, proj.targetName)
	elseif angle == 2 then
		hl = string.format("DOCKWORKERS DEBATE %s EXPANSION LEVY AT %s", string.upper(proj.factionName), string.upper(proj.stagingSystemName))
		sum = string.format("Shipyard crews and local guilds weigh overtime quotas tied to %s's %s buildout.", proj.factionName, proj.targetName)
		body = string.format("Heavy prefabrication shifts for %s (%s) have strained berth capacity at %s, prompting port stewards and labor delegates to negotiate revised docking-fee schedules.",
			proj.stationName, proj.targetName, proj.stagingStationName)
	else
		hl = string.format("NEIGHBORING BLOCS EYE %s CHARTER IN %s", string.upper(proj.factionName), string.upper(proj.targetName))
		sum = string.format("Diplomatic envoys raised frontier jurisdiction questions over %s's planned station in %s.", proj.factionName, proj.targetName)
		body = string.format("As assembly ramps up at %s for %s's %s outpost, rival border monitors filed formal inquiries regarding navigation beacon rights and patrol corridors around %s.",
			proj.stagingStationName, proj.factionName, proj.stationName, proj.targetName)
	end
	InterCast.AddArticle({
		id = "art_exp_25_" .. proj.id,
		category = "FRONTIER",
		tier = "REGIONAL",
		factionName = proj.factionName,
		threadId = "exp_" .. tostring(proj.id),
		threadTitle = string.format("%s Expansion: %s", tostring(proj.factionName), tostring(proj.targetName)),
		beatIndex = 2,
		headline = hl,
		system = proj.stagingSystemName,
		systemPath = deserializePath(proj.stagingSystemPath),
		date = dateStr or formatCurrentDate(),
		bureau = "InterCast Frontier Logistics Desk",
		summary = sum,
		body = body,
		urgent = false,
	})
end

local function emitStagingHalfwayMilestone(proj, now, dateStr)
	if not proj or proj.milestone50Sent or (proj.progress or 0) < 50.0 or (proj.progress or 0) >= 100.0 then
		return
	end
	proj.milestone50Sent = true
	local topItem, topRem = nil, 0
	for cname, mItem in pairs(proj.manifest or {}) do
		local rem = math.max(0, (mItem.required or 0) - (mItem.delivered or 0))
		if rem > topRem then
			topRem = rem
			topItem = cname
		end
	end
	local needNote = topItem and string.format(" Top manifest shortfall: %dt %s.", topRem, topItem:gsub("_", " ")) or ""
	InterCast.AddArticle({
		id = "art_exp_50_" .. proj.id,
		category = "FRONTIER",
		tier = "REGIONAL",
		factionName = proj.factionName,
		threadId = "exp_" .. tostring(proj.id),
		threadTitle = string.format("%s Expansion: %s", tostring(proj.factionName), tostring(proj.targetName)),
		beatIndex = 3,
		headline = string.format("DEPOT HALFWAY MARK: %s QUARTERMASTERS SEEK FINAL CARGO FOR %s", string.upper(proj.stagingSystemName), string.upper(proj.targetName)),
		system = proj.stagingSystemName,
		systemPath = deserializePath(proj.stagingSystemPath),
		date = dateStr or formatCurrentDate(),
		bureau = "InterCast Frontier Logistics Desk",
		summary = string.format("%s construction staging at %s passed its halfway assembly milestone.%s",
			proj.targetName, proj.stagingStationName, needNote),
		body = string.format("Half of the prefabricated hull trusses and habitat modules for %s (%s) have cleared assembly at %s. Independent haulers and fleet captains are offered +35%%–+55%% scarcity margins on remaining manifest deliveries.%s",
			proj.stationName, proj.targetName, proj.stagingStationName, needNote),
		urgent = false,
	})
end

local function emitStagingLateBeat(proj, now, dateStr)
	if not proj or proj.milestone75Sent or (proj.progress or 0) < 75.0 or (proj.progress or 0) >= 100.0 then
		return
	end
	proj.milestone75Sent = true
	local seed = string.len(proj.targetName or "T") + math.floor(proj.progress or 0)
	local angle = (seed % 3) + 1
	local hl, sum, body, urgent
	if angle == 1 then
		hl = string.format("LIFE-SUPPORT AUDIT CLEARS FINAL HURDLE FOR %s", string.upper(proj.stationName))
		sum = string.format("Safety inspectors signed off on habitat seals for %s's %s bound for %s.", proj.factionName, proj.stationName, proj.targetName)
		body = string.format("Following brief delays over atmospheric scrubber certification at %s, %s engineering leads cleared %s's pressurized core for final convoy integration.",
			proj.stagingStationName, proj.factionName, proj.stationName)
		urgent = false
	elseif angle == 2 then
		hl = string.format("CORSAIR SCOUTS SPOTTED NEAR %s STAGING CORRIDOR", string.upper(proj.stagingSystemName))
		sum = string.format("Security patrols tightened escort rules ahead of %s's %s convoy departure.", proj.factionName, proj.targetName)
		body = string.format("Long-range pickets detected unmarked raider transponders shadowing freighters out of %s as %s prepares to dispatch constructor tugs to %s.",
			proj.stagingStationName, proj.factionName, proj.targetName)
		urgent = true
	else
		hl = string.format("PREFAB BREAKTHROUGH SPEEDS %s BUILD AT %s", string.upper(proj.targetName), string.upper(proj.stagingStationName))
		sum = string.format("Modular docking-ring welding finished ahead of schedule for %s's %s project.", proj.factionName, proj.targetName)
		body = string.format("Automated gantry teams at %s completed primary docking-ring alignment for %s ahead of projections, clearing the way for final tug assembly toward %s.",
			proj.stagingStationName, proj.stationName, proj.targetName)
		urgent = false
	end
	InterCast.AddArticle({
		id = "art_exp_75_" .. proj.id,
		category = urgent and "FRONTLINE" or "FRONTIER",
		tier = "REGIONAL",
		factionName = proj.factionName,
		threadId = "exp_" .. tostring(proj.id),
		threadTitle = string.format("%s Expansion: %s", tostring(proj.factionName), tostring(proj.targetName)),
		beatIndex = 4,
		headline = hl,
		system = proj.stagingSystemName,
		systemPath = deserializePath(proj.stagingSystemPath),
		date = dateStr or formatCurrentDate(),
		bureau = "InterCast Frontier Logistics Desk",
		summary = sum,
		body = body,
		urgent = urgent,
	})
end

local function tickExpansionProjects(deltaDays, frontPace, now, dateStr)
	if frontPace <= 0.001 then frontPace = 0.25 end
	local toRemove = {}

	for idx, proj in ipairs(expansionProjects) do
		if proj.status == "STAGING" then
			local peMod = 1.0
			local pe = getPoliticsEngine()
			if pe and pe.GetProjectStagingModifier then
				local okMod, mVal = pcall(pe.GetProjectStagingModifier, proj)
				if okMod and type(mVal) == "number" and mVal > 0 then
					peMod = mVal
				end
			end
			local baseRate = (proj.tier == 3 and 1.6) or (proj.tier == 2 and 2.2) or 3.1
			local stepPct = deltaDays * baseRate * frontPace * (proj.stagingSpeedMult or 1.0) * peMod
			proj.progress = math.min(100.0, (proj.progress or 0.0) + stepPct)

			-- Advance NPC trickle across manifest items proportionally
			local targetRatio = proj.progress / 100.0
			for _, mItem in pairs(proj.manifest or {}) do
				local npcFloor = math.floor((mItem.required or 0) * targetRatio)
				if (mItem.delivered or 0) < npcFloor then
					mItem.delivered = npcFloor
				end
			end

			if proj.progress >= 25.0 and proj.progress < 50.0 then
				emitStagingEarlyBeat(proj, now, dateStr)
			end
			if proj.progress >= 50.0 and proj.progress < 100.0 then
				emitStagingHalfwayMilestone(proj, now, dateStr)
			end
			if proj.progress >= 75.0 and proj.progress < 100.0 then
				emitStagingLateBeat(proj, now, dateStr)
			end

			if proj.progress >= 100.0 then
				proj.status = "CONVOY_TRANSIT"
				proj.convoyProgress = 0.0
				proj.convoyHealth = 100.0
				if pe and pe.OnDirectiveProjectProgress then
					pcall(pe.OnDirectiveProjectProgress, proj, now)
				end
				InterCast.AddArticle({
					id = "art_convoy_launch_" .. proj.id .. "_" .. tostring(math.floor(now)),
					category = "FRONTLINE",
					tier = "REGIONAL",
					factionName = proj.factionName,
					threadId = "exp_" .. tostring(proj.id),
					threadTitle = string.format("%s Expansion: %s", tostring(proj.factionName), tostring(proj.targetName)),
					beatIndex = 5,
					headline = string.format("BUILDER CONVOY DISPATCHED: %s -> %s", string.upper(proj.stagingSystemName), string.upper(proj.targetName)),
					system = proj.stagingSystemName,
					systemPath = deserializePath(proj.stagingSystemPath),
					date = dateStr or formatCurrentDate(),
					bureau = "InterCast Frontier Logistics Desk",
					summary = string.format("%s Builder Convoy departed %s bound for %s. Escort & privateer window active.",
						proj.factionName, proj.stagingStationName, proj.targetName),
					body = string.format("Staging manifests at %s are complete. Heavy constructor freighters carrying prefabricated orbital modules have cleared departure lanes for %s. Security advisories warn of corsair and rival raider activity along the corridor.",
						proj.stagingStationName, proj.targetName),
					urgent = false,
				})
			end
		elseif proj.status == "CONVOY_TRANSIT" then
			proj.convoyProgress = math.min(100.0, (proj.convoyProgress or 0.0) + deltaDays * 25.0)
			if proj.convoyProgress >= 100.0 then
				-- Deterministic OOS convoy transit resolution
				local pirateMult = UniverseOptions.GetValue("pirateActivity") or 1.0
				local risk = math.min(0.30, 0.10 * pirateMult)
				local rand = Rand.New(math.floor(now) + idx * 131 + string.len(proj.targetName or "X") * 17)
				if pirateMult > 0.01 and rand:Number(0, 1) < risk then
					proj.status = "STAGING"
					proj.progress = 65.0
					proj.convoyProgress = 0.0
					local peRaid = getPoliticsEngine()
					if peRaid and peRaid.OnDirectiveProjectProgress then
						pcall(peRaid.OnDirectiveProjectProgress, proj, now)
					end
					InterCast.AddArticle({
						id = "art_convoy_raid_" .. proj.id .. "_" .. tostring(math.floor(now)),
						category = "FRONTLINE",
						tier = "MAJOR",
						factionName = proj.factionName,
						threadId = "exp_" .. tostring(proj.id),
						threadTitle = string.format("%s Expansion: %s", tostring(proj.factionName), tostring(proj.targetName)),
						headline = string.format("BUILDER CONVOY RAIDED: %s EXPANSION STALLED", string.upper(proj.targetName)),
						system = proj.stagingSystemName,
						systemPath = deserializePath(proj.stagingSystemPath),
						date = dateStr or formatCurrentDate(),
						bureau = "InterCast Frontier Security Desk",
						summary = string.format("Hostile raiders intercepted the %s Builder Convoy en route to %s, forcing emergency restaging at %s.",
							proj.factionName, proj.targetName, proj.stagingStationName),
						body = string.format("Armed corsairs ambushed the unescorted %s constructor flotilla near %s, destroying structural trusses and forcing surviving tugs back to %s for emergency restaging.",
							proj.factionName, proj.targetName, proj.stagingStationName),
						urgent = true,
					})
				else
					completeExpansionProject(proj, now, dateStr)
					table.insert(toRemove, idx)
				end
			end
		end
	end

	for i = #toRemove, 1, -1 do
		table.remove(expansionProjects, toRemove[i])
	end
end

local function tryAdvanceIndependentDiplomacy(deltaDays, geoScale, now, dateStr)
	if geoScale <= 0.001 then return end
	diplomacyAccum = diplomacyAccum + deltaDays * geoScale
	if diplomacyAccum < 40.0 then return end
	diplomacyAccum = diplomacyAccum - 40.0

	if not Game.GetFactions or not Game.SetFactionHierarchy then return end
	local okF, rawFactions = pcall(Game.GetFactions)
	if not okF or type(rawFactions) ~= "table" then return end

	local majors = {}
	local indeps = {}
	for _, f in ipairs(rawFactions) do
		if f and f.name and f.hasHomeworld and f.homeworld and not isStatelessFaction(f.name)
			and not (Game.IsFactionEliminated and Game.IsFactionEliminated(f.name)) then
			if f.isMajor then
				table.insert(majors, f)
			elseif not f.parentFaction or f.parentFaction == "" then
				table.insert(indeps, f)
			end
		end
	end
	if #majors == 0 or #indeps == 0 then return end

	local rand = Rand.New(math.floor(now) + 8819)
	local pickedIndep = indeps[rand:Integer(1, #indeps)]
	local bestMaj, bestDist = nil, math.huge
	for _, m in ipairs(majors) do
		local d = distanceBetweenPathsLy(pickedIndep.homeworld, m.homeworld)
		if d <= (m.radius or 50.0) + 45.0 and d < bestDist and not isTruceActive(pickedIndep.name, m.name) then
			bestDist = d
			bestMaj = m
		end
	end
	if not bestMaj then return end

	if rand:Number(0, 1) < 0.55 then
		-- Peaceful Incorporation Charter
		local okH = pcall(Game.SetFactionHierarchy, pickedIndep.name, false, bestMaj.name)
		if okH then
			if Game.RefreshGalaxyBorders then pcall(Game.RefreshGalaxyBorders) end
			invalidateFactionCache(pickedIndep.name)
			invalidateFactionCache(bestMaj.name)
			pushGeoHistory(pickedIndep.name, string.format("Signed incorporation charter with %s.", bestMaj.name))
			pushGeoHistory(bestMaj.name, string.format("Incorporated %s as a federated minor faction.", pickedIndep.name))
			InterCast.AddArticle({
				id = "art_incorp_" .. pickedIndep.name .. "_" .. tostring(math.floor(now)),
				category = "POLITICS",
				headline = string.format("INCORPORATION CHARTER: %s JOINS %s SPHERE", string.upper(pickedIndep.name), string.upper(bestMaj.name)),
				system = bestMaj.name,
				date = dateStr or formatCurrentDate(),
				bureau = "InterCast Diplomatic Desk",
				summary = string.format("%s has peacefully ratified a frontier protectorate treaty with %s.", pickedIndep.name, bestMaj.name),
				body = string.format("Trade envoys from %s and %s signed a mutual defense and customs integration charter, bringing %s under %s's regional umbrella.",
					bestMaj.name, pickedIndep.name, pickedIndep.name, bestMaj.name),
				urgent = false,
			})
		end
	else
		-- Hostile Annexation Attempt -> Blockade Crisis
		local targetCand = findContestedTargetForFaction(pickedIndep.name, false)
		if targetCand and not MacroGalaxyEngine.GetCrisisForSystem(targetCand.name) then
			targetCand.neighborFaction = bestMaj.name
			targetCand.isBorder = true
			createCrisisFromCandidate(targetCand, "BLOCKADE", rand)
		end
	end
end

local function tryAdvanceDistantOutpostIncidents(deltaDays, geoScale, now, dateStr)
	if geoScale <= 0.001 or #distantOutposts == 0 then return end
	outpostIncidentAccum = outpostIncidentAccum + deltaDays
	if outpostIncidentAccum < 60.0 then return end
	outpostIncidentAccum = outpostIncidentAccum - 60.0

	-- At most one active unrecovered incident at a time
	for _, outp in ipairs(distantOutposts) do
		if outp.flipped then return end
	end

	local rand = Rand.New(math.floor(now) + 4471)
	for _, outp in ipairs(distantOutposts) do
		if not outp.flipped and rand:Number(0, 1) < 0.025 then
			local sp = deserializePath(outp.systemPath)
			if sp and Game.SetSystemFaction then
				pcall(Game.SetSystemFaction, sp, "Independent")
				local pe = getPoliticsEngine()
				if pe and pe.OnSystemOwnershipChanged then
					pcall(pe.OnSystemOwnershipChanged, sp, "Independent", outp.ownerFaction, now)
				end
				if Game.RefreshGalaxyBorders then pcall(Game.RefreshGalaxyBorders) end
				outp.flipped = true
				outp.incidentType = (rand:Number(0, 1) < 0.5) and "MUTINY" or "SYNDICATE_RAID"
				local cType = (outp.incidentType == "MUTINY") and "INSURGENCY" or "PIRATE_RAID"
				createCrisisFromCandidate({
					name = outp.systemName,
					path = sp,
					factionName = outp.ownerFaction,
					isBorder = false,
					neighborFaction = nil,
					lawlessness = 0.65,
				}, cType, rand)
				InterCast.AddArticle({
					id = "art_outpost_flip_" .. outp.systemName .. "_" .. tostring(math.floor(now)),
					category = "FRONTLINE",
					headline = string.format("DEEP SPACE CRISIS: %s LOSES CONTACT WITH %s", string.upper(outp.ownerFaction), string.upper(outp.stationName)),
					system = outp.systemName,
					systemPath = sp,
					date = dateStr or formatCurrentDate(),
					bureau = "InterCast Deep Range Intelligence",
					summary = string.format("Isolated science outpost %s in %s has fallen to %s; reclamation bounties authorized.",
						outp.stationName, outp.systemName, outp.incidentType == "MUTINY" and "garrison mutiny" or "syndicate raiders"),
					body = string.format("Long-range telemetry from %s (%s) ceased following an armed takeover. %s authorities have revoked clearance and posted reclamation contracts for independent tactical wings.",
						outp.stationName, outp.systemName, outp.ownerFaction),
					urgent = true,
				})
				break
			end
		end
	end
end

function MacroGalaxyEngine.GetActiveExpansionProjects()
	return expansionProjects
end

function MacroGalaxyEngine.GetExpansionProjectsForFaction(factionName, includeChildMinors)
	local out = {}
	if not factionName then return out end
	for _, proj in ipairs(expansionProjects) do
		if proj.factionName == factionName or (includeChildMinors and proj.parentFaction == factionName) then
			table.insert(out, proj)
		end
	end
	return out
end

function MacroGalaxyEngine.GetStagingProjectForStation(stationPathOrSysName)
	if not stationPathOrSysName then return nil end
	local sKey = (type(stationPathOrSysName) == "userdata" and sameSystemKey(stationPathOrSysName))
		or (type(stationPathOrSysName) == "table" and sameSystemKey(stationPathOrSysName))
		or nil
	local lowerName = (type(stationPathOrSysName) == "string") and string.lower(stationPathOrSysName) or nil

	for _, proj in ipairs(expansionProjects) do
		if proj.status == "STAGING" then
			if sKey and sameSystemKey(proj.stagingSystemPath) == sKey then
				return proj
			elseif lowerName and proj.stagingSystemName and string.lower(proj.stagingSystemName) == lowerName then
				return proj
			end
		end
	end
	return nil
end

function MacroGalaxyEngine.GetExpansionProjectById(id)
	if not id then return nil end
	for _, proj in ipairs(expansionProjects) do
		if proj.id == id then return proj end
	end
	return nil
end

function MacroGalaxyEngine.GetDistantOutposts()
	return distantOutposts
end

function MacroGalaxyEngine.GetExpansionProspects()
	local out = {}
	local seen = {}

	local function getHomePath(factionName)
		if not factionName or not Game or not Game.GetFaction then return nil end
		local okF, fac = pcall(Game.GetFaction, factionName)
		if okF and fac and fac.hasHomeworld and fac.homeworld then
			return fac.homeworld
		end
		return nil
	end

	for factionName, q in pairs(expansionProspects or {}) do
		if type(q) == "table" then
			local fromPath = getHomePath(factionName)
			for _, pr in ipairs(q) do
				if pr and pr.systemPath then
					local k = tostring(factionName) .. "::" .. tostring(pr.systemName or "")
					if not seen[k] then
						seen[k] = true
						table.insert(out, {
							factionName = factionName,
							fromPath = fromPath,
							targetName = pr.systemName or "Frontier Prospect",
							targetPath = pr.systemPath,
							category = pr.category or "SCIENCE",
							tier = pr.tier or 1,
							isDistantOutpost = pr.isDistantOutpost == true,
							playerSurveyed = pr.playerSurveyed == true,
							summary = pr.summary or "Queued Frontier Prospect",
							source = "PROSPECT",
						})
					end
				end
			end
		end
	end

	local pe = getPoliticsEngine()
	if pe and pe.GetAllFactionSummaries and pe.GetFactionFullStatus then
		for _, fSum in ipairs(pe.GetAllFactionSummaries() or {}) do
			local full = pe.GetFactionFullStatus(fSum.name)
			if full and full.directives then
				local fromPath = getHomePath(fSum.name)
				for _, d in ipairs(full.directives) do
					if (d.status == "SURVEYING" or d.status == "STAGING") and d.targetPath then
						local tName = d.targetName or "Frontier Prospect"
						local k = tostring(fSum.name) .. "::" .. tostring(tName)
						if not seen[k] then
							seen[k] = true
							table.insert(out, {
								factionName = fSum.name,
								fromPath = fromPath,
								targetName = tName,
								targetPath = d.targetPath,
								category = "EXPANSION",
								tier = 1,
								isDistantOutpost = false,
								playerSurveyed = false,
								summary = d.name or "Sovereign Expansion Survey",
								source = "DIRECTIVE",
							})
						end
					end
				end
			end
		end
	end

	table.sort(out, function(a, b)
		if a.factionName ~= b.factionName then return a.factionName < b.factionName end
		return (a.targetName or "") < (b.targetName or "")
	end)
	return out
end

function MacroGalaxyEngine.DeliverConstructionCommodity(stationPathOrSysName, commodityName, tons, sourceLabel)
	if not stationPathOrSysName or not commodityName or not tons or tons <= 0 then
		return 0, 0, nil
	end
	local proj = MacroGalaxyEngine.GetStagingProjectForStation(stationPathOrSysName)
	if not proj or proj.status ~= "STAGING" or not proj.manifest then
		return 0, 0, nil
	end
	local mItem = proj.manifest[commodityName]
	if not mItem then
		return 0, 0, nil
	end
	local needed = math.max(0, (mItem.required or 0) - (mItem.delivered or 0))
	if needed <= 0 then
		return 0, 0, nil
	end

	local accepted = math.min(tons, needed)
	mItem.delivered = (mItem.delivered or 0) + accepted
	proj.playerDeliveredTons = (proj.playerDeliveredTons or 0) + accepted

	local totalReq = math.max(1, proj.totalRequiredTons or 200)
	local deltaPct = (accepted / totalReq) * 85.0
	proj.progress = math.min(100.0, (proj.progress or 0.0) + deltaPct)

	if proj.progress >= 50.0 and proj.progress < 100.0 then
		emitStagingHalfwayMilestone(proj, Game.time or 0, formatCurrentDate())
	end

	if proj.progress >= 100.0 then
		proj.status = "CONVOY_TRANSIT"
		proj.convoyProgress = 0.0
		proj.convoyHealth = 100.0
		InterCast.AddArticle({
			id = "art_convoy_launch_" .. proj.id .. "_" .. tostring(math.floor(Game.time or 0)),
			category = "FRONTLINE",
			headline = string.format("BUILDER CONVOY DISPATCHED: %s -> %s", string.upper(proj.stagingSystemName), string.upper(proj.targetName)),
			system = proj.stagingSystemName,
			systemPath = deserializePath(proj.stagingSystemPath),
			date = formatCurrentDate(),
			bureau = "InterCast Frontier Logistics Desk",
			summary = string.format("Accelerated deliveries by %s completed staging at %s; Builder Convoy departing for %s.",
				sourceLabel or "independent haulers", proj.stagingStationName, proj.targetName),
			body = string.format("With final construction manifest tonnage delivered by %s, %s has cleared its heavy Builder Convoy for immediate departure to %s.",
				sourceLabel or "independent haulers", proj.stagingStationName, proj.targetName),
			urgent = false,
		})
	end

	return accepted, deltaPct, proj
end

function MacroGalaxyEngine.ResolveConvoyEscort(projectId, success)
	for idx, proj in ipairs(expansionProjects) do
		if proj.id == projectId then
			local now = Game.time or 0
			local dateStr = formatCurrentDate()
			if success then
				completeExpansionProject(proj, now, dateStr)
				table.remove(expansionProjects, idx)
				return true
			else
				proj.status = "STAGING"
				proj.progress = 65.0
				proj.convoyProgress = 0.0
				return true
			end
		end
	end
	return false
end

function MacroGalaxyEngine.ResolveConvoySabotage(projectId)
	for idx, proj in ipairs(expansionProjects) do
		if proj.id == projectId then
			proj.status = "STAGING"
			proj.progress = math.max(25.0, (proj.progress or 80.0) - 45.0)
			proj.convoyProgress = 0.0
			InterCast.AddArticle({
				id = "art_convoy_sab_" .. proj.id .. "_" .. tostring(math.floor(Game.time or 0)),
				category = "FRONTLINE",
				headline = string.format("CONVOY SABOTAGE: %s EXPANSION TO %s DISRUPTED", string.upper(proj.factionName), string.upper(proj.targetName)),
				system = proj.stagingSystemName,
				systemPath = deserializePath(proj.stagingSystemPath),
				date = formatCurrentDate(),
				bureau = "InterCast Frontier Security Desk",
				summary = string.format("Hostile strike disabled the %s Builder Convoy bound for %s, setting staging back to %.0f%%.",
					proj.factionName, proj.targetName, proj.progress),
				body = string.format("Raiders crippled the %s constructor convoy before anchor deployment in %s, forcing emergency restaging at %s.",
					proj.factionName, proj.targetName, proj.stagingStationName),
				urgent = true,
			})
			return true
		end
	end
	return false
end

function MacroGalaxyEngine.ReclaimDistantOutpost(systemName, ownerFaction)
	if not systemName then return false end
	local lower = string.lower(systemName)
	for _, outp in ipairs(distantOutposts) do
		if outp.flipped and string.lower(outp.systemName or "") == lower then
			local targetFaction = ownerFaction or outp.ownerFaction
			local sp = deserializePath(outp.systemPath)
			if sp and Game.SetSystemFaction and targetFaction then
				pcall(Game.SetSystemFaction, sp, targetFaction)
				local pe = getPoliticsEngine()
				if pe and pe.OnSystemOwnershipChanged then
					pcall(pe.OnSystemOwnershipChanged, sp, targetFaction, "Independent", Game.time or 0)
				end
				if Game.RefreshGalaxyBorders then pcall(Game.RefreshGalaxyBorders) end
				outp.flipped = false
				outp.incidentType = nil
				MacroGalaxyEngine.ContributeToCrisis(outp.systemName, 100.0)
				InterCast.AddArticle({
					id = "art_outpost_reclaim_" .. outp.systemName .. "_" .. tostring(math.floor(Game.time or 0)),
					category = "FRONTLINE",
					headline = string.format("OUTPOST RECLAIMED: %s RESTORES ORDER AT %s", string.upper(targetFaction), string.upper(outp.stationName)),
					system = outp.systemName,
					systemPath = sp,
					date = formatCurrentDate(),
					bureau = "InterCast Deep Range Intelligence",
					summary = string.format("%s tactical contractors neutralized rogue forces at %s (%s).", targetFaction, outp.stationName, outp.systemName),
					body = string.format("Sovereign telemetry has been restored at %s in %s following decisive reclamation operations.", outp.stationName, outp.systemName),
					urgent = false,
				})
				return true
			end
		end
	end
	return false
end

function MacroGalaxyEngine.GetMaxTerritorialWars()
	return getMaxTerritorialWars()
end

function MacroGalaxyEngine.CountActiveTerritorialWars()
	return countActiveTerritorialWars()
end

function MacroGalaxyEngine.IsProtectedHomeworld(factionName, sysPath)
	return isProtectedHomeworld(factionName, sysPath)
end

-- M4a: Launch a directive-driven expansion project (skipping Plan H/K claimed sites)
function MacroGalaxyEngine.LaunchDirectiveExpansion(factionName, category, opts)
	opts = opts or {}
	local now = opts.now or (Game and Game.time) or 0
	local dateStr = formatCurrentDate(now)
	if not factionName or isStatelessFaction(factionName) then
		return { ok = false, reason = "STATELESS" }
	end
	if collapsedFactions[factionName] or (Game.IsFactionEliminated and Game.IsFactionEliminated(factionName)) then
		return { ok = false, reason = "COLLAPSED" }
	end
	if #expansionProjects >= MAX_ACTIVE_EXPANSION_PROJECTS then
		return { ok = false, reason = "GLOBAL_CAP" }
	end
	if not canRunHeavyProbe(2.5) then
		return { ok = false, reason = "PROBE_THROTTLED" }
	end

	local rand = Rand.New(math.floor(now) + string.len(factionName) * 31 + 911)
	local isMaj = getFactionTierInfo(factionName)
	local targetFaction = factionName

	if opts.distant and isMaj then
		if Game.GetFaction and (Game.GetSectorPaths or Game.GetSector) then
			local okFac, fObj = pcall(Game.GetFaction, factionName)
			local hw = okFac and fObj and fObj.homeworld
			if hw then
				local ang = rand:Number(0, math.pi * 2)
				local distSec = rand:Integer(12, 34)
				local sx = math.floor((hw.sectorX or 0) + math.cos(ang) * distSec)
				local sy = math.floor((hw.sectorY or 0) + math.sin(ang) * distSec)
				local sz = math.max(-6, math.min(6, (hw.sectorZ or 0) + rand:Integer(-2, 2)))
				local entries = getSectorEntries(sx, sy, sz)
				if entries and #entries > 0 then
					local uninhabited = {}
					for _, ent in ipairs(entries) do
						if ent and ent.path and not ent.inhabited then
							table.insert(uninhabited, ent.path)
						end
					end
					local bestDistant = nil
					for i = 1, math.min(8, #uninhabited) do
						local pickIdx = rand:Integer(1, #uninhabited)
						local sp = table.remove(uninhabited, pickIdx)
						if not MacroGalaxyEngine.IsSiteClaimedOrExcluded(sp) then
							local sc = MacroGalaxyEngine.ScoreExpansionProspect(sp, "SCIENCE")
							if sc and (not bestDistant or sc.score > bestDistant.score) then
								bestDistant = sc
							end
						end
					end
					if bestDistant then
						bestDistant.isDistantOutpost = true
						bestDistant.tier = 1
						bestDistant.category = "SCIENCE"
						bestDistant.stationType = "orbital"
						bestDistant.modelName = "orbital_station_outpost"
						local proj = launchExpansionProject(factionName, bestDistant, now, dateStr)
						if proj then
							proj.directiveId = opts.directiveId
							proj.directiveFaction = factionName
							proj.stagingSpeedMult = opts.stagingSpeedMult or 1.0
							return { ok = true, project = proj }
						end
					end
				end
			end
		end
		return { ok = false, reason = "NO_DISTANT_SITE" }
	end

	local entries = resolveFactionSystems(factionName)
	local anchorPath = (#entries > 0 and entries[rand:Integer(1, #entries)].path) or nil
	if not anchorPath and Game.GetFaction then
		local okF, fObj = pcall(Game.GetFaction, factionName)
		if okF and fObj and fObj.homeworld then
			anchorPath = fObj.homeworld.SystemOnly and fObj.homeworld:SystemOnly() or fObj.homeworld
		end
	end
	if not anchorPath then
		return { ok = false, reason = "NO_ANCHOR" }
	end

	local nearUninhabited = sampleNearbyUninhabitedSystems(anchorPath, 4, 10, rand)
	local bestProspect = nil
	for _, candSys in ipairs(nearUninhabited) do
		if candSys and not MacroGalaxyEngine.IsSiteClaimedOrExcluded(candSys) then
			local sc = MacroGalaxyEngine.ScoreExpansionProspect(candSys, category)
			if sc and (not bestProspect or sc.score > bestProspect.score) then
				bestProspect = sc
			end
		end
	end
	if not bestProspect then
		return { ok = false, reason = "NO_MATCHING_SITE" }
	end

	if isMaj then
		local bestMinor, minorDist = findNearestFactionEntity(factionName, deserializePath(bestProspect.systemPath))
		if bestMinor and minorDist <= 45.0 and not factionHasActiveProject(bestMinor) then
			targetFaction = bestMinor
		end
	end

	local proj = launchExpansionProject(targetFaction, bestProspect, now, dateStr)
	if not proj then
		return { ok = false, reason = "STAGING_UNAVAILABLE" }
	end
	proj.directiveId = opts.directiveId
	proj.directiveFaction = factionName
	proj.stagingSpeedMult = opts.stagingSpeedMult or 1.0
	return { ok = true, project = proj }
end

-- M4b: Territorial Takeover / Annexation Order
function MacroGalaxyEngine.TriggerDirectiveTakeover(attackerFaction, mode, now)
	now = now or (Game and Game.time) or 0
	local dateStr = formatCurrentDate(now)
	if not attackerFaction or isStatelessFaction(attackerFaction) then
		return { ok = false, reason = "STATELESS" }
	end
	if not Game.GetFactions then
		return { ok = false, reason = "NO_FACTIONS" }
	end
	local okF, rawFactions = pcall(Game.GetFactions)
	if not okF or type(rawFactions) ~= "table" then
		return { ok = false, reason = "NO_FACTIONS" }
	end
	local attObj = Game.GetFaction and Game.GetFaction(attackerFaction) or nil
	if not attObj or not attObj.homeworld then
		return { ok = false, reason = "NO_HOMEWORLD" }
	end

	local indeps = {}
	for _, f in ipairs(rawFactions) do
		if f and f.name and f.name ~= attackerFaction and f.hasHomeworld and f.homeworld
			and not isStatelessFaction(f.name)
			and not f.isMajor
			and (not f.parentFaction or f.parentFaction == "")
			and not collapsedFactions[f.name]
			and not (Game.IsFactionEliminated and Game.IsFactionEliminated(f.name))
			and not isTruceActive(attackerFaction, f.name) then
			local d = distanceBetweenPathsLy(f.homeworld, attObj.homeworld)
			if d <= (attObj.radius or 50.0) + 55.0 then
				table.insert(indeps, { fac = f, dist = d })
			end
		end
	end
	table.sort(indeps, function(a, b) return a.dist < b.dist end)
	local picked = indeps[1] and indeps[1].fac
	if not picked then
		return { ok = false, reason = "NO_TARGET" }
	end

	if mode == "DIPLOMATIC" then
		if Game.SetFactionHierarchy then
			local okH = pcall(Game.SetFactionHierarchy, picked.name, false, attackerFaction)
			if okH then
				if Game.RefreshGalaxyBorders then pcall(Game.RefreshGalaxyBorders) end
				invalidateFactionCache(picked.name)
				invalidateFactionCache(attackerFaction)
				pushGeoHistory(picked.name, string.format("Signed incorporation charter with %s.", attackerFaction))
				pushGeoHistory(attackerFaction, string.format("Incorporated %s via executive directive.", picked.name))
				InterCast.AddArticle({
					id = "art_dir_incorp_" .. picked.name .. "_" .. tostring(math.floor(now)),
					category = "POLITICS",
					headline = string.format("INCORPORATION CHARTER: %s JOINS %s", string.upper(picked.name), string.upper(attackerFaction)),
					system = attackerFaction,
					date = dateStr,
					bureau = "InterCast Diplomatic Desk",
					summary = string.format("%s ratified a diplomatic incorporation charter with %s.", attackerFaction, picked.name),
					body = string.format("Envoys from %s and %s concluded an administrative incorporation treaty, folding %s into %s.",
						attackerFaction, picked.name, picked.name, attackerFaction),
					urgent = false,
				})
				return { ok = true, mode = "DIPLOMATIC", targetName = picked.name }
			end
		end
		return { ok = false, reason = "HIERARCHY_UNAVAILABLE" }
	end

	-- HOSTILE annexation
	if countActiveTerritorialWars() >= getMaxTerritorialWars() then
		return { ok = false, reason = "WAR_CAP" }
	end
	local targetCand = findContestedTargetForFaction(picked.name, false)
	if not targetCand then
		return { ok = false, reason = "NO_CONTESTED_SYSTEM" }
	end
	if isProtectedHomeworld(picked.name, targetCand.path) and #resolveFactionSystems(picked.name) > 1 then
		return { ok = false, reason = "PROTECTED_CAPITAL" }
	end
	targetCand.neighborFaction = attackerFaction
	targetCand.isBorder = true
	local rand = Rand.New(math.floor(now) + 4127)
	createCrisisFromCandidate(targetCand, "BLOCKADE", rand)
	syncCampaignsFromCrises()
	local camp = MacroGalaxyEngine.GetCampaignForSystem(targetCand.name)
	return { ok = true, mode = "HOSTILE", targetName = targetCand.name, targetFaction = picked.name, campaignId = camp and camp.id or nil }
end

-- M4b: War of Choice / Border Reclamation
function MacroGalaxyEngine.TriggerWarOfChoice(attackerFaction, targetFaction, now)
	now = now or (Game and Game.time) or 0
	if countActiveTerritorialWars() >= getMaxTerritorialWars() then
		return { ok = false, reason = "WAR_CAP" }
	end
	if not attackerFaction or not targetFaction or attackerFaction == targetFaction then
		return { ok = false, reason = "INVALID_FACTIONS" }
	end

	-- Shatter cooling treaties & spike tension
	local key = makeTruceKey(attackerFaction, targetFaction)
	treatyMap[key] = nil
	truceMap[key] = nil
	raiseBorderTension(attackerFaction, targetFaction, 100, formatCurrentDate(now))

	local targetCand = findContestedTargetForFaction(targetFaction, true)
	if not targetCand then
		return { ok = false, reason = "NO_NONCAPITAL_TARGET" }
	end
	targetCand.neighborFaction = attackerFaction
	targetCand.isBorder = true
	local rand = Rand.New(math.floor(now) + 7331)
	createCrisisFromCandidate(targetCand, "BLOCKADE", rand)
	syncCampaignsFromCrises()

	local pe = getPoliticsEngine()
	if pe and pe.OnExternalAttack then
		pcall(pe.OnExternalAttack, targetFaction, attackerFaction, targetCand.name, now)
	end
	local camp = MacroGalaxyEngine.GetCampaignForSystem(targetCand.name)
	return { ok = true, targetName = targetCand.name, targetFaction = targetFaction, campaignId = camp and camp.id or nil }
end

-- M4b: Bounded War Continuation / Surge Directive (+40% exhaustion cap, max +90 days)
function MacroGalaxyEngine.ApplyWarSurge(factionName, campaignId, now)
	now = now or (Game and Game.time) or 0
	for _, camp in ipairs(activeCampaigns) do
		local matchesFac = (camp.factionName == factionName or camp.opponentFaction == factionName)
		if matchesFac and (not campaignId or camp.id == campaignId) then
			camp.warSurge = {
				faction = factionName,
				maxExhaustion = 140.0,
				maxExtraDays = 90,
				startedAt = now,
				bonusPower = 0.25,
			}
			camp.exhaustionTruce = false
			InterCast.AddArticle({
				id = "art_surge_" .. tostring(camp.id) .. "_" .. tostring(math.floor(now)),
				category = "FRONTLINE",
				headline = string.format("WAR SURGE DIRECTIVE: %s ESCALATES %s", string.upper(factionName), string.upper(camp.name)),
				system = (camp.systems and camp.systems[1]) or factionName,
				date = formatCurrentDate(now),
				bureau = string.format("InterCast %s Defense Desk", factionName),
				summary = string.format("%s leadership ordered an emergency War Surge, overriding standard armistice thresholds (+90d ceiling).", factionName),
				body = string.format("Commanders in %s have been authorized to press offensive operations despite mounting war fatigue, backed by emergency war levies.", camp.name),
				urgent = true,
			})
			return { ok = true, campaignId = camp.id, campaignName = camp.name }
		end
	end
	return { ok = false, reason = "NO_ACTIVE_CAMPAIGN" }
end

-- M4b: Executive Peace Summit
function MacroGalaxyEngine.TriggerPeaceSummit(factionName, campaignId, now)
	now = now or (Game and Game.time) or 0
	for _, camp in ipairs(activeCampaigns) do
		local matchesFac = (camp.factionName == factionName or camp.opponentFaction == factionName)
		if matchesFac and (not campaignId or camp.id == campaignId) then
			camp.peaceSummit = true
			camp.exhaustionTruce = true
			if camp.factionName and camp.opponentFaction and not isStatelessFaction(camp.opponentFaction) then
				setTreaty(camp.factionName, camp.opponentFaction, 210, "ARMISTICE")
			end
			-- Clear associated blockade crises so syncCampaignsFromCrises closes cleanly
			local idSet = {}
			for _, cid in ipairs(camp.crisisIds or {}) do idSet[cid] = true end
			for i = #activeCrises, 1, -1 do
				if idSet[activeCrises[i].id] then
					table.remove(activeCrises, i)
				end
			end
			InterCast.AddArticle({
				id = "art_peace_" .. tostring(camp.id) .. "_" .. tostring(math.floor(now)),
				category = "POLITICS",
				headline = string.format("EXECUTIVE PEACE SUMMIT: %s BROKERS %s ARMISTICE", string.upper(factionName), string.upper(camp.name)),
				system = (camp.systems and camp.systems[1]) or factionName,
				date = formatCurrentDate(now),
				bureau = "InterCast Diplomatic Desk",
				summary = string.format("%s convened an emergency Peace Summit, ending hostilities in %s and reopening trade lanes.", factionName, camp.name),
				body = string.format("Plenipotentiaries signed a 210-day armistice accord concluding %s. Commercial shipping lanes are reopening immediately.", camp.name),
				urgent = false,
			})
			local okStock, StockExchange = pcall(require, 'modules.Economy.StockExchange')
			if okStock and StockExchange and StockExchange.ApplyNewsShock then
				pcall(StockExchange.ApplyNewsShock, "UNITRANS", 0.025, 0.004, 72, "Peace Summit: " .. camp.name)
			end
			syncCampaignsFromCrises()
			return { ok = true, campaignId = camp.id, campaignName = camp.name }
		end
	end
	return { ok = false, reason = "NO_ACTIVE_CAMPAIGN" }
end

-- M4b: Diplomatic Ultimatum / Trade Embargo Deterrence
function MacroGalaxyEngine.IssueDiplomaticUltimatum(attackerFaction, defenderFaction, targetSystemName, now)
	now = now or (Game and Game.time) or 0
	local dateStr = formatCurrentDate(now)
	raiseBorderTension(attackerFaction, defenderFaction, 35, dateStr)
	if targetSystemName then
		local existing = MacroGalaxyEngine.GetCrisisForSystem(targetSystemName)
		if not existing then
			pcall(MacroGalaxyEngine.ForceSpawnCrisis, "EMBARGO", targetSystemName)
		end
	end
	InterCast.AddArticle({
		id = string.format("art_ult_%s_%s_%d", tostring(attackerFaction), tostring(defenderFaction), math.floor(now)),
		category = "POLITICS",
		headline = string.format("DIPLOMATIC ULTIMATUM: %s WARNS %s OVER %s",
			string.upper(attackerFaction), string.upper(defenderFaction), string.upper(targetSystemName or "BORDER")),
		system = targetSystemName or defenderFaction,
		date = dateStr,
		bureau = "InterCast Diplomatic Desk",
		summary = string.format("%s issued a 30-day frontier ultimatum and trade embargo warning against %s.", attackerFaction, defenderFaction),
		body = string.format("Tensions escalated sharply after %s delivered a formal diplomatic ultimatum to %s regarding %s.",
			attackerFaction, defenderFaction, targetSystemName or "contested border space"),
		urgent = true,
	})
	return true
end

function MacroGalaxyEngine.GetActiveTreaties()
	local out = {}
	local now = Game.time or 0
	for key, tr in pairs(treatyMap) do
		if tr and (not tr.expires or tr.expires > now) then
			local a, b = key:match("^(.-)::(.-)$")
			if a and b then
				table.insert(out, {
					factionA = a,
					factionB = b,
					kind = tr.kind or "NON_AGGRESSION",
					daysLeft = tr.expires and math.max(1, math.ceil((tr.expires - now) / SECONDS_PER_DAY)) or 999,
				})
			end
		end
	end
	return out
end

function MacroGalaxyEngine.GetBorderTensions()
	local out = {}
	for key, val in pairs(borderTension) do
		if val and val > 0 then
			local a, b = key:match("^(.-)::(.-)$")
			if a and b then
				table.insert(out, {
					factionA = a,
					factionB = b,
					tension = val,
				})
			end
		end
	end
	table.sort(out, function(x, y) return x.tension > y.tension end)
	return out
end

local function tryRunLivingGalaxyEvents(deltaDays, geoScale, now, dateStr)
	livingEventAccum = livingEventAccum + deltaDays
	if livingEventAccum < 5.0 then return end
	livingEventAccum = livingEventAccum - 5.0

	if not Game.GetFactions then return end
	local okF, rawFactions = pcall(Game.GetFactions)
	if not okF or type(rawFactions) ~= "table" or #rawFactions == 0 then return end

	local majors, minors, indeps = {}, {}, {}
	for _, f in ipairs(rawFactions) do
		if f and f.name and f.hasHomeworld and f.homeworld and not isStatelessFaction(f.name)
			and not collapsedFactions[f.name] and not (Game.IsFactionEliminated and Game.IsFactionEliminated(f.name)) then
			if f.isMajor then
				table.insert(majors, f)
			elseif f.parentFaction and f.parentFaction ~= "" then
				table.insert(minors, f)
			else
				table.insert(indeps, f)
			end
		end
	end

	local rand = Rand.New(math.floor(now) + math.floor(livingEventAccum * 10) + 6197)
	local okStock, StockExchange = pcall(require, 'modules.Economy.StockExchange')
	local constructed = Game.GetConstructedStations and Game.GetConstructedStations() or {}

	local availableTypes = {}
	if #majors >= 2 then table.insert(availableTypes, 1) end
	if #constructed > 0 or #expansionProjects > 0 then table.insert(availableTypes, 2) end
	if #minors > 0 or #majors > 0 then table.insert(availableTypes, 3) end
	if #minors > 0 then table.insert(availableTypes, 4) end
	if #indeps > 0 then table.insert(availableTypes, 5) end
	for _, o in ipairs(distantOutposts) do
		if not o.flipped then
			table.insert(availableTypes, 6)
			break
		end
	end
	if #availableTypes == 0 then return end

	local pickType = availableTypes[rand:Integer(1, #availableTypes)]
	local stamp = tostring(math.floor(now)) .. "_" .. tostring(rand:Integer(100, 999))

	if pickType == 1 then
		-- 1. Major Power Diplomatic Summit / Border Detente or Incident
		local a = majors[rand:Integer(1, #majors)]
		local b = majors[rand:Integer(1, #majors)]
		if a.name == b.name and #majors >= 2 then
			b = (majors[1].name == a.name) and majors[2] or majors[1]
		end
		local key = makeTruceKey(a.name, b.name)
		local isDetente = rand:Number(0, 1) < 0.60
		if isDetente then
			if (borderTension[key] or 0) > 0 then
				borderTension[key] = math.max(0, borderTension[key] - 15)
			end
			if isTreatyActive(a.name, b.name) then
				setTreaty(a.name, b.name, 225, "NON_AGGRESSION")
			end
			if okStock and StockExchange and StockExchange.ApplyNewsShock then
				pcall(StockExchange.ApplyNewsShock, "UNITRANS", 0.012, 0.008, 24, "Major Power Trade Summit")
			end
			InterCast.AddArticle({
				id = "art_live_summit_" .. stamp,
				category = "POLITICS",
				headline = string.format("DIPLOMATIC DETENTE: %s AND %s RENEW TRANSIT PROTOCOLS", string.upper(a.name), string.upper(b.name)),
				system = a.name,
				systemPath = a.homeworld and a.homeworld:SystemOnly() or nil,
				date = dateStr,
				bureau = "InterCast Diplomatic Desk",
				summary = string.format("Envoys from %s and %s concluded bilateral talks, easing frontier border tension.", a.name, b.name),
				body = string.format("Senior delegations representing %s and %s ratified updated customs and transponder accords during a neutral relay summit, stabilizing cross-border freight corridors.", a.name, b.name),
				urgent = false,
			})
		else
			raiseBorderTension(a.name, b.name, 15, dateStr)
			if okStock and StockExchange and StockExchange.ApplyNewsShock then
				pcall(StockExchange.ApplyNewsShock, "COREDYN", 0.014, 0.009, 24, "Border Incident Alert")
			end
			InterCast.AddArticle({
				id = "art_live_incident_" .. stamp,
				category = "FRONTLINE",
				headline = string.format("BORDER STANDOFF: %s AND %s DISPATCH PATROL SQUADRONS", string.upper(a.name), string.upper(b.name)),
				system = b.name,
				systemPath = b.homeworld and b.homeworld:SystemOnly() or nil,
				date = dateStr,
				bureau = "InterCast Strategic Monitor",
				summary = string.format("Naval reconnaissance pings along the %s–%s frontier raised regional border tension (+15%%).", a.name, b.name),
				body = string.format("Defense analysts report heightened patrol wing readiness where %s and %s spheres converge. Diplomatic channels remain open while naval pickets shadow contested jump beacons.", a.name, b.name),
				urgent = false,
			})
		end

	elseif pickType == 2 then
		-- 2. Frontier Colonist Boom / Pioneer Migration
		local targetName, targetPath, ownerName, stationName
		if #constructed > 0 and (#expansionProjects == 0 or rand:Number(0, 1) < 0.55) then
			local rec = constructed[rand:Integer(1, #constructed)]
			targetName = rec.stationName or "Frontier Colony"
			targetPath = rec.systemPath
			ownerName = rec.ownerFaction
			stationName = rec.stationName
		else
			local proj = expansionProjects[rand:Integer(1, #expansionProjects)]
			targetName = proj.stagingSystemName
			targetPath = deserializePath(proj.stagingSystemPath)
			ownerName = proj.factionName
			stationName = proj.stagingStationName
		end
		if okStock and StockExchange and StockExchange.ApplyNewsShock then
			pcall(StockExchange.ApplyNewsShock, "AGRICORE", 0.012, 0.008, 24, "Frontier Colonist Surge")
		end
		InterCast.AddArticle({
			id = "art_live_boom_" .. stamp,
			category = "FRONTIER",
			headline = string.format("PIONEER MIGRATION: COLONIST CHARTERS SURGE INTO %s", string.upper(targetName)),
			system = targetName,
			systemPath = targetPath,
			date = dateStr,
			bureau = "InterCast Frontier Cartography Desk",
			summary = string.format("Civilian transport liners and %s contractors expand habitation berths around %s.", ownerName or "Frontier", stationName or targetName),
			body = string.format("Newly established docking infrastructure at %s in %s has drawn waves of prospectors, engineers, and homesteaders seeking frontier land grants and high-margin logistics work.", stationName or targetName, targetName),
			urgent = false,
		})

	elseif pickType == 3 then
		-- 3. Deep-Space Cartographic Survey Breakthrough (wall-clock guarded at high time accel)
		if not canRunHeavyProbe(3.0) then return end
		local pool = (#minors > 0) and minors or majors
		local fac = pool[rand:Integer(1, #pool)]
		local entries = MacroGalaxyEngine.GetCachedFactionSystems(fac.name) or {}
		local anchorPath = (#entries > 0 and entries[rand:Integer(1, #entries)].path) or fac.homeworld:SystemOnly()
		local sysName = fac.name
		local sp = anchorPath
		local okA, aSys = pcall(function() return anchorPath:GetStarSystem() end)
		if okA and aSys then
			sysName = aSys.name or sysName
			local nearUninhabited = sampleNearbyUninhabitedSystems(anchorPath, 3, 3, rand)
			if #nearUninhabited > 0 then
				local cand = nearUninhabited[rand:Integer(1, #nearUninhabited)]
				if cand and cand.name then
					sysName = cand.name
					sp = cand.path:SystemOnly()
					local sc = MacroGalaxyEngine.ScoreExpansionProspect(cand)
					if sc and sc.score >= 45 then
						pcall(MacroGalaxyEngine.SubmitCartographyProspect, fac.name, sp, sysName, { playerSurveyed = false })
					end
				end
			end
		end
		InterCast.AddArticle({
			id = "art_live_survey_" .. stamp,
			category = "FRONTIER",
			headline = string.format("CARTOGRAPHY WIRE: %s SCOUTS LOG PROMISING ANOMALIES IN %s", string.upper(fac.name), string.upper(sysName)),
			system = sysName,
			systemPath = sp,
			date = dateStr,
			bureau = "InterCast Exploration Digest",
			summary = string.format("Long-range probe telemetry from %s highlights rich mineral and habitable survey targets near %s.", sysName, fac.name),
			body = string.format("Survey vessels operating under %s charter transmitted high-resolution spectral assays from %s. Cartography guilds advise independent explorers that Universal Cartographics is paying full survey bounties for outer-sector scans.", fac.name, sysName),
			urgent = false,
		})

	elseif pickType == 4 then
		-- 4. Nested Minor Faction Charter & Regional Politics
		local m = minors[rand:Integer(1, #minors)]
		local parentName = m.parentFaction or "Federal Umbrella"
		InterCast.AddArticle({
			id = "art_live_minor_" .. stamp,
			category = "POLITICS",
			headline = string.format("REGIONAL CHARTER: %s RATIFIES %s JOINT PATROL ACCORD", string.upper(m.name), string.upper(parentName)),
			system = m.name,
			systemPath = m.homeworld and m.homeworld:SystemOnly() or nil,
			date = dateStr,
			bureau = "InterCast Regional Politics Desk",
			summary = string.format("%s delegates renewed regional defense and frontier expansion coordination with %s.", m.name, parentName),
			body = string.format("Addressing its regional assembly, %s leadership confirmed continued alignment with %s security standards while retaining local authority over frontier mining charters and port tariffs.", m.name, parentName),
			urgent = false,
		})

	elseif pickType == 5 then
		-- 5. Independent Free-Port Accord / Frontier Trade Fair
		local ind = indeps[rand:Integer(1, #indeps)]
		if okStock and StockExchange and StockExchange.ApplyNewsShock then
			pcall(StockExchange.ApplyNewsShock, "HELIOS", 0.010, 0.006, 24, "Independent Free-Port Trade Fair")
		end
		InterCast.AddArticle({
			id = "art_live_indep_" .. stamp,
			category = "MARKET",
			headline = string.format("FREE-PORT EXCHANGE: %s HOSTS TARIFF-FREE FRONTIER CONVOY FAIR", string.upper(ind.name)),
			system = ind.name,
			systemPath = ind.homeworld and ind.homeworld:SystemOnly() or nil,
			date = dateStr,
			bureau = "InterCast Frontier Commerce Wire",
			summary = string.format("Independent merchants flock to %s ports as customs fees are waived for non-aligned haulers.", ind.name),
			body = string.format("Operating outside Major Power tariff zones, %s starport brokers opened a regional free-trade exchange aimed at attracting independent freighters, ore miners, and long-haul fuel tankers.", ind.name),
			urgent = false,
		})

	elseif pickType == 6 then
		-- 6. Distant Science Outpost Breakthrough
		local activeOutposts = {}
		for _, o in ipairs(distantOutposts) do
			if not o.flipped then table.insert(activeOutposts, o) end
		end
		if #activeOutposts > 0 then
			local outp = activeOutposts[rand:Integer(1, #activeOutposts)]
			if okStock and StockExchange and StockExchange.ApplyNewsShock then
				pcall(StockExchange.ApplyNewsShock, "ACHILLES", 0.014, 0.009, 24, "Deep Outpost Telemetry Breakthrough")
			end
			InterCast.AddArticle({
				id = "art_live_outpost_" .. stamp,
				category = "FRONTIER",
				headline = string.format("DEEP-SPACE TELEMETRY: %s PUBLISHES EXOTIC ANOMALY DATA FROM %s", string.upper(outp.ownerFaction), string.upper(outp.systemName)),
				system = outp.systemName,
				systemPath = deserializePath(outp.systemPath),
				date = dateStr,
				bureau = "InterCast Science & Telemetry Wire",
				summary = string.format("Researchers aboard %s (%s) transmitted breakthrough deep-space sensor findings.", outp.stationName, outp.systemName),
				body = string.format("Isolated hundreds of light-years beyond core borders, %s in %s continues returning rare astrophysical measurements for %s research institutes, boosting high-tech sensor equities.", outp.stationName, outp.systemName, outp.ownerFaction),
				urgent = false,
			})
		end
	end
end

function MacroGalaxyEngine.AdvanceMacroTick(deltaDays, simTimeOverride)
	if deltaDays <= 0 then return end
	local lp = getLoopProfiler()
	local profT = lp and lp.Begin()

	local now = simTimeOverride or (Game.time or 0)
	local dateStr = formatCurrentDate(now)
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
				local pe = getPoliticsEngine()
				if pe and pe.OnCrisisResolved then
					pcall(pe.OnCrisisResolved, crisis, now)
				end
				table.insert(toRemove, idx)
			end
		end
	end

	-- Remove completed crises in reverse
	for i = #toRemove, 1, -1 do
		table.remove(activeCrises, toRemove[i])
	end

	-- Maintain active crises across the populated galaxy & enlisted faction space
	maintainGalaxyCrises(8)

	-- Update theater campaign durations, asymmetric power + multi-front/pirate pressure, tick-rate-independent swings, and exhaustion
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

		local surgeActive = false
		local defExhCap, attExhCap = 100.0, 100.0
		if camp.warSurge then
			local elapsedDays = (now - (camp.warSurge.startedAt or now)) / SECONDS_PER_DAY
			if elapsedDays <= (camp.warSurge.maxExtraDays or 90) then
				surgeActive = true
				if camp.warSurge.faction == camp.factionName then
					defEffPower = defEffPower + (camp.warSurge.bonusPower or 0.25)
					defExhCap = camp.warSurge.maxExhaustion or 140.0
				elseif camp.warSurge.faction == camp.opponentFaction then
					attEffPower = attEffPower + (camp.warSurge.bonusPower or 0.25)
					attExhCap = camp.warSurge.maxExhaustion or 140.0
				end
			else
				camp.warSurge = nil
			end
		end

		local powerDiff = defEffPower - attEffPower
		local dailyDrift = math.max(-0.85, math.min(0.85, powerDiff * 0.42)) * simScale

		local battleRand = Rand.New(math.floor(now) + campIdx * 97 + math.floor((camp.daysActive or 0) * 13))
		local noise = battleRand:Number(-1.0, 1.0) * 1.45 * math.sqrt(deltaDays) * math.sqrt(simScale)
		local swing = dailyDrift * deltaDays + noise
		camp.warScore = math.max(5.0, math.min(95.0, (camp.warScore or 50.0) + swing))

		local defExhRate = (0.85 + defExtraFronts * 0.45 + defPirates * 0.25 + ((camp.warScore < 50.0) and 0.35 or 0.0)) * deltaDays
		local attExhRate = (0.85 + attExtraFronts * 0.45 + attPirates * 0.25 + ((camp.warScore > 50.0) and 0.35 or 0.0)) * deltaDays
		camp.defenderExhaustion = math.min(defExhCap, (camp.defenderExhaustion or 0.0) + defExhRate)
		camp.attackerExhaustion = math.min(attExhCap, (camp.attackerExhaustion or 0.0) + attExhRate)
		local canExhaustTruce = (camp.defenderExhaustion >= defExhCap and camp.attackerExhaustion >= attExhCap)
			or (not surgeActive and camp.defenderExhaustion >= 100.0 and camp.attackerExhaustion >= 100.0)
		if canExhaustTruce and camp.warScore > 25.0 and camp.warScore < 75.0 then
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
	local frontPace = UniverseOptions.GetValue("frontierExpansion") or 1.0
	tryRunBackgroundSurveyors(deltaDays, frontPace, now, dateStr)
	tickExpansionProjects(deltaDays, frontPace, now, dateStr)
	tryAdvanceIndependentDiplomacy(deltaDays, geoScale, now, dateStr)
	tryAdvanceDistantOutpostIncidents(deltaDays, geoScale, now, dateStr)
	tryAdvanceFrontierExpansion(deltaDays, geoScale, pressureTbl, now, dateStr)
	tryRunLivingGalaxyEvents(deltaDays, geoScale, now, dateStr)

	-- Inform Economy & Stock Market of the macro tick
	local okStock, StockExchange = pcall(require, 'modules.Economy.StockExchange')
	if okStock and StockExchange and StockExchange.OnMacroTick then
		StockExchange.OnMacroTick(deltaDays, activeCrises, now)
	end

	-- Inform Nav-Locus 3D Lottery of the macro tick
	local okLotto, NavLocusLottery = pcall(require, 'modules.Economy.NavLocusLottery')
	if okLotto and NavLocusLottery and NavLocusLottery.OnMacroTick then
		NavLocusLottery.OnMacroTick(now)
	end

	-- Inform Galactic Politics & Governance Engine of the macro tick
	local pe = getPoliticsEngine()
	if pe and pe.OnMacroTick then
		pcall(pe.OnMacroTick, deltaDays, activeCrises, now, activeCampaigns)
	end
	if lp and profT then
		lp.End("MacroGalaxy.AdvanceTick", profT, string.format("%.2fd", deltaDays))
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

local function syncAuxiliaryMacroSystems(curTime)
	if InterCast and InterCast.UpdateWireToTime then
		InterCast.UpdateWireToTime(curTime)
	end
	local okTax, TaxAuthority = pcall(require, 'modules.Economy.TaxAuthority')
	if okTax and TaxAuthority and TaxAuthority.ProcessQuarterlyRollover then
		TaxAuthority.ProcessQuarterlyRollover()
	end
end

local function stepMacroSimulationSlice(maxDays)
	local curTime = Game.time or 0
	if lastSimulationTime <= 0 or curTime < lastSimulationTime then
		lastSimulationTime = curTime
		catchupPending = false
		return false
	end
	local elapsedSeconds = curTime - lastSimulationTime
	if elapsedSeconds <= 0 then
		catchupPending = false
		return false
	end

	local sliceDays = maxDays or MAX_DAYS_PER_SLICE
	local maxSliceSec = sliceDays * SECONDS_PER_DAY
	local stepSec = math.min(elapsedSeconds, maxSliceSec)
	lastSimulationTime = lastSimulationTime + stepSec
	MacroGalaxyEngine.AdvanceMacroTick(stepSec / SECONDS_PER_DAY, lastSimulationTime)

	if (curTime - lastSimulationTime) < 1.0 then
		lastSimulationTime = curTime
		catchupPending = false
		syncAuxiliaryMacroSystems(curTime)
	end
	return true
end

function MacroGalaxyEngine.GetSimulationTime()
	return lastSimulationTime
end

function MacroGalaxyEngine.GetPendingCatchupDays()
	local curTime = Game.time or 0
	if lastSimulationTime <= 0 or curTime <= lastSimulationTime then
		return 0.0
	end
	return (curTime - lastSimulationTime) / SECONDS_PER_DAY
end

function MacroGalaxyEngine.FlushPendingSimulation()
	local curTime = Game.time or 0
	if lastSimulationTime <= 0 or curTime < lastSimulationTime then
		lastSimulationTime = curTime
		catchupPending = false
		return false
	end
	local guard = 0
	local stepped = false
	while (curTime - lastSimulationTime) >= 1.0 and guard < 200 do
		guard = guard + 1
		if not stepMacroSimulationSlice(MAX_DAYS_PER_SLICE) then
			break
		end
		stepped = true
	end
	if (curTime - lastSimulationTime) >= 1.0 and guard >= 200 then
		local remSec = curTime - lastSimulationTime
		lastSimulationTime = curTime
		MacroGalaxyEngine.AdvanceMacroTick(remSec / SECONDS_PER_DAY, curTime)
		syncAuxiliaryMacroSystems(curTime)
		stepped = true
	end
	catchupPending = false
	return stepped
end

local function checkMacroSimulation(forceAnyElapsed)
	if Game.InHyperspace and Game.InHyperspace() then
		return
	end
	local curTime = Game.time or 0
	if #activeCrises == 0 then
		maintainGalaxyCrises(getTargetGalaxyCrises())
	else
		MacroGalaxyEngine.EnsureEnlistedFactionPresence()
	end
	if lastSimulationTime <= 0 or curTime < lastSimulationTime then
		lastSimulationTime = curTime
		catchupPending = false
		return
	end

	local elapsedSeconds = curTime - lastSimulationTime
	local minInterval = forceAnyElapsed and 1 or 3600
	if elapsedSeconds >= minInterval then
		if isHighTimeAccel() or elapsedSeconds > MAX_DAYS_PER_SLICE * SECONDS_PER_DAY then
			catchupPending = true
			if not isHighTimeAccel() then
				stepMacroSimulationSlice(MAX_DAYS_PER_SLICE)
			end
		else
			lastSimulationTime = curTime
			catchupPending = false
			MacroGalaxyEngine.AdvanceMacroTick(elapsedSeconds / SECONDS_PER_DAY, curTime)
		end
	end
end

local function onEnterSystem()
	if #activeCrises == 0 then
		maintainGalaxyCrises(getTargetGalaxyCrises())
	else
		MacroGalaxyEngine.EnsureEnlistedFactionPresence()
	end
	local curTime = Game.time or 0
	if lastSimulationTime <= 0 or curTime < lastSimulationTime then
		lastSimulationTime = curTime
		catchupPending = false
		return
	end
	if (curTime - lastSimulationTime) >= 1.0 then
		catchupPending = true
	end
end

local okUi, pigui = pcall(require, 'pigui')
if okUi and pigui and pigui.registerModule then
	pigui.registerModule("game", {
		id = "macro-sim-parallel-stepper",
		draw = function()
			if not Game.player or (Game.InHyperspace and Game.InHyperspace()) then return end
			if Game.IsPaused and Game.IsPaused() then return end

			local curTime = Game.time or 0
			local hasSimCatchup = (lastSimulationTime > 0 and curTime > lastSimulationTime)
				and (catchupPending or (curTime - lastSimulationTime) >= 3600)
			local needsCrisisTopUp = (#activeCrises < getTargetGalaxyCrises())
			if not hasSimCatchup and not needsCrisisTopUp then
				if lastSimulationTime > 0 and curTime <= lastSimulationTime then
					catchupPending = false
				end
				return
			end

			local wallNow = getWallSec()
			if wallNow <= 0 and pigui.getTime then
				wallNow = pigui.getTime() or 0
			end
			local sliceGap = isHighTimeAccel() and 0.14 or MIN_SLICE_INTERVAL_REAL_SEC
			if wallNow > 0 and (wallNow - lastParallelSliceClock) < sliceGap then return end
			lastParallelSliceClock = wallNow

			if hasSimCatchup then
				stepMacroSimulationSlice(MAX_DAYS_PER_SLICE)
			elseif needsCrisisTopUp then
				maintainGalaxyCrises(3)
				syncCampaignsFromCrises()
			end
		end
	})
end

Event.Register("onGameStart", function()
	clearGeoCaches()
	if lastSimulationTime == 0 then
		lastSimulationTime = Game.time or 0
	end
	if next(treatyMap) == nil then
		seedMajorPowerTreaties()
	end
	maintainGalaxyCrises(math.min(getTargetGalaxyCrises(), 8))
	syncCampaignsFromCrises()
	local now = Game.time or 0
	local dateStr = formatCurrentDate()
	local frontPace = UniverseOptions.GetValue("frontierExpansion") or 1.0
	if #expansionProjects == 0 then
		if frontPace > 0.001 then
			for _ = 1, 7 do
				if #expansionProjects >= 5 then break end
				tryRunBackgroundSurveyors(12.0, frontPace, now, dateStr, true)
			end
			-- Stagger initial projects mid-flight so active convoys & history exist from Day 1
			local stagger = {
				{ prog = 84.0, m25 = true, m50 = true, m75 = true },
				{ prog = 100.0, convoy = true, cProg = 45.0, m25 = true, m50 = true, m75 = true },
				{ prog = 56.0, m25 = true, m50 = true },
				{ prog = 30.0, m25 = true },
				{ prog = 12.0 },
			}
			for idx, proj in ipairs(expansionProjects) do
				local stg = stagger[idx]
				if stg then
					proj.progress = stg.prog
					proj.milestone25Sent = stg.m25 == true
					proj.milestone50Sent = stg.m50 == true
					proj.milestone75Sent = stg.m75 == true
					if stg.convoy then
						proj.status = "CONVOY_TRANSIT"
						proj.convoyProgress = stg.cProg or 45.0
					end
					local ratio = (proj.progress or 0) / 100.0
					for _, mItem in pairs(proj.manifest or {}) do
						mItem.delivered = math.floor((mItem.required or 0) * ratio)
					end
				end
			end
			seedIntendedExpansionProspects(5, now, dateStr, Rand.New(math.floor(now) + 9137))
		end
		tryRunLivingGalaxyEvents(6.0, UniverseOptions.GetValue("geopoliticsScale") or 1.0, now, dateStr)
	elseif frontPace > 0.001 and countQueuedProspects() == 0 then
		seedIntendedExpansionProspects(4, now, nil, Rand.New(math.floor(now) + 9139))
	end
	if not macroTimerActive then
		macroTimerActive = true
		Timer:CallEvery(300, function()
			if not Game.player then
				macroTimerActive = false
				return true
			end
			if Game.InHyperspace and Game.InHyperspace() then
				return false
			end
			checkMacroSimulation(false)
			return false
		end)
	end
end)

Event.Register("onPlayerDocked", function()
	if MacroGalaxyEngine.GetPendingCatchupDays() > 0.01 then
		MacroGalaxyEngine.FlushPendingSimulation()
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
	expansionProspects = {}
	expansionProjects = {}
	distantOutposts = {}
	lastSimulationTime = 0
	catchupPending = false
	lastParallelSliceClock = 0
	frontierExpansionAccum = 0
	surveyorAccum = 0
	diplomacyAccum = 0
	outpostIncidentAccum = 0
	livingEventAccum = 0
	clearGeoCaches()
end)

local function serialize()
	if Game.player and not (Game.InHyperspace and Game.InHyperspace()) then
		MacroGalaxyEngine.FlushPendingSimulation()
	end
	return {
		activeCrises = activeCrises,
		activeCampaigns = activeCampaigns,
		campaignOutcomes = campaignOutcomes,
		truceMap = truceMap,
		treatyMap = treatyMap,
		borderTension = borderTension,
		factionGeoStats = factionGeoStats,
		collapsedFactions = collapsedFactions,
		expansionProspects = expansionProspects,
		expansionProjects = expansionProjects,
		distantOutposts = distantOutposts,
		lastSimulationTime = lastSimulationTime,
		frontierExpansionAccum = frontierExpansionAccum,
		surveyorAccum = surveyorAccum,
		diplomacyAccum = diplomacyAccum,
		outpostIncidentAccum = outpostIncidentAccum,
		livingEventAccum = livingEventAccum,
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
		expansionProspects = data.expansionProspects or {}
		expansionProjects = data.expansionProjects or {}
		distantOutposts = data.distantOutposts or {}
		lastSimulationTime = data.lastSimulationTime or (Game.time or 0)
		frontierExpansionAccum = data.frontierExpansionAccum or 0
		surveyorAccum = data.surveyorAccum or 0
		diplomacyAccum = data.diplomacyAccum or 0
		outpostIncidentAccum = data.outpostIncidentAccum or 0
		livingEventAccum = data.livingEventAccum or 0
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
		expansionProspects = {}
		expansionProjects = {}
		distantOutposts = {}
		lastSimulationTime = Game.time or 0
		frontierExpansionAccum = 0
		surveyorAccum = 0
		diplomacyAccum = 0
		outpostIncidentAccum = 0
		livingEventAccum = 0
	end
end

Serializer:Register("MacroGalaxyEngine", serialize, unserialize)

return MacroGalaxyEngine

