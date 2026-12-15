// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _GALAXY_H
#define _GALAXY_H

#include "CustomSystem.h"
#include "Factions.h"
#include "GalaxyCache.h"
#include "JsonFwd.h"
#include "PerfStats.h"
#include "RefCounted.h"
#include "SystemPath.h"
#include <cstdio>
#include <cstdint>
#include <map>

struct SDL_Surface;
class GalaxyGenerator;

class Galaxy : public RefCounted {
protected:
	friend class GalaxyGenerator;
	Galaxy(RefCountedPtr<GalaxyGenerator> galaxyGenerator, float radius, float sol_offset_x, float sol_offset_y,
		const std::string &factionsDir, const std::string &customSysDir);
	void SetGalaxyGenerator(RefCountedPtr<GalaxyGenerator> galaxyGenerator);
	virtual void Init();

public:
	// lightyears
	const float GALAXY_RADIUS;
	const float SOL_OFFSET_X;
	const float SOL_OFFSET_Y;

	static RefCountedPtr<Galaxy> LoadFromJson(const Json &jsonObj);
	void ToJson(Json &jsonObj);

	~Galaxy();

	bool IsInitialized() const { return m_initialized; }
	/* 0 - 255 */
	virtual Uint8 GetSectorDensity(const int sx, const int sy, const int sz) const = 0;
	FactionsDatabase *GetFactions() { return &m_factions; }				   // XXX const correctness
	CustomSystemsDatabase *GetCustomSystems() { return &m_customSystems; } // XXX const correctness

	RefCountedPtr<const Sector> GetSector(const SystemPath &path) { return m_sectorCache.GetCached(path); }
	RefCountedPtr<Sector> GetMutableSector(const SystemPath &path) { return m_sectorCache.GetCached(path); }
	RefCountedPtr<SectorCache::Slave> NewSectorSlaveCache() { return m_sectorCache.NewSlaveCache(); }
	const SectorCache *GetSectorCache() const { return &m_sectorCache; }

	RefCountedPtr<StarSystem> GetStarSystem(const SystemPath &path);
	RefCountedPtr<StarSystemCache::Slave> NewStarSystemSlaveCache() { return m_starSystemCache.NewSlaveCache(); }
	const StarSystemCache *GetStarSystemCache() const { return &m_starSystemCache; }

	void FlushCaches();
	void RefreshSystemFactions();
	void EvictStarSystem(const SystemPath &path) { m_starSystemCache.ErasePath(path.SystemOnly()); }
	void ClearStarSystemCache() { m_starSystemCache.ClearCache(); }
	void Dump(FILE *file, Sint32 centerX, Sint32 centerY, Sint32 centerZ, Sint32 radius);

	RefCountedPtr<GalaxyGenerator> GetGenerator() const;
	const std::string &GetGeneratorName() const;
	int GetGeneratorVersion() const;

	// Per-body progressive discovery & scan flags (Plan O)
	enum BodyDiscoveryFlag : uint8_t {
		BODY_DISC_NONE = 0,
		BODY_DISC_PROXIMITY = 1 << 0,
		BODY_DISC_SYSTEM_SCAN = 1 << 1,
		BODY_DISC_ORBITAL_SCAN = 1 << 2,
		BODY_DISC_SURFACE_SCAN = 1 << 3,
	};

	uint8_t GetBodyDiscoveryFlags(const SystemPath &path) const;
	bool AddBodyDiscoveryFlags(const SystemPath &path, uint8_t flags);
	bool HasAnyDiscoveredBodyInSystem(const SystemPath &sysPath) const;
	uint64_t GetBodyDiscoveryVersion() const { return m_bodyDiscoveryVersion; }
	void BumpBodyDiscoveryVersion() { ++m_bodyDiscoveryVersion; }
	void ClearBodyDiscoveryFlags();
	void SaveBodyDiscoveryFlagsToJson(Json &jsonObj) const;
	void LoadBodyDiscoveryFlagsFromJson(const Json &jsonObj);

	Perf::Stats &GetStats() { return m_stats; }
	const Perf::Stats &GetStats() const { return m_stats; }

private:
	bool m_initialized;
	Perf::Stats m_stats;
	RefCountedPtr<GalaxyGenerator> m_galaxyGenerator;
	SectorCache m_sectorCache;
	StarSystemCache m_starSystemCache;
	FactionsDatabase m_factions;
	CustomSystemsDatabase m_customSystems;
	std::map<SystemPath, uint8_t> m_bodyDiscoveryFlags;
	uint64_t m_bodyDiscoveryVersion = 0;
};

class DensityMapGalaxy : public Galaxy {
private:
	friend class GalaxyGenerator;
	DensityMapGalaxy(RefCountedPtr<GalaxyGenerator> galaxyGenerator, const std::string &mapfile,
		float radius, float sol_offset_x, float sol_offset_y, const std::string &factionsDir, const std::string &customSysDir);

public:
	virtual Uint8 GetSectorDensity(const int sx, const int sy, const int sz) const;

private:
	std::unique_ptr<uint8_t[]> m_galaxyMap;
	Sint32 m_mapWidth, m_mapHeight;
};

#endif /* _GALAXY_H */
