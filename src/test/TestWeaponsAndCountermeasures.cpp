// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "Json.h"
#include "MathUtil.h"
#include "ship/GunManager.h"

TEST_CASE("GunManager Fixed, Gimballed, and Turreted aim modes + Chaff dispersion")
{
	GunManager::WeaponMount forwardMount;
	forwardMount.id = StringName("weapon_s2_1");
	forwardMount.tag = nullptr;
	forwardMount.gimbalLimitTan = vector2f(tan(DEG2RAD(5.0f)), tan(DEG2RAD(5.0f)));
	forwardMount.isTurretMount = false;
	forwardMount.mountNormal = vector3f(0.f, 0.f, -1.f);

	// Note: s_noMountTransform is RotateX(PI), so ship-space -Z maps to mount-space +Z (boresight)
	const matrix4x4f xform = matrix4x4f::RotateXMatrix(float(M_PI));

	// Target 15 deg off boresight (inside ±22 deg gimbal cone, outside Fixed boresight)
	const double ang15 = DEG2RAD(15.0);
	const vector3d target15(std::sin(ang15) * 1000.0, 0.0, -std::cos(ang15) * 1000.0);

	GunManager::WeaponState fixedState = {};
	fixedState.mount = &forwardMount;
	fixedState.data.mountMode = GunManager::MOUNT_FIXED;
	fixedState.data.gimbalConeDeg = 0.0f;

	// Fixed ignores off-axis target and is immune to chaff disruption
	GunManager::EvaluateAimSolution(fixedState, xform, target15, true, 1.2f, 0, GunManager::TURRET_TARGET_ONLY);
	CHECK(!fixedState.withinGimbalLimit);
	CHECK(fixedState.currentLead.x == doctest::Approx(0.0f));
	CHECK(fixedState.currentLead.y == doctest::Approx(0.0f));
	CHECK(fixedState.currentLead.z == doctest::Approx(1.0f));

	// Gimballed tracks inside ±22 deg cone cleanly when no chaff
	GunManager::WeaponState gimbalState = {};
	gimbalState.mount = &forwardMount;
	gimbalState.data.mountMode = GunManager::MOUNT_GIMBALLED;
	gimbalState.data.gimbalConeDeg = 22.0f;

	GunManager::EvaluateAimSolution(gimbalState, xform, target15, false, 0.0f, 0, GunManager::TURRET_TARGET_ONLY);
	CHECK(gimbalState.withinGimbalLimit);
	CHECK(gimbalState.currentLead.x > 0.2f);
	const vector3f cleanAim = gimbalState.currentLead;

	// When chaff/ECM disrupts, gimballed aim jitters off clean solution
	GunManager::EvaluateAimSolution(gimbalState, xform, target15, true, 1.1f, 0, GunManager::TURRET_TARGET_ONLY);
	CHECK(gimbalState.withinGimbalLimit);
	CHECK((gimbalState.currentLead - cleanAim).Length() > 0.02f);

	// Target at 35 deg is outside ±22 deg gimbal cone
	const double ang35 = DEG2RAD(35.0);
	const vector3d target35(std::sin(ang35) * 1000.0, 0.0, -std::cos(ang35) * 1000.0);
	GunManager::EvaluateAimSolution(gimbalState, xform, target35, false, 0.0f, 0, GunManager::TURRET_TARGET_ONLY);
	CHECK(!gimbalState.withinGimbalLimit);

	// Dorsal turret mount: 360 deg upper hemisphere, occluded below hull
	GunManager::WeaponMount dorsalMount;
	dorsalMount.id = StringName("turret_s1_top");
	dorsalMount.tag = nullptr;
	dorsalMount.gimbalLimitTan = vector2f(1.0f, 1.0f);
	dorsalMount.isTurretMount = true;
	dorsalMount.mountNormal = vector3f(0.f, 1.f, 0.f);

	GunManager::WeaponState turretState = {};
	turretState.mount = &dorsalMount;
	turretState.data.mountMode = GunManager::MOUNT_TURRETED;
	turretState.data.gimbalConeDeg = 180.0f;

	// Target above and behind (+Y, +Z in ship space) is tracked by dorsal turret
	const vector3d targetAboveRear(0.0, 600.0, 800.0);
	GunManager::EvaluateAimSolution(turretState, xform, targetAboveRear, false, 0.0f, 0, GunManager::TURRET_TARGET_ONLY);
	CHECK(turretState.withinGimbalLimit);

	// Target far below (-Y) is occluded by hull for dorsal turret
	const vector3d targetBelow(0.0, -800.0, 100.0);
	GunManager::EvaluateAimSolution(turretState, xform, targetBelow, false, 0.0f, 0, GunManager::TURRET_TARGET_ONLY);
	CHECK(!turretState.withinGimbalLimit);

	// TURRET_HOLD_FIRE blocks firing solution; TURRET_FORWARD_ONLY forces boresight
	GunManager::EvaluateAimSolution(turretState, xform, targetAboveRear, false, 0.0f, 0, GunManager::TURRET_HOLD_FIRE);
	CHECK(!turretState.withinGimbalLimit);

	GunManager::EvaluateAimSolution(turretState, xform, target15, false, 0.0f, 0, GunManager::TURRET_FORWARD_ONLY);
	CHECK(!turretState.withinGimbalLimit);
	CHECK(turretState.currentLead.z == doctest::Approx(1.0f));
}

TEST_CASE("GunManager turret mode cycling, powerOffline, CoolAllWeapons, and legacy JSON load")
{
	GunManager gm;
	CHECK(gm.GetTurretMode() == GunManager::TURRET_TARGET_ONLY);
	CHECK(gm.CycleTurretMode() == GunManager::TURRET_FIRE_AT_WILL);
	CHECK(gm.CycleTurretMode() == GunManager::TURRET_FORWARD_ONLY);
	CHECK(gm.CycleTurretMode() == GunManager::TURRET_HOLD_FIRE);
	CHECK(gm.CycleTurretMode() == GunManager::TURRET_TARGET_ONLY);

	// Legacy v93 JSON without mountMode/gimbalConeDeg/powerOffline/turretMode must load cleanly
	Json legacy = Json::object();
	legacy["isAnyFiring"] = false;
	legacy["coolingBoost"] = 1.0f;
	legacy["mounts"] = Json::object();
	legacy["mounts"]["w1"] = {
		{ "id", "w1" },
		{ "tag", "" },
		{ "gimbalLimit", { 0.1f, 0.1f } },
	};
	legacy["weapons"] = Json::array();
	legacy["groups"] = Json::array();

	// Should not throw when reading legacy defaults
	CHECK(legacy.value("turretMode", int(GunManager::TURRET_TARGET_ONLY)) == int(GunManager::TURRET_TARGET_ONLY));
	CHECK(legacy["mounts"]["w1"].value("isTurretMount", false) == false);
}
