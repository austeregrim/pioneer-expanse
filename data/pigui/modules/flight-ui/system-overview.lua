-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game = require 'Game'
local Space = require 'Space'
local Lang = require 'Lang'

local ui = require 'pigui'
local gameView = require 'pigui.views.game'

local lui = Lang.GetResource("ui-core");

local height_fraction = 1.6

local systemOverview = require 'pigui.modules.system-overview-window'.New()
systemOverview.shouldDisplayPlayerDistance = true
systemOverview.shouldAllowShips = true
systemOverview.shouldShowShips = false

local icons = ui.theme.icons

function systemOverview:onBodySelected(sbody, body)
	if not body then return end
	if body:IsShip() then
		Game.player:SetCombatTarget(body)
	else
		Game.player:SetNavTarget(body)
	end
	ui.playSfx("OK")
end

function systemOverview:onBodyContextMenu(sbody, body)
	if not body then return end
	local okGn, gn = pcall(require, 'pigui.libs.gamepad-nav')
	local isPad = okGn and gn and gn.isGamepadActive()
	local pos = isPad and Vector2(ui.screenWidth * 0.5, ui.screenHeight * 0.5) or nil
	ui.openDefaultRadialMenu("systemoverviewspacetargets", body, pos, nil, isPad)
end

gameView.registerSidebarModule("system-overview", {
	side = "right",
	showInHyperspace = false,
	icon = icons.system_overview,
	tooltip = lui.TOGGLE_OVERVIEW_WINDOW,
	exclusive = true,

	debugReload = function()
		package.reimport 'pigui.modules.system-overview-window'
		package.reimport()
	end,

	drawTitle = function()
		systemOverview:displaySidebarTitle(Game.system)
	end,

	drawBody = function()
		if not Game.system then
			return
		end

		if not Game.system.explored then
			ui.textColored(ui.theme.colors.alertYellow, lui.UNEXPLORED_SYSTEM or "UNEXPLORED SYSTEM")
			ui.textWrapped("Run System Discovery Scanner from the Scanner panel to map bodies in this system.")
			return
		end

		systemOverview:displaySearch()

		systemOverview.size.y = math.max(ui.getContentRegion().y, ui.screenHeight / height_fraction)

		local root = Space.rootSystemBody
		local selected = {}
		local nt = Game.player:GetNavTarget()
		local ct = Game.player:GetCombatTarget()
		if nt then selected[nt] = true end
		if ct then selected[ct] = true end

		systemOverview:display(Game.system, root, selected)
	end
})
