// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "Json.h"
#include "PlanetSurfaceView.h"
#include "Random.h"
#include "galaxy/AtmosphereParameters.h"
#include "galaxy/CustomSystem.h"
#include "galaxy/Galaxy.h"
#include "galaxy/GalaxyGenerator.h"
#include "galaxy/StarSystem.h"
#include "galaxy/StarSystemGenerator.h"
#include "galaxy/SystemBody.h"
#include "gameconsts.h"
#include "ship/SupercruiseController.h"
#include "terrain/Terrain.h"

#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

namespace {

class TestGalaxy : public Galaxy {
public:
	TestGalaxy() :
		Galaxy(RefCountedPtr<GalaxyGenerator>(), 50000.0f, 0.0f, 0.0f, "", "") {}

	Uint8 GetSectorDensity(const int, const int, const int) const override { return 0; }
};

struct DiscoveryBodyAccessor : public SystemBody {
	using SystemBody::m_name;
	using SystemBody::m_type;
	using SystemBody::m_mass;
	using SystemBody::m_radius;
};

} // namespace

TEST_CASE("BodyDiscovery")
{
	SUBCASE("Galaxy per-body discovery flags, version bumping, and JSON round-trip")
	{
		RefCountedPtr<TestGalaxy> galaxy(new TestGalaxy());
		REQUIRE(galaxy);

		const SystemPath sysPath(12, -4, 7, 3);
		const SystemPath starPath(12, -4, 7, 3, 0);
		const SystemPath planetPath(12, -4, 7, 3, 1);
		const SystemPath moonPath(12, -4, 7, 3, 5);
		const SystemPath otherSys(12, -4, 7, 4, 0);

		CHECK(galaxy->GetBodyDiscoveryFlags(starPath) == Galaxy::BODY_DISC_NONE);
		CHECK_FALSE(galaxy->HasAnyDiscoveredBodyInSystem(sysPath));

		const uint64_t v0 = galaxy->GetBodyDiscoveryVersion();
		CHECK(galaxy->AddBodyDiscoveryFlags(moonPath, Galaxy::BODY_DISC_PROXIMITY));
		CHECK(galaxy->GetBodyDiscoveryVersion() == v0 + 1);
		CHECK(galaxy->HasAnyDiscoveredBodyInSystem(sysPath));
		CHECK_FALSE(galaxy->HasAnyDiscoveredBodyInSystem(otherSys));

		// Idempotent add does not bump version
		CHECK_FALSE(galaxy->AddBodyDiscoveryFlags(moonPath, Galaxy::BODY_DISC_PROXIMITY));
		CHECK(galaxy->GetBodyDiscoveryVersion() == v0 + 1);

		CHECK(galaxy->AddBodyDiscoveryFlags(planetPath, Galaxy::BODY_DISC_ORBITAL_SCAN));
		CHECK(galaxy->AddBodyDiscoveryFlags(starPath, Galaxy::BODY_DISC_PROXIMITY | Galaxy::BODY_DISC_SURFACE_SCAN));
		CHECK(galaxy->GetBodyDiscoveryFlags(starPath) == (Galaxy::BODY_DISC_PROXIMITY | Galaxy::BODY_DISC_SURFACE_SCAN));

		Json root = Json::object();
		galaxy->SaveBodyDiscoveryFlagsToJson(root);

		RefCountedPtr<TestGalaxy> reloaded(new TestGalaxy());
		reloaded->LoadBodyDiscoveryFlagsFromJson(root);
		CHECK(reloaded->HasAnyDiscoveredBodyInSystem(sysPath));
		CHECK_FALSE(reloaded->HasAnyDiscoveredBodyInSystem(otherSys));
		CHECK(reloaded->GetBodyDiscoveryFlags(moonPath) == Galaxy::BODY_DISC_PROXIMITY);
		CHECK(reloaded->GetBodyDiscoveryFlags(planetPath) == Galaxy::BODY_DISC_ORBITAL_SCAN);
		CHECK(reloaded->GetBodyDiscoveryFlags(starPath) == (Galaxy::BODY_DISC_PROXIMITY | Galaxy::BODY_DISC_SURFACE_SCAN));
	}

	SUBCASE("StarSystem progressive discovery transitions")
	{
		RefCountedPtr<TestGalaxy> galaxy(new TestGalaxy());
		REQUIRE(galaxy);
		Random rng(42);
		const SystemPath sysPath(25, 0, -10, 0);
		RefCountedPtr<StarSystem::GeneratorAPI> sys(new StarSystem::GeneratorAPI(sysPath, galaxy, nullptr, rng));
		sys->SetExplored(StarSystem::eUNEXPLORED, 0.0);

		SystemBody *star = sys->NewBody();
		auto *starAcc = static_cast<DiscoveryBodyAccessor *>(star);
		starAcc->m_name = "Test Star";
		starAcc->m_type = SystemBody::TYPE_STAR_G;
		starAcc->m_mass = fixed(1, 1);
		starAcc->m_radius = fixed(1, 1);
		sys->SetRootBody(star);
		sys->AddStar(star);

		SystemBody *planet = sys->NewBody();
		auto *planetAcc = static_cast<DiscoveryBodyAccessor *>(planet);
		planetAcc->m_name = "Test Planet";
		planetAcc->m_type = SystemBody::TYPE_PLANET_TERRESTRIAL;
		planetAcc->m_mass = fixed(1, 1);
		planetAcc->m_radius = fixed(1, 1);

		// Initially unexplored: nothing discovered
		CHECK_FALSE(sys->HasAnyDiscoveredBody());
		CHECK_FALSE(sys->IsBodyDiscovered(star));
		CHECK_FALSE(sys->IsBodyDiscovered(planet));
		CHECK_FALSE(sys->HasBodyOrbitalVisual(star));
		CHECK_FALSE(sys->HasBodySurfaceGlobe(planet));

		// Arrival primary star proximity discovery -> gridded orb (not orbital-scanned yet)
		CHECK(sys->MarkBodyDiscoveredProximity(star));
		CHECK(sys->HasAnyDiscoveredBody());
		CHECK(sys->IsBodyDiscovered(star));
		CHECK_FALSE(sys->IsBodyDiscovered(planet));
		CHECK_FALSE(sys->HasBodyOrbitalVisual(star));

		// Planet orbital scan -> discovered + orbital thumbnail unlocked (surface still gated)
		CHECK(sys->MarkBodyScanned(planet, true));
		CHECK(sys->IsBodyDiscovered(planet));
		CHECK(sys->HasBodyOrbitalVisual(planet));
		CHECK_FALSE(sys->HasBodySurfaceGlobe(planet));

		// Planet surface scan -> surface globe unlocked
		CHECK(sys->MarkBodyScanned(planet, false));
		CHECK(sys->HasBodySurfaceGlobe(planet));

		// Known-at-start system unlocks everything automatically
		sys->SetExplored(StarSystem::eEXPLORED_AT_START, 0.0);
		CHECK(sys->IsKnownAtStart());
		CHECK(sys->IsBodyDiscovered(star));
		CHECK(sys->HasBodyOrbitalVisual(star));
		CHECK(sys->HasBodySurfaceGlobe(star));
	}

	SUBCASE("MarkBodyAndChildrenDiscoveredProximity parent-star grav-wobble")
	{
		RefCountedPtr<TestGalaxy> galaxy(new TestGalaxy());
		REQUIRE(galaxy);
		Random rng(99);
		const SystemPath sysPath(30, 5, -12, 1);
		RefCountedPtr<StarSystem::GeneratorAPI> sys(new StarSystem::GeneratorAPI(sysPath, galaxy, nullptr, rng));
		sys->SetExplored(StarSystem::eUNEXPLORED, 0.0);

		SystemBody *star = sys->NewBody();
		auto *starAcc = static_cast<DiscoveryBodyAccessor *>(star);
		starAcc->m_name = "Primary Star";
		starAcc->m_type = SystemBody::TYPE_STAR_G;
		starAcc->m_mass = fixed(1, 1);
		starAcc->m_radius = fixed(1, 1);
		sys->SetRootBody(star);
		sys->AddStar(star);

		SystemBody *planet = sys->NewBody();
		auto *planetAcc = static_cast<DiscoveryBodyAccessor *>(planet);
		planetAcc->m_name = "Child Planet";
		planetAcc->m_type = SystemBody::TYPE_PLANET_TERRESTRIAL;
		planetAcc->m_mass = fixed(1, 1);
		planetAcc->m_radius = fixed(1, 1);
		sys->LinkBodyParent(star, planet);

		SystemBody *moon = sys->NewBody();
		auto *moonAcc = static_cast<DiscoveryBodyAccessor *>(moon);
		moonAcc->m_name = "Child Moon";
		moonAcc->m_type = SystemBody::TYPE_PLANET_TERRESTRIAL;
		moonAcc->m_mass = fixed(1, 100);
		moonAcc->m_radius = fixed(1, 4);
		sys->LinkBodyParent(planet, moon);

		SystemBody *companion = sys->NewBody();
		auto *compAcc = static_cast<DiscoveryBodyAccessor *>(companion);
		compAcc->m_name = "Companion Star";
		compAcc->m_type = SystemBody::TYPE_STAR_M;
		compAcc->m_mass = fixed(1, 2);
		compAcc->m_radius = fixed(1, 2);
		sys->LinkBodyParent(star, companion);

		// Discovering primary star discovers it + child planet, but NOT companion star or grandchild moon
		CHECK(sys->MarkBodyAndChildrenDiscoveredProximity(star) == 2);
		CHECK(sys->IsBodyDiscovered(star));
		CHECK(sys->IsBodyDiscovered(planet));
		CHECK_FALSE(sys->IsBodyDiscovered(moon));
		CHECK_FALSE(sys->IsBodyDiscovered(companion));

		// Discovering planet discovers its child moon
		CHECK(sys->MarkBodyAndChildrenDiscoveredProximity(planet) == 1);
		CHECK(sys->IsBodyDiscovered(moon));
	}

	SUBCASE("ComputeRawBodyGravityStrain null safety")
	{
		CHECK(SupercruiseController::ComputeRawBodyGravityStrain(nullptr, 1000.0) == 0.0);
	}
}

TEST_CASE("PlanetSurfaceViewMath")
{
	SUBCASE("LatLonToUnitDir and UnitDirToLatLon round-trip")
	{
		const double cases[][2] = {
			{ 0.0, 0.0 },
			{ 45.0, 120.0 },
			{ -33.5, -70.25 },
			{ 89.0, 179.5 },
			{ -89.0, -179.5 }
		};
		for (const auto &c : cases) {
			const vector3d dir = PlanetSurfaceView::LatLonToUnitDir(c[0], c[1]);
			CHECK(dir.Length() == doctest::Approx(1.0).epsilon(1e-9));
			double latOut = 0.0, lonOut = 0.0;
			PlanetSurfaceView::UnitDirToLatLon(dir, latOut, lonOut);
			CHECK(latOut == doctest::Approx(c[0]).epsilon(1e-6));
			CHECK(lonOut == doctest::Approx(c[1]).epsilon(1e-6));
		}
	}

	SUBCASE("IntersectRaySphere hit and miss")
	{
		double t = 0.0;
		CHECK(PlanetSurfaceView::IntersectRaySphere(vector3d(0.0, 0.0, 10.0), vector3d(0.0, 0.0, -1.0), 3.0, t));
		CHECK(t == doctest::Approx(7.0).epsilon(1e-9));

		CHECK_FALSE(PlanetSurfaceView::IntersectRaySphere(vector3d(0.0, 5.0, 10.0), vector3d(0.0, 0.0, -1.0), 3.0, t));
		CHECK_FALSE(PlanetSurfaceView::IntersectRaySphere(vector3d(0.0, 0.0, 10.0), vector3d(0.0, 0.0, 1.0), 3.0, t));
	}

	SUBCASE("ClassifySurfaceBiome produces distinct grounded biomes")
	{
		RefCountedPtr<TestGalaxy> galaxy(new TestGalaxy());
		Random rng(7);
		RefCountedPtr<StarSystem::GeneratorAPI> sys(new StarSystem::GeneratorAPI(SystemPath(1, 2, 3, 0), galaxy, nullptr, rng));
		SystemBody *planet = sys->NewBody();
		auto *acc = static_cast<DiscoveryBodyAccessor *>(planet);
		acc->m_type = SystemBody::TYPE_PLANET_TERRESTRIAL;

		CHECK(PlanetSurfaceView::ClassifySurfaceBiome(planet, 0.0, 0.0, 5.0) == "Cryo-Ice Plains");
		CHECK(PlanetSurfaceView::ClassifySurfaceBiome(planet, 0.0, 100.0, 40.0) == "Steep Escarpment");
	}

	SUBCASE("ComputeSafeMinDistRadii prevents clipping into elevated terrain")
	{
		// 545.58 km moon with 24.01 km elevation (surfR/R = 1.044)
		const double moonMin = PlanetSurfaceView::ComputeSafeMinDistRadii(545580.0, 545580.0 + 24010.0, false);
		CHECK(moonMin > (545580.0 + 24010.0) / 545580.0);
		CHECK(moonMin < 1.06);

		// Phoebe (108.4 km) with 16 km elevation (surfR/R = 1.148)
		const double phoebeMin = PlanetSurfaceView::ComputeSafeMinDistRadii(108400.0, 108400.0 + 16000.0, false);
		CHECK(phoebeMin > 1.15);

		// Earth (6378 km) at sea level allows close orbital inspection
		const double earthMin = PlanetSurfaceView::ComputeSafeMinDistRadii(6378135.0, 6378135.0, false);
		CHECK(earthMin >= 1.003);
		CHECK(earthMin <= 1.01);

		// Gas Giant fixed clearance
		CHECK(PlanetSurfaceView::ComputeSafeMinDistRadii(70000000.0, 70000000.0, true) == doctest::Approx(1.15));
	}

	SUBCASE("CalcAtmosphereParams builds finite LUTs quickly")
	{
		RefCountedPtr<TestGalaxy> galaxy(new TestGalaxy());
		Random rng(13);
		RefCountedPtr<StarSystem::GeneratorAPI> sys(new StarSystem::GeneratorAPI(SystemPath(0, 0, 0, 0), galaxy, nullptr, rng));

		CustomSystem csys;
		csys.name = "Test Sol";
		csys.seed = 13;
		csys.numStars = 1;
		csys.primaryType[0] = SystemBody::TYPE_STAR_G;

		CustomSystemBody *cstar = new CustomSystemBody();
		cstar->bodyData.m_name = "Test Star";
		cstar->bodyData.m_type = SystemBody::TYPE_STAR_G;
		cstar->bodyData.m_mass = fixed(1, 1);
		cstar->bodyData.m_radius = fixed(1, 1);
		cstar->bodyData.m_averageTemp = 5778;

		CustomSystemBody *cearth = new CustomSystemBody();
		cearth->bodyData.m_name = "Test Earth";
		cearth->bodyData.m_type = SystemBody::TYPE_PLANET_TERRESTRIAL;
		cearth->bodyData.m_mass = fixed(1, 1);
		cearth->bodyData.m_radius = fixed(1, 1);
		cearth->bodyData.m_semiMajorAxis = fixed(1, 1);
		cearth->bodyData.m_averageTemp = 288;
		cearth->bodyData.m_volatileGas = fixed(1, 1);
		cearth->bodyData.m_atmosOxidizing = fixed(95, 100);
		cearth->bodyData.m_seed = 42;
		cstar->children.push_back(cearth);
		csys.sBody = cstar;
		csys.bodies.push_back(cstar);
		csys.bodies.push_back(cearth);

		StarSystemCustomGenerator customGen;
		REQUIRE(customGen.ApplyToSystem(rng, sys, &csys));
		REQUIRE(sys->GetRootBody());
		REQUIRE(sys->GetRootBody()->GetNumChildren() == 1);
		SystemBody *earth = sys->GetRootBody()->GetChildren()[0];
		REQUIRE(earth != nullptr);

		AtmosphereParameters ap;
		const auto t0 = std::chrono::steady_clock::now();
		earth->CalcAtmosphereParams(ap);
		const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - t0).count();

		CHECK(ap.atmosDensity > 0.0f);
		CHECK(ap.atmosRadius > 1.0f);
		CHECK(ap.logDensityMap[0].x > ap.logDensityMap[DENSITY_STEPS].x);
		for (int i = 0; i <= DENSITY_STEPS; ++i) {
			CHECK(std::isfinite(ap.logDensityMap[i].x));
			CHECK(std::isfinite(ap.logDensityMap[i].y));
		}
		for (int i = 0; i < (DENSITY_STEPS + 1) * (DENSITY_STEPS + 1); ++i) {
			CHECK(std::isfinite(ap.logDensityMapR[i]));
			CHECK(std::isfinite(ap.logDensityMapM[i]));
		}
		CHECK(elapsedMs < 50);
	}

	SUBCASE("InstanceThumbnailTerrain and CalcAtmosphereParams are deterministic and thread-safe")
	{
		RefCountedPtr<TestGalaxy> galaxy(new TestGalaxy());
		Random rng(29);
		RefCountedPtr<StarSystem::GeneratorAPI> sys(new StarSystem::GeneratorAPI(SystemPath(0, 0, 0, 0), galaxy, nullptr, rng));

		CustomSystem csys;
		csys.name = "Test Thumb Sys";
		csys.seed = 29;
		csys.numStars = 1;
		csys.primaryType[0] = SystemBody::TYPE_STAR_G;

		CustomSystemBody *cstar = new CustomSystemBody();
		cstar->bodyData.m_name = "Test Star";
		cstar->bodyData.m_type = SystemBody::TYPE_STAR_G;
		cstar->bodyData.m_mass = fixed(1, 1);
		cstar->bodyData.m_radius = fixed(1, 1);
		cstar->bodyData.m_averageTemp = 5778;

		CustomSystemBody *cearth = new CustomSystemBody();
		cearth->bodyData.m_name = "Test Rocky";
		cearth->bodyData.m_type = SystemBody::TYPE_PLANET_TERRESTRIAL;
		cearth->bodyData.m_mass = fixed(1, 1);
		cearth->bodyData.m_radius = fixed(1, 1);
		cearth->bodyData.m_semiMajorAxis = fixed(1, 1);
		cearth->bodyData.m_averageTemp = 288;
		cearth->bodyData.m_volatileGas = fixed(1, 1);
		cearth->bodyData.m_atmosOxidizing = fixed(95, 100);
		cearth->bodyData.m_seed = 77;
		cstar->children.push_back(cearth);
		csys.sBody = cstar;
		csys.bodies.push_back(cstar);
		csys.bodies.push_back(cearth);

		StarSystemCustomGenerator customGen;
		REQUIRE(customGen.ApplyToSystem(rng, sys, &csys));
		SystemBody *earth = sys->GetRootBody()->GetChildren()[0];
		REQUIRE(earth != nullptr);

		RefCountedPtr<Terrain> normalTerrain(Terrain::InstanceTerrain(earth));
		RefCountedPtr<Terrain> thumbTerrain(Terrain::InstanceThumbnailTerrain(earth));
		REQUIRE(normalTerrain.Valid());
		REQUIRE(thumbTerrain.Valid());

		const vector3d probeDir(0.25, 0.75, 0.61);
		const vector3d unitProbe = probeDir.Normalized();
		double hNormal = 0.0;
		double hThumb = 0.0;
		normalTerrain->GetHeights(&unitProbe, &hNormal, 1);
		thumbTerrain->GetHeights(&unitProbe, &hThumb, 1);
		CHECK(std::isfinite(hNormal));
		CHECK(std::isfinite(hThumb));
		CHECK(hThumb == doctest::Approx(hNormal));

		constexpr int kThreads = 4;
		std::vector<double> threadHeights(kThreads, -1.0);
		std::vector<float> threadDensities(kThreads, -1.0f);
		std::vector<std::thread> workers;
		workers.reserve(kThreads);
		for (int i = 0; i < kThreads; ++i) {
			workers.emplace_back([&, i]() {
				RefCountedPtr<Terrain> t(Terrain::InstanceThumbnailTerrain(earth));
				double h = -1.0;
				if (t.Valid()) {
					t->GetHeights(&unitProbe, &h, 1);
				}
				AtmosphereParameters ap;
				earth->CalcAtmosphereParams(ap);
				threadHeights[i] = h;
				threadDensities[i] = ap.atmosDensity;
			});
		}
		for (auto &w : workers) {
			w.join();
		}
		for (int i = 0; i < kThreads; ++i) {
			CHECK(std::isfinite(threadHeights[i]));
			CHECK(threadHeights[i] == doctest::Approx(hNormal));
			CHECK(threadDensities[i] > 0.0f);
		}
	}
}
