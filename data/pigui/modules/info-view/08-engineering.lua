-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local ui            = require 'pigui'
local Game          = require 'Game'
local InfoView      = require 'pigui.views.info-view'
local SortBar       = require 'pigui.libs.sort-bar'
local MaterialIcons = require 'pigui.libs.material-icons'
local PageLayout    = require 'pigui.libs.page-layout'
local Materials     = require 'modules.Engineering.Materials'
local Synthesis     = require 'modules.Engineering.Synthesis'
local Workshops     = require 'modules.Engineering.Workshops'

local colors       = ui.theme.colors
local icons        = ui.theme.icons
local buttonColors = ui.theme.buttonColors
local pionillium   = ui.fonts.pionillium
local orbiteer     = ui.fonts.orbiteer
local Vector2      = _G.Vector2
local Color        = _G.Color

local rescale    = ui.rescaleUI(Vector2(1, 1), Vector2(1920, 1080))
local itemSpace  = Vector2(6 * rescale.x, 6 * rescale.y)
local childFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders' }
local noScrollFlags = ui.WindowFlags { 'NoScrollbar', 'NoScrollWithMouse' }

local MATERIAL_SORT_KEYS = {
	{ id = "name",  label = "Material", defaultDir = 1 },
	{ id = "group", label = "Pool",     defaultDir = 1 },
	{ id = "stock", label = "Stock",    defaultDir = -1 },
}

local FILTER_GROUPS = {
	{ id = "ALL",     label = "All (18)" },
	{ id = "Mining",  label = "Mining (8)" },
	{ id = "Salvage", label = "Salvage (7)" },
	{ id = "Scan",    label = "Scan (3)" },
}

local selectedGroup  = "ALL"
local sortId         = "name"
local sortDir        = 1
local selectedMatId  = Materials.LIST[1] and Materials.LIST[1].id or nil
local activeRightTab = "FABRICATOR" -- "FABRICATOR" | "DOSSIER"
local statusBanner   = nil
local statusColor    = colors.uiPrimaryLight

local function setStatus(msg, isError)
	statusBanner = msg
	statusColor = isError and colors.econLoss or colors.econProfit
end

local function getFilteredSortedMaterials(player)
	local out = {}
	for _, mat in ipairs(Materials.LIST) do
		if selectedGroup == "ALL" or mat.group == selectedGroup then
			local cnt = (player.GetMaterialCount and player:GetMaterialCount(mat.id)) or 0
			table.insert(out, { mat = mat, count = cnt })
		end
	end

	table.sort(out, function(a, b)
		local va, vb
		if sortId == "name" then
			va, vb = a.mat.name, b.mat.name
		elseif sortId == "group" then
			va, vb = a.mat.group, b.mat.group
		elseif sortId == "stock" then
			va, vb = a.count, b.count
		end
		local cmp = SortBar.compareValues(va, vb, sortDir)
		if cmp ~= nil then return cmp end
		return a.mat.name < b.mat.name
	end)

	return out
end

local function drawMaterialsBank(player)
	local stocked = 0
	for _, mat in ipairs(Materials.LIST) do
		if ((player.GetMaterialCount and player:GetMaterialCount(mat.id)) or 0) > 0 then
			stocked = stocked + 1
		end
	end

	ui.withFont(orbiteer.heading, function()
		ui.textColored(colors.uiPrimaryLight, "MATERIALS BANK")
	end)
	ui.sameLine()
	ui.withFont(pionillium.details, function()
		local rTxt = string.format("Stocked: %d / %d  |  Zero Mass", stocked, #Materials.LIST)
		local rw = ui.calcTextSize(rTxt).x
		local avail = ui.getContentRegion().x
		if avail > rw + 8 then
			ui.addCursorPos(Vector2(avail - rw, 2 * rescale.y))
		end
		ui.textColored(colors.fontDim, rTxt)
	end)

	ui.withFont(pionillium.details, function()
		local pools = {
			{ label = "Icy",      col = MaterialIcons.GetColor("deuterium_slush") },
			{ label = "Rocky",    col = MaterialIcons.GetColor("silicate_ceramics") },
			{ label = "Metallic", col = MaterialIcons.GetColor("rare_isotopes") },
			{ label = "Salvage",  col = MaterialIcons.GetColor("drive_coils") },
			{ label = "Scan",     col = MaterialIcons.GetColor("navigational_data") },
		}
		for i, p in ipairs(pools) do
			if i > 1 then ui.sameLine(0, 10 * rescale.x) end
			local pos = ui.getCursorScreenPos()
			local dotSz = 8 * rescale.x
			local yOff = (ui.getTextLineHeight() - dotSz) * 0.5
			ui.dummy(Vector2(dotSz, ui.getTextLineHeight()))
			ui.addRectFilled(pos + Vector2(0, yOff), pos + Vector2(dotSz, yOff + dotSz), p.col, 2, ui.RoundCornersAll)
			ui.sameLine(0, 4 * rescale.x)
			ui.textColored(p.col, p.label)
		end
	end)
	ui.spacing()

	-- Group filter pills
	local availW = ui.getContentRegion().x
	local gap = 6 * rescale.x
	local btnW = math.floor((availW - (#FILTER_GROUPS - 1) * gap) / #FILTER_GROUPS)
	ui.withFont(pionillium.details, function()
		for i, fg in ipairs(FILTER_GROUPS) do
			local isSel = (selectedGroup == fg.id)
			if ui.button(fg.label .. "##eng_grp_" .. fg.id, Vector2(btnW, 24 * rescale.y),
				isSel and buttonColors.selected or buttonColors.dark) then
				selectedGroup = fg.id
			end
			if i < #FILTER_GROUPS then
				ui.sameLine(0, gap)
			end
		end
	end)

	ui.spacing()
	local newId, newDir, changed = SortBar.draw("eng_mat_sort", MATERIAL_SORT_KEYS, sortId, sortDir)
	if changed then
		sortId = newId
		sortDir = newDir
	end
	ui.separator()

	local rows = getFilteredSortedMaterials(player)

	ui.child("eng_materials_table", Vector2(0, 0), nil, ui.ChildFlags { 'NavFlattened' }, function()
		local rowW = math.max(260 * rescale.x, ui.getContentRegion().x - 4 * rescale.x)
		local iconSz = math.floor(24 * rescale.x)
		local rowH = math.floor(32 * rescale.y)
		local colIconX = math.floor(6 * rescale.x)
		local colNameX = colIconX + iconSz + math.floor(10 * rescale.x)
		local colStockW = math.floor(124 * rescale.x)
		local colStockX = math.max(colNameX + 180 * rescale.x, rowW - colStockW - 4 * rescale.x)
		local colSourceX = colNameX + math.floor((colStockX - colNameX) * 0.54)

		-- Header Row
		local hdrStart = ui.getCursorScreenPos()
		local hdrH = math.floor(20 * rescale.y)
		ui.dummy(Vector2(rowW, hdrH))
		ui.withFont(pionillium.details, function()
			ui.addText(Vector2(hdrStart.x + colNameX, hdrStart.y + 2 * rescale.y), colors.fontDim, "MATERIAL")
			ui.addText(Vector2(hdrStart.x + colSourceX, hdrStart.y + 2 * rescale.y), colors.fontDim, "SOURCE")
			ui.addText(Vector2(hdrStart.x + colStockX, hdrStart.y + 2 * rescale.y), colors.fontDim, "STOCK")
		end)
		ui.separator()

		local bodyLineH = ui.getTextLineHeight()
		local detailsLineH = pionillium.details.size
		local barH = math.floor(18 * rescale.y)

		for _, entry in ipairs(rows) do
			local mat = entry.mat
			local cnt = entry.count
			local cap = mat.cap or Materials.DEFAULT_CAP
			local isSel = (selectedMatId == mat.id)
			local poolCol = MaterialIcons.GetColor(mat.id)

			ui.withID("matrow_" .. mat.id, function()
				local rowStart = ui.getCursorScreenPos()
				local tl = rowStart
				local br = rowStart + Vector2(rowW, rowH)
				local selAct = ui.selectable("##eng_mat_" .. mat.id, isSel, { "AllowOverlap", "AllowDoubleClick" }, Vector2(rowW, rowH))
				local focused = ui.isItemFocused and ui.isItemFocused() or false
				local hovered = ui.isItemHovered()

				if isSel then
					ui.addRectFilled(tl, br, colors.tableSelection, 3, ui.RoundCornersAll)
					ui.addRectFilled(tl, Vector2(tl.x + 3 * rescale.x, br.y), poolCol, 2, ui.RoundCornersLeft)
				elseif hovered or focused then
					ui.addRectFilled(tl, br, colors.tableHighlight, 3, ui.RoundCornersAll)
				end
				if focused then
					ui.addRect(tl, br, colors.uiPrimaryLight, 3, ui.RoundCornersAll, 1.8)
				end

				if selAct then
					selectedMatId = mat.id
					if ui.isMouseDoubleClicked(0) then
						activeRightTab = "DOSSIER"
					end
				end
				if hovered then
					ui.setTooltip(string.format("%s (%s)\nSource: %s\nPrimary Uses: %s\n\nClick to inspect · Double-click for Dossier",
						mat.name, mat.group, mat.source, mat.uses))
				end

				-- Icon (unclipped)
				local iconTL = rowStart + Vector2(colIconX, (rowH - iconSz) * 0.5)
				local tex = MaterialIcons.GetTexture(mat.id)
				if tex then
					ui.addImage(tex, iconTL, iconTL + Vector2(iconSz, iconSz), Vector2(0, 0), Vector2(1, 1), colors.white)
				else
					ui.addIconSimple(iconTL, icons.cargo_crate, Vector2(iconSz, iconSz), poolCol)
				end

				-- Name (clipped before Source column)
				ui.withClipRect(Vector2(rowStart.x + colNameX, rowStart.y), Vector2(rowStart.x + colSourceX - 6 * rescale.x, rowStart.y + rowH), function()
					ui.addText(Vector2(rowStart.x + colNameX, rowStart.y + (rowH - bodyLineH) * 0.5),
						cnt > 0 and colors.white or colors.fontDim, mat.name)
				end)

				-- Source (clipped before Stock column)
				ui.withClipRect(Vector2(rowStart.x + colSourceX, rowStart.y), Vector2(rowStart.x + colStockX - 6 * rescale.x, rowStart.y + rowH), function()
					ui.withFont(pionillium.details, function()
						ui.addText(Vector2(rowStart.x + colSourceX, rowStart.y + (rowH - detailsLineH) * 0.5),
							colors.fontDim, mat.source)
					end)
				end)

				-- Progress bar + count
				ui.setCursorScreenPos(Vector2(rowStart.x + colStockX, rowStart.y + (rowH - barH) * 0.5))
				local barCol = cnt > 0 and poolCol or colors.grey
				ui.withStyleColors({ PlotHistogram = barCol }, function()
					ui.progressBar(cnt / cap, Vector2(colStockW, barH), string.format("%d / %d", cnt, cap))
				end)

				-- Advance cursor cleanly to next row and satisfy ImGui bounds check
				ui.setCursorScreenPos(Vector2(rowStart.x, rowStart.y + rowH + 2 * rescale.y))
				ui.dummy(Vector2(rowW, 0))
			end)
		end
	end)
end

local function recipeUsesMaterial(recipe, matId)
	return matId and recipe and recipe.cost and recipe.cost[matId] ~= nil
end

local function drawFieldFabricatorTab(player)
	if statusBanner then
		ui.textColored(statusColor, "• " .. statusBanner)
		ui.spacing()
	end

	local fsdBoost = (player.GetFsdJumpBoost and player:GetFsdJumpBoost()) or 1.0
	if fsdBoost > 1.001 then
		local pct = math.floor((fsdBoost - 1.0) * 100 + 0.5)
		ui.textColored(colors.econProfit, string.format("ARMED FSD INJECTION: +%d%% Next Jump Range", pct))
		ui.spacing()
	end

	local job = Synthesis.GetActiveJob()
	if job then
		ui.textColored(colors.uiPrimaryLight, string.format("Fabricating %s (%.1fs remaining)...", job.name, job.remaining))
		ui.progressBar(job.progress, Vector2(-1, 20 * rescale.y), string.format("%.0f%%", job.progress * 100))
		ui.spacing()
	end

	ui.textColored(colors.uiPrimaryLight, "SYNTHESIS RECIPES (3.0s)")
	ui.textColored(colors.fontDim, "Recipes highlighted in cyan use your selected material.")
	ui.spacing()

	for _, r in ipairs(Synthesis.RECIPES) do
		local canCraft, reason = Synthesis.CanCraft(player, r.id)
		local usesSelected = recipeUsesMaterial(r, selectedMatId)
		local badge = (r.kind == "fsd_boost") and "FSD INJECTION" or "CONSUMABLE"
		local badgeCol = (r.kind == "fsd_boost") and Color(184, 130, 255, 255) or Color(70, 210, 255, 255)

		ui.withStyleColors({
			ChildBg = Color(24, 28, 36, 220),
			Border  = usesSelected and Color(70, 210, 255, 200) or Color(65, 72, 86, 180),
		}, function()
			ui.child("fab_card_" .. r.id, Vector2(-1, 0), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY', 'NavFlattened' }, function()
				local cardW = ui.getContentRegion().x
				local btnW = 128 * rescale.x

				ui.textColored(colors.white, r.name)
				ui.sameLine(0, 8 * rescale.x)
				ui.withFont(pionillium.details, function()
					ui.textColored(badgeCol, "[" .. badge .. "]")
				end)

				ui.sameLine(cardW - btnW + ui.getWindowPadding().x)
				local btnStyle = canCraft and buttonColors.default or buttonColors.disabled
				if ui.button((canCraft and "Fabricate" or "Locked") .. "##fab_" .. r.id, Vector2(btnW, 26 * rescale.y), btnStyle) then
					if canCraft then
						local ok, err = Synthesis.StartFabrication(r.id)
						setStatus(ok and ("Fabricating " .. r.name .. "...") or (err or "Cannot fabricate"), not ok)
					else
						setStatus(reason or "Missing materials", true)
					end
				end
				if not canCraft and ui.isItemHovered() and reason then
					ui.setTooltip(reason)
				end

				ui.withFont(pionillium.details, function()
					ui.textColored(colors.fontDim, r.desc)
				end)
				ui.spacing()
				MaterialIcons.DrawCostChips(player, r.cost, { width = cardW })
			end)
		end)
		ui.spacing()
	end

	ui.separator()
	ui.spacing()
	ui.textColored(colors.uiPrimaryLight, "CONSUMABLE RACK")
	ui.spacing()

	for _, c in ipairs(Synthesis.CONSUMABLES) do
		local cnt = (player.GetConsumableCount and player:GetConsumableCount(c.id)) or 0
		ui.withStyleColors({
			ChildBg = Color(24, 28, 36, 220),
			Border  = Color(65, 72, 86, 180),
		}, function()
			ui.child("rack_card_" .. c.id, Vector2(-1, 0), nil, ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY', 'NavFlattened' }, function()
				local cardW = ui.getContentRegion().x
				local btnW = 90 * rescale.x
				ui.textColored(cnt > 0 and colors.white or colors.fontDim, string.format("%s", c.name))
				ui.sameLine(0, 8 * rescale.x)
				ui.textColored(cnt > 0 and colors.econProfit or colors.fontDim, string.format("x%d", cnt))
				if ui.isItemHovered() then
					ui.setTooltip(c.desc)
				end

				ui.sameLine(cardW - btnW + ui.getWindowPadding().x)
				local btnStyle = cnt > 0 and buttonColors.default or buttonColors.disabled
				if ui.button("Use##use_" .. c.id, Vector2(btnW, 24 * rescale.y), btnStyle) then
					local ok, msg = Synthesis.UseConsumable(c.id)
					setStatus(ok and (c.name .. " used") or (msg or "Cannot use"), not ok)
				end
			end)
		end)
	end
end

local function drawMaterialDossierTab(player)
	local mat = Materials.BY_ID[selectedMatId] or Materials.LIST[1]
	if not mat then return end

	local cnt = (player.GetMaterialCount and player:GetMaterialCount(mat.id)) or 0
	local cap = mat.cap or Materials.DEFAULT_CAP
	local poolCol = MaterialIcons.GetColor(mat.id)

	-- Header with 48x48 SVG icon
	MaterialIcons.DrawIcon(mat.id, 48 * rescale.x)
	ui.sameLine(0, 12 * rescale.x)
	ui.group(function()
		ui.withFont(orbiteer.heading, function()
			ui.textColored(colors.uiPrimaryLight, mat.name)
		end)
		ui.withFont(pionillium.details, function()
			ui.textColored(poolCol, string.format("%s Pool  |  Source: %s", mat.group, mat.source))
		end)
	end)

	ui.spacing()
	ui.withStyleColors({ PlotHistogram = cnt > 0 and poolCol or colors.grey }, function()
		ui.progressBar(cnt / cap, Vector2(-1, 22 * rescale.y), string.format("In Bank: %d / %d", cnt, cap))
	end)

	ui.spacing()
	ui.separator()
	ui.spacing()

	-- Acquisition & Collection
	ui.textColored(colors.uiPrimaryLight, "ACQUISITION & COLLECTION")
	ui.textWrapped("Primary Source: " .. mat.source .. ".")
	if mat.group == "Mining" then
		ui.textColored(colors.fontDim, "Extracted automatically alongside 1t ore canisters when scooping mined ring or asteroid fragments. Higher reserve grades and Tuned Mining Lasers increase yield.")
	elseif mat.group == "Salvage" then
		ui.textColored(colors.fontDim, "Recovered by scooping Wreckage Canisters dropped by destroyed ships in normal space. Installing a Scrap Reclaimer increases component yield.")
	else
		ui.textColored(colors.fontDim, "Collected automatically during passive ship/wake scans, combat engagements, and system exploration.")
	end
	ui.textColored(colors.fontDim, "Also tradable at 2:1 rates at Mining & Refinery Station Workshops.")

	ui.spacing()
	ui.separator()
	ui.spacing()

	-- Field Fabricator Uses
	ui.textColored(colors.uiPrimaryLight, "FIELD FABRICATOR RECIPES")
	local anyFab = false
	for _, r in ipairs(Synthesis.RECIPES) do
		if r.cost and r.cost[mat.id] then
			anyFab = true
			local need = r.cost[mat.id]
			local canCraft = Synthesis.CanCraft(player, r.id)
			ui.textColored(canCraft and colors.econProfit or colors.white, string.format("• %s (uses %dx)", r.name, need))
			ui.sameLine(ui.getContentRegion().x - 110 * rescale.x)
			if ui.button("Fabricate##dos_fab_" .. r.id, Vector2(110 * rescale.x, 22 * rescale.y),
				canCraft and buttonColors.default or buttonColors.disabled) and canCraft then
				local ok, err = Synthesis.StartFabrication(r.id)
				setStatus(ok and ("Fabricating " .. r.name .. "...") or (err or "Cannot fabricate"), not ok)
				activeRightTab = "FABRICATOR"
			end
		end
	end
	if not anyFab then
		ui.textColored(colors.fontDim, "Not consumed by onboard Field Fabricator recipes.")
	end

	ui.spacing()
	ui.separator()
	ui.spacing()

	-- Station Workshop Blueprints
	ui.textColored(colors.uiPrimaryLight, "STATION WORKSHOP BLUEPRINTS")
	local bpMatches = {}
	for _, bp in pairs(Workshops.BLUEPRINTS) do
		local usedTiers = {}
		for t = 1, 3 do
			local tDef = bp.tiers[t]
			if tDef and tDef.cost and tDef.cost[mat.id] then
				table.insert(usedTiers, string.format("T%d:%dx", t, tDef.cost[mat.id]))
			end
		end
		if #usedTiers > 0 then
			local ws = Workshops.SPECIALIZATIONS[bp.workshop]
			table.insert(bpMatches, {
				name = bp.name,
				wsName = ws and ws.name or bp.workshop,
				tiers = table.concat(usedTiers, ", "),
			})
		end
	end
	table.sort(bpMatches, function(a, b) return a.name < b.name end)

	for _, bm in ipairs(bpMatches) do
		ui.textColored(colors.white, "• " .. bm.name)
		ui.withFont(pionillium.details, function()
			ui.textColored(colors.fontDim, string.format("    %s  |  %s", bm.wsName, bm.tiers))
		end)
	end

	for _, ex in pairs(Workshops.EXPERIMENTALS) do
		if ex.cost and ex.cost[mat.id] then
			local ws = Workshops.SPECIALIZATIONS[ex.workshop]
			ui.textColored(Color(255, 185, 65, 255), string.format("• [Experimental] %s (%dx)", ex.name, ex.cost[mat.id]))
			ui.withFont(pionillium.details, function()
				ui.textColored(colors.fontDim, "    " .. (ws and ws.name or ex.workshop))
			end)
		end
	end

	if #bpMatches == 0 then
		local hasExp = false
		for _, ex in pairs(Workshops.EXPERIMENTALS) do
			if ex.cost and ex.cost[mat.id] then hasExp = true break end
		end
		if not hasExp then
			ui.textColored(colors.fontDim, "Not used in permanent Workshop blueprints.")
		end
	end
end

InfoView:registerView({
	id = "engineering",
	name = "Engineering",
	icon = icons.repairs or icons.equipment or icons.ship,
	securityMode = "signature",
	tabAlign = "right",
	showView = true,

	draw = function()
		local player = Game.player
		if not player then return end

		ui.withStyleVars({ ItemSpacing = itemSpace }, function()
			ui.withFont(pionillium.body, function()
				PageLayout.drawTwoPanel("EngineeringLeftPane", "EngineeringRightPane", function()
					drawMaterialsBank(player)
				end, function()
					local tabAvailW = ui.getContentRegion().x
					local tabGap = 6 * rescale.x
					local tabW = math.floor((tabAvailW - tabGap) * 0.5)
					if ui.button("FIELD FABRICATOR##eng_tab_fab", Vector2(tabW, 28 * rescale.y),
						activeRightTab == "FABRICATOR" and buttonColors.selected or buttonColors.card) then
						activeRightTab = "FABRICATOR"
					end
					ui.sameLine(0, tabGap)
					if ui.button("MATERIAL DOSSIER##eng_tab_dos", Vector2(tabW, 28 * rescale.y),
						activeRightTab == "DOSSIER" and buttonColors.selected or buttonColors.card) then
						activeRightTab = "DOSSIER"
					end
					ui.spacing()

					ui.child("eng_right_body", Vector2(0, 0), nil, ui.ChildFlags { 'NavFlattened' }, function()
						if activeRightTab == "DOSSIER" then
							drawMaterialDossierTab(player)
						else
							drawFieldFabricatorTab(player)
						end
					end)
				end, { leftWinFlags = PageLayout.NO_SCROLL_FLAGS, rightWinFlags = PageLayout.NO_SCROLL_FLAGS })
			end)
		end)
	end,

	refresh = function()
		statusBanner = nil
	end,

	debugReload = function()
		package.reimport('pigui.libs.material-icons')
		package.reimport()
	end
})
