// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "Json.h"
#include "PlanetSurfaceView.h"
#include "Random.h"
#include "galaxy/Galaxy.h"
#include "galaxy/GalaxyGenerator.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "gameconsts.h"
#include "ship/SupercruiseController.h"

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
}
