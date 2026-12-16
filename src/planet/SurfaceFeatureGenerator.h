// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef SURFACE_FEATURE_GENERATOR_H
#define SURFACE_FEATURE_GENERATOR_H

#include "JsonFwd.h"
#include "galaxy/SystemPath.h"
#include "vector3.h"

#include <cstdint>
#include <string>
#include <vector>

class StarSystem;
class SystemBody;
class Terrain;

enum class SurfacePOIKind : uint8_t {
	GEYSER_PLUME = 0,
	FUMAROLE_VENT,
	DIAMOND_CRATER,
	PRECIOUS_METAL_CRATER,
	HOGBACK_FORMATION,
	SLOT_CANYON,
	BASALT_PILLARS,
	VOLCANIC_CALDERA,
	CRATER_MONOLITH,
	CRASHED_WRECK,
	COUNT
};

struct SurfacePOI {
	uint32_t id = 0; // deterministic hash from SystemPath + index
	SurfacePOIKind kind = SurfacePOIKind::GEYSER_PLUME;
	vector3d unitDir = vector3d(0.0, 1.0, 0.0);
	double latDeg = 0.0;
	double lonDeg = 0.0;
	double elevationM = 0.0;
	double radiusM = 120.0;

	// > 0 if Surface Scan reveals a Search Area rather than an exact pin
	double searchRadiusM = 0.0;
	vector3d searchUnitDir = vector3d(0.0, 1.0, 0.0);
	double searchLatDeg = 0.0;
	double searchLonDeg = 0.0;
	double searchElevationM = 0.0;

	std::string name;
	std::string description;
	std::string unidentifiedName;
	std::string unidentifiedDescription;
	std::string orbitalClass;
	std::string biomeHint;
	double plumeHeightM = 0.0;
	double plumeTempK = 0.0;
	double cartographyBonusCr = 0.0;
};

struct SurfacePOIDelta {
	bool discovered = false;
	bool scanned = false;
	bool missionKnown = false;
};

class SurfaceFeatureGenerator {
public:
	static std::vector<SurfacePOI> GetOrGeneratePOIs(const SystemBody *body, const Terrain *terrain = nullptr);

	static SurfacePOIDelta GetDelta(const SystemPath &bodyPath, uint32_t poiId);
	static void MarkDiscovered(const SystemPath &bodyPath, uint32_t poiId);
	static void MarkScanned(const SystemPath &bodyPath, uint32_t poiId);
	static void MarkMissionKnown(const SystemPath &bodyPath, uint32_t poiId);

	// Unified single-tier reveal: 100% of POIs appear once the body has a Surface Scan,
	// or if discovered in close flight or marked mission-known.
	static bool IsPOIVisible(const SurfacePOI &poi, const SurfacePOIDelta &delta, bool bodyScanned);

	static void ClearDeltas();
	static void SaveToJson(Json &jsonObj);
	static void LoadFromJson(const Json &jsonObj);

	static const char *KindToString(SurfacePOIKind kind);
};

#endif // SURFACE_FEATURE_GENERATOR_H
