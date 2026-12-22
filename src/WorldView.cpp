// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "WorldView.h"
#include "BeltClusterBody.h"

#include "DateTime.h"
#include "FileSystem.h"
#include "Frame.h"
#include "Game.h"
#include "GameConfig.h"
#include "GameSaveError.h"
#include "HudTrail.h"
#include "HyperspaceCloud.h"
#include "Input.h"
#include "Json.h"
#include "lua/LuaEvent.h"
#include "Pi.h"
#include "Planet.h"
#include "Player.h"
#include "PngWriter.h"
#include "ScreenshotOverlay.h"
#include <SDL_keycode.h>
#include "SectorView.h"
#include "Sensors.h"
#include "SpeedLines.h"
#include "Star.h"
#include "TerrainBody.h"
#include "planet/AsteroidBeltField.h"
#include "planet/WeatherEffects.h"
#include "planet/WeatherSystem.h"
#include "graphics/Graphics.h"
#include "graphics/Material.h"
#include "graphics/RenderState.h"
#include "graphics/RenderTarget.h"
#include "graphics/Renderer.h"
#include "graphics/TextureBuilder.h"
#include "graphics/VertexArray.h"
#include "imgui/imgui.h"
#include "matrix4x4.h"
#include "MathUtil.h"
#include "Space.h"
#include "SpaceStation.h"
#include "galaxy/RingStyle.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "pigui/PiGui.h"
#include "ship/GunManager.h"
#include "ship/PlayerShipController.h"
#include "ship/ShipViewController.h"
#include "ship/SupercruiseController.h"
#include "sound/Sound.h"

#include <algorithm>
#include <cmath>
#include <ctime>

WorldView::~WorldView() {}

namespace {
	static const float HUD_CROSSHAIR_SIZE = 8.0f;
	static const Color green(0, 255, 0, 204);
	static const Color red(255, 0, 0, 128);
} // namespace

REGISTER_INPUT_BINDING(WorldView)
{
	using namespace InputBindings;
	using B = GamepadButtonId;
	Input::BindingGroup *group = input->GetBindingPage("General")->GetBindingGroup("Miscellaneous");

	input->AddActionBinding("BindToggleHudMode", group, Action({ SDLK_TAB }, {}, { KeyBinding::Gamepad(B::DpadUp), KeyBinding::Gamepad(B::North) }));
	input->AddActionBinding("BindIncreaseTimeAcceleration", group, Action({ SDLK_PAGEUP }, {}, { KeyBinding::Gamepad(B::DpadRight) }));
	input->AddActionBinding("BindDecreaseTimeAcceleration", group, Action({ SDLK_PAGEDOWN }, {}, { KeyBinding::Gamepad(B::DpadLeft) }));
	// universal axes for selecting an item from a radial menu
	input->AddAxisBinding("BindRadialHorizontalSelection", group, Axis({}, { SDLK_LEFT }, { SDLK_RIGHT }).WithPad(JoyAxis::Gamepad(GamepadAxisId::LeftX, 1)));
	input->AddAxisBinding("BindRadialVerticalSelection", group, Axis({}, { SDLK_UP }, { SDLK_DOWN }).WithPad(JoyAxis::Gamepad(GamepadAxisId::LeftY, 1)));
	// radial menu activators
	input->AddActionBinding("BindFlightAssistRadial", group, Action{});
	input->AddActionBinding("BindFixheadingRadial", group, Action{});
	input->AddActionBinding("BindTargetRadial", group, Action({}, {}, { KeyBinding::Gamepad(B::L2), KeyBinding::Gamepad(B::South) }));
	input->AddActionBinding("BindSmartAutopilot", group, Action({}, {}, { KeyBinding::Gamepad(B::R2), KeyBinding::Gamepad(B::North) }));
	input->AddActionBinding("BindDiscoveryScan", group, Action({ SDLK_b }, { KeyBinding::Gamepad(B::L3) }, { KeyBinding::Gamepad(B::L1), KeyBinding::Gamepad(B::North) }));
	input->AddActionBinding("BindScreenshotMode", group, Action({ SDLK_F10 }));

	Input::BindingGroup *navGroup = input->GetBindingPage("NavigationUI")->GetBindingGroup("ViewsAndPanels");
	input->AddActionBinding("BindOpenSectorMap", navGroup, Action({}, {}, { KeyBinding::Gamepad(B::DpadLeft), KeyBinding::Gamepad(B::North) }));
	input->AddActionBinding("BindOpenSystemMap", navGroup, Action({}, {}, { KeyBinding::Gamepad(B::DpadRight), KeyBinding::Gamepad(B::North) }));
	input->AddActionBinding("BindOpenSurfaceOrScanner", navGroup, Action({}, {}, { KeyBinding::Gamepad(B::R1), KeyBinding::Gamepad(B::North) }));
	input->AddActionBinding("BindOpenInfoView", navGroup, Action({}, {}, { KeyBinding::Gamepad(B::DpadDown), KeyBinding::Gamepad(B::West) }));
	input->AddActionBinding("BindOpenCommsOrStation", navGroup, Action({}, {}, { KeyBinding::Gamepad(B::DpadUp), KeyBinding::Gamepad(B::West) }));
	input->AddActionBinding("BindFocusLeftSidebar", navGroup, Action({}, {}, { KeyBinding::Gamepad(B::DpadLeft), KeyBinding::Gamepad(B::West) }));
	input->AddActionBinding("BindFocusRightSidebar", navGroup, Action({}, {}, { KeyBinding::Gamepad(B::DpadRight), KeyBinding::Gamepad(B::West) }));
	input->AddActionBinding("BindToggleShipInternals", navGroup, Action({}, {}, { KeyBinding::Gamepad(B::Select) }));
	input->AddActionBinding("BindOpenGameMenu", navGroup, Action({}, {}, { KeyBinding::Gamepad(B::Start) }));

	Input::BindingGroup *uiGroup = input->GetBindingPage("NavigationUI")->GetBindingGroup("UIControls");
	input->AddActionBinding("BindUiConfirm", uiGroup, Action({}, {}, { KeyBinding::Gamepad(B::South) }));
	input->AddActionBinding("BindUiCancel", uiGroup, Action({}, {}, { KeyBinding::Gamepad(B::East) }));
	input->AddActionBinding("BindUiTabPrev", uiGroup, Action({}, {}, { KeyBinding::Gamepad(B::L1) }));
	input->AddActionBinding("BindUiTabNext", uiGroup, Action({}, {}, { KeyBinding::Gamepad(B::R1) }));
	input->AddActionBinding("BindUiPanePrev", uiGroup, Action({}, {}, { KeyBinding::Gamepad(B::L2) }));
	input->AddActionBinding("BindUiPaneNext", uiGroup, Action({}, {}, { KeyBinding::Gamepad(B::R2) }));
	input->AddActionBinding("BindUiSecondary", uiGroup, Action({}, {}, { KeyBinding::Gamepad(B::West) }));
	input->AddActionBinding("BindUiQuickAction", uiGroup, Action({}, {}, { KeyBinding::Gamepad(B::North) }));
	input->AddActionBinding("BindUiMenu", uiGroup, Action({}, {}, { KeyBinding::Gamepad(B::Start) }));
}

void WorldView::InputBinding::RegisterBindings()
{
	toggleHudMode = AddAction("BindToggleHudMode");
	increaseTimeAcceleration = AddAction("BindIncreaseTimeAcceleration");
	decreaseTimeAcceleration = AddAction("BindDecreaseTimeAcceleration");
	AddAxis("BindRadialVerticalSelection");
	AddAxis("BindRadialHorizontalSelection");
	AddAction("BindFlightAssistRadial");
	AddAction("BindFixheadingRadial");
	AddAction("BindTargetRadial");
	discoveryScan = AddAction("BindDiscoveryScan");
	screenshotMode = AddAction("BindScreenshotMode");
}

WorldView::WorldView(Game *game) :
	View("WorldView"),
	m_game(game),
	InputBindings(Pi::input)
{
	InitObject();
}

WorldView::WorldView(const Json &jsonObj, Game *game) :
	View("WorldView"),
	m_game(game),
	InputBindings(Pi::input)
{
	if (!jsonObj["world_view"].is_object()) throw SavedGameCorruptException();
	Json worldViewObj = jsonObj["world_view"];

	InitObject();

	shipView->LoadFromJson(worldViewObj);
}

void WorldView::InitObject()
{
	m_labelsOn = true;

	Graphics::MaterialDescriptor desc;

	Graphics::RenderStateDesc rsd;
	rsd.blendMode = Graphics::BLEND_ALPHA;
	rsd.depthWrite = false;
	rsd.depthTest = false;
	rsd.primitiveType = Graphics::LINE_SINGLE;
	m_indicatorMat.reset(Pi::renderer->CreateMaterial("vtxColor", desc, rsd, m_indicator.GetVertexFormat()));

	Graphics::RenderStateDesc scGlowRsd;
	scGlowRsd.blendMode = Graphics::BLEND_ALPHA_ONE;
	scGlowRsd.depthWrite = false;
	scGlowRsd.depthTest = true;
	scGlowRsd.cullMode = Graphics::CULL_NONE;
	Graphics::MaterialDescriptor scGlowDesc;
	scGlowDesc.textures = 1;
	scGlowDesc.vertexColors = true;
	auto scGlowVfmt = Graphics::VertexFormatDesc::FromAttribSet(
		Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0);
	m_scGlowMat.reset(Pi::renderer->CreateMaterial("unlit", scGlowDesc, scGlowRsd, scGlowVfmt));
	Graphics::Texture *scGlowTex = Graphics::TextureBuilder::Billboard("textures/halo.dds").GetOrCreateTexture(Pi::renderer, "billboard");
	m_scGlowMat->SetTexture("texture0"_hash, scGlowTex);

	Graphics::RenderStateDesc flareRsd;
	flareRsd.blendMode = Graphics::BLEND_ALPHA_ONE;
	flareRsd.depthWrite = false;
	flareRsd.depthTest = false;
	flareRsd.cullMode = Graphics::CULL_NONE;
	Graphics::MaterialDescriptor flareDesc;
	auto flareVfmt = Graphics::VertexFormatDesc::FromAttribSet(
		Graphics::ATTRIB_POSITION | Graphics::ATTRIB_UV0);
	m_lensFlareMat.reset(Pi::renderer->CreateMaterial("lens_flare", flareDesc, flareRsd, flareVfmt));

	Graphics::RenderStateDesc hyperRsd;
	hyperRsd.blendMode = Graphics::BLEND_SOLID;
	hyperRsd.depthWrite = false;
	hyperRsd.depthTest = false;
	hyperRsd.cullMode = Graphics::CULL_NONE;
	Graphics::MaterialDescriptor hyperDesc;
	hyperDesc.textures = 1;
	m_hyperWarpMat.reset(Pi::renderer->CreateMaterial("hyperspace_warp", hyperDesc, hyperRsd, flareVfmt));
	m_hyperBaseFov = Pi::config->Float("FOVVertical");

	/*
	  NEW UI
	*/

	m_speedLines.reset(new SpeedLines(Pi::player));
	m_weatherEffects.reset(new WeatherEffects(Pi::player));

	//get near & far clipping distances
	//XXX m_renderer not set yet
	float znear;
	float zfar;
	Pi::renderer->GetNearFarRange(znear, zfar);

	const float fovY = Pi::config->Float("FOVVertical");

	m_cameraContext.Reset(new CameraContext(Pi::renderer->GetWindowWidth(), Pi::renderer->GetWindowHeight(), fovY, znear, zfar));
	m_camera.reset(new Camera(m_cameraContext, Pi::renderer));

	InputBindings.RegisterBindings();
	shipView.reset(new ShipViewController(this));
	shipView->Init();
	SetViewController(shipView.get());

	m_onToggleHudModeCon = InputBindings.toggleHudMode->onPressed.connect(sigc::mem_fun(this, &WorldView::OnToggleLabels));
	m_onIncTimeAccelCon = InputBindings.increaseTimeAcceleration->onPressed.connect(sigc::mem_fun(this, &WorldView::OnRequestTimeAccelInc));
	m_onDecTimeAccelCon = InputBindings.decreaseTimeAcceleration->onPressed.connect(sigc::mem_fun(this, &WorldView::OnRequestTimeAccelDec));
	m_onDiscoveryScanCon = InputBindings.discoveryScan->onPressed.connect(sigc::mem_fun(this, &WorldView::OnDiscoveryScan));
	m_onScreenshotModeCon = InputBindings.screenshotMode->onPressed.connect(sigc::mem_fun(this, &WorldView::OnToggleScreenshotMode));
}


void WorldView::SaveToJson(Json &jsonObj)
{
	Json worldViewObj = Json::object(); // Create JSON object to contain world view data.

	shipView->SaveToJson(worldViewObj);

	jsonObj["world_view"] = worldViewObj; // Add world view object to supplied object.
}

void WorldView::UpdateFov(float fov)
{
	if (m_cameraContext)
		m_cameraContext->SetFovAng(fov);
	if (shipView)
		shipView->SetFov(fov);
}

void WorldView::OnRequestTimeAccelInc()
{
	// requests an increase in time acceleration
	Pi::game->RequestTimeAccelInc();
}

void WorldView::OnRequestTimeAccelDec()
{
	// requests a decrease in time acceleration
	Pi::game->RequestTimeAccelDec();
}

void WorldView::SetViewController(ViewController *newView)
{
	m_viewController = newView;
}

void WorldView::Draw3D()
{
	PROFILE_SCOPED()
	assert(m_game);
	assert(Pi::player);
	assert(!Pi::player->IsDead());

	if (!m_cameraContext || !m_cameraContext->GetTempFrame().valid())
		return;

	m_cameraContext->ApplyDrawTransforms(m_renderer);

	m_camera->Draw();

	if (m_screenshotMode) {
		if (m_weatherEffects) {
			Graphics::ScopedPerfPass pass(m_renderer, Graphics::PerfPass::WEATHER_FX);
			m_weatherEffects->Render(m_renderer);
		}

		if (Pi::player->GetFlightState() != Ship::HYPERSPACE) {
			m_renderer->SetProjection(matrix4x4f::OrthoFrustum(0, m_renderer->GetWindowWidth(), m_renderer->GetWindowHeight(), 0, 0, 1));
			m_renderer->SetTransform(matrix4x4f::Identity);

			Graphics::ScopedPerfPass pass(m_renderer, Graphics::PerfPass::POST_OVERLAYS);
			BuildFrameOccluders(m_cameraContext->GetTempFrame());
			DrawStarLensFlare();
			DrawSupercruiseShips();
		}

		m_cameraContext->EndFrame();

		if (m_ssPendingCapture) {
			m_ssPendingCapture = false;
			CaptureScreenshot();
		}
		return;
	}

	// NB: Do any screen space rendering after here:
	// Things like the cockpit and AR features like hudtrails, space dust etc.
	m_viewController->Draw(m_camera.get());

	// Draw 3D HUD
	// Speed lines and weather particles
	if (Pi::AreSpeedLinesDisplayed())
		m_speedLines->Render(m_renderer);

	if (m_weatherEffects) {
		Graphics::ScopedPerfPass pass(m_renderer, Graphics::PerfPass::WEATHER_FX);
		m_weatherEffects->Render(m_renderer);
	}

	// Cockpit view: render active volumetric forward/landing beam cones ahead of the ship
	if (Pi::player && !Pi::player->IsDead() && shipView && !shipView->IsExteriorView() &&
		Pi::player->GetFlightState() != Ship::HYPERSPACE &&
		(!Pi::player->IsDocked() || (Pi::player->GetDockedWith() && Pi::player->GetDockedWith()->IsGroundStation())) &&
		(Pi::player->GetForwardLightsEnabled() || Pi::player->GetLandingLightsEnabled())) {
		const FrameId camFrameId = m_cameraContext->GetTempFrame();
		Frame *shipFrame = Frame::GetFrame(Pi::player->GetFrame());
		if (camFrameId.valid() && shipFrame) {
			matrix4x4d shipToCam = shipFrame->GetInterpOrientRelTo(camFrameId);
			shipToCam.SetTranslate(shipFrame->GetInterpPositionRelTo(camFrameId));
			shipToCam = shipToCam * Pi::player->GetInterpMatrix();
			Pi::player->RenderCockpitLights(m_renderer, shipToCam);
		}
	}

	// don't draw crosshairs etc in hyperspace
	if (Pi::player->GetFlightState() == Ship::HYPERSPACE) {
		m_cameraContext->EndFrame();
		return;
	}

	// setup orthographic projection the indicator coordinate system expects
	// (could also draw this using ImGui methods in DrawPiGui, but this is a quick patch for release)
	m_renderer->SetProjection(matrix4x4f::OrthoFrustum(0, m_renderer->GetWindowWidth(), m_renderer->GetWindowHeight(), 0, 0, 1));
	m_renderer->SetTransform(matrix4x4f::Identity);

	{
		Graphics::ScopedPerfPass pass(m_renderer, Graphics::PerfPass::POST_OVERLAYS);
		// Enhanced Graphics: procedural star glare, diffraction starburst, and optical lens flare
		BuildFrameOccluders(m_cameraContext->GetTempFrame());
		DrawStarLensFlare();

		// Supercruise ships appear as radiant points of light across the system
		DrawSupercruiseShips();

		// Screen-space projection unwrap/flatten, exposure blowout, and bloom on the physical scene & dust lines only
		ApplyHyperspaceWarpPostProcess();
	}

	// Artificial 3D/HUD lines drawn after post-process so they stay crisp until the screen goes fully white
	if (Pi::AreHudTrailsDisplayed()) {
		m_cameraContext->ApplyDrawTransforms(m_renderer);
		for (auto it = Pi::player->GetSensors()->GetContacts().begin(); it != Pi::player->GetSensors()->GetContacts().end(); ++it) {
			if (it->body && !it->body->IsDead() && it->body->IsType(ObjectType::SHIP) &&
				static_cast<const Ship *>(it->body)->GetFlightState() == Ship::SUPERCRUISE) {
				continue;
			}
			if (it->trail)
				it->trail->Render(m_renderer);
		}
		m_renderer->SetProjection(matrix4x4f::OrthoFrustum(0, m_renderer->GetWindowWidth(), m_renderer->GetWindowHeight(), 0, 0, 1));
		m_renderer->SetTransform(matrix4x4f::Identity);
	}

	{
		Graphics::ScopedPerfPass pass(m_renderer, Graphics::PerfPass::POST_OVERLAYS);
		// Supercruise 3D HUD overlays (orbital path lines & body exclusion zone rings)
		DrawSupercruiseOverlays();

		// Active planetary surface scan 3D coverage grid sphere
		DrawSurfaceScanOverlay();
	}

	m_cameraContext->EndFrame();

	// combat target indicator
	DrawCombatTargetIndicator(m_combatTargetIndicator, m_targetLeadIndicator, red);
}

void WorldView::OnDiscoveryScan()
{
	if (Pi::GetView() == this) {
		LuaEvent::Queue("onDiscoveryScanRequested");
	}
}

void WorldView::OnToggleLabels()
{
	if (Pi::GetView() == this) {
		if (Pi::DrawGUI && m_labelsOn) {
			m_labelsOn = false;
		} else if (Pi::DrawGUI && !m_labelsOn) {
			Pi::DrawGUI = false;
		} else if (!Pi::DrawGUI) {
			Pi::DrawGUI = true;
			m_labelsOn = true;
		}
	}
}

void WorldView::Update()
{
	PROFILE_SCOPED()
	assert(m_game);
	assert(Pi::player);
	assert(!Pi::player->IsDead());

	if (m_screenshotMode) {
		if (Pi::player->IsDead() || Pi::player->GetFlightState() == Ship::HYPERSPACE) {
			SetScreenshotMode(false);
		} else {
			UpdateScreenshotMode();
			if (m_screenshotMode)
				return;
		}
	}

	if (m_ssBlockEscMenuUntilUp) {
		if (!Pi::input || !Pi::input->KeyState(SDLK_ESCAPE)) {
			m_ssBlockEscMenuUntilUp = false;
			m_ssEscGraceFrames = 2;
		}
	} else if (m_ssEscGraceFrames > 0) {
		--m_ssEscGraceFrames;
	}

	m_viewController->Update();

	// Hyperjump wide-angle FOV flattening:
	// widen rectilinear FOV during jump-out surge so forward hemisphere appears to flatten out,
	// and smoothly restore when emerging into the destination system.
	if (Pi::player && m_cameraContext) {
		const float defaultFov = Pi::config->Float("FOVVertical");
		const bool surging = Pi::player->IsHyperspaceJumpSurging();
		const float entryFactor = m_game ? m_game->GetHyperspaceEntryFovFactor() : 0.0f;
		constexpr float kWarpMaxFov = 168.0f;

		if (surging || entryFactor > 0.0f) {
			if (shipView && !shipView->IsExteriorView()) {
				m_hyperBaseFov = m_cameraContext->GetFovAng();
			} else if (!surging && entryFactor <= 0.0f) {
				m_hyperBaseFov = defaultFov;
			}
			const float t = Clamp(surging ? Pi::player->GetHyperspaceJumpSurgeProgress() : entryFactor, 0.0f, 1.0f);
			const float fovEase = std::pow(t, 1.35f);
			m_cameraContext->SetFovAng(m_hyperBaseFov + (kWarpMaxFov - m_hyperBaseFov) * fovEase);
		} else {
			m_hyperBaseFov = (shipView && !shipView->IsExteriorView()) ? m_cameraContext->GetFovAng() : defaultFov;
			if (shipView && shipView->IsExteriorView()) {
				m_cameraContext->SetFovAng(defaultFov);
			}
		}
	}

	m_cameraContext->BeginFrame();
	m_camera->Update();

	UpdateProjectedObjects();

	FrameId playerFrameId = Pi::player->GetFrame();
	FrameId camFrameId = m_cameraContext->GetTempFrame();
	matrix4x4d frameRotToCam;
	Frame::GetFrameTransform(playerFrameId, camFrameId, frameRotToCam);
	frameRotToCam[12] = frameRotToCam[13] = frameRotToCam[14] = 0.0;
	frameRotToCam[15] = 1.0;

	//speedlines and contact trails need camFrame for transform, so they must be updated here
	if (m_speedLines.get() && Pi::AreSpeedLinesDisplayed()) {
		m_speedLines->Update(m_game->GetTimeStep());
		m_speedLines->SetTransform(frameRotToCam);
	}

	if (m_weatherEffects) {
		matrix4x4d camToPlayerFrame;
		Frame::GetFrameTransform(camFrameId, playerFrameId, camToPlayerFrame);
		m_weatherEffects->SetCameraPosition(camToPlayerFrame.GetTranslate());
		m_weatherEffects->Update(m_game->GetTimeStep());
		m_weatherEffects->SetTransform(frameRotToCam);
	}

	if (Pi::AreHudTrailsDisplayed()) {
		matrix4x4d trans;
		// HudTrail stores its points in the non-rotating frame, so the display transform must be built from that same frame.
		FrameId nonRotFrameId = Frame::GetFrame(playerFrameId)->GetNonRotFrame();
		Frame::GetFrameTransform(nonRotFrameId, camFrameId, trans);

		for (auto it = Pi::player->GetSensors()->GetContacts().begin(); it != Pi::player->GetSensors()->GetContacts().end(); ++it) {
			if (it->body && !it->body->IsDead() && it->trail)
				it->trail->SetTransform(trans);
		}
	} else {
		for (auto it = Pi::player->GetSensors()->GetContacts().begin(); it != Pi::player->GetSensors()->GetContacts().end(); ++it) {
			if (it->body && !it->body->IsDead() && it->trail)
				it->trail->Reset(playerFrameId);
		}
	}
}

void WorldView::OnSwitchTo()
{
	if (m_viewController)
		m_viewController->Activated();
	Pi::input->AddInputFrame(&InputBindings);
}

void WorldView::OnSwitchFrom()
{
	if (m_screenshotMode)
		SetScreenshotMode(false);
	if (m_viewController)
		m_viewController->Deactivated();
	Pi::input->RemoveInputFrame(&InputBindings);
	Pi::DrawGUI = true;
}

int WorldView::GetActiveWeapon() const
{
	using CamType = ShipViewController::CamType;
	switch (shipView->GetCamType()) {
	case CamType::CAM_INTERNAL:
		if (shipView->m_internalCameraController->GetMode() == InternalCameraController::MODE_REAR)
			return 1;
		return m_activeWeaponGroup;

	case CamType::CAM_EXTERNAL:
	case CamType::CAM_SIDEREAL:
	case CamType::CAM_FLYBY:
	default:
		return m_activeWeaponGroup;
	}
}

int WorldView::CycleActiveWeaponGroup(int direction)
{
	GunManager *gm = Pi::player ? Pi::player->GetComponent<GunManager>() : nullptr;
	const int maxGroups = (gm && !gm->GetWeaponGroups().empty()) ? int(gm->GetWeaponGroups().size()) : 2;
	if (maxGroups <= 0) {
		m_activeWeaponGroup = 0;
		return 0;
	}
	const int step = direction < 0 ? -1 : 1;
	m_activeWeaponGroup = (m_activeWeaponGroup + step + maxGroups) % maxGroups;
	return m_activeWeaponGroup;
}

void WorldView::UpdateProjectedObjects()
{
	const Frame *cam_frame = Frame::GetFrame(m_cameraContext->GetTempFrame());
	matrix3x3d cam_rot = cam_frame->GetOrient().Inverse() * Pi::player->GetOrient();

	// later we might want non-ship enemies (e.g., for assaults on military bases)
	assert(!Pi::player->GetCombatTarget() || Pi::player->GetCombatTarget()->IsType(ObjectType::SHIP) || Pi::player->GetCombatTarget()->IsType(ObjectType::MISSILE));

	// update combat HUD
	Ship *enemy = static_cast<Ship *>(Pi::player->GetCombatTarget());
	if (enemy) {
		const vector3d targScreenPos = enemy->GetInterpPositionRelTo(cam_frame->GetId());

		UpdateIndicator(m_combatTargetIndicator, targScreenPos);

		// Update subsystem target diamond when Targeting Computer has a subsystem locked
		PlayerShipController *psc = Pi::player->GetPlayerController();
		const std::string &subId = psc ? psc->GetTargetSubsystemId() : std::string();
		const Subsystems::SubsystemNode *subNode = (enemy->IsType(ObjectType::SHIP) && enemy->GetFlightState() != Ship::SUPERCRUISE && !subId.empty())
			? enemy->FindSubsystem(subId)
			: nullptr;
		if (subNode) {
			const matrix3x3d targToCam = enemy->GetOrientRelTo(cam_frame->GetId());
			UpdateIndicator(m_subsystemIndicator, targScreenPos + (targToCam * subNode->localPos));
		} else {
			HideIndicator(m_subsystemIndicator);
		}

		// calculate firing solution and relative velocity along our z axis
		const int laser = GetActiveWeapon();

		GunManager *gunManager = Pi::player->GetComponent<GunManager>();
		if (laser >= 0 && size_t(laser) < gunManager->GetWeaponGroups().size()) {
			if (gunManager->GetGroupTarget(laser)) {
				UpdateIndicator(m_targetLeadIndicator, cam_rot * gunManager->GetGroupLeadPos(laser));
				if ((m_targetLeadIndicator.side != INDICATOR_ONSCREEN) || (m_combatTargetIndicator.side != INDICATOR_ONSCREEN))
					HideIndicator(m_targetLeadIndicator);
			} else {
				HideIndicator(m_targetLeadIndicator);
			}
		} else {
			HideIndicator(m_targetLeadIndicator);
		}
	} else {
		HideIndicator(m_combatTargetIndicator);
		HideIndicator(m_targetLeadIndicator);
		HideIndicator(m_subsystemIndicator);
	}
}

void WorldView::UpdateIndicator(Indicator &indicator, const vector3d &cameraSpacePos)
{
	const float BORDER = 10.0;
	const float BORDER_BOTTOM = 90.0;
	// XXX BORDER_BOTTOM is 10+the control panel height and shouldn't be needed at all

	const float w = m_cameraContext->GetWidth();
	const float h = m_cameraContext->GetHeight();

	if (cameraSpacePos.LengthSqr() < 1e-6) { // length < 1e-3
		indicator.pos.x = w / 2.0f;
		indicator.pos.y = h / 2.0f;
		indicator.side = INDICATOR_ONSCREEN;
		return;
	}

	vector3f screenPos = Graphics::ProjectToScreen(vector3f(cameraSpacePos), m_cameraContext->GetProjectionMatrix());
	vector3f proj = vector3f(screenPos.x * w, h - screenPos.y * h, screenPos.z);

	indicator.realpos.x = int(proj.x);
	indicator.realpos.y = int(proj.y);

	bool onscreen =
		(cameraSpacePos.z < 0.0) &&
		(proj.x >= BORDER) && (proj.x < w - BORDER) &&
		(proj.y >= BORDER) && (proj.y < h - BORDER_BOTTOM);

	if (onscreen) {
		indicator.pos.x = int(proj.x);
		indicator.pos.y = int(proj.y);
		indicator.side = INDICATOR_ONSCREEN;
	} else {
		// homogeneous 2D points and lines are really useful
		const vector3d ptCentre(w / 2.0, h / 2.0, 1.0);
		const vector3d ptProj(proj.x, proj.y, 1.0);
		const vector3d lnDir = ptProj.Cross(ptCentre);

		indicator.side = INDICATOR_TOP;

		// this fallback is used if direction is close to (0, 0, +ve)
		indicator.pos.x = w / 2.0;
		indicator.pos.y = BORDER;

		if (cameraSpacePos.x < -1e-3) {
			vector3d ptLeft = lnDir.Cross(vector3d(-1.0, 0.0, BORDER));
			ptLeft /= ptLeft.z;
			if (ptLeft.y >= BORDER && ptLeft.y < h - BORDER_BOTTOM) {
				indicator.pos.x = ptLeft.x;
				indicator.pos.y = ptLeft.y;
				indicator.side = INDICATOR_LEFT;
			}
		} else if (cameraSpacePos.x > 1e-3) {
			vector3d ptRight = lnDir.Cross(vector3d(-1.0, 0.0, w - BORDER));
			ptRight /= ptRight.z;
			if (ptRight.y >= BORDER && ptRight.y < h - BORDER_BOTTOM) {
				indicator.pos.x = ptRight.x;
				indicator.pos.y = ptRight.y;
				indicator.side = INDICATOR_RIGHT;
			}
		}

		if (cameraSpacePos.y < -1e-3) {
			vector3d ptBottom = lnDir.Cross(vector3d(0.0, -1.0, h - BORDER_BOTTOM));
			ptBottom /= ptBottom.z;
			if (ptBottom.x >= BORDER && ptBottom.x < w - BORDER) {
				indicator.pos.x = ptBottom.x;
				indicator.pos.y = ptBottom.y;
				indicator.side = INDICATOR_BOTTOM;
			}
		} else if (cameraSpacePos.y > 1e-3) {
			vector3d ptTop = lnDir.Cross(vector3d(0.0, -1.0, BORDER));
			ptTop /= ptTop.z;
			if (ptTop.x >= BORDER && ptTop.x < w - BORDER) {
				indicator.pos.x = ptTop.x;
				indicator.pos.y = ptTop.y;
				indicator.side = INDICATOR_TOP;
			}
		}
	}
}

void WorldView::HideIndicator(Indicator &indicator)
{
	indicator.side = INDICATOR_HIDDEN;
	indicator.pos = vector2f(0.0f, 0.0f);
}

void WorldView::DrawCombatTargetIndicator(const Indicator &target, const Indicator &lead, const Color &c)
{
	if (target.side == INDICATOR_HIDDEN) return;

	if (target.side == INDICATOR_ONSCREEN) {
		const bool hasSub = (m_subsystemIndicator.side == INDICATOR_ONSCREEN);
		const float x1 = target.pos.x, y1 = target.pos.y;
		const float ax = hasSub ? m_subsystemIndicator.pos.x : x1;
		const float ay = hasSub ? m_subsystemIndicator.pos.y : y1;
		const float x2 = lead.pos.x, y2 = lead.pos.y;

		float xd = x2 - ax, yd = y2 - ay;
		if (lead.side != INDICATOR_ONSCREEN) {
			xd = 1.0f;
			yd = 0.0f;
		} else {
			float len = xd * xd + yd * yd;
			if (len < 1e-6f) {
				xd = 1.0f;
				yd = 0.0f;
			} else {
				len = sqrt(len);
				xd /= len;
				yd /= len;
			}
		}

		const Color subCol(255, 195, 50, 235);
		const Color leadCol = hasSub ? subCol : c;

		std::vector<vector3f> vts;
		std::vector<Color> cols;
		vts.reserve(24);
		cols.reserve(24);

		auto pushSeg = [&](const vector3f &a, const vector3f &b, const Color &col) {
			vts.push_back(a);
			vts.push_back(b);
			cols.push_back(col);
			cols.push_back(col);
		};

		// Target hull crosshairs (always red)
		pushSeg(vector3f(x1 + 10 * xd, y1 + 10 * yd, 0.0f), vector3f(x1 + 20 * xd, y1 + 20 * yd, 0.0f), c);
		pushSeg(vector3f(x1 - 10 * xd, y1 - 10 * yd, 0.0f), vector3f(x1 - 20 * xd, y1 - 20 * yd, 0.0f), c);
		pushSeg(vector3f(x1 - 10 * yd, y1 + 10 * xd, 0.0f), vector3f(x1 - 20 * yd, y1 + 20 * xd, 0.0f), c);
		pushSeg(vector3f(x1 + 10 * yd, y1 - 10 * xd, 0.0f), vector3f(x1 + 20 * yd, y1 - 20 * xd, 0.0f), c);

		// Targeted subsystem amber diamond
		if (hasSub) {
			const float d = 11.0f;
			const vector3f top(ax, ay - d, 0.0f);
			const vector3f right(ax + d, ay, 0.0f);
			const vector3f bottom(ax, ay + d, 0.0f);
			const vector3f left(ax - d, ay, 0.0f);
			pushSeg(top, right, subCol);
			pushSeg(right, bottom, subCol);
			pushSeg(bottom, left, subCol);
			pushSeg(left, top, subCol);
		}

		// Lead crosshairs + line from active aim anchor (hull or subsystem diamond)
		if (lead.side == INDICATOR_ONSCREEN) {
			pushSeg(vector3f(x2 - 10 * xd, y2 - 10 * yd, 0.0f), vector3f(x2 + 10 * xd, y2 + 10 * yd, 0.0f), leadCol);
			pushSeg(vector3f(x2 - 10 * yd, y2 + 10 * xd, 0.0f), vector3f(x2 + 10 * yd, y2 - 10 * xd, 0.0f), leadCol);
			const float gap = hasSub ? 13.0f : 20.0f;
			const float totalDist = sqrt((x2 - ax) * (x2 - ax) + (y2 - ay) * (y2 - ay));
			if (totalDist > gap + 12.0f) {
				pushSeg(vector3f(ax + gap * xd, ay + gap * yd, 0.0f), vector3f(x2 - 10 * xd, y2 - 10 * yd, 0.0f), leadCol);
			}
		}

		m_indicator.SetData(Uint32(vts.size()), vts.data(), cols.data());
		m_indicator.Draw(m_renderer, m_indicatorMat.get());
	} else {
		DrawEdgeMarker(target, c);
	}
}

void WorldView::DrawEdgeMarker(const Indicator &marker, const Color &c)
{
	const vector2f screenCentre(m_renderer->GetWindowWidth() / 2.0f, m_renderer->GetWindowHeight() / 2.0f);
	vector2f dir = screenCentre - marker.pos;
	float len = dir.Length();
	dir *= HUD_CROSSHAIR_SIZE / len;

	const vector3f vts[2] = {
		vector3f(marker.pos, 0.f),
		vector3f(marker.pos + dir, 0.f)
	};
	m_indicator.SetData(2, vts, c);
	m_indicator.Draw(m_renderer, m_indicatorMat.get());
}

// project vector vec onto plane (normal must be normalized)
static vector3d projectVecOntoPlane(const vector3d &vec, const vector3d &normal)
{
	return (vec - vec.Dot(normal) * normal);
}

static double wrapAngleToPositive(const double theta)
{
	return (theta >= 0.0 ? theta : M_PI * 2 + theta);
}

/*
  heading range: 0 - 359 deg
  heading  0 - north
  heading 90 - east
  pitch range: -90 - +90 deg
  pitch  0 - level with surface
  pitch 90 - up
*/
std::tuple<double, double, double> WorldView::CalculateHeadingPitchRoll(PlaneType pt)
{
	FrameId frameId = Pi::player->GetFrame();

	if (pt == ROTATIONAL)
		frameId = Frame::GetFrame(frameId)->GetRotFrame();
	else if (pt == PARENT)
		frameId = Frame::GetFrame(frameId)->GetNonRotFrame();

	// construct a frame of reference aligned with the ground plane
	// and with lines of longitude and latitude
	const vector3d up = Pi::player->GetPositionRelTo(frameId).NormalizedSafe();
	const vector3d north = projectVecOntoPlane(vector3d(0, 1, 0), up).NormalizedSafe();
	const vector3d east = north.Cross(up);

	// find the direction that the ship is facing
	const auto shpRot = Pi::player->GetOrientRelTo(frameId);
	const vector3d hed = -shpRot.VectorZ();
	const vector3d right = shpRot.VectorX();
	const vector3d groundHed = projectVecOntoPlane(hed, up).NormalizedSafe();

	const double pitch = asin(up.Dot(hed));

	const double hedNorth = groundHed.Dot(north);
	const double hedEast = groundHed.Dot(east);
	const double heading = wrapAngleToPositive(atan2(hedEast, hedNorth));
	const double roll = (acos(right.Dot(up.Cross(hed).Normalized())) - M_PI) * (right.Dot(up) >= 0 ? -1 : 1);

	return std::make_tuple(
		std::isnan(heading) ? 0.0 : heading,
		std::isnan(pitch) ? 0.0 : pitch,
		std::isnan(roll) ? 0.0 : roll);
}

// Project a point in camera space to the screen
static vector3d projectToScreenSpace(const vector3d &pos, RefCountedPtr<CameraContext> cameraContext, const bool adjustZ = true)
{
	const double h = cameraContext->GetHeight();
	const double w = cameraContext->GetWidth();

	vector3f screenPos = Graphics::ProjectToScreen(vector3f(pos), cameraContext->GetProjectionMatrix());
	vector3d proj = vector3d(screenPos.x * w, h - screenPos.y * h, screenPos.z);

	// linearize depth coordinate
	// see https://thxforthefish.com/posts/reverse_z/
	// Note this is normally -znear / proj.z, but proj.z is already negated in ProjectToScreen
	proj.z = cameraContext->GetZNear() / proj.z;

	// set z to -1 if in front of camera, 1 else
	if (adjustZ)
		proj.z = pos.z < 0 ? -1 : 1;

	return proj;
}

// project a body in world-space to a screen-space location
vector3d WorldView::WorldSpaceToScreenSpace(const Body *body) const
{
	if (body->IsType(ObjectType::PLAYER) && !shipView->IsExteriorView())
		return vector3d::Zero;

	vector3d pos = body->GetInterpPositionRelTo(m_cameraContext->GetCameraFrame());
	return WorldSpaceToScreenSpace(pos);
}

// position is relative to the parent frame of the camera
// use the Body* overload to convert from other frames' spaces
vector3d WorldView::WorldSpaceToScreenSpace(const vector3d &position) const
{
	vector3d pos = (position - m_cameraContext->GetCameraPos()) * m_cameraContext->GetCameraOrient();
	return projectToScreenSpace(pos, m_cameraContext);
}

// convert a direction in world-space coordinates to a position in screen-space coordinates
vector3d WorldView::WorldDirToScreenSpace(const vector3d &pos) const
{
	// rotate world-space coordinates into the camera frame orientation
	return projectToScreenSpace(pos * m_cameraContext->GetCameraOrient(), m_cameraContext, false);
}

vector3d WorldView::CameraSpaceToScreenSpace(const vector3d &pos) const
{
	return projectToScreenSpace(pos, m_cameraContext);
}

vector3d WorldView::GetTargetIndicatorScreenPosition(const Body *body) const
{
	if (body->IsType(ObjectType::PLAYER) && !shipView->IsExteriorView())
		return vector3d::Zero;

	// get the target indicator position in body-local coordinates
	vector3d pos = body->GetInterpPositionRelTo(m_cameraContext->GetCameraFrame());
	pos += body->GetInterpOrientRelTo(m_cameraContext->GetCameraFrame()) * body->GetTargetIndicatorPosition();
	return WorldSpaceToScreenSpace(pos);
}

void WorldView::BuildFrameOccluders(FrameId camFrameId)
{
	m_frameOccluders.clear();
	m_insideOrbitalStation = false;
	m_frameOccludersCamFrame = camFrameId;

	if (!camFrameId.valid() || !m_game || !m_game->GetSpace())
		return;

	Space *space = m_game->GetSpace();

	for (Body *b : space->GetStations()) {
		if (!b)
			continue;
		const vector3d p = b->GetInterpPositionRelTo(camFrameId);
		const double dist = p.Length();
		const SpaceStation *st = static_cast<const SpaceStation *>(b);
		const bool insideStation = (!st->IsGroundStation() && dist < b->GetClipRadius());
		if (insideStation && b != Pi::player)
			m_insideOrbitalStation = true;

		const double r = std::max(b->GetPhysRadius(), 450.0);
		const double flareR = std::max(b->GetPhysRadius(), 350.0);
		if (insideStation || dist > std::min(r, flareR)) {
			m_frameOccluders.push_back({ b, p, dist, r, flareR, std::max(r, flareR), matrix3x3d::Identity, nullptr, false, true, insideStation });
		}
	}

	for (Body *b : space->GetTerrainBodies()) {
		if (!b)
			continue;
		const TerrainBody *tb = static_cast<const TerrainBody *>(b);
		const SystemBody *sb = tb->GetSystemBody();
		const double r = sb ? sb->GetRadius() : tb->GetPhysRadius();
		if (r <= 0.0)
			continue;
		const double maxR = std::max(r, tb->GetMaxFeatureRadius());
		const vector3d p = tb->GetInterpPositionRelTo(camFrameId);
		const double dist = p.Length();
		if (dist > 1.0) {
			const bool checkTerrain = (maxR > r + 1.0) && (dist < maxR * 6.0 || (maxR - r) > (dist - r) * 0.0005);
			m_frameOccluders.push_back({ b, p, dist, r, r, maxR, checkTerrain ? tb->GetInterpOrientRelTo(camFrameId) : matrix3x3d::Identity, checkTerrain ? tb : nullptr, b->IsType(ObjectType::STAR), false, false });
		}
	}
}

void WorldView::DrawStarLensFlare()
{
	if (!m_renderer || !m_renderer->IsEnhancedGraphicsEnabled() || !m_lensFlareMat)
		return;
	if (!Pi::player || !m_game || !m_game->GetSpace())
		return;

	const Ship::FlightState pState = Pi::player->GetFlightState();
	if (pState == Ship::DOCKED || pState == Ship::HYPERSPACE || Pi::player->GetDockedWith() != nullptr)
		return;

	const FrameId camFrameId = m_cameraContext->GetTempFrame();
	if (!camFrameId.valid())
		return;

	const float winW = float(m_renderer->GetWindowWidth());
	const float winH = float(m_renderer->GetWindowHeight());
	if (winW <= 1.0f || winH <= 1.0f)
		return;
	const float aspect = winW / winH;

	// Gently soften lens flare inside atmosphere & under thick overcast cloud decks
	float atmoAtten = 1.0f;
	if (m_camera && m_camera->IsInAtmosphere()) {
		atmoAtten = 0.72f;
		const Frame *camFrame = Frame::GetFrame(camFrameId);
		const Frame *camParent = camFrame ? Frame::GetFrame(camFrame->GetParent()) : nullptr;
		if (camParent && camParent->IsRotFrame() && camParent->GetBody() && camParent->GetBody()->IsType(ObjectType::PLANET)) {
			const Planet *planet = static_cast<const Planet *>(camParent->GetBody());
			const vector3d camInRot = -(camParent->GetInterpOrientRelTo(camFrameId).Transpose() * camParent->GetInterpPositionRelTo(camFrameId));
			const WeatherState weather = planet->GetWeatherState(camInRot, m_game->GetTime());
			const SystemBody *psb = planet->GetSystemBody();
			const double maxTerrainM = psb ? std::max(0.0, planet->GetMaxFeatureRadius() - psb->GetRadius()) : 0.0;
			const double effLowerCloudAltM = std::max(weather.lowerCloudAltM, maxTerrainM * 1.10 + 1800.0);
			if (weather.hasAtmosphere && weather.altitudeM < effLowerCloudAltM + 1500.0) {
				const float cloudOcc = Clamp(float(weather.lowerCloudCover * 0.90 + weather.upperCloudCover * 0.25), 0.0f, 1.0f);
				// Solid overcast fully extinguishes direct star lens flare & glare spikes
				const float overcastCut = Clamp(1.0f - (cloudOcc - 0.15f) / 0.68f, 0.0f, 1.0f);
				atmoAtten = 0.72f * overcastCut * overcastCut;
			}
		}
	}

	if (m_insideOrbitalStation)
		return; // Camera is inside an orbital station bay; hide exterior star flare

	const double fovRad = DEG2RAD(std::max(10.0f, m_cameraContext->GetFovAng()));
	const double tanHalfFov = std::tan(fovRad * 0.5);

	if (winW != m_flareQuadW || winH != m_flareQuadH || m_flareQuadVerts.IsEmpty()) {
		m_flareQuadVerts.Clear();
		m_flareQuadVerts.Add(vector3f(0.0f, 0.0f, 0.0f), vector2f(0.0f, 0.0f));
		m_flareQuadVerts.Add(vector3f(winW, 0.0f, 0.0f), vector2f(1.0f, 0.0f));
		m_flareQuadVerts.Add(vector3f(winW, winH, 0.0f), vector2f(1.0f, 1.0f));
		m_flareQuadVerts.Add(vector3f(0.0f, 0.0f, 0.0f), vector2f(0.0f, 0.0f));
		m_flareQuadVerts.Add(vector3f(winW, winH, 0.0f), vector2f(1.0f, 1.0f));
		m_flareQuadVerts.Add(vector3f(0.0f, winH, 0.0f), vector2f(0.0f, 1.0f));
		m_flareQuadW = winW;
		m_flareQuadH = winH;
	}

	static const size_t s_starParamsName = "starParams"_hash;
	static const size_t s_starColorName = "starColor"_hash;
	static const size_t s_flareParamsName = "flareParams"_hash;
	const float bgVis = m_camera ? Clamp(m_camera->GetBackgroundIntensity(), 0.0f, 1.0f) : 1.0f;

	for (Body *b : m_game->GetSpace()->GetStars()) {
		if (!b)
			continue;

		const SystemBody *sb = b->GetSystemBody();
		if (!sb)
			continue;
		// Skip black holes (non-luminous gravitational singularities)
		if (sb->IsBlackHole())
			continue;

		const vector3d starCamPos = b->GetInterpPositionRelTo(camFrameId);
		if (starCamPos.z >= -1.0)
			continue; // Behind camera

		const double dist = starCamPos.Length();
		if (dist <= 1.0)
			continue;

		const vector3d screenPos = projectToScreenSpace(starCamPos, m_cameraContext, false);
		const float ndcX = (float(screenPos.x) / winW) * 2.0f - 1.0f;
		const float ndcY = (float(screenPos.y) / winH) * 2.0f - 1.0f;

		// Smooth off-screen fade so glare/streaks glide cleanly across viewport edges
		const float maxEdge = std::max(std::abs(ndcX), std::abs(ndcY));
		if (maxEdge > 1.45f)
			continue;
		const float edgeFade = Clamp(1.0f - std::max(0.0f, (maxEdge - 0.92f) / 0.53f), 0.0f, 1.0f);

		const double starR = std::max(1000.0, sb->GetRadius());
		const double angStar = std::asin(Clamp(starR / dist, 0.0, 1.0));
		const vector3d starDir = starCamPos / dist;

		// Smooth angular eclipse & 3D terrain ridge occlusion against planets, mountains, moons, and stations
		float visibility = 1.0f;
		for (const FrameOccluder &occ : m_frameOccluders) {
			if (occ.isStar || occ.dist >= dist)
				continue;
			const double occR = occ.flareRadius;
			if (occ.dist <= occR)
				continue;
			const vector3d occDir = occ.pos / occ.dist;
			const double dotDir = Clamp(starDir.Dot(occDir), -1.0, 1.0);
			if (dotDir > 0.0) {
				const double angOcc = std::asin(Clamp(occR / occ.dist, 0.0, 1.0));
				const double angSep = std::acos(dotDir);
				if (angSep <= angOcc - angStar) {
					visibility = 0.0f;
					break;
				}
				if (angSep < angOcc + angStar) {
					const float frac = float(Clamp((angSep - (angOcc - angStar)) / std::max(2.0 * angStar, 1e-5), 0.0, 1.0));
					visibility = std::min(visibility, frac * frac * (3.0f - 2.0f * frac));
				}
			}

			if (visibility > 0.005f && occ.terrainBody && occ.maxRadius > occR + 1.0) {
				const matrix3x3d camToBody = occ.orientToCam.Transpose();
				const vector3d camPosP = camToBody * (-occ.pos);
				const vector3d starDirP = (camToBody * starDir).NormalizedSafe();
				const float terrVis = WeatherSystem::ComputeTerrainRayVisibility(
					camPosP, starDirP, dist, occR, occ.maxRadius, angStar,
					[tb = occ.terrainBody](const vector3d &u) { return tb->GetTerrainHeight(u); });
				visibility = std::min(visibility, terrVis);
				if (visibility <= 0.005f) {
					visibility = 0.0f;
					break;
				}
			}
		}
		if (visibility > 0.005f) {
			if (const AsteroidBeltField *beltField = m_game->GetSpace()->GetAsteroidBeltField()) {
				if (beltField->IsRayOccluded(camFrameId, starDir, dist)) {
					visibility = 0.0f;
				}
			}
		}
		if (visibility > 0.005f) {
			const Frame *camFrame = Frame::GetFrame(camFrameId);
			const Frame *camParent = camFrame ? Frame::GetFrame(camFrame->GetParent()) : nullptr;
			if (camParent && camParent->GetBody() && camParent->GetBody()->IsType(ObjectType::PLANET)) {
				Planet *planet = static_cast<Planet *>(camParent->GetBody());
				if (planet->GetSystemBody() && planet->GetSystemBody()->HasRings()) {
					double ringHitDist = 0.0;
					if (planet->TraceRingRay(camFrameId, vector3d::Zero, starDir, std::min(dist, 50000.0), false, ringHitDist)) {
						visibility = 0.0f;
					}
				}
			}
		}
		if (visibility <= 0.005f)
			continue;

		const double lum = (sb->GetType() <= SystemBody::TYPE_STAR_MAX) ? std::max(0.01, StarSystem::starLuminosities[sb->GetType()]) : 1.0;
		const double effDistRadii = dist / (starR * std::max(0.65, std::pow(lum, 0.35)));
		const float distFade = float(Clamp(1.0 / (1.0 + std::pow(effDistRadii / 180.0, 1.15)), 0.14, 1.0));
		const float lumBoost = float(Clamp(0.65 + 0.35 * std::pow(lum, 0.18), 0.45, 1.15));

		const float intensity = Clamp(distFade * lumBoost * edgeFade * visibility * atmoAtten * 0.92f, 0.0f, 1.0f);
		if (intensity <= 0.005f)
			continue;

		const float discRadiusNdc = float(Clamp(std::tan(angStar) / std::max(tanHalfFov, 0.1), 0.01, 0.65));
		const Color4f starCol = sb->GetStarColor().ToColor4f();

		// Fade out pinpoint glare lines & diffraction spikes as the star resolves into a visible orb
		// and as camera exposure darkens the background skybox
		const float orbFade = Clamp(1.0f - (discRadiusNdc - 0.022f) / 0.085f, 0.0f, 1.0f);
		const float skyExposureFade = Clamp((bgVis - 0.20f) / 0.72f, 0.0f, 1.0f);
		const float pinpointFactor = orbFade * orbFade * skyExposureFade;
		const float ghostFactor = Clamp(0.55f + 0.45f * bgVis, 0.45f, 1.0f);

		m_lensFlareMat->SetPushConstant(s_starParamsName, vector3f(ndcX, ndcY, aspect), intensity);
		m_lensFlareMat->SetPushConstant(s_starColorName, vector3f(starCol.r, starCol.g, starCol.b), discRadiusNdc);
		m_lensFlareMat->SetPushConstant(s_flareParamsName, vector3f(pinpointFactor, ghostFactor, 0.0f), 0.0f);

		m_renderer->DrawBuffer(&m_flareQuadVerts, m_lensFlareMat.get());
	}
}

void WorldView::DrawSupercruiseShips()
{
	if (!Pi::player || !m_game || !m_game->GetSpace() || !m_scGlowMat)
		return;

	const Ship::FlightState pState = Pi::player->GetFlightState();
	if (pState == Ship::DOCKED || pState == Ship::LANDED || pState == Ship::HYPERSPACE || Pi::player->GetDockedWith() != nullptr)
		return;

	const FrameId camFrameId = m_cameraContext->GetTempFrame();
	if (!camFrameId.valid())
		return;

	const Frame *rootFrame = Frame::GetFrame(m_game->GetSpace()->GetRootFrame());
	const vector3d rootCamPos = rootFrame ? rootFrame->GetInterpPositionRelTo(camFrameId) : vector3d(0.0);
	const matrix3x3d rootCamOrient = rootFrame ? rootFrame->GetInterpOrientRelTo(camFrameId) : matrix3x3d::Identity;

	const float winW = float(m_renderer->GetWindowWidth());
	const float winH = float(m_renderer->GetWindowHeight());
	const double zClip = -1.0;

	if (m_insideOrbitalStation)
		return; // Camera is inside orbital station superstructure; hide external Supercruise wakes

	auto isOccluded = [&](const vector3d &targetCamPos, double targetDist, bool checkTerrainRidges = true) -> bool {
		if (targetDist <= 1.0)
			return false;
		const vector3d dir = targetCamPos / targetDist;
		for (const FrameOccluder &occ : m_frameOccluders) {
			if (occ.dist <= occ.radius)
				continue;
			const double proj = occ.pos.Dot(dir);
			if (proj > 0.0 && proj < targetDist) {
				const double perpSq = occ.pos.LengthSqr() - proj * proj;
				if (perpSq < occ.radius * occ.radius)
					return true;
			}
			if (checkTerrainRidges && occ.terrainBody && proj > -occ.maxRadius) {
				const double tClosest = Clamp(proj, 0.0, targetDist);
				const double minDistSq = (occ.pos - dir * tClosest).LengthSqr();
				const double outerR = occ.maxRadius + 50.0;
				if (minDistSq <= outerR * outerR) {
					const matrix3x3d camToBody = occ.orientToCam.Transpose();
					const vector3d camPosP = camToBody * (-occ.pos);
					const vector3d dirP = (camToBody * dir).NormalizedSafe();
					const float terrVis = WeatherSystem::ComputeTerrainRayVisibility(
						camPosP, dirP, targetDist, occ.radius, occ.maxRadius, 0.0005,
						[tb = occ.terrainBody](const vector3d &u) { return tb->GetTerrainHeight(u); });
					if (terrVis <= 0.15f)
						return true;
				}
			}
		}
		if (const AsteroidBeltField *beltField = m_game->GetSpace()->GetAsteroidBeltField()) {
			if (beltField->IsRayOccluded(camFrameId, dir, targetDist))
				return true;
		}
		return false;
	};

	const bool inAtmosphere = m_camera && m_camera->IsInAtmosphere();
	const float bgVis = m_camera ? Clamp(m_camera->GetBackgroundIntensity(), 0.0f, 1.0f) : 1.0f;
	if (inAtmosphere && bgVis <= 0.04f)
		return;

	Graphics::VertexArray glowVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0);

	const double tanHalfFov = std::tan(DEG2RAD(double(m_cameraContext->GetFovAng())) * 0.5);
	constexpr double MAX_DEPTH_CLAMP = 5000000.0; // 5,000 km inside 10,000 km log zFar

	auto toDrawPos = [&](const vector3d &camPos, double d) -> vector3f {
		const double scale = (d > MAX_DEPTH_CLAMP) ? (MAX_DEPTH_CLAMP / std::max(d, 1.0)) : 1.0;
		return vector3f(camPos * scale);
	};

	auto pxToWorld = [&](const vector3f &drawPos, float px) -> float {
		return px * float((2.0 * std::max(0.1, double(-drawPos.z)) * tanHalfFov) / double(std::max(1.0f, winH)));
	};

	auto addGlowQuad = [&](const vector3f &center, float halfPx, const Color &col) {
		const float halfSize = pxToWorld(center, halfPx);
		const vector3f p0 = center + vector3f(-halfSize, -halfSize, 0.0f);
		const vector3f p1 = center + vector3f(halfSize, -halfSize, 0.0f);
		const vector3f p2 = center + vector3f(halfSize, halfSize, 0.0f);
		const vector3f p3 = center + vector3f(-halfSize, halfSize, 0.0f);
		glowVerts.Add(p0, col, vector2f(0.0f, 0.0f));
		glowVerts.Add(p1, col, vector2f(1.0f, 0.0f));
		glowVerts.Add(p2, col, vector2f(1.0f, 1.0f));
		glowVerts.Add(p0, col, vector2f(0.0f, 0.0f));
		glowVerts.Add(p2, col, vector2f(1.0f, 1.0f));
		glowVerts.Add(p3, col, vector2f(0.0f, 1.0f));
	};

	auto addOrientedGlowQuad = [&](const vector3f &center, float dirX, float dirY, float halfLenPx, float halfWidthPx, const Color &col) {
		const float halfLen = pxToWorld(center, halfLenPx);
		const float halfWidth = pxToWorld(center, halfWidthPx);
		const float perpX = -dirY;
		const float perpY = dirX;
		const float lx = dirX * halfLen;
		const float ly = dirY * halfLen;
		const float wx = perpX * halfWidth;
		const float wy = perpY * halfWidth;
		const vector3f p0 = center + vector3f(-lx - wx, -ly - wy, 0.0f);
		const vector3f p1 = center + vector3f(lx - wx, ly - wy, 0.0f);
		const vector3f p2 = center + vector3f(lx + wx, ly + wy, 0.0f);
		const vector3f p3 = center + vector3f(-lx + wx, -ly + wy, 0.0f);
		glowVerts.Add(p0, col, vector2f(0.0f, 0.0f));
		glowVerts.Add(p1, col, vector2f(1.0f, 0.0f));
		glowVerts.Add(p2, col, vector2f(1.0f, 1.0f));
		glowVerts.Add(p0, col, vector2f(0.0f, 0.0f));
		glowVerts.Add(p2, col, vector2f(1.0f, 1.0f));
		glowVerts.Add(p3, col, vector2f(0.0f, 1.0f));
	};

	for (Body *b : m_game->GetSpace()->GetBodies()) {
		if (!b)
			continue;

		// Asteroid Belt Cluster navigation beacon (visible in Supercruise within 8 AU or when targeted)
		if (pState == Ship::SUPERCRUISE && b->IsType(ObjectType::BELTCLUSTER)) {
			const BeltClusterBody *cb = static_cast<const BeltClusterBody *>(b);
			const vector3d clCamPos = b->GetInterpPositionRelTo(camFrameId);
			if (clCamPos.z <= zClip) {
				const double dist = clCamPos.Length();
				const bool isTarget = (Pi::player && Pi::player->GetNavTarget() == b);
				if (dist >= 250.0 && (isTarget || dist <= 8.0 * AU) && !isOccluded(clCamPos, dist)) {
					const vector3d screenHead = projectToScreenSpace(clCamPos, m_cameraContext, false);
					if (screenHead.x >= -80.0 && screenHead.x <= winW + 80.0 &&
						screenHead.y >= -80.0 && screenHead.y <= winH + 80.0) {
						const vector3f center = toDrawPos(clCamPos, dist);
						const bool isIcy = AsteroidBelt::IsIcyComposition(cb->GetComposition());
						const Color glowCol = isIcy ? Color(120, 220, 255, 165) : Color(230, 175, 95, 165);
						const Color coreCol = isIcy ? Color(220, 248, 255, 240) : Color(255, 232, 185, 240);
						addGlowQuad(center, isTarget ? 10.5f : 7.5f, glowCol);
						addGlowQuad(center, isTarget ? 4.5f : 3.2f, coreCol);
					}
				}
			}
			continue;
		}

		// Low Wake / Distress Signal beacon (visible in Supercruise)
		if (pState == Ship::SUPERCRUISE && b->IsType(ObjectType::HYPERSPACECLOUD) && static_cast<const HyperspaceCloud *>(b)->IsLowWake()) {
			const vector3d wakeCamPos = b->GetInterpPositionRelTo(camFrameId);
			if (wakeCamPos.z <= zClip) {
				const double dist = wakeCamPos.Length();
				if (dist >= 250.0 && !isOccluded(wakeCamPos, dist)) {
					const vector3d screenHead = projectToScreenSpace(wakeCamPos, m_cameraContext, false);
					if (screenHead.x >= -80.0 && screenHead.x <= winW + 80.0 &&
						screenHead.y >= -80.0 && screenHead.y <= winH + 80.0) {
						const vector3f center = toDrawPos(wakeCamPos, dist);
						const float pulse = 0.75f + 0.25f * float(std::sin(m_game->GetTime() * 5.0));
						addGlowQuad(center, 13.0f * pulse, Color(255, 165, 45, 195));
						addGlowQuad(center, 5.0f, Color(255, 235, 185, 255));
					}
				}
			}
			continue;
		}

		if (!b->IsType(ObjectType::SHIP))
			continue;
		const Ship *ship = static_cast<const Ship *>(b);
		if (ship->IsDead())
			continue;
		const bool isPlayer = (ship == Pi::player);
		if (isPlayer && !(shipView && shipView->IsExteriorView()))
			continue;

		const SupercruiseController *sc = ship->GetSupercruise();
		// Brief FSD Supercruise entry optical flash (only when visible to player sensors)
		if (!isPlayer && sc && rootFrame && sc->GetEntryFlashTimer() > 0.0f &&
			SupercruiseController::IsShipVisibleToPlayer(Pi::player, ship)) {
			const vector3d flashCamPos = rootCamPos + rootCamOrient * sc->GetEntryFlashRootPos();
			if (flashCamPos.z <= zClip) {
				const double flashDist = flashCamPos.Length();
				if (flashDist >= 10.0 && flashDist <= 5000000.0 && !isOccluded(flashCamPos, flashDist)) {
					const vector3d flashScreen = projectToScreenSpace(flashCamPos, m_cameraContext, false);
					if (flashScreen.x >= -120.0 && flashScreen.x <= winW + 120.0 &&
						flashScreen.y >= -120.0 && flashScreen.y <= winH + 120.0) {
						const vector3f fCenter = toDrawPos(flashCamPos, flashDist);
						const float u = Clamp(sc->GetEntryFlashTimer() / SupercruiseController::ENTRY_FLASH_DURATION, 0.0f, 1.0f);
						const float distFade = (flashDist <= 100000.0)
							? 1.0f
							: std::pow(float(Clamp(1.0 - (flashDist - 100000.0) / 4900000.0, 0.0, 1.0)), 1.5f);
						const float flashVisAlpha = (inAtmosphere ? (bgVis * 0.85f) : Clamp(0.45f + 0.55f * bgVis, 0.45f, 1.0f)) * distFade;
						const float fade = std::pow(u, 0.65f) * flashVisAlpha;
						const float burstExpand = 0.60f + 0.90f * (1.0f - u);
						const float scale = (inAtmosphere ? 0.70f : 1.0f) * burstExpand;
						const Uint8 outerA = Uint8(Clamp(int(175.0f * fade), 0, 255));
						const Uint8 midA = Uint8(Clamp(int(225.0f * fade), 0, 255));
						const Uint8 streakA = Uint8(Clamp(int(210.0f * fade), 0, 255));
						const Uint8 coreA = Uint8(Clamp(int(255.0f * fade), 0, 255));
						if (coreA > 2) {
							addGlowQuad(fCenter, 18.0f * scale, Color(90, 200, 255, outerA));
							addGlowQuad(fCenter, 8.5f * scale, Color(185, 235, 255, midA));
							addOrientedGlowQuad(fCenter, 1.0f, 0.0f, 34.0f * scale, 1.85f, Color(135, 220, 255, streakA));
							addOrientedGlowQuad(fCenter, 0.0f, 1.0f, 18.0f * scale, 1.35f, Color(180, 235, 255, streakA));
							addGlowQuad(fCenter, 3.2f * scale, Color(255, 255, 255, coreA));
						}
					}
				}
			}
		}

		if (!SupercruiseController::IsShipFTL(ship))
			continue;

		const vector3d shipCamPos = ship->GetInterpPositionRelTo(camFrameId);
		if (shipCamPos.z > zClip)
			continue;

		const double dist = shipCamPos.Length();
		if (dist < 10.0 || isOccluded(shipCamPos, dist))
			continue;

		float playerFade = 1.0f;
		if (isPlayer) {
			const double shipRadius = std::max(1.0, double(ship->GetClipRadius()));
			const float fovRad = DEG2RAD(m_cameraContext->GetFovAng());
			const float focalPix = (winH * 0.5f) / std::max(0.01f, std::tan(fovRad * 0.5f));
			const float apparentDiameterPx = float((2.0 * shipRadius / std::max(1.0, dist)) * double(focalPix));
			const float t = Clamp((12.0f - apparentDiameterPx) / 9.0f, 0.0f, 1.0f);
			playerFade = t * t * (3.0f - 2.0f * t);
			if (playerFade <= 0.005f)
				continue;
		}

		const vector3d screenHead = projectToScreenSpace(shipCamPos, m_cameraContext, false);
		if (screenHead.x < -80.0 || screenHead.x > winW + 80.0 ||
			screenHead.y < -80.0 || screenHead.y > winH + 80.0)
			continue;

		const double speed = sc ? sc->GetSpeed() : SupercruiseController::MIN_SPEED;
		const double speedLog = Clamp(
			std::log10(std::max(speed, SupercruiseController::MIN_SPEED) / SupercruiseController::MIN_SPEED) /
			std::log10(SupercruiseController::MAX_SPEED / SupercruiseController::MIN_SPEED),
			0.0, 1.0);

		const bool isPlayerTarget = !isPlayer && (ship == Pi::player->GetCombatTarget() || ship == Pi::player->GetNavTarget());
		float proxScale = 1.0f;
		float distAlpha = 1.0f;
		SupercruiseController::ComputeSupercruiseGlareAttenuation(dist, isPlayerTarget, proxScale, distAlpha);
		const float visAlpha = (inAtmosphere ? (bgVis * 0.85f) : Clamp(0.45f + 0.55f * bgVis, 0.45f, 1.0f)) * distAlpha * playerFade;
		const float glareScale = (inAtmosphere ? 0.65f : 1.0f) * proxScale;

		const float outerHaloHalf = (9.5f + 6.5f * float(speedLog)) * glareScale;
		const float midHaloHalf = (4.2f + 2.8f * float(speedLog)) * glareScale;
		const float pinpointInnerHalf = inAtmosphere ? 1.55f : 2.1f;
		const float pinpointSharpHalf = inAtmosphere ? 0.95f : 1.2f;
		const float cx = float(screenHead.x);
		const float cy = float(screenHead.y);

		// Relativistic Doppler shift based on whether the NPC is heading toward or away from the player:
		// pure white laterally, clear cool-blue shift when approaching, warm red/amber shift when receding.
		const vector3d shipFwdCam = (-ship->GetInterpOrientRelTo(camFrameId).VectorZ()).NormalizedSafe();
		const vector3d toCamDir = (-shipCamPos).NormalizedSafe();
		const float radialDot = float(Clamp(shipFwdCam.Dot(toCamDir), -1.0, 1.0));
		const float speedWeight = 0.72f + 0.28f * float(speedLog);
		const float doppler = Clamp(radialDot * speedWeight, -1.0f, 1.0f);

		auto makeDopplerColor = [&](Uint8 alpha) -> Color {
			const Uint8 scaledA = Uint8(Clamp(int(float(alpha) * visAlpha), 0, 255));
			if (doppler >= 0.0f) {
				// Blueshift (heading toward player): shift slightly toward crisp celestial blue
				const Uint8 r = Uint8(Clamp(int(245.0f - 135.0f * doppler), 100, 255));
				const Uint8 g = Uint8(Clamp(int(248.0f - 72.0f * doppler), 165, 255));
				return Color(r, g, 255, scaledA);
			} else {
				// Redshift (heading away from player): shift slightly toward warm crimson-red
				const float redShift = -doppler;
				const Uint8 g = Uint8(Clamp(int(245.0f - 135.0f * redShift), 100, 255));
				const Uint8 b = Uint8(Clamp(int(240.0f - 155.0f * redShift), 75, 255));
				return Color(255, g, b, scaledA);
			}
		};

		auto makeDopplerCoreColor = [&](Uint8 alpha) -> Color {
			const Uint8 scaledA = Uint8(Clamp(int(float(alpha) * visAlpha), 0, 255));
			if (doppler >= 0.0f) {
				const Uint8 r = Uint8(Clamp(int(255.0f - 65.0f * doppler), 185, 255));
				const Uint8 g = Uint8(Clamp(int(254.0f - 30.0f * doppler), 220, 255));
				return Color(r, g, 255, scaledA);
			} else {
				const float redShift = -doppler;
				const Uint8 g = Uint8(Clamp(int(252.0f - 65.0f * redShift), 180, 255));
				const Uint8 b = Uint8(Clamp(int(248.0f - 80.0f * redShift), 160, 255));
				return Color(255, g, b, scaledA);
			}
		};

		// Sleek, razor-thin directional velocity wake along recent trajectory (occluded by terrain)
		if (sc && rootFrame && !sc->GetTrailPositions().empty()) {
			const float maxTrailPix = inAtmosphere ? float(10.0 + 12.0 * speedLog) : float(9.0 + 11.0 * speedLog);
			float accumPix = 0.0f;
			float prevX = cx;
			float prevY = cy;
			vector3d prevCam = shipCamPos;

			for (const vector3d &rootPt : sc->GetTrailPositions()) {
				vector3d camPt = rootCamPos + rootCamOrient * rootPt;
				if (camPt.z > zClip) {
					const double denom = camPt.z - prevCam.z;
					if (std::fabs(denom) < 1e-6)
						break;
					const double t = Clamp((zClip - prevCam.z) / denom, 0.0, 1.0);
					camPt = prevCam + (camPt - prevCam) * t;
				}
				const double camPtDist = camPt.Length();
				if (isOccluded(camPt, camPtDist, false))
					break;
				const vector3d sPt = projectToScreenSpace(camPt, m_cameraContext, false);
				const float sx = float(sPt.x);
				const float sy = float(sPt.y);
				const float dx = sx - prevX;
				const float dy = sy - prevY;
				const float segLen = std::sqrt(dx * dx + dy * dy);
				if (segLen > maxTrailPix * 3.0f)
					break;
				if (segLen > 0.5f) {
					const float remain = maxTrailPix - accumPix;
					if (remain <= 0.0f)
						break;
					const float useLen = std::min(segLen, remain);
					const int steps = std::max(1, int(std::ceil(useLen / 1.8f)));
					for (int k = 1; k <= steps; ++k) {
						const float frac = (float(k) / float(steps)) * (useLen / segLen);
						const vector3d trailCamPt = prevCam + (camPt - prevCam) * double(frac);
						const float d = accumPix + useLen * (float(k) / float(steps));
						const float norm = Clamp(d / maxTrailPix, 0.0f, 1.0f);
						const float fade = std::pow(1.0f - norm, 2.0f);
						const float puffRadius = (1.15f + 0.35f * float(speedLog)) * (1.0f - 0.72f * norm);
						const Uint8 baseAlpha = Uint8(Clamp(int(105.0f * fade), 0, 255));
						if (baseAlpha > 2) {
							addGlowQuad(toDrawPos(trailCamPt, trailCamPt.Length()), puffRadius, makeDopplerColor(baseAlpha));
						}
					}
					accumPix += useLen;
					if (accumPix >= maxTrailPix)
						break;
				}
				prevX = sx;
				prevY = sy;
				prevCam = camPt;
			}
		}

		const vector3f shipCenter = toDrawPos(shipCamPos, dist);

		// 1. Soft Doppler-shifted outer glare halo & inner corona
		addGlowQuad(shipCenter, outerHaloHalf, makeDopplerColor(inAtmosphere ? 65 : 85));
		addGlowQuad(shipCenter, midHaloHalf, makeDopplerColor(inAtmosphere ? 130 : 165));

		// 2. Optical diffraction glare spikes (anamorphic horizontal streak + vertical & diagonal starburst rays)
		const float horizGlareLen = (17.0f + 13.0f * float(speedLog)) * glareScale;
		const float vertGlareLen = (10.5f + 8.0f * float(speedLog)) * glareScale;
		const float diagGlareLen = (7.0f + 5.5f * float(speedLog)) * glareScale;
		addOrientedGlowQuad(shipCenter, 1.0f, 0.0f, horizGlareLen, 1.35f, makeDopplerColor(inAtmosphere ? 115 : 155));
		addOrientedGlowQuad(shipCenter, 1.0f, 0.0f, horizGlareLen * 0.48f, 0.85f, makeDopplerCoreColor(inAtmosphere ? 150 : 195));
		addOrientedGlowQuad(shipCenter, 0.0f, 1.0f, vertGlareLen, 1.10f, makeDopplerColor(inAtmosphere ? 95 : 130));
		addOrientedGlowQuad(shipCenter, 0.70710678f, 0.70710678f, diagGlareLen, 0.90f, makeDopplerColor(inAtmosphere ? 65 : 95));
		addOrientedGlowQuad(shipCenter, 0.70710678f, -0.70710678f, diagGlareLen, 0.90f, makeDopplerColor(inAtmosphere ? 65 : 95));

		// 3. Razor-sharp pinpoint core
		addGlowQuad(shipCenter, pinpointInnerHalf, makeDopplerCoreColor(240));
		addGlowQuad(shipCenter, pinpointSharpHalf, makeDopplerCoreColor(255));
	}

	if (!glowVerts.IsEmpty()) {
		m_cameraContext->ApplyDrawTransforms(m_renderer);
		m_renderer->DrawBuffer(&glowVerts, m_scGlowMat.get());
		m_renderer->SetProjection(matrix4x4f::OrthoFrustum(0, m_renderer->GetWindowWidth(), m_renderer->GetWindowHeight(), 0, 0, 1));
		m_renderer->SetTransform(matrix4x4f::Identity);
	}
}

bool WorldView::IsBodyOccludedByTerrainOrStation(const Body *targetBody) const
{
	if (!targetBody || !m_game || !m_game->GetSpace() || !m_cameraContext)
		return false;

	const FrameId tempCamFrame = m_cameraContext->GetTempFrame();
	const FrameId parentCamFrame = m_cameraContext->GetCameraFrame();
	if (!tempCamFrame.valid() && !parentCamFrame.valid())
		return false;

	auto toCamPos = [&](const Body *b) -> vector3d {
		if (tempCamFrame.valid())
			return b->GetInterpPositionRelTo(tempCamFrame);
		return (b->GetInterpPositionRelTo(parentCamFrame) - m_cameraContext->GetCameraPos()) * m_cameraContext->GetCameraOrient();
	};

	auto toCamOrient = [&](const Body *b) -> matrix3x3d {
		if (tempCamFrame.valid())
			return b->GetInterpOrientRelTo(tempCamFrame);
		return m_cameraContext->GetCameraOrient().Transpose() * b->GetInterpOrientRelTo(parentCamFrame);
	};

	const vector3d targetCamPos = toCamPos(targetBody);
	if (targetCamPos.z > -1.0)
		return false;
	const double targetDist = targetCamPos.Length();
	if (targetDist <= 10.0)
		return false;
	const vector3d dir = targetCamPos / targetDist;

	if (tempCamFrame.valid() && tempCamFrame == m_frameOccludersCamFrame) {
		for (const FrameOccluder &occ : m_frameOccluders) {
			if (!occ.body || occ.body == targetBody || occ.body == Pi::player)
				continue;

			if (occ.isStation) {
				if (occ.insideThisStation)
					return true;
				if (occ.dist > occ.radius) {
					const double proj = occ.pos.Dot(dir);
					if (proj > 0.0 && proj < targetDist) {
						const double perpSq = occ.pos.LengthSqr() - proj * proj;
						if (perpSq < occ.radius * occ.radius)
							return true;
					}
				}
				continue;
			}

			const double proj = occ.pos.Dot(dir);
			if (occ.dist > occ.radius && proj > 0.0 && proj < targetDist) {
				const double perpSq = occ.pos.LengthSqr() - proj * proj;
				if (perpSq < occ.radius * occ.radius)
					return true;
			}

			if (occ.terrainBody && proj > -occ.maxRadius) {
				const double tClosest = Clamp(proj, 0.0, targetDist);
				const double minDistSq = (occ.pos - dir * tClosest).LengthSqr();
				const double outerR = occ.maxRadius + 50.0;
				if (minDistSq <= outerR * outerR) {
					const matrix3x3d camToBody = occ.orientToCam.Transpose();
					const vector3d camPosP = camToBody * (-occ.pos);
					const vector3d dirP = (camToBody * dir).NormalizedSafe();
					const float terrVis = WeatherSystem::ComputeTerrainRayVisibility(
						camPosP, dirP, targetDist, occ.radius, occ.maxRadius, 0.0005,
						[tb = occ.terrainBody](const vector3d &u) { return tb->GetTerrainHeight(u); });
					if (terrVis <= 0.15f)
						return true;
				}
			}
		}
		return false;
	}

	Space *space = m_game->GetSpace();
	for (Body *b : space->GetStations()) {
		if (!b || b == targetBody || b == Pi::player)
			continue;

		const vector3d occPos = toCamPos(b);
		const double occDist = occPos.Length();
		const SpaceStation *st = static_cast<const SpaceStation *>(b);
		if (!st->IsGroundStation() && occDist < b->GetClipRadius())
			return true;
		const double r = std::max(b->GetPhysRadius(), 450.0);
		if (occDist > r) {
			const double proj = occPos.Dot(dir);
			if (proj > 0.0 && proj < targetDist) {
				const double perpSq = occPos.LengthSqr() - proj * proj;
				if (perpSq < r * r)
					return true;
			}
		}
	}

	for (Body *b : space->GetTerrainBodies()) {
		if (!b || b == targetBody || b == Pi::player)
			continue;

		const TerrainBody *tb = static_cast<const TerrainBody *>(b);
		const SystemBody *sb = tb->GetSystemBody();
		const double r = sb ? sb->GetRadius() : tb->GetPhysRadius();
		if (r <= 0.0)
			continue;
		const double maxR = std::max(r, tb->GetMaxFeatureRadius());
		const vector3d occPos = toCamPos(b);
		const double occDist = occPos.Length();
		if (occDist <= 1.0)
			continue;

		const double proj = occPos.Dot(dir);
		if (occDist > r && proj > 0.0 && proj < targetDist) {
			const double perpSq = occPos.LengthSqr() - proj * proj;
			if (perpSq < r * r)
				return true;
		}

		// Quick broadphase against maxRadius before sampling terrain height (only when camera is close enough for terrain relief to matter)
		const bool checkTerrain = (maxR > r + 1.0) && (occDist < maxR * 6.0 || (maxR - r) > (occDist - r) * 0.0005);
		if (checkTerrain && proj > -maxR) {
			const double tClosest = Clamp(proj, 0.0, targetDist);
			const double minDistSq = (occPos - dir * tClosest).LengthSqr();
			const double outerR = maxR + 50.0;
			if (minDistSq <= outerR * outerR) {
				const matrix3x3d camToBody = toCamOrient(tb).Transpose();
				const vector3d camPosP = camToBody * (-occPos);
				const vector3d dirP = (camToBody * dir).NormalizedSafe();
				const float terrVis = WeatherSystem::ComputeTerrainRayVisibility(
					camPosP, dirP, targetDist, r, maxR, 0.0005,
					[tb](const vector3d &u) { return tb->GetTerrainHeight(u); });
				if (terrVis <= 0.15f)
					return true;
			}
		}
	}

	return false;
}

void WorldView::DrawSupercruiseOverlays()
{
	if (!Pi::DrawGUI || !m_labelsOn || !Pi::player || !m_game || !m_game->GetSpace())
		return;

	const SupercruiseController *sc = Pi::player->GetSupercruise();
	const bool showOverlays = (Pi::player->GetFlightState() == Ship::SUPERCRUISE) || (sc && sc->IsCharging());
	if (!showOverlays)
		return;

	const FrameId camFrameId = m_cameraContext->GetTempFrame();
	if (!camFrameId.valid())
		return;

	const double zClip = -1.0; // camera-space near plane clip (camera looks along -Z)
	const float winW = float(m_renderer->GetWindowWidth());
	const float winH = float(m_renderer->GetWindowHeight());

	auto appendClippedSegment = [&](std::vector<vector3f> &verts, vector3d p0, vector3d p1) {
		if (p0.z > zClip && p1.z > zClip)
			return;
		if (p0.z > zClip) {
			const double t = (zClip - p0.z) / (p1.z - p0.z);
			p0 = p0 + (p1 - p0) * t;
		} else if (p1.z > zClip) {
			const double t = (zClip - p1.z) / (p0.z - p1.z);
			p1 = p1 + (p0 - p1) * t;
		}
		const vector3d s0 = projectToScreenSpace(p0, m_cameraContext, false);
		const vector3d s1 = projectToScreenSpace(p1, m_cameraContext, false);
		// Skip segments completely outside screen bounds with generous margin
		if ((s0.x < -500.0 && s1.x < -500.0) || (s0.x > winW + 500.0 && s1.x > winW + 500.0) ||
			(s0.y < -500.0 && s1.y < -500.0) || (s0.y > winH + 500.0 && s1.y > winH + 500.0))
			return;
		verts.emplace_back(float(s0.x), float(s0.y), 0.0f);
		verts.emplace_back(float(s1.x), float(s1.y), 0.0f);
	};

	std::vector<vector3f> orbitVerts;
	std::vector<vector3f> targetOrbitVerts;
	std::vector<vector3f> exclVerts;
	std::vector<vector3f> dangerExclVerts;

	const Body *navTarget = Pi::player->GetNavTarget();
	const double gameTime = m_game->GetTime();
	std::vector<FrameId> drawnGravFrames;

	auto drawOrbitInParentFrame = [&](const Orbit &orbit, Frame *parentFrame, std::vector<vector3f> &dest) {
		if (!parentFrame || orbit.GetSemiMajorAxis() <= 0.0 || orbit.GetEccentricity() >= 1.0)
			return;
		const double period = orbit.Period();
		if (!(period > 0.0 && std::isfinite(period)))
			return;

		const vector3d parentCamPos = parentFrame->GetInterpPositionRelTo(camFrameId);
		const matrix3x3d parentCamOrient = parentFrame->GetInterpOrientRelTo(camFrameId);

		constexpr int ORBIT_SEGS = 256;
		auto sampleOrbitPt = [&](int k) -> vector3d {
			const double s = 2.0 * (double(k) / double(ORBIT_SEGS)) - 1.0;
			const double u = 0.5 * (0.2 * s + 0.8 * s * s * s);
			return parentCamPos + parentCamOrient * orbit.EvenSpacedPosTrajectory(u, gameTime);
		};

		vector3d prevPt = sampleOrbitPt(0);
		for (int k = 1; k <= ORBIT_SEGS; ++k) {
			const vector3d curPt = sampleOrbitPt(k);
			appendClippedSegment(dest, prevPt, curPt);
			prevPt = curPt;
		}
	};

	const StarSystem *curSys = m_game->GetSpace()->GetStarSystem().Get();

	for (Body *b : m_game->GetSpace()->GetBodies()) {
		if (!b)
			continue;

		// 1. Orbital trajectory lines for planets and orbital stations (gated by per-body discovery)
		const bool isTerrain = b->IsType(ObjectType::TERRAINBODY);
		const bool isOrbStation = b->IsType(ObjectType::SPACESTATION) && !static_cast<SpaceStation *>(b)->IsGroundStation();
		if (isTerrain || isOrbStation) {
			const SystemBody *sb = b->GetSystemBody();
			if (sb && sb->GetOrbit().GetSemiMajorAxis() > 0.0 && (!curSys || curSys->IsBodyDiscovered(sb))) {
				Frame *bFrame = Frame::GetFrame(b->GetFrame());
				Frame *orbFrame = bFrame ? Frame::GetFrame(bFrame->GetNonRotFrame()) : nullptr;
				Frame *parentFrame = orbFrame ? Frame::GetFrame(orbFrame->GetParent()) : nullptr;
				if (parentFrame) {
					std::vector<vector3f> &dest = (b == navTarget) ? targetOrbitVerts : orbitVerts;
					drawOrbitInParentFrame(sb->GetOrbit(), parentFrame, dest);

					// If the parent is a binary barycenter (TYPE_GRAVPOINT) that itself orbits a parent body, draw its orbit once too
					Frame *ancFrame = parentFrame;
					while (ancFrame && ancFrame->GetSystemBody() &&
						ancFrame->GetSystemBody()->GetType() == SystemBody::TYPE_GRAVPOINT &&
						ancFrame->GetSystemBody()->GetOrbit().GetSemiMajorAxis() > 0.0) {
						const FrameId ancId = ancFrame->GetId();
						Frame *ancParent = Frame::GetFrame(ancFrame->GetParent());
						if (!ancParent)
							break;
						if (std::find(drawnGravFrames.begin(), drawnGravFrames.end(), ancId) == drawnGravFrames.end()) {
							drawnGravFrames.push_back(ancId);
							drawOrbitInParentFrame(ancFrame->GetSystemBody()->GetOrbit(), ancParent, orbitVerts);
						}
						ancFrame = ancParent;
					}
				}
			}
		}

		// 2. Spherical exclusion zone silhouette rings around stars, gas giants, and planets
		if (isTerrain) {
			const double exclR = SupercruiseController::GetExclusionZoneRadius(b);
			if (exclR > 0.0) {
				const vector3d bodyCamPos = b->GetInterpPositionRelTo(camFrameId);
				const double dist = bodyCamPos.Length();
				if (dist > exclR * 1.002 && (exclR / dist) > 0.004) {
					const double ratio = exclR / dist;
					const double ratioSq = ratio * ratio;
					const vector3d ringCenter = bodyCamPos * (1.0 - ratioSq);
					const double ringRadius = exclR * std::sqrt(std::max(0.0, 1.0 - ratioSq));
					const vector3d u = bodyCamPos * (1.0 / dist);
					const vector3d e1 = MathUtil::OrthogonalDirection(u).Normalized();
					const vector3d e2 = u.Cross(e1).Normalized();

					constexpr int RING_SEGS = 64;
					std::vector<vector3f> &dest = (dist < exclR * 2.2) ? dangerExclVerts : exclVerts;
					vector3d prevPt = ringCenter + e1 * ringRadius;
					for (int k = 1; k <= RING_SEGS; ++k) {
						const double ang = (2.0 * M_PI * double(k)) / double(RING_SEGS);
						const vector3d curPt = ringCenter + (e1 * std::cos(ang) + e2 * std::sin(ang)) * ringRadius;
						appendClippedSegment(dest, prevPt, curPt);
						prevPt = curPt;
					}
				}
			}
		}
	}

	if (!orbitVerts.empty()) {
		m_indicator.SetData(orbitVerts.size(), orbitVerts.data(), Color(45, 145, 220, 85));
		m_indicator.Draw(m_renderer, m_indicatorMat.get());
	}
	if (!targetOrbitVerts.empty()) {
		m_indicator.SetData(targetOrbitVerts.size(), targetOrbitVerts.data(), Color(90, 215, 255, 155));
		m_indicator.Draw(m_renderer, m_indicatorMat.get());
	}
	if (!exclVerts.empty()) {
		m_indicator.SetData(exclVerts.size(), exclVerts.data(), Color(255, 185, 40, 150));
		m_indicator.Draw(m_renderer, m_indicatorMat.get());
	}
	if (!dangerExclVerts.empty()) {
		m_indicator.SetData(dangerExclVerts.size(), dangerExclVerts.data(), Color(255, 75, 45, 215));
		m_indicator.Draw(m_renderer, m_indicatorMat.get());
	}
}

void WorldView::SetSurfaceScanOverlay(const Body *body, bool active, float coverage, const std::string &grid)
{
	m_surfaceScan.body = body;
	m_surfaceScan.active = active;
	m_surfaceScan.coverage = coverage;
	m_surfaceScan.grid = grid;
}

void WorldView::DrawSurfaceScanOverlay()
{
	if (!m_surfaceScan.active || !m_surfaceScan.body || !Pi::DrawGUI || !m_labelsOn || !m_game || !m_game->GetSpace())
		return;

	// Verify body still exists in current space
	const Body *targetBody = nullptr;
	for (const Body *b : m_game->GetSpace()->GetBodies()) {
		if (b == m_surfaceScan.body) {
			targetBody = b;
			break;
		}
	}
	if (!targetBody || !targetBody->IsType(ObjectType::TERRAINBODY)) {
		m_surfaceScan.active = false;
		m_surfaceScan.body = nullptr;
		return;
	}

	const FrameId camFrameId = m_cameraContext->GetTempFrame();
	if (!camFrameId.valid())
		return;

	const double R = targetBody->GetPhysRadius() * 1.015;
	if (R <= 0.0)
		return;

	const vector3d bodyCamPos = targetBody->GetInterpPositionRelTo(camFrameId);
	const matrix3x3d bodyCamOrient = targetBody->GetInterpOrientRelTo(camFrameId);

	const double zClip = -1.0;
	const float winW = float(m_renderer->GetWindowWidth());
	const float winH = float(m_renderer->GetWindowHeight());

	auto appendClippedSegment = [&](std::vector<vector3f> &verts, vector3d p0, vector3d p1) {
		if (p0.z > zClip && p1.z > zClip)
			return;
		if (p0.z > zClip) {
			const double t = (zClip - p0.z) / (p1.z - p0.z);
			p0 = p0 + (p1 - p0) * t;
		} else if (p1.z > zClip) {
			const double t = (zClip - p1.z) / (p0.z - p1.z);
			p1 = p1 + (p0 - p1) * t;
		}
		const vector3d s0 = projectToScreenSpace(p0, m_cameraContext, false);
		const vector3d s1 = projectToScreenSpace(p1, m_cameraContext, false);
		if ((s0.x < -500.0 && s1.x < -500.0) || (s0.x > winW + 500.0 && s1.x > winW + 500.0) ||
			(s0.y < -500.0 && s1.y < -500.0) || (s0.y > winH + 500.0 && s1.y > winH + 500.0))
			return;
		verts.emplace_back(float(s0.x), float(s0.y), 0.0f);
		verts.emplace_back(float(s1.x), float(s1.y), 0.0f);
	};

	const size_t gridLen = m_surfaceScan.grid.size();
	int NLAT = 14;
	int NLON = 28;
	if (gridLen > 0) {
		NLAT = std::max(8, int(std::round(std::sqrt(double(gridLen) / 2.0))));
		NLON = NLAT * 2;
	}
	const size_t expectedLen = size_t(NLAT * NLON);

	auto spherePt = [&](int i, int j) -> vector3d {
		const double lat = -0.5 * M_PI + M_PI * (double(i) / double(NLAT));
		const double lon = 2.0 * M_PI * (double(j) / double(NLON));
		const double clat = std::cos(lat);
		return bodyCamPos + bodyCamOrient * vector3d(clat * std::cos(lon) * R, std::sin(lat) * R, clat * std::sin(lon) * R);
	};

	std::vector<vector3f> unscannedVerts;
	std::vector<vector3f> scannedVerts;
	unscannedVerts.reserve(NLAT * NLON * 10);
	scannedVerts.reserve(NLAT * NLON * 10);

	for (int i = 0; i < NLAT; ++i) {
		const double latMid = -0.5 * M_PI + M_PI * ((double(i) + 0.5) / double(NLAT));
		const double clatMid = std::cos(latMid);
		const double slatMid = std::sin(latMid);

		for (int j = 0; j < NLON; ++j) {
			const double lonMid = 2.0 * M_PI * ((double(j) + 0.5) / double(NLON));
			const vector3d relCenter = bodyCamOrient * vector3d(clatMid * std::cos(lonMid) * R, slatMid * R, clatMid * std::sin(lonMid) * R);
			// Back-face cull far-side cells for clean holographic readability
			if (relCenter.Dot(bodyCamPos) > R * bodyCamPos.Length() * 0.12) {
				continue;
			}

			const size_t idx = size_t(i * NLON + j);
			const bool isScanned = (m_surfaceScan.grid.size() == expectedLen) && (m_surfaceScan.grid[idx] == '1');
			std::vector<vector3f> &dest = isScanned ? scannedVerts : unscannedVerts;

			const vector3d p00 = spherePt(i, j);
			const vector3d p10 = spherePt(i + 1, j);
			const vector3d p01 = spherePt(i, j + 1);
			const vector3d p11 = spherePt(i + 1, j + 1);

			// Triangulated wireframe mesh: quad edges + diagonal
			appendClippedSegment(dest, p00, p01);
			appendClippedSegment(dest, p00, p10);
			appendClippedSegment(dest, p10, p11);
			appendClippedSegment(dest, p01, p11);
			appendClippedSegment(dest, p00, p11);
		}
	}

	if (!unscannedVerts.empty()) {
		m_indicator.SetData(unscannedVerts.size(), unscannedVerts.data(), Color(45, 175, 255, 65));
		m_indicator.Draw(m_renderer, m_indicatorMat.get());
	}
	if (!scannedVerts.empty()) {
		const float t = Clamp(m_surfaceScan.coverage / 0.85f, 0.0f, 1.0f);
		const Uint8 r = Uint8(50 + int(110.0f * t));
		const Uint8 g = Uint8(245);
		const Uint8 b = Uint8(165 - int(75.0f * t));
		m_indicator.SetData(scannedVerts.size(), scannedVerts.data(), Color(r, g, b, 225));
		m_indicator.Draw(m_renderer, m_indicatorMat.get());
	}
}

void WorldView::ApplyHyperspaceWarpPostProcess()
{
	if (!m_hyperWarpMat || !m_cameraContext || !Pi::player)
		return;

	const bool surging = Pi::player->IsHyperspaceJumpSurging();
	const float entryFactor = m_game ? m_game->GetHyperspaceEntryFovFactor() : 0.0f;
	if (!surging && entryFactor <= 0.001f)
		return;

	Graphics::RenderTarget *activeRT = m_renderer->GetRenderTarget();
	const int winW = activeRT ? int(activeRT->GetDesc().width) : m_renderer->GetWindowWidth();
	const int winH = activeRT ? int(activeRT->GetDesc().height) : m_renderer->GetWindowHeight();
	if (!activeRT || winW <= 0 || winH <= 0)
		return;

	if (!m_hyperResolveRT || m_hyperResolveRT->GetDesc().width != uint16_t(winW) || m_hyperResolveRT->GetDesc().height != uint16_t(winH)) {
		Graphics::RenderTargetDesc resolveDesc(
			uint16_t(winW), uint16_t(winH),
			Graphics::TEXTURE_RGBA_8888,
			Graphics::TEXTURE_NONE,
			false, 0);
		m_hyperResolveRT.reset(m_renderer->CreateRenderTarget(resolveDesc));
		if (!m_hyperResolveRT)
			return;
	}

	const Graphics::ViewportExtents ext{ 0, 0, winW, winH };
	if (activeRT->GetDesc().numSamples > 0) {
		m_renderer->ResolveRenderTarget(activeRT, m_hyperResolveRT.get(), ext);
	} else {
		m_renderer->CopyRenderTarget(activeRT, m_hyperResolveRT.get(), ext, ext, false);
	}

	const float prog = Clamp(surging ? Pi::player->GetHyperspaceJumpSurgeProgress() : entryFactor, 0.0f, 1.0f);
	auto smooth01 = [](float e0, float e1, float x) -> float {
		float t = Clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	};

	const float shiftMag = smooth01(0.04f, 0.82f, prog);
	const float dopplerShift = surging ? shiftMag : -shiftMag; // +blueshift on surge entry, -redshift on destination exit
	const float exposure = std::exp2(prog * 3.4f);
	const float whiteout = smooth01(0.84f, 0.98f, prog);

	m_renderer->SetProjection(matrix4x4f::OrthoFrustum(0.0f, float(winW), float(winH), 0.0f, 0.0f, 1.0f));
	m_renderer->SetTransform(matrix4x4f::Identity);

	m_hyperWarpMat->SetTexture("texture0"_hash, m_hyperResolveRT->GetColorTexture());
	m_hyperWarpMat->SetPushConstant("exposureParams"_hash, vector3f(prog, dopplerShift, exposure), whiteout);

	Graphics::VertexArray quad(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_UV0);
	quad.Add(vector3f(0.0f, 0.0f, 0.0f), vector2f(0.0f, 1.0f));
	quad.Add(vector3f(float(winW), 0.0f, 0.0f), vector2f(1.0f, 1.0f));
	quad.Add(vector3f(float(winW), float(winH), 0.0f), vector2f(1.0f, 0.0f));
	quad.Add(vector3f(0.0f, 0.0f, 0.0f), vector2f(0.0f, 1.0f));
	quad.Add(vector3f(float(winW), float(winH), 0.0f), vector2f(1.0f, 0.0f));
	quad.Add(vector3f(0.0f, float(winH), 0.0f), vector2f(0.0f, 0.0f));

	m_renderer->DrawBuffer(&quad, m_hyperWarpMat.get());
}

void WorldView::OnToggleScreenshotMode()
{
	if (Pi::GetView() != this || !Pi::player || Pi::player->IsDead())
		return;
	if (Pi::player->GetFlightState() == Ship::HYPERSPACE)
		return;
	// Preserve Ctrl+F10 for ObjectViewerView
	if (Pi::input && (Pi::input->KeyState(SDLK_LCTRL) || Pi::input->KeyState(SDLK_RCTRL)))
		return;
	SetScreenshotMode(!m_screenshotMode);
}

void WorldView::SetScreenshotMode(bool enable)
{
	if (enable == m_screenshotMode)
		return;

	if (enable) {
		m_screenshotMode = true;
		m_ssPendingCapture = false;
		m_ssHideUI = false;
		m_ssOrbitMode = false;
		m_ssIgnoreEscFirstFrame = true;
		m_ssPrevHDown = false;
		m_ssPrevPDown = false;
		m_ssPrevEnterDown = false;
		m_ssPrevTimeAccel = m_game ? m_game->GetRequestedTimeAccel() : Game::TIMEACCEL_1X;
		if (m_game)
			m_game->RequestTimeAccel(Game::TIMEACCEL_PAUSED, true);

		const float defaultFov = Pi::config ? Pi::config->Float("FOVVertical") : 65.0f;
		m_ssPrevFov = m_cameraContext ? m_cameraContext->GetFovAng() : defaultFov;
		m_ssFov = Clamp(m_ssPrevFov, 25.0f, 110.0f);
		m_ssRollDeg = 0.0f;

		if (Pi::player) {
			Pi::player->SetFlag(Body::FLAG_DRAW_EXCLUDE, false);
			m_ssCamFrame = Pi::player->GetFrame();
			const double rad = std::max(Pi::player->GetClipRadius(), 8.0);
			m_ssMoveSpeed = float(Clamp(rad * 1.5, 5.0, 250.0));
			m_ssOrbitDist = std::max(rad * 2.5, 25.0);
			m_ssOrbitYaw = 0.35;
			m_ssOrbitPitch = 0.25;

			if (shipView && shipView->IsExteriorView() && m_cameraContext) {
				m_ssCamPos = m_cameraContext->GetCameraPos();
				m_ssCamOrient = m_cameraContext->GetCameraOrient();
			} else {
				const matrix3x3d shipOrient = Pi::player->GetInterpOrient();
				const vector3d shipPos = Pi::player->GetInterpPosition();
				m_ssCamPos = shipPos + shipOrient * vector3d(0.0, rad * 0.45, rad * 2.5);
				const vector3d lookDir = (shipPos - m_ssCamPos).NormalizedSafe();
				const vector3d upHint = shipOrient.VectorY();
				const vector3d right = lookDir.Cross(upHint).NormalizedSafe();
				const vector3d up = right.Cross(lookDir).NormalizedSafe();
				m_ssCamOrient = matrix3x3d::FromVectors(right, up, -lookDir);
			}
			m_ssFreeRefOrient = m_ssCamOrient;
			m_ssFreeYaw = 0.0;
			m_ssFreePitch = 0.0;
		}
		Sound::PlaySfx("Click", 0.3f, 0.3f, false);
	} else {
		m_screenshotMode = false;
		m_ssPendingCapture = false;
		if (Pi::player && shipView) {
			Pi::player->SetFlag(Body::FLAG_DRAW_EXCLUDE, !shipView->IsExteriorView());
		}
		if (m_cameraContext) {
			m_cameraContext->SetFovAng(m_ssPrevFov);
		}
		if (Pi::input) {
			Pi::input->SetCapturingMouse(false);
		}
		if (m_game) {
			m_game->RequestTimeAccel(m_ssPrevTimeAccel, true);
		}
		Sound::PlaySfx("Click", 0.3f, 0.3f, false);
	}
}

void WorldView::UpdateScreenshotMode()
{
	if (!Pi::player || !m_cameraContext)
		return;

	const float dt = std::max(0.0001f, Pi::GetFrameTime());

	// Handle Esc to exit Screenshot Mode
	const bool escDown = Pi::input && Pi::input->KeyState(SDLK_ESCAPE);
	if (m_ssIgnoreEscFirstFrame) {
		if (!escDown)
			m_ssIgnoreEscFirstFrame = false;
	} else if (escDown) {
		m_ssBlockEscMenuUntilUp = true;
		SetScreenshotMode(false);
		return;
	}

	// Re-anchor camera if player crossed a frame boundary while unpaused
	const FrameId playerFrame = Pi::player->GetFrame();
	if (m_ssCamFrame != playerFrame && m_ssCamFrame.valid() && playerFrame.valid()) {
		matrix4x4d f2p;
		Frame::GetFrameTransform(m_ssCamFrame, playerFrame, f2p);
		m_ssCamPos = f2p * m_ssCamPos;
		m_ssCamOrient = f2p.GetOrient() * m_ssCamOrient;
		m_ssFreeRefOrient = f2p.GetOrient() * m_ssFreeRefOrient;
		m_ssCamFrame = playerFrame;
	}

	const bool wantText = ImGui::GetIO().WantTextInput;
	const bool hDown = !wantText && Pi::input && Pi::input->KeyState(SDLK_h);
	if (hDown && !m_ssPrevHDown)
		m_ssHideUI = !m_ssHideUI;
	m_ssPrevHDown = hDown;

	const bool pDown = !wantText && Pi::input && Pi::input->KeyState(SDLK_p);
	if (pDown && !m_ssPrevPDown && m_game) {
		m_game->RequestTimeAccel(m_game->IsPaused() ? Game::TIMEACCEL_1X : Game::TIMEACCEL_PAUSED, true);
	}
	m_ssPrevPDown = pDown;

	const bool enterDown = !wantText && Pi::input &&
		(Pi::input->KeyState(SDLK_RETURN) || Pi::input->KeyState(SDLK_KP_ENTER));
	if (enterDown && !m_ssPrevEnterDown)
		m_ssPendingCapture = true;
	m_ssPrevEnterDown = enterDown;

	// Mouse look when dragging in viewport (not over ImGui panel)
	const bool wantMouse = ImGui::GetIO().WantCaptureMouse;
	const bool shiftHeld = Pi::input && (Pi::input->KeyState(SDLK_LSHIFT) || Pi::input->KeyState(SDLK_RSHIFT));
	const bool ctrlHeld = Pi::input && (Pi::input->KeyState(SDLK_LCTRL) || Pi::input->KeyState(SDLK_RCTRL));

	if (!wantMouse && Pi::input) {
		const bool dragLook = Pi::input->MouseButtonState(SDL_BUTTON_RIGHT) || Pi::input->MouseButtonState(SDL_BUTTON_LEFT);
		if (dragLook) {
			int m[2];
			Pi::input->GetMouseMotion(m);
			const double sens = (shiftHeld ? 0.0007 : 0.0028);
			if (m_ssOrbitMode) {
				m_ssOrbitYaw -= double(m[0]) * sens;
				m_ssOrbitPitch = Clamp(m_ssOrbitPitch + double(m[1]) * sens, -1.45, 1.45);
			} else {
				m_ssFreeYaw += double(m[0]) * sens;
				m_ssFreePitch = Clamp(m_ssFreePitch + double(m[1]) * sens, -1.535, 1.535);
			}
		}

		// Mouse wheel adjusts move speed (Free Fly) or orbit distance (Orbit Ship)
		const int wheel = int(std::round(ImGui::GetIO().MouseWheel));
		if (wheel != 0) {
			if (m_ssOrbitMode) {
				m_ssOrbitDist = Clamp(m_ssOrbitDist * std::pow(0.85, double(wheel)), 4.0, 1.0e8);
			} else {
				m_ssMoveSpeed = Clamp(m_ssMoveSpeed * float(std::pow(1.25, double(wheel))), 0.5f, 1.0e7f);
			}
		}
	}

	if (!wantText && Pi::input) {
		const double rollRate = 60.0 * double(dt) * (shiftHeld ? 0.35 : 1.0);
		if (Pi::input->KeyState(SDLK_q)) m_ssRollDeg = Clamp(m_ssRollDeg - float(rollRate), -180.0f, 180.0f);
		if (Pi::input->KeyState(SDLK_e)) m_ssRollDeg = Clamp(m_ssRollDeg + float(rollRate), -180.0f, 180.0f);
	}

	if (m_ssOrbitMode) {
		const vector3d shipPos = Pi::player->GetInterpPosition();
		const double cy = std::cos(m_ssOrbitYaw), sy = std::sin(m_ssOrbitYaw);
		const double cp = std::cos(m_ssOrbitPitch), sp = std::sin(m_ssOrbitPitch);
		const vector3d offset(cp * sy * m_ssOrbitDist, sp * m_ssOrbitDist, cp * cy * m_ssOrbitDist);
		m_ssCamPos = shipPos + offset;
		const vector3d lookDir = (-offset).NormalizedSafe();
		const vector3d worldUp(0.0, 1.0, 0.0);
		const vector3d right = lookDir.Cross(worldUp).NormalizedSafe();
		const vector3d up = right.Cross(lookDir).NormalizedSafe();
		m_ssCamOrient = matrix3x3d::FromVectors(right, up, -lookDir);
	} else {
		m_ssCamOrient = m_ssFreeRefOrient * matrix3x3d::RotateY(m_ssFreeYaw) * matrix3x3d::RotateX(m_ssFreePitch);
		if (!wantText && Pi::input) {
			const matrix3x3d moveOrient = m_ssCamOrient * matrix3x3d::RotateZ(DEG2RAD(-double(m_ssRollDeg)));
			const double speedMult = shiftHeld ? 5.0 : (ctrlHeld ? 0.2 : 1.0);
			const double step = double(m_ssMoveSpeed) * double(dt) * speedMult;
			vector3d move(0.0);
			if (Pi::input->KeyState(SDLK_w)) move += -moveOrient.VectorZ();
			if (Pi::input->KeyState(SDLK_s)) move += moveOrient.VectorZ();
			if (Pi::input->KeyState(SDLK_d)) move += moveOrient.VectorX();
			if (Pi::input->KeyState(SDLK_a)) move += -moveOrient.VectorX();
			if (Pi::input->KeyState(SDLK_SPACE) || Pi::input->KeyState(SDLK_r)) move += moveOrient.VectorY();
			if (Pi::input->KeyState(SDLK_c) || Pi::input->KeyState(SDLK_f)) move += -moveOrient.VectorY();
			if (move.LengthSqr() > 1e-8) {
				m_ssCamPos += move.NormalizedSafe() * step;
			}
		}
	}

	const matrix3x3d finalOrient = m_ssCamOrient * matrix3x3d::RotateZ(DEG2RAD(-double(m_ssRollDeg)));
	m_cameraContext->SetFovAng(m_ssFov);
	m_cameraContext->SetCameraFrame(m_ssCamFrame);
	m_cameraContext->SetCameraPosition(m_ssCamPos);
	m_cameraContext->SetCameraOrient(finalOrient);
	m_cameraContext->BeginFrame();
	m_camera->Update();

	if (m_weatherEffects) {
		const FrameId playerFrameId = Pi::player->GetFrame();
		const FrameId camFrameId = m_cameraContext->GetTempFrame();
		if (playerFrameId.valid() && camFrameId.valid()) {
			matrix4x4d frameRotToCam;
			Frame::GetFrameTransform(playerFrameId, camFrameId, frameRotToCam);
			frameRotToCam[12] = frameRotToCam[13] = frameRotToCam[14] = 0.0;
			frameRotToCam[15] = 1.0;

			matrix4x4d camToPlayerFrame;
			Frame::GetFrameTransform(camFrameId, playerFrameId, camToPlayerFrame);
			m_weatherEffects->SetCameraPosition(camToPlayerFrame.GetTranslate());
			m_weatherEffects->Update(m_game->IsPaused() ? 0.0f : m_game->GetTimeStep());
			m_weatherEffects->SetTransform(frameRotToCam);
		}
	}
}

void WorldView::BuildScreenshotContext(std::string &outHeader, std::string &outTelemetry) const
{
	outHeader.clear();
	outTelemetry.clear();

	if (!m_game || !m_game->GetSpace() || !Pi::player)
		return;

	Space *space = m_game->GetSpace();
	const StarSystem *sys = space->GetStarSystem().Get();

	// Find nearest body for header AND nearest TerrainBody / BeltClusterBody for telemetry
	const Body *refBody = nullptr;
	double bestAlt = 1.0e30;
	const TerrainBody *nearestTerrain = nullptr;
	double bestTerrainAlt = 1.0e30;
	const BeltClusterBody *nearestCluster = nullptr;
	double bestClusterAlt = 1.0e30;
	for (const Body *b : space->GetBodies()) {
		if (!b || b->IsDead())
			continue;
		if (b->IsType(ObjectType::BELTCLUSTER)) {
			const BeltClusterBody *cb = static_cast<const BeltClusterBody *>(b);
			const vector3d rel = cb->GetInterpPositionRelTo(m_ssCamFrame) - m_ssCamPos;
			const double alt = rel.Length() - cb->GetAnchorRadiusM();
			if (alt < bestClusterAlt) {
				bestClusterAlt = alt;
				nearestCluster = cb;
			}
			continue;
		}
		if (!b->IsType(ObjectType::TERRAINBODY) && !b->IsType(ObjectType::STAR) && !b->IsType(ObjectType::SPACESTATION))
			continue;
		const vector3d rel = b->GetInterpPositionRelTo(m_ssCamFrame) - m_ssCamPos;
		const double alt = rel.Length() - b->GetClipRadius();
		if (alt < bestAlt) {
			bestAlt = alt;
			refBody = b;
		}
		if (b->IsType(ObjectType::TERRAINBODY) && alt < bestTerrainAlt) {
			bestTerrainAlt = alt;
			nearestTerrain = static_cast<const TerrainBody *>(b);
		}
	}

	// If nearest body is an orbital station, also check if we are within 50x radius of a planet/moon
	if (nearestTerrain) {
		const double maxOrbitAlt = std::max(1.0e8, nearestTerrain->GetClipRadius() * 50.0);
		if (bestTerrainAlt > maxOrbitAlt) {
			nearestTerrain = nullptr;
		}
	}

	AsteroidBeltField::BeltProximityInfo beltProx;
	if (const AsteroidBeltField *beltField = space->GetAsteroidBeltField()) {
		beltProx = beltField->EvaluateProximity(m_ssCamFrame, m_ssCamPos);
	}

	const bool useBeltContext = (!nearestTerrain || (nearestCluster && bestClusterAlt < bestTerrainAlt));
	const bool nearBeltCluster = useBeltContext && nearestCluster != nullptr &&
		(bestClusterAlt < std::max(nearestCluster->GetClusterRadiusM() * 6.0, 250000.0) || beltProx.inCluster);
	const bool inBeltRegion = useBeltContext && !nearBeltCluster && beltProx.inBelt;

	if (nearBeltCluster) {
		outHeader = nearestCluster->GetLabel();
	} else if (inBeltRegion && !beltProx.beltName.empty()) {
		outHeader = beltProx.beltName;
	} else if (refBody) {
		outHeader = refBody->GetLabel();
	} else {
		outHeader = Pi::player->GetLabel();
	}
	if (sys) {
		const SystemPath &sp = sys->GetPath();
		outHeader += fmt::format(", {} ({}, {}, {})", sys->GetName(), sp.sectorX, sp.sectorY, sp.sectorZ);
	}

	const Time::DateTime dt(m_game->GetTime());
	std::string timeStr = dt.ToTimeString();
	if (const size_t dot = timeStr.find('.'); dot != std::string::npos) {
		timeStr.erase(dot);
	}

	if (nearBeltCluster) {
		outTelemetry = fmt::format(
			"{} ({})  DIST {}  FOV {:.0f} deg  ROLL {:+.1f} deg  |  {} {}",
			nearestCluster->GetBeltName(),
			RingStyle::GetCompositionName(nearestCluster->GetComposition()),
			format_distance(std::max(0.0, bestClusterAlt)),
			m_ssFov, m_ssRollDeg,
			dt.ToDateString(), timeStr);
	} else if (inBeltRegion) {
		vector3d rootPos = m_ssCamPos;
		if (m_ssCamFrame.valid()) {
			matrix4x4d f2r;
			Frame::GetFrameTransform(m_ssCamFrame, space->GetRootFrame(), f2r);
			rootPos = f2r * m_ssCamPos;
		}
		const double distAu = rootPos.Length() / AU;
		outTelemetry = fmt::format(
			"ASTEROID BELT ({})  DIST {:.3f} AU  FOV {:.0f} deg  ROLL {:+.1f} deg  |  {} {}",
			RingStyle::GetCompositionName(beltProx.composition),
			distAu, m_ssFov, m_ssRollDeg,
			dt.ToDateString(), timeStr);
	} else if (nearestTerrain) {
		const vector3d camRelBody = nearestTerrain->GetInterpOrientRelTo(m_ssCamFrame).Transpose() *
			(m_ssCamPos - nearestTerrain->GetInterpPositionRelTo(m_ssCamFrame));
		const vector3d dir = camRelBody.NormalizedSafe();
		const double lat = RAD2DEG(std::asin(Clamp(dir.y, -1.0, 1.0)));
		const double lon = RAD2DEG(std::atan2(dir.z, dir.x));
		const double surfR = nearestTerrain->GetTerrainHeight(dir);
		const double altM = std::max(0.0, camRelBody.Length() - surfR);
		const double srad = std::max(nearestTerrain->GetClipRadius(), 1000.0);

		const std::string stationPrefix = (refBody && refBody->IsType(ObjectType::SPACESTATION))
			? fmt::format("STATION {}  ", format_distance(std::max(0.0, bestAlt)))
			: std::string();

		if (altM < std::max(80000.0, srad * 0.15)) {
			vector3d east, north, up;
			WeatherSystem::BuildLocalENU(dir, east, north, up);
			const matrix3x3d camToBody = nearestTerrain->GetInterpOrientRelTo(m_ssCamFrame).Transpose() * m_ssCamOrient;
			const vector3d fwd = (-camToBody.VectorZ()).NormalizedSafe();
			const double pitch = RAD2DEG(std::asin(Clamp(fwd.Dot(up), -1.0, 1.0)));
			double hdg = RAD2DEG(std::atan2(fwd.Dot(east), fwd.Dot(north)));
			if (hdg < 0.0) hdg += 360.0;
			outTelemetry = fmt::format(
				"{}LAT {:+.5f} deg  LON {:+.5f} deg  ALT {}  HDG {:05.1f} deg  PITCH {:+.1f} deg  ROLL {:+.1f} deg  |  {} {}",
				stationPrefix, lat, lon, format_distance(altM), hdg, pitch, m_ssRollDeg,
				dt.ToDateString(), timeStr);
		} else {
			outTelemetry = fmt::format(
				"{}ORBIT {}  SUB-LAT {:+.4f} deg  SUB-LON {:+.4f} deg  ALT {}  ROLL {:+.1f} deg  |  {} {}",
				stationPrefix, nearestTerrain->GetLabel(), lat, lon, format_distance(altM), m_ssRollDeg,
				dt.ToDateString(), timeStr);
		}
	} else {
		vector3d rootPos = m_ssCamPos;
		if (m_ssCamFrame.valid()) {
			matrix4x4d f2r;
			Frame::GetFrameTransform(m_ssCamFrame, space->GetRootFrame(), f2r);
			rootPos = f2r * m_ssCamPos;
		}
		const double distAu = rootPos.Length() / AU;
		outTelemetry = fmt::format(
			"DEEP SPACE  DIST {:.3f} AU  FOV {:.0f} deg  ROLL {:+.1f} deg  |  {} {}",
			distAu, m_ssFov, m_ssRollDeg,
			dt.ToDateString(), timeStr);
	}
}

void WorldView::CaptureScreenshot()
{
	if (!m_renderer || !m_game || !m_game->GetSpace() || !Pi::player)
		return;

	const int winW = std::max(1, m_renderer->GetWindowWidth());
	const int winH = std::max(1, m_renderer->GetWindowHeight());
	const int maxTex = std::max(2048, m_renderer->GetMaxTextureSize());

	int reqW = winW;
	int reqH = winH;
	if (m_ssResMode == 0) {
		const int scales[3] = { 1, 2, 4 };
		const int sc = scales[Clamp(m_ssScaleIndex, 0, 2)];
		reqW = winW * sc;
		reqH = winH * sc;
	} else {
		const int presetW[4] = { 1920, 2560, 3840, 7680 };
		const int presetH[4] = { 1080, 1440, 2160, 4320 };
		const int idx = Clamp(m_ssPresetIndex, 0, 3);
		reqW = presetW[idx];
		reqH = presetH[idx];
	}

	int capW = reqW;
	int capH = reqH;
	ScreenshotOverlay::ClampCaptureDimensions(reqW, reqH, maxTex, capW, capH);

	Graphics::RenderTargetDesc rtDesc(Uint16(capW), Uint16(capH), Graphics::TEXTURE_RGBA_8888, Graphics::TEXTURE_DEPTH, false, 0);
	std::unique_ptr<Graphics::RenderTarget> rt(m_renderer->CreateRenderTarget(rtDesc));
	if (!rt) {
		m_ssLastMsg = "Screenshot capture failed (RenderTarget error)";
		return;
	}

	Graphics::RenderTarget *prevRT = m_renderer->GetRenderTarget();
	const Graphics::ViewportExtents prevVP = m_renderer->GetViewport();

	m_renderer->SetRenderTarget(rt.get());
	m_renderer->SetViewport({ 0, 0, capW, capH });
	m_renderer->ClearScreen();

	float znear = 0.0f, zfar = 0.0f;
	m_renderer->GetNearFarRange(znear, zfar);
	RefCountedPtr<CameraContext> capCtx(new CameraContext(float(capW), float(capH), m_ssFov, znear, zfar));
	Camera capCam(capCtx, m_renderer);

	const matrix3x3d finalOrient = m_ssCamOrient * matrix3x3d::RotateZ(DEG2RAD(-double(m_ssRollDeg)));
	capCtx->SetCameraFrame(m_ssCamFrame);
	capCtx->SetCameraPosition(m_ssCamPos);
	capCtx->SetCameraOrient(finalOrient);
	capCtx->BeginFrame();
	capCtx->ApplyDrawTransforms(m_renderer);
	capCam.Update();
	capCam.Draw();

	if (m_weatherEffects) {
		const FrameId playerFrameId = Pi::player->GetFrame();
		const FrameId capCamFrameId = capCtx->GetTempFrame();
		if (playerFrameId.valid() && capCamFrameId.valid()) {
			matrix4x4d frameRotToCam;
			Frame::GetFrameTransform(playerFrameId, capCamFrameId, frameRotToCam);
			frameRotToCam[12] = frameRotToCam[13] = frameRotToCam[14] = 0.0;
			frameRotToCam[15] = 1.0;

			matrix4x4d camToPlayerFrame;
			Frame::GetFrameTransform(capCamFrameId, playerFrameId, camToPlayerFrame);
			m_weatherEffects->SetCameraPosition(camToPlayerFrame.GetTranslate());
			m_weatherEffects->Update(0.0f);
			m_weatherEffects->SetTransform(frameRotToCam);
			capCtx->ApplyDrawTransforms(m_renderer);
			m_weatherEffects->Render(m_renderer);
		}
	}

	struct OrbitalLabelItem {
		std::string name;
		int x;
		int y;
	};
	std::vector<OrbitalLabelItem> orbitalLabels;
	if (m_ssIncludeOrbitalLabels) {
		const FrameId camTemp = capCtx->GetTempFrame();
		const matrix4x4f &projMat = capCtx->GetProjectionMatrix();
		for (const Body *b : m_game->GetSpace()->GetBodies()) {
			if (!b || b->IsDead())
				continue;
			if (!b->IsType(ObjectType::TERRAINBODY) && !b->IsType(ObjectType::STAR) && !b->IsType(ObjectType::SPACESTATION))
				continue;
			const vector3d posCam = b->GetInterpPositionRelTo(camTemp);
			if (posCam.z >= -1.0 || posCam.Length() <= b->GetClipRadius() * 1.05)
				continue;
			const vector3f sp = Graphics::ProjectToScreen(vector3f(posCam), projMat);
			const int sx = int(std::round(sp.x * float(capW)));
			const int sy = int(std::round((1.0f - sp.y) * float(capH)));
			if (sx < 16 || sx > capW - 80 || sy < 16 || sy > capH - 24)
				continue;
			bool overlap = false;
			for (const auto &existing : orbitalLabels) {
				if (std::abs(existing.x - sx) < 90 && std::abs(existing.y - sy) < 22) {
					overlap = true;
					break;
				}
			}
			if (!overlap)
				orbitalLabels.push_back({ b->GetLabel(), sx, sy });
		}
	}

	capCtx->EndFrame();

	Graphics::ScreendumpState sd;
	const bool okRead = m_renderer->ScreendumpRenderTarget(rt.get(), sd);

	m_renderer->SetRenderTarget(prevRT);
	m_renderer->SetViewport(prevVP);
	m_cameraContext->ApplyDrawTransforms(m_renderer);

	if (!okRead) {
		m_ssLastMsg = "Screenshot capture failed (readback error)";
		return;
	}

	std::string headerText, teleText;
	BuildScreenshotContext(headerText, teleText);
	const double scaleFactor = double(capH) / double(std::max(1, winH));

	if (m_ssIncludeOrbitalLabels) {
		const int orbFontPx = std::max(11, int(std::round(13.0 * scaleFactor)));
		for (const auto &item : orbitalLabels) {
			ScreenshotOverlay::DrawOrbitalLabel(sd, item.name, item.x, item.y, orbFontPx, 200, 225, 255);
		}
	}

	if (m_ssIncludeLabel && !headerText.empty()) {
		const int margin = std::max(12, int(std::round(20.0 * scaleFactor)));
		const int fontPx = std::max(16, int(std::round(24.0 * scaleFactor)));
		ScreenshotOverlay::DrawText(sd, headerText, margin, margin, fontPx, 245, 248, 255, false);
	}

	if (m_ssIncludeTelemetry && !teleText.empty()) {
		const int marginX = std::max(12, int(std::round(20.0 * scaleFactor)));
		const int fontPx = std::max(11, int(std::round(14.0 * scaleFactor)));
		const int topY = std::max(8, capH - int(std::round(28.0 * scaleFactor)));
		ScreenshotOverlay::DrawTelemetryFooter(sd, teleText, marginX, topY, fontPx);
	}

	if (m_ssIncludeLogo) {
		const int logoH = std::max(16, int(std::round(double(capH) / 5.0)));
		const int pad = std::max(12, int(std::round(double(capH) * 0.025)));
		ScreenshotOverlay::DrawLogo(sd, logoH, pad);
	}

	char buf[256];
	const time_t now = time(0);
	struct tm *_tm = localtime(&now);
	strftime(buf, sizeof(buf), "photo-%Y%m%d-%H%M%S", _tm);
	const std::string fname = fmt::format("{}-{}x{}.png", buf, capW, capH);
	write_screenshot(sd, fname.c_str());
	m_ssLastMsg = fmt::format("Saved screenshots/{} ({}x{})", fname, capW, capH);
	Sound::PlaySfx("OK", 0.3f, 0.3f, false);
}

void WorldView::DrawUIContents()
{
	if (!m_screenshotMode || !m_renderer || !m_game || !m_game->GetSpace())
		return;

	const float winW = float(std::max(1, m_renderer->GetWindowWidth()));
	const float winH = float(std::max(1, m_renderer->GetWindowHeight()));
	ImDrawList *bg = ImGui::GetBackgroundDrawList();

	std::string headerText, teleText;
	BuildScreenshotContext(headerText, teleText);

	if (m_ssIncludeOrbitalLabels && m_cameraContext) {
		const FrameId camParent = m_cameraContext->GetCameraFrame();
		if (camParent.valid()) {
			std::vector<ImVec2> usedPositions;
			for (const Body *b : m_game->GetSpace()->GetBodies()) {
				if (!b || b->IsDead())
					continue;
				if (!b->IsType(ObjectType::TERRAINBODY) && !b->IsType(ObjectType::STAR) && !b->IsType(ObjectType::SPACESTATION))
					continue;
				const vector3d relCam = (b->GetInterpPositionRelTo(camParent) - m_cameraContext->GetCameraPos()) * m_cameraContext->GetCameraOrient();
				if (relCam.z >= -1.0 || relCam.Length() <= b->GetClipRadius() * 1.05)
					continue;
				const vector3d sp = CameraSpaceToScreenSpace(relCam);
				if (sp.z > 0.0 || sp.x < 16.0 || sp.x > winW - 80.0 || sp.y < 16.0 || sp.y > winH - 24.0)
					continue;
				bool overlap = false;
				for (const ImVec2 &up : usedPositions) {
					if (std::abs(up.x - float(sp.x)) < 90.0f && std::abs(up.y - float(sp.y)) < 22.0f) {
						overlap = true;
						break;
					}
				}
				if (!overlap) {
					usedPositions.emplace_back(float(sp.x), float(sp.y));
					const ImVec2 pt(float(sp.x), float(sp.y));
					bg->AddRectFilled(ImVec2(pt.x - 2, pt.y - 2), ImVec2(pt.x + 2, pt.y + 2), IM_COL32(200, 225, 255, 235));
					bg->AddLine(ImVec2(pt.x + 4, pt.y), ImVec2(pt.x + 12, pt.y), IM_COL32(200, 225, 255, 190), 1.0f);
					bg->AddText(ImVec2(pt.x + 16, pt.y - 7), IM_COL32(0, 0, 0, 210), b->GetLabel().c_str());
					bg->AddText(ImVec2(pt.x + 15, pt.y - 8), IM_COL32(200, 225, 255, 255), b->GetLabel().c_str());
				}
			}
		}
	}

	if (m_ssIncludeLabel && !headerText.empty()) {
		bg->AddText(nullptr, 22.0f, ImVec2(21.0f, 21.0f), IM_COL32(0, 0, 0, 210), headerText.c_str());
		bg->AddText(nullptr, 22.0f, ImVec2(20.0f, 20.0f), IM_COL32(245, 248, 255, 255), headerText.c_str());
	}

	if (m_ssIncludeTelemetry && !teleText.empty()) {
		const float baseY = winH - 28.0f;
		const float iconSz = 12.0f;
		const float cell = 3.0f;
		const float gap = 1.5f;
		for (int r = 0; r < 3; ++r) {
			for (int c = 0; c < 3; ++c) {
				const float cx = 20.0f + float(c) * (cell + gap);
				const float cy = baseY + 1.0f + float(r) * (cell + gap);
				const bool accent = (r == 1 && c == 1) || (r == 2 && c == 2);
				bg->AddRectFilled(ImVec2(cx + 1.0f, cy + 1.0f), ImVec2(cx + cell + 1.0f, cy + cell + 1.0f), IM_COL32(0, 0, 0, 190));
				bg->AddRectFilled(ImVec2(cx, cy), ImVec2(cx + cell, cy + cell),
					accent ? IM_COL32(115, 215, 255, 235) : IM_COL32(215, 224, 238, 235));
			}
		}
		const float tx = 20.0f + iconSz + 8.0f;
		bg->AddText(nullptr, 14.0f, ImVec2(tx + 1.0f, baseY + 1.0f), IM_COL32(0, 0, 0, 210), teleText.c_str());
		bg->AddText(nullptr, 14.0f, ImVec2(tx, baseY), IM_COL32(215, 224, 238, 255), teleText.c_str());
	}

	if (m_ssIncludeLogo) {
		const int logoH = std::max(16, int(std::round(winH / 5.0f)));
		const int logoW = logoH;
		if (!m_ssLogoTex || std::abs(m_ssLogoTexH - logoH) > 4) {
			const std::string svgPath = FileSystem::JoinPathBelow(FileSystem::GetDataDir(), "icons/logo.svg");
			m_ssLogoTex = reinterpret_cast<void *>(PiGui::RenderSVG(m_renderer, svgPath, logoW, logoH));
			m_ssLogoTexH = logoH;
		}
		if (m_ssLogoTex) {
			const float pad = std::max(12.0f, winH * 0.025f);
			const ImVec2 p0(winW - pad - float(logoW), winH - pad - float(logoH));
			const ImVec2 p1(winW - pad, winH - pad);
			bg->AddImage(reinterpret_cast<ImTextureID>(m_ssLogoTex), p0, p1);
		}
	}

	if (m_ssHideUI)
		return;

	const float panelW = 310.0f;
	ImGui::SetNextWindowPos(ImVec2(winW - panelW - 14.0f, 14.0f), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(panelW, 0.0f), ImGuiCond_Always);
	if (ImGui::Begin("Screenshot Mode##WorldViewPhoto", nullptr, ImGuiWindowFlags_NoResize)) {
		const bool paused = m_game->IsPaused();
		if (ImGui::Button(paused ? "Resume World [P]" : "Pause World [P]", ImVec2(-1, 0))) {
			m_game->RequestTimeAccel(paused ? Game::TIMEACCEL_1X : Game::TIMEACCEL_PAUSED, true);
		}

		ImGui::Separator();
		ImGui::TextUnformatted("Camera");
		if (ImGui::RadioButton("Free Fly", !m_ssOrbitMode)) {
			if (m_ssOrbitMode) {
				m_ssOrbitMode = false;
				m_ssFreeRefOrient = m_ssCamOrient;
				m_ssFreeYaw = 0.0;
				m_ssFreePitch = 0.0;
			}
		}
		ImGui::SameLine();
		if (ImGui::RadioButton("Orbit Ship", m_ssOrbitMode)) {
			m_ssOrbitMode = true;
			if (Pi::player) {
				const vector3d rel = m_ssCamPos - Pi::player->GetInterpPosition();
				m_ssOrbitDist = std::max(4.0, rel.Length());
				m_ssOrbitYaw = std::atan2(rel.x, rel.z);
				m_ssOrbitPitch = std::asin(Clamp(rel.y / m_ssOrbitDist, -0.98, 0.98));
			}
		}

		if (m_ssOrbitMode) {
			float distF = float(m_ssOrbitDist);
			if (ImGui::SliderFloat("Orbit Dist (m)", &distF, 4.0f, 50000.0f, "%.1f", ImGuiSliderFlags_Logarithmic)) {
				m_ssOrbitDist = double(distF);
			}
		} else {
			ImGui::SliderFloat("Fly Speed (m/s)", &m_ssMoveSpeed, 0.5f, 100000.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
		}
		ImGui::SliderFloat("FOV (deg)", &m_ssFov, 25.0f, 110.0f, "%.1f");
		ImGui::SliderFloat("Roll (deg)", &m_ssRollDeg, -180.0f, 180.0f, "%.1f");

		if (ImGui::Button("Reset Roll"))
			m_ssRollDeg = 0.0f;
		ImGui::SameLine();
		if (ImGui::Button("Reset to Ship") && Pi::player) {
			const double rad = std::max(Pi::player->GetClipRadius(), 8.0);
			const matrix3x3d shipOrient = Pi::player->GetInterpOrient();
			const vector3d shipPos = Pi::player->GetInterpPosition();
			m_ssCamPos = shipPos + shipOrient * vector3d(0.0, rad * 0.45, rad * 2.5);
			const vector3d lookDir = (shipPos - m_ssCamPos).NormalizedSafe();
			const vector3d right = lookDir.Cross(shipOrient.VectorY()).NormalizedSafe();
			const vector3d up = right.Cross(lookDir).NormalizedSafe();
			m_ssCamOrient = matrix3x3d::FromVectors(right, up, -lookDir);
			m_ssFreeRefOrient = m_ssCamOrient;
			m_ssFreeYaw = 0.0;
			m_ssFreePitch = 0.0;
			m_ssRollDeg = 0.0f;
		}

		ImGui::Separator();
		ImGui::TextUnformatted("Output Resolution");
		ImGui::RadioButton("Scale", &m_ssResMode, 0);
		ImGui::SameLine();
		ImGui::RadioButton("Preset", &m_ssResMode, 1);

		const int maxTex = std::max(2048, m_renderer->GetMaxTextureSize());
		int reqW = int(winW), reqH = int(winH);
		if (m_ssResMode == 0) {
			ImGui::RadioButton("1x", &m_ssScaleIndex, 0);
			ImGui::SameLine();
			ImGui::RadioButton("2x", &m_ssScaleIndex, 1);
			ImGui::SameLine();
			ImGui::RadioButton("4x", &m_ssScaleIndex, 2);
			const int scales[3] = { 1, 2, 4 };
			reqW = int(winW) * scales[Clamp(m_ssScaleIndex, 0, 2)];
			reqH = int(winH) * scales[Clamp(m_ssScaleIndex, 0, 2)];
		} else {
			ImGui::RadioButton("1080p", &m_ssPresetIndex, 0);
			ImGui::SameLine();
			ImGui::RadioButton("1440p", &m_ssPresetIndex, 1);
			ImGui::SameLine();
			ImGui::RadioButton("4K", &m_ssPresetIndex, 2);
			ImGui::SameLine();
			ImGui::RadioButton("8K", &m_ssPresetIndex, 3);
			const int pw[4] = { 1920, 2560, 3840, 7680 };
			const int ph[4] = { 1080, 1440, 2160, 4320 };
			reqW = pw[Clamp(m_ssPresetIndex, 0, 3)];
			reqH = ph[Clamp(m_ssPresetIndex, 0, 3)];
		}
		int outW = reqW, outH = reqH;
		ScreenshotOverlay::ClampCaptureDimensions(reqW, reqH, maxTex, outW, outH);
		ImGui::TextDisabled("Output: %dx%d", outW, outH);

		ImGui::Separator();
		ImGui::TextUnformatted("Text Overlays");
		ImGui::Checkbox("Body & System Header", &m_ssIncludeLabel);
		ImGui::Checkbox("Telemetry Footer", &m_ssIncludeTelemetry);
		ImGui::Checkbox("Orbital Body Labels", &m_ssIncludeOrbitalLabels);
		ImGui::Checkbox("Game Logo", &m_ssIncludeLogo);

		ImGui::Separator();
		if (ImGui::Button("Capture Screenshot [Enter]", ImVec2(-1, 0))) {
			m_ssPendingCapture = true;
		}
		if (ImGui::Button("Hide UI [H]")) {
			m_ssHideUI = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("Exit [F10 / Esc]")) {
			SetScreenshotMode(false);
		}
		if (!m_ssLastMsg.empty()) {
			ImGui::TextWrapped("%s", m_ssLastMsg.c_str());
		}
		ImGui::Separator();
		ImGui::TextDisabled("WASD/Space/C: Move  |  Q/E: Roll\nRMB/LMB Drag: Look  |  Wheel: Speed/Dist");
	}
	ImGui::End();
}
