// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "SupercruiseController.h"
#include "BeltClusterBody.h"
#include "planet/AsteroidBeltField.h"
#include "Frame.h"
#include "Game.h"
#include "HyperspaceCloud.h"
#include "JsonUtils.h"
#include "MathUtil.h"
#include "Pi.h"
#include "Planet.h"
#include "gameconsts.h"
#include "Player.h"
#include "PlayerShipController.h"
#include "SectorView.h"
#include "Ship.h"
#include "ShipType.h"
#include "Space.h"
#include "SpaceStation.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "lua/LuaEvent.h"
#include "ship/OrbitalDockingGeometry.h"
#include "ship/Propulsion.h"
#include "ship/Visibility.h"
#include "sound/CockpitVoice.h"
#include "sound/Sound.h"

#include <algorithm>
#include <cmath>

bool SupercruiseController::s_debugShowAllShips = false;

SupercruiseController::SupercruiseController(Ship *ship) :
	m_ship(ship)
{
}

void SupercruiseController::SaveToJson(Json &jsonObj, Space *space) const
{
	Json scObj = Json::object();
	scObj["charging"] = m_charging;
	scObj["charge_countdown"] = m_chargeCountdown;
	scObj["cooldown"] = m_cooldown;
	scObj["throttle"] = m_throttle;
	scObj["speed"] = m_speed;
	scObj["speed_cap"] = m_speedCap;
	scObj["assist_active"] = m_assistActive;
	scObj["dock_on_arrival"] = m_dockOnArrival;
	scObj["assist_mode"] = int(m_assistMode);
	scObj["orbit_polar_precess"] = m_orbitPolarPrecess;
	scObj["orbit_target_radius"] = m_orbitTargetRadius;
	scObj["orbit_plane_angle"] = m_orbitPlaneAngle;
	scObj["nullifier_cooldown"] = m_nullifierCooldown;
	scObj["heat_spike"] = m_heatSpike;
	Space *sp = space ? space : (Pi::game ? Pi::game->GetSpace() : nullptr);
	scObj["index_for_survey_body"] = (sp && m_surveyOrbitBody) ? sp->GetIndexForBody(m_surveyOrbitBody) : 0;
	scObj["index_for_target"] = (sp && m_target) ? sp->GetIndexForBody(m_target) : 0;
	scObj["index_for_locked_ship"] = (sp && m_lockedShip) ? sp->GetIndexForBody(m_lockedShip) : 0;
	scObj["target_frame"] = m_targetFrame;
	scObj["target_offset"] = m_targetOffset;
	scObj["fsd_offline"] = m_fsdOffline;
	scObj["interdict_role"] = int(m_interdictRole);
	scObj["index_for_interdict_peer"] = (sp && m_interdictPeer) ? sp->GetIndexForBody(m_interdictPeer) : 0;
	scObj["capture_progress"] = m_captureProgress;
	scObj["escape_progress"] = m_escapeProgress;
	scObj["escape_wander_time"] = m_escapeWanderTime;
	scObj["interdict_elapsed"] = m_interdictElapsed;
	scObj["escape_wander_phase"] = m_escapeWanderPhase;
	scObj["submit_timer"] = m_submitTimer;
	scObj["submitting"] = m_submitting;
	scObj["escape_base_dir"] = m_escapeBaseDir;
	scObj["escape_dir_world"] = m_escapeDirWorld;
	jsonObj["supercruise"] = scObj;
}

void SupercruiseController::LoadFromJson(const Json &jsonObj)
{
	if (!jsonObj.count("supercruise"))
		return;
	const Json &scObj = jsonObj["supercruise"];
	m_charging = scObj.value("charging", false);
	m_chargeCountdown = scObj.value("charge_countdown", 0.0f);
	m_cooldown = scObj.value("cooldown", 0.0f);
	m_throttle = scObj.value("throttle", 0.75);
	m_speed = scObj.value("speed", 0.0);
	m_speedCap = scObj.value("speed_cap", 0.0);
	m_assistActive = scObj.value("assist_active", false);
	m_dockOnArrival = scObj.value("dock_on_arrival", false);
	m_assistMode = static_cast<AssistMode>(scObj.value("assist_mode", 0));
	m_orbitHoldActive = false;
	m_orbitPolarPrecess = scObj.value("orbit_polar_precess", false);
	m_orbitTargetRadius = scObj.value("orbit_target_radius", 0.0);
	m_orbitPlaneAngle = scObj.value("orbit_plane_angle", 0.0);
	m_surveyOrbitBodyIndex = scObj.value("index_for_survey_body", 0);
	m_surveyOrbitBody = nullptr;
	m_nullifierCooldown = scObj.value("nullifier_cooldown", 0.0f);
	m_heatSpike = scObj.value("heat_spike", 0.0);
	m_targetIndex = scObj.value("index_for_target", 0);
	m_target = nullptr;
	m_lockedShipIndex = scObj.value("index_for_locked_ship", 0);
	m_lockedShip = nullptr;
	m_targetFrame = scObj.count("target_frame") ? scObj["target_frame"].get<FrameId>() : FrameId(FrameId::Invalid);
	m_targetOffset = scObj.count("target_offset") ? scObj["target_offset"].get<vector3d>() : vector3d(0.0);
	m_fsdOffline = scObj.value("fsd_offline", false);
	m_interdictRole = static_cast<InterdictionRole>(scObj.value("interdict_role", 0));
	m_interdictPeerIndex = scObj.value("index_for_interdict_peer", 0);
	m_interdictPeer = nullptr;
	m_captureProgress = scObj.value("capture_progress", 0.20);
	m_escapeProgress = scObj.value("escape_progress", 0.20);
	m_escapeWanderTime = scObj.value("escape_wander_time", 0.0);
	m_interdictElapsed = scObj.value("interdict_elapsed", 0.0);
	m_escapeWanderPhase = scObj.value("escape_wander_phase", 1.0);
	m_submitTimer = scObj.value("submit_timer", 0.0);
	m_submitting = scObj.value("submitting", false);
	m_escapeBaseDir = scObj.count("escape_base_dir") ? scObj["escape_base_dir"].get<vector3d>() : vector3d(0.0, 0.0, -1.0);
	m_escapeDirWorld = scObj.count("escape_dir_world") ? scObj["escape_dir_world"].get<vector3d>() : vector3d(0.0, 0.0, -1.0);
	m_dropDecelTimer = 0.0f;
	m_dropDecelRefVel = vector3d(0.0);
	m_ringEntryGraceTimer = 0.0f;
}

void SupercruiseController::PostLoadFixup(Space *space)
{
	m_target = (space && m_targetIndex) ? space->GetBodyByIndex(m_targetIndex) : nullptr;
	Body *lockedBody = (space && m_lockedShipIndex) ? space->GetBodyByIndex(m_lockedShipIndex) : nullptr;
	m_lockedShip = (lockedBody && lockedBody->IsType(ObjectType::SHIP)) ? static_cast<Ship *>(lockedBody) : nullptr;
	Body *peerBody = (space && m_interdictPeerIndex) ? space->GetBodyByIndex(m_interdictPeerIndex) : nullptr;
	m_interdictPeer = (peerBody && peerBody->IsType(ObjectType::SHIP)) ? static_cast<Ship *>(peerBody) : nullptr;
	if (m_interdictRole != INTERDICT_NONE && !m_interdictPeer)
		ClearInterdiction();
	m_surveyOrbitBody = (space && m_surveyOrbitBodyIndex) ? space->GetBodyByIndex(m_surveyOrbitBodyIndex) : nullptr;
	if (m_assistMode == ASSIST_ORBIT_SCAN && !m_surveyOrbitBody) {
		m_assistMode = ASSIST_APPROACH;
		m_assistActive = false;
	}
}

void SupercruiseController::OnDeleted(const Body *body)
{
	if (m_target == body)
		m_target = nullptr;
	if (m_surveyOrbitBody == body) {
		m_surveyOrbitBody = nullptr;
		m_surveyOrbitBodyIndex = 0;
		if (m_assistMode == ASSIST_ORBIT_SCAN) {
			m_assistMode = ASSIST_APPROACH;
			m_assistActive = false;
			m_orbitHoldActive = false;
		}
	}
	if (m_lockedShip == body) {
		m_lockedShip = nullptr;
		m_lockedShipIndex = 0;
	}
	if (m_ringDropPlanet == body)
		m_ringDropPlanet = nullptr;
	if (m_ringImmersionPlanet == body)
		m_ringImmersionPlanet = nullptr;
	if (m_interdictPeer == body) {
		ClearInterdiction();
	}
}

void SupercruiseController::SetTarget(Body *target)
{
	m_target = target;
	m_targetFrame = FrameId::Invalid;
	m_targetOffset = vector3d(0.0);
	if (target && target->IsType(ObjectType::SHIP)) {
		Ship *tShip = static_cast<Ship *>(target);
		if (m_lockedShip != tShip && !AcquireSupercruiseLock(tShip))
			ClearSupercruiseLock();
	} else {
		ClearSupercruiseLock();
	}
}

void SupercruiseController::SetTargetPosition(FrameId frameId, const vector3d &offset)
{
	m_target = nullptr;
	m_targetFrame = frameId;
	m_targetOffset = offset;
	ClearSupercruiseLock();
}

bool SupercruiseController::AcquireSupercruiseLock(Ship *target)
{
	if (!m_ship || m_ship->IsDocked() || !target || target->IsDead() || target->IsDocked() || target == m_ship)
		return false;
	if (IsShipVisibleToSensors(m_ship, target) || m_lockedShip == target || IsInterdictingPeer(target)) {
		m_lockedShip = target;
		m_lockedShipIndex = 0;
		return true;
	}
	return false;
}

bool SupercruiseController::IsActive() const
{
	return m_ship && m_ship->GetFlightState() == Ship::SUPERCRUISE;
}

bool SupercruiseController::IsShipFTL(const Ship *ship)
{
	if (!ship || ship->IsDead() || !ship->IsMoving() || ship->GetFlightState() != Ship::SUPERCRUISE)
		return false;
	const SupercruiseController *sc = ship->GetSupercruise();
	if (!sc || sc->GetSpeed() < LIGHT_SPEED)
		return false;
	const double minActualSpeedSq = (LIGHT_SPEED * 0.90) * (LIGHT_SPEED * 0.90);
	return ship->GetVelocity().LengthSqr() >= minActualSpeedSq;
}

bool SupercruiseController::HasTrackedLock(const Ship *observer, const Ship *target)
{
	if (!observer || !target || observer == target)
		return false;
	const Space *space = Pi::game ? Pi::game->GetSpace() : nullptr;
	const bool occluded = Visibility::IsOccludedInSpace(space, observer, target);
	if (!Visibility::EvaluateLockPersistence(!target->IsDead(), target->IsInSpace(), target->IsDocked(), observer->IsDocked(), occluded))
		return false;

	const SupercruiseController *obsSc = observer->GetSupercruise();
	if (obsSc && obsSc->IsInterdictingPeer(target))
		return true;
	if (observer->IsType(ObjectType::PLAYER)) {
		const Player *p = static_cast<const Player *>(observer);
		return (p->GetCombatTarget() == target || p->GetNavTarget() == target);
	}
	return obsSc && (obsSc->m_lockedShip == target);
}

bool SupercruiseController::IsShipVisibleToSensors(const Ship *observer, const Ship *target)
{
	if (!observer || !target || observer == target)
		return false;
	const Space *space = Pi::game ? Pi::game->GetSpace() : nullptr;
	Visibility::SensorVisibilityParams params;
	params.targetAlive = !target->IsDead();
	params.targetInSpace = target->IsInSpace();
	params.targetDocked = target->IsDocked();
	params.targetInSC = (target->GetFlightState() == Ship::SUPERCRUISE);
	params.targetIsFTL = IsShipFTL(target);
	params.targetTransponderActive = target->IsTransponderActive();
	params.observerInSC = (observer->GetFlightState() == Ship::SUPERCRUISE);
	params.hasExistingLock = HasTrackedLock(observer, target);
	params.isOccluded = Visibility::IsOccludedInSpace(space, observer, target);
	params.distance = observer->GetPositionRelTo(target).Length();
	params.darkSensorRange = Visibility::GetDarkSensorRange(observer);
	return Visibility::EvaluateSensorVisibility(params);
}

bool SupercruiseController::IsShipVisibleToPlayer(const Ship *observer, const Ship *target)
{
	if (IsShipVisibleToSensors(observer, target))
		return true;
	if (s_debugShowAllShips && observer && observer->IsType(ObjectType::PLAYER) && target && observer != target) {
		return !target->IsDead() && target->GetFrame().valid() && (target->IsInSpace() || target->IsDocked());
	}
	return false;
}

double SupercruiseController::GetExclusionZoneRadius(const Body *body)
{
	if (!body || !body->IsType(ObjectType::TERRAINBODY))
		return 0.0;
	const SystemBody *sbody = body->GetSystemBody();
	if (!sbody)
		return 0.0;

	const double r = sbody->GetRadius();
	switch (sbody->GetSuperType()) {
	case SystemBody::SUPERTYPE_STAR:
		return r * 1.15;
	case SystemBody::SUPERTYPE_GAS_GIANT:
		return r * 1.05;
	case SystemBody::SUPERTYPE_ROCKY_PLANET: {
		const TerrainBody *tb = static_cast<const TerrainBody *>(body);
		return std::max(r, tb->GetMaxFeatureRadius()) + 4500.0; // 4.5 km above max terrain feature radius
	}
	default:
		return 0.0;
	}
}

double SupercruiseController::GetExclusionZoneRadiusAtDir(const Body *body, const vector3d &unitDirInBodyFrame)
{
	if (!body || !body->IsType(ObjectType::TERRAINBODY))
		return 0.0;
	const SystemBody *sbody = body->GetSystemBody();
	if (!sbody)
		return 0.0;

	if (sbody->GetSuperType() == SystemBody::SUPERTYPE_ROCKY_PLANET) {
		const double r = sbody->GetRadius();
		const TerrainBody *tb = static_cast<const TerrainBody *>(body);
		if (unitDirInBodyFrame.LengthSqr() > 0.25) {
			const double terrainR = tb->GetTerrainHeight(unitDirInBodyFrame.Normalized());
			return std::max(r, terrainR) + 4500.0; // 4.5 km above local terrain height (below 5 km mass-lock altitude)
		}
		return std::max(r, tb->GetMaxFeatureRadius()) + 4500.0;
	}

	return GetExclusionZoneRadius(body);
}

double SupercruiseController::GetStationMassLockRadius(const Body *station)
{
	return ComputeStationMassLockRadius(station ? station->GetClipRadius() : 0.0, STATION_MASS_LOCK_DIST);
}

bool SupercruiseController::IsMassLocked(std::string *outReason, Body **outLockBody) const
{
	if (outLockBody)
		*outLockBody = nullptr;
	if (!m_ship || !Pi::game || !Pi::game->GetSpace())
		return false;

	for (Body *b : Pi::game->GetSpace()->GetStations()) {
		if (!b || b == m_ship)
			continue;

		const double dist = m_ship->GetPositionRelTo(b).Length();
		if (dist < GetStationMassLockRadius(b)) {
			if (outReason)
				*outReason = "MASS LOCKED BY " + b->GetLabel();
			if (outLockBody)
				*outLockBody = b;
			return true;
		}
	}

	for (Body *b : Pi::game->GetSpace()->GetTerrainBodies()) {
		if (!b || b == m_ship)
			continue;

		const SystemBody *sb = b->GetSystemBody();
		if (!sb)
			continue;

		const vector3d posRel = m_ship->GetPositionRelTo(b);
		const double dist = posRel.Length();
		const double exclR = GetExclusionZoneRadius(b);

		if (sb->GetSuperType() == SystemBody::SUPERTYPE_ROCKY_PLANET) {
			if (dist < b->GetClipRadius() + PLANET_MASS_LOCK_ALT * 2.0) {
				const Planet *planet = static_cast<const Planet *>(b);
				const double terrainR = planet->GetTerrainHeight(posRel.NormalizedSafe());
				const double alt = dist - terrainR;
				if (alt < PLANET_MASS_LOCK_ALT) {
					if (outReason)
						*outReason = "MASS LOCKED: SURFACE PROXIMITY (" + b->GetLabel() + ")";
					if (outLockBody)
						*outLockBody = b;
					return true;
				}
			}
		} else if (exclR > 0.0 && dist < exclR * 1.02) {
			if (outReason)
				*outReason = "MASS LOCKED: GRAVITY WELL (" + b->GetLabel() + ")";
			if (outLockBody)
				*outLockBody = b;
			return true;
		}
	}

	return false;
}

double SupercruiseController::GetShipMassLockFactor() const
{
	if (!m_ship || !Pi::game || !Pi::game->GetSpace())
		return 1.0;

	const double myHull = std::max(1.0, double(m_ship->GetShipType()->hullMass));
	double maxFactor = 1.0;

	Space::BodyNearList nearby = Pi::game->GetSpace()->GetBodiesMaybeNear(m_ship, 3500.0f);
	for (Body *b : nearby) {
		if (!b || b == m_ship || b->IsDead() || !b->IsType(ObjectType::SHIP))
			continue;
		const Ship *other = static_cast<const Ship *>(b);
		if (other->GetFlightState() != Ship::FLYING)
			continue;
		const double dist = m_ship->GetPositionRelTo(other).Length();
		if (dist > 3000.0)
			continue;
		const double otherHull = double(other->GetShipType()->hullMass);
		if (otherHull >= myHull * 0.75) {
			const double ratio = Clamp(otherHull / myHull, 0.75, 4.0);
			const double prox = Clamp(1.0 - dist / 3000.0, 0.0, 1.0);
			const double factor = 1.0 + ratio * (1.2 + 0.8 * prox);
			maxFactor = std::max(maxFactor, factor);
		}
	}
	return Clamp(maxFactor, 1.0, 5.0);
}

void SupercruiseController::SetFsdOffline(bool offline)
{
	m_fsdOffline = offline;
	if (m_fsdOffline && m_charging)
		AbortCharge("FSD OFFLINE");
}

SupercruiseController::Status SupercruiseController::GetStatus(std::string *outReason) const
{
	if (!m_ship)
		return SC_NOT_FLYING;

	if (IsActive())
		return SC_ACTIVE;

	if (m_fsdOffline || m_ship->IsHyperdriveOffline() || m_ship->IsFsdPowerOffline()) {
		if (outReason)
			*outReason = m_ship->IsFsdPowerOffline() ? "FSD UNPOWERED — CHECK REACTOR BUDGET" : "FRAMESHIFT DRIVE OFFLINE";
		return SC_FSD_OFFLINE;
	}

	if (m_ship->GetPropulsion() && m_ship->GetPropulsion()->IsDisabled()) {
		if (outReason)
			*outReason = "PROPULSION OFFLINE — CANNOT ENGAGE FSD";
		return SC_FSD_OFFLINE;
	}

	if (m_ship->GetFuel() <= 0.0) {
		if (outReason)
			*outReason = "INSUFFICIENT FUEL — CANNOT ENGAGE FSD";
		return SC_FSD_OFFLINE;
	}

	if (m_charging) {
		if (outReason)
			*outReason = "FRAMESHIFT DRIVE CHARGING";
		return SC_CHARGING;
	}

	if (m_ship->GetFlightState() != Ship::FLYING) {
		if (outReason)
			*outReason = "CANNOT ENGAGE SUPERCRUISE WHILE DOCKED OR LANDED";
		return SC_NOT_FLYING;
	}

	if (m_cooldown > 0.0f) {
		if (outReason) {
			char buf[128];
			snprintf(buf, sizeof(buf), "FSD COOLDOWN ACTIVE (%.1fs)", m_cooldown);
			*outReason = buf;
		}
		return SC_COOLDOWN;
	}

	if (m_ship->GetWheelState() > 0.0f || m_ship->GetWheelTransition() != 0) {
		if (outReason)
			*outReason = "CANNOT ENGAGE FSD: LANDING GEAR DEPLOYED";
		return SC_GEAR_DOWN;
	}

	if (m_ship->AreHardpointsDeployed()) {
		if (outReason)
			*outReason = "CANNOT ENGAGE FSD: HARDPOINTS DEPLOYED";
		return SC_HARDPOINTS_DEPLOYED;
	}

	std::string massLockReason;
	if (IsMassLocked(&massLockReason)) {
		if (outReason)
			*outReason = massLockReason;
		return SC_MASS_LOCKED;
	}

	if (m_ship->GetVelocity().Length() < MIN_ENGAGE_SPEED) {
		if (outReason) {
			char buf[128];
			snprintf(buf, sizeof(buf), "TOO SLOW — ACCELERATE TO %.0f m/s", MIN_ENGAGE_SPEED);
			*outReason = buf;
		}
		return SC_TOO_SLOW;
	}

	if (outReason)
		*outReason = "FSD READY";
	return SC_READY;
}

void SupercruiseController::SetThrottle(double throttle)
{
	m_throttle = Clamp(throttle, 0.0, 1.0);
}

void SupercruiseController::ChangeThrottle(double delta)
{
	SetThrottle(m_throttle + delta);
}

void SupercruiseController::SetSpeed(double speed)
{
	m_speed = Clamp(speed, MIN_SPEED, MAX_SPEED);
}

int SupercruiseController::GetAssistLevel() const
{
	if (!m_ship)
		return 0;
	const int cap = m_ship->Properties().Get("supercruise_assist_cap");
	const int apCap = m_ship->Properties().Get("autopilot_cap");
	return std::max(cap, (apCap >= 2) ? (apCap - 1) : 0);
}

bool SupercruiseController::HasAssistModule() const
{
	return GetAssistLevel() >= 1;
}

double SupercruiseController::GetActiveOrbitRadius(const Body *body) const
{
	if (!body)
		return 0.0;
	if (m_assistMode == ASSIST_ORBIT_SCAN && m_surveyOrbitBody == body && m_orbitTargetRadius > 0.0)
		return m_orbitTargetRadius;

	const double exclR = GetExclusionZoneRadius(body);
	const SystemBody *sb = body->GetSystemBody();
	const double bodyR = sb ? sb->GetRadius() : 0.0;
	const bool isStar = sb && (sb->GetSuperType() == SystemBody::SUPERTYPE_STAR);
	const bool hasRings = sb && sb->HasRings();
	double ringInnerR = 0.0;
	double ringOuterR = 0.0;
	if (hasRings) {
		const RingStyle &rings = sb->GetRings();
		ringInnerR = rings.minRadius.ToDouble() * bodyR;
		ringOuterR = rings.maxRadius.ToDouble() * bodyR;
	}
	const double reqR = isStar ? std::max(bodyR * 2.85, exclR * 2.45) : std::max({ exclR * 1.45, exclR + 400000.0, 300000.0 });
	return ComputeSafeSurveyOrbitRadius(exclR, bodyR, isStar, hasRings, ringInnerR, ringOuterR, 0.0, reqR, false);
}

bool SupercruiseController::SetSurveyOrbitTarget(Body *body, double requestedRadius, bool polarSweep)
{
	if (GetAssistLevel() < 3) {
		ShowStatusMessage("AUTO-SURVEY ORBIT REQUIRES AUTOPILOT MK 4", 4.0f);
		return false;
	}
	if (!body || !body->IsType(ObjectType::TERRAINBODY)) {
		ShowStatusMessage("AUTO-SURVEY: INVALID ORBIT BODY", 3.5f);
		return false;
	}

	const double exclR = GetExclusionZoneRadius(body);
	const SystemBody *sb = body->GetSystemBody();
	const double bodyR = sb ? sb->GetRadius() : 0.0;
	const bool isStar = sb && (sb->GetSuperType() == SystemBody::SUPERTYPE_STAR);
	const bool hasRings = sb && sb->HasRings();
	double ringInnerR = 0.0;
	double ringOuterR = 0.0;
	if (hasRings) {
		const RingStyle &rings = sb->GetRings();
		ringInnerR = rings.minRadius.ToDouble() * bodyR;
		ringOuterR = rings.maxRadius.ToDouble() * bodyR;
	}
	const double maxScanDist = std::max(bodyR * (polarSweep ? 4.0 : 12.0), polarSweep ? 8000000.0 : 24000000.0);
	const double safeR = ComputeSafeSurveyOrbitRadius(
		exclR, bodyR, isStar, hasRings, ringInnerR, ringOuterR, maxScanDist, requestedRadius, polarSweep);

	m_assistMode = ASSIST_ORBIT_SCAN;
	m_surveyOrbitBody = body;
	m_surveyOrbitBodyIndex = 0;
	m_orbitTargetRadius = safeR;
	m_orbitPolarPrecess = polarSweep;
	m_orbitHoldActive = false;
	m_assistActive = true;
	m_dockOnArrival = false;

	if (m_ship && m_ship->IsType(ObjectType::PLAYER)) {
		static_cast<Player *>(m_ship)->SetNavTarget(body);
	}

	if (!IsActive() && !m_charging) {
		if (!StartCharge()) {
			ClearSurveyOrbit();
			return false;
		}
	}

	ShowStatusMessage("AUTO-SURVEY ORBIT ENGAGED: " + body->GetLabel(), 3.5f);
	return true;
}

void SupercruiseController::ClearSurveyOrbit()
{
	if (m_assistMode == ASSIST_ORBIT_SCAN) {
		m_assistMode = ASSIST_APPROACH;
		m_surveyOrbitBody = nullptr;
		m_surveyOrbitBodyIndex = 0;
		m_orbitTargetRadius = 0.0;
		m_orbitPolarPrecess = false;
		m_orbitHoldActive = false;
		m_assistActive = false;
		m_dockOnArrival = false;
	}
}

void SupercruiseController::SetAssistActive(bool active, bool dockOnArrival)
{
	if (active && !HasAssistModule()) {
		ShowStatusMessage("SUPERCRUISE ASSIST REQUIRES AUTOPILOT MK 2+", 4.0f);
		m_assistActive = false;
		m_dockOnArrival = false;
		m_assistMode = ASSIST_APPROACH;
		m_orbitHoldActive = false;
		m_surveyOrbitBody = nullptr;
		m_surveyOrbitBodyIndex = 0;
		return;
	}

	bool hasHyperspaceAlignTarget = false;
	if (m_ship) {
		if (m_ship->IsHyperspaceActive()) {
			hasHyperspaceAlignTarget = true;
		} else if (m_ship->IsType(ObjectType::PLAYER) && Pi::game && Pi::game->GetSectorView() && Pi::game->GetSpace() && Pi::game->GetSpace()->GetStarSystem()) {
			const SystemPath hTarget = Pi::game->GetSectorView()->GetHyperspaceTarget();
			if (hTarget.HasValidSystem() && !hTarget.IsSameSystem(Pi::game->GetSpace()->GetStarSystem()->GetPath())) {
				hasHyperspaceAlignTarget = true;
			}
		}
	}

	if (active && !GetActiveTarget() && !hasHyperspaceAlignTarget) {
		ShowStatusMessage("SUPERCRUISE ASSIST: NO NAVIGATION TARGET SELECTED", 4.0f);
		m_assistActive = false;
		m_dockOnArrival = false;
		m_assistMode = ASSIST_APPROACH;
		m_orbitHoldActive = false;
		m_surveyOrbitBody = nullptr;
		m_surveyOrbitBodyIndex = 0;
		return;
	}

	m_assistMode = ASSIST_APPROACH;
	m_orbitHoldActive = false;
	m_orbitPolarPrecess = false;
	m_orbitTargetRadius = 0.0;
	m_surveyOrbitBody = nullptr;
	m_surveyOrbitBodyIndex = 0;
	m_assistActive = active;
	m_dockOnArrival = active ? dockOnArrival : false;

	if (m_assistActive) {
		m_throttle = 0.75; // Lock to 75% blue zone initially
		const int level = GetAssistLevel();
		if (level >= 3)
			ShowStatusMessage("AUTOPILOT MK 4 NAVIGATION ENGAGED", 4.0f);
		else if (level == 2)
			ShowStatusMessage("AUTOPILOT MK 3 SMART NAVIGATION ENGAGED", 4.0f);
		else
			ShowStatusMessage("SUPERCRUISE ASSIST ENGAGED — THROTTLE LOCKED TO 75%", 4.0f);
		if (!IsActive() && !m_charging) {
			if (!StartCharge()) {
				m_assistActive = false;
				m_dockOnArrival = false;
			}
		}
	} else {
		ShowStatusMessage("SUPERCRUISE ASSIST DISENGAGED", 3.0f);
	}
}

void SupercruiseController::ToggleAssist()
{
	SetAssistActive(!m_assistActive, false);
}

bool SupercruiseController::Toggle()
{
	if (IsActive()) {
		if (m_safeDisengageReady) {
			SafeDisengage();
		} else if (m_speed >= SAFE_DISENGAGE_SPEED) {
			EmergencyDrop("EMERGENCY DROP — EXCESSIVE FSD VELOCITY");
		} else {
			NormalDrop("DROPPED FROM SUPERCRUISE");
		}
		return true;
	}

	if (m_charging) {
		AbortCharge("FSD CHARGE ABORTED");
		return false;
	}

	return StartCharge();
}

bool SupercruiseController::StartCharge()
{
	const bool isPlayer = m_ship && m_ship->IsType(ObjectType::PLAYER);

	if (m_ship && m_ship->IsHyperspaceActive()) {
		if (isPlayer) {
			ShowStatusMessage("FSD BUSY: HYPERJUMP IN PROGRESS", 4.0f);
			Sound::BodyMakeNoise(m_ship, "notify_beep", 0.7f);
		}
		return false;
	}

	std::string reason;
	Status st = GetStatus(&reason);
	if (st != SC_READY) {
		if (isPlayer) {
			ShowStatusMessage(reason, 4.0f);
			Sound::BodyMakeNoise(m_ship, "notify_beep", 0.7f);
		}
		return false;
	}

	m_charging = true;
	m_chargeCountdown = CHARGE_DURATION;
	if (isPlayer && m_ship->AIIsActive())
		m_ship->AIClearInstructions();
	Sound::BodyMakeNoise(m_ship, "Hyperdrive_Charge", 1.0f);
	ShowStatusMessage("FRAMESHIFT DRIVE CHARGING", CHARGE_DURATION);
	if (isPlayer)
		Sound::CockpitVoice::Enqueue("fsd_charging", Sound::CockpitVoice::Priority::ADVISORY, 4.0f);
	return true;
}

void SupercruiseController::AbortCharge(const std::string &reason)
{
	if (!m_charging)
		return;
	m_charging = false;
	m_chargeCountdown = 0.0f;
	Sound::BodyMakeNoise(m_ship, "Hyperdrive_Abort", 1.0f);
	ShowStatusMessage(reason.empty() ? "FSD CHARGE ABORTED" : reason, 3.5f);
}

void SupercruiseController::EnterSupercruise()
{
	m_charging = false;
	m_chargeCountdown = 0.0f;
	m_idleAITimer = 0.0f;
	m_dropDecelTimer = 0.0f;
	m_dropDecelRefVel = vector3d(0.0);
	if (m_ship)
		m_ship->ResetLaunchLockTimeout();

	// Ensure we are in an orbital parent frame, never a rotating surface frame or station frame
	while (Frame *f = Frame::GetFrame(m_ship->GetFrame())) {
		const bool isStationFrame = f->GetBody() && f->GetBody()->IsType(ObjectType::SPACESTATION);
		if ((f->IsRotFrame() || isStationFrame) && f->GetParent().valid()) {
			m_ship->SwitchToFrame(f->GetParent());
		} else {
			break;
		}
	}

	m_ship->SetFlightState(Ship::SUPERCRUISE);
	const double entrySpeed = std::max(MIN_ENGAGE_SPEED, m_ship->GetVelocity().Length());
	m_speed = Clamp(entrySpeed, MIN_ENGAGE_SPEED, MAX_SPEED);
	m_throttle = 0.75;

	m_ship->SetAngVelocity(vector3d(0.0));
	m_ship->SetVelocity(-m_ship->GetOrient().VectorZ() * m_speed);

	m_trailPositions.clear();
	m_trailSampleTimer = 0.0f;
	m_ringEntryGraceTimer = RING_ENTRY_GRACE_DURATION;
	if (Pi::game && Pi::game->GetSpace()) {
		const vector3d rootPos = m_ship->GetPositionRelTo(Pi::game->GetSpace()->GetRootFrame());
		m_entryFlashRootPos = rootPos;
		m_entryFlashTimer = ENTRY_FLASH_DURATION;
		if (m_speed >= LIGHT_SPEED)
			m_trailPositions.push_front(rootPos);
	}
	ClearStaleSupercruiseTarget();

	Sound::BodyMakeNoise(m_ship, "Hyperdrive_Jump", 1.0f);
	ShowStatusMessage("SUPERCRUISE ENGAGED", 3.5f);
	if (m_ship && m_ship->IsType(ObjectType::PLAYER)) {
		Sound::CockpitVoice::Enqueue("fsd_engaged", Sound::CockpitVoice::Priority::ADVISORY, 4.0f);
		LuaEvent::Queue("onSupercruiseStateChanged", m_ship, true);
	}
}

void SupercruiseController::EnterSupercruiseImmediate(double initialSpeed)
{
	if (!m_ship)
		return;

	m_charging = false;
	m_chargeCountdown = 0.0f;
	m_cooldown = 0.0f;
	m_entryFlashTimer = 0.0f;
	m_idleAITimer = 0.0f;
	m_dropDecelTimer = 0.0f;
	m_dropDecelRefVel = vector3d(0.0);
	m_ringEntryGraceTimer = 0.0f;
	m_ship->ResetLaunchLockTimeout();

	while (Frame *f = Frame::GetFrame(m_ship->GetFrame())) {
		const bool isStationFrame = f->GetBody() && f->GetBody()->IsType(ObjectType::SPACESTATION);
		if ((f->IsRotFrame() || isStationFrame) && f->GetParent().valid()) {
			m_ship->SwitchToFrame(f->GetParent());
		} else {
			break;
		}
	}

	m_ship->SetFlightState(Ship::SUPERCRUISE);
	double clampedSpeed = Clamp(initialSpeed, MIN_SPEED, MAX_SPEED);
	if (m_speedCap > 0.0)
		clampedSpeed = std::min(clampedSpeed, std::max(MIN_SPEED, m_speedCap));
	m_speed = clampedSpeed;
	m_throttle = 0.75;
	m_desiredSpeed = m_speed;

	m_ship->SetAngVelocity(vector3d(0.0));
	m_ship->SetVelocity(-m_ship->GetOrient().VectorZ() * m_speed);

	m_trailPositions.clear();
	m_trailSampleTimer = 0.0f;
	m_ringEntryGraceTimer = RING_ENTRY_GRACE_DURATION;
	if (Pi::game && Pi::game->GetSpace() && m_speed >= LIGHT_SPEED) {
		m_trailPositions.push_front(m_ship->GetPositionRelTo(Pi::game->GetSpace()->GetRootFrame()));
	}
	ClearStaleSupercruiseTarget();
}

void SupercruiseController::EnterSupercruiseOnHyperspaceExit()
{
	if (!m_ship)
		return;

	ClearInterdiction();
	ResetFuelScoopState();
	m_charging = false;
	m_chargeCountdown = 0.0f;
	m_assistActive = false;
	m_dockOnArrival = false;
	m_assistMode = ASSIST_APPROACH;
	m_orbitHoldActive = false;
	m_orbitPolarPrecess = false;
	m_orbitTargetRadius = 0.0;
	m_orbitPlaneAngle = 0.0;
	m_surveyOrbitBody = nullptr;
	m_surveyOrbitBodyIndex = 0;
	m_safeDisengageReady = false;
	m_slowDownWarning = false;
	m_cooldown = HYPERJUMP_COOLDOWN;
	m_entryFlashTimer = 0.0f;
	m_idleAITimer = 0.0f;
	m_dropDecelTimer = 0.0f;
	m_dropDecelRefVel = vector3d(0.0);
	m_ringEntryGraceTimer = 0.0f;

	m_ship->SetFlightState(Ship::SUPERCRUISE);
	ClearSupercruiseLock();
	m_speed = MIN_SPEED;
	m_throttle = 0.0;
	m_desiredSpeed = MIN_SPEED;

	m_ship->SetAngVelocity(vector3d(0.0));
	m_ship->SetVelocity(-m_ship->GetOrient().VectorZ() * m_speed);

	m_trailPositions.clear();
	m_trailSampleTimer = 0.0f;
	m_ringEntryGraceTimer = RING_ENTRY_GRACE_DURATION;
	ClearStaleSupercruiseTarget();

	ShowStatusMessage("HYPERSPACE EXIT — FSD COOLDOWN ACTIVE", 5.0f);
}

void SupercruiseController::EnterVoidDropoutOnHyperspaceExit(const std::string &reason, float cooldown)
{
	if (!m_ship)
		return;

	ClearInterdiction();
	ResetFuelScoopState();
	m_charging = false;
	m_chargeCountdown = 0.0f;
	m_assistActive = false;
	m_dockOnArrival = false;
	m_assistMode = ASSIST_APPROACH;
	m_orbitHoldActive = false;
	m_orbitPolarPrecess = false;
	m_orbitTargetRadius = 0.0;
	m_orbitPlaneAngle = 0.0;
	m_surveyOrbitBody = nullptr;
	m_surveyOrbitBodyIndex = 0;
	m_safeDisengageReady = false;
	m_slowDownWarning = false;
	m_cooldown = std::max(0.0f, cooldown);
	m_entryFlashTimer = 0.0f;
	m_idleAITimer = 0.0f;
	m_dropDecelTimer = 0.0f;
	m_dropDecelRefVel = vector3d(0.0);
	m_ringEntryGraceTimer = 0.0f;

	m_ship->SetFlightState(Ship::FLYING);
	ClearSupercruiseLock();
	m_speed = 0.0;
	m_throttle = 0.0;
	m_desiredSpeed = 0.0;

	m_trailPositions.clear();
	m_trailSampleTimer = 0.0f;
	m_ringEntryGraceTimer = RING_ENTRY_GRACE_DURATION;
	ClearStaleSupercruiseTarget();

	if (reason == "INSUFFICIENT_FUEL") {
		ShowStatusMessage("HYPERDRIVE FUEL EXHAUSTED — DROPPED IN INTERSTELLAR SPACE", 7.0f);
	} else if (!reason.empty()) {
		ShowStatusMessage("HYPERSPACE DROPOUT (" + reason + ") — INTERSTELLAR SPACE", 7.0f);
	} else {
		ShowStatusMessage("HYPERSPACE CONDUIT DISRUPTED — DROPPED IN INTERSTELLAR SPACE", 7.0f);
	}
}

static void StabilizeNPCAfterSupercruiseDrop(Ship *ship, bool alignNoseAwayFromGravity, bool preserveTargetDrop = false)
{
	if (!ship || ship->IsType(ObjectType::PLAYER) || !Pi::game)
		return;

	// High-G / stellar drop rescue: ensure NPCs never stall motionless inside a star or gas giant
	// gravity well where local gravity overwhelms thrusters or traps them in permanent mass lock.
	Frame *frame = Frame::GetFrame(ship->GetFrame());
	Body *fb = frame ? frame->GetBody() : nullptr;
	Propulsion *prop = ship->GetComponent<Propulsion>();
	if (!preserveTargetDrop && fb && fb->IsType(ObjectType::TERRAINBODY) && prop) {
		const SystemBody *sb = fb->GetSystemBody();
		const vector3d pos = ship->GetPosition();
		const double r = pos.Length();
		const double localGrav = (r > 1.0) ? (G * fb->GetMass() / (r * r)) : 0.0;
		const bool isStarOrGas = sb && (sb->GetSuperType() == SystemBody::SUPERTYPE_STAR || sb->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT);
		if (isStarOrGas || localGrav > prop->GetAccelUp() * 0.75) {
			const double minSafeR = std::max(SupercruiseController::GetExclusionZoneRadius(fb) * 1.06, fb->GetPhysRadius() * 1.15);
			const vector3d unitR = (r > 1.0) ? (pos / r) : vector3d(0.0, 1.0, 0.0);
			double safeR = r;
			if (safeR < minSafeR) {
				safeR = minSafeR;
				ship->SetPosition(unitR * safeR);
				ship->SnapInterpTransform();
			}
			const double vOrb = std::sqrt(G * fb->GetMass() / std::max(1.0, safeR));
			const vector3d tangent = MathUtil::OrthogonalDirection(unitR).NormalizedSafe();
			if (tangent.LengthSqr() > 0.25) {
				ship->SetVelocity(tangent * vOrb);
			}
			ship->CalcExternalForce();
		}
	}

	if (Pi::game->GetTimeStep() <= 0.05f)
		return;

	if (alignNoseAwayFromGravity && ship->GetExternalForce().LengthSqr() > 1e-6) {
		const vector3d radialUp = (-ship->GetExternalForce()).NormalizedSafe();
		const vector3d zAxis = -radialUp;
		const vector3d right = MathUtil::OrthogonalDirection(zAxis).NormalizedSafe();
		const vector3d up = zAxis.Cross(right).NormalizedSafe();
		ship->SetOrient(matrix3x3d::FromVectors(right, up, zAxis));
		ship->SetAngVelocity(vector3d(0.0));
		ship->SnapInterpTransform();
	}

	if (prop) {
		prop->SuspendAISequentialThrusters();
		prop->AIMatchVel(ship->GetVelocity());
	}
}

void SupercruiseController::DropIntoRing(Planet *planet, const std::string &reason)
{
	ClearInterdiction();
	m_charging = false;
	m_assistActive = false;
	m_dockOnArrival = false;
	m_assistMode = ASSIST_APPROACH;
	m_orbitHoldActive = false;
	m_orbitPolarPrecess = false;
	m_orbitTargetRadius = 0.0;
	m_surveyOrbitBody = nullptr;
	m_surveyOrbitBodyIndex = 0;
	m_cooldown = NORMAL_COOLDOWN;
	m_speed = 0.0;
	m_safeDisengageReady = false;
	m_slowDownWarning = false;
	m_ringDropPlanet = nullptr;
	m_ringImmersionPlanet = nullptr;
	m_beltDropId = 0;
	m_beltDropClusterId = 0;
	m_beltDropName.clear();
	m_beltImmersionId = 0;
	m_beltImmersionClusterId = 0;
	m_beltImmersionName.clear();
	m_beltEmergencyId = 0;
	m_beltEmergencyClusterId = 0;
	m_beltEmergencyName.clear();
	m_idleAITimer = 0.0f;
	m_ringEntryGraceTimer = 0.0f;

	if (planet && planet->GetSystemBody()) {
		const SystemBody *sb = planet->GetSystemBody();
		Frame *pf = Frame::GetFrame(planet->GetFrame());
		FrameId orbFrameId = pf ? pf->GetNonRotFrame() : planet->GetFrame();
		if (orbFrameId.valid() && Frame::GetFrame(orbFrameId)) {
			m_ship->SwitchToFrame(orbFrameId);
			const vector3d planetPosOrb = planet->GetPositionRelTo(orbFrameId);
			const matrix3x3d axialRot = matrix3x3d::RotateX(sb->GetAxialTilt());
			vector3d relRing = axialRot.Transpose() * (m_ship->GetPosition() - planetPosOrb);

			if (std::abs(relRing.y) > 550.0) {
				relRing.y = (relRing.y >= 0.0) ? 550.0 : -550.0;
			}
			m_ship->SetPosition(planetPosOrb + axialRot * relRing);
		}
	}

	m_ship->SetFlightState(Ship::FLYING);
	EnsureShipAboveTerrainAndSyncFrame();
	const double normalExitSpeed = ComputeSupercruiseExitSpeed(
		m_ship->IsType(ObjectType::PLAYER),
		false,
		false,
		DROP_EXIT_FORWARD_SPEED,
		Pi::game ? double(Pi::game->GetTimeStep()) : 0.0);
	ApplyExitForwardMomentum(vector3d(0.0), normalExitSpeed, false, false);
	m_ship->SetAngVelocity(vector3d(0.0));
	m_ship->ClearThrusterState();
	m_ship->CalcExternalForce();
	StabilizeNPCAfterSupercruiseDrop(m_ship, false);
	m_trailPositions.clear();
	if (Pi::game && Pi::game->GetSpace() && Pi::game->GetTimeStep() <= 0.25f) {
		m_entryFlashRootPos = m_ship->GetPositionRelTo(Pi::game->GetSpace()->GetRootFrame());
		m_entryFlashTimer = ENTRY_FLASH_DURATION;
	}
	ResetFuelScoopState();
	ClearStaleSupercruiseTarget();

	Sound::BodyMakeNoise(m_ship, "Hyperdrive_Abort", 1.0f);
	ShowStatusMessage(reason.empty() ? "DROPPED INTO PLANETARY RING" : reason, 5.0f);
	if (m_ship && m_ship->IsType(ObjectType::PLAYER)) {
		Sound::CockpitVoice::Enqueue("fsd_disengaged", Sound::CockpitVoice::Priority::ADVISORY, 4.0f);
		LuaEvent::Queue("onSupercruiseStateChanged", m_ship, false);
		if (planet)
			LuaEvent::Queue("onEnterRing", m_ship, planet);
	}
}

void SupercruiseController::DropIntoBeltCluster(uint32_t beltId, uint32_t clusterId, const std::string &reason, bool isEmergency)
{
	ClearInterdiction();
	m_charging = false;
	m_assistActive = false;
	m_dockOnArrival = false;
	m_assistMode = ASSIST_APPROACH;
	m_orbitHoldActive = false;
	m_orbitPolarPrecess = false;
	m_orbitTargetRadius = 0.0;
	m_surveyOrbitBody = nullptr;
	m_surveyOrbitBodyIndex = 0;
	m_cooldown = isEmergency ? EMERGENCY_COOLDOWN : NORMAL_COOLDOWN;
	m_speed = 0.0;
	m_safeDisengageReady = false;
	m_slowDownWarning = false;
	m_ringDropPlanet = nullptr;
	m_ringImmersionPlanet = nullptr;
	m_beltDropId = 0;
	m_beltDropClusterId = 0;
	m_beltDropName.clear();
	m_beltImmersionId = 0;
	m_beltImmersionClusterId = 0;
	m_beltImmersionName.clear();
	m_beltEmergencyId = 0;
	m_beltEmergencyClusterId = 0;
	m_beltEmergencyName.clear();
	m_idleAITimer = 0.0f;
	m_ringEntryGraceTimer = 0.0f;

	vector3d baseRefVel(0.0);
	if (Pi::game && Pi::game->GetSpace() && Pi::game->GetSpace()->GetStarSystem()) {
		Space *space = Pi::game->GetSpace();
		const StarSystem *sys = space->GetStarSystem().Get();
		const double tNow = Pi::game->GetTime();
		for (const AsteroidBelt &belt : sys->GetAsteroidBelts()) {
			if (belt.id != beltId)
				continue;
			const FrameId hostFrameId = space->ResolveBeltHostFrame(belt);
			if (hostFrameId.valid() && Frame::GetFrame(hostFrameId)) {
				m_ship->SwitchToFrame(hostFrameId);
				const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
				const matrix3x3d plane = belt.GetPlaneOrientationAtTime(tNow, hostMassKg);
				const double rockHalfThickM = AsteroidBeltField::GetRockHalfThicknessM(belt);

				const BeltCluster *clPtr = nullptr;
				for (const BeltCluster &cl : belt.clusters) {
					if (cl.id == clusterId) {
						clPtr = &cl;
						break;
					}
				}
				if (clPtr) {
					const vector3d clPosBelt = belt.GetClusterPosInBeltLocal(*clPtr);
					vector3d posBelt = plane.Transpose() * m_ship->GetPosition();
					vector3d relBelt = posBelt - clPosBelt;
					const double clusterRadiusM = std::max(clPtr->anchorRadiusM * 1.45 + 1500.0, clPtr->clusterRadiusKm * 1000.0);
					const double dropOffset = clPtr->anchorRadiusM + Clamp((clusterRadiusM - clPtr->anchorRadiusM) * 0.40, 1600.0, 4500.0);
					vector3d fromCl = relBelt.NormalizedSafe();
					if (fromCl.LengthSqr() < 0.1)
						fromCl = vector3d(0.0, 0.0, 1.0);
					relBelt = fromCl * dropOffset;
					relBelt.y = Clamp(relBelt.y, -rockHalfThickM * 0.5, rockHalfThickM * 0.5);
					posBelt = clPosBelt + relBelt;

					vector3d dropPosHost = plane * posBelt;
					if (AsteroidBeltField *beltField = space->GetAsteroidBeltField()) {
						dropPosHost = beltField->FindSafeDropPosition(
							hostFrameId, dropPosHost, std::max(25.0, m_ship->GetPhysRadius()) + 90.0);
					}
					m_ship->SetPosition(dropPosHost);
					baseRefVel = belt.GetPointVelInHostFrame(plane.Transpose() * dropPosHost, tNow, hostMassKg);
				}
			}
			break;
		}
	}

	m_ship->SetFlightState(Ship::FLYING);
	EnsureShipAboveTerrainAndSyncFrame();
	const double exitSpeed = ComputeSupercruiseExitSpeed(
		m_ship->IsType(ObjectType::PLAYER),
		false,
		false,
		isEmergency ? EMERGENCY_DROP_FORWARD_SPEED : DROP_EXIT_FORWARD_SPEED,
		Pi::game ? double(Pi::game->GetTimeStep()) : 0.0);
	ApplyExitForwardMomentum(baseRefVel, exitSpeed, false, false);
	if (isEmergency) {
		const bool suppressHighAccelTumble = !m_ship->IsType(ObjectType::PLAYER) && Pi::game && Pi::game->GetTimeStep() > 0.05f;
		m_ship->SetAngVelocity(suppressHighAccelTumble ? vector3d(0.0) : vector3d(0.18, -0.09, 0.14));
	} else {
		m_ship->SetAngVelocity(vector3d(0.0));
	}
	m_ship->SnapInterpTransform();
	m_ship->ClearThrusterState();
	m_ship->CalcExternalForce();
	StabilizeNPCAfterSupercruiseDrop(m_ship, isEmergency, true);
	m_trailPositions.clear();
	if (Pi::game && Pi::game->GetSpace() && Pi::game->GetTimeStep() <= 0.25f) {
		m_entryFlashRootPos = m_ship->GetPositionRelTo(Pi::game->GetSpace()->GetRootFrame());
		m_entryFlashTimer = ENTRY_FLASH_DURATION;
	}
	ResetFuelScoopState();
	ClearStaleSupercruiseTarget();

	if (isEmergency) {
		m_heatSpike = 0.92;
		m_ship->DepleteShieldsForEmergencyDrop(EMERGENCY_COOLDOWN);
	}

	Sound::BodyMakeNoise(m_ship, "Hyperdrive_Abort", 1.0f);
	ShowStatusMessage(reason.empty() ? "DROPPED INTO ASTEROID BELT" : reason, isEmergency ? 6.0f : 5.0f);
	if (m_ship && m_ship->IsType(ObjectType::PLAYER)) {
		if (isEmergency) {
			Sound::CockpitVoice::Enqueue("fsd_emergency_drop", Sound::CockpitVoice::Priority::CRITICAL, 5.0f);
		} else {
			Sound::CockpitVoice::Enqueue("fsd_disengaged", Sound::CockpitVoice::Priority::ADVISORY, 4.0f);
		}
		LuaEvent::Queue("onSupercruiseStateChanged", m_ship, false);
	}
}

void SupercruiseController::ApplyExitForwardMomentum(const vector3d &baseRefVel, double forwardSpeed, bool preserveOrbitalVelocity, bool autoDocking)
{
	if (!m_ship)
		return;

	if (!preserveOrbitalVelocity) {
		const vector3d fwd = (-m_ship->GetOrient().VectorZ()).NormalizedSafe();
		m_ship->SetVelocity(baseRefVel + fwd * forwardSpeed);
		if (m_ship->IsType(ObjectType::PLAYER) && !autoDocking) {
			m_dropDecelTimer = DROP_DECEL_DURATION;
			m_dropDecelRefVel = baseRefVel;
			if (PlayerShipController *psc = static_cast<Player *>(m_ship)->GetPlayerController()) {
				psc->OnSupercruiseExit(false);
			}
		} else {
			m_dropDecelTimer = 0.0f;
			m_dropDecelRefVel = vector3d(0.0);
		}
	} else {
		m_dropDecelTimer = 0.0f;
		m_dropDecelRefVel = vector3d(0.0);
		if (m_ship->IsType(ObjectType::PLAYER) && !autoDocking) {
			if (PlayerShipController *psc = static_cast<Player *>(m_ship)->GetPlayerController()) {
				psc->OnSupercruiseExit(true);
			}
		}
	}
}

void SupercruiseController::EnsureShipAboveTerrainAndSyncFrame()
{
	if (!m_ship)
		return;

	m_ship->UpdateFrame();

	if (Pi::game && Pi::game->GetSpace()) {
		for (Body *b : Pi::game->GetSpace()->GetTerrainBodies()) {
			if (!b)
				continue;
			const SystemBody *sb = b->GetSystemBody();
			if (!sb)
				continue;

			const vector3d posInBody = m_ship->GetPositionRelTo(b);
			const double dist = posInBody.Length();
			const double maxExclR = GetExclusionZoneRadius(b);
			if (maxExclR <= 0.0 || dist > maxExclR * 2.0 + 50000.0)
				continue;

			const vector3d unitDir = (dist > 1.0) ? (posInBody / dist) : vector3d(0.0, 1.0, 0.0);
			const double minSafeR = GetExclusionZoneRadiusAtDir(b, unitDir);
			if (minSafeR > 0.0 && dist < minSafeR) {
				if (Frame *bf = Frame::GetFrame(b->GetFrame())) {
					const vector3d safePosInBody = b->GetPosition() + unitDir * (minSafeR + 10.0);
					const vector3d safePosInShipFrame = bf->GetOrientRelTo(m_ship->GetFrame()) * safePosInBody + bf->GetPositionRelTo(m_ship->GetFrame());
					m_ship->SetPosition(safePosInShipFrame);
				}
			}
		}
	}

	m_ship->UpdateFrame();
}

void SupercruiseController::SafeDisengage()
{
	Body *target = GetActiveTarget();
	if (!target && m_targetFrame.valid()) {
		if (Frame *tf = Frame::GetFrame(m_targetFrame)) {
			if (Body *fb = tf->GetBody(); fb && fb->IsType(ObjectType::SPACESTATION)) {
				target = fb;
			}
		}
	}
	Planet *ringPlanet = m_ringDropPlanet;
	const uint32_t beltDropId = m_beltDropId;
	const uint32_t beltDropClusterId = m_beltDropClusterId;
	const std::string beltDropName = m_beltDropName;
	const bool dockAfterDrop = m_dockOnArrival;
	const double prevSpeed = m_speed;

	m_charging = false;
	m_assistActive = false;
	m_dockOnArrival = false;
	m_assistMode = ASSIST_APPROACH;
	m_orbitHoldActive = false;
	m_orbitPolarPrecess = false;
	m_orbitTargetRadius = 0.0;
	m_surveyOrbitBody = nullptr;
	m_surveyOrbitBodyIndex = 0;
	m_cooldown = NORMAL_COOLDOWN;
	m_speed = 0.0;
	m_safeDisengageReady = false;
	m_slowDownWarning = false;
	m_ringDropPlanet = nullptr;
	m_ringImmersionPlanet = nullptr;
	m_beltDropId = 0;
	m_beltDropClusterId = 0;
	m_beltDropName.clear();
	m_beltImmersionId = 0;
	m_beltImmersionClusterId = 0;
	m_beltImmersionName.clear();
	m_beltEmergencyId = 0;
	m_beltEmergencyClusterId = 0;
	m_beltEmergencyName.clear();
	m_idleAITimer = 0.0f;

	bool orbitalInsertion = false;
	Body *velRefTarget = nullptr;
	bool targetInSafeRange = false;
	if (target) {
		vector3d relToTarget;
		if (GetActiveTargetPosRelToShip(relToTarget)) {
			const double dist = relToTarget.Length();
			double targetExclR = 0.0;
			if (target->IsType(ObjectType::TERRAINBODY)) {
				const double maxTargetExclR = GetExclusionZoneRadius(target);
				targetExclR = (dist <= maxTargetExclR * 3.0 + 250000.0)
					? GetExclusionZoneRadiusAtDir(target, m_ship->GetPositionRelTo(target).NormalizedSafe())
					: maxTargetExclR;
			}
			const double effectiveDist = std::max(0.0, dist - targetExclR);
			const bool isOccluded = (GetTargetObscuredBy(relToTarget, target) != nullptr);
			const double npcHighAccelMargin = ComputeNpcHighAccelSafeRange(
				prevSpeed,
				Pi::game ? double(Pi::game->GetTimeStep()) : 0.0,
				m_ship->IsType(ObjectType::PLAYER));
			const double safeDistCap = (target->IsType(ObjectType::BELTCLUSTER) && m_ship->IsType(ObjectType::PLAYER))
				? std::max(npcHighAccelMargin, BELT_CLUSTER_SAFE_DROP_DIST)
				: npcHighAccelMargin;
			targetInSafeRange = !isOccluded && (effectiveDist <= safeDistCap);
		}
	}

	if (targetInSafeRange && target && target->IsType(ObjectType::SPACESTATION)) {
		SpaceStation *station = static_cast<SpaceStation *>(target);
		if (!station->IsGroundStation()) {
			// Orbital Station Drop-In: switch to station frame, 12 km out (or keep if closer)
			// preserving the ship's exact Supercruise approach vector and orientation
			m_ship->SwitchToFrame(station->GetFrame());
			const double minClearDist = station->GetClipRadius() + m_ship->GetClipRadius() + 1200.0;
			const SupercruiseDropResult drop = ComputeOrbitalStationDropIn(
				station->GetPosition(), m_ship->GetPosition(), m_ship->GetOrient(),
				12000.0, minClearDist);

			m_ship->SetPosition(drop.position);
			m_ship->SetOrient(drop.orient);
			velRefTarget = station;
		} else {
			// Surface Starport Glide Drop-In: switch to planet rotating frame, ~12.8 km out
			// preserving the ship's Supercruise approach glide angle & roll (lifted above terrain horizon only if needed)
			m_ship->SwitchToFrame(station->GetFrame());
			const vector3d stPos = station->GetPosition();
			const vector3d upDir = stPos.NormalizedSafe();
			const SupercruiseDropResult drop = ComputeSurfaceStationDropIn(
				stPos, upDir, m_ship->GetPosition(), m_ship->GetOrient(),
				12800.0, 0.25);

			vector3d dropPos = drop.position;
			bool adjustedForExclusion = false;
			if (Frame *stFrame = Frame::GetFrame(station->GetFrame())) {
				if (Body *astro = stFrame->GetBody()) {
					if (astro->IsType(ObjectType::TERRAINBODY)) {
						const vector3d dropUnit = dropPos.NormalizedSafe();
						const double minR = GetExclusionZoneRadiusAtDir(astro, dropUnit);
						if (dropPos.Length() < minR) {
							dropPos = dropUnit * (minR + 10.0);
							adjustedForExclusion = true;
						}
					}
				}
			}
			m_ship->SetPosition(dropPos);
			if (adjustedForExclusion) {
				const vector3d toStDir = (stPos - dropPos).NormalizedSafe();
				m_ship->SetOrient(BuildDropOrientPreservingUp(toStDir, drop.orient.VectorY()));
			} else {
				m_ship->SetOrient(drop.orient);
			}
			velRefTarget = station;
		}
	} else if (targetInSafeRange && target && target->IsType(ObjectType::BELTCLUSTER)) {
		m_ship->SwitchToFrame(target->GetFrame());
		const BeltClusterBody *cb = static_cast<const BeltClusterBody *>(target);
		const double anchorR = cb->GetAnchorRadiusM();
		const double clusterR = std::max(anchorR * 1.45 + 1500.0, cb->GetClusterRadiusM());
		const double dropOffset = anchorR + Clamp((clusterR - anchorR) * 0.40, 1600.0, 4500.0);
		const vector3d relToShip = m_ship->GetPosition() - target->GetPosition();
		const double currentDist = relToShip.Length();
		vector3d fromTarget = relToShip.NormalizedSafe();
		if (fromTarget.LengthSqr() < 0.1)
			fromTarget = vector3d(0.0, 0.0, 1.0);
		vector3d dropPos = m_ship->GetPosition();
		if (currentDist > dropOffset + 1500.0 || currentDist < anchorR + 1200.0) {
			dropPos = target->GetPosition() + fromTarget * dropOffset;
		}
		if (Space *sp = Pi::game ? Pi::game->GetSpace() : nullptr; sp && sp->GetAsteroidBeltField()) {
			dropPos = sp->GetAsteroidBeltField()->FindSafeDropPosition(
				target->GetFrame(), dropPos, std::max(25.0, m_ship->GetPhysRadius()) + 90.0);
		}
		m_ship->SetPosition(dropPos);
		velRefTarget = target;
		if (m_ship->IsType(ObjectType::PLAYER)) {
			ShowStatusMessage("DROPPED INTO ASTEROID BELT — " + target->GetLabel(), 4.5f);
		}
	} else if (targetInSafeRange && target && (target->IsType(ObjectType::SHIP) || target->IsType(ObjectType::HYPERSPACECLOUD))) {
		m_ship->SwitchToFrame(target->GetFrame());
		const vector3d relToShip = m_ship->GetPosition() - target->GetPosition();
		const double currentDist = relToShip.Length();
		vector3d fromTarget = relToShip.NormalizedSafe();
		if (fromTarget.LengthSqr() < 0.1)
			fromTarget = vector3d(0.0, 0.0, 1.0);
		const double dropOff = target->IsType(ObjectType::HYPERSPACECLOUD) ? 3000.0 : 4000.0;
		if (currentDist > dropOff) {
			m_ship->SetPosition(target->GetPosition() + fromTarget * dropOff);
		} else {
			const double minClearDist = target->GetClipRadius() + m_ship->GetClipRadius() + 100.0;
			if (currentDist < minClearDist)
				m_ship->SetPosition(target->GetPosition() + fromTarget * minClearDist);
		}
		velRefTarget = target;
	} else if (targetInSafeRange && target && target->IsType(ObjectType::TERRAINBODY)) {
		// Planetary Orbital Drop-In: if farther than the safe orbital insertion altitude (250 km above local exclusion zone),
		// drop into stable orbit at 250 km above exclusion zone; if already closer, exit at current position.
		Frame *pf = Frame::GetFrame(target->GetFrame());
		FrameId orbFrameId = pf ? pf->GetNonRotFrame() : target->GetFrame();
		if (orbFrameId.valid() && Frame::GetFrame(orbFrameId)) {
			m_ship->SwitchToFrame(orbFrameId);
			const vector3d planetPos = target->GetPositionRelTo(orbFrameId);
			const vector3d relOrb = m_ship->GetPosition() - planetPos;
			const double currentDist = relOrb.Length();
			vector3d fromPlanet = relOrb.NormalizedSafe();
			if (fromPlanet.LengthSqr() < 0.1)
				fromPlanet = vector3d(0.0, 0.0, 1.0);

			const vector3d posInBodyFrame = m_ship->GetPositionRelTo(target);
			const double localExclR = GetExclusionZoneRadiusAtDir(target, posInBodyFrame.NormalizedSafe());
			const double dropDist = localExclR + 250000.0; // 250 km above local exclusion zone

			if (currentDist > dropDist) {
				m_ship->SetPosition(planetPos + fromPlanet * dropDist);

				// Face orbital tangent and establish orbital velocity
				const double M = target->GetMass();
				const double orbSpeed = (M > 0.0 && dropDist > 0.0) ? std::sqrt(G * M / dropDist) : 0.0;
				vector3d up = fromPlanet;
				vector3d fwd = -m_ship->GetOrient().VectorZ();
				vector3d tangent = (fwd - up * fwd.Dot(up)).NormalizedSafe();
				if (tangent.LengthSqr() < 0.1)
					tangent = MathUtil::OrthogonalDirection(up).Normalized();
				vector3d right = tangent.Cross(up).Normalized();
				m_ship->SetOrient(matrix3x3d::FromVectors(right, up, -tangent));

				m_ship->SetVelocity(target->GetVelocityRelTo(orbFrameId) + tangent * orbSpeed);
				orbitalInsertion = true;
			}
		}
	} else if (ringPlanet && (!target || target == ringPlanet)) {
		DropIntoRing(ringPlanet, "DROPPED INTO PLANETARY RING — " + ringPlanet->GetLabel());
		return;
	} else if (beltDropId != 0 && (!target || target->IsType(ObjectType::BELTCLUSTER))) {
		DropIntoBeltCluster(beltDropId, beltDropClusterId, "DROPPED INTO ASTEROID BELT — " + beltDropName, false);
		return;
	} else if (!target && m_targetFrame.valid() && Frame::GetFrame(m_targetFrame)) {
		m_ship->SwitchToFrame(m_targetFrame);
	}

	m_ship->SetFlightState(Ship::FLYING);
	EnsureShipAboveTerrainAndSyncFrame();
	vector3d baseRefVel(0.0);
	if (!orbitalInsertion && velRefTarget) {
		baseRefVel = velRefTarget->GetVelocityRelTo(m_ship->GetFrame());
	}
	const double exitSpeed = ComputeSupercruiseExitSpeed(
		m_ship->IsType(ObjectType::PLAYER),
		dockAfterDrop,
		velRefTarget && velRefTarget->IsType(ObjectType::SPACESTATION),
		DROP_EXIT_FORWARD_SPEED,
		Pi::game ? double(Pi::game->GetTimeStep()) : 0.0);
	ApplyExitForwardMomentum(baseRefVel, exitSpeed, orbitalInsertion, dockAfterDrop);
	m_ship->SetAngVelocity(vector3d(0.0));
	m_ship->SnapInterpTransform();
	m_ship->ClearThrusterState();
	m_ship->CalcExternalForce();
	const bool preserveTargetDrop = (velRefTarget != nullptr) || orbitalInsertion;
	StabilizeNPCAfterSupercruiseDrop(m_ship, false, preserveTargetDrop);
	m_trailPositions.clear();
	if (Pi::game && Pi::game->GetSpace() && Pi::game->GetTimeStep() <= 0.25f) {
		m_entryFlashRootPos = m_ship->GetPositionRelTo(Pi::game->GetSpace()->GetRootFrame());
		m_entryFlashTimer = ENTRY_FLASH_DURATION;
	}
	ResetFuelScoopState();
	ClearStaleSupercruiseTarget();
	Sound::BodyMakeNoise(m_ship, "Hyperdrive_Abort", 1.0f);

	if (dockAfterDrop && targetInSafeRange && target && target->IsType(ObjectType::SPACESTATION)) {
		if (m_ship->IsType(ObjectType::PLAYER)) {
			if (PlayerShipController *psc = static_cast<Player *>(m_ship)->GetPlayerController()) {
				psc->SetFlightControlState(CONTROL_AUTOPILOT);
			}
		}
		m_ship->AIDock(static_cast<SpaceStation *>(target));
		ShowStatusMessage("SAFE DISENGAGE COMPLETE — AUTO-DOCKING ENGAGED", 5.0f);
	} else {
		ShowStatusMessage("SAFE DISENGAGE COMPLETE", 4.0f);
	}
	if (m_ship && m_ship->IsType(ObjectType::PLAYER)) {
		Sound::CockpitVoice::Enqueue("fsd_disengaged", Sound::CockpitVoice::Priority::ADVISORY, 4.0f);
		LuaEvent::Queue("onSupercruiseStateChanged", m_ship, false);
	}
}

void SupercruiseController::ClearStaleSupercruiseTarget()
{
	if (!m_ship || !m_ship->IsType(ObjectType::PLAYER))
		return;
	Player *p = static_cast<Player *>(m_ship);
	if (Body *ct = p->GetCombatTarget()) {
		if (ct->IsType(ObjectType::SHIP) && !IsShipVisibleToPlayer(m_ship, static_cast<const Ship *>(ct)))
			p->SetCombatTarget(nullptr);
	}
	if (Body *nt = p->GetNavTarget()) {
		if (nt->IsType(ObjectType::SHIP) && !IsShipVisibleToPlayer(m_ship, static_cast<const Ship *>(nt)))
			p->SetNavTarget(nullptr);
	}
	if (Body *ft = p->GetFollowTarget()) {
		if (ft->IsType(ObjectType::SHIP) && !IsShipVisibleToPlayer(m_ship, static_cast<const Ship *>(ft)))
			p->SetFollowTarget(nullptr);
	}
}

void SupercruiseController::NormalDrop(const std::string &reason)
{
	ClearInterdiction();
	m_charging = false;
	m_assistActive = false;
	m_dockOnArrival = false;
	m_assistMode = ASSIST_APPROACH;
	m_orbitHoldActive = false;
	m_orbitPolarPrecess = false;
	m_orbitTargetRadius = 0.0;
	m_surveyOrbitBody = nullptr;
	m_surveyOrbitBodyIndex = 0;
	m_cooldown = NORMAL_COOLDOWN;
	m_speed = 0.0;
	m_safeDisengageReady = false;
	m_slowDownWarning = false;
	m_ringDropPlanet = nullptr;
	m_ringImmersionPlanet = nullptr;
	m_beltDropId = 0;
	m_beltDropClusterId = 0;
	m_beltDropName.clear();
	m_beltImmersionId = 0;
	m_beltImmersionClusterId = 0;
	m_beltImmersionName.clear();
	m_beltEmergencyId = 0;
	m_beltEmergencyClusterId = 0;
	m_beltEmergencyName.clear();
	m_idleAITimer = 0.0f;
	m_ringEntryGraceTimer = 0.0f;

	m_ship->SetFlightState(Ship::FLYING);
	EnsureShipAboveTerrainAndSyncFrame();
	vector3d normalRefVel(0.0);
	if (Pi::game && Pi::game->GetSpace()) {
		if (AsteroidBeltField *beltField = Pi::game->GetSpace()->GetAsteroidBeltField()) {
			vector3d beltVel;
			if (beltField->ComputeLocalBeltOrbitalVelocity(m_ship->GetFrame(), m_ship->GetPosition(), beltVel)) {
				normalRefVel = beltVel;
				const vector3d safePos = beltField->FindSafeDropPosition(
					m_ship->GetFrame(), m_ship->GetPosition(), std::max(25.0, m_ship->GetPhysRadius()) + 90.0);
				m_ship->SetPosition(safePos);
			}
		}
	}
	const double normalExitSpeed = ComputeSupercruiseExitSpeed(
		m_ship->IsType(ObjectType::PLAYER),
		false,
		false,
		DROP_EXIT_FORWARD_SPEED,
		Pi::game ? double(Pi::game->GetTimeStep()) : 0.0);
	ApplyExitForwardMomentum(normalRefVel, normalExitSpeed, false, false);
	m_ship->SetAngVelocity(vector3d(0.0));
	m_ship->ClearThrusterState();
	m_ship->CalcExternalForce();
	StabilizeNPCAfterSupercruiseDrop(m_ship, false);
	m_trailPositions.clear();
	if (Pi::game && Pi::game->GetSpace() && Pi::game->GetTimeStep() <= 0.25f) {
		m_entryFlashRootPos = m_ship->GetPositionRelTo(Pi::game->GetSpace()->GetRootFrame());
		m_entryFlashTimer = ENTRY_FLASH_DURATION;
	}
	ResetFuelScoopState();
	ClearStaleSupercruiseTarget();

	Sound::BodyMakeNoise(m_ship, "Hyperdrive_Abort", 1.0f);
	ShowStatusMessage(reason.empty() ? "DROPPED FROM SUPERCRUISE" : reason, 4.0f);
	if (m_ship && m_ship->IsType(ObjectType::PLAYER)) {
		Sound::CockpitVoice::Enqueue("fsd_disengaged", Sound::CockpitVoice::Priority::ADVISORY, 4.0f);
		LuaEvent::Queue("onSupercruiseStateChanged", m_ship, false);
	}
}

void SupercruiseController::EmergencyDrop(const std::string &reason)
{
	ClearInterdiction();
	m_charging = false;
	m_assistActive = false;
	m_dockOnArrival = false;
	m_assistMode = ASSIST_APPROACH;
	m_orbitHoldActive = false;
	m_orbitPolarPrecess = false;
	m_orbitTargetRadius = 0.0;
	m_surveyOrbitBody = nullptr;
	m_surveyOrbitBodyIndex = 0;
	m_cooldown = EMERGENCY_COOLDOWN;
	m_speed = 0.0;
	m_safeDisengageReady = false;
	m_slowDownWarning = false;
	m_ringDropPlanet = nullptr;
	m_ringImmersionPlanet = nullptr;
	m_beltDropId = 0;
	m_beltDropClusterId = 0;
	m_beltDropName.clear();
	m_beltImmersionId = 0;
	m_beltImmersionClusterId = 0;
	m_beltImmersionName.clear();
	m_beltEmergencyId = 0;
	m_beltEmergencyClusterId = 0;
	m_beltEmergencyName.clear();
	m_idleAITimer = 0.0f;
	m_ringEntryGraceTimer = 0.0f;

	m_ship->SetFlightState(Ship::FLYING);
	EnsureShipAboveTerrainAndSyncFrame();
	vector3d emergencyRefVel(0.0);
	if (Pi::game && Pi::game->GetSpace()) {
		if (AsteroidBeltField *beltField = Pi::game->GetSpace()->GetAsteroidBeltField()) {
			vector3d beltVel;
			if (beltField->ComputeLocalBeltOrbitalVelocity(m_ship->GetFrame(), m_ship->GetPosition(), beltVel)) {
				emergencyRefVel = beltVel;
				const vector3d safePos = beltField->FindSafeDropPosition(
					m_ship->GetFrame(), m_ship->GetPosition(), std::max(25.0, m_ship->GetPhysRadius()) + 90.0);
				m_ship->SetPosition(safePos);
			}
		}
	}
	const double emergencyExitSpeed = ComputeSupercruiseExitSpeed(
		m_ship->IsType(ObjectType::PLAYER),
		false,
		false,
		EMERGENCY_DROP_FORWARD_SPEED,
		Pi::game ? double(Pi::game->GetTimeStep()) : 0.0);
	ApplyExitForwardMomentum(emergencyRefVel, emergencyExitSpeed, false, false);
	const bool suppressHighAccelTumble = !m_ship->IsType(ObjectType::PLAYER) && Pi::game && Pi::game->GetTimeStep() > 0.05f;
	m_ship->SetAngVelocity(suppressHighAccelTumble ? vector3d(0.0) : vector3d(0.18, -0.09, 0.14));
	m_ship->ClearThrusterState();
	m_ship->CalcExternalForce();
	StabilizeNPCAfterSupercruiseDrop(m_ship, true);
	m_trailPositions.clear();
	if (Pi::game && Pi::game->GetSpace() && Pi::game->GetTimeStep() <= 0.25f) {
		m_entryFlashRootPos = m_ship->GetPositionRelTo(Pi::game->GetSpace()->GetRootFrame());
		m_entryFlashTimer = ENTRY_FLASH_DURATION;
	}
	ResetFuelScoopState();
	ClearStaleSupercruiseTarget();

	// Spike hull temperature & overload shields (hull damage only if shields were down)
	m_heatSpike = 0.92;
	m_ship->DepleteShieldsForEmergencyDrop(EMERGENCY_COOLDOWN);

	Sound::BodyMakeNoise(m_ship, "Hyperdrive_Abort", 1.0f);
	ShowStatusMessage(reason.empty() ? "EMERGENCY DROP — SHIELD OVERLOAD & FSD COOLDOWN" : reason, 6.0f);
	if (m_ship && m_ship->IsType(ObjectType::PLAYER)) {
		Sound::CockpitVoice::Enqueue("fsd_emergency_drop", Sound::CockpitVoice::Priority::CRITICAL, 5.0f);
		LuaEvent::Queue("onSupercruiseStateChanged", m_ship, false);
	}
}

void SupercruiseController::Reset()
{
	ClearInterdiction();
	ClearSupercruiseLock();
	m_charging = false;
	m_chargeCountdown = 0.0f;
	m_cooldown = 0.0f;
	m_assistActive = false;
	m_dockOnArrival = false;
	m_assistMode = ASSIST_APPROACH;
	m_orbitHoldActive = false;
	m_orbitPolarPrecess = false;
	m_orbitTargetRadius = 0.0;
	m_orbitPlaneAngle = 0.0;
	m_surveyOrbitBody = nullptr;
	m_surveyOrbitBodyIndex = 0;
	m_speed = 0.0;
	m_desiredSpeed = 0.0;
	m_throttle = 0.75;
	m_safeDisengageReady = false;
	m_slowDownWarning = false;
	m_ringDropPlanet = nullptr;
	m_ringImmersionPlanet = nullptr;
	m_beltDropId = 0;
	m_beltDropClusterId = 0;
	m_beltDropName.clear();
	m_beltImmersionId = 0;
	m_beltImmersionClusterId = 0;
	m_beltImmersionName.clear();
	m_beltEmergencyId = 0;
	m_beltEmergencyClusterId = 0;
	m_beltEmergencyName.clear();
	m_target = nullptr;
	m_targetIndex = 0;
	m_targetFrame = FrameId::Invalid;
	m_targetOffset = vector3d(0.0);
	m_interdictPeer = nullptr;
	m_interdictRole = INTERDICT_NONE;
	m_interdictPeerIndex = 0;
	m_trailPositions.clear();
	m_entryFlashTimer = 0.0f;
	ResetFuelScoopState();
	m_fsdOffline = false;
	m_heatSpike = 0.0;
	m_statusMessage.clear();
	m_statusMessageTimer = 0.0f;
	m_idleAITimer = 0.0f;
	m_dropDecelTimer = 0.0f;
	m_dropDecelRefVel = vector3d(0.0);
	m_ringEntryGraceTimer = 0.0f;
}

void SupercruiseController::OnEnterHyperspace()
{
	ClearInterdiction();
	ClearSupercruiseLock();
	ResetFuelScoopState();
	m_trailPositions.clear();
	m_entryFlashTimer = 0.0f;
	m_charging = false;
	m_chargeCountdown = 0.0f;
	m_assistActive = false;
	m_dockOnArrival = false;
	m_assistMode = ASSIST_APPROACH;
	m_orbitHoldActive = false;
	m_orbitPolarPrecess = false;
	m_orbitTargetRadius = 0.0;
	m_orbitPlaneAngle = 0.0;
	m_surveyOrbitBody = nullptr;
	m_surveyOrbitBodyIndex = 0;
	m_speed = 0.0;
	m_safeDisengageReady = false;
	m_slowDownWarning = false;
	m_ringDropPlanet = nullptr;
	m_ringImmersionPlanet = nullptr;
	m_beltDropId = 0;
	m_beltDropClusterId = 0;
	m_beltDropName.clear();
	m_beltImmersionId = 0;
	m_beltImmersionClusterId = 0;
	m_beltImmersionName.clear();
	m_beltEmergencyId = 0;
	m_beltEmergencyClusterId = 0;
	m_beltEmergencyName.clear();
	m_idleAITimer = 0.0f;
	m_dropDecelTimer = 0.0f;
	m_dropDecelRefVel = vector3d(0.0);
	m_ringEntryGraceTimer = 0.0f;
}

void SupercruiseController::ResetFuelScoopState()
{
	m_fuelScoopActive = false;
	m_fuelScoopUnscoopable = false;
	m_fuelScoopRate = 0.0;
	m_fuelScoopProximity = 0.0;
	m_fuelScoopAccum = 0.0;
	m_fuelScoopDispatchTimer = 0.0f;
}

double SupercruiseController::GetFuelBurnRateTonsPerHour() const
{
	if (!m_ship || !m_ship->GetShipType())
		return 0.0;
	return ComputeSupercruiseFuelBurnRateTonsPerHour(
		double(m_ship->GetPoweredDrawMW()),
		double(m_ship->GetShipType()->hullMass));
}

void SupercruiseController::UpdateStellarFuelScoop(float timeStep)
{
	if (!m_ship || !IsActive() || !Pi::game || !Pi::game->GetSpace()) {
		ResetFuelScoopState();
		return;
	}

	const int scoopCap = m_ship->Properties().Get("fuel_scoop_cap");
	if (scoopCap <= 0) {
		ResetFuelScoopState();
		return;
	}

	Body *bestStar = nullptr;
	double bestRate = 0.0;
	double bestProx = 0.0;
	bool sawUnscoopable = false;

	for (Body *b : Pi::game->GetSpace()->GetStars()) {
		if (!b)
			continue;
		const SystemBody *sb = b->GetSystemBody();
		if (!sb)
			continue;

		const double starR = std::max(sb->GetRadius(), 1000.0);
		const double exclR = GetExclusionZoneRadius(b);
		const double scoopOuterR = std::max(starR * 2.55, exclR * 2.2);
		const double dist = m_ship->GetPositionRelTo(b).Length();

		if (dist > exclR && dist <= scoopOuterR) {
			if (sb->IsScoopable()) {
				const double span = std::max(1.0, scoopOuterR - exclR);
				const double prox = Clamp((scoopOuterR - dist) / span, 0.0, 1.0);
				const double intensity = 0.12 + 0.88 * prox * prox;
				const double rate = 0.06 * double(scoopCap) * intensity;
				if (rate > bestRate) {
					bestRate = rate;
					bestProx = prox;
					bestStar = b;
				}
			} else {
				sawUnscoopable = true;
			}
		}
	}

	if (!bestStar) {
		m_fuelScoopActive = false;
		m_fuelScoopUnscoopable = sawUnscoopable;
		m_fuelScoopRate = 0.0;
		m_fuelScoopProximity = 0.0;
		m_fuelScoopAccum = 0.0;
		m_fuelScoopDispatchTimer = 0.0f;
		return;
	}

	m_fuelScoopActive = true;
	m_fuelScoopUnscoopable = false;
	m_fuelScoopRate = bestRate;
	m_fuelScoopProximity = bestProx;

	// Gentle thermal rise when skimming deep inside a star's corona
	if (bestProx > 0.45) {
		const double coronaHeat = 0.25 + 0.50 * ((bestProx - 0.45) / 0.55);
		m_heatSpike = std::max(m_heatSpike, coronaHeat);
	}

	m_fuelScoopAccum += bestRate * double(timeStep);
	m_fuelScoopDispatchTimer += timeStep;
	if (m_fuelScoopDispatchTimer >= 0.20f && m_fuelScoopAccum > 0.0) {
		LuaEvent::Queue("onShipScoopFuel", m_ship, bestStar, m_fuelScoopAccum);
		m_fuelScoopAccum = 0.0;
		m_fuelScoopDispatchTimer = 0.0f;
	}
}

void SupercruiseController::ShowStatusMessage(const std::string &msg, float duration)
{
	if (m_ship && !m_ship->IsType(ObjectType::PLAYER))
		return;
	m_statusMessage = msg;
	m_statusMessageTimer = duration;
}

Body *SupercruiseController::GetActiveTarget() const
{
	if (!m_ship)
		return nullptr;

	if (m_assistActive && m_assistMode == ASSIST_ORBIT_SCAN && m_surveyOrbitBody)
		return m_surveyOrbitBody;

	if (m_ship->IsType(ObjectType::PLAYER)) {
		const Player *player = static_cast<const Player *>(m_ship);
		if (Body *nav = player->GetNavTarget())
			return nav;
		if (Body *combat = player->GetCombatTarget())
			return combat;
		return nullptr;
	}

	return m_target;
}

bool SupercruiseController::GetActiveTargetPosRelToShip(vector3d &outPosRelToShip) const
{
	if (!m_ship)
		return false;

	if (Body *target = GetActiveTarget()) {
		outPosRelToShip = target->GetPositionRelTo(m_ship);
		return true;
	}

	if (m_targetFrame.valid()) {
		if (Frame *f = Frame::GetFrame(m_targetFrame)) {
			const vector3d posInShipFrame = f->GetPositionRelTo(m_ship->GetFrame()) + f->GetOrientRelTo(m_ship->GetFrame()) * m_targetOffset;
			outPosRelToShip = posInShipFrame - m_ship->GetPosition();
			return true;
		}
	}

	return false;
}

const Body *SupercruiseController::GetTargetObscuredBy(const vector3d &targetPosRelToShip, const Body *targetBody) const
{
	if (!m_ship || !Pi::game || !Pi::game->GetSpace())
		return nullptr;

	const double dist = targetPosRelToShip.Length();
	if (dist < 1000.0)
		return nullptr;

	const vector3d dir = targetPosRelToShip / dist;
	const Body *closestBlocker = nullptr;
	double closestProj = std::numeric_limits<double>::max();

	for (Body *b : Pi::game->GetSpace()->GetTerrainBodies()) {
		if (!b || b == m_ship || b == targetBody)
			continue;

		const double exclR = GetExclusionZoneRadius(b);
		if (exclR <= 0.0)
			continue;

		const vector3d toBody = b->GetPositionRelTo(m_ship);
		const double proj = toBody.Dot(dir);

		// Body center must be in front of the ship and before the destination
		if (proj <= 0.0 || proj >= dist)
			continue;

		// Check if target is located on or in the immediate vicinity of body b
		const vector3d toTargetFromBody = targetPosRelToShip - toBody;
		const double targetRadiusOnBody = toTargetFromBody.Length();
		const bool targetIsOnBody = targetRadiusOnBody <= (exclR * 1.25);
		// If target is attached to body b (e.g. surface starport), the occlusion boundary is the physical horizon beneath the starport.
		// If b is an intervening body, keep a generous clearance buffer to avoid gravity well lock.
		const double clearR = targetIsOnBody ? (std::min(exclR, targetRadiusOnBody) * 0.998) : std::max(exclR * 1.12, exclR + 50000.0);

		const double perpDistSq = toBody.LengthSqr() - proj * proj;
		if (perpDistSq < clearR * clearR && proj < closestProj) {
			closestProj = proj;
			closestBlocker = b;
		}
	}

	return closestBlocker;
}

bool SupercruiseController::IsTargetOccluded(Body **outBlocker) const
{
	if (outBlocker)
		*outBlocker = nullptr;

	vector3d relToTarget;
	if (!GetActiveTargetPosRelToShip(relToTarget))
		return false;

	const Body *blocker = GetTargetObscuredBy(relToTarget, GetActiveTarget());
	if (blocker) {
		if (outBlocker)
			*outBlocker = const_cast<Body *>(blocker);
		return true;
	}
	return false;
}

void SupercruiseController::ComputeAISteering(const vector3d &targetPosRelToShip, const Body *targetBody, vector3d &outAngInput, double &outThrottle, vector3d *outDesiredDir) const
{
	outAngInput = vector3d(0.0);
	outThrottle = 0.75;
	if (!m_ship)
		return;

	const double dist = targetPosRelToShip.Length();
	vector3d desiredDir = targetPosRelToShip.NormalizedSafe();
	if (targetBody && targetBody->IsType(ObjectType::BELTCLUSTER) && dist < 5.0 * LIGHT_SPEED) {
		const vector3d targetVel = targetBody->GetVelocityRelTo(m_ship->GetFrame());
		if (targetVel.LengthSqr() > 100.0) {
			const double tLead = Clamp(dist / std::max(m_speed, MIN_SPEED), 0.0, 10.0);
			desiredDir = (targetPosRelToShip + targetVel * tLead).NormalizedSafe();
		}
	}
	if (desiredDir.LengthSqr() < 0.1)
		desiredDir = -m_ship->GetOrient().VectorZ();

	bool isOccluded = false;
	const int assistLevel = GetAssistLevel();
	const bool isPlayer = m_ship->IsType(ObjectType::PLAYER);
	const bool useSmartPathing = !isPlayer || (m_assistActive && assistLevel >= 2);
	const bool isOrbitMode = m_assistActive && ((m_assistMode == ASSIST_ORBIT_SCAN && m_surveyOrbitBody) || (assistLevel >= 2 && targetBody && targetBody->IsType(ObjectType::TERRAINBODY) && !m_dockOnArrival));

	// 1. Planetary occlusion avoidance: when destination is obscured behind a planetary or stellar body,
	// orbit tangentially along the great circle until line-of-sight clears the horizon limb.
	if (const Body *blocker = GetTargetObscuredBy(targetPosRelToShip, targetBody)) {
		isOccluded = true;
		const double exclR = GetExclusionZoneRadius(blocker);
		const double clearR = std::max(exclR * 1.12, exclR + 50000.0);
		const vector3d toBody = blocker->GetPositionRelTo(m_ship);
		const double bodyDist = toBody.Length();

		if (bodyDist > 1.0) {
			// Radial unit vector from body center to ship
			const vector3d uBS = -toBody / bodyDist;
			// Vector from body center to target
			const vector3d toTargetFromBlocker = targetPosRelToShip - toBody;
			const vector3d uBT = toTargetFromBlocker.NormalizedSafe();

			// Project target direction onto the plane perpendicular to ship radius (great circle tangent)
			vector3d tangentRaw = uBT - uBS * uBT.Dot(uBS);
			if (tangentRaw.LengthSqr() < 1e-4) {
				const vector3d fwd = -m_ship->GetOrient().VectorZ();
				tangentRaw = fwd - uBS * fwd.Dot(uBS);
				if (tangentRaw.LengthSqr() < 1e-4)
					tangentRaw = MathUtil::OrthogonalDirection(uBS);
			}
			const vector3d tangentDir = tangentRaw.NormalizedSafe();

			if (bodyDist > clearR * 1.5) {
				// Far from body: aim at the horizon limb tangent point on the side of the target
				const vector3d limbPoint = toBody + tangentDir * clearR;
				desiredDir = limbPoint.NormalizedSafe();
			} else {
				// In orbital cruise around the body: orbit tangentially at safe clearance altitude
				const double altDeficit = clearR - bodyDist;
				double radialBias = 0.0;
				if (altDeficit > 0.0) {
					radialBias = std::min(0.65, altDeficit / 20000.0);
				} else {
					radialBias = Clamp((clearR - bodyDist) / clearR, -0.15, 0.15);
				}
				desiredDir = (tangentDir * (1.0 - std::fabs(radialBias)) + uBS * radialBias).NormalizedSafe();
			}
		}
	} else if (Pi::game && Pi::game->GetSpace()) {
		// 1b. Smart prograde gravity-well departure (Autopilot Mk 3+ / AI):
		// When deep inside a nearby non-target body's gravity well, arc prograde along its horizon tangent
		// + radial climb instead of cutting straight across the deep gravity well.
		if (useSmartPathing) {
			const Body *localGravBody = nullptr;
			double bestRatio = 4.5;
			for (Body *b : Pi::game->GetSpace()->GetTerrainBodies()) {
				if (!b || b == targetBody)
					continue;
				const double exclR = GetExclusionZoneRadius(b);
				if (exclR <= 0.0)
					continue;
				const double bodyDist = b->GetPositionRelTo(m_ship).Length();
				if (bodyDist >= dist || bodyDist >= exclR * 4.5)
					continue;
				if (targetBody && targetBody->GetPositionRelTo(b).Length() <= exclR * 1.65 + SAFE_DISENGAGE_DIST)
					continue;
				const double ratio = bodyDist / exclR;
				if (ratio < bestRatio) {
					bestRatio = ratio;
					localGravBody = b;
				}
			}

			if (localGravBody) {
				const vector3d toLocal = localGravBody->GetPositionRelTo(m_ship);
				const double localDist = toLocal.Length();
				if (localDist > 1.0) {
					const vector3d uBS = -toLocal / localDist;
					const double inwardDot = (-uBS).Dot(desiredDir);
					if (inwardDot > -0.15) {
						vector3d tang = desiredDir - uBS * desiredDir.Dot(uBS);
						if (tang.LengthSqr() < 1e-4) {
							const vector3d fwd = -m_ship->GetOrient().VectorZ();
							tang = fwd - uBS * fwd.Dot(uBS);
							if (tang.LengthSqr() < 1e-4)
								tang = MathUtil::OrthogonalDirection(uBS);
						}
						tang = tang.Normalized();
						desiredDir = (tang * 0.75 + uBS * 0.65).NormalizedSafe();
					}
				}
			}
		}

		// 2. Obstacle avoidance: steer tangentially around intervening planetary/stellar exclusion zones
		double bestAvoidDist = dist;
		for (Body *b : Pi::game->GetSpace()->GetTerrainBodies()) {
			if (!b)
				continue;
			const double exclR = GetExclusionZoneRadius(b);
			if (exclR <= 0.0)
				continue;

			bool targetOnOrNearBody = (b == targetBody);
			if (!targetOnOrNearBody && targetBody) {
				const double targetDistFromB = targetBody->GetPositionRelTo(b).Length();
				if (targetDistFromB <= exclR * 1.65 + SAFE_DISENGAGE_DIST) {
					targetOnOrNearBody = true;
				}
			}

			// Keep a tighter buffer when approaching the target body (or a station on/orbiting it) vs an intervening body
			double margin = (b == targetBody) ? (exclR + std::min(200000.0, SAFE_DISENGAGE_DIST * 0.25)) : (targetOnOrNearBody ? (exclR + 15000.0) : (exclR * 1.35 + 80000.0));
			if (!m_ship->IsType(ObjectType::PLAYER) && Pi::game && Pi::game->GetTimeStep() > 0.05f && b != targetBody) {
				margin += std::min(exclR * 0.5, m_speed * double(Pi::game->GetTimeStep()) * 0.15);
			}
			const vector3d toBody = b->GetPositionRelTo(m_ship);
			const double bodyDist = toBody.Length();
			if (bodyDist < 1.0)
				continue;

			// If already inside the safety buffer and moving inward, steer radially outward
			if (bodyDist < margin && toBody.Dot(desiredDir) > 0.0) {
				const vector3d radialOut = -toBody / bodyDist;
				const vector3d tangent = (desiredDir - radialOut * desiredDir.Dot(radialOut)).NormalizedSafe();
				desiredDir = (tangent.LengthSqr() > 0.1) ? (radialOut * 0.65 + tangent * 0.75).NormalizedSafe() : radialOut;
				bestAvoidDist = std::min(bestAvoidDist, bodyDist);
				continue;
			}

			if (b == targetBody)
				continue;

			// Occlusion behind a host planet is already handled in branch 1 (GetTargetObscuredBy),
			// so do not deflect away from a surface or low-orbit target unless the path actually pierces the exclusion zone.
			if (targetOnOrNearBody && b != targetBody && bodyDist >= margin) {
				const double proj = toBody.Dot(desiredDir);
				if (proj > 0.0 && proj < dist) {
					const vector3d closestOffset = desiredDir * proj - toBody;
					const double perpDist = closestOffset.Length();
					const double innerSafe = exclR + 12000.0;
					if (perpDist < innerSafe) {
						vector3d escapeDir = (perpDist > 1.0) ? (closestOffset / perpDist) : MathUtil::OrthogonalDirection(toBody).Normalized();
						desiredDir = (toBody + escapeDir * innerSafe).NormalizedSafe();
						bestAvoidDist = bodyDist;
					}
				}
				continue;
			}

			if (bodyDist >= bestAvoidDist && b != targetBody)
				continue;

			const double proj = toBody.Dot(desiredDir);
			if (proj <= 0.0 || proj >= dist)
				continue;

			const vector3d closestOffset = desiredDir * proj - toBody;
			const double perpDist = closestOffset.Length();
			if (perpDist < margin) {
				vector3d escapeDir = (perpDist > 1.0) ? (closestOffset / perpDist) : MathUtil::OrthogonalDirection(toBody).Normalized();
				const vector3d tangentPoint = toBody + escapeDir * margin;
				desiredDir = tangentPoint.NormalizedSafe();
				bestAvoidDist = bodyDist;
			}
		}
	}

	// 3. Planetary Orbit Insertion & Hold (Autopilot Mk 3 / Mk 4) or Mk 2 proximity safety deflection
	if (!isOccluded && isOrbitMode) {
		const Body *orbitBody = (m_assistMode == ASSIST_ORBIT_SCAN && m_surveyOrbitBody) ? m_surveyOrbitBody : targetBody;
		if (orbitBody && orbitBody->IsType(ObjectType::TERRAINBODY)) {
			const vector3d toOrbitBody = orbitBody->GetPositionRelTo(m_ship);
			const double orbitDist = toOrbitBody.Length();
			const double exclR = GetExclusionZoneRadius(orbitBody);
			const double orbitR = GetActiveOrbitRadius(orbitBody);
			const vector3d uBS = (-toOrbitBody).NormalizedSafe();

			vector3d tangentDir;
			if (m_assistMode == ASSIST_ORBIT_SCAN && m_orbitPolarPrecess) {
				const matrix3x3d bodyOrient = orbitBody->GetOrientRelTo(m_ship->GetFrame());
				vector3d spinAxis = bodyOrient.VectorY().NormalizedSafe();
				if (spinAxis.LengthSqr() < 0.1)
					spinAxis = vector3d(0.0, 1.0, 0.0);
				vector3d eqA = bodyOrient.VectorX().NormalizedSafe();
				if (eqA.LengthSqr() < 0.1 || std::fabs(eqA.Dot(spinAxis)) > 0.9)
					eqA = MathUtil::OrthogonalDirection(spinAxis).Normalized();
				const vector3d eqB = spinAxis.Cross(eqA).Normalized();
				const vector3d planeNormal = (eqA * std::cos(m_orbitPlaneAngle) + eqB * std::sin(m_orbitPlaneAngle)).Normalized();
				tangentDir = planeNormal.Cross(uBS);
				if (tangentDir.LengthSqr() < 1e-4) {
					const vector3d fwd = -m_ship->GetOrient().VectorZ();
					tangentDir = fwd - uBS * fwd.Dot(uBS);
					if (tangentDir.LengthSqr() < 1e-4)
						tangentDir = MathUtil::OrthogonalDirection(uBS);
				}
				tangentDir = tangentDir.Normalized();
			} else {
				const vector3d fwd = -m_ship->GetOrient().VectorZ();
				tangentDir = fwd - uBS * fwd.Dot(uBS);
				if (tangentDir.LengthSqr() < 1e-4)
					tangentDir = MathUtil::OrthogonalDirection(uBS);
				tangentDir = tangentDir.Normalized();
			}

			if (orbitDist <= orbitR * 2.5) {
				desiredDir = ComputeOrbitSteeringDir(toOrbitBody, tangentDir, orbitR, exclR);
			} else if (orbitDist <= orbitR * 4.5) {
				const vector3d limbDir = ComputeOrbitSteeringDir(toOrbitBody, tangentDir, orbitR, exclR);
				const double blend = Clamp((orbitR * 4.5 - orbitDist) / (orbitR * 2.0), 0.0, 1.0);
				desiredDir = (desiredDir * (1.0 - blend) + limbDir * blend).NormalizedSafe();
			}
		}
	} else if (!isOccluded && isPlayer && m_assistActive && assistLevel == 1 && targetBody && targetBody->IsType(ObjectType::TERRAINBODY)) {
		const double exclR = GetExclusionZoneRadius(targetBody);
		const double effectiveDist = std::max(0.0, dist - exclR);
		if (effectiveDist < 1500000.0 && m_speed > SAFE_DISENGAGE_SPEED * 1.05) {
			const vector3d uBS = (-targetPosRelToShip).NormalizedSafe();
			const vector3d fwd = -m_ship->GetOrient().VectorZ();
			vector3d tangentDir = fwd - uBS * fwd.Dot(uBS);
			if (tangentDir.LengthSqr() < 1e-4)
				tangentDir = MathUtil::OrthogonalDirection(uBS);
			desiredDir = ComputeOrbitSteeringDir(targetPosRelToShip, tangentDir.Normalized(), exclR + 500000.0, exclR);
		}
	}

	// 1c. Planetary ring clearance steering: skim above or climb out of active ring bands
	// when routing to a non-ring target so Autopilot does not dive through the ring drop slab.
	if (useSmartPathing && Pi::game && Pi::game->GetSpace()) {
		const FrameId shipFrameId = m_ship->GetFrame();
		const Frame *shipFrame = Frame::GetFrame(shipFrameId);
		if (shipFrame) {
			for (Body *b : Pi::game->GetSpace()->GetTerrainBodies()) {
				if (!b || !b->IsType(ObjectType::PLANET))
					continue;
				const SystemBody *sb = b->GetSystemBody();
				if (!sb || !sb->HasRings())
					continue;
				Planet *planet = static_cast<Planet *>(b);
				Frame *pf = Frame::GetFrame(planet->GetFrame());
				FrameId orbFrameId = pf ? pf->GetNonRotFrame() : planet->GetFrame();
				if (!orbFrameId.valid() || !Frame::GetFrame(orbFrameId))
					continue;

				const double r = std::max(sb->GetRadius(), 1000.0);
				const RingStyle &rings = sb->GetRings();
				const double innerR = rings.minRadius.ToDouble() * r;
				const double outerR = rings.maxRadius.ToDouble() * r;

				const vector3d relOrb = m_ship->GetPositionRelTo(orbFrameId) - planet->GetPositionRelTo(orbFrameId);
				const matrix3x3d axialRot = matrix3x3d::RotateX(sb->GetAxialTilt());
				const vector3d relRing = axialRot.Transpose() * relOrb;
				const double rXZ = std::hypot(relRing.x, relRing.z);
				if (rXZ < innerR * 0.99 || rXZ > outerR * 1.01 || std::abs(relRing.y) >= RING_ASSIST_CLEAR_Y)
					continue;

				RingBand band;
				if (!rings.TryGetBandAtRadius(rXZ / r, band))
					continue;

				const matrix3x3d shipToOrb = shipFrame->GetOrientRelTo(orbFrameId);
				const vector3d desiredOrb = (shipFrameId != orbFrameId) ? (shipToOrb * desiredDir) : desiredDir;
				const vector3d desiredRing = (axialRot.Transpose() * desiredOrb).NormalizedSafe();
				const double dropSlabY = std::max(band.thickness.ToDouble() * 8.0, RING_DROP_SLAB_MIN_Y);
				const vector3d adjRing = ComputeRingClearanceDir(relRing, desiredRing, dropSlabY);
				const vector3d adjOrb = axialRot * adjRing;
				desiredDir = ((shipFrameId != orbFrameId) ? (shipToOrb.Transpose() * adjOrb) : adjOrb).NormalizedSafe();
				break;
			}

			// Asteroid belt planetoid pocket avoidance: steer tangentially around intervening
			// dense planetoid debris spheres when routing to another destination.
			if (const StarSystem *sys = Pi::game->GetSpace()->GetStarSystem().Get(); sys && sys->HasAsteroidBelts()) {
				const double tNow = Pi::game->GetTime();
				const uint32_t targetClusterId = (targetBody && targetBody->IsType(ObjectType::BELTCLUSTER))
					? static_cast<const BeltClusterBody *>(targetBody)->GetClusterId()
					: 0;
				for (const AsteroidBelt &belt : sys->GetAsteroidBelts()) {
					const FrameId hostFrameId = Pi::game->GetSpace()->ResolveBeltHostFrame(belt);
					if (!hostFrameId.valid() || !Frame::GetFrame(hostFrameId))
						continue;
					const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
					const matrix3x3d shipToHost = shipFrame->GetOrientRelTo(hostFrameId);
					const vector3d shipPosHost = m_ship->GetPositionRelTo(hostFrameId);
					const vector3d desiredHost = ((shipFrameId != hostFrameId) ? (shipToHost * desiredDir) : desiredDir).NormalizedSafe();

					for (const BeltCluster &cl : belt.clusters) {
						if (cl.id == targetClusterId)
							continue;
						const vector3d clPosHost = belt.GetClusterPosInHostFrame(cl, tNow, hostMassKg);
						const vector3d toCl = clPosHost - shipPosHost;
						const double hazardR = std::max(cl.clusterRadiusKm * 1000.0 * 1.05, cl.anchorRadiusM + 2500.0);
						const double clearR = hazardR + 25000.0;
						const double proj = toCl.Dot(desiredHost);
						if (proj <= 0.0 || proj >= dist)
							continue;
						const vector3d closestOffset = desiredHost * proj - toCl;
						const double perpDist = closestOffset.Length();
						if (perpDist < clearR) {
							const vector3d escapeDir = (perpDist > 1.0)
								? (closestOffset / perpDist)
								: MathUtil::OrthogonalDirection(toCl).NormalizedSafe();
							const vector3d adjHost = (toCl + escapeDir * clearR).NormalizedSafe();
							desiredDir = ((shipFrameId != hostFrameId) ? (shipToHost.Transpose() * adjHost) : adjHost).NormalizedSafe();
							break;
						}
					}
				}
			}
		}
	}

	if (outDesiredDir)
		*outDesiredDir = desiredDir;

	// Convert desired world direction to ship-local coordinates (-Z forward, +X right, +Y up)
	const vector3d toLocal = desiredDir * m_ship->GetOrient();
	const double pitchErr = std::atan2(toLocal.y, -toLocal.z);
	const double yawErr = std::atan2(-toLocal.x, -toLocal.z);

	const double pitchCmd = Clamp(pitchErr * 2.5, -1.0, 1.0);
	const double yawCmd = Clamp(yawErr * 2.5, -1.0, 1.0);
	// Roll into large lateral offsets so faster pitch axis handles most of the turn
	const double rollCmd = (std::fabs(yawErr) > 0.18) ? Clamp(-toLocal.x * 1.6, -1.0, 1.0) : 0.0;
	outAngInput = vector3d(pitchCmd, yawCmd, rollCmd);

	if (isOccluded) {
		// When orbiting an occluded body, hold 75% blue zone for maximum steering agility and controlled speed
		outThrottle = 0.75;
		return;
	}

	const bool aligned = (toLocal.z < -0.85);
	if (!aligned) {
		// Blue zone provides 1.25x turn agility
		outThrottle = 0.75;
		return;
	}

	const double exclR = (targetBody && targetBody->IsType(ObjectType::TERRAINBODY)) ? GetExclusionZoneRadius(targetBody) : 0.0;
	const double effectiveDist = std::max(0.0, dist - exclR);
	const double speed = std::max(m_speed, MIN_SPEED);
	const double eta = (speed > 1.0) ? (effectiveDist / speed) : 0.0;
	const double safeDistThreshold = (targetBody && targetBody->IsType(ObjectType::BELTCLUSTER))
		? BELT_CLUSTER_SAFE_DROP_DIST
		: SAFE_DISENGAGE_DIST;
	if (m_slowDownWarning) {
		// When entering a heavy gravity well or approaching safe drop threshold, regulate throttle to 0.55
		// to allow smooth, controlled braking without sudden throttle oscillation
		outThrottle = 0.55;
	} else if (effectiveDist <= safeDistThreshold * 1.6 && speed > SAFE_DISENGAGE_SPEED * 0.90) {
		outThrottle = 0.50;
	} else if (effectiveDist > 30.0 * LIGHT_SPEED && eta > 10.0) {
		outThrottle = 1.0;
	} else {
		outThrottle = 0.75;
	}
}

double SupercruiseController::ComputeRawBodyGravityStrain(const Body *b, double distM)
{
	if (!b)
		return 0.0;
	const SystemBody *sb = b->GetSystemBody();
	if (!sb)
		return 0.0;

	const double r = std::max(sb->GetRadius(), 1000.0);
	const double exclR = GetExclusionZoneRadius(b);
	const double h = std::max(distM - exclR, 1000.0);
	if (sb->GetSuperType() == SystemBody::SUPERTYPE_STAR) {
		const double hLs = h / LIGHT_SPEED;
		const double starMassInSols = Clamp(sb->GetMassInSols().ToDouble(), 0.1, 100.0);
		const double massScale = std::pow(starMassInSols, 0.35);
		const double effectiveH_ls = hLs / massScale;
		const double strainDist = effectiveH_ls / 8.0;
		return 1.0 / (1.0 + std::pow(std::max(0.01, strainDist), 1.35));
	}
	return 1.0 / (1.0 + std::pow(h / (r * 2.0), 1.25));
}

void SupercruiseController::UpdateEnvironmentAndTarget(float timeStep, Body **outHitExclusionBody, bool *outHitRing)
{
	if (outHitExclusionBody)
		*outHitExclusionBody = nullptr;
	if (outHitRing)
		*outHitRing = false;

	m_ringDropPlanet = nullptr;
	m_ringImmersionPlanet = nullptr;
	m_beltDropId = 0;
	m_beltDropClusterId = 0;
	m_beltDropName.clear();
	m_beltImmersionId = 0;
	m_beltImmersionClusterId = 0;
	m_beltImmersionName.clear();
	m_beltEmergencyId = 0;
	m_beltEmergencyClusterId = 0;
	m_beltEmergencyName.clear();

	if (!m_ship || !Pi::game || !Pi::game->GetSpace())
		return;

	double envMax = MAX_SPEED;
	double maxStrain = 0.0;
	Planet *ringReadyPlanet = nullptr;
	Planet *ringImmersionPlanet = nullptr;
	Body *activeTarget = GetActiveTarget();
	const vector3d forwardDir = -m_ship->GetOrient().VectorZ();
	const FrameId shipFrameId = m_ship->GetFrame();
	const Frame *shipFrame = Frame::GetFrame(shipFrameId);

	for (Body *b : Pi::game->GetSpace()->GetTerrainBodies()) {
		if (!b)
			continue;
		const SystemBody *sb = b->GetSystemBody();
		if (!sb)
			continue;

		const double r = std::max(sb->GetRadius(), 1000.0);
		const double maxExclR = GetExclusionZoneRadius(b);
		const vector3d posInBodyFrame = m_ship->GetPositionRelTo(b);
		const double dist = posInBodyFrame.Length();
		double exclR = maxExclR;
		if (maxExclR > 0.0 && dist <= maxExclR * 3.0 + 250000.0 && sb->GetSuperType() == SystemBody::SUPERTYPE_ROCKY_PLANET) {
			const vector3d unitDirInBody = (dist > 1.0) ? (posInBodyFrame / dist) : vector3d(0.0, 1.0, 0.0);
			exclR = GetExclusionZoneRadiusAtDir(b, unitDirInBody);
		}

		const vector3d bodyPos = b->GetPositionRelTo(m_ship->GetFrame());
		const vector3d toBody = bodyPos - m_ship->GetPosition();

		const vector3d toBodyNorm = (toBody.Length() > 1.0) ? toBody.Normalized() : vector3d(0.0);
		const double toBodyDot = forwardDir.Dot(toBodyNorm); // > 0: heading towards body
		const double outboundDot = -toBodyDot;				 // > 0: heading away from body

		// Check exclusion zone impact: a ship in Supercruise can never remain inside a body's exclusion zone
		if (exclR > 0.0 && dist <= exclR) {
			if (outHitExclusionBody && !*outHitExclusionBody) {
				*outHitExclusionBody = b;
			}
		}

		const double h = std::max(dist - exclR, 1000.0);
		const bool isStar = (sb->GetSuperType() == SystemBody::SUPERTYPE_STAR);

		double vBody;
		double strain;

		if (isStar) {
			// In Elite Dangerous, stellar gravity wells are governed by gravitational potential (mass / distance),
			// not bloated by physical hypergiant radii.
			const double hLs = h / LIGHT_SPEED;
			const double starMassInSols = Clamp(sb->GetMassInSols().ToDouble(), 0.1, 100.0);
			const double massScale = std::pow(starMassInSols, 0.35);
			const double effectiveH_ls = hLs / massScale;

			// Exclusion edge to 1.0 ls: 0.02c (~6 Mm/s) -> 0.20c (~60 Mm/s)
			// 1.0 ls to 5.0 ls: 0.20c -> 1.0c
			// 5.0 ls to 50.0 ls: 1.0c -> 25.0c
			// > 50.0 ls: accelerating freely into deep-space FTL
			vBody = ComputeStarGravityWellSpeedLimit(effectiveH_ls);

			const double strainDist = effectiveH_ls / 8.0;
			strain = 1.0 / (1.0 + std::pow(std::max(0.01, strainDist), 1.35));
		} else {
			// Planetary/lunar gravity well: parameterized by planetary radii (hRadii = h / r)
			// Scale envelope speed with body radius relative to Earth so approaching huge gas giants
			// (r = 50,000-80,000 km) takes ~15-20s instead of crawling for minutes, while Earth-sized
			// worlds keep the exact 100 km/s - 800 km/s safe drop envelope.
			const double hRadii = h / r;
			const double rScale = Clamp(std::pow(r / 6371000.0, 0.88), 0.75, 16.0);
			if (hRadii <= 1.0) {
				vBody = (100000.0 + 700000.0 * hRadii) * rScale;
			} else if (hRadii <= 5.0) {
				vBody = (800000.0 + 4000000.0 * (hRadii - 1.0) / 4.0) * rScale;
			} else {
				const double outerH = hRadii - 5.0;
				vBody = 4800000.0 * rScale + LIGHT_SPEED * (0.05 * std::pow(outerH, 1.35) + 0.01 * outerH * outerH) * std::min(rScale, 4.0);
			}

			strain = 1.0 / (1.0 + std::pow(h / (r * 2.0), 1.25));
		}

		// Directional Escape Vector Relief (Elite Dangerous mechanic):
		// When flying radially away from a body (outboundDot > 0), gravity well drag is drastically reduced,
		// allowing the FSD to accelerate smoothly away into FTL.
		if (outboundDot > 0.0) {
			const double boostFactor = 1.0 + 3.0 * outboundDot;
			vBody = std::min(MAX_SPEED, vBody * boostFactor);
			strain *= (1.0 - 0.65 * outboundDot);
		}

		// Planetary Ring Proximity: planar speed regulation & safe/emergency drop-in
		if (sb->HasRings() && b->IsType(ObjectType::PLANET)) {
			Planet *planet = static_cast<Planet *>(b);
			Frame *pf = Frame::GetFrame(planet->GetFrame());
			FrameId orbFrameId = pf ? pf->GetNonRotFrame() : planet->GetFrame();
			if (orbFrameId.valid() && Frame::GetFrame(orbFrameId)) {
				const vector3d relOrb = m_ship->GetPositionRelTo(orbFrameId) - planet->GetPositionRelTo(orbFrameId);
				const matrix3x3d axialRot = matrix3x3d::RotateX(sb->GetAxialTilt());
				const vector3d relRing = axialRot.Transpose() * relOrb;
				const double rXZ = std::hypot(relRing.x, relRing.z);

				const RingStyle &rings = sb->GetRings();
				const double innerR = rings.minRadius.ToDouble() * r;
				const double outerR = rings.maxRadius.ToDouble() * r;
				const bool inRadialEnvelope = (rXZ >= innerR * 0.96 && rXZ <= outerR * 1.04);

				if (inRadialEnvelope) {
					const vector3d fwdOrb = (shipFrame && shipFrameId != orbFrameId) ? (shipFrame->GetOrientRelTo(orbFrameId) * forwardDir) : forwardDir;
					const vector3d fwdRing = (axialRot.Transpose() * fwdOrb).NormalizedSafe();

					RingBand band;
					const bool overActiveBand = (r > 0.0) && rings.TryGetBandAtRadius(rXZ / r, band);
					const double bandHalfThick = overActiveBand ? band.thickness.ToDouble() : rings.thickness.ToDouble();

					const RingProximityResult ringRes = EvaluateRingProximity(
						relRing, fwdRing, m_speed, overActiveBand, bandHalfThick, inRadialEnvelope);

					if (ringRes.inRingDrag) {
						vBody = std::min(vBody, ringRes.maxSpeed);
						strain = std::max(strain, ringRes.strain);
					}
					if (ringRes.safeDisengageReady) {
						ringReadyPlanet = planet;
					}
					if (m_ship->IsType(ObjectType::PLAYER) && m_ringEntryGraceTimer <= 0.0f) {
						if (ringRes.dropTrigger == RING_DROP_SAFE_IMMERSION) {
							ringImmersionPlanet = planet;
						} else if (ringRes.dropTrigger == RING_DROP_EMERGENCY && outHitExclusionBody && !*outHitExclusionBody) {
							*outHitExclusionBody = b;
							if (outHitRing)
								*outHitRing = true;
						}
					}
				}
			}
		}

		vBody = Clamp(vBody, 100000.0, MAX_SPEED);
		envMax = std::min(envMax, vBody);
		maxStrain = std::max(maxStrain, strain);
	}

	m_maxEnvSpeed = envMax;
	m_gravityStrain = Clamp(maxStrain, 0.0, 1.0);

	// Asteroid Belt Proximity: open belt is safe to cross (subtle dust whisper only);
	// dense planetoid debris pockets apply minor gravity strain and safe/emergency drop-in.
	if (Pi::game && Pi::game->GetSpace() && Pi::game->GetSpace()->GetStarSystem()) {
		Space *space = Pi::game->GetSpace();
		const StarSystem *sys = space->GetStarSystem().Get();
		if (sys->HasAsteroidBelts()) {
			const double tNow = Pi::game->GetTime();
			for (const AsteroidBelt &belt : sys->GetAsteroidBelts()) {
				const FrameId hostFrameId = space->ResolveBeltHostFrame(belt);
				if (!hostFrameId.valid() || !Frame::GetFrame(hostFrameId))
					continue;
				const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
				const matrix3x3d plane = belt.GetPlaneOrientationAtTime(tNow, hostMassKg);
				const vector3d shipPosHost = m_ship->GetPositionRelTo(hostFrameId);
				const vector3d posBelt = plane.Transpose() * shipPosHost;
				const double torusDens = AsteroidBeltField::EvaluateTorusDensity(belt, posBelt);
				if (torusDens > 0.01) {
					m_gravityStrain = Clamp(std::max(m_gravityStrain, 0.06 * torusDens), 0.0, 1.0);
				}

				const vector3d fwdHost = ((shipFrame && shipFrameId != hostFrameId)
					? (shipFrame->GetOrientRelTo(hostFrameId) * forwardDir)
					: forwardDir).NormalizedSafe();

				for (const BeltCluster &cl : belt.clusters) {
					const vector3d clPosHost = belt.GetClusterPosInHostFrame(cl, tNow, hostMassKg);
					const vector3d relFromCl = shipPosHost - clPosHost;
					const RingProximityResult clRes = EvaluateBeltClusterProximity(
						relFromCl, fwdHost, m_speed, cl.anchorRadiusM, cl.clusterRadiusKm * 1000.0);

					if (clRes.inRingDrag) {
						m_maxEnvSpeed = std::min(m_maxEnvSpeed, Clamp(clRes.maxSpeed, 100000.0, MAX_SPEED));
						m_gravityStrain = Clamp(std::max(m_gravityStrain, clRes.strain), 0.0, 1.0);
					}
					if (clRes.safeDisengageReady && m_beltDropId == 0) {
						m_beltDropId = belt.id;
						m_beltDropClusterId = cl.id;
						m_beltDropName = cl.name;
					}
					if (m_ship->IsType(ObjectType::PLAYER) && m_ringEntryGraceTimer <= 0.0f) {
						if (clRes.dropTrigger == RING_DROP_EMERGENCY && m_beltEmergencyId == 0) {
							m_beltEmergencyId = belt.id;
							m_beltEmergencyClusterId = cl.id;
							m_beltEmergencyName = cl.name;
						} else if (clRes.dropTrigger == RING_DROP_SAFE_IMMERSION && m_beltImmersionId == 0) {
							m_beltImmersionId = belt.id;
							m_beltImmersionClusterId = cl.id;
							m_beltImmersionName = cl.name;
						}
					}
				}
			}
		}
	}

	m_ringDropPlanet = ringReadyPlanet;
	m_ringImmersionPlanet = ringImmersionPlanet;

	// Target telemetry
	vector3d relToTarget;
	const bool targetIsSCShip = activeTarget && activeTarget->IsType(ObjectType::SHIP) &&
		static_cast<const Ship *>(activeTarget)->GetFlightState() == Ship::SUPERCRUISE;

	if (GetActiveTargetPosRelToShip(relToTarget)) {
		m_targetDistance = relToTarget.Length();
		double targetExclR = 0.0;
		if (activeTarget && activeTarget->IsType(ObjectType::TERRAINBODY)) {
			const double maxTargetExclR = GetExclusionZoneRadius(activeTarget);
			targetExclR = (m_targetDistance <= maxTargetExclR * 3.0 + 250000.0) ? GetExclusionZoneRadiusAtDir(activeTarget, m_ship->GetPositionRelTo(activeTarget).NormalizedSafe()) : maxTargetExclR;
		}
		const double effectiveDist = std::max(0.0, m_targetDistance - targetExclR);
		m_targetETA = (m_speed > 1.0) ? (effectiveDist / m_speed) : 0.0;

		const bool isOccluded = (GetTargetObscuredBy(relToTarget, activeTarget) != nullptr);
		const double safeDistThreshold = (activeTarget && activeTarget->IsType(ObjectType::BELTCLUSTER))
			? BELT_CLUSTER_SAFE_DROP_DIST
			: SAFE_DISENGAGE_DIST;
		m_safeDisengageReady = !targetIsSCShip && !isOccluded && (effectiveDist <= safeDistThreshold) && (m_speed <= SAFE_DISENGAGE_SPEED);

		// Overshoot ("Loop of Shame") warning when ETA drops below 5.2s outside safe drop range,
		// or when entering a heavy gravity well at excessive speed (Elite Dangerous SLOW DOWN indicator)
		const double closingDot = forwardDir.Dot(relToTarget.NormalizedSafe());
		const bool targetOvershoot = !targetIsSCShip && (closingDot > 0.5) &&
			(effectiveDist > safeDistThreshold) &&
			(m_speed > SAFE_DISENGAGE_SPEED) &&
			(m_targetETA > 0.0 && m_targetETA < 5.3);
		const bool gravityWellSlowDown = (m_gravityStrain > 0.25) && (m_speed > m_maxEnvSpeed * 1.08);
		m_slowDownWarning = targetOvershoot || gravityWellSlowDown;
	} else {
		m_targetDistance = 0.0;
		m_targetETA = 0.0;
		m_safeDisengageReady = false;
		m_slowDownWarning = (m_gravityStrain > 0.25) && (m_speed > m_maxEnvSpeed * 1.08);
		bool keepAssistForHyperspace = m_ship && m_ship->IsHyperspaceActive();
		if (!keepAssistForHyperspace && m_ship && m_ship->IsType(ObjectType::PLAYER) && Pi::game && Pi::game->GetSectorView() && Pi::game->GetSpace() && Pi::game->GetSpace()->GetStarSystem()) {
			const SystemPath hTarget = Pi::game->GetSectorView()->GetHyperspaceTarget();
			keepAssistForHyperspace = hTarget.HasValidSystem() && !hTarget.IsSameSystem(Pi::game->GetSpace()->GetStarSystem()->GetPath());
		}
		if (m_assistActive && !keepAssistForHyperspace) {
			SetAssistActive(false, false);
		}
	}
	if (m_ringDropPlanet && m_ship->IsType(ObjectType::PLAYER) && !m_assistActive &&
		(!activeTarget || activeTarget == m_ringDropPlanet)) {
		m_safeDisengageReady = true;
	}
	if (m_beltDropId != 0 && m_ship->IsType(ObjectType::PLAYER) && !m_assistActive &&
		(!activeTarget || activeTarget->IsType(ObjectType::BELTCLUSTER))) {
		m_safeDisengageReady = true;
	}
}

void SupercruiseController::StaticUpdate(float timeStep)
{
	if (m_statusMessageTimer > 0.0f) {
		m_statusMessageTimer = std::max(0.0f, m_statusMessageTimer - timeStep);
		if (m_statusMessageTimer == 0.0f)
			m_statusMessage.clear();
	}

	if (m_cooldown > 0.0f) {
		m_cooldown = std::max(0.0f, m_cooldown - timeStep);
	}

	if (m_nullifierCooldown > 0.0f) {
		m_nullifierCooldown = std::max(0.0f, m_nullifierCooldown - timeStep);
	}

	if (m_heatSpike > 0.0) {
		m_heatSpike = std::max(0.0, m_heatSpike - double(timeStep) * 0.045);
	}

	if (m_entryFlashTimer > 0.0f) {
		m_entryFlashTimer = std::max(0.0f, m_entryFlashTimer - timeStep);
	}

	if (m_lockedShip) {
		const Space *space = Pi::game ? Pi::game->GetSpace() : nullptr;
		const bool keepLock = Visibility::EvaluateLockPersistence(
			!m_lockedShip->IsDead(),
			m_lockedShip->IsInSpace(),
			m_lockedShip->IsDocked(),
			m_ship && m_ship->IsDocked(),
			Visibility::IsOccludedInSpace(space, m_ship, m_lockedShip));
		if (!keepLock)
			ClearSupercruiseLock();
	}

	if (m_ship && m_ship->IsType(ObjectType::PLAYER)) {
		ClearStaleSupercruiseTarget();
	}

	if (m_charging) {
		std::string reason;
		if (m_ship->GetFuel() <= 0.0) {
			AbortCharge("FSD ABORTED: FUEL EXHAUSTED");
			return;
		}
		if (m_ship->GetFlightState() != Ship::FLYING) {
			AbortCharge("FSD CHARGE ABORTED");
			return;
		}
		if (m_ship->GetWheelState() > 0.0f || m_ship->GetWheelTransition() != 0) {
			AbortCharge("FSD ABORTED: LANDING GEAR DEPLOYED");
			return;
		}
		if (IsMassLocked(&reason)) {
			AbortCharge("FSD ABORTED: " + reason);
			return;
		}
		if (m_ship->GetVelocity().Length() < MIN_ENGAGE_SPEED) {
			char buf[128];
			snprintf(buf, sizeof(buf), "FSD ABORTED: TOO SLOW — ACCELERATE TO %.0f m/s", MIN_ENGAGE_SPEED);
			AbortCharge(buf);
			return;
		}

		const double massLock = GetShipMassLockFactor();
		m_chargeCountdown -= timeStep / float(massLock);
		if (m_chargeCountdown <= 0.0f) {
			EnterSupercruise();
		}
		return;
	}

	if (!IsActive()) {
		if (m_fuelScoopActive || m_fuelScoopUnscoopable)
			ResetFuelScoopState();

		if (m_dropDecelTimer > 0.0f && m_ship) {
			bool cancelDecel = (m_ship->GetFlightState() != Ship::FLYING) || m_ship->AIIsActive();
			if (!cancelDecel && m_ship->IsType(ObjectType::PLAYER)) {
				if (PlayerShipController *psc = static_cast<Player *>(m_ship)->GetPlayerController()) {
					if (psc->GetFlightControlState() != CONTROL_FIXSPEED ||
						std::fabs(psc->GetCruiseSpeed()) > 1.0 ||
						psc->HasManualLinearInput()) {
						cancelDecel = true;
					}
				}
			}
			if (cancelDecel) {
				m_dropDecelTimer = 0.0f;
				m_dropDecelRefVel = vector3d(0.0);
			} else {
				const double decay = std::exp(-2.6 * double(timeStep));
				const vector3d relVel = m_ship->GetVelocity() - m_dropDecelRefVel;
				const vector3d dampedRel = relVel * decay;
				m_ship->SetVelocity(m_dropDecelRefVel + dampedRel);
				m_dropDecelTimer = std::max(0.0f, m_dropDecelTimer - timeStep);
				if (dampedRel.LengthSqr() < 4.0) {
					m_dropDecelTimer = 0.0f;
				}
			}
		}
		return;
	}

	if (m_ringEntryGraceTimer > 0.0f) {
		m_ringEntryGraceTimer = std::max(0.0f, m_ringEntryGraceTimer - timeStep);
	}

	Body *hitExclBody = nullptr;
	bool hitRing = false;
	UpdateEnvironmentAndTarget(timeStep, &hitExclBody, &hitRing);

	if (hitExclBody) {
		if (!m_ship->IsType(ObjectType::PLAYER) && timeStep > 0.25f) {
			Body *activeTarget = GetActiveTarget();
			bool isTargetOrHost = (activeTarget == hitExclBody);
			if (!isTargetOrHost && activeTarget && activeTarget->IsType(ObjectType::SPACESTATION)) {
				if (Frame *tf = Frame::GetFrame(activeTarget->GetFrame())) {
					isTargetOrHost = (tf->GetBody() == hitExclBody);
				}
			}
			if (isTargetOrHost) {
				SafeDisengage();
				return;
			}
			const double safeR = std::max(GetExclusionZoneRadius(hitExclBody) * 1.12, hitExclBody->GetPhysRadius() * 1.15);
			const vector3d bodyPos = hitExclBody->GetPositionRelTo(m_ship->GetFrame());
			const vector3d away = (m_ship->GetPosition() - bodyPos).NormalizedSafe();
			const vector3d safeDir = (away.LengthSqr() > 0.25) ? away : MathUtil::OrthogonalDirection(-m_ship->GetOrient().VectorZ()).NormalizedSafe();
			m_ship->SetPosition(bodyPos + safeDir * safeR);
			m_ship->SnapInterpTransform();
		} else {
			EmergencyDrop(hitRing
					? ("EMERGENCY DROP — RING IMPACT (" + hitExclBody->GetLabel() + ")")
					: ("EMERGENCY DROP — TOO CLOSE TO " + hitExclBody->GetLabel()));
			return;
		}
	}

	if (m_ringImmersionPlanet) {
		Planet *immPlanet = m_ringImmersionPlanet;
		DropIntoRing(immPlanet, "RING IMMERSION — DROPPED INTO " + immPlanet->GetLabel() + " RINGS");
		return;
	}

	if (m_beltEmergencyId != 0) {
		const uint32_t beltId = m_beltEmergencyId;
		const uint32_t clId = m_beltEmergencyClusterId;
		const std::string clName = m_beltEmergencyName;
		DropIntoBeltCluster(beltId, clId, "EMERGENCY DROP — ASTEROID CLUSTER IMPACT (" + clName + ")", true);
		return;
	}

	if (m_beltImmersionId != 0) {
		const uint32_t beltId = m_beltImmersionId;
		const uint32_t clId = m_beltImmersionClusterId;
		const std::string clName = m_beltImmersionName;
		DropIntoBeltCluster(beltId, clId, "BELT IMMERSION — DROPPED INTO " + clName, false);
		return;
	}

	UpdateStellarFuelScoop(timeStep);

	const double burnTonsPerHour = GetFuelBurnRateTonsPerHour();
	if (burnTonsPerHour > 0.0 && timeStep > 0.0f) {
		const double tonsUsed = (burnTonsPerHour / 3600.0) * double(timeStep);
		m_ship->ConsumeFuelTons(tonsUsed);
		if (m_ship->GetFuel() <= 0.0) {
			EmergencyDrop("FSD SHUTDOWN — FUEL EXHAUSTED");
			return;
		}
	}

	if (m_interdictRole != INTERDICT_NONE) {
		m_assistActive = false;
		m_dockOnArrival = false;
	}

	// Supercruise Assist (Autopilot Mk 2 / Mk 3 / Mk 4) management
	const int assistLevel = GetAssistLevel();
	Body *activeTarget = GetActiveTarget();
	const bool orbitTargetMode = m_assistActive && ((m_assistMode == ASSIST_ORBIT_SCAN && m_surveyOrbitBody) || (assistLevel >= 2 && activeTarget && activeTarget->IsType(ObjectType::TERRAINBODY) && !m_dockOnArrival));
	Body *orbitBody = orbitTargetMode ? ((m_assistMode == ASSIST_ORBIT_SCAN && m_surveyOrbitBody) ? m_surveyOrbitBody : activeTarget) : nullptr;
	const double activeOrbitR = orbitBody ? GetActiveOrbitRadius(orbitBody) : 0.0;

	if (m_assistActive) {
		if (!HasAssistModule() || (m_assistMode == ASSIST_ORBIT_SCAN && assistLevel < 3)) {
			SetAssistActive(false, false);
		} else if (orbitTargetMode && orbitBody) {
			const double orbitDist = (orbitBody == activeTarget) ? m_targetDistance : orbitBody->GetPositionRelTo(m_ship).Length();
			m_orbitHoldActive = (orbitDist <= activeOrbitR * 1.45);
			if (m_orbitHoldActive && m_orbitPolarPrecess) {
				m_orbitPlaneAngle += double(timeStep) * 0.045;
			}
		} else {
			m_orbitHoldActive = false;
			if (m_safeDisengageReady) {
				bool alignedForDrop = true;
				if (activeTarget && activeTarget->IsType(ObjectType::SPACESTATION)) {
					vector3d targetRel;
					if (GetActiveTargetPosRelToShip(targetRel)) {
						alignedForDrop = IsAlignedForStationSupercruiseDrop(
							-m_ship->GetOrient().VectorZ(), targetRel, m_targetDistance);
					}
				}
				if (alignedForDrop) {
					SafeDisengage();
					return;
				}
			}
		}
	} else {
		m_orbitHoldActive = false;
	}

	// Compute desired speed from throttle and environment cap
	double targetCapSpeed = m_maxEnvSpeed;
	vector3d targetRel;
	const bool hasTarget = GetActiveTargetPosRelToShip(targetRel);
	const bool targetIsSCShip = activeTarget && activeTarget->IsType(ObjectType::SHIP) &&
		static_cast<const Ship *>(activeTarget)->GetFlightState() == Ship::SUPERCRUISE;

	double targetExclR = 0.0;
	if (hasTarget && !targetIsSCShip && activeTarget && activeTarget->IsType(ObjectType::TERRAINBODY)) {
		const double maxTargetExclR = GetExclusionZoneRadius(activeTarget);
		targetExclR = (m_targetDistance <= maxTargetExclR * 3.0 + 250000.0) ? GetExclusionZoneRadiusAtDir(activeTarget, m_ship->GetPositionRelTo(activeTarget).NormalizedSafe()) : maxTargetExclR;
	}
	const double effectiveDist = std::max(0.0, m_targetDistance - targetExclR);
	const double approachDist = (orbitTargetMode && activeOrbitR > targetExclR) ? std::max(0.0, effectiveDist - (activeOrbitR - targetExclR)) : effectiveDist;

	double approachFloorSpeed = MIN_SPEED;
	if (hasTarget && activeTarget && activeTarget->IsType(ObjectType::BELTCLUSTER) && effectiveDist > 20000.0) {
		const double targetOrbSpeed = activeTarget->GetVelocityRelTo(m_ship->GetFrame()).Length();
		approachFloorSpeed = Clamp(std::max(MIN_SPEED, targetOrbSpeed * 1.45 + 25000.0), MIN_SPEED, SAFE_DISENGAGE_SPEED * 0.85);
	}

	if (m_assistActive) {
		if (m_orbitHoldActive && orbitBody) {
			m_throttle = 0.75;
			const double minOrbitSpeed = MIN_SPEED * (m_orbitPolarPrecess ? 4.0 : 2.0);
			const double desiredOrbitSpeed = std::max(minOrbitSpeed, activeOrbitR * (m_orbitPolarPrecess ? 0.16 : 0.10));
			const double maxAngularOrbitSpeed = std::max(MIN_SPEED, activeOrbitR * 0.22);
			const double envShare = m_maxEnvSpeed * (m_orbitPolarPrecess ? 0.85 : 0.65);
			const double orbitSpeedCap = std::min({ maxAngularOrbitSpeed, envShare, desiredOrbitSpeed });
			targetCapSpeed = std::min(targetCapSpeed, orbitSpeedCap / 0.75);
		} else {
			const double closingDot = hasTarget ? (-m_ship->GetOrient().VectorZ()).Dot(targetRel.NormalizedSafe()) : 1.0;
			m_throttle = ComputeAssistApproachThrottle(
				approachDist, m_speed, m_maxEnvSpeed, closingDot, m_slowDownWarning, orbitTargetMode, assistLevel);
			if (assistLevel >= 2 && hasTarget && !targetIsSCShip) {
				const double brakeSpeed = std::max(approachFloorSpeed, approachDist / 6.5);
				if (m_speed > brakeSpeed * 1.02 || m_slowDownWarning) {
					targetCapSpeed = std::min(targetCapSpeed, brakeSpeed);
				}
			}
		}
	}

	const bool inBlueZone = (m_throttle >= 0.65 && m_throttle <= 0.80);

	// The 6-Second Rule: when approaching a stationary/sublight target, regulate the speed envelope
	// along v = d / 6.0 so ETA holds steady at 0:06 all the way down to Safe Disengage.
	if (hasTarget && !targetIsSCShip && effectiveDist < std::max(500.0 * LIGHT_SPEED, m_speed * 20.0) && !m_orbitHoldActive) {

		const Body *blocker = GetTargetObscuredBy(targetRel, activeTarget);
		const bool isOccluded = (blocker != nullptr);
		double sixSecondDist = approachDist;
		if (isOccluded && blocker) {
			// When orbiting an intervening or host planet to reach a surface starport or occluded station,
			// maintain controlled orbital cruise speed proportional to remaining arc distance so the ship
			// never overshoots at high speed upon cresting the horizon.
			const double exclR = GetExclusionZoneRadius(blocker);
			sixSecondDist = std::max(approachDist, exclR * 0.45);
		}

		if (inBlueZone || (m_assistActive && m_throttle < 0.85)) {
			const double sixSecondSpeed = std::max(approachFloorSpeed, sixSecondDist / 6.0);
			targetCapSpeed = std::min(targetCapSpeed, sixSecondSpeed / 0.75);
		} else if (m_throttle < 0.65 && m_throttle > 0.001) {
			const double subBlueSpeed = std::max(approachFloorSpeed, (sixSecondDist / 6.0) * (m_throttle / 0.75));
			targetCapSpeed = std::min(targetCapSpeed, subBlueSpeed / m_throttle);
		}

		// Anti-Loop-of-Shame misalignment speed regulation for AI / Assist:
		// ensure turn radius (v / omega) stays strictly inside 0.3 * effectiveDist when misaligned with a close target
		if ((!m_ship->IsType(ObjectType::PLAYER) || m_assistActive) && !isOccluded && approachDist < 25.0 * LIGHT_SPEED) {
			const vector3d forwardDir = -m_ship->GetOrient().VectorZ();
			const double closingDot = forwardDir.Dot(targetRel.NormalizedSafe());
			if (closingDot < 0.82) {
				const double turnSpeedCap = std::max(MIN_SPEED, approachDist * (closingDot > 0.25 ? 0.14 : 0.08));
				targetCapSpeed = std::min(targetCapSpeed, turnSpeedCap / std::max(0.25, m_throttle));
			}
		}
	} else if (hasTarget && targetIsSCShip && !m_ship->IsType(ObjectType::PLAYER)) {
		// AI pursuing another Supercruise ship: match speed, follow distance, and approach path
		// so pursuers smoothly settle behind both FTL and sub-1c locked targets for interdiction
		const Ship *targetShip = static_cast<const Ship *>(activeTarget);
		const double targetSpeed = (targetShip && targetShip->GetSupercruise()) ? targetShip->GetSupercruise()->GetSpeed() : MIN_SPEED;
		const vector3d forwardDir = -m_ship->GetOrient().VectorZ();
		const vector3d toTargetDir = targetRel.NormalizedSafe();
		const double closingDot = forwardDir.Dot(toTargetDir);
		const double behindDot = (-targetShip->GetOrient().VectorZ()).Dot(toTargetDir);
		const double followGap = std::min(std::max(SAFE_DISENGAGE_DIST * 0.5, targetSpeed * 1.8), 10.0 * LIGHT_SPEED);
		double desiredPursuitSpeed;
		if (closingDot > 0.55) {
			if (m_targetDistance <= 25.0 * LIGHT_SPEED && behindDot > 0.45) {
				const double closure = std::max(0.0, (m_targetDistance - followGap) / 6.0);
				desiredPursuitSpeed = std::max(MIN_SPEED, std::min(targetSpeed * 1.28 + 50000.0, targetSpeed + closure));
			} else {
				desiredPursuitSpeed = std::max(MIN_SPEED, targetSpeed + m_targetDistance / 6.0);
			}
		} else {
			desiredPursuitSpeed = std::max(MIN_SPEED, std::min(targetSpeed * 0.90, m_targetDistance / 8.0));
		}
		targetCapSpeed = std::min(targetCapSpeed, desiredPursuitSpeed / std::max(0.25, m_throttle));
	}

	if (m_throttle <= 0.001) {
		m_desiredSpeed = MIN_SPEED;
	} else {
		m_desiredSpeed = std::max(MIN_SPEED, m_throttle * targetCapSpeed);
	}
	if (m_speedCap > 0.0) {
		m_desiredSpeed = std::min(m_desiredSpeed, std::max(MIN_SPEED, m_speedCap));
	}

	// Smooth speed transitions (including sublight-entry ramp through MIN_SPEED) & gravity-well braking
	m_speed = StepSpeed(m_speed, m_desiredSpeed, m_throttle, m_gravityStrain, (inBlueZone || m_assistActive), timeStep);

	// Sample recent root-frame positions for curved FTL burn-in trails (only at FTL >= 1c)
	if (m_speed >= LIGHT_SPEED) {
		if (Pi::game && Pi::game->GetSpace()) {
			m_trailSampleTimer += timeStep;
			if (m_trailSampleTimer >= 0.04f || m_trailPositions.empty()) {
				m_trailSampleTimer = 0.0f;
				const vector3d rootPos = m_ship->GetPositionRelTo(Pi::game->GetSpace()->GetRootFrame());
				m_trailPositions.push_front(rootPos);
				while (m_trailPositions.size() > MAX_TRAIL_SAMPLES)
					m_trailPositions.pop_back();
			}
		}
	} else if (!m_trailPositions.empty()) {
		m_trailPositions.clear();
		m_trailSampleTimer = 0.0f;
	}

	if (m_interdictRole == INTERDICT_ATTACKER) {
		UpdateInterdiction(timeStep);
	}
}

SupercruiseController::AgilityRates SupercruiseController::GetCurrentAgilityRates() const
{
	const double hullMass = (m_ship && m_ship->GetShipType()) ? double(m_ship->GetShipType()->hullMass) : 45.0;
	const int installedHyperclass = m_ship ? int(m_ship->Properties().Get("hyperclass_cap")) : 0;
	const int fsdGrade = m_ship ? int(m_ship->Properties().Get("fsd_grade_cap")) : 0;
	return ComputeAgilityRates(
		hullMass,
		installedHyperclass,
		fsdGrade,
		m_throttle,
		m_speed,
		m_gravityStrain,
		m_interdictRole != INTERDICT_NONE);
}

void SupercruiseController::TimeStepUpdate(float timeStep, const vector3d &desiredAngInput)
{
	if (!IsActive() || !m_ship)
		return;

	// Rotational agility (Pitch/Roll/Yaw):
	// Governed solely by hull warp-bubble inertia, FSD class/grade, throttle blue-zone curve, and gravity/speed stiffness.
	const AgilityRates agility = GetCurrentAgilityRates();

	vector3d angCmd(
		Clamp(desiredAngInput.x, -1.0, 1.0) * agility.pitchRate,
		Clamp(desiredAngInput.y, -1.0, 1.0) * agility.yawRate,
		Clamp(desiredAngInput.z, -1.0, 1.0) * agility.rollRate);

	// If Supercruise Assist is active and player is not overriding pitch/yaw, steer toward target
	// (Prioritize the active hyperjump target vector whenever a hyperjump is charging/waiting for alignment,
	// or when no in-system nav target is selected and a cross-system hyperspace target is set).
	if (m_assistActive && std::fabs(desiredAngInput.x) < 0.05 && std::fabs(desiredAngInput.y) < 0.05) {
		vector3d targetRel;
		Body *steerTargetBody = GetActiveTarget();
		bool hasSteerVector = false;

		if (m_ship->IsHyperspaceActive() && (!m_ship->IsEmergencyHyperjump() || m_ship->IsHyperspaceJumpSurging())) {
			vector3d hyperDirInFrame;
			if (m_ship->GetHyperspaceTargetDirection(m_ship->GetHyperspaceDest(), hyperDirInFrame) && hyperDirInFrame.LengthSqr() > 0.5) {
				targetRel = hyperDirInFrame * (100.0 * LIGHT_SPEED);
				steerTargetBody = nullptr;
				hasSteerVector = true;
			}
		}

		if (!hasSteerVector && GetActiveTargetPosRelToShip(targetRel)) {
			hasSteerVector = true;
		}

		if (!hasSteerVector && m_ship->IsType(ObjectType::PLAYER) && Pi::game && Pi::game->GetSectorView() && Pi::game->GetSpace() && Pi::game->GetSpace()->GetStarSystem()) {
			const SystemPath hTarget = Pi::game->GetSectorView()->GetHyperspaceTarget();
			if (hTarget.HasValidSystem() && !hTarget.IsSameSystem(Pi::game->GetSpace()->GetStarSystem()->GetPath())) {
				vector3d hyperDirInFrame;
				if (m_ship->GetHyperspaceTargetDirection(hTarget, hyperDirInFrame) && hyperDirInFrame.LengthSqr() > 0.5) {
					targetRel = hyperDirInFrame * (100.0 * LIGHT_SPEED);
					steerTargetBody = nullptr;
					hasSteerVector = true;
				}
			}
		}

		if (hasSteerVector) {
			vector3d aiAng;
			double aiThrottle;
			ComputeAISteering(targetRel, steerTargetBody, aiAng, aiThrottle);

			angCmd.x = Clamp(aiAng.x, -1.0, 1.0) * agility.pitchRate;
			angCmd.y = Clamp(aiAng.y, -1.0, 1.0) * agility.yawRate;
			if (std::fabs(aiAng.z) > 0.05 && std::fabs(desiredAngInput.z) < 0.05) {
				angCmd.z = Clamp(aiAng.z, -1.0, 1.0) * agility.rollRate;
			}
		}
	}

	vector3d angVelWorld = m_ship->GetOrient() * angCmd;
	vector3d forwardDir = -m_ship->GetOrient().VectorZ();
	const double rotLen = angCmd.Length();
	if (!m_ship->IsType(ObjectType::PLAYER) && double(timeStep) > 0.25) {
		vector3d desiredDir(0.0);
		if (m_interdictRole == INTERDICT_TARGET && m_escapeDirWorld.LengthSqr() > 0.1) {
			desiredDir = m_escapeDirWorld.NormalizedSafe();
		} else {
			vector3d npcTargetRel;
			if (GetActiveTargetPosRelToShip(npcTargetRel) && npcTargetRel.LengthSqr() > 1.0) {
				vector3d tmpAng;
				double tmpThr = 0.75;
				ComputeAISteering(npcTargetRel, GetActiveTarget(), tmpAng, tmpThr, &desiredDir);
				if (desiredDir.LengthSqr() < 0.1)
					desiredDir = npcTargetRel.NormalizedSafe();
			}
		}
		if (desiredDir.LengthSqr() > 0.1) {
			const vector3d curFwd = (-m_ship->GetOrient().VectorZ()).NormalizedSafe();
			const double dot = Clamp(curFwd.Dot(desiredDir), -1.0, 1.0);
			const double errAngle = std::acos(dot);
			const vector3d axis = curFwd.Cross(desiredDir);
			const double axisLen = axis.Length();
			const double maxStepTurn = std::min(errAngle, agility.pitchRate * double(timeStep));
			if (maxStepTurn > 1e-4 && axisLen > 1e-6) {
				const vector3d unitAxis = axis / axisLen;
				angVelWorld = unitAxis * (maxStepTurn / double(timeStep));
				forwardDir = -(matrix3x3d::Rotate(maxStepTurn, unitAxis) * m_ship->GetOrient()).VectorZ();
			} else {
				angVelWorld = vector3d(0.0);
				forwardDir = desiredDir;
			}
		} else {
			angVelWorld = vector3d(0.0);
		}
	} else if (rotLen > 1e-6) {
		const double angle = rotLen * timeStep;
		const vector3d worldAxis = m_ship->GetOrient() * (angCmd * (1.0 / rotLen));
		const matrix3x3d rotMat = matrix3x3d::Rotate(angle, worldAxis);
		forwardDir = -(rotMat * m_ship->GetOrient()).VectorZ();
	}
	m_ship->SetAngVelocity(angVelWorld);

	// Swept ray-sphere / ray-terrain exclusion zone check along forward vector (-Z)
	const vector3d startPos = m_ship->GetPosition();
	const double stepDist = m_speed * double(timeStep);
	const Frame *shipFrame = Frame::GetFrame(m_ship->GetFrame());

	if (Pi::game && Pi::game->GetSpace() && stepDist > 0.0 && shipFrame) {
		Body *hitBody = nullptr;
		double earliestHitDist = stepDist + 1.0;

		for (Body *b : Pi::game->GetSpace()->GetTerrainBodies()) {
			if (!b)
				continue;
			const SystemBody *sb = b->GetSystemBody();
			if (!sb)
				continue;

			const double maxExclR = GetExclusionZoneRadius(b);
			if (maxExclR <= 0.0)
				continue;

			const vector3d startRel = m_ship->GetPositionRelTo(b);
			const matrix3x3d orientToBody = shipFrame->GetOrientRelTo(b->GetFrame());
			const vector3d fwdRel = (orientToBody * forwardDir).NormalizedSafe();

			const vector3d toBody = -startRel;
			const double distSq0 = startRel.LengthSqr();
			const double proj = toBody.Dot(fwdRel);

			// Fast broadphase: closest point on segment [0, stepDist] to body center
			const double tClosest = Clamp(proj, 0.0, stepDist);
			const double minDistSq = (startRel + fwdRel * tClosest).LengthSqr();
			if (minDistSq > maxExclR * maxExclR)
				continue;

			const double perpDistSq = std::max(0.0, distSq0 - proj * proj);
			if (perpDistSq > maxExclR * maxExclR)
				continue;

			const double halfChordMax = std::sqrt(std::max(0.0, maxExclR * maxExclR - perpDistSq));
			const double segStart = std::max(0.0, proj - halfChordMax);
			const double segEnd = std::min(stepDist, proj + halfChordMax);
			if (segStart > segEnd)
				continue;

			const bool isRocky = (sb->GetSuperType() == SystemBody::SUPERTYPE_ROCKY_PLANET);
			if (!isRocky) {
				if (proj > 0.0 || distSq0 <= maxExclR * maxExclR) {
					if (segStart < earliestHitDist) {
						earliestHitDist = segStart;
						hitBody = b;
					}
				}
			} else {
				const TerrainBody *tb = static_cast<const TerrainBody *>(b);
				const double minExclR = sb->GetRadius() + 4500.0;
				double searchEnd = segEnd;
				bool guaranteedInnerHit = false;
				if (perpDistSq < minExclR * minExclR) {
					const double halfChordMin = std::sqrt(std::max(0.0, minExclR * minExclR - perpDistSq));
					const double tInnerEnter = proj - halfChordMin;
					if (tInnerEnter <= stepDist && (proj > 0.0 || distSq0 <= minExclR * minExclR)) {
						searchEnd = std::min(segEnd, std::max(0.0, tInnerEnter));
						guaranteedInnerHit = true;
					}
				}

				const int NUM_SAMPLES = 32;
				double prevT = segStart;
				bool foundHit = false;
				double hitT = segStart;

				for (int k = 0; k <= NUM_SAMPLES; ++k) {
					const double frac = double(k) / double(NUM_SAMPLES);
					const double t = segStart + (searchEnd - segStart) * frac;
					const vector3d p = startRel + fwdRel * t;
					const double d = p.Length();
					const double localExclR = (d > 1.0) ? (std::max(sb->GetRadius(), tb->GetTerrainHeight(p / d)) + 4500.0) : maxExclR;
					if (d <= localExclR) {
						if (k == 0) {
							hitT = segStart;
						} else {
							double lo = prevT;
							double hi = t;
							for (int iter = 0; iter < 8; ++iter) {
								const double mid = 0.5 * (lo + hi);
								const vector3d pm = startRel + fwdRel * mid;
								const double dm = pm.Length();
								const double exclM = (dm > 1.0) ? (std::max(sb->GetRadius(), tb->GetTerrainHeight(pm / dm)) + 4500.0) : maxExclR;
								if (dm <= exclM)
									hi = mid;
								else
									lo = mid;
							}
							hitT = lo;
						}
						foundHit = true;
						break;
					}
					prevT = t;
				}

				if (!foundHit && guaranteedInnerHit) {
					hitT = searchEnd;
					foundHit = true;
				}

				if (foundHit && hitT < earliestHitDist) {
					earliestHitDist = hitT;
					hitBody = b;
				}
			}
		}

		// Swept planar ring-crossing check (player-only, after entry grace)
		Planet *hitRingPlanet = nullptr;
		double earliestRingHitDist = earliestHitDist;
		if (m_ship->IsType(ObjectType::PLAYER) && m_ringEntryGraceTimer <= 0.0f) {
			for (Body *b : Pi::game->GetSpace()->GetTerrainBodies()) {
				if (!b || !b->IsType(ObjectType::PLANET))
					continue;
				const SystemBody *sb = b->GetSystemBody();
				if (!sb || !sb->HasRings())
					continue;
				Planet *planet = static_cast<Planet *>(b);
				Frame *pf = Frame::GetFrame(planet->GetFrame());
				FrameId orbFrameId = pf ? pf->GetNonRotFrame() : planet->GetFrame();
				if (!orbFrameId.valid() || !Frame::GetFrame(orbFrameId))
					continue;

				const double r = std::max(sb->GetRadius(), 1000.0);
				const RingStyle &rings = sb->GetRings();
				const matrix3x3d axialRot = matrix3x3d::RotateX(sb->GetAxialTilt());
				const vector3d startOrb = m_ship->GetPositionRelTo(orbFrameId) - planet->GetPositionRelTo(orbFrameId);
				const vector3d startRing = axialRot.Transpose() * startOrb;
				const vector3d fwdOrb = (shipFrame && m_ship->GetFrame() != orbFrameId)
					? (shipFrame->GetOrientRelTo(orbFrameId) * forwardDir)
					: forwardDir;
				const vector3d fwdRing = (axialRot.Transpose() * fwdOrb).NormalizedSafe();

				double maxHalfThick = rings.thickness.ToDouble();
				for (const RingBand &rb : rings.bands)
					maxHalfThick = std::max(maxHalfThick, rb.thickness.ToDouble());
				const double maxSlabY = std::max(maxHalfThick * 8.0, RING_DROP_SLAB_MIN_Y);

				double candHitDist = 0.0;
				vector3d candHitRingPos;
				if (EvaluateRingSweptCrossing(startRing, fwdRing, stepDist, maxSlabY, candHitDist, candHitRingPos) &&
					candHitDist < earliestRingHitDist) {
					const double rXZ = std::hypot(candHitRingPos.x, candHitRingPos.z);
					RingBand band;
					if (r > 0.0 && rings.TryGetBandAtRadius(rXZ / r, band)) {
						const double bandSlabY = std::max(band.thickness.ToDouble() * 8.0, RING_DROP_SLAB_MIN_Y);
						if (EvaluateRingSweptCrossing(startRing, fwdRing, stepDist, bandSlabY, candHitDist, candHitRingPos) &&
							candHitDist < earliestRingHitDist) {
							earliestRingHitDist = candHitDist;
							hitRingPlanet = planet;
						}
					}
				}
			}
		}

		if (hitRingPlanet && earliestRingHitDist < earliestHitDist) {
			m_ship->SetPosition(startPos + forwardDir * std::max(0.0, earliestRingHitDist));
			if (m_speed <= SAFE_DISENGAGE_SPEED) {
				DropIntoRing(hitRingPlanet, "RING IMMERSION — DROPPED INTO " + hitRingPlanet->GetLabel() + " RINGS");
			} else {
				EmergencyDrop("EMERGENCY DROP — RING IMPACT (" + hitRingPlanet->GetLabel() + ")");
			}
			return;
		}

		// Swept ray-sphere asteroid planetoid pocket crossing check (player-only, after entry grace)
		uint32_t hitBeltId = 0;
		uint32_t hitClusterId = 0;
		std::string hitClusterName;
		double earliestBeltHitDist = std::min(earliestHitDist, earliestRingHitDist);
		if (m_ship->IsType(ObjectType::PLAYER) && m_ringEntryGraceTimer <= 0.0f) {
			if (const StarSystem *sys = Pi::game->GetSpace()->GetStarSystem().Get(); sys && sys->HasAsteroidBelts()) {
				const double tNow = Pi::game->GetTime();
				for (const AsteroidBelt &belt : sys->GetAsteroidBelts()) {
					const FrameId hostFrameId = Pi::game->GetSpace()->ResolveBeltHostFrame(belt);
					if (!hostFrameId.valid() || !Frame::GetFrame(hostFrameId))
						continue;
					const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
					const vector3d startHost = m_ship->GetPositionRelTo(hostFrameId);
					const vector3d fwdHost = ((m_ship->GetFrame() != hostFrameId)
						? (shipFrame->GetOrientRelTo(hostFrameId) * forwardDir)
						: forwardDir).NormalizedSafe();

					for (const BeltCluster &cl : belt.clusters) {
						const vector3d clPosHost = belt.GetClusterPosInHostFrame(cl, tNow, hostMassKg);
						const double hazardR = std::max(cl.clusterRadiusKm * 1000.0 * 1.05, cl.anchorRadiusM + 2500.0);
						const vector3d startRel = startHost - clPosHost;
						const double proj = (-startRel).Dot(fwdHost);
						const double tClosest = Clamp(proj, 0.0, stepDist);
						const double minDistSq = (startRel + fwdHost * tClosest).LengthSqr();
						if (minDistSq > hazardR * hazardR)
							continue;
						const double perpDistSq = std::max(0.0, startRel.LengthSqr() - proj * proj);
						if (perpDistSq > hazardR * hazardR)
							continue;
						const double halfChord = std::sqrt(std::max(0.0, hazardR * hazardR - perpDistSq));
						const double tHit = std::max(0.0, proj - halfChord);
						if (tHit <= stepDist && (proj > 0.0 || startRel.LengthSqr() <= hazardR * hazardR) && tHit < earliestBeltHitDist) {
							earliestBeltHitDist = tHit;
							hitBeltId = belt.id;
							hitClusterId = cl.id;
							hitClusterName = cl.name;
						}
					}
				}
			}
		}

		if (hitBeltId != 0 && earliestBeltHitDist < earliestRingHitDist && earliestBeltHitDist < earliestHitDist) {
			m_ship->SetPosition(startPos + forwardDir * std::max(0.0, earliestBeltHitDist));
			if (m_speed <= SAFE_DISENGAGE_SPEED) {
				DropIntoBeltCluster(hitBeltId, hitClusterId, "BELT IMMERSION — DROPPED INTO " + hitClusterName, false);
			} else {
				DropIntoBeltCluster(hitBeltId, hitClusterId, "EMERGENCY DROP — ASTEROID CLUSTER IMPACT (" + hitClusterName + ")", true);
			}
			return;
		}

		if (hitBody) {
			const SystemBody *hitSB = hitBody->GetSystemBody();
			const bool hitIsRocky = hitSB && (hitSB->GetSuperType() == SystemBody::SUPERTYPE_ROCKY_PLANET);
			if (!m_ship->IsType(ObjectType::PLAYER) && timeStep > 0.25f && hitIsRocky) {
				Body *activeTarget = GetActiveTarget();
				bool isTargetOrHost = (activeTarget == hitBody);
				if (!isTargetOrHost && activeTarget && activeTarget->IsType(ObjectType::SPACESTATION)) {
					if (Frame *tf = Frame::GetFrame(activeTarget->GetFrame())) {
						isTargetOrHost = (tf->GetBody() == hitBody);
					}
				}
				bool targetClear = (activeTarget == hitBody);
				if (!targetClear && isTargetOrHost) {
					vector3d relToTarget;
					targetClear = GetActiveTargetPosRelToShip(relToTarget) && (GetTargetObscuredBy(relToTarget, activeTarget) == nullptr);
				}
				if (isTargetOrHost && targetClear) {
					SafeDisengage();
					return;
				}
			}
			if (!m_ship->IsType(ObjectType::PLAYER) && (!hitIsRocky || timeStep > 0.25f)) {
				// Deflect NPCs tangentially around stars, gas giants, and high-time-accel rocky bodies
				// so Supercruise never drops them stationary into a gravity well or thrashes frames.
				const double safeR = std::max(GetExclusionZoneRadius(hitBody) * 1.12, hitBody->GetPhysRadius() * 1.15);
				const vector3d bodyPosInShipFrame = hitBody->GetPositionRelTo(m_ship->GetFrame());
				const vector3d startRelBody = startPos - bodyPosInShipFrame;
				const vector3d endRelBody = startRelBody + forwardDir * stepDist;
				vector3d radial = endRelBody.NormalizedSafe();
				if (radial.LengthSqr() < 0.25)
					radial = startRelBody.NormalizedSafe();
				if (radial.LengthSqr() < 0.25)
					radial = MathUtil::OrthogonalDirection(forwardDir).NormalizedSafe();

				m_ship->SetPosition(bodyPosInShipFrame + radial * safeR);

				vector3d tangentDir = forwardDir - radial * forwardDir.Dot(radial);
				if (tangentDir.LengthSqr() < 1e-6)
					tangentDir = MathUtil::OrthogonalDirection(radial);
				tangentDir = tangentDir.NormalizedSafe();
				forwardDir = tangentDir;

				const vector3d zAxis = -tangentDir;
				vector3d rightAxis = radial.Cross(zAxis).NormalizedSafe();
				if (rightAxis.LengthSqr() < 0.1)
					rightAxis = MathUtil::OrthogonalDirection(zAxis).NormalizedSafe();
				const vector3d upAxis = zAxis.Cross(rightAxis).NormalizedSafe();
				m_ship->SetOrient(matrix3x3d::FromVectors(rightAxis, upAxis, zAxis));
				m_ship->SetVelocity(forwardDir * m_speed);
				return;
			}
			m_ship->SetPosition(startPos + forwardDir * std::max(0.0, earliestHitDist));
			EmergencyDrop("EMERGENCY DROP — EXCLUSION ZONE IMPACT (" + hitBody->GetLabel() + ")");
			return;
		}
	}

	m_ship->SetVelocity(forwardDir * m_speed);
}

int SupercruiseController::GetInterdictorLevel() const
{
	if (!m_ship)
		return 0;
	return m_ship->Properties().Get("fsd_interdictor_cap");
}

void SupercruiseController::ClearInterdiction(bool emitEndedEvent)
{
	Ship *playerShip = nullptr;
	if (emitEndedEvent && m_interdictRole != INTERDICT_NONE) {
		if (m_ship && m_ship->IsType(ObjectType::PLAYER))
			playerShip = m_ship;
		else if (m_interdictPeer && m_interdictPeer->IsType(ObjectType::PLAYER))
			playerShip = m_interdictPeer;
	}

	if (m_interdictPeer && m_interdictPeer->GetSupercruise()) {
		SupercruiseController *peerSc = m_interdictPeer->GetSupercruise();
		if (peerSc->m_interdictPeer == m_ship) {
			peerSc->m_interdictRole = INTERDICT_NONE;
			peerSc->m_interdictPeer = nullptr;
			peerSc->m_interdictPeerIndex = 0;
			peerSc->m_captureProgress = 0.20;
			peerSc->m_escapeProgress = 0.20;
			peerSc->m_interdictElapsed = 0.0;
			peerSc->m_submitTimer = 0.0;
			peerSc->m_submitting = false;
		}
	}
	m_interdictRole = INTERDICT_NONE;
	m_interdictPeer = nullptr;
	m_interdictPeerIndex = 0;
	m_captureProgress = 0.20;
	m_escapeProgress = 0.20;
	m_interdictElapsed = 0.0;
	m_submitTimer = 0.0;
	m_submitting = false;

	if (playerShip && !playerShip->IsDead() && Pi::game) {
		LuaEvent::Queue("onInterdictionEnded", playerShip);
	}
}

bool SupercruiseController::CanInterdict(const Ship *target, std::string *outReason) const
{
	const int level = GetInterdictorLevel();
	if (level <= 0) {
		if (outReason)
			*outReason = "NO FSD INTERDICTOR MODULE INSTALLED";
		return false;
	}
	if (!m_ship || !IsActive()) {
		if (outReason)
			*outReason = "MUST BE IN SUPERCRUISE TO INTERDICT";
		return false;
	}
	if (!target || target->IsDead() || target == m_ship) {
		if (outReason)
			*outReason = "NO VALID SUPERCRUISE TARGET";
		return false;
	}
	if (target->GetFlightState() != Ship::SUPERCRUISE) {
		if (outReason)
			*outReason = "TARGET IS NOT IN SUPERCRUISE";
		return false;
	}
	const SupercruiseController *targetSc = target->GetSupercruise();
	if (!targetSc || !IsShipVisibleToSensors(m_ship, target)) {
		if (outReason)
			*outReason = "NO SENSOR LOCK ON TARGET";
		return false;
	}
	if (m_interdictRole != INTERDICT_NONE) {
		if (outReason)
			*outReason = "INTERDICTION TETHER ALREADY ACTIVE";
		return false;
	}
	if (targetSc->m_interdictRole != INTERDICT_NONE) {
		if (outReason)
			*outReason = "TARGET ALREADY TETHERED BY ANOTHER INTERDICTOR";
		return false;
	}

	const vector3d relToTarget = target->GetPositionRelTo(m_ship);
	const double dist = relToTarget.Length();
	const double targetSpeed = targetSc->GetSpeed();
	const double maxRange = ComputeMaxInterdictionRange(m_speed, targetSpeed, level);
	const vector3d attackerFwd = -m_ship->GetOrient().VectorZ();
	const vector3d targetFwd = -target->GetOrient().VectorZ();

	int failCode = INTERDICT_OK;
	if (!EvaluateInterdictionEnvelope(relToTarget, m_speed, targetSpeed, attackerFwd, targetFwd, level, &failCode)) {
		if (outReason) {
			char buf[128];
			switch (failCode) {
			case INTERDICT_FAIL_RANGE:
				if (maxRange >= 0.1 * LIGHT_SPEED) {
					snprintf(buf, sizeof(buf), "OUT OF INTERDICTION RANGE (%.1f ls / MAX %.1f ls)",
						dist / LIGHT_SPEED, maxRange / LIGHT_SPEED);
				} else if (maxRange >= 1.0e6) {
					snprintf(buf, sizeof(buf), "OUT OF INTERDICTION RANGE (%.1f Mm / MAX %.1f Mm)",
						dist / 1.0e6, maxRange / 1.0e6);
				} else {
					snprintf(buf, sizeof(buf), "OUT OF INTERDICTION RANGE (%.0f km / MAX %.0f km)",
						dist / 1.0e3, maxRange / 1.0e3);
				}
				*outReason = buf;
				break;
			case INTERDICT_FAIL_TOO_FAST:
				*outReason = "TOO FAST — MATCH TARGET SPEED TO INTERDICT";
				break;
			case INTERDICT_FAIL_TOO_SLOW:
				*outReason = "TOO SLOW — MATCH TARGET SPEED TO INTERDICT";
				break;
			case INTERDICT_FAIL_NOT_BEHIND:
				*outReason = "MOVE BEHIND TARGET TO ENGAGE INTERDICTION";
				break;
			case INTERDICT_FAIL_AIM:
				*outReason = "ALIGN NOSE WITH TARGET TO ENGAGE TETHER";
				break;
			case INTERDICT_FAIL_VECTOR_MISMATCH:
				*outReason = "ALIGN FLIGHT VECTOR WITH TARGET WAKE";
				break;
			default:
				*outReason = "OUT OF INTERDICTION ENVELOPE";
				break;
			}
		}
		return false;
	}

	if (outReason)
		*outReason = "INTERDICTION ENVELOPE READY";
	return true;
}

bool SupercruiseController::HasInterdictionNullifier() const
{
	if (!m_ship) return false;
	const int cap = m_ship->Properties().Get("interdiction_nullifier");
	return cap > 0;
}

bool SupercruiseController::StartInterdiction(Ship *target)
{
	std::string reason;
	if (!CanInterdict(target, &reason)) {
		if (m_ship && m_ship->IsType(ObjectType::PLAYER)) {
			ShowStatusMessage(reason, 3.5f);
			Sound::BodyMakeNoise(m_ship, "notify_beep", 0.7f);
		}
		return false;
	}

	SupercruiseController *targetSc = target->GetSupercruise();
	if (!targetSc)
		return false;

	const bool attackerIsPlayer = m_ship->IsType(ObjectType::PLAYER);
	const bool targetIsPlayer = target->IsType(ObjectType::PLAYER);

	// Check if target has an active Interdiction Nullifier countermeasure
	if (targetSc->HasInterdictionNullifier() && targetSc->m_nullifierCooldown <= 0.0f) {
		targetSc->m_nullifierCooldown = 60.0f;
		targetSc->ShowStatusMessage("INTERDICTION NULLIFIED — DEFENSIVE PULSE DISCHARGED", 6.0f);
		if (targetIsPlayer) {
			Sound::BodyMakeNoise(target, "ok", 1.0f);
			Sound::CockpitVoice::Enqueue("interdiction_evaded", Sound::CockpitVoice::Priority::ADVISORY, 5.0f);
		}

		// Attacking ship suffers emergency drop, heat spike, and extended 45-second FSD reboot cooldown
		EmergencyDrop("INTERDICTION NULLIFIED — DEFENSIVE COUNTERMEASURE");
		m_heatSpike = 1.0;
		m_cooldown = 45.0f;
		ShowStatusMessage("TARGET ENGAGED INTERDICTION NULLIFIER — FORCED DROPOUT & FSD REBOOT (45s)", 6.0f);
		LuaEvent::Queue("onInterdictionNullified", m_ship, target);
		LuaEvent::Emit();
		if (attackerIsPlayer) {
			Sound::BodyMakeNoise(m_ship, "warning", 0.9f);
		}
		return false;
	}

	// Unlawful interdiction check when player interdicts a clean vessel
	if (attackerIsPlayer && !target->IsWanted()) {
		LuaEvent::Queue("onShipInterdicted", target, m_ship);
	}

	// NPC-vs-NPC interdiction resolves probabilistically and drops both into real space with a Low Wake
	if (!attackerIsPlayer && !targetIsPlayer) {
		const double targetMass = std::max(10.0, double(target->GetShipType()->hullMass));
		const double attackerLevel = double(GetInterdictorLevel());
		const double escapeChance = Clamp(0.38 * (60.0 / targetMass) / (1.0 + 0.25 * (attackerLevel - 1.0)), 0.12, 0.55);
		if (Pi::rng.Double() < escapeChance) {
			EmergencyDrop("INTERDICTION FAILED");
		} else {
			if (Pi::game && Pi::game->GetSpace()) {
				HyperspaceCloud::SpawnLowWake(Pi::game->GetSpace(), target->GetFrame(), target->GetPosition(),
					"LOW WAKE — DISTRESS SIGNAL", 240.0);
			}
			DropPairFromInterdiction(m_ship, target, false);
		}
		return true;
	}

	m_interdictRole = INTERDICT_ATTACKER;
	m_interdictPeer = target;
	m_captureProgress = 0.20;
	m_escapeProgress = 0.20;
	m_interdictElapsed = 0.0;
	m_submitTimer = 0.0;
	m_submitting = false;

	targetSc->m_interdictRole = INTERDICT_TARGET;
	targetSc->m_interdictPeer = m_ship;
	targetSc->m_captureProgress = 0.20;
	targetSc->m_escapeProgress = 0.20;
	targetSc->m_escapeWanderTime = 0.0;
	targetSc->m_interdictElapsed = 0.0;
	targetSc->m_escapeWanderPhase = (Pi::rng.Int32(2) == 0) ? 1.0 : -1.0;
	targetSc->m_submitTimer = 0.0;
	targetSc->m_submitting = false;
	targetSc->m_escapeBaseDir = -target->GetOrient().VectorZ();
	targetSc->m_escapeDirWorld = targetSc->m_escapeBaseDir;

	// NPC haulers sometimes decide to submit rather than fight the tether
	if (!targetIsPlayer && !target->IsWanted() && target->GetShipType()->hullMass >= 80 && Pi::rng.Double() < 0.45) {
		targetSc->m_submitting = true;
	}

	m_assistActive = false;
	targetSc->m_assistActive = false;

	Sound::BodyMakeNoise(m_ship, "Hyperdrive_Charge", 0.9f);
	if (attackerIsPlayer)
		ShowStatusMessage("FSD INTERDICTION TETHER ACTIVE — KEEP TARGET CENTERED", 4.5f);
	if (targetIsPlayer) {
		Sound::BodyMakeNoise(target, "warning", 1.0f);
		targetSc->ShowStatusMessage("INTERDICTION DETECTED — ALIGN WITH ESCAPE VECTOR OR THROTTLE TO 0% TO SUBMIT", 6.0f);
		Sound::CockpitVoice::Enqueue("interdiction_detected", Sound::CockpitVoice::Priority::CRITICAL, 6.0f);
	}
	LuaEvent::Queue("onInterdictionStarted", m_ship, target);
	LuaEvent::Emit();
	return true;
}

void SupercruiseController::UpdateInterdiction(float timeStep)
{
	if (m_interdictRole != INTERDICT_ATTACKER)
		return;

	Ship *target = m_interdictPeer;
	if (!target || target->IsDead() || !m_ship || m_ship->IsDead() ||
		m_ship->GetFlightState() != Ship::SUPERCRUISE ||
		target->GetFlightState() != Ship::SUPERCRUISE) {
		ClearInterdiction();
		return;
	}

	SupercruiseController *targetSc = target->GetSupercruise();
	if (!targetSc || targetSc->m_interdictPeer != m_ship) {
		ClearInterdiction();
		return;
	}

	// Keep attacker tethered behind/near target at matched FTL speed
	const vector3d relToTarget = target->GetPositionRelTo(m_ship);
	const double dist = relToTarget.Length();
	double desiredTetherSpeed = targetSc->GetSpeed();
	if (dist > 2.0 * LIGHT_SPEED)
		desiredTetherSpeed = std::min(MAX_SPEED, desiredTetherSpeed * 1.12 + 0.05 * LIGHT_SPEED);
	else if (dist < 0.25 * LIGHT_SPEED)
		desiredTetherSpeed = std::max(MIN_SPEED, desiredTetherSpeed * 0.88);
	m_speed = Clamp(m_speed + (desiredTetherSpeed - m_speed) * Clamp(double(timeStep) * 3.0, 0.0, 1.0), MIN_SPEED, MAX_SPEED);

	// Update wandering Escape Vector ahead of target (starts centered and ramps smoothly)
	m_interdictElapsed += double(timeStep);
	targetSc->m_interdictElapsed = m_interdictElapsed;
	targetSc->m_escapeWanderTime += double(timeStep);
	const vector3d targetFwd = -target->GetOrient().VectorZ();
	// Slerp base vector gently toward target forward so Escape Vector stays in front hemisphere
	targetSc->m_escapeBaseDir = (targetSc->m_escapeBaseDir * (1.0 - Clamp(double(timeStep) * 0.65, 0.0, 1.0)) +
		targetFwd * Clamp(double(timeStep) * 0.65, 0.0, 1.0))
									.NormalizedSafe();
	const vector3d baseFwd = targetSc->m_escapeBaseDir;
	const vector3d refUp = (std::fabs(baseFwd.y) < 0.9) ? vector3d(0.0, 1.0, 0.0) : vector3d(1.0, 0.0, 0.0);
	const vector3d tangentRight = baseFwd.Cross(refUp).Normalized();
	const vector3d tangentUp = tangentRight.Cross(baseFwd).Normalized();

	double yawDeflect = 0.0;
	double pitchDeflect = 0.0;
	ComputeEscapeWanderDeflection(targetSc->m_escapeWanderTime, targetSc->m_escapeWanderPhase, yawDeflect, pitchDeflect);
	targetSc->m_escapeDirWorld = (baseFwd + tangentRight * yawDeflect + tangentUp * pitchDeflect).NormalizedSafe();

	// Submission check (0% throttle for 0.8s)
	if (targetSc->m_submitting || targetSc->GetThrottle() <= 0.02) {
		targetSc->m_submitTimer += double(timeStep);
		if (targetSc->m_submitTimer >= 0.8) {
			DropPairFromInterdiction(m_ship, target, true);
			return;
		}
	} else {
		targetSc->m_submitTimer = 0.0;
	}

	// Alignment scoring
	const double targetMass = std::max(15.0, double(target->GetShipType()->hullMass));
	const double attackerMass = std::max(15.0, double(m_ship->GetShipType()->hullMass));
	const double evaderDot = targetFwd.Dot(targetSc->m_escapeDirWorld);
	const vector3d attackerFwd = -m_ship->GetOrient().VectorZ();
	const double attackerDot = attackerFwd.Dot(relToTarget.NormalizedSafe());

	StepInterdictionTugOfWar(
		m_captureProgress, m_escapeProgress,
		evaderDot, attackerDot,
		targetMass, attackerMass,
		GetInterdictorLevel(),
		m_interdictElapsed,
		target->IsType(ObjectType::PLAYER),
		m_ship->IsType(ObjectType::PLAYER),
		double(timeStep));

	targetSc->m_captureProgress = m_captureProgress;
	targetSc->m_escapeProgress = m_escapeProgress;

	if (m_captureProgress >= 1.0) {
		DropPairFromInterdiction(m_ship, target, false);
	} else if (m_escapeProgress >= 1.0) {
		ClearInterdiction();
		targetSc->ShowStatusMessage("INTERDICTION EVADED", 4.5f);
		if (target->IsType(ObjectType::PLAYER))
			Sound::CockpitVoice::Enqueue("interdiction_evaded", Sound::CockpitVoice::Priority::ADVISORY, 5.0f);
		EmergencyDrop("INTERDICTION FAILED — FSD OVERLOAD");
		LuaEvent::Queue("onInterdictionEvaded", m_ship, target);
		LuaEvent::Emit();
	}
}

void SupercruiseController::DropPairFromInterdiction(Ship *attacker, Ship *target, bool submitted)
{
	if (!attacker || !target)
		return;
	SupercruiseController *attSc = attacker->GetSupercruise();
	SupercruiseController *tgtSc = target->GetSupercruise();
	if (!attSc || !tgtSc)
		return;

	attSc->ClearInterdiction(false);

	attSc->m_charging = false;
	attSc->m_assistActive = false;
	attSc->m_speed = 0.0;
	attSc->m_safeDisengageReady = false;
	attSc->m_slowDownWarning = false;

	tgtSc->m_charging = false;
	tgtSc->m_assistActive = false;
	tgtSc->m_speed = 0.0;
	tgtSc->m_safeDisengageReady = false;
	tgtSc->m_slowDownWarning = false;

	if (submitted) {
		attSc->m_cooldown = NORMAL_COOLDOWN;
		tgtSc->m_cooldown = NORMAL_COOLDOWN;
	} else {
		attSc->m_cooldown = 10.0f;
		tgtSc->m_cooldown = EMERGENCY_COOLDOWN;
		tgtSc->m_heatSpike = 0.92;
		target->DepleteShieldsForEmergencyDrop(EMERGENCY_COOLDOWN);
	}

	target->SetFlightState(Ship::FLYING);
	tgtSc->EnsureShipAboveTerrainAndSyncFrame();

	// Place both ships in target's synchronized frame, with attacker clearly visible ahead & slightly offset
	const FrameId dropFrame = target->GetFrame();
	const vector3d targetPos = target->GetPosition();
	const vector3d targetFwd = (-target->GetOrient().VectorZ()).NormalizedSafe();
	const vector3d upDir = target->GetOrient().VectorY().NormalizedSafe();
	const vector3d rightDir = target->GetOrient().VectorX().NormalizedSafe();

	const vector3d attackerPos = targetPos + targetFwd * 850.0 + rightDir * 220.0 + upDir * 80.0;
	attacker->SwitchToFrame(dropFrame);
	attacker->SetPosition(attackerPos);
	const vector3d attZ = (attackerPos - targetPos).NormalizedSafe(); // -Z points back toward target
	vector3d attX = upDir.Cross(attZ).NormalizedSafe();
	if (attX.LengthSqr() < 0.1)
		attX = MathUtil::OrthogonalDirection(attZ).Normalized();
	const vector3d attY = attZ.Cross(attX).Normalized();
	attacker->SetOrient(matrix3x3d::FromVectors(attX, attY, attZ));

	target->SetVelocity(targetFwd * 120.0);
	target->SetAngVelocity(vector3d(0.0));
	target->ClearThrusterState();
	target->CalcExternalForce();

	attacker->SetVelocity(targetFwd * 90.0);
	attacker->SetAngVelocity(vector3d(0.0));
	attacker->SetFlightState(Ship::FLYING);
	attSc->EnsureShipAboveTerrainAndSyncFrame();
	attacker->ClearThrusterState();
	attacker->CalcExternalForce();

	target->SnapInterpTransform();
	attacker->SnapInterpTransform();

	// Preserve/assign player combat target lock for immediate dogfighting
	if (attacker->IsType(ObjectType::PLAYER)) {
		static_cast<Player *>(attacker)->SetCombatTarget(target);
	} else {
		attSc->AcquireSupercruiseLock(target);
	}
	if (target->IsType(ObjectType::PLAYER)) {
		static_cast<Player *>(target)->SetCombatTarget(attacker);
	}

	// Engage combat AI for NPCs
	if (!attacker->IsType(ObjectType::PLAYER)) {
		attacker->AIKill(target);
	}
	if (!target->IsType(ObjectType::PLAYER)) {
		if (target->GetShipType()->hullMass < 90 || target->IsWanted())
			target->AIKill(attacker);
		else
			target->AIMatchVel(targetFwd * 250.0);
	}

	Sound::BodyMakeNoise(target, "Hyperdrive_Abort", 1.0f);
	Sound::BodyMakeNoise(attacker, "Hyperdrive_Abort", 1.0f);

	if (submitted) {
		attSc->ShowStatusMessage("TARGET SUBMITTED TO INTERDICTION", 4.5f);
		tgtSc->ShowStatusMessage("SUBMITTED TO INTERDICTION — SHORT FSD COOLDOWN (5s)", 5.0f);
	} else {
		attSc->ShowStatusMessage("INTERDICTION SUCCESSFUL — TARGET DROPPED", 4.5f);
		tgtSc->ShowStatusMessage("INTERDICTED — EMERGENCY DROP & FSD COOLDOWN (25s)", 5.5f);
		if (target->IsType(ObjectType::PLAYER))
			Sound::CockpitVoice::Enqueue("fsd_emergency_drop", Sound::CockpitVoice::Priority::CRITICAL, 5.0f);
	}

	LuaEvent::Queue("onInterdictionDrop", attacker, target, submitted);
	if (attacker->IsType(ObjectType::PLAYER))
		LuaEvent::Queue("onSupercruiseStateChanged", attacker, false);
	if (target->IsType(ObjectType::PLAYER))
		LuaEvent::Queue("onSupercruiseStateChanged", target, false);
	LuaEvent::Emit();
}
