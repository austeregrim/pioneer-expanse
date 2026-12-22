-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local ui      = require 'pigui'
local Vector2 = _G.Vector2

local PageLayout = {}

PageLayout.PANEL_FLAGS     = ui.ChildFlags { 'AlwaysUseWindowPadding', 'Borders', 'NavFlattened' }
PageLayout.NO_SCROLL_FLAGS = ui.WindowFlags { 'NoScrollbar', 'NoScrollWithMouse' }
PageLayout.TWO_PANEL_LEFT_RATIO = 0.45

function PageLayout.getGutter()
	return math.floor(ui.rescaleUI(8, Vector2(1920, 1080)))
end

function PageLayout.getProfileWidth(availW)
	local base = math.floor(ui.rescaleUI(440, Vector2(1920, 1080)))
	if availW and availW > 0 then
		return math.min(base, math.floor(availW * 0.36))
	end
	return base
end

function PageLayout.getSinglePanelLeftWidth(region)
	region = region or ui.getContentRegion()
	local profileW = PageLayout.getProfileWidth(region.x)
	local gutter = PageLayout.getGutter()
	return math.max(100, math.floor(region.x - profileW - gutter))
end

function PageLayout.getTwoPanelLeftWidth(region, ratioOverride)
	region = region or ui.getContentRegion()
	return math.floor(region.x * (ratioOverride or PageLayout.TWO_PANEL_LEFT_RATIO))
end

function PageLayout.drawSinglePanel(leftId, rightId, leftFn, rightFn, opts)
	opts = opts or {}
	local region = ui.getContentRegion()
	local leftW  = PageLayout.getSinglePanelLeftWidth(region)
	local gutter = PageLayout.getGutter()
	local h      = opts.height or 0

	ui.child(leftId, Vector2(leftW, h), opts.leftWinFlags, PageLayout.PANEL_FLAGS, leftFn)
	ui.sameLine(0, gutter)
	ui.child(rightId, Vector2(0, h), opts.rightWinFlags, PageLayout.PANEL_FLAGS, rightFn)
end

function PageLayout.drawTwoPanel(leftId, rightId, leftFn, rightFn, opts)
	opts = opts or {}
	local region = ui.getContentRegion()
	local leftW  = PageLayout.getTwoPanelLeftWidth(region, opts.leftRatio)
	local gutter = PageLayout.getGutter()
	local h      = opts.height or 0

	ui.child(leftId, Vector2(leftW, h), opts.leftWinFlags, PageLayout.PANEL_FLAGS, leftFn)
	ui.sameLine(0, gutter)
	ui.child(rightId, Vector2(0, h), opts.rightWinFlags, PageLayout.PANEL_FLAGS, rightFn)
end

return PageLayout
