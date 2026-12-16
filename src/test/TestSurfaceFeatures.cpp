// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Json.h"
#include "doctest.h"
#include "galaxy/SystemBody.h"
#include "planet/SurfaceFeatureGenerator.h"

#include <algorithm>
#include <cmath>

namespace {

class SurfacePOITestBody : public SystemBody {
public:
	SurfacePOITestBody(SystemPath path, uint32_t seed) :
		SystemBody(path, nullptr)
	{
		m_type = SystemBody::TYPE_PLANET_TERRESTRIAL;
		m_aspectRatio = fixed(1, 1);
		m_radius = fixed(1, 1);
		m_mass = fixed(1, 1);
		m_averageTemp = 265;
		m_metallicity = fixed(55, 100);
		m_volcanicity = fixed(45, 100);
		m_volatileGas = fixed(8, 10);
		m_volatileLiquid = fixed(15, 100);
		m_volatileIces = fixed(20, 100);
		m_life = fixed(10, 100);
		m_seed = seed;
		m_name = "POITestWorld";
	}
};

} // namespace

TEST_CASE("SurfaceFeatureGenerator deterministic POIs, unified reveal, and search areas")
{
	SurfaceFeatureGenerator::ClearDeltas();
	SystemPath path(1, -2, 3, 4, 2);
	SurfacePOITestBody body(path, 0xCAFEBABEu);

	auto poisA = SurfaceFeatureGenerator::GetOrGeneratePOIs(&body, nullptr);
	auto poisB = SurfaceFeatureGenerator::GetOrGeneratePOIs(&body, nullptr);
	REQUIRE(poisA.size() >= 4);
	REQUIRE(poisA.size() == poisB.size());

	const SurfacePOIDelta emptyDelta;
	const double planetR = body.GetRadius();
	std::vector<std::string> seenNames;
	std::vector<std::string> seenUnidNames;
	int kindCounts[static_cast<size_t>(SurfacePOIKind::COUNT)] = {};

	for (size_t i = 0; i < poisA.size(); ++i) {
		const auto &p = poisA[i];
		CHECK(p.id == poisB[i].id);
		CHECK(p.kind == poisB[i].kind);
		CHECK(p.name == poisB[i].name);
		CHECK_FALSE(p.unidentifiedName.empty());
		CHECK_FALSE(p.unidentifiedDescription.empty());
		CHECK_FALSE(p.orbitalClass.empty());
		CHECK(p.unidentifiedName == poisB[i].unidentifiedName);
		CHECK(p.orbitalClass == poisB[i].orbitalClass);
		CHECK(std::abs(p.latDeg) <= 90.0);
		CHECK(std::abs(p.lonDeg) <= 180.0);
		CHECK(std::abs(p.searchLatDeg) <= 90.0);
		CHECK(std::abs(p.searchLonDeg) <= 180.0);
		CHECK(std::find(seenNames.begin(), seenNames.end(), p.name) == seenNames.end());
		CHECK(std::find(seenUnidNames.begin(), seenUnidNames.end(), p.unidentifiedName) == seenUnidNames.end());
		seenNames.push_back(p.name);
		seenUnidNames.push_back(p.unidentifiedName);

		if (p.kind == SurfacePOIKind::DIAMOND_CRATER ||
			p.kind == SurfacePOIKind::PRECIOUS_METAL_CRATER ||
			p.kind == SurfacePOIKind::CRATER_MONOLITH) {
			CHECK(p.orbitalClass == "crater");
			CHECK(p.unidentifiedName.rfind("Impact Crater Anomaly", 0) == 0);
		} else if (p.kind == SurfacePOIKind::GEYSER_PLUME || p.kind == SurfacePOIKind::FUMAROLE_VENT) {
			CHECK(p.orbitalClass == "vent");
			CHECK(p.unidentifiedName.rfind("Outgassing Vent Signature", 0) == 0);
		} else if (p.kind == SurfacePOIKind::HOGBACK_FORMATION || p.kind == SurfacePOIKind::BASALT_PILLARS) {
			CHECK(p.orbitalClass == "formation");
			CHECK(p.unidentifiedName.rfind("Unidentified Rock Formation", 0) == 0);
		} else if (p.kind == SurfacePOIKind::CRASHED_WRECK) {
			CHECK(p.orbitalClass == "beacon");
			CHECK(p.unidentifiedName.rfind("Distress Beacon", 0) == 0);
		}
		++kindCounts[static_cast<size_t>(p.kind)];
		CHECK(kindCounts[static_cast<size_t>(p.kind)] <= 2);
		CHECK(p.unitDir.Dot(poisB[i].unitDir) > 0.999999);
		CHECK(p.searchUnitDir.Dot(poisB[i].searchUnitDir) > 0.999999);
		CHECK(p.searchRadiusM == doctest::Approx(poisB[i].searchRadiusM));

		// Unified Surface Scan reveal: 100% of POIs visible when bodyScanned == true, hidden when false
		CHECK_FALSE(SurfaceFeatureGenerator::IsPOIVisible(p, emptyDelta, false));
		CHECK(SurfaceFeatureGenerator::IsPOIVisible(p, emptyDelta, true));

		const bool isLocalized =
			(p.kind == SurfacePOIKind::CRASHED_WRECK ||
			 p.kind == SurfacePOIKind::DIAMOND_CRATER ||
			 p.kind == SurfacePOIKind::PRECIOUS_METAL_CRATER ||
			 p.kind == SurfacePOIKind::GEYSER_PLUME ||
			 p.kind == SurfacePOIKind::FUMAROLE_VENT);

		if (isLocalized) {
			CHECK(p.searchRadiusM > 0.0);
			const double dot = std::clamp(p.unitDir.Dot(p.searchUnitDir), -1.0, 1.0);
			const double arcDistM = std::acos(dot) * planetR;
			CHECK(arcDistM < p.searchRadiusM);
			CHECK(arcDistM < 3000.0);
		} else {
			CHECK(p.searchRadiusM == 0.0);
			CHECK(p.unitDir.Dot(p.searchUnitDir) > 0.999999);
		}
	}

	SurfaceFeatureGenerator::MarkMissionKnown(path, poisA[0].id);
	CHECK(SurfaceFeatureGenerator::IsPOIVisible(poisA[0], SurfaceFeatureGenerator::GetDelta(path, poisA[0].id), false));

	SurfaceFeatureGenerator::MarkDiscovered(path, poisA[1].id);
	CHECK(SurfaceFeatureGenerator::IsPOIVisible(poisA[1], SurfaceFeatureGenerator::GetDelta(path, poisA[1].id), false));
}

TEST_CASE("SurfaceFeatureGenerator JSON delta persistence")
{
	SurfaceFeatureGenerator::ClearDeltas();
	SystemPath path(5, 6, -1, 2, 1);
	const uint32_t poiId = 424242u;

	SurfaceFeatureGenerator::MarkScanned(path, poiId);
	SurfaceFeatureGenerator::MarkMissionKnown(path, poiId);

	Json saved = Json::object();
	SurfaceFeatureGenerator::SaveToJson(saved);
	SurfaceFeatureGenerator::ClearDeltas();

	SurfacePOIDelta cleared = SurfaceFeatureGenerator::GetDelta(path, poiId);
	CHECK_FALSE(cleared.discovered);
	CHECK_FALSE(cleared.scanned);
	CHECK_FALSE(cleared.missionKnown);

	SurfaceFeatureGenerator::LoadFromJson(saved);
	SurfacePOIDelta restored = SurfaceFeatureGenerator::GetDelta(path, poiId);
	CHECK(restored.discovered);
	CHECK(restored.scanned);
	CHECK(restored.missionKnown);
}
