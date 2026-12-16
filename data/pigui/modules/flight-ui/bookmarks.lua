-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Engine      = require 'Engine'
local Game        = require 'Game'
local Format      = require 'Format'
local PlayerState = require 'PlayerState'

local ui       = require 'pigui'
local gameView = require 'pigui.views.game'

local BookmarkView   = require 'pigui.modules.sidebar.bookmarks'
local CrossSystemNav = require 'modules.System.CrossSystemNav'

local Vector2 = _G.Vector2
local Color = _G.Color
local icons = ui.theme.icons
local colors = ui.theme.colors
local pionillium = ui.fonts.pionillium

local flightBookmarks = BookmarkView.New()
flightBookmarks.mode = "flight"

gameView.registerSidebarModule("bookmarks", {
	side = "right",
	showInHyperspace = true,
	icon = icons.bookmark,
	tooltip = "Bookmarks",
	exclusive = true,

	debugReload = function()
		package.reimport 'pigui.modules.sidebar.bookmarks'
		package.reimport()
	end,

	drawTitle = function()
		ui.text("Bookmarks")
	end,

	drawBody = function()
		flightBookmarks:update()
		flightBookmarks:drawBody()
	end
})

local function resolveParentBody(path)
	if not path or not Game.system then return nil end
	local okSame, same = pcall(function() return path:IsSameSystem(Game.system.path) end)
	if not okSame or not same then return nil end
	local okSb, sbody = pcall(function() return path:GetSystemBody() end)
	if okSb and sbody and sbody.physicsBody and sbody.physicsBody:exists() then
		return sbody.physicsBody
	end
	return nil
end

local function drawWaypointMarker(label, res, isActive)
	if not res then return end
	local col = isActive and colors.navTarget or Color(110, 200, 255, 190)
	local distText = Format.Distance(res.distance or 0)

	if res.onScreen then
		local pos = res.screenPos
		local r = isActive and 11 or 8
		local pts = {
			pos + Vector2(0, -r),
			pos + Vector2(r, 0),
			pos + Vector2(0, r),
			pos + Vector2(-r, 0),
		}
		ui.addLine(pts[1], pts[2], col, isActive and 2.0 or 1.3)
		ui.addLine(pts[2], pts[3], col, isActive and 2.0 or 1.3)
		ui.addLine(pts[3], pts[4], col, isActive and 2.0 or 1.3)
		ui.addLine(pts[4], pts[1], col, isActive and 2.0 or 1.3)

		ui.addIcon(pos, icons.bookmark, col, Vector2(14, 14), ui.anchor.center, ui.anchor.center)

		local txtPos = pos + Vector2(r + 6, 0)
		local fullLabel = string.format("%s [%s]", label, distText)
		ui.addStyledText(txtPos + Vector2(1, 1), ui.anchor.left, ui.anchor.center, fullLabel, colors.black, pionillium.small)
		ui.addStyledText(txtPos, ui.anchor.left, ui.anchor.center, fullLabel, col, pionillium.small)
	elseif isActive and res.direction then
		local center = Vector2(ui.screenWidth * 0.5, ui.screenHeight * 0.5)
		local dir2 = Vector2(res.direction.x, res.direction.y)
		local len = dir2:length()
		if len > 1e-5 then
			dir2 = dir2 / len
			local radius = (ui.reticuleCircleRadius or (math.min(ui.screenWidth, ui.screenHeight) / 8)) + 28
			local tip = center + dir2 * (radius + 10)
			local perp = Vector2(-dir2.y, dir2.x)
			local baseL = center + dir2 * radius + perp * 6
			local baseR = center + dir2 * radius - perp * 6
			Engine.pigui.AddTriangleFilled(tip, baseL, baseR, col)

			local lblPos = center + dir2 * (radius + 18)
			local fullLabel = string.format("%s (%s)", label, distText)
			ui.addStyledText(lblPos + Vector2(1, 1), ui.anchor.center, ui.anchor.center, fullLabel, colors.black, pionillium.small)
			ui.addStyledText(lblPos, ui.anchor.center, ui.anchor.center, fullLabel, col, pionillium.small)
		end
	end
end

gameView.registerModule("position-bookmarks", {
	showInHyperspace = false,
	draw = function(self, dT)
		if not Game.system or not Game.player or not Engine.pigui or not Engine.pigui.ProjectBodyOffsetToScreen then
			return
		end

		local active = CrossSystemNav.GetActivePositionBookmark()
		if active and not active.pending and active.path and active.offset then
			local body = resolveParentBody(active.path)
			if body then
				local res = Engine.pigui.ProjectBodyOffsetToScreen(body, active.offset.x or 0, active.offset.y or 0, active.offset.z or 0, active.rotating == true)
				drawWaypointMarker(active.label or "Waypoint", res, true)
			end
		end

		if ui.shouldShowLabels() then
			for id, bm in pairs(PlayerState.GetBookmarks()) do
				if bm and bm.kind == "POSITION" and bm.path and bm.offset and (not active or active.id ~= id) then
					local body = resolveParentBody(bm.path)
					if body then
						local res = Engine.pigui.ProjectBodyOffsetToScreen(body, bm.offset.x or 0, bm.offset.y or 0, bm.offset.z or 0, bm.rotating == true)
						drawWaypointMarker(bm.label or "Position", res, false)
					end
				end
			end

			if Game.GetSurfacePOIs then
				local navTarget = Game.player:GetNavTarget()
				local frameBody = Game.player.frameBody
				local inspectBody = (frameBody and frameBody.IsPlanet and frameBody:IsPlanet() and frameBody)
					or (navTarget and navTarget.IsPlanet and navTarget:IsPlanet() and navTarget)
				if inspectBody and inspectBody.GetSystemBody then
					local sb = inspectBody:GetSystemBody()
					if sb then
						local pois = Game.GetSurfacePOIs(sb) or {}
						local activeId = active and active.id or nil
						for _, poi in ipairs(pois) do
							local isActivePoi = (activeId == ("surface_poi_" .. tostring(poi.id)))
							if not isActivePoi then
								local res = Engine.pigui.ProjectBodyOffsetToScreen(inspectBody, poi.offsetX or 0, poi.offsetY or 0, poi.offsetZ or 0, true)
								if res and res.onScreen and (res.distance or 0) <= 350000 then
									local lbl = poi.isSearchArea
										and string.format("%s [Search ~%.1f km]", poi.name or "Signature", (poi.searchRadiusM or 0) / 1000)
										or (poi.name or "Surface POI")
									drawWaypointMarker(lbl, res, false)
								end
							end
						end
					end
				end
			end
		end
	end
})
