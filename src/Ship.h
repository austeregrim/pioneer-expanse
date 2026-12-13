// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _SHIP_H
#define _SHIP_H

#include <unordered_map>
#include <deque>

#include "DynamicBody.h"
#include "ShipType.h"
#include "ThrusterExhaust.h"
#include "galaxy/SystemPath.h"
#include "lua/LuaRef.h"
#include "scenegraph/ModelSkin.h"
#include "sound/Sound.h"

#include "graphics/Material.h"
#include "ship/Propulsion.h"
#include "ship/Subsystems.h"
#include "ship/Visibility.h"

namespace SceneGraph {
	class MatrixTransform;
	class Thruster;
	class StaticGeometry;
}

namespace Graphics {
	struct SpotLight;
}

class AICommand;
class Camera;
class CargoBody;
class SpaceStation;
class HyperspaceCloud;
class Missile;
struct MissileDef;
class NavLights;
class Planet;
class Sensors;
class ShipController;
class ShipLights;
class SublightBooster;
class SupercruiseController;
class Space;
class GunManager;

struct CollisionContact;
struct HeatGradientParameters_t;
struct WeatherState;

namespace Graphics {
	class Renderer;
	struct VertexFormatDesc;
}

struct shipstats_t {
	float loaded_mass;
	float static_mass;	  // cargo, equipment + hull
	int free_cargo;
	int used_cargo;
	float hull_mass_left; // effectively hitpoints
	float hyperspace_range;
	float hyperspace_range_max;
	float shield_mass;
	float shield_mass_left;
	float fuel_tank_mass_left;

	// cached equipment information to avoid costly Lua lookups
	int atmo_shield_cap;
	int radar_cap;
	int sublight_sensor_cap;
	int warrant_scanner_cap;
	int scan_detector_cap;
	int wake_tracer_cap;
	int fuel_scoop_cap;
	int cargo_life_support_cap;
	int hull_autorepair_cap;
	int chaff_launcher_cap;
	int heatsink_launcher_cap;
	int point_defense_cap;
	float sensor_tuning_mult = 1.0f;
};

struct HyperdriveSoundsTable {
	std::string jump_sound;
	std::string warmup_sound;
	std::string abort_sound;
};

class Ship : public DynamicBody {
	friend class ShipController; //only controllers need access to AITimeStep
	friend class PlayerShipController;

public:
	OBJDEF(Ship, DynamicBody, SHIP);
	Ship() = delete;
	Ship(const Json &jsonObj, Space *space);
	Ship(const ShipType::Id &shipId);
	virtual ~Ship();

	void SetFrame(FrameId fId) override;

	void SetController(ShipController *c); //deletes existing
	ShipController *GetController() const { return m_controller; }

	virtual void SetDockedWith(SpaceStation *, int port);
	/** Use GetDockedWith() to determine if docked */
	SpaceStation *GetDockedWith() const { return m_dockedWith; }
	int GetDockingPort() const { return m_dockedWithPort; }
	bool IsDocked() const { return GetFlightState() == Ship::DOCKED; }
	bool IsLanded() const { return GetFlightState() == Ship::LANDED; }
	bool IsOnSurface() const;

	virtual void OnDocked(SpaceStation *, int port);
	virtual void OnUndocked(SpaceStation *, int port);
	virtual void OnLanded(Body *);
	virtual void OnTakeoff(Body *);

	virtual void SetLandedOn(Planet *p, float latitude, float longitude);

	void Render(Graphics::Renderer *r, const Camera *camera, const vector3d &viewCoords, const matrix4x4d &viewTransform) override;

	inline void ClearThrusterState()
	{
		ClearAngThrusterState();
		ClearLinThrusterState();
	}
	void UpdateLuaStats();
	void UpdateEquipStats();
	void UpdateFuelStats();
	void ConsumeFuelTons(double tons);
	const shipstats_t &GetStats() const { return m_stats; }

	void Explode();
	virtual void Revive() override;
	virtual bool DoDamage(float kgDamage); // can be overloaded in Player to add audio
	[[deprecated]] void SetGunState(int idx, int state);
	void UpdateMass();
	virtual bool SetWheelState(bool down); // returns success of state change, NOT state itself
	virtual bool ManualDocking() const { return false; }
	void Blastoff();
	bool Undock();
	virtual bool TakeoverUndocking();
	void ResetLaunchLockTimeout() { m_launchLockTimeout = 0.0f; }
	void CompleteHighAccelUndock();
	bool IsExternalForceExempt() const override { return m_flightState == SUPERCRUISE; }
	void TimeStepUpdate(const float timeStep) override;
	void StaticUpdate(const float timeStep) override;

	void TimeAccelAdjust(const float timeStep);

	bool IsDecelerating() const { return m_decelerating; }

	void NotifyRemoved(const Body *const removedBody) override;
	bool OnCollision(Body *o, Uint32 flags, double relVel) override;
	bool OnDamage(Body *attacker, float kgDamage, const CollisionContact &contactData) override;

	enum FlightState { // <enum scope='Ship' name=ShipFlightState public>
		FLYING,		   // open flight (includes autopilot)
		DOCKING,	   // in docking animation
		UNDOCKING,	   // in docking animation
		DOCKED,		   // docked with station
		LANDED,		   // rough landed (not docked)
		JUMPING,	   // between space and hyperspace ;)
		HYPERSPACE,	   // in hyperspace
		SUPERCRUISE,   // in-system FTL supercruise
	};

	SupercruiseController *GetSupercruise() const { return m_supercruise.get(); }
	SublightBooster *GetSublightBooster() const { return m_sublightBooster.get(); }
	void DepleteShieldsForEmergencyDrop(float cooldownTime);

	// vector3d CalcAtmoPassiveControl() const;
	vector3d CalcAtmoTorque() const;
	bool GetCurrentWeatherState(WeatherState &outWeather) const;

	FlightState GetFlightState() const { return m_flightState; }
	void SetFlightState(FlightState s);
	float GetWheelState() const { return m_wheelState; }
	int GetWheelTransition() const { return m_wheelTransition; }
	bool GetBeaconsEnabled() const { return m_beaconsEnabled; }
	void SetBeaconsEnabled(bool on) { m_beaconsEnabled = on; }
	bool GetForwardLightsEnabled() const { return m_forwardLightsEnabled; }
	void SetForwardLightsEnabled(bool on) { m_forwardLightsEnabled = on; }
	bool GetLandingLightsEnabled() const { return m_landingLightsEnabled; }
	void SetLandingLightsEnabled(bool on) { m_landingLightsEnabled = on; }
	bool IsTransponderActive() const { return m_transponder.IsActive(); }
	bool IsTransponderRequested() const { return m_transponder.IsRequested(); }
	bool IsTransponderWarmingUp() const { return m_transponder.IsWarmingUp(); }
	float GetTransponderWarmup() const { return m_transponder.GetWarmupRemaining(); }
	void SetTransponder(bool on) { m_transponder.Set(on); }
	bool ToggleTransponder() { return m_transponder.Toggle(); }
	void CollectSpotLights(const matrix4x4d &shipToCam, std::vector<Graphics::SpotLight> &outLights) const;
	void RenderCockpitLights(Graphics::Renderer *r, const matrix4x4d &shipToCam);
	float CalcLightBeamScatter() const;
	bool SpawnCargo(CargoBody *c_body);
	void ProcessSpawnQueue();

	bool IsInSpace() const override { return (m_flightState != HYPERSPACE); }

	void SetHyperspaceDest(const SystemPath &dest) { m_hyperspace.dest = dest; }
	const SystemPath &GetHyperspaceDest() const { return m_hyperspace.dest; }
	double GetHyperspaceDuration() const { return m_hyperspace.duration; }
	void SetHyperspaceDuration(double duration) { m_hyperspace.duration = duration; }
	double GetECMRechargeRemain() const { return m_ecmRecharge; }

	enum HyperjumpStatus { // <enum scope='Ship' name=ShipJumpStatus prefix=HYPERJUMP_ public>
		HYPERJUMP_OK,
		HYPERJUMP_CURRENT_SYSTEM,
		HYPERJUMP_NO_DRIVE,
		HYPERJUMP_INITIATED,
		HYPERJUMP_DRIVE_ACTIVE,
		HYPERJUMP_OUT_OF_RANGE,
		HYPERJUMP_INSUFFICIENT_FUEL,
		HYPERJUMP_SAFETY_LOCKOUT,
		HYPERJUMP_OBSCURED
	};

	static constexpr double HYPERJUMP_ALIGN_MAX_ANGLE_DEG = 8.0;
	static constexpr float HYPERJUMP_SURGE_DURATION = 1.25f;

	Ship::HyperjumpStatus CheckHyperjumpCapability() const;
	virtual Ship::HyperjumpStatus InitiateHyperjumpTo(const SystemPath &dest, int warmup_time, double duration, const HyperdriveSoundsTable &sounds, LuaRef checks);
	virtual Ship::HyperjumpStatus InitiateEmergencyHyperjump(int warmup_time, const HyperdriveSoundsTable &sounds, LuaRef checks);
	virtual void AbortHyperjump();
	float GetHyperspaceCountdown() const { return m_hyperspace.countdown; }
	bool IsHyperspaceActive() const { return (m_hyperspace.countdown > 0.0f || IsHyperspaceJumpSurging()); }
	bool IsEmergencyHyperjump() const { return IsHyperspaceActive() && m_hyperspace.isEmergency; }
	bool IsHyperspaceWaitingForAlign() const { return (m_hyperspace.countdown > 0.0f && m_hyperspace.waitingForAlign); }
	bool IsHyperspaceJumpSurging() const { return (m_flightState == JUMPING && m_hyperspace.jumpSurgeDuration > 0.0f); }
	float GetHyperspaceJumpSurgeProgress() const { return IsHyperspaceJumpSurging() ? Clamp(m_hyperspace.jumpSurgeTimer / m_hyperspace.jumpSurgeDuration, 0.0f, 1.0f) : 0.0f; }
	bool GetHyperspaceTargetDirection(const SystemPath &dest, vector3d &outDirInShipFrame) const;
	bool IsHyperspaceTargetAligned(const SystemPath &dest, double *outAngleDeg = nullptr) const;
	const Body *GetHyperspaceTargetObscuredBy(const SystemPath &dest) const;

	// 0 to 1.0 is alive, > 1.0 = death
	double GetHullTemperature() const;

	enum ECMResult {
		ECM_NOT_INSTALLED,
		ECM_ACTIVATED,
		ECM_RECHARGING,
	};

	enum CountermeasureResult : int {
		CM_OK = 0,
		CM_NOT_INSTALLED = 1,
		CM_NO_AMMO = 2,
		CM_RECHARGING = 3,
		CM_UNPOWERED = 4,
	};

	ECMResult UseECM();

	// Hardpoints & Power Budget
	void SetHardpointsDeployed(bool deployed);
	bool ToggleHardpoints();
	bool AreHardpointsDeployed() const { return m_hardpointsDeployed; }
	bool AreHardpointsReady() const { return m_hardpointsDeployed && m_hardpointDeployProgress >= 0.99f; }
	float GetHardpointDeployProgress() const { return m_hardpointDeployProgress; }

	void SetPowerOfflineState(bool fsdOff, float shieldMult, bool ecmOff, bool pdOff, bool chaffOff, bool hsOff, float thermalMult, bool thrusterOff = false, bool sensorOff = false, float poweredDrawMW = 0.0f);
	bool IsFsdPowerOffline() const { return m_fsdPowerOffline; }
	bool IsShieldPowerOffline() const { return m_shieldPowerOffline; }
	bool IsEcmPowerOffline() const { return m_ecmPowerOffline; }
	bool IsPointDefensePowerOffline() const { return m_pointDefensePowerOffline; }
	bool IsThrustersPowerOffline() const { return m_thrusterPowerOffline; }
	bool IsSensorsPowerOffline() const { return m_sensorPowerOffline; }
	float GetShieldPowerMult() const { return m_shieldPowerMult; }
	float GetReactorThermalMult() const { return m_reactorThermalMult; }
	float GetPoweredDrawMW() const { return m_poweredDrawMW; }

	// Countermeasures (Chaff, Heat Sink, Point Defense, ECM Jam)
	int DeployChaff();
	bool IsChaffActive() const { return m_chaffActiveTimer > 0.0f; }
	float GetChaffActiveTimer() const { return m_chaffActiveTimer; }
	float GetChaffCooldown() const { return m_chaffCooldown; }
	int GetChaffAmmo() const { return m_chaffAmmo; }
	int GetChaffAmmoMax() const { return m_chaffAmmoMax; }

	int DeployHeatSink();
	bool IsHeatSinkActive() const { return m_heatSinkActiveTimer > 0.0f; }
	float GetHeatSinkActiveTimer() const { return m_heatSinkActiveTimer; }
	float GetHeatSinkCooldown() const { return m_heatSinkCooldown; }
	int GetHeatSinkAmmo() const { return m_heatSinkAmmo; }
	int GetHeatSinkAmmoMax() const { return m_heatSinkAmmoMax; }

	void RestockCountermeasures();
	bool IsEcmJammed() const { return m_ecmJammedTimer > 0.0f; }
	void ApplyEcmJam(float seconds) { m_ecmJammedTimer = std::max(m_ecmJammedTimer, seconds); }

	virtual Missile *SpawnMissile(const MissileDef &missileStats, Body *target);

	enum AlertState { // <enum scope='Ship' name=ShipAlertStatus prefix=ALERT_ public>
		ALERT_NONE,
		ALERT_SHIP_NEARBY,
		ALERT_SHIP_FIRING,
		ALERT_MISSILE_DETECTED,
	};
	AlertState GetAlertState() { return m_alertState; }

	void AIClearInstructions(); // Note: defined in Ship-AI.cpp
	bool AIIsActive() const { return m_curAICmd ? true : false; }
	void AIGetStatusText(char *str); // Note: defined in Ship-AI.cpp

	void AIKamikaze(Body *target); // Note: defined in Ship-AI.cpp
	void AIKill(Ship *target);	   // Note: defined in Ship-AI.cpp
	//void AIJourney(SystemBodyPath &dest);
	void AIDock(SpaceStation *target);		// Note: defined in Ship-AI.cpp
	void AIDepart(SpaceStation *target);	// Note: defined in Ship-AI.cpp
	void AIFlyTo(Body *target);				// Note: defined in Ship-AI.cpp
	void AIOrbit(Body *target, double alt); // Note: defined in Ship-AI.cpp
	void AILand(Planet *target);			// Note: defined in Ship-AI.cpp
	void AIHoldPosition();					// Note: defined in Ship-AI.cpp

	void AIBodyDeleted(const Body *const body){}; // Note: defined in Ship-AI.cpp // todo: signals

	const AICommand *GetAICommand() const { return m_curAICmd; }
	bool IsAIAttacking(const Ship *target) const;

	void PostLoadFixup(Space *space) override;

	const ShipType *GetShipType() const { return m_type; }
	virtual void SetShipType(const ShipType::Id &shipId);

	const SceneGraph::ModelSkin &GetSkin() const { return m_skin; }
	void SetSkin(const SceneGraph::ModelSkin &skin);

	void SetPattern(unsigned int num);

	void SetLabel(const std::string &label) override;
	void SetShipName(const std::string &shipName);

	const std::string &GetShipName() const { return m_shipName; }

	float GetAtmosphericPressureLimit() const;
	float GetPercentShields() const;
	float GetPercentHull() const;
	void SetPercentHull(float);

	void EnterSystem();

	HyperspaceCloud *GetHyperspaceCloud() const { return m_hyperspaceCloud; }

	sigc::signal<void> onDock; // JJ: check what these are for
	sigc::signal<void> onUndock;
	sigc::signal<void> onLanded;

	// mutable because asking to know when state changes is not the same as
	// actually changing state
	mutable sigc::signal<void> onFlavourChanged;

	bool IsInvulnerable() const { return m_invulnerable; }
	void SetInvulnerable(bool b) { m_invulnerable = b; }

	bool IsWanted() const { return m_wanted; }
	void SetWanted(bool wanted, double bounty = 0.0);
	double GetBounty() const { return m_bounty; }

	Sensors *GetSensors() const { return m_sensors.get(); }

	Uint8 GetRelations(Body *other) const; //0=hostile, 50=neutral, 100=ally
	void SetRelations(Body *other, Uint8 percent);

	double GetLandingPosOffset() const { return m_landingMinOffset; }

	Propulsion *GetPropulsion() { return m_propulsion; }
	const Propulsion *GetPropulsion() const { return m_propulsion; }

	// Component Integrity & Subsystem Hit-Zones
	const std::vector<Subsystems::SubsystemNode> &GetSubsystems() const { return m_subsystems; }
	const Subsystems::SubsystemNode *FindSubsystem(const std::string &id) const;
	void EnsureDefaultSubsystems();
	void SetSubsystems(std::vector<Subsystems::SubsystemNode> &&nodes, const std::vector<std::string> &tags = {});
	void SetSubsystemHealthSummary(float thrusterHealth, float hyperdriveHealth, float shieldHealth, float sensorHealth);
	float GetThrusterHealth() const { return m_thrusterHealth; }
	float GetHyperdriveHealth() const { return m_hyperdriveHealth; }
	float GetShieldHealth() const { return m_shieldHealth; }
	float GetSensorHealth() const { return m_sensorHealth; }
	bool AreThrustersDisabled() const { return m_thrusterHealth <= 0.001f || m_thrusterPowerOffline; }
	bool IsHyperdriveOffline() const { return m_hyperdriveHealth <= 0.001f || m_fsdPowerOffline; }
	bool AreSensorsDisabled() const { return m_sensorHealth <= 0.001f || m_sensorPowerOffline; }

	// Black Box Flight Recorder & Diagnostic Tracking
	struct BlackBoxRecord {
		double time;
		vector3d pos;
		vector3d vel;
		double speed;
		double distToStation;
		std::string flightState;
		std::string aiCmd;
		std::string aiTarget;
	};

	struct LastCollisionInfo {
		double time;
		std::string otherLabel;
		std::string surface;
		double relVel;
		vector3d pos;
		bool valid;
	};

	void RecordCollision(const Body *other, const std::string &surface, double relVel);
	static void ClearBlackBoxLog();
	void DumpBlackBoxReport();

protected:
	vector3d CalcAtmosphericForce() const override;

	void SaveToJson(Json &jsonObj, Space *space) override;

	bool AITimeStep(float timeStep); // Called by controller. Returns true if complete

	virtual void SetAlertState(AlertState as);

	virtual void OnStartHyperspaceJumpSurge() {}
	virtual void OnBeforeEnterHyperspace();
	virtual void OnEnterHyperspace();
	virtual void OnEnterSystem();

	SpaceStation *m_dockedWith;
	int m_dockedWithPort;

	float m_ecmRecharge;

	ShipController *m_controller;

	struct HyperspacingOut {
		SystemPath dest;
		// > 0 means active
		float countdown;
		bool now;
		bool waitingForAlign;
		bool isEmergency;
		float jumpSurgeTimer;
		float jumpSurgeDuration;
		double duration;
		LuaRef checks; // A Lua function to check all the conditions before the jump
		HyperdriveSoundsTable sounds;
	} m_hyperspace;

	Propulsion *m_propulsion;
	GunManager *m_gunManager;
	Shields *m_shields;

	float m_lastDamageSound;

	static constexpr float k_damageSoundInterval = 0.75f;

private:
	friend struct ReentryGlowSetupVisitor;
	float GetECMRechargeTime();
	void DoThrusterSounds() const;
	void Init();
	void TestLanded();
	void UpdateAlertState();
	void UpdateFuel(float timeStep);
	void SetShipId(const ShipType::Id &shipId);
	void SetupShields();
	struct ReentryGlowMatPair {
		uint64_t formatHash = 0;
		RefCountedPtr<Graphics::Material> backShellPass;  // CULL_FRONT: far side of shell first
		RefCountedPtr<Graphics::Material> frontShellPass; // CULL_BACK: near side on top
	};
	std::vector<ReentryGlowMatPair> m_reentryGlowMaterials;

	ReentryGlowMatPair *FindOrCreateReentryGlowMats(Graphics::Renderer *r, const Graphics::VertexFormatDesc &vfmt);
	void BindReentryGlowMaterials(bool backShellPass);
	float CalcReentryGlowIntensity() const;
	void EnterHyperspace();
	void InitMaterials();

	bool m_invulnerable;

	static const double DEFAULT_LIFT_TO_DRAG_RATIO;

	static const float DEFAULT_SHIELD_COOLDOWN_TIME;
	float m_shieldCooldown;
	shipstats_t m_stats;
	const ShipType *m_type;
	SceneGraph::ModelSkin m_skin;

	std::unique_ptr<SceneGraph::Model> m_shieldModel;
	std::unique_ptr<SceneGraph::Model> m_reentryGlowModel;
	std::vector<SceneGraph::StaticGeometry *> m_reentryGlowGeoms;

	Sound::Event m_beamLaser[2];

	FlightState m_flightState;
	bool m_testLanded;
	bool m_forceWheelUpdate;
	float m_launchLockTimeout;
	float m_wheelState;
	int m_wheelTransition;

	AlertState m_alertState;
	double m_lastAlertUpdate;
	double m_lastFiringAlert;
	bool m_shipNear;
	bool m_shipFiring;
	bool m_missileDetected;

	HyperspaceCloud *m_hyperspaceCloud;

	AICommand *m_curAICmd;

	double m_landingMinOffset; // offset from the centre of the ship used during docking

	int m_dockedWithIndex; // deserialisation

	SceneGraph::Animation *m_landingGearAnimation;
	std::unique_ptr<NavLights> m_navLights;
	std::unique_ptr<ShipLights> m_shipLights;
	std::unique_ptr<SupercruiseController> m_supercruise;
	std::unique_ptr<SublightBooster> m_sublightBooster;
	bool m_beaconsEnabled = true;
	bool m_forwardLightsEnabled = false;
	bool m_landingLightsEnabled = false;
	Visibility::TransponderState m_transponder;

	std::unique_ptr<Sensors> m_sensors;
	std::unordered_map<Body *, Uint8> m_relationsMap;

	std::string m_shipName;
	bool m_wanted = false;
	double m_bounty = 0.0;

	double m_hydrogenScoopedAccumulator = 0;

	double m_latestSpawnTime = 0.0;

	ThrusterExhaustSpawner m_exhaustSpawner;
	void SpawnThrusterExhaustParticles(float timeStep);

	std::deque<CargoBody *> m_cargoSpawnQueue;

	std::vector<Subsystems::SubsystemNode> m_subsystems;
	float m_thrusterHealth = 1.0f;
	float m_hyperdriveHealth = 1.0f;
	float m_shieldHealth = 1.0f;
	float m_sensorHealth = 1.0f;

	// Hardpoints, Power-Budget Offline State & Countermeasures
	bool m_hardpointsDeployed = false;
	float m_hardpointDeployProgress = 0.0f;

	bool m_fsdPowerOffline = false;
	bool m_shieldPowerOffline = false;
	bool m_ecmPowerOffline = false;
	bool m_pointDefensePowerOffline = false;
	bool m_chaffPowerOffline = false;
	bool m_heatSinkPowerOffline = false;
	bool m_thrusterPowerOffline = false;
	bool m_sensorPowerOffline = false;
	float m_shieldPowerMult = 1.0f;
	float m_reactorThermalMult = 1.0f;
	float m_poweredDrawMW = 0.0f;

	float m_chaffActiveTimer = 0.0f;
	float m_chaffCooldown = 0.0f;
	int m_chaffAmmo = 0;
	int m_chaffAmmoMax = 0;

	float m_heatSinkActiveTimer = 0.0f;
	float m_heatSinkCooldown = 0.0f;
	int m_heatSinkAmmo = 0;
	int m_heatSinkAmmoMax = 0;

	float m_pointDefenseCooldown = 0.0f;
	float m_ecmJammedTimer = 0.0f;

	LastCollisionInfo m_lastCollision;
	std::string m_lastAttackerLabel;
	std::deque<BlackBoxRecord> m_blackBox;
	double m_blackBoxRecordTimer;

public:
	// FIXME: these methods are deprecated; all calls should use the propulsion object directly.
	void ClearAngThrusterState() { m_propulsion->ClearAngThrusterState(); }
	void ClearLinThrusterState() { m_propulsion->ClearLinThrusterState(); }
	double GetAccelFwd() { return m_propulsion->GetAccelFwd(); }
	void SetAngThrusterState(const vector3d &levels) { m_propulsion->SetAngThrusterState(levels); }
	double GetFuel() const { return m_propulsion->GetFuel(); }
	double GetAccel(Thruster thruster) const { return m_propulsion->GetAccel(thruster); }
	void SetFuel(const double f) { m_propulsion->SetFuel(f); }
	void SetFuelReserve(const double f) { m_propulsion->SetFuelReserve(f); }

	bool AIMatchVel(const vector3d &vel, const vector3d &powerLimit = vector3d(1.0)) { return m_propulsion->AIMatchVel(vel, powerLimit); }
	double AIFaceDirection(const vector3d &dir, double av = 0) { return m_propulsion->AIFaceDirection(dir, av); }
	void SetThrusterState(int axis, double level) { return m_propulsion->SetLinThrusterState(axis, level); }
	void AIMatchAngVelObjSpace(const vector3d &desiredAngVel, const vector3d &powerLimit = vector3d(1.0), bool ignoreZeroValues = false)
	{
		m_propulsion->AIMatchAngVelObjSpace(desiredAngVel, powerLimit, ignoreZeroValues);
	}
};

#endif /* _SHIP_H */
