// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "PlanetSurfaceView.h"
#include "pigui/PiGui.h"

#include "Background.h"
#include "BaseSphere.h"
#include "Body.h"
#include "Frame.h"
#include "Game.h"
#include "GeoSphere.h"
#include "Input.h"
#include "MathUtil.h"
#include "Pi.h"
#include "Planet.h"
#include "Player.h"
#include "Space.h"
#include "SystemView.h"
#include "TerrainBody.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "graphics/Graphics.h"
#include "graphics/Light.h"
#include "graphics/Material.h"
#include "graphics/RenderState.h"
#include "graphics/Renderer.h"
#include "graphics/VertexArray.h"
#include "imgui/imgui.h"
#include "planet/WeatherSystem.h"

#include <SDL_timer.h>
#include <algorithm>
#include <cmath>
#include <limits>

namespace {

static constexpr float kSurfaceFovY = 45.0f;

static vector3d GetBodyPosAtTime(const SystemBody *sb, double time)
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

static matrix3x3d GetBodyOrientAtTime(const SystemBody *sb, double time)
{
	if (!sb)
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

} // namespace

PlanetSurfaceView::PlanetSurfaceView(Game *game) :
	View("PlanetSurfaceView"),
	m_game(game)
{
}

PlanetSurfaceView::~PlanetSurfaceView()
{
	GeoSphere::SetLODBias(1.0);
	ClearTargetBody();
}

void PlanetSurfaceView::ClearTargetBody()
{
	m_liveBody = nullptr;
	m_ownedRemoteBody.reset();
	m_remoteWaitFrames = 0;
	m_isPlanetLoading = false;
	m_loadingStage.clear();
	m_graticuleCacheBody = nullptr;
	m_graticuleCacheUnlocked = false;
	m_graticuleCache.clear();
	m_scanCacheBody = nullptr;
	m_scanCacheUnlocked = false;
	m_scanCols.clear();
}

void PlanetSurfaceView::OpenForBody(RefCountedPtr<StarSystem> system, SystemBody *sbody, View *returnView)
{
	if (!system || !sbody)
		return;

	const bool sameBody = (m_system == system && m_sbody == sbody);
	m_system = system;
	m_sbody = sbody;
	if (returnView && returnView != this)
		m_returnView = returnView;

	if (!sameBody) {
		ClearTargetBody();
		m_hoverSample = SurfaceSample{};
		m_selectedPin = SurfaceSample{};
		m_starportPins.clear();
		m_viewMode = ViewMode::OPTICAL;
		m_showAtmosphere = true;
		m_atmoToggleDir = 0;
		m_atmoToggleLat = -1.3f;
		m_lightFlashTimer = 0.0f;
		ResetCamera();
	}
}

void PlanetSurfaceView::ReturnToPreviousView()
{
	View *target = m_returnView;
	if (!target && m_game)
		target = reinterpret_cast<View *>(m_game->GetSystemView());
	if (target && target != this)
		Pi::SetView(target);
}

bool PlanetSurfaceView::IsGasGiant() const
{
	return m_sbody && m_sbody->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT;
}

bool PlanetSurfaceView::IsTidallyLocked() const
{
	if (!m_sbody)
		return false;
	if (!m_sbody->IsRotating() || m_sbody->GetRotationPeriod() <= 1e-3)
		return true;
	const double orbPeriod = m_sbody->GetOrbit().Period();
	return (orbPeriod > 1e-3) && (std::abs(m_sbody->GetRotationPeriod() - orbPeriod) / orbPeriod < 0.02);
}

bool PlanetSurfaceView::IsFullSurfaceUnlocked() const
{
	if (!m_system || !m_sbody)
		return false;
	if (IsGasGiant())
		return m_system->HasBodyOrbitalVisual(m_sbody);
	return m_system->HasBodySurfaceGlobe(m_sbody);
}

void PlanetSurfaceView::SetLightMode(LightMode mode)
{
	if (m_lightMode != mode) {
		if (mode == LightMode::SURVEY) {
			const double startLon = RAD2DEG(m_yawRad) - 55.0;
			m_surveyScanPhase = float(std::fmod(startLon / 360.0 + 10.0, 1.0));
			m_lightFlashColor = vector3f(0.16f, 1.00f, 0.48f);
		} else {
			m_lightFlashColor = vector3f(0.18f, 0.56f, 1.00f);
		}
		m_lightFlashTimer = 0.55f;
	}
	m_lightMode = mode;
	if (m_lightMode != LightMode::SURVEY && m_viewMode == ViewMode::SPECTRAL) {
		m_viewMode = ViewMode::OPTICAL;
	}
}

void PlanetSurfaceView::SetShowAtmosphere(bool show)
{
	if (m_showAtmosphere != show) {
		m_showAtmosphere = show;
		if (m_sbody && m_sbody->HasAtmosphere() && !IsGasGiant()) {
			m_atmoToggleDir = show ? 1 : -1;
			m_atmoToggleLat = 1.045f;
		}
	}
}

void PlanetSurfaceView::SetViewMode(ViewMode mode)
{
	if (mode == ViewMode::SPECTRAL && m_lightMode != LightMode::SURVEY) {
		m_viewMode = ViewMode::OPTICAL;
		return;
	}
	m_viewMode = mode;
}

void PlanetSurfaceView::ResetCamera()
{
	m_yawTo = 0.4;
	m_pitchTo = 0.25;
	m_surfaceRadii = 1.0;
	m_minDistRadii = IsGasGiant() ? 1.15 : 1.06;
	m_distRadiiTo = (m_sbody && m_sbody->HasRings()) ? 4.20 : 3.35;
	m_yawRad = m_yawTo;
	m_pitchRad = m_pitchTo;
	m_distRadii = m_distRadiiTo;
}

void PlanetSurfaceView::FocusLatLon(double latDeg, double lonDeg)
{
	m_pitchTo = Clamp(DEG2RAD(latDeg), DEG2RAD(-85.0), DEG2RAD(85.0));
	m_yawTo = DEG2RAD(lonDeg);
	m_distRadiiTo = std::min(m_distRadiiTo, 2.25);
}

void PlanetSurfaceView::ZoomBySteps(double steps)
{
	const double curAlt = std::max(0.002, m_distRadiiTo - m_surfaceRadii);
	const double nextAlt = curAlt * std::pow(0.84, steps);
	m_distRadiiTo = Clamp(m_surfaceRadii + nextAlt, m_minDistRadii, 6.50);
}

bool PlanetSurfaceView::SelectPinAtHover()
{
	if (!IsFullSurfaceUnlocked() || IsGasGiant() || !m_hoverSample.valid)
		return false;
	m_selectedPin = m_hoverSample;
	return true;
}

bool PlanetSurfaceView::ConsumeTouchPinDropped()
{
	const bool dropped = m_touchPinJustDropped;
	m_touchPinJustDropped = false;
	return dropped;
}

bool PlanetSurfaceView::ConsumeTouchTap(vector2f &outPos)
{
	if (!m_touchPendingTap)
		return false;
	m_touchPendingTap = false;
	outPos = m_touchPendingTapPos;
	return true;
}

void PlanetSurfaceView::OnSwitchTo()
{
	m_dragging = false;
	m_dragAccumPx = 0.0f;
	m_touchRotateActive = false;
	m_touchPinchActive = false;
	m_touchHadMultiTouch = false;
	m_touchLongPressFired = false;
	m_touchPendingLongPress = false;
	m_touchPinJustDropped = false;
	m_touchPendingTap = false;
	m_touchActiveId = -1;
	m_touchLongPressProgress = 0.0f;
	m_surveyScanPhase = 0.0f;
	m_atmoToggleDir = 0;
	m_atmoToggleLat = -1.3f;
	m_lightFlashTimer = 0.0f;
	GeoSphere::SetLODBias(2.2);
}

void PlanetSurfaceView::OnSwitchFrom()
{
	m_dragging = false;
	m_dragAccumPx = 0.0f;
	m_touchRotateActive = false;
	m_touchPinchActive = false;
	m_touchHadMultiTouch = false;
	m_touchLongPressFired = false;
	m_touchPendingLongPress = false;
	m_touchPinJustDropped = false;
	m_touchPendingTap = false;
	m_touchActiveId = -1;
	m_touchLongPressProgress = 0.0f;
	m_atmoToggleDir = 0;
	m_atmoToggleLat = -1.3f;
	m_lightFlashTimer = 0.0f;
	m_ownedRemoteBody.reset();
	m_remoteWaitFrames = 0;
	m_isPlanetLoading = false;
	m_loadingStage.clear();
	GeoSphere::SetLODBias(1.0);
}

vector3d PlanetSurfaceView::LatLonToUnitDir(double latDeg, double lonDeg)
{
	const double latR = DEG2RAD(latDeg);
	const double lonR = DEG2RAD(lonDeg);
	return vector3d(
		std::cos(latR) * std::sin(lonR),
		std::sin(latR),
		std::cos(latR) * std::cos(lonR)).Normalized();
}

void PlanetSurfaceView::UnitDirToLatLon(const vector3d &dir, double &outLatDeg, double &outLonDeg)
{
	const vector3d n = dir.NormalizedSafe();
	outLatDeg = RAD2DEG(std::atan2(n.y, std::hypot(n.x, n.z)));
	outLonDeg = RAD2DEG(std::atan2(n.x, n.z));
}

bool PlanetSurfaceView::IntersectRaySphere(const vector3d &rayOrig, const vector3d &rayDir, double radius, double &outT)
{
	const double b = rayOrig.Dot(rayDir);
	const double c = rayOrig.Dot(rayOrig) - radius * radius;
	const double disc = b * b - c;
	if (disc < 0.0)
		return false;
	const double sqrtDisc = std::sqrt(disc);
	const double t0 = -b - sqrtDisc;
	const double t1 = -b + sqrtDisc;
	const double t = (t0 > 0.0) ? t0 : t1;
	if (t <= 0.0)
		return false;
	outT = t;
	return true;
}

double PlanetSurfaceView::ComputeSafeMinDistRadii(double planetRadius, double maxLocalSurfRadiusM, bool isGasGiant)
{
	const double safeR = std::max(planetRadius, 100.0);
	if (isGasGiant)
		return 1.15;
	const double surfR = std::max(safeR, maxLocalSurfRadiusM);
	const double clearanceM = std::max(1200.0, safeR * 0.0035);
	return Clamp((surfR + clearanceM) / safeR, 1.005, 2.20);
}

double PlanetSurfaceView::UpdateMinDistRadii(TerrainBody *tb, const vector3d &camDirBody, double planetRadius, bool unlocked)
{
	if (IsGasGiant()) {
		m_surfaceRadii = 1.0;
		m_minDistRadii = 1.15;
		return m_minDistRadii;
	}
	if (!unlocked || !tb) {
		m_surfaceRadii = 1.0;
		m_minDistRadii = 1.06;
		return m_minDistRadii;
	}

	const vector3d worldUp(0.0, 1.0, 0.0);
	vector3d right = worldUp.Cross(camDirBody).NormalizedSafe();
	if (right.LengthSqr() < 1e-6)
		right = vector3d(1.0, 0.0, 0.0);
	const vector3d up = camDirBody.Cross(right).NormalizedSafe();

	const double footRad = Clamp(std::max(0.012, 1800.0 / std::max(planetRadius, 100.0)), 0.012, 0.045);
	const double h0 = tb->GetTerrainHeight(camDirBody);
	const double h1 = tb->GetTerrainHeight((camDirBody + right * footRad).Normalized());
	const double h2 = tb->GetTerrainHeight((camDirBody - right * footRad).Normalized());
	const double h3 = tb->GetTerrainHeight((camDirBody + up * footRad).Normalized());
	const double h4 = tb->GetTerrainHeight((camDirBody - up * footRad).Normalized());
	const double maxSurfR = std::max({ planetRadius, h0, h1, h2, h3, h4 });

	m_surfaceRadii = std::max(1.0, maxSurfR / std::max(planetRadius, 100.0));
	m_minDistRadii = ComputeSafeMinDistRadii(planetRadius, maxSurfR, false);
	return m_minDistRadii;
}

std::string PlanetSurfaceView::ClassifySurfaceBiome(const SystemBody *sbody, double latDeg, double elevationM, double slopeDeg)
{
	if (!sbody)
		return "Unknown";
	if (sbody->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT)
		return "Gas Envelope";

	const double absLat = std::abs(latDeg);
	const double hydro = sbody->GetVolatileLiquid();
	const double icy = sbody->GetVolatileIces();
	const double volc = sbody->GetVolcanicity();
	const double life = sbody->GetLife();
	const double atmo = sbody->GetVolatileGas();
	const double tempK = double(sbody->GetAverageTemp());

	if (volc > 0.55 && elevationM < 1200.0 && tempK > 450.0)
		return "Volcanic Basalt & Magma";
	if (slopeDeg >= 32.0)
		return "Steep Escarpment";
	if (elevationM <= 40.0 && hydro > 0.15)
		return (tempK < 268.0 || absLat > 72.0) ? "Frozen Sea Ice" : "Liquid Ocean";
	if (absLat > 68.0 && (icy > 0.10 || hydro > 0.10 || tempK < 275.0))
		return "Polar Ice Cap";
	if (elevationM > 3500.0)
		return (icy > 0.2 || tempK < 275.0) ? "Alpine Glacier Peak" : "Highland Massif";
	if (elevationM < -1800.0 && hydro <= 0.15)
		return "Impact / Rift Basin";
	if (life > 0.25 && atmo > 0.15 && hydro > 0.15) {
		if (absLat < 22.0)
			return "Equatorial Biosphere";
		if (absLat < 55.0)
			return "Temperate Continental";
		return "Boreal Tundra";
	}
	if (icy > 0.45 || tempK < 180.0)
		return "Cryo-Ice Plains";
	if (volc > 0.35)
		return "Volcanic Highland";
	if (atmo > 0.10 && hydro < 0.05)
		return "Arid Regolith";
	return "Cratered Silicate";
}

Body *PlanetSurfaceView::ResolveActiveBody()
{
	if (!m_sbody || !m_system)
		return nullptr;

	if (m_game && m_game->GetSpace() && m_game->GetSpace()->GetStarSystem()) {
		if (m_system->GetPath().IsSameSystem(m_game->GetSpace()->GetStarSystem()->GetPath())) {
			Body *live = m_game->GetSpace()->FindBodyForPath(&m_sbody->GetPath());
			if (live) {
				m_liveBody = live;
				m_ownedRemoteBody.reset();
				return live;
			}
		}
	}

	m_liveBody = nullptr;
	if (m_game && m_game->GetSystemView() && m_game->GetSystemView()->GetMap()) {
		Body *cachedRemote = m_game->GetSystemView()->GetMap()->GetCachedAtlasRemoteBody(m_sbody);
		if (cachedRemote) {
			m_ownedRemoteBody.reset();
			return cachedRemote;
		}
	}

	if (!m_ownedRemoteBody) {
		m_ownedRemoteBody.reset(new Planet(m_sbody));
		m_ownedRemoteBody->SetLabel(m_sbody->GetName());
		m_remoteWaitFrames = 0;
	m_isPlanetLoading = false;
	m_loadingStage.clear();
	}
	return m_ownedRemoteBody.get();
}

vector3d PlanetSurfaceView::ComputePrimarySunDirBody(double simTime) const
{
	if (!m_system || !m_sbody)
		return vector3d(0.57735, 0.57735, 0.57735);

	const vector3d bodyPos = GetBodyPosAtTime(m_sbody, simTime);
	const SystemBody *bestStar = nullptr;
	double bestFlux = -1.0;
	for (const SystemBody *starSb : m_system->GetStars()) {
		if (!starSb)
			continue;
		const double distM = std::max((GetBodyPosAtTime(starSb, simTime) - bodyPos).Length(), starSb->GetRadius() * 1.1);
		const double tRatio = std::max(500.0, double(starSb->GetAverageTemp())) / 5778.0;
		const double flux = std::pow(starSb->GetRadius() / distM, 2.0) * (tRatio * tRatio * tRatio * tRatio);
		if (flux > bestFlux) {
			bestFlux = flux;
			bestStar = starSb;
		}
	}
	if (!bestStar)
		return vector3d(0.57735, 0.57735, 0.57735);

	const vector3d relWorld = (GetBodyPosAtTime(bestStar, simTime) - bodyPos).NormalizedSafe();
	if (m_liveBody && m_game && m_game->GetSpace()) {
		const matrix3x3d rootToBody = m_liveBody->GetInterpOrientRelTo(m_game->GetSpace()->GetRootFrame()).Transpose();
		return (rootToBody * relWorld).NormalizedSafe();
	}
	const matrix3x3d rot = GetBodyOrientAtTime(m_sbody, simTime);
	return (rot.Transpose() * relWorld).NormalizedSafe();
}

void PlanetSurfaceView::Update()
{
	const float ft = Pi::GetFrameTime();

	if (!ImGui::GetIO().WantCaptureMouse) {
		const bool rmbDown = Pi::input->MouseButtonState(SDL_BUTTON_RIGHT);

		if (rmbDown) {
			int m[2] = { 0, 0 };
			Pi::input->GetMouseMotion(m);
			if (!m_dragging) {
				m_dragging = true;
				m_dragAccumPx = 0.0f;
			} else {
				m_dragAccumPx += std::abs(float(m[0])) + std::abs(float(m[1]));
				const double frontDist = std::max(0.01, m_distRadii - m_surfaceRadii);
				const double pitchSens = 1.15 * 2.0 * frontDist * std::tan(DEG2RAD(double(kSurfaceFovY) * 0.5)) / double(std::max(400, m_lastWinH));
				const double yawSens = pitchSens / std::max(0.35, std::cos(m_pitchRad));
				m_yawTo -= double(m[0]) * yawSens;
				m_pitchTo = Clamp(m_pitchTo + double(m[1]) * pitchSens, DEG2RAD(-85.0), DEG2RAD(85.0));
			}
		} else {
			m_dragging = false;
			m_dragAccumPx = 0.0f;
		}

		const int scroll = Pi::input->GetMouseWheel();
		if (scroll != 0) {
			ZoomBySteps(double(scroll));
		}

		// Controller orbit & trigger zoom when 3D viewport owns focus
		if (!PiGui::IsGamepadNavEnabled() && Pi::input && Pi::input->IsJoystickEnabled()) {
			using A = InputBindings::GamepadAxisId;
			const float rx = Pi::input->GetGamepadAxisValue(A::RightX);
			const float ry = Pi::input->GetGamepadAxisValue(A::RightY);
			const float lx = Pi::input->GetGamepadAxisValue(A::LeftX);
			const float ly = Pi::input->GetGamepadAxisValue(A::LeftY);
			const float ox = std::fabs(rx) > std::fabs(lx) ? rx : lx;
			const float oy = std::fabs(ry) > std::fabs(ly) ? ry : ly;
			if (std::fabs(ox) > 0.01f)
				m_yawTo += double(ox) * 1.45 * double(ft);
			if (std::fabs(oy) > 0.01f)
				m_pitchTo = Clamp(m_pitchTo + double(oy) * 1.15 * double(ft), DEG2RAD(-85.0), DEG2RAD(85.0));
			const float zoomIn = Pi::input->GetGamepadAxisValue(A::TriggerRight);
			const float zoomOut = Pi::input->GetGamepadAxisValue(A::TriggerLeft);
			const float zoomNet = zoomIn - zoomOut;
			if (std::fabs(zoomNet) > 0.02f)
				ZoomBySteps(double(zoomNet) * 14.0 * double(ft));
		}
	} else {
		m_dragging = false;
		m_dragAccumPx = 0.0f;
	}

	// Touch gestures: 1-finger drag orbits, 2-finger pinch zooms, 1-finger long press (450 ms) pins a location, clean tap selects markers
	m_touchLongPressProgress = 0.0f;
	if (Pi::pigui) {
		std::vector<PiGui::Instance::TouchPoint> activeTouches;
		std::vector<PiGui::Instance::TouchPoint> releasedTouches;
		for (const auto &tp : Pi::pigui->GetActiveTouches()) {
			if (tp.released) releasedTouches.push_back(tp);
			else activeTouches.push_back(tp);
		}
		const float dragThresh = std::max(12.0f, std::min(float(m_lastWinW), float(m_lastWinH)) * 0.014f);
		if (activeTouches.size() >= 2) {
			const vector2f p0(activeTouches[0].x, activeTouches[0].y);
			const vector2f p1(activeTouches[1].x, activeTouches[1].y);
			const float dist = std::max((p1 - p0).Length(), 10.0f);
			if (!m_touchPinchActive) {
				if (m_touchRotateActive || !ImGui::GetIO().WantCaptureMouse) {
					m_touchPinchActive = true;
					m_touchRotateActive = false;
					m_touchHadMultiTouch = true;
					m_touchLongPressFired = false;
					m_touchLastDist = dist;
				}
			} else {
				const double ratio = double(m_touchLastDist) / double(dist);
				const double curAlt = std::max(0.002, m_distRadiiTo - m_surfaceRadii);
				m_distRadiiTo = Clamp(m_surfaceRadii + curAlt * ratio, m_minDistRadii, 6.50);
				m_touchLastDist = dist;
			}
		} else if (activeTouches.size() == 1) {
			m_touchPinchActive = false;
			if (!m_touchHadMultiTouch) {
				const auto &t = activeTouches[0];
				const float dxStart = t.x - t.startX;
				const float dyStart = t.y - t.startY;
				const float movedSq = dxStart * dxStart + dyStart * dyStart;
				if (!m_touchRotateActive) {
					if (!ImGui::GetIO().WantCaptureMouse) {
						if (movedSq >= dragThresh * dragThresh) {
							m_touchRotateActive = true;
							m_touchActiveId = static_cast<long long>(t.id);
							m_touchLastPos = vector2f(t.x, t.y);
							m_touchLongPressFired = false;
						} else if (!m_touchLongPressFired && IsFullSurfaceUnlocked() && !IsGasGiant()) {
							const Uint32 heldMs = SDL_GetTicks() - t.downTicks;
							m_touchHoldPos = vector2f(t.x, t.y);
							if (heldMs >= 450) {
								m_touchLongPressFired = true;
								m_touchPendingLongPress = true;
								m_touchPendingLongPressPos = vector2f(t.x, t.y);
								m_touchLongPressProgress = 0.0f;
							} else if (heldMs >= 100) {
								m_touchLongPressProgress = Clamp(float(heldMs - 100) / 350.0f, 0.0f, 1.0f);
							}
						}
					}
				} else if (m_touchActiveId == static_cast<long long>(t.id)) {
					const float dx = t.x - m_touchLastPos.x;
					const float dy = t.y - m_touchLastPos.y;
					m_touchLastPos = vector2f(t.x, t.y);
					const double frontDist = std::max(0.01, m_distRadii - m_surfaceRadii);
					const double pitchSens = 1.45 * 2.0 * frontDist * std::tan(DEG2RAD(double(kSurfaceFovY) * 0.5)) / double(std::max(400, m_lastWinH));
					const double yawSens = pitchSens / std::max(0.35, std::cos(m_pitchRad));
					m_yawTo -= double(dx) * yawSens;
					m_pitchTo = Clamp(m_pitchTo + double(dy) * pitchSens, DEG2RAD(-85.0), DEG2RAD(85.0));
				}
			}
		} else {
			if (releasedTouches.size() == 1 && !m_touchHadMultiTouch && !m_touchRotateActive && !m_touchPinchActive && !m_touchLongPressFired) {
				const auto &rt = releasedTouches[0];
				const float dx = rt.x - rt.startX;
				const float dy = rt.y - rt.startY;
				if ((dx * dx + dy * dy) < (dragThresh * dragThresh)) {
					m_touchPendingTap = true;
					m_touchPendingTapPos = vector2f(rt.x, rt.y);
				}
			}
			m_touchRotateActive = false;
			m_touchPinchActive = false;
			m_touchHadMultiTouch = false;
			m_touchLongPressFired = false;
			m_touchActiveId = -1;
		}
	} else {
		m_touchRotateActive = false;
		m_touchPinchActive = false;
		m_touchHadMultiTouch = false;
		m_touchLongPressFired = false;
		m_touchActiveId = -1;
	}

	m_distRadiiTo = std::max(m_distRadiiTo, m_minDistRadii);
	const double blend = Clamp(double(ft) * 14.0, 0.0, 1.0);
	m_yawRad += (m_yawTo - m_yawRad) * blend;
	m_pitchRad += (m_pitchTo - m_pitchRad) * blend;
	m_distRadii = std::max(m_minDistRadii, m_distRadii + (m_distRadiiTo - m_distRadii) * blend);

	if (m_lightMode == LightMode::SURVEY) {
		m_surveyScanPhase = std::fmod(m_surveyScanPhase + ft * (24.0f / 360.0f), 1.0f);
	}
	if (m_atmoToggleDir != 0) {
		m_atmoToggleLat -= ft * (2.315f / 1.45f);
		if (m_atmoToggleLat <= -1.27f)
			m_atmoToggleDir = 0;
	}
	m_lightFlashTimer = std::max(0.0f, m_lightFlashTimer - ft);
}

void PlanetSurfaceView::DrawWireframeGlobe(const matrix3x3d &bodyToCam, double radius, bool drawInteriorCore)
{
	if (!m_renderer)
		return;

	if (!m_lineMat) {
		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA;
		rsd.depthTest = true;
		rsd.depthWrite = false;
		rsd.primitiveType = Graphics::LINE_SINGLE;
		auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		m_lineMat.reset(m_renderer->CreateMaterial("vtxColor", desc, rsd, vfmt));
	}

	if (drawInteriorCore) {
		if (!m_coreDisk) {
			m_coreDisk.reset(new Graphics::Drawables::Disk(m_renderer, 64, 1.0f));
			Graphics::MaterialDescriptor desc;
			Graphics::RenderStateDesc rsd;
			rsd.blendMode = Graphics::BLEND_ALPHA;
			rsd.depthTest = true;
			rsd.depthWrite = true;
			rsd.primitiveType = Graphics::TRIANGLE_FAN;
			m_coreMat.reset(m_renderer->CreateMaterial("unlit", desc, rsd, m_coreDisk->GetVertexFormat()));
		}
		matrix4x4d coreTrans = matrix4x4d::Translation(vector3d(0.0, 0.0, -m_lastCamPosBody.Length())) *
			matrix4x4d::ScaleMatrix(radius * 0.996);
		m_renderer->SetTransform(matrix4x4f(coreTrans));
		m_coreMat->diffuse = Color(10, 22, 36, 235);
		m_coreDisk->Draw(m_renderer, m_coreMat.get());
	}

	EnsureGraticuleCache(nullptr, radius, false);
	DrawGraticule(bodyToCam, radius, false);
}

void PlanetSurfaceView::EnsureGraticuleCache(TerrainBody *tb, double planetRadius, bool unlocked)
{
	if (m_graticuleCacheBody == m_sbody && m_graticuleCacheUnlocked == unlocked && !m_graticuleCache.empty())
		return;

	m_graticuleCacheBody = m_sbody;
	m_graticuleCacheUnlocked = unlocked;
	m_graticuleCache.clear();

	const bool sampleTerrain = unlocked && !IsGasGiant() && (tb != nullptr);
	auto makePt = [sampleTerrain, tb, planetRadius](double latDeg, double lonDeg) {
		GraticulePoint pt;
		pt.unitDir = LatLonToUnitDir(latDeg, lonDeg);
		pt.radiusM = sampleTerrain ? std::max(planetRadius, tb->GetTerrainHeight(pt.unitDir)) : planetRadius;
		pt.latDeg = float(latDeg);
		pt.lonDeg = float(lonDeg);
		return pt;
	};

	// Parallels every 15 degrees (2-degree smooth segments)
	constexpr int kLatSegs = 180;
	for (int lat = -75; lat <= 75; lat += 15) {
		GraticulePolyline poly;
		poly.isMajor = (lat == 0);
		poly.pts.reserve(kLatSegs + 1);
		for (int s = 0; s <= kLatSegs; ++s) {
			const double lon = (360.0 * double(s)) / double(kLatSegs);
			poly.pts.push_back(makePt(double(lat), lon));
		}
		m_graticuleCache.push_back(std::move(poly));
	}

	// Meridians every 15 degrees (2-degree smooth segments)
	constexpr int kLonSegs = 90;
	for (int lon = 0; lon < 360; lon += 15) {
		GraticulePolyline poly;
		poly.isMajor = (lon == 0 || lon == 180);
		poly.pts.reserve(kLonSegs + 1);
		for (int s = 0; s <= kLonSegs; ++s) {
			const double lat = -85.0 + (170.0 * double(s)) / double(kLonSegs);
			poly.pts.push_back(makePt(lat, double(lon)));
		}
		m_graticuleCache.push_back(std::move(poly));
	}
}

static constexpr double kSurveyWakeDeg = 22.0;

static double WrapBehindDeg(double scanLonDeg, double lonDeg)
{
	double d = std::fmod(scanLonDeg - lonDeg, 360.0);
	if (d < 0.0)
		d += 360.0;
	return d;
}

void PlanetSurfaceView::DrawGraticule(const matrix3x3d &bodyToCam, double radius, bool fadeAtLimb)
{
	if (!m_renderer || m_graticuleCache.empty())
		return;

	if (!m_lineMat) {
		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA;
		rsd.depthTest = true;
		rsd.depthWrite = false;
		rsd.primitiveType = Graphics::LINE_SINGLE;
		auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		m_lineMat.reset(m_renderer->CreateMaterial("vtxColor", desc, rsd, vfmt));
	}

	Graphics::VertexArray verts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
	const bool isSurvey = (m_lightMode == LightMode::SURVEY && fadeAtLimb);
	const Color lineCol = isSurvey ? Color(55, 225, 130, 105) : Color(68, 195, 245, 110);
	const Color eqCol = isSurvey ? Color(105, 255, 170, 185) : Color(110, 225, 255, 190);
	const double scanLonDeg = std::fmod(double(m_surveyScanPhase) * 360.0, 360.0);

	const double liftM = fadeAtLimb
		? radius * Clamp(0.0005 * (m_distRadii - 1.0) / 2.2, 0.00018, 0.00085)
		: radius * 0.002;

	for (const GraticulePolyline &poly : m_graticuleCache) {
		if (poly.pts.size() < 2)
			continue;
		const Color &baseCol = poly.isMajor ? eqCol : lineCol;
		for (size_t i = 0; i + 1 < poly.pts.size(); ++i) {
			const GraticulePoint &pt0 = poly.pts[i];
			const GraticulePoint &pt1 = poly.pts[i + 1];
			const vector3d p0 = pt0.unitDir * (pt0.radiusM + liftM);
			const vector3d p1 = pt1.unitDir * (pt1.radiusM + liftM);

			if (fadeAtLimb) {
				const double f0 = pt0.unitDir.Dot((m_lastCamPosBody - p0).NormalizedSafe());
				const double f1 = pt1.unitDir.Dot((m_lastCamPosBody - p1).NormalizedSafe());
				if (f0 <= 0.04 && f1 <= 0.04)
					continue;
				auto calcWaveAlpha = [isSurvey, scanLonDeg](float lon, double f, uint8_t baseA) {
					const float limb = float(Clamp((f - 0.04) / 0.22, 0.0, 1.0));
					float boost = 1.0f;
					if (isSurvey) {
						const double d = WrapBehindDeg(scanLonDeg, double(lon));
						if (d >= 0.0 && d <= kSurveyWakeDeg) {
							const double w = std::pow(1.0 - d / kSurveyWakeDeg, 1.5);
							boost = 1.0f + float(w) * 0.85f;
						}
					}
					return uint8_t(std::min(255.0f, float(baseA) * limb * boost));
				};
				Color c0(baseCol.r, baseCol.g, baseCol.b, calcWaveAlpha(pt0.lonDeg, f0, baseCol.a));
				Color c1(baseCol.r, baseCol.g, baseCol.b, calcWaveAlpha(pt1.lonDeg, f1, baseCol.a));
				verts.Add(vector3f((p0 - m_lastCamPosBody) * m_lastRenderScale), c0);
				verts.Add(vector3f((p1 - m_lastCamPosBody) * m_lastRenderScale), c1);
			} else {
				verts.Add(vector3f((p0 - m_lastCamPosBody) * m_lastRenderScale), baseCol);
				verts.Add(vector3f((p1 - m_lastCamPosBody) * m_lastRenderScale), baseCol);
			}
		}
	}

	if (verts.GetNumVerts() == 0)
		return;

	m_renderer->SetTransform(matrix4x4f(matrix4x4d(bodyToCam)));
	m_lines.SetData(verts.GetNumVerts(), &verts.position[0], &verts.diffuse[0]);
	m_lines.Draw(m_renderer, m_lineMat.get());
}

const PlanetSurfaceView::ScanColumn &PlanetSurfaceView::GetOrBuildScanColumn(int lonIdx, TerrainBody *tb, double planetRadius, bool unlocked)
{
	if (m_scanCacheBody != m_sbody || m_scanCacheUnlocked != unlocked || m_scanCols.size() != 360) {
		m_scanCacheBody = m_sbody;
		m_scanCacheUnlocked = unlocked;
		m_scanCols.assign(360, ScanColumn{});
	}

	const int wrappedIdx = ((lonIdx % 360) + 360) % 360;
	ScanColumn &col = m_scanCols[size_t(wrappedIdx)];
	if (col.populated && col.rows.size() == 161)
		return col;

	const bool sampleTerrain = unlocked && !IsGasGiant() && (tb != nullptr);
	const double degArcM = std::max(1.0, planetRadius * DEG2RAD(1.0));
	const double maxReliefM = std::max(4000.0, planetRadius * 0.008);

	col.rows.resize(161);
	for (int i = 0; i < 161; ++i) {
		const double lat = double(i - 80);
		ScanGridSample &s = col.rows[size_t(i)];
		s.unitDir = LatLonToUnitDir(lat, double(wrappedIdx));
		s.radiusM = sampleTerrain ? std::max(planetRadius, tb->GetTerrainHeight(s.unitDir)) : planetRadius;
		s.elevNorm = float(Clamp((s.radiusM - planetRadius) / maxReliefM, 0.0, 1.0));
		s.slopeLat = 0.0f;
	}
	for (int i = 0; i < 161; ++i) {
		const int iPrev = std::max(0, i - 1);
		const int iNext = std::min(160, i + 1);
		const double dSpan = double(iNext - iPrev) * degArcM;
		const double dr = std::abs(col.rows[size_t(iNext)].radiusM - col.rows[size_t(iPrev)].radiusM);
		col.rows[size_t(i)].slopeLat = float(Clamp((dr / std::max(1.0, dSpan)) * 4.5, 0.0, 1.0));
	}
	col.populated = true;
	return col;
}

void PlanetSurfaceView::DrawSurveyScanEffect(TerrainBody *tb, const matrix3x3d &bodyToCam, double planetRadius, bool unlocked)
{
	if (!m_renderer)
		return;

	if (!m_scanLineMat) {
		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA_ONE;
		rsd.depthTest = true;
		rsd.depthWrite = false;
		rsd.primitiveType = Graphics::LINE_SINGLE;
		auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		m_scanLineMat.reset(m_renderer->CreateMaterial("vtxColor", desc, rsd, vfmt));
	}

	if (!m_scanRibbonMat) {
		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA_ONE;
		rsd.depthTest = true;
		rsd.depthWrite = false;
		rsd.cullMode = Graphics::CULL_NONE;
		rsd.primitiveType = Graphics::TRIANGLES;
		auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		m_scanRibbonMat.reset(m_renderer->CreateMaterial("vtxColor", desc, rsd, vfmt));
	}

	const double scanLonDeg = std::fmod(double(m_surveyScanPhase) * 360.0, 360.0);
	const double camLatDeg = RAD2DEG(m_pitchRad);
	const double horizonHalfDeg = RAD2DEG(std::acos(Clamp(1.0 / std::max(1.01, m_distRadii), 0.0, 0.999)));
	const double latHalfDeg = Clamp(horizonHalfDeg * 1.05, 16.0, 82.0);
	const int minLatIdx = std::max(0, int(std::floor(camLatDeg - latHalfDeg)) + 80);
	const int maxLatIdx = std::min(160, int(std::ceil(camLatDeg + latHalfDeg)) + 80);
	if (maxLatIdx <= minLatIdx)
		return;

	const int minLon = int(std::ceil(scanLonDeg - kSurveyWakeDeg));
	const int maxLon = int(std::floor(scanLonDeg));
	const double degArcM = std::max(1.0, planetRadius * DEG2RAD(1.0));
	const double liftM = planetRadius * Clamp(0.00055 * (m_distRadii - 1.0) / 2.2, 0.00018, 0.0009);
	const double ribbonLiftM = liftM * 1.15;

	Graphics::VertexArray verts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
	Graphics::VertexArray ribbonVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);

	auto wakeWeight = [scanLonDeg](double lonDeg) -> float {
		const double d = scanLonDeg - lonDeg;
		if (d < 0.0 || d > kSurveyWakeDeg)
			return 0.0f;
		return float(std::pow(1.0 - d / kSurveyWakeDeg, 1.65));
	};

	auto computeContour = [&](const ScanColumn &col, const ScanColumn &prevCol, int rIdx) -> float {
		const ScanGridSample &s = col.rows[size_t(rIdx)];
		const double latRad = DEG2RAD(double(rIdx - 80));
		const double dLonM = degArcM * std::max(0.2, std::cos(latRad));
		const double slopeLon = Clamp(std::abs(s.radiusM - prevCol.rows[size_t(rIdx)].radiusM) / dLonM * 4.5, 0.0, 1.0);
		return float(Clamp(std::hypot(double(s.slopeLat), slopeLon) * 1.15 + double(s.elevNorm) * 0.35, 0.0, 1.0));
	};

	auto sampleAtLon = [&](double targetLon, int rIdx, vector3d &outDir, double &outRad, float &outContour) {
		const int lon0 = int(std::floor(targetLon));
		const double frac = targetLon - double(lon0);
		const ScanColumn &cPrev = GetOrBuildScanColumn(lon0 - 1, tb, planetRadius, unlocked);
		const ScanColumn &c0 = GetOrBuildScanColumn(lon0, tb, planetRadius, unlocked);
		const ScanColumn &c1 = GetOrBuildScanColumn(lon0 + 1, tb, planetRadius, unlocked);
		const ScanGridSample &s0 = c0.rows[size_t(rIdx)];
		const ScanGridSample &s1 = c1.rows[size_t(rIdx)];
		outDir = (s0.unitDir * (1.0 - frac) + s1.unitDir * frac).NormalizedSafe();
		outRad = s0.radiusM * (1.0 - frac) + s1.radiusM * frac;
		const float k0 = computeContour(c0, cPrev, rIdx);
		const float k1 = computeContour(c1, c0, rIdx);
		outContour = k0 * float(1.0 - frac) + k1 * float(frac);
	};

	auto emitTerrainSeg = [&](const vector3d &u0, double r0, const vector3d &u1, double r1, const Color &c0, const Color &c1) {
		if (c0.a == 0 && c1.a == 0)
			return;
		const vector3d p0 = u0 * (r0 + liftM);
		const vector3d p1 = u1 * (r1 + liftM);
		const double f0 = u0.Dot((m_lastCamPosBody - p0).NormalizedSafe());
		const double f1 = u1.Dot((m_lastCamPosBody - p1).NormalizedSafe());
		if (f0 <= 0.04 && f1 <= 0.04)
			return;
		const float limb0 = float(Clamp((f0 - 0.04) / 0.20, 0.0, 1.0));
		const float limb1 = float(Clamp((f1 - 0.04) / 0.20, 0.0, 1.0));
		verts.Add(vector3f((p0 - m_lastCamPosBody) * m_lastRenderScale), Color(c0.r, c0.g, c0.b, uint8_t(float(c0.a) * limb0)));
		verts.Add(vector3f((p1 - m_lastCamPosBody) * m_lastRenderScale), Color(c1.r, c1.g, c1.b, uint8_t(float(c1.a) * limb1)));
	};

	auto makeGridColor = [](float w, float contour, bool isMajor) -> Color {
		const float alpha = Clamp(w * (isMajor ? 145.0f : 95.0f) * (0.65f + contour * 1.25f), 0.0f, 230.0f);
		const uint8_t r = uint8_t(32.0f + contour * 133.0f);
		const uint8_t g = uint8_t(225.0f + contour * 30.0f);
		const uint8_t b = uint8_t(115.0f + contour * 95.0f);
		return Color(r, g, b, uint8_t(alpha));
	};

	// 1. Tight 1-degree x 1-degree fading lat/lon grid strictly BEHIND scanLonDeg
	for (int lon = minLon; lon <= maxLon; ++lon) {
		const float wCur = wakeWeight(double(lon));
		const ScanColumn &col = GetOrBuildScanColumn(lon, tb, planetRadius, unlocked);
		const ScanColumn &prevCol = GetOrBuildScanColumn(lon - 1, tb, planetRadius, unlocked);
		const bool majorLon = ((((lon % 5) + 5) % 5) == 0);

		if (wCur > 0.01f) {
			for (int r = minLatIdx; r < maxLatIdx; ++r) {
				const float c0 = computeContour(col, prevCol, r);
				const float c1 = computeContour(col, prevCol, r + 1);
				emitTerrainSeg(
					col.rows[size_t(r)].unitDir, col.rows[size_t(r)].radiusM,
					col.rows[size_t(r + 1)].unitDir, col.rows[size_t(r + 1)].radiusM,
					makeGridColor(wCur, c0, majorLon),
					makeGridColor(wCur, c1, majorLon));
			}
		}

		if (lon > minLon) {
			const float wPrev = wakeWeight(double(lon - 1));
			if (wCur > 0.01f || wPrev > 0.01f) {
				const ScanColumn &prev2Col = GetOrBuildScanColumn(lon - 2, tb, planetRadius, unlocked);
				for (int r = minLatIdx; r <= maxLatIdx; ++r) {
					const bool majorLat = ((((r - 80) % 5) + 5) % 5) == 0;
					const float c0 = computeContour(prevCol, prev2Col, r);
					const float c1 = computeContour(col, prevCol, r);
					emitTerrainSeg(
						prevCol.rows[size_t(r)].unitDir, prevCol.rows[size_t(r)].radiusM,
						col.rows[size_t(r)].unitDir, col.rows[size_t(r)].radiusM,
						makeGridColor(wPrev, c0, majorLat),
						makeGridColor(wCur, c1, majorLat));
				}
			}
		}
	}

	// Clip final horizontal parallel segment flush at scanLonDeg (zero illumination ahead)
	const double fracLead = scanLonDeg - double(maxLon);
	if (fracLead > 1e-4) {
		const float wMaxLon = wakeWeight(double(maxLon));
		const ScanColumn &colMax = GetOrBuildScanColumn(maxLon, tb, planetRadius, unlocked);
		const ScanColumn &colPrev = GetOrBuildScanColumn(maxLon - 1, tb, planetRadius, unlocked);
		for (int r = minLatIdx; r <= maxLatIdx; ++r) {
			const bool majorLat = ((((r - 80) % 5) + 5) % 5) == 0;
			const float c0 = computeContour(colMax, colPrev, r);
			vector3d leadDir;
			double leadRad = planetRadius;
			float c1 = 0.0f;
			sampleAtLon(scanLonDeg, r, leadDir, leadRad, c1);
			emitTerrainSeg(
				colMax.rows[size_t(r)].unitDir, colMax.rows[size_t(r)].radiusM,
				leadDir, leadRad,
				makeGridColor(wMaxLon, c0, majorLat),
				makeGridColor(1.0f, c1, majorLat));
		}
	}

	// 2. Thicker glowing scanline ribbon with smooth trailing alpha gradient
	static constexpr double kRibbonOffsets[9] = { 0.0, 0.28, 0.65, 1.15, 1.85, 2.75, 3.85, 5.0, 6.2 };
	const int rowCount = maxLatIdx - minLatIdx + 1;
	struct RibbonSample {
		vector3d pos;
		Color col;
		float limb = 0.0f;
	};
	std::vector<RibbonSample> stripA(static_cast<size_t>(rowCount));
	std::vector<RibbonSample> stripB(static_cast<size_t>(rowCount));

	auto fillStrip = [&](double offsetDeg, std::vector<RibbonSample> &outStrip) {
		const double lon = scanLonDeg - offsetDeg;
		const float fade = (offsetDeg <= 0.28)
			? 1.0f
			: float(std::pow(Clamp(1.0 - (offsetDeg - 0.28) / (6.2 - 0.28), 0.0, 1.0), 1.85));
		for (int i = 0; i < rowCount; ++i) {
			const int rIdx = minLatIdx + i;
			vector3d dir;
			double rad = planetRadius;
			float contour = 0.0f;
			sampleAtLon(lon, rIdx, dir, rad, contour);
			const vector3d p = dir * (rad + ribbonLiftM);
			const double f = dir.Dot((m_lastCamPosBody - p).NormalizedSafe());
			const float limb = float(Clamp((f - 0.04) / 0.20, 0.0, 1.0));
			const float baseA = (offsetDeg <= 0.28)
				? (190.0f + contour * 65.0f)
				: (145.0f + contour * 95.0f) * fade;
			const uint8_t cr = uint8_t(Clamp(45.0f + contour * 145.0f + (offsetDeg <= 0.28 ? 60.0f : 0.0f), 0.0f, 255.0f));
			const uint8_t cg = 255;
			const uint8_t cb = uint8_t(Clamp(135.0f + contour * 95.0f + (offsetDeg <= 0.28 ? 35.0f : 0.0f), 0.0f, 255.0f));
			outStrip[size_t(i)] = { (p - m_lastCamPosBody) * m_lastRenderScale, Color(cr, cg, cb, uint8_t(Clamp(baseA * limb, 0.0f, 255.0f))), limb };
		}
	};

	fillStrip(kRibbonOffsets[0], stripA);
	for (int k = 1; k < 9; ++k) {
		fillStrip(kRibbonOffsets[k], stripB);
		for (int i = 0; i + 1 < rowCount; ++i) {
			const RibbonSample &a0 = stripA[size_t(i)];
			const RibbonSample &a1 = stripA[size_t(i + 1)];
			const RibbonSample &b0 = stripB[size_t(i)];
			const RibbonSample &b1 = stripB[size_t(i + 1)];
			if (a0.limb <= 0.0f && a1.limb <= 0.0f && b0.limb <= 0.0f && b1.limb <= 0.0f)
				continue;
			ribbonVerts.Add(vector3f(a0.pos), a0.col);
			ribbonVerts.Add(vector3f(b0.pos), b0.col);
			ribbonVerts.Add(vector3f(a1.pos), a1.col);

			ribbonVerts.Add(vector3f(a1.pos), a1.col);
			ribbonVerts.Add(vector3f(b0.pos), b0.col);
			ribbonVerts.Add(vector3f(b1.pos), b1.col);
		}
		stripA.swap(stripB);
	}

	// Crisp leading-edge contour highlight at d = 0.0 deg
	vector3d prevDir;
	double prevRad = planetRadius;
	float prevContour = 0.0f;
	sampleAtLon(scanLonDeg, minLatIdx, prevDir, prevRad, prevContour);
	auto leadCol = [](float contour) -> Color {
		return Color(uint8_t(150.0f + contour * 105.0f), 255, uint8_t(195.0f + contour * 60.0f), 255);
	};
	for (int r = minLatIdx + 1; r <= maxLatIdx; ++r) {
		vector3d curDir;
		double curRad = planetRadius;
		float curContour = 0.0f;
		sampleAtLon(scanLonDeg, r, curDir, curRad, curContour);
		emitTerrainSeg(prevDir, prevRad, curDir, curRad, leadCol(prevContour), leadCol(curContour));
		prevDir = curDir;
		prevRad = curRad;
		prevContour = curContour;
	}

	m_renderer->SetTransform(matrix4x4f(matrix4x4d(bodyToCam)));

	if (verts.GetNumVerts() > 0) {
		m_scanLines.SetData(verts.GetNumVerts(), &verts.position[0], &verts.diffuse[0]);
		m_scanLines.Draw(m_renderer, m_scanLineMat.get());
	}
	if (!ribbonVerts.IsEmpty()) {
		m_renderer->DrawBuffer(&ribbonVerts, m_scanRibbonMat.get());
	}
}

void PlanetSurfaceView::DrawRingSurveyScanEffect(const matrix3x3d &bodyToCam, double planetRadius)
{
	if (!m_renderer || !m_sbody || !m_sbody->HasRings())
		return;

	const RingStyle &rings = m_sbody->GetRings();
	const double minR = rings.minRadius.ToDouble();
	const double maxR = rings.maxRadius.ToDouble();
	if (maxR <= minR)
		return;

	if (!m_scanLineMat) {
		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA_ONE;
		rsd.depthTest = true;
		rsd.depthWrite = false;
		rsd.primitiveType = Graphics::LINE_SINGLE;
		auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		m_scanLineMat.reset(m_renderer->CreateMaterial("vtxColor", desc, rsd, vfmt));
	}

	if (!m_scanRibbonMat) {
		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA_ONE;
		rsd.depthTest = true;
		rsd.depthWrite = false;
		rsd.cullMode = Graphics::CULL_NONE;
		rsd.primitiveType = Graphics::TRIANGLES;
		auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		m_scanRibbonMat.reset(m_renderer->CreateMaterial("vtxColor", desc, rsd, vfmt));
	}

	constexpr int kRadSteps = 48;
	struct RingStation {
		double rM = 0.0;
		float density = 0.0f;
	};
	std::vector<RingStation> stations(kRadSteps + 1);
	for (int i = 0; i <= kRadSteps; ++i) {
		const double u = double(i) / double(kRadSteps);
		const double rRatio = minR + u * (maxR - minR);
		stations[size_t(i)].rM = rRatio * planetRadius;

		RingBand band;
		if (rings.TryGetBandAtRadius(float(rRatio), band)) {
			const float bandWidth = std::max(0.001f, (band.maxRadius - band.minRadius).ToFloat());
			const float edgeIn = Clamp((float(rRatio) - band.minRadius.ToFloat()) / std::min(0.02f, bandWidth * 0.15f), 0.0f, 1.0f);
			const float edgeOut = Clamp((band.maxRadius.ToFloat() - float(rRatio)) / std::min(0.02f, bandWidth * 0.15f), 0.0f, 1.0f);
			const float edgeFade = std::min(edgeIn, edgeOut);
			stations[size_t(i)].density = Clamp(band.opticalDepth.ToFloat() * edgeFade, 0.0f, 1.0f);
		}
	}

	const double scanLonDeg = std::fmod(double(m_surveyScanPhase) * 360.0, 360.0);
	const int minLon = int(std::ceil(scanLonDeg - kSurveyWakeDeg));
	const int maxLon = int(std::floor(scanLonDeg));

	auto wakeWeight = [scanLonDeg](double lonDeg) -> float {
		const double d = scanLonDeg - lonDeg;
		if (d < 0.0 || d > kSurveyWakeDeg)
			return 0.0f;
		return float(std::pow(1.0 - d / kSurveyWakeDeg, 1.65));
	};

	auto ringPos = [&](double rM, double lonDeg) -> vector3f {
		const double lonR = DEG2RAD(lonDeg);
		const vector3d pBody(rM * std::sin(lonR), 0.0, rM * std::cos(lonR));
		return vector3f((pBody - m_lastCamPosBody) * m_lastRenderScale);
	};

	auto makeGridColor = [](float w, float density, bool isMajor) -> Color {
		const float alpha = Clamp(w * (isMajor ? 130.0f : 82.0f) * (0.45f + 0.75f * density), 0.0f, 210.0f);
		const uint8_t r = uint8_t(32.0f + density * 95.0f);
		const uint8_t g = uint8_t(225.0f + density * 30.0f);
		const uint8_t b = uint8_t(125.0f + density * 85.0f);
		return Color(r, g, b, uint8_t(alpha));
	};

	Graphics::VertexArray verts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
	Graphics::VertexArray ribbonVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);

	// 1. Radial spoke lines & concentric ring arcs strictly BEHIND scanLonDeg
	for (int lon = minLon; lon <= maxLon; ++lon) {
		const float wCur = wakeWeight(double(lon));
		const bool majorLon = ((((lon % 5) + 5) % 5) == 0);

		if (wCur > 0.01f) {
			for (int i = 0; i < kRadSteps; ++i) {
				const RingStation &s0 = stations[size_t(i)];
				const RingStation &s1 = stations[size_t(i + 1)];
				if (s0.density <= 0.01f || s1.density <= 0.01f)
					continue;
				verts.Add(ringPos(s0.rM, double(lon)), makeGridColor(wCur, s0.density, majorLon));
				verts.Add(ringPos(s1.rM, double(lon)), makeGridColor(wCur, s1.density, majorLon));
			}
		}

		if (lon > minLon) {
			const float wPrev = wakeWeight(double(lon - 1));
			if (wCur > 0.01f || wPrev > 0.01f) {
				for (int i = 0; i <= kRadSteps; i += 2) {
					const RingStation &s = stations[size_t(i)];
					if (s.density <= 0.01f)
						continue;
					const bool majorRad = ((i % 8) == 0);
					verts.Add(ringPos(s.rM, double(lon - 1)), makeGridColor(wPrev, s.density, majorRad));
					verts.Add(ringPos(s.rM, double(lon)), makeGridColor(wCur, s.density, majorRad));
				}
			}
		}
	}

	const double fracLead = scanLonDeg - double(maxLon);
	if (fracLead > 1e-4) {
		const float wMaxLon = wakeWeight(double(maxLon));
		for (int i = 0; i <= kRadSteps; i += 2) {
			const RingStation &s = stations[size_t(i)];
			if (s.density <= 0.01f)
				continue;
			const bool majorRad = ((i % 8) == 0);
			verts.Add(ringPos(s.rM, double(maxLon)), makeGridColor(wMaxLon, s.density, majorRad));
			verts.Add(ringPos(s.rM, scanLonDeg), makeGridColor(1.0f, s.density, majorRad));
		}
	}

	// 2. Glowing radial scanline ribbon across ring bands
	static constexpr double kRibbonOffsets[9] = { 0.0, 0.28, 0.65, 1.15, 1.85, 2.75, 3.85, 5.0, 6.2 };
	struct RingRibbonSample {
		vector3f pos;
		Color col;
		float density = 0.0f;
	};
	std::vector<RingRibbonSample> stripA(kRadSteps + 1);
	std::vector<RingRibbonSample> stripB(kRadSteps + 1);

	auto fillStrip = [&](double offsetDeg, std::vector<RingRibbonSample> &outStrip) {
		const double lon = scanLonDeg - offsetDeg;
		const float fade = (offsetDeg <= 0.28)
			? 1.0f
			: float(std::pow(Clamp(1.0 - (offsetDeg - 0.28) / (6.2 - 0.28), 0.0, 1.0), 1.85));
		for (int i = 0; i <= kRadSteps; ++i) {
			const RingStation &s = stations[size_t(i)];
			const float baseA = (offsetDeg <= 0.28)
				? (150.0f + s.density * 85.0f)
				: (110.0f + s.density * 90.0f) * fade;
			const uint8_t cr = uint8_t(Clamp(45.0f + s.density * 120.0f + (offsetDeg <= 0.28 ? 55.0f : 0.0f), 0.0f, 255.0f));
			const uint8_t cg = 255;
			const uint8_t cb = uint8_t(Clamp(140.0f + s.density * 90.0f + (offsetDeg <= 0.28 ? 35.0f : 0.0f), 0.0f, 255.0f));
			const uint8_t ca = uint8_t(Clamp(baseA * (0.25f + 0.75f * s.density), 0.0f, 255.0f));
			outStrip[size_t(i)] = { ringPos(s.rM, lon), Color(cr, cg, cb, ca), s.density };
		}
	};

	fillStrip(kRibbonOffsets[0], stripA);
	for (int k = 1; k < 9; ++k) {
		fillStrip(kRibbonOffsets[k], stripB);
		for (int i = 0; i < kRadSteps; ++i) {
			const RingRibbonSample &a0 = stripA[size_t(i)];
			const RingRibbonSample &a1 = stripA[size_t(i + 1)];
			const RingRibbonSample &b0 = stripB[size_t(i)];
			const RingRibbonSample &b1 = stripB[size_t(i + 1)];
			if (a0.density <= 0.01f || a1.density <= 0.01f)
				continue;
			ribbonVerts.Add(a0.pos, a0.col);
			ribbonVerts.Add(b0.pos, b0.col);
			ribbonVerts.Add(a1.pos, a1.col);

			ribbonVerts.Add(a1.pos, a1.col);
			ribbonVerts.Add(b0.pos, b0.col);
			ribbonVerts.Add(b1.pos, b1.col);
		}
		stripA.swap(stripB);
	}

	// 3. Crisp leading-edge highlight line at scanLonDeg
	for (int i = 0; i < kRadSteps; ++i) {
		const RingStation &s0 = stations[size_t(i)];
		const RingStation &s1 = stations[size_t(i + 1)];
		if (s0.density <= 0.01f || s1.density <= 0.01f)
			continue;
		const Color c0(uint8_t(150.0f + s0.density * 105.0f), 255, uint8_t(195.0f + s0.density * 60.0f), 255);
		const Color c1(uint8_t(150.0f + s1.density * 105.0f), 255, uint8_t(195.0f + s1.density * 60.0f), 255);
		verts.Add(ringPos(s0.rM, scanLonDeg), c0);
		verts.Add(ringPos(s1.rM, scanLonDeg), c1);
	}

	m_renderer->SetTransform(matrix4x4f(matrix4x4d(bodyToCam)));

	if (verts.GetNumVerts() > 0) {
		m_ringScanLines.SetData(verts.GetNumVerts(), &verts.position[0], &verts.diffuse[0]);
		m_ringScanLines.Draw(m_renderer, m_scanLineMat.get());
	}
	if (!ribbonVerts.IsEmpty()) {
		m_renderer->DrawBuffer(&ribbonVerts, m_scanRibbonMat.get());
	}
}

void PlanetSurfaceView::Draw3D()
{
	if (!m_renderer)
		return;

	m_renderer->ClearScreen();

	const int winW = std::max(1, m_renderer->GetWindowWidth());
	const int winH = std::max(1, m_renderer->GetWindowHeight());
	m_lastWinW = winW;
	m_lastWinH = winH;

	if (!m_system || !m_sbody)
		return;

	Body *activeBody = ResolveActiveBody();
	TerrainBody *tb = (activeBody && activeBody->IsType(ObjectType::TERRAINBODY))
		? static_cast<TerrainBody *>(activeBody)
		: nullptr;
	const bool unlocked = IsFullSurfaceUnlocked();
	const double planetRadius = std::max(m_sbody->GetRadius(), 100.0);
	m_lastPlanetRadius = planetRadius;

	const vector3d camDirBody = LatLonToUnitDir(RAD2DEG(m_pitchRad), RAD2DEG(m_yawRad));
	UpdateMinDistRadii(tb, camDirBody, planetRadius, unlocked);
	m_distRadiiTo = std::max(m_distRadiiTo, m_minDistRadii);
	m_distRadii = std::max(m_distRadii, m_minDistRadii);

	const double camDist = m_distRadii * planetRadius;
	const vector3d camPosBody = camDirBody * camDist;

	const vector3d worldUp(0.0, 1.0, 0.0);
	vector3d right = worldUp.Cross(camDirBody).NormalizedSafe();
	if (right.LengthSqr() < 1e-6)
		right = vector3d(1.0, 0.0, 0.0);
	const vector3d up = camDirBody.Cross(right).NormalizedSafe();
	const matrix3x3d camOrient = matrix3x3d::FromVectors(right, up, camDirBody);
	const matrix3x3d bodyToCam = camOrient.Transpose();

	m_lastBodyToCam = bodyToCam;
	m_lastCamPosBody = camPosBody;

	float znear = 0.0f, zfar = 0.0f;
	m_renderer->GetNearFarRange(znear, zfar);
	const float aspect = float(winW) / float(winH);

	Graphics::SetFov(kSurfaceFovY);
	m_renderer->SetPerspectiveProjection(kSurfaceFovY, aspect, 1.f, 1500.f);
	if (m_game && m_game->GetSpace() && m_game->GetSpace()->GetBackground()) {
		auto *bg = m_game->GetSpace()->GetBackground();
		bg->SetIntensity(0.7f);
		bg->Draw(matrix4x4d(bodyToCam));
	}
	m_renderer->ClearDepthBuffer();

	m_renderer->SetProjection(matrix4x4f::InfinitePerspectiveMatrix(DEG2RAD(kSurfaceFovY), aspect, znear));
	m_renderer->SetTransform(matrix4x4f::Identity);

	const double simTime = m_game ? m_game->GetTime() : 0.0;
	const vector3d primarySunDirBody = ComputePrimarySunDirBody(simTime);

	if (tb && tb->GetBaseSphere()) {
		tb->GetBaseSphere()->EnsureInitialized();
		if (!m_liveBody || (m_game && m_game->IsPaused())) {
			tb->GetBaseSphere()->Update();
		}
	}
	++m_remoteWaitFrames;

	const bool bodyReady = !tb || tb->IsBaseSphereReady() || (m_remoteWaitFrames >= 90 && tb->HasBaseSphereFallback());

	if (unlocked && activeBody && bodyReady) {
		const uint32_t prevNumLights = m_renderer->GetNumLights();
		Graphics::Light prevLights[4];
		const float prevIntensities[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
		for (uint32_t i = 0; i < std::min<uint32_t>(prevNumLights, 4); ++i)
			prevLights[i] = m_renderer->GetLight(i);
		const Color prevAmbient = m_renderer->GetAmbientColor();

		if (m_lightMode == LightMode::SURVEY) {
			const vector3f keyDir = vector3f(0.80f, 0.36f, 0.48f).Normalized();
			const float surveyAU = IsGasGiant() ? 6.0f : 1.05f;
			const Graphics::Light light(Graphics::Light::LIGHT_DIRECTIONAL, keyDir * (surveyAU * 1.49598e11f), Color::WHITE, Color::WHITE);
			const float intensity = 1.0f;
			m_renderer->SetLights(1, &light);
			m_renderer->SetLightIntensity(1, &intensity);
			m_renderer->SetSpotLights(0, nullptr);
			m_renderer->SetAmbientColor(Color(24, 34, 32, 255));
		} else {
			struct StarLightCand {
				double flux = 0.0;
				vector3f dirCam = vector3f(0.0f, 0.0f, 1.0f);
				Color col = Color::WHITE;
			};
			std::vector<StarLightCand> cands;
			const vector3d bodyPos = GetBodyPosAtTime(m_sbody, simTime);
			for (const SystemBody *starSb : m_system->GetStars()) {
				if (!starSb)
					continue;
				const vector3d relVec = GetBodyPosAtTime(starSb, simTime) - bodyPos;
				const double distM = std::max(relVec.Length(), starSb->GetRadius() * 1.1);
				const double tRatio = std::max(500.0, double(starSb->GetAverageTemp())) / 5778.0;
				const double flux = std::pow(starSb->GetRadius() / distM, 2.0) * (tRatio * tRatio * tRatio * tRatio);
				const vector3d relWorld = relVec.NormalizedSafe();
				vector3d dirBody;
				if (m_liveBody && m_game && m_game->GetSpace()) {
					dirBody = m_liveBody->GetInterpOrientRelTo(m_game->GetSpace()->GetRootFrame()).Transpose() * relWorld;
				} else {
					dirBody = GetBodyOrientAtTime(m_sbody, simTime).Transpose() * relWorld;
				}
				const vector3f dirCam = vector3f((bodyToCam * dirBody).NormalizedSafe());
				const Color sc = starSb->GetStarColor();
				const Color lc(sc.r, sc.g, sc.b, 0);
				cands.push_back({ flux, dirCam, lc });
			}
			std::sort(cands.begin(), cands.end(), [](const StarLightCand &a, const StarLightCand &b) {
				return a.flux > b.flux;
			});

			constexpr double kAU = 1.49598e11;
			constexpr double kSolFlux1AU = (6.957e8 / kAU) * (6.957e8 / kAU);
			const double maxFlux = (!cands.empty() && cands[0].flux > 0.0) ? cands[0].flux : kSolFlux1AU;
			const double primaryEffAU = std::sqrt(kSolFlux1AU / std::max(maxFlux, 1e-18));
			const double primaryLightAU = IsGasGiant()
				? Clamp(primaryEffAU, 2.2, 35.0)
				: Clamp(std::pow(std::max(primaryEffAU, 0.25), 0.35), 0.98, 2.35);
			const double primaryLightDistM = primaryLightAU * kAU;

			std::vector<Graphics::Light> lights;
			std::vector<float> intensities;
			for (const StarLightCand &c : cands) {
				if (lights.size() >= 4)
					break;
				const float normIntensity = Clamp(float(c.flux / maxFlux), 0.0f, 1.0f);
				if (normIntensity < 0.005f && !lights.empty())
					continue;
				const float effIntensity = std::max(0.005f, normIntensity);
				const double distScaledM = primaryLightDistM / std::sqrt(double(effIntensity));
				lights.emplace_back(Graphics::Light::LIGHT_DIRECTIONAL, c.dirCam * float(distScaledM), c.col, c.col);
				intensities.push_back(effIntensity);
			}
			if (lights.empty()) {
				const vector3f dirCam = vector3f((bodyToCam * primarySunDirBody).NormalizedSafe());
				const float fallbackAU = IsGasGiant() ? 6.0f : 1.05f;
				lights.emplace_back(Graphics::Light::LIGHT_DIRECTIONAL, dirCam * (fallbackAU * 1.49598e11f), Color::WHITE, Color::WHITE);
				intensities.push_back(1.0f);
			}
			m_renderer->SetLights(uint32_t(lights.size()), lights.data());
			m_renderer->SetLightIntensity(uint32_t(intensities.size()), intensities.data());
			m_renderer->SetSpotLights(0, nullptr);
			m_renderer->SetAmbientColor(Color(10, 12, 16, 255));
		}

		const bool suppressAtmo = (!m_showAtmosphere && m_atmoToggleDir == 0 && !IsGasGiant());
		if (suppressAtmo)
			BaseSphere::SetSuppressAtmosphere(true);

		const float prevExposure = m_renderer->GetSceneExposure();
		m_renderer->SetSceneExposure(1.0f);
		const int effViewMode = (m_viewMode == ViewMode::SPECTRAL && m_lightMode != LightMode::SURVEY) ? 0 : int(m_viewMode);
		m_renderer->SetSpectralScanMode(unlocked ? effViewMode : 0);

		float flashIntensity = 0.0f;
		if (m_lightFlashTimer > 0.0f) {
			const float u = Clamp(1.0f - (m_lightFlashTimer / 0.55f), 0.0f, 1.0f);
			const float rise = Clamp(u / 0.12f, 0.0f, 1.0f);
			const float smoothRise = rise * rise * (3.0f - 2.0f * rise);
			const float decay = std::exp(-4.2f * std::max(0.0f, u - 0.10f));
			flashIntensity = 0.85f * smoothRise * decay;
		}
		m_renderer->SetPlanetLightFlash(Color4f(m_lightFlashColor.x, m_lightFlashColor.y, m_lightFlashColor.z, flashIntensity));

		GeoSphere::SetSurfaceScanRevealEnabled(true);
		GeoSphere::SetAtmoToggleSweep((m_atmoToggleDir > 0) ? 2 : ((m_atmoToggleDir < 0) ? 3 : 0), m_atmoToggleLat);
		TerrainBody::SetPreserveShrunkDepth(true);
		activeBody->Render(m_renderer, nullptr, vector3d(0.0, 0.0, -camDist), matrix4x4d(bodyToCam));
		m_renderer->FlushCommandBuffers();
		TerrainBody::SetPreserveShrunkDepth(false);
		GeoSphere::SetAtmoToggleSweep(0, -1.3f);
		GeoSphere::SetSurfaceScanRevealEnabled(false);
		m_renderer->SetPlanetLightFlash(Color4f(0.0f, 0.0f, 0.0f, 0.0f));
		m_lastRenderScale = tb ? TerrainBody::GetLastRenderScale() : 1.0;

		const int scanStage = (tb && tb->GetBaseSphere()) ? tb->GetBaseSphere()->GetSurfaceLoadStage() : 0;
		if (scanStage == 1) {
			m_isPlanetLoading = true;
			m_loadingStage = "SYNTHESIZING";
		} else if (scanStage == 2) {
			m_isPlanetLoading = true;
			m_loadingStage = "SWEEP";
		} else if (scanStage == 3) {
			m_isPlanetLoading = true;
			m_loadingStage = "ATMO_SWEEP";
		} else {
			m_isPlanetLoading = false;
			m_loadingStage.clear();
		}

		m_renderer->SetSpectralScanMode(0);
		m_renderer->SetSceneExposure(prevExposure);

		if (suppressAtmo)
			BaseSphere::SetSuppressAtmosphere(false);

		if (m_lightMode == LightMode::SURVEY) {
			DrawSurveyScanEffect(tb, bodyToCam, planetRadius, true);
			if (m_sbody->HasRings()) {
				DrawRingSurveyScanEffect(bodyToCam, planetRadius);
			}
		}

		if (m_showGraticule) {
			EnsureGraticuleCache(tb, planetRadius, true);
			DrawGraticule(bodyToCam, planetRadius, true);
		}

		m_renderer->SetAmbientColor(prevAmbient);
		if (prevNumLights > 0) {
			m_renderer->SetLights(std::min<uint32_t>(prevNumLights, 4), prevLights);
			m_renderer->SetLightIntensity(std::min<uint32_t>(prevNumLights, 4), prevIntensities);
		}
	} else {
		m_lastRenderScale = 1.0;
		DrawWireframeGlobe(bodyToCam, planetRadius, true);
		if (unlocked && activeBody && !bodyReady) {
			m_isPlanetLoading = true;
			m_loadingStage = IsGasGiant() ? "ATMOSPHERE" : "INIT";
		} else {
			m_isPlanetLoading = false;
			m_loadingStage.clear();
		}
	}

	UpdateHoverAndPins(activeBody, primarySunDirBody);
}

bool PlanetSurfaceView::ProjectRotatingOffset(const vector3d &localOffsetM, vector2f &outScreenPos, bool &outFrontFacing) const
{
	if (m_lastWinW <= 0 || m_lastWinH <= 0)
		return false;

	const vector3d vCam = m_lastBodyToCam * (localOffsetM - m_lastCamPosBody);
	if (vCam.z >= -1.0)
		return false;

	const vector3d nSurf = localOffsetM.NormalizedSafe();
	const vector3d toCam = (m_lastCamPosBody - localOffsetM).NormalizedSafe();
	outFrontFacing = (nSurf.Dot(toCam) > 0.0);

	const double halfFovRad = DEG2RAD(double(kSurfaceFovY) * 0.5);
	const double tanHalf = std::tan(halfFovRad);
	const double aspect = double(m_lastWinW) / double(m_lastWinH);

	const double ndcX = vCam.x / (-vCam.z * aspect * tanHalf);
	const double ndcY = vCam.y / (-vCam.z * tanHalf);

	outScreenPos.x = float((ndcX * 0.5 + 0.5) * double(m_lastWinW));
	outScreenPos.y = float((0.5 - ndcY * 0.5) * double(m_lastWinH));
	return (ndcX >= -1.2 && ndcX <= 1.2 && ndcY >= -1.2 && ndcY <= 1.2);
}

bool PlanetSurfaceView::RaycastSurfaceSample(float screenX, float screenY, Body *activeBody, const vector3d &primarySunDirBody, SurfaceSample &outSample) const
{
	outSample = SurfaceSample{};
	if (!m_sbody || m_lastWinW <= 0 || m_lastWinH <= 0)
		return false;

	const bool unlocked = IsFullSurfaceUnlocked();
	TerrainBody *tb = (activeBody && activeBody->IsType(ObjectType::TERRAINBODY))
		? static_cast<TerrainBody *>(activeBody)
		: nullptr;
	const bool isRocky = (m_sbody->GetSuperType() == SystemBody::SUPERTYPE_ROCKY_PLANET);

	const double ndcX = (double(screenX) / double(m_lastWinW)) * 2.0 - 1.0;
	const double ndcY = 1.0 - (double(screenY) / double(m_lastWinH)) * 2.0;
	const double tanHalf = std::tan(DEG2RAD(double(kSurfaceFovY) * 0.5));
	const double aspect = double(m_lastWinW) / double(m_lastWinH);

	const vector3d rayCam = vector3d(ndcX * aspect * tanHalf, ndcY * tanHalf, -1.0).Normalized();
	const vector3d rayBody = (m_lastBodyToCam.Transpose() * rayCam).Normalized();

	double hitT = 0.0;
	bool hitGlobe = false;
	if (unlocked && isRocky && tb && m_surfaceRadii > 1.0005) {
		hitGlobe = IntersectRaySphere(m_lastCamPosBody, rayBody, m_lastPlanetRadius * m_surfaceRadii, hitT);
	}
	if (!hitGlobe) {
		hitGlobe = IntersectRaySphere(m_lastCamPosBody, rayBody, m_lastPlanetRadius, hitT);
	}
	if (!hitGlobe)
		return false;

	vector3d dir = (m_lastCamPosBody + rayBody * hitT).NormalizedSafe();

	// Refine hit against terrain height for rocky planets
	double surfR = m_lastPlanetRadius;
	if (unlocked && isRocky && tb) {
		for (int iter = 0; iter < 3; ++iter) {
			surfR = std::max(m_lastPlanetRadius, tb->GetTerrainHeight(dir));
			double tRef = 0.0;
			if (IntersectRaySphere(m_lastCamPosBody, rayBody, surfR, tRef)) {
				dir = (m_lastCamPosBody + rayBody * tRef).NormalizedSafe();
			}
		}
		surfR = tb->GetTerrainHeight(dir);
	}

	double latDeg = 0.0, lonDeg = 0.0;
	UnitDirToLatLon(dir, latDeg, lonDeg);

	const double rawElevM = std::max(0.0, surfR - m_lastPlanetRadius);
	const double datumM = (unlocked && isRocky && tb && tb->GetBaseSphere() && tb->GetBaseSphere()->GetTerrain())
		? tb->GetBaseSphere()->GetTerrain()->GetDatumHeightInMeters()
		: 0.0;
	const double datumElevM = (surfR - m_lastPlanetRadius) - datumM;
	double slopeDeg = 0.0;
	if (unlocked && isRocky && tb) {
		vector3d east, north, enuUp;
		WeatherSystem::BuildLocalENU(dir, east, north, enuUp);
		const double eps = Clamp(250.0 / std::max(m_lastPlanetRadius, 100.0), 1e-6, 0.002);
		const double hE = tb->GetTerrainHeight((dir + east * eps).Normalized());
		const double hW = tb->GetTerrainHeight((dir - east * eps).Normalized());
		const double hN = tb->GetTerrainHeight((dir + north * eps).Normalized());
		const double hS = tb->GetTerrainHeight((dir - north * eps).Normalized());
		const double dHoriz = 2.0 * eps * m_lastPlanetRadius;
		const double gx = (hE - hW) / dHoriz;
		const double gy = (hN - hS) / dHoriz;
		slopeDeg = RAD2DEG(std::atan(std::hypot(gx, gy)));
	}

	outSample.valid = true;
	outSample.latDeg = latDeg;
	outSample.lonDeg = lonDeg;
	outSample.elevationM = rawElevM;
	outSample.datumElevationM = datumElevM;
	outSample.datumHeightM = datumM;
	outSample.slopeDeg = slopeDeg;
	outSample.pressureAtm = m_sbody->GetAtmPressure(rawElevM);
	outSample.tempK = std::max(2.7, double(m_sbody->GetAverageTemp()) - (datumElevM * 0.0045) - std::abs(latDeg) * 0.28);
	outSample.isDaylight = (dir.Dot(primarySunDirBody) > 0.0);
	outSample.biome = ClassifySurfaceBiome(m_sbody, latDeg, datumElevM, slopeDeg);
	outSample.unitDir = dir;
	outSample.localOffsetM = dir * (std::max(surfR, m_lastPlanetRadius) + 50.0);
	outSample.screenPos = vector2f(screenX, screenY);
	return true;
}

void PlanetSurfaceView::UpdateHoverAndPins(Body *activeBody, const vector3d &primarySunDirBody)
{
	m_hoverSample = SurfaceSample{};
	m_starportPins.clear();
	m_shipPinValid = false;

	if (!m_sbody)
		return;

	const bool unlocked = IsFullSurfaceUnlocked();
	TerrainBody *tb = (activeBody && activeBody->IsType(ObjectType::TERRAINBODY))
		? static_cast<TerrainBody *>(activeBody)
		: nullptr;
	const bool isRocky = (m_sbody->GetSuperType() == SystemBody::SUPERTYPE_ROCKY_PLANET);

	// 1. Cursor raycast onto globe
	if (!ImGui::GetIO().WantCaptureMouse && m_lastWinW > 0 && m_lastWinH > 0) {
		const ImVec2 mp = ImGui::GetMousePos();
		RaycastSurfaceSample(mp.x, mp.y, activeBody, primarySunDirBody, m_hoverSample);
	}

	// 1b. Pending touch long-press pin placement
	if (m_touchPendingLongPress) {
		m_touchPendingLongPress = false;
		SurfaceSample lpSample;
		if (RaycastSurfaceSample(m_touchPendingLongPressPos.x, m_touchPendingLongPressPos.y, activeBody, primarySunDirBody, lpSample)) {
			m_hoverSample = lpSample;
			if (unlocked && !IsGasGiant()) {
				m_selectedPin = lpSample;
				m_touchPinJustDropped = true;
			}
		}
	}

	// Update selected pin screen position
	if (m_selectedPin.valid) {
		bool front = false;
		vector2f sp(0.0f);
		if (ProjectRotatingOffset(m_selectedPin.localOffsetM, sp, front) && front) {
			m_selectedPin.screenPos = sp;
		} else {
			m_selectedPin.screenPos = vector2f(-1000.0f, -1000.0f);
		}
	}

	// 2. Surface starport pins
	for (SystemBody *kid : m_sbody->GetChildren()) {
		if (!kid || kid->GetType() != SystemBody::TYPE_STARPORT_SURFACE)
			continue;
		const vector3d dir = (kid->GetOrbit().GetPlane() * vector3d(0.0, 1.0, 0.0)).NormalizedSafe();
		double latDeg = 0.0, lonDeg = 0.0;
		UnitDirToLatLon(dir, latDeg, lonDeg);
		const double surfR = (unlocked && isRocky && tb) ? std::max(m_lastPlanetRadius, tb->GetTerrainHeight(dir)) : m_lastPlanetRadius;
		vector2f sp(0.0f);
		bool front = false;
		const bool projOk = ProjectRotatingOffset(dir * (surfR + 80.0), sp, front);

		SurfaceStarportPin pin;
		pin.sbody = kid;
		pin.latDeg = latDeg;
		pin.lonDeg = lonDeg;
		pin.screenPos = sp;
		pin.visible = projOk && front;
		m_starportPins.push_back(pin);
	}

	// 3. Player ship sub-satellite position if near this live body
	if (m_liveBody && Pi::player) {
		const vector3d shipPosRel = Pi::player->GetPositionRelTo(m_liveBody);
		const double dist = shipPosRel.Length();
		if (dist > 1.0 && dist < m_lastPlanetRadius * 25.0) {
			const vector3d dir = shipPosRel / dist;
			UnitDirToLatLon(dir, m_shipPinLat, m_shipPinLon);
			m_shipPinAltM = std::max(0.0, dist - m_lastPlanetRadius);
			m_shipPinValid = true;
			m_shipPinFront = false;
			if (!ProjectRotatingOffset(dir * (m_lastPlanetRadius + 150.0), m_shipPinScreen, m_shipPinFront)) {
				m_shipPinFront = false;
			}
		}
	}
}
