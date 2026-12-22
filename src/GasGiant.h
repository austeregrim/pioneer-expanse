// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _GASGIANT_H
#define _GASGIANT_H

#include "BaseSphere.h"
#include "GasGiantJobs.h"
#include "JobQueue.h"
#include "vector3.h"

#include <deque>

namespace Graphics {
	class Renderer;
	class RenderTarget;
	class Texture;
} // namespace Graphics

class SystemBody;
class GasGiant;
class GasPatch;
class GasPatchContext;
class Camera;

namespace {
	class STextureFaceResult;
	class SGPUGenResult;
} // namespace

#define NUM_PATCHES 6

class GasGiant : public BaseSphere {
public:
	GasGiant(const SystemBody *body);
	virtual ~GasGiant();

	void Update() override;
	void Render(Graphics::Renderer *renderer, const matrix4x4d &modelView, vector3d campos, const float radius, const std::vector<Camera::Shadow> &shadows) override;

	double GetTerrainHeight(const vector3d &p) const final { return 0.0; }

	// in sbody radii
	double GetMaxFeatureHeight() const override { return 0.0; }

	void Reset() override;
	void EnsureInitialized() override;
	bool IsReadyToRender() const override { return m_surfaceTexture.Valid(); }
	bool HasFallbackVisual() const override { return m_surfaceTexture.Valid() || m_surfaceTextureSmall.Valid(); }

	static bool OnAddTextureFaceResult(uint64_t instanceId, GasGiantJobs::STextureFaceResult *res);
	static bool OnAddGPUGenResult(uint64_t instanceId, GasGiantJobs::SGPUGenResult *res);
	inline uint64_t GetInstanceId() const { return m_instanceId; }
	static void InitGasGiant();
	static void UninitGasGiant();
	static void UpdateAllGasGiants();
	static void OnChangeGasGiantsDetailLevel();

	static void CreateRenderTarget(const Uint16 width, const Uint16 height);
	static void SetRenderTargetCubemap(const Uint32, Graphics::Texture *, const bool unBind = true);
	static Graphics::RenderTarget *GetRenderTarget();

private:
	void BuildFirstPatches();
	void GenerateTexture();
	void InitAtmosphereProfile();
	bool AddTextureFaceResult(GasGiantJobs::STextureFaceResult *res);
	bool AddGPUGenResult(GasGiantJobs::SGPUGenResult *res);

	static RefCountedPtr<GasPatchContext> s_patchContext;
	static RefCountedPtr<GasPatchContext> s_thumbPatchContext;

	static Graphics::RenderTarget *s_renderTarget;

	std::unique_ptr<GasPatch> m_patches[NUM_PATCHES];

	bool m_hasTempCampos;
	vector3d m_tempCampos;

	void SetUpMaterials() override;
	RefCountedPtr<Graphics::Texture> m_surfaceTextureSmall;
	RefCountedPtr<Graphics::Texture> m_surfaceTexture;
	RefCountedPtr<Graphics::Texture> m_builtTexture;

	std::unique_ptr<Color[]> m_jobColorBuffers[NUM_PATCHES];
	Job::Handle m_job[NUM_PATCHES];
	bool m_hasJobRequest[NUM_PATCHES];

	Job::Handle m_gpuJob;
	bool m_hasGpuJobRequest;

	float m_timeDelay;
	bool m_isThumbnailOnly = false;
	int m_prebuiltGasThumbSize = 0;
	std::unique_ptr<Color[]> m_prebuiltGasFaces[NUM_PATCHES];

	vector3f m_ggParamsXYZ{ 0.0f, 0.0f, 0.5f }; // x: archetype (0=Jup,1=Sat,2=Ura,3=Nep), y: seed, z: turbulence
	float m_ggBandScale = 5.5f;               // w of ggParams: broad layer count
	vector3f m_ggStormXYZ{ 0.0f, -0.34f, 0.0f }; // x: stormStrength, y: primaryLat, z: primaryLon
	float m_ggStormStyle = 0.0f;                 // w of ggStormParams: 0=warm GRS, 0.5=pale oval, 1=dark spot
	vector3f m_ggOpticalZone{ 0.85f, 0.81f, 0.73f };
	float m_ggThermalGlow = 0.0f;
	vector3f m_ggOpticalBelt{ 0.64f, 0.52f, 0.42f };
	float m_ggOpticalContrast = 0.50f;
	vector3f m_ggSpectralHue{ 0.95f, 0.42f, 0.16f };
	float m_ggSudarskyClass = 1.0f;
	uint64_t m_instanceId;
};

#endif /* _GASGIANT_H */
