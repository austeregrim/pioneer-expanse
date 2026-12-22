// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _WORLDVIEW_H
#define _WORLDVIEW_H

#include "ConnectionTicket.h"
#include "Game.h"
#include "graphics/Drawables.h"
#include "ship/ShipViewController.h"
#include "View.h"

class Body;
class Camera;
class SpeedLines;
class TerrainBody;
class WeatherEffects;
class Game;

namespace Graphics {
	class RenderTarget;
}

enum VelIconType {
	V_PROGRADE,
	V_RETROGRADE,
	V_BURN
};

enum PlaneType {
	NONE,
	ROTATIONAL,
	PARENT
};

class WorldView : public View {
public:
	static void RegisterInputBindings();
	WorldView(Game *game);
	WorldView(const Json &jsonObj, Game *game);
	~WorldView() override;

	void Update() override;
	void Draw3D() override;
	void SaveToJson(Json &jsonObj) override;

	RefCountedPtr<CameraContext> GetCameraContext() const { return m_cameraContext; }
	void UpdateFov(float fov);

	ViewController *GetViewController() const { return m_viewController; }
	void SetViewController(ViewController *newView);

	std::unique_ptr<ShipViewController> shipView;

	int GetActiveWeapon() const;
	int CycleActiveWeaponGroup(int direction);

	std::tuple<double, double, double> CalculateHeadingPitchRoll(enum PlaneType);

	vector3d WorldSpaceToScreenSpace(const Body *body) const;
	vector3d WorldSpaceToScreenSpace(const vector3d &position) const;
	vector3d WorldDirToScreenSpace(const vector3d &direction) const;
	vector3d GetTargetIndicatorScreenPosition(const Body *body) const;
	vector3d CameraSpaceToScreenSpace(const vector3d &pos) const;

	void BeginCameraFrame() { m_frameOccludersCamFrame = FrameId::Invalid; m_cameraContext->BeginFrame(); };
	void EndCameraFrame() { m_frameOccludersCamFrame = FrameId::Invalid; m_cameraContext->EndFrame(); };

	bool ShouldShowLabels() { return m_labelsOn; }

	bool IsBodyOccludedByTerrainOrStation(const Body *targetBody) const;

	void SetSurfaceScanOverlay(const Body *body, bool active, float coverage, const std::string &grid);

	bool IsScreenshotMode() const { return m_screenshotMode; }
	bool ShouldSuppressEscMenu() const { return m_ssBlockEscMenuUntilUp || m_ssEscGraceFrames > 0; }
	void SetScreenshotMode(bool enable);

protected:
	void OnSwitchTo() override;
	void OnSwitchFrom() override;
	void DrawUIContents() override;

private:
	void InitObject();

	enum IndicatorSide {
		INDICATOR_HIDDEN,
		INDICATOR_ONSCREEN,
		INDICATOR_LEFT,
		INDICATOR_RIGHT,
		INDICATOR_TOP,
		INDICATOR_BOTTOM
	};

	struct Indicator {
		vector2f pos;
		vector2f realpos;
		IndicatorSide side;
		Indicator() :
			pos(0.0f, 0.0f),
			realpos(0.0f, 0.0f),
			side(INDICATOR_HIDDEN)
		{}
	};

	void UpdateProjectedObjects();
	void UpdateIndicator(Indicator &indicator, const vector3d &direction);
	void HideIndicator(Indicator &indicator);

	void OnToggleLabels();
	void OnDiscoveryScan();
	void OnToggleScreenshotMode();
	void UpdateScreenshotMode();
	void CaptureScreenshot();
	void BuildScreenshotContext(std::string &outHeader, std::string &outTelemetry) const;

	void DrawCombatTargetIndicator(const Indicator &target, const Indicator &lead, const Color &c);
	void DrawEdgeMarker(const Indicator &marker, const Color &c);
	void BuildFrameOccluders(FrameId camFrameId);
	void DrawSupercruiseShips();
	void DrawStarLensFlare();
	void DrawSupercruiseOverlays();
	void DrawSurfaceScanOverlay();
	void ApplyHyperspaceWarpPostProcess();

	struct FrameOccluder {
		const Body *body = nullptr;
		vector3d pos;
		double dist = 0.0;
		double radius = 0.0;
		double flareRadius = 0.0;
		double maxRadius = 0.0;
		matrix3x3d orientToCam = matrix3x3d::Identity;
		const TerrainBody *terrainBody = nullptr;
		bool isStar = false;
		bool isStation = false;
		bool insideThisStation = false;
	};
	std::vector<FrameOccluder> m_frameOccluders;
	bool m_insideOrbitalStation = false;
	FrameId m_frameOccludersCamFrame = FrameId::Invalid;
	Graphics::VertexArray m_flareQuadVerts{ Graphics::ATTRIB_POSITION | Graphics::ATTRIB_UV0 };
	float m_flareQuadW = 0.0f;
	float m_flareQuadH = 0.0f;

	struct SurfaceScanOverlay {
		const Body *body = nullptr;
		bool active = false;
		float coverage = 0.0f;
		std::string grid;
	} m_surfaceScan;

	/// Handler for "requestTimeAccelerationInc" event
	void OnRequestTimeAccelInc();
	/// Handler for "requestTimeAccelerationDec" event
	void OnRequestTimeAccelDec();
	void SelectBody(Body *, bool reselectIsDeselect);

	Game *m_game;
	ViewController *m_viewController;

	std::unique_ptr<SpeedLines> m_speedLines;
	std::unique_ptr<WeatherEffects> m_weatherEffects;

	bool m_labelsOn;
	int m_activeWeaponGroup = 0;

	ConnectionTicket m_onToggleHudModeCon;
	ConnectionTicket m_onIncTimeAccelCon;
	ConnectionTicket m_onDecTimeAccelCon;
	ConnectionTicket m_onDiscoveryScanCon;
	ConnectionTicket m_onScreenshotModeCon;

	RefCountedPtr<CameraContext> m_cameraContext;
	std::unique_ptr<Camera> m_camera;

	Indicator m_combatTargetIndicator;
	Indicator m_targetLeadIndicator;
	Indicator m_subsystemIndicator;

	std::unique_ptr<Graphics::Material> m_indicatorMat;
	Graphics::Drawables::Lines m_indicator;
	std::unique_ptr<Graphics::Material> m_scGlowMat;
	std::unique_ptr<Graphics::Material> m_lensFlareMat;
	std::unique_ptr<Graphics::Material> m_hyperWarpMat;
	std::unique_ptr<Graphics::RenderTarget> m_hyperResolveRT;
	float m_hyperBaseFov = 65.0f;

	// In-game Screenshot / Photo Mode state
	bool m_screenshotMode = false;
	Game::TimeAccel m_ssPrevTimeAccel = Game::TIMEACCEL_1X;
	float m_ssPrevFov = 65.0f;
	bool m_ssHideUI = false;
	bool m_ssOrbitMode = false;
	FrameId m_ssCamFrame = FrameId::Invalid;
	vector3d m_ssCamPos = vector3d::Zero;
	matrix3x3d m_ssCamOrient = matrix3x3d::Identity;
	matrix3x3d m_ssFreeRefOrient = matrix3x3d::Identity;
	double m_ssFreeYaw = 0.0;
	double m_ssFreePitch = 0.0;
	double m_ssOrbitDist = 50.0;
	double m_ssOrbitYaw = 0.0;
	double m_ssOrbitPitch = 0.25;
	float m_ssMoveSpeed = 25.0f;
	float m_ssFov = 65.0f;
	float m_ssRollDeg = 0.0f;
	int m_ssResMode = 0; // 0 = Scale, 1 = Preset
	int m_ssScaleIndex = 0; // 0=1x, 1=2x, 2=4x
	int m_ssPresetIndex = 0; // 0=1080p, 1=1440p, 2=4K, 3=8K
	bool m_ssIncludeLabel = true;
	bool m_ssIncludeTelemetry = true;
	bool m_ssIncludeOrbitalLabels = false;
	bool m_ssIncludeLogo = false;
	bool m_ssPendingCapture = false;
	bool m_ssIgnoreEscFirstFrame = false;
	bool m_ssBlockEscMenuUntilUp = false;
	int m_ssEscGraceFrames = 0;
	bool m_ssPrevHDown = false;
	bool m_ssPrevPDown = false;
	bool m_ssPrevEnterDown = false;
	std::string m_ssLastMsg;
	void *m_ssLogoTex = nullptr;
	int m_ssLogoTexH = 0;

	struct InputBinding : public Input::InputFrame {
		using InputFrame::InputFrame;

		Action *toggleHudMode;
		Action *increaseTimeAcceleration;
		Action *decreaseTimeAcceleration;
		Action *discoveryScan;
		Action *screenshotMode;

		void RegisterBindings() override;
	} InputBindings;
};

#endif /* _WORLDVIEW_H */
