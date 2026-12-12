// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "CargoBody.h"
#include "EnumStrings.h"
#include "Frame.h"
#include "Game.h"
#include "HyperspaceCloud.h"
#include "Lua.h"
#include "LuaEvent.h"
#include "LuaObject.h"
#include "LuaTable.h"
#include "LuaVector.h"
#include "Missile.h"
#include "Pi.h"
#include "Planet.h"
#include "Player.h"
#include "SectorView.h"
#include "Ship.h"
#include "ShipAICmd.h"
#include "ShipType.h"
#include "Space.h"
#include "SpaceStation.h"
#include "galaxy/RingStyle.h"
#include "galaxy/SystemBody.h"
#include "ship/GunManager.h"
#include "ship/PlayerShipController.h"
#include "ship/PrecalcPath.h"
#include "ship/SublightBooster.h"
#include "ship/SupercruiseController.h"
#include "ship/Visibility.h"
#include "lua.h"

/*
 * Class: Ship
 *
 * Class representing a ship. Inherits from <ModelBody>.
 */

/*
 * Group: Methods
 */

/*
 * Method: IsPlayer
 *
 * Determines if the ship is the player ship
 *
 * > isplayer = ship:IsPlayer()
 *
 * Returns:
 *
 *   isplayer - true if the ship is the player, false otherwise
 *
 * Example:
 *
 * > if Game.player:IsPlayer() then
 * >     print("this is the player")
 * > end
 */
static int l_ship_is_player(lua_State *l)
{
	lua_pushboolean(l, false);
	return 1;
}

/* Method: SetShipType
 *
 * Replaces the ship with a new ship of the specified type.
 *
 * > ship:SetShipType(newtype)
 *
 * Parameters:
 *
 *   newtype - the name of the ship
 *
 * Example:
 *
 * > ship:SetShipType('sirius_interdictor')
 */
static int l_ship_set_type(lua_State *l)
{
	LUA_DEBUG_START(l);

	Ship *s = LuaObject<Ship>::CheckFromLua(1);

	const char *type = luaL_checkstring(l, 2);
	if (!ShipType::Get(type))
		luaL_error(l, "Unknown ship type '%s'", type);

	s->SetShipType(type);
	s->UpdateEquipStats();

	LUA_DEBUG_END(l, 0);

	return 0;
}

/* Method: GetShipType
 *
 * Returns a string describing the ship type
 *
 * > local shiptype = ship:GetShipType()
 */
static int l_ship_get_ship_type(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetShipType()->name.c_str());
	return 1;
}

/* Method: GetShipClass
 *
 * Returns a string describing the ship class
 *
 * > local shipclass = ship:GetShipClass()
 */
static int l_ship_get_ship_class(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetShipType()->shipClass.c_str());
	return 1;
}

/*
 * Method: SetHullPercent
 *
 * Sets the hull mass of the ship to the given precentage of its maximum.
 *
 * > ship:SetHullPercent(percent)
 *
 * Setting the hull percentage to 0 will not destroy the ship until it takes
 * damage.
 *
 * Parameters:
 *
 *   percent - optional. A number from 0 to 100. Less then 0 will use 0 and
 *             greater than 100 will use 100. Defaults to 100.
 *
 * Example:
 *
 * > ship:SetHullPercent(3.14)
 */
static int l_ship_set_hull_percent(lua_State *l)
{
	LUA_DEBUG_START(l);

	Ship *s = LuaObject<Ship>::CheckFromLua(1);

	float percent = 100;
	if (lua_isnumber(l, 2)) {
		percent = float(luaL_checknumber(l, 2));
		if (percent < 0.0f || percent > 100.0f) {
			pi_lua_warn(l,
				"argument out of range: Ship{%s}:SetHullPercent(%g)",
				s->GetLabel().c_str(), percent);
		}
	}

	s->SetPercentHull(percent);

	LUA_DEBUG_END(l, 0);

	return 0;
}

/*
 * Method: SetFuelPercent
 *
 * Sets the thruster fuel tank of the ship to the given precentage of its maximum.
 *
 * > ship:SetFuelPercent(percent)
 *
 * Parameters:
 *
 *   percent - optional. A number from 0 to 100. Less then 0 will use 0 and
 *             greater than 100 will use 100. Defaults to 100.
 *
 * Example:
 *
 * > ship:SetFuelPercent(50)
 */
static int l_ship_set_fuel_percent(lua_State *l)
{
	LUA_DEBUG_START(l);

	Ship *s = LuaObject<Ship>::CheckFromLua(1);

	double percent = 100;
	if (lua_isnumber(l, 2)) {
		percent = luaL_checknumber(l, 2);
		if (percent < 0.0 || percent > 100.0) {
			pi_lua_warn(l,
				"argument out of range: Ship{%s}:SetFuelPercent(%g)",
				s->GetLabel().c_str(), percent);
		}
	}

	s->SetFuel(percent / 100.0);
	s->UpdateFuelStats();
	s->Properties().Set("fuel", s->GetFuel() * 100.0);
	// This is required for the fuel to properly update when the game is paused.
	// Without this we can sell fuel indefinitely, or buy fuel without receiving
	// anything. This is a workaround - the proper fix is to prevent interactions
	// with stations while the game is paused.
	s->TimeStepUpdate(0.0);

	LUA_DEBUG_END(l, 0);

	return 0;
}

/*
 * Method: Explode
 *
 * Destroys the ship in an explosion
 *
 * > ship:Explode()
 */
static int l_ship_explode(lua_State *l)
{
	LUA_DEBUG_START(l);

	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:Explode() cannot be called on a ship in hyperspace");

	if (lua_gettop(l) >= 2 && lua_isstring(l, 2)) {
		std::string cause = lua_tostring(l, 2);
		s->RecordCollision(nullptr, cause, 0.0);
	}
	s->Explode();

	LUA_DEBUG_END(l, 0);
	return 0;
}

/*
 * Method: GetSkin
 *
 * Get the current skin object of the ship.
 *
 * > ship:GetSkin()
 *
 * Parameters:
 *
 *
 *
 * Example:
 *
 * > ship:GetSkin()
 *
 * Status:
 *
 *  experimental
 */
static int l_ship_get_skin(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaObject<SceneGraph::ModelSkin>::PushToLua(s->GetSkin());
	return 1;
}

/*
 * Method: SetSkin
 *
 * Set the skin of the ship.
 *
 * > ship:SetSkin(skin)
 *
 * Parameters:
 *
 *   skin - the skin object of the ship
 *   this can be created using SceneGraph.ModelSkin.New()
 *
 * Example:
 *
 * > ship:GetSkin(skin)
 *
 * Status:
 *
 *  experimental
 */
static int l_ship_set_skin(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const SceneGraph::ModelSkin *skin = LuaObject<SceneGraph::ModelSkin>::CheckFromLua(2);
	s->SetSkin(*skin);
	return 0;
}

/*
 * Method: SetPattern
 *
 * Changes the pattern used for texturing the ship.
 *
 * > ship:SetPattern(num)
 *
 * Parameters:
 *
 *   num - the pattern number
 *
 * Example:
 *
 * > ship:SetPattern(5)
 *
 * Status:
 *
 *  experimental
 */
static int l_ship_set_pattern(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	unsigned int num = lua_tointeger(l, 2);
	SceneGraph::Model *model = s->GetModel();
	if (model && model->SupportsPatterns()) {
		if (num > model->GetNumPatterns() - 1)
			return luaL_error(l, "This pattern does not exist for this ship");

		s->SetPattern(num);
	}
	return 0;
}

/*
 * Method: SetLabel
 *
 * Changes the ship's label text. This is the text that appears beside the
 * ship in the HUD.
 *
 * > ship:SetLabel(newlabel)
 *
 * Parameters:
 *
 *   newlabel - the new label
 *
 * Example:
 *
 * > ship:SetLabel("AB-1234")
 */
static int l_ship_set_label(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const std::string label(luaL_checkstring(l, 2));
	s->SetLabel(label);
	return 0;
}

/*
 * Method: SetShipName
 *
 * Changes the ship's name text.
 * This is the name text that appears beside the ship in the HUD.
 *
 * > ship:SetShipName(newShipName)
 *
 * Parameters:
 *
 *   newShipName - the new name of the ship
 *
 * Example:
 *
 * > ship:SetShipName("Boris")
 */
static int l_ship_set_ship_name(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const std::string shipname(luaL_checkstring(l, 2));
	s->SetShipName(shipname);
	return 0;
}

/*
 * Method: SpawnCargo
 *
 * Spawns a container right next to the ship.
 *
 * > success = ship:SpawnCargo(item, lifeTime)
 *
 * Parameters:
 *
 *  item - the item to put in the container.
 *
 *  lifeTime - optional. time in seconds until self destruct. Setting
 *             to 0 sec means no self destruct while player is in system.
 *
 * Result:
 *
 *   success: true if the container was spawned, false otherwise.
 *
 * Example:
 *
 * > Game.player:SpawnCargo(Commodities.hydrogen, 0)
 * > Game.player:SpawnCargo(Commodities.hydrogen)
 */
static int l_ship_spawn_cargo(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (!lua_istable(l, 2)) {
		lua_pushboolean(l, false);
	}

	CargoBody *c_body;
	const char *model;

	lua_getfield(l, 2, "model_name");
	if (lua_isstring(l, -1))
		model = lua_tostring(l, -1);
	else
		model = "cargo";

	float lifeTime = LuaPull<float>(l, 3, 86400); // default time of 1 day in seconds
	uint32_t quantity = LuaPull<uint32_t>(l, 4, 1); // default quantity of 1
	c_body = new CargoBody(model, LuaRef(l, 2), lifeTime, quantity);

	// ownership of c_body passes to SpawnCargo
	lua_pushboolean(l, s->SpawnCargo(c_body));

	return 1;
}

/*
 * Method: GetDockedWith
 *
 * Get the station that the ship is currently docked with
 *
 * > station = ship:GetDockedWith()
 *
 * Return:
 *
 *   station - a <SpaceStation> object for the station, or nil if the ship is
 *             not docked
 */
static int l_ship_get_docked_with(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetFlightState() != Ship::DOCKED) return 0;
	LuaObject<SpaceStation>::PushToLua(s->GetDockedWith());
	return 1;
}

/*
 * Method: SetDockedWith
 *
 * Set the station as docked with the given space station. May not work properly if the ship is already docked.
 *
 * > success = ship:SetDockedWith(station)
 *
 * Parameters:
 *
 *   station - a SpaceStation to dock the current ship with
 *
 * Return:
 *
 *   success - a boolean indicating whether the current ship was able to be docked at the station
 */
static int l_ship_set_docked_with(lua_State *l)
{
	Ship *ship = LuaObject<Ship>::CheckFromLua(1);
	SpaceStation *station = LuaObject<SpaceStation>::CheckFromLua(2);

	int port = station->GetFreeDockingPort(ship); // pass in the ship to get a port we fit into
	if (port < 0) {
		lua_pushboolean(l, false);
		return 1;
	}

	ship->SetFrame(station->GetFrame());
	ship->SetDockedWith(station, port);
	lua_pushboolean(l, true);
	return 1;
}

/*
 * Method: Undock
 *
 * Undock from the station currently docked with
 *
 * > success = ship:Undock()
 *
 * <Event.onShipUndocked> will be triggered once undocking is complete
 *
 * Return:
 *
 *   success - true if ship is undocking, false if the ship is unable to undock,
 *             probably because another ship is currently undocking
 */
static int l_ship_undock(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (!s->GetDockedWith())
		luaL_error(l, "Can't undock if not already docked");
	bool undocking = s->Undock();
	lua_pushboolean(l, undocking);
	return 1;
}

/* Method: TakeoverUndocking
 *
 * Cancel automated undocking procedure and take over manual flight control immediately.
 *
 * > success = ship:TakeoverUndocking()
 *
 * Return:
 *   success - true if ship took over flight control
 */
static int l_ship_takeover_undocking(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	bool ok = s->TakeoverUndocking();
	lua_pushboolean(l, ok);
	return 1;
}

/* Method: IsTakingOff
 *
 * Check if the ship is currently undergoing vertical takeoff liftoff.
 *
 * > takingOff = ship:IsTakingOff()
 *
 * Return:
 *   takingOff - true if ship is in vertical takeoff liftoff
 */
static int l_ship_is_taking_off(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	bool takingOff = false;
	if (s->IsType(ObjectType::PLAYER)) {
		takingOff = static_cast<Player *>(s)->IsTakingOff();
	}
	lua_pushboolean(l, takingOff);
	return 1;
}

/* Method: IsTakeoffFromStation
 *
 * Check if the current automated vertical liftoff originated from a station pad.
 *
 * > fromStation = ship:IsTakeoffFromStation()
 *
 * Return:
 *   fromStation - true if the active liftoff originated from a station pad
 */
static int l_ship_is_takeoff_from_station(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	bool fromStation = false;
	if (s->IsType(ObjectType::PLAYER)) {
		fromStation = static_cast<Player *>(s)->IsTakeoffFromStation();
	}
	lua_pushboolean(l, fromStation);
	return 1;
}

/* Method: BlastOff
 *
 * Blast off if landed on a surface.
 *
 */
static int l_ship_blast_off(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (!s->IsLanded())
		luaL_error(l, "Can't blast off if not already landed");
	s->Blastoff();
	return 0;
}

/* Method: SpawnMissile
 *
 * Spawn a missile near the ship.
 *
 * > missile = ship:SpawnMissile(stats, target)
 *
 * Parameters:
 *
 *   shiptype - A table containing information about the missile type.
 *              The table must contain a ship type identifier and information about the missile warhead.
 *
 *   target - an optional <Body> to fire the missile at
 *
 * Return:
 *
 *   missile - The missile spawned, or nil if it was unsuccessful.
 */
static int l_ship_spawn_missile(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaTable stats = LuaTable(l, 2);
	Body *target = LuaPull<Body *>(l, 3, nullptr);

	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:SpawnMissile() cannot be called on a ship in hyperspace");

	if (stats.Get<std::string_view>("shipType", {}).empty())
		return luaL_error(l, "Ship:SpawnMissile() is missing a shipType value in the passed missile table!");

	MissileDef def = {};

	def.shipType = stats.Get<StringName>("shipType");
	def.fuzeRadius = stats.Get("fuzeRadius", def.fuzeRadius);
	def.warheadSize = stats.Get("warheadSize", def.warheadSize);
	def.effectiveRadius = stats.Get("effectiveRadius", def.effectiveRadius);
	def.chargeEffectiveness = stats.Get("chargeEffectiveness", def.chargeEffectiveness);
	def.ecmResist = stats.Get("ecmResist", def.ecmResist);

	const ShipType *type = ShipType::Get(def.shipType.c_str());
	if (!type || type->tag != ShipType::TAG_MISSILE) {
		return luaL_error(l, "Ship type '%s' is not a valid missile type", def.shipType.c_str());
	}

	Missile *missile = s->SpawnMissile(def, target);
	if (missile)
		LuaObject<Missile>::PushToLua(missile);
	else
		lua_pushnil(l);
	return 1;
}

/* Method: UseECM
 *
 * Activates ECM of ship, destroying nearby missile with probability
 * proportional to proximity.
 *
 * > success, recharge_wait = Ship:UseECM()
 *
 * Return:
 *
 *   success - is true or false depending on if the ECM was activated
 *             or not. False indicating wither it is not fully
 *             recharged, or there is no ECM to activate.
 *
 *   recharge_wait - time left to recharge.
 */
static int l_ship_use_ecm(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:UseECM() cannot be called on a ship in hyperspace");

	Ship::ECMResult result = s->UseECM();

	float recharge;

	if (result == Ship::ECMResult::ECM_ACTIVATED) {
		recharge = s->GetECMRechargeRemain();
		lua_pushboolean(l, true);
		lua_pushnumber(l, recharge);
	} else if (result == Ship::ECMResult::ECM_RECHARGING) {
		recharge = s->GetECMRechargeRemain();
		lua_pushboolean(l, false);
		lua_pushnumber(l, recharge);
	} else if (result == Ship::ECMResult::ECM_NOT_INSTALLED) {
		lua_pushboolean(l, false);
		lua_pushnil(l);
	}

	return 2;
}

static int l_ship_is_ecm_ready(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush<bool>(l, is_equal_exact(s->GetECMRechargeRemain(), 0.0));
	return 1;
}

static int l_ship_set_hardpoints_deployed(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	bool deployed = lua_toboolean(l, 2);
	s->SetHardpointsDeployed(deployed);
	return 0;
}

static int l_ship_toggle_hardpoints(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->ToggleHardpoints());
	return 1;
}

static int l_ship_are_hardpoints_deployed(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->AreHardpointsDeployed());
	return 1;
}

static int l_ship_are_hardpoints_ready(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->AreHardpointsReady());
	return 1;
}

static int l_ship_get_hardpoint_deploy_progress(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, s->GetHardpointDeployProgress());
	return 1;
}

static int l_ship_set_power_offline_state(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	bool fsdOff = lua_toboolean(l, 2);
	float shieldMult = float(luaL_optnumber(l, 3, 1.0));
	bool ecmOff = lua_toboolean(l, 4);
	bool pdOff = lua_toboolean(l, 5);
	bool chaffOff = lua_toboolean(l, 6);
	bool hsOff = lua_toboolean(l, 7);
	float thermalMult = float(luaL_optnumber(l, 8, 1.0));
	bool thrusterOff = lua_toboolean(l, 9);
	bool sensorOff = lua_toboolean(l, 10);
	float poweredDrawMW = float(luaL_optnumber(l, 11, 0.0));
	s->SetPowerOfflineState(fsdOff, shieldMult, ecmOff, pdOff, chaffOff, hsOff, thermalMult, thrusterOff, sensorOff, poweredDrawMW);
	return 0;
}

static int l_ship_deploy_chaff(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	int res = s->DeployChaff();
	lua_pushboolean(l, res == Ship::CM_OK);
	lua_pushinteger(l, res);
	return 2;
}

static int l_ship_is_chaff_active(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsChaffActive());
	return 1;
}

static int l_ship_get_chaff_cooldown(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, s->GetChaffCooldown());
	return 1;
}

static int l_ship_get_chaff_ammo(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushinteger(l, s->GetChaffAmmo());
	lua_pushinteger(l, s->GetChaffAmmoMax());
	return 2;
}

static int l_ship_deploy_heatsink(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	int res = s->DeployHeatSink();
	lua_pushboolean(l, res == Ship::CM_OK);
	lua_pushinteger(l, res);
	return 2;
}

static int l_ship_is_heatsink_active(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsHeatSinkActive());
	return 1;
}

static int l_ship_get_heatsink_cooldown(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, s->GetHeatSinkCooldown());
	return 1;
}

static int l_ship_get_heatsink_ammo(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushinteger(l, s->GetHeatSinkAmmo());
	lua_pushinteger(l, s->GetHeatSinkAmmoMax());
	return 2;
}

static int l_ship_restock_countermeasures(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	s->RestockCountermeasures();
	return 0;
}

static int l_ship_is_ecm_jammed(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsEcmJammed());
	return 1;
}

static int l_ship_is_ecm_power_offline(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsEcmPowerOffline());
	return 1;
}

static int l_ship_is_pd_power_offline(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsPointDefensePowerOffline());
	return 1;
}

static int l_ship_is_thrusters_power_offline(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsThrustersPowerOffline());
	return 1;
}

static int l_ship_is_sensors_power_offline(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsSensorsPowerOffline());
	return 1;
}

static int l_ship_are_sensors_disabled(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->AreSensorsDisabled());
	return 1;
}

/*
 * Method: GetDurationForDistance
 *
 *   Calculating the duration of the flight of a given ship at a specified distance.
 *   Assumed that at the beginning and at the end of the travel the speed is 0.
 *
 * > duration = ship:GetDurationForDistance(distance)
 *
 * Parameters:
 *
 *   distance - length, in meters
 *
 * Result:
 *
 *   duration - travel time, in seconds.
 *
 */
static int l_ship_get_duration_for_distance(lua_State *l)
{
	Ship *ship = LuaObject<Ship>::CheckFromLua(1);
	double distance = LuaPull<double>(l, 2);
	const ShipType *st = ship->GetShipType();
	const shipstats_t ss = ship->GetStats();
	PrecalcPath pp(
		distance, // distance
		0.0,	  // velocity at start
		st->effectiveExhaustVelocity,
		st->linThrust[THRUSTER_FORWARD],
		st->linAccelerationCap[THRUSTER_FORWARD],
		1000 * (ss.static_mass + ss.fuel_tank_mass_left), // 100% mass of the ship
		1000 * ss.fuel_tank_mass_left * 0.8,			  // multipied to 0.8 have fuel reserve
		0.85);											  // braking margin
	LuaPush<double>(l, pp.getFullTime());
	return 1;
}

/*
 * Method: InitiateHyperjumpTo
 *
 *   Ready the ship to jump to the given system. This does not perform
 *   any check regarding hyperdrive class, range, fuel. Nor does it
 *   respect minimum legal distance for hyperjump. For those features use
 *   <Ship.HyperjumpTo> instead.
 *
 * > status = ship:InitiateHyperjumpTo(path, warmup, duration, sounds, checks)
 *
 * Parameters:
 *
 *   path - a <SystemPath> for the destination system
 *
 *   warmup - the time, in seconds, needed for the engines to warm up.
 *            Minimum time is one second, for safety reasons.
 *
 *   duration - travel time, in seconds.
 *
 *   sounds - a table of sounds, of the form:
 *            {
 *                warmup = "Hyperdrive_Charge",
 *                abort = "Hyperdrive_Abort",
 *                jump = "Hyperdrive_Jump",
 *            }
 *            The values refer to sound-effects under the data/sounds/ directory.
 *
 *   checks - optional. A function that doesn't take any parameter and returns
 *            true as long as all the conditions for hyperspace are met.
 *
 * Result:
 *
 *   status - a <Constants.ShipJumpStatus> string that tells if the ship can
 *            hyperspace and if not, describes the reason
 */
static int l_ship_initiate_hyperjump_to(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	SystemPath *dest = LuaObject<SystemPath>::CheckFromLua(2);
	int warmup_time = lua_tointeger(l, 3);
	int duration = lua_tointeger(l, 4);

	HyperdriveSoundsTable sounds;
	if (lua_gettop(l) >= 5 && lua_istable(l, 5)) {
		LuaTable t(l, 5);
		sounds.warmup_sound = t.Get("warmup", "Hyperdrive_Charge");
		sounds.abort_sound = t.Get("abort", "Hyperdrive_Abort");
		sounds.jump_sound = t.Get("jump", "Hyperdrive_Jump");
	} else {
		return luaL_error(l, "Ship:InitiateHyperjumpTo() requires a sound table in argument 5.");
	}

	LuaRef checks;
	if (lua_gettop(l) >= 6)
		checks = LuaRef(l, 6);

	Ship::HyperjumpStatus status = s->InitiateHyperjumpTo(*dest, warmup_time, duration, sounds, checks);

	lua_pushstring(l, EnumStrings::GetString("ShipJumpStatus", status));
	return 1;
}

static int l_ship_initiate_emergency_hyperjump(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	int warmup_time = lua_tointeger(l, 2);

	HyperdriveSoundsTable sounds;
	if (lua_gettop(l) >= 3 && lua_istable(l, 3)) {
		LuaTable t(l, 3);
		sounds.warmup_sound = t.Get("warmup", "Hyperdrive_Charge");
		sounds.abort_sound = t.Get("abort", "Hyperdrive_Abort");
		sounds.jump_sound = t.Get("jump", "Hyperdrive_Jump");
	} else {
		return luaL_error(l, "Ship:InitiateEmergencyHyperjump() requires a sound table in argument 3.");
	}

	LuaRef checks;
	if (lua_gettop(l) >= 4)
		checks = LuaRef(l, 4);

	Ship::HyperjumpStatus status = s->InitiateEmergencyHyperjump(warmup_time, sounds, checks);
	lua_pushstring(l, EnumStrings::GetString("ShipJumpStatus", status));
	return 1;
}

static int l_ship_is_emergency_hyperjump(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsEmergencyHyperjump());
	return 1;
}

static int l_ship_set_hyperspace_duration(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	double duration = luaL_checknumber(l, 2);
	s->SetHyperspaceDuration(duration);
	return 0;
}

/*
 * Method: AbortHyperjump
 *
 *   Abort the upcoming hyperjump
 *
 * > ship:AbortHyperjump()
 */
static int l_ship_abort_hyperjump(lua_State *l)
{
	LuaObject<Ship>::CheckFromLua(1)->AbortHyperjump();
	return 0;
}

/*
 * Method: Create
 *
 *   Create a new ship object by type id (string)
 *   The ship is not added to space.
 *   The object is completely controlled by lua.
 *
 * > ship = ship:Create(ship_id)
 *
 * Parameters:
 *
 *   ship_id - The internal id of the ship type.
 *
 * Result:
 *
 *   ship - new ship object
 */
static int l_ship_create(lua_State *l)
{
	auto name = LuaPull<std::string>(l, 1);
	LuaObject<Ship>::CreateInLua(name);
	return 1;
}

/*
 * Method: GetInvulnerable
 *
 * Find out whether a ship can take damage or not.
 *
 * > is_invulnerable = ship:GetInvulnerable()
 *
 * Return:
 *
 *   is_invulnerable - boolean; true if the ship is invulnerable to damage
 */
static int l_ship_get_invulnerable(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsInvulnerable());
	return 1;
}

/*
 * Method: SetInvulnerable
 *
 * Make a ship invulnerable to damage (or not).
 * Note: Invulnerability is not currently stored in the save game.
 *
 * > ship:SetInvulnerable(true)
 */
static int l_ship_set_invulnerable(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	luaL_checkany(l, 2);
	s->SetInvulnerable(lua_toboolean(l, 2));
	return 0;
}

/* Method: GetWheelState
 *
 * Return the current state of the landing gear.
 *
 * Returns:
 *
 *    Return 0.0 if the landing gear is currently up, 1.0 if it is down,
 *    and a value in between if it is moving.
 *
 */
static int l_ship_get_wheel_state(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, s->GetWheelState());
	return 1;
}

/* Method: GetFlightState
 *
 * Return the current flight state of a ship as a string.
 *
 * Returns:
 *
 *    One of
 *        - FLYING
 *        - DOCKING
 *        - UNDOCKING
 *        - DOCKED
 *        - LANDED
 *        - JUMPING
 *        - HYPERSPACE
 *
 */
static int l_ship_get_flight_state(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, EnumStrings::GetString("ShipFlightState", s->GetFlightState()));
	return 1;
}

/* Method: GetFlightControlState
 *
 * Return the current flight control state.
 *
 * > local state = ship:GetFlightControlState()
 *
 * Returns:
 *
 *    the current flight control state as a string, one of
 *        - CONTROL_MANUAL
 *        - CONTROL_FIXSPEED
 *        - CONTROL_FIXHEADING_FORWARD
 *        - CONTROL_FIXHEADING_BACKWARD
 *        - CONTROL_FIXHEADING_NORMAL
 *        - CONTROL_FIXHEADING_ANTINORMAL
 *        - CONTROL_FIXHEADING_RADIALLY_INWARD
 *        - CONTROL_FIXHEADING_RADIALLY_OUTWARD
 *        - CONTROL_FIXHEADING_KILLROT
 *        - CONTROL_AUTOPILOT
 *
 */
static int l_ship_get_flight_control_state(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, EnumStrings::GetString("ShipControllerFlightControlState", s->GetController()->GetFlightControlState()));
	return 1;
}

/* Method: SetFlightControlState
 *
 * Set the ship's flight control state.
 *
 * > ship:SetFlightControlState("CONTROL_MANUAL")
 *
 * Parameters:
 *
 *    state - the new flight control state as a string, one of
 *        - CONTROL_MANUAL
 *        - CONTROL_FIXSPEED
 *        - CONTROL_FIXHEADING_FORWARD
 *        - CONTROL_FIXHEADING_BACKWARD
 *        - CONTROL_FIXHEADING_NORMAL
 *        - CONTROL_FIXHEADING_ANTINORMAL
 *        - CONTROL_FIXHEADING_RADIALLY_INWARD
 *        - CONTROL_FIXHEADING_RADIALLY_OUTWARD
 *        - CONTROL_FIXHEADING_KILLROT
 *        - CONTROL_AUTOPILOT
 *
 */
static int l_ship_set_flight_control_state(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	FlightControlState state = static_cast<FlightControlState>(
		EnumStrings::GetValue("ShipControllerFlightControlState", luaL_checkstring(l, 2)));

	s->GetController()->SetFlightControlState(state);
	return 0;
}

/* Method: GetCruiseSpeed
 *
 * Return the current cruise speed in m/s.
 *
 * local speed = ship:GetCruiseSpeed()
 *
 * Returns:
 *
 *    the current cruise speed in m/s or nil if not in cruise speed mode.
 *
 */
static int l_ship_get_cruise_speed(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetController()->GetFlightControlState() == CONTROL_FIXSPEED)
		LuaPush(l, s->GetController()->GetCruiseSpeed());
	else
		lua_pushnil(l);
	return 1;
}

/* Method: GetFollowTarget
 *
 * Return the current follow target of the ship.
 *
 * Returns:
 *
 *    The <Body> of the current follow target or nil.
 *
 */
static int l_ship_get_follow_target(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Body *t = s->GetController()->GetFollowTarget();
	/*
	if (s->GetType() == ObjectType::PLAYER && t == nullptr) {
		FrameId fId = s->GetFrame();
		Frame *f = Frame::GetFrame(fId);
		if (f)
			t = f->GetBody();
	}
	*/
	if (t)
		LuaObject<Body>::PushToLua(t);
	else
		lua_pushnil(l);
	return 1;
}

/* Method: ToggleWheelState
 *
 * If the landing gear of the ship is up, start lowering it, and vice versa.
 *
 * > ship:ToggleWheelState()
 *
 */
static int l_ship_toggle_wheel_state(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	s->SetWheelState(is_equal_exact(s->GetWheelState(), 0.0f));
	return 0;
}

static int l_ship_get_beacons_enabled(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetBeaconsEnabled());
	return 1;
}

static int l_ship_set_beacons_enabled(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	s->SetBeaconsEnabled(lua_toboolean(l, 2) != 0);
	return 0;
}

static int l_ship_toggle_beacons(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const bool next = !s->GetBeaconsEnabled();
	s->SetBeaconsEnabled(next);
	lua_pushboolean(l, next);
	return 1;
}

static int l_ship_get_forward_lights_enabled(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetForwardLightsEnabled());
	return 1;
}

static int l_ship_set_forward_lights_enabled(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	s->SetForwardLightsEnabled(lua_toboolean(l, 2) != 0);
	return 0;
}

static int l_ship_toggle_forward_lights(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const bool next = !s->GetForwardLightsEnabled();
	s->SetForwardLightsEnabled(next);
	lua_pushboolean(l, next);
	return 1;
}

static int l_ship_get_landing_lights_enabled(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetLandingLightsEnabled());
	return 1;
}

static int l_ship_set_landing_lights_enabled(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	s->SetLandingLightsEnabled(lua_toboolean(l, 2) != 0);
	return 0;
}

static int l_ship_toggle_landing_lights(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const bool next = !s->GetLandingLightsEnabled();
	s->SetLandingLightsEnabled(next);
	lua_pushboolean(l, next);
	return 1;
}

/*
 * Method: GetVelocity
 *
 * Get the ships velocity
 *
 * > ship:GetVelocity()
 */
static int l_ship_get_velocity(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	vector3d v = s->GetVelocity();
	LuaPush<vector3d>(l, v);
	return 1;
}

/*
 * Method: GetPosition
 *
 * Get the ship's position
 *
 * > ship:GetPosition()
 */
static int l_ship_get_position(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	vector3d v = s->GetPosition();
	lua_newtable(l);
	pi_lua_settable(l, "x", v.x);
	pi_lua_settable(l, "y", v.y);
	pi_lua_settable(l, "z", v.z);
	return 1;
}

/* Method: GetHullTemperature
 *
 * Return the current hull temperature (0.0 - 1.0).
 *
 * Returns:
 *
 *    the hull temperature (0.0 - 1.0)
 *
 */
static int l_ship_get_hull_temperature(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetHullTemperature());
	return 1;
}

/* Method: GetGunTemperature
 *
 * Get a gun's temperature (0.0 - 1.0).
 *
 * Parameters:
 *
 *    gun_index - the index of the gun (0 for front, 1 for rear)
 *
 * Returns:
 *
 *    the gun's current temperature (0.0 - 1.0)
 *
 */
static int l_ship_get_gun_temperature(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	int gun = luaL_checkinteger(l, 2);
	LuaPush(l, s->GetComponent<GunManager>()->GetGroupTemperatureState(gun));
	return 1;
}

/* Method: GetHullPercent
 *
 * Return the current percentage of hull left (0.0 - 1.0).
 *
 * Returns:
 *
 *    the current hull (0.0 - 1.0)
 *
 */
static int l_ship_get_hull_percent(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetPercentHull());
	return 1;
}

/* Method: GetShieldPercent
 *
 * Return the current percentage of shield left (0.0 - 1.0) or nil if no shield.
 *
 * Returns:
 *
 *    the current shield (0.0 - 1.0) or nil
 *
 */
static int l_ship_get_shields_percent(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	double shields = s->GetPercentShields();
	if (s->GetStats().shield_mass <= 0)
		lua_pushnil(l);
	else
		lua_pushnumber(l, shields);
	return 1;
}

static int l_ship_get_atmospheric_pressure_limit(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, double(s->GetAtmosphericPressureLimit()));
	return 1;
}

/* Method: IsDocked
 *
 * Return true if the ship is docked.
 *
 * Returns:
 *
 *    true if the ship is docked
 *
 */
static int l_ship_is_docked(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsDocked());
	return 1;
}

/* Method: IsLanded
 *
 * Return true if the ship is landed.
 *
 * Returns:
 *
 *    true if the ship is landed
 *
 */
static int l_ship_is_landed(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsLanded());
	return 1;
}

/* Method: GetHyperspaceCountdown
 *
 * Return the current hyperspace countdown in seconds.
 *
 * Returns:
 *
 *    the current hyperspace countdown in seconds.
 *
 */
static int l_ship_get_hyperspace_countdown(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetHyperspaceCountdown());
	return 1;
}

/* Method: GetHyperspaceDestination
 *
 * Return the current hyperspace destination.
 *
 * Returns:
 *
 *    path - the <SystemPath> of the destination
 *    name - a string of the name of the destination
 *
 */
static int l_ship_get_hyperspace_destination(lua_State *l)
{
	Ship *ship = LuaObject<Ship>::CheckFromLua(1);
	const SystemPath &dest = ship->GetHyperspaceDest();
	if (!dest.HasValidSystem()) {
		lua_pushnil(l);
		LuaPush(l, std::string(""));
		return 2;
	}
	if (dest.IsInterstellarVoid()) {
		LuaObject<SystemPath>::PushToLua(dest);
		LuaPush(l, std::string("Interstellar Space"));
		return 2;
	}
	RefCountedPtr<const Sector> s = Pi::game->GetGalaxy()->GetSector(dest);
	LuaObject<SystemPath>::PushToLua(dest);
	LuaPush(l, (s && dest.systemIndex < s->m_systems.size()) ? s->m_systems[dest.systemIndex].GetName() : std::string(""));
	return 2;
}

/* Method: IsHyperspaceActive
 *
 * Return true if a hyperspace countdown is currently running.
 *
 * Returns:
 *
 *    true if a hyperspace countdown is currently running.
 *
 */
static int l_ship_is_hyperspace_active(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush<bool>(l, s->IsHyperspaceActive());
	return 1;
}

/* Method: GetThrusterState
 *
 * Return the state of the directional thrusters.
 *
 * Returns:
 *
 *    the state of the directional thrusters
 *
 */
static int l_ship_get_thruster_state(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	vector3d v = s->GetComponent<Propulsion>()->GetLinThrusterState();
	LuaPush<vector3d>(l, v);
	return 1;
}

/* Method: GetThrusterAcceleration
 *
 * Returns maximum acceleration in one of 6 directions
 *
 * Parameters:
 *
 *   direction - number, the <ShipTypeThruster> enum value
 *
 * Returns:
 *
 *   acceleration - number, m/s/s
 *
 */
static int l_ship_get_thruster_acceleration(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	auto direction = Thruster(LuaPull<int>(l, 2));
	double acc = s->GetComponent<Propulsion>()->GetAccel(direction);
	LuaPush(l, acc);
	return 1;
}

/* Method: GetOrbit
 *
 * Returns current orbital parameters in a table
 *
 *
 * Returns:
 *
 *   orbit - table, containing apogee, perigee, inclination, eccentricity,
 *           and period fields
 *
 */
static int l_ship_get_orbit(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Orbit orbit = s->ComputeOrbit();

	LuaTable out(l);

	const vector3d orbit_pole = orbit.GetPlane().VectorY();
	const double inclination = acos(orbit_pole.Dot(vector3d(0, 1, 0)));

	double radius = 0.0;

	Frame *f = Frame::GetFrame(s->GetFrame());
	if (f && f->GetSystemBody()) {
		radius = f->GetSystemBody()->GetRadius();
	}

	const double eccentricity = orbit.GetEccentricity();
	const bool isHyperbola = eccentricity < 0.f || eccentricity >= 1.f;

	out.Set("apogee", orbit.Apogeum().Length() - radius);
	out.Set("perigee", orbit.Perigeum().Length() - radius);
	out.Set("inclination", inclination);
	out.Set("eccentricity", eccentricity);
	out.Set("period", isHyperbola ? 0.0 : orbit.Period());

	return 1;
}

/*
 * Group: AI methods
 *
 * The AI methods are the script's equivalent of the autopilot. They are
 * high-level commands to instruct the ship to fly somewhere and possibly take
 * some action when it arrives (like dock or attack).
 *
 * When an AI completes the <Event.onAICompleted> event is triggered, and
 * the ship is left with engines off in whatever state the AI left it in. For
 * some AI methods (eg <AIEnterLowOrbit>) this is useful. For others it will
 * likely mean the ship will eventually succumb to gravity and crash
 * somewhere. You should invoke another AI method or take some other action to
 * prevent this.
 */

/*
 * Method: AIKill
 *
 * Attack a target ship and continue until it is destroyed
 *
 * > ship:AIKill(target)
 *
 * Note the combat AI currently will fly the ship and fire the lasers as
 * necessary, but it will not activate any other equipment (missiles, ECM,
 * etc). It is the responsibility of the script to take those additional
 * actions if desired.
 *
 * Parameters:
 *
 *   target - the <Ship> to destroy
 *
 * Returns:
 *   true if the command could be enacted, false otherwise
 */
static int l_ship_ai_kill(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:AIKill() cannot be called on a ship in hyperspace");
	Ship *target = LuaObject<Ship>::GetFromLua(2);
	if (target != nullptr) {
		s->AIKill(target);
		lua_pushboolean(l, true);
	} else {
		lua_pushboolean(l, false);
	}
	return 1;
}

/*
 * Method: AIKamikaze
 *
 * Crash into the target ship.
 *
 * > ship:AIKamikaze(target)
 *
 * Parameters:
 *
 *   target - the <Ship> to destroy
 *
 * Returns:
 *   true if the command could be enacted, false otherwise
 */
static int l_ship_ai_kamikaze(lua_State *l)
{
	Ship *s = LuaObject<Ship>::GetFromLua(1);
	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:AIKamikaze() cannot be called on a ship in hyperspace");
	Ship *target = LuaObject<Ship>::GetFromLua(2);
	if (target != nullptr) {
		s->AIKamikaze(target);
		lua_pushboolean(l, true);
	} else {
		lua_pushboolean(l, false);
	}
	return 1;
}

/*
 * Method: AIFlyTo
 *
 * Fly to the vicinity of a given physics body
 *
 * > ship:AIFlyTo(target)
 *
 * Parameters:
 *
 *   target - the <Body> to fly to
 */
static int l_ship_ai_fly_to(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:AIFlyTo() cannot be called on a ship in hyperspace");
	Body *target = LuaObject<Body>::CheckFromLua(2);
	s->AIFlyTo(target);
	return 0;
}

/*
 * Method: AIDockWith
 *
 * Fly to and dock with a given station
 *
 * > ship:AIDockWith(target)
 *
 * Parameters:
 *
 *   target - the <SpaceStation> to dock with
 */
static int l_ship_ai_dock_with(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:AIDockWith() cannot be called on a ship in hyperspace");
	SpaceStation *target = LuaObject<SpaceStation>::CheckFromLua(2);
	s->AIDock(target);
	return 0;
}

/*
 * Method: AIDepart
 *
 * Depart from a given station via its airlock/corridor departure autopilot
 *
 * > ship:AIDepart(target)
 *
 * Parameters:
 *
 *   target - the <SpaceStation> to depart from
 */
static int l_ship_ai_depart(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:AIDepart() cannot be called on a ship in hyperspace");
	SpaceStation *target = LuaObject<SpaceStation>::CheckFromLua(2);
	s->AIDepart(target);
	return 0;
}

/*
 * Method: AIEnterLowOrbit
 *
 * Fly to and enter a low orbit around a given planet or star
 *
 * > ship:AIEnterLowOrbit(target)
 *
 * Parameters:
 *
 *   target - the <Star> or <Planet> to orbit
 */
static int l_ship_ai_enter_low_orbit(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:AIEnterLowOrbit() cannot be called on a ship in hyperspace");
	Body *target = LuaObject<Body>::CheckFromLua(2);
	if (!target->IsType(ObjectType::PLANET) && !target->IsType(ObjectType::STAR) && !target->IsType(ObjectType::SPACESTATION))
		luaL_argerror(l, 2, "expected a Planet, Star, or SpaceStation");
	const double relAlt = target->IsType(ObjectType::SPACESTATION) ? 2.5 : 1.2;
	s->AIOrbit(target, relAlt);
	return 0;
}

/*
 * Method: AIEnterMediumOrbit
 *
 * Fly to and enter a medium orbit around a given planet or star
 *
 * > ship:AIEnterMediumOrbit(target)
 *
 * Parameters:
 *
 *   target - the <Star> or <Planet> to orbit
 */
static int l_ship_ai_enter_medium_orbit(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:AIEnterMediumOrbit() cannot be called on a ship in hyperspace");
	Body *target = LuaObject<Body>::CheckFromLua(2);
	if (!target->IsType(ObjectType::PLANET) && !target->IsType(ObjectType::STAR))
		luaL_argerror(l, 2, "expected a Planet or a Star");
	s->AIOrbit(target, 1.6);
	return 0;
}

/*
 * Method: AIEnterHighOrbit
 *
 * Fly to and enter a high orbit around a given planet or star
 *
 * > ship:AIEnterHighOrbit(target)
 *
 * Parameters:
 *
 *   target - the <Star> or <Planet> to orbit
 */
static int l_ship_ai_enter_high_orbit(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:AIEnterHighOrbit() cannot be called on a ship in hyperspace");
	Body *target = LuaObject<Body>::CheckFromLua(2);
	if (!target->IsType(ObjectType::PLANET) && !target->IsType(ObjectType::STAR))
		luaL_argerror(l, 2, "expected a Planet or a Star");
	s->AIOrbit(target, 3.5);
	return 0;
}

/*
 * Method: AILand
 *
 * Fly to and land on the nearest surface point of a given rocky planet
 *
 * > ship:AILand(target)
 *
 * Parameters:
 *
 *   target - the <Planet> to land on
 */
static int l_ship_ai_land(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetFlightState() == Ship::HYPERSPACE)
		return luaL_error(l, "Ship:AILand() cannot be called on a ship in hyperspace");
	Planet *target = LuaObject<Planet>::CheckFromLua(2);
	s->AILand(target);
	return 0;
}

static int l_ship_get_current_ai_command(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const AICommand *cmd = s->GetAICommand();
	if (cmd != nullptr) {
		LuaPush(l, EnumStrings::GetString("ShipAICmdName", cmd->GetType()));
		return 1;
	} else {
		lua_pushnil(l);
		return 1;
	}
}

/*
 * Method: CancelAI
 *
 * Cancel the current AI command
 *
 * > ship:CancelAI()
 *
 * This ship is left with the orientation and velocity it had when <CancelAI>
 * was called. The engines are switched off.
 *
 * Note that <Event.onAICompleted> will not be triggered by calling
 * <CancelAI>, as the AI did not actually complete.
 *
 * You do not need to call this if you intend to immediately invoke another AI
 * method. Calling an AI method will replace the previous command if one
 * exists.
 */
static int l_ship_cancel_ai(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	s->AIClearInstructions();
	return 0;
}

/*
 * Method: UpdateEquipStats
 *
 * Update the ship's statistics with regards to equipment changes
 *
 * > ship:UpdateEquipStats()
 */
static int l_ship_update_equip_stats(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	s->UpdateLuaStats();
	return 0;
}

static int l_ship_is_supercruise_active(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsActive());
	return 1;
}

static int l_ship_is_supercruise_charging(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsCharging());
	return 1;
}

static int l_ship_get_supercruise_charge_progress(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetChargeProgress() : 0.0f);
	return 1;
}

static int l_ship_get_supercruise_charge_countdown(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetChargeCountdown() : 0.0f);
	return 1;
}

static int l_ship_get_supercruise_cooldown(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetCooldown() : 0.0f);
	return 1;
}

static int l_ship_is_mass_locked(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	std::string reason;
	const bool locked = s->GetSupercruise() && s->GetSupercruise()->IsMassLocked(&reason);
	lua_pushboolean(l, locked);
	LuaPush(l, reason);
	return 2;
}

static int l_ship_get_supercruise_status(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (!s->GetSupercruise()) {
		LuaPush(l, "NOT_FLYING");
		LuaPush(l, "");
		return 2;
	}
	std::string reason;
	SupercruiseController::Status st = s->GetSupercruise()->GetStatus(&reason);
	const char *stName = "READY";
	switch (st) {
	case SupercruiseController::SC_READY: stName = "READY"; break;
	case SupercruiseController::SC_CHARGING: stName = "CHARGING"; break;
	case SupercruiseController::SC_ACTIVE: stName = "ACTIVE"; break;
	case SupercruiseController::SC_COOLDOWN: stName = "COOLDOWN"; break;
	case SupercruiseController::SC_MASS_LOCKED: stName = "MASS_LOCKED"; break;
	case SupercruiseController::SC_GEAR_DOWN: stName = "GEAR_DOWN"; break;
	case SupercruiseController::SC_HARDPOINTS_DEPLOYED: stName = "HARDPOINTS_DEPLOYED"; break;
	case SupercruiseController::SC_TOO_SLOW: stName = "TOO_SLOW"; break;
	case SupercruiseController::SC_FSD_OFFLINE: stName = "FSD_OFFLINE"; break;
	case SupercruiseController::SC_NOT_FLYING: stName = "NOT_FLYING"; break;
	}
	LuaPush(l, stName);
	LuaPush(l, reason);
	return 2;
}

static int l_ship_get_supercruise_throttle(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetThrottle() : 0.0);
	return 1;
}

static int l_ship_set_supercruise_throttle(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	double val = luaL_checknumber(l, 2);
	if (s->GetSupercruise())
		s->GetSupercruise()->SetThrottle(val);
	return 0;
}

static int l_ship_get_supercruise_speed(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetSpeed() : 0.0);
	return 1;
}

static int l_ship_get_supercruise_fuel_burn_rate(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetFuelBurnRateTonsPerHour() : 0.0);
	return 1;
}

static int l_ship_get_supercruise_max_env_speed(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetMaxEnvSpeed() : SupercruiseController::MAX_SPEED);
	return 1;
}

static int l_ship_get_supercruise_desired_speed(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetDesiredSpeed() : 0.0);
	return 1;
}

static int l_ship_get_supercruise_gravity_strain(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetGravityStrain() : 0.0);
	return 1;
}

static int l_ship_is_safe_disengage_ready(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsSafeDisengageReady());
	return 1;
}

static int l_ship_is_slow_down_warning(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsSlowDownWarning());
	return 1;
}

static int l_ship_is_supercruise_target_occluded(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetSupercruise()) {
		Body *blocker = nullptr;
		bool occluded = s->GetSupercruise()->IsTargetOccluded(&blocker);
		lua_pushboolean(l, occluded);
		if (occluded && blocker) {
			LuaObject<Body>::PushToLua(blocker);
			return 2;
		}
		return 1;
	}
	lua_pushboolean(l, false);
	return 1;
}

static int l_ship_get_supercruise_target_distance(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetTargetDistance() : 0.0);
	return 1;
}

static int l_ship_get_supercruise_target_eta(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetTargetETA() : 0.0);
	return 1;
}

static int l_ship_has_supercruise_assist(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->HasAssistModule());
	return 1;
}

static int l_ship_get_supercruise_assist_level(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSupercruise() ? s->GetSupercruise()->GetAssistLevel() : 0);
	return 1;
}

static int l_ship_is_supercruise_orbit_hold_active(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsOrbitHoldActive());
	return 1;
}

static int l_ship_is_survey_orbit_active(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsSurveyOrbitActive());
	return 1;
}

static int l_ship_set_survey_orbit_target(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Body *body = LuaObject<Body>::CheckFromLua(2);
	double radius = luaL_optnumber(l, 3, 0.0);
	bool polarSweep = lua_gettop(l) >= 4 ? lua_toboolean(l, 4) : false;
	bool ok = s->GetSupercruise() ? s->GetSupercruise()->SetSurveyOrbitTarget(body, radius, polarSweep) : false;
	lua_pushboolean(l, ok);
	return 1;
}

static int l_ship_clear_survey_orbit(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetSupercruise())
		s->GetSupercruise()->ClearSurveyOrbit();
	return 0;
}

static int l_ship_is_supercruise_assist_active(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsAssistActive());
	return 1;
}

static int l_ship_set_supercruise_assist(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	bool active = lua_toboolean(l, 2);
	bool dockOnArrival = lua_gettop(l) >= 3 ? lua_toboolean(l, 3) : false;
	if (s->GetSupercruise())
		s->GetSupercruise()->SetAssistActive(active, dockOnArrival);
	return 0;
}

static int l_ship_toggle_supercruise_assist(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetSupercruise())
		s->GetSupercruise()->ToggleAssist();
	return 0;
}

static int l_ship_toggle_supercruise(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	bool res = s->GetSupercruise() ? s->GetSupercruise()->Toggle() : false;
	lua_pushboolean(l, res);
	return 1;
}

static int l_ship_safe_disengage(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetSupercruise() && s->GetSupercruise()->IsActive()) {
		s->GetSupercruise()->SafeDisengage();
	}
	return 0;
}

static int l_ship_get_supercruise_status_message(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetSupercruise() && s->GetSupercruise()->GetStatusMessageTimer() > 0.0f) {
		LuaPush(l, s->GetSupercruise()->GetStatusMessage());
	} else {
		LuaPush(l, "");
	}
	return 1;
}

static int l_ship_is_wanted(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsWanted());
	return 1;
}

static int l_ship_set_wanted(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const bool wanted = lua_toboolean(l, 2);
	const double bounty = (lua_gettop(l) >= 3 && !lua_isnil(l, 3)) ? LuaPull<double>(l, 3) : 0.0;
	s->SetWanted(wanted, bounty);
	return 0;
}

static int l_ship_get_bounty(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, s->GetBounty());
	return 1;
}

static int l_ship_has_fsd_interdictor(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->HasFSDInterdictor());
	return 1;
}

static int l_ship_get_interdictor_level(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushinteger(l, s->GetSupercruise() ? s->GetSupercruise()->GetInterdictorLevel() : 0);
	return 1;
}

static int l_ship_can_interdict_target(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Ship *target = LuaObject<Ship>::GetFromLua(2);
	std::string reason;
	bool ok = (s->GetSupercruise() && target) ? s->GetSupercruise()->CanInterdict(target, &reason) : false;
	lua_pushboolean(l, ok);
	LuaPush(l, reason);
	return 2;
}

static int l_ship_start_interdiction(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Ship *target = LuaObject<Ship>::CheckFromLua(2);
	bool ok = s->GetSupercruise() ? s->GetSupercruise()->StartInterdiction(target) : false;
	lua_pushboolean(l, ok);
	return 1;
}

static int l_ship_is_interdicting(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsInterdicting());
	return 1;
}

static int l_ship_is_being_interdicted(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsBeingInterdicted());
	return 1;
}

static int l_ship_get_interdiction_capture_progress(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, s->GetSupercruise() ? s->GetSupercruise()->GetInterdictionCaptureProgress() : 0.0);
	return 1;
}

static int l_ship_get_interdiction_escape_progress(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, s->GetSupercruise() ? s->GetSupercruise()->GetInterdictionEscapeProgress() : 0.0);
	return 1;
}

static int l_ship_is_in_planetary_ring(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	bool inRingPlane = false;
	if (s->GetFlightState() == Ship::FLYING) {
		if (Frame *pf = Frame::GetFrame(s->GetFrame())) {
			Frame *orbFrame = Frame::GetFrame(pf->GetNonRotFrame());
			const Body *astro = orbFrame ? orbFrame->GetBody() : pf->GetBody();
			if (astro && astro->IsType(ObjectType::PLANET)) {
				const SystemBody *sb = astro->GetSystemBody();
				if (sb && sb->HasRings()) {
					const RingStyle &rings = sb->GetRings();
					const double planetRad = std::max(1.0, sb->GetRadius());
					const matrix3x3d axialInv = matrix3x3d::RotateX(sb->GetAxialTilt()).Transpose();
					const vector3d relOrb = s->GetPositionRelTo(astro);
					const vector3d inRing = axialInv * relOrb;
					const double r = std::hypot(inRing.x, inRing.z);
					const double minR = rings.minRadius.ToDouble() * planetRad;
					const double maxR = rings.maxRadius.ToDouble() * planetRad;
					const double halfThick = std::max(900.0, rings.thickness.ToDouble() * 1.5);
					if (r >= minR && r <= maxR && std::abs(inRing.y) <= halfThick) {
						inRingPlane = true;
					}
				}
			}
		}
	}
	lua_pushboolean(l, inRingPlane);
	return 1;
}

static int l_ship_get_interdiction_escape_vector(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const vector3d dir = s->GetSupercruise() ? s->GetSupercruise()->GetEscapeVectorWorld() : vector3d(0.0, 0.0, -1.0);
	LuaPush<vector3d>(l, dir);
	return 1;
}

static int l_ship_is_submitting_to_interdiction(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsSubmittingToInterdiction());
	return 1;
}

static int l_ship_get_interdiction_peer(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Ship *peer = s->GetSupercruise() ? s->GetSupercruise()->GetInterdictionPeer() : nullptr;
	LuaObject<Ship>::PushToLua(peer);
	return 1;
}

static int l_ship_get_ship_mass_lock_factor(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, s->GetSupercruise() ? s->GetSupercruise()->GetShipMassLockFactor() : 1.0);
	return 1;
}

static int l_ship_is_fsd_offline(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsHyperdriveOffline() || (s->GetSupercruise() && s->GetSupercruise()->IsFsdOffline()));
	return 1;
}

static int l_ship_set_fsd_offline(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	bool offline = lua_toboolean(l, 2);
	if (s->GetSupercruise())
		s->GetSupercruise()->SetFsdOffline(offline);
	return 0;
}

static int l_ship_get_transponder(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsTransponderActive());
	return 1;
}

static int l_ship_get_transponder_requested(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsTransponderRequested());
	return 1;
}

static int l_ship_is_transponder_warming_up(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsTransponderWarmingUp());
	return 1;
}

static int l_ship_set_transponder(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const bool on = lua_toboolean(l, 2) != 0;
	const bool changed = (s->IsTransponderRequested() != on);
	s->SetTransponder(on);
	if (changed && s == Pi::player) {
		if (SupercruiseController *sc = s->GetSupercruise()) {
			sc->ShowStatusMessage(on ? "TRANSPONDER: INITIALIZING" : "TRANSPONDER: OFF — RUNNING DARK", 3.0f);
		}
	}
	return 0;
}

static int l_ship_toggle_transponder(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const bool on = s->ToggleTransponder();
	if (s == Pi::player) {
		if (SupercruiseController *sc = s->GetSupercruise()) {
			sc->ShowStatusMessage(on ? "TRANSPONDER: INITIALIZING" : "TRANSPONDER: OFF — RUNNING DARK", 3.0f);
		}
	}
	lua_pushboolean(l, on);
	return 1;
}

static int l_ship_can_see_ship(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Ship *other = LuaObject<Ship>::GetFromLua(2);
	lua_pushboolean(l, SupercruiseController::IsShipVisibleToSensors(s, other));
	return 1;
}

static int l_ship_can_identify(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Ship *other = LuaObject<Ship>::GetFromLua(2);
	lua_pushboolean(l, Visibility::CanReadShipIdentity(s, other));
	return 1;
}

static int l_ship_is_occluded_from(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Body *other = LuaObject<Body>::GetFromLua(2);
	const Space *space = Pi::game ? Pi::game->GetSpace() : nullptr;
	lua_pushboolean(l, Visibility::IsOccludedInSpace(space, s, other));
	return 1;
}

static int l_ship_can_witness_dark_ftl(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Ship *other = LuaObject<Ship>::GetFromLua(2);
	const double fovDeg = (lua_gettop(l) >= 3 && lua_isnumber(l, 3))
		? LuaPull<double>(l, 3)
		: Visibility::POLICE_WITNESS_FOV_FULL_ANGLE_DEG;
	const Space *space = Pi::game ? Pi::game->GetSpace() : nullptr;
	lua_pushboolean(l, Visibility::CanWitnessDarkFTL(space, s, other, fovDeg));
	return 1;
}

static int l_ship_acquire_supercruise_lock(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Ship *other = LuaObject<Ship>::GetFromLua(2);
	lua_pushboolean(l, s->GetSupercruise() ? s->GetSupercruise()->AcquireSupercruiseLock(other) : false);
	return 1;
}

static int l_ship_clear_supercruise_lock(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	if (s->GetSupercruise())
		s->GetSupercruise()->ClearSupercruiseLock();
	return 0;
}

static int l_ship_get_locked_ship(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Ship *locked = s->GetSupercruise() ? s->GetSupercruise()->GetLockedShip() : nullptr;
	if (locked)
		LuaObject<Ship>::PushToLua(locked);
	else
		lua_pushnil(l);
	return 1;
}

static int l_ship_set_supercruise_speed_cap(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	const double cap = (lua_gettop(l) >= 2 && !lua_isnil(l, 2)) ? LuaPull<double>(l, 2) : 0.0;
	if (s->GetSupercruise())
		s->GetSupercruise()->SetSpeedCap(cap);
	return 0;
}

static int l_ship_notify_scanned(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	Ship *scanner = LuaObject<Ship>::GetFromLua(2);
	const char *scanType = (lua_gettop(l) >= 3 && lua_isstring(l, 3)) ? lua_tostring(l, 3) : "CARGO";
	LuaEvent::Queue("onShipScanned", s, scanner, std::string(scanType));
	return 0;
}

static int l_ship_get_subsystems(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	s->EnsureDefaultSubsystems();
	const auto &nodes = s->GetSubsystems();
	lua_createtable(l, int(nodes.size()), 0);
	for (size_t i = 0; i < nodes.size(); ++i) {
		const auto &node = nodes[i];
		lua_createtable(l, 0, 8);
		LuaPush(l, node.id);
		lua_setfield(l, -2, "id");
		LuaPush(l, node.name);
		lua_setfield(l, -2, "name");
		LuaPush(l, node.slotId);
		lua_setfield(l, -2, "slotId");
		LuaPush(l, node.category);
		lua_setfield(l, -2, "category");
		LuaPush(l, double(node.integrity));
		lua_setfield(l, -2, "integrity");
		LuaPush(l, node.disabled);
		lua_setfield(l, -2, "disabled");
		LuaPush(l, node.localPos);
		lua_setfield(l, -2, "localPos");
		LuaPush(l, double(node.radius));
		lua_setfield(l, -2, "radius");
		lua_rawseti(l, -2, int(i + 1));
	}
	return 1;
}

static int l_ship_sync_subsystems(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	luaL_checktype(l, 2, LUA_TTABLE);
	LuaTable arr(l, 2);
	std::vector<Subsystems::SubsystemNode> nodes;
	std::vector<std::string> tags;

	const size_t n = lua_rawlen(l, 2);
	nodes.reserve(n);
	tags.reserve(n);
	for (size_t i = 1; i <= n; ++i) {
		lua_rawgeti(l, 2, int(i));
		if (lua_istable(l, -1)) {
			LuaTable row(l, -1);
			Subsystems::SubsystemNode node;
			node.id = row.Get<std::string>("id", std::string());
			node.name = row.Get<std::string>("name", node.id);
			node.slotId = row.Get<std::string>("slotId", std::string());
			node.category = row.Get<std::string>("category", std::string("utility"));
			node.integrity = Clamp(float(row.Get<double>("integrity", 1.0)), 0.0f, 1.0f);
			node.disabled = (node.integrity <= 0.001f);
			std::string tag = row.Get<std::string>("tag", std::string());
			if (!node.id.empty()) {
				nodes.push_back(std::move(node));
				tags.push_back(std::move(tag));
			}
		}
		lua_pop(l, 1);
	}

	s->SetSubsystems(std::move(nodes), tags);
	return 0;
}

static int l_ship_set_subsystem_health_summary(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	float thrusterH = float(luaL_optnumber(l, 2, 1.0));
	float hyperdriveH = float(luaL_optnumber(l, 3, 1.0));
	float shieldH = float(luaL_optnumber(l, 4, 1.0));
	float sensorH = float(luaL_optnumber(l, 5, 1.0));
	s->SetSubsystemHealthSummary(thrusterH, hyperdriveH, shieldH, sensorH);
	return 0;
}

static int l_ship_get_subsystem_health_summary(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, double(s->GetThrusterHealth()));
	lua_pushnumber(l, double(s->GetHyperdriveHealth()));
	lua_pushnumber(l, double(s->GetShieldHealth()));
	lua_pushnumber(l, double(s->GetSensorHealth()));
	return 4;
}

static bool resolve_hyperspace_dest(lua_State *l, Ship *s, SystemPath &outDest)
{
	if (lua_gettop(l) >= 2 && !lua_isnil(l, 2)) {
		SystemPath *dest = LuaObject<SystemPath>::CheckFromLua(2);
		outDest = *dest;
		return outDest.HasValidSystem();
	}
	if (s->IsHyperspaceActive()) {
		outDest = s->GetHyperspaceDest();
		return outDest.HasValidSystem();
	}
	if (s->IsType(ObjectType::PLAYER) && Pi::game && Pi::game->GetSectorView()) {
		outDest = Pi::game->GetSectorView()->GetHyperspaceTarget();
		return outDest.HasValidSystem();
	}
	return false;
}

static int l_ship_is_hyperspace_waiting_for_align(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsHyperspaceWaitingForAlign());
	return 1;
}

static int l_ship_is_hyperspace_jump_surging(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->IsHyperspaceJumpSurging());
	return 1;
}

static int l_ship_get_hyperspace_jump_surge_progress(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, s->GetHyperspaceJumpSurgeProgress());
	return 1;
}

static int l_ship_is_fuel_scoop_active(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsFuelScoopActive());
	return 1;
}

static int l_ship_is_fuel_scoop_unscoopable(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSupercruise() && s->GetSupercruise()->IsFuelScoopUnscoopable());
	return 1;
}

static int l_ship_get_fuel_scoop_rate(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, s->GetSupercruise() ? s->GetSupercruise()->GetFuelScoopRate() : 0.0);
	return 1;
}

static int l_ship_get_fuel_scoop_proximity(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushnumber(l, s->GetSupercruise() ? s->GetSupercruise()->GetFuelScoopProximity() : 0.0);
	return 1;
}

static int l_ship_get_hyperspace_target_direction(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	SystemPath dest;
	vector3d dir;
	if (!resolve_hyperspace_dest(l, s, dest) || !s->GetHyperspaceTargetDirection(dest, dir)) {
		lua_pushnil(l);
		return 1;
	}
	LuaPush(l, dir);
	return 1;
}

static int l_ship_is_hyperspace_target_aligned(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	SystemPath dest;
	double angleDeg = 180.0;
	bool aligned = false;
	if (resolve_hyperspace_dest(l, s, dest)) {
		aligned = s->IsHyperspaceTargetAligned(dest, &angleDeg);
	}
	lua_pushboolean(l, aligned);
	lua_pushnumber(l, angleDeg);
	return 2;
}

static int l_ship_get_hyperspace_target_obscured_by(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	SystemPath dest;
	if (!resolve_hyperspace_dest(l, s, dest)) {
		lua_pushnil(l);
		return 1;
	}
	const Body *blocker = s->GetHyperspaceTargetObscuredBy(dest);
	if (blocker) {
		LuaObject<Body>::PushToLua(const_cast<Body *>(blocker));
	} else {
		lua_pushnil(l);
	}
	return 1;
}

static int l_ship_is_booster_active(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSublightBooster() && s->GetSublightBooster()->IsActive());
	return 1;
}

static int l_ship_get_booster_capacitor(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSublightBooster() ? double(s->GetSublightBooster()->GetCapacitor()) : 0.0);
	return 1;
}

static int l_ship_get_booster_heat(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSublightBooster() ? double(s->GetSublightBooster()->GetHeat()) : 0.0);
	return 1;
}

static int l_ship_is_booster_overheated(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	lua_pushboolean(l, s->GetSublightBooster() && s->GetSublightBooster()->IsOverheated());
	return 1;
}

static int l_ship_get_booster_overdrive_timer(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	LuaPush(l, s->GetSublightBooster() ? double(s->GetSublightBooster()->GetOverdriveTimer()) : 0.0);
	return 1;
}

static int l_ship_trigger_boost_cell(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	bool ok = s->GetSublightBooster() ? s->GetSublightBooster()->TriggerBoostCell() : false;
	lua_pushboolean(l, ok);
	return 1;
}

static int l_ship_set_booster_tuning(lua_State *l)
{
	Ship *s = LuaObject<Ship>::CheckFromLua(1);
	float longerMult = static_cast<float>(luaL_optnumber(l, 2, 1.0));
	float quickerMult = static_cast<float>(luaL_optnumber(l, 3, 1.0));
	if (s->GetSublightBooster())
		s->GetSublightBooster()->SetTuning(longerMult, quickerMult);
	return 0;
}

template <>
const char *LuaObject<Ship>::s_type = "Ship";

template <>
void LuaObject<Ship>::RegisterClass()
{
	static const char *l_parent = "ModelBody";

	static const luaL_Reg l_methods[] = {
		{ "IsPlayer", l_ship_is_player },

		{ "GetShipClass", l_ship_get_ship_class },
		{ "GetShipType", l_ship_get_ship_type },
		{ "SetShipType", l_ship_set_type },
		{ "SetHullPercent", l_ship_set_hull_percent },
		{ "SetFuelPercent", l_ship_set_fuel_percent },

		{ "GetSkin", l_ship_get_skin },
		{ "SetSkin", l_ship_set_skin },
		{ "SetPattern", l_ship_set_pattern },
		{ "SetLabel", l_ship_set_label },
		{ "SetShipName", l_ship_set_ship_name },

		{ "GetHyperspaceDestination", l_ship_get_hyperspace_destination },

		{ "SpawnCargo", l_ship_spawn_cargo },

		{ "SpawnMissile", l_ship_spawn_missile },

		{ "UseECM", l_ship_use_ecm },
		{ "IsECMReady", l_ship_is_ecm_ready },
		{ "SetHardpointsDeployed", l_ship_set_hardpoints_deployed },
		{ "ToggleHardpoints", l_ship_toggle_hardpoints },
		{ "AreHardpointsDeployed", l_ship_are_hardpoints_deployed },
		{ "AreHardpointsReady", l_ship_are_hardpoints_ready },
		{ "GetHardpointDeployProgress", l_ship_get_hardpoint_deploy_progress },
		{ "SetPowerOfflineState", l_ship_set_power_offline_state },
		{ "DeployChaff", l_ship_deploy_chaff },
		{ "IsChaffActive", l_ship_is_chaff_active },
		{ "GetChaffCooldown", l_ship_get_chaff_cooldown },
		{ "GetChaffAmmo", l_ship_get_chaff_ammo },
		{ "DeployHeatSink", l_ship_deploy_heatsink },
		{ "IsHeatSinkActive", l_ship_is_heatsink_active },
		{ "GetHeatSinkCooldown", l_ship_get_heatsink_cooldown },
		{ "GetHeatSinkAmmo", l_ship_get_heatsink_ammo },
		{ "RestockCountermeasures", l_ship_restock_countermeasures },
		{ "IsEcmJammed", l_ship_is_ecm_jammed },
		{ "IsEcmPowerOffline", l_ship_is_ecm_power_offline },
		{ "IsPointDefensePowerOffline", l_ship_is_pd_power_offline },
		{ "IsThrustersPowerOffline", l_ship_is_thrusters_power_offline },
		{ "IsSensorsPowerOffline", l_ship_is_sensors_power_offline },
		{ "AreSensorsDisabled", l_ship_are_sensors_disabled },
		{ "GetDurationForDistance", l_ship_get_duration_for_distance },

		{ "GetDockedWith", l_ship_get_docked_with },
		{ "SetDockedWith", l_ship_set_docked_with },
		{ "Undock", l_ship_undock },
		{ "TakeoverUndocking", l_ship_takeover_undocking },
		{ "IsTakingOff", l_ship_is_taking_off },
		{ "IsTakeoffFromStation", l_ship_is_takeoff_from_station },
		{ "BlastOff", l_ship_blast_off },

		{ "Explode", l_ship_explode },

		{ "AIKill", l_ship_ai_kill },
		{ "AIKamikaze", l_ship_ai_kamikaze },
		{ "AIFlyTo", l_ship_ai_fly_to },
		{ "AIDockWith", l_ship_ai_dock_with },
		{ "AIDepart", l_ship_ai_depart },
		{ "AIEnterLowOrbit", l_ship_ai_enter_low_orbit },
		{ "AIEnterMediumOrbit", l_ship_ai_enter_medium_orbit },
		{ "AIEnterHighOrbit", l_ship_ai_enter_high_orbit },
		{ "AILand", l_ship_ai_land },
		{ "CancelAI", l_ship_cancel_ai },

		{ "InitiateHyperjumpTo", l_ship_initiate_hyperjump_to },
		{ "InitiateEmergencyHyperjump", l_ship_initiate_emergency_hyperjump },
		{ "AbortHyperjump", l_ship_abort_hyperjump },

		{ "Create", l_ship_create },

		{ "GetInvulnerable", l_ship_get_invulnerable },
		{ "SetInvulnerable", l_ship_set_invulnerable },

		{ "UpdateEquipStats", l_ship_update_equip_stats },

		{ "GetVelocity", l_ship_get_velocity },
		{ "GetPosition", l_ship_get_position },
		{ "GetThrusterState", l_ship_get_thruster_state },
		{ "GetThrusterAcceleration", l_ship_get_thruster_acceleration },
		{ "GetOrbit", l_ship_get_orbit },

		{ "IsDocked", l_ship_is_docked },
		{ "IsLanded", l_ship_is_landed },

		{ "GetWheelState", l_ship_get_wheel_state },
		{ "ToggleWheelState", l_ship_toggle_wheel_state },
		{ "GetBeaconsEnabled", l_ship_get_beacons_enabled },
		{ "SetBeaconsEnabled", l_ship_set_beacons_enabled },
		{ "ToggleBeacons", l_ship_toggle_beacons },
		{ "GetForwardLightsEnabled", l_ship_get_forward_lights_enabled },
		{ "SetForwardLightsEnabled", l_ship_set_forward_lights_enabled },
		{ "ToggleForwardLights", l_ship_toggle_forward_lights },
		{ "GetLandingLightsEnabled", l_ship_get_landing_lights_enabled },
		{ "SetLandingLightsEnabled", l_ship_set_landing_lights_enabled },
		{ "ToggleLandingLights", l_ship_toggle_landing_lights },
		{ "GetFlightState", l_ship_get_flight_state },
		{ "GetCruiseSpeed", l_ship_get_cruise_speed },
		{ "GetFollowTarget", l_ship_get_follow_target },

		{ "GetHyperspaceCountdown", l_ship_get_hyperspace_countdown },
		{ "IsHyperspaceActive", l_ship_is_hyperspace_active },
		{ "IsEmergencyHyperjump", l_ship_is_emergency_hyperjump },
		{ "SetHyperspaceDuration", l_ship_set_hyperspace_duration },
		{ "IsHyperspaceWaitingForAlign", l_ship_is_hyperspace_waiting_for_align },
		{ "IsHyperspaceJumpSurging", l_ship_is_hyperspace_jump_surging },
		{ "GetHyperspaceJumpSurgeProgress", l_ship_get_hyperspace_jump_surge_progress },
		{ "GetHyperspaceTargetDirection", l_ship_get_hyperspace_target_direction },
		{ "IsHyperspaceTargetAligned", l_ship_is_hyperspace_target_aligned },
		{ "GetHyperspaceTargetObscuredBy", l_ship_get_hyperspace_target_obscured_by },
		{ "IsFuelScoopActive", l_ship_is_fuel_scoop_active },
		{ "IsFuelScoopUnscoopable", l_ship_is_fuel_scoop_unscoopable },
		{ "GetFuelScoopRate", l_ship_get_fuel_scoop_rate },
		{ "GetFuelScoopProximity", l_ship_get_fuel_scoop_proximity },

		{ "GetHullTemperature", l_ship_get_hull_temperature },
		{ "GetGunTemperature", l_ship_get_gun_temperature },
		{ "GetHullPercent", l_ship_get_hull_percent },
		{ "GetShieldsPercent", l_ship_get_shields_percent },
		{ "GetAtmosphericPressureLimit", l_ship_get_atmospheric_pressure_limit },

		{ "GetFlightControlState", l_ship_get_flight_control_state },
		{ "SetFlightControlState", l_ship_set_flight_control_state },
		{ "GetCurrentAICommand", l_ship_get_current_ai_command },

		{ "IsSupercruiseActive", l_ship_is_supercruise_active },
		{ "IsSupercruiseCharging", l_ship_is_supercruise_charging },
		{ "GetSupercruiseChargeProgress", l_ship_get_supercruise_charge_progress },
		{ "GetSupercruiseChargeCountdown", l_ship_get_supercruise_charge_countdown },
		{ "GetSupercruiseCooldown", l_ship_get_supercruise_cooldown },
		{ "IsMassLocked", l_ship_is_mass_locked },
		{ "GetSupercruiseStatus", l_ship_get_supercruise_status },
		{ "GetSupercruiseThrottle", l_ship_get_supercruise_throttle },
		{ "SetSupercruiseThrottle", l_ship_set_supercruise_throttle },
		{ "GetSupercruiseSpeed", l_ship_get_supercruise_speed },
		{ "GetSupercruiseFuelBurnRate", l_ship_get_supercruise_fuel_burn_rate },
		{ "GetSupercruiseMaxEnvSpeed", l_ship_get_supercruise_max_env_speed },
		{ "GetSupercruiseDesiredSpeed", l_ship_get_supercruise_desired_speed },
		{ "GetSupercruiseGravityStrain", l_ship_get_supercruise_gravity_strain },
		{ "IsSafeDisengageReady", l_ship_is_safe_disengage_ready },
		{ "IsSlowDownWarning", l_ship_is_slow_down_warning },
		{ "IsSupercruiseTargetOccluded", l_ship_is_supercruise_target_occluded },
		{ "GetSupercruiseTargetDistance", l_ship_get_supercruise_target_distance },
		{ "GetSupercruiseTargetETA", l_ship_get_supercruise_target_eta },
		{ "HasSupercruiseAssist", l_ship_has_supercruise_assist },
		{ "GetSupercruiseAssistLevel", l_ship_get_supercruise_assist_level },
		{ "IsSupercruiseOrbitHoldActive", l_ship_is_supercruise_orbit_hold_active },
		{ "IsSurveyOrbitActive", l_ship_is_survey_orbit_active },
		{ "SetSurveyOrbitTarget", l_ship_set_survey_orbit_target },
		{ "ClearSurveyOrbit", l_ship_clear_survey_orbit },
		{ "IsSupercruiseAssistActive", l_ship_is_supercruise_assist_active },
		{ "SetSupercruiseAssist", l_ship_set_supercruise_assist },
		{ "ToggleSupercruiseAssist", l_ship_toggle_supercruise_assist },
		{ "ToggleSupercruise", l_ship_toggle_supercruise },
		{ "SafeDisengage", l_ship_safe_disengage },
		{ "GetSupercruiseStatusMessage", l_ship_get_supercruise_status_message },
		{ "IsWanted", l_ship_is_wanted },
		{ "SetWanted", l_ship_set_wanted },
		{ "GetBounty", l_ship_get_bounty },
		{ "HasFSDInterdictor", l_ship_has_fsd_interdictor },
		{ "GetInterdictorLevel", l_ship_get_interdictor_level },
		{ "CanInterdictTarget", l_ship_can_interdict_target },
		{ "StartInterdiction", l_ship_start_interdiction },
		{ "IsInterdicting", l_ship_is_interdicting },
		{ "IsBeingInterdicted", l_ship_is_being_interdicted },
		{ "GetInterdictionCaptureProgress", l_ship_get_interdiction_capture_progress },
		{ "GetInterdictionEscapeProgress", l_ship_get_interdiction_escape_progress },
		{ "IsInPlanetaryRing", l_ship_is_in_planetary_ring },
		{ "GetInterdictionEscapeVector", l_ship_get_interdiction_escape_vector },
		{ "IsSubmittingToInterdiction", l_ship_is_submitting_to_interdiction },
		{ "GetInterdictionPeer", l_ship_get_interdiction_peer },
		{ "GetShipMassLockFactor", l_ship_get_ship_mass_lock_factor },
		{ "IsFsdOffline", l_ship_is_fsd_offline },
		{ "SetFsdOffline", l_ship_set_fsd_offline },
		{ "GetTransponder", l_ship_get_transponder },
		{ "GetTransponderRequested", l_ship_get_transponder_requested },
		{ "IsTransponderWarmingUp", l_ship_is_transponder_warming_up },
		{ "SetTransponder", l_ship_set_transponder },
		{ "ToggleTransponder", l_ship_toggle_transponder },
		{ "CanSeeShip", l_ship_can_see_ship },
		{ "CanIdentify", l_ship_can_identify },
		{ "IsOccludedFrom", l_ship_is_occluded_from },
		{ "CanWitnessDarkFTL", l_ship_can_witness_dark_ftl },
		{ "AcquireSupercruiseLock", l_ship_acquire_supercruise_lock },
		{ "ClearSupercruiseLock", l_ship_clear_supercruise_lock },
		{ "GetLockedShip", l_ship_get_locked_ship },
		{ "SetSupercruiseSpeedCap", l_ship_set_supercruise_speed_cap },
		{ "NotifyScanned", l_ship_notify_scanned },
		{ "GetSubsystems", l_ship_get_subsystems },
		{ "SyncSubsystems", l_ship_sync_subsystems },
		{ "SetSubsystemHealthSummary", l_ship_set_subsystem_health_summary },
		{ "GetSubsystemHealthSummary", l_ship_get_subsystem_health_summary },
		{ "IsBoosterActive", l_ship_is_booster_active },
		{ "GetBoosterCapacitor", l_ship_get_booster_capacitor },
		{ "GetBoosterHeat", l_ship_get_booster_heat },
		{ "IsBoosterOverheated", l_ship_is_booster_overheated },
		{ "GetBoosterOverdriveTimer", l_ship_get_booster_overdrive_timer },
		{ "TriggerBoostCell", l_ship_trigger_boost_cell },
		{ "SetBoosterTuning", l_ship_set_booster_tuning },

		{ 0, 0 }
	};

	const luaL_Reg l_attrs[] = {
		{ 0, 0 }
	};

	LuaObjectBase::CreateClass(s_type, l_parent, l_methods, l_attrs, 0);
	LuaObjectBase::RegisterPromotion(l_parent, s_type, LuaObject<Ship>::DynamicCastPromotionTest);
}

/*
 * Group: Attributes
 *
 *
 * Attribute: alertStatus
 *
 * The current alert status of the ship. A <Constants.ShipAlertStatus> string.
 *
 *
 * Attribute: flightState
 *
 * The current flight state of the ship. A <Constants.ShipFlightState> string.
 *
 *
 * Attribute: shipId
 *
 * The internal id of the ship type. This value can be passed to
 * <ShipType.GetShipType> to retrieve information about this ship type.
 *
 *
 * Attribute: fuel
 *
 * The current amount of fuel, as a percentage of full
 *
 *
 * Attribute: fuelMassLeft
 *
 * Remaining thruster fuel mass in tonnes.
 *
 *
 * Attribute: hullMassLeft
 *
 * Remaining hull integrity in tonnes. Ship damage reduces hull integrity.
 * When this reaches 0, the ship is destroyed.
 *
 *
 * Attribute: shieldMassLeft
 *
 * Remaining shield strength in tonnes. As shields are depleted, the
 * shield strength decreases. When this reaches 0, the shields are
 * fully depleted and the hull is exposed to damage.
 *
 *
 * Attribute: shieldMass
 *
 * Maximum shield strength for installed shields. Measured in tonnes.
 *
 *
 * Attribute: hyperspaceRange
 *
 * Furthest possible hyperjump given current hyperspace fuel available.
 * Measured in light-years.
 *
 *
 * Attribute: maxHyperspaceRange
 *
 * Furthest possible hyperjump assuming no limits to available hyperspace fuel.
 * Measured in light-years.
 *
 *
 * Attribute: loadedMass
 *
 * Mass of all contents of the ship, including equipment and cargo, but
 * excluding hull and thruster fuel mass.
 *
 *
 * Attribute: staticMass
 *
 * Mass of the ship including hull, equipment and cargo, but excluding
 * thruster fuel mass. Measured in tonnes.
 *
 *
 * Attribute: usedCargo
 *
 * Hull capacity used by cargo only (not equipment). Measured in cargo units.
 *
 *
 * Attribute: cargo_cap
 *
 * Hull capacity available for cargo (not equipment). Measured in cargo units.
 */
