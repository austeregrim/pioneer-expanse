// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "EnumStrings.h"
#include "LuaObject.h"
#include "LuaTable.h"
#include "Pi.h"
#include "galaxy/Factions.h"
#include "galaxy/GalaxyGenerator.h"
#include "galaxy/Galaxy.h"
#include "galaxy/Sector.h"

/*
 * Class: Galaxy
 *
 * Using this class, you can get information about the stars without even
 * starting the game.
 */

template <>
const char *LuaObject<Galaxy>::s_type = "Galaxy";

/*
 * Method: GetSector
 *
 * > systems = galaxy:GetSector(x, y, z)
 *
 * Parameters:
 *
 *   x, y, z - sector coordinates,
 *
 * Return:
 *
 *   systems - array of objects of type 'StarSystem'
 *
 */
static int l_galaxy_get_sector(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	int sx = LuaPull<int>(l, 2);
	int sy = LuaPull<int>(l, 3);
	int sz = LuaPull<int>(l, 4);
	RefCountedPtr<const Sector> sector = galaxy->GetSector(SystemPath(sx, sy, sz));
	LuaTable result(l, sector->m_systems.size(), 0);
	for(unsigned i = 0; i < sector->m_systems.size(); ++i) {
		result.Set(i + 1, galaxy->GetStarSystem(sector->m_systems[i].GetPath()));
	}
	return 1;
}

/*
 * Method: GetStarSystem
 *
 * Get a star system for the system that path points to, return nil if system
 * index is out of range for this sector
 *
 * > system = galaxy:GetStarSystem(path)
 *
 * Parameters:
 *
 *   path - the <SystemPath>
 *
 * Return:
 *
 *   system? - the <StarSystem>
 *
 */
static int l_galaxy_get_star_system(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	auto path = LuaObject<SystemPath>::CheckFromLua(2);

	if (path->IsSectorPath()) {
		return luaL_error(l, "Galaxy:GetStarSystem() path argument does not refer to a system");
	}

	RefCountedPtr<const Sector> sector = galaxy->GetSector(SystemPath(path->sectorX, path->sectorY, path->sectorZ));
	if (path->systemIndex >= sector->m_systems.size()) {
		lua_pushnil(l);
		return 1;
	}

	RefCountedPtr<StarSystem> s = galaxy->GetStarSystem(path);
	LuaObject<StarSystem>::PushToLua(s.Get());
	return 1;
}

static int l_galaxy_get_factions(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	lua_newtable(l);
	FactionsDatabase *db = galaxy->GetFactions();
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

static int l_galaxy_get_faction(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	std::string name = LuaPull<std::string>(l, 2);
	FactionsDatabase *db = galaxy->GetFactions();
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

static int l_galaxy_set_system_faction(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	const SystemPath *path = LuaObject<SystemPath>::CheckFromLua(2);
	std::string factionName = LuaPull<std::string>(l, 3);
	FactionsDatabase *db = galaxy->GetFactions();
	if (!db || !path) {
		lua_pushboolean(l, false);
		return 1;
	}
	bool ok = db->SetSystemFactionOverride(*path, factionName);
	if (ok) {
		galaxy->RefreshSystemFactions();
	}
	lua_pushboolean(l, ok);
	return 1;
}

static int l_galaxy_adjust_faction_radius(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	std::string factionName = LuaPull<std::string>(l, 2);
	double deltaLy = LuaPull<double>(l, 3);
	FactionsDatabase *db = galaxy->GetFactions();
	if (!db) {
		lua_pushboolean(l, false);
		return 1;
	}
	bool ok = db->AdjustFactionRadius(factionName, deltaLy);
	if (ok) {
		galaxy->RefreshSystemFactions();
	}
	lua_pushboolean(l, ok);
	return 1;
}

static int l_galaxy_eliminate_faction(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	std::string factionName = LuaPull<std::string>(l, 2);
	FactionsDatabase *db = galaxy->GetFactions();
	if (!db) {
		lua_pushboolean(l, false);
		return 1;
	}
	bool ok = db->EliminateFaction(factionName);
	if (ok) {
		galaxy->RefreshSystemFactions();
	}
	lua_pushboolean(l, ok);
	return 1;
}

static int l_galaxy_create_dynamic_faction(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	if (!lua_istable(l, 2)) {
		lua_pushnil(l);
		return 1;
	}
	FactionsDatabase *db = galaxy->GetFactions();
	if (!db) {
		lua_pushnil(l);
		return 1;
	}

	LuaTable opts(l, 2);
	std::string name = opts.Get<std::string>("name", "");
	SystemPath hw(0, 0, 0, 0);
	bool hasHw = false;
	lua_getfield(l, 2, "homeworld");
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
	lua_getfield(l, 2, "colour");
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
	galaxy->RefreshSystemFactions();
	LuaObject<Faction>::PushToLua(const_cast<Faction *>(fac));
	return 1;
}

static int l_galaxy_get_sector_paths(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	int sx = LuaPull<int>(l, 2);
	int sy = LuaPull<int>(l, 3);
	int sz = LuaPull<int>(l, 4);
	RefCountedPtr<const Sector> sector = galaxy->GetSector(SystemPath(sx, sy, sz));
	LuaTable result(l, sector->m_systems.size(), 0);
	for (unsigned i = 0; i < sector->m_systems.size(); ++i) {
		LuaTable entry(l, 0, 2);
		entry.Set("path", sector->m_systems[i].GetPath());
		entry.Set("name", sector->m_systems[i].GetName());
		result.Set(i + 1, entry);
	}
	return 1;
}

static int l_galaxy_set_faction_hierarchy(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	std::string factionName = LuaPull<std::string>(l, 2);
	bool isMajor = lua_toboolean(l, 3) != 0;
	std::string parentFaction = lua_isstring(l, 4) ? LuaPull<std::string>(l, 4) : "";
	FactionsDatabase *db = galaxy->GetFactions();
	if (!db) {
		lua_pushboolean(l, false);
		return 1;
	}
	bool ok = db->SetFactionHierarchy(factionName, isMajor, parentFaction);
	lua_pushboolean(l, ok);
	return 1;
}

static int l_galaxy_find_habitable_capital(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	int sx = LuaPull<int>(l, 2);
	int sy = LuaPull<int>(l, 3);
	int sz = LuaPull<int>(l, 4);
	int searchRadius = std::clamp(LuaPull<int>(l, 5, 1), 0, 2);

	auto isPreferredStar = [](SystemBody::BodyType t) {
		return t == SystemBody::TYPE_STAR_G || t == SystemBody::TYPE_STAR_K || t == SystemBody::TYPE_STAR_F;
	};

	SystemPath bestPath;
	std::string bestName;
	int bestScore = -1;

	for (int r = 0; r <= searchRadius; ++r) {
		for (int dx = -r; dx <= r; ++dx) {
			for (int dy = -r; dy <= r; ++dy) {
				for (int dz = -std::min(1, r); dz <= std::min(1, r); ++dz) {
					if (std::max({ std::abs(dx), std::abs(dy), std::abs(dz) }) != r) continue;
					const int cz = std::clamp(sz + dz, -8, 8);
					RefCountedPtr<const Sector> sec = galaxy->GetSector(SystemPath(sx + dx, sy + dy, cz));
					for (int pass = 0; pass < 2; ++pass) {
						for (unsigned i = 0; i < sec->m_systems.size(); ++i) {
							const Sector::System &secSys = sec->m_systems[i];
							const SystemBody::BodyType st = secSys.GetStarType(0);
							const bool preferred = isPreferredStar(st);
							if ((pass == 0 && !preferred) || (pass == 1 && preferred)) continue;
							if (st < SystemBody::TYPE_STAR_M || st > SystemBody::TYPE_STAR_O) continue;

							SystemPath candPath = secSys.GetPath();
							RefCountedPtr<StarSystem> sys = galaxy->GetStarSystem(candPath);
							Uint32 bestBi = 0;
							const int score = FactionsDatabase::ScoreSystemHabitability(sys.Get(), &bestBi);
							if (score > bestScore) {
								bestScore = score;
								bestPath = SystemPath(candPath.sectorX, candPath.sectorY, candPath.sectorZ, candPath.systemIndex, bestBi);
								bestName = secSys.GetName();
							}
							if (bestScore >= 300) {
								LuaTable res(l, 0, 3);
								res.Set("path", bestPath);
								res.Set("score", bestScore);
								res.Set("name", bestName);
								return 1;
							}
						}
					}
				}
			}
		}
		if (bestScore >= 200) break;
	}

	if (bestScore < 0 || !bestPath.HasValidSystem()) {
		lua_pushnil(l);
		return 1;
	}
	LuaTable res(l, 0, 3);
	res.Set("path", bestPath);
	res.Set("score", bestScore);
	res.Set("name", bestName);
	return 1;
}

static int l_galaxy_clear_star_system_cache(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	if (!Pi::game) {
		galaxy->ClearStarSystemCache();
	}
	return 0;
}

static int l_galaxy_reset_factions(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	FactionsDatabase *db = galaxy->GetFactions();
	if (db) {
		db->ResetDynamicState();
		if (!Pi::game) {
			galaxy->ClearStarSystemCache();
		}
		galaxy->RefreshSystemFactions();
	}
	return 0;
}

static void push_constructed_stations_table(lua_State *l, const std::vector<FactionsDatabase::ConstructedStationRecord> &records)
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

static int l_galaxy_register_constructed_station(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	FactionsDatabase *db = galaxy->GetFactions();
	if (!db || !lua_istable(l, 2)) {
		lua_pushboolean(l, false);
		return 1;
	}
	LuaTable opts(l, 2);
	FactionsDatabase::ConstructedStationRecord rec;
	bool hasPath = false;
	lua_getfield(l, 2, "systemPath");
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
	rec.createdTime = opts.Get<double>("createdTime", 0.0);

	bool ok = db->RegisterConstructedStation(rec);
	if (ok) {
		RefCountedPtr<Sector> sec = galaxy->GetMutableSector(rec.systemPath);
		if (sec && rec.systemPath.systemIndex < sec->m_systems.size()) {
			Sector::System &secSys = sec->m_systems[rec.systemPath.systemIndex];
			if (!secSys.IsExplored()) {
				secSys.SetExplored(StarSystem::eEXPLORED_BY_PLAYER, rec.createdTime);
			}
		}
		if (!Pi::game) {
			galaxy->EvictStarSystem(rec.systemPath);
		}
		galaxy->RefreshSystemFactions();
	}
	lua_pushboolean(l, ok);
	return 1;
}

static int l_galaxy_get_constructed_stations(lua_State *l)
{
	auto galaxy = LuaObject<Galaxy>::CheckFromLua(1);
	FactionsDatabase *db = galaxy->GetFactions();
	if (!db) {
		lua_newtable(l);
		return 1;
	}
	if (lua_gettop(l) >= 2 && !lua_isnil(l, 2)) {
		const SystemPath *sp = LuaObject<SystemPath>::CheckFromLua(2);
		push_constructed_stations_table(l, sp ? db->GetConstructedStationsForSystem(*sp) : std::vector<FactionsDatabase::ConstructedStationRecord>{});
	} else {
		push_constructed_stations_table(l, db->GetAllConstructedStations());
	}
	return 1;
}

template <>
void LuaObject<Galaxy>::RegisterClass()
{
	static const luaL_Reg l_methods[] = {
		{ "GetSector", l_galaxy_get_sector },
		{ "GetSectorPaths", l_galaxy_get_sector_paths },
		{ "FindHabitableCapital", l_galaxy_find_habitable_capital },
		{ "ClearStarSystemCache", l_galaxy_clear_star_system_cache },
		{ "GetStarSystem", l_galaxy_get_star_system },
		{ "GetFactions", l_galaxy_get_factions },
		{ "GetFaction", l_galaxy_get_faction },
		{ "SetSystemFaction", l_galaxy_set_system_faction },
		{ "AdjustFactionRadius", l_galaxy_adjust_faction_radius },
		{ "EliminateFaction", l_galaxy_eliminate_faction },
		{ "CreateDynamicFaction", l_galaxy_create_dynamic_faction },
		{ "SetFactionHierarchy", l_galaxy_set_faction_hierarchy },
		{ "ResetFactions", l_galaxy_reset_factions },
		{ "RegisterConstructedStation", l_galaxy_register_constructed_station },
		{ "GetConstructedStations", l_galaxy_get_constructed_stations },
		{ 0, 0 }
	};

	static const luaL_Reg l_attrs[] = {
		{ 0, 0 }
	};

	LuaObjectBase::CreateClass(s_type, 0, l_methods, l_attrs, 0);
}
