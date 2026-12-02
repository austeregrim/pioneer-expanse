// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#pragma once

#include "JsonFwd.h"
#include <algorithm>
#include <cmath>

class Ship;

// Standard Sub-Light Booster installed on every ship.
// Provides a smooth ~180 m/s^2 forward boost (~300 m/s in ~1.7s, sustained
// at that same rate while held), governed by a Boost Capacitor + Heat bar
// and enhanced via crafted Workshop blueprints and Overdrive Boost Cells.
class SublightBooster {
public:
	static constexpr double TARGET_SPEED = 300000.0;        // 300 km/s max sub-light ceiling (m/s)
	static constexpr double BASE_ACCEL = 180.0;             // ~1.67s per +300 m/s delta-v (~18g)
	static constexpr double MIN_ACCEL = 130.0;              // heavy hulls: ~2.3s per +300 m/s
	static constexpr double MAX_ACCEL = 260.0;              // agile fighters: ~1.15s per +300 m/s
	static constexpr float BASE_DRAIN_RATE = 0.22f;         // capacitor/s
	static constexpr float BASE_RECHARGE_RATE = 0.14f;      // capacitor/s
	static constexpr float BASE_RECHARGE_DELAY = 0.8f;      // seconds before recharge begins
	static constexpr float BASE_HEAT_RATE = 0.20f;          // heat/s while boosting
	static constexpr float BASE_COOL_RATE = 0.16f;          // heat/s when not boosting
	static constexpr float OVERHEAT_CLEAR_THRESHOLD = 0.35f;
	static constexpr float OVERDRIVE_DURATION = 3.5f;       // seconds per Overdrive Boost Cell
	static constexpr double OVERDRIVE_ACCEL_MULT = 1.35;

	explicit SublightBooster(Ship *ship = nullptr);

	void SaveToJson(Json &shipObj) const;
	void LoadFromJson(const Json &shipObj);

	void SetInputHeld(bool held) { m_inputHeld = held; }
	bool IsInputHeld() const { return m_inputHeld; }
	bool IsActive() const { return m_active; }
	float GetCapacitor() const { return m_capacitor; }
	float GetHeat() const { return m_heat; }
	bool IsOverheated() const { return m_overheated; }
	float GetOverdriveTimer() const { return m_overdriveTimer; }
	float GetLongerMult() const { return m_longerMult; }
	float GetQuickerMult() const { return m_quickerMult; }

	void SetTuning(float longerMult, float quickerMult);
	bool TriggerBoostCell();
	void ClearHeat() { m_heat = 0.0f; m_overheated = false; }
	void Reset();
	void Update(float timeStep);

	// Pure state-machine step (inline so unit tests run without Pi/Space).
	void StepState(float dt, bool wantBoost, bool canBoost, double &outAccelMultiplier)
	{
		outAccelMultiplier = 0.0;
		if (dt <= 0.0f) {
			m_active = false;
			return;
		}

		const float longer = std::clamp(m_longerMult, 1.0f, 3.0f);
		const float quicker = std::clamp(m_quickerMult, 1.0f, 3.0f);

		if (m_overdriveTimer > 0.0f) {
			m_overdriveTimer = std::max(0.0f, m_overdriveTimer - dt);
		}
		const bool overdrive = m_overdriveTimer > 0.0f;

		if (m_overheated && m_heat <= OVERHEAT_CLEAR_THRESHOLD) {
			m_overheated = false;
		}

		const float minCapToEngage = m_active ? 0.001f : 0.05f;
		const bool hasCap = overdrive || (m_capacitor > minCapToEngage);
		const bool canEngage = canBoost && wantBoost && !m_overheated && hasCap;

		m_active = canEngage;

		if (m_active) {
			if (overdrive) {
				m_capacitor = std::min(1.0f, m_capacitor + BASE_RECHARGE_RATE * quicker * dt);
				m_heat = std::max(0.0f, m_heat - BASE_COOL_RATE * 1.5f * dt);
			} else {
				const float drain = BASE_DRAIN_RATE / longer;
				const float heatGain = BASE_HEAT_RATE / longer;
				m_capacitor = std::max(0.0f, m_capacitor - drain * dt);
				m_heat = std::min(1.0f, m_heat + heatGain * dt);
				if (m_heat >= 1.0f) {
					m_overheated = true;
					m_active = false;
				}
				if (m_capacitor <= 0.0f) {
					m_active = false;
				}
			}
			m_rechargeDelay = BASE_RECHARGE_DELAY / quicker;
			if (m_active) {
				outAccelMultiplier = double(quicker) * (overdrive ? OVERDRIVE_ACCEL_MULT : 1.0);
			}
		} else {
			if (m_rechargeDelay > 0.0f) {
				const float rem = dt - m_rechargeDelay;
				m_rechargeDelay = std::max(0.0f, m_rechargeDelay - dt);
				if (rem > 0.0f) {
					m_capacitor = std::min(1.0f, m_capacitor + BASE_RECHARGE_RATE * quicker * rem);
				}
			} else {
				m_capacitor = std::min(1.0f, m_capacitor + BASE_RECHARGE_RATE * quicker * dt);
			}
			m_heat = std::max(0.0f, m_heat - BASE_COOL_RATE * (overdrive ? 1.5f : 1.0f) * dt);
			if (m_overheated && m_heat <= OVERHEAT_CLEAR_THRESHOLD) {
				m_overheated = false;
			}
		}
	}

private:
	Ship *m_ship = nullptr;
	float m_capacitor = 1.0f;
	float m_heat = 0.0f;
	float m_rechargeDelay = 0.0f;
	float m_overdriveTimer = 0.0f;
	float m_longerMult = 1.0f;
	float m_quickerMult = 1.0f;
	bool m_active = false;
	bool m_inputHeld = false;
	bool m_overheated = false;
};
