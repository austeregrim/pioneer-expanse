// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "Random.h"
#include "galaxy/SystemBody.h"
#include "perlin.h"
#include "terrain/PlanetaryGeology.h"
#include "terrain/Terrain.h"

#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

namespace {

class GeoTestBody : public SystemBody {
public:
	GeoTestBody() :
		SystemBody(SystemPath(0, 0, 0, 0, 0), nullptr)
	{
		m_type = SystemBody::TYPE_PLANET_TERRESTRIAL;
		m_aspectRatio = fixed(1, 1);
		m_radius = fixed(1, 1);
		m_mass = fixed(1, 1);
		m_averageTemp = 288;
		m_metallicity = fixed(5, 10);
		m_volcanicity = fixed(2, 10);
		m_volatileGas = fixed(12, 10);
		m_volatileLiquid = fixed(60, 100);
		m_volatileIces = fixed(8, 100);
		m_life = fixed(65, 100);
		m_seed = 0x13572468u;
		m_name = "GeoTestPlanet";
	}

	void Configure(uint32_t seed, int tempK, fixed gas, fixed liquid, fixed ices, fixed volc, fixed metal, fixed life)
	{
		m_seed = seed;
		m_averageTemp = tempK;
		m_volatileGas = gas;
		m_volatileLiquid = liquid;
		m_volatileIces = ices;
		m_volcanicity = volc;
		m_metallicity = metal;
		m_life = life;
	}
};

} // namespace

TEST_CASE("noise_with_deriv matches central finite differences")
{
	Random rng(0xDEADBEEFu);
	constexpr double eps = 1e-6;
	for (int i = 0; i < 200; ++i) {
		const vector3d p(rng.Double(-15.0, 15.0), rng.Double(-15.0, 15.0), rng.Double(-15.0, 15.0));
		vector3d analyticGrad;
		noise_with_deriv(p, analyticGrad);

		vector3d dummy;
		const double dx = (noise_with_deriv(p + vector3d(eps, 0.0, 0.0), dummy) - noise_with_deriv(p - vector3d(eps, 0.0, 0.0), dummy)) / (2.0 * eps);
		const double dy = (noise_with_deriv(p + vector3d(0.0, eps, 0.0), dummy) - noise_with_deriv(p - vector3d(0.0, eps, 0.0), dummy)) / (2.0 * eps);
		const double dz = (noise_with_deriv(p + vector3d(0.0, 0.0, eps), dummy) - noise_with_deriv(p - vector3d(0.0, 0.0, eps), dummy)) / (2.0 * eps);

		CHECK(std::abs(analyticGrad.x - dx) < 1e-4);
		CHECK(std::abs(analyticGrad.y - dy) < 1e-4);
		CHECK(std::abs(analyticGrad.z - dz) < 1e-4);
	}
}

TEST_CASE("PlanetaryGeology thread-safe lazy init and determinism")
{
	GeoTestBody body;
	RefCountedPtr<Terrain> terrain(Terrain::InstanceTerrain(&body));
	REQUIRE(terrain != nullptr);
	REQUIRE(std::string(terrain->GetHeightFractalName()) == "Geological");

	std::vector<vector3d> pts(256);
	for (int i = 0; i < 256; ++i) {
		const double t = (i + 0.5) / 256.0;
		const double y = 1.0 - 2.0 * t;
		const double r = std::sqrt(std::max(0.0, 1.0 - y * y));
		const double phi = i * 2.39996322972865332;
		pts[i] = vector3d(r * std::cos(phi), y, r * std::sin(phi)).Normalized();
	}

	std::vector<double> results[4];
	std::vector<std::thread> threads;
	for (int ti = 0; ti < 4; ++ti) {
		results[ti].resize(256);
		threads.emplace_back([&, ti]() {
			terrain->GetHeights(pts.data(), results[ti].data(), 256);
		});
	}
	for (auto &th : threads)
		th.join();

	for (int ti = 1; ti < 4; ++ti) {
		for (int i = 0; i < 256; ++i) {
			CHECK(results[ti][i] == results[0][i]);
		}
	}
}

TEST_CASE("PlanetaryGeology cubed-sphere cube-edge seam continuity")
{
	GeoTestBody body;
	body.Configure(0x42424242u, 270, fixed(5, 10), fixed(0, 10), fixed(2, 10), fixed(3, 10), fixed(5, 10), fixed(0, 10));
	RefCountedPtr<Terrain> terrain(Terrain::InstanceTerrain(&body));
	const double rad = terrain->GetPlanetRadius();

	// Straddle all 12 cube edges by ~20m (du = 1.5e-6 on each side of |u| = 1.0)
	constexpr double eps = 1.5e-6;
	double maxEdgeStepM = 0.0;
	for (int axis = 0; axis < 3; ++axis) {
		for (int s0 : { -1, 1 }) {
			for (int s1 : { -1, 1 }) {
				for (int s = -3; s <= 3; ++s) {
					const double t = double(s) * 0.25;
					auto makePt = [&](double dEdge) {
						double c[3] = { 0.0, 0.0, 0.0 };
						c[axis] = double(s0);
						c[(axis + 1) % 3] = double(s1) * (1.0 + dEdge);
						c[(axis + 2) % 3] = t;
						return vector3d(c[0], c[1], c[2]).Normalized();
					};
					const vector3d pA = makePt(-eps);
					const vector3d pB = makePt(+eps);
					double hA = 0.0, hB = 0.0;
					terrain->GetHeights(&pA, &hA, 1);
					terrain->GetHeights(&pB, &hB, 1);
					maxEdgeStepM = std::max(maxEdgeStepM, std::abs(hA - hB) * rad);
				}
			}
		}
	}
	CHECK(maxEdgeStepM < 8.0);
}

TEST_CASE("PlanetaryGeology physics differentiation, feature catalog, and LUT")
{
	// 1. Airless moon vs Earth-like crater count
	GeoTestBody moon;
	moon.Configure(0x99112233u, 180, fixed(0, 10), fixed(0, 10), fixed(1, 10), fixed(1, 10), fixed(4, 10), fixed(0, 10));
	RefCountedPtr<Terrain> tMoon(Terrain::InstanceTerrain(&moon));
	const PlanetaryGeology *gMoon = tMoon->GetPlanetaryGeology();
	REQUIRE(gMoon != nullptr);

	GeoTestBody earth;
	earth.Configure(0x99112233u, 288, fixed(12, 10), fixed(65, 100), fixed(5, 100), fixed(2, 10), fixed(5, 10), fixed(7, 10));
	RefCountedPtr<Terrain> tEarth(Terrain::InstanceTerrain(&earth));
	const PlanetaryGeology *gEarth = tEarth->GetPlanetaryGeology();
	REQUIRE(gEarth != nullptr);

	int moonCraters = 0, earthCraters = 0;
	for (const auto &f : gMoon->GetFeatureCatalog()) {
		if (f.kind == GeoFeatureKind::IMPACT_CRATER_MAJOR || f.kind == GeoFeatureKind::IMPACT_CRATER_MINERAL)
			++moonCraters;
	}
	for (const auto &f : gEarth->GetFeatureCatalog()) {
		if (f.kind == GeoFeatureKind::IMPACT_CRATER_MAJOR || f.kind == GeoFeatureKind::IMPACT_CRATER_MINERAL)
			++earthCraters;
	}
	CHECK(moonCraters > earthCraters);

	// 2. High-volcanicity dry world -> EFFECT_LAVA & volcanic features
	GeoTestBody lava;
	lava.Configure(0x77553311u, 640, fixed(2, 10), fixed(0, 10), fixed(0, 10), fixed(85, 100), fixed(6, 10), fixed(0, 10));
	RefCountedPtr<Terrain> tLava(Terrain::InstanceTerrain(&lava));
	CHECK((tLava->GetSurfaceEffects() & Terrain::EFFECT_LAVA) != 0);
	bool hasVolcFeat = false;
	for (const auto &f : tLava->GetPlanetaryGeology()->GetFeatureCatalog()) {
		if (f.kind == GeoFeatureKind::VOLCANIC_SHIELD_CALDERA || f.kind == GeoFeatureKind::GEYSER_FUMAROLE_BASIN)
			hasVolcFeat = true;
	}
	CHECK(hasVolcFeat);

	// 3. Liquid-bearing world -> EFFECT_WATER, rawCol.x < 0.15 on temperate ocean, fluvialSilt > 0
	CHECK((tEarth->GetSurfaceEffects() & Terrain::EFFECT_WATER) != 0);
	const vector3d eqPt = vector3d(1.0, 0.0, 0.0);
	const vector3d oceanCol = tEarth->GetColor(eqPt, 0.0, eqPt);
	CHECK(oceanCol.x < 0.15);

	bool hasFluvialSilt = false;
	for (int i = 0; i < 400; ++i) {
		const double t = (i + 0.5) / 400.0;
		const double y = 1.0 - 2.0 * t;
		const double r = std::sqrt(std::max(0.0, 1.0 - y * y));
		const double phi = i * 2.39996322972865332;
		const vector3d p = vector3d(r * std::cos(phi), y, r * std::sin(phi)).Normalized();
		double h = 0.0;
		tEarth->GetHeights(&p, &h, 1);
		if (h > 0.0) {
			const TerrainVertexProvenance prov = tEarth->GetVertexProvenance(p, h, p);
			if (prov.fluvialSilt > 0) {
				hasFluvialSilt = true;
				break;
			}
		}
	}
	CHECK(hasFluvialSilt);

	// 4. Stratigraphic LUT generation
	std::vector<uint8_t> lutPixels;
	int lutW = 0, lutH = 0;
	float invPeriod = 0.0f, strength = 0.0f;
	CHECK(tEarth->BuildStratigraphicLutRGBA8(lutPixels, lutW, lutH, invPeriod, strength));
	CHECK(lutW == 256);
	CHECK(lutH == 4);
	CHECK(lutPixels.size() == size_t(256 * 4 * 4));
	CHECK(strength > 0.0f);
	bool lutVaries = false;
	for (int x = 1; x < 256; ++x) {
		if (lutPixels[size_t(x) * 4] != lutPixels[0]) {
			lutVaries = true;
			break;
		}
	}
	CHECK(lutVaries);
}

TEST_CASE("PlanetaryGeology CPU throughput budget")
{
	GeoTestBody earth;
	RefCountedPtr<Terrain> terrain(Terrain::InstanceTerrain(&earth));

	std::vector<vector3d> pts(10000);
	std::vector<double> heights(10000);
	for (int i = 0; i < 10000; ++i) {
		const double t = (i + 0.5) / 10000.0;
		const double y = 1.0 - 2.0 * t;
		const double r = std::sqrt(std::max(0.0, 1.0 - y * y));
		const double phi = i * 2.39996322972865332;
		pts[i] = vector3d(r * std::cos(phi), y, r * std::sin(phi)).Normalized();
	}

	// Warm lazy generation first, then benchmark 10,000 vertex evaluations
	double warm = 0.0;
	terrain->GetHeights(&pts[0], &warm, 1);

	const auto t0 = std::chrono::steady_clock::now();
	terrain->GetHeights(pts.data(), heights.data(), pts.size());
	const auto t1 = std::chrono::steady_clock::now();
	const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
	CHECK(ms < 50.0);
}

TEST_CASE("PlanetaryGeology sub-10km multi-scale relief and color variance")
{
	GeoTestBody dry;
	dry.Configure(0x11223344u, 290, fixed(3, 10), fixed(0, 10), fixed(2, 100), fixed(25, 100), fixed(5, 10), fixed(0, 10));
	RefCountedPtr<Terrain> tDry(Terrain::InstanceTerrain(&dry));
	const double rad = tDry->GetPlanetRadius();

	// Verify sub-10km geometric relief exists (not cut off at 67km)
	const double stepAng = 500.0 / rad;
	int reliefHits = 0;
	double minLum = 10.0, maxLum = 0.0;
	for (int i = 0; i < 64; ++i) {
		const double t = (i + 0.5) / 64.0;
		const double y = 1.0 - 2.0 * t;
		const double r = std::sqrt(std::max(0.0, 1.0 - y * y));
		const double phi = i * 2.39996322972865332;
		const vector3d p0(r * std::cos(phi), y, r * std::sin(phi));
		const vector3d p1 = (p0 + vector3d(stepAng, 0.0, stepAng * 0.5)).Normalized();
		double h0 = 0.0, h1 = 0.0;
		tDry->GetHeights(&p0, &h0, 1);
		tDry->GetHeights(&p1, &h1, 1);
		if (std::abs(h0 - h1) * rad > 0.5)
			++reliefHits;
		const vector3d c = tDry->GetColor(p0, h0, p0);
		const double lum = 0.2126 * c.x + 0.7152 * c.y + 0.0722 * c.z;
		minLum = std::min(minLum, lum);
		maxLum = std::max(maxLum, lum);
	}
	CHECK(reliefHits >= 16);
	CHECK((maxLum - minLum) > 0.12);

	// Boiling 755C (1029 K) greenhouse world must never get liquid water oceans
	GeoTestBody boiling;
	boiling.Configure(0x55667788u, 1029, fixed(437, 100), fixed(50, 100), fixed(0, 100), fixed(60, 100), fixed(5, 10), fixed(0, 10));
	RefCountedPtr<Terrain> tBoiling(Terrain::InstanceTerrain(&boiling));
	REQUIRE(tBoiling->GetPlanetaryGeology() != nullptr);
	CHECK_FALSE(tBoiling->GetPlanetaryGeology()->HasLiquidSea());
	CHECK((tBoiling->GetSurfaceEffects() & Terrain::EFFECT_WATER) == 0);
}
