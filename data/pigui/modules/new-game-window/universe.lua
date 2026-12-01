-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local ui = require 'pigui'
local Defs = require 'pigui.modules.new-game-window.defs'
local GameParam = require 'pigui.modules.new-game-window.game-param'
local UniverseOptions = require 'UniverseOptions'

local Universe = GameParam.New("Universe Options", "universe")

Universe.TabName = "Universe"

local cardFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY' }
local noScrollFlags = ui.WindowFlags { 'NoScrollbar', 'NoScrollWithMouse' }

local UNIVERSE_PRESETS = {
	{
		id = "standard",
		label = "Standard Expanse",
		options = UniverseOptions.Sanitize(nil),
	},
	{
		id = "sol_only",
		label = "Sol Only (1)",
		options = UniverseOptions.Sanitize({
			startingFactionCount = 1,
			randomizeFactions    = false,
			territoryMode        = "CONSOLIDATED",
			geopoliticsScale     = 0.75,
		}),
	},
	{
		id = "few_superpowers",
		label = "Few Superpowers",
		options = UniverseOptions.Sanitize({
			startingFactionCount = 20,
			randomizeFactions    = true,
			territoryMode        = "CONSOLIDATED",
			geopoliticsScale     = 1.25,
			crisisIntensity      = 1.25,
		}),
	},
	{
		id = "quiet_frontier",
		label = "Quiet Frontier",
		options = UniverseOptions.Sanitize({
			startingFactionCount = 45,
			territoryMode        = "OPEN_FRONTIER",
			geopoliticsScale     = 0.60,
			crisisIntensity      = 0.60,
			frontierExpansion    = 1.25,
			pirateActivity       = 0.60,
		}),
	},
	{
		id = "total_war",
		label = "Total War",
		options = UniverseOptions.Sanitize({
			startingFactionCount = 104,
			geopoliticsScale     = 2.25,
			crisisIntensity      = 2.00,
			splinterChance       = 0.75,
			coreResilience       = false,
		}),
	},
	{
		id = "lawless_rim",
		label = "Lawless Rim",
		options = UniverseOptions.Sanitize({
			startingFactionCount = 75,
			territoryMode        = "OPEN_FRONTIER",
			distantEnclave       = true,
			pirateActivity       = 1.80,
			policePresence       = 0.40,
			taxScale             = 0.50,
			wearScale            = 1.50,
		}),
	},
}

local function getGeoTierInfo(scale)
	local s = scale or 1.0
	if s <= 0.001 then
		return "Static", "Borders stay fixed in AI-vs-AI wars unless you personally tip a campaign."
	elseif s <= 0.65 then
		return "Slow", "Rare border shifts over a decade, mostly when a power is stretched thin."
	elseif s <= 1.35 then
		return "Standard", "Modest evolution: a handful of border shifts or occasional splinters over ~5 years."
	elseif s <= 2.15 then
		return "Dynamic", "Active frontier wars with noticeable border redraws every 1-2 years."
	else
		return "Volatile", "Rapid galactic upheaval with frequent annexations and splinter rebellions."
	end
end

function Universe.getPaceLabel(scale)
	local s = UniverseOptions.Sanitize({ geopoliticsScale = scale }).geopoliticsScale
	local tier = getGeoTierInfo(s)
	return string.format("%.2fx (%s)", s, tier)
end

Universe.value = UniverseOptions.Sanitize(nil)
Universe.availableFactionCount = nil
Universe.onOptionsChanged = nil

local layout = {}
local pendingRebuild = false

local function notifyOptionsChanged()
	pendingRebuild = false
	if Universe.onOptionsChanged then
		Universe.onOptionsChanged()
	end
end

function Universe:isValid()
	if type(self.value) ~= "table" then return false end
	local s = self.value.geopoliticsScale
	local cnt = self.value.startingFactionCount
	return type(s) == "number" and s == s and s >= 0.0 and s <= 3.0
		and type(cnt) == "number" and cnt == cnt and cnt >= 1 and cnt <= 135
end

function Universe:fromStartVariant(_)
	self.value = UniverseOptions.Sanitize(self.value)
end

function Universe:fromSaveGame(saveGame)
	local lm = saveGame and saveGame.lua_modules_json
	local udb = lm and lm.UniverseOptionsDB
	if type(udb) == "table" and type(udb.options) == "table" then
		self.value = UniverseOptions.Sanitize(udb.options)
		return nil
	end
	local mg = lm and lm.MacroGalaxyEngine
	if type(mg) == "table" and type(mg.universeOptions) == "table" then
		self.value = UniverseOptions.Sanitize(mg.universeOptions)
		return nil
	end
	self.value = UniverseOptions.Sanitize(nil)
	return nil
end

function Universe:resetDefaults()
	self.value = UniverseOptions.Sanitize(nil)
	notifyOptionsChanged()
end

function Universe:updateLayout()
	layout.cardWidth = Defs.contentRegion.x - Defs.scrollWidth - 4
end

function Universe:updateParams()
end

local function matchesPreset(val, presetOpts)
	for k, pv in pairs(presetOpts) do
		if type(pv) == "number" then
			if math.abs((val[k] or 0) - pv) > 0.02 then
				return false
			end
		elseif val[k] ~= pv then
			return false
		end
	end
	return true
end

local function drawCardHeader(title, colors)
	ui.textColored(colors.uiPrimaryLight or colors.white, title)
	ui.separator()
end

local function setRowTooltip(tooltip)
	if tooltip and tooltip ~= "" and ui.isItemHovered() then
		ui.setTooltip(tooltip)
	end
end

local function drawFloatRow(id, label, val, minVal, maxVal, fmt, hint, tooltip, labelW, sliderW, colors)
	ui.alignTextToFramePadding()
	ui.text(label)
	setRowTooltip(tooltip)
	ui.sameLine(labelW)
	ui.nextItemWidth(sliderW)
	local newVal, changed = ui.sliderFloat(id, val, minVal, maxVal, fmt)
	setRowTooltip(tooltip)
	if hint and hint ~= "" then
		ui.sameLine()
		ui.textColored(colors.fontDim, hint)
		setRowTooltip(tooltip)
	end
	return newVal, changed
end

function Universe:draw()
	self.value = UniverseOptions.Sanitize(self.value)
	local opts = self.value
	local colors = ui.theme.colors
	local tierName, tierDesc = getGeoTierInfo(opts.geopoliticsScale)
	local cardW = layout.cardWidth or (Defs.contentRegion.x - Defs.scrollWidth - 4)

	ui.child("universe_options_scroll", Vector2(Defs.contentRegion.x, Defs.contentRegion.y), function()
		-- Card 0: Quick Presets
		ui.child("##uni_card_presets", Vector2(cardW, 0), noScrollFlags, cardFlags, function()
			ui.alignTextToFramePadding()
			ui.textColored(colors.uiPrimaryLight or colors.white, "Presets:")
			for _, preset in ipairs(UNIVERSE_PRESETS) do
				ui.sameLine()
				local isSel = matchesPreset(opts, preset.options)
				local style = isSel and { Button = colors.uiPrimary or colors.white, Text = colors.black } or {}
				ui.withStyleColors(style, function()
					if ui.button(preset.label .. "##uni_preset_" .. preset.id) then
						self.value = UniverseOptions.Sanitize(preset.options)
						opts = self.value
						tierName, tierDesc = getGeoTierInfo(opts.geopoliticsScale)
						notifyOptionsChanged()
					end
				end)
			end
		end)

		ui.dummy(Vector2(0, Defs.gap.y * 0.5))

		-- Card 1: Galaxy & Starting Factions
		ui.child("##uni_card_galaxy", Vector2(cardW, 0), noScrollFlags, cardFlags, function()
			local innerW = ui.getContentRegion().x
			local labelW = math.floor(innerW * 0.27)
			local sliderW = math.floor(innerW * 0.35)

			drawCardHeader("GALAXY & STARTING FACTIONS", colors)

			local fCount = opts.startingFactionCount or 104
			local factionTip = "Sets major starting factions from 1 (Solar Federation around Sol only) up to 135. Changes immediately regenerate the galaxy map and available Allegiance starts above."
			ui.alignTextToFramePadding()
			ui.text("Starting Factions:")
			setRowTooltip(factionTip)
			ui.sameLine(labelW)
			ui.nextItemWidth(sliderW)
			local newCount, countChanged = ui.sliderInt("##starting_faction_count", fCount, 1, 135, "%d")
			setRowTooltip(factionTip)
			if countChanged then
				opts.startingFactionCount = newCount
				opts.startingFactionPct = math.max(1, math.min(130, math.floor((newCount / 104.0) * 100.0 + 0.5)))
				pendingRebuild = true
			end
			if ui.isItemDeactivated() and pendingRebuild then
				notifyOptionsChanged()
			end
			ui.sameLine()
			local mCnt, minCnt, indCnt = UniverseOptions.ComputeTierSplit(fCount)
			local countHint = (fCount == 1) and "1 Major Power (Sol only)"
				or string.format("%d (%d Major, %d Minor, %d Indep.)", fCount, mCnt, minCnt, indCnt)
			ui.textColored(colors.fontDim, countHint)
			setRowTooltip(factionTip)

			local randChg, randVal = ui.checkbox("Randomize Non-Sol Factions (procedural empires around Sol boundary)##randomize_factions", opts.randomizeFactions)
			if randChg then
				opts.randomizeFactions = randVal
				notifyOptionsChanged()
			end
			if ui.isItemHovered() then
				ui.setTooltip("Replaces preset non-Sol factions with procedurally generated star nations around Sol's border following Pioneer naming conventions.")
			end

			if fCount < 104 or opts.randomizeFactions then
				ui.alignTextToFramePadding()
				ui.text("Vacated Space:")
				ui.sameLine(labelW)
				local openSel = (opts.territoryMode == "OPEN_FRONTIER")
				local consSel = (opts.territoryMode == "CONSOLIDATED")
				ui.withStyleColors(openSel and { Button = colors.uiPrimary or colors.white, Text = colors.black } or {}, function()
					if ui.button("Open Frontier##ter_open") then
						opts.territoryMode = "OPEN_FRONTIER"
						notifyOptionsChanged()
					end
				end)
				ui.sameLine()
				ui.withStyleColors(consSel and { Button = colors.uiPrimary or colors.white, Text = colors.black } or {}, function()
					if ui.button("Consolidated##ter_cons") then
						opts.territoryMode = "CONSOLIDATED"
						notifyOptionsChanged()
					end
				end)
				ui.sameLine()
				ui.textColored(colors.fontDim, openSel and "Independent gaps" or "Empires expand")
			end

			local encChg, encVal = ui.checkbox("Distant Frontier Enclave (Far West ~31,000 ly)##distant_enclave", opts.distantEnclave)
			if encChg then
				opts.distantEnclave = encVal
				notifyOptionsChanged()
			end
			ui.withFont(Defs.subFont, function()
				ui.textColored(colors.fontDim, "Spawns an isolated Colonia-style frontier colony in the far-west galactic arm.")
			end)

			ui.alignTextToFramePadding()
			ui.text("Galaxy Faction Seed:")
			ui.sameLine(labelW)
			ui.nextItemWidth(math.floor(sliderW * 0.68))
			local seedFmt = (opts.galaxySeed == 0) and "0 (Default)" or "%.0f"
			local newSeed, seedChg = ui.incrementDrag("##galaxy_seed", opts.galaxySeed, 1, 0, 999999999, seedFmt, false)
			if seedChg then
				opts.galaxySeed = math.floor(math.max(0, newSeed) + 0.5)
				pendingRebuild = true
			end
			if ui.isItemDeactivated() and pendingRebuild then
				notifyOptionsChanged()
			end
			ui.sameLine()
			if ui.button("Randomize##seed_rand") then
				opts.galaxySeed = Defs.rand:Integer(1, 99999999)
				notifyOptionsChanged()
			end
			ui.sameLine()
			if ui.button("Default##seed_zero") then
				opts.galaxySeed = 0
				notifyOptionsChanged()
			end

			if Universe.availableFactionCount then
				ui.withFont(Defs.subFont, function()
					ui.textColored(colors.uiPrimaryLight or colors.fontDim,
						string.format("Active galaxy preview: %d Allegiance start locations ready (select Allegiance above or inspect borders on Location tab).", Universe.availableFactionCount))
				end)
			end
		end)

		ui.dummy(Vector2(0, Defs.gap.y * 0.5))

		-- Card 2: Geopolitics, Expansion & War
		ui.child("##uni_card_geo", Vector2(cardW, 0), noScrollFlags, cardFlags, function()
			local innerW = ui.getContentRegion().x
			local labelW = math.floor(innerW * 0.27)
			local sliderW = math.floor(innerW * 0.35)

			drawCardHeader("GEOPOLITICS, EXPANSION & WAR", colors)

			local newGeo, geoChg = drawFloatRow("##geopolitics_scale", "Border Shift Pace:", opts.geopoliticsScale, 0.0, 3.0, "%.2fx",
				"[" .. tierName .. "]", tierDesc, labelW, sliderW, colors)
			if geoChg then
				opts.geopoliticsScale = UniverseOptions.Sanitize({ geopoliticsScale = newGeo }).geopoliticsScale
				tierName, tierDesc = getGeoTierInfo(opts.geopoliticsScale)
			end
			ui.withFont(Defs.subFont, function()
				ui.textWrapped(tierDesc)
			end)

			local newCris, crisChg = drawFloatRow("##crisis_intensity", "Crisis & War Rate:", opts.crisisIntensity, 0.25, 2.5, "%.2fx",
				"Active crises & wars", "Scales simultaneous galactic crises and border war caps.", labelW, sliderW, colors)
			if crisChg then opts.crisisIntensity = newCris end

			local newSpl, splChg = drawFloatRow("##splinter_chance", "Splinter Chance:", opts.splinterChance * 100.0, 0.0, 100.0, "%.0f%%",
				"New state vs Indep.", "Probability a successful civil-war secession creates a brand-new faction instead of flipping Independent.", labelW, sliderW, colors)
			if splChg then opts.splinterChance = math.max(0.0, math.min(1.0, newSpl / 100.0)) end

			local newFexp, fexpChg = drawFloatRow("##frontier_expansion", "Frontier Expansion:", opts.frontierExpansion, 0.0, 2.5, "%.2fx",
				"Outer radius growth", "Pace at which peaceful outer and distant frontier factions expand outward into unclaimed space.", labelW, sliderW, colors)
			if fexpChg then opts.frontierExpansion = newFexp end

			local coreChg, coreVal = ui.checkbox("Core Superpower Resilience (SolFed / CIW / Haber bonus)##core_resilience", opts.coreResilience)
			if coreChg then opts.coreResilience = coreVal end
		end)

		ui.dummy(Vector2(0, Defs.gap.y * 0.5))

		-- Card 3: Security, Piracy & Traffic
		ui.child("##uni_card_security", Vector2(cardW, 0), noScrollFlags, cardFlags, function()
			local innerW = ui.getContentRegion().x
			local labelW = math.floor(innerW * 0.27)
			local sliderW = math.floor(innerW * 0.35)

			drawCardHeader("SECURITY, PIRACY & TRAFFIC", colors)

			local newPir, pirChg = drawFloatRow("##pirate_activity", "Pirate Activity:", opts.pirateActivity, 0.0, 2.5, "%.2fx",
				"Spawns & raids", "Scales ambient pirate spawns, interdictions, and Pirate Raid crises (0.00x disables ambient pirates).", labelW, sliderW, colors)
			if pirChg then opts.pirateActivity = newPir end

			local newPol, polChg = drawFloatRow("##police_presence", "Police Patrols:", opts.policePresence, 0.0, 2.5, "%.2fx",
				"Security patrols", "Scales ambient police patrol density in policed systems.", labelW, sliderW, colors)
			if polChg then opts.policePresence = newPol end

			local newTraf, trafChg = drawFloatRow("##traffic_density", "NPC Traffic Density:", opts.trafficDensity, 0.25, 2.0, "%.2fx",
				"Ambient traders", "Scales active trade ship cap and hyperlane traffic flow.", labelW, sliderW, colors)
			if trafChg then opts.trafficDensity = newTraf end
		end)

		ui.dummy(Vector2(0, Defs.gap.y * 0.5))

		-- Card 4: Economy & Ship Operations
		ui.child("##uni_card_economy", Vector2(cardW, 0), noScrollFlags, cardFlags, function()
			local innerW = ui.getContentRegion().x
			local labelW = math.floor(innerW * 0.27)
			local sliderW = math.floor(innerW * 0.35)

			drawCardHeader("ECONOMY & SHIP OPERATIONS", colors)

			local newTax, taxChg = drawFloatRow("##tax_scale", "Tax Rate Scaling:", opts.taxScale, 0.0, 2.0, "%.2fx",
				"Income & trade tax", "Scales effective residency income and trade tax rates.", labelW, sliderW, colors)
			if taxChg then opts.taxScale = newTax end

			local newWear, wearChg = drawFloatRow("##wear_scale", "Component Wear:", opts.wearScale, 0.0, 2.5, "%.2fx",
				"Jump & gravity wear", "Scales equipment integrity degradation from hyperjumps and gravity.", labelW, sliderW, colors)
			if wearChg then opts.wearScale = newWear end

			local newIns, insChg = drawFloatRow("##insurance_scale", "Insurance Rebuy:", opts.insuranceScale, 0.5, 2.0, "%.2fx",
				"Rebuy deductible", "Scales hull rebuy deductible percentage (1%-25%).", labelW, sliderW, colors)
			if insChg then opts.insuranceScale = newIns end
		end)

		ui.dummy(Vector2(0, Defs.gap.y * 0.5))
		if ui.button("Reset All Universe Options to Defaults##universe_reset") then
			self:resetDefaults()
		end
	end)
end

return Universe
