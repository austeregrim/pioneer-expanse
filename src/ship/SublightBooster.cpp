// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "SublightBooster.h"

#include "Json.h"
#include "Player.h"
#include "Ship.h"
#include "ship/Propulsion.h"
#include "sound/Sound.h"

SublightBooster::SublightBooster(Ship *ship) :
	m_ship(ship)
{
}

void SublightBooster::SaveToJson(Json &shipObj) const
{
	Json obj = Json::object();
	obj["capacitor"] = m_capacitor;
	obj["heat"] = m_heat;
	obj["recharge_delay"] = m_rechargeDelay;
	obj["overdrive_timer"] = m_overdriveTimer;
	obj["longer_mult"] = m_longerMult;
	obj["quicker_mult"] = m_quickerMult;
	obj["overheated"] = m_overheated;
	shipObj["sublight_booster"] = std::move(obj);
}

void SublightBooster::LoadFromJson(const Json &shipObj)
{
	if (!shipObj.is_object() || !shipObj.contains("sublight_booster"))
		return;
	const Json &obj = shipObj["sublight_booster"];
	if (!obj.is_object())
		return;

	m_capacitor = std::clamp(obj.value("capacitor", 1.0f), 0.0f, 1.0f);
	m_heat = std::clamp(obj.value("heat", 0.0f), 0.0f, 1.0f);
	m_rechargeDelay = std::max(0.0f, obj.value("recharge_delay", 0.0f));
	m_overdriveTimer = std::max(0.0f, obj.value("overdrive_timer", 0.0f));
	m_longerMult = std::clamp(obj.value("longer_mult", 1.0f), 1.0f, 3.0f);
	m_quickerMult = std::clamp(obj.value("quicker_mult", 1.0f), 1.0f, 3.0f);
	m_overheated = obj.value("overheated", false);
	m_active = false;
	m_inputHeld = false;
}

void SublightBooster::SetTuning(float longerMult, float quickerMult)
{
	m_longerMult = std::clamp(longerMult, 1.0f, 3.0f);
	m_quickerMult = std::clamp(quickerMult, 1.0f, 3.0f);
}

bool SublightBooster::TriggerBoostCell()
{
	if (m_ship) {
		if (!m_ship->IsType(ObjectType::PLAYER))
			return false;
		Player *player = static_cast<Player *>(m_ship);
		if (!player->GetMaterials().ConsumeConsumable("overdrive_boost_cell", 1))
			return false;
		Sound::PlaySfx("Booster_Engage", 0.95f, 0.95f, 0);
	}

	m_heat = 0.0f;
	m_capacitor = 1.0f;
	m_overheated = false;
	m_rechargeDelay = 0.0f;
	m_overdriveTimer = OVERDRIVE_DURATION;
	return true;
}

void SublightBooster::Reset()
{
	m_active = false;
	m_inputHeld = false;
	m_overdriveTimer = 0.0f;
}

void SublightBooster::Update(float timeStep)
{
	if (!m_ship)
		return;

	const Propulsion *prop = m_ship->GetPropulsion();
	const bool canBoost = (m_ship->GetFlightState() == Ship::FLYING) &&
		!m_ship->AreThrustersDisabled() &&
		(!prop || !prop->IsDisabled());

	double accelMult = 0.0;
	const bool wasActive = m_active;
	StepState(timeStep, m_inputHeld, canBoost, accelMult);

	if (wasActive && !m_active && m_overheated && m_ship->IsType(ObjectType::PLAYER)) {
		Sound::PlaySfx("warning", 0.35f, 0.35f, 0);
	}

	if (!m_active || accelMult <= 0.0 || timeStep <= 0.0f) {
		return;
	}

	if (!wasActive) {
		if (m_ship->IsType(ObjectType::PLAYER)) {
			Sound::PlaySfx("Booster_Engage", 0.85f, 0.85f, 0);
		} else {
			Sound::BodyMakeNoise(m_ship, "Booster_Engage", 0.85f);
		}
	}

	// Scale base booster accel mildly by ship forward thrust-to-mass ratio, clamped cleanly.
	double shipBaseAccel = BASE_ACCEL;
	if (prop && m_ship->GetMass() > 1.0) {
		const double fwdAccel = prop->GetAccelFwd();
		// Reference ~35 m/s^2 -> 1.0x
		const double ratio = std::clamp(fwdAccel / 35.0, 0.70, 1.38);
		shipBaseAccel = std::clamp(BASE_ACCEL * ratio, MIN_ACCEL, MAX_ACCEL);
	}

	const vector3d fwd = -m_ship->GetOrient().VectorZ();
	const double fwdSpeed = m_ship->GetVelocity().Dot(fwd);
	if (fwdSpeed < TARGET_SPEED) {
		const double maxStepAccel = (TARGET_SPEED - fwdSpeed) / std::max(double(timeStep), 1e-4);
		const double desiredAccel = std::min(shipBaseAccel * accelMult, maxStepAccel);
		if (desiredAccel > 0.0) {
			m_ship->AddRelForce(vector3d(0.0, 0.0, -desiredAccel * m_ship->GetMass()));
		}
	}

	if (Propulsion *mutProp = m_ship->GetPropulsion()) {
		mutProp->SetLinThrusterState(2, -1.0);
	}
}
