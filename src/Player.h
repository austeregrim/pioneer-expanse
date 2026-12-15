// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _PLAYER_H
#define _PLAYER_H

#include "MaterialsInventory.h"
#include "Ship.h"
#include "ShipCockpit.h"

class PlayerShipController;

namespace Graphics {
	class Renderer;
}

class Player : public Ship {
public:
	OBJDEF(Player, Ship, PLAYER);
	Player() = delete;
	Player(const Json &jsonObj, Space *space);
	Player(const ShipType::Id &shipId);

	void OnDocked(SpaceStation *, int) override;
	void OnUndocked(SpaceStation *, int) override;

	virtual bool DoDamage(float kgDamage) override final; // overloaded to add "crush" audio
	virtual bool OnDamage(Body *attacker, float kgDamage, const CollisionContact &contactData) override;
	virtual bool SetWheelState(bool down) override; // returns success of state change, NOT state itself
	virtual Missile *SpawnMissile(const MissileDef &, Body *) override;
	virtual void SetAlertState(Ship::AlertState as) override;
	virtual void NotifyRemoved(const Body *const removedBody) override;
	virtual bool ManualDocking() const override { return !AIIsActive(); }

	void DoFixspeedTakeoff(SpaceStation *from = nullptr);

	virtual void Revive() override;

	virtual void SetShipType(const ShipType::Id &shipId) override;

	PlayerShipController *GetPlayerController() const;
	//XXX temporary things to avoid causing too many changes right now
	Body *GetCombatTarget() const;
	Body *GetNavTarget() const;
	Body *GetFollowTarget() const;
	void SetCombatTarget(Body *const target, bool setFollowTo = false);
	void SetNavTarget(Body *const target);
	void SetFollowTarget(Body *const target);
	void ChangeCruiseSpeed(double delta);

	virtual Ship::HyperjumpStatus InitiateHyperjumpTo(const SystemPath &dest, int warmup_time, double duration, const HyperdriveSoundsTable &sounds, LuaRef checks) override;
	virtual Ship::HyperjumpStatus InitiateEmergencyHyperjump(int warmup_time, const HyperdriveSoundsTable &sounds, LuaRef checks) override;
	virtual void AbortHyperjump() override;

	// XXX cockpit is here for now because it has a physics component
	void InitCockpit();
	ShipCockpit *GetCockpit() const { return m_cockpit.get(); }
	void OnCockpitActivated();

	virtual void StaticUpdate(const float timeStep) override;
	void UpdateProximityBodyDiscovery(bool isInitialArrival = false);
	virtual vector3d GetManeuverVelocity() const;
	virtual int GetManeuverTime() const;

	virtual bool TakeoverUndocking() override;
	bool IsTakingOff() const { return m_takeoffTimer > 0.0f && GetFlightState() == Ship::FLYING; }
	bool IsTakeoffFromStation() const { return IsTakingOff() && m_takeoffFromStation; }
	float GetTakeoffTimeElapsed() const { return m_takeoffDuration - m_takeoffTimer; }

	MaterialsInventory &GetMaterials() { return m_materials; }
	const MaterialsInventory &GetMaterials() const { return m_materials; }
	double GetFsdJumpBoost() const { return m_fsdJumpBoost; }
	void SetFsdJumpBoost(double mult) { m_fsdJumpBoost = Clamp(mult, 1.0, 2.5); }

protected:
	virtual void SaveToJson(Json &jsonObj, Space *space) override;

	virtual void OnStartHyperspaceJumpSurge() override;
	virtual void OnEnterSystem() override;
	virtual void OnBeforeEnterHyperspace() override;
	virtual void OnEnterHyperspace() override;

private:
	std::unique_ptr<ShipCockpit> m_cockpit;
	Sound::Event m_creakSound;
	vector3d m_atmosAccel;
	vector3d m_atmosJerk;
	float m_takeoffTimer;
	float m_takeoffDuration;
	bool m_takeoffFromStation;
	bool m_hyperspaceJumpSoundPlayed = false;
	float m_proximityDiscoveryTimer = 0.0f;
	MaterialsInventory m_materials;
	double m_fsdJumpBoost = 1.0;
};

#endif /* _PLAYER_H */
