// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for the details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "SurfaceFeatureGenerator.h"

#include "Json.h"
#include "PlanetSurfaceView.h"
#include "RefCounted.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "perlin.h"
#include "terrain/PlanetaryGeology.h"
#include "terrain/Terrain.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <sstream>

namespace {

std::mutex s_poiMutex;
std::map<std::string, SurfacePOIDelta> s_deltas;

std::string MakeDeltaKey(const SystemPath &bodyPath, uint32_t poiId)
{
	std::ostringstream os;
	os << bodyPath.sectorX << "," << bodyPath.sectorY << "," << bodyPath.sectorZ << ","
	   << bodyPath.systemIndex << "," << bodyPath.bodyIndex << "#" << poiId;
	return os.str();
}

uint32_t HashPOIId(const SystemPath &path, uint32_t index, uint32_t kindTag)
{
	uint64_t h = 14695981039346656037ULL;
	auto mix = [&](uint64_t v) {
		h ^= v;
		h *= 1099511628211ULL;
	};
	mix(static_cast<uint64_t>(path.sectorX));
	mix(static_cast<uint64_t>(path.sectorY));
	mix(static_cast<uint64_t>(path.sectorZ));
	mix(static_cast<uint64_t>(path.systemIndex));
	mix(static_cast<uint64_t>(path.bodyIndex));
	mix(static_cast<uint64_t>(index));
	mix(static_cast<uint64_t>(kindTag));
	uint32_t res = static_cast<uint32_t>((h >> 32) ^ h);
	return res == 0 ? 1u : res;
}

const char *const kWreckCallsigns[] = { "MV Kestrel", "SS Albatross", "RV Meridian", "TSV Borealis", "ECV Horizon", "FRV Halcyon", "SVV Nomad", "ISV Pelagic" };

void PopulatePOIProperties(SurfacePOI &poi, Random &rng, const SystemBody *body, double avgTempK, double atmBar)
{
	const double gravG = body ? (body->CalcSurfaceGravity() / 9.81) : 1.0;
	switch (poi.kind) {
	case SurfacePOIKind::GEYSER_PLUME:
		poi.name = (avgTempK < 250.0) ? "Cryo-Volcanic Geyser Field" : "Hydrothermal Geyser Field";
		poi.unidentifiedName = "Outgassing Vent Signature";
		poi.orbitalClass = "vent";
		poi.unidentifiedDescription = "Orbital sensors detect active outgassing within this zone. Exact vent location and plume composition are unknown — approach within 3.5 km to locate and analyze.";
		poi.radiusM = 140.0;
		poi.searchRadiusM = rng.Double(1400.0, 2600.0);
		poi.plumeHeightM = rng.Double(140.0, 320.0) / std::clamp(gravG, 0.25, 2.5);
		poi.plumeTempK = std::max(avgTempK + 95.0, 290.0);
		poi.biomeHint = "Cryo-Volcanic / Subsurface Aquifer";
		poi.cartographyBonusCr = 1200.0;
		poi.description = "Pressurized subterranean volatile plume venting supersonic vapour columns and thermal updrafts.";
		break;
	case SurfacePOIKind::FUMAROLE_VENT:
		poi.name = "Sulfurous Fumarole Vent";
		poi.unidentifiedName = "Outgassing Vent Signature";
		poi.orbitalClass = "vent";
		poi.unidentifiedDescription = "Orbital sensors detect active outgassing within this zone. Exact vent location and plume composition are unknown — approach within 3.5 km to locate and analyze.";
		poi.radiusM = 120.0;
		poi.searchRadiusM = rng.Double(1400.0, 2600.0);
		poi.plumeHeightM = rng.Double(90.0, 210.0);
		poi.plumeTempK = std::max(avgTempK + 280.0, 520.0);
		poi.biomeHint = "Geothermal / Sulfurous Rift";
		poi.cartographyBonusCr = 1100.0;
		poi.description = "Superheated magmatic fissure discharging volcanic gases and localized thermal updrafts.";
		break;
	case SurfacePOIKind::DIAMOND_CRATER:
		poi.name = "Shock-Diamond Impact Crater";
		poi.unidentifiedName = "Impact Crater Anomaly";
		poi.orbitalClass = "crater";
		poi.unidentifiedDescription = "Orbital survey flagged an anomalous impact basin. Interior mineral composition is unknown — search within the crater zone (< 3.5 km) to inspect.";
		poi.radiusM = 180.0;
		poi.searchRadiusM = rng.Double(1600.0, 2600.0);
		poi.biomeHint = "High-Pressure Impact Breccia";
		poi.cartographyBonusCr = 1600.0;
		poi.description = "Shock-metamorphosed impact crater containing a concentrated kimberlitic diamond deposit within the blast basin.";
		break;
	case SurfacePOIKind::PRECIOUS_METAL_CRATER:
		poi.name = "Metallic Lode Impact Crater";
		poi.unidentifiedName = "Impact Crater Anomaly";
		poi.orbitalClass = "crater";
		poi.unidentifiedDescription = "Orbital survey flagged an anomalous impact basin. Interior mineral composition is unknown — search within the crater zone (< 3.5 km) to inspect.";
		poi.radiusM = 180.0;
		poi.searchRadiusM = rng.Double(1600.0, 2600.0);
		poi.biomeHint = "Metallic Impactor Remnant";
		poi.cartographyBonusCr = 1500.0;
		poi.description = "Metallic impact crater containing a dense platinum-group and precious-metal lode within the crater floor.";
		break;
	case SurfacePOIKind::HOGBACK_FORMATION:
		poi.name = "Tilted Strata Hogbacks";
		poi.unidentifiedName = "Unidentified Rock Formation";
		poi.orbitalClass = "formation";
		poi.unidentifiedDescription = "Long-range optical shadows indicate a prominent rocky outcrop. Morphology is unknown — fly close (< 4.5 km) for visual and geological survey.";
		poi.radiusM = 280.0;
		poi.searchRadiusM = 0.0;
		poi.biomeHint = "Tectonic Uplift / Tilted Strata";
		poi.cartographyBonusCr = 1400.0;
		poi.description = "Dramatic upturned sedimentary slabs jutting at steep tectonic angles above the surrounding plain.";
		break;
	case SurfacePOIKind::SLOT_CANYON:
		poi.name = "Incised Slot Canyon";
		poi.unidentifiedName = "Unidentified Surface Gorge";
		poi.orbitalClass = "formation";
		poi.unidentifiedDescription = "Deeply shadowed surface incision detected from orbit. Canyon morphology is unknown — fly close (< 4.5 km) for geological survey.";
		poi.radiusM = 320.0;
		poi.searchRadiusM = 0.0;
		poi.biomeHint = "Fluvial Incised Gorge";
		poi.cartographyBonusCr = 1450.0;
		poi.description = (atmBar > 0.05)
			? "Deeply incised slot canyon with wind-and-water sculpted stratified walls."
			: "Ancient paleofluvial gorge carved before atmospheric loss.";
		break;
	case SurfacePOIKind::BASALT_PILLARS:
		poi.name = "Columnar Basalt Formation";
		poi.unidentifiedName = "Unidentified Rock Formation";
		poi.orbitalClass = "formation";
		poi.unidentifiedDescription = "Long-range optical shadows indicate a prominent rocky outcrop. Morphology is unknown — fly close (< 4.5 km) for visual and geological survey.";
		poi.radiusM = 240.0;
		poi.searchRadiusM = 0.0;
		poi.biomeHint = "Columnar Flood Basalt";
		poi.cartographyBonusCr = 1350.0;
		poi.description = "Hexagonal cooling-jointed basalt columns fractured out of an ancient volcanic flood sheet.";
		break;
	case SurfacePOIKind::VOLCANIC_CALDERA:
		poi.name = "Active Volcanic Caldera";
		poi.unidentifiedName = "Volcanic Thermal Signature";
		poi.orbitalClass = "vent";
		poi.unidentifiedDescription = "Elevated orbital thermal return from a collapsed volcanic depression. Plume activity and chemistry are unknown — approach within 4.5 km to survey.";
		poi.radiusM = 360.0;
		poi.searchRadiusM = 0.0;
		poi.plumeHeightM = rng.Double(120.0, 240.0);
		poi.plumeTempK = std::max(avgTempK + 340.0, 650.0);
		poi.biomeHint = "Shield Volcano Summit";
		poi.cartographyBonusCr = 1650.0;
		poi.description = "Collapsed volcanic caldera venting residual thermal plumes along its fractured rim.";
		break;
	case SurfacePOIKind::CRATER_MONOLITH:
		poi.name = (body && body->GetVolatileIces() > 0.35) ? "Crystalline Rebound Monolith" : "Central-Peak Bedrock Monolith";
		poi.unidentifiedName = "Impact Crater Anomaly";
		poi.orbitalClass = "crater";
		poi.unidentifiedDescription = "Orbital radar shows a sharp central shadow inside this impact crater. Composition and structure are unknown — fly close (< 4.5 km) to identify.";
		poi.radiusM = 200.0;
		poi.searchRadiusM = 0.0;
		poi.biomeHint = "Central Peak / Crystalline Rebound";
		poi.cartographyBonusCr = 1550.0;
		poi.description = "Towering central-peak monolith forged from rebound bedrock and shock-fused ejecta.";
		break;
	case SurfacePOIKind::CRASHED_WRECK:
		poi.name = std::string("Crashed Vessel: ") + kWreckCallsigns[rng.Int32(0, static_cast<int32_t>(std::size(kWreckCallsigns)) - 1)];
		poi.unidentifiedName = "Distress Beacon";
		poi.orbitalClass = "beacon";
		poi.unidentifiedDescription = "Triangulated emergency ship transponder beacon. Exact wreck location and vessel identity are unknown — search within the zone (< 3.5 km) to locate.";
		poi.radiusM = 160.0;
		poi.searchRadiusM = rng.Double(1800.0, 3200.0);
		poi.biomeHint = "Impact Trench / Distress Signal";
		poi.cartographyBonusCr = 2400.0;
		poi.description = "Downed Pioneer-class starship and emergency life pods resting at the end of a fresh impact trench. Surface recovery vehicle (SRV) required for pod retrieval.";
		break;
	default:
		break;
	}
}

void ComputeSearchAreaCenter(SurfacePOI &poi, Random &rng, const SystemBody *body, const Terrain *terrain)
{
	if (poi.searchRadiusM <= 0.0) {
		poi.searchUnitDir = poi.unitDir;
		poi.searchLatDeg = poi.latDeg;
		poi.searchLonDeg = poi.lonDeg;
		poi.searchElevationM = poi.elevationM;
		return;
	}
	const double planetR = std::max(1000.0, body ? body->GetRadius() : 1000000.0);
	const double ang = rng.Double(0.0, 2.0 * M_PI);
	const double offsetMeters = poi.searchRadiusM * rng.Double(0.30, 0.62);
	vector3d east, north;
	PlanetaryGeology::GetTangentBasis(poi.unitDir, east, north);
	poi.searchUnitDir = (poi.unitDir + (east * std::cos(ang) + north * std::sin(ang)) * (offsetMeters / planetR)).Normalized();
	PlanetSurfaceView::UnitDirToLatLon(poi.searchUnitDir, poi.searchLatDeg, poi.searchLonDeg);
	if (terrain) {
		double hFrac = 0.0;
		terrain->GetHeights(&poi.searchUnitDir, &hFrac, 1);
		poi.searchElevationM = hFrac * terrain->GetPlanetRadius();
	} else {
		poi.searchElevationM = poi.elevationM;
	}
}

SurfacePOIKind MapGeoFeatureKind(const GeologicalFeature &gf, Random &rng, double atmBar, double avgTempK, double metallicity)
{
	switch (gf.kind) {
	case GeoFeatureKind::VOLCANIC_SHIELD_CALDERA:
		return gf.isMajorSignature ? SurfacePOIKind::VOLCANIC_CALDERA : SurfacePOIKind::FUMAROLE_VENT;
	case GeoFeatureKind::GEYSER_FUMAROLE_BASIN:
		return (avgTempK < 250.0 || rng.Int32(0, 99) < 60) ? SurfacePOIKind::GEYSER_PLUME : SurfacePOIKind::FUMAROLE_VENT;
	case GeoFeatureKind::HOGBACK_ESCARPMENT:
	case GeoFeatureKind::ALPINE_SUMMIT:
		return SurfacePOIKind::HOGBACK_FORMATION;
	case GeoFeatureKind::SLOT_CANYON_GORGE:
	case GeoFeatureKind::ENTRENCHED_CANYON:
		return (atmBar > 0.02 || gf.kind == GeoFeatureKind::SLOT_CANYON_GORGE) ? SurfacePOIKind::SLOT_CANYON : SurfacePOIKind::HOGBACK_FORMATION;
	case GeoFeatureKind::ABYSSAL_TRENCH:
		return SurfacePOIKind::SLOT_CANYON;
	case GeoFeatureKind::ASTRONOMICAL_VISTA:
		return SurfacePOIKind::BASALT_PILLARS;
	case GeoFeatureKind::IMPACT_CRATER_MINERAL:
		if (gf.hasDiamondDeposit)
			return SurfacePOIKind::DIAMOND_CRATER;
		if (gf.hasPreciousMetals)
			return SurfacePOIKind::PRECIOUS_METAL_CRATER;
		if (gf.hasIceMonolith)
			return SurfacePOIKind::CRATER_MONOLITH;
		return (metallicity > 0.45) ? SurfacePOIKind::PRECIOUS_METAL_CRATER : SurfacePOIKind::DIAMOND_CRATER;
	case GeoFeatureKind::IMPACT_CRATER_MAJOR:
		if (gf.hasIceMonolith || rng.Int32(0, 99) < 45)
			return SurfacePOIKind::CRATER_MONOLITH;
		if (gf.hasDiamondDeposit)
			return SurfacePOIKind::DIAMOND_CRATER;
		if (gf.hasPreciousMetals)
			return SurfacePOIKind::PRECIOUS_METAL_CRATER;
		return SurfacePOIKind::BASALT_PILLARS;
	default:
		return SurfacePOIKind::HOGBACK_FORMATION;
	}
}

bool IsSubmergedOrInvalid(const Terrain *terrain, const vector3d &unitDir, double &outElevationM)
{
	if (!terrain) {
		outElevationM = 120.0;
		return false;
	}
	vector3d pos = unitDir.Normalized();
	double hFrac = 0.0;
	terrain->GetHeights(&pos, &hFrac, 1);
	outElevationM = hFrac * terrain->GetPlanetRadius();
	if ((terrain->GetSurfaceEffects() & (Terrain::EFFECT_WATER | Terrain::EFFECT_LAVA)) && outElevationM <= 8.0)
		return true;
	return false;
}

} // namespace

const char *SurfaceFeatureGenerator::KindToString(SurfacePOIKind kind)
{
	switch (kind) {
	case SurfacePOIKind::GEYSER_PLUME: return "geyser_plume";
	case SurfacePOIKind::FUMAROLE_VENT: return "fumarole_vent";
	case SurfacePOIKind::DIAMOND_CRATER: return "diamond_crater";
	case SurfacePOIKind::PRECIOUS_METAL_CRATER: return "precious_metal_crater";
	case SurfacePOIKind::HOGBACK_FORMATION: return "hogback_formation";
	case SurfacePOIKind::SLOT_CANYON: return "slot_canyon";
	case SurfacePOIKind::BASALT_PILLARS: return "basalt_pillars";
	case SurfacePOIKind::VOLCANIC_CALDERA: return "volcanic_caldera";
	case SurfacePOIKind::CRATER_MONOLITH: return "crater_monolith";
	case SurfacePOIKind::CRASHED_WRECK: return "crashed_wreck";
	default: return "unknown";
	}
}

std::vector<SurfacePOI> SurfaceFeatureGenerator::GetOrGeneratePOIs(const SystemBody *body, const Terrain *terrain)
{
	std::vector<SurfacePOI> result;
	if (!body || body->GetSuperType() != SystemBody::SUPERTYPE_ROCKY_PLANET)
		return result;

	const SystemPath path = body->GetPath();
	uint32_t seed = body->GetSeed() ^ static_cast<uint32_t>(path.bodyIndex * 2654435761U) ^ 0x504F4933U;
	Random rng(seed);

	const double avgTempK = std::max(40.0, static_cast<double>(body->GetAverageTemp()));
	double atmBar = body->GetAtmSurfacePressure();
	if (atmBar <= 0.0 && body->GetVolatileGas() > 0.0)
		atmBar = body->GetVolatileGas() * 0.5;
	const double metallicity = body->GetMetallicity();
	const double volcanicity = body->GetVolcanicity();

	RefCountedPtr<Terrain> ownedTerrain;
	if (!terrain) {
		ownedTerrain.Reset(Terrain::InstanceTerrain(body));
		terrain = ownedTerrain.Get();
	}
	const PlanetaryGeology *geology = terrain ? terrain->GetPlanetaryGeology() : nullptr;

	uint32_t index = 0;
	int kindCounts[static_cast<size_t>(SurfacePOIKind::COUNT)] = {};
	auto tryPush = [&](SurfacePOI &candidate) {
		const size_t kIdx = static_cast<size_t>(candidate.kind);
		if (kIdx < static_cast<size_t>(SurfacePOIKind::COUNT) && kindCounts[kIdx] >= 2)
			return false;
		for (const auto &existing : result) {
			if (existing.unitDir.Dot(candidate.unitDir) > 0.996) // ~5 deg separation
				return false;
		}
		if (candidate.kind == SurfacePOIKind::CRASHED_WRECK) {
			for (int retry = 0; retry < 6; ++retry) {
				bool dupName = false;
				for (const auto &existing : result) {
					if (existing.name == candidate.name) {
						dupName = true;
						break;
					}
				}
				if (!dupName)
					break;
				PopulatePOIProperties(candidate, rng, body, avgTempK, atmBar);
			}
			for (const auto &existing : result) {
				if (existing.name == candidate.name)
					return false;
			}
		}
		char siteBuf[16];
		std::snprintf(siteBuf, sizeof(siteBuf), " [S-%02zu]", result.size() + 1);
		candidate.unidentifiedName += siteBuf;
		if (candidate.kind != SurfacePOIKind::CRASHED_WRECK) {
			candidate.name += siteBuf;
		}
		if (kIdx < static_cast<size_t>(SurfacePOIKind::COUNT))
			++kindCounts[kIdx];
		result.push_back(candidate);
		return true;
	};

	if (geology) {
		const auto &catalog = geology->GetFeatureCatalog();
		for (const auto &gf : catalog) {
			if (result.size() >= 8)
				break;
			double elevM = gf.reliefMeters;
			if (IsSubmergedOrInvalid(terrain, gf.unitDir, elevM))
				continue;

			SurfacePOI poi;
			poi.kind = MapGeoFeatureKind(gf, rng, atmBar, avgTempK, metallicity);
			poi.unitDir = gf.unitDir.Normalized();
			PlanetSurfaceView::UnitDirToLatLon(poi.unitDir, poi.latDeg, poi.lonDeg);
			poi.elevationM = elevM;
			poi.id = HashPOIId(path, index++, static_cast<uint32_t>(poi.kind));
			PopulatePOIProperties(poi, rng, body, avgTempK, atmBar);
			ComputeSearchAreaCenter(poi, rng, body, terrain);
			tryPush(poi);
		}
	}

	// Fallback / supplement for .hmap bodies (Earth, Mars, Moon) or sparse geology catalogs
	const int minTarget = (body->GetType() == SystemBody::TYPE_PLANET_ASTEROID) ? 4 : 6;
	int attempts = 0;
	while (static_cast<int>(result.size()) < minTarget && attempts < 48) {
		++attempts;
		double z = rng.Double(-0.92, 0.92);
		double theta = rng.Double(0.0, 2.0 * M_PI);
		double rXY = std::sqrt(std::max(0.0, 1.0 - z * z));
		vector3d dir(rXY * std::cos(theta), z, rXY * std::sin(theta));
		dir.Normalize();

		double elevM = 100.0;
		if (IsSubmergedOrInvalid(terrain, dir, elevM))
			continue;

		SurfacePOIKind fallbackKind = SurfacePOIKind::CRATER_MONOLITH;
		int roll = rng.Int32(0, 99);
		if (volcanicity > 0.35 && roll < 30)
			fallbackKind = (avgTempK < 240.0) ? SurfacePOIKind::GEYSER_PLUME : SurfacePOIKind::FUMAROLE_VENT;
		else if (roll < 55)
			fallbackKind = (roll % 2 == 0) ? SurfacePOIKind::DIAMOND_CRATER : SurfacePOIKind::PRECIOUS_METAL_CRATER;
		else if (roll < 78)
			fallbackKind = (atmBar > 0.05) ? SurfacePOIKind::SLOT_CANYON : SurfacePOIKind::HOGBACK_FORMATION;
		else
			fallbackKind = SurfacePOIKind::BASALT_PILLARS;

		SurfacePOI poi;
		poi.kind = fallbackKind;
		poi.unitDir = dir;
		PlanetSurfaceView::UnitDirToLatLon(poi.unitDir, poi.latDeg, poi.lonDeg);
		poi.elevationM = elevM;
		poi.id = HashPOIId(path, index++, static_cast<uint32_t>(poi.kind));
		PopulatePOIProperties(poi, rng, body, avgTempK, atmBar);
		ComputeSearchAreaCenter(poi, rng, body, terrain);
		tryPush(poi);
	}

	// Add 0-2 deterministic Crashed Pioneer Wrecks (seeded, triangulated as distress Search Area)
	const int wreckCount = (body->GetType() == SystemBody::TYPE_PLANET_ASTEROID)
		? (rng.Int32(0, 99) < 35 ? 1 : 0)
		: rng.Int32(0, 2);
	for (int w = 0; w < wreckCount; ++w) {
		for (int t = 0; t < 16; ++t) {
			double z = rng.Double(-0.85, 0.85);
			double theta = rng.Double(0.0, 2.0 * M_PI);
			double rXY = std::sqrt(std::max(0.0, 1.0 - z * z));
			vector3d dir(rXY * std::cos(theta), z, rXY * std::sin(theta));
			dir.Normalize();

			double elevM = 50.0;
			if (IsSubmergedOrInvalid(terrain, dir, elevM))
				continue;

			SurfacePOI wreck;
			wreck.kind = SurfacePOIKind::CRASHED_WRECK;
			wreck.unitDir = dir;
			PlanetSurfaceView::UnitDirToLatLon(wreck.unitDir, wreck.latDeg, wreck.lonDeg);
			wreck.elevationM = elevM;
			wreck.id = HashPOIId(path, 900u + static_cast<uint32_t>(w), static_cast<uint32_t>(SurfacePOIKind::CRASHED_WRECK));
			PopulatePOIProperties(wreck, rng, body, avgTempK, atmBar);
			ComputeSearchAreaCenter(wreck, rng, body, terrain);
			if (tryPush(wreck))
				break;
		}
	}

	return result;
}

SurfacePOIDelta SurfaceFeatureGenerator::GetDelta(const SystemPath &bodyPath, uint32_t poiId)
{
	std::lock_guard<std::mutex> lock(s_poiMutex);
	auto it = s_deltas.find(MakeDeltaKey(bodyPath, poiId));
	if (it != s_deltas.end())
		return it->second;
	return SurfacePOIDelta{};
}

void SurfaceFeatureGenerator::MarkDiscovered(const SystemPath &bodyPath, uint32_t poiId)
{
	std::lock_guard<std::mutex> lock(s_poiMutex);
	s_deltas[MakeDeltaKey(bodyPath, poiId)].discovered = true;
}

void SurfaceFeatureGenerator::MarkScanned(const SystemPath &bodyPath, uint32_t poiId)
{
	std::lock_guard<std::mutex> lock(s_poiMutex);
	auto &d = s_deltas[MakeDeltaKey(bodyPath, poiId)];
	d.discovered = true;
	d.scanned = true;
}

void SurfaceFeatureGenerator::MarkMissionKnown(const SystemPath &bodyPath, uint32_t poiId)
{
	std::lock_guard<std::mutex> lock(s_poiMutex);
	s_deltas[MakeDeltaKey(bodyPath, poiId)].missionKnown = true;
}

bool SurfaceFeatureGenerator::IsPOIVisible(const SurfacePOI &poi, const SurfacePOIDelta &delta, bool bodyScanned)
{
	return bodyScanned || delta.discovered || delta.scanned || delta.missionKnown;
}

void SurfaceFeatureGenerator::ClearDeltas()
{
	std::lock_guard<std::mutex> lock(s_poiMutex);
	s_deltas.clear();
}

void SurfaceFeatureGenerator::SaveToJson(Json &jsonObj)
{
	std::lock_guard<std::mutex> lock(s_poiMutex);
	Json arr = Json::array();
	for (const auto &kv : s_deltas) {
		const SurfacePOIDelta &d = kv.second;
		if (!d.discovered && !d.scanned && !d.missionKnown)
			continue;
		Json entry = Json::object();
		entry["key"] = kv.first;
		entry["discovered"] = d.discovered;
		entry["scanned"] = d.scanned;
		entry["mission_known"] = d.missionKnown;
		arr.push_back(std::move(entry));
	}
	jsonObj["surface_poi_deltas"] = std::move(arr);
}

void SurfaceFeatureGenerator::LoadFromJson(const Json &jsonObj)
{
	std::lock_guard<std::mutex> lock(s_poiMutex);
	s_deltas.clear();
	if (!jsonObj.contains("surface_poi_deltas") || !jsonObj["surface_poi_deltas"].is_array())
		return;
	for (const auto &entry : jsonObj["surface_poi_deltas"]) {
		if (!entry.is_object() || !entry.contains("key"))
			continue;
		SurfacePOIDelta d;
		d.discovered = entry.value("discovered", false);
		d.scanned = entry.value("scanned", false);
		d.missionKnown = entry.value("mission_known", false);
		s_deltas[entry.at("key").get<std::string>()] = d;
	}
}
