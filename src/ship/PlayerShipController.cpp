// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "PlayerShipController.h"
#include "Frame.h"
#include "Game.h"
#include "GameConfig.h"
#include "GameSaveError.h"
#include "Input.h"
#include "Json.h"
#include "Pi.h"
#include "Player.h"
#include <SDL_keycode.h>
#ifdef __ANDROID__
#include <SDL.h>
#include <SDL_sensor.h>
#endif
#include "Ship.h"
#include "Space.h"
#include "SystemView.h"
#include "WorldView.h"
#include "pigui/PiGui.h"
#include "lua/LuaObject.h"
#include "planet/AsteroidBeltField.h"
#include "ship/GunManager.h"
#include "ship/ShipController.h"
#include "ship/ShipViewController.h"
#include "ship/SublightBooster.h"
#include "ship/SupercruiseController.h"
#include "ship/Visibility.h"
#include "sound/Sound.h"
#include "Sensors.h"

#include <algorithm>

// so that we can summarize the controller action from all subsystems
struct PlayerShipController::TotalDesiredAction {
	vector3d desiredLinear = {};  // in ship's frame
	vector3d desiredAngular = {}; // in ship's local space
	vector3d angPower = vector3d(1.0);
	vector3d linPower = vector3d(1.0);
	// true means that desiredLinear contains speed, false means thrust
	bool desireLinVel = false;
	// false means that zero desireAngVel components are to be ignored
	// used for rotation damping off
	bool desireAngVelFull = false;
};

// static functions with access to private class members
struct PlayerShipController::Util {

	template <class T>
	static T sign(const T &val)
	{
		return (val > 0) - (val < 0);
	};

	// the speed of the ship at which it will be 'stationary' in the selected follow mode
	static vector3d GetFollowBaseVelocity(const PlayerShipController &c)
	{
		assert(c.m_flightControlState == CONTROL_FIXSPEED);
		vector3d refVel(0.0);
		if (c.m_followTarget) {
			refVel += c.m_followTarget->GetVelocityRelTo(c.m_ship->GetFrame());
			if (c.m_followMode == FOLLOW_ORI) {
				auto frm = Pi::player->GetFrame();
				auto pos = Pi::player->GetPosition();
				auto tpos = c.m_followTarget->GetPositionRelTo(frm);
				auto rvel = c.m_followTarget->GetAngVelocity();
				// need to calculate the tangential speed at the point where we are
				auto tvel = rvel.Cross(pos - tpos);
				refVel += tvel;
			}
		} else if (c.m_ship && c.m_ship->GetFlightState() == Ship::FLYING && Pi::game && Pi::game->GetSpace()) {
			if (const AsteroidBeltField *beltField = Pi::game->GetSpace()->GetAsteroidBeltField()) {
				vector3d beltVel;
				if (beltField->ComputeLocalBeltOrbitalVelocity(c.m_ship->GetFrame(), c.m_ship->GetPosition(), beltVel))
					return beltVel;
			}
		}
		return refVel;
	}

	// if we crossed 0 on change, set the flag and set cruise speed to 0
	// (made to stop at 0)
	static void ChangeCruiseSpeedConstrained(PlayerShipController &c, double delta)
	{
		double oldSpeed = c.m_cruiseSpeed;
		c.ChangeCruiseSpeed(delta);
		bool cross_0 = (((oldSpeed < 0.0) && (c.m_cruiseSpeed >= 0.0)) ||
			((oldSpeed > 0.0) && (c.m_cruiseSpeed <= 0.0)));
		if (cross_0) {
			c.m_stickySpeedKey = true;
			c.m_cruiseSpeed = 0.0;
		}
		// limit to light speed always
		double light_speed = 300000000;
		c.m_cruiseSpeed = Clamp(c.m_cruiseSpeed, -light_speed, light_speed);
	}

	static void SetCruiseSpeedFromActualVelocity(PlayerShipController &c)
	{
		vector3d shipVel = c.m_ship->GetVelocity() - GetFollowBaseVelocity(c);
		double speed;
		if (c.m_cruiseDirection == CRUISE_FWD) {
			speed = shipVel.Dot(-c.m_ship->GetOrient().VectorZ());
		} else { // CRUISE_UP
			speed = shipVel.Dot(c.m_ship->GetOrient().VectorY());
		}
		ChangeCruiseSpeedConstrained(c, speed - c.m_cruiseSpeed);
	}

	// substitute for AIFaceDirection, if we want to combine this action with other rotational needs
	static vector3d NeededAngVelocityToFaceDirection(PlayerShipController &c, const float timeStep, const vector3d &dir, const vector3d &angPower)
	{
		vector3d rot_vel(0.0);
		auto ship_dir = -c.m_ship->GetOrient().VectorZ();
		auto want_rot = abs(acos(dir.Dot(ship_dir)));
		// just take the smallest, thiese can be different if the user pokes the joystick
		double thrustPower = std::min({ angPower.x, angPower.y, angPower.z });
		if (want_rot > 0.00001) {
			auto max_accel = c.m_ship->GetShipType()->angThrust / c.m_ship->GetAngularInertia() * thrustPower;
			auto good_speed = sqrt(2 * max_accel * want_rot) * 0.95;
			auto frame_speed = want_rot / timeStep;
			auto tot_speed = std::min(good_speed, frame_speed / 2);
			// this cross product often becomes all-zeros (ship_dir coincides with requested dir)
			// NormalizedSafe is crucial there to avoid NaN poisoning
			rot_vel = (ship_dir.Cross(dir) * c.m_ship->GetOrient()).NormalizedSafe() * tot_speed;
		}
		return rot_vel;
	};

	static void LimitActualSpeed(PlayerShipController &c, const float timeStep, TotalDesiredAction &outParams)
	{
		if (!c.m_speedLimiterActive) return; // limiter is off
		if (c.m_ship->GetSublightBooster() && c.m_ship->GetSublightBooster()->IsActive()) return;
		// external forces and forces from thrusters
		vector3d &levels = outParams.desiredLinear; // assume that desiredLinear is a thrust
		vector3d f = levels * c.m_ship->GetPropulsion()->GetThrust(levels);
		f = c.m_ship->GetOrient() * f;
		f += c.m_ship->GetExternalForce();
		// have to predict the speed in the next frame, otherwise external forces
		// can cause flashes of thrusters
		// it also allows you to limit if the thrust increases speed, and release
		// if the thrust decreases speed
		vector3d nextFrameVel = c.m_ship->GetVelocity() + f * (timeStep / c.m_ship->GetMass());
		if (nextFrameVel.Length() > c.m_speedLimit) {
			// the limiter works - maintain the current speed
			outParams.desireLinVel = true; // now desiredLinear contains the velocity
			outParams.desiredLinear = nextFrameVel.Normalized() * (std::max(0.0, c.m_speedLimit));
		}
	}
};

REGISTER_INPUT_BINDING(PlayerShipController)
{
	using namespace InputBindings;
	using B = GamepadButtonId;
	using A = GamepadAxisId;
	auto controlsPage = Pi::input->GetBindingPage("ShipControls");

	auto weaponsGroup = controlsPage->GetBindingGroup("Weapons");
	input->AddActionBinding("BindTargetObject", weaponsGroup, Action({ SDLK_y }, {}, { KeyBinding::Gamepad(B::South) }));
	input->AddActionBinding("BindClearNavTarget", weaponsGroup, Action({ SDLK_y, SDLK_LSHIFT }));
	input->AddActionBinding("BindCycleHostiles", weaponsGroup, Action({ SDLK_t }, {}, { KeyBinding::Gamepad(B::DpadRight), KeyBinding::Gamepad(B::South) }));
	input->AddActionBinding("BindSelectHighestThreat", weaponsGroup, Action({}, {}, { KeyBinding::Gamepad(B::DpadDown), KeyBinding::Gamepad(B::South) }));
	input->AddActionBinding("BindClearCombatTarget", weaponsGroup, Action({ SDLK_t, SDLK_LSHIFT }));
	input->AddActionBinding("BindCycleTargetsNext", weaponsGroup, Action({ SDLK_g }, {}, { KeyBinding::Gamepad(B::DpadLeft), KeyBinding::Gamepad(B::South) }));
	input->AddActionBinding("BindCycleTargetsPrev", weaponsGroup, Action({ SDLK_h }));
	input->AddActionBinding("BindCycleSubsystemsNext", weaponsGroup, Action({ SDLK_RIGHTBRACKET }, { SDLK_z }, { KeyBinding::Gamepad(B::DpadUp), KeyBinding::Gamepad(B::South) }));
	input->AddActionBinding("BindCycleSubsystemsPrev", weaponsGroup, Action({ SDLK_LEFTBRACKET }));
	input->AddActionBinding("BindPrimaryFire", weaponsGroup, Action({ SDLK_SPACE }, {}, { KeyBinding::Gamepad(B::R2) }));
	input->AddActionBinding("BindSecondaryFire", weaponsGroup, Action({ SDLK_m }, {}, { KeyBinding::Gamepad(B::L2) }));
	input->AddActionBinding("BindCycleFireGroupNext", weaponsGroup, Action({}, {}, { KeyBinding::Gamepad(B::R1), KeyBinding::Gamepad(B::West) }));
	input->AddActionBinding("BindCycleFireGroupPrev", weaponsGroup, Action({}, {}, { KeyBinding::Gamepad(B::L1), KeyBinding::Gamepad(B::West) }));
	input->AddActionBinding("BindToggleHardpoints", weaponsGroup, Action({ SDLK_QUOTE }, { SDLK_u, SDLK_LSHIFT }, { KeyBinding::Gamepad(B::West) }));
	input->AddActionBinding("BindDeployChaff", weaponsGroup, Action({ SDLK_c, SDLK_LSHIFT }, {}, { KeyBinding::Gamepad(B::L2), KeyBinding::Gamepad(B::East) }));
	input->AddActionBinding("BindDeployHeatSink", weaponsGroup, Action({ SDLK_v, SDLK_LSHIFT }, {}, { KeyBinding::Gamepad(B::R2), KeyBinding::Gamepad(B::East) }));
	input->AddActionBinding("BindTriggerECM", weaponsGroup, Action({ SDLK_e, SDLK_LSHIFT }, {}, { KeyBinding::Gamepad(B::R1), KeyBinding::Gamepad(B::East) }));
	input->AddActionBinding("BindCycleTurretMode", weaponsGroup, Action({ SDLK_r, SDLK_LSHIFT }));

	auto flightGroup = controlsPage->GetBindingGroup("ShipOrient");
	input->AddAxisBinding("BindAxisPitch", flightGroup, Axis({}, { SDLK_k }, { SDLK_i }).WithPad(JoyAxis::Gamepad(A::LeftY, -1)));
	input->AddAxisBinding("BindAxisYaw", flightGroup, Axis({}, { SDLK_u }, { SDLK_o }).WithPad(JoyAxis::Gamepad(A::LeftX, 1)));
	input->AddAxisBinding("BindAxisRoll", flightGroup, Axis({}, { SDLK_q }, { SDLK_e }).WithPad(JoyAxis::Gamepad(A::RightX, 1)));
	input->AddActionBinding("BindKillRot", flightGroup, Action({ SDLK_p }, { SDLK_x }, { KeyBinding::Gamepad(B::DpadDown) }));
	input->AddActionBinding("BindToggleRotationDamping", flightGroup, Action({ SDLK_c }, {}, { KeyBinding::Gamepad(B::DpadUp), KeyBinding::Gamepad(B::East) }));
	input->AddActionBinding("BindToggleShipLights", flightGroup, Action({}, {}, { KeyBinding::Gamepad(B::DpadLeft), KeyBinding::Gamepad(B::East) }));

	auto thrustGroup = controlsPage->GetBindingGroup("ManualControl");
	input->AddAxisBinding("BindAxisThrustForward", thrustGroup, Axis({}, { SDLK_w }, { SDLK_s }));
	input->AddAxisBinding("BindAxisThrustUp", thrustGroup, Axis({}, { SDLK_r }, { SDLK_f }).WithPad(JoyAxis::Gamepad(A::RightY, 1)));
	input->AddAxisBinding("BindAxisThrustLeft", thrustGroup, Axis({}, { SDLK_a }, { SDLK_d }));
	input->AddActionBinding("BindThrustLowPower", thrustGroup, Action({ SDLK_LSHIFT }));

	auto speedGroup = controlsPage->GetBindingGroup("SpeedControl");
	input->AddAxisBinding("BindSpeedControl", speedGroup, Axis({}, { SDLK_RETURN }, { SDLK_RSHIFT }).WithPad({}, { KeyBinding::Gamepad(B::R1) }, { KeyBinding::Gamepad(B::L1) }));
	input->AddActionBinding("BindThrottleZeroOr75", speedGroup, Action({}, {}, { KeyBinding::Gamepad(B::L2), KeyBinding::Gamepad(B::North) }));
	input->AddActionBinding("BindToggleCruise", speedGroup, Action({ SDLK_v }, {}, { KeyBinding::Gamepad(B::DpadUp) }));
	input->AddActionBinding("BindToggleSpeedLimiter", speedGroup, Action({ SDLK_l, SDLK_RALT }));
	input->AddActionBinding("BindToggleSupercruise", speedGroup, Action({ SDLK_j }, {}, { KeyBinding::Gamepad(B::DpadDown), KeyBinding::Gamepad(B::North) }));
	input->AddActionBinding("BindFrameShiftDrive", speedGroup, Action({}, {}, { KeyBinding::Gamepad(B::North) }));
	input->AddActionBinding("BindToggleTransponder", speedGroup, Action({ SDLK_BACKSLASH }, {}, { KeyBinding::Gamepad(B::L1), KeyBinding::Gamepad(B::East) }));
	input->AddActionBinding("BindSublightBoost", speedGroup, Action({ SDLK_LALT }));
	input->AddActionBinding("BindSublightBoostToggle", speedGroup, Action({}, {}, { KeyBinding::Gamepad(B::East) }));
	input->AddActionBinding("BindTriggerBoostCell", speedGroup, Action({ SDLK_SEMICOLON }, { SDLK_LALT, SDLK_LSHIFT }));

	auto landingGroup = controlsPage->GetBindingGroup("LandingControl");
	input->AddActionBinding("BindToggleLandingGear", landingGroup, Action({ SDLK_n }, {}, { KeyBinding::Gamepad(B::DpadDown), KeyBinding::Gamepad(B::East) }));
	input->AddAxisBinding("BindControlLandingGear", landingGroup, Axis());
	input->AddAxisBinding("BindLandingThrustLeft", landingGroup, Axis().WithPad(JoyAxis::Gamepad(A::RightX, 1)));
	input->AddAxisBinding("BindLandingThrustUp", landingGroup, Axis().WithPad(JoyAxis::Gamepad(A::RightY, 1)));
	input->AddAxisBinding("BindLandingThrustForward", landingGroup, Axis());
	input->AddAxisBinding("BindLandingPitch", landingGroup, Axis());
	input->AddAxisBinding("BindLandingYaw", landingGroup, Axis());
	input->AddAxisBinding("BindLandingRoll", landingGroup, Axis());
}

PlayerShipController::PlayerShipController() :
	ShipController(),
	InputBindings(Pi::input),
	m_combatTarget(0),
	m_navTarget(0),
	m_followTarget(0),
	m_invertMouse(false),
	m_mouseActive(false),
	m_disableMouseFacing(false),
	m_rotationDamping(true),
	m_mouseX(0.0),
	m_mouseY(0.0),
	m_cruiseSpeed(0.0),
	m_flightControlState(CONTROL_MANUAL),
	m_lowThrustPower(0.25), // note: overridden by the default value in GameConfig.cpp (DefaultLowThrustPower setting)
	m_mouseDir(0.0)
{
	const float deadzone = Pi::config->Float("JoystickDeadzone");
	m_joystickDeadzone = Clamp(deadzone, 0.01f, 1.0f); // do not use (deadzone * deadzone) as values are 0<>1 range, aka: 0.1 * 0.1 = 0.01 or 1% deadzone!!! Not what player asked for!
	m_fovY = Pi::config->Float("FOVVertical");
	m_lowThrustPower = Pi::config->Float("DefaultLowThrustPower");
	m_aimingSens = Pi::config->Float("AimSensitivity", 1.0f);

	InputBindings.RegisterBindings();
	Pi::input->AddInputFrame(&InputBindings);

	m_connRotationDampingToggleKey = InputBindings.toggleRotationDamping->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::ToggleRotationDamping));

	m_fireMissileKey = InputBindings.secondaryFire->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::FireMissile));

	m_toggleCruise = InputBindings.toggleCruise->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::ToggleCruise));

	m_throttleZeroOr75 = InputBindings.throttleZeroOr75->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::ThrottleZeroOr75));

	m_toggleSpeedLimiter = InputBindings.toggleSpeedLimiter->onPressed.connect(
		[this]() {
			this->SetSpeedLimiterActive(!this->IsSpeedLimiterActive());
		});

	m_toggleSupercruise = InputBindings.toggleSupercruise->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::ToggleSupercruise));

	m_frameShiftDrive = InputBindings.frameShiftDrive->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::TriggerFrameShiftDrive));

	m_toggleTransponder = InputBindings.toggleTransponder->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::ToggleTransponder));

	m_toggleShipLights = InputBindings.toggleShipLights->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::ToggleShipLights));

	m_sublightBoostToggle = InputBindings.sublightBoostToggle->onPressed.connect(
		[this]() {
			if (m_boostLatched) {
				m_boostLatched = false;
				return;
			}
			if (!m_ship || this->AreControlsLocked() || m_ship->GetFlightState() != Ship::FLYING)
				return;
			SublightBooster *b = m_ship->GetSublightBooster();
			if (!b || b->IsOverheated())
				return;
			if (b->GetCapacitor() > 0.05f || b->GetOverdriveTimer() > 0.0f) {
				m_boostLatched = true;
			}
		});

	m_triggerBoostCell = InputBindings.triggerBoostCell->onPressed.connect(
		[this]() {
			if (m_ship && m_ship->GetSublightBooster() && !this->AreControlsLocked()) {
				m_ship->GetSublightBooster()->TriggerBoostCell();
			}
		});

	m_selectTarget = InputBindings.targetObject->onPressed.connect (
		sigc::mem_fun(this, &PlayerShipController::SelectTarget));

	m_clearNavTarget = InputBindings.clearNavTarget->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::ClearNavTarget));

	m_cycleHostiles = InputBindings.cycleHostiles->onPressed.connect (
		sigc::mem_fun(this, &PlayerShipController::CycleHostiles));

	m_selectHighestThreat = InputBindings.selectHighestThreat->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::SelectHighestThreat));

	m_clearCombatTarget = InputBindings.clearCombatTarget->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::ClearCombatTarget));

	m_cycleTargetsNext = InputBindings.cycleTargetsNext->onPressed.connect(
		[this]() { this->CycleTargets(1); });

	m_cycleTargetsPrev = InputBindings.cycleTargetsPrev->onPressed.connect(
		[this]() { this->CycleTargets(-1); });

	m_cycleSubsystemsNext = InputBindings.cycleSubsystemsNext->onPressed.connect(
		[this]() { this->CycleSubsystems(1); });

	m_cycleSubsystemsPrev = InputBindings.cycleSubsystemsPrev->onPressed.connect(
		[this]() { this->CycleSubsystems(-1); });

	m_cycleFireGroupNext = InputBindings.cycleFireGroupNext->onPressed.connect(
		[this]() { this->CycleFireGroup(1); });

	m_cycleFireGroupPrev = InputBindings.cycleFireGroupPrev->onPressed.connect(
		[this]() { this->CycleFireGroup(-1); });

	m_toggleLandingGear = InputBindings.toggleLandingGear->onPressed.connect(
		sigc::mem_fun(this, &PlayerShipController::OnToggleLandingGear));

	m_toggleHardpoints = InputBindings.toggleHardpoints->onPressed.connect(
		[this]() {
			if (!m_ship || this->AreControlsLocked()) return;
			const bool deployed = m_ship->ToggleHardpoints();
			if (SupercruiseController *sc = m_ship->GetSupercruise()) {
				sc->ShowStatusMessage(deployed ? "HARDPOINTS DEPLOYED" : "HARDPOINTS RETRACTED", 2.5f);
			}
		});

	m_deployChaff = InputBindings.deployChaff->onPressed.connect(
		[this]() {
			if (!m_ship || this->AreControlsLocked()) return;
			const int res = m_ship->DeployChaff();
			if (SupercruiseController *sc = m_ship->GetSupercruise()) {
				if (res == Ship::CM_OK) {
					char buf[64];
					snprintf(buf, sizeof(buf), "CHAFF DEPLOYED (%d/%d)", m_ship->GetChaffAmmo(), m_ship->GetChaffAmmoMax());
					sc->ShowStatusMessage(buf, 2.5f);
				} else if (res == Ship::CM_NO_AMMO) {
					sc->ShowStatusMessage("CHAFF LAUNCHER EMPTY", 2.5f);
				} else if (res == Ship::CM_UNPOWERED) {
					sc->ShowStatusMessage("CHAFF UNPOWERED", 2.5f);
				} else if (res == Ship::CM_RECHARGING) {
					sc->ShowStatusMessage("CHAFF RELOADING", 1.8f);
				}
			}
		});

	m_deployHeatSink = InputBindings.deployHeatSink->onPressed.connect(
		[this]() {
			if (!m_ship || this->AreControlsLocked()) return;
			const int res = m_ship->DeployHeatSink();
			if (SupercruiseController *sc = m_ship->GetSupercruise()) {
				if (res == Ship::CM_OK) {
					char buf[64];
					snprintf(buf, sizeof(buf), "HEAT SINK EJECTED (%d/%d)", m_ship->GetHeatSinkAmmo(), m_ship->GetHeatSinkAmmoMax());
					sc->ShowStatusMessage(buf, 2.5f);
				} else if (res == Ship::CM_NO_AMMO) {
					sc->ShowStatusMessage("HEAT SINK LAUNCHER EMPTY", 2.5f);
				} else if (res == Ship::CM_UNPOWERED) {
					sc->ShowStatusMessage("HEAT SINK UNPOWERED", 2.5f);
				} else if (res == Ship::CM_RECHARGING) {
					sc->ShowStatusMessage("HEAT SINK RELOADING", 1.8f);
				}
			}
		});

	m_triggerECM = InputBindings.triggerECM->onPressed.connect(
		[this]() {
			if (!m_ship || this->AreControlsLocked()) return;
			const Ship::ECMResult res = m_ship->UseECM();
			if (SupercruiseController *sc = m_ship->GetSupercruise()) {
				if (res == Ship::ECM_ACTIVATED) {
					sc->ShowStatusMessage("ECM PULSE DISCHARGED", 2.5f);
				} else if (res == Ship::ECM_RECHARGING) {
					sc->ShowStatusMessage(m_ship->IsEcmPowerOffline() ? "ECM UNPOWERED" : "ECM RECHARGING", 2.0f);
				}
			}
		});

	m_cycleTurretMode = InputBindings.cycleTurretMode->onPressed.connect(
		[this]() {
			if (!m_ship || this->AreControlsLocked()) return;
			GunManager *gm = m_ship->GetComponent<GunManager>();
			if (!gm) return;
			const uint8_t mode = gm->CycleTurretMode();
			static const char *MODE_NAMES[] = { "TARGET ONLY", "FIRE AT WILL", "FORWARD ONLY", "HOLD FIRE" };
			if (SupercruiseController *sc = m_ship->GetSupercruise()) {
				char buf[64];
				snprintf(buf, sizeof(buf), "TURRETS: %s", MODE_NAMES[Clamp(int(mode), 0, 3)]);
				sc->ShowStatusMessage(buf, 2.5f);
			}
		});
}

void PlayerShipController::InputBinding::RegisterBindings()
{
	targetObject = AddAction("BindTargetObject");
	clearNavTarget = AddAction("BindClearNavTarget");
	cycleHostiles = AddAction("BindCycleHostiles");
	selectHighestThreat = AddAction("BindSelectHighestThreat");
	clearCombatTarget = AddAction("BindClearCombatTarget");
	cycleTargetsNext = AddAction("BindCycleTargetsNext");
	cycleTargetsPrev = AddAction("BindCycleTargetsPrev");
	cycleSubsystemsNext = AddAction("BindCycleSubsystemsNext");
	cycleSubsystemsPrev = AddAction("BindCycleSubsystemsPrev");
	primaryFire = AddAction("BindPrimaryFire");
	secondaryFire = AddAction("BindSecondaryFire");
	cycleFireGroupNext = AddAction("BindCycleFireGroupNext");
	cycleFireGroupPrev = AddAction("BindCycleFireGroupPrev");
	toggleHardpoints = AddAction("BindToggleHardpoints");
	deployChaff = AddAction("BindDeployChaff");
	deployHeatSink = AddAction("BindDeployHeatSink");
	triggerECM = AddAction("BindTriggerECM");
	cycleTurretMode = AddAction("BindCycleTurretMode");

	pitch = AddAxis("BindAxisPitch");
	yaw = AddAxis("BindAxisYaw");
	roll = AddAxis("BindAxisRoll");

	killRot = AddAction("BindKillRot");
	toggleRotationDamping = AddAction("BindToggleRotationDamping");
	toggleShipLights = AddAction("BindToggleShipLights");

	thrustForward = AddAxis("BindAxisThrustForward");
	thrustLeft = AddAxis("BindAxisThrustLeft");
	thrustUp = AddAxis("BindAxisThrustUp");
	thrustLowPower = AddAction("BindThrustLowPower");

	speedControl = AddAxis("BindSpeedControl");
	throttleZeroOr75 = AddAction("BindThrottleZeroOr75");
	toggleCruise = AddAction("BindToggleCruise");
	toggleSpeedLimiter = AddAction("BindToggleSpeedLimiter");
	toggleSupercruise = AddAction("BindToggleSupercruise");
	frameShiftDrive = AddAction("BindFrameShiftDrive");
	toggleTransponder = AddAction("BindToggleTransponder");
	sublightBoost = AddAction("BindSublightBoost");
	sublightBoostToggle = AddAction("BindSublightBoostToggle");
	triggerBoostCell = AddAction("BindTriggerBoostCell");

	toggleLandingGear = AddAction("BindToggleLandingGear");
	controlLandingGear = AddAxis("BindControlLandingGear");
	landingThrustLeft = AddAxis("BindLandingThrustLeft");
	landingThrustUp = AddAxis("BindLandingThrustUp");
	landingThrustForward = AddAxis("BindLandingThrustForward");
	landingPitch = AddAxis("BindLandingPitch");
	landingYaw = AddAxis("BindLandingYaw");
	landingRoll = AddAxis("BindLandingRoll");
}

PlayerShipController::~PlayerShipController()
{
#ifdef __ANDROID__
	if (m_gyroSensor) {
		SDL_SensorClose(static_cast<SDL_Sensor *>(m_gyroSensor));
		m_gyroSensor = nullptr;
	}
#endif
	Pi::input->RemoveInputFrame(&InputBindings);
}

void PlayerShipController::SetTouchFlightInput(float pitch, float yaw, float roll, float thrFwd, float thrUp, float thrLeft, bool primaryFire, bool boostHeld)
{
	m_touchInput.pitch = Clamp(pitch, -1.0f, 1.0f);
	m_touchInput.yaw = Clamp(yaw, -1.0f, 1.0f);
	m_touchInput.roll = Clamp(roll, -1.0f, 1.0f);
	m_touchInput.thrustFwd = Clamp(thrFwd, -1.0f, 1.0f);
	m_touchInput.thrustUp = Clamp(thrUp, -1.0f, 1.0f);
	m_touchInput.thrustLeft = Clamp(thrLeft, -1.0f, 1.0f);
	m_touchInput.primaryFire = primaryFire;
	m_touchInput.boostHeld = boostHeld;
	m_touchInput.active = true;
}

void PlayerShipController::ClearTouchFlightInput()
{
	m_touchInput = TouchFlightInput{};
	m_touchAimActive = false;
	m_touchAimDx = 0.0f;
	m_touchAimDy = 0.0f;
}

void PlayerShipController::SetCruiseSpeed(double speed)
{
	if (!m_ship || !Pi::game || Pi::game->IsPaused() || Pi::player->IsDead() || !InputBindings.active)
		return;
	if (m_ship->GetFlightState() == Ship::SUPERCRUISE)
		return;
	if (m_ship->GetFlightState() == Ship::UNDOCKING && std::fabs(speed) > 1.0)
		m_ship->TakeoverUndocking();
	if (AreControlsLocked() || m_ship->GetFlightState() != Ship::FLYING)
		return;
	if (m_flightControlState != CONTROL_FIXSPEED) {
		m_cruiseDirection = CRUISE_FWD;
		SetFlightControlState(CONTROL_FIXSPEED);
	} else if (m_cruiseDirection == CRUISE_UP && speed > 1.0) {
		SetCruiseDirection(CRUISE_FWD);
	}
	if (m_speedLimiterActive && !(m_ship->GetSublightBooster() && m_ship->GetSublightBooster()->IsActive()))
		speed = Clamp(speed, -m_speedLimit, m_speedLimit);
	m_cruiseSpeed = Clamp(speed, -300000000.0, 300000000.0);
	m_stickySpeedKey = false;
}

void PlayerShipController::SetTouchAimActive(bool active)
{
	if (active && !m_touchAimActive && m_ship && !m_disableMouseFacing) {
		matrix3x3d rot = m_ship->GetOrientRelTo(Frame::GetFrame(m_ship->GetFrame())->GetNonRotFrame());
		m_mouseDir = -rot.VectorZ();
		m_touchAimDx = 0.0f;
		m_touchAimDy = 0.0f;
		if (m_followTarget && m_followMode == FOLLOW_ORI)
			m_followTargetPrevOrient = m_followTarget->GetOrient();
	}
	if (!active) {
		m_touchAimDx = 0.0f;
		m_touchAimDy = 0.0f;
	}
	m_touchAimActive = active;
}

void PlayerShipController::AddTouchAimDelta(float dxNorm, float dyNorm)
{
	if (m_touchAimActive) {
		m_touchAimDx += dxNorm;
		m_touchAimDy += dyNorm;
	}
}

void PlayerShipController::SetGyroAimEnabled(bool enabled)
{
	if (m_gyroAimEnabled == enabled)
		return;
	m_gyroAimEnabled = enabled;
#ifdef __ANDROID__
	if (enabled) {
		if (!m_gyroSensor) {
			if (SDL_InitSubSystem(SDL_INIT_SENSOR) == 0) {
				const int numSensors = SDL_NumSensors();
				for (int i = 0; i < numSensors; ++i) {
					if (SDL_SensorGetDeviceType(i) == SDL_SENSOR_GYRO) {
						m_gyroSensor = SDL_SensorOpen(i);
						break;
					}
				}
			}
		}
		if (!m_gyroSensor) {
			m_gyroAimEnabled = false;
		}
	} else if (m_gyroSensor) {
		SDL_SensorClose(static_cast<SDL_Sensor *>(m_gyroSensor));
		m_gyroSensor = nullptr;
	}
#else
	(void)enabled;
#endif
}

void PlayerShipController::SaveToJson(Json &jsonObj, Space *space)
{
	Json playerShipControllerObj({}); // Create JSON object to contain player ship controller data.
	playerShipControllerObj["flight_control_state"] = m_flightControlState;
	playerShipControllerObj["cruise_speed"] = m_cruiseSpeed;
	playerShipControllerObj["cruise_direction"] = m_cruiseDirection;
	playerShipControllerObj["speed_limit"] = m_speedLimit;
	playerShipControllerObj["speed_limiter_active"] = m_speedLimiterActive;
	playerShipControllerObj["follow_mode"] = m_followMode;
	playerShipControllerObj["low_thrust_power"] = m_lowThrustPower;
	playerShipControllerObj["rotation_damping"] = m_rotationDamping;
	playerShipControllerObj["index_for_combat_target"] = space->GetIndexForBody(m_combatTarget);
	playerShipControllerObj["index_for_nav_target"] = space->GetIndexForBody(m_navTarget);
	playerShipControllerObj["index_for_follow_target"] = space->GetIndexForBody(m_followTarget);
	jsonObj["player_ship_controller"] = playerShipControllerObj; // Add player ship controller object to supplied object.
}

void PlayerShipController::LoadFromJson(const Json &jsonObj)
{
	try {
		Json playerShipControllerObj = jsonObj["player_ship_controller"];

		m_flightControlState = playerShipControllerObj["flight_control_state"];
		m_cruiseSpeed = playerShipControllerObj.value("cruise_speed", 0.0);
		m_cruiseDirection = playerShipControllerObj.value("cruise_direction", CRUISE_FWD);
		m_speedLimit = playerShipControllerObj.value("speed_limit", 0.0);
		m_speedLimiterActive = playerShipControllerObj.value("speed_limiter_active", false);
		m_followMode = playerShipControllerObj.value("follow_mode", FOLLOW_POS);
		m_lowThrustPower = playerShipControllerObj["low_thrust_power"];
		m_rotationDamping = playerShipControllerObj["rotation_damping"];
		//figure out actual bodies in PostLoadFixup - after Space body index has been built
		m_combatTargetIndex = playerShipControllerObj["index_for_combat_target"];
		m_navTargetIndex = playerShipControllerObj["index_for_nav_target"];
		m_followTargetIndex = playerShipControllerObj.value("index_for_follow_target", SDL_MAX_UINT32);
	} catch (Json::type_error &) {
		throw SavedGameCorruptException();
	}
}

void PlayerShipController::PostLoadFixup(Space *space)
{
	m_combatTarget = space->GetBodyByIndex(m_combatTargetIndex);
	m_navTarget = space->GetBodyByIndex(m_navTargetIndex);
	SetFollowTarget(space->GetBodyByIndex(m_followTargetIndex));
}

void PlayerShipController::FlightAssist(const float timeStep, TotalDesiredAction &outParams)
{

	// in other modes it doesn't make sense (yet?)
	assert(m_flightControlState == CONTROL_FIXSPEED);

	assert(!outParams.desireLinVel && "assumed that no one has touched the linear speed yet");
	outParams.desireLinVel = true;
	outParams.desiredLinear = {};
	// someone could touch the angular speed already, or not
	if (!outParams.desireAngVelFull) {
		outParams.desireAngVelFull = true;
		outParams.desiredAngular = {};
	}
	vector3d &lin = outParams.desiredLinear;
	vector3d &rot = outParams.desiredAngular;


	// even under reduced thrust conditions, we have to calculate and
	// compensate for the external forces and inertial forces due to follow
	// using as much thrust as needed, up to 100%

	// external forces in ship's local space
	vector3d extf = m_ship->GetExternalForce() * m_ship->GetOrient();
	// the target's own acceleration (if it is, for example, a speeding ship)
	vector3d followingAccel(0.0);
	if (m_followTarget) {
		const vector3d currVel = m_followTarget->GetVelocityRelTo(m_ship->GetFrame());
		const vector3d velDiff = currVel - m_followTargetPrevVel;
		m_followTargetPrevVel = currVel;
		if (timeStep > 1e-6f && velDiff.LengthSqr() < 1e6) {
			followingAccel = velDiff / double(timeStep);
		}

		// centripetal & Coriolis acceleration, due to following a rotating target
		if (m_followMode == FOLLOW_ORI) {
			const vector3d av = m_followTarget->GetAngVelocity();
			if (av.LengthSqr() > 1e-8) {
				const vector3d pRel = m_ship->GetPosition() - m_followTarget->GetPositionRelTo(m_ship->GetFrame());
				const vector3d vLocal = m_ship->GetVelocity() - (currVel + av.Cross(pRel));
				followingAccel += av.Cross(av.Cross(pRel)) + 2.0 * av.Cross(vLocal);
			}
		}
	}

	// subtract this from external forces, because in this case, external
	// forces help us to follow
	// remains is what we must compensate
	extf -= followingAccel * m_ship->GetMass() * m_ship->GetOrient();

	// thrust weaking (power ratio 0.0 .. 1.0)
	vector3d &power = outParams.linPower;
	const float linearThrustPower = (InputBindings.thrustLowPower->IsActive() ? m_lowThrustPower : 1.0f);

	// apply follow velocity
	vector3d base_vel = Util::GetFollowBaseVelocity(*this);
	lin += base_vel;

	// apply follow acceleration (as frame dv)
	vector3d add_vel = followingAccel * timeStep;
	lin += add_vel;

	// sync rotation for ORI
	if (m_followTarget && m_followMode == FOLLOW_ORI) {
		rot += m_followTarget->GetAngVelocity() * Pi::player->GetOrient();
	}

	// strafing:
	// in CRUISE_FWD mode, the longitudinal strafe changes the 'cruise speed'
	// in CRUISE_UP  mode, the vectical     strafe changes the 'cruise speed'
	const bool touchFwdActive = m_touchInput.active && std::fabs(m_touchInput.thrustFwd) > 0.01f;
	const bool touchUpActive = m_touchInput.active && std::fabs(m_touchInput.thrustUp) > 0.01f;
	const bool touchLeftActive = m_touchInput.active && std::fabs(m_touchInput.thrustLeft) > 0.01f;
	if (IsAnyLinearThrusterKeyDown()) {

		vector3d strafe(0.0);												// requred velocity for strafe
		double maxStrafeSpeed = m_speedLimiterActive ? m_speedLimit : 1000; // m/s

		// Z
		if (!m_stickySpeedKey && (InputBindings.thrustForward->IsActive() || touchFwdActive)) {
			float rawFwd = InputBindings.thrustForward->IsActive() ? InputBindings.thrustForward->GetValue() : 0.0f;
			if (touchFwdActive) rawFwd = Clamp(rawFwd + m_touchInput.thrustFwd, -1.0f, 1.0f);
			float itval = rawFwd * linearThrustPower;
			power.z = fabs(itval);
			double strafeZ = 0.0;
			if (GetCruiseDirection() == CRUISE_UP && itval > 0.05f) {
				// Player commanded forward throttle while in vertical liftoff mode:
				// Seamlessly transition to forward cruise flight with full throttle authority!
				SetCruiseDirection(CRUISE_FWD);
				Util::SetCruiseSpeedFromActualVelocity(*this);
			}
			if (GetCruiseDirection() == CRUISE_FWD) {
				if (!IsShipDrifting() && fabs(m_cruiseSpeed) > 1.0) {
					Util::SetCruiseSpeedFromActualVelocity(*this); // also can cross 0 and stick to it
				}
				if (!m_stickySpeedKey) {
					double accel = itval * m_ship->GetPropulsion()->GetAccel(itval < 0 ? THRUSTER_REVERSE : THRUSTER_FORWARD);
					accel -= (extf / m_ship->GetMass()).z;
					Util::ChangeCruiseSpeedConstrained(*this, accel * timeStep);
				}
			} else {
				strafeZ = maxStrafeSpeed * Util::sign(itval);
			}
			strafe -= m_ship->GetOrient().VectorZ() * strafeZ;
		}

		// Y
		if (!m_stickySpeedKey && (InputBindings.thrustUp->IsActive() || touchUpActive)) {
			float rawUp = InputBindings.thrustUp->IsActive() ? InputBindings.thrustUp->GetValue() : 0.0f;
			if (touchUpActive) rawUp = Clamp(rawUp + m_touchInput.thrustUp, -1.0f, 1.0f);
			float itval = rawUp * linearThrustPower;
			power.y = fabs(itval);
			double strafeY = 0.0;
			if (GetCruiseDirection() == CRUISE_UP) { // maintain speed along the vertical axis
				if (!IsShipDrifting() && fabs(m_cruiseSpeed) > 1.0) {
					Util::SetCruiseSpeedFromActualVelocity(*this);
				}
				if (!m_stickySpeedKey) {
					double accel = itval * m_ship->GetPropulsion()->GetAccel(itval < 0 ? THRUSTER_DOWN : THRUSTER_UP);
					accel += (extf / m_ship->GetMass()).y;
					Util::ChangeCruiseSpeedConstrained(*this, accel * timeStep);
				}
			} else {
				strafeY = maxStrafeSpeed * Util::sign(itval);
			}
			strafe += m_ship->GetOrient().VectorY() * strafeY;
		}

		// X
		if (InputBindings.thrustLeft->IsActive() || touchLeftActive) {
			float rawLeft = InputBindings.thrustLeft->IsActive() ? InputBindings.thrustLeft->GetValue() : 0.0f;
			if (touchLeftActive) rawLeft = Clamp(rawLeft + m_touchInput.thrustLeft, -1.0f, 1.0f);
			float itval = rawLeft * linearThrustPower;
			strafe += -m_ship->GetOrient().VectorX() * maxStrafeSpeed * Util::sign(itval);
			power.x = fabs(itval);
		}

		// total desired speed along the axes
		// note: "main cruise axls" is applied via cruise speed elsewhere
		lin += strafe;
	} else {
		// no linear thrust key down
		power.x = power.y = power.z = linearThrustPower;
	}

	// thrust-independent setting of cruise speed
	if (!m_stickySpeedKey && !m_bothThrottleButtonsHeld && InputBindings.speedControl->IsActive()) {
		if (GetCruiseDirection() == CRUISE_UP && InputBindings.speedControl->GetValue() > 0.05f) {
			// Throttle advanced forward while in vertical liftoff mode: transition to forward cruise
			SetCruiseDirection(CRUISE_FWD);
			Util::SetCruiseSpeedFromActualVelocity(*this);
		}
		Util::ChangeCruiseSpeedConstrained(*this, InputBindings.speedControl->GetValue() * std::max(std::abs(m_cruiseSpeed) * 0.05, 1.0));
	}

	const bool boosterActive = m_ship->GetSublightBooster() && m_ship->GetSublightBooster()->IsActive();
	// apply speed limiter to cruise speed
	if (m_speedLimiterActive && !boosterActive && fabs(m_cruiseSpeed) > m_speedLimit) {
		m_cruiseSpeed = m_speedLimit * Util::sign(m_cruiseSpeed);
	}

	// apply cruise speed
	switch (GetCruiseDirection()) {
	case CRUISE_FWD:
		lin += -m_ship->GetOrient().VectorZ() * m_cruiseSpeed;
		break;
	case CRUISE_UP:
		lin += m_ship->GetOrient().VectorY() * m_cruiseSpeed;
		break;
	default: assert(false && "Unknown cruise direction");
	}

	// if 'cruise speed' is stuck at 0, here we will free it
	if (m_stickySpeedKey && !InputBindings.speedControl->IsActive()) {
		if (GetCruiseDirection() == CRUISE_FWD) {
			if (!InputBindings.thrustForward->IsActive() && !touchFwdActive) {
				m_stickySpeedKey = false;
			}
		} else { // CRUISE_UP
			if (!InputBindings.thrustUp->IsActive() && !touchUpActive) {
				m_stickySpeedKey = false;
			}
		}
	}

	// recalculate power limits, depending on external and inertial forces
	// because we want to use all available thrust to counter these forces
	// regardless of the set power limit
	// the speed that these forces will develop over the upcoming frame
	vector3d extfv = extf * timeStep / m_ship->GetMass();
	// predicted direction of change in speed (and burning thrusters)
	vector3d dvDir = (lin - m_ship->GetVelocity()) * m_ship->GetOrient() - extfv;
	vector3d maxThrust = m_ship->GetPropulsion()->GetThrust(dvDir); // Newtons, positive only
	// correction can only be in a greater value
	vector3d comp = vector3d(
		(maxThrust.x > 1e-9) ? std::min(extf.x / maxThrust.x * Util::sign(dvDir.x), 0.0) : 0.0,
		(maxThrust.y > 1e-9) ? std::min(extf.y / maxThrust.y * Util::sign(dvDir.y), 0.0) : 0.0,
		(maxThrust.z > 1e-9) ? std::min(extf.z / maxThrust.z * Util::sign(dvDir.z), 0.0) : 0.0); // fraction of thrust
	power.x = Clamp(power.x - comp.x, 0.0, 1.0);
	power.y = Clamp(power.y - comp.y, 0.0, 1.0);
	power.z = Clamp(power.z - comp.z, 0.0, 1.0);
}

void PlayerShipController::ApplyTotalAction(const TotalDesiredAction &params)
{
	const bool isAutomatedTakeoff = m_ship->IsType(ObjectType::PLAYER) && static_cast<Player *>(m_ship)->IsTakingOff();

	// setting the desired speed has priority over the low-level thrust setting
	if (params.desireLinVel) {
		if (params.desiredLinear.LengthSqr() > 0.0 && !isAutomatedTakeoff)
			m_ship->m_launchLockTimeout = 0.0f;
		m_ship->AIMatchVel(params.desiredLinear, params.linPower);
	} else {
		if (params.desiredLinear.LengthSqr() > 0.0)
			m_ship->m_launchLockTimeout = 0.0f;
		if (m_ship->m_launchLockTimeout <= 0.0f)
			m_ship->GetPropulsion()->SetLinThrusterState(params.desiredLinear);
		else if (!params.desireLinVel)
			m_ship->ClearLinThrusterState();
	}

	m_ship->AIMatchAngVelObjSpace(params.desiredAngular, params.angPower, !params.desireAngVelFull);
}

void PlayerShipController::StaticUpdate(const float timeStep)
{
	// call autopilot AI, if active
	if (m_ship->AIIsActive()) {
		m_boostLatched = false;
		m_ship->AITimeStep(timeStep);
		// the speed limiter should not work when the autopilot is working
		if (IsSpeedLimiterActive()) SetSpeedLimiterActive(false);
		return;
	}

	vector3d v;
	matrix4x4d m;
	TotalDesiredAction act;

	int mouseMotion[2];
	// have to use this function. SDL mouse position event is bugged in windows
	SDL_GetRelativeMouseState(mouseMotion + 0, mouseMotion + 1); // call to flush

	UpdateLandingGear();

	if (Player *player = static_cast<Player *>(m_ship)) {
		if (player->IsTakingOff()) {
			// Player can break out of automated takeoff and take over manual controls early
			bool takeover = false;
			// Require a 0.2s grace interval after launch so the initial button click / press doesn't instantly cancel
			if (player->GetTakeoffTimeElapsed() > 0.2f) {
				if (IsAnyLinearThrusterKeyDown() || IsAnyAngularThrusterKeyDown()) {
					takeover = true;
				} else if (m_touchInput.active &&
					(std::fabs(m_touchInput.pitch) > 0.25f || std::fabs(m_touchInput.yaw) > 0.25f ||
					 std::fabs(m_touchInput.thrustFwd) > 0.25f || std::fabs(m_touchInput.thrustUp) > 0.25f ||
					 std::fabs(m_touchInput.thrustLeft) > 0.25f)) {
					takeover = true;
				} else if (m_touchAimActive && (std::fabs(m_touchAimDx) > 0.02f || std::fabs(m_touchAimDy) > 0.02f)) {
					takeover = true;
				} else if (InputBindings.thrustForward->IsActive() || InputBindings.thrustUp->IsActive() || InputBindings.thrustLeft->IsActive() || InputBindings.speedControl->IsActive()) {
					takeover = true;
				} else if (InputBindings.primaryFire->IsActive() || InputBindings.secondaryFire->IsActive() ||
				           InputBindings.toggleCruise->IsActive() || InputBindings.killRot->IsActive() ||
				           InputBindings.toggleLandingGear->IsActive() || InputBindings.toggleSpeedLimiter->IsActive()) {
					takeover = true;
				}
			}
			if (takeover) {
				player->TakeoverUndocking();
			}
		}
	}

	const bool bothPadThrottle = InputBindings.speedControl &&
		InputBindings.speedControl->padPositive.IsActive() &&
		InputBindings.speedControl->padNegative.IsActive();
	if (bothPadThrottle && !m_bothThrottleButtonsHeld && !AreControlsLocked()) {
		ThrottleZeroOr75();
	}
	m_bothThrottleButtonsHeld = bothPadThrottle;

	if (m_ship->GetFlightState() == Ship::UNDOCKING) {
		m_undockElapsed += timeStep;
		// Player can break out of the automated undock procedure at any time by engaging controls
		bool takeover = false;
		if (m_undockElapsed > 0.2f) {
			if (IsAnyLinearThrusterKeyDown() || IsAnyAngularThrusterKeyDown()) {
				takeover = true;
			} else if (m_touchInput.active &&
				(std::fabs(m_touchInput.pitch) > 0.25f || std::fabs(m_touchInput.yaw) > 0.25f ||
				 std::fabs(m_touchInput.thrustFwd) > 0.25f || std::fabs(m_touchInput.thrustUp) > 0.25f ||
				 std::fabs(m_touchInput.thrustLeft) > 0.25f)) {
				takeover = true;
			} else if (m_touchAimActive && (std::fabs(m_touchAimDx) > 0.02f || std::fabs(m_touchAimDy) > 0.02f)) {
				takeover = true;
			} else if (InputBindings.thrustForward->IsActive() || InputBindings.thrustUp->IsActive() || InputBindings.thrustLeft->IsActive() || InputBindings.speedControl->IsActive()) {
				takeover = true;
			} else if (InputBindings.primaryFire->IsActive() || InputBindings.secondaryFire->IsActive() ||
			           InputBindings.toggleCruise->IsActive() || InputBindings.killRot->IsActive() ||
			           InputBindings.toggleLandingGear->IsActive() || InputBindings.toggleSpeedLimiter->IsActive()) {
				takeover = true;
			}
		}

		if (takeover) {
			m_ship->TakeoverUndocking();
		}
	} else {
		m_undockElapsed = 0.0f;
	}

	// Keep GunManager lead offset synchronized with targeted subsystem
	if (auto *gunManager = m_ship->GetComponent<GunManager>()) {
		if (!m_targetSubsystemId.empty()) {
			const Ship *targetShip = (m_combatTarget && m_combatTarget->IsType(ObjectType::SHIP))
				? static_cast<const Ship *>(m_combatTarget)
				: nullptr;
			const Subsystems::SubsystemNode *sub = (targetShip && targetShip->GetFlightState() != Ship::SUPERCRUISE && HasSubsystemTargetingComputer())
				? targetShip->FindSubsystem(m_targetSubsystemId)
				: nullptr;
			if (sub) {
				gunManager->SetTrackingTargetOffset(sub->localPos);
			} else {
				m_targetSubsystemId.clear();
				gunManager->ClearTrackingTargetOffset();
			}
		} else {
			gunManager->ClearTrackingTargetOffset();
		}
	}

	// Target lock persistence: break lock if target died, docked, left space, or became occluded behind a body.
	if (m_combatTarget && m_combatTarget->IsType(ObjectType::SHIP)) {
		const Ship *ts = static_cast<const Ship *>(m_combatTarget);
		if (!Visibility::EvaluateLockPersistence(!ts->IsDead(), ts->IsInSpace(), ts->IsDocked(), m_ship->IsDocked(),
				Visibility::IsOccludedInSpace(Pi::game ? Pi::game->GetSpace() : nullptr, m_ship, ts))) {
			SetCombatTarget(nullptr);
		}
	}
	if (m_navTarget && m_navTarget->IsType(ObjectType::SHIP)) {
		const Ship *ts = static_cast<const Ship *>(m_navTarget);
		if (!Visibility::EvaluateLockPersistence(!ts->IsDead(), ts->IsInSpace(), ts->IsDocked(), m_ship->IsDocked(),
				Visibility::IsOccludedInSpace(Pi::game ? Pi::game->GetSpace() : nullptr, m_ship, ts))) {
			SetNavTarget(nullptr);
		}
	}

	if (m_ship->GetFlightState() == Ship::SUPERCRUISE) {
		m_boostLatched = false;
		if (SublightBooster *b = m_ship->GetSublightBooster())
			b->SetInputHeld(false);
		SetFlightControlState(CONTROL_MANUAL);
		PollControls(timeStep, mouseMotion, act);
		if (auto gunManager = m_ship->GetComponent<GunManager>())
			gunManager->SetAllGroupsFiring(false);

		if (SupercruiseController *sc = m_ship->GetSupercruise()) {
			if (!AreControlsLocked()) {
				if (InputBindings.thrustForward->IsActive())
					sc->ChangeThrottle(InputBindings.thrustForward->GetValue() * 0.45 * timeStep);
				if (!m_bothThrottleButtonsHeld && InputBindings.speedControl->IsActive())
					sc->ChangeThrottle(InputBindings.speedControl->GetValue() * 0.45 * timeStep);
				if (InputBindings.killRot->IsActive())
					sc->SetThrottle(0.0);
			}
			sc->TimeStepUpdate(timeStep, act.desiredAngular);
		}
		return;
	}

	if (m_ship->GetFlightState() != Ship::LANDED) {
		m_surfaceLiftoffHold = 0.0f;
	}

	if (m_ship->GetFlightState() == Ship::FLYING) {
		if (SublightBooster *b = m_ship->GetSublightBooster()) {
			m_boostLatched = StepBoostLatch(m_boostLatched, true, m_ship->AIIsActive(), b->IsOverheated(), b->GetCapacitor(), b->GetOverdriveTimer());
			b->SetInputHeld(!AreControlsLocked() && (InputBindings.sublightBoost->IsActive() || m_boostLatched || (m_touchInput.active && m_touchInput.boostHeld)));
		} else {
			m_boostLatched = false;
		}

		if (m_followTarget) {
			double distSqr = m_followTarget->GetPositionRelTo(m_ship).LengthSqr();
			if ((m_followMode == FOLLOW_ORI && distSqr > maxFollowDistanceSqr[FOLLOW_ORI]) ||
				(m_followMode == FOLLOW_POS && distSqr > maxFollowDistanceSqr[FOLLOW_POS])) {
				SetFollowTarget(nullptr);
			}
		}

		switch (m_flightControlState) {
		case CONTROL_FIXSPEED:
			PollControls(timeStep, mouseMotion, act);
			if (m_ship->GetSublightBooster() && m_ship->GetSublightBooster()->IsActive()) {
				if (GetCruiseDirection() == CRUISE_UP) {
					SetCruiseDirection(CRUISE_FWD);
				}
				Util::SetCruiseSpeedFromActualVelocity(*this);
			}
			FlightAssist(timeStep, act);
			ApplyTotalAction(act);
			break;
		case CONTROL_MANUAL:
			// maintain the thrust set by the station when undocking while the timeout lasts
			// but only in manual mode
			PollControls(timeStep, mouseMotion, act);
			if (m_followTarget && m_followMode == FOLLOW_ORI && !act.desireLinVel) {
				const FrameId frm = m_ship->GetFrame();
				const vector3d targetVel = m_followTarget->GetVelocityRelTo(frm);
				const vector3d velDiff = targetVel - m_followTargetPrevVel;
				m_followTargetPrevVel = targetVel;
				// Guard against 1-frame frame-switch spikes
				const vector3d targetAccel = (timeStep > 1e-6f && velDiff.LengthSqr() < 1e6)
					? (velDiff / double(timeStep))
					: vector3d(0.0);

				const vector3d av = m_followTarget->GetAngVelocity();
				if (av.LengthSqr() > 1e-8) {
					const vector3d pRel = m_ship->GetPosition() - m_followTarget->GetPositionRelTo(frm);
					const vector3d vLocal = m_ship->GetVelocity() - (targetVel + av.Cross(pRel));
					// Required inertial acceleration so dv_local/dt in the rotating station frame == pilot_accel:
					// a_comp = a_target + omega x (omega x pRel) + 2 * (omega x vLocal)
					const vector3d aCompWorld = targetAccel + av.Cross(av.Cross(pRel)) + 2.0 * av.Cross(vLocal);

					const Propulsion *prop = m_ship->GetPropulsion();
					const vector3d fPilotLocal = act.desiredLinear * prop->GetThrust(act.desiredLinear);
					const vector3d fCompLocal = (aCompWorld * m_ship->GetOrient()) * m_ship->GetMass();
					const vector3d fTotalLocal = fPilotLocal + fCompLocal;
					const vector3d maxThrust = prop->GetThrust(fTotalLocal);

					act.desiredLinear.x = (maxThrust.x > 1e-6) ? Clamp(fTotalLocal.x / maxThrust.x, -1.0, 1.0) : 0.0;
					act.desiredLinear.y = (maxThrust.y > 1e-6) ? Clamp(fTotalLocal.y / maxThrust.y, -1.0, 1.0) : 0.0;
					act.desiredLinear.z = (maxThrust.z > 1e-6) ? Clamp(fTotalLocal.z / maxThrust.z, -1.0, 1.0) : 0.0;
				}
			}
			Util::LimitActualSpeed(*this, timeStep, act);
			// synchronize the rotation in 'follow orient' mode
			if (m_followTarget && m_followMode == FOLLOW_ORI) {
				act.desiredAngular += m_followTarget->GetAngVelocity() * Pi::player->GetOrient();
			}
			//m_followMode == FOLLOW_ORI is when we try to match rotation speeds with a target
			//so all axes should be matched even with rotation damping off
			act.desireAngVelFull = m_rotationDamping || (m_followTarget && m_followMode == FOLLOW_ORI);
			ApplyTotalAction(act);
			break;
		case CONTROL_FIXHEADING_FORWARD:
		case CONTROL_FIXHEADING_BACKWARD:
		case CONTROL_FIXHEADING_NORMAL:
		case CONTROL_FIXHEADING_ANTINORMAL:
		case CONTROL_FIXHEADING_RADIALLY_INWARD:
		case CONTROL_FIXHEADING_RADIALLY_OUTWARD:
		case CONTROL_FIXHEADING_KILLROT:
			PollControls(timeStep, mouseMotion, act);
			Util::LimitActualSpeed(*this, timeStep, act);
			v = m_ship->GetVelocity().NormalizedSafe();
			if (m_flightControlState == CONTROL_FIXHEADING_BACKWARD ||
				m_flightControlState == CONTROL_FIXHEADING_ANTINORMAL)
				v = -v;
			if (m_flightControlState == CONTROL_FIXHEADING_NORMAL ||
				m_flightControlState == CONTROL_FIXHEADING_ANTINORMAL)
				v = v.Cross(m_ship->GetPosition().NormalizedSafe()).NormalizedSafe();
			if (m_flightControlState == CONTROL_FIXHEADING_RADIALLY_INWARD)
				v = -m_ship->GetPosition().NormalizedSafe();
			if (m_flightControlState == CONTROL_FIXHEADING_RADIALLY_OUTWARD)
				v = m_ship->GetPosition().NormalizedSafe();
			if (m_flightControlState == CONTROL_FIXHEADING_KILLROT) {
				v = -m_ship->GetOrient().VectorZ();
				if (m_ship->GetAngVelocity().Length() < 0.0001) // fixme magic number
					SetFlightControlState(CONTROL_MANUAL);
			}
			act.desiredAngular += Util::NeededAngVelocityToFaceDirection(*this, timeStep, v, act.angPower);
			ApplyTotalAction(act);
			break;
		case CONTROL_AUTOPILOT:
			Pi::game->RequestTimeAccel(Game::TIMEACCEL_1X);
			//			AIMatchVel(vector3d(0.0));			// just in case autopilot doesn't...
			// actually this breaks last timestep slightly in non-relative target cases
			m_ship->AIMatchAngVelObjSpace(vector3d(0.0));
			if (Frame::GetFrame(m_ship->GetFrame())->IsRotFrame())
				SetFlightControlState(CONTROL_FIXSPEED);
			else
				SetFlightControlState(CONTROL_MANUAL);
			m_cruiseSpeed = 0.0;
			break;
		default: assert(0); break;
		}
	} else {
		m_boostLatched = false;
		SetFlightControlState(CONTROL_MANUAL);

		// Release mouse-steering capture whenever we leave active flight (docked, landed, docking, hyperspace, etc.)
		if (m_mouseActive) {
			ResetMouseCapture();
		}
		if (m_ship->GetFlightState() == Ship::DOCKED) {
			ClearTouchFlightInput();
		}

		float upThrustVal = IsLandingOverrideActive() && InputBindings.landingThrustUp && InputBindings.landingThrustUp->IsActive()
			? InputBindings.landingThrustUp->GetValue()
			: InputBindings.thrustUp->GetValue();
		if (m_touchInput.active && m_touchInput.thrustUp > upThrustVal) {
			upThrustVal = m_touchInput.thrustUp;
		}
		if (m_ship->GetFlightState() == Ship::LANDED &&
			!Pi::game->IsPaused() && !m_ship->IsDead() && InputBindings.active &&
			Pi::GetView() == Pi::game->GetWorldView() &&
			upThrustVal > 0.5f) {
			m_surfaceLiftoffHold += timeStep;
			if (m_surfaceLiftoffHold >= 0.35f) {
				m_surfaceLiftoffHold = 0.0f;
				m_ship->Blastoff();
			}
		} else {
			m_surfaceLiftoffHold = 0.0f;
		}
	}
}

void PlayerShipController::ResetMouseCapture()
{
	if (m_mouseActive) {
		m_mouseActive = false;
		if (Pi::input) {
			Pi::input->SetCapturingMouse(false);
		}
	}
}

bool PlayerShipController::AreControlsLocked()
{
	const bool inFlight = (m_ship->GetFlightState() == Ship::FLYING || m_ship->GetFlightState() == Ship::SUPERCRUISE);
	return (Pi::game->IsPaused() || Pi::player->IsDead() || !inFlight || !InputBindings.active || (Pi::GetView() != Pi::game->GetWorldView() && Pi::GetView() != Pi::game->GetSystemView()) || (Pi::game->GetWorldView() && Pi::game->GetWorldView()->IsScreenshotMode()));
}

vector3d PlayerShipController::GetMouseDir() const
{
	// translate from system to local frame
	return m_mouseDir * Frame::GetFrame(m_ship->GetFrame())->GetOrient();
}

// needs to run inside CameraContext::Begin/EndFrame();
vector3d PlayerShipController::GetMouseViewDir() const
{
	// orientation according to mouse
	matrix3x3d cam_rot = Pi::game->GetWorldView()->GetCameraContext()->GetCameraOrient();
	vector3d mouseDir = GetMouseDir() * cam_rot;
	if (m_invertMouse)
		mouseDir = -mouseDir;
	return (m_ship->GetPhysRadius() * 1.5) * mouseDir;
}

// mouse wraparound control function
static double clipmouse(double cur, double inp)
{
	if (cur * cur > 0.7 && cur * inp > 0) return 0.0;
	if (inp > 0.2) return 0.2;
	if (inp < -0.2) return -0.2;
	return inp;
}

bool PlayerShipController::IsLandingOverrideActive() const
{
	if (!Pi::input || !Pi::input->GetGamepadLandingOverride() || !m_ship)
		return false;
	return m_ship->GetWheelState() >= 0.05f || m_ship->GetFlightState() == Ship::LANDED;
}

bool PlayerShipController::IsPadHeadlookActive() const
{
	if (!Pi::game || !Pi::game->GetWorldView() || !Pi::game->GetWorldView()->shipView)
		return false;
	return Pi::game->GetWorldView()->shipView->IsPadHeadlookActive();
}

void PlayerShipController::PollControls(const float timeStep, int *mouseMotion, TotalDesiredAction &outParams)
{
	if (AreControlsLocked()) {
		ResetMouseCapture();
		ClearTouchFlightInput();
		return;
	}
	if (PiGui::IsGamepadNavEnabled() && Pi::input && Pi::input->GetLastInputDevice() == Input::Manager::LastInputDevice::Gamepad) {
		ResetMouseCapture();
		return;
	}

	const float thrustPower = (InputBindings.thrustLowPower->IsActive() ? m_lowThrustPower : 1.0f);
	outParams.angPower.x = outParams.angPower.y = outParams.angPower.z = thrustPower;
	// at the moment we do not work with angle thrusters directly at all
	outParams.desireAngVelFull = true;

	const bool landingOverride = IsLandingOverrideActive() && m_ship->GetFlightState() == Ship::FLYING;
	const bool headlookActive = IsPadHeadlookActive();
	const bool inSupercruise = (m_ship->GetFlightState() == Ship::SUPERCRUISE);

	if (!inSupercruise) {
		float thrFwd = InputBindings.thrustForward->GetValue();
		if (std::fabs(thrFwd) < 0.001f && !m_bothThrottleButtonsHeld && InputBindings.speedControl && InputBindings.speedControl->IsActive()) {
			thrFwd = InputBindings.speedControl->GetValue();
		}
		float thrUp = InputBindings.thrustUp->GetValue();
		float thrLeft = InputBindings.thrustLeft->GetValue();

		// During Landing Override (gear down), RS switches from Roll/Vert to Lateral/Vert
		if (landingOverride) {
			if (InputBindings.landingThrustForward && InputBindings.landingThrustForward->IsActive())
				thrFwd = InputBindings.landingThrustForward->GetValue();
			if (InputBindings.landingThrustUp && InputBindings.landingThrustUp->IsActive())
				thrUp = InputBindings.landingThrustUp->GetValue();
			if (InputBindings.landingThrustLeft && InputBindings.landingThrustLeft->IsActive())
				thrLeft = InputBindings.landingThrustLeft->GetValue();
		}

		// When Headlook is active, mask RS gamepad contributions from thrust
		if (headlookActive && Pi::input) {
			const float rsY = Pi::input->GetGamepadAxisValue(InputBindings::GamepadAxisId::RightY);
			const float rsX = Pi::input->GetGamepadAxisValue(InputBindings::GamepadAxisId::RightX);
			if (InputBindings.thrustUp->padAxis.IsGamepad() && InputBindings.thrustUp->padAxis.padAxis == InputBindings::GamepadAxisId::RightY)
				thrUp -= rsY * InputBindings.thrustUp->padAxis.direction;
			if (landingOverride && InputBindings.landingThrustUp && InputBindings.landingThrustUp->padAxis.padAxis == InputBindings::GamepadAxisId::RightY)
				thrUp -= rsY * InputBindings.landingThrustUp->padAxis.direction;
			if (landingOverride && InputBindings.landingThrustLeft && InputBindings.landingThrustLeft->padAxis.padAxis == InputBindings::GamepadAxisId::RightX)
				thrLeft -= rsX * InputBindings.landingThrustLeft->padAxis.direction;
		}

		if (m_touchInput.active) {
			thrFwd += m_touchInput.thrustFwd;
			thrUp += m_touchInput.thrustUp;
			thrLeft += m_touchInput.thrustLeft;
		}

		thrFwd = Clamp(thrFwd, -1.0f, 1.0f);
		thrUp = Clamp(thrUp, -1.0f, 1.0f);
		thrLeft = Clamp(thrLeft, -1.0f, 1.0f);

		if (std::fabs(thrFwd) > 0.001f)
			outParams.desiredLinear.z = -static_cast<double>(thrustPower) * thrFwd;
		if (std::fabs(thrUp) > 0.001f)
			outParams.desiredLinear.y = static_cast<double>(thrustPower) * thrUp;
		if (std::fabs(thrLeft) > 0.001f)
			outParams.desiredLinear.x = -static_cast<double>(thrustPower) * thrLeft;
	}
	// only linear thrust ^ is allowed in the system map
	if (Pi::GetView() == Pi::game->GetSystemView()) return;

	auto gunManager = m_ship->GetComponent<GunManager>();
	if (gunManager) gunManager->SetAllGroupsFiring(false);

	if (Pi::input->MouseButtonState(SDL_BUTTON_RIGHT)) {
		// use ship rotation relative to system, unchanged by frame transitions
		matrix3x3d rot = m_ship->GetOrientRelTo(Frame::GetFrame(m_ship->GetFrame())->GetNonRotFrame());
		if (!m_mouseActive && !m_disableMouseFacing) {
			m_mouseDir = -rot.VectorZ();
			m_mouseX = m_mouseY = 0;
			m_mouseActive = true;
			Pi::input->SetCapturingMouse(true);
		} else if (m_followTarget && m_followMode == FOLLOW_ORI) {
			// adjust the direction of the mouse by the amount of change in the orientation of the reference body (if has)
			m_mouseDir = m_followTarget->GetOrient() * m_followTargetPrevOrient.Transpose() * m_mouseDir;
		}

		if (m_followTarget && m_followMode == FOLLOW_ORI) {
			// catch the change in the orientation of the followed body
			m_followTargetPrevOrient = m_followTarget->GetOrient();
		}

		vector3d objDir = m_mouseDir * rot;

		// TODO: this FOV value can be out-of-sync with the value used to render the frame
		// PlayerShipController likely needs to know about the camera being rendered through
		const double radiansPerPixel = 0.00002 * m_fovY;
		const int maxMotion = std::max(abs(mouseMotion[0]), abs(mouseMotion[1]));
		const double accel = Clamp(maxMotion / 4.0, 0.0, 90.0 / m_fovY);

		m_mouseX += mouseMotion[0] * accel * radiansPerPixel * m_aimingSens;
		double modx = clipmouse(objDir.x, m_mouseX);
		m_mouseX -= modx;

		const bool invertY = (Pi::input->IsMouseYInvert() ? !m_invertMouse : m_invertMouse);

		m_mouseY += mouseMotion[1] * accel * radiansPerPixel * (invertY ? -1 : 1) * m_aimingSens;
		double mody = clipmouse(objDir.y, m_mouseY);
		m_mouseY -= mody;

		if (!is_zero_general(modx) || !is_zero_general(mody)) {
			matrix3x3d mrot = matrix3x3d::RotateY(modx) * matrix3x3d::RotateX(mody);
			m_mouseDir = (rot * (mrot * objDir)).Normalized();
		}
	} else {
		if (m_mouseActive)
			Pi::input->SetCapturingMouse(false);
		m_mouseActive = false;
	}

	if (!m_mouseActive && m_touchAimActive && !m_disableMouseFacing) {
		matrix3x3d rot = m_ship->GetOrientRelTo(Frame::GetFrame(m_ship->GetFrame())->GetNonRotFrame());
		if (m_followTarget && m_followMode == FOLLOW_ORI) {
			m_mouseDir = m_followTarget->GetOrient() * m_followTargetPrevOrient.Transpose() * m_mouseDir;
			m_followTargetPrevOrient = m_followTarget->GetOrient();
		}
		vector3d objDir = m_mouseDir * rot;
		const double sens = 2.4 * m_aimingSens;
		const bool invertY = (Pi::input->IsMouseYInvert() ? !m_invertMouse : m_invertMouse);
		double modx = clipmouse(objDir.x, double(m_touchAimDx) * sens);
		double mody = clipmouse(objDir.y, double(m_touchAimDy) * sens * (invertY ? -1.0 : 1.0));
		m_touchAimDx = 0.0f;
		m_touchAimDy = 0.0f;
		if (!is_zero_general(modx) || !is_zero_general(mody)) {
			matrix3x3d mrot = matrix3x3d::RotateY(modx) * matrix3x3d::RotateX(mody);
			m_mouseDir = (rot * (mrot * objDir)).Normalized();
		}
	}

	if (gunManager &&
		(InputBindings.primaryFire->IsActive() || (m_touchInput.active && m_touchInput.primaryFire) || (Pi::input->MouseButtonState(SDL_BUTTON_LEFT) && Pi::input->MouseButtonState(SDL_BUTTON_RIGHT)))) {
		if (m_ship->GetFlightState() == Ship::FLYING && !m_ship->AreHardpointsDeployed()) {
			m_ship->SetHardpointsDeployed(true);
			if (SupercruiseController *sc = m_ship->GetSupercruise()) {
				sc->ShowStatusMessage("HARDPOINTS DEPLOYING", 2.0f);
			}
		}
		gunManager->SetGroupFiring(Pi::game->GetWorldView()->GetActiveWeapon(), true);
	}

	float wantPitch = InputBindings.pitch->GetValue();
	float wantYaw = InputBindings.yaw->GetValue();
	float wantRoll = InputBindings.roll->GetValue();

	if (m_touchInput.active) {
		wantPitch += m_touchInput.pitch;
		wantYaw += m_touchInput.yaw;
		wantRoll += m_touchInput.roll;
	}
#ifdef __ANDROID__
	if (m_gyroAimEnabled && m_gyroSensor) {
		float gyroData[3] = { 0.0f, 0.0f, 0.0f };
		if (SDL_SensorGetData(static_cast<SDL_Sensor *>(m_gyroSensor), gyroData, 3) == 0) {
			// Gentle fine-aim bias from angular rate (rad/s)
			if (std::fabs(gyroData[0]) > 0.04f)
				wantPitch += Clamp(-gyroData[0] * 0.25f, -0.35f, 0.35f);
			if (std::fabs(gyroData[1]) > 0.04f)
				wantYaw += Clamp(gyroData[1] * 0.25f, -0.35f, 0.35f);
		}
	}
#endif

	// Apply per-axis gamepad inversion cleanly without affecting keyboard/HOTAS
	if (Pi::input) {
		if (Pi::input->GetGamepadInvertAxis("pitch") && InputBindings.pitch->padAxis.IsGamepad())
			wantPitch -= 2.0f * Pi::input->GetGamepadAxisValue(InputBindings.pitch->padAxis.padAxis) * InputBindings.pitch->padAxis.direction;
		if (Pi::input->GetGamepadInvertAxis("yaw") && InputBindings.yaw->padAxis.IsGamepad())
			wantYaw -= 2.0f * Pi::input->GetGamepadAxisValue(InputBindings.yaw->padAxis.padAxis) * InputBindings.yaw->padAxis.direction;
		if (Pi::input->GetGamepadInvertAxis("roll") && InputBindings.roll->padAxis.IsGamepad())
			wantRoll -= 2.0f * Pi::input->GetGamepadAxisValue(InputBindings.roll->padAxis.padAxis) * InputBindings.roll->padAxis.direction;

		// Suppress RS-X from Roll when Landing Override or Headlook owns RS-X
		if ((landingOverride || headlookActive) && InputBindings.roll->padAxis.IsGamepad() &&
			InputBindings.roll->padAxis.padAxis == ::InputBindings::GamepadAxisId::RightX) {
			const float rsX = Pi::input->GetGamepadAxisValue(::InputBindings::GamepadAxisId::RightX) * InputBindings.roll->padAxis.direction;
			wantRoll -= Pi::input->GetGamepadInvertAxis("roll") ? -rsX : rsX;
		}
	}

	if (landingOverride) {
		if (InputBindings.landingPitch && InputBindings.landingPitch->IsActive())
			wantPitch = InputBindings.landingPitch->GetValue();
		if (InputBindings.landingYaw && InputBindings.landingYaw->IsActive())
			wantYaw = InputBindings.landingYaw->GetValue();
		if (InputBindings.landingRoll && InputBindings.landingRoll->IsActive())
			wantRoll = InputBindings.landingRoll->GetValue();
	}

	vector3d wantAngVel = vector3d(
		static_cast<double>(Clamp(wantPitch, -1.0f, 1.0f)) * thrustPower,
		static_cast<double>(Clamp(wantYaw, -1.0f, 1.0f)) * thrustPower,
		static_cast<double>(Clamp(wantRoll, -1.0f, 1.0f)) * thrustPower);

	// for any acceleration of time, the ship will turn at the same apparent speed
	if (Pi::game->GetTimeAccel() != Game::TIMEACCEL_1X) {
		for (int axis = 0; axis < 3; axis++)
			wantAngVel[axis] = wantAngVel[axis] * Pi::game->GetInvTimeAccelRate();
	}

	if ((m_mouseActive || m_touchAimActive) && !m_disableMouseFacing) {
		if (m_ship->GetFlightState() == Ship::SUPERCRUISE) {
			// Supercruise steering is governed purely by the FSD (no sublight thruster inertia);
			// directional mouse steers pitch and yaw only while roll remains manual.
			const vector3d toLocal = GetMouseDir() * m_ship->GetOrient();
			const double pitchErr = std::atan2(toLocal.y, -toLocal.z);
			const double yawErr = std::atan2(-toLocal.x, -toLocal.z);
			wantAngVel.x += Clamp(pitchErr * 2.5, -1.0, 1.0);
			wantAngVel.y += Clamp(yawErr * 2.5, -1.0, 1.0);
		} else {
			// mouse facing
			wantAngVel += Util::NeededAngVelocityToFaceDirection(*this, timeStep, GetMouseDir(), outParams.angPower);
		}
	}

	if (InputBindings.killRot->IsActive() && GetFlightControlState() != CONTROL_FIXSPEED)
		SetFlightControlState(CONTROL_FIXHEADING_KILLROT);

	outParams.desiredAngular = wantAngVel;

	if (IsAnyAngularThrusterKeyDown()) {
		// rotation speed limit identical to thrust power (almost)
		// and for 100% thrust speed limit is 1 rad/s, but
		// for wantAngVel ~ 0 angPower should be 1.0
		// also angPower should be 0.0 - 1.0
		auto angVelToThrust = [](double x, double value) { return x > 1e-5 ? Clamp(x, 0.0, 1.0) : value; };
		outParams.angPower.z = angVelToThrust(fabs(wantAngVel.z), thrustPower);
		// but for the mouse, we want to use the maximum available (or planned reduced) power
		if (!m_mouseActive || m_disableMouseFacing) {
			outParams.angPower.x = angVelToThrust(fabs(wantAngVel.x), thrustPower);
			outParams.angPower.y = angVelToThrust(fabs(wantAngVel.y), thrustPower);
		}
	}
}

void PlayerShipController::SetDisableMouseFacing(bool disabled)
{
	m_disableMouseFacing = disabled;
	if (disabled && m_mouseActive) {
		m_mouseActive = false;
		if (Pi::input) {
			Pi::input->SetCapturingMouse(false);
		}
	}
}

bool PlayerShipController::IsAnyAngularThrusterKeyDown()
{
	return InputBindings.pitch->IsActive() || InputBindings.yaw->IsActive() || InputBindings.roll->IsActive() ||
		(m_touchInput.active && (std::fabs(m_touchInput.pitch) > 0.01f || std::fabs(m_touchInput.yaw) > 0.01f || std::fabs(m_touchInput.roll) > 0.01f));
}

bool PlayerShipController::IsAnyLinearThrusterKeyDown()
{
	return InputBindings.thrustForward->IsActive() || InputBindings.thrustLeft->IsActive() || InputBindings.thrustUp->IsActive() ||
		(m_touchInput.active && (std::fabs(m_touchInput.thrustFwd) > 0.01f || std::fabs(m_touchInput.thrustLeft) > 0.01f || std::fabs(m_touchInput.thrustUp) > 0.01f));
}

bool PlayerShipController::HasManualLinearInput()
{
	return IsAnyLinearThrusterKeyDown() || InputBindings.speedControl->IsActive();
}

void PlayerShipController::OnSupercruiseExit(bool preserveActualSpeed)
{
	m_cruiseDirection = CRUISE_FWD;
	const bool changed = (m_flightControlState != CONTROL_FIXSPEED);
	m_flightControlState = CONTROL_FIXSPEED;
	if (preserveActualSpeed) {
		Util::SetCruiseSpeedFromActualVelocity(*this);
	} else {
		m_cruiseSpeed = 0.0;
	}
	if (changed) {
		onChangeFlightControlState.emit();
	}
}

void PlayerShipController::SetFlightControlState(FlightControlState s)
{
	if (m_ship && m_ship->IsType(ObjectType::PLAYER)) {
		Player *player = static_cast<Player *>(m_ship);
		if ((player->IsTakingOff() || m_ship->GetFlightState() == Ship::UNDOCKING) && s != CONTROL_MANUAL) {
			player->TakeoverUndocking();
		}
	}

	if (m_flightControlState == s) {
		if (s != CONTROL_AUTOPILOT && m_ship && m_ship->AIIsActive()) {
			m_ship->AIClearInstructions();
		}
		return;
	}

	m_flightControlState = s;
	m_ship->AIClearInstructions();
	//set desired velocity to current actual
	if (m_flightControlState == CONTROL_FIXSPEED) {
		// Speed is set to the projection of the velocity onto the target.
		Util::SetCruiseSpeedFromActualVelocity(*this);
	} else if (m_flightControlState == CONTROL_AUTOPILOT || (m_flightControlState == CONTROL_MANUAL && m_followMode == FOLLOW_POS)) {
		// FOLLOW_POS mode has no meaning in manual mode
		SetFollowTarget(nullptr);
	}

	onChangeFlightControlState.emit();
}

void PlayerShipController::SetLowThrustPower(float power)
{
	assert((power >= 0.0f) && (power <= 1.0f));
	m_lowThrustPower = power;
}

void PlayerShipController::SetRotationDamping(bool enabled)
{
	if (enabled != m_rotationDamping) {
		m_rotationDamping = enabled;
		onRotationDampingChanged.emit();
	}
}

void PlayerShipController::ToggleRotationDamping()
{
	SetRotationDamping(!GetRotationDamping());
}

void PlayerShipController::FireMissile()
{
	if (m_ship->GetFlightState() == Ship::SUPERCRUISE) {
		if (SupercruiseController *sc = m_ship->GetSupercruise()) {
			Body *target = GetCombatTarget();
			if (!target || !target->IsType(ObjectType::SHIP))
				target = GetNavTarget();
			if (target && target->IsType(ObjectType::SHIP)) {
				sc->StartInterdiction(static_cast<Ship *>(target));
			} else {
				sc->ShowStatusMessage("NO SUPERCRUISE SHIP TARGETED FOR INTERDICTION", 3.5f);
			}
		}
		return;
	}
	if (!Pi::player->GetCombatTarget()) {
		if (SupercruiseController *sc = m_ship->GetSupercruise()) {
			sc->ShowStatusMessage("NO COMBAT TARGET", 2.0f);
		}
		return;
	}
	if (m_ship->GetFlightState() == Ship::FLYING && !m_ship->AreHardpointsDeployed()) {
		m_ship->SetHardpointsDeployed(true);
	}
	LuaObject<Ship>::CallMethod(Pi::player, "FireMissileAt", "any", static_cast<Ship *>(Pi::player->GetCombatTarget()));
}

void PlayerShipController::OnToggleLandingGear()
{
	Pi::player->SetWheelState(!Pi::player->GetWheelState());
}

void PlayerShipController::UpdateLandingGear()
{
	const float value = InputBindings.controlLandingGear->GetValue();
	if (value == 0.0)
		return;

	const bool state = value > 0.0;
	if (Pi::player->GetWheelState() != state)
		Pi::player->SetWheelState(state);
}

static constexpr double MAX_SELECT_VIEW_ANGLE = DEG2RAD(3.0);
static constexpr double RELATIVE_DIST_EPSILON = 1.0/20.0;

//Same value as in data/pigui/modules/radar.lua. They should be in sync.
#define MAX_RADAR_SIZE 1000000000
//Value from pigui/views/game.lua. They should be in sync.
#define IN_SPACE_INDICATOR_SHIP_MAX_DISTANCE 1000000

static bool HierarchyAndDistanceComparator(const Space::BodyDist& bd1, const Space::BodyDist& bd2)
{
	//If the bodies are relatively close to each other from pleyers perspective
	if(abs(bd1.dist - bd2.dist)/(bd1.dist + bd2.dist) < RELATIVE_DIST_EPSILON) {
		FrameId fid =  bd2.body->GetFrame();
		Frame* f = nullptr;

		//check if second body is parent of first
		while((f = Frame::GetFrame(fid))) {

			if(f->GetBody() == bd1.body)
				return true;

			fid = f->GetParent();
		}

		fid =  bd1.body->GetFrame();
		f = nullptr;

		//check if first body is parent of second
		while((f = Frame::GetFrame(fid))) {
			if(f->GetBody() == bd2.body)
				return false;

			fid = f->GetParent();
		}
	}

	//if bodies are far enough from each other or not related
	return bd1.dist < bd2.dist;
}

void PlayerShipController::SelectTarget()
{
	// camera orientation and offset relative to the ship. This vector is already normalized, but for some reason
	// has wrong direction
	vector3d view_dir = Pi::game->GetWorldView()->shipView->GetCameraController()->GetOrient().VectorZ() * (-1.0);

	//The cocpit camera is not in the center of the ship, this has to be accounted for when looking to the side
	//or for tall ships
	vector3d camera_offset = Pi::game->GetWorldView()->shipView->GetCameraController()->GetPosition();

	std::vector<Space::BodyDist> bodyDistList =
		Pi::game->GetSpace()->BodiesInAngle(Pi::player, camera_offset, view_dir, cos(MAX_SELECT_VIEW_ANGLE));

	//sort by distance and body hierarchy
	std::sort(bodyDistList.begin(), bodyDistList.end(), HierarchyAndDistanceComparator);

	//Can't rely on GetCombatTarget() or GetNavTarget() to know what was previously selected
	static Body *prevSelectTarget = nullptr;
	Body *newTarget = nullptr;

	//With radar ships will be selected at much greter distance, the idea is that even though
	//you can't see them on screen overlay, they could be visible on radar
	int ship_detect_dist = m_ship->m_stats.radar_cap > 0 ? MAX_RADAR_SIZE : IN_SPACE_INDICATOR_SHIP_MAX_DISTANCE;

	//cycling
	for (auto it = bodyDistList.begin(); it != bodyDistList.end(); ++it) {

		if (it->body->GetType() == ObjectType::PROJECTILE) continue;
		if (it->body->GetType() == ObjectType::SHIP) {
			const Ship *otherShip = static_cast<const Ship *>(it->body);
			const bool naturallyVisible = SupercruiseController::IsShipVisibleToSensors(m_ship, otherShip);
			if (!naturallyVisible && !SupercruiseController::IsShipVisibleToPlayer(m_ship, otherShip))
				continue;
			if (naturallyVisible) {
				const bool alwaysTargetable = SupercruiseController::IsShipFTL(otherShip) ||
					otherShip->IsTransponderActive() ||
					SupercruiseController::HasTrackedLock(m_ship, otherShip);
				if (!alwaysTargetable && it->dist > ship_detect_dist)
					continue;
			}
		} else if ((it->body->GetType() == ObjectType::CARGOBODY || it->body->GetType() == ObjectType::HYPERSPACECLOUD)
			&& it->dist > ship_detect_dist)
			continue;
		else if (it->body->GetType() == ObjectType::BELTCLUSTER &&
			m_ship->GetFlightState() != Ship::SUPERCRUISE && it->dist > 5.0e6)
			continue;

		//selecting first valid target, but only if different then already selected
		if(!newTarget) {
			if (it->body->IsType(ObjectType::SHIP) || it->body->IsType(ObjectType::MISSILE)) {

				if(it->body != GetCombatTarget())
					newTarget = it->body;
			}
			else {
				if(it->body != GetNavTarget())
					newTarget = it->body;
			}

		}

		//If there was target previously selected we keep rolling till we find it
		//and then select next one. If no prevSelectTarget found the first valid is taken
		if (prevSelectTarget) {
			if (prevSelectTarget == it->body) {
				prevSelectTarget = nullptr;
				//next valid body will be selected
			}
			continue;
		}

		if (it->body->IsType(ObjectType::SHIP) || it->body->IsType(ObjectType::MISSILE)) {

			if(it->body != GetCombatTarget()) {
				newTarget = it->body;
				break;
			}
		}
		else {
			if(it->body != GetNavTarget()) {

				newTarget = it->body;
				break;
			}
		}
	}

	prevSelectTarget = newTarget;

	//newTarget is really new - not the same as current combat or nav target
	//if such fresh target was not found then newTarget should be null so we will
	//be toggling in such case
	if (newTarget) {
		if (newTarget->IsType(ObjectType::SHIP) || newTarget->IsType(ObjectType::MISSILE))
			SetCombatTarget(newTarget);
		else
			SetNavTarget(newTarget);
	} else {
		if (GetCombatTarget())
			SetCombatTarget(nullptr);
		else if (GetNavTarget())
			SetNavTarget(nullptr);
		else {
			Body *nearestStation = nullptr;
			double bestDist = 100000.0;
			for (Body *b : Pi::game->GetSpace()->GetBodies()) {
				if (!b || b->IsDead() || b->GetType() != ObjectType::SPACESTATION)
					continue;
				const double dist = m_ship->GetPositionRelTo(b).Length();
				if (dist < bestDist) {
					bestDist = dist;
					nearestStation = b;
				}
			}
			if (nearestStation)
				SetNavTarget(nearestStation);
		}
	}
}

void PlayerShipController::CycleHostiles()
{
	if (!InputBindings.active || !Pi::game || Pi::game->IsPaused() ||
		(Pi::GetView() != Pi::game->GetWorldView() && Pi::GetView() != Pi::game->GetSystemView()))
		return;
	Body *newTarget = Pi::player->GetSensors()->ChooseTarget(Sensors::CYCLE_HOSTILE, GetCombatTarget());
	SetCombatTarget(newTarget);
}

void PlayerShipController::ClearNavTarget()
{
	if (!InputBindings.active || !Pi::game || Pi::game->IsPaused() ||
		(Pi::GetView() != Pi::game->GetWorldView() && Pi::GetView() != Pi::game->GetSystemView()))
		return;
	if (Body *prev = GetNavTarget()) {
		if (GetFollowTarget() == prev)
			SetFollowTarget(nullptr);
		SetNavTarget(nullptr);
		if (m_ship && m_ship->GetSupercruise())
			m_ship->GetSupercruise()->ShowStatusMessage("NAVIGATION TARGET CLEARED", 2.5f);
	}
}

void PlayerShipController::ClearCombatTarget()
{
	if (!InputBindings.active || !Pi::game || Pi::game->IsPaused() ||
		(Pi::GetView() != Pi::game->GetWorldView() && Pi::GetView() != Pi::game->GetSystemView()))
		return;
	if (GetCombatTarget()) {
		SetCombatTarget(nullptr);
		if (m_ship && m_ship->GetSupercruise())
			m_ship->GetSupercruise()->ShowStatusMessage("COMBAT TARGET CLEARED", 2.5f);
	}
}

void PlayerShipController::CycleTargets(int direction)
{
	if (!InputBindings.active || !Pi::game || Pi::game->IsPaused() ||
		(Pi::GetView() != Pi::game->GetWorldView() && Pi::GetView() != Pi::game->GetSystemView()))
		return;
	const Sensors::TargetingCriteria crit = (direction < 0) ? Sensors::CYCLE_ALL_PREV : Sensors::CYCLE_ALL_NEXT;
	Body *newTarget = Pi::player->GetSensors()->ChooseTarget(crit, GetCombatTarget());
	SetCombatTarget(newTarget);
}

bool PlayerShipController::HasSubsystemTargetingComputer() const
{
	if (!m_ship)
		return false;
	const int cap = m_ship->Properties().Get("subsystem_targeting_cap");
	return cap > 0 && !m_ship->AreSensorsDisabled();
}

void PlayerShipController::SetTargetSubsystemId(const std::string &id)
{
	auto *gunManager = m_ship ? m_ship->GetComponent<GunManager>() : nullptr;
	if (id.empty() || !HasSubsystemTargetingComputer() || !m_combatTarget || !m_combatTarget->IsType(ObjectType::SHIP)) {
		m_targetSubsystemId.clear();
		if (gunManager)
			gunManager->ClearTrackingTargetOffset();
		return;
	}

	Ship *targetShip = static_cast<Ship *>(m_combatTarget);
	targetShip->EnsureDefaultSubsystems();
	const Subsystems::SubsystemNode *sub = targetShip->FindSubsystem(id);
	if (!sub) {
		m_targetSubsystemId.clear();
		if (gunManager)
			gunManager->ClearTrackingTargetOffset();
		return;
	}

	m_targetSubsystemId = sub->id;
	if (gunManager)
		gunManager->SetTrackingTargetOffset(sub->localPos);
}

bool PlayerShipController::GetTargetSubsystemWorldRelPos(vector3d &outRelPos) const
{
	if (m_targetSubsystemId.empty() || !m_ship || !m_combatTarget || !m_combatTarget->IsType(ObjectType::SHIP))
		return false;
	const Ship *targetShip = static_cast<const Ship *>(m_combatTarget);
	if (targetShip->GetFlightState() == Ship::SUPERCRUISE)
		return false;
	const Subsystems::SubsystemNode *sub = targetShip->FindSubsystem(m_targetSubsystemId);
	if (!sub)
		return false;

	const matrix3x3d targOrient = targetShip->GetOrientRelTo(m_ship->GetFrame());
	outRelPos = targetShip->GetPositionRelTo(m_ship) + (targOrient * sub->localPos);
	return true;
}

void PlayerShipController::CycleSubsystems(int direction)
{
	if (!InputBindings.active || !Pi::game || Pi::game->IsPaused() || !m_ship)
		return;
	if (Pi::GetView() != Pi::game->GetWorldView())
		return;
	if (!m_combatTarget || !m_combatTarget->IsType(ObjectType::SHIP))
		return;

	Ship *targetShip = static_cast<Ship *>(m_combatTarget);
	if (targetShip->GetFlightState() == Ship::SUPERCRUISE)
		return;

	if (!HasSubsystemTargetingComputer()) {
		if (SupercruiseController *sc = m_ship->GetSupercruise()) {
			if (m_ship->AreSensorsDisabled())
				sc->ShowStatusMessage("SENSORS OFFLINE — SUBSYSTEM TARGETING UNAVAILABLE", 3.5f);
			else
				sc->ShowStatusMessage("SUBSYSTEM TARGETING REQUIRES TARGETING COMPUTER", 3.5f);
		}
		Sound::BodyMakeNoise(m_ship, "notify_beep", 0.6f);
		return;
	}

	targetShip->EnsureDefaultSubsystems();
	const auto &nodes = targetShip->GetSubsystems();
	if (nodes.empty())
		return;

	// Cycle order: "" (Center Mass) followed by each installed subsystem node
	std::vector<std::string> cycleIds;
	cycleIds.reserve(nodes.size() + 1);
	cycleIds.emplace_back("");
	for (const auto &node : nodes) {
		cycleIds.push_back(node.id);
	}

	size_t curIdx = 0;
	for (size_t i = 0; i < cycleIds.size(); ++i) {
		if (cycleIds[i] == m_targetSubsystemId) {
			curIdx = i;
			break;
		}
	}

	const int step = (direction < 0) ? -1 : 1;
	const size_t nextIdx = size_t((int(curIdx) + step + int(cycleIds.size())) % int(cycleIds.size()));
	SetTargetSubsystemId(cycleIds[nextIdx]);
}

void PlayerShipController::ToggleCruise()
{
	if (Player *player = static_cast<Player *>(m_ship)) {
		if (player->IsTakingOff() || m_ship->GetFlightState() == Ship::UNDOCKING) {
			player->TakeoverUndocking();
			SetCruiseDirection(CRUISE_FWD);
			SetFlightControlState(CONTROL_FIXSPEED);
			return;
		}
	}

	if (m_ship->GetFlightState() != Ship::FLYING)
		return;

	if (GetFlightControlState() != CONTROL_FIXSPEED) {
		SetCruiseDirection(CRUISE_FWD);
		SetFlightControlState(CONTROL_FIXSPEED);
	} else {
		SetFlightControlState(CONTROL_MANUAL);
	}
}

void PlayerShipController::ToggleSupercruise()
{
	if (!Pi::game || Pi::game->IsPaused() || !m_ship || Pi::player->IsDead())
		return;
	if (!InputBindings.active || (Pi::GetView() != Pi::game->GetWorldView() && Pi::GetView() != Pi::game->GetSystemView()))
		return;
	if (SupercruiseController *sc = m_ship->GetSupercruise()) {
		sc->Toggle();
	}
}

void PlayerShipController::TriggerFrameShiftDrive()
{
	if (!Pi::game || Pi::game->IsPaused() || !m_ship || Pi::player->IsDead())
		return;
	if (!InputBindings.active || (Pi::GetView() != Pi::game->GetWorldView() && Pi::GetView() != Pi::game->GetSystemView()))
		return;
	if (m_ship->IsHyperspaceActive()) {
		m_ship->AbortHyperjump();
		return;
	}
	if (m_ship->GetFlightState() != Ship::FLYING && m_ship->GetFlightState() != Ship::SUPERCRUISE)
		return;
	SupercruiseController *sc = m_ship->GetSupercruise();
	if (sc && sc->GetCooldown() > 0.05f) {
		sc->ShowStatusMessage("FSD COOLDOWN ACTIVE", 2.5f);
		Sound::BodyMakeNoise(m_ship, "notify_beep", 0.7f);
		return;
	}
	if (m_ship->AreHardpointsDeployed()) {
		if (sc)
			sc->ShowStatusMessage("CANNOT ENGAGE HYPERJUMP: HARDPOINTS DEPLOYED", 3.0f);
		Sound::BodyMakeNoise(m_ship, "notify_beep", 0.7f);
		return;
	}
	// Delegate hyperjump / emergency jump execution to Lua helper (never falls back to Supercruise).
	LuaObject<Player>::CallMethod<bool>(Pi::player, "TrySmartHyperjump");
}

void PlayerShipController::ThrottleZeroOr75()
{
	if (!m_ship || AreControlsLocked())
		return;
	if (m_ship->GetFlightState() == Ship::SUPERCRUISE) {
		if (SupercruiseController *sc = m_ship->GetSupercruise()) {
			sc->SetThrottle(0.75);
			sc->ShowStatusMessage("SUPERCRUISE THROTTLE: 75%", 2.0f);
		}
		return;
	}
	if (m_ship->GetFlightState() == Ship::FLYING) {
		if (GetFlightControlState() == CONTROL_FIXSPEED) {
			m_cruiseSpeed = 0.0;
		} else {
			SetFlightControlState(CONTROL_FIXHEADING_KILLROT);
		}
		if (SupercruiseController *sc = m_ship->GetSupercruise()) {
			sc->ShowStatusMessage("THROTTLE: 0%", 1.8f);
		}
	}
}

void PlayerShipController::ToggleShipLights()
{
	if (!Pi::game || Pi::game->IsPaused() || !m_ship || Pi::player->IsDead())
		return;
	if (!InputBindings.active || Pi::GetView() != Pi::game->GetWorldView())
		return;
	if (m_ship->GetFlightState() == Ship::SUPERCRUISE || m_ship->GetFlightState() == Ship::HYPERSPACE)
		return;
	const bool fwdOn = m_ship->GetForwardLightsEnabled();
	m_ship->SetForwardLightsEnabled(!fwdOn);
	if (m_ship->GetWheelState() >= 0.05f || m_ship->GetFlightState() == Ship::LANDED || m_ship->GetFlightState() == Ship::DOCKED)
		m_ship->SetLandingLightsEnabled(!fwdOn);
	Sound::BodyMakeNoise(m_ship, "OK", 0.5f);
	if (SupercruiseController *sc = m_ship->GetSupercruise()) {
		sc->ShowStatusMessage(!fwdOn ? "SHIP LIGHTS: ON" : "SHIP LIGHTS: OFF", 1.8f);
	}
}

void PlayerShipController::SelectHighestThreat()
{
	if (!InputBindings.active || !Pi::game || Pi::game->IsPaused() || !m_ship)
		return;
	Body *threat = Pi::player->GetSensors()->ChooseTarget(Sensors::TARGET_NEAREST_HOSTILE, nullptr);
	SetCombatTarget(threat);
	if (!threat) {
		if (SupercruiseController *sc = m_ship->GetSupercruise()) {
			sc->ShowStatusMessage("NO HOSTILE CONTACTS", 2.0f);
		}
	}
}

void PlayerShipController::CycleFireGroup(int direction)
{
	if (!m_ship || !Pi::game || !Pi::game->GetWorldView())
		return;
	const int newGroup = Pi::game->GetWorldView()->CycleActiveWeaponGroup(direction);
	if (SupercruiseController *sc = m_ship->GetSupercruise()) {
		char buf[48];
		snprintf(buf, sizeof(buf), "FIRE GROUP %d", newGroup + 1);
		sc->ShowStatusMessage(buf, 1.8f);
	}
}

void PlayerShipController::ToggleTransponder()
{
	if (!Pi::game || Pi::game->IsPaused() || !m_ship || Pi::player->IsDead())
		return;
	if (!InputBindings.active || (Pi::GetView() != Pi::game->GetWorldView() && Pi::GetView() != Pi::game->GetSystemView()))
		return;
	const bool on = m_ship->ToggleTransponder();
	Sound::BodyMakeNoise(m_ship, "OK", 0.7f);
	if (SupercruiseController *sc = m_ship->GetSupercruise()) {
		sc->ShowStatusMessage(on ? "TRANSPONDER: INITIALIZING" : "TRANSPONDER: OFF — RUNNING DARK", 3.0f);
	}
}

Body *PlayerShipController::GetCombatTarget() const
{
	return m_combatTarget;
}

Body *PlayerShipController::GetNavTarget() const
{
	return m_navTarget;
}

Body *PlayerShipController::GetFollowTarget() const
{
	return m_followTarget;
}

void PlayerShipController::SetCombatTarget(Body *const target, bool setFollowTo)
{
	if (target && target->IsType(ObjectType::SHIP) &&
		!SupercruiseController::IsShipVisibleToPlayer(m_ship, static_cast<const Ship *>(target))) {
		return;
	}

	if (setFollowTo)
		SetFollowTarget(target);

	const bool changed = (m_combatTarget != target);
	m_combatTarget = target;
	if (changed || !target)
		m_targetSubsystemId.clear();

	if (auto *gunManager = m_ship->GetComponent<GunManager>()) {
		gunManager->SetTrackingTarget(target);
		if (changed || !target)
			gunManager->ClearTrackingTargetOffset();
	}
	onChangeTarget.emit(target);
}

void PlayerShipController::SetNavTarget(Body *const target)
{
	if (target && target->IsType(ObjectType::SHIP) &&
		!SupercruiseController::IsShipVisibleToPlayer(m_ship, static_cast<const Ship *>(target))) {
		return;
	}

	m_navTarget = target;
	onChangeTarget.emit(target);
}

void PlayerShipController::SetFollowTarget(Body *const target)
{
	m_followTarget = target;

	// Ensure we do not have sudden acceleration spikes when switching targets
	if (m_followTarget)
		m_followTargetPrevVel = m_followTarget->GetVelocityRelTo(m_ship->GetFrame());
	else
		m_followTargetPrevVel = vector3d();
}

void PlayerShipController::SetCruiseDirection(CruiseDirection dir)
{
	if (m_ship && m_ship->IsType(ObjectType::PLAYER)) {
		Player *player = static_cast<Player *>(m_ship);
		if (dir == CRUISE_FWD && (player->IsTakingOff() || m_ship->GetFlightState() == Ship::UNDOCKING)) {
			player->TakeoverUndocking();
		}
	}

	m_cruiseDirection = dir;
	if (m_flightControlState == CONTROL_FIXSPEED) Util::SetCruiseSpeedFromActualVelocity(*this);
}

// 'cruise speed' is pretty different from real speed, but not too much
bool PlayerShipController::IsShipDrifting()
{
	vector3d setVel;

	const double MIN_DIFFERENCE_SQ = 10.0 * 10.0; // m/s (squared)
	// if the gap is too big it's not a drift either
	const double MAX_DIFFERENCE_SQ = 1000.0 * 1000.0;

	vector3d factVel = m_ship->GetVelocity() - Util::GetFollowBaseVelocity(*this);

	switch (GetCruiseDirection()) {
	case CRUISE_FWD:
		setVel = -m_ship->GetOrient().VectorZ() * m_cruiseSpeed;
		break;
	case CRUISE_UP:
		setVel = m_ship->GetOrient().VectorY() * m_cruiseSpeed;
		break;
	default:
		assert(false && "Unknown cruise mode");
	}

	return (factVel - setVel).LengthSqr() > MIN_DIFFERENCE_SQ && (factVel - setVel).LengthSqr() < MAX_DIFFERENCE_SQ;
}
