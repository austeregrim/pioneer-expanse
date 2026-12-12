-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Engine      = require 'Engine'
local Game        = require 'Game'
local Space       = require 'Space'
local Commodities = require 'Commodities'
local Event       = require 'Event'
local Lang        = require 'Lang'
local Format      = require 'Format'
local PlayerState = require 'PlayerState'

local utils = require 'utils'
local ui = require 'pigui'

local Vector2 = _G.Vector2
local Color = _G.Color

local lc = Lang.GetResource("core")
local lui = Lang.GetResource("ui-core")

local Module      = require 'pigui.libs.module'
local ModalWindow = require 'pigui.libs.modal-win'
local themeStyles = require 'pigui.styles'

local okCSN, CrossSystemNav = pcall(require, 'modules.System.CrossSystemNav')
local okTax, TaxAuthority = pcall(require, 'modules.Economy.TaxAuthority')
local okBodyIcons, getBodyIcon = pcall(require, 'pigui.modules.flight-ui.body-icons')

local colors = ui.theme.colors
local icons = ui.theme.icons
local pionillium = ui.fonts.pionillium
local orbiteer = ui.fonts.orbiteer

local homeIconTex = ui.loadTextureFromSVG(ui.dataDirPath({ "icons", "home.svg" }), 64, 64)

local function isHomeBookmark(bookmark)
	if not bookmark then return false end
	if bookmark.isHome then return true end
	if okTax and TaxAuthority and TaxAuthority.IsHomePath and bookmark.path then
		return TaxAuthority.IsHomePath(bookmark.path)
	end
	return false
end

local function isHomeSystem(sysPath)
	if not sysPath then return false end
	if okTax and TaxAuthority and TaxAuthority.IsHomePath then
		return TaxAuthority.IsHomePath(sysPath)
	end
	return false
end

local bookmarkListStyle = themeStyles.sidebar:clone({
	colors = {},
	vars = {
		ItemSpacing = ui.theme.styles.ItemInnerSpacing,
		CellPadding = ui.rescaleUI(Vector2(4, 6))
	}
})

local bookmarkEditStyle = ui.Style:clone({
	colors = {},
	vars = {
		WindowRounding = ui.theme.styles.StyleRounding,
	}
})

local sortModes = {
	DISTANCE = lui.SORT_DISTANCE,
	NAME = lui.SORT_NAME,
	COMMODITY = lui.SORT_COMMODITY,
}

local sortKeys = utils.build_array(utils.keys(sortModes))
table.sort(sortKeys)

local childFlags = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'AutoResizeY' }

local bookmarkViews = {}

-- ============================================================================

---@class UI.BookmarkView : UI.Module, UI.Sidebar.Module
---@field systemView boolean
---@field mode string
local BookmarkView = utils.class("UI.BookmarkView", Module)

BookmarkView.title = lui.BOOKMARKS
BookmarkView.tooltip = lui.BOOKMARKS
BookmarkView.icon = icons.bookmark
BookmarkView.exclusive = true

BookmarkView.sortMode = "DISTANCE"
BookmarkView.dirty = false
BookmarkView.mode = "sector"

local bookmarkEdit = ModalWindow.New("BookmarkEdit")

bookmarkEdit.centered = true
bookmarkEdit.bookmark = nil
bookmarkEdit.bookmarkId = nil
bookmarkEdit.style = bookmarkEditStyle

function BookmarkView:Constructor()
	Module.Constructor(self)

	---@type table[]
	self.groups = {}
	self.expanded = {}
	self.pendingFocusPath = nil

	table.insert(bookmarkViews, self)
end

-- ============================================================================

local function get_bookmark_name(path)
	if not path then return "Unknown" end
	if path:IsBodyPath() then
		local ok, sb = pcall(function() return path:GetSystemBody() end)
		return (ok and sb and sb.name) or "Body"
	end
	local ok, sys = pcall(function() return path:GetStarSystem() end)
	return (ok and sys and sys.name) or "System"
end

local function get_entry_display_name(bookmark)
	if bookmark.label and bookmark.label ~= "" then
		return bookmark.label
	end
	if bookmark.commodity then
		local comm = Commodities[bookmark.commodity]
		return (comm and comm:GetProperName()) or bookmark.commodity
	end
	return get_bookmark_name(bookmark.path)
end

---@param path SystemPath
local function make_bookmark_note(path)
	if not path then return "" end
	if path:IsBodyPath() then
		local ok, body = pcall(function() return path:GetSystemBody() end)
		return (ok and body and body.astroDescription) or tostring(path)
	elseif path:IsSystemPath() then
		local ok, system = pcall(function() return path:GetStarSystem() end)
		return (ok and system and system.shortDescription) or tostring(path)
	end

	return lc.SECTOR_X_Y_Z % path
end

local function format_position_subtitle(bookmark)
	if not bookmark or bookmark.kind ~= "POSITION" then return nil end
	local parentName = get_bookmark_name(bookmark.path)
	if bookmark.isSurface and bookmark.lat and bookmark.lon then
		return string.format("%s Surface (%.2f°, %.2f°)", parentName, bookmark.lat, bookmark.lon)
	end
	if bookmark.offset then
		local d = math.sqrt((bookmark.offset.x or 0)^2 + (bookmark.offset.y or 0)^2 + (bookmark.offset.z or 0)^2)
		return string.format("%s (%s)", parentName, Format.Distance(d))
	end
	return parentName
end

function BookmarkView:getEffectiveMode()
	if self.mode and self.mode ~= "sector" then
		return self.mode
	end
	if self.systemView then
		return "system"
	end
	return self.mode or "sector"
end

---@return SystemPath?
function BookmarkView:getCurrentPath()
	local mode = self:getEffectiveMode()
	if mode == "flight" and Game.system then
		return Game.system.path
	end
	if mode == "system" and Game.systemView then
		local ok, sys = pcall(function() return Game.systemView:GetSystem() end)
		if ok and sys and sys.path then
			return sys.path
		end
	end
	if Game.sectorView then
		return Game.sectorView:GetCurrentSystemPath()
	end
	return Game.system and Game.system.path or nil
end

---@return SystemPath?
function BookmarkView:getViewedSystemPath()
	local mode = self:getEffectiveMode()
	if mode == "system" and Game.systemView then
		local ok, sys = pcall(function() return Game.systemView:GetSystem() end)
		if ok and sys and sys.path then
			return sys.path
		end
	elseif mode == "flight" and Game.system then
		return Game.system.path
	end
	return nil
end

function BookmarkView.BookmarkCurrentPosition()
	if not Engine.pigui or not Engine.pigui.GetPlayerRelativePosition then return nil end
	local info = Engine.pigui.GetPlayerRelativePosition()
	if not info or not info.bodyPath then return nil end

	local defaultLabel
	local note
	if info.isSurface and info.lat and info.lon then
		defaultLabel = string.format("%s (%.1f°, %.1f°)", info.bodyName or "Surface", info.lat, info.lon)
		note = string.format("Surface coordinates on %s: Lat %+.3f°, Lon %+.3f°, Alt %s",
			info.bodyName or "Body", info.lat, info.lon, Format.Distance(info.alt or 0))
	else
		local ox = info.offset and info.offset.x or 0
		local oy = info.offset and info.offset.y or 0
		local oz = info.offset and info.offset.z or 0
		local dist = math.sqrt(ox*ox + oy*oy + oz*oz)
		defaultLabel = string.format("%s Spot (%s)", info.bodyName or "Space", Format.Distance(dist))
		note = string.format("Orbital/space position near %s (%s)", info.bodyName or "Body", Format.Distance(dist))
	end

	local id = PlayerState.AddBookmark(info.bodyPath, {
		kind = "POSITION",
		label = defaultLabel,
		offset = info.offset,
		rotating = info.rotating == true,
		lat = info.lat,
		lon = info.lon,
		alt = info.alt,
		isSurface = info.isSurface == true,
		note = note,
	})

	local all = PlayerState.GetBookmarks()
	if id and all[id] then
		bookmarkEdit.size = Vector2(ui.screenWidth / 3, 0)
		bookmarkEdit.bookmark = all[id]
		bookmarkEdit.bookmarkId = id
		bookmarkEdit:open()
	end
	ui.playSfx("OK")
	return id
end

function BookmarkView.BookmarkNavTarget()
	if not Game.player then return nil end
	local nav = Game.player:GetNavTarget()
	if not nav or not nav:exists() or not nav.GetSystemBody then return nil end
	local sbody = nav:GetSystemBody()
	if not sbody or not sbody.path or sbody.type == "GRAVPOINT" then return nil end

	local existingId = PlayerState.FindBookmarkByPath(sbody.path)
	if existingId then
		ui.playSfx("OK")
		return existingId
	end

	local id = PlayerState.AddBookmark(sbody.path, {
		note = sbody.astroDescription,
	})
	ui.playSfx("OK")
	return id
end

---@param path SystemPath
function BookmarkView:viewPath(path)
	if not path then return end
	local mode = self:getEffectiveMode()
	local sysPath = path:SystemOnly()

	if mode == "sector" then
		if Game.sectorView then
			Game.sectorView:SwitchToPath(sysPath)
		end
		return
	end

	if mode == "system" and Game.systemView then
		local viewedSys = Game.systemView:GetSystem()
		if viewedSys and viewedSys.path and path:IsSameSystem(viewedSys.path) then
			if path:IsBodyPath() then
				local ok, sBody = pcall(function() return path:GetSystemBody() end)
				if ok and sBody then
					local Projectable = {}
					for _, key in pairs(_G.Constants.ProjectableTypes) do Projectable[key] = Engine.GetEnumValue("ProjectableTypes", key) end
					for _, key in pairs(_G.Constants.ProjectableBases) do Projectable[key] = Engine.GetEnumValue("ProjectableBases", key) end
					Game.systemView:SetSelectedObject(Projectable.OBJECT, Projectable.SYSTEMBODY, sBody)
					Game.systemView:ViewSelectedObject()
				end
			else
				Game.systemView:ResetViewpoint()
			end
		else
			if Game.sectorView then
				Game.sectorView:SwitchToPath(sysPath)
			end
			Game.systemView:SetSystemSelectionMode("SELECTED_SYSTEM")
			self.pendingFocusPath = path:IsBodyPath() and path or nil
		end
		return
	end

	if mode == "flight" then
		if Game.system and path:IsSameSystem(Game.system.path) and Game.systemView then
			Game.SetView("SystemView")
			Game.systemView:SetSystemSelectionMode("CURRENT_SYSTEM")
			if path:IsBodyPath() then
				local ok, sBody = pcall(function() return path:GetSystemBody() end)
				if ok and sBody then
					local Projectable = {}
					for _, key in pairs(_G.Constants.ProjectableTypes) do Projectable[key] = Engine.GetEnumValue("ProjectableTypes", key) end
					for _, key in pairs(_G.Constants.ProjectableBases) do Projectable[key] = Engine.GetEnumValue("ProjectableBases", key) end
					Game.systemView:SetSelectedObject(Projectable.OBJECT, Projectable.SYSTEMBODY, sBody)
					Game.systemView:ViewSelectedObject()
				end
			end
		elseif Game.sectorView then
			Game.SetView("SectorView")
			Game.sectorView:SwitchToPath(sysPath)
		end
	end
end

function BookmarkView:isBookmarkTargeted(id, bookmark)
	if not bookmark then return false end
	if bookmark.kind == "POSITION" then
		return okCSN and CrossSystemNav and CrossSystemNav.IsActivePositionBookmark(id) or false
	end
	if bookmark.path:IsBodyPath() then
		if Game.system and Game.player and bookmark.path:IsSameSystem(Game.system.path) then
			local nav = Game.player:GetNavTarget()
			if nav and nav:exists() and nav.path and nav.path == bookmark.path then
				return true
			end
		end
		if okCSN and CrossSystemNav and CrossSystemNav.IsPendingTarget(bookmark.path) then
			return true
		end
	end
	return false
end

function BookmarkView:targetBookmark(id, bookmark)
	if not bookmark then return end

	if bookmark.kind == "POSITION" then
		if okCSN and CrossSystemNav then
			if CrossSystemNav.IsActivePositionBookmark(id) then
				CrossSystemNav.ClearActivePositionBookmark()
			else
				CrossSystemNav.SetActivePositionBookmark(id, bookmark)
			end
			ui.playSfx("OK")
		end
		return
	end

	if bookmark.path:IsBodyPath() then
		local okSb, sBody = pcall(function() return bookmark.path:GetSystemBody() end)
		if okSb and sBody then
			if Game.system and Game.player and bookmark.path:IsSameSystem(Game.system.path) then
				local nav = Game.player:GetNavTarget()
				if nav and nav:exists() and nav.path == bookmark.path then
					Game.player:SetNavTarget(nil)
					ui.playSfx("OK")
					return
				end
				local phys = sBody.physicsBody
				if not (phys and phys:exists()) then
					for _, b in ipairs(Space.GetBodies()) do
						if b and b:exists() and b.path == bookmark.path then
							phys = b
							break
						end
					end
				end
				if phys and phys:exists() then
					if okCSN and CrossSystemNav then
						CrossSystemNav.ClearPendingTarget()
						CrossSystemNav.ClearActivePositionBookmark()
					end
					Game.player:SetNavTarget(phys)
					ui.playSfx("OK")
					return
				end
			end

			if okCSN and CrossSystemNav then
				if CrossSystemNav.IsPendingTarget(sBody) then
					CrossSystemNav.ClearPendingTarget()
				else
					CrossSystemNav.SetPendingTarget(sBody)
				end
				ui.playSfx("OK")
			end
		end
		return
	end

	-- System bookmark: switch SectorView to system
	self:viewPath(bookmark.path)
	ui.playSfx("OK")
end

function BookmarkView:removeBookmark(id)
	if okCSN and CrossSystemNav and CrossSystemNav.IsActivePositionBookmark(id) then
		CrossSystemNav.ClearActivePositionBookmark()
	end
	PlayerState.RemoveBookmark(id)
	self.dirty = true
end

function BookmarkView:toggleFavorite(id)
	PlayerState.ToggleBookmarkFavorite(id)
	self.dirty = true
end

function BookmarkView:toggleSystemFavorite(sysPath)
	PlayerState.ToggleSystemFavorite(sysPath)
	self.dirty = true
end

function BookmarkView:rebuildBookmarks()
	local bookmarks = PlayerState.GetBookmarks()
	local current = self:getCurrentPath()
	local viewedSysPath = self:getViewedSystemPath()
	local mode = self:getEffectiveMode()

	local groupMap = {}
	local groups = {}

	for id, bookmark in pairs(bookmarks) do
		if bookmark and bookmark.path then
			local sysKey = PlayerState.GetSystemKey(bookmark.path)
			local sysPath = bookmark.path:SystemOnly()
			local grp = groupMap[sysKey]
			if not grp then
				local isViewed = false
				if viewedSysPath then
					local okSame, same = pcall(function() return sysPath:IsSameSystem(viewedSysPath) end)
					isViewed = (okSame and same == true)
				end
				grp = {
					sysKey = sysKey,
					sysPath = sysPath,
					sysName = get_bookmark_name(sysPath),
					systemBookmarks = {},
					children = {},
					isHome = isHomeSystem(sysPath),
					isFavorite = PlayerState.IsSystemFavorite(sysPath),
					isCurrentViewed = isViewed,
					distance = current and sysPath:DistanceTo(current) or 0,
					primaryCommodity = nil,
				}
				groupMap[sysKey] = grp
				table.insert(groups, grp)

				if self.expanded[sysKey] == nil then
					self.expanded[sysKey] = grp.isHome or grp.isCurrentViewed
				end
			end

			if bookmark.isHome then
				grp.isHome = true
			end

			if bookmark.path:IsBodyPath() or bookmark.kind == "POSITION" or bookmark.route_to or bookmark.commodity then
				table.insert(grp.children, { id = id, bookmark = bookmark })
			else
				if bookmark.favorite then
					grp.isFavorite = true
				end
				if bookmark.commodity and (not grp.primaryCommodity or bookmark.commodity < grp.primaryCommodity) then
					grp.primaryCommodity = bookmark.commodity
				end
				table.insert(grp.systemBookmarks, { id = id, bookmark = bookmark })
			end
		end
	end

	-- Sort sub-items within each group: Home first -> Starred -> Alphabetical
	for _, grp in ipairs(groups) do
		table.sort(grp.systemBookmarks, function(a, b)
			local ha = isHomeBookmark(a.bookmark)
			local hb = isHomeBookmark(b.bookmark)
			if ha ~= hb then return ha end
			local fa = (a.bookmark.favorite == true)
			local fb = (b.bookmark.favorite == true)
			if fa ~= fb then return fa end
			return a.id < b.id
		end)

		table.sort(grp.children, function(a, b)
			local ha = isHomeBookmark(a.bookmark)
			local hb = isHomeBookmark(b.bookmark)
			if ha ~= hb then return ha end
			local fa = (a.bookmark.favorite == true)
			local fb = (b.bookmark.favorite == true)
			if fa ~= fb then return fa end
			local na = get_entry_display_name(a.bookmark):lower()
			local nb = get_entry_display_name(b.bookmark):lower()
			if na ~= nb then return na < nb end
			return a.id < b.id
		end)
	end

	-- Sort system groups
	table.sort(groups, function(a, b)
		if mode == "system" and a.isCurrentViewed ~= b.isCurrentViewed then
			return a.isCurrentViewed
		end
		if a.isHome ~= b.isHome then
			return a.isHome
		end
		if a.isFavorite ~= b.isFavorite then
			return a.isFavorite
		end

		if self.sortMode == "NAME" then
			if a.sysName ~= b.sysName then return a.sysName < b.sysName end
		elseif self.sortMode == "COMMODITY" then
			local ca, cb = a.primaryCommodity, b.primaryCommodity
			if ca ~= cb then
				return cb == nil or (ca ~= nil and ca < cb)
			end
		end

		if a.distance ~= b.distance then
			return a.distance < b.distance
		end
		return a.sysName < b.sysName
	end)

	self.groups = groups
end

function BookmarkView:setSortMode(mode)
	self.sortMode = mode
	self.dirty = true
end

function BookmarkView:refresh()
	self:rebuildBookmarks()
	self.dirty = false
end

function BookmarkView:update()
	Module.update(self)

	if self.dirty then
		self:rebuildBookmarks()
		self.dirty = false
	end
end

-- ============================================================================

function bookmarkEdit:render()
	if not self.bookmark then
		self:close()
		return
	end

	ui.withFont(orbiteer.body, function()
		ui.text(lui.BOOKMARK .. ":")
		ui.sameLine()
		ui.text(get_entry_display_name(self.bookmark))
		ui.spacing()
	end)

	ui.withFont(pionillium.body, function()
		ui.text("Label:")
		ui.nextItemWidth(ui.getContentRegion().x)
		local label, labelChanged = ui.inputText("##Label", self.bookmark.label or get_bookmark_name(self.bookmark.path), "Bookmark label...", { "EnterReturnsTrue" })
		if labelChanged or ui.isItemDeactivated() then
			local trimmed = label:match("^%s*(.-)%s*$")
			if trimmed == "" or trimmed == get_bookmark_name(self.bookmark.path) then
				self.bookmark.label = nil
			else
				self.bookmark.label = trimmed
			end
			PlayerState.UpdateBookmark(self.bookmarkId, self.bookmark)
		end

		ui.spacing()
		ui.text(lui.EDIT_NOTE)
		ui.nextItemWidth(ui.getContentRegion().x)
		local note, changed = ui.inputText("##Note", self.bookmark.note or "", lui.ENTER_CUSTOM_NOTE, { "EnterReturnsTrue" })

		if changed or ui.isItemDeactivated() then
			if note == "" and not self.bookmark.route_to and self.bookmark.kind ~= "POSITION" then
				note = make_bookmark_note(self.bookmark.path)
			end

			self.bookmark.note = (note ~= "" and note or nil)
			PlayerState.UpdateBookmark(self.bookmarkId, self.bookmark)
		end

		ui.spacing()
		local fav = (self.bookmark.favorite == true)
		local favChanged, newFav = ui.checkbox("Favorite (pin near top)##favEdit", fav)
		if favChanged then
			self.bookmark.favorite = newFav and true or nil
			PlayerState.UpdateBookmark(self.bookmarkId, self.bookmark)
		end

		ui.spacing()
		if changed or labelChanged or ui.button(lui.CLOSE) or ui.isKeyReleased(ui.keys.escape) then
			self:close()
		end
	end)
end

-- ============================================================================

local function drawHomeIcon(icon_size, tooltip)
	local iconPos = ui.getCursorScreenPos()
	ui.dummy(icon_size)
	if homeIconTex then
		ui.addImage(homeIconTex, iconPos, iconPos + icon_size, Vector2(0.0, 0.0), Vector2(1.0, 1.0), Color(255, 205, 70, 255))
	else
		ui.addIcon(iconPos + icon_size * 0.5, icons.star, Color(255, 205, 70, 255), icon_size, ui.anchor.center, ui.anchor.center)
	end
	if tooltip then
		ui.setItemTooltip(tooltip)
	end
end

function BookmarkView:drawDetails(bookmark, id, indentPx)
	local iconSize = pionillium.body.size

	ui.withFont(pionillium.details, function()
		ui.alignTextToLineHeight(iconSize)

		if bookmark.route_to then
			if indentPx and indentPx > 0 then
				ui.addCursorPos(Vector2(indentPx, 0))
			end
			if bookmark.commodity then
				local comm = Commodities[bookmark.commodity]
				ui.text(comm and comm:GetProperName() or lc.UNKNOWN)
				ui.sameLine()
				ui.text(ui.get_icon_glyph(icons.econ_major_export))
			else
				ui.text(ui.get_icon_glyph(icons.route_destination))
			end

			local route_name = get_bookmark_name(bookmark.route_to)
			if bookmark.route_to:IsBodyPath() then
				route_name = route_name .. ", " .. bookmark.route_to:GetStarSystem().name
			end

			ui.sameLine()
			ui.textEllipsis(route_name, ui.getContentRegion().x - iconSize)

			ui.sameLine(-iconSize)
			if ui.iconButton("view_dest_" .. id, icons.route, lui.VIEW_DESTINATION, nil, Vector2(iconSize)) then
				self:viewPath(bookmark.route_to)
			end
		end

		if bookmark.kind == "POSITION" then
			local sub = format_position_subtitle(bookmark)
			if sub then
				if indentPx and indentPx > 0 then
					ui.addCursorPos(Vector2(indentPx, 0))
				end
				ui.withStyleColors({ Text = colors.fontDim }, function()
					ui.textEllipsis(sub)
				end)
			end
		end

		if bookmark.note then
			if indentPx and indentPx > 0 then
				ui.addCursorPos(Vector2(indentPx, 0))
			end
			local elided = false
			ui.withStyleColors({ Text = colors.fontDim }, function()
				elided = ui.textEllipsis(bookmark.note)
			end)
			if elided then
				ui.setItemTooltip(bookmark.note)
			end
		end
	end)
end

function BookmarkView:drawSystemGroup(grp)
	local icon_size = Vector2(ui.getTextLineHeight())
	local line_height = ui.getTextLineHeight()
	local hasChildren = #grp.children > 0
	local isExpanded = self.expanded[grp.sysKey] == true

	-- Pick primary explicit system bookmark (if any) for edit/delete
	local primarySysBm = grp.systemBookmarks[1]
	local canDeleteSys = primarySysBm and not isHomeBookmark(primarySysBm.bookmark)

	ui.dummy(Vector2(ui.getWindowSize().x - ui.getWindowPadding().x * 2, 0))
	ui.sameLine(ui.getWindowPadding().x)

	if hasChildren then
		local arrow = isExpanded and "▼" or "►"
		if ui.button(arrow .. "##exp_" .. grp.sysKey, Vector2(icon_size.x, icon_size.y), ui.theme.buttonColors.transparent, isExpanded and "Collapse" or "Expand") then
			self.expanded[grp.sysKey] = not isExpanded
		end
		ui.sameLine()
	end

	if grp.isHome then
		drawHomeIcon(icon_size, "Home System")
		ui.sameLine()
	end

	-- System Favorite Star toggle
	local starColor = grp.isFavorite and Color(255, 205, 70, 255) or colors.fontDim
	ui.withStyleColors({ Text = starColor }, function()
		if ui.iconButton("fav_sys_" .. grp.sysKey, icons.star, grp.isFavorite and "Unstar Favorite System" or "Star Favorite System", nil, icon_size) then
			self:message("toggleSystemFavorite", grp.sysPath)
		end
	end)
	ui.sameLine()

	local titleColor = grp.isCurrentViewed and colors.navTarget or colors.font
	ui.withStyleColors({ Text = titleColor }, function()
		ui.text(grp.sysName)
	end)

	if hasChildren then
		ui.sameLine()
		ui.withFont(pionillium.details, function()
			ui.withStyleColors({ Text = colors.fontDim }, function()
				ui.alignTextToLineHeight(line_height, 1.0)
				ui.text(string.format("(%d)", #grp.children))
			end)
		end)
	end

	local dist_text = ui.Format.Number(grp.distance, 1) .. lc.UNIT_LY
	local dist_size = ui.calcTextSize(dist_text, pionillium.details)
	local btnCount = 1 + (primarySysBm and 1 or 0) + (canDeleteSys and 1 or 0)
	local util_width = dist_size.x + (icon_size.x + ui.getItemSpacing().x) * btnCount

	ui.sameLine(-util_width)
	ui.horizontalGroup(function()
		ui.withFont(pionillium.details, function()
			ui.alignTextToLineHeight(line_height, 1.0)
			ui.text(dist_text)
		end)

		if ui.iconButton("view_sys_" .. grp.sysKey, icons.view_internal, lui.CENTER_ON_SYSTEM, nil, icon_size) then
			self:viewPath(grp.sysPath)
		end

		if primarySysBm then
			if ui.iconButton("edit_sys_" .. primarySysBm.id, icons.pencil, lui.EDIT_BOOKMARK, nil, icon_size) then
				bookmarkEdit.size = Vector2(ui.screenWidth / 3, 0)
				bookmarkEdit.bookmark = primarySysBm.bookmark
				bookmarkEdit.bookmarkId = primarySysBm.id
				bookmarkEdit:open()
			end
		end

		if canDeleteSys then
			if ui.iconButton("del_sys_" .. primarySysBm.id, icons.cross, lui.DELETE_BOOKMARK, nil, icon_size) then
				self:message("removeBookmark", primarySysBm.id)
			end
		end
	end)

	-- Show details for system-level bookmarks (notes / extra system entries)
	for i, entry in ipairs(grp.systemBookmarks) do
		self:drawDetails(entry.bookmark, entry.id)
		if i > 1 and not isHomeBookmark(entry.bookmark) then
			ui.sameLine()
			if ui.iconButton("del_sys_extra_" .. entry.id, icons.cross, lui.DELETE_BOOKMARK, nil, Vector2(pionillium.body.size)) then
				self:message("removeBookmark", entry.id)
			end
		end
	end

	-- Show sub-items (bodies, stations, positions) when expanded
	if hasChildren and isExpanded then
		for _, child in ipairs(grp.children) do
			self:drawChildBookmark(child.bookmark, child.id)
		end
	end
end

function BookmarkView:drawChildBookmark(bookmark, id)
	local icon_size = Vector2(ui.getTextLineHeight() * 0.9)
	local isPinnedHome = (bookmark.isHome == true)
	local showHome = isPinnedHome or isHomeBookmark(bookmark)
	local isTargeted = self:isBookmarkTargeted(id, bookmark)

	ui.dummy(Vector2(icon_size.x * 0.8, 0))
	ui.sameLine()

	if showHome then
		drawHomeIcon(icon_size, "Registered Home Station")
		ui.sameLine()
	end

	local favColor = bookmark.favorite and Color(255, 205, 70, 255) or colors.fontDim
	ui.withStyleColors({ Text = favColor }, function()
		if ui.iconButton("fav_" .. id, icons.star, bookmark.favorite and "Unstar Favorite" or "Star Favorite", nil, icon_size) then
			self:message("toggleFavorite", id)
		end
	end)
	ui.sameLine()

	-- Type icon
	local typeIcon = icons.bookmark
	if bookmark.commodity then
		typeIcon = icons.econ_major_export
	elseif bookmark.route_to then
		typeIcon = icons.route_destination
	elseif bookmark.kind ~= "POSITION" and bookmark.path:IsBodyPath() and okBodyIcons and getBodyIcon then
		local okSb, sb = pcall(function() return bookmark.path:GetSystemBody() end)
		if okSb and sb then
			typeIcon = getBodyIcon(sb)
		end
	end
	ui.icon(typeIcon, icon_size, isTargeted and colors.navTarget or colors.font)
	ui.sameLine()

	local displayName = get_entry_display_name(bookmark)
	local btnCount = 3 + (isPinnedHome and 0 or 1)
	local util_width = (icon_size.x + ui.getItemSpacing().x) * btnCount

	ui.withStyleColors({ Text = isTargeted and colors.navTarget or colors.font }, function()
		local elided = ui.textEllipsis(displayName, ui.getContentRegion().x - util_width)
		if elided then
			ui.setItemTooltip(displayName)
		end
	end)

	ui.sameLine(-util_width)
	ui.horizontalGroup(function()
		local tgtTip = isTargeted and "Clear Navigation Target" or "Set / Queue Navigation Target"
		ui.withStyleColors({ Text = isTargeted and colors.navTarget or colors.font }, function()
			if ui.iconButton("tgt_" .. id, icons.navtarget, tgtTip, isTargeted, icon_size) then
				self:targetBookmark(id, bookmark)
			end
		end)

		if ui.iconButton("view_" .. id, icons.view_internal, lui.CENTER_ON_SYSTEM, nil, icon_size) then
			self:viewPath(bookmark.path)
		end

		if ui.iconButton("edit_" .. id, icons.pencil, lui.EDIT_BOOKMARK, nil, icon_size) then
			bookmarkEdit.size = Vector2(ui.screenWidth / 3, 0)
			bookmarkEdit.bookmark = bookmark
			bookmarkEdit.bookmarkId = id
			bookmarkEdit:open()
		end

		if not isPinnedHome then
			if ui.iconButton("delete_" .. id, icons.cross, lui.DELETE_BOOKMARK, nil, icon_size) then
				self:message("removeBookmark", id)
			end
		end
	end)

	self:drawDetails(bookmark, id, icon_size.x * 1.6)
end

function BookmarkView:drawQuickAddButtons()
	local mode = self:getEffectiveMode()
	if mode == "sector" then return end

	local canPos = (Game.system ~= nil and not Game.InHyperspace() and Game.player ~= nil)
	if mode == "flight" and canPos then
		local hasNavTarget = Game.player:GetNavTarget() ~= nil
		ui.horizontalGroup(function()
			if ui.button("Bookmark Position##bm_pos", Vector2(0, 0), nil, "Bookmark current ship position (surface or orbital)") then
				BookmarkView.BookmarkCurrentPosition()
			end
			if hasNavTarget then
				if ui.button("Bookmark Target##bm_tgt", Vector2(0, 0), nil, "Bookmark current navigation target") then
					BookmarkView.BookmarkNavTarget()
				end
			end
		end)
		ui.spacing()
	elseif mode == "system" and Game.systemView then
		local ok, sys = pcall(function() return Game.systemView:GetSystem() end)
		if ok and sys and sys.path then
			ui.horizontalGroup(function()
				if ui.button("Bookmark System##sv_bm_sys", Vector2(0, 0)) then
					PlayerState.AddBookmark(sys.path:SystemOnly(), { note = sys.shortDescription })
					ui.playSfx("OK")
				end
				if canPos and Game.system and sys.path:IsSameSystem(Game.system.path) then
					if ui.button("Bookmark Position##sv_bm_pos", Vector2(0, 0)) then
						BookmarkView.BookmarkCurrentPosition()
					end
				end
			end)
			ui.spacing()
		end
	end
end

function BookmarkView:drawBody()
	-- Handle deferred remote system body focus when switching SystemView
	if self.pendingFocusPath and Game.systemView then
		local ok, sys = pcall(function() return Game.systemView:GetSystem() end)
		if ok and sys and sys.path and self.pendingFocusPath:IsSameSystem(sys.path) then
			local targetPath = self.pendingFocusPath
			self.pendingFocusPath = nil
			local okSb, sBody = pcall(function() return targetPath:GetSystemBody() end)
			if okSb and sBody then
				local Projectable = {}
				for _, key in pairs(_G.Constants.ProjectableTypes) do Projectable[key] = Engine.GetEnumValue("ProjectableTypes", key) end
				for _, key in pairs(_G.Constants.ProjectableBases) do Projectable[key] = Engine.GetEnumValue("ProjectableBases", key) end
				Game.systemView:SetSelectedObject(Projectable.OBJECT, Projectable.SYSTEMBODY, sBody)
				Game.systemView:ViewSelectedObject()
			end
		end
	end

	-- Ensure viewed system change triggers re-sort in system mode
	if self:getEffectiveMode() == "system" and Game.systemView then
		local ok, sys = pcall(function() return Game.systemView:GetSystem() end)
		local curKey = (ok and sys and sys.path) and PlayerState.GetSystemKey(sys.path) or nil
		if curKey ~= self.lastViewedSysKey then
			self.lastViewedSysKey = curKey
			self.dirty = true
		end
	end

	themeStyles.sidebar:push()

	self:drawQuickAddButtons()

	themeStyles.combo:withStyle(function()
		ui.alignTextToFramePadding()
		ui.text(lui.SORT_MODE .. ":")

		ui.sameLine(-ui.getContentRegion().x * 0.5)
		ui.nextItemWidth(ui.getContentRegion().x)

		ui.comboBox("##SortMode", sortModes[self.sortMode], function()
			for _, mode in ipairs(sortKeys) do
				if ui.selectable(sortModes[mode]) then
					self:message("setSortMode", mode)
				end
			end
		end)
	end)

	ui.child("BookmarkList", Vector2(-1, -1), nil, childFlags, function()
		bookmarkListStyle:withStyle(function()
			if ui.beginTable("##bookmarks", 1, "BordersInnerH") then
				for _, grp in ipairs(self.groups) do
					ui.tableNextRow()
					ui.tableNextColumn()
					self:drawSystemGroup(grp)
				end
				ui.endTable()
			end
		end)

		if #self.groups == 0 then
			ui.withFont(orbiteer.body, function()
				ui.textAligned(lui.NO_BOOKMARKS_FOUND, 0.5)
			end)
		end
	end)

	themeStyles.sidebar:pop()
end

function BookmarkView:debugReload()
	bookmarkEdit:close()
	package.reimport()
end

Event.Register("onBookmarkChanged", function()
	for _, view in ipairs(bookmarkViews) do
		view.dirty = true
	end
end)

return BookmarkView
