-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game      = require 'Game'
local ui        = require 'pigui'
local debugView = require 'pigui.views.debug'

local colors = ui.theme.colors
local icons  = ui.theme.icons
local Vector2 = _G.Vector2

local DebugTools = {
	flags = {
		newGameDebugMode = false,
		forceSaveRecovery = false,
	}
}

local function drawDebugTools()
	ui.textColored(colors.uiPrimaryLight, "NEW GAME & SAVE RECOVERY DEBUG")
	ui.separator()
	ui.spacing()

	local changedNewGame, valNewGame = ui.checkbox("Unlock Custom Start (New Game Debug Mode)", DebugTools.flags.newGameDebugMode)
	if changedNewGame then
		DebugTools.flags.newGameDebugMode = valNewGame
		local okNG, NewGameWindow = pcall(require, 'pigui.modules.new-game-window.class')
		if okNG and NewGameWindow and NewGameWindow.setDebugMode then
			NewGameWindow:setDebugMode(valNewGame)
		end
	end
	ui.textColored(colors.fontDim, "Enables 'Custom Start (Unlocked)' in New Game (any ship, unlimited budget, any system).")

	if Game.player == nil then
		ui.spacing()
		if ui.button("Open Unlocked New Game", Vector2(240, 0)) then
			DebugTools.flags.newGameDebugMode = true
			local okNG, NewGameWindow = pcall(require, 'pigui.modules.new-game-window.class')
			if okNG and NewGameWindow then
				if NewGameWindow.setDebugMode then
					NewGameWindow:setDebugMode(true)
				end
				NewGameWindow.mode = 'NEW_GAME'
				NewGameWindow:open()
			end
		end
	end

	ui.spacing()
	ui.separator()
	ui.spacing()

	local changedRecover, valRecover = ui.checkbox("Force Save Recovery Mode (Load -> Recover)", DebugTools.flags.forceSaveRecovery)
	if changedRecover then
		DebugTools.flags.forceSaveRecovery = valRecover
	end
	ui.textColored(colors.fontDim, "Switches Load to Recover even for compatible saves (incompatible saves always offer Recover automatically).")
end

debugView.registerTab("debug-tools", {
	label = "General / Menu Debug",
	icon = icons.settings or icons.alert1,
	show = function() return true end,
	draw = function()
		drawDebugTools()
	end
})

return DebugTools
