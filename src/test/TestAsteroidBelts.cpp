// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "Json.h"
#include "Random.h"
#include "galaxy/AsteroidBelt.h"
#include "galaxy/Galaxy.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "gameconsts.h"
#include "planet/AsteroidBeltField.h"
#include "ship/SupercruiseController.h"

#include <cmath>
#include <vector>

namespace {

// Helper to verify no generated inner/outer belt overlaps any major planet's forbidden interval
void CheckNoBeltOverlap(const std::vector<AsteroidBeltGen::OrbitInterval> &forbidden, double innerAU, double outerAU)
{
	for (const auto &f : forbidden) {
		const bool disjoint = (outerAU <= f.minAU) || (innerAU >= f.maxAU);
		CHECK(disjoint);
	}
}

} // namespace

TEST_CASE("AsteroidBelts")
{
	SUBCASE("Frost line and Hill-sphere exclusion scaling")
	{
		CHECK(AsteroidBeltGen::ComputeFrostLineAU(1.0) == doctest::Approx(2.7));
		CHECK(AsteroidBeltGen::ComputeFrostLineAU(4.0) == doctest::Approx(5.4));
		CHECK(AsteroidBeltGen::ComputeFrostLineAU(0.01) == doctest::Approx(0.27));

		const double marginSmall = AsteroidBeltGen::ComputeHillExclusionMarginAU(1.0, 1.0, EARTH_MASS, SOL_MASS);
		const double marginGasGiant = AsteroidBeltGen::ComputeHillExclusionMarginAU(5.2, 5.2, EARTH_MASS * 317.8, SOL_MASS);
		CHECK(marginGasGiant > marginSmall * 3.0);
	}

	SUBCASE("Forbidden intervals ignore minor bodies and merge overlaps")
	{
		std::vector<AsteroidBeltGen::OrbitObstacle> obs = {
			{ 1.0, 0.02, EARTH_MASS, EARTH_RADIUS, false, false },
			{ 1.52, 0.09, EARTH_MASS * 0.107, EARTH_RADIUS * 0.53, false, false },
			// Ceres-like minor body at 2.77 AU should be ignored
			{ 2.77, 0.08, EARTH_MASS * 0.00015, 470000.0, false, true },
			// Gas giant at 5.2 AU
			{ 5.2, 0.05, EARTH_MASS * 317.8, EARTH_RADIUS * 11.2, true, false }
		};

		const auto forbidden = AsteroidBeltGen::BuildForbiddenIntervals(obs, SOL_MASS);
		REQUIRE(forbidden.size() >= 2);
		for (size_t i = 1; i < forbidden.size(); ++i) {
			CHECK(forbidden[i].minAU > forbidden[i - 1].maxAU);
		}

		double innerAU = 0.0, outerAU = 0.0;
		bool isBoundary = false;
		REQUIRE(AsteroidBeltGen::FindBestInnerGap(forbidden, obs, 0.25, 6.0, innerAU, outerAU, isBoundary));
		CHECK(isBoundary);
		CHECK(innerAU > 1.7);
		CHECK(outerAU < 4.5);
		CheckNoBeltOverlap(forbidden, innerAU, outerAU);
	}

	SUBCASE("Gap edge cases: 0 planets, 1 planet, inverted gas giant, tight binary")
	{
		// 0 planets
		std::vector<AsteroidBeltGen::OrbitObstacle> emptyObs;
		auto emptyForb = AsteroidBeltGen::BuildForbiddenIntervals(emptyObs, SOL_MASS);
		CHECK(emptyForb.empty());
		double in0 = 0.0, out0 = 0.0;
		bool bnd0 = false;
		CHECK(AsteroidBeltGen::FindBestInnerGap(emptyForb, emptyObs, 0.3, 4.0, in0, out0, bnd0));
		CHECK_FALSE(bnd0);

		// 1 planet at 1.0 AU
		std::vector<AsteroidBeltGen::OrbitObstacle> oneObs = {
			{ 1.0, 0.0, EARTH_MASS, EARTH_RADIUS, false, false }
		};
		auto oneForb = AsteroidBeltGen::BuildForbiddenIntervals(oneObs, SOL_MASS);
		double kIn = 0.0, kOut = 0.0;
		CHECK(AsteroidBeltGen::FindOuterKuiperZone(oneForb, 2.7, 65.0, kIn, kOut));
		CHECK(kIn >= 2.7 * 1.6);
		CHECK(kOut <= 65.0);

		// Inverted: Hot Jupiter at 0.4 AU, terrestrial at 2.0 AU -> still finds valid gap without overlap
		std::vector<AsteroidBeltGen::OrbitObstacle> invObs = {
			{ 0.4, 0.05, EARTH_MASS * 300.0, EARTH_RADIUS * 11.0, true, false },
			{ 2.0, 0.02, EARTH_MASS, EARTH_RADIUS, false, false }
		};
		auto invForb = AsteroidBeltGen::BuildForbiddenIntervals(invObs, SOL_MASS);
		double inInv = 0.0, outInv = 0.0;
		bool bndInv = false;
		CHECK(AsteroidBeltGen::FindBestInnerGap(invForb, invObs, 0.25, 6.0, inInv, outInv, bndInv));
		CheckNoBeltOverlap(invForb, inInv, outInv);

		// Tight binary companion at 2.0 AU -> maxStableAU = 0.60 AU -> no outer Kuiper belt
		double tightKIn = 0.0, tightKOut = 0.0;
		CHECK_FALSE(AsteroidBeltGen::FindOuterKuiperZone(oneForb, 2.7, 0.60, tightKIn, tightKOut));
	}

	SUBCASE("Geometry & double-precision 50 AU rebasing")
	{
		AsteroidBelt belt;
		belt.id = 1;
		belt.innerRadiusAU = 42.0;
		belt.outerRadiusAU = 48.0;
		belt.inclinationRad = 0.05;
		belt.ascendingNodeRad = 1.23;

		const matrix3x3d plane = belt.GetPlaneOrientation();
		const matrix3x3d ortho = plane * plane.Transpose();
		CHECK((ortho.VectorX() - vector3d(1.0, 0.0, 0.0)).Length() < 1e-12);
		CHECK((ortho.VectorY() - vector3d(0.0, 1.0, 0.0)).Length() < 1e-12);
		CHECK((ortho.VectorZ() - vector3d(0.0, 0.0, 1.0)).Length() < 1e-12);

		BeltCluster cl;
		cl.id = 1;
		cl.radiusAU = 45.0;
		cl.orbitalAngleRad = 0.75;
		cl.verticalOffsetKm = 1200.0;

		const vector3d pLocal = belt.GetClusterPosInBeltLocal(cl);
		const vector3d pHost = belt.GetClusterPosInHostFrame(cl);
		CHECK(pHost.Length() == doctest::Approx(pLocal.Length()).epsilon(1e-12));

		// Rebasing a 50-meter rock relative to camera at 45 AU retains sub-millimeter precision
		const vector3d rockPos = pLocal + vector3d(125.5, -40.25, 310.75);
		const vector3d camPos = pLocal;
		const vector3f relFloat(rockPos - camPos);
		CHECK(double(relFloat.x) == doctest::Approx(125.5).epsilon(1e-5));
		CHECK(double(relFloat.y) == doctest::Approx(-40.25).epsilon(1e-5));
		CHECK(double(relFloat.z) == doctest::Approx(310.75).epsilon(1e-5));
	}

	SUBCASE("Seed preservation, determinism, and Sol canonical belts")
	{
		Random dummyRng(42);
		RefCountedPtr<StarSystem::GeneratorAPI> solSys(
			new StarSystem::GeneratorAPI(SystemPath(0, 0, 0, 0), RefCountedPtr<Galaxy>(), nullptr, dummyRng));
		solSys->SetName("Sol");
		solSys->SetSeed(0);
		solSys->SetMetallicity(fixed(1, 2));
		solSys->SetHumanProx(fixed(1, 1));
		solSys->SetTotalPop(fixed(10, 1));

		struct BodyAccessor : public SystemBody {
			using SystemBody::m_name;
			using SystemBody::m_type;
			using SystemBody::m_mass;
			using SystemBody::m_radius;
		};

		SystemBody *star = solSys->NewBody();
		static_cast<BodyAccessor *>(star)->m_name = "Sol";
		static_cast<BodyAccessor *>(star)->m_type = SystemBody::TYPE_STAR_G;
		static_cast<BodyAccessor *>(star)->m_mass = fixed(1, 1);
		static_cast<BodyAccessor *>(star)->m_radius = fixed(1, 1);
		solSys->SetRootBody(star);
		solSys->AddStar(star);

		const Uint32 beforeCount = solSys->GetNumBodies();
		AsteroidBeltGen::GenerateForSystem(solSys.Get());
		CHECK(solSys->GetNumBodies() == beforeCount);
		REQUIRE(solSys->GetAsteroidBelts().size() == 2);
		CHECK(solSys->GetAsteroidBelts()[0].name == "Sol Main Asteroid Belt");
		CHECK(solSys->GetAsteroidBelts()[0].clusters.size() == 4);
		CHECK(solSys->GetAsteroidBelts()[0].clusters[0].name == "16 Psyche");
		CHECK(solSys->GetAsteroidBelts()[0].thicknessKm <= 0.6);
		CHECK(AsteroidBeltField::GetRockHalfThicknessM(solSys->GetAsteroidBelts()[0]) >= 140.0);
		CHECK(AsteroidBeltField::GetRockHalfThicknessM(solSys->GetAsteroidBelts()[0]) <= 300.0);
		CHECK(AsteroidBeltField::GetDustHalfThicknessM(solSys->GetAsteroidBelts()[0]) >= 45000.0);
		for (const BeltCluster &cl : solSys->GetAsteroidBelts()[0].clusters) {
			CHECK(cl.anchorRadiusM >= 1000.0);
			CHECK(cl.anchorRadiusM <= 8000.0);
			CHECK(cl.clusterRadiusKm >= 5.0);
			CHECK(cl.clusterRadiusKm <= 20.0);
		}
		CHECK(solSys->GetAsteroidBelts()[1].name == "Kuiper Belt");
		CHECK(solSys->GetAsteroidBelts()[1].clusters.size() == 3);
		CHECK(solSys->GetAsteroidBelts()[1].clusters[0].name == "50000 Quaoar");
		CHECK(solSys->GetAsteroidBelts()[1].thicknessKm <= 0.6);

		// Determinism: running again produces identical belts
		const auto firstBelts = solSys->GetAsteroidBelts();
		AsteroidBeltGen::GenerateForSystem(solSys.Get());
		REQUIRE(solSys->GetAsteroidBelts().size() == firstBelts.size());
		for (size_t i = 0; i < firstBelts.size(); ++i) {
			CHECK(solSys->GetAsteroidBelts()[i].seed == firstBelts[i].seed);
			CHECK(solSys->GetAsteroidBelts()[i].innerRadiusAU == doctest::Approx(firstBelts[i].innerRadiusAU));
			CHECK(solSys->GetAsteroidBelts()[i].outerRadiusAU == doctest::Approx(firstBelts[i].outerRadiusAU));
			CHECK(solSys->GetAsteroidBelts()[i].clusters.size() == firstBelts[i].clusters.size());
		}
	}

	SUBCASE("Depletion JSON serialization round-trip")
	{
		AsteroidBeltField field(nullptr);
		Json emptyIn = Json::object();
		field.FromJson(emptyIn); // Safe no-op on missing/legacy JSON

		Json sample = Json::array();
		sample.push_back(Json::array({ "1234567890123456789", 0.375f }));
		sample.push_back(Json::array({ "9876543210987654321", 0.0f }));
		field.FromJson(sample);

		Json out;
		field.ToJson(out);
		REQUIRE(out.is_array());
		CHECK(out.size() == 2);
	}

	SUBCASE("Keplerian belt angular speed and analytical velocity derivative")
	{
		AsteroidBelt belt;
		belt.id = 1;
		belt.innerRadiusAU = 2.15;
		belt.outerRadiusAU = 3.25; // mid = 2.7 AU
		belt.inclinationRad = 0.04;
		belt.ascendingNodeRad = 0.85;

		const double midM = 2.7 * AU;
		const double expectedOmega = std::sqrt(G * SOL_MASS / (midM * midM * midM));
		CHECK(belt.ComputeAngularSpeedRadPerSec(SOL_MASS) == doctest::Approx(expectedOmega));

		// Prograde check on un-tilted belt: RotateY(+phase) moves (-r, 0, 0) toward (0, 0, -r)
		AsteroidBelt flatBelt = belt;
		flatBelt.inclinationRad = 0.0;
		flatBelt.ascendingNodeRad = 0.0;
		const vector3d p0(-midM, 0.0, 0.0);
		const vector3d pEarly = flatBelt.GetPointPosInHostFrame(p0, 1000.0, SOL_MASS);
		CHECK(pEarly.z < 0.0);

		// Finite-difference check of analytical velocity derivative on tilted belt
		const vector3d localPt(2.5 * AU, 1200000.0, -1.1 * AU);
		const double tTest = 86400.0 * 120.0;
		const double dt = 1.0;
		const vector3d posMinus = belt.GetPointPosInHostFrame(localPt, tTest - dt, SOL_MASS);
		const vector3d posPlus = belt.GetPointPosInHostFrame(localPt, tTest + dt, SOL_MASS);
		const vector3d fdVel = (posPlus - posMinus) / (2.0 * dt);
		const vector3d anaVel = belt.GetPointVelInHostFrame(localPt, tTest, SOL_MASS);
		CHECK((fdVel - anaVel).Length() < 1e-4);
	}

	SUBCASE("Toroidal dust density and Supercruise EvaluateBeltClusterProximity")
	{
		AsteroidBelt belt;
		belt.innerRadiusAU = 2.0;
		belt.outerRadiusAU = 3.0;
		belt.thicknessKm = 0.42;

		const double midM = 2.5 * AU;
		CHECK(AsteroidBeltField::EvaluateTorusDensity(belt, vector3d(midM, 0.0, 0.0)) == doctest::Approx(1.0));
		const double midSlope = AsteroidBeltField::EvaluateTorusDensity(belt, vector3d(2.25 * AU, 0.0, 0.0));
		CHECK(midSlope > 0.1);
		CHECK(midSlope < 0.9);
		CHECK(AsteroidBeltField::EvaluateTorusDensity(belt, vector3d(1.5 * AU, 0.0, 0.0)) == 0.0);
		CHECK(AsteroidBeltField::EvaluateTorusDensity(belt, vector3d(midM, 500000.0, 0.0)) == 0.0);

		const double anchorR = 5000.0;
		const double clusterR = 15000.0;

		// Far outside 2,500 km drag sphere -> no drag, no drop
		const auto farOut = SupercruiseController::EvaluateBeltClusterProximity(
			vector3d(3500000.0, 0.0, 0.0), vector3d(-1.0, 0.0, 0.0), 5000000.0, anchorR, clusterR);
		CHECK_FALSE(farOut.inRingDrag);
		CHECK(farOut.strain == 0.0);
		CHECK(farOut.dropTrigger == SupercruiseController::RING_DROP_NONE);

		// Within 1,000 km at <= 1,000 km/s -> minor strain, Safe Disengage ready, escape relief
		const auto approaching = SupercruiseController::EvaluateBeltClusterProximity(
			vector3d(400000.0, 0.0, 0.0), vector3d(-1.0, 0.0, 0.0), 800000.0, anchorR, clusterR);
		CHECK(approaching.inRingDrag);
		CHECK(approaching.strain > 0.0);
		CHECK(approaching.strain <= SupercruiseController::BELT_MAX_GRAVITY_STRAIN + 1e-9);
		CHECK(approaching.safeDisengageReady);
		CHECK(approaching.dropTrigger == SupercruiseController::RING_DROP_NONE);

		const auto escaping = SupercruiseController::EvaluateBeltClusterProximity(
			vector3d(400000.0, 0.0, 0.0), vector3d(1.0, 0.0, 0.0), 800000.0, anchorR, clusterR);
		CHECK(escaping.strain < approaching.strain);
		CHECK(escaping.maxSpeed > approaching.maxSpeed);

		// Inside hazard sphere at safe speed -> safe immersion
		const auto enterSlow = SupercruiseController::EvaluateBeltClusterProximity(
			vector3d(12000.0, 0.0, 0.0), vector3d(-1.0, 0.0, 0.0), 800000.0, anchorR, clusterR);
		CHECK(enterSlow.dropTrigger == SupercruiseController::RING_DROP_SAFE_IMMERSION);

		// Inside hazard sphere above 1,000 km/s -> emergency drop
		const auto enterFast = SupercruiseController::EvaluateBeltClusterProximity(
			vector3d(12000.0, 0.0, 0.0), vector3d(-1.0, 0.0, 0.0), 2500000.0, anchorR, clusterR);
		CHECK(enterFast.dropTrigger == SupercruiseController::RING_DROP_EMERGENCY);

		// Actively flying outbound out of hazard sphere -> no drop
		const auto leaveCore = SupercruiseController::EvaluateBeltClusterProximity(
			vector3d(12000.0, 0.0, 0.0), vector3d(1.0, 0.0, 0.0), 500000.0, anchorR, clusterR);
		CHECK(leaveCore.dropTrigger == SupercruiseController::RING_DROP_NONE);
	}
}
