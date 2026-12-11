// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "ship/SupercruiseController.h"
#include "ship/Visibility.h"
#include <cmath>
#include <vector>

TEST_CASE("Visibility")
{
	SUBCASE("SegmentIntersectsSphere and IsOccluded")
	{
		const vector3d center(500.0, 0.0, 0.0);
		const double radius = 100.0;

		// Direct hit through planet center
		CHECK(Visibility::SegmentIntersectsSphere(vector3d(0.0, 0.0, 0.0), vector3d(1000.0, 0.0, 0.0), center, radius));
		// Grazing miss outside sphere radius
		CHECK_FALSE(Visibility::SegmentIntersectsSphere(vector3d(0.0, 105.0, 0.0), vector3d(1000.0, 105.0, 0.0), center, radius));
		// Body behind observer
		CHECK_FALSE(Visibility::SegmentIntersectsSphere(vector3d(700.0, 0.0, 0.0), vector3d(1200.0, 0.0, 0.0), center, radius));
		// Body beyond target
		CHECK_FALSE(Visibility::SegmentIntersectsSphere(vector3d(0.0, 0.0, 0.0), vector3d(350.0, 0.0, 0.0), center, radius));
		// Endpoint inside sphere does not self-occlude
		CHECK_FALSE(Visibility::SegmentIntersectsSphere(vector3d(450.0, 0.0, 0.0), vector3d(1000.0, 0.0, 0.0), center, radius));

		std::vector<Visibility::OccluderVolume> occluders = {
			{ vector3d(0.0, 500.0, 0.0), 50.0, Visibility::OccluderKind::Body },
			{ center, radius, Visibility::OccluderKind::Anomaly }
		};
		CHECK(Visibility::IsOccluded(vector3d(0.0, 0.0, 0.0), vector3d(1000.0, 0.0, 0.0), occluders));
		CHECK_FALSE(Visibility::IsOccluded(vector3d(0.0, -200.0, 0.0), vector3d(1000.0, -200.0, 0.0), occluders));
	}

	SUBCASE("IsWithinFieldOfView respects 65-degree police cone")
	{
		const vector3d fwd(0.0, 0.0, -1.0);
		const double halfAngle = Visibility::POLICE_WITNESS_FOV_FULL_ANGLE_DEG * 0.5; // 32.5 deg

		// Straight ahead -> inside
		CHECK(Visibility::IsWithinFieldOfView(fwd, vector3d(0.0, 0.0, -1000.0), halfAngle));
		// 20 deg off-axis -> inside
		const double rad20 = 20.0 * (M_PI / 180.0);
		CHECK(Visibility::IsWithinFieldOfView(fwd, vector3d(std::sin(rad20), 0.0, -std::cos(rad20)), halfAngle));
		// 40 deg off-axis -> outside 65 deg full cone (half angle 32.5 deg)
		const double rad40 = 40.0 * (M_PI / 180.0);
		CHECK_FALSE(Visibility::IsWithinFieldOfView(fwd, vector3d(std::sin(rad40), 0.0, -std::cos(rad40)), halfAngle));
		// Directly behind -> outside
		CHECK_FALSE(Visibility::IsWithinFieldOfView(fwd, vector3d(0.0, 0.0, 1000.0), halfAngle));
	}

	SUBCASE("TransponderState instant-off and <= 1s warmup")
	{
		Visibility::TransponderState xp;
		CHECK(xp.IsActive());
		CHECK(xp.IsRequested());
		CHECK_FALSE(xp.IsWarmingUp());

		// Off is instant
		xp.Set(false);
		CHECK_FALSE(xp.IsActive());
		CHECK_FALSE(xp.IsRequested());
		CHECK_FALSE(xp.IsWarmingUp());

		// On takes <= 1s (0.85s)
		CHECK(Visibility::TransponderState::WARMUP_TIME <= 1.0f);
		xp.Set(true);
		CHECK(xp.IsRequested());
		CHECK(xp.IsWarmingUp());
		CHECK_FALSE(xp.IsActive());

		xp.Update(0.5f);
		CHECK(xp.IsWarmingUp());
		CHECK_FALSE(xp.IsActive());

		// Turning off mid-warmup is instant
		xp.Set(false);
		CHECK_FALSE(xp.IsActive());
		CHECK_FALSE(xp.IsWarmingUp());

		// Full warmup completes cleanly
		xp.Set(true);
		xp.Update(0.9f);
		CHECK(xp.IsActive());
		CHECK_FALSE(xp.IsWarmingUp());
	}

	SUBCASE("EvaluateSensorVisibility covers FTL, sublight, dark, and locked targets")
	{
		Visibility::SensorVisibilityParams p;
		p.targetAlive = true;
		p.targetInSpace = true;
		p.targetDocked = false;
		p.targetInSC = true;
		p.targetIsFTL = true;
		p.targetTransponderActive = false;
		p.observerInSC = false; // Sub-light observer!
		p.hasExistingLock = false;
		p.isOccluded = false;
		p.distance = 1.0e12;
		p.darkSensorRange = 0.0;

		// Sub-light observer sees dark >= 1c FTL ship with clear LOS
		CHECK(Visibility::EvaluateSensorVisibility(p));

		// Occlusion hides even FTL light
		p.isOccluded = true;
		CHECK_FALSE(Visibility::EvaluateSensorVisibility(p));

		// Dark sub-1c ship beyond 1 km is hidden without sensor or lock
		p.isOccluded = false;
		p.targetIsFTL = false;
		p.targetInSC = false;
		p.distance = 5000.0;
		CHECK_FALSE(Visibility::EvaluateSensorVisibility(p));

		// Visible within 1 km sub-light (visual hull ID)
		p.distance = 950.0;
		CHECK(Visibility::EvaluateSensorVisibility(p));

		// Visible within dark-ship sensor array range
		p.distance = 12000.0;
		p.darkSensorRange = Visibility::GetDarkSensorRangeForLevel(1); // 15 km
		CHECK(Visibility::EvaluateSensorVisibility(p));
		p.distance = 20000.0;
		CHECK_FALSE(Visibility::EvaluateSensorVisibility(p));

		// Transponder ON below 1c is visible/targetable
		p.targetTransponderActive = true;
		CHECK(Visibility::EvaluateSensorVisibility(p));
	}

	SUBCASE("EvaluateLockPersistence survives mode/speed/transponder, breaks on LOS/dock/death")
	{
		CHECK(Visibility::EvaluateLockPersistence(true, true, false, false, false));
		CHECK_FALSE(Visibility::EvaluateLockPersistence(false, true, false, false, false)); // dead
		CHECK_FALSE(Visibility::EvaluateLockPersistence(true, false, false, false, false)); // left system
		CHECK_FALSE(Visibility::EvaluateLockPersistence(true, true, true, false, false));  // target docked
		CHECK_FALSE(Visibility::EvaluateLockPersistence(true, true, false, true, false));  // observer docked
		CHECK_FALSE(Visibility::EvaluateLockPersistence(true, true, false, false, true));  // occluded
	}

	SUBCASE("EvaluateIdentityReadable enforces transponder and 1 km sub-light hull ID rule")
	{
		// Transponder ON -> readable at any speed/mode
		CHECK(Visibility::EvaluateIdentityReadable(true, true, true, 1e12));
		CHECK(Visibility::EvaluateIdentityReadable(true, false, true, 1e12));

		// Dark in supercruise -> NEVER readable even within 1 km
		CHECK_FALSE(Visibility::EvaluateIdentityReadable(false, true, true, 500.0));
		CHECK_FALSE(Visibility::EvaluateIdentityReadable(false, false, true, 500.0));
		CHECK_FALSE(Visibility::EvaluateIdentityReadable(false, true, false, 500.0));

		// Dark in normal space -> readable <= 1 km only
		CHECK(Visibility::EvaluateIdentityReadable(false, false, false, 999.0));
		CHECK_FALSE(Visibility::EvaluateIdentityReadable(false, false, false, 1001.0));
	}
}

TEST_CASE("Supercruise entry threshold and smooth acceleration transition")
{
	CHECK(SupercruiseController::MIN_ENGAGE_SPEED == doctest::Approx(350.0));

	double speed = SupercruiseController::MIN_ENGAGE_SPEED;
	const double desiredSpeed = 150000.0; // 150 km/s at 75% throttle
	const float dt = 1.0f / 60.0f;

	// First frame starts ramping smoothly from current sublight velocity instead of snapping to 30 km/s
	speed = SupercruiseController::StepSpeed(speed, desiredSpeed, 0.75, 0.0, true, dt);
	CHECK(speed > 350.0);
	CHECK(speed < 1000.0);

	// Stepping over 5 seconds crosses MIN_SPEED smoothly and reaches desiredSpeed
	bool sawIntermediate = false;
	for (int i = 0; i < 300; ++i) {
		speed = SupercruiseController::StepSpeed(speed, desiredSpeed, 0.75, 0.0, true, dt);
		if (speed > 2000.0 && speed < SupercruiseController::MIN_SPEED)
			sawIntermediate = true;
	}
	CHECK(sawIntermediate);
	CHECK(speed == doctest::Approx(desiredSpeed));

	// Once >= MIN_SPEED, zero throttle decelerates smoothly and floors at MIN_SPEED (30 km/s)
	for (int i = 0; i < 300; ++i) {
		speed = SupercruiseController::StepSpeed(speed, SupercruiseController::MIN_SPEED, 0.0, 0.0, false, dt);
	}
	CHECK(speed == doctest::Approx(SupercruiseController::MIN_SPEED));
}

TEST_CASE("SupercruiseAutopilotMk3AndMk4")
{
	SUBCASE("ComputeSafeSurveyOrbitRadius")
	{
		// Standard rocky planet (~6,000 km radius, exclusion ~7,800 km), orbital scan up to 60,000 km
		const double planetR = 6.0e6;
		const double planetExcl = 7.8e6;
		const double rOrbit = SupercruiseController::ComputeSafeSurveyOrbitRadius(
			planetExcl, planetR, false, false, 0.0, 0.0, 60.0e6, 0.0, false);
		CHECK(rOrbit >= planetExcl * 1.35);
		CHECK(rOrbit <= 60.0e6 * 0.90);

		// Tiny moon/asteroid (20 km radius) still enforces >= 250 km turn-rate radius floor
		const double tinyR = SupercruiseController::ComputeSafeSurveyOrbitRadius(
			30.0e3, 20.0e3, false, false, 0.0, 0.0, 10.0e6, 0.0, false);
		CHECK(tinyR >= 250000.0);

		// Star enforces corona clearance (>= max(excl * 2.1, bodyRadius * 2.5))
		const double starR = 7.0e8;
		const double starExcl = 1.4e9;
		const double starOrbit = SupercruiseController::ComputeSafeSurveyOrbitRadius(
			starExcl, starR, true, false, 0.0, 0.0, 10.0e9, 0.0, false);
		CHECK(starOrbit >= starExcl * 2.1);

		// Ringed gas giant:
		// 1) Equatorial orbit requested inside the ring band pushes outside outer ring edge (> ringOuter * 1.15)
		const double ggR = 7.0e7;
		const double ggExcl = 8.4e7;
		const double ringIn = 1.6e8;
		const double ringOut = 2.4e8;
		const double eqOrbit = SupercruiseController::ComputeSafeSurveyOrbitRadius(
			ggExcl, ggR, false, true, ringIn, ringOut, 5.0e8, 2.0e8, false);
		CHECK(eqOrbit >= ringOut * 1.15);

		// 2) Polar sweep with inner clearance can skim inside inner ring edge
		const double polarOrbit = SupercruiseController::ComputeSafeSurveyOrbitRadius(
			ggExcl, ggR, false, true, ringIn, ringOut, 5.0e8, 2.0e8, true);
		CHECK(polarOrbit < ringIn);
		CHECK(polarOrbit >= ggExcl * 1.28);

		// 3) Tight inner ring that would intrude inside exclusion clearance pushes polar sweep outside rings
		const double tightPolarOrbit = SupercruiseController::ComputeSafeSurveyOrbitRadius(
			ggExcl, ggR, false, true, 1.0e8, 1.8e8, 5.0e8, 1.2e8, true);
		CHECK(tightPolarOrbit >= 1.8e8 * 1.15);
	}

	SUBCASE("ComputeAssistApproachThrottle")
	{
		// assistLevel: 1 = Autopilot Mk 2, 2 = Autopilot Mk 3, 3 = Autopilot Mk 4
		// Mk 3 / Mk 4 use full 1.0 throttle in aligned deep space
		const double mk3Deep = SupercruiseController::ComputeAssistApproachThrottle(
			1.0e12, 5.0e8, 1.0e10, 1.0, false, false, 2);
		CHECK(mk3Deep == doctest::Approx(1.0));
		const double mk4Deep = SupercruiseController::ComputeAssistApproachThrottle(
			1.0e12, 5.0e8, 1.0e10, 1.0, false, true, 3);
		CHECK(mk4Deep == doctest::Approx(1.0));

		// Mk 2 (assistLevel 1) caps cruise throttle at 0.75
		const double mk2Deep = SupercruiseController::ComputeAssistApproachThrottle(
			1.0e12, 5.0e8, 1.0e10, 1.0, false, false, 1);
		CHECK(mk2Deep == doctest::Approx(0.75));

		// Slowdown warning or high closing velocity triggers predictive braking on Mk 3 / Mk 4
		const double mk3Brake = SupercruiseController::ComputeAssistApproachThrottle(
			1.0e8, 8.0e7, 5.0e6, 1.0, true, false, 2);
		CHECK(mk3Brake < 0.3);
		const double mk4Brake = SupercruiseController::ComputeAssistApproachThrottle(
			1.0e8, 8.0e7, 5.0e6, 1.0, true, true, 3);
		CHECK(mk4Brake < 0.3);

		// Mk 2 (assistLevel 1) brakes to 0.15 only near orbit (< 1.5 Mm) when overspeeding
		const double mk2OrbitBrake = SupercruiseController::ComputeAssistApproachThrottle(
			1.0e6, 2.0e6, 5.0e6, 1.0, true, true, 1);
		CHECK(mk2OrbitBrake == doctest::Approx(0.15));
	}

	SUBCASE("ComputeOrbitSteeringDir")
	{
		const double orbitR = 1.0e7;
		const double exclR = 5.0e6;
		const vector3d tangent(0.0, 1.0, 0.0);

		// Far approach (> 2.2 * orbitR) steers toward limb point rather than direct center
		const vector3d farToBody(5.0e7, 0.0, 0.0);
		const vector3d farDir = SupercruiseController::ComputeOrbitSteeringDir(farToBody, tangent, orbitR, exclR);
		CHECK(farDir.Length() == doctest::Approx(1.0));
		CHECK(farDir.y > 0.1);
		CHECK(farDir.x > 0.8);

		// At exact orbit radius, steers essentially along tangent
		const vector3d onOrbitToBody(orbitR, 0.0, 0.0);
		const vector3d onOrbitDir = SupercruiseController::ComputeOrbitSteeringDir(onOrbitToBody, tangent, orbitR, exclR);
		CHECK(onOrbitDir.Length() == doctest::Approx(1.0));
		CHECK(onOrbitDir.y > 0.95);

		// Inside exclusion safety zone (< 1.18 * exclR), pushes strongly outward away from body
		const vector3d closeToBody(exclR * 1.05, 0.0, 0.0);
		const vector3d escapeDir = SupercruiseController::ComputeOrbitSteeringDir(closeToBody, tangent, orbitR, exclR);
		CHECK(escapeDir.Length() == doctest::Approx(1.0));
		CHECK(escapeDir.x < -0.5);
	}
}

TEST_CASE("SupercruiseInterdiction")
{
	SUBCASE("ComputeMaxInterdictionRange and EvaluateInterdictionEnvelope")
	{
		const double speed2001c = 2001.0 * SupercruiseController::LIGHT_SPEED;
		const double ls = SupercruiseController::LIGHT_SPEED;

		// Max range caps at 20 ls (level 1), 25 ls (level 2), 30 ls (level 3) — never 40+ AU
		CHECK(SupercruiseController::ComputeMaxInterdictionRange(speed2001c, speed2001c, 1) == doctest::Approx(20.0 * ls));
		CHECK(SupercruiseController::ComputeMaxInterdictionRange(speed2001c, speed2001c, 2) == doctest::Approx(25.0 * ls));
		CHECK(SupercruiseController::ComputeMaxInterdictionRange(speed2001c, speed2001c, 3) == doctest::Approx(30.0 * ls));

		const vector3d targetFwd(0.0, 0.0, -1.0);
		int failCode = 0;

		// Valid close rear-hemisphere pursuit with matched speed & vector
		CHECK(SupercruiseController::EvaluateInterdictionEnvelope(
			vector3d(0.0, 0.0, -12.0 * ls), speed2001c * 1.05, speed2001c,
			targetFwd, targetFwd, 1, &failCode));
		CHECK(failCode == SupercruiseController::INTERDICT_OK);

		// Rejects distant 40 AU (20,000 ls) and 100 ls attackers even at 2001c
		CHECK_FALSE(SupercruiseController::EvaluateInterdictionEnvelope(
			vector3d(0.0, 0.0, -100.0 * ls), speed2001c, speed2001c,
			targetFwd, targetFwd, 1, &failCode));
		CHECK(failCode == SupercruiseController::INTERDICT_FAIL_RANGE);

		CHECK_FALSE(SupercruiseController::EvaluateInterdictionEnvelope(
			vector3d(0.0, 0.0, -20000.0 * ls), speed2001c, speed2001c,
			targetFwd, targetFwd, 3, &failCode));
		CHECK(failCode == SupercruiseController::INTERDICT_FAIL_RANGE);

		// Rejects large speed mismatches (0.4x too slow, 2.0x too fast)
		CHECK_FALSE(SupercruiseController::EvaluateInterdictionEnvelope(
			vector3d(0.0, 0.0, -10.0 * ls), speed2001c * 0.40, speed2001c,
			targetFwd, targetFwd, 1, &failCode));
		CHECK(failCode == SupercruiseController::INTERDICT_FAIL_TOO_SLOW);

		CHECK_FALSE(SupercruiseController::EvaluateInterdictionEnvelope(
			vector3d(0.0, 0.0, -10.0 * ls), speed2001c * 2.0, speed2001c,
			targetFwd, targetFwd, 1, &failCode));
		CHECK(failCode == SupercruiseController::INTERDICT_FAIL_TOO_FAST);

		// Rejects crossing flight vector (38 deg off target heading) even when behind target tail & aiming within aim cone
		const double rad20 = 20.0 * (M_PI / 180.0);
		const double rad38 = 38.0 * (M_PI / 180.0);
		const vector3d rel20(std::sin(rad20) * (10.0 * ls), 0.0, -std::cos(rad20) * (10.0 * ls));
		const vector3d fwd38(std::sin(rad38), 0.0, -std::cos(rad38));
		CHECK_FALSE(SupercruiseController::EvaluateInterdictionEnvelope(
			rel20, speed2001c, speed2001c,
			fwd38, targetFwd, 1, &failCode));
		CHECK(failCode == SupercruiseController::INTERDICT_FAIL_VECTOR_MISMATCH);
	}

	SUBCASE("ComputeEscapeWanderDeflection and StepInterdictionTugOfWar")
	{
		// Zero deflection at t = 0 so Escape Vector spawns centered on target nose
		double yaw0 = 1.0, pitch0 = 1.0;
		SupercruiseController::ComputeEscapeWanderDeflection(0.0, 1.0, yaw0, pitch0);
		CHECK(yaw0 == doctest::Approx(0.0));
		CHECK(pitch0 == doctest::Approx(0.0));

		// Unaligned player survives >= 8.0s against NPC attacker (no instant 2.6s fail)
		double capFail = 0.20, escFail = 0.20;
		const double dt = 0.1;
		double failTime = 0.0;
		const double unalignedDot = std::cos(45.0 * M_PI / 180.0);
		for (int i = 0; i < 250; ++i) {
			failTime += dt;
			SupercruiseController::StepInterdictionTugOfWar(
				capFail, escFail, unalignedDot, 1.0, 60.0, 60.0, 2, failTime, true, false, dt);
			if (capFail >= 1.0)
				break;
		}
		CHECK(capFail >= 1.0);
		CHECK(failTime >= 8.0);

		// Player aligned within 15 deg of Escape Vector breaks free cleanly in < 11s
		double capWin = 0.20, escWin = 0.20;
		double winTime = 0.0;
		const double aligned15Dot = std::cos(15.0 * M_PI / 180.0);
		for (int i = 0; i < 200; ++i) {
			winTime += dt;
			SupercruiseController::StepInterdictionTugOfWar(
				capWin, escWin, aligned15Dot, 1.0, 60.0, 60.0, 2, winTime, true, false, dt);
			if (escWin >= 1.0 || capWin >= 1.0)
				break;
		}
		CHECK(escWin >= 1.0);
		CHECK(capWin < 0.20);
		CHECK(winTime < 11.0);
	}
}

TEST_CASE("SupercruiseGlareAttenuation")
{
	float proxScale = 0.0f;
	float distAlpha = 0.0f;

	// Close range (10 Ls): full alpha and boosted proximity scale (> 1.0)
	SupercruiseController::ComputeSupercruiseGlareAttenuation(
		10.0 * SupercruiseController::LIGHT_SPEED, false, proxScale, distAlpha);
	CHECK(distAlpha == doctest::Approx(1.0f));
	CHECK(proxScale > 1.0f);

	// 1 AU, 50 AU, and 500 AU: remain at full alpha (1.0) and bright 0.75x glare scale
	for (double au : { 1.0, 50.0, 500.0 }) {
		SupercruiseController::ComputeSupercruiseGlareAttenuation(
			au * SupercruiseController::AU_METERS, false, proxScale, distAlpha);
		CHECK(distAlpha == doctest::Approx(1.0f));
		CHECK(proxScale == doctest::Approx(0.75f));
	}

	// Beyond 500 AU (1000 AU and 2000 AU): smooth monotonic dimming above the 0.25 floor
	float alpha1000 = 0.0f, prox1000 = 0.0f;
	SupercruiseController::ComputeSupercruiseGlareAttenuation(
		1000.0 * SupercruiseController::AU_METERS, false, prox1000, alpha1000);
	CHECK(alpha1000 < 1.0f);
	CHECK(alpha1000 > 0.25f);

	float alpha2000 = 0.0f, prox2000 = 0.0f;
	SupercruiseController::ComputeSupercruiseGlareAttenuation(
		2000.0 * SupercruiseController::AU_METERS, false, prox2000, alpha2000);
	CHECK(alpha2000 < alpha1000);
	CHECK(alpha2000 > 0.25f);

	// Extreme distance (20000 AU): clamped at 0.25 alpha floor and eased proxScale
	SupercruiseController::ComputeSupercruiseGlareAttenuation(
		20000.0 * SupercruiseController::AU_METERS, false, proxScale, distAlpha);
	CHECK(distAlpha == doctest::Approx(0.25f));
	CHECK(proxScale < 0.75f);
	CHECK(proxScale > 0.45f);

	// Targeted ship at 5000 AU keeps strong target-visibility floor
	SupercruiseController::ComputeSupercruiseGlareAttenuation(
		5000.0 * SupercruiseController::AU_METERS, true, proxScale, distAlpha);
	CHECK(distAlpha >= 0.70f);
	CHECK(proxScale >= 0.75f);
}

TEST_CASE("SupercruiseRingProximityAndClearance")
{
	SUBCASE("EvaluateRingProximity enforces tight 6km slab and dimensionless approach angle")
	{
		const double bandHalfThick = 80.0;

		// At 50 km above an active ring band diving downward: no forced drop and no false safe disengage
		const auto farAbove = SupercruiseController::EvaluateRingProximity(
			vector3d(1.0e8, 50000.0, 0.0),
			vector3d(0.0, -0.5, 0.0).Normalized(),
			500000.0, true, bandHalfThick, true);
		CHECK(farAbove.inRingDrag);
		CHECK(farAbove.dropTrigger == SupercruiseController::RING_DROP_NONE);
		CHECK_FALSE(farAbove.safeDisengageReady);

		// At 20 km above an active ring band at 500 km/s: manual Safe Disengage is ready, no forced drop
		const auto safeZone = SupercruiseController::EvaluateRingProximity(
			vector3d(1.0e8, 20000.0, 0.0),
			vector3d(0.0, -0.5, 0.0).Normalized(),
			500000.0, true, bandHalfThick, true);
		CHECK(safeZone.safeDisengageReady);
		CHECK(safeZone.dropTrigger == SupercruiseController::RING_DROP_NONE);

		// At 5 km above a ring band flying nearly parallel or climbing away: never drops
		const auto parallelSkim = SupercruiseController::EvaluateRingProximity(
			vector3d(1.0e8, 5000.0, 0.0),
			vector3d(0.995, -0.05, 0.0).Normalized(),
			500000.0, true, bandHalfThick, true);
		CHECK(parallelSkim.dropTrigger == SupercruiseController::RING_DROP_NONE);

		const auto climbingOut = SupercruiseController::EvaluateRingProximity(
			vector3d(1.0e8, 5000.0, 0.0),
			vector3d(0.9, 0.43, 0.0).Normalized(),
			500000.0, true, bandHalfThick, true);
		CHECK(climbingOut.dropTrigger == SupercruiseController::RING_DROP_NONE);

		// At 5 km diving into a ring band: safe immersion at 500 km/s, emergency drop at 2000 km/s
		const auto divingSlow = SupercruiseController::EvaluateRingProximity(
			vector3d(1.0e8, 5000.0, 0.0),
			vector3d(0.8, -0.6, 0.0).Normalized(),
			500000.0, true, bandHalfThick, true);
		CHECK(divingSlow.dropTrigger == SupercruiseController::RING_DROP_SAFE_IMMERSION);

		const auto divingFast = SupercruiseController::EvaluateRingProximity(
			vector3d(1.0e8, 5000.0, 0.0),
			vector3d(0.8, -0.6, 0.0).Normalized(),
			2000000.0, true, bandHalfThick, true);
		CHECK(divingFast.dropTrigger == SupercruiseController::RING_DROP_EMERGENCY);

		// Over a gap (overActiveBand == false) at 500 m diving down: no drop and no safe disengage
		const auto overGap = SupercruiseController::EvaluateRingProximity(
			vector3d(1.0e8, 500.0, 0.0),
			vector3d(0.0, -1.0, 0.0),
			500000.0, false, bandHalfThick, true);
		CHECK(overGap.dropTrigger == SupercruiseController::RING_DROP_NONE);
		CHECK_FALSE(overGap.safeDisengageReady);

		// Inside ring core (550 m) climbing away: no drop
		const auto coreClimb = SupercruiseController::EvaluateRingProximity(
			vector3d(1.0e8, 550.0, 0.0),
			vector3d(0.9, 0.43, 0.0).Normalized(),
			500000.0, true, bandHalfThick, true);
		CHECK(coreClimb.dropTrigger == SupercruiseController::RING_DROP_NONE);
	}

	SUBCASE("EvaluateRingSweptCrossing catches midplane crossings without false positives on climbs/skims")
	{
		const double dropSlabY = SupercruiseController::RING_DROP_SLAB_MIN_Y;
		double hitDist = 0.0;
		vector3d hitPos;

		// Diving straight through y = 0 from +50 km with 80 km step hits at +6 km face (tFace = 44 km)
		CHECK(SupercruiseController::EvaluateRingSweptCrossing(
			vector3d(1.0e8, 50000.0, 0.0),
			vector3d(0.0, -1.0, 0.0),
			80000.0, dropSlabY, hitDist, hitPos));
		CHECK(hitDist == doctest::Approx(44000.0));

		// Starting at +550 m climbing out: no crossing
		CHECK_FALSE(SupercruiseController::EvaluateRingSweptCrossing(
			vector3d(1.0e8, 550.0, 0.0),
			vector3d(0.866, 0.5, 0.0).Normalized(),
			20000.0, dropSlabY, hitDist, hitPos));

		// At +20 km skimming parallel: no crossing
		CHECK_FALSE(SupercruiseController::EvaluateRingSweptCrossing(
			vector3d(1.0e8, 20000.0, 0.0),
			vector3d(0.9998, -0.02, 0.0).Normalized(),
			10000.0, dropSlabY, hitDist, hitPos));
	}

	SUBCASE("ComputeRingClearanceDir climbs out of slab and skims parallel above it")
	{
		const double dropSlabY = SupercruiseController::RING_DROP_SLAB_MIN_Y;

		// At +550 m with downward desired vector: steers upward
		const vector3d climbOut = SupercruiseController::ComputeRingClearanceDir(
			vector3d(1.0e8, 550.0, 0.0),
			vector3d(0.95, -0.31, 0.0).Normalized(),
			dropSlabY);
		CHECK(climbOut.y >= 0.29);

		// At +10 km with downward desired vector: skims parallel
		const vector3d skim = SupercruiseController::ComputeRingClearanceDir(
			vector3d(1.0e8, 10000.0, 0.0),
			vector3d(0.8, -0.6, 0.0).Normalized(),
			dropSlabY);
		CHECK(std::abs(skim.y) < 1e-4);

		// At +10 km with upward desired vector: unchanged
		const vector3d desiredUp = vector3d(0.8, 0.6, 0.0).Normalized();
		const vector3d keptUp = SupercruiseController::ComputeRingClearanceDir(
			vector3d(1.0e8, 10000.0, 0.0),
			desiredUp,
			dropSlabY);
		CHECK(keptUp.x == doctest::Approx(desiredUp.x));
		CHECK(keptUp.y == doctest::Approx(desiredUp.y));
		CHECK(keptUp.z == doctest::Approx(desiredUp.z));
	}
}

TEST_CASE("SupercruiseFuelBurnAndDeepSpaceSpeed")
{
	const double c = SupercruiseController::LIGHT_SPEED;

	SUBCASE("Supercruise fuel burn rate scales with reactor power draw and falls back cleanly")
	{
		CHECK(SupercruiseController::ComputeSupercruiseFuelBurnRateTonsPerHour(8.0, 20.0) == doctest::Approx(0.85));
		CHECK(SupercruiseController::ComputeSupercruiseFuelBurnRateTonsPerHour(15.0, 60.0) == doctest::Approx(1.375));
		CHECK(SupercruiseController::ComputeSupercruiseFuelBurnRateTonsPerHour(35.0, 250.0) == doctest::Approx(2.875));

		const double fbSmall = SupercruiseController::ComputeSupercruiseFuelBurnRateTonsPerHour(0.0, 15.0);
		const double fbLarge = SupercruiseController::ComputeSupercruiseFuelBurnRateTonsPerHour(0.0, 500.0);
		CHECK(fbSmall >= 0.30);
		CHECK(fbLarge <= 6.0);
		CHECK(fbLarge > fbSmall);
	}

	SUBCASE("Deep-space star gravity well speed scales beyond 2001c for 0.5 ly companion transits")
	{
		CHECK(SupercruiseController::ComputeStarGravityWellSpeedLimit(1.0) == doctest::Approx(1000000.0));
		CHECK(SupercruiseController::ComputeStarGravityWellSpeedLimit(8.0) == doctest::Approx(c));
		CHECK(SupercruiseController::ComputeStarGravityWellSpeedLimit(50.0) == doctest::Approx(25.0 * c));
		CHECK(SupercruiseController::ComputeStarGravityWellSpeedLimit(500.0) == doctest::Approx(317.5 * c));
		CHECK(SupercruiseController::ComputeStarGravityWellSpeedLimit(5000.0) > 2001.0 * c);

		const double midQuarterLy = SupercruiseController::ComputeStarGravityWellSpeedLimit(7.8894e6);
		CHECK(midQuarterLy > 100000.0 * c);
		CHECK(midQuarterLy < SupercruiseController::MAX_SPEED);
	}

	SUBCASE("StepSpeed accelerates beyond 2001c and floors at 30 km/s")
	{
		double speed = SupercruiseController::MIN_SPEED;
		const double target50kc = 50000.0 * c;
		for (int i = 0; i < 60; ++i)
			speed = SupercruiseController::StepSpeed(speed, target50kc, 1.0, 0.0, true, 1.0f);
		CHECK(speed > 2001.0 * c);
		CHECK(speed <= target50kc);

		double slowSpeed = SupercruiseController::MIN_SPEED;
		slowSpeed = SupercruiseController::StepSpeed(slowSpeed, SupercruiseController::MIN_SPEED, 0.0, 0.0, false, 1.0f);
		CHECK(slowSpeed == doctest::Approx(SupercruiseController::MIN_SPEED));
	}
}

TEST_CASE("SupercruiseAgilityAndFsdScaling")
{
	const double c = SupercruiseController::LIGHT_SPEED;
	const double minSpd = SupercruiseController::MIN_SPEED;

	SUBCASE("Hull mass governs baseline agility and preserves roll-into-turn hierarchy")
	{
		const auto light = SupercruiseController::ComputeAgilityRates(20.0, 1, 2, 0.75, minSpd, 0.0, false);
		const auto medium = SupercruiseController::ComputeAgilityRates(45.0, 2, 2, 0.75, minSpd, 0.0, false);
		const auto heavy = SupercruiseController::ComputeAgilityRates(576.0, 4, 2, 0.75, minSpd, 0.0, false);

		CHECK(light.pitchRate > medium.pitchRate);
		CHECK(medium.pitchRate > heavy.pitchRate);
		CHECK(light.yawRate > medium.yawRate);
		CHECK(medium.yawRate > heavy.yawRate);
		CHECK(light.rollRate > medium.rollRate);
		CHECK(medium.rollRate > heavy.rollRate);

		CHECK(medium.rollRate > medium.pitchRate);
		CHECK(medium.pitchRate > 2.5 * medium.yawRate);
	}

	SUBCASE("Elite Dangerous throttle blue-zone peaks cleanly and keeps roll snappy")
	{
		const auto zeroThr = SupercruiseController::ComputeAgilityRates(45.0, 2, 2, 0.0, 50.0 * c, 0.0, false);
		const auto blueLo = SupercruiseController::ComputeAgilityRates(45.0, 2, 2, 0.65, 50.0 * c, 0.0, false);
		const auto blueMid = SupercruiseController::ComputeAgilityRates(45.0, 2, 2, 0.75, 50.0 * c, 0.0, false);
		const auto blueHi = SupercruiseController::ComputeAgilityRates(45.0, 2, 2, 0.80, 50.0 * c, 0.0, false);
		const auto fullThr = SupercruiseController::ComputeAgilityRates(45.0, 2, 2, 1.0, 50.0 * c, 0.0, false);

		CHECK(blueLo.throttleFactor == doctest::Approx(1.25));
		CHECK(blueMid.throttleFactor == doctest::Approx(1.25));
		CHECK(blueHi.throttleFactor == doctest::Approx(1.25));
		CHECK(zeroThr.throttleFactor < 1.0);
		CHECK(fullThr.throttleFactor < 1.0);
		CHECK(blueMid.pitchRate > zeroThr.pitchRate);
		CHECK(blueMid.pitchRate > fullThr.pitchRate);

		// Roll retains higher relative authority off the blue zone
		CHECK((fullThr.rollRate / blueMid.rollRate) > (fullThr.pitchRate / blueMid.pitchRate));
	}

	SUBCASE("FSD grade and oversized class improve agility and gravity-well stability")
	{
		const auto retrofit = SupercruiseController::ComputeAgilityRates(45.0, 1, 1, 0.75, 10.0 * c, 0.0, false);
		const auto stdFsd = SupercruiseController::ComputeAgilityRates(45.0, 2, 2, 0.75, 10.0 * c, 0.0, false);
		const auto gradeC = SupercruiseController::ComputeAgilityRates(45.0, 2, 3, 0.75, 10.0 * c, 0.0, false);
		const auto gradeB = SupercruiseController::ComputeAgilityRates(45.0, 2, 4, 0.75, 10.0 * c, 0.0, false);
		const auto gradeA = SupercruiseController::ComputeAgilityRates(45.0, 2, 5, 0.75, 10.0 * c, 0.0, false);
		const auto milFsd = SupercruiseController::ComputeAgilityRates(45.0, 2, 6, 0.75, 10.0 * c, 0.0, false);

		CHECK(retrofit.fsdFactor < stdFsd.fsdFactor);
		CHECK(stdFsd.fsdFactor < gradeC.fsdFactor);
		CHECK(gradeC.fsdFactor < gradeB.fsdFactor);
		CHECK(gradeB.fsdFactor < gradeA.fsdFactor);
		CHECK(gradeA.fsdFactor < milFsd.fsdFactor);

		// Oversized FSD class (e.g. Class 2 on 21t hull vs Class 1 on 21t hull)
		const auto class1 = SupercruiseController::ComputeAgilityRates(21.0, 1, 2, 0.75, 10.0 * c, 0.0, false);
		const auto class2 = SupercruiseController::ComputeAgilityRates(21.0, 2, 2, 0.75, 10.0 * c, 0.0, false);
		CHECK(class2.pitchRate > class1.pitchRate);

		// Upgraded FSD resists deep gravity-well stiffness better than stock FSD
		const auto stdGrav = SupercruiseController::ComputeAgilityRates(45.0, 2, 2, 0.75, 10.0 * c, 1.0, false);
		const auto aGrav = SupercruiseController::ComputeAgilityRates(45.0, 2, 5, 0.75, 10.0 * c, 1.0, false);
		CHECK((aGrav.envFactor) > (stdGrav.envFactor));
	}

	SUBCASE("High FTL speeds retain strong responsiveness and interdiction stays nimble")
	{
		const auto subC = SupercruiseController::ComputeAgilityRates(45.0, 2, 2, 0.75, minSpd, 0.0, false);
		const auto ftl2001 = SupercruiseController::ComputeAgilityRates(45.0, 2, 2, 0.75, 2001.0 * c, 0.0, false);
		const auto interdict2001 = SupercruiseController::ComputeAgilityRates(45.0, 2, 2, 0.75, 2001.0 * c, 0.0, true);

		CHECK(ftl2001.pitchRate >= subC.pitchRate * 0.85);
		CHECK(interdict2001.pitchRate > ftl2001.pitchRate);
	}
}

TEST_CASE("SupercruiseHighAccelSafeRange")
{
	const double safeDist = SupercruiseController::SAFE_DISENGAGE_DIST;

	// Player and 1x NPCs always use the standard SAFE_DISENGAGE_DIST
	CHECK(SupercruiseController::ComputeNpcHighAccelSafeRange(50000000.0, 166.7, true) == doctest::Approx(safeDist));
	CHECK(SupercruiseController::ComputeNpcHighAccelSafeRange(50000000.0, 0.0167, false) == doctest::Approx(safeDist));
	CHECK(SupercruiseController::ComputeNpcHighAccelSafeRange(50000000.0, 0.25, false) == doctest::Approx(safeDist));

	// High-game-speed NPCs scale drop range using pre-zero speed * timeStep * 1.15
	const double npcFast = SupercruiseController::ComputeNpcHighAccelSafeRange(50000000.0, 166.7, false);
	CHECK(npcFast == doctest::Approx(50000000.0 * 166.7 * 1.15));
	CHECK(npcFast > safeDist * 100.0);

	// Low-speed high-accel NPCs still clamp up to at least SAFE_DISENGAGE_DIST
	CHECK(SupercruiseController::ComputeNpcHighAccelSafeRange(0.0, 166.7, false) == doctest::Approx(safeDist));
}
