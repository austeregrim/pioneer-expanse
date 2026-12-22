// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "BaseSphere.h"
#include "LuaGame.h"
#include "DateTime.h"
#include "DeathView.h"
#include "EnumStrings.h"
#include "FileSystem.h"
#include "Game.h"
#include "GameConfig.h"
#include "GameSaveError.h"
#include "Json.h"
#include "Lang.h"
#include "LuaEvent.h"
#include "LuaObject.h"
#include "LuaTable.h"
#include "LuaUtils.h"
#include "ObjectViewerView.h"
#include "Pi.h"
#include "PlanetSurfaceView.h"
#include "Player.h"
#include "SaveGameManager.h"
#include "SectorMap.h"
#include "SectorView.h"
#include "Space.h"
#include "StringF.h"
#include "SystemView.h"
#include "WorldView.h"
#include "buildopts.h"
#include "core/GZipFormat.h"
#include "galaxy/Factions.h"
#include "galaxy/Galaxy.h"
#include "galaxy/Sector.h"
#include "galaxy/SystemBody.h"
#include "pigui/LuaPiGui.h"
#include "planet/SurfaceFeatureGenerator.h"
#include "terrain/PlanetaryGeology.h"
#include "TerrainBody.h"

/*
 * Interface: Game
 *
 * A global table that exposes a number of essential values relevant to the
 * current game.
 *
 */

/*
 * Function: StartGame
 *
 * Start a new game.
 *
 * > Game.StartGame(system_path, start_time, ship_type)
 *
 * Parameters:
 *
 *   system_path - A SystemBody to start at. If this is a starport, the player
 *                 will begin docked here; otherwise the player will begin in
 *                 orbit around the specified body.
 *
 *   start_time - Time to start at in seconds from the Pioneer epoch
 *                (i.e. from 3200-01-01 00:00 UTC).
 *
 *   ship_type - string, ship id, i.e. 'sinonatrix'
 *
 */
static int l_game_start_game(lua_State *l)
{
	if (Pi::game) {
		return luaL_error(l, "can't start a new game while a game is already running");
	}

	const auto path = LuaPull<SystemPath>(l, 1);
	const auto time = LuaPull<double>(l, 2);
	const auto shipType = LuaPull<const char *>(l, 3);

	Pi::StartGame(new Game(path, time, shipType));
	return 0;
}

/* Marshall the game info into a LuaTable and send it as an event to Lua.
 * Callback from the savegame_stats job when the job is finished. This function
 * will run in the main thread. */
static void onSaveGameStatsJobFinished(std::string_view filename, const Json &rootNode)
{
	PROFILE_SCOPED()
	auto ls = Lua::manager->GetLuaState();
	ScopedTable t(ls);
	t.Set("filename", filename);

	try {
		t.Set("time", rootNode["time"].get<double>());

		// if this is a newer saved game, show the embedded info
		if (rootNode["game_info"].is_object()) {
			const Json &gameInfo = rootNode["game_info"];
			t.Set("system", gameInfo["system"].get<std::string>());
			t.Set("ship", gameInfo["ship"].get<std::string>());
			t.Set("credits", gameInfo["credits"].get<float>());
			t.Set("flight_state", gameInfo["flight_state"].get<std::string>());
			if (gameInfo.count("docked_at")) {
				t.Set("docked_at", gameInfo["docked_at"].get<std::string>());
			}
			if (gameInfo.count("shipHull")) {
				t.Set("shipHull", gameInfo["shipHull"].get<std::string>());
			}
			if (gameInfo.count("shipName")) {
				t.Set("shipName", gameInfo["shipName"].get<std::string>());
			}
			if (gameInfo.count("duration")) {
				t.Set("duration", gameInfo["duration"].get<double>());
			}
			if (gameInfo.count("character")) {
				t.Set("character", gameInfo["character"].get<std::string>());
			}
		} else {
			// this is an older saved game...try to show something useful
			const Json &shipNode = rootNode["space"]["bodies"][rootNode["player"].get<int>() - 1];
			t.Set("frame", rootNode["space"]["bodies"][shipNode["body"]["index_for_frame"].get<int>() - 1]["body"]["label"].get<std::string>());
			t.Set("ship", shipNode["model_body"]["model_name"].get<std::string>());
		}

		int saveVersion = rootNode["version"].get<int>();
		t.Set("compatible", SaveGameManager::IsSaveVersionCompatible(saveVersion));

	} catch (const Json::type_error &) {
		t.Set("compatible", false);
	} catch (const Json::out_of_range &) {
		t.Set("compatible", false);
	}

	LuaEvent::Queue("onSaveGameStats", LuaTable(t));
	LuaEvent::Emit();
}

/*
 * Function: SaveGameStats
 *
 * Start a Job to read the SaveGameStats for a particular save game
 *
 * > Game.SaveGameStats(filename)
 *
 * Parameters:
 *
 *   filename - The filename of the save game to retrieve stats for.
 *              Stats will be loaded from the 'savefiles' directory in the user's game directory.
 *
 * Modified:
 *
 *   2024-10-11 - the function no longer returns the Stats directly, but starts
 *                a Job. The Lua caller is responsible for registering an
 *                "onSaveGameStats" event handler to process the data.
 */
static int l_game_savegame_stats(lua_State *l)
{
	const std::string filename = LuaPull<std::string>(l, 1);
	Lua::manager->ScheduleJob(SaveGameManager::LoadGameToJsonAsync(filename, onSaveGameStatsJobFinished));
	return 0;
}


/*
 * Function: CurrentSaveVersion
 *
 * Returns the current version of the game save file format.
 *
 * > Game.CurrentSaveVersion()
 *
 * Return:
 *
 *   number
 *
 */
static int l_game_current_save_version(lua_State *l)
{
	LuaPush(l, SaveGameManager::CurrentSaveVersion());
	return 1;
}

/*
 * Function: LoadGame
 *
 * Load a saved game.
 *
 * > Game.LoadGame(filename)
 *
 * Parameters:
 *
 *   filename - Filename to load. It will be loaded from the 'savefiles'
 *              directory in the user's game directory.
 */
static int l_game_load_game(lua_State *l)
{
	if (Pi::game) {
		return luaL_error(l, "can't load a game while a game is already running");
	}

	const std::string filename(luaL_checkstring(l, 1));

	try {
		Pi::StartGame(SaveGameManager::LoadGame(filename));
	} catch (const SavedGameCorruptException &) {
		return luaL_error(l, Lang::GAME_LOAD_CORRUPT);
	} catch (const SavedGameWrongVersionException &) {
		return luaL_error(l, Lang::GAME_LOAD_WRONG_VERSION);
	} catch (const CouldNotOpenFileException &) {
		const std::string msg = stringf(Lang::GAME_LOAD_CANNOT_OPEN, formatarg("filename", filename));
		return luaL_error(l, msg.c_str());
	}

	return 0;
}

/*
 * Function: CanLoadGame
 *
 * Does file exist for loading.
 *
 * > Game.CanLoadGame(filename)
 *
 * Parameters:
 *
 *   filename - Filename to find.
 *
 * Return:
 *
 *   bool - can the filename be found to load
 */
static int l_game_can_load_game(lua_State *l)
{
	const std::string filename(luaL_checkstring(l, 1));

	const bool success = SaveGameManager::CanLoadGame(filename);
	lua_pushboolean(l, success);

	return 1;
}

/*
 * Function: SaveGame
 *
 * Save the current game.
 *
 * > path = Game.SaveGame(filename)
 *
 * Parameters:
 *
 *   filename - Filename to save to. The file will be placed the 'savefiles'
 *              directory in the user's game directory.
 *
 * Return:
 *
 *   path - the full path to the saved file (so it can be displayed)
 */
static int l_game_save_game(lua_State *l)
{
	if (!Pi::game) {
		return luaL_error(l, "can't save when no game is running");
	}

	const std::string filename(luaL_checkstring(l, 1));
	std::string path;

	try {
		path = FileSystem::JoinPathBelow(SaveGameManager::GetSaveGameDirectory(), filename);
		SaveGameManager::SaveGame(filename, Pi::game);
		lua_pushlstring(l, path.c_str(), path.size());
		return 1;
	} catch (const CannotSaveInHyperspace &) {
		return luaL_error(l, "%s", Lang::CANT_SAVE_IN_HYPERSPACE);
	} catch (const CannotSaveDeadPlayer &) {
		return luaL_error(l, "%s", Lang::CANT_SAVE_DEAD_PLAYER);
	} catch (const CouldNotOpenFileException &) {
		const std::string message = stringf(Lang::COULD_NOT_OPEN_FILENAME, formatarg("path", path));
		lua_pushlstring(l, message.c_str(), message.size());
		return lua_error(l);
	} catch (const CouldNotWriteToFileException &) {
		return luaL_error(l, "%s", Lang::GAME_SAVE_CANNOT_WRITE);
	} catch (const std::invalid_argument &) {
		return luaL_error(l, "%s", Lang::GAME_SAVE_INVALID_NAME);
	}
}

/*
 * Function: DeleteSave
 *
 * Deletes save with specified file name.
 *
 * > Game.DeleteSave(filename)
 *
 * Parameters:
 *
 *   filename - Filename to delete. The file will be checked at 'savefiles'
 *              directory in the user's game directory.
 * Return:
 *
 *   bool - is save deleted successfully
 */
static int l_game_delete_save(lua_State *l)
{
	const std::string filename(luaL_checkstring(l, 1));
	lua_pushboolean(l, SaveGameManager::DeleteSave(filename));
	return 1;
}

/*
 * Function: ListSaves
 *
 * Retrieves a list of all game saves along with their last-modified time.
 *
 * > Game.ListSaves()
 *
 * Parameters:
 *
 * Return:
 *
 *   saves - a list of save-games as names and modification-date
 */
static int l_game_list_saves(lua_State *l)
{
	auto saves = SaveGameManager::ListSaves();

	lua_newtable(l);
	int savesTable = lua_gettop(l);
	int saves_len = 0;

	for (const auto &save : saves)
	{
		LuaTable saveTable(l);
		saveTable.Set("name", save.GetName());
		saveTable.Set("mtime", save.GetModificationTime());

		lua_rawseti(l, savesTable, ++saves_len);
	}

	return 1;
}

/*
 * Function: EndGame
 *
 * End the current game and return to the main menu.
 *
 * > Game.EndGame(filename)
 */
static int l_game_end_game(lua_State *l)
{
	if (Pi::game) {
		// Request to end the game as soon as possible.
		// Previously could be called from Lua UI and delete the object doing the calling causing a crash.
		Pi::RequestEndGame();
	}
	return 0;
}

/*
 * Attribute: player
 *
 * The <Player> object for the current player.
 */
static int l_game_attr_player(lua_State *l)
{
	if (!Pi::game)
		lua_pushnil(l);
	else
		LuaObject<Player>::PushToLua(Pi::player);
	return 1;
}

/*
 * Attribute: system
 *
 * The <StarSystem> object for the system the player is currently in.
 */
static int l_game_attr_system(lua_State *l)
{
	if (!Pi::game)
		lua_pushnil(l);
	else
		LuaObject<StarSystem>::PushToLua(Pi::game->GetSpace()->GetStarSystem().Get());
	return 1;
}

/*
 * Attribute: systemView
 *
 * The <SystemView> object for the system map view class
 */
static int l_game_attr_systemview(lua_State *l)
{
	if (!Pi::game)
		lua_pushnil(l);
	else
		LuaObject<SystemView>::PushToLua(Pi::game->GetSystemView());
	return 1;
}

/*
 * Attribute: sectorView
 *
 * The <SectorView> object for the sector map view class
 */
static int l_game_attr_sectorview(lua_State *l)
{
	if (!Pi::game)
		lua_pushnil(l);
	else
		LuaObject<SectorView>::PushToLua(Pi::game->GetSectorView());
	return 1;
}

/*
 * Attribute: time
 *
 * The current game time, in seconds since 12:00 01-01-3200
 */
static int l_game_attr_time(lua_State *l)
{
	if (!Pi::game)
		lua_pushnil(l);
	else
		lua_pushnumber(l, Pi::game->GetTime());
	return 1;
}

/*
 * Attribute: paused
 *
 * True if the game is paused.
 */
static int l_game_attr_paused(lua_State *l)
{
	if (!Pi::game)
		lua_pushboolean(l, 1);
	else
		lua_pushboolean(l, Pi::game->IsPaused());
	return 1;
}

/*
 * Function: InHyperspace
 *
 * Return true if the game is in hyperspace mode
 *
 * > hyperspace = Game.InHyperspace()
 *
 * Return:
 *
 *   hyperspace - true if the game is currently in hyperspace
 */

static int l_game_in_hyperspace(lua_State *l)
{
	LuaPush(l, Pi::game->IsHyperspace() || Pi::player->GetFlightState() == Ship::HYPERSPACE);
	return 1;
}

static int l_game_is_screenshot_mode(lua_State *l)
{
	const bool active = Pi::game && Pi::game->GetWorldView() && Pi::game->GetWorldView()->IsScreenshotMode();
	LuaPush(l, active);
	return 1;
}

static int l_game_should_suppress_esc_menu(lua_State *l)
{
	const bool suppress = Pi::game && Pi::game->GetWorldView() && Pi::game->GetWorldView()->ShouldSuppressEscMenu();
	LuaPush(l, suppress);
	return 1;
}

/*
 * Function: CurrentView
 *
 * Return the currently active game view
 *
 * > current_view = Game.CurrentView()
 *
 * Return:
 *
 *   view - a string describing the game view: "WorldView", "StationView", "InfoView", "SectorView", "SystemView", "DeathView"
 */

static int l_game_current_view(lua_State *l)
{
	const View *view = Pi::GetView();
	if( view != nullptr) {
		LuaPush(l, view->GetViewName());
	} else {
		lua_pushnil(l);
	}
	return 1;
}

// XXX temporary to support StationView "Launch" button
// remove once WorldView has been converted to the new UI
static int l_game_switch_view(lua_State *l)
{
	if (!Pi::game)
		return luaL_error(l, "can't switch view when no game is running");
	if (Pi::player->IsDead())
		Pi::SetView(Pi::game->GetDeathView());
	else
		Pi::SetView(Pi::game->GetWorldView());
	return 0;
}

static int pushTimeAccel(lua_State *l, const Game::TimeAccel accel)
{
	switch (accel) {
	case Game::TIMEACCEL_PAUSED: lua_pushstring(l, "paused"); break;
	case Game::TIMEACCEL_1X: lua_pushstring(l, "1x"); break;
	case Game::TIMEACCEL_10X: lua_pushstring(l, "10x"); break;
	case Game::TIMEACCEL_100X: lua_pushstring(l, "100x"); break;
	case Game::TIMEACCEL_1000X: lua_pushstring(l, "1000x"); break;
	case Game::TIMEACCEL_10000X: lua_pushstring(l, "10000x"); break;
	case Game::TIMEACCEL_HYPERSPACE: lua_pushstring(l, "hyperspace"); break;
	default:
		return luaL_error(l, "TimeAccel value of \"%d\" is outside of Game::TimeAccel enum", accel);
	}
	return 1;
}

static int l_game_get_time_acceleration(lua_State *l)
{
	const Game::TimeAccel accel = Pi::game->GetTimeAccel();
	return pushTimeAccel(l, accel);
}

static int l_game_get_requested_time_acceleration(lua_State *l)
{
	const Game::TimeAccel accel = Pi::game->GetRequestedTimeAccel();
	return pushTimeAccel(l, accel);
}

static int l_game_get_time_accel_rate(lua_State *l)
{
	LuaPush(l, Pi::game ? double(Pi::game->GetTimeAccelRate()) : 0.0);
	return 1;
}

static int l_game_set_time_acceleration(lua_State *l)
{
	const std::string accel = LuaPull<std::string>(l, 1);
	const bool force = LuaPull<bool>(l, 2);
	Game::TimeAccel a = Game::TIMEACCEL_PAUSED;
	if (!accel.compare("paused"))
		a = Game::TIMEACCEL_PAUSED;
	else if (!accel.compare("1x"))
		a = Game::TIMEACCEL_1X;
	else if (!accel.compare("10x"))
		a = Game::TIMEACCEL_10X;
	else if (!accel.compare("100x"))
		a = Game::TIMEACCEL_100X;
	else if (!accel.compare("1000x"))
		a = Game::TIMEACCEL_1000X;
	else if (!accel.compare("10000x"))
		a = Game::TIMEACCEL_10000X;
	else if (!accel.compare("hyperspace"))
		a = Game::TIMEACCEL_HYPERSPACE;
	else
		return luaL_error(l, "Unknown time acceleration %s", accel.c_str());
	Pi::game->RequestTimeAccel(a, force);
	return 0;
}

static int l_game_get_date_time(lua_State *l)
{
	const Time::DateTime t(Pi::game->GetTime());
	int year, month, day, hour, minute, second;
	t.GetDateParts(&year, &month, &day);
	t.GetTimeParts(&hour, &minute, &second);
	lua_pushinteger(l, year);
	lua_pushinteger(l, month);
	lua_pushinteger(l, day);
	lua_pushinteger(l, hour);
	lua_pushinteger(l, minute);
	lua_pushinteger(l, second);
	return 6;
}

static int l_game_get_interpolated_time(lua_State *l)
{
	if (!Pi::game) {
		LuaPush(l, 0.0);
		return 1;
	}
	double t = Pi::game->GetTime();
	if (!Pi::game->IsPaused()) {
		const double step = double(Pi::game->GetTimeStep());
		if (step > 0.0) {
			t += double(Pi::GetGameTickAlpha()) * step;
			if (Pi::game->IsHyperspace()) {
				const double endTime = Pi::game->GetHyperspaceEndTime();
				if (endTime > 0.0 && t > endTime)
					t = endTime;
			}
		}
	}
	LuaPush(l, t);
	return 1;
}

static int l_game_set_view(lua_State *l)
{
	if (!Pi::game) {
		return luaL_error(l, "can't set view when no game is running");
	}
	const std::string target = luaL_checkstring(l, 1);
	if (!Pi::SetView(target)) {
		return luaL_error(l, "Unknown view %s", target.c_str());
	}
	return 0;
}

static int l_game_get_world_cam_type(lua_State *l)
{
	switch (Pi::game->GetWorldView()->shipView->GetCamType()) {
	case ShipViewController::CAM_INTERNAL: lua_pushstring(l, "internal"); break;
	case ShipViewController::CAM_EXTERNAL: lua_pushstring(l, "external"); break;
	case ShipViewController::CAM_SIDEREAL: lua_pushstring(l, "sidereal"); break;
	case ShipViewController::CAM_FLYBY: lua_pushstring(l, "flyby"); break;
	default: Output("Unknown world view cam type\n"); break;
	}
	return 1;
}

static int l_game_set_world_cam_type(lua_State *l)
{
	const std::string cam = luaL_checkstring(l, 1);
	if (!cam.compare("internal"))
		Pi::game->GetWorldView()->shipView->SetCamType(ShipViewController::CAM_INTERNAL);
	else if (!cam.compare("external"))
		Pi::game->GetWorldView()->shipView->SetCamType(ShipViewController::CAM_EXTERNAL);
	else if (!cam.compare("sidereal"))
		Pi::game->GetWorldView()->shipView->SetCamType(ShipViewController::CAM_SIDEREAL);
	else if (!cam.compare("flyby"))
		Pi::game->GetWorldView()->shipView->SetCamType(ShipViewController::CAM_FLYBY);
	else
		return luaL_error(l, "Unknown world cam type %s", cam.c_str());
	return 0;
}

static int l_game_is_freelook_locked(lua_State *l)
{
	const bool locked = (Pi::game && Pi::game->GetWorldView() && Pi::game->GetWorldView()->shipView)
		? Pi::game->GetWorldView()->shipView->IsFreelookLocked()
		: false;
	lua_pushboolean(l, locked);
	return 1;
}

static int l_game_set_freelook_locked(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetWorldView() || !Pi::game->GetWorldView()->shipView)
		return 0;
	const bool locked = lua_toboolean(l, 1);
	Pi::game->GetWorldView()->shipView->SetFreelookLocked(locked);
	return 0;
}

static int l_game_get_hyperspace_travelled_percentage(lua_State *l)
{
	LuaPush(l, Pi::game->GetHyperspaceArrivalProbability());
	return 1;
}

static int l_game_get_hyperspace_progress(lua_State *l)
{
	LuaPush(l, Pi::game ? double(Pi::game->GetHyperspaceProgress()) : 0.0);
	return 1;
}

static int l_game_get_hyperspace_duration(lua_State *l)
{
	LuaPush(l, Pi::game ? Pi::game->GetHyperspaceDuration() : 0.0);
	return 1;
}

static int l_game_get_hyperspace_end_time(lua_State *l)
{
	LuaPush(l, Pi::game ? Pi::game->GetHyperspaceEndTime() : 0.0);
	return 1;
}

static int l_game_get_hyperspace_flash_alpha(lua_State *l)
{
	LuaPush(l, Pi::game ? Pi::game->GetHyperspaceFlashAlpha() : 0.0f);
	return 1;
}

static int l_game_set_surface_scan_overlay(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetWorldView())
		return 0;
	if (lua_isnoneornil(l, 1)) {
		Pi::game->GetWorldView()->SetSurfaceScanOverlay(nullptr, false, 0.0f, "");
		return 0;
	}
	const Body *body = LuaObject<Body>::CheckFromLua(1);
	const bool active = lua_toboolean(l, 2);
	const float coverage = static_cast<float>(luaL_optnumber(l, 3, 0.0));
	const char *gridStr = luaL_optstring(l, 4, "");
	Pi::game->GetWorldView()->SetSurfaceScanOverlay(body, active, coverage, gridStr ? std::string(gridStr) : std::string());
	return 0;
}

static int l_game_get_parts_from_date_time(lua_State *l)
{
	const double time = LuaPull<double>(l, 1);
	const Time::DateTime t(time);
	int year, month, day, hour, minute, second;
	t.GetDateParts(&year, &month, &day);
	t.GetTimeParts(&hour, &minute, &second);
	LuaPush(l, second);
	LuaPush(l, minute);
	LuaPush(l, hour);
	LuaPush(l, day);
	LuaPush(l, month);
	LuaPush(l, year);
	return 6;
}

template<typename T>
static int l_game_get_config(lua_State *l)
{
	// Restrict the template function to only a few types
	static_assert(
		std::is_same_v<T, bool> ||
		std::is_same_v<T, int> ||
		std::is_same_v<T, float> ||
		std::is_same_v<T, std::string>
	);

	if (lua_isnone(l, 1)) {
		return luaL_error(l, "GetConfig takes at least a key argument");
	}
	int arg = 1;
	std::string section = std::string();
	if (!lua_isnone(l, 2)) {
		section = LuaPull<std::string>(l, arg++);
	}
	const std::string key = LuaPull<std::string>(l, arg++);
	T value;
	if constexpr (std::is_same_v<std::decay_t<T>,bool>) {
		value = Pi::config->Int(section, key, 0) == 0? false : true;
	} else if constexpr (std::is_same_v<std::decay_t<T>,int>) {
		value = Pi::config->Int(section, key, 0);
	} else if constexpr (std::is_same_v<std::decay_t<T>,float>) {
		value = Pi::config->Float(section, 0.0f);
	} else if constexpr (std::is_same_v<std::decay_t<T>,std::string>) {
		value = Pi::config->String(section, "");
	} else {
		return luaL_error(l, "GetConfig was invoked with an unsupported type.");
	}
	LuaPush(l, value);
	return 1;
}
template<typename T>
static int l_game_set_config(lua_State *l)
{
	// Restrict the template function to only a few types
	static_assert(
		std::is_same_v<T, bool> ||
		std::is_same_v<T, int> ||
		std::is_same_v<T, float> ||
		std::is_same_v<T, std::string>
	);

	if (lua_isnone(l, 1) || lua_isnone(l, 2))
		return luaL_error(l, "SetConfig takes at least a key and a value argument");
	int arg = 1;
	std::string section = std::string();
	if (!lua_isnone(l, 3)) {
		section = LuaPull<std::string>(l, arg++);
	}
	const std::string key = LuaPull<std::string>(l, arg++);
	const T value = LuaPull<T>(l, arg++);
	if constexpr (std::is_same_v<std::decay_t<T>,bool>) {
		Pi::config->SetInt(section, key, value == 0? 0 : 1);
	} else if constexpr (std::is_same_v<std::decay_t<T>,int>) {
		Pi::config->SetInt(section, key, value);
	} else if constexpr (std::is_same_v<std::decay_t<T>,float>) {
		Pi::config->SetFloat(section, key, value);
	} else if constexpr (std::is_same_v<std::decay_t<T>,std::string>) {
		Pi::config->SetString(section, key, value);
	} else {
		return luaL_error(l, "GetConfig was invoked with an unsupported type.");
	}
	return 0;
}

static int l_game_is_hardcore(lua_State *l)
{
	if (!Pi::game) return 0;
	lua_pushboolean(l, Pi::game->IsHardcore());
	return 1;
}

static int l_game_set_hardcore(lua_State *l)
{
	if (!Pi::game) return 0;
	bool h = lua_toboolean(l, 1);
	Pi::game->SetHardcore(h);
	return 0;
}

static int l_game_schedule_hyperspace_dropout(lua_State *l)
{
	if (!Pi::game) return 0;
	const double fraction = luaL_checknumber(l, 1);
	const std::string reason = luaL_optstring(l, 2, "");
	Pi::game->ScheduleHyperspaceDropout(fraction, reason);
	return 0;
}

static int l_game_clear_scheduled_hyperspace_dropout(lua_State *l)
{
	if (!Pi::game) return 0;
	Pi::game->ClearScheduledHyperspaceDropout();
	return 0;
}

static int l_game_inspect_body(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetSpace())
		return 0;

#if WITH_OBJECTVIEWER
	ObjectViewerView *ov = Pi::game->GetObjectViewerView();
	if (!ov)
		return 0;

	Body *target = LuaObject<Body>::GetFromLua(1);
	if (target) {
		ov->SetReturnView(Pi::GetView());
		ov->SetTargetBody(target);
		Pi::SetView(ov);
		return 0;
	}

	SystemBody *sbody = LuaObject<SystemBody>::GetFromLua(1);
	if (!sbody)
		return 0;

	target = Pi::game->GetSpace()->FindBodyForPath(&sbody->GetPath());
	if (target) {
		ov->SetReturnView(Pi::GetView());
		ov->SetTargetBody(target);
		Pi::SetView(ov);
		return 0;
	}

	if (sbody->GetStarSystem()) {
		ov->SetReturnView(Pi::GetView());
		ov->SetTargetSystemBody(RefCountedPtr<StarSystem>(sbody->GetStarSystem()), sbody);
		Pi::SetView(ov);
	}
#endif
	return 0;
}

static int l_game_toggle_object_viewer(lua_State *l)
{
#if WITH_OBJECTVIEWER
	Pi::ToggleObjectViewer();
#endif
	return 0;
}

static int l_game_is_planet_inspector_enabled(lua_State *l)
{
#if WITH_OBJECTVIEWER
	lua_pushboolean(l, ObjectViewerView::IsInspectorEnabled());
#else
	lua_pushboolean(l, false);
#endif
	return 1;
}

static int l_game_set_planet_inspector_enabled(lua_State *l)
{
#if WITH_OBJECTVIEWER
	ObjectViewerView::SetInspectorEnabled(lua_toboolean(l, 1) != 0);
#endif
	return 0;
}

/*
 * Function: GetFactions
 *
 * Return an array of all valid major <Faction> objects with a homeworld in the current galaxy.
 *
 * > factions = Game.GetFactions()
 *
 * Return:
 *
 *   factions - array of <Faction> objects
 */
static int l_game_get_factions(lua_State *l)
{
	lua_newtable(l);
	if (!Pi::game || !Pi::game->GetGalaxy())
		return 1;
	FactionsDatabase *db = Pi::game->GetGalaxy()->GetFactions();
	if (!db)
		return 1;
	int idx = 1;
	const Uint32 count = db->GetNumFactions();
	for (Uint32 i = 0; i < count; ++i) {
		const Faction *f = db->GetFaction(i);
		if (!f || !f->IsValid() || !f->hasHomeworld || f->IsEliminated())
			continue;
		lua_pushinteger(l, idx++);
		LuaObject<Faction>::PushToLua(const_cast<Faction *>(f));
		lua_settable(l, -3);
	}
	return 1;
}

/*
 * Function: GetFaction
 *
 * Look up a <Faction> by its exact name in the current galaxy.
 *
 * > faction = Game.GetFaction(name)
 *
 * Parameters:
 *
 *   name - string name of the faction
 *
 * Return:
 *
 *   faction - <Faction> object or nil if not found
 */
static int l_game_get_faction(lua_State *l)
{
	std::string name = LuaPull<std::string>(l, 1);
	if (!Pi::game || !Pi::game->GetGalaxy()) {
		lua_pushnil(l);
		return 1;
	}
	FactionsDatabase *db = Pi::game->GetGalaxy()->GetFactions();
	if (!db) {
		lua_pushnil(l);
		return 1;
	}
	const Faction *f = db->GetFaction(name);
	if (!f || !f->IsValid()) {
		lua_pushnil(l);
		return 1;
	}
	LuaObject<Faction>::PushToLua(const_cast<Faction *>(f));
	return 1;
}

static int l_game_set_system_faction(lua_State *l)
{
	const SystemPath *path = LuaObject<SystemPath>::CheckFromLua(1);
	std::string factionName = LuaPull<std::string>(l, 2);
	if (!Pi::game || !Pi::game->GetGalaxy()) {
		lua_pushboolean(l, false);
		return 1;
	}
	Galaxy *gal = Pi::game->GetGalaxy().Get();
	FactionsDatabase *db = gal->GetFactions();
	if (!db || !path) {
		lua_pushboolean(l, false);
		return 1;
	}
	bool ok = db->SetSystemFactionOverride(*path, factionName);
	if (ok) {
		gal->RefreshSystemFactions();
	}
	lua_pushboolean(l, ok);
	return 1;
}

static int l_game_adjust_faction_radius(lua_State *l)
{
	std::string factionName = LuaPull<std::string>(l, 1);
	double deltaLy = LuaPull<double>(l, 2);
	if (!Pi::game || !Pi::game->GetGalaxy()) {
		lua_pushboolean(l, false);
		return 1;
	}
	Galaxy *gal = Pi::game->GetGalaxy().Get();
	FactionsDatabase *db = gal->GetFactions();
	if (!db) {
		lua_pushboolean(l, false);
		return 1;
	}
	bool ok = db->AdjustFactionRadius(factionName, deltaLy);
	if (ok) {
		gal->RefreshSystemFactions();
	}
	lua_pushboolean(l, ok);
	return 1;
}

static int l_game_eliminate_faction(lua_State *l)
{
	std::string factionName = LuaPull<std::string>(l, 1);
	if (!Pi::game || !Pi::game->GetGalaxy()) {
		lua_pushboolean(l, false);
		return 1;
	}
	Galaxy *gal = Pi::game->GetGalaxy().Get();
	FactionsDatabase *db = gal->GetFactions();
	if (!db) {
		lua_pushboolean(l, false);
		return 1;
	}
	bool ok = db->EliminateFaction(factionName);
	if (ok) {
		gal->RefreshSystemFactions();
	}
	lua_pushboolean(l, ok);
	return 1;
}

static int l_game_is_faction_eliminated(lua_State *l)
{
	std::string factionName = LuaPull<std::string>(l, 1);
	if (!Pi::game || !Pi::game->GetGalaxy()) {
		lua_pushboolean(l, false);
		return 1;
	}
	FactionsDatabase *db = Pi::game->GetGalaxy()->GetFactions();
	lua_pushboolean(l, db ? db->IsFactionEliminated(factionName) : false);
	return 1;
}

static int l_game_create_dynamic_faction(lua_State *l)
{
	if (!lua_istable(l, 1) || !Pi::game || !Pi::game->GetGalaxy()) {
		lua_pushnil(l);
		return 1;
	}
	Galaxy *gal = Pi::game->GetGalaxy().Get();
	FactionsDatabase *db = gal->GetFactions();
	if (!db) {
		lua_pushnil(l);
		return 1;
	}

	LuaTable opts(l, 1);
	std::string name = opts.Get<std::string>("name", "");
	SystemPath hw(0, 0, 0, 0);
	bool hasHw = false;
	lua_getfield(l, 1, "homeworld");
	if (const SystemPath *hwPtr = LuaObject<SystemPath>::GetFromLua(-1)) {
		hw = *hwPtr;
		hasHw = true;
	}
	lua_pop(l, 1);
	if (!hasHw || name.empty()) {
		lua_pushnil(l);
		return 1;
	}
	double radius = opts.Get<double>("radius", 3.5);
	std::string govStr = opts.Get<std::string>("govType", "CISLIBDEM");
	std::string milName = opts.Get<std::string>("militaryName", "");
	std::string polName = opts.Get<std::string>("policeName", "");
	bool isMajor = opts.Get<bool>("isMajor", false);
	std::string parentFaction = opts.Get<std::string>("parentFaction", "");

	Color col(220, 180, 90, 255);
	lua_getfield(l, 1, "colour");
	if (lua_istable(l, -1)) {
		lua_rawgeti(l, -1, 1);
		lua_rawgeti(l, -2, 2);
		lua_rawgeti(l, -3, 3);
		if (lua_isnumber(l, -3) && lua_isnumber(l, -2) && lua_isnumber(l, -1)) {
			col.r = static_cast<Uint8>(std::clamp(lua_tonumber(l, -3) * 255.0, 0.0, 255.0));
			col.g = static_cast<Uint8>(std::clamp(lua_tonumber(l, -2) * 255.0, 0.0, 255.0));
			col.b = static_cast<Uint8>(std::clamp(lua_tonumber(l, -1) * 255.0, 0.0, 255.0));
		}
		lua_pop(l, 3);
	}
	lua_pop(l, 1);

	int gtVal = EnumStrings::GetValue("PolitGovType", govStr.c_str());
	Polit::GovType gt = (gtVal >= 0) ? static_cast<Polit::GovType>(gtVal) : Polit::GOV_CISLIBDEM;

	const Faction *fac = db->CreateDynamicFaction(name, hw, col, radius, gt, milName, polName, isMajor, parentFaction);
	if (!fac) {
		lua_pushnil(l);
		return 1;
	}
	gal->RefreshSystemFactions();
	LuaObject<Faction>::PushToLua(const_cast<Faction *>(fac));
	return 1;
}

static int l_game_set_faction_hierarchy(lua_State *l)
{
	std::string factionName = LuaPull<std::string>(l, 1);
	bool isMajor = lua_toboolean(l, 2) != 0;
	std::string parentFaction = lua_isstring(l, 3) ? LuaPull<std::string>(l, 3) : "";
	if (!Pi::game || !Pi::game->GetGalaxy()) {
		lua_pushboolean(l, false);
		return 1;
	}
	FactionsDatabase *db = Pi::game->GetGalaxy()->GetFactions();
	if (!db) {
		lua_pushboolean(l, false);
		return 1;
	}
	lua_pushboolean(l, db->SetFactionHierarchy(factionName, isMajor, parentFaction));
	return 1;
}

static int l_game_get_overridden_systems_for_faction(lua_State *l)
{
	lua_newtable(l);
	std::string factionName = LuaPull<std::string>(l, 1);
	if (!Pi::game || !Pi::game->GetGalaxy()) {
		return 1;
	}
	FactionsDatabase *db = Pi::game->GetGalaxy()->GetFactions();
	if (!db) {
		return 1;
	}
	std::vector<SystemPath> paths = db->GetOverriddenSystemsForFaction(factionName);
	for (size_t i = 0; i < paths.size(); ++i) {
		lua_pushinteger(l, int(i + 1));
		LuaObject<SystemPath>::PushToLua(paths[i]);
		lua_settable(l, -3);
	}
	return 1;
}

static int l_game_refresh_galaxy_borders(lua_State *l)
{
	if (Pi::game && Pi::game->GetSectorView()) {
		Pi::game->GetSectorView()->GetMap().RebuildMacroGalaxy();
	}
	return 0;
}

static void push_constructed_stations_to_lua(lua_State *l, const std::vector<FactionsDatabase::ConstructedStationRecord> &records)
{
	lua_newtable(l);
	for (size_t i = 0; i < records.size(); ++i) {
		const auto &rec = records[i];
		lua_pushinteger(l, int(i + 1));
		lua_newtable(l);
		LuaObject<SystemPath>::PushToLua(rec.systemPath);
		lua_setfield(l, -2, "systemPath");
		lua_pushinteger(l, rec.parentBodyIndex);
		lua_setfield(l, -2, "parentBodyIndex");
		lua_pushstring(l, rec.stationType.c_str());
		lua_setfield(l, -2, "stationType");
		lua_pushstring(l, rec.modelName.c_str());
		lua_setfield(l, -2, "modelName");
		lua_pushstring(l, rec.stationName.c_str());
		lua_setfield(l, -2, "stationName");
		lua_pushstring(l, rec.ownerFaction.c_str());
		lua_setfield(l, -2, "ownerFaction");
		lua_pushnumber(l, rec.createdTime);
		lua_setfield(l, -2, "createdTime");
		lua_settable(l, -3);
	}
}

static int l_game_register_constructed_station(lua_State *l)
{
	if (!lua_istable(l, 1) || !Pi::game || !Pi::game->GetGalaxy()) {
		lua_pushboolean(l, false);
		return 1;
	}
	Galaxy *gal = Pi::game->GetGalaxy().Get();
	FactionsDatabase *db = gal->GetFactions();
	if (!db) {
		lua_pushboolean(l, false);
		return 1;
	}

	LuaTable opts(l, 1);
	FactionsDatabase::ConstructedStationRecord rec;
	bool hasPath = false;
	lua_getfield(l, 1, "systemPath");
	if (const SystemPath *sp = LuaObject<SystemPath>::GetFromLua(-1)) {
		rec.systemPath = sp->SystemOnly();
		hasPath = rec.systemPath.HasValidSystem();
	}
	lua_pop(l, 1);
	if (!hasPath) {
		lua_pushboolean(l, false);
		return 1;
	}

	rec.parentBodyIndex = static_cast<Uint32>(std::max(0, opts.Get<int>("parentBodyIndex", 0)));
	rec.stationType = opts.Get<std::string>("stationType", "orbital");
	rec.modelName = opts.Get<std::string>("modelName", "");
	rec.stationName = opts.Get<std::string>("stationName", "");
	rec.ownerFaction = opts.Get<std::string>("ownerFaction", "Independent");
	rec.createdTime = opts.Get<double>("createdTime", Pi::game->GetTime());

	bool ok = db->RegisterConstructedStation(rec);
	if (ok) {
		RefCountedPtr<Sector> sec = gal->GetMutableSector(rec.systemPath);
		if (sec && rec.systemPath.systemIndex < sec->m_systems.size()) {
			Sector::System &secSys = sec->m_systems[rec.systemPath.systemIndex];
			if (!secSys.IsExplored()) {
				secSys.SetExplored(StarSystem::eEXPLORED_BY_PLAYER, rec.createdTime);
			}
			if (secSys.GetPopulation() <= fixed(0, 1)) {
				secSys.SetPopulation(fixed(1, 100000));
			}
		}
		const bool isActiveSpaceSys = Pi::game->GetSpace() &&
			Pi::game->GetSpace()->GetStarSystem() &&
			Pi::game->GetSpace()->GetStarSystem()->GetPath().IsSameSystem(rec.systemPath);
		if (!isActiveSpaceSys) {
			gal->EvictStarSystem(rec.systemPath);
		}
		gal->RefreshSystemFactions();
	}
	lua_pushboolean(l, ok);
	return 1;
}

static int l_game_get_constructed_stations(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetGalaxy() || !Pi::game->GetGalaxy()->GetFactions()) {
		lua_newtable(l);
		return 1;
	}
	FactionsDatabase *db = Pi::game->GetGalaxy()->GetFactions();
	if (lua_gettop(l) >= 1 && !lua_isnil(l, 1)) {
		const SystemPath *sp = LuaObject<SystemPath>::CheckFromLua(1);
		push_constructed_stations_to_lua(l, sp ? db->GetConstructedStationsForSystem(*sp) : std::vector<FactionsDatabase::ConstructedStationRecord>{});
	} else {
		push_constructed_stations_to_lua(l, db->GetAllConstructedStations());
	}
	return 1;
}

static int l_game_get_sector_paths(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetGalaxy()) {
		lua_newtable(l);
		return 1;
	}
	int sx = 0, sy = 0, sz = 0;
	if (const SystemPath *sp = LuaObject<SystemPath>::GetFromLua(1)) {
		sx = sp->sectorX;
		sy = sp->sectorY;
		sz = sp->sectorZ;
	} else {
		sx = LuaPull<int>(l, 1);
		sy = LuaPull<int>(l, 2);
		sz = LuaPull<int>(l, 3);
	}
	RefCountedPtr<const Sector> sector = Pi::game->GetGalaxy()->GetSector(SystemPath(sx, sy, sz));
	if (!sector) {
		lua_newtable(l);
		return 1;
	}
	lua_createtable(l, static_cast<int>(sector->m_systems.size()), 0);
	for (unsigned i = 0; i < sector->m_systems.size(); ++i) {
		const Sector::System &sys = sector->m_systems[i];
		lua_createtable(l, 0, 3);
		LuaObject<SystemPath>::PushToLua(sys.GetPath());
		lua_setfield(l, -2, "path");
		LuaPush(l, sys.GetName());
		lua_setfield(l, -2, "name");
		lua_pushboolean(l, sys.GetPopulation() > fixed(0, 1));
		lua_setfield(l, -2, "inhabited");
		lua_rawseti(l, -2, i + 1);
	}
	return 1;
}

static void PushSurfaceSampleToLua(lua_State *l, const PlanetSurfaceView::SurfaceSample &s)
{
	if (!s.valid) {
		lua_pushnil(l);
		return;
	}
	lua_createtable(l, 0, 12);
	lua_pushboolean(l, true);
	lua_setfield(l, -2, "valid");
	lua_pushnumber(l, s.latDeg);
	lua_setfield(l, -2, "lat");
	lua_pushnumber(l, s.lonDeg);
	lua_setfield(l, -2, "lon");
	lua_pushnumber(l, s.elevationM);
	lua_setfield(l, -2, "elevationM");
	lua_pushnumber(l, s.datumElevationM);
	lua_setfield(l, -2, "datumElevationM");
	lua_pushnumber(l, s.datumHeightM);
	lua_setfield(l, -2, "datumHeightM");
	lua_pushnumber(l, s.slopeDeg);
	lua_setfield(l, -2, "slopeDeg");
	lua_pushnumber(l, s.pressureAtm);
	lua_setfield(l, -2, "pressureAtm");
	lua_pushnumber(l, s.tempK);
	lua_setfield(l, -2, "tempK");
	lua_pushboolean(l, s.isDaylight);
	lua_setfield(l, -2, "isDaylight");
	LuaPush(l, s.biome);
	lua_setfield(l, -2, "biome");
	lua_pushnumber(l, s.screenPos.x);
	lua_setfield(l, -2, "screenX");
	lua_pushnumber(l, s.screenPos.y);
	lua_setfield(l, -2, "screenY");

	lua_createtable(l, 0, 3);
	lua_pushnumber(l, s.localOffsetM.x);
	lua_setfield(l, -2, "x");
	lua_pushnumber(l, s.localOffsetM.y);
	lua_setfield(l, -2, "y");
	lua_pushnumber(l, s.localOffsetM.z);
	lua_setfield(l, -2, "z");
	lua_setfield(l, -2, "offset");
}

static int l_game_open_planet_surface_view(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetPlanetSurfaceView())
		return 0;

	SystemBody *sbody = LuaObject<SystemBody>::GetFromLua(1);
	if (!sbody) {
		Body *b = LuaObject<Body>::GetFromLua(1);
		if (b)
			sbody = const_cast<SystemBody *>(b->GetSystemBody());
	}
	if (!sbody)
		return 0;

	const SystemBody::BodySuperType st = sbody->GetSuperType();
	if (st != SystemBody::SUPERTYPE_ROCKY_PLANET && st != SystemBody::SUPERTYPE_GAS_GIANT)
		return 0;

	RefCountedPtr<StarSystem> sys(sbody->GetStarSystem());
	if (!sys)
		return 0;

	PlanetSurfaceView *psv = Pi::game->GetPlanetSurfaceView();
	psv->OpenForBody(sys, sbody, Pi::GetView());
	Pi::SetView(psv);
	return 0;
}

static int l_game_close_planet_surface_view(lua_State *l)
{
	if (Pi::game && Pi::game->GetPlanetSurfaceView())
		Pi::game->GetPlanetSurfaceView()->ReturnToPreviousView();
	return 0;
}

static int l_game_get_planet_surface_view_state(lua_State *l)
{
	PlanetSurfaceView *psv = Pi::game ? Pi::game->GetPlanetSurfaceView() : nullptr;
	if (!psv || !psv->GetSystemBody() || !psv->GetSystem()) {
		lua_pushnil(l);
		return 1;
	}

	lua_createtable(l, 0, 14);
	LuaObject<StarSystem>::PushToLua(psv->GetSystem().Get());
	lua_setfield(l, -2, "system");
	LuaObject<SystemBody>::PushToLua(psv->GetSystemBody());
	lua_setfield(l, -2, "sbody");
	lua_pushboolean(l, psv->IsFullSurfaceUnlocked());
	lua_setfield(l, -2, "unlocked");
	lua_pushboolean(l, psv->GetSystem()->HasBodyOrbitalVisual(psv->GetSystemBody()));
	lua_setfield(l, -2, "hasOrbitalScan");
	lua_pushboolean(l, psv->GetSystem()->HasBodySurfaceGlobe(psv->GetSystemBody()));
	lua_setfield(l, -2, "hasSurfaceScan");
	lua_pushboolean(l, psv->GetSystem()->IsKnownAtStart());
	lua_setfield(l, -2, "isKnownAtStart");
	lua_pushboolean(l, psv->IsGasGiant());
	lua_setfield(l, -2, "isGasGiant");
	lua_pushboolean(l, psv->IsTidallyLocked());
	lua_setfield(l, -2, "isTidallyLocked");
	LuaPush(l, psv->GetLightMode() == PlanetSurfaceView::LightMode::SURVEY ? "SURVEY" : "LIVE_SUN");
	lua_setfield(l, -2, "lightMode");
	const char *viewModeStr = "OPTICAL";
	if (psv->GetViewMode() == PlanetSurfaceView::ViewMode::SPECTRAL)
		viewModeStr = "SPECTRAL";
	else if (psv->GetViewMode() == PlanetSurfaceView::ViewMode::ENHANCED)
		viewModeStr = "ENHANCED";
	LuaPush(l, viewModeStr);
	lua_setfield(l, -2, "viewMode");
	lua_pushboolean(l, psv->GetSpectralMode());
	lua_setfield(l, -2, "spectralMode");
	lua_pushboolean(l, psv->GetShowGraticule());
	lua_setfield(l, -2, "showGraticule");
	lua_pushboolean(l, psv->GetShowAtmosphere());
	lua_setfield(l, -2, "showAtmosphere");
	lua_pushboolean(l, psv->GetSystemBody()->HasAtmosphere() && !psv->IsGasGiant());
	lua_setfield(l, -2, "hasAtmosphere");
	lua_pushnumber(l, psv->GetZoomRadii());
	lua_setfield(l, -2, "zoomRadii");
	lua_pushboolean(l, psv->IsPlanetLoading());
	lua_setfield(l, -2, "isLoading");
	LuaPush(l, psv->GetLoadingStage());
	lua_setfield(l, -2, "loadingStage");

	lua_pushboolean(l, psv->ConsumeTouchPinDropped());
	lua_setfield(l, -2, "touchPinDropped");
	const float lpProg = psv->GetTouchLongPressProgress();
	lua_pushnumber(l, lpProg);
	lua_setfield(l, -2, "longPressProgress");
	lua_pushnumber(l, psv->GetTouchLongPressPos().x);
	lua_setfield(l, -2, "longPressX");
	lua_pushnumber(l, psv->GetTouchLongPressPos().y);
	lua_setfield(l, -2, "longPressY");
	vector2f tapPos(0.0f);
	if (psv->ConsumeTouchTap(tapPos)) {
		lua_createtable(l, 0, 2);
		lua_pushnumber(l, tapPos.x);
		lua_setfield(l, -2, "x");
		lua_pushnumber(l, tapPos.y);
		lua_setfield(l, -2, "y");
		lua_setfield(l, -2, "touchTap");
	}

	PushSurfaceSampleToLua(l, psv->GetHoverSample());
	lua_setfield(l, -2, "hover");
	PushSurfaceSampleToLua(l, psv->GetSelectedPin());
	lua_setfield(l, -2, "pin");

	const auto &pins = psv->GetStarportPins();
	lua_createtable(l, int(pins.size()), 0);
	for (size_t i = 0; i < pins.size(); ++i) {
		const auto &sp = pins[i];
		lua_createtable(l, 0, 7);
		LuaObject<SystemBody>::PushToLua(sp.sbody);
		lua_setfield(l, -2, "sbody");
		LuaPush(l, sp.sbody ? sp.sbody->GetName() : "");
		lua_setfield(l, -2, "name");
		lua_pushnumber(l, sp.latDeg);
		lua_setfield(l, -2, "lat");
		lua_pushnumber(l, sp.lonDeg);
		lua_setfield(l, -2, "lon");
		lua_pushnumber(l, sp.screenPos.x);
		lua_setfield(l, -2, "screenX");
		lua_pushnumber(l, sp.screenPos.y);
		lua_setfield(l, -2, "screenY");
		lua_pushboolean(l, sp.visible);
		lua_setfield(l, -2, "visible");
		lua_rawseti(l, -2, int(i) + 1);
	}
	lua_setfield(l, -2, "starports");

	if (psv->IsShipPinValid()) {
		lua_createtable(l, 0, 6);
		lua_pushnumber(l, psv->GetShipPinLat());
		lua_setfield(l, -2, "lat");
		lua_pushnumber(l, psv->GetShipPinLon());
		lua_setfield(l, -2, "lon");
		lua_pushnumber(l, psv->GetShipPinAltM());
		lua_setfield(l, -2, "altM");
		lua_pushnumber(l, psv->GetShipPinScreen().x);
		lua_setfield(l, -2, "screenX");
		lua_pushnumber(l, psv->GetShipPinScreen().y);
		lua_setfield(l, -2, "screenY");
		lua_pushboolean(l, psv->IsShipPinFrontFacing());
		lua_setfield(l, -2, "visible");
		lua_setfield(l, -2, "shipPos");
	}
	return 1;
}

static int l_game_set_planet_surface_light_mode(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetPlanetSurfaceView())
		return 0;
	const std::string mode = LuaPull<std::string>(l, 1);
	Pi::game->GetPlanetSurfaceView()->SetLightMode(
		mode == "SURVEY" ? PlanetSurfaceView::LightMode::SURVEY : PlanetSurfaceView::LightMode::LIVE_SUN);
	return 0;
}

static int l_game_set_planet_surface_spectral_mode(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetPlanetSurfaceView())
		return 0;
	Pi::game->GetPlanetSurfaceView()->SetSpectralMode(lua_toboolean(l, 1) != 0);
	return 0;
}

static int l_game_set_planet_surface_view_mode(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetPlanetSurfaceView())
		return 0;
	const std::string mode = LuaPull<std::string>(l, 1);
	PlanetSurfaceView::ViewMode vm = PlanetSurfaceView::ViewMode::OPTICAL;
	if (mode == "SPECTRAL")
		vm = PlanetSurfaceView::ViewMode::SPECTRAL;
	else if (mode == "ENHANCED")
		vm = PlanetSurfaceView::ViewMode::ENHANCED;
	Pi::game->GetPlanetSurfaceView()->SetViewMode(vm);
	return 0;
}

static int l_game_set_planet_surface_show_graticule(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetPlanetSurfaceView())
		return 0;
	Pi::game->GetPlanetSurfaceView()->SetShowGraticule(lua_toboolean(l, 1) != 0);
	return 0;
}

static int l_game_set_planet_surface_show_atmosphere(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetPlanetSurfaceView())
		return 0;
	Pi::game->GetPlanetSurfaceView()->SetShowAtmosphere(lua_toboolean(l, 1) != 0);
	return 0;
}

static int l_game_reset_planet_surface_camera(lua_State *l)
{
	if (Pi::game && Pi::game->GetPlanetSurfaceView())
		Pi::game->GetPlanetSurfaceView()->ResetCamera();
	return 0;
}

static int l_game_focus_planet_surface_coords(lua_State *l)
{
	if (!Pi::game || !Pi::game->GetPlanetSurfaceView())
		return 0;
	const double latDeg = luaL_checknumber(l, 1);
	const double lonDeg = luaL_checknumber(l, 2);
	Pi::game->GetPlanetSurfaceView()->FocusLatLon(latDeg, lonDeg);
	return 0;
}

static int l_game_clear_planet_surface_pin(lua_State *l)
{
	if (Pi::game && Pi::game->GetPlanetSurfaceView())
		Pi::game->GetPlanetSurfaceView()->ClearSelectedPin();
	return 0;
}

static int l_game_zoom_planet_surface(lua_State *l)
{
	if (Pi::game && Pi::game->GetPlanetSurfaceView()) {
		const double steps = luaL_checknumber(l, 1);
		Pi::game->GetPlanetSurfaceView()->ZoomBySteps(steps);
	}
	return 0;
}

static int l_game_select_planet_surface_at_cursor(lua_State *l)
{
	bool selected = false;
	if (Pi::game && Pi::game->GetPlanetSurfaceView())
		selected = Pi::game->GetPlanetSurfaceView()->SelectPinAtHover();
	lua_pushboolean(l, selected);
	return 1;
}

static int l_game_project_planet_surface_offset(lua_State *l)
{
	PlanetSurfaceView *psv = Pi::game ? Pi::game->GetPlanetSurfaceView() : nullptr;
	if (!psv) {
		lua_pushnil(l);
		return 1;
	}
	const double ox = luaL_checknumber(l, 1);
	const double oy = luaL_checknumber(l, 2);
	const double oz = luaL_checknumber(l, 3);
	vector2f sp(0.0f);
	bool front = false;
	if (!psv->ProjectRotatingOffset(vector3d(ox, oy, oz), sp, front)) {
		lua_pushnil(l);
		return 1;
	}
	lua_createtable(l, 0, 3);
	lua_pushboolean(l, front);
	lua_setfield(l, -2, "visible");
	lua_pushnumber(l, sp.x);
	lua_setfield(l, -2, "x");
	lua_pushnumber(l, sp.y);
	lua_setfield(l, -2, "y");
	return 1;
}

static const SystemBody *ResolveSystemBodyArg(lua_State *l, int idx)
{
	if (SystemBody *sb = LuaObject<SystemBody>::GetFromLua(idx))
		return sb;
	if (SystemPath *sp = LuaObject<SystemPath>::GetFromLua(idx)) {
		if (Pi::game && Pi::game->GetGalaxy()) {
			RefCountedPtr<StarSystem> sys = Pi::game->GetGalaxy()->GetStarSystem(*sp);
			if (sys)
				return sys->GetBodyByPath(*sp);
		}
	}
	return nullptr;
}

static void PushSurfacePOITable(lua_State *l, const SurfacePOI &poi, const SurfacePOIDelta &delta, const SystemBody *sb, bool revealAll)
{
	const bool isIdentified = revealAll || delta.scanned || delta.missionKnown;
	const bool isSearchArea = (poi.searchRadiusM > 0.0 && !delta.scanned && !delta.missionKnown);
	const double bodyR = sb ? sb->GetRadius() : 0.0;
	const vector3d exactPos = poi.unitDir * (bodyR + poi.elevationM);
	const vector3d dispDir = isSearchArea ? poi.searchUnitDir : poi.unitDir;
	const double dispLat = isSearchArea ? poi.searchLatDeg : poi.latDeg;
	const double dispLon = isSearchArea ? poi.searchLonDeg : poi.lonDeg;
	const double dispElev = isSearchArea ? poi.searchElevationM : poi.elevationM;
	const vector3d dispPos = dispDir * (bodyR + dispElev);

	lua_newtable(l);
	lua_pushinteger(l, poi.id);
	lua_setfield(l, -2, "id");
	lua_pushstring(l, SurfaceFeatureGenerator::KindToString(poi.kind));
	lua_setfield(l, -2, "kind");
	lua_pushstring(l, poi.orbitalClass.c_str());
	lua_setfield(l, -2, "orbitalClass");
	lua_pushboolean(l, isIdentified);
	lua_setfield(l, -2, "identified");
	if (isIdentified) {
		lua_pushstring(l, poi.name.c_str());
		lua_setfield(l, -2, "name");
		lua_pushstring(l, poi.description.c_str());
		lua_setfield(l, -2, "description");
		lua_pushstring(l, poi.biomeHint.c_str());
		lua_setfield(l, -2, "biomeHint");
	} else {
		lua_pushstring(l, poi.unidentifiedName.c_str());
		lua_setfield(l, -2, "name");
		lua_pushstring(l, poi.unidentifiedDescription.c_str());
		lua_setfield(l, -2, "description");
		lua_pushstring(l, "Unidentified Orbital Signature");
		lua_setfield(l, -2, "biomeHint");
	}
	lua_pushboolean(l, isSearchArea);
	lua_setfield(l, -2, "isSearchArea");
	lua_pushnumber(l, isSearchArea ? poi.searchRadiusM : 0.0);
	lua_setfield(l, -2, "searchRadiusM");
	lua_pushboolean(l, delta.discovered);
	lua_setfield(l, -2, "discovered");
	lua_pushboolean(l, delta.scanned);
	lua_setfield(l, -2, "scanned");
	lua_pushboolean(l, delta.missionKnown);
	lua_setfield(l, -2, "missionKnown");
	lua_pushnumber(l, dispLat);
	lua_setfield(l, -2, "latDeg");
	lua_pushnumber(l, dispLon);
	lua_setfield(l, -2, "lonDeg");
	lua_pushnumber(l, dispElev);
	lua_setfield(l, -2, "elevationM");
	lua_pushnumber(l, poi.radiusM);
	lua_setfield(l, -2, "radiusM");
	lua_pushnumber(l, isIdentified ? poi.plumeHeightM : 0.0);
	lua_setfield(l, -2, "plumeHeightM");
	lua_pushnumber(l, isIdentified ? poi.plumeTempK : 0.0);
	lua_setfield(l, -2, "plumeTempK");
	lua_pushnumber(l, isIdentified ? poi.cartographyBonusCr : 0.0);
	lua_setfield(l, -2, "cartographyBonusCr");
	lua_pushnumber(l, dispPos.x);
	lua_setfield(l, -2, "offsetX");
	lua_pushnumber(l, dispPos.y);
	lua_setfield(l, -2, "offsetY");
	lua_pushnumber(l, dispPos.z);
	lua_setfield(l, -2, "offsetZ");
	lua_pushnumber(l, dispDir.x);
	lua_setfield(l, -2, "unitX");
	lua_pushnumber(l, dispDir.y);
	lua_setfield(l, -2, "unitY");
	lua_pushnumber(l, dispDir.z);
	lua_setfield(l, -2, "unitZ");

	if (isSearchArea) {
		vector3d east, north;
		PlanetaryGeology::GetTangentBasis(poi.searchUnitDir, east, north);
		const vector3d edgePos = dispPos + east * poi.searchRadiusM;
		lua_pushnumber(l, edgePos.x);
		lua_setfield(l, -2, "searchEdgeX");
		lua_pushnumber(l, edgePos.y);
		lua_setfield(l, -2, "searchEdgeY");
		lua_pushnumber(l, edgePos.z);
		lua_setfield(l, -2, "searchEdgeZ");
	}

	lua_pushnumber(l, poi.latDeg);
	lua_setfield(l, -2, "exactLatDeg");
	lua_pushnumber(l, poi.lonDeg);
	lua_setfield(l, -2, "exactLonDeg");
	lua_pushnumber(l, poi.elevationM);
	lua_setfield(l, -2, "exactElevationM");
	lua_pushnumber(l, exactPos.x);
	lua_setfield(l, -2, "exactOffsetX");
	lua_pushnumber(l, exactPos.y);
	lua_setfield(l, -2, "exactOffsetY");
	lua_pushnumber(l, exactPos.z);
	lua_setfield(l, -2, "exactOffsetZ");

	if (Pi::game && Pi::game->GetPlayer() && Pi::game->GetSpace() && sb) {
		if (Body *b = Pi::game->GetSpace()->FindBodyForPath(&sb->GetPath())) {
			if (Frame *pf = Frame::GetFrame(b->GetFrame())) {
				FrameId rotId = pf->GetRotFrame();
				Player *pl = Pi::game->GetPlayer();
				if (rotId.valid() && (pl->GetFrame() == b->GetFrame() || pl->GetFrame() == rotId)) {
					double d = (pl->GetPositionRelTo(rotId) - exactPos).Length();
					lua_pushnumber(l, d);
					lua_setfield(l, -2, "playerDistM");
				}
			}
		}
	}
}

static int l_game_get_surface_pois_impl(lua_State *l, bool filterVisible)
{
	const SystemBody *sb = ResolveSystemBodyArg(l, 1);
	if (!sb) {
		lua_newtable(l);
		return 1;
	}
	bool bodyScanned = false;
	if (lua_gettop(l) >= 2 && lua_isboolean(l, 2))
		bodyScanned = lua_toboolean(l, 2);
	else if (sb->GetStarSystem())
		bodyScanned = sb->GetStarSystem()->HasBodySurfaceGlobe(sb);

	const Terrain *terrain = nullptr;
	if (Pi::game && Pi::game->GetSpace()) {
		if (Body *b = Pi::game->GetSpace()->FindBodyForPath(&sb->GetPath())) {
			if (b->IsType(ObjectType::TERRAINBODY)) {
				if (BaseSphere *bs = static_cast<TerrainBody *>(b)->GetBaseSphere())
					terrain = bs->GetTerrain();
			}
		}
	}

	const std::vector<SurfacePOI> pois = SurfaceFeatureGenerator::GetOrGeneratePOIs(sb, terrain);
	const SystemPath path = sb->GetPath();
	lua_newtable(l);
	int idx = 1;
	for (const auto &poi : pois) {
		SurfacePOIDelta delta = SurfaceFeatureGenerator::GetDelta(path, poi.id);
		if (filterVisible && !SurfaceFeatureGenerator::IsPOIVisible(poi, delta, bodyScanned))
			continue;
		PushSurfacePOITable(l, poi, delta, sb, !filterVisible);
		lua_rawseti(l, -2, idx++);
	}
	return 1;
}

static int l_game_get_surface_pois(lua_State *l)
{
	return l_game_get_surface_pois_impl(l, true);
}

static int l_game_get_all_surface_pois(lua_State *l)
{
	return l_game_get_surface_pois_impl(l, false);
}

static int l_game_mark_surface_poi_mission_known(lua_State *l)
{
	const SystemBody *sb = ResolveSystemBodyArg(l, 1);
	uint32_t poiId = static_cast<uint32_t>(luaL_checkinteger(l, 2));
	if (sb)
		SurfaceFeatureGenerator::MarkMissionKnown(sb->GetPath(), poiId);
	return 0;
}

void LuaGame::Register()
{
	lua_State *l = Lua::manager->GetLuaState();

	LUA_DEBUG_START(l);

	static const luaL_Reg l_methods[] = {
		{ "StartGame", l_game_start_game },
		{ "LoadGame", l_game_load_game },
		{ "CanLoadGame", l_game_can_load_game },
		{ "SaveGame", l_game_save_game },
		{ "DeleteSave", l_game_delete_save },
		{ "ListSaves", l_game_list_saves },
		{ "EndGame", l_game_end_game },
		{ "InHyperspace", l_game_in_hyperspace },
		{ "IsHardcore", l_game_is_hardcore },
		{ "SetHardcore", l_game_set_hardcore },
		{ "SaveGameStats", l_game_savegame_stats },
		{ "CurrentSaveVersion", l_game_current_save_version },

		{ "SwitchView", l_game_switch_view },
		{ "CurrentView", l_game_current_view },
		{ "SetView", l_game_set_view },
		{ "IsScreenshotMode", l_game_is_screenshot_mode },
		{ "ShouldSuppressEscMenu", l_game_should_suppress_esc_menu },
		{ "InspectBody", l_game_inspect_body },
		{ "ToggleObjectViewer", l_game_toggle_object_viewer },
		{ "IsPlanetInspectorEnabled", l_game_is_planet_inspector_enabled },
		{ "SetPlanetInspectorEnabled", l_game_set_planet_inspector_enabled },
		{ "GetDateTime", l_game_get_date_time },
		{ "GetPartsFromDateTime", l_game_get_parts_from_date_time },
		{ "GetInterpolatedTime", l_game_get_interpolated_time },
		{ "SetTimeAcceleration", l_game_set_time_acceleration },
		{ "GetTimeAcceleration", l_game_get_time_acceleration },
		{ "GetRequestedTimeAcceleration", l_game_get_requested_time_acceleration },
		{ "GetTimeAccelRate", l_game_get_time_accel_rate },
		{ "GetHyperspaceTravelledPercentage", l_game_get_hyperspace_travelled_percentage },
		{ "GetHyperspaceProgress", l_game_get_hyperspace_progress },
		{ "GetHyperspaceDuration", l_game_get_hyperspace_duration },
		{ "GetHyperspaceEndTime", l_game_get_hyperspace_end_time },
		{ "GetHyperspaceFlashAlpha", l_game_get_hyperspace_flash_alpha },
		{ "ScheduleHyperspaceDropout", l_game_schedule_hyperspace_dropout },
		{ "ClearScheduledHyperspaceDropout", l_game_clear_scheduled_hyperspace_dropout },

		{ "SetWorldCamType", l_game_set_world_cam_type },
		{ "GetWorldCamType", l_game_get_world_cam_type },
		{ "IsFreelookLocked", l_game_is_freelook_locked },
		{ "SetFreelookLocked", l_game_set_freelook_locked },
		{ "SetSurfaceScanOverlay", l_game_set_surface_scan_overlay },

		{ "GetConfigBool", l_game_get_config<bool> },
		{ "SetConfigBool", l_game_set_config<bool> },
		{ "GetConfigInt", l_game_get_config<int> },
		{ "SetConfigInt", l_game_set_config<int> },
		{ "GetConfigFloat", l_game_get_config<float> },
		{ "SetConfigFloat", l_game_set_config<float> },
		{ "GetConfigString", l_game_get_config<std::string> },
		{ "SetConfigString", l_game_set_config<std::string> },

		{ "GetFactions", l_game_get_factions },
		{ "GetFaction", l_game_get_faction },
		{ "SetSystemFaction", l_game_set_system_faction },
		{ "AdjustFactionRadius", l_game_adjust_faction_radius },
		{ "EliminateFaction", l_game_eliminate_faction },
		{ "IsFactionEliminated", l_game_is_faction_eliminated },
		{ "CreateDynamicFaction", l_game_create_dynamic_faction },
		{ "SetFactionHierarchy", l_game_set_faction_hierarchy },
		{ "GetOverriddenSystemsForFaction", l_game_get_overridden_systems_for_faction },
		{ "RefreshGalaxyBorders", l_game_refresh_galaxy_borders },
		{ "RegisterConstructedStation", l_game_register_constructed_station },
		{ "GetConstructedStations", l_game_get_constructed_stations },
		{ "GetSectorPaths", l_game_get_sector_paths },
		{ "OpenPlanetSurfaceView", l_game_open_planet_surface_view },
		{ "ClosePlanetSurfaceView", l_game_close_planet_surface_view },
		{ "GetPlanetSurfaceViewState", l_game_get_planet_surface_view_state },
		{ "SetPlanetSurfaceLightMode", l_game_set_planet_surface_light_mode },
		{ "SetPlanetSurfaceSpectralMode", l_game_set_planet_surface_spectral_mode },
		{ "SetPlanetSurfaceViewMode", l_game_set_planet_surface_view_mode },
		{ "SetPlanetSurfaceShowGraticule", l_game_set_planet_surface_show_graticule },
		{ "SetPlanetSurfaceShowAtmosphere", l_game_set_planet_surface_show_atmosphere },
		{ "ResetPlanetSurfaceCamera", l_game_reset_planet_surface_camera },
		{ "FocusPlanetSurfaceCoords", l_game_focus_planet_surface_coords },
		{ "ClearPlanetSurfacePin", l_game_clear_planet_surface_pin },
		{ "ZoomPlanetSurface", l_game_zoom_planet_surface },
		{ "SelectPlanetSurfaceAtCursor", l_game_select_planet_surface_at_cursor },
		{ "ProjectPlanetSurfaceOffset", l_game_project_planet_surface_offset },
		{ "GetSurfacePOIs", l_game_get_surface_pois },
		{ "GetAllSurfacePOIs", l_game_get_all_surface_pois },
		{ "MarkSurfacePOIMissionKnown", l_game_mark_surface_poi_mission_known },

		{ 0, 0 }
	};

	static const luaL_Reg l_attrs[] = {
		{ "player", l_game_attr_player },
		{ "system", l_game_attr_system },
		{ "systemView", l_game_attr_systemview },
		{ "sectorView", l_game_attr_sectorview },
		{ "time", l_game_attr_time },
		{ "paused", l_game_attr_paused },
		{ 0, 0 }
	};

	lua_getfield(l, LUA_REGISTRYINDEX, "CoreImports");
	LuaObjectBase::CreateObject(l_methods, l_attrs, 0);
	lua_setfield(l, -2, "Game");
	lua_pop(l, 1);

	LUA_DEBUG_END(l, 0);
}
