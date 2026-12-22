// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "LuaEngine.h"

#include "EnumStrings.h"
#include "FileSystem.h"
#include "FloatComparison.h"
#include "Game.h"
#include "GameConfig.h"
#include "Intro.h"
#include "Lang.h"
#include "LuaColor.h"
#include "LuaConstants.h"
#include "LuaObject.h"
#include "LuaPiGuiInternal.h"
#include "LuaUtils.h"
#include "LuaVector.h"
#include "LuaVector2.h"
#include "Pi.h"
#include "Player.h"
#include "Random.h"
#include <SDL_video.h>
#include "WorldView.h"
#include "buildopts.h"
#include "core/OS.h"
#include "graphics/Graphics.h"
#include "pigui/PiGui.h"
#include "scenegraph/Model.h"
#include "ship/SupercruiseController.h"
#include "sound/CockpitVoice.h"
#include "sound/Sound.h"
#include "sound/SoundMusic.h"
#include "utils.h"

#include <SDL_timer.h>
/*
 * Interface: Engine
 *
 * A global table that exposes a number of non-game-specific values from the
 * game engine.
 *
 */

/*
 * Attribute: rand
 *
 * The global <Rand> object. Its stream of values will be different across
 * multiple Pioneer runs. Use this when you just need a random number and
 * don't care about the seed.
 */
static int l_engine_attr_rand(lua_State *l)
{
	LuaObject<Random>::PushToLua(&Pi::rng);
	return 1;
}

/*
 * Attribute: ticks
 *
 * Number of milliseconds since Pioneer was started. This should be used for
 * debugging purposes only (eg timing) and should never be used for game logic
 * of any kind.
 */
static int l_engine_attr_ticks(lua_State *l)
{
	lua_pushinteger(l, SDL_GetTicks());
	return 1;
}

/*
 * Attribute: time
 *
 * Number of real-time seconds since Pioneer was started. This should be used
 * for debugging or UI purposes only (eg animations), and should never be used
 * in game logic of any kind.
 */
static int l_engine_attr_time(lua_State *l)
{
	lua_pushnumber(l, Pi::GetApp()->GetTime());
	return 1;
}

/*
 * Attribute: nowTime
 *
 * Returns an arbitrary value in seconds relative to some epoch corresponding
 * to the precise time this value is accessed. This should be used only for
 * profiling and debugging purposes to calculate a duration in sub-millisecond
 * units.
 */
static int l_engine_attr_now_time(lua_State *l)
{
	lua_pushnumber(l, Profiler::Clock::ms(Profiler::Clock::getticks()) / 1000.0);
	return 1;
}

/*
 * Attribute: frameTime
 *
 * Length of the last frame in seconds. This should be used for debugging or UI
 * purposes only (e.g. animations) and should never be used in game logic of
 * any kind.
 */
static int l_engine_attr_frame_time(lua_State *l)
{
	lua_pushnumber(l, Pi::GetFrameTime());
	return 1;
}

/*
 * Attribute: pigui
 *
 * The global PiGui object. It provides an interface to ImGui functions
 */
static int l_engine_attr_pigui(lua_State *l)
{
	LuaObject<PiGui::Instance>::PushToLua(Pi::pigui);
	return 1;
}

static int l_engine_attr_is_mobile(lua_State *l)
{
#ifdef __ANDROID__
	lua_pushboolean(l, 1);
#else
	lua_pushboolean(l, 0);
#endif
	return 1;
}

static int l_engine_get_scene_resolution_scale(lua_State *l)
{
	lua_pushnumber(l, Pi::GetApp() ? Pi::GetApp()->GetSceneResolutionScale() : 1.0f);
	return 1;
}

static int l_engine_set_scene_resolution_scale(lua_State *l)
{
	const float scale = Clamp(LuaPull<float>(l, 1, 1.0f), 0.25f, 1.0f);
	if (Pi::GetApp()) {
		Pi::GetApp()->SetSceneResolutionScale(scale);
	}
	if (Pi::config) {
		Pi::config->SetFloat("SceneResolutionScale", scale);
		Pi::config->Save();
	}
	return 0;
}

/*
 * Attribute: version
 *
 * String describing the version of Pioneer
 */
static int l_engine_attr_version(lua_State *l)
{
	std::string version(PIONEER_VERSION);
	if (strlen(PIONEER_EXTRAVERSION) && version.find(PIONEER_EXTRAVERSION) == std::string::npos)
		version += " (" PIONEER_EXTRAVERSION ")";
	lua_pushlstring(l, version.c_str(), version.size());
	return 1;
}

/*
 * Function: Quit
 *
 * Exit the program. If there is a game running it ends the game first.
 *
 * > Engine.Quit()
 */
static int l_engine_quit(lua_State *l)
{
	Pi::RequestQuit();
	return 0;
}

/*
 * Method: GetVideoModeList
 *
 * Get the available video modes
 *
 * > Engine.GetVideoModeList()
 */

static int l_engine_get_video_mode_list(lua_State *l)
{
	LUA_DEBUG_START(l);

	const std::vector<Graphics::VideoMode> modes = Graphics::GetAvailableVideoModes();
	const int N = modes.size();
	lua_createtable(l, N, 0);
	for (int i = 0; i < N; ++i) {
		lua_createtable(l, 0, 2);
		lua_pushinteger(l, modes[i].width);
		lua_setfield(l, -2, "width");
		lua_pushinteger(l, modes[i].height);
		lua_setfield(l, -2, "height");

		lua_rawseti(l, -2, i + 1);
	}

	LUA_DEBUG_END(l, 1);
	return 1;
}

/*
 * Method: GetMaximumAASamples
 *
 * Get the maximum number of samples the current OpenGL context supports
 *
 * > Engine.GetMaximumAASamples()
 */

static int l_engine_get_maximum_aa_samples(lua_State *l)
{
	LUA_DEBUG_START(l);

	if (Pi::renderer != nullptr) {
		int maxSamples = Pi::renderer->GetMaximumNumberAASamples();
		lua_pushinteger(l, maxSamples);
	} else {
		lua_pushinteger(l, 0);
	}

	LUA_DEBUG_END(l, 1);
	return 1;
}

/*
 * Method: GetVideoResolution
 *
 * Get the current video resolution width and height
 *
 * > width,height = Engine.GetVideoResolution()
 */

static int l_engine_get_video_resolution(lua_State *l)
{
	lua_pushinteger(l, Pi::config->Int("ScrWidth"));
	lua_pushinteger(l, Pi::config->Int("ScrHeight"));
	return 2;
}

/*
 * Method: SetVideoResolution
 *
 * Set the current video resolution width and height
 *
 * > Engine.SetVideoResolution(width, height)
 *
 * Parameters:
 *
 *   width - the new width in pixels
 *   height - the new height in pixels
 */

static int l_engine_set_video_resolution(lua_State *l)
{
	const int width = luaL_checkinteger(l, 1);
	const int height = luaL_checkinteger(l, 2);
	Pi::config->SetInt("ScrWidth", width);
	Pi::config->SetInt("ScrHeight", height);
	if (Pi::GetApp()) {
		const int rawMode = Clamp(Pi::config->Int("StartFullscreen"), 0, 2);
		Pi::GetApp()->RequestWindowMode(static_cast<Graphics::WindowMode>(rawMode), width, height);
	}
	return 0;
}

/*
 * Method: GetWindowMode
 *
 * Return the configured window mode:
 *   0 = Windowed
 *   1 = Fullscreen
 *   2 = Fullscreen Window (Borderless)
 *
 * > mode = Engine.GetWindowMode()
 */

static int l_engine_get_window_mode(lua_State *l)
{
	const int mode = Clamp(Pi::config->Int("StartFullscreen"), 0, 2);
	lua_pushinteger(l, mode);
	return 1;
}

/*
 * Method: SetWindowMode
 *
 * Set the window display mode (0 = Windowed, 1 = Fullscreen, 2 = Fullscreen Window)
 * and apply it immediately.
 *
 * > Engine.SetWindowMode(2)
 *
 * Parameters:
 *
 *   mode - integer (0, 1, or 2)
 */

static int l_engine_set_window_mode(lua_State *l)
{
	const int mode = luaL_checkinteger(l, 1);
	if (mode < 0 || mode > 2)
		return luaL_error(l, "SetWindowMode expects 0 (Windowed), 1 (Fullscreen), or 2 (Fullscreen Window)");
	Pi::config->SetInt("StartFullscreen", mode);
	if (Pi::GetApp()) {
		Pi::GetApp()->RequestWindowMode(static_cast<Graphics::WindowMode>(mode),
			Pi::config->Int("ScrWidth"), Pi::config->Int("ScrHeight"));
	}
	return 0;
}

/*
 * Method: GetFullscreen
 *
 * Return true if fullscreen is enabled
 *
 * > fullscreen = Engine.GetFullscreen()
 */

static int l_engine_get_fullscreen(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("StartFullscreen") != 0);
	return 1;
}

/*
 * Method: SetFullscreen
 *
 * Turn fullscreen on or off
 *
 * > Engine.SetFullscreen(true)
 *
 * Parameters:
 *
 *   fullscreen - true to turn on
 */

static int l_engine_set_fullscreen(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetFullscreen takes one boolean argument");
	const bool fullscreen = lua_toboolean(l, 1);
	Pi::config->SetInt("StartFullscreen", (fullscreen ? 1 : 0));
	if (Pi::GetApp()) {
		Pi::GetApp()->RequestWindowMode(fullscreen ? Graphics::WINDOW_MODE_FULLSCREEN : Graphics::WINDOW_MODE_WINDOWED,
			Pi::config->Int("ScrWidth"), Pi::config->Int("ScrHeight"));
	}
	return 0;
}

/*
 * Method: SetShowDebugInfo
 *
 * Show, hide, or toggle the debug information window
 *
 * > Engine.SetShowDebugInfo(true)
 * > // toggle
 * > Engine.SetShowDebugInfo()
 *
 * Parameters:
 *
 *   enabled - true to show, false to hide. If not present, toggles the state instead
 */
static int l_engine_set_show_debug_info(lua_State *l)
{
	if (lua_gettop(l) < 1) {
		Pi::ToggleShowDebugInfo();
	} else {
		const bool enabled = lua_toboolean(l, 1);
		Pi::SetShowDebugInfo(enabled);
	}
	return 0;
}

static int l_engine_get_enum_value(lua_State *l)
{
	auto enum_name = LuaPull<const char *>(l, 1);
	auto enum_tag = LuaPull<const char *>(l, 2);
	LuaPush<int>(l, EnumStrings::GetValue(enum_name, enum_tag));
	return 1;
}

static int l_engine_settings_get_bool(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SettingsGetBool takes one string argument");
	const char *name = lua_tostring(l, 1);
	lua_pushboolean(l, Pi::config->Int(name) != 0);
	return 1;
}
static int l_engine_settings_get_int(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SettingsGetInt takes one string argument");
	const char *name = lua_tostring(l, 1);
	lua_pushinteger(l, Pi::config->Int(name));
	return 1;
}
static int l_engine_settings_get_number(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SettingsGetNumber takes one string argument");
	const char *name = lua_tostring(l, 1);
	lua_pushnumber(l, Pi::config->Float(name));
	return 1;
}
static int l_engine_settings_get_string(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SettingsGetString takes one string argument");
	const char *name = lua_tostring(l, 1);
	lua_pushstring(l, Pi::config->String(name).c_str());
	return 1;
}
static int l_engine_settings_set_bool(lua_State *l)
{
	if (lua_isnone(l, 2))
		return luaL_error(l, "SettingsSetBool takes one string and one boolean argument");
	const char *name = lua_tostring(l, 1);
	bool value = lua_toboolean(l, 2);
	Pi::config->SetInt(name, value? 1 : 0);
	return 0;
}
static int l_engine_settings_set_int(lua_State *l)
{
	if (lua_isnone(l, 2))
		return luaL_error(l, "SettingsSetInt takes one string and one integer argument");
	const char *name = lua_tostring(l, 1);
	int value = lua_tointeger(l, 2);
	Pi::config->SetInt(name, value);
	return 0;
}
static int l_engine_settings_set_number(lua_State *l)
{
	if (lua_isnone(l, 2))
		return luaL_error(l, "SettingsSetNumber takes one string and one number argument");
	const char *name = lua_tostring(l, 1);
	float value = lua_tonumber(l, 2);
	Pi::config->SetFloat(name, value);
	return 0;
}
static int l_engine_settings_set_string(lua_State *l)
{
	if (lua_isnone(l, 2))
		return luaL_error(l, "SettingsSetString takes two string arguments");
	const char *name = lua_tostring(l, 1);
	const char *value = lua_tostring(l, 2);
	Pi::config->SetString(name, value);
	return 0;
}

static int l_engine_save_settings(lua_State *l)
{
	if (Pi::config->HasUnsavedChanges())
		Pi::config->Save();
	return 0;
}

static int l_engine_get_disable_screenshot_info(lua_State *l)
{
	LuaPush<bool>(l, Pi::config->Int("DisableScreenshotInfo") != 0);
	return 1;
}

static int l_engine_set_disable_screenshot_info(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetDisableScreenshotInfo takes one boolean argument");
	const bool disable = LuaPull<bool>(l, 1);
	Pi::config->SetInt("DisableScreenshotInfo", (disable ? 1 : 0));
	return 0;
}
static int l_engine_get_vsync_enabled(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("VSync") != 0);
	return 1;
}

static int l_engine_set_vsync_enabled(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetVSyncEnabled takes one boolean argument");

	const bool vsync = lua_toboolean(l, 1);
	Pi::config->SetInt("VSync", (vsync ? 1 : 0));

	Pi::renderer->SetVSyncEnabled(vsync);
	return 0;
}

static int l_engine_get_texture_compression_enabled(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("UseTextureCompression") != 0);
	return 1;
}

static int l_engine_set_texture_compression_enabled(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetTextureCompressionEnabled takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("UseTextureCompression", (enabled ? 1 : 0));
	return 0;
}

static int l_engine_get_multisampling(lua_State *l)
{
	lua_pushinteger(l, Pi::config->Int("AntiAliasingMode"));
	return 1;
}

static int l_engine_set_multisampling(lua_State *l)
{
	const int samples = luaL_checkinteger(l, 1);
	Pi::config->SetInt("AntiAliasingMode", samples);
	return 0;
}

static int l_engine_get_planet_detail_level(lua_State *l)
{
	lua_pushstring(l, EnumStrings::GetString("DetailLevel", Pi::detail.planets));
	return 1;
}

static int l_engine_set_planet_detail_level(lua_State *l)
{
	const int level = Clamp(LuaConstants::GetConstantFromArg(l, "DetailLevel", 1), 0, 4); // limit the values to the valid range
	if (level != Pi::detail.planets) {
		Pi::detail.planets = level;
		Pi::config->SetInt("DetailPlanets", level);
		Pi::OnChangeDetailLevel();
	}
	return 0;
}

static int l_engine_get_city_detail_level(lua_State *l)
{
	lua_pushstring(l, EnumStrings::GetString("DetailLevel", Pi::detail.cities));
	return 1;
}

static int l_engine_set_city_detail_level(lua_State *l)
{
	const int level = Clamp(LuaConstants::GetConstantFromArg(l, "DetailLevel", 1), 0, 4); // limit the values to the valid range
	if (level != Pi::detail.cities) {
		Pi::detail.cities = level;
		Pi::config->SetInt("DetailCities", level);
		Pi::OnChangeDetailLevel();
	}
	return 0;
}

static int l_engine_get_display_nav_tunnels(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("DisplayNavTunnel") != 0);
	return 1;
}

static int l_engine_set_display_nav_tunnels(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetDisplayNavTunnels takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("DisplayNavTunnel", (enabled ? 1 : 0));
	return 0;
}

static int l_engine_get_display_speed_lines(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("SpeedLines") != 0);
	return 1;
}

static int l_engine_set_display_speed_lines(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetDisplaySpeedLines takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("SpeedLines", (enabled ? 1 : 0));
	Pi::SetSpeedLinesDisplayed(enabled);
	return 0;
}

static int l_engine_get_cockpit_enabled(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("EnableCockpit") != 0);
	return 1;
}

static int l_engine_set_cockpit_enabled(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetCockpitEnabled takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("EnableCockpit", (enabled ? 1 : 0));
	if (Pi::player) {
		Pi::player->InitCockpit();
		if (enabled) Pi::player->OnCockpitActivated();
	}
	return 0;
}

static int l_engine_get_aniso_enabled(lua_State *l)
{
	lua_pushinteger(l, Pi::config->Int("UseAnisotropicFiltering"));
	return 1;
}

static int l_engine_set_aniso_enabled(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetAnisoFiltering takes one argument");
	int level = 0;
	if (lua_isboolean(l, 1))
		level = lua_toboolean(l, 1) ? 16 : 0;
	else
		level = lua_tointeger(l, 1);
	Pi::config->SetInt("UseAnisotropicFiltering", level);
	return 0;
}

static int l_engine_get_max_fps(lua_State *l)
{
	lua_pushinteger(l, Pi::config->Int("MaxFPS", 0));
	return 1;
}

static int l_engine_set_max_fps(lua_State *l)
{
	const int fps = luaL_checkinteger(l, 1);
	Pi::config->SetInt("MaxFPS", std::max(0, fps));
	if (Pi::GetApp())
		Pi::GetApp()->SetTargetFrameRate(std::max(0, fps));
	return 0;
}

static int l_engine_get_fov(lua_State *l)
{
	lua_pushnumber(l, Pi::config->Float("FOVVertical"));
	return 1;
}

static int l_engine_set_fov(lua_State *l)
{
	const float fov = Clamp(float(luaL_checknumber(l, 1)), 45.0f, 110.0f);
	Pi::config->SetFloat("FOVVertical", fov);
	if (Pi::game && Pi::game->GetWorldView()) {
		Pi::game->GetWorldView()->UpdateFov(fov);
	}
	return 0;
}

static int l_engine_get_volumetric_rings(lua_State *l)
{
	lua_pushinteger(l, Pi::config->Int("VolumetricRings", 3));
	return 1;
}

static int l_engine_set_volumetric_rings(lua_State *l)
{
	const int level = Clamp(int(luaL_checkinteger(l, 1)), 0, 4);
	Pi::config->SetInt("VolumetricRings", level);
	return 0;
}

static int l_engine_get_orrery_belt_style(lua_State *l)
{
	lua_pushinteger(l, Clamp(Pi::config->Int("OrreryBeltStyle", 0), 0, 4));
	return 1;
}

static int l_engine_set_orrery_belt_style(lua_State *l)
{
	const int style = Clamp(int(luaL_checkinteger(l, 1)), 0, 4);
	Pi::config->SetInt("OrreryBeltStyle", style);
	return 0;
}

static int l_engine_get_water_quality(lua_State *l)
{
	lua_pushinteger(l, Clamp(Pi::config->Int("WaterQuality", 2), 0, 3));
	return 1;
}

static int l_engine_set_water_quality(lua_State *l)
{
	const int level = Clamp(int(luaL_checkinteger(l, 1)), 0, 3);
	Pi::config->SetInt("WaterQuality", level);
	return 0;
}

static int l_engine_get_ice_quality(lua_State *l)
{
	lua_pushinteger(l, Clamp(Pi::config->Int("IceQuality", 3), 0, 4));
	return 1;
}

static int l_engine_set_ice_quality(lua_State *l)
{
	const int level = Clamp(int(luaL_checkinteger(l, 1)), 0, 4);
	Pi::config->SetInt("IceQuality", level);
	return 0;
}

static int l_engine_get_atmosphere_quality(lua_State *l)
{
	lua_pushinteger(l, Clamp(Pi::config->Int("AtmosphereQuality", 3), 0, 4));
	return 1;
}

static int l_engine_set_atmosphere_quality(lua_State *l)
{
	const int level = Clamp(int(luaL_checkinteger(l, 1)), 0, 4);
	Pi::config->SetInt("AtmosphereQuality", level);
	return 0;
}

static int l_engine_get_surface_scatter_quality(lua_State *l)
{
	lua_pushinteger(l, Clamp(Pi::config->Int("SurfaceScatterQuality", 3), 0, 4));
	return 1;
}

static int l_engine_set_surface_scatter_quality(lua_State *l)
{
	const int level = Clamp(int(luaL_checkinteger(l, 1)), 0, 4);
	Pi::config->SetInt("SurfaceScatterQuality", level);
	return 0;
}

static int l_engine_get_surface_scatter_amount(lua_State *l)
{
	lua_pushinteger(l, Clamp(Pi::config->Int("SurfaceScatterAmount", 2), 0, 4));
	return 1;
}

static int l_engine_set_surface_scatter_amount(lua_State *l)
{
	const int level = Clamp(int(luaL_checkinteger(l, 1)), 0, 4);
	Pi::config->SetInt("SurfaceScatterAmount", level);
	return 0;
}

static int l_engine_get_weather_effects_quality(lua_State *l)
{
	lua_pushinteger(l, Clamp(Pi::config->Int("WeatherEffectsQuality", 3), 0, 4));
	return 1;
}

static int l_engine_set_weather_effects_quality(lua_State *l)
{
	const int level = Clamp(int(luaL_checkinteger(l, 1)), 0, 4);
	Pi::config->SetInt("WeatherEffectsQuality", level);
	return 0;
}

static int l_engine_get_enhanced_graphics(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("EnhancedGraphics", 1) != 0);
	return 1;
}

static int l_engine_set_enhanced_graphics(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetEnhancedGraphics takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("EnhancedGraphics", enabled ? 1 : 0);
	if (Pi::renderer)
		Pi::renderer->SetEnhancedGraphics(enabled);
	return 0;
}

static int l_engine_get_hdr_auto_exposure(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("HdrAutoExposure", 1) != 0);
	return 1;
}

static int l_engine_set_hdr_auto_exposure(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetHdrAutoExposure takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("HdrAutoExposure", enabled ? 1 : 0);
	if (Pi::renderer) {
		Pi::renderer->SetHdrAutoExposure(enabled);
		if (!enabled)
			Pi::renderer->SetSceneExposure(1.0f);
	}
	return 0;
}

static int l_engine_get_star_white_balance(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("StarWhiteBalance", 1) != 0);
	return 1;
}

static int l_engine_set_star_white_balance(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetStarWhiteBalance takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("StarWhiteBalance", enabled ? 1 : 0);
	if (Pi::renderer)
		Pi::renderer->SetStarWhiteBalance(enabled);
	return 0;
}

static int l_engine_get_autosave_enabled(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("EnableAutosave") != 0);
	return 1;
}

static int l_engine_set_autosave_enabled(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetAutosaveEnabled takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("EnableAutosave", (enabled ? 1 : 0));
	return 0;
}
static int l_engine_get_reset_view_on_hyperspace_exit(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("ResetViewOnHyperspaceExit") != 0);
	return 1;
}

static int l_engine_set_reset_view_on_hyperspace_exit(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetResetViewOnHyperspaceExit takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("ResetViewOnHyperspaceExit", (enabled ? 1 : 0));
	return 0;
}

static int l_engine_get_headtracking_enabled(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("EnableHeadtracking", 0) != 0);
	return 1;
}

static int l_engine_set_headtracking_enabled(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetHeadtrackingEnabled takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("EnableHeadtracking", (enabled ? 1 : 0));
	Pi::config->Save();
	return 0;
}

static int l_engine_get_blackbox_enabled(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("EnableBlackBox", 0) != 0);
	return 1;
}

static int l_engine_set_blackbox_enabled(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetBlackBoxEnabled takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("EnableBlackBox", (enabled ? 1 : 0));
	Pi::config->Save();
	return 0;
}

static int l_engine_get_display_hud_trails(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("HudTrails") != 0);
	return 1;
}

static int l_engine_set_display_hud_trails(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetDisplayHudTrails takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("HudTrails", (enabled ? 1 : 0));
	Pi::SetHudTrailsDisplayed(enabled);
	return 0;
}

static int l_engine_set_amount_stars(lua_State *l)
{
	const float amount = Clamp(luaL_checknumber(l, 1), 0.0, 1.0);
	Pi::config->SetFloat("AmountOfBackgroundStars", amount);
	Pi::SetAmountBackgroundStars(amount);
	return 0;
}

static int l_engine_get_amount_stars(lua_State *l)
{
	lua_pushnumber(l, Pi::config->Float("AmountOfBackgroundStars"));
	return 1;
}

static int l_engine_set_star_field_star_size_factor(lua_State *l)
{
	const float amount = Clamp(luaL_checknumber(l, 1), 0.0, 1.0);
	Pi::config->SetFloat("StarFieldStarSizeFactor", amount);
	Pi::SetStarFieldStarSizeFactor(amount);
	return 0;
}

static int l_engine_get_star_field_star_size_factor(lua_State *l)
{
	lua_pushnumber(l, Pi::config->Float("StarFieldStarSizeFactor"));
	return 1;
}

static int l_engine_get_skybox_filler_stars(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("SkyboxFillerStars", 1) != 0);
	return 1;
}

static int l_engine_set_skybox_filler_stars(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetSkyboxFillerStars takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("SkyboxFillerStars", enabled ? 1 : 0);
	Pi::SetSkyboxFillerStarsEnabled(enabled);
	return 0;
}

static int l_engine_get_procedural_milky_way(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("ProceduralMilkyWay", 1) != 0);
	return 1;
}

static int l_engine_set_procedural_milky_way(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetProceduralMilkyWay takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("ProceduralMilkyWay", enabled ? 1 : 0);
	Pi::SetProceduralMilkyWayEnabled(enabled);
	return 0;
}

static int l_engine_get_available_sound_backends(lua_State *l)
{
	const std::vector<std::string_view> backends = Sound::GetAvailableBackends();
	lua_newtable(l);
	int idx = 1;
	for (std::string_view backend : backends)
	{
		lua_pushlstring(l, backend.data(), backend.size());
		lua_rawseti(l, -2, idx++);
	}
	return 1;
}

static int l_engine_get_sound_backend(lua_State *l)
{
	std::string_view backend = Sound::GetBackend();
	lua_pushlstring(l, backend.data(), backend.size());
	return 1;
}

static int l_engine_set_sound_backend(lua_State *l)
{
	const std::string backend = luaL_checkstring(l, 1);
	Sound::Init(backend);
	Pi::GetMusicPlayer().PlayAgain();
	Pi::config->SetString("AudioBackend", backend);
	return 0;
}

static void set_master_volume(const bool muted, const float volume)
{
	Sound::Pause(muted || is_zero_exact(volume));
	Sound::SetMasterVolume(volume);
	Pi::config->SetFloat("MasterVolume", volume);
	Pi::config->SetInt("MasterMuted", muted ? 1 : 0);
}

static void set_effects_volume(const bool muted, const float volume)
{
	Sound::SetSfxVolume(muted ? 0.0f : volume);
	Pi::config->SetFloat("SfxVolume", volume);
	Pi::config->SetInt("SfxMuted", muted ? 1 : 0);
}

static void set_music_volume(const bool muted, const float volume)
{
	Pi::GetMusicPlayer().SetEnabled(!(muted || is_zero_exact(volume)));
	Pi::GetMusicPlayer().SetVolume(volume);
	Pi::config->SetFloat("MusicVolume", volume);
	Pi::config->SetInt("MusicMuted", muted ? 1 : 0);
}

static int l_engine_get_master_muted(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("MasterMuted") != 0);
	return 1;
}

static int l_engine_set_master_muted(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetMasterMuted takes one boolean argument");
	const bool muted = lua_toboolean(l, 1);
	set_master_volume(muted, Sound::GetMasterVolume());
	return 0;
}

static int l_engine_get_master_volume(lua_State *l)
{
	lua_pushnumber(l, Pi::config->Float("MasterVolume"));
	return 1;
}

static int l_engine_set_master_volume(lua_State *l)
{
	const float volume = Clamp(luaL_checknumber(l, 1), 0.0, 1.0);
	set_master_volume(Pi::config->Int("MasterMuted") != 0, volume);
	return 0;
}

static int l_engine_get_effects_muted(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("SfxMuted") != 0);
	return 1;
}

static int l_engine_set_effects_muted(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetEffectsMuted takes one boolean argument");
	const bool muted = lua_toboolean(l, 1);
	set_effects_volume(muted, Pi::config->Float("SfxVolume"));
	return 0;
}

static int l_engine_get_effects_volume(lua_State *l)
{
	lua_pushnumber(l, Pi::config->Float("SfxVolume"));
	return 1;
}

static int l_engine_set_effects_volume(lua_State *l)
{
	const float volume = Clamp(luaL_checknumber(l, 1), 0.0, 1.0);
	set_effects_volume(Pi::config->Int("SfxMuted") != 0, volume);
	return 0;
}

static int l_engine_get_music_muted(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("MusicMuted") != 0);
	return 1;
}

static int l_engine_set_music_muted(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetMusicMuted takes one boolean argument");
	const bool muted = lua_toboolean(l, 1);
	set_music_volume(muted, Pi::config->Float("MusicVolume"));
	return 0;
}

static int l_engine_get_music_volume(lua_State *l)
{
	lua_pushnumber(l, Pi::config->Float("MusicVolume"));
	return 1;
}

static int l_engine_set_music_volume(lua_State *l)
{
	const float volume = Clamp(luaL_checknumber(l, 1), 0.0, 1.0);
	set_music_volume(Pi::config->Int("MusicMuted") != 0, volume);
	return 0;
}

static int l_engine_is_binaural_supported(lua_State *l)
{
	lua_pushboolean(l, Sound::IsBinauralSupported());
	return 1;
}

static int l_engine_get_binaural_rendering(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("BinauralRendering"));
	return 1;
}

static int l_engine_set_binaural_rendering(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetBinauralRendering takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Sound::EnableBinaural(enabled);
	Pi::config->SetInt("BinauralRendering", enabled ? 1 : 0);
	return 0;
}

static int l_engine_get_vacuum_acoustics(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("VacuumAcoustics", 1) != 0);
	return 1;
}

static int l_engine_set_vacuum_acoustics(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetVacuumAcoustics takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("VacuumAcoustics", enabled ? 1 : 0);
	return 0;
}

static int l_engine_get_cockpit_voice_enabled(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("CockpitVoiceEnabled", 1) != 0);
	return 1;
}

static int l_engine_set_cockpit_voice_enabled(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetCockpitVoiceEnabled takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("CockpitVoiceEnabled", enabled ? 1 : 0);
	if (!enabled)
		Sound::CockpitVoice::Clear();
	return 0;
}

static int l_engine_get_cockpit_voice_volume(lua_State *l)
{
	lua_pushnumber(l, Clamp(Pi::config->Float("CockpitVoiceVolume", 0.85f), 0.0f, 1.0f));
	return 1;
}

static int l_engine_set_cockpit_voice_volume(lua_State *l)
{
	const float vol = Clamp(float(luaL_checknumber(l, 1)), 0.0f, 1.0f);
	Pi::config->SetFloat("CockpitVoiceVolume", vol);
	return 0;
}

static int l_engine_get_cockpit_voice_pack(lua_State *l)
{
	const std::string pack = Pi::config->String("CockpitVoicePack", "aria");
	lua_pushlstring(l, pack.c_str(), pack.size());
	return 1;
}

static int l_engine_set_cockpit_voice_pack(lua_State *l)
{
	const char *pack = luaL_checkstring(l, 1);
	Pi::config->SetString("CockpitVoicePack", pack);
	return 0;
}

static int l_engine_play_cockpit_voice(lua_State *l)
{
	const char *eventId = luaL_checkstring(l, 1);
	const int prioInt = Clamp(int(luaL_optinteger(l, 2, 1)), 0, 3);
	const float cooldown = float(luaL_optnumber(l, 3, 6.0));
	Sound::CockpitVoice::Enqueue(eventId, static_cast<Sound::CockpitVoice::Priority>(prioInt), cooldown);
	return 0;
}

static int l_engine_get_gpu_jobs_enabled(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("EnableGPUJobs") != 0);
	return 1;
}

static int l_engine_set_gpu_jobs_enabled(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "SetGpuJobsEnabled takes one boolean argument");
	const bool enabled = lua_toboolean(l, 1);
	Pi::config->SetInt("EnableGPUJobs", (enabled ? 1 : 0));
	return 0;
}

static int l_engine_get_realistic_scattering(lua_State *l)
{
	lua_pushinteger(l, Pi::config->Int("RealisticScattering"));
	return 1;
}

static int l_engine_set_realistic_scattering(lua_State *l)
{
	const int scattering = luaL_checkinteger(l, 1);
	if (scattering != Pi::config->Int("RealisticScattering")) {
		Pi::config->SetInt("RealisticScattering", scattering);
		Pi::OnChangeDetailLevel();
	}
	return 0;
}

static int l_engine_is_intro_zooming(lua_State *l)
{
	if (Pi::intro) {
		LuaPush(l, Pi::intro->isZooming());
		return 1;
	} else {
		LuaPush(l, false);
		return 1;
	}
}

static int l_engine_get_intro_current_model_name(lua_State *l)
{
	if (Pi::intro) {
		SceneGraph::Model *m = Pi::intro->getCurrentModel();
		if (m) {
			LuaPush(l, m->GetName());
			return 1;
		} else {
			lua_pushnil(l);
			return 1;
		}
	} else {
		lua_pushnil(l);
		return 1;
	}
}

/*
 * Method: WorldSpaceToShipSpace
 *
 * Convert a direction Vector from world space to screen space
 *
 * > screen_space = Engine.WorldSpaceToShipSpace(world_space)
 *
 * Parameters:
 *
 *   camera_space - a Vector in camera space
 */

static int l_engine_world_space_to_ship_space(lua_State *l)
{
	vector3d vec = LuaPull<vector3d>(l, 1);
	auto res = vec * Pi::game->GetPlayer()->GetOrient();

	LuaPush<vector3d>(l, res);
	return 1;
}

/*
 * Method: ShipSpaceToScreenSpace
 *
 * Convert a direction Vector from ship space to screen space
 *
 * > screen_space = Engine.ShipSpaceToScreenSpace(ship_space)
 *
 * Parameters:
 *
 *   ship_space - a Vector in ship space
 */

static int l_engine_ship_space_to_screen_space(lua_State *l)
{
	vector3d pos = LuaPull<vector3d>(l, 1);
	vector3d cam = Pi::game->GetWorldView()->WorldDirToScreenSpace(Pi::player->GetInterpOrient() * pos);
	LuaPush<vector3d>(l, cam);
	return 1;
}

/*
 * Method: CameraSpaceToScreenSpace
 *
 * Convert a direction Vector from camera space to screen space
 *
 * > screen_space = Engine.CameraSpaceToScreenSpace(camera_space)
 *
 * Parameters:
 *
 *   camera_space - a Vector in camera space
 */

static int l_engine_camera_space_to_screen_space(lua_State *l)
{
	vector3d pos = LuaPull<vector3d>(l, 1);
	vector3d cam = Pi::game->GetWorldView()->CameraSpaceToScreenSpace(pos);
	LuaPush(l, cam);
	return 1;
}

/*
 * Method: ProjectRelPosition
 *
 * Project a player-relative position onto the screen
 *
 * > visible, position, direction = Engine.ProjectRelativePosition(rel_space)
 *
 * Parameters:
 *
 *   rel_space - a position Vector in player-relative space
 *               (e.g. `body:GetPositionRelTo(player)`)*
 */

static int l_engine_project_rel_position(lua_State *l)
{
	vector3d pos = LuaPull<vector3d>(l, 1);

	pos = Pi::game->GetWorldView()->WorldSpaceToScreenSpace(pos + Pi::player->GetInterpPosition());
	return PiGui::pushOnScreenPositionDirection(l, pos);
}

/*
 * Method: ProjectRelDirection
 *
 * Project a direction relative to the player ship onto the screen
 *
 * > visible, position, direction = Engine.ProjectRelativeDirection(rel_space)
 *
 * Parameters:
 *
 *   rel_space - a direction Vector in player-relative space
 *               (e.g. `body:GetVelocityRelTo(player)`)
 */

static int l_engine_project_rel_direction(lua_State *l)
{
	vector3d pos = LuaPull<vector3d>(l, 1);

	pos = Pi::game->GetWorldView()->WorldDirToScreenSpace(pos.NormalizedSafe());
	return PiGui::pushOnScreenPositionDirection(l, pos);
}

/*
 * Function: GetBodyProjectedScreenPosition
 *
 * Get the body's position projected to screen space as a Vector
 *
 * > Engine.GetBodyProjectedScreenPosition(body)
 *
 * Parameters:
 *   body - a <Body> to project onto the screen.
 *
 * Returns:
 *   onscreen - a boolean indicating if the body's position is visible.
 *   position - the screen-space position of the body if onscreen.
 *   direction - the screen-space direction from the center of the screen
 *               to the body if offscreen.
 */

static int l_engine_get_projected_screen_position(lua_State *l)
{
	Body *b = LuaObject<Body>::CheckFromLua(1);
	vector3d p = Pi::game->GetWorldView()->WorldSpaceToScreenSpace(b);
	return PiGui::pushOnScreenPositionDirection(l, p);
}

/*
 * Function: GetTargetIndicatorScreenPosition
 *
 * Get a body's nav-target indicator override projected to screen space as a Vector
 *
 * > Engine.GetTargetIndicatorScreenPosition(body)
 *
 * Parameters:
 *   body - a <Body> to project onto the screen.
 *
 * Returns:
 *   onscreen - a boolean indicating if the body's position is visible.
 *   position - the screen-space position of the body if onscreen.
 *   direction - the screen-space direction from the center of the screen
 *               to the body if offscreen.
 */

static int l_engine_get_target_indicator_screen_position(lua_State *l)
{
	Body *b = LuaObject<Body>::CheckFromLua(1);
	vector3d p = Pi::game->GetWorldView()->GetTargetIndicatorScreenPosition(b);
	return PiGui::pushOnScreenPositionDirection(l, p);
}

static int l_engine_get_confirm_quit(lua_State *l)
{
	lua_pushboolean(l, Pi::config->Int("ConfirmQuit") != 0);
	return 1;
}

static int l_engine_set_confirm_quit(lua_State *l)
{
	if (lua_isnone(l, 1))
		return luaL_error(l, "ConfirmQuit takes one boolean argument");
	const bool confirm = lua_toboolean(l, 1);
	Pi::config->SetInt("ConfirmQuit", (confirm ? 1 : 0));
	return 0;
}

static int l_engine_get_model(lua_State *l)
{
	const std::string name(luaL_checkstring(l, 1));
	SceneGraph::Model *model = Pi::FindModel(name);
	LuaObject<SceneGraph::Model>::PushToLua(model);
	return 1;
}

static int l_engine_request_profile_frame(lua_State *l)
{
	if (lua_gettop(l) > 0) {
		Pi::GetApp()->RequestProfileFrame(luaL_checkstring(l, 1));
	} else {
		Pi::GetApp()->RequestProfileFrame();
	}

	return 0;
}

static int l_get_can_browse_user_folders(lua_State *l)
{
	lua_pushboolean(l, OS::SupportsFolderBrowser());
	return 1;
}

static int l_browse_user_folders(lua_State *l)
{
	OS::OpenUserFolderBrowser();
	return 0;
}

static int l_engine_get_debug_show_all_ships(lua_State *l)
{
	lua_pushboolean(l, SupercruiseController::GetDebugShowAllShips());
	return 1;
}

static int l_engine_set_debug_show_all_ships(lua_State *l)
{
	SupercruiseController::SetDebugShowAllShips(lua_toboolean(l, 1) != 0);
	return 0;
}

void LuaEngine::Register()
{
	lua_State *l = Lua::manager->GetLuaState();

	LUA_DEBUG_START(l);

	static const luaL_Reg l_methods[] = {
		{ "Quit", l_engine_quit },

		{ "SetShowDebugInfo", l_engine_set_show_debug_info },
		{ "GetDebugShowAllShips", l_engine_get_debug_show_all_ships },
		{ "SetDebugShowAllShips", l_engine_set_debug_show_all_ships },

		{ "SettingsGetBool", l_engine_settings_get_bool },
		{ "SettingsGetInt", l_engine_settings_get_int },
		{ "SettingsGetFloat", l_engine_settings_get_number },
		{ "SettingsGetString", l_engine_settings_get_string },
		{ "SettingsSetBool", l_engine_settings_set_bool },
		{ "SettingsSetInt", l_engine_settings_set_int },
		{ "SettingsSetFloat", l_engine_settings_set_number },
		{ "SettingsSetString", l_engine_settings_set_string },

		{ "SaveSettings", l_engine_save_settings },

		{ "GetVideoModeList", l_engine_get_video_mode_list },
		{ "GetMaximumAASamples", l_engine_get_maximum_aa_samples },
		{ "GetVideoResolution", l_engine_get_video_resolution },
		{ "SetVideoResolution", l_engine_set_video_resolution },
		{ "GetWindowMode", l_engine_get_window_mode },
		{ "SetWindowMode", l_engine_set_window_mode },
		{ "GetFullscreen", l_engine_get_fullscreen },
		{ "SetFullscreen", l_engine_set_fullscreen },
		{ "GetDisableScreenshotInfo", l_engine_get_disable_screenshot_info },
		{ "SetDisableScreenshotInfo", l_engine_set_disable_screenshot_info },
		{ "GetVSyncEnabled", l_engine_get_vsync_enabled },
		{ "SetVSyncEnabled", l_engine_set_vsync_enabled },
		{ "GetTextureCompressionEnabled", l_engine_get_texture_compression_enabled },
		{ "SetTextureCompressionEnabled", l_engine_set_texture_compression_enabled },
		{ "GetMultisampling", l_engine_get_multisampling },
		{ "SetMultisampling", l_engine_set_multisampling },

		{ "GetGpuJobsEnabled", l_engine_get_gpu_jobs_enabled },
		{ "SetGpuJobsEnabled", l_engine_set_gpu_jobs_enabled },

		{ "GetRealisticScattering", l_engine_get_realistic_scattering },
		{ "SetRealisticScattering", l_engine_set_realistic_scattering },

		{ "GetPlanetDetailLevel", l_engine_get_planet_detail_level },
		{ "SetPlanetDetailLevel", l_engine_set_planet_detail_level },
		{ "GetCityDetailLevel", l_engine_get_city_detail_level },
		{ "SetCityDetailLevel", l_engine_set_city_detail_level },

		{ "GetDisplayNavTunnels", l_engine_get_display_nav_tunnels },
		{ "SetDisplayNavTunnels", l_engine_set_display_nav_tunnels },

		{ "GetDisplaySpeedLines", l_engine_get_display_speed_lines },
		{ "SetDisplaySpeedLines", l_engine_set_display_speed_lines },

		{ "GetCockpitEnabled", l_engine_get_cockpit_enabled },
		{ "SetCockpitEnabled", l_engine_set_cockpit_enabled },

		{ "GetMaxFPS", l_engine_get_max_fps },
		{ "SetMaxFPS", l_engine_set_max_fps },
		{ "GetSceneResolutionScale", l_engine_get_scene_resolution_scale },
		{ "SetSceneResolutionScale", l_engine_set_scene_resolution_scale },
		{ "GetFOV", l_engine_get_fov },
		{ "SetFOV", l_engine_set_fov },
		{ "GetVolumetricRings", l_engine_get_volumetric_rings },
		{ "SetVolumetricRings", l_engine_set_volumetric_rings },
		{ "GetOrreryBeltStyle", l_engine_get_orrery_belt_style },
		{ "SetOrreryBeltStyle", l_engine_set_orrery_belt_style },
		{ "GetWaterQuality", l_engine_get_water_quality },
		{ "SetWaterQuality", l_engine_set_water_quality },
		{ "GetIceQuality", l_engine_get_ice_quality },
		{ "SetIceQuality", l_engine_set_ice_quality },
		{ "GetAtmosphereQuality", l_engine_get_atmosphere_quality },
		{ "SetAtmosphereQuality", l_engine_set_atmosphere_quality },
		{ "GetSurfaceScatterQuality", l_engine_get_surface_scatter_quality },
		{ "SetSurfaceScatterQuality", l_engine_set_surface_scatter_quality },
		{ "GetSurfaceScatterAmount", l_engine_get_surface_scatter_amount },
		{ "SetSurfaceScatterAmount", l_engine_set_surface_scatter_amount },
		{ "GetWeatherEffectsQuality", l_engine_get_weather_effects_quality },
		{ "SetWeatherEffectsQuality", l_engine_set_weather_effects_quality },
		{ "GetEnhancedGraphics", l_engine_get_enhanced_graphics },
		{ "SetEnhancedGraphics", l_engine_set_enhanced_graphics },
		{ "GetHdrAutoExposure", l_engine_get_hdr_auto_exposure },
		{ "SetHdrAutoExposure", l_engine_set_hdr_auto_exposure },
		{ "GetStarWhiteBalance", l_engine_get_star_white_balance },
		{ "SetStarWhiteBalance", l_engine_set_star_white_balance },

		{ "GetAnisoFiltering", l_engine_get_aniso_enabled },
		{ "SetAnisoFiltering", l_engine_set_aniso_enabled },

		{ "GetAutosaveEnabled", l_engine_get_autosave_enabled },
		{ "SetAutosaveEnabled", l_engine_set_autosave_enabled },

		{ "GetResetViewOnHyperspaceExit", l_engine_get_reset_view_on_hyperspace_exit },
		{ "SetResetViewOnHyperspaceExit", l_engine_set_reset_view_on_hyperspace_exit },

		{ "GetHeadtrackingEnabled", l_engine_get_headtracking_enabled },
		{ "SetHeadtrackingEnabled", l_engine_set_headtracking_enabled },

		{ "GetBlackBoxEnabled", l_engine_get_blackbox_enabled },
		{ "SetBlackBoxEnabled", l_engine_set_blackbox_enabled },

		{ "GetDisplayHudTrails", l_engine_get_display_hud_trails },
		{ "SetDisplayHudTrails", l_engine_set_display_hud_trails },

		{ "GetConfirmQuit", l_engine_get_confirm_quit },
		{ "SetConfirmQuit", l_engine_set_confirm_quit },

		{ "SetAmountStars", l_engine_set_amount_stars },
		{ "GetAmountStars", l_engine_get_amount_stars },
		{ "SetStarFieldStarSizeFactor", l_engine_set_star_field_star_size_factor },
		{ "GetStarFieldStarSizeFactor", l_engine_get_star_field_star_size_factor },
		{ "GetSkyboxFillerStars", l_engine_get_skybox_filler_stars },
		{ "SetSkyboxFillerStars", l_engine_set_skybox_filler_stars },
		{ "GetProceduralMilkyWay", l_engine_get_procedural_milky_way },
		{ "SetProceduralMilkyWay", l_engine_set_procedural_milky_way },

		{ "GetAvailableSoundBackends", l_engine_get_available_sound_backends },
		{ "GetSoundBackend", l_engine_get_sound_backend },
		{ "SetSoundBackend", l_engine_set_sound_backend },
		{ "GetMasterMuted", l_engine_get_master_muted },
		{ "SetMasterMuted", l_engine_set_master_muted },
		{ "GetMasterVolume", l_engine_get_master_volume },
		{ "SetMasterVolume", l_engine_set_master_volume },
		{ "GetEffectsMuted", l_engine_get_effects_muted },
		{ "SetEffectsMuted", l_engine_set_effects_muted },
		{ "GetEffectsVolume", l_engine_get_effects_volume },
		{ "SetEffectsVolume", l_engine_set_effects_volume },
		{ "GetMusicMuted", l_engine_get_music_muted },
		{ "SetMusicMuted", l_engine_set_music_muted },
		{ "GetMusicVolume", l_engine_get_music_volume },
		{ "SetMusicVolume", l_engine_set_music_volume },
		{ "IsBinauralRenderingSupported", l_engine_is_binaural_supported },
		{ "GetBinauralRendering", l_engine_get_binaural_rendering },
		{ "SetBinauralRendering", l_engine_set_binaural_rendering },
		{ "GetVacuumAcoustics", l_engine_get_vacuum_acoustics },
		{ "SetVacuumAcoustics", l_engine_set_vacuum_acoustics },
		{ "GetCockpitVoiceEnabled", l_engine_get_cockpit_voice_enabled },
		{ "SetCockpitVoiceEnabled", l_engine_set_cockpit_voice_enabled },
		{ "GetCockpitVoiceVolume", l_engine_get_cockpit_voice_volume },
		{ "SetCockpitVoiceVolume", l_engine_set_cockpit_voice_volume },
		{ "GetCockpitVoicePack", l_engine_get_cockpit_voice_pack },
		{ "SetCockpitVoicePack", l_engine_set_cockpit_voice_pack },
		{ "PlayCockpitVoice", l_engine_play_cockpit_voice },

		{ "CanBrowseUserFolder", l_get_can_browse_user_folders },
		{ "OpenBrowseUserFolder", l_browse_user_folders },

		{ "GetModel", l_engine_get_model },

		{ "IsIntroZooming", l_engine_is_intro_zooming },
		{ "GetIntroCurrentModelName", l_engine_get_intro_current_model_name },

		{ "WorldSpaceToShipSpace", l_engine_world_space_to_ship_space },
		{ "ShipSpaceToScreenSpace", l_engine_ship_space_to_screen_space },
		{ "CameraSpaceToScreenSpace", l_engine_camera_space_to_screen_space },
		{ "ProjectRelPosition", l_engine_project_rel_position },
		{ "ProjectRelDirection", l_engine_project_rel_direction },
		{ "GetBodyProjectedScreenPosition", l_engine_get_projected_screen_position },
		{ "GetTargetIndicatorScreenPosition", l_engine_get_target_indicator_screen_position },
		{ "GetEnumValue", l_engine_get_enum_value },

		{ "RequestProfileFrame", l_engine_request_profile_frame },
		{ 0, 0 }
	};

	static const luaL_Reg l_attrs[] = {
		{ "rand", l_engine_attr_rand },
		{ "ticks", l_engine_attr_ticks },
		{ "time", l_engine_attr_time },
		{ "nowTime", l_engine_attr_now_time },
		{ "frameTime", l_engine_attr_frame_time },
		{ "pigui", l_engine_attr_pigui },
		{ "isMobile", l_engine_attr_is_mobile },
		{ "version", l_engine_attr_version },
		{ 0, 0 }
	};

	lua_getfield(l, LUA_REGISTRYINDEX, "CoreImports");
	LuaObjectBase::CreateObject(l_methods, l_attrs, 0);
	lua_setfield(l, -2, "Engine");
	lua_pop(l, 1);

	LUA_DEBUG_END(l, 0);
}
