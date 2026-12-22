// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "ShipViewController.h"
#include <SDL_timer.h>

#include "CameraController.h"
#include "GameConfig.h"
#include "GameSaveError.h"
#include "Headtracker.h"
#include "Input.h"
#include "Json.h"
#include "WorldView.h"

#include "Pi.h"
#include "Player.h"
#include "PlayerShipController.h"

namespace {
	static const float MOUSELOOK_SPEED = 0.45 * 0.01;
	static const float ZOOM_SPEED = 1.f;
	static const float WHEEL_SENSITIVITY = .05f; // Should be a variable in user settings.
} // namespace

REGISTER_INPUT_BINDING(ShipViewController)
{
	using namespace InputBindings;
	using B = GamepadButtonId;

	Input::BindingGroup *group = input->GetBindingPage("ShipView")->GetBindingGroup("GeneralViewControls");

	input->AddAxisBinding("BindCameraRoll", group, Axis({}, { SDLK_KP_1 }, { SDLK_KP_3 }));
	input->AddAxisBinding("BindCameraPitch", group, Axis({}, { SDLK_KP_2 }, { SDLK_KP_8 }));
	input->AddAxisBinding("BindCameraYaw", group, Axis({}, { SDLK_KP_4 }, { SDLK_KP_6 }));
	input->AddAxisBinding("BindViewZoom", group, Axis({}, { SDLK_EQUALS }, { SDLK_MINUS }));

	input->AddAxisBinding("BindLookYaw", group, Axis());
	input->AddAxisBinding("BindLookPitch", group, Axis());

	input->AddActionBinding("BindFrontCamera", group, Action({ SDLK_KP_8 }));
	input->AddActionBinding("BindRearCamera", group, Action({ SDLK_KP_2 }));
	input->AddActionBinding("BindLeftCamera", group, Action({ SDLK_KP_4 }));
	input->AddActionBinding("BindRightCamera", group, Action({ SDLK_KP_6 }));
	input->AddActionBinding("BindTopCamera", group, Action({ SDLK_KP_9 }));
	input->AddActionBinding("BindBottomCamera", group, Action({ SDLK_KP_3 }));

	input->AddActionBinding("BindCycleCameraMode", group, Action({ SDLK_F1, SDLK_LCTRL }, {}, { KeyBinding::Gamepad(B::DpadRight), KeyBinding::Gamepad(B::East) }));
	input->AddActionBinding("BindResetCamera", group, Action({ SDLK_HOME }));
	input->AddActionBinding("BindToggleHeadlook", group, Action({}, {}, { KeyBinding::Gamepad(B::R3) }));
}

void ShipViewController::InputBinding::RegisterBindings()
{
	cameraRoll = AddAxis("BindCameraRoll");
	cameraPitch = AddAxis("BindCameraPitch");
	cameraYaw = AddAxis("BindCameraYaw");
	cameraZoom = AddAxis("BindViewZoom");

	lookYaw = AddAxis("BindLookYaw");
	lookPitch = AddAxis("BindLookPitch");

	frontCamera = AddAction("BindFrontCamera");
	rearCamera = AddAction("BindRearCamera");
	leftCamera = AddAction("BindLeftCamera");
	rightCamera = AddAction("BindRightCamera");
	topCamera = AddAction("BindTopCamera");
	bottomCamera = AddAction("BindBottomCamera");

	cycleCameraMode = AddAction("BindCycleCameraMode");
	resetCamera = AddAction("BindResetCamera");
	toggleHeadlook = AddAction("BindToggleHeadlook");
}

ShipViewController::ShipViewController(WorldView *v) :
	ViewController(v),
	m_camType(CAM_INTERNAL),
	headtracker_input_priority(false),
	m_mouseActive(false),
	InputBindings(Pi::input)
{
	InputBindings.RegisterBindings();
	m_toggleHeadlookConn = InputBindings.toggleHeadlook->onPressed.connect(
		[this]() { this->TogglePadHeadlook(); });
	m_cycleCameraModeConn = InputBindings.cycleCameraMode->onPressed.connect(
		[this]() { this->CycleCameraMode(); });
}

ShipViewController::~ShipViewController()
{}

void ShipViewController::LoadFromJson(const Json &jsonObj)
{
	if (!jsonObj["cam_type"].is_number_integer())
		throw SavedGameCorruptException();

	m_freelookLocked = false;
	m_ignoreMouseLookUntilRelease = false;

	SetCamType(jsonObj["cam_type"]);

	m_internalCameraController->LoadFromJson(jsonObj);
	m_externalCameraController->LoadFromJson(jsonObj);
	m_siderealCameraController->LoadFromJson(jsonObj);
	m_flybyCameraController->LoadFromJson(jsonObj);
}

void ShipViewController::SaveToJson(Json &jsonObj)
{
	jsonObj["cam_type"] = int(m_camType);
	m_internalCameraController->SaveToJson(jsonObj);
	m_externalCameraController->SaveToJson(jsonObj);
	m_siderealCameraController->SaveToJson(jsonObj);
	m_flybyCameraController->SaveToJson(jsonObj);
}

void ShipViewController::Init()
{
	RefCountedPtr<CameraContext> m_cameraContext = m_parentView->GetCameraContext();
	m_internalCameraController.reset(new InternalCameraController(m_cameraContext, Pi::player));
	m_externalCameraController.reset(new ExternalCameraController(m_cameraContext, Pi::player));
	m_siderealCameraController.reset(new SiderealCameraController(m_cameraContext, Pi::player));
	m_flybyCameraController.reset(new FlyByCameraController(m_cameraContext, Pi::player));
	m_freelookLocked = false;
	m_ignoreMouseLookUntilRelease = false;
	SetCamType(m_camType); //set the active camera

	// setup camera smoothing
	// TODO: expose this via UI once setting/updating config values from Lua is nicer
	m_internalCameraController->SetSmoothingEnabled(Pi::config->Int("CameraSmoothing", 0));

	m_headtrackingManager.reset(new HeadtrackingManager());
	if (Pi::config->Int("EnableHeadtracking", 0) != 0) {
		std::string headtrackingIP = Pi::config->String("HeadtrackingIP", "");
		int port = Pi::config->Int("HeadtrackingPort", 4242);
		m_headtrackingManager->Connect(headtrackingIP.c_str(), port);
	}
}

void ShipViewController::Activated()
{
	Pi::input->AddInputFrame(&InputBindings);

	m_onMouseWheelCon =
		Pi::input->onMouseWheel.connect(sigc::mem_fun(this, &ShipViewController::MouseWheel));

	Pi::player->GetPlayerController()->SetMouseForRearView(GetCamType() == CAM_INTERNAL && m_internalCameraController->GetMode() == InternalCameraController::MODE_REAR);
	Pi::player->SetFlag(Body::FLAG_DRAW_EXCLUDE, !IsExteriorView());
}

void ShipViewController::Deactivated()
{
	Pi::player->SetFlag(Body::FLAG_DRAW_EXCLUDE, false);
	Pi::input->RemoveInputFrame(&InputBindings);

	if (m_mouseActive) {
		m_mouseActive = false;
		m_ignoreMouseLookUntilRelease = false;
		if (Pi::input) {
			Pi::input->SetCapturingMouse(false);
		}
	}
	m_padHeadlookActive = false;

	m_onMouseWheelCon.disconnect();
}

void ShipViewController::SetCamType(enum CamType c)
{
	// TODO: add collision testing for external cameras to avoid clipping through
	// stations / spaceports the ship is docked to.

	if (c != m_camType)
		m_activeCameraController->OnDeactivated();

	switch (c) {
	case CAM_INTERNAL:
		m_activeCameraController = m_internalCameraController.get();
		Pi::player->OnCockpitActivated();
		break;
	case CAM_EXTERNAL:
		m_activeCameraController = m_externalCameraController.get();
		break;
	case CAM_SIDEREAL:
		m_activeCameraController = m_siderealCameraController.get();
		break;
	case CAM_FLYBY:
		m_activeCameraController = m_flybyCameraController.get();
		break;
	}

	if (c != m_camType)
		m_activeCameraController->OnActivated();

	m_camType = c;
	if (m_camType != CAM_INTERNAL) {
		headtracker_input_priority = false;
		m_freelookLocked = false;
		m_ignoreMouseLookUntilRelease = false;
	}

	Pi::player->SetFlag(Body::FLAG_DRAW_EXCLUDE, !IsExteriorView());
	Pi::player->GetPlayerController()->SetMouseForRearView(m_camType == CAM_INTERNAL && m_internalCameraController->GetMode() == InternalCameraController::MODE_REAR);

	m_activeCameraController->Reset();

	onChangeCamType.emit();
}

void ShipViewController::SetFreelookLocked(bool locked)
{
	m_freelookLocked = locked;
	if (!m_freelookLocked && m_internalCameraController) {
		m_internalCameraController->SetSmoothingEnabled(true);
		m_internalCameraController->SetRotationAngles({ 0.0f, 0.0f, 0.0f });
	}
}

bool ShipViewController::ToggleFreelookLocked()
{
	SetFreelookLocked(!m_freelookLocked);
	Sound::PlaySfx("Click", 0.3, 0.3, false);
	return m_freelookLocked;
}

void ShipViewController::SetPadHeadlookActive(bool active)
{
	m_padHeadlookActive = active;
	if (!m_padHeadlookActive && !IsExteriorView() && m_internalCameraController) {
		m_internalCameraController->SetSmoothingEnabled(true);
		m_internalCameraController->SetRotationAngles({ 0.0f, 0.0f, 0.0f });
	}
}

bool ShipViewController::TogglePadHeadlook()
{
	SetPadHeadlookActive(!m_padHeadlookActive);
	Sound::PlaySfx("Click", 0.3, 0.3, false);
	return m_padHeadlookActive;
}

void ShipViewController::CycleCameraMode()
{
	if (!Pi::game || Pi::game->IsPaused() || !Pi::player || Pi::player->IsDead())
		return;
	if (Pi::GetView() != Pi::game->GetWorldView())
		return;
	CamType next = CAM_INTERNAL;
	switch (m_camType) {
	case CAM_INTERNAL: next = CAM_EXTERNAL; break;
	case CAM_EXTERNAL: next = CAM_SIDEREAL; break;
	case CAM_SIDEREAL: next = CAM_FLYBY; break;
	case CAM_FLYBY:    next = CAM_INTERNAL; break;
	}
	SetCamType(next);
	Sound::PlaySfx("Click", 0.3, 0.3, false);
}

bool ShipViewController::IsExteriorView() const
{
	return m_camType != CAM_INTERNAL;
}

void ShipViewController::ChangeInternalCameraMode(InternalCameraController::Mode m)
{
	if (m_internalCameraController->GetMode() != m)
		// TODO: find a way around this, or move it to a dedicated system.
		Sound::PlaySfx("Click", 0.3, 0.3, false);
	m_internalCameraController->SetMode(m);
	Pi::player->GetPlayerController()->SetMouseForRearView(m_camType == CAM_INTERNAL && m_internalCameraController->GetMode() == InternalCameraController::MODE_REAR);
}

void ShipViewController::Update()
{
	auto *cam = static_cast<MoveableCameraController *>(m_activeCameraController);
	auto frameTime = Pi::GetFrameTime();

	bool enableHeadtracking = Pi::config->Int("EnableHeadtracking", 0) != 0;
	if (enableHeadtracking && !m_headtrackingManager->IsConnected()) {
		std::string headtrackingIP = Pi::config->String("HeadtrackingIP", "");
		int port = Pi::config->Int("HeadtrackingPort", 4242);
		m_headtrackingManager->Connect(headtrackingIP.c_str(), port);
	} else if (!enableHeadtracking && m_headtrackingManager->IsConnected()) {
		m_headtrackingManager->Disconnect();
	}

	m_headtrackingManager->Update();

	if (!InputBindings.active) {
		m_activeCameraController->Update();

		if (m_mouseActive) {
			m_mouseActive = false;
			Pi::input->SetCapturingMouse(false);
		}

		return;
	}

	if (GetCamType() == CAM_INTERNAL) {
		if (InputBindings.frontCamera->IsActive())
			ChangeInternalCameraMode(InternalCameraController::MODE_FRONT);
		else if (InputBindings.rearCamera->IsActive())
			ChangeInternalCameraMode(InternalCameraController::MODE_REAR);
		else if (InputBindings.leftCamera->IsActive())
			ChangeInternalCameraMode(InternalCameraController::MODE_LEFT);
		else if (InputBindings.rightCamera->IsActive())
			ChangeInternalCameraMode(InternalCameraController::MODE_RIGHT);
		else if (InputBindings.topCamera->IsActive())
			ChangeInternalCameraMode(InternalCameraController::MODE_TOP);
		else if (InputBindings.bottomCamera->IsActive())
			ChangeInternalCameraMode(InternalCameraController::MODE_BOTTOM);

		vector3f rotate = vector3f(
			InputBindings.lookPitch->GetValue() * M_PI / 2.0,
			InputBindings.lookYaw->GetValue() * M_PI / 2.0,
			0.0);

		if (m_padHeadlookActive && Pi::input) {
			const float invH = Pi::input->GetGamepadInvertAxis("headlook") ? -1.0f : 1.0f;
			const float padYaw = Pi::input->GetGamepadAxisValue(InputBindings::GamepadAxisId::RightX);
			const float padPitch = Pi::input->GetGamepadAxisValue(InputBindings::GamepadAxisId::RightY) * invH;
			rotate.y += padYaw * float(M_PI * 0.55);
			rotate.x += padPitch * float(M_PI * 0.40);
		}

		const HeadtrackingManager::State *headState = m_headtrackingManager->GetHeadState();
		vector3f headRot = vector3f(
			DEG2RAD(-headState->pitch),
			DEG2RAD(-headState->yaw),
			DEG2RAD(headState->roll));

		if (headRot.LengthSqr() > 0.0001) {
			cam->SetRotationAngles(headRot);
			headtracker_input_priority = true;
		} else if (m_padHeadlookActive) {
			cam->SetRotationAngles(rotate);
			headtracker_input_priority = true;
		} else if (rotate.LengthSqr() > 0.0001) {
			cam->SetRotationAngles(rotate);
			headtracker_input_priority = true;
		} else if (headtracker_input_priority) {
			cam->SetRotationAngles({ 0.0, 0.0, 0.0 });
			headtracker_input_priority = false;
		}
	} else {
		vector3d rotate = vector3d(
			-InputBindings.cameraPitch->GetValue(),
			InputBindings.cameraYaw->GetValue(),
			InputBindings.cameraRoll->GetValue());

		if (m_padHeadlookActive && Pi::input) {
			const float invH = Pi::input->GetGamepadInvertAxis("headlook") ? -1.0f : 1.0f;
			rotate.y += double(Pi::input->GetGamepadAxisValue(InputBindings::GamepadAxisId::RightX)) * 1.4;
			rotate.x += double(Pi::input->GetGamepadAxisValue(InputBindings::GamepadAxisId::RightY)) * 1.4 * invH;
		}

		rotate *= frameTime;

		// Horribly abuse our knowledge of the internals of cam->RotateUp/Down.
		// Applied in YXZ order because reasons.
		if (rotate.y != 0.0) cam->YawCamera(rotate.y);
		if (rotate.x != 0.0) cam->PitchCamera(rotate.x);
		if (rotate.z != 0.0) cam->RollCamera(rotate.z);
	}

	if (InputBindings.cameraZoom->IsActive())
		cam->ZoomEvent(-InputBindings.cameraZoom->GetValue() * ZOOM_SPEED * frameTime);
	if (InputBindings.resetCamera->IsActive()) {
		cam->Reset();
		m_freelookLocked = false;
	}
	cam->ZoomEventUpdate(frameTime);

	int mouseMotion[2];
	Pi::input->GetMouseMotion(mouseMotion);

	// camera mouselook:
	// - in internal view, double-clicking MMB toggles persistent Freelook Lock ON/OFF
	// - in exterior views, double-clicking MMB resets camera orientation like Home
	bool mouse_down = Pi::input->MouseButtonState(SDL_BUTTON_MIDDLE);
	if (mouse_down && !headtracker_input_priority) {
		if (!m_mouseActive) {
			m_mouseActive = true;
			Pi::input->SetCapturingMouse(true);

			const Uint32 nowMs = SDL_GetTicks();
			if (m_lastMiddleClickMs != 0 && (nowMs - m_lastMiddleClickMs) <= 350) {
				if (!IsExteriorView()) {
					ToggleFreelookLocked();
					m_ignoreMouseLookUntilRelease = !m_freelookLocked;
				} else {
					cam->Reset();
				}
				m_lastMiddleClickMs = 0;
			} else {
				m_lastMiddleClickMs = nowMs;
			}
		}

		if (!m_ignoreMouseLookUntilRelease) {
			if (!IsExteriorView() && m_internalCameraController) {
				m_internalCameraController->SetSmoothingEnabled(Pi::config->Int("CameraSmoothing", 0) != 0);
			}

			// invert the mouse input to convert between screen coordinates and
			// right-hand coordinate system rotation.
			cam->YawCamera(float(-mouseMotion[0]) * MOUSELOOK_SPEED / M_PI);
			cam->PitchCamera(float(-mouseMotion[1]) * MOUSELOOK_SPEED / M_PI);
		}
	}

	if (!mouse_down && m_mouseActive) {
		m_mouseActive = false;
		m_ignoreMouseLookUntilRelease = false;
		Pi::input->SetCapturingMouse(false);
	}

	// In internal cockpit view, the 2D HUD center reticle is fixed at the viewport center.
	// When middle-mouse freelook and headlook are released (and freelook is not locked),
	// or during hyperjump alignment/surge, return internal camera rotation angles to (0, 0)
	// so the cockpit camera, skybox, and HUD alignment markers match the ship's true forward vector (-Z).
	if (!IsExteriorView() && m_internalCameraController) {
		if (Pi::player && Pi::player->IsHyperspaceJumpSurging()) {
			if (m_internalCameraController->GetMode() != InternalCameraController::MODE_FRONT)
				m_internalCameraController->SetMode(InternalCameraController::MODE_FRONT);
			m_freelookLocked = false;
			m_padHeadlookActive = false;
			m_internalCameraController->SetSmoothingEnabled(false);
			m_internalCameraController->SetRotationAngles({ 0.0f, 0.0f, 0.0f });
		} else if (!mouse_down && !headtracker_input_priority && !m_freelookLocked && !m_padHeadlookActive) {
			m_internalCameraController->SetSmoothingEnabled(true);
			m_internalCameraController->SetRotationAngles({ 0.0f, 0.0f, 0.0f });
		}
	}

	m_activeCameraController->Update();
}

void ShipViewController::Draw(Camera *camera)
{
	// Render cockpit
	// XXX camera should rotate inside cockpit, not rotate the cockpit around in the world
	if (!IsExteriorView() && Pi::player->GetCockpit() && m_internalCameraController->GetMode() == InternalCameraController::MODE_FRONT)
		Pi::player->GetCockpit()->RenderCockpit(Pi::renderer, camera, camera->GetContext()->GetTempFrame());
}

void ShipViewController::MouseWheel(bool up)
{
	MoveableCameraController *cam = static_cast<MoveableCameraController *>(m_activeCameraController);

	if (!up) // Zoom out
		cam->ZoomEvent(ZOOM_SPEED * WHEEL_SENSITIVITY);
	else
		cam->ZoomEvent(-ZOOM_SPEED * WHEEL_SENSITIVITY);
}
