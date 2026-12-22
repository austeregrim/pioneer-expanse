// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _PLANETSURFACEVIEW_H
#define _PLANETSURFACEVIEW_H

#include "RefCounted.h"
#include "View.h"
#include "graphics/Drawables.h"
#include "matrix3x3.h"
#include "vector2.h"
#include "vector3.h"

#include <memory>
#include <string>
#include <vector>

class Body;
class Game;
class StarSystem;
class SystemBody;

namespace Graphics {
	class Material;
} // namespace Graphics

// Interactive rotatable 3D Planetary Surface View launched from Orrery or Tree View (Plan O Milestone 2).
class PlanetSurfaceView : public View {
public:
	enum class LightMode {
		LIVE_SUN = 0,
		SURVEY = 1
	};

	enum class ViewMode {
		OPTICAL = 0,
		SPECTRAL = 1,
		ENHANCED = 2
	};

	struct SurfaceSample {
		bool valid = false;
		double latDeg = 0.0;
		double lonDeg = 0.0;
		double elevationM = 0.0;
		double datumElevationM = 0.0;
		double datumHeightM = 0.0;
		double slopeDeg = 0.0;
		double pressureAtm = 0.0;
		double tempK = 0.0;
		bool isDaylight = true;
		std::string biome;
		vector3d unitDir = vector3d(0.0, 1.0, 0.0);
		vector3d localOffsetM = vector3d::Zero;
		vector2f screenPos = vector2f(0.0f);
	};

	struct SurfaceStarportPin {
		SystemBody *sbody = nullptr;
		double latDeg = 0.0;
		double lonDeg = 0.0;
		vector2f screenPos = vector2f(0.0f);
		bool visible = false;
	};

	explicit PlanetSurfaceView(Game *game);
	~PlanetSurfaceView() override;

	void Update() override;
	void Draw3D() override;
	void OnSwitchTo() override;
	void OnSwitchFrom() override;

	void OpenForBody(RefCountedPtr<StarSystem> system, SystemBody *sbody, View *returnView);
	void ReturnToPreviousView();

	bool IsFullSurfaceUnlocked() const;
	bool IsGasGiant() const;
	bool IsTidallyLocked() const;

	void ResetCamera();
	void FocusLatLon(double latDeg, double lonDeg);
	void ZoomBySteps(double steps);
	bool SelectPinAtHover();
	void SetLightMode(LightMode mode);
	LightMode GetLightMode() const { return m_lightMode; }
	void SetViewMode(ViewMode mode);
	ViewMode GetViewMode() const { return m_viewMode; }
	void SetSpectralMode(bool spectral) { SetViewMode(spectral ? ViewMode::SPECTRAL : ViewMode::OPTICAL); }
	bool GetSpectralMode() const { return m_viewMode != ViewMode::OPTICAL; }
	void SetShowGraticule(bool show) { m_showGraticule = show; }
	bool GetShowGraticule() const { return m_showGraticule; }
	void SetShowAtmosphere(bool show);
	bool GetShowAtmosphere() const { return m_showAtmosphere; }
	void ClearSelectedPin() { m_selectedPin = SurfaceSample{}; }

	bool ProjectRotatingOffset(const vector3d &localOffsetM, vector2f &outScreenPos, bool &outFrontFacing) const;

	RefCountedPtr<StarSystem> GetSystem() const { return m_system; }
	SystemBody *GetSystemBody() const { return m_sbody; }
	double GetZoomRadii() const { return m_distRadii; }
	const SurfaceSample &GetHoverSample() const { return m_hoverSample; }
	const SurfaceSample &GetSelectedPin() const { return m_selectedPin; }
	const std::vector<SurfaceStarportPin> &GetStarportPins() const { return m_starportPins; }

	bool IsShipPinValid() const { return m_shipPinValid; }
	double GetShipPinLat() const { return m_shipPinLat; }
	double GetShipPinLon() const { return m_shipPinLon; }
	double GetShipPinAltM() const { return m_shipPinAltM; }
	const vector2f &GetShipPinScreen() const { return m_shipPinScreen; }
	bool IsShipPinFrontFacing() const { return m_shipPinFront; }

	bool IsPlanetLoading() const { return m_isPlanetLoading; }
	const std::string &GetLoadingStage() const { return m_loadingStage; }

	bool ConsumeTouchPinDropped();
	bool ConsumeTouchTap(vector2f &outPos);
	float GetTouchLongPressProgress() const { return m_touchLongPressProgress; }
	const vector2f &GetTouchLongPressPos() const { return m_touchHoldPos; }

	// Pure geometry & classification helpers (unit-testable)
	static vector3d LatLonToUnitDir(double latDeg, double lonDeg);
	static void UnitDirToLatLon(const vector3d &dir, double &outLatDeg, double &outLonDeg);
	static std::string ClassifySurfaceBiome(const SystemBody *sbody, double latDeg, double elevationM, double slopeDeg);
	static bool IntersectRaySphere(const vector3d &rayOrig, const vector3d &rayDir, double radius, double &outT);
	static double ComputeSafeMinDistRadii(double planetRadius, double maxLocalSurfRadiusM, bool isGasGiant);

private:
	struct GraticulePoint {
		vector3d unitDir = vector3d(0.0, 1.0, 0.0);
		double radiusM = 0.0;
		float latDeg = 0.0f;
		float lonDeg = 0.0f;
	};

	struct GraticulePolyline {
		bool isMajor = false;
		std::vector<GraticulePoint> pts;
	};

	struct ScanGridSample {
		vector3d unitDir = vector3d(0.0, 1.0, 0.0);
		double radiusM = 0.0;
		float slopeLat = 0.0f;
		float elevNorm = 0.0f;
	};

	struct ScanColumn {
		bool populated = false;
		std::vector<ScanGridSample> rows;
	};

	void ClearTargetBody();
	Body *ResolveActiveBody();
	double UpdateMinDistRadii(class TerrainBody *tb, const vector3d &camDirBody, double planetRadius, bool unlocked);
	void EnsureGraticuleCache(class TerrainBody *tb, double planetRadius, bool unlocked);
	const ScanColumn &GetOrBuildScanColumn(int lonIdx, class TerrainBody *tb, double planetRadius, bool unlocked);
	void DrawWireframeGlobe(const matrix3x3d &bodyToCam, double radius, bool drawInteriorCore);
	void DrawGraticule(const matrix3x3d &bodyToCam, double radius, bool fadeAtLimb);
	void DrawSurveyScanEffect(class TerrainBody *tb, const matrix3x3d &bodyToCam, double planetRadius, bool unlocked);
	void DrawRingSurveyScanEffect(const matrix3x3d &bodyToCam, double planetRadius);
	bool RaycastSurfaceSample(float screenX, float screenY, Body *activeBody, const vector3d &primarySunDirBody, SurfaceSample &outSample) const;
	void UpdateHoverAndPins(Body *activeBody, const vector3d &primarySunDirBody);
	vector3d ComputePrimarySunDirBody(double simTime) const;

	Game *m_game;
	View *m_returnView = nullptr;
	RefCountedPtr<StarSystem> m_system;
	SystemBody *m_sbody = nullptr;
	Body *m_liveBody = nullptr;
	std::unique_ptr<Body> m_ownedRemoteBody;

	double m_yawRad = 0.4;
	double m_pitchRad = 0.25;
	double m_yawTo = 0.4;
	double m_pitchTo = 0.25;
	double m_distRadii = 3.35;
	double m_distRadiiTo = 3.35;
	double m_minDistRadii = 1.06;
	double m_surfaceRadii = 1.0;

	LightMode m_lightMode = LightMode::LIVE_SUN;
	bool m_showGraticule = true;
	bool m_showAtmosphere = true;
	bool m_dragging = false;
	float m_dragAccumPx = 0.0f;
	bool m_touchRotateActive = false;
	bool m_touchPinchActive = false;
	bool m_touchHadMultiTouch = false;
	bool m_touchLongPressFired = false;
	bool m_touchPendingLongPress = false;
	bool m_touchPinJustDropped = false;
	bool m_touchPendingTap = false;
	long long m_touchActiveId = -1;
	vector2f m_touchLastPos = vector2f(0.0f);
	vector2f m_touchHoldPos = vector2f(0.0f);
	vector2f m_touchPendingLongPressPos = vector2f(0.0f);
	vector2f m_touchPendingTapPos = vector2f(0.0f);
	float m_touchLastDist = 0.0f;
	float m_touchLongPressProgress = 0.0f;
	float m_surveyScanPhase = 0.0f;

	const SystemBody *m_graticuleCacheBody = nullptr;
	bool m_graticuleCacheUnlocked = false;
	std::vector<GraticulePolyline> m_graticuleCache;

	const SystemBody *m_scanCacheBody = nullptr;
	bool m_scanCacheUnlocked = false;
	std::vector<ScanColumn> m_scanCols;

	matrix3x3d m_lastBodyToCam = matrix3x3d::Identity;
	vector3d m_lastCamPosBody = vector3d(0.0, 0.0, 1.0);
	double m_lastPlanetRadius = 6371000.0;
	double m_lastRenderScale = 1.0;
	int m_lastWinW = 1280;
	int m_lastWinH = 720;
	int m_remoteWaitFrames = 0;
	bool m_isPlanetLoading = false;
	std::string m_loadingStage;
	int m_atmoToggleDir = 0; // 0=idle, +1=enabling N->S, -1=disabling N->S
	float m_atmoToggleLat = -1.3f;
	float m_lightFlashTimer = 0.0f;
	vector3f m_lightFlashColor = vector3f(0.0f);

	SurfaceSample m_hoverSample;
	SurfaceSample m_selectedPin;
	std::vector<SurfaceStarportPin> m_starportPins;

	bool m_shipPinValid = false;
	double m_shipPinLat = 0.0;
	double m_shipPinLon = 0.0;
	double m_shipPinAltM = 0.0;
	vector2f m_shipPinScreen = vector2f(0.0f);
	bool m_shipPinFront = false;
	ViewMode m_viewMode = ViewMode::OPTICAL;

	std::unique_ptr<Graphics::Material> m_lineMat;
	std::unique_ptr<Graphics::Material> m_scanLineMat;
	std::unique_ptr<Graphics::Material> m_scanRibbonMat;
	std::unique_ptr<Graphics::Material> m_coreMat;
	std::unique_ptr<Graphics::Drawables::Disk> m_coreDisk;
	Graphics::Drawables::Lines m_lines;
	Graphics::Drawables::Lines m_scanLines;
	Graphics::Drawables::Lines m_ringScanLines;
};

#endif /* _PLANETSURFACEVIEW_H */
