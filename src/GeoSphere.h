// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _GEOSPHERE_H
#define _GEOSPHERE_H

#include <SDL_stdinc.h>

#include "BaseSphere.h"
#include "Camera.h"
#include "JobQueue.h"
#include "core/Log.h"
#include "planet/WeatherSystem.h"
#include "vector3.h"

#include <deque>

namespace Graphics {
	class Renderer;
	class Texture;
}

class SystemBody;
class GeoPatch;
class GeoPatchContext;
class SQuadSplitRequest;
class SQuadSplitResult;
class SSingleSplitResult;

#define NUM_PATCHES 6

class GeoSphere : public BaseSphere {
public:
	GeoSphere(const SystemBody *body);
	virtual ~GeoSphere();

	void Update() override;
	void Render(Graphics::Renderer *renderer, const matrix4x4d &modelView, vector3d campos, const float radius, const std::vector<Camera::Shadow> &shadows) override;
	void RenderDeferredClouds(Graphics::Renderer *renderer) override;

	double GetTerrainHeight(const vector3d &p) const final
	{
		double h;
		m_terrain->GetHeights(&p, &h, 1);
#ifndef NDEBUG
		// XXX don't remove this. Fix your fractals instead
		// Fractals absolutely MUST return heights >= 0.0 (one planet radius)
		// otherwise atmosphere and other things break.
		if (h < 0.0) {
			Output("GetTerrainHeight({ %f, %f, %f }) returned %f\n", p.x, p.y, p.z, h);
			m_terrain->DebugDump();
			assert(h >= 0.0);
		}
#endif /* NDEBUG */
		return h;
	}

	static void InitGeoSphere();
	static void UninitGeoSphere();
	static void UpdateAllGeoSpheres();
	static void OnChangeGeoSphereDetailLevel();
	static bool OnAddQuadSplitResult(uint64_t instanceId, SQuadSplitResult *res);
	static bool OnAddSingleSplitResult(uint64_t instanceId, SSingleSplitResult *res);
	static void OnAddOrbitalDemResult(uint64_t instanceId, std::vector<uint8_t> &&pixels, int width, int height, int stage);
	inline uint64_t GetInstanceId() const { return m_instanceId; }

	enum DebugFlags : uint32_t { // <enum scope='GeoSphere' name=GeoSphereDebugFlags prefix=DEBUG_ public>
		DEBUG_NONE = 0x0,
		DEBUG_SORTGEOPATCHES = 0x1,
		DEBUG_WIREFRAME = 0x2,
		DEBUG_FACELABELS = 0x4
	};
	static void SetDebugFlags(Uint32 flags);
	static Uint32 GetDebugFlags();
	static void SetSuppressLODCapture(bool suppress);
	static void SetLODBias(double bias);
	static double GetLODBias();
	static void SetForceMaxDepth(int maxDepth);
	static int GetForceMaxDepth();
	static void SetThumbnailBakeMode(bool enabled);
	static bool IsThumbnailBakeMode();
	static void SetSurfaceScanRevealEnabled(bool enabled);
	static bool IsSurfaceScanRevealEnabled();
	static void SetAtmoToggleSweep(int mode, float lat);

	// in sbody radii
	double GetMaxFeatureHeight() const final { return m_terrain->GetMaxHeight(); }

	bool AddQuadSplitResult(SQuadSplitResult *res);
	bool AddSingleSplitResult(SSingleSplitResult *res);
	void ProcessSplitResults();

	void Reset() override;
	bool IsReadyToRender() const override { return m_initStage >= eDefaultUpdateState; }
	int GetSurfaceLoadStage() const override { return m_activeScanStage; }

	inline Sint32 GetMaxDepth() const { return m_maxDepth; }
	inline int GetProgressiveCoarseLevel() const { return m_progressiveCoarseLevel; }
	inline int GetProgressiveMaxDepth() const
	{
		if (m_progressiveCoarseLevel == 0 || m_progressiveCoarseLevel == 1)
			return 0;
		if (m_progressiveCoarseLevel == 2)
			return 1;
		return -1;
	}
	bool IsPreloadActive() const { return m_preloadActive; }
	const vector3d &GetPreloadCampos() const { return m_preloadCampos; }

	void AddQuadSplitRequest(double, SQuadSplitRequest *, GeoPatch *);

private:
	void UpdatePreloadState();
	void BuildFirstPatches();
	void CalculateMaxPatchDepth();
	inline vector3d GetColor(const vector3d &p, double height, const vector3d &norm) const
	{
		return m_terrain->GetColor(p, height, norm);
	}
	void ProcessQuadSplitRequests();

	std::unique_ptr<GeoPatch> m_patches[6];
	std::vector<std::pair<double, GeoPatch *>> m_visiblePatches;

	struct TDistanceRequest {
		TDistanceRequest(double dist, SQuadSplitRequest *pRequest, GeoPatch *pRequester) :
			mDistance(dist),
			mpRequest(pRequest),
			mpRequester(pRequester) {}
		double mDistance;
		SQuadSplitRequest *mpRequest;
		GeoPatch *mpRequester;
	};
	std::deque<TDistanceRequest> mQuadSplitRequests;

	static const uint32_t MAX_SPLIT_OPERATIONS = 128;
	std::deque<SQuadSplitResult *> mQuadSplitResults;
	std::deque<SSingleSplitResult *> mSingleSplitResults;

	bool m_hasTempCampos;
	vector3d m_tempCampos;
	Graphics::Frustum m_tempFrustum;
	bool m_preloadActive;
	vector3d m_preloadCampos;
	vector3d m_preloadDir;

	static RefCountedPtr<GeoPatchContext> s_patchContext;
	static RefCountedPtr<GeoPatchContext> s_thumbPatchContext;

	struct DeferredCloudState {
		bool valid = false;
		matrix4x4d trans = matrix4x4d::Identity;
		double planetRadM = 1000000.0;
		double atmTopM = 15000.0;
		double camLenD = 1.0;
		vector3d camDir = vector3d(0.0, 1.0, 0.0);
		double camAltM = 0.0;
		double localTerrainM = 0.0;
		double gameTime = 0.0;
		double atmo = 0.0;
		float coverage = 0.0f;
		float nearSurfaceWeight = 0.0f;
		float cloudFlashLevel = 0.0f;
		vector3f liveFlashCol = vector3f(1.0f);
		WeatherState weather{};
		LightningFlash flash{};
		vector3d flashStrikeDir = vector3d(0.0, 1.0, 0.0);
		vector3f atmoScanParams = vector3f(0.0f, -1.3f, 0.0f);
	};

	void SetUpMaterials() override;
	void CreateAtmosphereMaterial();
	void RenderClouds(Graphics::Renderer *renderer, const DeferredCloudState &state);
	void RequestProceduralDem();
	void UploadPendingDem(Graphics::Renderer *renderer);

	DeferredCloudState m_deferredCloudState;
	double m_lastCloudTime = -1.0;
	double m_lowerCloudDriftRad = 0.0;
	double m_upperCloudDriftRad = 0.0;
	double m_lowerCloudMorph = 0.0;
	double m_upperCloudMorph = 0.0;

	RefCountedPtr<Graphics::Texture> m_texHi;
	RefCountedPtr<Graphics::Texture> m_texLo;
	RefCountedPtr<Graphics::Texture> m_texOceanSwell;
	RefCountedPtr<Graphics::Texture> m_texOceanChop;
	RefCountedPtr<Graphics::Texture> m_texTerrainRegolith;
	RefCountedPtr<Graphics::Texture> m_texTerrainCliff;
	RefCountedPtr<Graphics::Texture> m_texTerrainIce;
	RefCountedPtr<Graphics::Texture> m_texDemDetail;
	RefCountedPtr<Graphics::Texture> m_texStrataLut;
	float m_strataInvPeriodM = 0.01f;
	float m_strataStrength = 0.0f;
	float m_strataRelief = 0.0f;
	float m_strataEnabled = 0.0f;
	bool m_hasDemDetail = false;
	bool m_isThumbnailOnly = false;
	float m_demTexelRad = 0.00307f;
	float m_demFadeIn = 1.0f;
	int m_demStage = 0; // 0=none, 1=128x64, 2=512x256, 3=final
	int m_pendingDemStage = 0;
	int m_curDemH = 64;
	int m_progressiveCoarseLevel = -1;
	int m_pixRevealStep = 0;       // 0..6 = discrete pixel steps (10..156), 7 = N->S surface holo sweep, 8 = N->S atmo holo sweep, 9 = complete
	float m_pixStepTimer = 0.0f;
	float m_scanSweepLat = 1.045f; // normalized latitude [+1.045 North Pole .. -1.27 South Pole]
	float m_atmoSweepLat = 1.045f; // normalized latitude for atmosphere N->S holo reveal sweep
	float m_sweepBasePixSteps = 108.0f;
	int m_activeScanStage = 0;
	bool m_demJobPending = false;
	Job::Handle m_demJob;
	std::vector<uint8_t> m_pendingDemPixels;
	int m_pendingDemW = 0;
	int m_pendingDemH = 0;
	RefCountedPtr<Graphics::Material> m_cloudMaterial;
	RefCountedPtr<Graphics::Material> m_cloudInsideMaterial;
	RefCountedPtr<Graphics::Material> m_cloudAboveMaterial;
	RefCountedPtr<Graphics::Material> m_cloudAboveInsideMaterial;

	enum EGSInitialisationStage {
		eBuildFirstPatches = 0,
		eRequestedFirstPatches,
		eReceivedFirstPatches,
		eDefaultUpdateState
	};
	EGSInitialisationStage m_initStage;

	Sint32 m_maxDepth;
	uint64_t m_instanceId;
};

#endif /* _GEOSPHERE_H */
