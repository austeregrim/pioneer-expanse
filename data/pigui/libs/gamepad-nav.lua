-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt
--
-- Central controller UI navigation coordinator.
-- Manages input mode arbitration (FLIGHT / MAP_3D / UI_NAV / MODAL / BIND_CAPTURE),
-- rising-edge polling of remappable BindUi* bindings, and renders the compact
-- positional-glyph bottom legend bar when a controller is the active device.

local Input = require 'Input'
local ui = require 'pigui.baseui'
local bindManager = require 'bind-manager'
local Vector2 = _G.Vector2
local Color = _G.Color

local gamepadNav = {
	mode = "FLIGHT",
	mapUiFocused = false,
	sidebarOpen = false,
	modalOpen = false,
	_prev = {},
	_justPressed = {},
	_consumed = {},
}

local UI_ACTIONS = {
	"BindUiConfirm",
	"BindUiCancel",
	"BindUiTabPrev",
	"BindUiTabNext",
	"BindUiPanePrev",
	"BindUiPaneNext",
	"BindUiSecondary",
	"BindUiQuickAction",
	"BindUiMenu",
}

local function isPadChordDown(chord)
	if not chord or not chord.enabled or not chord.activator then
		return false
	end
	local function down(bind)
		if not bind then return true end
		if bind.padButton then
			return Input.GetGamepadButtonState(bind.padButton) == true
		end
		return false
	end
	if not down(chord.activator) then return false end
	if chord.modifier1 and not down(chord.modifier1) then return false end
	if chord.modifier2 and not down(chord.modifier2) then return false end
	return true
end

function gamepadNav.getPadBinding(actionId)
	if not actionId then return nil end
	local act = Input.GetActionBinding and Input.GetActionBinding(actionId)
	if not act then return nil end
	return act.padBinding
end

function gamepadNav.pollEdges()
	gamepadNav._consumed = {}
	for _, id in ipairs(UI_ACTIONS) do
		local chord = gamepadNav.getPadBinding(id)
		local down = isPadChordDown(chord)
		local prev = gamepadNav._prev[id] or false
		gamepadNav._justPressed[id] = down and not prev
		gamepadNav._prev[id] = down
	end
end

function gamepadNav.consumeAction(id)
	if gamepadNav._justPressed[id] and not gamepadNav._consumed[id] then
		gamepadNav._consumed[id] = true
		return true
	end
	return false
end

function gamepadNav.consumeTabStep()
	if gamepadNav.consumeAction("BindUiTabNext") then return 1 end
	if gamepadNav.consumeAction("BindUiTabPrev") then return -1 end
	return 0
end

function gamepadNav.consumePaneStep()
	if gamepadNav.consumeAction("BindUiPaneNext") then return 1 end
	if gamepadNav.consumeAction("BindUiPanePrev") then return -1 end
	return 0
end

function gamepadNav.consumeConfirm()
	return gamepadNav.consumeAction("BindUiConfirm")
end

function gamepadNav.consumeCancel()
	return gamepadNav.consumeAction("BindUiCancel")
end

function gamepadNav.consumeSecondary()
	return gamepadNav.consumeAction("BindUiSecondary")
end

function gamepadNav.consumeQuickAction()
	return gamepadNav.consumeAction("BindUiQuickAction")
end

function gamepadNav.consumeMenu()
	return gamepadNav.consumeAction("BindUiMenu")
end

-- Update active InputMode and sync ImGui gamepad nav gating.
function gamepadNav.update(currentView, hasModal, hasSidebar)
	gamepadNav.modalOpen = hasModal or false
	gamepadNav.sidebarOpen = hasSidebar or false
	gamepadNav.pollEdges()

	if ui.isBindCaptureActive and ui.isBindCaptureActive() then
		gamepadNav.mode = "BIND_CAPTURE"
		if ui.setGamepadNavEnabled then ui.setGamepadNavEnabled(false) end
		return
	end

	local isMap = (currentView == "SectorView" or currentView == "SystemView" or currentView == "PlanetSurfaceView")
	local isUiView = (currentView == "MainMenu" or currentView == "StationView" or currentView == "InfoView" or currentView == "DeathView" or currentView == nil)

	if hasModal then
		gamepadNav.mode = "MODAL"
	elseif isUiView or (currentView == "WorldView" and hasSidebar) or (isMap and gamepadNav.mapUiFocused) then
		gamepadNav.mode = "UI_NAV"
	elseif isMap then
		gamepadNav.mode = "MAP_3D"
	else
		gamepadNav.mode = "FLIGHT"
	end

	if ui.setGamepadNavEnabled then
		ui.setGamepadNavEnabled(gamepadNav.mode == "UI_NAV" or gamepadNav.mode == "MODAL")
	end

	-- Menu-safe time acceleration stepping via Hold Select + D-Pad Left/Right
	local selectHeld = Input.GetGamepadButtonState("PadSelect") == true
	local dLeft = Input.GetGamepadButtonState("PadDpadLeft") == true
	local dRight = Input.GetGamepadButtonState("PadDpadRight") == true
	local stepLeft = selectHeld and dLeft and not gamepadNav._prevSelectLeft
	local stepRight = selectHeld and dRight and not gamepadNav._prevSelectRight
	gamepadNav._prevSelectLeft = dLeft
	gamepadNav._prevSelectRight = dRight

	if (stepLeft or stepRight) and gamepadNav.mode == "UI_NAV" and not hasModal then
		local okG, Game = pcall(require, 'Game')
		if okG and Game and Game.player then
			local docked = Game.player:IsDocked() or Game.player:IsLanded()
			local levels = docked and { "paused", "1x", "10x", "100x", "1000x", "10000x" } or { "paused", "1x" }
			local cur = (Game.GetRequestedTimeAcceleration and Game.GetRequestedTimeAcceleration()) or Game.GetTimeAcceleration()
			local idx = 1
			for i, name in ipairs(levels) do
				if name == cur then idx = i break end
			end
			local nextIdx = math.clamp(idx + (stepRight and 1 or -1), 1, #levels)
			if nextIdx ~= idx then
				Game.SetTimeAcceleration(levels[nextIdx], false)
				ui.playSfx("OK")
			end
		end
	end
end

function gamepadNav.isGamepadActive()
	return Input.GetLastInputDevice and Input.GetLastInputDevice() == "gamepad"
end

-- Render a compact bottom prompt bar using strictly positional non-lettered glyphs.
-- prompts: array of { action = "BindUiConfirm", label = "Select" }
function gamepadNav.drawPromptBar(prompts, yOffset)
	if not gamepadNav.isGamepadActive() or not prompts or #prompts == 0 then
		return
	end
	local glyph = require 'pigui.libs.gamepad-glyphs'
	local isMobile = ui.isMobile
	local font = isMobile and ui.fonts.pionillium.medlarge or ui.fonts.pionillium.small
	local gSz = isMobile and 26 or ui.rescaleUI(18)
	local padX = isMobile and 16 or ui.rescaleUI(12)
	local itemGap = isMobile and 20 or ui.rescaleUI(16)
	local barH = math.max(gSz, font.size) + (isMobile and 14 or ui.rescaleUI(10))
	local borderW = isMobile and 1.5 or 1.0

	local sepText = " / "
	local sepW = ui.calcTextSize(sepText, font).x
	local totalW = padX * 2
	local items = {}
	for i, p in ipairs(prompts) do
		local ids = {}
		local isPair = false
		if p.pairPads and #p.pairPads > 0 then
			ids = p.pairPads
			isPair = (#ids > 1)
		else
			local chord = gamepadNav.getPadBinding(p.action)
			ids = bindManager.getPadButtonIds(chord)
			if #ids == 0 and p.fallbackPad then
				ids = { p.fallbackPad }
			end
		end
		local gW = 0
		if #ids > 0 then
			if isPair then
				gW = #ids * gSz + math.max(0, #ids - 1) * sepW
			else
				gW = #ids * gSz + math.max(0, #ids - 1) * (gSz * 0.45)
			end
		end
		local tW = ui.calcTextSize(p.label, font).x
		local w = gW + (gW > 0 and 6 or 0) + tW
		table.insert(items, { ids = ids, isPair = isPair, gW = gW, label = p.label, w = w })
		totalW = totalW + w + (i > 1 and itemGap or 0)
	end

	local cx = ui.screenWidth * 0.5
	local y = ui.screenHeight - barH - (yOffset or ui.rescaleUI(8))
	local tl = Vector2(cx - totalW * 0.5, y)
	local br = Vector2(cx + totalW * 0.5, y + barH)

	local flags = ui.WindowFlags {
		"NoDecoration", "NoMove", "NoSavedSettings", "NoFocusOnAppearing",
		"NoBringToFrontOnFocus", "NoInputs", "NoNav", "NoBackground"
	}
	ui.setNextWindowPos(tl, "Always")
	ui.setNextWindowSize(Vector2(totalW, barH), "Always")
	ui.window("##GamepadPromptBar", flags, function()
		ui.addRectFilled(tl, br, Color(10, 14, 20, 215), 5, ui.RoundCornersAll)
		ui.addRect(tl, br, Color(72, 165, 225, 225), 6, ui.RoundCornersAll, borderW)
		local fg = Color(235, 244, 252, 245)
		local accent = Color(80, 215, 255, 255)
		local x = tl.x + padX
		for _, it in ipairs(items) do
			if #it.ids > 0 then
				if it.isPair then
					local gy = tl.y + (barH - gSz) * 0.5
					for j, id in ipairs(it.ids) do
						if j > 1 then
							ui.addStyledText(Vector2(x, tl.y + barH * 0.5), ui.anchor.left, ui.anchor.center, sepText, fg, font)
							x = x + sepW
						end
						glyph.draw(Vector2(x, gy), gSz, id, fg, accent)
						x = x + gSz
					end
					x = x + 6
				else
					glyph.drawChord(Vector2(x, tl.y + (barH - gSz) * 0.5), gSz, it.ids, fg, accent)
					x = x + it.gW + 6
				end
			end
			ui.addStyledText(Vector2(x, tl.y + barH * 0.5), ui.anchor.left, ui.anchor.center, it.label, fg, font)
			x = x + ui.calcTextSize(it.label, font).x + itemGap
		end
	end)
end

return gamepadNav
