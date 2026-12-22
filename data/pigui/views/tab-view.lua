-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Game = require 'Game'
local Engine = require 'Engine'
local pigui = Engine.pigui
local ui = require 'pigui'
local lui = require 'Lang'.GetResource 'ui-core'
local StationSig = require 'pigui.libs.station-sig'

local pionillium = ui.fonts.pionillium
local orbiteer = ui.fonts.orbiteer
local Vector2 = _G.Vector2
local Color = _G.Color
local logWarning = _G.logWarning

local colors = ui.theme.colors

local rescaleVector = ui.isMobile and ui.rescaleUI(Vector2(1, 1), Vector2(1200, 720), true) or ui.rescaleUI(Vector2(1, 1), Vector2(1920, 1080), true)
local bigButtonSize = ui.isMobile and ui.rescaleUI(Vector2(36, 36), Vector2(1200, 720)) or ui.rescaleUI(Vector2(36, 36))
local bigButtonFramePadding = ui.isMobile and ui.rescaleUI(Vector2(4, 4), Vector2(1200, 720)) or ui.rescaleUI(Vector2(3, 3))
local bigButtonWindowPadding = ui.isMobile and ui.rescaleUI(Vector2(4, 4), Vector2(1200, 720)) or ui.rescaleUI(Vector2(4, 4))
local bigButtonItemSpacing = ui.isMobile and ui.rescaleUI(Vector2(4, 4), Vector2(1200, 720)) or ui.rescaleUI(Vector2(4, 4))
local bottomUiMargin = require 'pigui.modules.time-window'.window_height
local viewWindowPadding = ui.isMobile and ui.rescaleUI(Vector2(4, 4), Vector2(1200, 720)) or ui.rescaleUI(Vector2(4, 6))

local PiGuiTabView = {}

local function drawTabWindow(_, fn)
	return fn()
end

function PiGuiTabView.New(viewName)
	local self = {
		name = viewName,
		currentTab = 1,
		prevTab = nil,
		animStartTime = 0,
		viewCount = 0,
		tabs = {},
		sigs = {},
		windowPadding = Vector2(0),
		renderTab = drawTabWindow
	}

	setmetatable(self, {
		__index = PiGuiTabView,
		class = "UI.PiGuiTabView",
	})

	return self
end

function PiGuiTabView:getSig(tab)
	if not self.sigs[tab.id] then
		local isEnc = false
		if self.name == "InfoView" then
			-- Ship's internal computer terminal network: always signature verification, never encryption
			isEnc = false
		elseif tab.securityMode then
			isEnc = (tab.securityMode == "encryption")
		end
		local mode = isEnc and "encryption" or "signature"
		local sig = StationSig.New(self.name .. "_" .. tab.id, mode)
		self.sigs[tab.id] = sig
	end
	return self.sigs[tab.id]
end

function PiGuiTabView.resize(self)
	local buttonH = bigButtonSize.y + bigButtonWindowPadding.y * 2.0

	self.viewWindowSize = Vector2(
		ui.screenWidth - viewWindowPadding.x * 2,
		ui.screenHeight - buttonH - bottomUiMargin - viewWindowPadding.y * 2)

	self.viewWindowPos = Vector2(
		viewWindowPadding.x,
		buttonH)

	self.buttonWindowPos = Vector2(
		viewWindowPadding.x,
		0)
end

function PiGuiTabView.registerView(self, view)
	local idx = self.tabs[view.id]
	if idx then self.tabs[idx] = view; return end

	table.insert(self.tabs, view)
	self.viewCount = self.viewCount + 1
	self.tabs[view.id] = self.viewCount
	self:resize()

	return view
end

function PiGuiTabView:refreshTab(i)
	local tab = self.tabs[i]
	if not tab then return end

	local sig = self:getSig(tab)
	sig:reset()

	local ok, err = ui.pcall(tab.refresh, tab)

	if not ok then
		tab.showView = false
		tab.err = err
	end
end

function PiGuiTabView:SwitchTo(id)
	for i, v in ipairs(self.tabs) do
		if v.id == id then
			if self.currentTab ~= i then
				self.prevTab = self.currentTab
				self.currentTab = i
				self.animStartTime = ui.getTime()
			end
			-- Only immediately refresh if we are currently inside an ImGui frame.
			-- Otherwise, renderTabView will refresh the tab on the next frame when the view draws.
			local ok, stack = pcall(pigui.GetImguiStack)
			if ok and stack then
				self:refreshTab(i)
			end
			return
		end
	end
	print("View not found:", id)
end

local staticButtonFlags = ui.WindowFlags {"NoResize", "NoTitleBar", "NoMove", "NoFocusOnAppearing", "NoScrollbar", "NoScrollWithMouse", "NoNav"}
local vCenter = Vector2(0.5, 0.5)
local mainWindowFlags = ui.WindowFlags {"NoResize", "NoTitleBar"}

function PiGuiTabView.renderTabView(self, refresh)
	if self.lastScreenWidth ~= ui.screenWidth or self.lastScreenHeight ~= ui.screenHeight then
		self.lastScreenWidth = ui.screenWidth
		self.lastScreenHeight = ui.screenHeight
		self:resize()
	end

	if not self.tabs[self.currentTab] then
		self.currentTab = 1
	end

	local isPrison = false
	if self.name == "StationView" and Game.player then
		local docked = Game.player:GetDockedWith()
		if docked then
			local okPenal, PenalSystem = pcall(require, 'modules.Penal.PenalSystem')
			if okPenal and PenalSystem and PenalSystem.IsPrisonStation(docked) then
				isPrison = true
			end
		end
	end

	local PRISON_ALLOWED_TABS = {
		lobby = true,
		police = true,
		insurance = true,
		commodityMarket = true,
		interCast = true,
		news = true,
	}

	local tab = self.tabs[self.currentTab]
	if isPrison and tab and not PRISON_ALLOWED_TABS[tab.id] then
		self:SwitchTo("lobby")
		tab = self.tabs[self.currentTab]
	end
	if not tab then return end

	-- refresh the tab if swapping back to the view or if the active tab changed
	if self.activeRenderTab ~= self.currentTab or refresh then
		self.activeRenderTab = self.currentTab
		self._pendingFocus = true
		self:refreshTab(self.currentTab)
		tab = self.tabs[self.currentTab]
		if not tab then return end
	end

	local styleColors = {
		WindowBg = ui.theme.styleColors.panel_900 or colors.windowBackground,
		Border = ui.theme.styleColors.primary_500 or colors.windowFrame,
	}
	local styleVars = {
		WindowRounding = 0,
		WindowBorderSize = 1.0,
		WindowPadding = self.windowPadding,
	}

	if(tab.windows) then
		tab.windows:display()
	end

	if (tab.showView) then
		ui.withStyleColorsAndVars(styleColors, styleVars, function()
			ui.setNextWindowPos(self.viewWindowPos, "Always")
			ui.setNextWindowSize(self.viewWindowSize, "Always")
			ui.window(self.name .. "-Content", mainWindowFlags, function()
				self:renderTab(function()
					local sig = self:getSig(tab)
					sig:render(function()
						tab.showView, tab.err = ui.pcall(tab.draw, tab)
					end)
				end)
			end)
		end)
	end

	if (tab.err) then
		ui.setNextWindowPos(self.viewWindowPos + self.viewWindowSize * 0.5, "Always", vCenter)
		ui.setNextWindowSize(self.viewWindowSize * 0.6, "Always")
		ui.withStyleColorsAndVars(styleColors, styleVars, function()
			ui.window(self.name .. "-TabError", {"NoResize", "NoTitleBar"}, function()
				ui.withFont(ui.fonts.orbiteer.medlarge, function() ui.text(lui.AN_ERROR_HAS_OCCURRED) end)
				ui.withFont(ui.fonts.pionillium.medium, function()
					ui.spacing()
					ui.textWrapped(lui.PLEASE_REPORT_THIS_ERROR:interp {path = ui.userDirPath()})
					ui.spacing()
					ui.textLinkOpenURL("Open Pioneer: Expanse Issue Tracker on GitHub", "https://github.com/austeregrim/pioneer-expanse/issues")
					ui.spacing()
					ui.child("#TabErrorMsg", function()
						local err = tab.err
						if type(err) == "string" then err = err:gsub('\t', '        ') end
						ui.textWrapped(err)
					end)
				end)
			end)
		end)
	end

	-- Tab folder button bar: active tab smoothly expands with icon + title like a folder tab
	local now = ui.getTime()
	local animDuration = 0.16
	local animProgress = math.clamp((now - (self.animStartTime or 0)) / animDuration, 0, 1)
	local ease = 1 - (1 - animProgress) * (1 - animProgress)
	if animProgress >= 1 then
		self.prevTab = nil
	end

	local activeBorder = ui.theme.styleColors.primary_500 or colors.windowFrame
	local activeBg = ui.theme.styleColors.panel_900 or Color(10, 14, 20, 245)
	local activeVariant = {
		normal = activeBg,
		hovered = activeBg,
		active = activeBg,
	}

	-- Calculate exact width required by the tab buttons so the window doesn't cover center navigation buttons
	local maxTabLabelW = ui.isCompactMobile() and 115 or 9999
	local currentTabW = 0
	if self.tabs[self.currentTab] then
		ui.withFont(pionillium.heading, function()
			currentTabW = math.min(ui.calcTextSize(self.tabs[self.currentTab].name).x, maxTabLabelW) + 18 * rescaleVector.x
		end)
	end
	local prevTabW = 0
	if self.prevTab and self.tabs[self.prevTab] and animProgress < 1 then
		ui.withFont(pionillium.heading, function()
			prevTabW = math.min(ui.calcTextSize(self.tabs[self.prevTab].name).x, maxTabLabelW) + 18 * rescaleVector.x
		end)
	end
	local leftTabs = {}
	local rightTabs = {}
	for i, v in ipairs(self.tabs) do
		if not isPrison or PRISON_ALLOWED_TABS[v.id] then
			local entry = { index = i, tab = v }
			if v.tabAlign == "right" then
				table.insert(rightTabs, entry)
			else
				table.insert(leftTabs, entry)
			end
		end
	end

	local buttonH = bigButtonSize.y + bigButtonWindowPadding.y * 2.0

	local function drawTabBarGroup(windowName, groupTabs, anchorPos, pivot)
		if #groupTabs == 0 then return end

		local hasCurrent = false
		local hasPrev = false
		for _, entry in ipairs(groupTabs) do
			if entry.index == self.currentTab then hasCurrent = true end
			if entry.index == self.prevTab then hasPrev = true end
		end

		local animatedExpansion = (hasCurrent and (currentTabW * ease) or 0) + (hasPrev and (prevTabW * (1 - ease)) or 0)
		local buttonBarWidth = bigButtonSize.x * #groupTabs + bigButtonItemSpacing.x * math.max(0, #groupTabs - 1) + bigButtonWindowPadding.x * 2 + animatedExpansion

		ui.setNextWindowSize(Vector2(buttonBarWidth, buttonH), "Always")
		ui.setNextWindowPos(anchorPos, "Always", pivot)
		ui.withStyleColorsAndVars({ WindowBg = colors.transparent }, { WindowPadding = bigButtonWindowPadding, ItemSpacing = bigButtonItemSpacing }, function()
			ui.window(windowName, staticButtonFlags, function()
				for idx, entry in ipairs(groupTabs) do
					local i = entry.index
					local v = entry.tab
					local isActive = (i == self.currentTab)
					local isPrev = (i == self.prevTab and animProgress < 1)

					if isActive or isPrev then
						local iconH = bigButtonSize.y - bigButtonFramePadding.y * 2
						local textW = 0
						local textH = 0
						ui.withFont(pionillium.heading, function()
							textW = math.min(ui.calcTextSize(v.name).x, maxTabLabelW)
							textH = ui.getTextLineHeight()
						end)

						local fullW = bigButtonSize.x + textW + 18 * rescaleVector.x
						fullW = math.max(bigButtonSize.x, fullW)

						local btnW = bigButtonSize.x
						if isActive then
							btnW = bigButtonSize.x + (fullW - bigButtonSize.x) * ease
						elseif isPrev then
							btnW = bigButtonSize.x + (fullW - bigButtonSize.x) * (1 - ease)
						end

						local textColor = isActive and colors.white or colors.fontDim

						ui.withStyleColors({ Border = activeBorder }, function()
							ui.withStyleVars({ FrameBorderSize = 1.0, FramePadding = bigButtonFramePadding }, function()
								if ui.button("##tabBtn_" .. v.id, Vector2(btnW, bigButtonSize.y), activeVariant, v.name) then
									if isPrev then
										self:SwitchTo(v.id)
									end
								end
							end)
						end)

						local minPos, maxPos = ui.getItemRect()

						-- 1. Draw the icon on the left in its fixed square
						local iconBoxSize = Vector2(bigButtonSize.y, bigButtonSize.y)
						local iconBg = isActive and ui.theme.buttonColors.selected.normal or ui.theme.buttonColors.deselected.normal
						ui.addRectFilled(minPos, minPos + iconBoxSize, iconBg, 0, ui.RoundCornersNone)
						local iconPos = Vector2(minPos.x + bigButtonFramePadding.x, minPos.y + bigButtonFramePadding.y)
						ui.addIconSimple(iconPos, v.icon, Vector2(iconH, iconH), colors.white)

						-- 2. Draw the text strictly inside a clipping boundary that starts at the right edge of the icon box.
						local textClipMin = Vector2(minPos.x + iconBoxSize.x, minPos.y)
						local textClipMax = Vector2(maxPos.x, maxPos.y)
						if textClipMax.x > textClipMin.x + 2 * rescaleVector.x then
							ui.withClipRect(textClipMin, textClipMax, function()
								ui.withFont(pionillium.heading, function()
									local textPos = Vector2(
										minPos.x + iconBoxSize.x + 8 * rescaleVector.x,
										minPos.y + (bigButtonSize.y - textH) * 0.5
									)
									ui.addText(textPos, textColor, v.name)
								end)
							end)
						end

						if isActive then
							ui.addRectFilled(minPos, Vector2(maxPos.x, minPos.y + 2), activeBorder, 0, ui.RoundCornersNone)
						end
					else
						if ui.iconButton(v.id, v.icon, v.name, false, bigButtonSize, bigButtonFramePadding) then
							self:SwitchTo(v.id)
						end
					end

					if idx < #groupTabs then
						ui.sameLine()
					end
				end
			end)
		end)
	end

	drawTabBarGroup(self.name .. "-Buttons", leftTabs, self.buttonWindowPos or Vector2(viewWindowPadding.x, 0), Vector2(0, 0))
	drawTabBarGroup(self.name .. "-ButtonsRight", rightTabs, Vector2(ui.screenWidth - viewWindowPadding.x, 0), Vector2(1, 0))

	-- Controller tab cycling (BindUiTabPrev/Next), initial focus, and bottom positional legend bar
	local okGn, gn = pcall(require, 'pigui.libs.gamepad-nav')
	if okGn and gn then
		if not gn.modalOpen then
			if gn.isGamepadActive() then
				if self._pendingFocus then
					if ui.resetNavFocus then
						ui.resetNavFocus(self.name .. "-Content")
					elseif ui.setWindowFocus then
						ui.setWindowFocus(self.name .. "-Content")
					end
					self._pendingFocus = false
				elseif ui.hasNavFocus and not ui.hasNavFocus() then
					if ui.setWindowFocus then ui.setWindowFocus(self.name .. "-Content") end
				end
			end
			local step = gn.consumeTabStep()
			if step ~= 0 and #self.tabs > 1 then
				local allowed = {}
				for _, entry in ipairs(leftTabs) do
					table.insert(allowed, entry.index)
				end
				for _, entry in ipairs(rightTabs) do
					table.insert(allowed, entry.index)
				end
				if #allowed > 1 then
					local curPos = 1
					for k, idx in ipairs(allowed) do
						if idx == self.currentTab then curPos = k; break end
					end
					local nextPos = ((curPos - 1 + step) % #allowed) + 1
					self:SwitchTo(self.tabs[allowed[nextPos]].id)
					self._pendingFocus = true
				end
			elseif gn.consumeCancel() and (self.name == "InfoView" or self.name == "StationView")
				and not self.escapeConsumed
				and not (ui.wasNavCancelConsumed and ui.wasNavCancelConsumed()) then
				Game.SetView("WorldView")
			end
		end

		local prompts = {
			{ action = "BindUiConfirm", label = "Select" },
			{ action = "BindUiCancel", label = "Back" },
			{ action = "BindUiTabPrev", label = "Prev Tab" },
			{ action = "BindUiTabNext", label = "Next Tab" },
		}
		if self.name == "StationView" or (Game.player and (Game.player:IsDocked() or Game.player:IsLanded())) then
			table.insert(prompts, { fallbackPad = "PadSelect", label = "+ D-Pad Time" })
		end
		gn.drawPromptBar(prompts, bottomUiMargin + ui.rescaleUI(4))
	end

	if ui.ctrlHeld() and ui.isKeyReleased(ui.keys.delete) then
		if tab.debugReload then tab:debugReload() end
		-- refresh the (possibly) new tab
		self:refreshTab(self.currentTab)
	end
end

return PiGuiTabView
