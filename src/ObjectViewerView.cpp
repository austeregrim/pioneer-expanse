// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "ObjectViewerView.h"
#include "Background.h"
#include "BeltClusterBody.h"
#include "DateTime.h"
#include "FileSystem.h"
#include "Frame.h"
#include "Game.h"
#include "GameConfig.h"
#include "gameconsts.h"
#include "GeoSphere.h"
#include "Pi.h"
#include "Planet.h"
#include "Player.h"
#include "PngWriter.h"
#include "ScreenshotOverlay.h"
#include "SectorView.h"
#include "Space.h"
#include "SpaceStation.h"
#include "Star.h"
#include "SystemView.h"
#include "WorldView.h"

#include "buildopts.h"
#include "galaxy/Galaxy.h"
#include "galaxy/RingStyle.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "graphics/Drawables.h"
#include "graphics/Frustum.h"
#include "graphics/Graphics.h"
#include "graphics/Light.h"
#include "graphics/Material.h"
#include "graphics/RenderState.h"
#include "graphics/RenderTarget.h"
#include "graphics/Renderer.h"
#include "graphics/TextureBuilder.h"
#include "graphics/VertexArray.h"
#include "imgui/imgui.h"
#include "pigui/LuaPiGui.h"
#include "planet/AsteroidBeltField.h"
#include "planet/WeatherSystem.h"
#include "profiler/Profiler.h"
#include "utils.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <limits>
#include <vector>

#if WITH_OBJECTVIEWER

namespace {
	static bool s_planetInspectorEnabled = false;
	static bool s_hasPreviewTime = false;
	static double s_previewTime = 0.0;

	static bool IsInspectableBody(const Body *b)
	{
		return b && (b->IsType(ObjectType::TERRAINBODY) || b->IsType(ObjectType::STAR) || b->IsType(ObjectType::BELTCLUSTER));
	}

	static bool IsInspectableSystemBody(const SystemBody *sb)
	{
		if (!sb)
			return false;
		const SystemBody::BodySuperType st = sb->GetSuperType();
		return st == SystemBody::SUPERTYPE_ROCKY_PLANET ||
			st == SystemBody::SUPERTYPE_GAS_GIANT ||
			st == SystemBody::SUPERTYPE_STAR;
	}

	static SystemBody *PickDefaultSystemBody(const StarSystem *sys)
	{
		if (!sys)
			return nullptr;
		SystemBody *fallbackStar = nullptr;
		for (const RefCountedPtr<SystemBody> &sb : sys->GetBodies()) {
			if (!sb || !IsInspectableSystemBody(sb.Get()))
				continue;
			if (sb->GetSuperType() != SystemBody::SUPERTYPE_STAR)
				return sb.Get();
			if (!fallbackStar)
				fallbackStar = sb.Get();
		}
		return fallbackStar;
	}

	struct PreviewTimeScope {
		bool active = false;
		Graphics::Renderer *renderer = nullptr;
		float prevShaderTime = 0.0f;
		std::vector<Frame::CelestialSnapshot> frameSnap;

		PreviewTimeScope(bool useCustom, double customTime, Graphics::Renderer *r) :
			renderer(r)
		{
			if (!useCustom)
				return;
			active = true;
			Frame::SaveCelestialFrameState(frameSnap);
			Frame::ApplyCelestialTimeForPreview(customTime);
			s_hasPreviewTime = true;
			s_previewTime = customTime;
			if (renderer) {
				prevShaderTime = renderer->GetShaderTime();
				renderer->SetShaderTime(float(std::fmod(std::max(0.0, customTime), 10000.0)));
			}
		}

		~PreviewTimeScope()
		{
			if (!active)
				return;
			Frame::RestoreCelestialFrameState(frameSnap);
			s_hasPreviewTime = false;
			if (renderer) {
				renderer->SetShaderTime(prevShaderTime);
			}
		}
	};

	static double GetOrbitRefRadius(const Body *body, const SystemBody *sbody)
	{
		if (sbody && sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR)
			return std::max(sbody->GetRadius(), 100.0);
		if (body && body->IsType(ObjectType::BELTCLUSTER))
			return std::max(static_cast<const BeltClusterBody *>(body)->GetAnchorRadiusM(), 100.0);
		return body ? std::max(body->GetClipRadius(), 100.0) : 6371000.0;
	}

	static float GetOrbitMinDist(const Body *body, const SystemBody *sbody)
	{
		const double refRad = GetOrbitRefRadius(body, sbody);
		if (sbody && sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR)
			return float(std::max(10.0, refRad * (sbody->IsBlackHole() ? 2.2 : 1.20)));
		if (body && body->IsType(ObjectType::BELTCLUSTER))
			return float(std::max(10.0, refRad * 1.15));
		return float(std::max(10.0, refRad * 1.0005));
	}

	static float GetDefaultOrbitDist(const Body *body, const SystemBody *sbody)
	{
		const double refRad = GetOrbitRefRadius(body, sbody);
		if (sbody && sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR)
			return float(refRad * (sbody->IsBlackHole() ? 8.5 : 3.0));
		if (body && body->IsType(ObjectType::BELTCLUSTER))
			return float(refRad * 3.0);
		return float(refRad * 2.2);
	}

	static vector3d GetRemoteBodyWorldPos(const SystemBody *sb, double time)
	{
		vector3d pos(0.0);
		for (const SystemBody *cur = sb; cur != nullptr; cur = cur->GetParent()) {
			if (!cur->GetParent())
				continue;
			const Orbit &orb = cur->GetOrbit();
			if (orb.GetSemiMajorAxis() > 0.0 && orb.GetEccentricity() >= 0.0 && orb.GetEccentricity() < 1.0) {
				pos += orb.OrbitalPosAtTime(time);
			}
		}
		return pos;
	}

	static matrix3x3d GetRemoteBodyWorldOrient(const SystemBody *sb, double time)
	{
		if (!sb)
			return matrix3x3d::Identity;
		const SystemBody::BodySuperType st = sb->GetSuperType();
		if (st != SystemBody::SUPERTYPE_ROCKY_PLANET && st != SystemBody::SUPERTYPE_GAS_GIANT)
			return matrix3x3d::Identity;

		matrix3x3d rot = matrix3x3d::RotateX(sb->GetAxialTilt());
		if (sb->HasRotationPhase())
			rot = rot * matrix3x3d::RotateY(sb->GetRotationPhaseAtStart());
		if (sb->GetRotationPeriod() > 0.0) {
			const double ang = std::fmod((2.0 * M_PI / sb->GetRotationPeriod()) * time, 2.0 * M_PI);
			if (!is_zero_exact(ang))
				rot = rot * matrix3x3d::RotateY(-ang);
		}
		return rot;
	}

	static double GetRemoteBodyClipRadius(const SystemBody *sb, const Body *inst)
	{
		if (inst)
			return inst->GetClipRadius();
		if (!sb)
			return 100.0;
		if (sb->GetSuperType() == SystemBody::SUPERTYPE_STAR) {
			const double wf = (sb->GetType() < SystemBody::TYPE_STAR_S_BH && sb->GetType() > SystemBody::TYPE_STAR_O_HYPER_GIANT) ? 100.0 : 1.0;
			return sb->GetRadius() * 8.0 * wf;
		}
		if (sb->HasRings())
			return sb->GetRadius() * sb->GetRings().maxRadius.ToDouble();
		return std::max(sb->GetRadius() + sb->GetAtmRadius(), sb->GetRadius() * 1.05);
	}
} // namespace

bool ObjectViewerView::IsInspectorEnabled()
{
	return s_planetInspectorEnabled;
}

void ObjectViewerView::SetInspectorEnabled(bool enabled)
{
	s_planetInspectorEnabled = enabled;
}

bool ObjectViewerView::HasPreviewTime()
{
	return s_hasPreviewTime;
}

double ObjectViewerView::GetPreviewTime()
{
	return s_previewTime;
}

ObjectViewerView::ObjectViewerView() :
	View("ObjectViewerView"),
	m_remoteTargetBody(nullptr),
	m_targetBody(nullptr),
	m_systemBody(nullptr),
	m_isTerrainBody(false),
	m_userSelectedBody(false),
	m_explicitTargetOnSwitch(false),
	m_returnView(nullptr),
	viewingDist(1000.0f),
	m_camRot(matrix4x4d::Identity),
	m_surfaceMode(false),
	m_showAxes(false),
	m_overrideSun(false),
	m_latDeg(0.0),
	m_lonDeg(0.0),
	m_altitudeM(2000.0),
	m_headingDeg(0.0f),
	m_pitchDeg(5.0f),
	m_rollDeg(0.0f),
	m_sunElevDeg(20.0f),
	m_sunAzimDeg(45.0f),
	m_lastBgIntensity(1.0f),
	m_ignoreEscFirstFrame(false),
	m_useCustomTime(false),
	m_customTime(0.0),
	m_screenshotScaleIndex(1),
	m_pendingCaptureScale(0),
	m_ssIncludeLabel(true),
	m_ssIncludeTelemetry(true),
	m_ssIncludeLogo(false)
{
	float znear;
	float zfar;
	Pi::renderer->GetNearFarRange(znear, zfar);

	const float fovY = Pi::config->Float("FOVVertical");
	m_cameraContext.Reset(new CameraContext(Pi::renderer->GetWindowWidth(), Pi::renderer->GetWindowHeight(), fovY, znear, zfar));
	m_camera.reset(new Camera(m_cameraContext, Pi::renderer));

	if (Pi::player) {
		m_cameraContext->SetCameraFrame(Pi::player->GetFrame());
		m_cameraContext->SetCameraPosition(Pi::player->GetInterpPosition() + vector3d(0, 0, viewingDist));
	}
	m_cameraContext->SetCameraOrient(matrix3x3d::Identity);
}

ObjectViewerView::~ObjectViewerView()
{
	ClearRemoteTarget();
}

void ObjectViewerView::ClearRemoteTarget()
{
	m_remoteTargetBody = nullptr;
	m_remoteBodies.clear();
	m_remoteBeltClusters.clear();
	m_remoteBeltField.reset();
	m_remoteBackground.reset();
	m_remoteSystem.Reset();
}

void ObjectViewerView::EnsureRemoteSystemInitialized(RefCountedPtr<StarSystem> system)
{
	if (m_remoteSystem.Get() == system.Get())
		return;

	m_remoteTargetBody = nullptr;
	m_remoteBodies.clear();
	m_remoteBeltClusters.clear();
	m_remoteBeltField.reset();
	m_remoteBackground.reset();
	m_remoteSystem = system;
	if (Pi::renderer && Pi::game && Pi::game->GetGalaxy()) {
		const SystemPath &path = m_remoteSystem->GetPath();
		Uint32 _init[5] = { path.systemIndex, Uint32(path.sectorX), Uint32(path.sectorY), Uint32(path.sectorZ), UNIVERSE_SEED };
		Random rand(_init, 5);
		m_remoteBackground.reset(new Background::Container(Pi::renderer, rand));
		m_remoteBackground->PrepareProceduralSkybox(&path, Pi::game->GetGalaxy());
		m_remoteBackground->GetStarfield()->Fill(rand, &path, Pi::game->GetGalaxy());
	}
}

Body *ObjectViewerView::GetOrCreateRemoteBody(SystemBody *sbody)
{
	if (!sbody)
		return nullptr;
	auto it = m_remoteBodies.find(sbody);
	if (it != m_remoteBodies.end())
		return it->second.get();

	Body *b = (sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR)
		? static_cast<Body *>(new Star(sbody))
		: static_cast<Body *>(new Planet(sbody));
	b->SetLabel(sbody->GetName());
	m_remoteBodies.emplace(sbody, std::unique_ptr<Body>(b));
	return b;
}

BeltClusterBody *ObjectViewerView::GetOrCreateRemoteBeltCluster(const AsteroidBelt &belt, const BeltCluster &cl)
{
	const uint64_t key = (uint64_t(belt.id) << 32) | uint64_t(cl.id);
	auto it = m_remoteBeltClusters.find(key);
	if (it != m_remoteBeltClusters.end())
		return it->second.get();

	auto cb = std::make_unique<BeltClusterBody>(belt, cl);
	BeltClusterBody *ptr = cb.get();
	m_remoteBeltClusters.emplace(key, std::move(cb));
	return ptr;
}

void ObjectViewerView::SetTargetBody(Body *body)
{
	ClearRemoteTarget();
	m_targetBody = body;
	m_userSelectedBody = (body != nullptr);
	m_explicitTargetOnSwitch = (body != nullptr);
	m_isTerrainBody = false;
	m_systemBody = nullptr;
	if (body) {
		ReloadState();
		viewingDist = GetDefaultOrbitDist(body, m_systemBody);
		m_altitudeM = 2000.0;
	}
}

void ObjectViewerView::SetTargetSystemBody(RefCountedPtr<StarSystem> system, SystemBody *sbody)
{
	if (!system || !sbody || !IsInspectableSystemBody(sbody))
		return;

	if (Pi::game && Pi::game->GetSpace() && Pi::game->GetSpace()->GetStarSystem()) {
		if (system->GetPath().IsSameSystem(Pi::game->GetSpace()->GetStarSystem()->GetPath())) {
			Body *live = Pi::game->GetSpace()->FindBodyForPath(&sbody->GetPath());
			if (live && IsInspectableBody(live)) {
				SetTargetBody(live);
				return;
			}
		}
	}

	EnsureRemoteSystemInitialized(system);

	Body *b = GetOrCreateRemoteBody(sbody);
	m_remoteTargetBody = b;
	m_targetBody = b;
	m_systemBody = sbody;
	m_isTerrainBody = true;
	m_userSelectedBody = true;
	m_explicitTargetOnSwitch = true;

	viewingDist = GetDefaultOrbitDist(b, sbody);
	m_altitudeM = 2000.0;
}

void ObjectViewerView::SetTargetRemoteBeltCluster(RefCountedPtr<StarSystem> system, uint32_t beltId, uint32_t clusterId)
{
	if (!system)
		return;

	const AsteroidBelt *foundBelt = nullptr;
	const BeltCluster *foundCluster = nullptr;
	for (const AsteroidBelt &belt : system->GetAsteroidBelts()) {
		if (belt.id != beltId)
			continue;
		for (const BeltCluster &cl : belt.clusters) {
			if (cl.id == clusterId) {
				foundBelt = &belt;
				foundCluster = &cl;
				break;
			}
		}
		if (foundCluster)
			break;
	}
	if (!foundBelt || !foundCluster)
		return;

	EnsureRemoteSystemInitialized(system);

	BeltClusterBody *cb = GetOrCreateRemoteBeltCluster(*foundBelt, *foundCluster);
	m_remoteTargetBody = cb;
	m_targetBody = cb;
	m_systemBody = nullptr;
	m_isTerrainBody = false;
	m_userSelectedBody = true;
	m_explicitTargetOnSwitch = true;

	viewingDist = GetDefaultOrbitDist(cb, nullptr);
	m_altitudeM = 2000.0;
}

void ObjectViewerView::SyncWithMapSelection()
{
	if (!Pi::game || !Pi::game->GetSpace() || !Pi::game->GetGalaxy())
		return;

	SystemPath curPath;
	if (const StarSystem *curSys = Pi::game->GetSpace()->GetStarSystem().Get())
		curPath = curSys->GetPath();

	SystemPath selPath;
	SystemView *sv = Pi::game->GetSystemView();
	SectorView *secView = Pi::game->GetSectorView();
	if (m_returnView == secView && secView) {
		selPath = secView->GetSelected();
	} else if (m_returnView == sv && sv && sv->GetMap() && sv->GetMap()->GetCurrentSystem()) {
		selPath = sv->GetMap()->GetCurrentSystem()->GetPath();
	} else if (secView) {
		selPath = secView->GetSelected();
	}

	if (selPath.HasValidSystem()) {
		const SystemPath selSysPath = selPath.SystemOnly();
		if (!curPath.HasValidSystem() || !selSysPath.IsSameSystem(curPath)) {
			RefCountedPtr<StarSystem> remoteSys = Pi::game->GetGalaxy()->GetStarSystem(selSysPath);
			if (remoteSys) {
				SystemBody *targetSb = nullptr;
				if (sv && sv->GetMap() && sv->GetMap()->GetCurrentSystem() &&
					sv->GetMap()->GetCurrentSystem()->GetPath().IsSameSystem(selSysPath)) {
					const Projectable *proj = sv->GetMap()->GetSelectedObject();
					if (proj && proj->type == Projectable::OBJECT && proj->base == Projectable::SYSTEMBODY &&
						IsInspectableSystemBody(proj->ref.sbody)) {
						const SystemPath targetPath = proj->ref.sbody->GetPath();
						for (const RefCountedPtr<SystemBody> &sb : remoteSys->GetBodies()) {
							if (sb && sb->GetPath() == targetPath) {
								targetSb = sb.Get();
								break;
							}
						}
					}
				}
				if (!targetSb)
					targetSb = PickDefaultSystemBody(remoteSys.Get());
				if (targetSb) {
					SetTargetSystemBody(remoteSys, targetSb);
					m_explicitTargetOnSwitch = false;
					return;
				}
			}
		}
	}

	if (IsRemoteMode()) {
		ClearRemoteTarget();
		m_targetBody = nullptr;
		m_systemBody = nullptr;
		m_isTerrainBody = false;
		m_userSelectedBody = false;
	}

	if (m_returnView == sv && sv && sv->GetMap() && sv->GetMap()->GetCurrentSystem() &&
		curPath.IsSystemPath() && sv->GetMap()->GetCurrentSystem()->GetPath().IsSameSystem(curPath)) {
		const Projectable *proj = sv->GetMap()->GetSelectedObject();
		if (proj && proj->type == Projectable::OBJECT && proj->base == Projectable::BODY &&
			IsInspectableBody(proj->ref.body)) {
			SetTargetBody(const_cast<Body *>(proj->ref.body));
			m_explicitTargetOnSwitch = false;
		}
	}
}

void ObjectViewerView::ReturnToPreviousView()
{
	if (!Pi::game)
		return;

	View *target = static_cast<View *>(Pi::game->GetWorldView());
	if (m_returnView && (m_returnView == Pi::game->GetWorldView() ||
							m_returnView == Pi::game->GetSystemView() ||
							m_returnView == Pi::game->GetSectorView() ||
							m_returnView == Pi::game->GetInfoView() ||
							m_returnView == Pi::game->GetSpaceStationView())) {
		target = m_returnView;
	}
	Pi::SetView(target);
}

void ObjectViewerView::ValidateTargetBody()
{
	if (!Pi::game || !Pi::game->GetSpace()) {
		ClearRemoteTarget();
		m_targetBody = nullptr;
		m_systemBody = nullptr;
		m_isTerrainBody = false;
		return;
	}

	if (IsRemoteMode()) {
		m_targetBody = m_remoteTargetBody;
		return;
	}

	bool found = false;
	if (m_targetBody) {
		for (Body *b : Pi::game->GetSpace()->GetBodies()) {
			if (b == m_targetBody) {
				found = true;
				break;
			}
		}
	}

	if (!found) {
		m_targetBody = nullptr;
		m_systemBody = nullptr;
		m_isTerrainBody = false;
		m_userSelectedBody = false;
	}

	if (!m_userSelectedBody) {
		Body *nav = Pi::player ? Pi::player->GetNavTarget() : nullptr;
		if (IsInspectableBody(nav) && nav != m_targetBody) {
			m_targetBody = nav;
			m_isTerrainBody = false;
			m_systemBody = nullptr;
			ReloadState();
			viewingDist = GetDefaultOrbitDist(nav, m_systemBody);
		}
	}

	if (!m_targetBody) {
		for (Body *b : Pi::game->GetSpace()->GetBodies()) {
			if (IsInspectableBody(b)) {
				m_targetBody = b;
				m_isTerrainBody = false;
				m_systemBody = nullptr;
				ReloadState();
				viewingDist = GetDefaultOrbitDist(b, m_systemBody);
				break;
			}
		}
	}
}

void ObjectViewerView::Draw3D()
{
	PROFILE_SCOPED()
	m_renderer->ClearScreen();

	ValidateTargetBody();
	if (!m_targetBody || !Pi::game || !Pi::game->GetSpace())
		return;

	const int winW = std::max(1, m_renderer->GetWindowWidth());
	const int winH = std::max(1, m_renderer->GetWindowHeight());
	const float fovY = Pi::config ? Pi::config->Float("FOVVertical") : 65.0f;
	if (!m_cameraContext || !m_camera ||
		int(m_cameraContext->GetWidth()) != winW ||
		int(m_cameraContext->GetHeight()) != winH ||
		std::abs(m_cameraContext->GetFovAng() - fovY) > 0.01f) {
		float znear = 0.0f;
		float zfar = 0.0f;
		m_renderer->GetNearFarRange(znear, zfar);
		m_cameraContext.Reset(new CameraContext(float(winW), float(winH), fovY, znear, zfar));
		m_camera.reset(new Camera(m_cameraContext, m_renderer));
	}

	const double bodyRad = GetOrbitRefRadius(m_targetBody, m_systemBody);
	const bool shiftHeld = Pi::input->KeyState(SDLK_LSHIFT) || Pi::input->KeyState(SDLK_RSHIFT);

	// Handle RMB look/orbit drag when not interacting with ImGui
	if (!ImGui::GetIO().WantCaptureMouse && Pi::input->MouseButtonState(SDL_BUTTON_RIGHT)) {
		int m[2];
		Pi::input->GetMouseMotion(m);
		const float sens = shiftHeld ? 0.03f : 0.14f;
		if (m_surfaceMode) {
			m_headingDeg = std::fmod(m_headingDeg + sens * float(m[0]) + 360.0f, 360.0f);
			m_pitchDeg = Clamp(m_pitchDeg - sens * float(m[1]), -89.0f, 89.0f);
		} else {
			const double orbSens = shiftHeld ? 0.0004 : 0.002;
			m_camRot = matrix4x4d::RotateXMatrix(-orbSens * m[1]) *
				matrix4x4d::RotateYMatrix(-orbSens * m[0]) * m_camRot;
		}
	}

	// Non-destructively apply custom time/date for full-system celestial rendering & cloud/weather time
	PreviewTimeScope previewScope(m_useCustomTime, m_customTime, m_renderer);

	vector3d camPosBody(0.0, 0.0, double(viewingDist));
	matrix3x3d camOrient = matrix3x3d::Identity;
	matrix3x3d bodyToCam = matrix3x3d::Identity;
	vector3d viewCoords(0.0, 0.0, -double(viewingDist));
	matrix4x4d viewTransform = m_camRot;
	vector3d localUpBody(0.0, 1.0, 0.0);
	double camDistFromCenter = double(viewingDist);

	if (m_surfaceMode) {
		const double latR = DEG2RAD(m_latDeg);
		const double lonR = DEG2RAD(m_lonDeg);
		localUpBody = vector3d(
			std::cos(latR) * std::cos(lonR),
			std::sin(latR),
			std::cos(latR) * std::sin(lonR)).Normalized();

		vector3d eastBody, northBody, enuUp;
		WeatherSystem::BuildLocalENU(localUpBody, eastBody, northBody, enuUp);

		double surfRadM = bodyRad;
		if (m_targetBody->IsType(ObjectType::TERRAINBODY)) {
			surfRadM = static_cast<TerrainBody *>(m_targetBody)->GetTerrainHeight(localUpBody);
		}
		camDistFromCenter = surfRadM + std::max(2.0, m_altitudeM);
		camPosBody = localUpBody * camDistFromCenter;

		const double headingR = DEG2RAD(double(m_headingDeg));
		const double pitchR = DEG2RAD(double(m_pitchDeg));
		const double rollR = DEG2RAD(double(m_rollDeg));
		const vector3d horizDir = (northBody * std::cos(headingR) + eastBody * std::sin(headingR)).Normalized();
		const vector3d forward = (horizDir * std::cos(pitchR) + localUpBody * std::sin(pitchR)).Normalized();
		const vector3d right0 = forward.Cross(localUpBody).NormalizedSafe();
		const vector3d up0 = right0.Cross(forward).NormalizedSafe();
		const vector3d right = (right0 * std::cos(rollR) - up0 * std::sin(rollR)).NormalizedSafe();
		const vector3d upCam = (right0 * std::sin(rollR) + up0 * std::cos(rollR)).NormalizedSafe();

		// Camera orient columns in body space: (+X = right, +Y = upCam, +Z = -forward)
		camOrient = matrix3x3d::FromVectors(right, upCam, -forward);
		bodyToCam = camOrient.Transpose();
		viewTransform = matrix4x4d(bodyToCam);
		viewCoords = bodyToCam * (-camPosBody);
	} else {
		viewTransform = matrix4x4d::RotateZMatrix(-DEG2RAD(double(m_rollDeg))) * m_camRot;
		const matrix3x3d rot3 = viewTransform.GetOrient();
		bodyToCam = rot3;
		camOrient = rot3.Transpose();
		camPosBody = camOrient * vector3d(0.0, 0.0, double(viewingDist));
		localUpBody = camPosBody.NormalizedSafe();
		camDistFromCenter = double(viewingDist);
		viewCoords = vector3d(0.0, 0.0, -double(viewingDist));
	}

	FrameId targetFrameId = m_targetBody->GetFrame();
	if (!IsRemoteMode()) {
		if (!targetFrameId.valid() && Pi::player)
			targetFrameId = Pi::player->GetFrame();
		if (!targetFrameId.valid())
			targetFrameId = Pi::game->GetSpace()->GetRootFrame();
	}

	const double activeTime = m_useCustomTime ? m_customTime : (Pi::game ? Pi::game->GetTime() : 0.0);
	vector3d targetWorldPos(0.0);
	matrix3x3d targetWorldOrient = matrix3x3d::Identity;
	vector3d camWorldPos(0.0);
	matrix3x3d camWorldOrient = matrix3x3d::Identity;
	matrix3x3d worldToCam = matrix3x3d::Identity;
	if (IsRemoteMode()) {
		if (m_targetBody && m_targetBody->IsType(ObjectType::BELTCLUSTER)) {
			const BeltClusterBody *cb = static_cast<const BeltClusterBody *>(m_targetBody);
			for (const AsteroidBelt &belt : m_remoteSystem->GetAsteroidBelts()) {
				if (belt.id != cb->GetBeltId())
					continue;
				for (const BeltCluster &cl : belt.clusters) {
					if (cl.id != cb->GetClusterId())
						continue;
					const SystemBody *hostSb = belt.parentStarPath.IsBodyPath()
						? m_remoteSystem->GetBodyByPath(belt.parentStarPath)
						: m_remoteSystem->GetRootBody().Get();
					const vector3d hostWorldPos = GetRemoteBodyWorldPos(hostSb, activeTime);
					const double hostMassKg = AsteroidBelt::ResolveHostMassKg(m_remoteSystem.Get(), belt);
					targetWorldPos = hostWorldPos + belt.GetClusterPosInHostFrame(cl, activeTime, hostMassKg);
					break;
				}
				break;
			}
			targetWorldOrient = matrix3x3d::Identity;
		} else {
			targetWorldPos = GetRemoteBodyWorldPos(m_systemBody, activeTime);
			targetWorldOrient = GetRemoteBodyWorldOrient(m_systemBody, activeTime);
		}
		camWorldPos = targetWorldPos + targetWorldOrient * camPosBody;
		camWorldOrient = targetWorldOrient * camOrient;
		worldToCam = camWorldOrient.Transpose();
	}

	// Compute override directional sun light in camera space if enabled
	vector3d sunDirCam(0.57735, 0.57735, 0.57735);
	Color sunColor = Color::WHITE;
	if (m_overrideSun) {
		const double elevR = DEG2RAD(double(m_sunElevDeg));
		const double azimR = DEG2RAD(double(m_sunAzimDeg));
		vector3d sunDirBody;
		if (m_surfaceMode) {
			vector3d eastBody, northBody, enuUp;
			WeatherSystem::BuildLocalENU(localUpBody, eastBody, northBody, enuUp);
			sunDirBody =
				(eastBody * std::sin(azimR) + northBody * std::cos(azimR)) * std::cos(elevR) +
				localUpBody * std::sin(elevR);
		} else {
			sunDirBody = vector3d(
				std::cos(elevR) * std::cos(azimR),
				std::sin(elevR),
				std::cos(elevR) * std::sin(azimR)).Normalized();
		}
		sunDirCam = (bodyToCam * sunDirBody).NormalizedSafe();
	} else if (IsRemoteMode()) {
		sunDirCam = vector3d(0.57735, 0.45, 0.68).Normalized();
		double bestDistSq = std::numeric_limits<double>::max();
		for (const RefCountedPtr<SystemBody> &sbRef : m_remoteSystem->GetBodies()) {
			const SystemBody *sb = sbRef.Get();
			if (!sb || sb->GetSuperType() != SystemBody::SUPERTYPE_STAR)
				continue;
			const vector3d starWorldPos = GetRemoteBodyWorldPos(sb, activeTime);
			const vector3d rel = starWorldPos - camWorldPos;
			const double dSq = rel.LengthSqr();
			if (dSq > 1e-6 && dSq < bestDistSq) {
				bestDistSq = dSq;
				sunDirCam = (worldToCam * rel).NormalizedSafe();
				sunColor = sb->GetStarColor();
			}
		}
	}

	float remoteBgIntensity = 1.0f;
	if (IsRemoteMode() && m_systemBody && m_systemBody->HasAtmosphere() && m_systemBody->GetAtmRadius() > 1.0) {
		const double alt = std::max(0.0, camDistFromCenter - m_systemBody->GetRadius());
		if (alt < m_systemBody->GetAtmRadius()) {
			const double pAtm = m_systemBody->GetAtmPressure(alt);
			const double dAtm = m_systemBody->GetAtmDensity(alt, pAtm);
			const double relDen = Clamp(dAtm / std::max(0.05, m_systemBody->GetAtmSurfaceDensity()), 0.0, 1.0);
			const vector3d sunDirBody = (bodyToCam.Transpose() * sunDirCam).NormalizedSafe();
			const double daySide = Clamp(localUpBody.Dot(sunDirBody) * 0.5 + 0.5, 0.0, 1.0);
			remoteBgIntensity = float(Clamp(1.0 - relDen * (0.35 + 0.55 * daySide), 0.08, 1.0));
		}
	}

	auto renderRemoteScene = [&](int rtW, int rtH) {
		float znear = 0.0f, zfar = 0.0f;
		m_renderer->GetNearFarRange(znear, zfar);
		Graphics::SetFov(fovY);
		m_renderer->SetProjection(matrix4x4f::InfinitePerspectiveMatrix(DEG2RAD(fovY), float(rtW) / float(std::max(1, rtH)), znear));
		m_renderer->SetTransform(matrix4x4f::Identity);
		m_renderer->ClearScreen();

		Background::Container *remoteBg = m_remoteBackground ? m_remoteBackground.get() : Pi::game->GetSpace()->GetBackground();
		if (remoteBg) {
			remoteBg->SetIntensity(remoteBgIntensity);
			remoteBg->Draw(matrix4x4d(worldToCam));
			m_renderer->ClearDepthBuffer();
		}

		if (m_overrideSun) {
			const Graphics::Light light(Graphics::Light::LIGHT_DIRECTIONAL, vector3f(sunDirCam) * 1.49598e11f, Color::WHITE, Color::WHITE);
			m_renderer->SetLights(1, &light);
			const float int1 = 1.0f;
			m_renderer->SetLightIntensity(1, &int1);
		} else {
			std::vector<Graphics::Light> lights;
			lights.reserve(4);
			for (const RefCountedPtr<SystemBody> &sbRef : m_remoteSystem->GetBodies()) {
				if (lights.size() >= 4)
					break;
				const SystemBody *sb = sbRef.Get();
				if (!sb || sb->GetSuperType() != SystemBody::SUPERTYPE_STAR)
					continue;
				const vector3d lpos = worldToCam * (GetRemoteBodyWorldPos(sb, activeTime) - camWorldPos);
				const Color &col = sb->GetStarColor();
				const Color lightCol(col[0], col[1], col[2], 0);
				lights.emplace_back(Graphics::Light::LIGHT_DIRECTIONAL, vector3f(lpos.x, lpos.y, lpos.z), lightCol, lightCol);
			}
			if (lights.empty()) {
				lights.emplace_back(Graphics::Light::LIGHT_DIRECTIONAL, vector3f(sunDirCam) * 1.49598e11f, sunColor, sunColor);
			}
			m_renderer->SetLights(lights.size(), lights.data());
			std::vector<float> intensities(lights.size(), 1.0f);
			m_renderer->SetLightIntensity(intensities.size(), intensities.data());
		}
		m_renderer->SetSpotLights(0, nullptr);

		struct RemoteRenderEntry {
			SystemBody *sbody;
			vector3d viewCoords;
			matrix4x4d viewTransform;
			double camDist;
			double clipRad;
		};

		const Graphics::Frustum frustum(float(rtW), float(rtH), DEG2RAD(fovY), znear, zfar);
		std::vector<RemoteRenderEntry> entries;
		entries.reserve(m_remoteSystem->GetNumBodies());

		for (const RefCountedPtr<SystemBody> &sbRef : m_remoteSystem->GetBodies()) {
			SystemBody *sb = sbRef.Get();
			if (!sb || !IsInspectableSystemBody(sb))
				continue;

			const vector3d bodyWorldPos = GetRemoteBodyWorldPos(sb, activeTime);
			const matrix3x3d bodyWorldOrient = GetRemoteBodyWorldOrient(sb, activeTime);
			const vector3d bodyViewCoords = worldToCam * (bodyWorldPos - camWorldPos);
			const matrix4x4d bodyViewTransform = matrix4x4d(worldToCam * bodyWorldOrient);
			const double camDist = bodyViewCoords.Length();

			auto cachedIt = m_remoteBodies.find(sb);
			const Body *existingBody = (cachedIt != m_remoteBodies.end()) ? cachedIt->second.get() : nullptr;
			const double rad = GetRemoteBodyClipRadius(sb, existingBody);

			if (sb != m_systemBody) {
				if (sb->GetSuperType() == SystemBody::SUPERTYPE_STAR) {
					if (bodyViewCoords.z > rad)
						continue;
				} else if (!frustum.TestSphereInfinite(bodyViewCoords, rad)) {
					continue;
				}
			}

			entries.push_back({ sb, bodyViewCoords, bodyViewTransform, camDist, rad });
		}

		std::sort(entries.begin(), entries.end(), [](const RemoteRenderEntry &a, const RemoteRenderEntry &b) {
			return a.camDist > b.camDist;
		});

		if (!m_remoteBillboardMaterial) {
			Graphics::MaterialDescriptor desc;
			desc.textures = 1;

			Graphics::RenderStateDesc rsd;
			rsd.blendMode = Graphics::BLEND_ALPHA_ONE;
			rsd.depthWrite = false;
			rsd.primitiveType = Graphics::POINTS;

			Graphics::VertexFormatDesc vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL);
			m_remoteBillboardMaterial.reset(m_renderer->CreateMaterial("billboards", desc, rsd, vfmt));
			m_remoteBillboardMaterial->SetTexture("texture0"_hash,
				Graphics::TextureBuilder::Billboard("textures/planet_billboard.dds").GetOrCreateTexture(m_renderer, "billboard"));
		}

		Graphics::VertexArray billboards(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL);
		const float fovFactor = Graphics::GetFovFactor();

		for (const RemoteRenderEntry &entry : entries) {
			const float pixSize = float(rtH) * 2.0f * float(entry.clipRad) / (float(std::max(1.0, entry.camDist)) * fovFactor);
			if (entry.sbody != m_systemBody && entry.sbody->GetSuperType() != SystemBody::SUPERTYPE_STAR && pixSize < 8.0f) {
				const double scaleFactor = double(zfar) / std::max(1.0, entry.camDist) - 0.000001;
				billboards.Add(vector3f(entry.viewCoords * std::min(scaleFactor, 1.0)), vector3f(0.f, 0.f, std::max(1.0f, pixSize)));
			}
		}

		if (!billboards.IsEmpty()) {
			const float billAtten = (remoteBgIntensity < 0.99f) ? Clamp(0.15f + 0.85f * remoteBgIntensity, 0.15f, 1.0f) : 1.0f;
			const uint8_t bc = uint8_t(Clamp(billAtten * 255.0f, 0.0f, 255.0f));
			m_remoteBillboardMaterial->diffuse = Color(bc, bc, bc, 255);
			m_renderer->SetTransform(matrix4x4f::Identity);
			m_renderer->DrawBuffer(&billboards, m_remoteBillboardMaterial.get());
		}

		for (const RemoteRenderEntry &entry : entries) {
			const float pixSize = float(rtH) * 2.0f * float(entry.clipRad) / (float(std::max(1.0, entry.camDist)) * fovFactor);
			if (entry.sbody != m_systemBody && entry.sbody->GetSuperType() != SystemBody::SUPERTYPE_STAR && pixSize < 8.0f) {
				continue;
			}

			Body *b = GetOrCreateRemoteBody(entry.sbody);
			if (b) {
				b->Render(m_renderer, nullptr, entry.viewCoords, entry.viewTransform);
			}
		}

		if (m_remoteSystem && m_remoteSystem->HasAsteroidBelts()) {
			if (!m_remoteBeltField)
				m_remoteBeltField = std::make_unique<AsteroidBeltField>(nullptr);
			m_remoteBeltField->RenderRemote(m_renderer, m_remoteSystem.Get(), camWorldPos, worldToCam, sunDirCam, activeTime);
		}
	};

	if (IsRemoteMode()) {
		renderRemoteScene(winW, winH);
		m_lastBgIntensity = remoteBgIntensity;
		if (m_showAxes) {
			matrix4x4d trans = matrix4x4d::Translation(viewCoords) * viewTransform * matrix4x4d::ScaleMatrix(m_targetBody->GetClipRadius() * 2.0);
			m_renderer->SetTransform(matrix4x4f(trans));
			Graphics::Drawables::GetAxes3DDrawable(m_renderer)->Draw(m_renderer);
		}
	} else {
		// Render full celestial system via Camera::Draw() in scenic mode (no ships/stations)
		m_cameraContext->SetCameraFrame(targetFrameId);
		m_cameraContext->SetCameraPosition(m_targetBody->GetInterpPosition() + camPosBody);
		m_cameraContext->SetCameraOrient(camOrient);
		m_cameraContext->BeginFrame();

		m_camera->SetScenicMode(true);
		m_camera->SetOverrideLight(m_overrideSun, vector3f(sunDirCam), Color::WHITE);
		m_cameraContext->ApplyDrawTransforms(m_renderer);
		m_camera->Update();
		m_camera->Draw();
		m_lastBgIntensity = m_camera->GetBackgroundIntensity();

		if (m_showAxes) {
			matrix4x4d trans = matrix4x4d::Translation(viewCoords) * viewTransform * matrix4x4d::ScaleMatrix(m_targetBody->GetClipRadius() * 2.0);
			m_renderer->SetTransform(matrix4x4f(trans));
			Graphics::Drawables::GetAxes3DDrawable(m_renderer)->Draw(m_renderer);
		}

		m_cameraContext->EndFrame();
	}

	// High-res offscreen scenic screenshot capture (1x / 2x / 4x) without inspector UI
	if (m_pendingCaptureScale > 0) {
		const int reqScale = m_pendingCaptureScale;
		m_pendingCaptureScale = 0;

		const int capWinW = std::max(1, m_renderer->GetWindowWidth());
		const int capWinH = std::max(1, m_renderer->GetWindowHeight());
		const int maxTex = std::max(2048, m_renderer->GetMaxTextureSize());
		int capW = capWinW * reqScale;
		int capH = capWinH * reqScale;
		if (capW > maxTex || capH > maxTex) {
			const double fit = std::min(double(maxTex) / double(capW), double(maxTex) / double(capH));
			capW = std::max(1, int(std::floor(capW * fit)));
			capH = std::max(1, int(std::floor(capH * fit)));
		}

		Graphics::RenderTargetDesc rtDesc(Uint16(capW), Uint16(capH), Graphics::TEXTURE_RGBA_8888, Graphics::TEXTURE_DEPTH, false, 0);
		std::unique_ptr<Graphics::RenderTarget> rt(m_renderer->CreateRenderTarget(rtDesc));
		if (rt) {
			Graphics::RenderTarget *prevRT = m_renderer->GetRenderTarget();
			const Graphics::ViewportExtents prevVP = m_renderer->GetViewport();

			m_renderer->SetRenderTarget(rt.get());
			m_renderer->SetViewport({ 0, 0, capW, capH });

			if (IsRemoteMode()) {
				renderRemoteScene(capW, capH);
			} else {
				float znear = 0.0f, zfar = 0.0f;
				m_renderer->GetNearFarRange(znear, zfar);
				const float capFovY = Pi::config->Float("FOVVertical");
				RefCountedPtr<CameraContext> capCtx(new CameraContext(float(capW), float(capH), capFovY, znear, zfar));
				Camera capCam(capCtx, m_renderer);
				capCam.SetScenicMode(true);
				capCam.SetOverrideLight(m_overrideSun, vector3f(sunDirCam), Color::WHITE);

				capCtx->SetCameraFrame(targetFrameId);
				capCtx->SetCameraPosition(m_targetBody->GetInterpPosition() + camPosBody);
				capCtx->SetCameraOrient(camOrient);
				capCtx->BeginFrame();
				capCtx->ApplyDrawTransforms(m_renderer);
				capCam.Update();
				capCam.Draw();
				capCtx->EndFrame();
			}

			Graphics::ScreendumpState sd;
			const bool okRead = m_renderer->ScreendumpRenderTarget(rt.get(), sd);

			m_renderer->SetRenderTarget(prevRT);
			m_renderer->SetViewport(prevVP);
			if (IsRemoteMode()) {
				float znear = 0.0f, zfar = 0.0f;
				m_renderer->GetNearFarRange(znear, zfar);
				Graphics::SetFov(fovY);
				m_renderer->SetProjection(matrix4x4f::InfinitePerspectiveMatrix(DEG2RAD(fovY), float(capWinW) / float(capWinH), znear));
				m_renderer->SetTransform(matrix4x4f::Identity);
			} else {
				m_cameraContext->ApplyDrawTransforms(m_renderer);
			}

			if (okRead) {
				const double scaleFactor = double(capH) / double(std::max(1, capWinH));
				if (m_ssIncludeLabel) {
					std::string labelText = m_targetBody->GetLabel();
					const StarSystem *sys = IsRemoteMode() ? m_remoteSystem.Get() : Pi::game->GetSpace()->GetStarSystem().Get();
					if (sys) {
						const SystemPath &sp = sys->GetPath();
						labelText += fmt::format(", {} ({}, {}, {})", sys->GetName(), sp.sectorX, sp.sectorY, sp.sectorZ);
					}
					const int margin = std::max(12, int(std::round(20.0 * scaleFactor)));
					const int fontPx = std::max(16, int(std::round(24.0 * scaleFactor)));
					ScreenshotOverlay::DrawText(sd, labelText, margin, margin, fontPx, 245, 248, 255);
				}

				if (m_ssIncludeTelemetry) {
					const double activeTime = m_useCustomTime ? m_customTime : Pi::game->GetTime();
					const Time::DateTime dt(activeTime);
					const double altM = m_surfaceMode ? m_altitudeM : std::max(0.0, double(viewingDist) - bodyRad);
					std::string teleText;
					if (m_surfaceMode) {
						teleText = fmt::format(
							"LAT {:+.5f} deg  LON {:+.5f} deg  ALT {}  HDG {:05.1f} deg  PITCH {:+.1f} deg  ROLL {:+.1f} deg  |  {} {}",
							m_latDeg, m_lonDeg, format_distance(altM), m_headingDeg, m_pitchDeg, m_rollDeg,
							dt.ToDateString(), dt.ToTimeString());
					} else {
						const double subLat = RAD2DEG(std::asin(Clamp(localUpBody.y, -1.0, 1.0)));
						const double subLon = RAD2DEG(std::atan2(localUpBody.z, localUpBody.x));
						teleText = fmt::format(
							"ORBIT  SUB-LAT {:+.4f} deg  SUB-LON {:+.4f} deg  ALT {}  ROLL {:+.1f} deg  |  {} {}",
							subLat, subLon, format_distance(altM), m_rollDeg,
							dt.ToDateString(), dt.ToTimeString());
					}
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
				strftime(buf, sizeof(buf), "inspector-%Y%m%d-%H%M%S", _tm);
				const std::string fname = fmt::format("{}-{}x.png", buf, reqScale);
				write_screenshot(sd, fname.c_str());
				m_lastScreenshotMsg = fmt::format("Saved screenshots/{} ({}x{})", fname, capW, capH);
			} else {
				m_lastScreenshotMsg = "Screenshot capture failed (readback error)";
			}
		} else {
			m_lastScreenshotMsg = "Screenshot capture failed (RenderTarget error)";
		}
	}
}

void ObjectViewerView::OnSwitchTo()
{
	// rotate X is vertical, rotate Y is horizontal
	m_camRot = matrix4x4d::RotateXMatrix(DEG2RAD(-20.0)) * matrix4x4d::RotateYMatrix(DEG2RAD(-15.0));
	m_ignoreEscFirstFrame = true;
	if (!m_useCustomTime && Pi::game) {
		m_customTime = Pi::game->GetTime();
	}
	if (m_explicitTargetOnSwitch) {
		m_explicitTargetOnSwitch = false;
	} else {
		SyncWithMapSelection();
	}
	ValidateTargetBody();
}

void ObjectViewerView::ReloadState()
{
	if (!m_targetBody)
		return;

	if (m_targetBody->IsType(ObjectType::SPACESTATION)) {
		m_systemBody = static_cast<SpaceStation *>(m_targetBody)->GetSystemBody();
	} else if (m_targetBody->IsType(ObjectType::TERRAINBODY)) {
		m_systemBody = static_cast<TerrainBody *>(m_targetBody)->GetSystemBody();
		m_isTerrainBody = m_systemBody != nullptr;
	}
}

void ObjectViewerView::Update()
{
	ValidateTargetBody();
	if (!m_targetBody)
		return;

	const double dt = Clamp(double(Pi::GetFrameTime()), 0.0, 0.1);
	const bool shiftHeld = Pi::input->KeyState(SDLK_LSHIFT) || Pi::input->KeyState(SDLK_RSHIFT);
	const bool ctrlHeld = Pi::input->KeyState(SDLK_LCTRL) || Pi::input->KeyState(SDLK_RCTRL);

	// Zoom / Altitude controls
	const float keyZoom = shiftHeld ? 0.002f : 0.015f;
	const int wheel = ImGui::GetIO().WantCaptureMouse ? 0 : Pi::input->GetMouseWheel();

	if (m_surfaceMode) {
		const double maxAlt = std::max(m_targetBody->GetClipRadius() * 10.0, 1e8);
		if (!ImGui::GetIO().WantCaptureKeyboard) {
			if (Pi::input->KeyState(SDLK_EQUALS)) m_altitudeM *= (1.0 - keyZoom);
			if (Pi::input->KeyState(SDLK_MINUS)) m_altitudeM *= (1.0 + keyZoom);
		}
		if (wheel != 0) {
			const double step = shiftHeld ? 1.04 : 1.18;
			m_altitudeM *= (wheel > 0) ? (1.0 / step) : step;
		}
		m_altitudeM = Clamp(m_altitudeM, 2.0, maxAlt);
	} else {
		if (!ImGui::GetIO().WantCaptureKeyboard) {
			if (Pi::input->KeyState(SDLK_EQUALS)) viewingDist *= (1.0f - keyZoom);
			if (Pi::input->KeyState(SDLK_MINUS)) viewingDist *= (1.0f + keyZoom);
		}
		if (wheel != 0) {
			const float step = shiftHeld ? 1.03f : 1.15f;
			viewingDist *= (wheel > 0) ? (1.0f / step) : step;
		}
		const float minDist = GetOrbitMinDist(m_targetBody, m_systemBody);
		const double maxRef = std::max(m_targetBody->GetClipRadius(), GetOrbitRefRadius(m_targetBody, m_systemBody));
		const float maxDist = float(std::max(1e12, maxRef * 60.0));
		viewingDist = Clamp(viewingDist, minDist, maxDist);
	}

	// Keyboard flight/camera controls: WASD horizontal, Q/E Roll, R/F Pitch (Tilt)
	if (!ImGui::GetIO().WantCaptureKeyboard && dt > 0.0) {
		const double moveMult = shiftHeld ? 0.12 : (ctrlHeld ? 4.0 : 1.0);
		const float rotMult = shiftHeld ? 0.22f : (ctrlHeld ? 2.5f : 1.0f);

		double fwd = 0.0;
		double right = 0.0;
		if (Pi::input->KeyState(SDLK_w)) fwd += 1.0;
		if (Pi::input->KeyState(SDLK_s)) fwd -= 1.0;
		if (Pi::input->KeyState(SDLK_d)) right += 1.0;
		if (Pi::input->KeyState(SDLK_a)) right -= 1.0;

		float rollDelta = 0.0f;
		if (Pi::input->KeyState(SDLK_e)) rollDelta += 1.0f;
		if (Pi::input->KeyState(SDLK_q)) rollDelta -= 1.0f;

		float pitchDelta = 0.0f;
		if (Pi::input->KeyState(SDLK_r)) pitchDelta += 1.0f;
		if (Pi::input->KeyState(SDLK_f)) pitchDelta -= 1.0f;

		if (rollDelta != 0.0f) {
			m_rollDeg += rollDelta * 45.0f * rotMult * float(dt);
			while (m_rollDeg > 180.0f) m_rollDeg -= 360.0f;
			while (m_rollDeg < -180.0f) m_rollDeg += 360.0f;
		}

		if (m_surfaceMode) {
			if (pitchDelta != 0.0f) {
				m_pitchDeg = Clamp(m_pitchDeg + pitchDelta * 35.0f * rotMult * float(dt), -89.0f, 89.0f);
			}
			if (fwd != 0.0 || right != 0.0) {
				const double bodyRad = GetOrbitRefRadius(m_targetBody, m_systemBody);
				const double speedMps = std::clamp(m_altitudeM * 0.45, 8.0, bodyRad * 0.25) * moveMult;
				const double dAng = (speedMps * dt) / bodyRad;

				// Normalize diagonal WASD input so strafe+forward doesn't move 1.41x faster
				const double inputLen = std::hypot(fwd, right);
				const double nFwd = fwd / inputLen;
				const double nRight = right / inputLen;

				// Step on the exact same 3D ENU camera tangent basis used by Draw3D()
				const double latR = DEG2RAD(m_latDeg);
				const double lonR = DEG2RAD(m_lonDeg);
				const vector3d localUpBody(
					std::cos(latR) * std::cos(lonR),
					std::sin(latR),
					std::cos(latR) * std::sin(lonR));
				vector3d eastBody, northBody, enuUp;
				WeatherSystem::BuildLocalENU(localUpBody, eastBody, northBody, enuUp);

				const double hR = DEG2RAD(double(m_headingDeg));
				const vector3d horizFwd = (northBody * std::cos(hR) + eastBody * std::sin(hR)).NormalizedSafe();
				const vector3d horizRight = horizFwd.Cross(localUpBody).NormalizedSafe();
				const vector3d moveTangent = (horizFwd * nFwd + horizRight * nRight).NormalizedSafe();

				vector3d newUp = (localUpBody * std::cos(dAng) + moveTangent * std::sin(dAng)).NormalizedSafe();
				if (newUp.x * newUp.x + newUp.z * newUp.z < 1e-10) {
					newUp = (newUp + moveTangent * 1e-4).NormalizedSafe();
				}

				const double cPara = horizFwd.Dot(moveTangent);
				const vector3d moveTangentNew = (moveTangent * std::cos(dAng) - localUpBody * std::sin(dAng)).NormalizedSafe();
				const vector3d newFwd = (horizFwd + (moveTangentNew - moveTangent) * cPara).NormalizedSafe();

				vector3d newEast, newNorth, newEnuUp;
				WeatherSystem::BuildLocalENU(newUp, newEast, newNorth, newEnuUp);
				const double newHdg = RAD2DEG(std::atan2(newFwd.Dot(newEast), newFwd.Dot(newNorth)));
				m_headingDeg = float(std::fmod(newHdg + 360.0, 360.0));

				m_latDeg = Clamp(RAD2DEG(std::asin(Clamp(newUp.y, -1.0, 1.0))), -89.999, 89.999);
				m_lonDeg = RAD2DEG(std::atan2(newUp.z, newUp.x));
			}
		} else {
			const double orbRate = 0.65 * double(rotMult) * dt;
			if (fwd != 0.0 || pitchDelta != 0.0) {
				const double pitchInput = fwd + double(pitchDelta);
				m_camRot = matrix4x4d::RotateXMatrix(-pitchInput * orbRate) * m_camRot;
			}
			if (right != 0.0) {
				m_camRot = matrix4x4d::RotateYMatrix(-right * orbRate) * m_camRot;
			}
		}
	}
}

void ObjectViewerView::DrawInfoWindow()
{
	const float fps = ImGui::GetIO().Framerate;
	const float ms = (fps > 0.001f) ? (1000.0f / fps) : 0.0f;
	const double altMeters = m_surfaceMode
		? m_altitudeM
		: std::max(0.0, double(viewingDist) - GetOrbitRefRadius(m_targetBody, m_systemBody));

	const double activeTime = m_useCustomTime ? m_customTime : (Pi::game ? Pi::game->GetTime() : 0.0);
	const Time::DateTime dt(activeTime);

	std::string infoLabel = fmt::format("FPS: {:.1f} ({:.2f} ms) | Body: {} | Alt: {} | Skybox: {:.2f} | {} {}",
		fps, ms, m_targetBody->GetLabel(), format_distance(altMeters), m_lastBgIntensity, dt.ToDateString(), dt.ToTimeString());

	ImVec2 vpSize = ImGui::GetMainViewport()->Size;
	float xpos = ImGui::GetStyle().WindowPadding.x * 2;
	float ypos = vpSize.y - (ImGui::GetTextLineHeightWithSpacing() * 4 + ImGui::GetFrameHeightWithSpacing());

	ImGui::SetNextWindowPos({ xpos, ypos });
	ImGui::SetNextWindowSize({ vpSize.x - xpos, vpSize.y - ypos });
	ImGui::Begin("ObjectViewerView#Info", nullptr, ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoDecoration);

	ImGui::TextUnformatted(infoLabel.c_str());

	if (m_systemBody)
		ImGui::TextUnformatted(fmt::format("SystemPath: {} {}", m_systemBody->GetName(), to_string(m_systemBody->GetPath())).c_str());

	ImGui::TextUnformatted("Controls: RMB = Heading/Pitch (or Orbit) | WASD = Move | Q/E = Roll | R/F = Tilt | Wheel/+/- = Alt/Dist | Shift = Fine | Esc = Return");

	ImGui::End();
}

namespace ImGui {
	bool DragDouble(const char *label, double *v, double v_speed = 1.0f, double v_min = 0.0f, double v_max = 0.0f, const char *format = "%.3f")
	{
		return DragScalar(label, ImGuiDataType_Double, v, v_speed, &v_min, &v_max, format);
	}
} // namespace ImGui

void ObjectViewerView::DrawControlsWindow()
{
	ImVec2 vpSize = ImGui::GetMainViewport()->Size;

	const float panelW = std::clamp(vpSize.x * 0.24f, 340.0f, 460.0f);
	const float xpos = vpSize.x - panelW - ImGui::GetStyle().WindowPadding.x;
	const float ypos = ImGui::GetStyle().WindowPadding.y;

	ImGui::SetNextWindowPos({ xpos, ypos }, ImGuiCond_Always);
	ImGui::SetNextWindowSize({ panelW, vpSize.y - ypos * 2.0f }, ImGuiCond_Always);
	ImGui::Begin("Planet Inspector##ObjectViewerView", nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize);

	if (ImGui::Button("Return to Game (Esc)", ImVec2(-1, 0))) {
		ReturnToPreviousView();
		ImGui::End();
		return;
	}

	ImGui::Separator();

	// Active system indicator & body selector dropdown
	if (Pi::game && Pi::game->GetSpace()) {
		const StarSystem *activeSys = IsRemoteMode() ? m_remoteSystem.Get() : Pi::game->GetSpace()->GetStarSystem().Get();
		if (activeSys) {
			const SystemPath &sp = activeSys->GetPath();
			ImGui::Text("System: %s (%d, %d, %d) %s",
				activeSys->GetName().c_str(), sp.sectorX, sp.sectorY, sp.sectorZ,
				IsRemoteMode() ? "[Map Selected]" : "[Current System]");
		}
		if (IsRemoteMode()) {
			if (ImGui::Button("Switch to Current System", ImVec2(-1, 0))) {
				ClearRemoteTarget();
				m_targetBody = nullptr;
				m_systemBody = nullptr;
				m_isTerrainBody = false;
				m_userSelectedBody = false;
				ValidateTargetBody();
			}
		}

		const char *preview = m_targetBody ? m_targetBody->GetLabel().c_str() : "<None>";
		if (ImGui::BeginCombo("Inspect Body", preview)) {
			if (IsRemoteMode()) {
				for (const RefCountedPtr<SystemBody> &sb : m_remoteSystem->GetBodies()) {
					if (!sb || !IsInspectableSystemBody(sb.Get()))
						continue;
					const bool isSelected = (sb.Get() == m_systemBody);
					if (ImGui::Selectable(sb->GetName().c_str(), isSelected)) {
						SetTargetSystemBody(m_remoteSystem, sb.Get());
						m_explicitTargetOnSwitch = false;
					}
					if (isSelected)
						ImGui::SetItemDefaultFocus();
				}
				const BeltClusterBody *selCluster = (m_targetBody && m_targetBody->IsType(ObjectType::BELTCLUSTER))
					? static_cast<const BeltClusterBody *>(m_targetBody)
					: nullptr;
				for (const AsteroidBelt &belt : m_remoteSystem->GetAsteroidBelts()) {
					for (const BeltCluster &cl : belt.clusters) {
						const bool isSelected = (selCluster && selCluster->GetBeltId() == belt.id && selCluster->GetClusterId() == cl.id);
						const std::string itemLabel = fmt::format("{} [{}]", cl.name, RingStyle::GetCompositionName(cl.composition));
						if (ImGui::Selectable(itemLabel.c_str(), isSelected)) {
							SetTargetRemoteBeltCluster(m_remoteSystem, belt.id, cl.id);
							m_explicitTargetOnSwitch = false;
						}
						if (isSelected)
							ImGui::SetItemDefaultFocus();
					}
				}
			} else {
				for (Body *b : Pi::game->GetSpace()->GetBodies()) {
					if (!IsInspectableBody(b))
						continue;
					const bool isSelected = (b == m_targetBody);
					if (ImGui::Selectable(b->GetLabel().c_str(), isSelected)) {
						SetTargetBody(b);
						m_explicitTargetOnSwitch = false;
					}
					if (isSelected)
						ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}
	}

	ImGui::Separator();
	ImGui::TextUnformatted("Camera Mode & Altitude Presets");
	if (ImGui::RadioButton("Orbital Free-Cam", !m_surfaceMode))
		m_surfaceMode = false;
	ImGui::SameLine();
	if (ImGui::RadioButton("Surface / Horizon", m_surfaceMode))
		m_surfaceMode = true;

	const double bodyRad = GetOrbitRefRadius(m_targetBody, m_systemBody);
	const float minOrbDist = GetOrbitMinDist(m_targetBody, m_systemBody);
	if (ImGui::Button("50 m")) { m_surfaceMode = true; m_altitudeM = 50.0; }
	ImGui::SameLine();
	if (ImGui::Button("2 km")) { m_surfaceMode = true; m_altitudeM = 2000.0; }
	ImGui::SameLine();
	if (ImGui::Button("8 km")) { m_surfaceMode = true; m_altitudeM = 8000.0; }
	ImGui::SameLine();
	if (ImGui::Button("40 km")) { m_surfaceMode = true; m_altitudeM = 40000.0; }
	if (ImGui::Button("Orbit (1.5R)")) { m_surfaceMode = false; viewingDist = std::max(minOrbDist, float(bodyRad * 1.5)); }
	ImGui::SameLine();
	if (ImGui::Button("Far (4R)")) { m_surfaceMode = false; viewingDist = std::max(minOrbDist, float(bodyRad * 4.0)); }
	ImGui::SameLine();
	if (ImGui::Button("Level Camera")) { m_rollDeg = 0.0f; m_pitchDeg = 0.0f; }

	if (m_surfaceMode) {
		ImGui::Text("Pos: Lat %+.6f deg | Lon %+.6f deg", m_latDeg, m_lonDeg);
		const double latMin = -89.999, latMax = 89.999;
		const double lonMin = -180.0, lonMax = 180.0;
		ImGui::SliderScalar("Latitude (deg)", ImGuiDataType_Double, &m_latDeg, &latMin, &latMax, "%.4f deg");
		ImGui::SliderScalar("Longitude (deg)", ImGuiDataType_Double, &m_lonDeg, &lonMin, &lonMax, "%.4f deg");
		ImGui::DragDouble("Altitude (m)", &m_altitudeM, std::max(0.5, m_altitudeM * 0.01), 2.0, bodyRad * 10.0, "%.2f");
		ImGui::SliderFloat("Heading (deg)", &m_headingDeg, 0.0f, 360.0f, "%.2f deg");
		ImGui::SliderFloat("Pitch / Tilt (deg)", &m_pitchDeg, -89.0f, 89.0f, "%.2f deg");
	}
	ImGui::SliderFloat("Roll (deg)", &m_rollDeg, -180.0f, 180.0f, "%.2f deg");

	ImGui::Separator();
	ImGui::TextUnformatted("Inspector System Time & Date");
	bool prevUseCustom = m_useCustomTime;
	if (ImGui::Checkbox("Use Custom Time", &m_useCustomTime)) {
		if (m_useCustomTime && !prevUseCustom && Pi::game) {
			m_customTime = Pi::game->GetTime();
		}
	}
	if (m_useCustomTime) {
		Time::DateTime dt(m_customTime);
		int yr = 3200, mo = 1, dy = 1, hr = 0, mn = 0, sc = 0;
		dt.GetDateParts(&yr, &mo, &dy);
		dt.GetTimeParts(&hr, &mn, &sc);

		bool dtChanged = false;
		ImGui::SetNextItemWidth(72);
		dtChanged |= ImGui::InputInt("Y##insp_yr", &yr, 0, 0);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(44);
		dtChanged |= ImGui::InputInt("M##insp_mo", &mo, 0, 0);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(44);
		dtChanged |= ImGui::InputInt("D##insp_dy", &dy, 0, 0);

		ImGui::SetNextItemWidth(44);
		dtChanged |= ImGui::InputInt("H##insp_hr", &hr, 0, 0);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(44);
		dtChanged |= ImGui::InputInt("Min##insp_mn", &mn, 0, 0);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(44);
		dtChanged |= ImGui::InputInt("S##insp_sc", &sc, 0, 0);

		if (dtChanged) {
			yr = Clamp(yr, 1, 9999);
			mo = Clamp(mo, 1, 12);
			dy = Clamp(dy, 1, 28);
			hr = Clamp(hr, 0, 23);
			mn = Clamp(mn, 0, 59);
			sc = Clamp(sc, 0, 59);
			m_customTime = Time::DateTime(yr, mo, dy, hr, mn, sc).ToGameTime();
		}

		float todHours = float(hr) + float(mn) / 60.0f + float(sc) / 3600.0f;
		if (ImGui::SliderFloat("Time of Day (h)", &todHours, 0.0f, 23.999f, "%.2f h")) {
			const int nHr = Clamp(int(todHours), 0, 23);
			const float remM = (todHours - float(nHr)) * 60.0f;
			const int nMn = Clamp(int(remM), 0, 59);
			const int nSc = Clamp(int((remM - float(nMn)) * 60.0f), 0, 59);
			m_customTime = Time::DateTime(yr, mo, dy, nHr, nMn, nSc).ToGameTime();
		}

		if (ImGui::Button("-1d")) m_customTime -= 86400.0;
		ImGui::SameLine();
		if (ImGui::Button("-1h")) m_customTime -= 3600.0;
		ImGui::SameLine();
		if (ImGui::Button("-10m")) m_customTime -= 600.0;
		ImGui::SameLine();
		if (ImGui::Button("+10m")) m_customTime += 600.0;
		ImGui::SameLine();
		if (ImGui::Button("+1h")) m_customTime += 3600.0;
		ImGui::SameLine();
		if (ImGui::Button("+1d")) m_customTime += 86400.0;
		ImGui::SameLine();
		if (ImGui::Button("Now") && Pi::game) m_customTime = Pi::game->GetTime();
	}

	ImGui::Separator();
	ImGui::TextUnformatted("Scenic Screenshot");
	const int scales[3] = { 1, 2, 4 };
	const int winW = std::max(1, m_renderer->GetWindowWidth());
	const int winH = std::max(1, m_renderer->GetWindowHeight());
	const int maxTex = std::max(2048, m_renderer->GetMaxTextureSize());
	const int curScale = scales[Clamp(m_screenshotScaleIndex, 0, 2)];
	int prevW = winW * curScale;
	int prevH = winH * curScale;
	if (prevW > maxTex || prevH > maxTex) {
		const double fit = std::min(double(maxTex) / double(prevW), double(maxTex) / double(prevH));
		prevW = std::max(1, int(std::floor(prevW * fit)));
		prevH = std::max(1, int(std::floor(prevH * fit)));
	}

	ImGui::RadioButton("1x", &m_screenshotScaleIndex, 0);
	ImGui::SameLine();
	ImGui::RadioButton("2x", &m_screenshotScaleIndex, 1);
	ImGui::SameLine();
	ImGui::RadioButton("4x", &m_screenshotScaleIndex, 2);
	ImGui::SameLine();
	ImGui::Text("(%dx%d)", prevW, prevH);

	ImGui::Checkbox("Body & System Label", &m_ssIncludeLabel);
	ImGui::SameLine();
	ImGui::Checkbox("Telemetry Footer", &m_ssIncludeTelemetry);
	ImGui::Checkbox("Game Logo", &m_ssIncludeLogo);

	if (ImGui::Button("Capture Screenshot", ImVec2(-1, 0))) {
		m_pendingCaptureScale = curScale;
	}
	if (!m_lastScreenshotMsg.empty()) {
		ImGui::TextWrapped("%s", m_lastScreenshotMsg.c_str());
	}

	ImGui::Separator();
	ImGui::TextUnformatted("Sun Lighting Debug");
	ImGui::Checkbox("Override Sun", &m_overrideSun);
	if (m_overrideSun) {
		const float minElev = m_surfaceMode ? -25.0f : -90.0f;
		m_sunElevDeg = Clamp(m_sunElevDeg, minElev, 90.0f);
		ImGui::SliderFloat("Sun Elevation", &m_sunElevDeg, minElev, 90.0f, "%.1f deg");
		ImGui::SliderFloat("Sun Azimuth", &m_sunAzimDeg, 0.0f, 360.0f, "%.1f deg");
	}

	ImGui::Separator();
	ImGui::TextUnformatted("Quality & Shader Toggles");
	bool enhanced = m_renderer->IsEnhancedGraphicsEnabled();
	if (ImGui::Checkbox("Enhanced Graphics", &enhanced)) {
		m_renderer->SetEnhancedGraphics(enhanced);
		if (Pi::config)
			Pi::config->SetInt("EnhancedGraphics", enhanced ? 1 : 0);
	}

	if (Pi::config) {
		int atmoQ = Clamp(Pi::config->Int("AtmosphereQuality", 3), 0, 4);
		if (ImGui::SliderInt("Atmosphere Quality", &atmoQ, 0, 4))
			Pi::config->SetInt("AtmosphereQuality", atmoQ);

		int waterQ = Clamp(Pi::config->Int("WaterQuality", 2), 0, 3);
		if (ImGui::SliderInt("Water Quality", &waterQ, 0, 3))
			Pi::config->SetInt("WaterQuality", waterQ);

		int iceQ = Clamp(Pi::config->Int("IceQuality", 3), 0, 4);
		if (ImGui::SliderInt("Ice Quality", &iceQ, 0, 4))
			Pi::config->SetInt("IceQuality", iceQ);

		int scatterQ = Clamp(Pi::config->Int("SurfaceScatterQuality", 3), 0, 4);
		if (ImGui::SliderInt("Scatter Quality", &scatterQ, 0, 4))
			Pi::config->SetInt("SurfaceScatterQuality", scatterQ);

		int detailPlanets = Clamp(Pi::detail.planets, 0, 4);
		if (ImGui::SliderInt("Detail Planets", &detailPlanets, 0, 4)) {
			Pi::detail.planets = detailPlanets;
			Pi::config->SetInt("DetailPlanets", detailPlanets);
			Pi::OnChangeDetailLevel();
		}
	}

	bool wireframe = (GeoSphere::GetDebugFlags() & GeoSphere::DebugFlags::DEBUG_WIREFRAME) != 0;
	if (ImGui::Checkbox("GeoSphere Wireframe", &wireframe)) {
		Uint32 flags = GeoSphere::GetDebugFlags();
		if (wireframe)
			flags |= GeoSphere::DebugFlags::DEBUG_WIREFRAME;
		else
			flags &= ~GeoSphere::DebugFlags::DEBUG_WIREFRAME;
		GeoSphere::SetDebugFlags(flags);
	}
	ImGui::SameLine();
	ImGui::Checkbox("Show Axes", &m_showAxes);

	if (m_systemBody) {
		ImGui::Separator();
		if (ImGui::CollapsingHeader("Planet / Body Details")) {
			ImGui::TextWrapped("%s", m_systemBody->GetAstroDescription().c_str());
			ImGui::Spacing();

			ImGui::Text("Seed: %u (0x%08X)", m_systemBody->GetSeed(), m_systemBody->GetSeed());
			if (m_isTerrainBody) {
				if (const TerrainBody *terrainBody = static_cast<const TerrainBody *>(m_targetBody)) {
					const char *heightFractalName = terrainBody->GetHeightFractalName();
					const char *colorFractalName = terrainBody->GetColorFractalName();
					if (heightFractalName) ImGui::Text("Height fractal: %s", heightFractalName);
					if (colorFractalName) ImGui::Text("Color fractal: %s", colorFractalName);
				}
			}

			ImGui::Spacing();
			ImGui::Text("Radius: %s (%.3f Earths)",
				format_distance(m_systemBody->GetRadius()).c_str(),
				m_systemBody->GetRadiusAsFixed().ToDouble());
			if (m_systemBody->GetSuperType() == SystemBody::SUPERTYPE_STAR) {
				ImGui::Text("Mass: %.3f Sols", m_systemBody->GetMassInSols().ToDouble());
			} else {
				ImGui::Text("Mass: %.3f Earths", m_systemBody->GetMassInEarths().ToDouble());
			}
			const double grav = m_systemBody->CalcSurfaceGravity();
			ImGui::Text("Surface Gravity: %.2f m/s^2 (%.2f g)", grav, grav / 9.80665);
			ImGui::Text("Avg Temperature: %d K (%d C)", m_systemBody->GetAverageTemp(), m_systemBody->GetAverageTemp() - 273);
			ImGui::Text("Rotation Period: %.2f days", m_systemBody->GetRotationPeriodInDays());
			ImGui::Text("Axial Tilt: %.2f deg", RAD2DEG(m_systemBody->GetAxialTilt()));
			ImGui::Text("Rings: %s", m_systemBody->HasRings() ? "Yes" : "No");

			ImGui::Spacing();
			if (m_systemBody->HasAtmosphere()) {
				ImGui::Text("Atmosphere: Yes (Top %s)", format_distance(m_systemBody->GetAtmRadius()).c_str());
				ImGui::Text("Surface Pressure: %.4f atm", m_systemBody->GetAtmSurfacePressure());
				ImGui::Text("Atmo Density: %.4f | Oxidizing: %.3f",
					m_systemBody->GetAtmSurfaceDensity(),
					m_systemBody->GetAtmosOxidizing());
			} else {
				ImGui::TextUnformatted("Atmosphere: None");
			}

			ImGui::Spacing();
			ImGui::Text("Volatile Gas: %.3f | Liquid: %.3f | Ices: %.3f",
				m_systemBody->GetVolatileGas(),
				m_systemBody->GetVolatileLiquid(),
				m_systemBody->GetVolatileIces());
			ImGui::Text("Metallicity: %.3f | Volcanicity: %.3f | Life: %.3f",
				m_systemBody->GetMetallicity(),
				m_systemBody->GetVolcanicity(),
				m_systemBody->GetLife());
		}
	} else if (m_targetBody && m_targetBody->IsType(ObjectType::BELTCLUSTER)) {
		const BeltClusterBody *cb = static_cast<const BeltClusterBody *>(m_targetBody);
		ImGui::Separator();
		if (ImGui::CollapsingHeader("Belt Planetoid Details", ImGuiTreeNodeFlags_DefaultOpen)) {
			ImGui::Text("Belt: %s", cb->GetBeltName().c_str());
			ImGui::Text("Belt Type: %s", AsteroidBelt::GetBeltTypeName(cb->GetBeltType()));
			ImGui::Text("Composition: %s", RingStyle::GetCompositionName(cb->GetComposition()));
			ImGui::Text("Reserve Grade: %s", RingStyle::GetReserveGradeName(cb->GetReserveGrade()));
			ImGui::Text("Orbital Radius: %.3f AU", cb->GetRadiusAU());
			ImGui::Text("Core Planetoid Radius: %s", format_distance(cb->GetAnchorRadiusM()).c_str());
			ImGui::Text("Cluster Radius: %s", format_distance(cb->GetClusterRadiusM()).c_str());
		}
	}

	PiGui::RunHandler(Pi::GetFrameTime(), GetViewName() + ".Controls");

	ImGui::End();
}

void ObjectViewerView::DrawPiGui()
{
	if (m_ignoreEscFirstFrame) {
		m_ignoreEscFirstFrame = false;
	} else if (!ImGui::GetIO().WantCaptureKeyboard && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
		ReturnToPreviousView();
		return;
	}

	if (m_targetBody) {
		DrawInfoWindow();

		DrawControlsWindow();
	}

	View::DrawPiGui();
}

#endif
