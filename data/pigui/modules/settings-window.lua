-- Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
-- Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

local Engine = require 'Engine'
local Event = require 'Event'
local Input = require 'Input'
local Game = require 'Game'
local Lang = require 'Lang'
local Vector2 = _G.Vector2
local bindManager = require 'bind-manager'

local lc = Lang.GetResource("core")
local lui = Lang.GetResource("ui-core")
local linput = Lang.GetResource("input-core")

local ui = require 'pigui'
local ModalWindow = require 'pigui.libs.modal-win'

local colors = ui.theme.colors
local icons = ui.theme.icons
local pionillium = ui.fonts.pionillium

local mainButtonSize = ui.theme.styles.MainButtonSize
local optionButtonSize = ui.rescaleUI(Vector2(100, 32))
local bindingButtonSize = ui.rescaleUI(Vector2(142, 32))

local optionsWinSize = Vector2(ui.screenWidth * 0.4, ui.screenHeight * 0.6)

local showTab = 'video'

local binding_pages
local keyCaptureBind
local keyCaptureNum
local keyCapturePadOnly = false
local gamepadGlyphs = require 'pigui.libs.gamepad-glyphs'

local function combo(label, selected, items, tooltip)
	local color = colors.buttonBlue
	local changed, ret = 0, nil
	ui.withStyleColors({Button=color,ButtonHovered=color:tint(0.1),ButtonActive=color:tint(0.2)},function()
		changed, ret = ui.combo(label, selected, items)
	end)
	if ui.isItemHovered() and tooltip then
		Engine.pigui.SetTooltip(tooltip) -- bypass the mouse check, Game.player isn't valid yet
	end
	return changed, ret
end

local function checkbox(label, checked, tooltip)
	local changed, ret = ui.checkbox(label, checked)
	if ui.isItemHovered() and tooltip then
		Engine.pigui.SetTooltip(tooltip) -- bypass the mouse check, Game.player isn't valid yet
	end
	return changed, ret
end

local function slider(lbl, value, min, max, tooltip)
	local ret,c = ui.sliderInt(lbl, value, min, max)
	if ui.isItemHovered() and tooltip then
		Engine.pigui.SetTooltip(tooltip) -- bypass the mouse check, Game.player isn't valid yet
	end
	return c, ret
end

local function keyOf(t, value)
	for k,v in pairs(t) do
		if v==value then return k end
	end
	return -1
end

local function bindingTextButton(label, tooltip, enabled, callback)
	local variant = not enabled and ui.theme.buttonColors.disabled

	local button
	ui.withFont(pionillium.small, function()
		button = ui.button(label, bindingButtonSize, variant, tooltip)
	end)
	if button then
		callback(button)
	end
end

local function optionTextButton(label, tooltip, enabled, callback, customVariant)
	local variant = not enabled and ui.theme.buttonColors.disabled or (customVariant or ui.theme.buttonColors.default)

	local button
	ui.withFont(pionillium.medium, function()
		local btnWidth = math.max(optionButtonSize.x, ui.calcTextSize(label).x + ui.theme.styles.ButtonPadding.x * 2)
		button = ui.button(label, Vector2(btnWidth, optionButtonSize.y), variant, tooltip)
	end)
	if button then
		if enabled then
			callback(button)
		end
	end
end --mainButton

local function mainButton(icon, tooltip, selected, callback)
	local button = ui.mainMenuButton(icon, tooltip, selected)
	if button then
		callback()
	end
	return button
end --mainButton

local function showVideoOptions()

	local videoModesList = Engine.GetVideoModeList()

	local videoModes = {}
	local videoModeItems = {}
	local currentW,currentH = Engine.GetVideoResolution()
	local currentVideoMode = currentW..'x'..currentH
	local selectedVideoMode = 0

	-- build video mode list
	for i,m in pairs(videoModesList) do
		local lbl = m.width .. 'x' .. m.height
		videoModes[lbl] = m
		videoModeItems[i] = lbl
		if lbl == currentVideoMode then selectedVideoMode = i-1 end
	end

	local aaModes = {}
	local aaLabels = {}
	local maxAAs = Engine.GetMaximumAASamples()

	local curAA = 0

	-- build aa mode list
	while curAA < maxAAs do
		if curAA == 0 then
			table.insert(aaLabels, lui.OFF)
			aaModes[lui.OFF] = curAA
			curAA = 2
		else
			table.insert(aaLabels, 'x'..curAA)
			aaModes['x'..curAA] = curAA
			curAA = curAA * 2
		end
	end
	local selectedAA = keyOf(aaLabels,keyOf(aaModes,Engine.GetMultisampling())) - 1

	local detailLevels = {[lui.VERY_LOW]='VERY_LOW', [lui.LOW]='LOW', [lui.MEDIUM]='MEDIUM', [lui.HIGH]='HIGH', [lui.VERY_HIGH]='VERY_HIGH' }
	local detailLabels = { lui.VERY_LOW, lui.LOW, lui.MEDIUM, lui.HIGH, lui.VERY_HIGH }
	local selectedDetail = keyOf(detailLabels,keyOf(detailLevels, Engine.GetPlanetDetailLevel()))-1

	local windowModes = { 0, 2, 1 }
	local windowModeLabels = {
		lui.WINDOW_MODE_WINDOWED or "Windowed",
		lui.WINDOW_MODE_BORDERLESS or "Fullscreen Window",
		lui.WINDOW_MODE_FULLSCREEN or "Fullscreen"
	}
	local curWindowMode = Engine.GetWindowMode()
	local selectedWindowMode = 0
	for i, mode in ipairs(windowModes) do
		if mode == curWindowMode then
			selectedWindowMode = i - 1
			break
		end
	end
	local vsync = Engine.GetVSyncEnabled()
	local anisoFilter = Engine.GetAnisoFiltering()

	-- Frame Rate Cap
	local fpsModes = { 0, 30, 60, 75, 90, 120, 144, 165, 240 }
	local fpsLabels = { lui.OFF or "Unlimited", "30 FPS", "60 FPS", "75 FPS", "90 FPS", "120 FPS", "144 FPS", "165 FPS", "240 FPS" }
	local curFps = Engine.GetMaxFPS()
	local selectedFps = 0
	for i, fps in ipairs(fpsModes) do
		if fps == curFps then
			selectedFps = i - 1
			break
		end
	end

	-- Field of View (Vertical)
	local fov = math.floor(Engine.GetFOV() + 0.5)

	-- Anisotropic Filtering Levels
	local anisoModes = { 0, 2, 4, 8, 16 }
	local anisoLabels = { lui.OFF, "2x", "4x", "8x", "16x" }
	local curAniso = Engine.GetAnisoFiltering()
	if type(curAniso) == "boolean" then
		curAniso = curAniso and 16 or 0
	end
	local selectedAniso = 0
	for i, a in ipairs(anisoModes) do
		if a == curAniso then
			selectedAniso = i - 1
			break
		end
	end

	-- Volumetric Planetary Rings
	local ringLevels = { 0, 1, 2, 3, 4 }
	local ringLabels = { lui.OFF, lui.LOW, lui.MEDIUM, lui.HIGH, lui.EXTREME or "Extreme" }
	local curRing = Engine.GetVolumetricRings()
	local selectedRing = math.max(0, math.min(4, curRing))

	-- Ocean Water Surface Quality
	local waterLevels = { 0, 1, 2, 3 }
	local waterLabels = { lui.LOW, lui.MEDIUM, lui.HIGH, lui.VERY_HIGH }
	local selectedWater = math.max(0, math.min(3, Engine.GetWaterQuality()))

	-- Ice Surface Quality
	local iceLevels = { 0, 1, 2, 3, 4 }
	local iceLabels = { lui.OFF, lui.LOW, lui.MEDIUM, lui.HIGH, lui.EXTREME or "Extreme" }
	local selectedIce = math.max(0, math.min(4, Engine.GetIceQuality()))

	-- Atmosphere & Cloud Quality
	local atmoLevels = { 0, 1, 2, 3, 4 }
	local atmoLabels = { lui.OFF, lui.LOW, lui.MEDIUM, lui.HIGH, lui.EXTREME or "Extreme" }
	local selectedAtmo = math.max(0, math.min(4, Engine.GetAtmosphereQuality()))

	-- Surface Scatter Quality & Amount
	local scatterQLevels = { 0, 1, 2, 3, 4 }
	local scatterQLabels = { lui.OFF, lui.LOW, lui.MEDIUM, lui.HIGH, lui.EXTREME or "Extreme" }
	local selectedScatterQ = math.max(0, math.min(4, Engine.GetSurfaceScatterQuality()))

	local scatterALevels = { 0, 1, 2, 3, 4 }
	local scatterALabels = { lui.LOW, lui.MEDIUM, lui.HIGH, lui.VERY_HIGH, lui.EXTREME or "Extreme" }
	local selectedScatterA = math.max(0, math.min(4, Engine.GetSurfaceScatterAmount()))

	-- Weather Effects Quality
	local weatherLevels = { 0, 1, 2, 3, 4 }
	local weatherLabels = { lui.OFF, lui.LOW, lui.MEDIUM, lui.HIGH, lui.EXTREME or "Extreme" }
	local selectedWeather = math.max(0, math.min(4, Engine.GetWeatherEffectsQuality()))

	local textCompress = Engine.GetTextureCompressionEnabled()
	local gpuJobs = Engine.GetGpuJobsEnabled()
	local disableScreenshotInfo = Engine.GetDisableScreenshotInfo()

	-- Scattering is still an experimental feature
	local experimental = "[" .. lui.EXPERIMENTAL .. "] "
	local scatteringLabels = {
		lui.SCATTERING_OLD,
		experimental .. lui.RAYLEIGH_FAST,
		experimental .. lui.RAYLEIGH_ACCURATE
	}

	local realisticScattering = Engine.GetRealisticScattering()
	local enhancedGraphics = Engine.GetEnhancedGraphics()
	local hdrAutoExposure = true
	if Engine.GetHdrAutoExposure then hdrAutoExposure = Engine.GetHdrAutoExposure() end
	local starWhiteBalance = true
	if Engine.GetStarWhiteBalance then starWhiteBalance = Engine.GetStarWhiteBalance() end
	local skyboxFillerStars = Engine.GetSkyboxFillerStars()
	local proceduralMilkyWay = Engine.GetProceduralMilkyWay()

	local curPlanetDetailStr = Engine.GetPlanetDetailLevel()
	local curCityDetailStr = Engine.GetCityDetailLevel()
	local cityDetail = keyOf(detailLabels,keyOf(detailLevels, curCityDetailStr))-1

	-- Overall Graphics Quality Preset (Low-Spec Mobile -> Extreme, or Custom)
	local graphicsPresets = {}
	local presetLabels = {}
	if Engine.isMobile then
		table.insert(graphicsPresets, { enhanced = false, scatter = 0, atmo = 0, water = 0, ice = 0, rings = 0, scatterQ = 0, scatterA = 0, wx = 0, detail = "VERY_LOW", city = "VERY_LOW", aniso = 0, fps = 30, targetHeight = 540 })
		table.insert(presetLabels, "Low-Spec (Mobile)")
	end
	local stdPresets = {
		{ enhanced = true, scatter = 1, atmo = 1, water = 0, ice = 1, rings = 1, scatterQ = 1, scatterA = 0, wx = 1, detail = "LOW",       city = "LOW",       aniso = 2  },
		{ enhanced = true, scatter = 2, atmo = 2, water = 1, ice = 2, rings = 2, scatterQ = 2, scatterA = 1, wx = 2, detail = "MEDIUM",    city = "MEDIUM",    aniso = 4  },
		{ enhanced = true, scatter = 2, atmo = 3, water = 2, ice = 3, rings = 3, scatterQ = 3, scatterA = 2, wx = 3, detail = "HIGH",      city = "HIGH",      aniso = 8  },
		{ enhanced = true, scatter = 2, atmo = 3, water = 3, ice = 3, rings = 3, scatterQ = 3, scatterA = 3, wx = 3, detail = "VERY_HIGH", city = "VERY_HIGH", aniso = 16 },
		{ enhanced = true, scatter = 2, atmo = 4, water = 3, ice = 4, rings = 4, scatterQ = 4, scatterA = 4, wx = 4, detail = "VERY_HIGH", city = "VERY_HIGH", aniso = 16 },
	}
	local stdLabels = {
		lui.LOW,
		lui.MEDIUM,
		lui.HIGH,
		lui.VERY_HIGH,
		lui.EXTREME or "Extreme",
	}
	for i, p in ipairs(stdPresets) do
		table.insert(graphicsPresets, p)
		table.insert(presetLabels, stdLabels[i])
	end
	table.insert(presetLabels, lui.CUSTOM or "Custom")
	local selectedPreset = #graphicsPresets
	for i, p in ipairs(graphicsPresets) do
		if enhancedGraphics == p.enhanced
			and realisticScattering == p.scatter
			and selectedAtmo == p.atmo
			and selectedWater == p.water
			and selectedIce == p.ice
			and selectedRing == p.rings
			and selectedScatterQ == p.scatterQ
			and selectedScatterA == p.scatterA
			and selectedWeather == p.wx
			and curPlanetDetailStr == p.detail
			and curCityDetailStr == p.city
			and curAniso == p.aniso then
			selectedPreset = i - 1
			break
		end
	end
	local displayNavTunnels = Engine.GetDisplayNavTunnels()
	local displaySpeedLines = Engine.GetDisplaySpeedLines()
	local displayHudTrails = Engine.GetDisplayHudTrails()
	local enableCockpit = Engine.GetCockpitEnabled()

	local c
	if Engine.isMobile and Engine.GetSceneResolutionScale then
		ui.text("3D render resolution changes apply immediately. UI stays native.")
		local scaleChoices = { 1.0, 0.75, 0.60, 0.45, 0.38, 0.30 }
		local resItems = {}
		local resScales = {}
		local curScale = Engine.GetSceneResolutionScale()
		local bestIdx = 0
		local bestDiff = 999
		for _, sc in ipairs(scaleChoices) do
			local rw = math.floor(ui.screenWidth * sc + 0.5)
			local rh = math.floor(ui.screenHeight * sc + 0.5)
			if rw >= 540 and rh >= 320 then
				table.insert(resItems, string.format("%dx%d (%d%%)", rw, rh, math.floor(sc * 100 + 0.5)))
				table.insert(resScales, sc)
				local diff = math.abs(sc - curScale)
				if diff < bestDiff then
					bestDiff = diff
					bestIdx = #resScales - 1
				end
			end
		end
		local selectedRes = bestIdx
		c, selectedRes = combo("3D Render Resolution", selectedRes, resItems, "Scales the 3D scene render target while keeping HUD and menus at crisp native resolution. Lowering this dramatically boosts FPS on tablets.")
		if c then
			Engine.SetSceneResolutionScale(resScales[selectedRes + 1])
		end
	else
		ui.text(lui.VIDEO_CONFIGURATION_RESTART_GAME_TO_APPLY)

		c,selectedVideoMode = combo(lui.VIDEO_RESOLUTION, selectedVideoMode,videoModeItems,lui.VIDEO_RESOLUTION_DESC)
		if c then
			local mode = videoModes[videoModeItems[selectedVideoMode+1]]
			Engine.SetVideoResolution(mode.width,mode.height)
		end

		c,selectedWindowMode = combo(lui.WINDOW_MODE or "Window mode", selectedWindowMode, windowModeLabels, lui.WINDOW_MODE_DESC or "Choose between Windowed, borderless Fullscreen Window (native desktop resolution, stays visible when clicking another monitor), or exclusive Fullscreen. Applies immediately.")
		if c then
			Engine.SetWindowMode(windowModes[selectedWindowMode + 1])
		end
	end

	c,vsync = checkbox(lui.VSYNC, vsync, lui.VSYNC_DESC)
	if c then
		Engine.SetVSyncEnabled(vsync)
	end

	c,selectedFps = combo(lui.FRAME_RATE_LIMIT or "Frame Rate Limit", selectedFps, fpsLabels, lui.FRAME_RATE_LIMIT_DESC or "Limits maximum frames per second to reduce GPU load, heat, and fan noise.")
	if c then
		Engine.SetMaxFPS(fpsModes[selectedFps+1])
	end

	c,fov = slider(lui.FIELD_OF_VIEW or "Field of View (Vertical)", fov, 50, 95, lui.FIELD_OF_VIEW_DESC or "Vertical camera field of view in degrees.")
	if c then
		Engine.SetFOV(fov)
	end

	ui.separator()

	c,selectedPreset = combo(lui.GRAPHICS_PRESET or "Graphics Quality Preset", selectedPreset, presetLabels, lui.GRAPHICS_PRESET_DESC or "Applies a cohesive preset from Low to Extreme across atmosphere clouds, water, planetary rings, surface scatter, weather effects, and terrain detail.")
	if c and selectedPreset < #graphicsPresets then
		local p = graphicsPresets[selectedPreset + 1]
		Engine.SetEnhancedGraphics(p.enhanced)
		Engine.SetRealisticScattering(p.scatter)
		Engine.SetAtmosphereQuality(p.atmo)
		Engine.SetWaterQuality(p.water)
		Engine.SetIceQuality(p.ice)
		Engine.SetVolumetricRings(p.rings)
		Engine.SetSurfaceScatterQuality(p.scatterQ)
		Engine.SetSurfaceScatterAmount(p.scatterA)
		Engine.SetWeatherEffectsQuality(p.wx)
		Engine.SetPlanetDetailLevel(p.detail)
		Engine.SetCityDetailLevel(p.city)
		Engine.SetAnisoFiltering(p.aniso)
		if p.fps then
			Engine.SetMaxFPS(p.fps)
		end
		if p.targetHeight and Engine.SetSceneResolutionScale then
			local capScale = math.max(0.30, math.min(1.0, p.targetHeight / math.max(1, ui.screenHeight)))
			if Engine.GetSceneResolutionScale() > capScale then
				Engine.SetSceneResolutionScale(capScale)
			end
		end
	end

	c,enhancedGraphics = checkbox(lui.ENHANCED_GRAPHICS or "Enhanced Graphics (PBR, Glare & Lens Flare)", enhancedGraphics, lui.ENHANCED_GRAPHICS_DESC or "Enables enhanced PBR ship/station materials, star glare, and optical lens flare. Disable to restore Classic Pioneer graphics immediately.")
	if c then
		Engine.SetEnhancedGraphics(enhancedGraphics)
	end

	local exposureLabels = {
		lui.EXPOSURE_STANDARD_LDR or "Standard (LDR)",
		lui.EXPOSURE_HDR_AUTO or "HDR Auto-Exposure"
	}
	local selectedExposure = hdrAutoExposure and 1 or 0
	c,selectedExposure = combo(lui.LIGHTING_EXPOSURE_MODE or "Lighting / Exposure Mode", selectedExposure, exposureLabels, lui.LIGHTING_EXPOSURE_MODE_DESC or "HDR Auto-Exposure adapts camera iris exposure to star brightness, distance, and photosphere glare (applies immediately).")
	if c and Engine.SetHdrAutoExposure then
		Engine.SetHdrAutoExposure(selectedExposure == 1)
	end

	c,starWhiteBalance = checkbox(lui.VIEWSCREEN_WHITE_BALANCE or "Viewscreen Star White Balance", starWhiteBalance, lui.VIEWSCREEN_WHITE_BALANCE_DESC or "Compensates extreme starlight tint (such as red dwarfs) through the ship viewscreen filter. Also toggleable on the HUD.")
	if c and Engine.SetStarWhiteBalance then
		Engine.SetStarWhiteBalance(starWhiteBalance)
	end

	c,skyboxFillerStars = checkbox(lui.SKYBOX_FILLER_STARS or "Skybox Random Filler Stars", skyboxFillerStars, lui.SKYBOX_FILLER_STARS_DESC or "Adds procedural galactic disc, bulge, and open cluster filler stars on top of real galaxy catalog stars (applies immediately).")
	if c then
		Engine.SetSkyboxFillerStars(skyboxFillerStars)
	end

	c,proceduralMilkyWay = checkbox(lui.PROCEDURAL_MILKY_WAY or "Procedural 3D Milky Way Skybox", proceduralMilkyWay, lui.PROCEDURAL_MILKY_WAY_DESC or "Procedurally generates the Milky Way skybox cubemap once per sector from your 3D position in the galaxy. Disable to use the classic static skybox texture (applies immediately).")
	if c then
		Engine.SetProceduralMilkyWay(proceduralMilkyWay)
	end

	c,selectedAA = combo(lui.MULTISAMPLING, selectedAA, aaLabels, lui.MULTISAMPLING_DESC)
	if c then
		local aa = aaModes[aaLabels[selectedAA+1]]
		Engine.SetMultisampling(aa)
	end

	c,selectedAniso = combo(lui.ENABLE_ANISOTROPIC_FILTERING, selectedAniso, anisoLabels, lui.ANISOTROPIC_FILTERING_DESC)
	if c then
		Engine.SetAnisoFiltering(anisoModes[selectedAniso+1])
	end

	c,realisticScattering = combo(lui.REALISTIC_SCATTERING, realisticScattering, scatteringLabels, lui.REALISTIC_SCATTERING_DESC)
	if c then
		Engine.SetRealisticScattering(realisticScattering)
	end

	c,selectedAtmo = combo(lui.ATMOSPHERE_QUALITY or "Atmosphere & Cloud Quality", selectedAtmo, atmoLabels, lui.ATMOSPHERE_QUALITY_DESC or "Controls planetary cloud deck octaves, domain warping, and dual altitude layers (Low/Medium use a single deck; High/Extreme render both cumulus and high cirrus layers).")
	if c then
		Engine.SetAtmosphereQuality(atmoLevels[selectedAtmo+1])
	end

	c,selectedRing = combo(lui.VOLUMETRIC_RINGS or "Volumetric Planetary Rings", selectedRing, ringLabels, lui.VOLUMETRIC_RINGS_DESC or "Controls 3D boulder density, mesh detail, and normal-mapped rock bump shading in planetary rings.")
	if c then
		Engine.SetVolumetricRings(ringLevels[selectedRing+1])
	end

	c,selectedWater = combo(lui.WATER_QUALITY or "Water Surface Quality", selectedWater, waterLabels, lui.WATER_QUALITY_DESC or "Controls ocean wave layers, whitecap foam, and close-up ripple detail. Lower values significantly improve planetary surface FPS (applies immediately).")
	if c then
		Engine.SetWaterQuality(waterLevels[selectedWater+1])
	end

	c,selectedIce = combo(lui.ICE_QUALITY or "Ice Surface Quality", selectedIce, iceLabels, lui.ICE_QUALITY_DESC or "Controls reflective ice glazing, subsurface 3D fracture depth, layered reflections, and crystal glints. Lower values significantly improve FPS on icy worlds (applies immediately).")
	if c then
		Engine.SetIceQuality(iceLevels[selectedIce+1])
	end

	c,selectedScatterQ = combo(lui.SURFACE_SCATTER_QUALITY or "Surface Scatter Quality", selectedScatterQ, scatterQLabels, lui.SURFACE_SCATTER_QUALITY_DESC or "Controls 3D surface boulder mesh detail, rock bump mapping, and draw distance (applies immediately).")
	if c then
		Engine.SetSurfaceScatterQuality(scatterQLevels[selectedScatterQ+1])
	end

	c,selectedScatterA = combo(lui.SURFACE_SCATTER_AMOUNT or "Surface Scatter Amount", selectedScatterA, scatterALabels, lui.SURFACE_SCATTER_AMOUNT_DESC or "Controls the density and visible count of 3D boulders, outcrops, and cobbles on rocky worlds (applies immediately).")
	if c then
		Engine.SetSurfaceScatterAmount(scatterALevels[selectedScatterA+1])
	end

	c,selectedWeather = combo(lui.WEATHER_EFFECTS_QUALITY or "Weather Effects Quality", selectedWeather, weatherLabels, lui.WEATHER_EFFECTS_QUALITY_DESC or "Controls 3D precipitation, volcanic plumes, and storm lightning particle density (applies immediately).")
	if c then
		Engine.SetWeatherEffectsQuality(weatherLevels[selectedWeather+1])
	end

	c,selectedDetail = combo(lui.PLANET_DETAIL_DISTANCE, selectedDetail, detailLabels, lui.DETAIL_DESC)
	if c then
		local detail = detailLevels[detailLabels[selectedDetail+1]]
		Engine.SetPlanetDetailLevel(detail)
	end

	c,cityDetail = combo(lui.CITY_DETAIL_LEVEL, cityDetail, detailLabels, lui.DETAIL_DESC)
	if c then
		local detail = detailLevels[detailLabels[cityDetail+1]]
		Engine.SetCityDetailLevel(detail)
	end

	ui.columns(2,"video_quality_checkboxes",false)
	c,textCompress = checkbox(lui.COMPRESS_TEXTURES, textCompress, lui.TEXTURE_COMPRESSION)
	if c then
		Engine.SetTextureCompressionEnabled(textCompress)
	end
	ui.nextColumn()
	c,gpuJobs = checkbox(lui.GPU_JOBS, gpuJobs, lui.GPU_JOBS_DESC)
	if c then
		Engine.SetGpuJobsEnabled(gpuJobs)
	end
	ui.nextColumn()
	c,disableScreenshotInfo = checkbox(lui.DISABLE_SCREENSHOT_INFO, disableScreenshotInfo, lui.DISABLE_SCREENSHOT_INFO_DESC)
	if c then
		Engine.SetDisableScreenshotInfo(disableScreenshotInfo)
	end
	ui.columns(1,"",false)

	ui.separator()

	ui.columns(2,"video_fx_checkboxes",false)
	c,enableCockpit = checkbox(lui.ENABLE_COCKPIT, enableCockpit, lui.ENABLE_COCKPIT_DESC)
	if c then
		Engine.SetCockpitEnabled(enableCockpit)
	end
	ui.nextColumn()
	c,displayNavTunnels = checkbox(lui.DISPLAY_NAV_TUNNELS, displayNavTunnels, lui.DISPLAY_NAV_TUNNELS_DESC)
	if c then
		Engine.SetDisplayNavTunnels(displayNavTunnels)
	end
	ui.nextColumn()
	c,displaySpeedLines = checkbox(lui.DISPLAY_SPEED_LINES, displaySpeedLines, lui.DISPLAY_SPEED_LINES_DESC)
	if c then
		Engine.SetDisplaySpeedLines(displaySpeedLines)
	end
	ui.nextColumn()
	c,displayHudTrails = checkbox(lui.DISPLAY_HUD_TRAILS, displayHudTrails, lui.DISPLAY_HUD_TRAILS_DESC)
	if c then
		Engine.SetDisplayHudTrails(displayHudTrails)
	end
	ui.columns(1,"",false)

	ui.separator()
	optionTextButton("Debug Info", nil, true, function()
		Engine.SetShowDebugInfo()
		ui.optionsWindow:close()
	end)
end

local captureBindingWindow
local bindState = nil -- state, to capture the key combination
captureBindingWindow = ModalWindow.New("CaptureBinding", function()
	local info = keyCaptureBind
	ui.text(bindManager.localizeBindingId(info.id))
	if keyCapturePadOnly then
		ui.text("Hold modifier(s) + press controller button (or move stick/trigger). Start or Escape clears.")
	else
		ui.text(lui.PRESS_A_KEY_OR_CONTROLLER_BUTTON)
	end

	if info.type == 'Action' then
		local curChord = (keyCaptureNum == 3) and info.padBinding or (keyCaptureNum == 1 and info.binding or info.binding2)
		if keyCapturePadOnly and curChord and curChord.enabled then
			local ids = bindManager.getPadButtonIds(curChord)
			if #ids > 0 then
				local p = ui.getCursorScreenPos()
				local w = gamepadGlyphs.drawChord(p, ui.rescaleUI(24), ids)
				ui.dummy(Vector2(w, ui.rescaleUI(26)))
			else
				ui.text(bindManager.getChordDesc(curChord))
			end
		else
			ui.text((curChord and curChord.enabled) and bindManager.getChordDesc(curChord) or lc.NONE)
		end

		local set, bindingKey = Engine.pigui.GetKeyBinding(bindState, keyCapturePadOnly)
		if set then
			if keyCaptureNum == 3 then
				info.padBinding = bindingKey
			elseif keyCaptureNum == 1 then
				info.binding = bindingKey
			else
				info.binding2 = bindingKey
			end
		end
		bindState = bindingKey
	elseif info.type == 'Axis' then
		if keyCaptureNum == 1 then
			local desc = bindManager.getBindingDesc(info.axis) or lc.NONE
			ui.text(desc)
			local set, bindingAxis = Engine.pigui.GetAxisBinding(false)
			if set then
				info.axis = bindingAxis
			end
		elseif keyCaptureNum == 4 then
			if info.padAxis and info.padAxis.padAxis then
				gamepadGlyphs.inline(info.padAxis.padAxis, ui.rescaleUI(24))
				ui.sameLine()
			end
			ui.text(bindManager.getBindingDesc(info.padAxis) or lc.NONE)
			local set, bindingAxis = Engine.pigui.GetAxisBinding(true)
			if set then
				info.padAxis = bindingAxis
			end
		elseif keyCaptureNum == 5 or keyCaptureNum == 6 then
			local curChord = (keyCaptureNum == 5) and info.padPositive or info.padNegative
			local ids = bindManager.getPadButtonIds(curChord)
			if #ids > 0 then
				local p = ui.getCursorScreenPos()
				local w = gamepadGlyphs.drawChord(p, ui.rescaleUI(24), ids)
				ui.dummy(Vector2(w, ui.rescaleUI(26)))
			else
				ui.text(lc.NONE)
			end
			local set, bindingKey = Engine.pigui.GetKeyBinding(bindState, true)
			if set then
				if keyCaptureNum == 5 then
					info.padPositive = bindingKey
				else
					info.padNegative = bindingKey
				end
			end
			bindState = bindingKey
		else
			local desc = keyCaptureNum == 2 and info.positive or info.negative
			desc = (desc and desc.enabled) and bindManager.getChordDesc(desc) or lc.NONE
			ui.text(desc)
			local set, bindingKey = Engine.pigui.GetKeyBinding(bindState, false)
			if set then
				if keyCaptureNum == 2 then
					info.positive = bindingKey
				else
					info.negative = bindingKey
				end
			end
			bindState = bindingKey
		end
	end

	ui.spacing()
	optionTextButton("Clear", nil, true, function()
		if info.type == 'Action' then
			if keyCaptureNum == 3 then info.padBinding = { enabled = false }
			elseif keyCaptureNum == 1 then info.binding = { enabled = false }
			else info.binding2 = { enabled = false } end
		elseif info.type == 'Axis' then
			if keyCaptureNum == 1 then info.axis = nil
			elseif keyCaptureNum == 2 then info.positive = { enabled = false }
			elseif keyCaptureNum == 3 then info.negative = { enabled = false }
			elseif keyCaptureNum == 4 then info.padAxis = nil
			elseif keyCaptureNum == 5 then info.padPositive = { enabled = false }
			elseif keyCaptureNum == 6 then info.padNegative = { enabled = false } end
		end
		bindState = nil
	end)
	ui.sameLine()
	optionTextButton(lui.OK, nil, true, function()
		Input.SaveBinding(info)
		bindManager.updateBinding(info.id)
		captureBindingWindow:close()
	end)
end, function (_, drawPopupFn)
	ui.setNextWindowPosCenter('Always')
	ui.withStyleColors({ PopupBg = ui.theme.colors.modalBackground }, drawPopupFn)
end)
captureBindingWindow.noCancelClose = true
function captureBindingWindow:onOpen()
	bindState = nil
	if ui.setBindCaptureActive then ui.setBindCaptureActive(true) end
end
function captureBindingWindow:onClose()
	keyCapturePadOnly = false
	bindState = nil
	if ui.setBindCaptureActive then ui.setBindCaptureActive(false) end
end

local function showSoundOptions()
	local available_backends = Engine.GetAvailableSoundBackends()
	local current_backend = Engine.GetSoundBackend()
	local masterMuted = Engine.GetMasterMuted()
	local masterLevel = Engine.GetMasterVolume()*100
	local musicMuted = Engine.GetMusicMuted()
	local musicLevel = Engine.GetMusicVolume()*100
	local effectsMuted = Engine.GetEffectsMuted()
	local effectsLevel = Engine.GetEffectsVolume()*100
	local binaural_supported = Engine.IsBinauralRenderingSupported()
	local binaural_enabled = Engine.GetBinauralRendering()

	local c
	local new_backend_idx
	local current_backend_idx

	for i, v in ipairs(available_backends) do
		if v == current_backend then
			current_backend_idx = i
		end
	end

	c, new_backend_idx = combo(lui.AUDIO_BACKEND, current_backend_idx - 1, available_backends)
	if c then Engine.SetSoundBackend(available_backends[new_backend_idx + 1]) end

	c,masterMuted = checkbox(lui.MUTE.."##master", masterMuted)
	if c then Engine.SetMasterMuted(masterMuted) end
	ui.sameLine()
	c,masterLevel = slider(lui.MASTER_VOL, masterLevel, 0, 100)
	if c then Engine.SetMasterVolume(masterLevel/100) end

	c,musicMuted = checkbox(lui.MUTE.."##music", musicMuted)
	if c then Engine.SetMusicMuted(musicMuted) end
	ui.sameLine()
	c,musicLevel = slider(lui.MUSIC, musicLevel, 0, 100)
	if c then Engine.SetMusicVolume(musicLevel/100) end

	c,effectsMuted = checkbox(lui.MUTE.."##effects", effectsMuted)
	if c then Engine.SetEffectsMuted(effectsMuted) end
	ui.sameLine()
	c,effectsLevel = slider(lui.EFFECTS, effectsLevel, 0, 100)
	if c then Engine.SetEffectsVolume(effectsLevel/100) end

	if binaural_supported then
		c,binaural_enabled = checkbox(lui.BINAURAL_RENDERING, binaural_enabled, lui.BINAURAL_RENDERING_DESC)
		if c then Engine.SetBinauralRendering(binaural_enabled) end
	end

	ui.separator()

	local vacuumAcoustics = Engine.GetVacuumAcoustics()
	c, vacuumAcoustics = checkbox(lui.VACUUM_ACOUSTICS or "Vacuum Acoustics (OpenAL Low-Pass)", vacuumAcoustics, lui.VACUUM_ACOUSTICS_DESC or "Muffles exterior space sounds with an OpenAL low-pass filter based on atmospheric density while keeping cockpit alerts crisp.")
	if c then Engine.SetVacuumAcoustics(vacuumAcoustics) end

	local voiceEnabled = Engine.GetCockpitVoiceEnabled()
	c, voiceEnabled = checkbox(lui.COCKPIT_VOICE_ENABLED or "Cockpit AI Voice Advisories", voiceEnabled, lui.COCKPIT_VOICE_ENABLED_DESC or "Enables non-overlapping, priority-queued spoken cockpit advisories and critical warnings.")
	if c then Engine.SetCockpitVoiceEnabled(voiceEnabled) end

	local voiceVol = math.floor(Engine.GetCockpitVoiceVolume() * 100 + 0.5)
	c, voiceVol = slider(lui.COCKPIT_VOICE_VOLUME or "Cockpit Voice Volume", voiceVol, 0, 100, lui.COCKPIT_VOICE_VOLUME_DESC or "Volume of spoken Cockpit AI advisories.")
	if c then Engine.SetCockpitVoiceVolume(voiceVol / 100) end

	local voicePackIds = { "aria" }
	local voicePackLabels = { "Aria (US Female)" }
	local curPack = Engine.GetCockpitVoicePack()
	local selectedPack = 0
	for i, pid in ipairs(voicePackIds) do
		if pid == curPack then
			selectedPack = i - 1
			break
		end
	end
	c, selectedPack = combo(lui.COCKPIT_VOICE_PACK or "Cockpit Voice Pack", selectedPack, voicePackLabels, lui.COCKPIT_VOICE_PACK_DESC or "Selects the Cockpit AI voice personality.")
	if c then
		Engine.SetCockpitVoicePack(voicePackIds[selectedPack + 1])
	end
	ui.sameLine()
	optionTextButton(lui.TEST_VOICE or "Test Voice", lui.TEST_VOICE_DESC or "Plays a sample Cockpit AI voice advisory.", voiceEnabled, function()
		Engine.PlayCockpitVoice("shields_online", 1, 0.5)
	end)
end

local function showLanguageOptions()
	local langs = Lang.GetAvailableLanguages("core")

	local filtered = {}
	for _, lang in ipairs(langs) do
		if lang == "en" or lang == Lang.currentLanguage or Lang.GetLanguageCompletionPercent(lang) > 0 then
			table.insert(filtered, lang)
		end
	end
	langs = filtered

	table.sort(langs, function(a, b)
		if a == "en" then return true end
		if b == "en" then return false end
		return a < b
	end)

	local function languageLabel(lang)
		local name = Lang.GetResource("core", lang).LANG_NAME
		if lang == "en" then
			return name
		end
		local pct = Lang.GetLanguageCompletionPercent(lang)
		if pct >= 90 then
			return name
		end
		return string.format("%s (%d%%)", name, pct)
	end

	ui.text(lui.LANGUAGE_RESTART_GAME_TO_APPLY .. ":")

	ui.child("##LanguageList", Vector2(0, -ui.getTextLineHeightWithSpacing()), function()
		for _, lang in ipairs(langs) do
			if ui.selectable(languageLabel(lang) .. "##" .. lang, Lang.currentLanguage==lang, {}) then
				Lang.SetCurrentLanguage(lang)
			end
		end
	end)
	ui.text("Please consider contributing to our")
	ui.sameLine()
	ui.textLinkOpenURL("translations", "https://wiki.pioneerspacesim.net/wiki/Translations")
end

local function actionBinding(info)
	local descs = {
		bindManager.getChordDesc(info.binding),
		bindManager.getChordDesc(info.binding2),
		bindManager.getChordDesc(info.padBinding)
	}

	if (ui.collapsingHeader(bindManager.localizeBindingId(info.id), {})) then
		ui.columns(3,"##bindings",false)
		ui.text(linput.TEXT_BINDING)
		bindingTextButton((descs[1] or '')..'##'..info.id..'1', (descs[1] or ''), true, function()
			keyCaptureBind = info
			keyCaptureNum = 1
			keyCapturePadOnly = false
			captureBindingWindow:open()
		end)
		ui.nextColumn()
		ui.text(linput.TEXT_ALT_BINDING)
		bindingTextButton((descs[2] or '')..'##'..info.id..'2', (descs[2] or ''), true, function()
			keyCaptureBind = info
			keyCaptureNum = 2
			keyCapturePadOnly = false
			captureBindingWindow:open()
		end)
		ui.nextColumn()
		ui.text("Gamepad")
		bindingTextButton(((descs[3] ~= "" and descs[3]) or '—')..'##'..info.id..'pad', (descs[3] or ''), true, function()
			keyCaptureBind = info
			keyCaptureNum = 3
			keyCapturePadOnly = true
			captureBindingWindow:open()
		end)
		ui.columns(1,"",false)
	end
end

local function axisBinding(info)
	local axis, positive, negative = info.axis, info.positive, info.negative
	local padAxis, padPositive, padNegative = info.padAxis, info.padPositive, info.padNegative
	local descs = {
		bindManager.getBindingDesc(axis),
		bindManager.getChordDesc(positive),
		bindManager.getChordDesc(negative),
		bindManager.getBindingDesc(padAxis),
		bindManager.getChordDesc(padPositive),
		bindManager.getChordDesc(padNegative),
	}

	if (ui.collapsingHeader(bindManager.localizeBindingId(info.id), {})) then
		ui.columns(3,"##axisjoybindings",false)
		ui.text("Axis:")
		ui.nextColumn()
		bindingTextButton((descs[1] or '')..'##'..info.id..'axis', (descs[1] or ''), true, function()
			keyCaptureBind = info
			keyCaptureNum = 1
			keyCapturePadOnly = false
			captureBindingWindow:open()
		end)
		ui.nextColumn()
		if axis then
			local c, inverted = nil, axis.direction < 0
			c,inverted = ui.checkbox("Inverted##"..info.id, inverted, linput.TEXT_INVERT_AXIS)
			if c then
				axis.direction = inverted and -1 or 1
				info.axis = axis; Input.SaveBinding(info)
			end
		end
		-- Gamepad axis row
		ui.nextColumn()
		ui.text("Gamepad Axis:")
		ui.nextColumn()
		bindingTextButton(((descs[4] and descs[4] ~= "" and descs[4]) or '—')..'##'..info.id..'padaxis', (descs[4] or ''), true, function()
			keyCaptureBind = info
			keyCaptureNum = 4
			keyCapturePadOnly = true
			captureBindingWindow:open()
		end)
		ui.nextColumn()
		if padAxis then
			local c, inverted = ui.checkbox("Inverted##pad_"..info.id, padAxis.direction < 0, "Invert gamepad axis")
			if c then
				padAxis.direction = inverted and -1 or 1
				info.padAxis = padAxis; Input.SaveBinding(info)
			end
		end
		-- Keyboard positive / negative row
		ui.nextColumn()
		ui.text(linput.TEXT_KEY_BINDINGS)
		ui.nextColumn()
		ui.text(linput.TEXT_KEY_POSITIVE)
		bindingTextButton((descs[2] or '')..'##'..info.id..'positive', (descs[2] or ''), true, function()
			keyCaptureBind = info
			keyCaptureNum = 2
			keyCapturePadOnly = false
			captureBindingWindow:open()
		end)
		ui.nextColumn()
		ui.text(linput.TEXT_KEY_NEGATIVE)
		bindingTextButton((descs[3] or '')..'##'..info.id..'negative', (descs[3] or ''), true, function()
			keyCaptureBind = info
			keyCaptureNum = 3
			keyCapturePadOnly = false
			captureBindingWindow:open()
		end)
		-- Gamepad positive / negative chord row
		ui.nextColumn()
		ui.text("Gamepad +/-")
		ui.nextColumn()
		bindingTextButton(((descs[5] ~= "" and descs[5]) or '—')..'##'..info.id..'padpos', (descs[5] or ''), true, function()
			keyCaptureBind = info
			keyCaptureNum = 5
			keyCapturePadOnly = true
			captureBindingWindow:open()
		end)
		ui.nextColumn()
		bindingTextButton(((descs[6] ~= "" and descs[6]) or '—')..'##'..info.id..'padneg', (descs[6] or ''), true, function()
			keyCaptureBind = info
			keyCaptureNum = 6
			keyCapturePadOnly = true
			captureBindingWindow:open()
		end)
		ui.columns(1,"",false)
	end
end

local function drawJoystickAxisInfo(joystick, i)
	local c, val, enabled

	ui.columns(2, "axis info")

	ui.text(linput.CURRENT_VALUE)
	ui.sameLine()
	ui.text(string.format("%0.2f", joystick:GetAxisValue(i)))

	ui.nextColumn()

	c, enabled = ui.checkbox(linput.HALF_AXIS_MODE, joystick:GetAxisZeroToOne(i))
	if c then
		joystick:SetAxisZeroToOne(i, enabled)
	end

	ui.nextColumn()

	val, c = ui.sliderFloat(linput.DEADZONE, joystick:GetAxisDeadzone(i), 0.0, 1.0, "%0.2f")
	if c then joystick:SetAxisDeadzone(i, val) end

	ui.nextColumn()

	val, c = ui.sliderFloat(linput.CURVE, joystick:GetAxisCurve(i), 0.0, 2.0, "%0.2f")
	if c then joystick:SetAxisCurve(i, val) end

	ui.columns(1, "")
end

local selectedJoystick = nil
local function showJoystickInfo(id)
	local joystick = Input.GetJoystick(id)

	ui.withFont(pionillium.heading, function()
		if ui.iconButton("Back", icons.decrease_1, lui.GO_BACK) then
			Input.SaveJoystickConfig(selectedJoystick)
			selectedJoystick = nil
		end

		ui.sameLine()
		ui.alignTextToFramePadding()
		ui.text(joystick.name)
	end)

	ui.spacing()

	ui.text(linput.NUM_BUTTONS)
	ui.sameLine()
	ui.text(joystick.numButtons)

	ui.text(linput.NUM_HATS)
	ui.sameLine()
	ui.text(joystick.numHats)

	ui.text(linput.NUM_AXES)
	ui.sameLine()
	ui.text(joystick.numAxes)

	ui.spacing()

	for i = 0, joystick.numAxes - 1 do

		local width = ui.getContentRegion().x * 0.5
		local open = ui.collapsingHeader(bindManager.getAxisName(i))

		local isHalfAxis = joystick:GetAxisZeroToOne(i)
		local value = joystick:GetAxisValue(i)

		-- Draw axis preview indicator
		ui.sameLine(width)

		local pos = ui.getCursorScreenPos()
		pos.y = pos.y + ui.getItemSpacing().y * 0.5

		local size = Vector2(width - ui.getItemSpacing().x, ui.getTextLineHeight())
		ui.addRectFilled(pos, pos + size, colors.uiBackground, 0, ui.RoundCornersNone)

		if isHalfAxis then
			size.x = size.x * value
		else
			pos.x = pos.x + size.x * 0.5
			size.x = size.x * 0.5 * value
		end

		ui.addRectFilled(pos, pos + size, colors.uiForeground, 0, ui.RoundCornersNone)
		ui.newLine()

		-- Draw axis details
		if open then
			ui.withID(i, function()
				drawJoystickAxisInfo(joystick, i)
			end)
		end

		ui.spacing()

	end

end

local function showJoystickList(id)
	local connected = Input.IsJoystickConnected(id)
	local buttonSize = Vector2(ui.getFrameHeight())

	if connected then
		if ui.iconButton("Edit" .. id, icons.pencil, lui.EDIT) then
			selectedJoystick = id
		end
	else
		ui.dummy(buttonSize)
	end

	ui.sameLine()
	ui.alignTextToLineHeight()
	ui.text(bindManager.joyAcronym(id) .. ":")

	local status = connected and linput.CONNECTED or linput.NOT_CONNECTED
	ui.sameLine()
	ui.textColored(ui.theme.colors.fontDim, Input.GetJoystickName(id) .. ", " .. status)
end

local selectedPadPreset = 0
local padPresetIds = { "elite_expanse", "classic_pitch_roll", "clear_gamepad", "reset_all" }
local padPresetLabels = {
	"Elite Expanse Default (LS Pitch/Yaw, RS Roll/Vert)",
	"Classic Pitch/Roll (LS Pitch/Roll, RS Yaw/Vert)",
	"Clear All Gamepad Bindings",
	"Reset All to Default",
}

local function showGamepadCalibration()
	if not Input.GetGamepadCount then return end
	local gpCount = Input.GetGamepadCount()
	ui.separator()
	ui.withFont(pionillium.medium, function()
		ui.text(string.format("Game Controller (Positional Diamond Layout) — %d connected", gpCount))
	end)
	ui.spacing()

	local c
	c, selectedPadPreset = combo("Controller Preset", selectedPadPreset, padPresetLabels, "Applies a canonical positional controller layout without altering keyboard/HOTAS bindings.")
	ui.sameLine()
	optionTextButton("Apply Preset", "Apply the selected controller preset", true, function()
		Input.ApplyGamepadPreset(padPresetIds[selectedPadPreset + 1])
	end)

	local landingOverride = Input.GetGamepadLandingOverride()
	c, landingOverride = checkbox("Landing Override (RS = Lateral / Vertical when gear down)", landingOverride)
	if c then Input.SetGamepadLandingOverride(landingOverride) end

	if Input.GetGamepadSwapFaceAB then
		local swapAB = Input.GetGamepadSwapFaceAB()
		c, swapAB = checkbox("Fix Inverted South / East Hardware (Nintendo A/B)", swapAB, "Remaps hardware A/B so physical South is always South and physical East is always East across flight and UI.")
		if c then Input.SetGamepadSwapFaceAB(swapAB) end
	end
	if Input.GetGamepadSwapFaceXY then
		local swapXY = Input.GetGamepadSwapFaceXY()
		c, swapXY = checkbox("Fix Inverted West / North Hardware (Nintendo X/Y)", swapXY, "Remaps hardware X/Y so physical West is always West and physical North is always North across flight and UI.")
		if c then Input.SetGamepadSwapFaceXY(swapXY) end
	end

	local swapConfirm = Input.GetGamepadSwapConfirmCancel()
	c, swapConfirm = checkbox("Swap UI Confirm / Back (East = Confirm)", swapConfirm, "UI preference only: makes physical East confirm and physical South go back in menus (does not fix inverted hardware).")
	if c then Input.SetGamepadSwapConfirmCancel(swapConfirm) end
	ui.sameLine()
	ui.text("Confirm:")
	ui.sameLine()
	gamepadGlyphs.inline(swapConfirm and "PadEast" or "PadSouth", ui.rescaleUI(20))
	ui.sameLine()
	ui.text("Back:")
	ui.sameLine()
	gamepadGlyphs.inline(swapConfirm and "PadSouth" or "PadEast", ui.rescaleUI(20))

	ui.columns(2, "##gp_invert", false)
	for _, ax in ipairs({ { "pitch", "Invert Pitch" }, { "yaw", "Invert Yaw" }, { "roll", "Invert Roll" }, { "headlook", "Invert Headlook" } }) do
		local inv = Input.GetGamepadInvertAxis(ax[1])
		c, inv = checkbox(ax[2], inv)
		if c then Input.SetGamepadInvertAxis(ax[1], inv) end
		ui.nextColumn()
	end
	ui.columns(1, "", false)

	local dz, chg = ui.sliderFloat("Stick Deadzone", Input.GetGamepadDeadzone(), 0.0, 0.50, "%.2f")
	if chg then Input.SetGamepadDeadzone(dz) end

	local cv, chgC = ui.sliderFloat("Stick Curve", Input.GetGamepadCurve(), 0.5, 3.0, "%.2f")
	if chgC then Input.SetGamepadCurve(cv) end

	local od, chgD = ui.sliderFloat("Chord Overlay Delay (s)", Input.GetGamepadChordOverlayDelay(), 0.0, 5.0, "%.2f")
	if chgD then Input.SetGamepadChordOverlayDelay(od) end

	-- Live positional monitor
	ui.spacing()
	ui.textColored(colors.fontDim, "Live Positional Input Monitor:")
	for _, id in ipairs({ "PadSouth", "PadEast", "PadWest", "PadNorth", "PadDpadUp", "PadDpadDown", "PadDpadLeft", "PadDpadRight", "PadL1", "PadR1", "PadL2", "PadR2", "PadL3", "PadR3", "PadSelect", "PadStart" }) do
		local down = Input.GetGamepadButtonState(id)
		local fg = down and Color(255, 230, 100, 255) or Color(145, 160, 175, 180)
		local acc = down and Color(80, 220, 255, 255) or Color(110, 130, 150, 140)
		gamepadGlyphs.inline(id, ui.rescaleUI(20), fg, acc)
		ui.sameLine(0, 6)
	end
	ui.newLine()
	ui.textColored(colors.fontDim, string.format("LS: %+.2f, %+.2f   RS: %+.2f, %+.2f   L2: %.2f   R2: %.2f",
		Input.GetGamepadAxisValue("PadLeftX"), Input.GetGamepadAxisValue("PadLeftY"),
		Input.GetGamepadAxisValue("PadRightX"), Input.GetGamepadAxisValue("PadRightY"),
		Input.GetGamepadAxisValue("PadTriggerLeft"), Input.GetGamepadAxisValue("PadTriggerRight")))
end

local function showControlsOptions()
	ui.text(lui.CONTROL_OPTIONS)

	local mouseYInvert = Input.GetMouseYInverted()
	local joystickEnabled = Input.GetJoystickEnabled()
	binding_pages = Input.GetBindingPages()
	local c

	c,mouseYInvert = checkbox(lui.INVERT_MOUSE_Y, mouseYInvert)
	if c then Input.SetMouseYInverted(mouseYInvert) end

	c,joystickEnabled = checkbox(lui.ENABLE_JOYSTICK, joystickEnabled)
	if c then Input.SetJoystickEnabled(joystickEnabled) end

	showGamepadCalibration()

	-- list all the joysticks
	local joystick_count = Input.GetJoystickCount()
	if joystick_count > 0 then
		ui.separator()
		ui.text(linput.JOYSTICKS .. ":")
		ui.spacing()

		ui.withFont(pionillium.body, function()
			if selectedJoystick then
				showJoystickInfo(selectedJoystick)
			else
				for id = 0, joystick_count - 1 do
					showJoystickList(id)
				end
			end
		end)
	end

	for _,page in ipairs(binding_pages) do
		ui.text ''
		ui.withFont(pionillium.medium, function()
			ui.text(bindManager.localizeBindingId("Page" .. page.id))
		end)
		ui.separator()
		Engine.pigui.PushID(page.id)
		for _,group in ipairs(page) do
			if group.id then
				Engine.pigui.PushID(group.id)
				if _ > 1 then ui.text '' end
				ui.withFont(pionillium.medium, function()
					ui.text(bindManager.localizeBindingId("Group" .. group.id))
				end)
				ui.separator()
				for _,binding in ipairs(group) do
					if binding.type == 'Action' then
						actionBinding(binding)
					elseif binding.type == 'Axis' then
						axisBinding(binding)
					end
				end
				Engine.pigui.PopID()
			end
		end
		Engine.pigui.PopID()
	end
end

local function showGameOptions()
	local enableAutoSave = Engine.GetAutosaveEnabled()
	local resetViewOnHyperspaceExit = Engine.GetResetViewOnHyperspaceExit()
	local enableHeadtracking = Engine.GetHeadtrackingEnabled()
	local c

	c,enableAutoSave = checkbox(lui.ENABLE_AUTOSAVE, enableAutoSave, lui.ENABLE_AUTOSAVE_DESC)
	if c then
		Engine.SetAutosaveEnabled(enableAutoSave)
	end

	c,resetViewOnHyperspaceExit = checkbox(lui.RESET_VIEW_ON_HYPERSPACE_EXIT, resetViewOnHyperspaceExit, lui.RESET_VIEW_ON_HYPERSPACE_EXIT_DESC)
	if c then
		Engine.SetResetViewOnHyperspaceExit(resetViewOnHyperspaceExit)
	end

	c,enableHeadtracking = checkbox("Enable Head Tracking (OpenTrack UDP)", enableHeadtracking, "Listen for UDP head tracking telemetry packets on port 4242.")
	if c then
		Engine.SetHeadtrackingEnabled(enableHeadtracking)
	end

	local enableBlackBox = Engine.GetBlackBoxEnabled()
	c,enableBlackBox = checkbox("Flight Black Box Diagnostics", enableBlackBox, "Record ship flight telemetry and crash impact diagnostics to blackbox_diagnostics.log in the user data folder when ships explode.")
	if c then
		Engine.SetBlackBoxEnabled(enableBlackBox)
	end
end

local optionsTabs = {
	video=showVideoOptions,
	sound=showSoundOptions,
	language=showLanguageOptions,
	controls=showControlsOptions,
	game=showGameOptions
}

local function makeConfirmModal(name, promptText, confirmLabel, onConfirm)
	local win
	win = ModalWindow.New(name, function()
		ui.withFont(pionillium.medium, function()
			ui.text(promptText)
			ui.spacing()
			optionTextButton(confirmLabel, nil, true, function()
				win:close()
				onConfirm()
			end)
			ui.sameLine()
			optionTextButton(lui.CANCEL, nil, true, function()
				win:close()
			end)
		end)
	end, function (_, drawPopupFn)
		ui.setNextWindowPosCenter('Always')
		ui.withStyleColors({ PopupBg = ui.theme.colors.modalBackground }, drawPopupFn)
	end)
	return win
end

local endGameConfirmWindow = makeConfirmModal("EndGameConfirm", lui.END_GAME_CONFIRM_PROMPT, lui.END_GAME, function()
	Game.EndGame()
end)

local quitConfirmWindow = makeConfirmModal("QuitConfirm", lui.QUIT_CONFIRM_PROMPT, lui.QUIT, function()
	Engine.Quit()
end)

ui.optionsWindow = ModalWindow.New("Options", function()
	-- Standardized Title Bar: blue icon badge, white icon, white text, grey background, blue outline
	local screenPos = ui.getCursorScreenPos()
	local font = pionillium.heading
	local frameSize = font.size + ui.theme.styles.ButtonPadding.y * 2
	local iconSize = frameSize - 4
	local iconBg = ui.theme.buttonColors.selected.normal
	local titleBg = ui.theme.styleColors.panel_900 or colors.windowBackground
	local outlineCol = ui.theme.styleColors.primary_500 or colors.windowFrame

	ui.addRectFilled(screenPos, screenPos + Vector2(ui.getContentRegion().x, frameSize), titleBg, 0, ui.RoundCornersNone)
	ui.addRectFilled(screenPos, screenPos + Vector2(frameSize), iconBg, 0, ui.RoundCornersNone)
	ui.addRect(screenPos, screenPos + Vector2(ui.getContentRegion().x, frameSize), outlineCol, 0, ui.RoundCornersNone, 1.0)

	local iconPos = screenPos + Vector2(2, 2)
	ui.addIconSimple(iconPos, icons.settings, Vector2(iconSize), colors.white)

	ui.withFont(font, function()
		ui.dummy(Vector2(frameSize))
		ui.sameLine()
		ui.alignTextToLineHeight()
		ui.textColored(colors.white, lui.GAME_OPTIONS or "Game Options")

		local closeBtnSz = Vector2(frameSize - 4, frameSize - 4)
		local availX = ui.getContentRegion().x
		ui.sameLine(availX - closeBtnSz.x)
		if ui.button("X##closeOptionsTitleBar", closeBtnSz, ui.theme.buttonColors.default) then
			ui.optionsWindow:close()
		end
	end)

	ui.spacing()
	ui.separator()
	ui.spacing()

	ui.horizontalGroup(function()
		mainButton(icons.view_sidereal, lui.VIDEO, showTab=='video', function()
			showTab = 'video'
		end)

		mainButton(icons.sound, lui.SOUND, showTab=='sound', function()
			showTab = 'sound'
		end)

		mainButton(icons.language, lui.LANGUAGE, showTab=='language', function()
			showTab = 'language'
		end)

		mainButton(icons.controls, lui.CONTROLS, showTab=='controls', function()
			showTab = 'controls'
		end)
		mainButton(icons.settings, lui.GAME_OPTIONS, showTab=='game', function()
			showTab = 'game'
		end)
	end)

	-- Allow remappable L1/R1 controller tab switching in Options
	if not captureBindingWindow.isOpen then
		local okGn, gn = pcall(require, 'pigui.libs.gamepad-nav')
		if okGn and gn then
			local step = gn.consumeTabStep()
			if step ~= 0 then
				local order = { 'video', 'sound', 'language', 'controls', 'game' }
				local cur = 1
				for i, k in ipairs(order) do
					if k == showTab then cur = i; break end
				end
				showTab = order[((cur - 1 + step) % #order) + 1]
			end
		end
	end

	ui.separator()

	-- I count the separator as two item spacings
	local titleBarHeight = frameSize + ui.getItemSpacing().y * 2 + 8
	local other_height = titleBarHeight + mainButtonSize.y + optionButtonSize.y + ui.getItemSpacing().y * 4 + ui.getWindowPadding().y * 2
	ui.child("options_tab", Vector2(-1, optionsWinSize.y - other_height), function()
		optionsTabs[showTab]()
	end)

	ui.separator()
	optionTextButton(lui.OPEN_USER_FOLDER, nil, Engine.CanBrowseUserFolder, function()
		Engine.OpenBrowseUserFolder()
	end)

	ui.sameLine()
	optionTextButton(lui.CLOSE, nil, true, function()
		ui.optionsWindow:close()
		if selectedJoystick then
			Input.SaveJoystickConfig(selectedJoystick)
		end
	end)

	if Game.player then
		ui.sameLine()
		optionTextButton(lui.SAVE, nil, Game.player.flightState ~= 'HYPERSPACE', function()
			ui.saveLoadWindow.mode = "SAVE"
			ui.saveLoadWindow:open()
		end)

		ui.sameLine()
		optionTextButton(lui.END_GAME, lui.END_GAME_TOOLTIP, true, function()
			endGameConfirmWindow:open()
		end)

		local quitWidth = optionButtonSize.x
		ui.withFont(pionillium.medium, function()
			quitWidth = math.max(optionButtonSize.x, ui.calcTextSize(lui.QUIT).x + ui.theme.styles.ButtonPadding.x * 2)
		end)
		ui.sameLine(-quitWidth)
		optionTextButton(lui.QUIT, lui.QUIT_TOOLTIP, true, function()
			quitConfirmWindow:open()
		end, ui.theme.buttonColors.danger)
	end
end, function (_, drawPopupFn)
	ui.setNextWindowSize(Vector2(ui.screenWidth * 0.4, ui.screenHeight * 0.6), 'Always')
	ui.setNextWindowPosCenter('Always')
	local styleColors = {
		PopupBg = ui.theme.styleColors.panel_900 or ui.theme.colors.modalBackground,
		Border = ui.theme.styleColors.primary_500 or colors.windowFrame,
	}
	local styleVars = {
		WindowBorderSize = 1.0,
	}
	ui.withStyleColorsAndVars(styleColors, styleVars, drawPopupFn)
end)

function ui.optionsWindow:changeState()
	if not self.isOpen then
		self:open()
	else
		self:close()
	end
end

function ui.optionsWindow:open()
	ModalWindow.open(self)
	if Game.player then
		if ui.pauseMenuSavedTimeAccel == nil then
			local cur = Game.GetTimeAcceleration()
			local req = Game.GetRequestedTimeAcceleration()
			ui.pauseMenuSavedTimeAccel = (cur ~= req) and req or cur
		end
		Input.EnableBindings(false)
		Game.SetTimeAcceleration("paused")
	end
end

function ui.optionsWindow:close()
	if quitConfirmWindow.isOpen then
		quitConfirmWindow:close()
		return
	end
	if endGameConfirmWindow.isOpen then
		endGameConfirmWindow:close()
		return
	end
	if not captureBindingWindow.isOpen then
		ModalWindow.close(self)

		-- Write any changed settings to disk
		Engine.SaveSettings()
		if Game.player then
			local targetAccel = ui.pauseMenuSavedTimeAccel or "1x"
			ui.pauseMenuSavedTimeAccel = nil
			Game.SetTimeAcceleration(targetAccel)
			Input.EnableBindings(true)
		else
			Input.EnableBindings(true)
		end
	end
end

return {}
