-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt
--
-- Plan N Milestone 4: Multi-Lens Galactic Map & Stackable Wide-Scale News Activity Dots

local Game       = require 'Game'
local ui         = require 'pigui'
local SystemPath = require 'SystemPath'

local colors     = ui.theme.colors
local pionillium = ui.fonts.pionillium
local Vector2    = _G.Vector2

local SectorMapOverlays = {}

local LENSES = {
	{ id = "TERRITORY",   label = "Territory",  legend = "Sovereign faction spheres & Voronoi borders (Major & Minor powers)" },
	{ id = "FRONTLINES",  label = "Frontlines", legend = "Crimson: Active War Frontlines  |  Amber: Border Flashpoints & Skirmishes" },
	{ id = "GROWTH",      label = "Growth",     legend = "Solid/Animated: Active Staging & Convoys  |  Dashed/Rings: Intended Prospects  |  Diamonds: Outposts" },
	{ id = "POLITICS",    label = "Politics",   legend = "Sub-mode colors faction governance, stability climate, or active pilot-relevant law" },
	{ id = "SECURITY",    label = "Security",   legend = "Red: Piracy / Insurgency / Warlords  |  Gold: Bounty Crackdowns  |  Blue: Strict Patrols" },
	{ id = "ECONOMY",     label = "Economy",    legend = "Cyan: Outbreak/Famine Relief  |  Amber: Fuel/Strike/Tariffs  |  Emerald: Boom/Subsidies" },
	{ id = "EXPLORATION", label = "Explore",    legend = "Green/Cyan Stars: Discovered/Pre-Charted  |  Diamonds: Deep Outposts  |  Rings: Survey Prospects" },
	{ id = "POPULATION",  label = "Population", legend = "Gold: Major Power Capitals & Core Hubs  |  Blue: Frontier & Outer Minor Enclaves" },
}

local POL_SUBMODES = {
	{ id = "GOVERNANCE", label = "Governance" },
	{ id = "STABILITY",  label = "Stability" },
	{ id = "POLICY",     label = "Pilot Law" },
}

local NEWS_CATS = {
	{ id = "ALL",          label = "All" },
	{ id = "POLITICS",     label = "Politics" },
	{ id = "FRONTLINE",    label = "Frontline" },
	{ id = "FRONTIER",     label = "Frontier" },
	{ id = "MARKET",       label = "Market" },
	{ id = "HUMANITARIAN", label = "Humanitarian" },
}

local NEWS_WINDOWS = {
	{ id = "24H", label = "24h", sec = 86400 },
	{ id = "7D",  label = "7d",  sec = 7 * 86400 },
	{ id = "ALL", label = "All", sec = nil },
}

local NEWS_CAT_COLORS = {
	FRONTLINE    = { 1.00, 0.27, 0.27 },
	POLITICS     = { 0.84, 0.37, 1.00 },
	FRONTIER     = { 0.30, 0.92, 0.61 },
	HUMANITARIAN = { 0.24, 0.86, 1.00 },
	MARKET       = { 1.00, 0.75, 0.18 },
}

local state = {
	activeLens   = "TERRITORY",
	polSubMode   = "GOVERNANCE",
	showNewsDots = true,
	newsCategory = "ALL",
	newsWindow   = "7D",
	legendCollapsed = false,
	lastSyncTime = -100,
	dirty        = true,
	dotTooltips  = {},
	homeCache    = {},
}

local function resolveSystemPath(spOrTbl)
	if not spOrTbl then return nil end
	if type(spOrTbl) == "userdata" then
		return spOrTbl
	end
	if type(spOrTbl) == "table" then
		local x = spOrTbl.sectorX or spOrTbl.x
		local y = spOrTbl.sectorY or spOrTbl.y
		local z = spOrTbl.sectorZ or spOrTbl.z
		local i = spOrTbl.systemIndex or spOrTbl.i or 0
		if x ~= nil and y ~= nil and z ~= nil then
			local ok, sp = pcall(SystemPath.New, x, y, z, i)
			if ok and sp then return sp end
		end
	end
	return nil
end

local function pathKey(sp)
	if not sp then return nil end
	return string.format("%d,%d,%d,%d", sp.sectorX or 0, sp.sectorY or 0, sp.sectorZ or 0, sp.systemIndex or 0)
end

local function getFactionHomePath(factionName)
	if not factionName or factionName == "" then return nil end
	if state.homeCache[factionName] ~= nil then
		return state.homeCache[factionName] or nil
	end
	if Game and Game.GetFaction then
		local ok, fac = pcall(Game.GetFaction, factionName)
		if ok and fac and fac.hasHomeworld and fac.homeworld then
			state.homeCache[factionName] = fac.homeworld
			return fac.homeworld
		end
	end
	state.homeCache[factionName] = false
	return nil
end

local function addDotWithTooltip(map, sp, sysName, r, g, b, radius, pulse, shape, cat, count, key, tooltip)
	if not map or not map.AddOverlayDot or not sp then return end
	map:AddOverlayDot(sp, sysName or "System", r, g, b, radius or 5.5, pulse == true, shape or 0, cat or "", count or 1, key)
	if tooltip then
		state.dotTooltips[key] = tooltip
	end
end

function SectorMapOverlays.InitFromSettings(settings)
	if not settings then return end
	state.activeLens   = settings.active_lens or "TERRITORY"
	state.polSubMode   = settings.pol_submode or "GOVERNANCE"
	if settings.show_news_dots == nil then
		settings.show_news_dots = true
	end
	state.showNewsDots = (settings.show_news_dots ~= false)
	state.newsCategory = settings.news_dot_cat or "ALL"
	state.newsWindow   = settings.news_dot_window or "7D"
	state.dirty        = true
end

function SectorMapOverlays.MarkDirty()
	state.dirty = true
end

function SectorMapOverlays.EnsureNewsDotsVisible(category)
	state.showNewsDots = true
	if category and NEWS_CAT_COLORS[category] then
		state.newsCategory = category
	else
		state.newsCategory = "ALL"
	end
	state.dirty = true
end

local function buildFrontlinesLens(map, MacroEngine)
	if not MacroEngine then return end
	if MacroEngine.GetActiveCampaigns then
		for idx, camp in ipairs(MacroEngine.GetActiveCampaigns() or {}) do
			if camp.factionName then
				map:SetFactionTintOverride(camp.factionName, 0.95, 0.22, 0.22, 1.25, true)
			end
			if camp.opponentFaction then
				map:SetFactionTintOverride(camp.opponentFaction, 0.95, 0.42, 0.20, 1.15, true)
			end
			local fromSp = getFactionHomePath(camp.factionName)
			local toSp = getFactionHomePath(camp.opponentFaction)
			if fromSp and toSp then
				map:AddOverlayArc(fromSp, toSp, 1.0, 0.22, 0.22, 2, 1.0, true)
			end
			for sIdx, spRaw in ipairs(camp.systemPaths or {}) do
				local sp = resolveSystemPath(spRaw)
				if sp then
					local sysName = (camp.systems and camp.systems[sIdx]) or "Contested System"
					addDotWithTooltip(map, sp, sysName, 1.0, 0.25, 0.25, 6.5, true, 0, "FRONTLINE", 1,
						"fl_camp_" .. tostring(idx) .. "_" .. tostring(sIdx), {
							title = sysName,
							subtitle = string.format("Active War Frontline — %s", camp.name or "Theater"),
							color = Color(255, 70, 70, 255),
							lines = {
								string.format("Belligerents: %s vs %s", camp.factionName or "?", camp.opponentFaction or "?"),
								"Heavy naval skirmishes & contested orbital lanes.",
							},
						})
				end
			end
		end
	end

	if MacroEngine.GetBorderTensions then
		for _, bt in ipairs(MacroEngine.GetBorderTensions() or {}) do
			if (bt.tension or 0) >= 45 then
				map:SetFactionTintOverride(bt.factionA, 0.95, 0.65, 0.18, 0.95, false)
				map:SetFactionTintOverride(bt.factionB, 0.95, 0.65, 0.18, 0.95, false)
				local spA = getFactionHomePath(bt.factionA)
				local spB = getFactionHomePath(bt.factionB)
				if spA and spB then
					map:AddOverlayArc(spA, spB, 1.0, 0.68, 0.18, 1, 1.0, (bt.tension >= 75))
				end
			end
		end
	end

	if MacroEngine.GetActiveCrises then
		for idx, c in ipairs(MacroEngine.GetActiveCrises() or {}) do
			if c.category == "FRONTLINE" or c.type == "BLOCKADE" or c.type == "INSURGENCY" or c.type == "PIRATE_RAID" or c.type == "PROXY_SKIRMISH" then
				local sp = resolveSystemPath(c.systemPath)
				if sp then
					local pirFx = MacroEngine.GetPiracyEffectForCrisis and MacroEngine.GetPiracyEffectForCrisis(c)
					addDotWithTooltip(map, sp, c.system or "Flashpoint", 1.0, 0.30, 0.25, 6.0, true, 0, "FRONTLINE", 1,
						"fl_crisis_" .. tostring(idx), {
							title = c.system or "Flashpoint",
							subtitle = (c.type or "CONFLICT"):gsub("_", " "),
							color = Color(255, 85, 75, 255),
							lines = {
								pirFx and pirFx.note or "Active security flashpoint along regional trade lanes.",
							},
						})
				end
			end
		end
	end
end

local function buildGrowthLens(map, MacroEngine)
	if not MacroEngine then return end
	if MacroEngine.GetActiveExpansionProjects then
		for idx, proj in ipairs(MacroEngine.GetActiveExpansionProjects() or {}) do
			if proj.factionName then
				map:SetFactionTintOverride(proj.factionName, 0.22, 0.90, 0.68, 1.15, true)
			end
			local fromSp = resolveSystemPath(proj.stagingSystemPath)
			local toSp = resolveSystemPath(proj.targetPath)
			local inTransit = (proj.status == "CONVOY_TRANSIT")
			if fromSp and toSp then
				map:AddOverlayArc(fromSp, toSp, 0.28, 0.92, 0.72, inTransit and 2 or 0, 1.0, inTransit)
			end
			if toSp then
				local prog = tonumber(proj.progress) or 0
				local stText = inTransit and "Builder Convoy En Route"
					or ((prog >= 75 and "Final Pre-Launch Staging") or (prog >= 35 and "Depot Staging Underway") or "Early Staging & Survey")
				addDotWithTooltip(map, toSp, proj.targetName or "Expansion Site", 0.30, 0.95, 0.72, 6.5, inTransit, 0, "FRONTIER", 1,
					"gr_proj_" .. tostring(idx), {
						title = proj.targetName or "Expansion Site",
						subtitle = string.format("Active Construction — %s", proj.factionName or "Faction"),
						color = Color(75, 240, 180, 255),
						lines = {
							"Status: " .. stText,
							"Staging Depot: " .. (proj.stagingSystemName or "Regional Hub"),
						},
					})
			end
		end
	end

	if MacroEngine.GetExpansionProspects then
		for idx, pr in ipairs(MacroEngine.GetExpansionProspects() or {}) do
			local fromSp = resolveSystemPath(pr.fromPath) or getFactionHomePath(pr.factionName)
			local toSp = resolveSystemPath(pr.targetPath)
			if fromSp and toSp then
				map:AddOverlayArc(fromSp, toSp, 0.40, 0.85, 1.0, 1, 0.75, false)
			end
			if toSp then
				addDotWithTooltip(map, toSp, pr.targetName or "Frontier Prospect", 0.40, 0.85, 1.0, 6.5, false, 2, "FRONTIER", 1,
					"gr_pros_" .. tostring(idx), {
						title = pr.targetName or "Frontier Prospect",
						subtitle = string.format("Intended Expansion Prospect — %s", pr.factionName or "?"),
						color = Color(100, 218, 255, 255),
						lines = {
							pr.summary or "Queued frontier survey & outpost candidate.",
							pr.playerSurveyed and "Backed by independent pilot survey telemetry." or "Identified by faction cartography desks.",
						},
					})
			end
		end
	end

	if MacroEngine.GetDistantOutposts then
		for idx, outp in ipairs(MacroEngine.GetDistantOutposts() or {}) do
			local sp = resolveSystemPath(outp.systemPath)
			if sp then
				local flipped = (outp.flipped == true)
				addDotWithTooltip(map, sp, outp.systemName or "Deep Outpost",
					flipped and 1.0 or 0.25, flipped and 0.30 or 0.85, flipped and 0.30 or 0.95,
					6.5, flipped, 1, flipped and "FRONTLINE" or "FRONTIER", 1,
					"gr_outp_" .. tostring(idx), {
						title = outp.stationName or outp.systemName or "Science Outpost",
						subtitle = string.format("Distant Outpost (%s)", outp.ownerFaction or "Frontier"),
						color = flipped and Color(255, 80, 80, 255) or Color(65, 220, 245, 255),
						lines = {
							flipped and "Alert: Contact lost following garrison disruption." or "Deep-space research & navigation relay operational.",
						},
					})
			end
		end
	end
end

local function buildPoliticsLens(map, PoliticsEngine)
	if not PoliticsEngine or not PoliticsEngine.GetAllFactionSummaries then return end
	local govColors = {
		FEDERAL_REPUBLIC = { 0.28, 0.58, 1.00 },
		PARLIAMENTARY    = { 0.25, 0.82, 0.92 },
		CORPORATE        = { 0.95, 0.76, 0.22 },
		MILITARY_JUNTA   = { 0.92, 0.28, 0.28 },
		MONARCHY         = { 0.74, 0.38, 0.95 },
		TECHNOCRACY      = { 0.26, 0.88, 0.65 },
		WARLORD          = { 0.95, 0.45, 0.16 },
	}
	for idx, f in ipairs(PoliticsEngine.GetAllFactionSummaries() or {}) do
		local dos = PoliticsEngine.GetFactionDossierSummary and PoliticsEngine.GetFactionDossierSummary(f.name) or nil
		local homeSp = getFactionHomePath(f.name)
		if state.polSubMode == "GOVERNANCE" then
			local c = govColors[f.govModel] or { 0.65, 0.65, 0.75 }
			map:SetFactionTintOverride(f.name, c[1], c[2], c[3], f.isMajor and 1.15 or 0.85, f.isMajor)
		elseif state.polSubMode == "STABILITY" then
			local ul = f.unrestLabel or "Calm"
			if ul == "Critical" then
				map:SetFactionTintOverride(f.name, 0.95, 0.25, 0.25, 1.20, true)
			elseif ul == "Elevated" or ul == "Restless" then
				map:SetFactionTintOverride(f.name, 0.95, 0.72, 0.20, 1.00, false)
			else
				map:SetFactionTintOverride(f.name, 0.25, 0.85, 0.55, 0.75, false)
			end
			if homeSp and dos and (dos.ballotOpenDays or dos.activePledgeSummary) then
				local isBallot = (dos.ballotOpenDays ~= nil)
				addDotWithTooltip(map, homeSp, f.name, isBallot and 0.35 or 0.82, isBallot and 0.95 or 0.42, isBallot and 0.55 or 1.0,
					f.isMajor and 6.5 or 5.0, isBallot, 0, "POLITICS", 1,
					"pol_st_" .. tostring(idx), {
						title = f.name,
						subtitle = string.format("%s — %s", dos.leaderFullName or "Leadership", dos.govLabel or ""),
						color = isBallot and Color(90, 240, 140, 255) or Color(210, 105, 255, 255),
						lines = {
							dos.publicConfidenceLine or "Confidence: Stable",
							dos.civicClimate or "",
							isBallot and string.format("Early Ballot Window OPEN (%dd left)", dos.ballotOpenDays) or (dos.activePledgeSummary or ""),
						},
					})
			end
		else -- POLICY (Pilot Law)
			local pl = dos and dos.pilotLaw
			if pl then
				local highlighted = false
				local r, g, b = 0.45, 0.55, 0.65
				if (pl.bountyMult or 1.0) > 1.05 then
					r, g, b = 0.95, 0.35, 0.22
					highlighted = true
				elseif pl.commodityPolicies and #pl.commodityPolicies > 0 then
					r, g, b = 0.25, 0.90, 0.58
					highlighted = true
				elseif (pl.dockingFeeMult or 1.0) < 0.92 or (pl.taxDeltaPct or 0) <= -0.5 then
					r, g, b = 0.28, 0.85, 1.0
					highlighted = true
				elseif pl.contrabandMode == "STRICT" then
					r, g, b = 0.78, 0.38, 0.96
					highlighted = true
				end
				if highlighted then
					map:SetFactionTintOverride(f.name, r, g, b, 1.15, true)
					if homeSp then
						local lines = { pl.compactLine }
						for _, cp in ipairs(pl.commodityPolicies or {}) do
							table.insert(lines, cp)
						end
						addDotWithTooltip(map, homeSp, f.name, r, g, b, f.isMajor and 6.5 or 5.0, false, 0, "POLITICS", 1,
							"pol_law_" .. tostring(idx), {
								title = f.name,
								subtitle = "Posted Pilot Law & Policy",
								color = Color(math.floor(r * 255), math.floor(g * 255), math.floor(b * 255), 255),
								lines = lines,
							})
					end
				end
			end
		end
	end
end

local function buildSecurityLens(map, MacroEngine, PoliticsEngine)
	if PoliticsEngine and PoliticsEngine.GetAllFactionSummaries then
		for _, f in ipairs(PoliticsEngine.GetAllFactionSummaries() or {}) do
			local dos = PoliticsEngine.GetFactionDossierSummary and PoliticsEngine.GetFactionDossierSummary(f.name) or nil
			local pl = dos and dos.pilotLaw
			if f.govModel == "WARLORD" then
				map:SetFactionTintOverride(f.name, 0.95, 0.25, 0.20, 1.15, true)
			elseif pl and (pl.bountyMult or 1.0) > 1.05 then
				map:SetFactionTintOverride(f.name, 0.98, 0.72, 0.20, 1.05, true)
			elseif pl and pl.contrabandMode == "STRICT" then
				map:SetFactionTintOverride(f.name, 0.30, 0.62, 0.98, 0.90, false)
			end
		end
	end
	if MacroEngine and MacroEngine.GetActiveCrises then
		for idx, c in ipairs(MacroEngine.GetActiveCrises() or {}) do
			local pirFx = MacroEngine.GetPiracyEffectForCrisis and MacroEngine.GetPiracyEffectForCrisis(c)
			if pirFx then
				local sp = resolveSystemPath(c.systemPath)
				if sp then
					addDotWithTooltip(map, sp, c.system or "Hazard System", 1.0, 0.35, 0.20, 6.0, true, 0, "FRONTLINE", 1,
						"sec_cr_" .. tostring(idx), {
							title = c.system or "Hazard System",
							subtitle = "Security & Interdiction Advisory",
							color = Color(255, 90, 50, 255),
							lines = { pirFx.note },
						})
				end
			end
		end
	end
end

local function buildEconomyLens(map, MacroEngine, PoliticsEngine)
	if PoliticsEngine and PoliticsEngine.GetAllFactionSummaries then
		for _, f in ipairs(PoliticsEngine.GetAllFactionSummaries() or {}) do
			local dos = PoliticsEngine.GetFactionDossierSummary and PoliticsEngine.GetFactionDossierSummary(f.name) or nil
			local pl = dos and dos.pilotLaw
			if pl and pl.commodityPolicies and #pl.commodityPolicies > 0 then
				map:SetFactionTintOverride(f.name, 0.28, 0.90, 0.60, 1.05, true)
			elseif pl and math.abs(pl.taxDeltaPct or 0) >= 1.5 then
				map:SetFactionTintOverride(f.name, 0.95, 0.72, 0.20, 0.95, false)
			end
		end
	end
	if MacroEngine and MacroEngine.GetActiveCrises then
		for idx, c in ipairs(MacroEngine.GetActiveCrises() or {}) do
			local fxList = MacroEngine.GetCommodityEffectsForCrisis and MacroEngine.GetCommodityEffectsForCrisis(c) or {}
			if #fxList > 0 then
				local sp = resolveSystemPath(c.systemPath)
				if sp then
					local r, g, b = 1.0, 0.75, 0.18
					if c.type == "OUTBREAK" or c.type == "FAMINE" or c.type == "REFUGEE_INFLUX" then
						r, g, b = 0.24, 0.86, 1.00
					elseif c.type == "MINERAL_RUSH" or c.type == "TECH_BOOM" or c.type == "PEACE_SUMMIT" then
						r, g, b = 0.30, 0.92, 0.60
					elseif c.type == "FINANCIAL_CRASH" or c.type == "BLOCKADE" then
						r, g, b = 0.95, 0.35, 0.30
					end
					local lines = {}
					for _, fx in ipairs(fxList) do
						if fx.note then table.insert(lines, fx.note) end
					end
					addDotWithTooltip(map, sp, c.system or "Market System", r, g, b, 6.0, false, 0, "MARKET", 1,
						"ec_cr_" .. tostring(idx), {
							title = c.system or "Market System",
							subtitle = (c.type or "MARKET"):gsub("_", " "),
							color = Color(math.floor(r * 255), math.floor(g * 255), math.floor(b * 255), 255),
							lines = lines,
						})
				end
			end
		end
	end
end

local function buildExplorationLens(map, MacroEngine, PoliticsEngine)
	if PoliticsEngine and PoliticsEngine.GetAllFactionSummaries then
		for _, f in ipairs(PoliticsEngine.GetAllFactionSummaries() or {}) do
			local dos = PoliticsEngine.GetFactionDossierSummary and PoliticsEngine.GetFactionDossierSummary(f.name) or nil
			if dos and dos.activeMandateName and string.find(dos.activeMandateName, "Frontier", 1, true) then
				map:SetFactionTintOverride(f.name, 0.25, 0.88, 0.65, 0.95, true)
			end
		end
	end
	if MacroEngine then
		if MacroEngine.GetExpansionProspects then
			for idx, pr in ipairs(MacroEngine.GetExpansionProspects() or {}) do
				local toSp = resolveSystemPath(pr.targetPath)
				if toSp then
					addDotWithTooltip(map, toSp, pr.targetName or "Survey Prospect", 0.35, 0.92, 0.72, 6.0, false, 2, "FRONTIER", 1,
						"ex_pr_" .. tostring(idx), {
							title = pr.targetName or "Survey Prospect",
							subtitle = "Cartography & Expansion Candidate — " .. (pr.factionName or "?"),
							color = Color(90, 235, 185, 255),
							lines = { pr.summary or "High-value frontier survey target." },
						})
				end
			end
		end
		if MacroEngine.GetDistantOutposts then
			for idx, outp in ipairs(MacroEngine.GetDistantOutposts() or {}) do
				local sp = resolveSystemPath(outp.systemPath)
				if sp then
					addDotWithTooltip(map, sp, outp.systemName or "Science Outpost", 0.24, 0.86, 1.0, 6.0, false, 1, "FRONTIER", 1,
						"ex_out_" .. tostring(idx), {
							title = outp.stationName or outp.systemName or "Science Outpost",
							subtitle = "Deep-Range Science Outpost (" .. (outp.ownerFaction or "?") .. ")",
							color = Color(60, 220, 255, 255),
							lines = { "Active cartography & telemetry relay." },
						})
				end
			end
		end
	end
end

local function buildPopulationLens(map, PoliticsEngine)
	if not PoliticsEngine or not PoliticsEngine.GetAllFactionSummaries then return end
	for idx, f in ipairs(PoliticsEngine.GetAllFactionSummaries() or {}) do
		local homeSp = getFactionHomePath(f.name)
		if f.isMajor then
			map:SetFactionTintOverride(f.name, 1.0, 0.78, 0.24, 1.25, true)
			if homeSp then
				addDotWithTooltip(map, homeSp, f.name, 1.0, 0.82, 0.28, 7.5, false, 0, "POPULATION", 1,
					"pop_maj_" .. tostring(idx), {
						title = f.name,
						subtitle = "Major Power Core Hub",
						color = Color(255, 210, 70, 255),
						lines = {
							"Government: " .. (f.govLabel or "Unknown"),
							"Capital & Core Industrial Cluster",
						},
					})
			end
		else
			map:SetFactionTintOverride(f.name, 0.35, 0.58, 0.88, 0.45, false)
		end
	end
end

local function appendNewsActivityDots(map)
	local okInter, InterCast = pcall(require, 'modules.InterCast.InterCast')
	if not okInter or not InterCast or not InterCast.GetArticles then return end

	local catQuery = (state.newsCategory == "ALL") and "ALL" or state.newsCategory
	local articles = InterCast.GetArticles(catQuery) or {}
	local now = (Game and Game.time) or 0
	local winSec = nil
	for _, w in ipairs(NEWS_WINDOWS) do
		if w.id == state.newsWindow then winSec = w.sec break end
	end

	local bySystem = {}
	for _, art in ipairs(articles) do
		local passTime = true
		if winSec and now > 0 and art.timestamp then
			passTime = ((now - art.timestamp) <= winSec)
		end
		if passTime then
			local sp = resolveSystemPath(art.systemPath) or getFactionHomePath(art.factionName)
			if sp then
				local k = pathKey(sp)
				local bucket = bySystem[k]
				if not bucket then
					bucket = {
						sp = sp,
						sysName = art.system or art.factionName or "System",
						count = 0,
						urgent = false,
						topCat = art.category or "POLITICS",
						articles = {},
					}
					bySystem[k] = bucket
				end
				bucket.count = bucket.count + 1
				if art.urgent then bucket.urgent = true end
				if #bucket.articles < 3 then
					table.insert(bucket.articles, art)
				end
			end
		end
	end

	for k, b in pairs(bySystem) do
		local c = NEWS_CAT_COLORS[b.topCat] or NEWS_CAT_COLORS.POLITICS
		local r = math.min(8.5, 5.2 + (b.count - 1) * 0.9)
		local pulse = b.urgent or (b.count >= 3)
		local lines = {}
		for _, art in ipairs(b.articles) do
			local tier = (art.tier == "REGIONAL") and "REG" or "FP"
			table.insert(lines, string.format("[%s] [%s] %s", art.date or "?", tier, art.headline or "Dispatch"))
		end
		addDotWithTooltip(map, b.sp, b.sysName, c[1], c[2], c[3], r, pulse, 0, b.topCat, b.count,
			"news:" .. k, {
				title = b.sysName,
				subtitle = string.format("InterCast Activity (%d dispatch%s)", b.count, b.count == 1 and "" or "es"),
				color = Color(math.floor(c[1] * 255), math.floor(c[2] * 255), math.floor(c[3] * 255), 255),
				lines = lines,
			})
	end
end

function SectorMapOverlays.SyncOverlays(map, settings, force)
	if not map or not map.ClearOverlayDots then return end
	local nowReal = ui.getTime and ui.getTime() or os.clock()
	if not force and not state.dirty and (nowReal - state.lastSyncTime) < 2.0 then
		return
	end
	state.dirty = false
	state.lastSyncTime = nowReal

	map:ClearOverlayDots()
	map:ClearOverlayArcs()
	map:ClearFactionTintOverrides()
	state.dotTooltips = {}

	local lens = state.activeLens or "TERRITORY"
	if map.SetDrawUnchartedOverlay then
		map:SetDrawUnchartedOverlay(lens == "EXPLORATION" or (settings and settings.draw_uncharted_overlay == true))
	end
	if map.SetDrawConflictOverlay then
		map:SetDrawConflictOverlay(lens == "FRONTLINES" or lens == "ECONOMY" or (settings and settings.draw_conflict_overlay == true))
	end
	if map.SetDrawExpansionOverlay then
		map:SetDrawExpansionOverlay(lens == "TERRITORY" and (not settings or settings.draw_expansion_overlay ~= false))
	end

	map:SetNeutralBubbleDim((lens == "TERRITORY") and 1.0 or 0.28)

	local okMacro, MacroEngine = pcall(require, 'modules.MacroGalaxy.MacroGalaxyEngine')
	local okPE, PoliticsEngine = pcall(require, 'modules.MacroGalaxy.PoliticsEngine')
	if not okMacro then MacroEngine = nil end
	if not okPE then PoliticsEngine = nil end

	if lens == "FRONTLINES" then
		buildFrontlinesLens(map, MacroEngine)
	elseif lens == "GROWTH" then
		buildGrowthLens(map, MacroEngine)
	elseif lens == "POLITICS" then
		buildPoliticsLens(map, PoliticsEngine)
	elseif lens == "SECURITY" then
		buildSecurityLens(map, MacroEngine, PoliticsEngine)
	elseif lens == "ECONOMY" then
		buildEconomyLens(map, MacroEngine, PoliticsEngine)
	elseif lens == "EXPLORATION" then
		buildExplorationLens(map, MacroEngine, PoliticsEngine)
	elseif lens == "POPULATION" then
		buildPopulationLens(map, PoliticsEngine)
	end

	if state.showNewsDots then
		appendNewsActivityDots(map)
	end
end

function SectorMapOverlays.DrawSidebarPanel(map, settings)
	if not map then return end

	local availW = ui.getContentRegion().x
	local btnW2 = math.max(80, math.floor((availW - 8) * 0.5))
	local btnW3 = math.max(54, math.floor((availW - 12) / 3))

	ui.textColored(colors.uiPrimaryLight, "STRATEGIC MAP LENS")
	ui.withFont(pionillium.details, function()
		ui.textColored(colors.fontDim, "Select 1 base lens; non-Territory lenses dim neutral spheres.")
	end)
	ui.spacing()

	for idx, lDef in ipairs(LENSES) do
		local isSel = (state.activeLens == lDef.id)
		if ui.button(lDef.label .. "##lens_" .. lDef.id, Vector2(btnW2, 0), isSel and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
			state.activeLens = lDef.id
			if settings then settings.active_lens = lDef.id end
			state.dirty = true
			SectorMapOverlays.SyncOverlays(map, settings, true)
		end
		if (idx % 2) == 1 and idx < #LENSES then
			ui.sameLine(nil, 6)
		end
	end

	if state.activeLens == "POLITICS" then
		ui.spacing()
		ui.textColored(colors.alertYellow, "Politics Sub-Mode:")
		for idx, sm in ipairs(POL_SUBMODES) do
			local isSel = (state.polSubMode == sm.id)
			if ui.button(sm.label .. "##polSub_" .. sm.id, Vector2(btnW3, 0), isSel and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
				state.polSubMode = sm.id
				if settings then settings.pol_submode = sm.id end
				state.dirty = true
				SectorMapOverlays.SyncOverlays(map, settings, true)
			end
			if idx < #POL_SUBMODES then
				ui.sameLine(nil, 6)
			end
		end
	end

	ui.spacing()
	ui.separator()
	ui.spacing()

	ui.textColored(colors.uiPrimaryLight, "INTERCAST NEWS ACTIVITY DOTS")
	local chDots, newDots = ui.checkbox("Show News Dots on Map##sbNewsDots", state.showNewsDots)
	if chDots then
		state.showNewsDots = newDots
		if settings then settings.show_news_dots = newDots end
		state.dirty = true
		SectorMapOverlays.SyncOverlays(map, settings, true)
	end

	if state.showNewsDots then
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.fontDim, "Category Filter:")
			for idx, nc in ipairs(NEWS_CATS) do
				local isSel = (state.newsCategory == nc.id)
				if ui.button(nc.label .. "##ndCat_" .. nc.id, Vector2(btnW3, 0), isSel and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
					state.newsCategory = nc.id
					if settings then settings.news_dot_cat = nc.id end
					state.dirty = true
					SectorMapOverlays.SyncOverlays(map, settings, true)
				end
				if (idx % 3) ~= 0 and idx < #NEWS_CATS then
					ui.sameLine(nil, 6)
				end
			end

			ui.spacing()
			ui.textColored(colors.fontDim, "Time Window:")
			for idx, nw in ipairs(NEWS_WINDOWS) do
				local isSel = (state.newsWindow == nw.id)
				if ui.button(nw.label .. "##ndWin_" .. nw.id, Vector2(btnW3, 0), isSel and ui.theme.buttonColors.selected or ui.theme.buttonColors.default) then
					state.newsWindow = nw.id
					if settings then settings.news_dot_window = nw.id end
					state.dirty = true
					SectorMapOverlays.SyncOverlays(map, settings, true)
				end
				if idx < #NEWS_WINDOWS then
					ui.sameLine(nil, 6)
				end
			end

			ui.spacing()
			ui.textWrapped("Hover any highlighted dot for headlines; click a dot to select that star system.")
		end)
	end
end

local function drawLegendGlyph(shape, col)
	local p = ui.getCursorScreenPos()
	local cx = p.x + 9
	local cy = p.y + 8
	ui.dummy(Vector2(18, 16))
	if shape == "SPHERE" then
		local fill = Color(col.r, col.g, col.b, 95)
		ui.addCircleFilled(Vector2(cx, cy), 6.0, fill, 16)
		ui.addCircle(Vector2(cx, cy), 6.0, col, 16, 1.5)
	elseif shape == "DOT" then
		ui.addCircleFilled(Vector2(cx, cy), 5.2, Color(8, 12, 20, 220), 14)
		ui.addCircleFilled(Vector2(cx, cy), 4.0, col, 14)
		ui.addCircleFilled(Vector2(cx, cy), 1.4, Color(255, 255, 255, 220), 10)
	elseif shape == "PULSE_DOT" then
		ui.addCircle(Vector2(cx, cy), 6.8, Color(col.r, col.g, col.b, 140), 16, 1.3)
		ui.addCircleFilled(Vector2(cx, cy), 4.0, col, 14)
		ui.addCircleFilled(Vector2(cx, cy), 1.4, Color(255, 255, 255, 220), 10)
	elseif shape == "RING" then
		ui.addCircle(Vector2(cx, cy), 4.6, col, 16, 1.6)
		ui.addLine(Vector2(cx - 7, cy), Vector2(cx - 3.5, cy), col, 1.2)
		ui.addLine(Vector2(cx + 3.5, cy), Vector2(cx + 7, cy), col, 1.2)
		ui.addLine(Vector2(cx, cy - 7), Vector2(cx, cy - 3.5), col, 1.2)
		ui.addLine(Vector2(cx, cy + 3.5), Vector2(cx, cy + 7), col, 1.2)
	elseif shape == "DIAMOND" then
		local r = 5.2
		ui.addLine(Vector2(cx, cy - r), Vector2(cx + r, cy), col, 1.8)
		ui.addLine(Vector2(cx + r, cy), Vector2(cx, cy + r), col, 1.8)
		ui.addLine(Vector2(cx, cy + r), Vector2(cx - r, cy), col, 1.8)
		ui.addLine(Vector2(cx - r, cy), Vector2(cx, cy - r), col, 1.8)
	elseif shape == "SOLID_LINE" then
		ui.addLine(Vector2(p.x + 2, cy), Vector2(p.x + 16, cy), col, 2.2)
	elseif shape == "DASHED_LINE" then
		ui.addLine(Vector2(p.x + 2, cy), Vector2(p.x + 6, cy), col, 2.0)
		ui.addLine(Vector2(p.x + 8, cy), Vector2(p.x + 12, cy), col, 2.0)
		ui.addLine(Vector2(p.x + 14, cy), Vector2(p.x + 17, cy), col, 2.0)
	elseif shape == "ANIM_LINE" then
		ui.addLine(Vector2(p.x + 2, cy), Vector2(p.x + 15, cy), col, 2.2)
		ui.addLine(Vector2(p.x + 11, cy - 3), Vector2(p.x + 16, cy), col, 1.8)
		ui.addLine(Vector2(p.x + 11, cy + 3), Vector2(p.x + 16, cy), col, 1.8)
	end
end

local function drawLegendRow(shape, col, text)
	drawLegendGlyph(shape, col)
	ui.sameLine(nil, 4)
	ui.text(text)
end

local function getLensLegendRows(lens, settings)
	if lens == "TERRITORY" then
		local rows = {
			{ "SPHERE", Color(100, 175, 255, 255), "Sovereign Faction Spheres & Borders" },
		}
		if not settings or settings.draw_expansion_overlay ~= false then
			table.insert(rows, { "DASHED_LINE", Color(90, 215, 255, 255), "Active Expansion Corridors" })
		end
		return "TERRITORY", rows
	elseif lens == "FRONTLINES" then
		return "FRONTLINES & CONFLICTS", {
			{ "SPHERE",      Color(245, 58, 58, 255),  "Active War Belligerents" },
			{ "ANIM_LINE",   Color(255, 65, 65, 255),  "Active War Frontline / Assault" },
			{ "PULSE_DOT",   Color(255, 75, 75, 255),  "Contested / Blockade / Insurgency" },
			{ "SPHERE",      Color(245, 168, 45, 255), "High Border Tension" },
			{ "DASHED_LINE", Color(255, 175, 45, 255), "Diplomatic Flashpoint Border" },
		}
	elseif lens == "GROWTH" then
		return "GALACTIC GROWTH & EXPANSION", {
			{ "SPHERE",      Color(58, 230, 175, 255), "Sponsoring / Expanding Faction" },
			{ "ANIM_LINE",   Color(72, 235, 185, 255), "Staging Corridor / Builder Convoy" },
			{ "DASHED_LINE", Color(100, 218, 255, 255),"Intended Expansion Vector" },
			{ "RING",        Color(100, 218, 255, 255),"Queued Frontier Prospect" },
			{ "DIAMOND",     Color(64, 218, 242, 255), "Distant Science Outpost (Red = Lost)" },
		}
	elseif lens == "POLITICS" then
		if state.polSubMode == "GOVERNANCE" then
			return "POLITICS: GOVERNANCE", {
				{ "SPHERE", Color(72, 148, 255, 255),  "Federal Republic" },
				{ "SPHERE", Color(64, 209, 235, 255),  "Parliamentary Confederation" },
				{ "SPHERE", Color(242, 194, 56, 255),  "Corporate Board" },
				{ "SPHERE", Color(235, 72, 72, 255),   "Military Junta" },
				{ "SPHERE", Color(189, 97, 242, 255),  "Hereditary Monarchy" },
				{ "SPHERE", Color(66, 224, 166, 255),  "Planned Technocracy" },
				{ "SPHERE", Color(242, 115, 41, 255),  "Warlord Syndicate" },
			}
		elseif state.polSubMode == "STABILITY" then
			return "POLITICS: STABILITY", {
				{ "SPHERE",    Color(64, 217, 140, 255), "Calm Civic Climate" },
				{ "SPHERE",    Color(242, 184, 51, 255), "Restless / Elevated Tension" },
				{ "SPHERE",    Color(242, 64, 64, 255),  "Critical Unrest / Martial Law" },
				{ "PULSE_DOT", Color(90, 242, 140, 255), "Early Ballot Window Open" },
				{ "DOT",       Color(209, 107, 255, 255),"Active Public Policy Pledge" },
			}
		else
			return "POLITICS: PILOT LAW", {
				{ "DOT", Color(242, 89, 56, 255),  "Wanted Bounty Crackdown (+)" },
				{ "DOT", Color(64, 230, 148, 255), "Active Commodity Subsidy" },
				{ "DOT", Color(72, 217, 255, 255), "Free-Port / Low Docking & Tax" },
				{ "DOT", Color(199, 97, 245, 255), "Strict Customs Inspection" },
			}
		end
	elseif lens == "SECURITY" then
		return "SECURITY & PIRACY THREAT", {
			{ "SPHERE",    Color(242, 64, 51, 255),  "Warlord / Lawless Enclave" },
			{ "SPHERE",    Color(250, 184, 51, 255), "Active Bounty Crackdown" },
			{ "SPHERE",    Color(77, 158, 250, 255), "Strict Patrol Jurisdiction" },
			{ "PULSE_DOT", Color(255, 90, 50, 255),  "Piracy / Insurgency / Raid Alert" },
		}
	elseif lens == "ECONOMY" then
		return "ECONOMIC WEATHER & CRISES", {
			{ "SPHERE", Color(72, 230, 153, 255), "Active Commodity Subsidies" },
			{ "SPHERE", Color(242, 184, 51, 255), "Elevated Tax / Tariff Policy" },
			{ "DOT",    Color(61, 219, 255, 255), "Outbreak / Famine Relief" },
			{ "DOT",    Color(255, 191, 46, 255), "Fuel / Strike / Tariff Impact" },
			{ "DOT",    Color(77, 235, 153, 255), "Mineral Rush / Tech Boom" },
			{ "DOT",    Color(242, 89, 77, 255),  "Financial Crash / Blockade" },
		}
	elseif lens == "EXPLORATION" then
		return "EXPLORATION FRONTIER", {
			{ "DIAMOND", Color(75, 255, 145, 255), "Discovered by You" },
			{ "DIAMOND", Color(55, 215, 255, 255), "Pre-Charted System" },
			{ "DIAMOND", Color(61, 219, 255, 255), "Distant Science Outpost" },
			{ "RING",    Color(89, 235, 184, 255), "Frontier Survey Prospect" },
			{ "SPHERE",  Color(64, 224, 166, 255), "Frontier Expansion Mandate" },
		}
	elseif lens == "POPULATION" then
		return "POPULATION & HUBS", {
			{ "DOT",    Color(255, 209, 71, 255), "Major Power Core Capital" },
			{ "SPHERE", Color(89, 148, 224, 255), "Minor & Outer Frontier Enclaves" },
		}
	end
	return "MAP LEGEND", {}
end

function SectorMapOverlays.DrawLegend(map, settings)
	if not map then return end

	local wndPos = Vector2(ui.screenWidth - 16, ui.screenHeight - 16)
	ui.setNextWindowPos(wndPos, "Always", Vector2(1.0, 1.0))
	local flags = ui.WindowFlags { "NoTitleBar", "NoMove", "AlwaysAutoResize", "NoScrollbar", "NoFocusOnAppearing" }

	ui.withStyleColors({ WindowBg = Color(10, 14, 24, 224) }, function()
		ui.window("##SectorMapLegend", flags, function()
			ui.withFont(pionillium.details, function()
				if state.legendCollapsed then
					if ui.button("Map Legend [+]##legendExpand", Vector2(0, 0), ui.theme.buttonColors.default) then
						state.legendCollapsed = false
					end
					return
				end

				local title, rows = getLensLegendRows(state.activeLens or "TERRITORY", settings)
				ui.textColored(colors.uiPrimaryLight, title)
				ui.sameLine(nil, 12)
				if ui.button("-##legendCollapse", Vector2(22, 0), ui.theme.buttonColors.default) then
					state.legendCollapsed = true
				end

				ui.separator()
				for _, r in ipairs(rows) do
					drawLegendRow(r[1], r[2], r[3])
				end

				if state.showNewsDots then
					ui.spacing()
					ui.separator()
					local winLbl = (state.newsWindow == "24H" and "24h") or (state.newsWindow == "7D" and "7d") or "All"
					ui.textColored(colors.alertYellow, "NEWS DOTS (" .. winLbl .. ")")
					drawLegendRow("DOT", Color(255, 70, 70, 255),  "Frontline")
					drawLegendRow("DOT", Color(215, 95, 255, 255), "Politics")
					drawLegendRow("DOT", Color(75, 235, 155, 255), "Frontier")
					drawLegendRow("DOT", Color(60, 220, 255, 255), "Humanitarian")
					drawLegendRow("DOT", Color(255, 190, 45, 255), "Market")
					drawLegendRow("PULSE_DOT", Color(235, 235, 235, 255), "Flash / Multi-Story (Hover)")
				end
			end)
		end)
	end)
end

function SectorMapOverlays.DrawHoveredDotTooltip(map)
	if not map or not map.GetHoveredOverlayDot then return end
	local hov = map:GetHoveredOverlayDot()
	if not hov or not hov.key then return end
	local tip = state.dotTooltips[hov.key]
	if not tip then return end

	local mpos = ui.getMousePos()
	ui.setNextWindowPos(Vector2(mpos.x + 18, mpos.y + 18), "Always", Vector2(0, 0))
	ui.setNextWindowSizeConstraints(Vector2(240, 0), Vector2(440, 260))
	local flags = ui.WindowFlags { "NoTitleBar", "NoMove", "AlwaysAutoResize", "NoInputs", "NoFocusOnAppearing" }

	ui.withStyleColors({ WindowBg = Color(12, 16, 28, 240) }, function()
		ui.window("##SectorMapOverlayTooltip", flags, function()
			ui.textColored(tip.color or colors.uiPrimaryLight, tip.title or hov.systemName or "System")
			if tip.subtitle and tip.subtitle ~= "" then
				ui.withFont(pionillium.details, function()
					ui.textColored(colors.fontDim, tip.subtitle)
				end)
			end
			if tip.lines and #tip.lines > 0 then
				ui.separator()
				ui.withFont(pionillium.details, function()
					for _, ln in ipairs(tip.lines) do
						if ln and ln ~= "" then
							ui.textWrapped("• " .. ln)
						end
					end
				end)
			end
			ui.withFont(pionillium.details, function()
				ui.textColored(colors.fontDim, "Click dot to select system")
			end)
		end)
	end)
end

return SectorMapOverlays
