// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "GeoSphere.h"

#include "Body.h"
#include "Frame.h"
#include "Game.h"
#include "GameConfig.h"
#include "GeoPatch.h"
#include "GeoPatchContext.h"
#include "GeoPatchJobs.h"
#include "ObjectViewerView.h"
#include "Pi.h"
#include "Player.h"
#include "RefCounted.h"
#include "Ship.h"
#include "galaxy/AtmosphereParameters.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "planet/WeatherSystem.h"
#include "graphics/Drawables.h"
#include "graphics/Frustum.h"
#include "graphics/Graphics.h"
#include "graphics/Material.h"
#include "graphics/RenderState.h"
#include "graphics/Renderer.h"
#include "graphics/Texture.h"
#include "graphics/TextureBuilder.h"
#include "graphics/Types.h"
#include "graphics/VertexArray.h"
#include "perlin.h"
#include "utils.h"
#include "vcacheopt/vcacheopt.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>

RefCountedPtr<GeoPatchContext> GeoSphere::s_patchContext;
RefCountedPtr<GeoPatchContext> GeoSphere::s_thumbPatchContext;

static const int detail_edgeLen[5] = {
	9, 9, 17, 17, 17
};

static const double detail_targetTriLength[5] = { 80.0, 48.0, 24.0, 12.0, 6.0 };
static std::vector<GeoSphere *> s_allGeospheres;
static std::atomic<uint64_t> s_nextGeoSphereId{ 1 };
static Uint32 s_debugFlags = GeoSphere::DebugFlags::DEBUG_NONE;

void GeoSphere::InitGeoSphere()
{
	s_patchContext.Reset(new GeoPatchContext(detail_edgeLen[Pi::detail.planets > 4 ? 4 : Pi::detail.planets]));
	s_thumbPatchContext.Reset(new GeoPatchContext(9));
}

static RefCountedPtr<Graphics::Texture> s_cloudNoiseTex;
static RefCountedPtr<Graphics::Texture> s_dummyDemTex;
static RefCountedPtr<Graphics::Texture> s_dummyStrataTex;

static Graphics::Texture *GetOrCreateDummyStrataTexture(Graphics::Renderer *r)
{
	if (s_dummyStrataTex.Valid() || !r)
		return s_dummyStrataTex.Get();
	std::vector<uint8_t> px(size_t(4 * 4 * 4), 128);
	const vector3f sz(4.0f, 4.0f, 0.0f);
	const Graphics::TextureDescriptor desc(
		Graphics::TEXTURE_RGBA_8888, sz, Graphics::LINEAR_REPEAT,
		false, false, false, 0, Graphics::TEXTURE_2D);
	s_dummyStrataTex.Reset(r->CreateTexture(desc));
	if (s_dummyStrataTex.Valid())
		s_dummyStrataTex->Update(px.data(), sz, Graphics::TEXTURE_RGBA_8888);
	return s_dummyStrataTex.Get();
}

static Graphics::Texture *GetOrCreateDummyDemTexture(Graphics::Renderer *r)
{
	if (s_dummyDemTex.Valid() || !r)
		return s_dummyDemTex.Get();
	const uint8_t px[4] = { 128, 128, 128, 128 };
	const vector3f sz(1.0f, 1.0f, 0.0f);
	const Graphics::TextureDescriptor desc(
		Graphics::TEXTURE_RGBA_8888, sz, Graphics::LINEAR_REPEAT,
		false, false, false, 0, Graphics::TEXTURE_2D);
	s_dummyDemTex.Reset(r->CreateTexture(desc));
	if (s_dummyDemTex.Valid())
		s_dummyDemTex->Update(px, sz, Graphics::TEXTURE_RGBA_8888);
	return s_dummyDemTex.Get();
}

static void PackDemHeightGridToRGBA8(
	const double *heightsM,
	int outW,
	int outH,
	double planetRadM,
	bool clampSeaToZero,
	std::vector<uint8_t> &outPixels,
	bool isProcedural = false)
{
	// 2nd-98th percentile elevation bounds & 95th percentile gradient for adaptive slope gain
	std::vector<double> samples;
	samples.reserve(4096);
	std::vector<double> grads;
	grads.reserve(4096);

	const int sStepX = std::max(1, outW / 64);
	const int sStepY = std::max(1, outH / 64);
	const double dLatM = (M_PI * planetRadM) / double(outH);

	auto idxAt = [outW, outH](int x, int y) -> size_t {
		const int wx = ((x % outW) + outW) % outW;
		const int cy = std::clamp(y, 0, outH - 1);
		return size_t(cy) * size_t(outW) + size_t(wx);
	};

	for (int sy = 0; sy < outH; sy += sStepY) {
		const double lat = (double(sy) + 0.5) / double(outH) * M_PI - 0.5 * M_PI;
		const double dLonM = std::max(dLatM * 0.20, (2.0 * M_PI * planetRadM * std::cos(lat)) / double(outW));
		for (int sx = 0; sx < outW; sx += sStepX) {
			const double hC = heightsM[idxAt(sx, sy)];
			if (clampSeaToZero && hC <= 1e-4)
				continue;
			samples.push_back(hC);
			const double hL = heightsM[idxAt(sx - 1, sy)];
			const double hR = heightsM[idxAt(sx + 1, sy)];
			const double hU = heightsM[idxAt(sx, sy - 1)];
			const double hD = heightsM[idxAt(sx, sy + 1)];
			const double sE = (hR - hL) / (2.0 * dLonM);
			const double sN = (hU - hD) / (2.0 * dLatM);
			grads.push_back(std::hypot(sE, sN));
		}
	}

	if (samples.empty()) {
		for (int sy = 0; sy < outH; sy += sStepY) {
			for (int sx = 0; sx < outW; sx += sStepX) {
				samples.push_back(heightsM[idxAt(sx, sy)]);
			}
		}
	}

	std::sort(samples.begin(), samples.end());
	const double hMin = samples.empty() ? 0.0 : samples[samples.size() * 2 / 100];
	const double hMax = samples.empty() ? 1000.0 : samples[std::min(samples.size() - 1, samples.size() * 98 / 100)];
	const double hSpan = std::max(hMax - hMin, 1.0);

	std::sort(grads.begin(), grads.end());
	const double gradP95 = grads.empty() ? 0.20 : grads[std::min(grads.size() - 1, grads.size() * 95 / 100)];
	const double slopeGain = isProcedural
		? Clamp(0.55 / std::max(gradP95, 0.14), 1.15, 2.8)
		: Clamp(0.82 / std::max(gradP95, 0.015), 2.2, 11.0);

	outPixels.resize(size_t(outW * outH * 4));
	for (int y = 0; y < outH; ++y) {
		const double lat = (double(y) + 0.5) / double(outH) * M_PI - 0.5 * M_PI;
		const double dLonM = std::max(dLatM * 0.20, (2.0 * M_PI * planetRadM * std::cos(lat)) / double(outW));

		for (int x = 0; x < outW; ++x) {
			const size_t idx = size_t(y * outW + x) * 4;
			const double hC = heightsM[idxAt(x, y)];
			if (clampSeaToZero && hC <= 1e-4) {
				outPixels[idx + 0] = 128;
				outPixels[idx + 1] = 128;
				outPixels[idx + 2] = 128;
				outPixels[idx + 3] = 128;
				continue;
			}

			const double hL = heightsM[idxAt(x - 1, y)];
			const double hR = heightsM[idxAt(x + 1, y)];
			const double hU = heightsM[idxAt(x, y - 1)]; // North (-y in equirectangular)
			const double hD = heightsM[idxAt(x, y + 1)]; // South (+y)

			const double slopeE = (hR - hL) / (2.0 * dLonM);
			const double slopeN = (hU - hD) / (2.0 * dLatM);
			const double elevN = Clamp((hC - hMin) / hSpan, 0.0, 1.0);
			const double rim = Clamp(0.5 + (hC - 0.25 * (hL + hR + hU + hD)) / std::max(hSpan * 0.055, 1.0), 0.0, 1.0);

			outPixels[idx + 0] = uint8_t(Clamp((Clamp(slopeE * slopeGain, -1.0, 1.0) * 0.5 + 0.5) * 255.0 + 0.5, 0.0, 255.0));
			outPixels[idx + 1] = uint8_t(Clamp((Clamp(slopeN * slopeGain, -1.0, 1.0) * 0.5 + 0.5) * 255.0 + 0.5, 0.0, 255.0));
			outPixels[idx + 2] = uint8_t(Clamp(elevN * 255.0 + 0.5, 0.0, 255.0));
			outPixels[idx + 3] = uint8_t(Clamp(rim * 255.0 + 0.5, 0.0, 255.0));
		}
	}
}

namespace {
	std::atomic<int> s_activeDemJobs{ 0 };

	class OrbitalDemJob : public Job {
	public:
		OrbitalDemJob(uint64_t instanceId, Terrain *terrain, int width, int height, double planetRadius, bool hasWater, int stage) :
			m_instanceId(instanceId),
			m_terrain(terrain),
			m_width(width),
			m_height(height),
			m_planetRadius(std::max(planetRadius, 1000.0)),
			m_hasWater(hasWater),
			m_stage(stage)
		{
			s_activeDemJobs.fetch_add(1, std::memory_order_relaxed);
		}

		~OrbitalDemJob() override
		{
			s_activeDemJobs.fetch_sub(1, std::memory_order_relaxed);
		}

		void OnRun() override
		{
			if (m_cancel.load(std::memory_order_relaxed) || !m_terrain)
				return;

			std::vector<double> heightsM(size_t(m_width * m_height));
			if (m_terrain->HasHeightMap()) {
				const int srcW = m_terrain->GetHeightMapWidth();
				const int srcH = m_terrain->GetHeightMapHeight();
				if (srcW <= 0 || srcH <= 0)
					return;

				for (int y = 0; y < m_height; ++y) {
					if (m_cancel.load(std::memory_order_relaxed))
						return;
					const int srcY = (y * srcH) / m_height;
					for (int x = 0; x < m_width; ++x) {
						const int srcX = (x * srcW) / m_width;
						double hM = m_terrain->GetHeightMapPixelMeters(srcX, srcY);
						if (m_hasWater && hM < 0.0)
							hM = 0.0;
						heightsM[size_t(y * m_width + x)] = hM;
					}
				}

				if (m_cancel.load(std::memory_order_relaxed))
					return;

				PackDemHeightGridToRGBA8(heightsM.data(), m_width, m_height, m_planetRadius, m_hasWater, m_pixels, false);
			} else {
				std::vector<vector3d> rowDirs(static_cast<size_t>(m_width));
				std::vector<double> rowHeights(static_cast<size_t>(m_width));

				for (int y = 0; y < m_height; ++y) {
					if (m_cancel.load(std::memory_order_relaxed))
						return;

					const double v = (double(y) + 0.5) / double(m_height);
					const double lat = v * M_PI - 0.5 * M_PI;
					const double cosLat = std::cos(lat);
					const double sinLat = std::sin(lat);

					for (int x = 0; x < m_width; ++x) {
						const double u = (double(x) + 0.5) / double(m_width);
						const double lon = u * 2.0 * M_PI - M_PI;
						rowDirs[size_t(x)] = vector3d(cosLat * std::sin(lon), -sinLat, cosLat * std::cos(lon));
					}

					m_terrain->GetHeights(rowDirs.data(), rowHeights.data(), size_t(m_width));
					for (int x = 0; x < m_width; ++x) {
						double hM = rowHeights[size_t(x)] * m_planetRadius;
						if (m_hasWater && hM < 0.0)
							hM = 0.0;
						heightsM[size_t(y * m_width + x)] = hM;
					}
				}

				if (m_cancel.load(std::memory_order_relaxed))
					return;

				PackDemHeightGridToRGBA8(heightsM.data(), m_width, m_height, m_planetRadius, m_hasWater, m_pixels, true);
			}
		}

		void OnFinish() override
		{
			if (!m_cancel.load(std::memory_order_relaxed) && !m_pixels.empty()) {
				GeoSphere::OnAddOrbitalDemResult(m_instanceId, std::move(m_pixels), m_width, m_height, m_stage);
			}
		}

		void OnCancel() override
		{
			m_cancel.store(true, std::memory_order_relaxed);
		}

	private:
		uint64_t m_instanceId;
		RefCountedPtr<Terrain> m_terrain;
		int m_width;
		int m_height;
		double m_planetRadius;
		bool m_hasWater;
		int m_stage;
		std::atomic<bool> m_cancel{ false };
		std::vector<uint8_t> m_pixels;
	};
} // namespace

static uint32_t CloudHash2D(int ix, int iy, int period, uint32_t seed)
{
	int wx = ix % period;
	if (wx < 0)
		wx += period;
	int wy = iy % period;
	if (wy < 0)
		wy += period;
	uint32_t h = uint32_t(wx) * 0x9E3779B1u ^ uint32_t(wy) * 0x85EBCA77u ^ seed;
	h ^= h >> 16;
	h *= 0x7FEB352Du;
	h ^= h >> 15;
	h *= 0x846CA68Bu;
	h ^= h >> 16;
	return h;
}

static double CloudHashUnit2D(int ix, int iy, int period, uint32_t seed)
{
	return double(CloudHash2D(ix, iy, period, seed) >> 8) * (1.0 / 16777216.0);
}

static double CloudPeriodicValue2D(double u, double v, int period, uint32_t seed)
{
	const double x = u * double(period);
	const double y = v * double(period);
	const int ix = int(std::floor(x));
	const int iy = int(std::floor(y));
	const double fx = x - double(ix);
	const double fy = y - double(iy);
	const double sx = fx * fx * fx * (fx * (fx * 6.0 - 15.0) + 10.0);
	const double sy = fy * fy * fy * (fy * (fy * 6.0 - 15.0) + 10.0);

	const double n00 = CloudHashUnit2D(ix, iy, period, seed);
	const double n10 = CloudHashUnit2D(ix + 1, iy, period, seed);
	const double n01 = CloudHashUnit2D(ix, iy + 1, period, seed);
	const double n11 = CloudHashUnit2D(ix + 1, iy + 1, period, seed);

	const double nx0 = n00 + (n10 - n00) * sx;
	const double nx1 = n01 + (n11 - n01) * sx;
	return nx0 + (nx1 - nx0) * sy;
}

static double CloudPeriodicWorleyInv2D(double u, double v, int period, uint32_t seed)
{
	const double x = u * double(period);
	const double y = v * double(period);
	const int ix = int(std::floor(x));
	const int iy = int(std::floor(y));
	const double fx = x - double(ix);
	const double fy = y - double(iy);

	double minDistSq = 2.0;
	for (int dy = -1; dy <= 1; ++dy) {
		for (int dx = -1; dx <= 1; ++dx) {
			const uint32_t h1 = CloudHash2D(ix + dx, iy + dy, period, seed);
			const uint32_t h2 = CloudHash2D(ix + dx, iy + dy, period, seed ^ 0xA511E9B3u);
			const double jx = double(h1 >> 8) * (1.0 / 16777216.0);
			const double jy = double(h2 >> 8) * (1.0 / 16777216.0);
			const double rx = double(dx) + jx - fx;
			const double ry = double(dy) + jy - fy;
			const double d2 = rx * rx + ry * ry;
			if (d2 < minDistSq)
				minDistSq = d2;
		}
	}
	const double d = std::sqrt(minDistSq);
	return Clamp(1.0 - d * 1.15, 0.0, 1.0);
}

static Graphics::Texture *GetOrCreateCloudNoiseTexture(Graphics::Renderer *r)
{
	if (s_cloudNoiseTex.Valid() || !r)
		return s_cloudNoiseTex.Get();

	constexpr int TEX_SIZE = 256;
	std::vector<uint8_t> pixels(size_t(TEX_SIZE * TEX_SIZE * 4));

	for (int py = 0; py < TEX_SIZE; ++py) {
		const double v = double(py) / double(TEX_SIZE);
		for (int px = 0; px < TEX_SIZE; ++px) {
			const double u = double(px) / double(TEX_SIZE);

			// 4-octave periodic Perlin/value FBM
			const double p4 = CloudPeriodicValue2D(u, v, 4, 0x11A3B1u);
			const double p8 = CloudPeriodicValue2D(u, v, 8, 0x22C5D3u);
			const double p16 = CloudPeriodicValue2D(u, v, 16, 0x33E7F5u);
			const double p32 = CloudPeriodicValue2D(u, v, 32, 0x440917u);
			const double perlinFbm = (0.50 * p4 + 0.26 * p8 + 0.15 * p16 + 0.09 * p32);

			// 4-octave periodic inverted Worley cauliflower FBM
			const double w4 = CloudPeriodicWorleyInv2D(u, v, 4, 0x551234u);
			const double w8 = CloudPeriodicWorleyInv2D(u, v, 8, 0x665678u);
			const double w16 = CloudPeriodicWorleyInv2D(u, v, 16, 0x779ABCu);
			const double w32 = CloudPeriodicWorleyInv2D(u, v, 32, 0x88DEF0u);

			const double worley3 = (0.54 * w4 + 0.30 * w8 + 0.16 * w16);
			const double worley4 = (0.50 * w4 + 0.27 * w8 + 0.15 * w16 + 0.08 * w32);

			// R: Nubis-style Perlin-Worley cumulus base shape
			const double lo = -(1.0 - worley3);
			const double pw = Clamp((perlinFbm - lo) / std::max(1.0 - lo, 1e-4), 0.0, 1.0);
			const double rChan = Clamp(pw * 0.85 + worley3 * 0.15, 0.0, 1.0);

			// G: Inverted Worley cauliflower domes
			const double gChan = worley4;

			// B: High-frequency wispy erosion
			const double wHi = 0.56 * w8 + 0.29 * w16 + 0.15 * w32;
			const double pHi = 0.60 * p16 + 0.40 * p32;
			const double bChan = Clamp(wHi * 0.65 + pHi * 0.35, 0.0, 1.0);

			// A: Anisotropic fibrous cirrus streaks (4x16 periodic domain + gentle shear)
			const double shear = (CloudPeriodicValue2D(u, v, 4, 0x993377u) - 0.5) * 0.14;
			const double uShear = u + shear;
			const double c0 = CloudPeriodicValue2D(uShear, v, 4, 0xAA4411u);
			const double c1 = CloudPeriodicValue2D(uShear * 2.0, v * 4.0, 8, 0xBB5522u);
			const double c2 = CloudPeriodicValue2D(uShear * 4.0, v * 8.0, 16, 0xCC6633u);
			const double cFibers = 0.48 * c0 + 0.34 * c1 + 0.18 * c2;
			const double ridge = 1.0 - std::abs(cFibers * 2.0 - 1.0);
			const double aChan = Clamp(cFibers * 0.58 + ridge * ridge * 0.42, 0.0, 1.0);

			const size_t idx = size_t(py * TEX_SIZE + px) * 4;
			pixels[idx + 0] = uint8_t(Clamp(rChan * 255.0 + 0.5, 0.0, 255.0));
			pixels[idx + 1] = uint8_t(Clamp(gChan * 255.0 + 0.5, 0.0, 255.0));
			pixels[idx + 2] = uint8_t(Clamp(bChan * 255.0 + 0.5, 0.0, 255.0));
			pixels[idx + 3] = uint8_t(Clamp(aChan * 255.0 + 0.5, 0.0, 255.0));
		}
	}

	const vector3f texSize{ static_cast<float>(TEX_SIZE), static_cast<float>(TEX_SIZE), 0.0f };
	const Graphics::TextureDescriptor desc(
		Graphics::TEXTURE_RGBA_8888, texSize, Graphics::LINEAR_REPEAT,
		true, false, false, 0, Graphics::TEXTURE_2D);
	s_cloudNoiseTex.Reset(r->CreateTexture(desc));
	if (s_cloudNoiseTex.Valid()) {
		s_cloudNoiseTex->Update(pixels.data(), texSize, Graphics::TEXTURE_RGBA_8888);
	}
	return s_cloudNoiseTex.Get();
}

void GeoSphere::UninitGeoSphere()
{
	s_cloudNoiseTex.Reset();
	s_dummyDemTex.Reset();
	s_dummyStrataTex.Reset();
	assert(s_patchContext.Unique());
	s_patchContext.Reset();
	s_thumbPatchContext.Reset();
}

static void print_info(const SystemBody *sbody, const Terrain *terrain)
{
	Log::Verbose(
		"Geosphere Init for {}:\n" \
		"\theight fractal: {}\n" \
		"\tcolour fractal: {}\n" \
		"\tseed: {}\n",
		sbody->GetName(), terrain->GetHeightFractalName(), terrain->GetColorFractalName(), sbody->GetSeed());
}

static bool s_suppressLODCapture = false;
static double s_lodBias = 1.0;
static int s_forceMaxDepth = -1;
static bool s_thumbnailBakeMode = false;
static bool s_surfaceScanRevealEnabled = false;
static int s_atmoToggleMode = 0;
static float s_atmoToggleLat = -1.3f;

void GeoSphere::SetSuppressLODCapture(bool suppress)
{
	s_suppressLODCapture = suppress;
}

void GeoSphere::SetLODBias(double bias)
{
	s_lodBias = Clamp(bias, 0.25, 4.0);
}

double GeoSphere::GetLODBias()
{
	return s_lodBias;
}

void GeoSphere::SetForceMaxDepth(int maxDepth)
{
	s_forceMaxDepth = maxDepth;
}

int GeoSphere::GetForceMaxDepth()
{
	return s_forceMaxDepth;
}

void GeoSphere::SetThumbnailBakeMode(bool enabled)
{
	s_thumbnailBakeMode = enabled;
}

bool GeoSphere::IsThumbnailBakeMode()
{
	return s_thumbnailBakeMode;
}

void GeoSphere::SetSurfaceScanRevealEnabled(bool enabled)
{
	s_surfaceScanRevealEnabled = enabled;
}

bool GeoSphere::IsSurfaceScanRevealEnabled()
{
	return s_surfaceScanRevealEnabled;
}

void GeoSphere::SetAtmoToggleSweep(int mode, float lat)
{
	s_atmoToggleMode = mode;
	s_atmoToggleLat = lat;
}

// static
void GeoSphere::UpdateAllGeoSpheres()
{
	PROFILE_SCOPED()
	for (std::vector<GeoSphere *>::iterator i = s_allGeospheres.begin(); i != s_allGeospheres.end(); ++i) {
		(*i)->Update();
	}
}

// static
void GeoSphere::OnChangeGeoSphereDetailLevel()
{
	s_patchContext.Reset(new GeoPatchContext(detail_edgeLen[Pi::detail.planets > 4 ? 4 : Pi::detail.planets]));

	// reinit the geosphere terrain data
	for (std::vector<GeoSphere *>::iterator i = s_allGeospheres.begin(); i != s_allGeospheres.end(); ++i) {
		// clearout anything we don't need
		(*i)->Reset();

		// reinit the terrain with the new settings
		(*i)->m_terrain.Reset(Terrain::InstanceTerrain((*i)->GetSystemBody()));
		print_info((*i)->GetSystemBody(), (*i)->m_terrain.Get());

		// Reload the surface and atmosphere material (scattering option)
		if ((*i)->m_surfaceMaterial.Valid()) {
			(*i)->SetUpMaterials();
		}
	}
}

//static
bool GeoSphere::OnAddQuadSplitResult(uint64_t instanceId, SQuadSplitResult *res)
{
	// Find the exact GeoSphere instance that requested this split result
	for (GeoSphere *gs : s_allGeospheres) {
		if (gs && gs->GetInstanceId() == instanceId) {
			gs->AddQuadSplitResult(res);
			return true;
		}
	}
	// GeoSphere not found to return the data to, cancel and delete it instead
	if (res) {
		res->OnCancel();
		delete res;
	}
	return false;
}

//static
bool GeoSphere::OnAddSingleSplitResult(uint64_t instanceId, SSingleSplitResult *res)
{
	// Find the exact GeoSphere instance that requested this split result
	for (GeoSphere *gs : s_allGeospheres) {
		if (gs && gs->GetInstanceId() == instanceId) {
			gs->AddSingleSplitResult(res);
			return true;
		}
	}
	// GeoSphere not found to return the data to, cancel and delete it instead
	if (res) {
		res->OnCancel();
		delete res;
	}
	return false;
}

//static
void GeoSphere::OnAddOrbitalDemResult(uint64_t instanceId, std::vector<uint8_t> &&pixels, int width, int height, int stage)
{
	for (GeoSphere *gs : s_allGeospheres) {
		if (gs && gs->GetInstanceId() == instanceId) {
			gs->m_pendingDemPixels = std::move(pixels);
			gs->m_pendingDemW = width;
			gs->m_pendingDemH = height;
			gs->m_pendingDemStage = stage;
			gs->m_demJobPending = false;
			return;
		}
	}
}

//static
void GeoSphere::SetDebugFlags(Uint32 flags)
{
	s_debugFlags = flags;
}

//static
Uint32 GeoSphere::GetDebugFlags()
{
	return s_debugFlags;
}

void GeoSphere::Reset()
{
	{
		std::deque<SSingleSplitResult *>::iterator iter = mSingleSplitResults.begin();
		while (iter != mSingleSplitResults.end()) {
			// finally pass SplitResults
			SSingleSplitResult *psr = (*iter);
			assert(psr);

			psr->OnCancel();

			// tidyup
			delete psr;

			// Next!
			++iter;
		}
		mSingleSplitResults.clear();
	}

	{
		std::deque<SQuadSplitResult *>::iterator iter = mQuadSplitResults.begin();
		while (iter != mQuadSplitResults.end()) {
			// finally pass SplitResults
			SQuadSplitResult *psr = (*iter);
			assert(psr);

			psr->OnCancel();

			// tidyup
			delete psr;

			// Next!
			++iter;
		}
		mQuadSplitResults.clear();
	}

	for (int p = 0; p < NUM_PATCHES; p++) {
		// delete patches
		if (m_patches[p]) {
			m_patches[p].reset();
		}
	}

	CalculateMaxPatchDepth();

	m_visiblePatches.reserve(1024);

	m_preloadActive = false;
	m_initStage = eBuildFirstPatches;

	m_demJob = Job::Handle();
	m_demJobPending = false;
	m_pendingDemPixels.clear();
	m_pendingDemW = 0;
	m_pendingDemH = 0;
	m_texDemDetail.Reset();
	m_hasDemDetail = false;
	m_demStage = 0;
	m_pendingDemStage = 0;
	m_curDemH = 64;
	m_progressiveCoarseLevel = -1;
	m_pixRevealStep = 0;
	m_pixStepTimer = 0.0f;
	m_scanSweepLat = 1.045f;
	m_atmoSweepLat = 1.045f;
	m_sweepBasePixSteps = 108.0f;
	m_activeScanStage = 0;
	if (m_surfaceMaterial.Valid()) {
		m_surfaceMaterial->SetTexture("demDetailTex"_hash, GetOrCreateDummyDemTexture(Pi::renderer));
	}
}

GeoSphere::GeoSphere(const SystemBody *body) :
	BaseSphere(body),
	m_hasTempCampos(false),
	m_tempCampos(0.0),
	m_tempFrustum(800, 600, 0.5, 1.0, 1000.0),
	m_preloadActive(false),
	m_preloadCampos(0.0),
	m_preloadDir(0.0),
	m_isThumbnailOnly(s_thumbnailBakeMode),
	m_initStage(eBuildFirstPatches),
	m_maxDepth(0),
	m_instanceId(s_nextGeoSphereId.fetch_add(1, std::memory_order_relaxed))
{
	print_info(body, m_terrain.Get());

	s_allGeospheres.emplace_back(this);

	CalculateMaxPatchDepth();

	m_visiblePatches.reserve(1024);

	if (Pi::config->Int("SortGeoPatches") == 0) {
		SetDebugFlags(GetDebugFlags() & ~DebugFlags::DEBUG_SORTGEOPATCHES);
	} else {
		SetDebugFlags(GetDebugFlags() | DebugFlags::DEBUG_SORTGEOPATCHES);
	}

	//SetUpMaterials is not called until first Render since light count is zero :)
}

GeoSphere::~GeoSphere()
{
	// update thread should not be able to access us now, so we can safely continue to delete
	assert(std::count(s_allGeospheres.begin(), s_allGeospheres.end(), this) == 1);
	s_allGeospheres.erase(std::find(s_allGeospheres.begin(), s_allGeospheres.end(), this));
}

bool GeoSphere::AddQuadSplitResult(SQuadSplitResult *res)
{
	bool result = false;
	assert(res);
	assert(mQuadSplitResults.size() < MAX_SPLIT_OPERATIONS);
	if (mQuadSplitResults.size() < MAX_SPLIT_OPERATIONS) {
		mQuadSplitResults.emplace_back(res);
		result = true;
	}
	return result;
}

bool GeoSphere::AddSingleSplitResult(SSingleSplitResult *res)
{
	bool result = false;
	assert(res);
	assert(mSingleSplitResults.size() < MAX_SPLIT_OPERATIONS);
	if (mSingleSplitResults.size() < MAX_SPLIT_OPERATIONS) {
		mSingleSplitResults.emplace_back(res);
		result = true;
	}
	return result;
}

void GeoSphere::ProcessSplitResults()
{
	PROFILE_SCOPED()
	// now handle the single split results that define the base level of the quad tree
	{
		std::deque<SSingleSplitResult *>::iterator iter = mSingleSplitResults.begin();
		while (iter != mSingleSplitResults.end()) {
			// finally pass SplitResults
			SSingleSplitResult *psr = (*iter);
			assert(psr);

			const int32_t faceIdx = psr->face();
			if (m_patches[faceIdx]) {
				m_patches[faceIdx]->ReceiveHeightmap(psr);
			} else {
				psr->OnCancel();
			}

			// tidyup
			delete psr;

			// Next!
			++iter;
		}
		mSingleSplitResults.clear();
	}

	// now handle the quad split results
	{
		std::deque<SQuadSplitResult *>::iterator iter = mQuadSplitResults.begin();
		while (iter != mQuadSplitResults.end()) {
			// finally pass SplitResults
			SQuadSplitResult *psr = (*iter);
			assert(psr);

			const int32_t faceIdx = psr->face();
			if (m_patches[faceIdx]) {
				m_patches[faceIdx]->ReceiveHeightmaps(psr);
			} else {
				psr->OnCancel();
			}

			// tidyup
			delete psr;

			// Next!
			++iter;
		}
		mQuadSplitResults.clear();
	}
}

void GeoSphere::BuildFirstPatches()
{
	PROFILE_SCOPED()
	assert(!m_patches[0]);
	if (m_patches[0])
		return;

	CalculateMaxPatchDepth();

	// generate root face patches of the cube/sphere
	static const vector3d p1 = (vector3d(1, 1, 1)).Normalized();
	static const vector3d p2 = (vector3d(-1, 1, 1)).Normalized();
	static const vector3d p3 = (vector3d(-1, -1, 1)).Normalized();
	static const vector3d p4 = (vector3d(1, -1, 1)).Normalized();
	static const vector3d p5 = (vector3d(1, 1, -1)).Normalized();
	static const vector3d p6 = (vector3d(-1, 1, -1)).Normalized();
	static const vector3d p7 = (vector3d(-1, -1, -1)).Normalized();
	static const vector3d p8 = (vector3d(1, -1, -1)).Normalized();

	const uint64_t maxShiftDepth = GeoPatchID::MAX_SHIFT_DEPTH;
	const RefCountedPtr<GeoPatchContext> &ctx = (m_isThumbnailOnly && s_thumbPatchContext.Valid()) ? s_thumbPatchContext : s_patchContext;

	m_patches[0].reset(new GeoPatch(ctx, this, p1, p2, p3, p4, 0, (0ULL << maxShiftDepth)));
	m_patches[1].reset(new GeoPatch(ctx, this, p4, p3, p7, p8, 0, (1ULL << maxShiftDepth)));
	m_patches[2].reset(new GeoPatch(ctx, this, p1, p4, p8, p5, 0, (2ULL << maxShiftDepth)));
	m_patches[3].reset(new GeoPatch(ctx, this, p2, p1, p5, p6, 0, (3ULL << maxShiftDepth)));
	m_patches[4].reset(new GeoPatch(ctx, this, p3, p2, p6, p7, 0, (4ULL << maxShiftDepth)));
	m_patches[5].reset(new GeoPatch(ctx, this, p8, p7, p6, p5, 0, (5ULL << maxShiftDepth)));

	for (int i = 0; i < NUM_PATCHES; i++) {
		m_patches[i]->RequestSinglePatch();
	}

	m_initStage = eRequestedFirstPatches;
}

void GeoSphere::CalculateMaxPatchDepth()
{
	m_maxDepth = 0;
	if (m_isThumbnailOnly)
		return;
	const int quadsPerPatch = std::max(1, s_patchContext ? (s_patchContext->GetEdgeLen() - 3) : 32);
	const double targetTriLength = detail_targetTriLength[Clamp<int>(Pi::detail.planets, 0, 4)];
	const double circumference = 2.0 * M_PI * m_sbody->GetRadius();
	double edgeMetres = circumference / double(quadsPerPatch * 4);
	while (edgeMetres > targetTriLength && m_maxDepth < GEOPATCH_MAX_DEPTH) {
		edgeMetres *= 0.5;
		++m_maxDepth;
	}
}

void GeoSphere::Update()
{
	switch (m_initStage) {
	case eBuildFirstPatches:
		BuildFirstPatches();
		break;
	case eRequestedFirstPatches: {
		ProcessSplitResults();
		uint8_t numValidPatches = 0;
		for (int i = 0; i < NUM_PATCHES; i++) {
			if (m_patches[i]->HasHeightData()) {
				++numValidPatches;
			}
		}
		m_initStage = (NUM_PATCHES == numValidPatches) ? eReceivedFirstPatches : eRequestedFirstPatches;
	} break;
	case eReceivedFirstPatches: {
		for (int i = 0; i < NUM_PATCHES; i++) {
			m_patches[i]->SetNeedToUpdateVBOs();
		}
		m_initStage = eDefaultUpdateState;
	} break;
	case eDefaultUpdateState:
		UpdatePreloadState();
		if (m_hasTempCampos || m_preloadActive) {
			ProcessSplitResults();
			if (m_hasTempCampos) {
				for (int i = 0; i < NUM_PATCHES; i++) {
					m_patches[i]->LODUpdate(m_tempCampos, m_tempFrustum);
				}
			}
			if (m_preloadActive) {
				int preloadBudget = 8;
				for (int i = 0; i < NUM_PATCHES && preloadBudget > 0; i++) {
					m_patches[i]->PreloadLODUpdate(m_preloadCampos, m_preloadDir, preloadBudget);
				}
			}
			ProcessQuadSplitRequests();
		}
		break;
	}
}

void GeoSphere::UpdatePreloadState()
{
	m_preloadActive = false;

	// Only preload during active 1x real-time flight (never while paused, docked, or time-accelerated)
	if (!Pi::game || Pi::game->IsPaused() || Pi::game->GetTimeAccel() != Game::TIMEACCEL_1X)
		return;
	if (!Pi::player || Pi::player->IsDead() || Pi::player->GetFlightState() != Ship::FLYING)
		return;
	if (!m_sbody || m_sbody->GetRadius() <= 1.0)
		return;

	Body *targetBody = nullptr;
	if (Body *nav = Pi::player->GetNavTarget()) {
		if (nav->GetSystemBody() == m_sbody)
			targetBody = nav;
	}
	if (!targetBody) {
		Frame *pf = Frame::GetFrame(Pi::player->GetFrame());
		if (pf && pf->GetBody() && pf->GetBody()->GetSystemBody() == m_sbody)
			targetBody = pf->GetBody();
	}
	if (!targetBody)
		return;

	const Frame *tf = Frame::GetFrame(targetBody->GetFrame());
	const FrameId rotFrame = tf ? tf->GetRotFrame() : targetBody->GetFrame();
	const double planetRad = m_sbody->GetRadius();

	const vector3d shipPosRot = Pi::player->GetPositionRelTo(rotFrame);
	const vector3d shipVelRot = Pi::player->GetVelocityRelTo(rotFrame);
	const double shipDistM = shipPosRot.Length();
	const double distUnit = shipDistM / planetRad;
	if (distUnit <= 1.001 || distUnit >= 25.0)
		return;

	const vector3d subShipDir = shipPosRot / shipDistM;
	const double radialSpeed = shipVelRot.Dot(subShipDir);
	if (distUnit >= 15.0 && radialSpeed > -50.0)
		return;

	constexpr double kLookaheadSec = 6.0;
	const vector3d lookaheadPosRot = shipPosRot + shipVelRot * kLookaheadSec;
	const double lookaheadDistUnit = lookaheadPosRot.Length() / planetRad;
	const vector3d preloadDir = (lookaheadPosRot.Dot(subShipDir) > 0.0 && lookaheadDistUnit > 0.1)
		? lookaheadPosRot.Normalized()
		: subShipDir;
	const double targetDistUnit = Clamp(std::min(lookaheadDistUnit, distUnit * 0.55), 1.005, distUnit);

	m_preloadCampos = preloadDir * targetDistUnit;
	m_preloadDir = preloadDir;
	m_preloadActive = true;
}

void GeoSphere::AddQuadSplitRequest(double dist, SQuadSplitRequest *pReq, GeoPatch *pPatch)
{
	mQuadSplitRequests.emplace_back(dist, pReq, pPatch);
}

void GeoSphere::ProcessQuadSplitRequests()
{
	std::sort(mQuadSplitRequests.begin(), mQuadSplitRequests.end(), [](TDistanceRequest &a, TDistanceRequest &b) { return a.mDistance < b.mDistance; });

	for (auto iter : mQuadSplitRequests) {
		SQuadSplitRequest *ssrd = iter.mpRequest;
		iter.mpRequester->ReceiveJobHandle(Pi::GetAsyncJobQueue()->Queue(new QuadPatchJob(ssrd)));
	}
	mQuadSplitRequests.clear();
}

void GeoSphere::Render(Graphics::Renderer *renderer, const matrix4x4d &modelView, vector3d campos, const float radius, const std::vector<Camera::Shadow> &shadows)
{
	PROFILE_SCOPED()
	m_deferredCloudState.valid = false;
	if (!s_suppressLODCapture) {
		// store this for later usage in the update method.
		m_tempCampos = campos;
		m_hasTempCampos = true;
	}

	if (m_initStage < eDefaultUpdateState)
		return;

	matrix4x4d trans = modelView;
	trans.Translate(-campos.x, -campos.y, -campos.z);
	renderer->SetTransform(matrix4x4f(trans)); //need to set this for the following line to work
	matrix4x4d modv = matrix4x4d(renderer->GetTransform());
	matrix4x4d proj = matrix4x4d(renderer->GetProjection());
	Graphics::Frustum frustum(modv, proj);
	if (!s_suppressLODCapture) {
		m_tempFrustum = frustum;
	}

	// no frustum test of entire geosphere, since Space::Render does this
	// for each body using its GetBoundingRadius() value

	//First draw - create materials (they do not change afterwards)
	if (!m_surfaceMaterial)
		SetUpMaterials();

	const SystemBody *sbody = GetSystemBody();
	const double hydro = sbody ? sbody->GetVolatileLiquid() : 0.0;
	const double atmo = sbody ? std::max(0.0, sbody->GetAtmSurfaceDensity()) : 0.0;
	const double pressAtm = sbody ? std::max(0.0, sbody->GetAtmSurfacePressure()) : 0.0;
	const double avgTemp = sbody ? double(sbody->GetAverageTemp()) : 288.0;
	const bool hasWeatherAtmo = sbody && sbody->HasAtmosphere() &&
		atmo > 0.08 &&
		sbody->GetSuperType() != SystemBody::SUPERTYPE_STAR &&
		sbody->GetType() != SystemBody::TYPE_BROWN_DWARF;
	const double planetRadM = sbody ? std::max(sbody->GetRadius(), 100000.0) : 1000000.0;
	const double atmTopM = sbody ? std::max(sbody->GetAtmRadius(), 15000.0) : 15000.0;
	const double camLenD = campos.Length();
	const vector3d camDir = (camLenD > 1e-9) ? (campos / camLenD) : vector3d(0.0, 1.0, 0.0);
	const double camAltM = (camLenD - 1.0) * planetRadM;
	const double gameTime = ObjectViewerView::HasPreviewTime()
		? ObjectViewerView::GetPreviewTime()
		: (Pi::game ? Pi::game->GetTime() : 0.0);
	const bool isThumbMode = (s_forceMaxDepth >= 0);
	WeatherState weather{};
	LightningFlash flash{};
	LightningPalette lightningPalette{};
	vector3d flashStrikeDir = camDir;
	if (hasWeatherAtmo && !isThumbMode) {
		const double sampleAltM = std::clamp(camAltM, 0.0, std::min(3000.0, std::max(1000.0, atmTopM * 0.25)));
		weather = WeatherSystem::Sample(sbody, camDir, sampleAltM, gameTime);
		if (weather.hasAtmosphere) {
			PrecipitationType flashPrecip = weather.precipType;
			if (camAltM < 130000.0) {
				const auto strikes = WeatherSystem::SampleWorldLightning(sbody, camDir * planetRadM, gameTime);
				float bestScore = 0.0f;
				for (const WorldLightningStrike &s : strikes) {
					const float score = std::max(s.flash.intensity, s.flash.cloudFlashIntensity) * s.distFade;
					if (score > bestScore) {
						bestScore = score;
						flash = s.flash;
						flash.intensity *= s.distFade;
						flash.cloudFlashIntensity *= s.distFade;
						flash.fireballIntensity *= s.distFade;
						flashStrikeDir = s.strikeDir;
						flashPrecip = s.precipType;
					}
				}
			}
			lightningPalette = WeatherSystem::ComputeLightningPalette(
				sbody->GetAtmosOxidizing(), sbody->GetAtmSurfaceDensity(), sbody->GetAtmSurfacePressure(),
				double(sbody->GetAverageTemp()), sbody->GetVolcanicity(), flashPrecip);
		}
	}

	float coverage = 0.0f;
	if (hasWeatherAtmo) {
		// Tenuous atmospheres (< ~0.04 atm) cannot sustain visible cloud decks; ramp smoothly through thin atmospheres (0.04..0.30 atm).
		const double pressT = Clamp((pressAtm - 0.04) / 0.26, 0.0, 1.0);
		const double pressCloudScale = pressT * pressT * (3.0 - 2.0 * pressT);
		// Subsurface oceans on deep-frozen ice moons (< 210 K, e.g. Europa) do not evaporate into surface cumulus decks.
		const double evapT = Clamp((avgTemp - 210.0) / 55.0, 0.0, 1.0);
		const double surfaceHydro = hydro * evapT * evapT * (3.0 - 2.0 * evapT);

		if (surfaceHydro > 0.01) {
			coverage = float(Clamp(0.25 + 0.11 * std::min(surfaceHydro, 1.0) + 0.07 * std::min(atmo, 1.5), 0.22, 0.62) * pressCloudScale);
		} else if (pressAtm > 0.08 && atmo > 0.12) {
			coverage = float(Clamp(0.18 + 0.24 * std::min(atmo, 2.0), 0.18, 0.56) * pressCloudScale);
		}
		const WeatherDebugOverride &ov = WeatherSystem::GetDebugOverride();
		if (weather.hasAtmosphere && ov.enabled) {
			if (ov.overrideClouds)
				coverage = float(weather.cloudCover);
			else if (weather.cloudCover > 0.05)
				coverage = std::max(coverage, float(weather.cloudCover));
		}
	}

	const double altFadeT = Clamp((camAltM - 22000.0) / 108000.0, 0.0, 1.0);
	const float nearSurfaceWeight = (hasWeatherAtmo && weather.hasAtmosphere)
		? float(1.0 - altFadeT * altFadeT * (3.0 - 2.0 * altFadeT))
		: 0.0f;

	float localOvercast = 0.0f;
	float stormVal = 0.0f;
	float surfWeight = 0.0f;
	float lightningAmb = 0.0f;
	float cloudFlashLevel = 0.0f;
	vector3f liveFlashCol = lightningPalette.cloudMainRgb;
	if (hasWeatherAtmo && weather.hasAtmosphere && coverage > 0.05f && m_atmos && renderer->IsEnhancedGraphicsEnabled()) {
		const float lowCov = Clamp(float(weather.lowerCloudCover), 0.0f, 1.0f);
		const float highCov = Clamp(float(weather.upperCloudCover), 0.0f, 1.0f);
		const float rawCover = Clamp(lowCov + 0.40f * highCov * (1.0f - lowCov), 0.0f, 1.0f);
		localOvercast = Clamp((rawCover - 0.18f) / 0.72f, 0.0f, 1.0f);
		stormVal = Clamp(float(weather.stormIntensity), 0.0f, 1.0f);
		surfWeight = nearSurfaceWeight;

		const float vt = Clamp(flash.cloudVioletTint, 0.0f, 1.0f);
		liveFlashCol = lightningPalette.cloudMainRgb * (1.0f - vt) + lightningPalette.cloudPreRgb * vt;
		const float fbGlow = Clamp(flash.fireballIntensity * lightningPalette.fireballStrength, 0.0f, 1.0f);
		if (fbGlow > 0.01f) {
			const float fbMix = fbGlow * 0.72f;
			liveFlashCol = liveFlashCol * (1.0f - fbMix) + vector3f(1.0f, 0.54f, 0.16f) * fbMix;
		}
		cloudFlashLevel = Clamp(std::max(flash.cloudFlashIntensity, fbGlow * 0.85f), 0.0f, 1.0f) * nearSurfaceWeight;
		const float basePulse = std::max({ flash.intensity, flash.cloudFlashIntensity * 0.9f, fbGlow * 0.85f });
		lightningAmb = Clamp(basePulse, 0.0f, 1.0f) * nearSurfaceWeight * (0.35f + 0.65f * localOvercast);
	}

	// Couple live WeatherSystem haze & aerosols to atmospheric Rayleigh/Mie UBO
	m_atmosphereParameters.weatherMieMult = 1.0f;
	m_atmosphereParameters.weatherOvercast = 0.0f;
	m_atmosphereParameters.weatherMieTint = vector3f(1.0f, 1.0f, 1.0f);
	if (hasWeatherAtmo && weather.hasAtmosphere && renderer->IsEnhancedGraphicsEnabled()) {
		const float stormW = Clamp(float(weather.stormIntensity), 0.0f, 1.0f) * nearSurfaceWeight;
		const float overcastW = localOvercast * nearSurfaceWeight;
		const float precipW = Clamp(float(weather.precipIntensity), 0.0f, 1.0f) * nearSurfaceWeight;
		float mieMult = 1.0f + 0.45f * overcastW + 0.75f * stormW;
		vector3f mieTint(1.0f, 1.0f, 1.0f);

		if (weather.precipType == PrecipitationType::DUST) {
			mieMult += 0.85f * precipW;
			mieTint = mieTint * (1.0f - precipW) + vector3f(1.28f, 0.96f, 0.62f) * precipW;
		} else if (weather.precipType == PrecipitationType::ASH) {
			mieMult += 0.95f * precipW;
			mieTint = mieTint * (1.0f - precipW) + vector3f(1.10f, 0.86f, 0.68f) * precipW;
		} else if (weather.precipType == PrecipitationType::RAIN || weather.precipType == PrecipitationType::SNOW) {
			mieMult += 0.40f * precipW;
			mieTint = mieTint * (1.0f - 0.5f * precipW) + vector3f(0.94f, 0.98f, 1.05f) * (0.5f * precipW);
		}

		m_atmosphereParameters.weatherMieMult = Clamp(mieMult, 1.0f, 2.8f);
		m_atmosphereParameters.weatherOvercast = overcastW;
		m_atmosphereParameters.weatherMieTint = mieTint;
	}

	//Update material parameters
	SetMaterialParameters(trans, radius, shadows, m_atmosphereParameters);

	Color ambient;
	Color &emission = m_surfaceMaterial->emissive;

	// save old global ambient
	const Color oldAmbient = renderer->GetAmbientColor();

	if (GetSystemBody()->IsBlackHole()) {
		ambient.r = ambient.g = ambient.b = 0;
		ambient.a = 255;
		emission = Color(0, 0, 0, 255);
	} else if ((GetSystemBody()->GetSuperType() == SystemBody::SUPERTYPE_STAR) || (GetSystemBody()->GetType() == SystemBody::TYPE_BROWN_DWARF)) {
		// stars should emit light and terrain should be visible from distance
		ambient.r = ambient.g = ambient.b = 51;
		ambient.a = 255;
		emission = GetSystemBody()->GetStarColor();
		emission.a = 255;
	} else {
		// give planet some ambient lighting if the viewer is close to it
		double camdist = 0.1 / campos.LengthSqr();
		// why the fuck is this returning 0.1 when we are sat on the planet??
		// JJ: Because campos is relative to a unit-radius planet - 1.0 at the surface
		// XXX oh well, it is the value we want anyway...
		ambient.r = ambient.g = ambient.b = camdist * 255;
		ambient.a = 255;
	}

	renderer->SetAmbientColor(ambient);

	// Physically scaled ocean turbulence from local atmosphere density (wind forcing) & surface gravity (restoring force)
	vector3f effAtmoScanParams(0.0f, -1.3f, 0.0f);
	if (m_surfaceMaterial.Valid()) {
		const double gNorm = Clamp(sbody->CalcSurfaceGravity() / 9.80665, 0.15, 4.0);
		const double atm = atmo;
		const float stormBoost = (hasWeatherAtmo && weather.hasAtmosphere) ? float(weather.stormIntensity) * nearSurfaceWeight : 0.0f;
		const float turbulence = float(Clamp(pow(std::max(atm, 0.08), 0.55) / pow(gNorm, 0.45) + 0.35 * double(stormBoost), 0.25, 2.35));
		const float waveSpeed = float(Clamp(sqrt(gNorm) * (0.75 + 0.35 * std::min(atm, 2.5)) + 0.22 * double(stormBoost), 0.45, 2.35));
		const float whitecapFactor = float(Clamp((atm * 0.90) / pow(gNorm, 0.55) - 0.12 + 0.60 * double(stormBoost), 0.0, 2.10));
		const float waterQuality = isThumbMode ? 0.0f : float(Clamp(Pi::config->Int("WaterQuality", 2), 0, 3));
		static const size_t s_waterParamsHash = "WaterParams"_hash;
		m_surfaceMaterial->SetPushConstant(s_waterParamsHash, vector3f(turbulence, waveSpeed, whitecapFactor), waterQuality);

		static const size_t s_cloudWeatherHash = "CloudWeather"_hash;
		m_surfaceMaterial->SetPushConstant(s_cloudWeatherHash, vector3f(localOvercast, stormVal, surfWeight), lightningAmb);
		static const size_t s_lightningColorHash = "LightningColor"_hash;
		m_surfaceMaterial->SetPushConstant(s_lightningColorHash, liveFlashCol);

		const double icyness = sbody ? Clamp(sbody->GetVolatileIces(), 0.0, 1.0) : 0.0;
		const double avgTemp = sbody ? double(sbody->GetAverageTemp()) : 288.0;
		const char *colorName = m_terrain ? m_terrain->GetColorFractalName() : "";
		const bool isStarOrBH = !sbody || sbody->IsBlackHole() ||
			sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR ||
			sbody->GetType() == SystemBody::TYPE_BROWN_DWARF;
		const bool isIceFractal = !isStarOrBH && (std::strcmp(colorName, "Ice") == 0);
		const bool isIcyDwarf = !isStarOrBH && (std::strcmp(colorName, "DwarfPlanet") == 0) && (icyness > 0.45);
		const bool isDryRockyDwarf = !isStarOrBH && (std::strcmp(colorName, "DwarfPlanet") == 0) && (icyness <= 0.15);
		const float iceSupport = (isIceFractal || isIcyDwarf)
			? 1.0f
			: ((isStarOrBH || isDryRockyDwarf || icyness < 0.05)
				? 0.0f
				: float(Clamp((icyness - 0.04) / 0.06, 0.0, 1.0) * Clamp((325.0 - avgTemp) / 30.0, 0.0, 1.0)));
		const float iceWorldBias = (isIceFractal || isIcyDwarf)
			? float(Clamp(0.65 + 0.35 * icyness, 0.65, 1.0))
			: float(Clamp((icyness - 0.45) / 0.50, 0.0, 1.0) * Clamp((265.0 - avgTemp) / 45.0, 0.0, 1.0));
		const float coldFactor = float(Clamp((273.15 - avgTemp) / 150.0, 0.0, 1.0));
		const float snowBias = Clamp(
			0.26f + 0.24f * coldFactor + 0.12f * float(Clamp(atmo / 0.85, 0.0, 1.0)) + 0.06f * (1.0f - iceWorldBias),
			0.24f, 0.68f);
		const int rawIceQual = Clamp(Pi::config->Int("IceQuality", 3), 0, 4);
		const float iceQuality = float(isThumbMode ? std::min(rawIceQual, 1) : rawIceQual);
		static const size_t s_iceParamsHash = "IceParams"_hash;
		m_surfaceMaterial->SetPushConstant(s_iceParamsHash, vector3f(iceSupport, iceWorldBias, snowBias), iceQuality);

		static const size_t s_strataParamsHash = "StrataParams"_hash;
		m_surfaceMaterial->SetPushConstant(s_strataParamsHash, vector3f(m_strataInvPeriodM, m_strataStrength, m_strataRelief), m_strataEnabled);

		const float terrainQuality = isThumbMode ? 1.0f : float(Clamp(Pi::detail.planets, 0, 4));
		static const size_t s_terrainQualityHash = "TerrainQuality"_hash;
		m_surfaceMaterial->SetPushConstant(s_terrainQualityHash, terrainQuality);

		UploadPendingDem(renderer);
		const double radKm = m_sbody ? (m_sbody->GetRadius() * 0.001) : 6371.0;
		const int maxDemStage = ((Pi::detail.planets >= 4 && camLenD < 10.0) || (Pi::detail.planets >= 3 && radKm >= 5500.0 && camLenD < 10.0)) ? 4 : 3;
		if (m_demStage < maxDemStage && !m_demJobPending && !isThumbMode && !m_isThumbnailOnly && camLenD < 45.0) {
			RequestProceduralDem();
		}
		if (m_hasDemDetail && m_demFadeIn < 1.0f) {
			m_demFadeIn = std::min(1.0f, m_demFadeIn + 0.08f);
		}

		static const size_t s_demParamsHash = "DemParams"_hash;
		m_surfaceMaterial->SetPushConstant(
			s_demParamsHash,
			vector3f(m_hasDemDetail ? 1.0f : 0.0f, 0.72f * m_demFadeIn, 0.20f * m_demFadeIn),
			m_demTexelRad);

		static constexpr float kPixStepVals[7] = { 10.0f, 16.0f, 26.0f, 42.0f, 68.0f, 108.0f, 156.0f };
		static constexpr float kPixStepDwell[7] = { 0.28f, 0.28f, 0.30f, 0.32f, 0.34f, 0.36f, 0.36f };
		static constexpr int kPixStepMinDem[7] = { 0, 1, 1, 2, 2, 3, 3 };
		static constexpr int kPixStepCoarse[7] = { 0, 0, 0, 1, 1, 2, 2 };

		const bool hasAtmo = (m_atmosphereParameters.atmosDensity > 0.0);
		const bool scanEligible = s_surfaceScanRevealEnabled && !isThumbMode && !m_isThumbnailOnly && !isStarOrBH &&
			Pi::detail.planets >= 1 && m_terrain;
		if (scanEligible && m_pixRevealStep < 9) {
			const float dt = Clamp(Pi::GetFrameTime(), 0.0f, 0.05f);
			if (m_pixRevealStep < 5) {
				m_pixStepTimer += dt;
				if (m_pixStepTimer >= kPixStepDwell[m_pixRevealStep] && m_demStage >= kPixStepMinDem[m_pixRevealStep]) {
					++m_pixRevealStep;
					m_pixStepTimer = 0.0f;
				}
			} else if (m_pixRevealStep == 5) {
				m_pixStepTimer += dt;
				if (m_pixStepTimer >= kPixStepDwell[5]) {
					if (m_demStage >= 3) {
						m_sweepBasePixSteps = kPixStepVals[5];
						m_pixRevealStep = 7;
						m_pixStepTimer = 0.0f;
						m_scanSweepLat = 1.045f;
					} else {
						m_pixRevealStep = 6;
						m_pixStepTimer = 0.0f;
					}
				}
			} else if (m_pixRevealStep == 6) {
				m_pixStepTimer += dt;
				if (m_pixStepTimer >= kPixStepDwell[6] && m_demStage >= 3) {
					m_sweepBasePixSteps = kPixStepVals[6];
					m_pixRevealStep = 7;
					m_pixStepTimer = 0.0f;
					m_scanSweepLat = 1.045f;
				}
			} else if (m_pixRevealStep == 7) {
				m_scanSweepLat -= dt * (2.315f / 2.80f);
				if (m_scanSweepLat <= -1.27f) {
					if (hasAtmo && !BaseSphere::IsAtmosphereSuppressed() && s_atmoToggleMode == 0) {
						m_pixRevealStep = 8;
						m_atmoSweepLat = 1.045f;
					} else {
						m_pixRevealStep = 9;
					}
				}
			} else if (m_pixRevealStep == 8) {
				if (!hasAtmo || BaseSphere::IsAtmosphereSuppressed() || s_atmoToggleMode != 0) {
					m_pixRevealStep = 9;
				} else {
					m_atmoSweepLat -= dt * (2.315f / 2.10f);
					if (m_atmoSweepLat <= -1.27f) {
						m_pixRevealStep = 9;
					}
				}
			}
		}

		if (scanEligible && m_pixRevealStep < 9) {
			m_activeScanStage = (m_pixRevealStep <= 6) ? 1 : ((m_pixRevealStep == 7) ? 2 : 3);
		} else {
			m_activeScanStage = 0;
		}

		float pixSteps = 0.0f;
		float scanLat = -1.3f;
		float scanActive = 0.0f;
		m_progressiveCoarseLevel = -1;
		if (scanEligible && camLenD >= 1.04 && m_pixRevealStep <= 7) {
			if (m_pixRevealStep <= 6) {
				pixSteps = kPixStepVals[m_pixRevealStep];
				m_progressiveCoarseLevel = kPixStepCoarse[m_pixRevealStep];
			} else {
				pixSteps = m_sweepBasePixSteps;
				scanLat = m_scanSweepLat;
				scanActive = 1.0f;
				m_progressiveCoarseLevel = -1;
			}
		}
		static const size_t s_demScanParamsHash = "DemScanParams"_hash;
		m_surfaceMaterial->SetPushConstant(s_demScanParamsHash, vector3f(pixSteps, scanLat, scanActive), float(m_curDemH));

		float atmoPixSteps = 0.0f;
		float atmoScanLat = -1.3f;
		float atmoMode = 0.0f;
		if (s_atmoToggleMode >= 2 && hasAtmo) {
			atmoPixSteps = 0.0f;
			atmoScanLat = s_atmoToggleLat;
			atmoMode = float(s_atmoToggleMode);
		} else if (scanEligible && camLenD >= 1.04 && hasAtmo && !BaseSphere::IsAtmosphereSuppressed() && m_pixRevealStep < 9) {
			if (m_pixRevealStep <= 6) {
				atmoPixSteps = kPixStepVals[m_pixRevealStep];
				atmoScanLat = -1.3f;
				atmoMode = 0.0f;
			} else if (m_pixRevealStep == 7) {
				atmoPixSteps = m_sweepBasePixSteps;
				atmoScanLat = -1.3f;
				atmoMode = 0.0f;
			} else {
				atmoPixSteps = m_sweepBasePixSteps;
				atmoScanLat = m_atmoSweepLat;
				atmoMode = 1.0f;
			}
		}
		const vector3f atmoScanParams(atmoPixSteps, atmoScanLat, atmoMode);
		effAtmoScanParams = atmoScanParams;
		static const size_t s_atmoScanParamsHash = "AtmoScanParams"_hash;
		m_surfaceMaterial->SetPushConstant(s_atmoScanParamsHash, atmoScanParams, 0.0f);
	}

	renderer->SetTransform(matrix4x4f(modelView));

	if (s_debugFlags & GeoSphere::DebugFlags::DEBUG_WIREFRAME)
		renderer->SetWireFrameMode(true);

	{
		Graphics::ScopedPerfPass pass(renderer, Graphics::PerfPass::TERRAIN);
		// Always render patches front-to-back so hardware Early-Z rejects occluded terrain before running the fragment shader
		m_visiblePatches.reserve(512);
		for (int i = 0; i < NUM_PATCHES; i++) {
			m_patches[i]->GatherRenderablePatches(m_visiblePatches, renderer, campos, frustum);
		}

		std::sort(m_visiblePatches.begin(), m_visiblePatches.end(), [](const std::pair<double, GeoPatch *> &a, const std::pair<double, GeoPatch *> &b) {
			return a.first < b.first;
		});

		for (std::pair<double, GeoPatch *> &pPatch : m_visiblePatches) {
			pPatch.second->RenderImmediate(renderer, campos, modelView);
		}

		m_visiblePatches.clear();
	}

	if (s_debugFlags & GeoSphere::DebugFlags::DEBUG_WIREFRAME)
		renderer->SetWireFrameMode(false);

	renderer->SetAmbientColor(oldAmbient);

	// Draw atmosphere after opaque terrain patches so hardware Early-Z rejects occluded ground pixels
	const bool hasAtmo = (m_atmosphereParameters.atmosDensity > 0.0);

	if (!BaseSphere::IsAtmosphereSuppressed() && m_atmosphereMaterial.Valid() && hasAtmo) {
		Graphics::ScopedPerfPass pass(renderer, Graphics::PerfPass::ATMOSPHERE);
		static const size_t s_atmoScanParamsHash = "AtmoScanParams"_hash;
		static const size_t s_atmoObjAxisXHash = "AtmoObjAxisX"_hash;
		static const size_t s_atmoObjAxisYHash = "AtmoObjAxisY"_hash;
		static const size_t s_atmoObjAxisZHash = "AtmoObjAxisZ"_hash;
		const vector3f atmoObjX = vector3f(float(trans[0]), float(trans[1]), float(trans[2])).NormalizedSafe();
		const vector3f atmoObjY = vector3f(float(trans[4]), float(trans[5]), float(trans[6])).NormalizedSafe();
		const vector3f atmoObjZ = vector3f(float(trans[8]), float(trans[9]), float(trans[10])).NormalizedSafe();
		m_atmosphereMaterial->SetPushConstant(s_atmoScanParamsHash, effAtmoScanParams, 0.0f);
		m_atmosphereMaterial->SetPushConstant(s_atmoObjAxisXHash, atmoObjX);
		m_atmosphereMaterial->SetPushConstant(s_atmoObjAxisYHash, atmoObjY);
		m_atmosphereMaterial->SetPushConstant(s_atmoObjAxisZHash, atmoObjZ);
		DrawAtmosphereSurface(renderer, trans, campos,
			m_atmosphereParameters.atmosRadius * 1.02,
			m_atmosphereMaterial);
	}

	// Enhanced Graphics: analytical ray-sphere dual-deck dynamic cloud layers (zero sagitta, visible from ground & orbit)
	const int rawAtmoQual = Pi::config ? Clamp(Pi::config->Int("AtmosphereQuality", 3), 0, 4) : 3;
	const int atmoQuality = (s_forceMaxDepth >= 0) ? std::min(rawAtmoQual, 1) : rawAtmoQual;
	const bool hasCloudMats = m_isThumbnailOnly
		? m_cloudAboveMaterial.Valid()
		: (m_cloudMaterial.Valid() && m_cloudInsideMaterial.Valid() && m_cloudAboveMaterial.Valid() && m_cloudAboveInsideMaterial.Valid());
	if (!BaseSphere::IsAtmosphereSuppressed() && renderer->IsEnhancedGraphicsEnabled() && atmoQuality > 0 && hasCloudMats && hasWeatherAtmo) {
		if (coverage > 0.05f && m_atmos) {
			DeferredCloudState st;
			st.valid = true;
			st.trans = trans;
			st.planetRadM = planetRadM;
			st.atmTopM = atmTopM;
			st.camLenD = camLenD;
			st.camDir = camDir;
			st.camAltM = camAltM;
			st.localTerrainM = (nearSurfaceWeight > 0.001f && m_terrain) ? std::max(0.0, GetTerrainHeight(camDir) * planetRadM) : 0.0;
			st.gameTime = gameTime;
			st.atmo = atmo;
			st.coverage = coverage;
			st.nearSurfaceWeight = nearSurfaceWeight;
			st.cloudFlashLevel = cloudFlashLevel;
			st.liveFlashCol = liveFlashCol;
			st.weather = weather;
			st.flash = flash;
			st.flashStrikeDir = flashStrikeDir;
			st.atmoScanParams = effAtmoScanParams;

			if (m_deferClouds) {
				m_deferredCloudState = st;
			} else {
				RenderClouds(renderer, st);
			}
		}
	}

	renderer->GetStats().AddToStatCount(Graphics::Stats::STAT_PLANETS, 1);
}

void GeoSphere::RenderDeferredClouds(Graphics::Renderer *renderer)
{
	if (!m_deferredCloudState.valid)
		return;
	RenderClouds(renderer, m_deferredCloudState);
	m_deferredCloudState.valid = false;
}

void GeoSphere::RenderClouds(Graphics::Renderer *renderer, const DeferredCloudState &st)
{
	Graphics::ScopedPerfPass pass(renderer, Graphics::PerfPass::CLOUDS);
	const SystemBody *sbody = GetSystemBody();
	const int rawAtmoQual = Pi::config ? Clamp(Pi::config->Int("AtmosphereQuality", 3), 0, 4) : 3;
	const int atmoQuality = (s_forceMaxDepth >= 0) ? std::min(rawAtmoQual, 1) : rawAtmoQual;
	const bool hasCloudMats = m_isThumbnailOnly
		? m_cloudAboveMaterial.Valid()
		: (m_cloudMaterial.Valid() && m_cloudInsideMaterial.Valid() && m_cloudAboveMaterial.Valid() && m_cloudAboveInsideMaterial.Valid());
	if (!renderer->IsEnhancedGraphicsEnabled() || atmoQuality <= 0 || !hasCloudMats || !m_atmos || st.coverage <= 0.05f)
		return;

	const matrix4x4d &trans = st.trans;
	const double planetRadM = st.planetRadM;
	const double atmTopM = st.atmTopM;
	const double camLenD = st.camLenD;
	const vector3d &camDir = st.camDir;
	const double camAltM = st.camAltM;
	const double atmo = st.atmo;
	const float coverage = st.coverage;
	const float nearSurfaceWeight = st.nearSurfaceWeight;
	const float cloudFlashLevel = st.cloudFlashLevel;
	const vector3f &liveFlashCol = st.liveFlashCol;
	const WeatherState &weather = st.weather;
	const LightningFlash &flash = st.flash;

	const double maxTerrainM = m_terrain ? (m_terrain->GetMaxHeight() * planetRadM) : 0.0;
	const WeatherDebugOverride &ov = WeatherSystem::GetDebugOverride();
	const bool hasLowAltOv = weather.hasAtmosphere && ov.enabled && ov.overrideLowerCloudAlt;
	const bool hasHighAltOv = weather.hasAtmosphere && ov.enabled && ov.overrideUpperCloudAlt;
	const double lowAltBlend = hasLowAltOv
		? std::max(double(nearSurfaceWeight), 1.0 - Clamp((camAltM - 35000.0) / 80000.0, 0.0, 1.0))
		: double(nearSurfaceWeight);
	const double highAltBlend = hasHighAltOv
		? std::max(double(nearSurfaceWeight), 1.0 - Clamp((camAltM - 35000.0) / 80000.0, 0.0, 1.0))
		: double(nearSurfaceWeight);

	const double terrainClearLow = maxTerrainM * 1.08 + 1400.0;
	const double globalLowM = std::max(std::clamp(planetRadM * 0.00052, 2200.0, 5000.0), terrainClearLow);
	const double weatherLowAglM = (weather.hasAtmosphere && weather.lowerCloudAltM >= 25.0)
		? std::clamp(weather.lowerCloudAltM, 30.0, std::max(8000.0, atmTopM * 0.55))
		: globalLowM;
	const double weatherLowM = st.localTerrainM + weatherLowAglM;
	const double lowerAltM = globalLowM * (1.0 - lowAltBlend) + weatherLowM * lowAltBlend;

	const double globalHighM = std::max(std::clamp(planetRadM * 0.00142, 7400.0, 12800.0), lowerAltM + 2000.0);
	const double weatherHighM = (weather.hasAtmosphere && weather.upperCloudAltM > 100.0)
		? std::max(std::clamp(st.localTerrainM + weather.upperCloudAltM, lowerAltM + 600.0, std::max(20000.0, atmTopM * 0.80)), lowerAltM + 600.0)
		: globalHighM;
	const double upperAltM = globalHighM * (1.0 - highAltBlend) + weatherHighM * highAltBlend;

	const vector3f strikeDirObj = vector3f(st.flashStrikeDir.NormalizedSafe());

	const float seed = float((sbody ? sbody->GetSeed() : 0u) & 0xFFFFu) * 0.001f;
	const float camAlt = float(camLenD);
	const Color4f aCol = m_atmosphereParameters.atmosCol.ToColor4f();
	const double viewRadD = std::max(vector3d(trans[0], trans[1], trans[2]).Length(), 1.0);
	const vector3f sphereCenter = vector3f((trans * vector3d(0.0)) / viewRadD);
	const matrix4x4f &projMat = renderer->GetProjection();
	const float projC = projMat[10];
	const float projD = projMat[14];

	static const size_t s_cloudParamsName = "cloudParams"_hash;
	static const size_t s_cloudTintName = "cloudTint"_hash;
	static const size_t s_weatherParamsName = "weatherParams"_hash;
	static const size_t s_cloudScaleName = "cloudScale"_hash;
	static const size_t s_cloudGeomName = "cloudGeom"_hash;
	static const size_t s_cloudCenterName = "cloudCenter"_hash;
	static const size_t s_layerParamsName = "layerParams"_hash;
	static const size_t s_flashCellName = "flashCell"_hash;
	static const size_t s_flashColorName = "flashColor"_hash;
	static const size_t s_camDirObjName = "camDirObj"_hash;
	static const size_t s_cloudMotionName = "cloudMotion"_hash;
	static const size_t s_cloudQualityName = "cloudQuality"_hash;
	static const size_t s_atmoScanParamsName = "AtmoScanParams"_hash;

	const float stormIntensity = (weather.hasAtmosphere ? float(weather.stormIntensity) : 0.0f) * nearSurfaceWeight;
	const double atmoDrive = Clamp(std::pow(std::max(atmo, 0.005), 0.65), 0.04, 1.65);
	const double radiusRatio = Clamp(planetRadM / 6371000.0, 0.25, 10.0);
	const float windDriftScale = float(Clamp(atmoDrive / radiusRatio, 0.015, 2.2));
	const float dustFactor = ((weather.hasAtmosphere && weather.precipType == PrecipitationType::DUST) ? float(weather.precipIntensity) : 0.0f) * nearSurfaceWeight;
	const float planetRadKm = float(planetRadM * 0.001);
	const float camAltKm = float(camAltM * 0.001);
	const float atmoDense = float(Clamp(atmo / 2.5, 0.0, 1.0));
	const float camLocalWeight = weather.hasAtmosphere ? nearSurfaceWeight : 0.0f;
	const float lowerLocalCover = weather.hasAtmosphere ? float(weather.lowerCloudCover) : coverage;
	const float upperLocalCover = weather.hasAtmosphere ? float(weather.upperCloudCover) : (coverage * 0.55f);
	const float upperGlobalCover = Clamp(coverage * 0.46f + 0.09f, 0.14f, 0.54f);
	const vector3f camDirF = vector3f(camDir.NormalizedSafe());
	float znear = 0.0f, zfar = 0.0f;
	renderer->GetNearFarRange(znear, zfar);
	const double safeNearMargin = std::max(0.015, (double(znear) / planetRadM) * 4.0);

	// CPU-integrated differential angular drift: slow lower-deck tropospheric wind vs fast upper-deck jetstream
	double dtCloud = (m_lastCloudTime >= 0.0) ? (st.gameTime - m_lastCloudTime) : 0.0;
	if (dtCloud < 0.0 || dtCloud > 120.0)
		dtCloud = 0.0;
	m_lastCloudTime = st.gameTime;

	const double baseLowSpeedMS = 18.0 * double(windDriftScale) * (planetRadM / 6371000.0);
	const double baseJetSpeedMS = baseLowSpeedMS * 2.8;
	const double wxLowSpeedMS = weather.hasAtmosphere ? weather.lowerCloudWindSpeed : baseLowSpeedMS;
	const double wxJetSpeedMS = weather.hasAtmosphere ? weather.jetstreamWindSpeed : baseJetSpeedMS;
	const double lowSpeedMS = (weather.hasAtmosphere && ov.enabled && ov.overrideLowerCloudWind)
		? wxLowSpeedMS
		: (baseLowSpeedMS * (1.0 - double(nearSurfaceWeight)) + wxLowSpeedMS * double(nearSurfaceWeight));
	const double jetSpeedMS = (weather.hasAtmosphere && ov.enabled && ov.overrideJetstreamWind)
		? wxJetSpeedMS
		: (baseJetSpeedMS * (1.0 - double(nearSurfaceWeight)) + wxJetSpeedMS * double(nearSurfaceWeight));
	const double surfVisualGain = 1.0 + 2.5 * double(nearSurfaceWeight);

	if (dtCloud > 0.0) {
		m_lowerCloudDriftRad = std::fmod(m_lowerCloudDriftRad + (lowSpeedMS / planetRadM) * surfVisualGain * dtCloud, 2.0 * M_PI);
		m_upperCloudDriftRad = std::fmod(m_upperCloudDriftRad + (jetSpeedMS / planetRadM) * surfVisualGain * dtCloud, 2.0 * M_PI);
		m_lowerCloudMorph = std::fmod(m_lowerCloudMorph + (lowSpeedMS / 45.0) * 0.00028 * surfVisualGain * dtCloud, 1000.0);
		m_upperCloudMorph = std::fmod(m_upperCloudMorph + (jetSpeedMS / 45.0) * 0.00028 * surfVisualGain * dtCloud, 1000.0);
	}

	auto drawCloudLayer = [&](double layerAltM, float layerType, float globalCov, float localCov, float windMult, float opacityScale, float seedOff, float flashScale) {
		const double cloudRadD = 1.0 + (layerAltM / planetRadM);
		const double rDiffD = (cloudRadD - camLenD) * (cloudRadD + camLenD);
		const double boundRadD = std::max(double(m_atmosphereParameters.atmosRadius) * 1.02, cloudRadD * 1.025);
		const float cloudRad = float(cloudRadD);
		const float cloudAltKm = float(layerAltM * 0.001);

		const double halfThickBaseM = (layerType < 0.5f)
			? (550.0 + 600.0 * double(stormIntensity))
			: (350.0 + 300.0 * double(stormIntensity));
		double halfThickM = halfThickBaseM;
		float fogBlend = 0.0f;
		if (layerType < 0.5f) {
			const double lowerAglM = std::max(0.0, layerAltM - st.localTerrainM);
			fogBlend = float(1.0 - Clamp((lowerAglM - 180.0) / 520.0, 0.0, 1.0)) * nearSurfaceWeight;
			if (lowerAglM <= 260.0) {
				halfThickM = std::max(lowerAglM + 45.0, 125.0);
			} else if (lowerAglM < 1200.0) {
				const double tThick = Clamp((lowerAglM - 260.0) / 940.0, 0.0, 1.0);
				halfThickM = std::min(140.0 + (halfThickBaseM - 140.0) * tThick, lowerAglM * 0.45);
			} else {
				halfThickM = std::min(halfThickBaseM, layerAltM * 0.45);
			}
		} else {
			halfThickM = std::min(halfThickBaseM, std::max(200.0, (upperAltM - lowerAltM) * 0.40));
		}

		const double layerBotM = layerAltM - halfThickM;
		const bool isInsideBound = (camLenD < boundRadD + safeNearMargin);
		const bool isAboveOrInside = (camAltM >= layerBotM);
		const double driftRad = (layerType < 0.5f) ? m_lowerCloudDriftRad : m_upperCloudDriftRad;
		const double morphPhase = (layerType < 0.5f) ? m_lowerCloudMorph : m_upperCloudMorph;
		Graphics::Material *cloudMat = m_isThumbnailOnly
			? m_cloudAboveMaterial.Get()
			: (isAboveOrInside
					? (isInsideBound ? m_cloudAboveInsideMaterial.Get() : m_cloudAboveMaterial.Get())
					: (isInsideBound ? m_cloudInsideMaterial.Get() : m_cloudMaterial.Get()));
		cloudMat->SetPushConstant(s_cloudParamsName, vector3f(globalCov, seed + seedOff, camAlt), cloudRad);
		cloudMat->SetPushConstant(s_cloudTintName, vector3f(
			Clamp(0.78f + 0.22f * aCol.r, 0.0f, 1.0f),
			Clamp(0.82f + 0.18f * aCol.g, 0.0f, 1.0f),
			Clamp(0.88f + 0.12f * aCol.b, 0.0f, 1.0f)), 0.94f);
		cloudMat->SetPushConstant(s_weatherParamsName, vector3f(stormIntensity, windDriftScale * windMult, flash.cloudVioletTint), dustFactor);
		cloudMat->SetPushConstant(s_cloudScaleName, vector3f(planetRadKm, cloudAltKm, camAltKm), atmoDense);
		cloudMat->SetPushConstant(s_cloudGeomName, vector3f(float(rDiffD), float(viewRadD), projC), projD);
		cloudMat->SetPushConstant(s_cloudCenterName, sphereCenter);
		cloudMat->SetPushConstant(s_layerParamsName, vector3f(layerType, localCov, camLocalWeight), opacityScale);
		cloudMat->SetPushConstant(s_flashCellName, strikeDirObj, cloudFlashLevel * flashScale);
		cloudMat->SetPushConstant(s_flashColorName, liveFlashCol);
		cloudMat->SetPushConstant(s_camDirObjName, camDirF);
		cloudMat->SetPushConstant(s_cloudMotionName, vector3f(float(driftRad), float(morphPhase), float(halfThickM * 0.001)), fogBlend);
		cloudMat->SetPushConstant(s_cloudQualityName, float(atmoQuality));
		cloudMat->SetPushConstant(s_atmoScanParamsName, st.atmoScanParams, 0.0f);

		renderer->SetTransform(matrix4x4f(trans * matrix4x4d::ScaleMatrix(boundRadD)));
		Graphics::Drawables::Sphere3D *cloudSphere = (s_forceMaxDepth >= 0 && m_atmosThumb) ? m_atmosThumb.get() : m_atmos.get();
		cloudSphere->Draw(renderer, cloudMat);
	};

	const double pressAtm = sbody ? std::max(0.0, sbody->GetAtmSurfacePressure()) : 1.0;
	const bool ovForcesClouds = weather.hasAtmosphere && ov.enabled && (ov.overrideClouds || ov.condition != WeatherCondition::CLEAR);
	const float opT = float(Clamp((pressAtm - 0.04) / 0.42, 0.0, 1.0));
	const float pressOpacity = ovForcesClouds ? 1.0f : (0.14f + 0.86f * opT * opT * (3.0f - 2.0f * opT));
	const float lowOpacity = 0.98f * pressOpacity;
	const float highOpacity = 0.62f * pressOpacity;
	const bool allowLowerDeck = ovForcesClouds || (pressAtm >= 0.14);

	const float upperFlashScale = (flash.strikeType == LightningStrikeType::HEAVY_UPWARD_SPRITE) ? 0.68f : 0.35f;
	// Render single lower deck on Low/Medium (<= 2) and dual altitude layers on High/Extreme (>= 3).
	// Very thin atmospheres (< 0.14 atm) only form high wispy cirrus/ice-crystal veils rather than dense lower cumulus decks.
	if (!allowLowerDeck) {
		drawCloudLayer(upperAltM, 1.0f, upperGlobalCover, upperLocalCover, 1.55f, highOpacity, 13.7f, upperFlashScale);
	} else if (atmoQuality <= 2) {
		drawCloudLayer(lowerAltM, 0.0f, coverage, lowerLocalCover, 1.0f, lowOpacity, 0.0f, 1.0f);
	} else if (camAltM < lowerAltM) {
		drawCloudLayer(upperAltM, 1.0f, upperGlobalCover, upperLocalCover, 1.55f, highOpacity, 13.7f, upperFlashScale);
		drawCloudLayer(lowerAltM, 0.0f, coverage, lowerLocalCover, 1.0f, lowOpacity, 0.0f, 1.0f);
	} else {
		drawCloudLayer(lowerAltM, 0.0f, coverage, lowerLocalCover, 1.0f, lowOpacity, 0.0f, 1.0f);
		drawCloudLayer(upperAltM, 1.0f, upperGlobalCover, upperLocalCover, 1.55f, highOpacity, 13.7f, upperFlashScale);
	}
}

void GeoSphere::SetUpMaterials()
{
	// XXX: this has to be synced with the vertex format used in GeoPatch
	auto vtxFormat = GeoPatchContext::GetVertexFormatDesc();

	if (!m_hasPrebuiltAtmosParams) {
		GetSystemBody()->CalcAtmosphereParams(m_atmosphereParameters);
	}
	// normal star has a different setup path than geosphere terrain does
	if (GetSystemBody()->GetSuperType() == SystemBody::SUPERTYPE_STAR) {
		Graphics::MaterialDescriptor surfDesc;
		surfDesc.lighting = false;
		Graphics::RenderStateDesc rsd;
		m_surfaceMaterial.Reset(Pi::renderer->CreateMaterial("geosphere_star", surfDesc, rsd, vtxFormat));
	} else {
		// Request material for this star or planet, with or without
		// atmosphere. Separate material for surface and sky.
		Graphics::MaterialDescriptor surfDesc;
		const Uint32 effect_flags = m_terrain->GetSurfaceEffects();
		if (effect_flags & Terrain::EFFECT_LAVA)
			surfDesc.effect = Graphics::EFFECT_GEOSPHERE_TERRAIN_WITH_LAVA;
		else if (effect_flags & Terrain::EFFECT_WATER)
			surfDesc.effect = Graphics::EFFECT_GEOSPHERE_TERRAIN_WITH_WATER;
		else
			surfDesc.effect = Graphics::EFFECT_GEOSPHERE_TERRAIN;

		if ((GetSystemBody()->GetType() == SystemBody::TYPE_BROWN_DWARF) ||
			(GetSystemBody()->GetType() == SystemBody::TYPE_STAR_M)) {
			//dim star (emits and receives light)
			surfDesc.lighting = true;
			// emits light, so atmosphere should not affect visible light
			surfDesc.quality &= ~Graphics::HAS_ATMOSPHERE;
		} else {
			//planetoid with or without atmosphere
			surfDesc.lighting = true;
			if (m_atmosphereParameters.atmosDensity > 0.0) {
				surfDesc.quality |= Graphics::HAS_ATMOSPHERE;
			}
		}

		//solid blendmode
		Graphics::RenderStateDesc rsd;
		surfDesc.quality |= Graphics::HAS_ECLIPSES;
		const int scattering = Pi::config->Int("RealisticScattering");
		switch (scattering) {
		case 1:
			/* fallthrough */
		case 2:
			m_surfaceMaterial.Reset(Pi::renderer->CreateMaterial("rayleigh_geosphere_terrain", surfDesc, rsd, vtxFormat));
			break;
		default:
			m_surfaceMaterial.Reset(Pi::renderer->CreateMaterial("geosphere_terrain", surfDesc, rsd, vtxFormat));
			break;
		}

		m_texHi.Reset(Graphics::TextureBuilder::Model("textures/high.dds").GetOrCreateTexture(Pi::renderer, "model"));
		m_texLo.Reset(Graphics::TextureBuilder::Model("textures/low.dds").GetOrCreateTexture(Pi::renderer, "model"));
		m_texOceanSwell.Reset(Graphics::TextureBuilder("textures/ocean_waves_swell.png", Graphics::LINEAR_REPEAT, true, false, true, false, true).GetOrCreateTexture(Pi::renderer, "ocean"));
		m_texOceanChop.Reset(Graphics::TextureBuilder("textures/ocean_waves_chop.png", Graphics::LINEAR_REPEAT, true, false, true, false, true).GetOrCreateTexture(Pi::renderer, "ocean"));
		m_texTerrainRegolith.Reset(Graphics::TextureBuilder("textures/terrain_regolith.png", Graphics::LINEAR_REPEAT, true, false, true, false, true).GetOrCreateTexture(Pi::renderer, "terrain"));
		m_texTerrainCliff.Reset(Graphics::TextureBuilder("textures/terrain_cliff.png", Graphics::LINEAR_REPEAT, true, false, true, false, true).GetOrCreateTexture(Pi::renderer, "terrain"));
		m_texTerrainIce.Reset(Graphics::TextureBuilder("textures/terrain_ice.png", Graphics::LINEAR_REPEAT, true, false, true, false, true).GetOrCreateTexture(Pi::renderer, "terrain"));
		m_surfaceMaterial->SetTexture("texture0"_hash, m_texHi.Get());
		m_surfaceMaterial->SetTexture("texture1"_hash, m_texLo.Get());
		m_surfaceMaterial->SetTexture("oceanTexA"_hash, m_texOceanSwell.Get());
		m_surfaceMaterial->SetTexture("oceanTexB"_hash, m_texOceanChop.Get());
		m_surfaceMaterial->SetTexture("terrainRegolithTex"_hash, m_texTerrainRegolith.Get());
		m_surfaceMaterial->SetTexture("terrainCliffTex"_hash, m_texTerrainCliff.Get());
		m_surfaceMaterial->SetTexture("terrainIceTex"_hash, m_texTerrainIce.Get());
		if (m_texDemDetail.Valid()) {
			m_hasDemDetail = true;
		} else {
			m_hasDemDetail = false;
			if (!m_sbody || m_sbody->IsBlackHole() ||
				m_sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR ||
				m_sbody->GetType() == SystemBody::TYPE_BROWN_DWARF ||
				Pi::detail.planets < 1) {
				m_demStage = 3;
			}
		}
		m_surfaceMaterial->SetTexture("demDetailTex"_hash,
			m_hasDemDetail ? m_texDemDetail.Get() : GetOrCreateDummyDemTexture(Pi::renderer));

		std::vector<uint8_t> strataPixels;
		int lutW = 0, lutH = 0;
		float invPeriodM = 0.01f, strength = 0.0f;
		if (!m_isThumbnailOnly && m_terrain && m_terrain->BuildStratigraphicLutRGBA8(strataPixels, lutW, lutH, invPeriodM, strength)) {
			const vector3f sz{ static_cast<float>(lutW), static_cast<float>(lutH), 0.0f };
			const Graphics::TextureDescriptor desc(
				Graphics::TEXTURE_RGBA_8888, sz, Graphics::LINEAR_REPEAT,
				true, false, false, 0, Graphics::TEXTURE_2D);
			m_texStrataLut.Reset(Pi::renderer->CreateTexture(desc));
			if (m_texStrataLut.Valid()) {
				m_texStrataLut->Update(strataPixels.data(), sz, Graphics::TEXTURE_RGBA_8888);
				m_strataInvPeriodM = invPeriodM;
				m_strataStrength = strength;
				m_strataRelief = 1.35f;
				m_strataEnabled = 1.0f;
			}
		} else {
			m_texStrataLut.Reset();
			m_strataInvPeriodM = 0.01f;
			m_strataStrength = 0.0f;
			m_strataRelief = 0.0f;
			m_strataEnabled = 0.0f;
		}
		m_surfaceMaterial->SetTexture("strataLutTex"_hash,
			m_texStrataLut.Valid() ? m_texStrataLut.Get() : GetOrCreateDummyStrataTexture(Pi::renderer));
	}

	CreateAtmosphereMaterial();
}

void GeoSphere::RequestProceduralDem()
{
	const double radKm = m_sbody ? (m_sbody->GetRadius() * 0.001) : 6371.0;
	const int maxDemStage = (Pi::detail.planets >= 4 || (Pi::detail.planets >= 3 && radKm >= 5500.0)) ? 4 : 3;
	if (m_isThumbnailOnly || m_demStage >= maxDemStage || m_demJobPending || !m_terrain || !m_sbody)
		return;
	if (m_sbody->IsBlackHole() ||
		m_sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR ||
		m_sbody->GetType() == SystemBody::TYPE_BROWN_DWARF) {
		m_demStage = maxDemStage;
		return;
	}
	if (Pi::detail.planets < 1) {
		m_demStage = maxDemStage;
		return;
	}
	if (s_activeDemJobs.load(std::memory_order_relaxed) >= 2)
		return;

	const int nextStage = m_demStage + 1;
	int width = 128;
	int height = 64;
	if (nextStage == 2) {
		width = 512;
		height = 256;
	} else if (nextStage == 3) {
		if (radKm < 1500.0) {
			width = 1024;
			height = 512;
		} else {
			width = (Pi::detail.planets >= 2) ? 2048 : 1024;
			height = (Pi::detail.planets >= 2) ? 1024 : 512;
		}
	} else if (nextStage >= 4) {
		if (m_terrain->HasHeightMap() && m_terrain->GetHeightMapWidth() <= 2048) {
			m_demStage = maxDemStage;
			return;
		}
		if (radKm < 1500.0) {
			width = 2048;
			height = 1024;
		} else {
			width = 4096;
			height = 2048;
		}
	}
	if (m_terrain->HasHeightMap()) {
		width = std::max(1, std::min(width, m_terrain->GetHeightMapWidth()));
		height = std::max(1, std::min(height, m_terrain->GetHeightMapHeight()));
	}
	const bool hasWater = (m_terrain->GetSurfaceEffects() & Terrain::EFFECT_WATER) != 0;
	m_demJobPending = true;
	m_demJob = Pi::GetAsyncJobQueue()->Queue(new OrbitalDemJob(
		m_instanceId, m_terrain.Get(), width, height, m_sbody->GetRadius(), hasWater, nextStage));
}

void GeoSphere::UploadPendingDem(Graphics::Renderer *renderer)
{
	if (m_pendingDemPixels.empty() || !renderer || !m_surfaceMaterial.Valid())
		return;

	const bool useMipmaps = (m_pendingDemStage >= 3);
	const vector3f texSize{ static_cast<float>(m_pendingDemW), static_cast<float>(m_pendingDemH), 0.0f };
	const Graphics::TextureDescriptor desc(
		Graphics::TEXTURE_RGBA_8888, texSize, useMipmaps ? Graphics::LINEAR_REPEAT : Graphics::NEAREST_REPEAT,
		true, false, false, 0, Graphics::TEXTURE_2D);
	RefCountedPtr<Graphics::Texture> tex(renderer->CreateTexture(desc));
	if (tex.Valid()) {
		tex->Update(m_pendingDemPixels.data(), texSize, Graphics::TEXTURE_RGBA_8888);
		m_texDemDetail = tex;
		m_hasDemDetail = true;
		m_demStage = std::max(m_demStage, m_pendingDemStage);
		m_curDemH = std::max(m_pendingDemH, 1);
		m_demTexelRad = float(M_PI / double(std::max(m_pendingDemH, 1)));
		m_demFadeIn = 1.0f;
		m_surfaceMaterial->SetTexture("demDetailTex"_hash, m_texDemDetail.Get());
	}
	m_pendingDemPixels.clear();
	m_pendingDemW = 0;
	m_pendingDemH = 0;
	m_pendingDemStage = 0;
}

void GeoSphere::CreateAtmosphereMaterial()
{
	if (m_atmosphereParameters.atmosDensity <= 0.0f) {
		m_atmosphereMaterial.Reset();
		m_cloudMaterial.Reset();
		m_cloudInsideMaterial.Reset();
		m_cloudAboveMaterial.Reset();
		m_cloudAboveInsideMaterial.Reset();
		return;
	}

	Graphics::RenderStateDesc rsd;
	// atmosphere is blended over the background
	rsd.blendMode = Graphics::BLEND_ALPHA_ONE;
	rsd.cullMode = Graphics::CULL_FRONT;
	rsd.depthWrite = false;

	Graphics::MaterialDescriptor skyDesc;
	skyDesc.effect = Graphics::EFFECT_GEOSPHERE_SKY;
	skyDesc.lighting = true;
	skyDesc.quality |= Graphics::HAS_ECLIPSES;

	Graphics::VertexFormatDesc atmosVtxFmt = m_atmos->GetVertexFormat();

	const int scattering = Pi::config->Int("RealisticScattering");
	switch (scattering) {
	case 1:
		m_atmosphereMaterial.Reset(Pi::renderer->CreateMaterial("rayleigh_geosphere_sky_fast", skyDesc, rsd, atmosVtxFmt));
		break;
	case 2:
		m_atmosphereMaterial.Reset(Pi::renderer->CreateMaterial("rayleigh_geosphere_sky_full", skyDesc, rsd, atmosVtxFmt));
		break;
	default:
		m_atmosphereMaterial.Reset(Pi::renderer->CreateMaterial("geosphere_sky", skyDesc, rsd, atmosVtxFmt));
		break;
	}

	const SystemBody *sbody = GetSystemBody();
	const bool needsClouds = sbody &&
		sbody->GetSuperType() != SystemBody::SUPERTYPE_STAR &&
		sbody->GetType() != SystemBody::TYPE_BROWN_DWARF &&
		sbody->GetAtmSurfaceDensity() > 0.08;
	if (!needsClouds) {
		m_cloudMaterial.Reset();
		m_cloudInsideMaterial.Reset();
		m_cloudAboveMaterial.Reset();
		m_cloudAboveInsideMaterial.Reset();
		return;
	}

	Graphics::RenderStateDesc cloudRsd;
	cloudRsd.blendMode = Graphics::BLEND_ALPHA;
	cloudRsd.cullMode = Graphics::CULL_BACK;
	cloudRsd.depthTest = true;
	cloudRsd.depthWrite = false;

	Graphics::Texture *cloudTex = GetOrCreateCloudNoiseTexture(Pi::renderer);
	static const size_t s_cloudNoiseTexHash = "cloudNoiseTex"_hash;

	Graphics::MaterialDescriptor cloudDesc;
	cloudDesc.lighting = true;

	Graphics::RenderStateDesc cloudAboveRsd = cloudRsd;
	cloudAboveRsd.depthTest = false;
	m_cloudAboveMaterial.Reset(Pi::renderer->CreateMaterial("planet_clouds", cloudDesc, cloudAboveRsd, atmosVtxFmt));
	if (cloudTex) m_cloudAboveMaterial->SetTexture(s_cloudNoiseTexHash, cloudTex);

	if (m_isThumbnailOnly) {
		m_cloudMaterial.Reset();
		m_cloudInsideMaterial.Reset();
		m_cloudAboveInsideMaterial.Reset();
		return;
	}

	m_cloudMaterial.Reset(Pi::renderer->CreateMaterial("planet_clouds", cloudDesc, cloudRsd, atmosVtxFmt));
	if (cloudTex) m_cloudMaterial->SetTexture(s_cloudNoiseTexHash, cloudTex);

	Graphics::RenderStateDesc cloudInsideRsd = cloudRsd;
	cloudInsideRsd.cullMode = Graphics::CULL_FRONT;
	m_cloudInsideMaterial.Reset(Pi::renderer->CreateMaterial("planet_clouds", cloudDesc, cloudInsideRsd, atmosVtxFmt));
	if (cloudTex) m_cloudInsideMaterial->SetTexture(s_cloudNoiseTexHash, cloudTex);

	Graphics::RenderStateDesc cloudAboveInsideRsd = cloudInsideRsd;
	cloudAboveInsideRsd.depthTest = false;
	m_cloudAboveInsideMaterial.Reset(Pi::renderer->CreateMaterial("planet_clouds", cloudDesc, cloudAboveInsideRsd, atmosVtxFmt));
	if (cloudTex) m_cloudAboveInsideMaterial->SetTexture(s_cloudNoiseTexHash, cloudTex);
}
