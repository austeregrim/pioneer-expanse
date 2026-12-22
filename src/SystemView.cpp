// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "SystemView.h"
#include "pigui/PiGui.h"
#include "BaseSphere.h"
#include "BeltClusterBody.h"
#include "GameConfig.h"

#include "AnimationCurves.h"
#include "Background.h"
#include "Game.h"
#include "GasGiant.h"
#include "GasGiantJobs.h"
#include "GeoSphere.h"
#include "HyperspaceCloud.h"
#include "Input.h"
#include "ModelCache.h"
#include "Pi.h"
#include "Planet.h"
#include "Player.h"
#include "Random.h"
#include "SectorView.h"
#include "Space.h"
#include "SpaceStationType.h"
#include "Star.h"
#include "TerrainBody.h"
#include "gameconsts.h"
#include "ship/SupercruiseController.h"
#include "terrain/Terrain.h"
#include "graphics/VertexBuffer.h"
#include "matrix4x4.h"
#include "core/Log.h"

#include "galaxy/Galaxy.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemPath.h"
#include "galaxy/SystemBody.h"

#include "graphics/Drawables.h"
#include "graphics/Graphics.h"
#include "graphics/Material.h"
#include "graphics/Renderer.h"
#include "graphics/RenderState.h"
#include "graphics/TextureBuilder.h"
#include "graphics/Types.h"
#include "planet/PlanetGlobeRenderer.h"

#include "imgui/imgui.h"
#include "profiler/Profiler.h"
#include <SDL_keycode.h>
#include <atomic>

using namespace Graphics;

struct SystemMapViewport::AtlasBodyPrepResult {
	std::atomic<bool> done{ false };
	BaseSphere::PrebuiltInitData initData;
};

#ifdef __ANDROID__
struct SystemMapViewport::AtlasSimplePlanetResult {
	std::atomic<bool> done{ false };
	int texSize = 128;
	float sphereRadiusFrac = 0.84f;
	std::vector<uint8_t> rgba;
};
#endif

namespace {

#ifdef __ANDROID__
static float SimpleSmoothStep(float edge0, float edge1, float x)
{
	const float denom = edge1 - edge0;
	if (std::fabs(denom) < 1e-6f)
		return x >= edge1 ? 1.0f : 0.0f;
	const float t = Clamp((x - edge0) / denom, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

class AtlasSimplePlanetJob : public Job {
public:
	AtlasSimplePlanetJob(
		RefCountedPtr<StarSystem> system,
		const SystemBody *sbody,
		std::shared_ptr<SystemMapViewport::AtlasSimplePlanetResult> result) :
		m_system(std::move(system)),
		m_sbody(sbody),
		m_result(std::move(result))
	{
	}

	void OnRun() override
	{
		if (m_sbody && m_result) {
			constexpr int kEqW = 64;
			constexpr int kEqH = 32;
			constexpr int kTexSize = 128;

			RefCountedPtr<Terrain> terrain;
			terrain.Reset(Terrain::InstanceThumbnailTerrain(m_sbody));

			const double volLiquid = m_sbody->GetVolatileLiquid();
			const double volIces = m_sbody->GetVolatileIces();
			const int avgTemp = m_sbody->GetAverageTemp();

			std::vector<vector3f> eqColor(kEqW * kEqH, vector3f(0.45f, 0.45f, 0.48f));
			std::vector<float> eqSpec(kEqW * kEqH, 0.10f);
			std::vector<float> eqEmissive(kEqW * kEqH, 0.0f);

			if (terrain.Valid()) {
				std::vector<vector3d> pts(kEqW * kEqH);
				std::vector<double> heights(kEqW * kEqH, 0.0);
				for (int y = 0; y < kEqH; ++y) {
					const double v = (double(y) + 0.5) / double(kEqH);
					const double lat = (0.5 - v) * M_PI;
					const double cosLat = std::cos(lat);
					const double sinLat = std::sin(lat);
					for (int x = 0; x < kEqW; ++x) {
						const double u = (double(x) + 0.5) / double(kEqW);
						const double lon = u * (2.0 * M_PI) - M_PI;
						pts[size_t(y * kEqW + x)] = vector3d(cosLat * std::cos(lon), sinLat, cosLat * std::sin(lon)).Normalized();
					}
				}
				terrain->GetHeights(pts.data(), heights.data(), pts.size());

				for (size_t i = 0; i < pts.size(); ++i) {
					const double h = heights[i];
					const vector3d col = terrain->GetColor(pts[i], h, pts[i]);
					const float r = Clamp(float(col.x), 0.0f, 1.0f);
					const float g = Clamp(float(col.y), 0.0f, 1.0f);
					const float b = Clamp(float(col.z), 0.0f, 1.0f);
					eqColor[i] = vector3f(r, g, b);

					const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
					if (volLiquid > 0.001 && h <= 1e-4) {
						eqSpec[i] = 0.85f;
					} else if (h <= 1e-4 && avgTemp > 800) {
						eqSpec[i] = 0.25f;
						eqEmissive[i] = 0.65f;
					} else if (volIces > 0.01 && luma > 0.62f) {
						eqSpec[i] = 0.42f;
					} else {
						eqSpec[i] = 0.10f;
					}
				}
			}

			Color atmoCol(0, 0, 0, 0);
			double atmoDens = 0.0;
			if (m_sbody->HasAtmosphere()) {
				m_sbody->GetAtmosphereFlavor(&atmoCol, &atmoDens);
			}
			const float atmoStrength = (atmoDens > 0.001)
				? Clamp(float(std::log(1.0 + atmoDens * 1.6) * 0.58), 0.0f, 1.0f)
				: 0.0f;
			const vector3f atmoRgb(float(atmoCol.r) / 255.0f, float(atmoCol.g) / 255.0f, float(atmoCol.b) / 255.0f);

			// Primary star tint (blend slightly toward white like PlanetGlobeRenderer)
			vector3f starLightRgb(1.0f, 1.0f, 1.0f);
			if (m_system) {
				for (const SystemBody *starSb : m_system->GetStars()) {
					if (starSb) {
						const Color sc = starSb->GetStarColor();
						starLightRgb = vector3f(
							Clamp(0.25f + 0.75f * (float(sc.r) / 255.0f), 0.0f, 1.0f),
							Clamp(0.25f + 0.75f * (float(sc.g) / 255.0f), 0.0f, 1.0f),
							Clamp(0.25f + 0.75f * (float(sc.b) / 255.0f), 0.0f, 1.0f));
						break;
					}
				}
			}

			const bool hasRings = m_sbody->HasRings();
			const float sphereFrac = hasRings ? 0.46f : 0.84f;
			const double spinYaw = m_sbody->HasRotationPhase()
				? m_sbody->GetRotationPhaseAtStart()
				: (double(m_sbody->GetSeed() & 0xFFu) * (2.0 * M_PI / 256.0));
			const double pitchDeg = hasRings ? 22.0 : 12.0;
			const double rollDeg = hasRings ? 14.0 : Clamp(RAD2DEG(m_sbody->GetAxialTilt()) * 0.35, -18.0, 18.0);
			const matrix3x3f viewRot =
				matrix3x3f::RotateZ(float(DEG2RAD(rollDeg))) *
				matrix3x3f::RotateX(float(DEG2RAD(pitchDeg))) *
				matrix3x3f::RotateY(float(spinYaw));
			const matrix3x3f invViewRot = viewRot.Transpose();

			// Ring plane normal in view space (body local +Y transformed by viewRot)
			const vector3f ringNormalView = (viewRot * vector3f(0.0f, 1.0f, 0.0f)).Normalized();
			float ringMinR = 1.3f;
			float ringMaxR = 2.0f;
			vector3f ringBaseRgb(0.75f, 0.72f, 0.68f);
			float ringBaseAlpha = 0.0f;
			if (hasRings) {
				const RingStyle &rs = m_sbody->GetRings();
				ringMinR = Clamp(float(rs.minRadius.ToDouble()), 1.12f, 2.5f);
				ringMaxR = Clamp(float(rs.maxRadius.ToDouble()), ringMinR + 0.15f, 3.2f);
				ringBaseRgb = vector3f(float(rs.baseColor.r) / 255.0f, float(rs.baseColor.g) / 255.0f, float(rs.baseColor.b) / 255.0f);
				ringBaseAlpha = Clamp(float(rs.baseColor.a) / 255.0f, 0.35f, 0.88f);
			}
			const float ringSeedPhase = float(m_sbody->GetSeed() & 0x3FFu) * 0.17f;

			const vector3f keyL = vector3f(0.38f, 0.28f, 0.88f).Normalized();
			const vector3f viewV(0.0f, 0.0f, 1.0f);
			const vector3f halfH = (keyL + viewV).Normalized();
			const bool hasStaticClouds = (atmoDens > 0.15 && volLiquid > 0.02);

			auto sampleEq = [&](const vector3f &dir, vector3f &outCol, float &outSpec, float &outEmis) {
				const float lon = std::atan2(dir.z, dir.x); // [-pi, pi]
				const float lat = std::asin(Clamp(dir.y, -1.0f, 1.0f)); // [-pi/2, pi/2]
				float fu = (lon + float(M_PI)) * (float(kEqW) / float(2.0 * M_PI)) - 0.5f;
				float fv = (float(M_PI * 0.5) - lat) * (float(kEqH) / float(M_PI)) - 0.5f;

				while (fu < 0.0f) fu += float(kEqW);
				while (fu >= float(kEqW)) fu -= float(kEqW);
				fv = Clamp(fv, 0.0f, float(kEqH - 1));

				const int x0 = int(std::floor(fu)) % kEqW;
				const int x1 = (x0 + 1) % kEqW;
				const float tx = fu - std::floor(fu);

				const int y0 = std::min(kEqH - 1, int(std::floor(fv)));
				const int y1 = std::min(kEqH - 1, y0 + 1);
				const float ty = fv - float(y0);

				const size_t i00 = size_t(y0 * kEqW + x0);
				const size_t i10 = size_t(y0 * kEqW + x1);
				const size_t i01 = size_t(y1 * kEqW + x0);
				const size_t i11 = size_t(y1 * kEqW + x1);

				const vector3f c0 = eqColor[i00] * (1.0f - tx) + eqColor[i10] * tx;
				const vector3f c1 = eqColor[i01] * (1.0f - tx) + eqColor[i11] * tx;
				outCol = c0 * (1.0f - ty) + c1 * ty;

				const float s0 = eqSpec[i00] * (1.0f - tx) + eqSpec[i10] * tx;
				const float s1 = eqSpec[i01] * (1.0f - tx) + eqSpec[i11] * tx;
				outSpec = s0 * (1.0f - ty) + s1 * ty;

				const float e0 = eqEmissive[i00] * (1.0f - tx) + eqEmissive[i10] * tx;
				const float e1 = eqEmissive[i01] * (1.0f - tx) + eqEmissive[i11] * tx;
				outEmis = e0 * (1.0f - ty) + e1 * ty;
			};

			auto evalRing = [&](float px, float py, float &outZ, vector3f &outRgb, float &outAlpha) -> bool {
				outAlpha = 0.0f;
				if (!hasRings || std::fabs(ringNormalView.z) < 1e-4f)
					return false;
				// Intersect view ray (px, py, t) with plane ringNormalView . (px, py, t) = 0
				const float zHit = -(ringNormalView.x * px + ringNormalView.y * py) / ringNormalView.z;
				const vector3f hitPos(px, py, zHit);
				const float r = hitPos.Length();
				if (r < ringMinR || r > ringMaxR)
					return false;

				const float u = Clamp((r - ringMinR) / std::max(0.05f, ringMaxR - ringMinR), 0.0f, 1.0f);
				const float edgeFade = SimpleSmoothStep(0.0f, 0.06f, u) * (1.0f - SimpleSmoothStep(0.92f, 1.0f, u));
				const float bandA = 0.5f + 0.5f * std::sin(u * 34.0f + ringSeedPhase);
				const float bandB = 0.5f + 0.5f * std::sin(u * 13.0f - ringSeedPhase * 0.6f);
				const float gap = SimpleSmoothStep(0.0f, 0.14f, std::fabs(u - 0.62f));
				const float density = (0.38f + 0.42f * bandA + 0.20f * bandB) * (0.22f + 0.78f * gap) * edgeFade;
				const float alpha = Clamp(ringBaseAlpha * density, 0.0f, 0.90f);
				if (alpha <= 0.01f)
					return false;

				// Cast planet shadow onto ring
				float shadow = 1.0f;
				const float projL = hitPos.Dot(keyL);
				if (projL < 0.0f) {
					const float perpSq = std::max(0.0f, hitPos.LengthSqr() - projL * projL);
					if (perpSq < 1.05f) {
						shadow = 0.16f + 0.84f * SimpleSmoothStep(0.92f, 1.05f, std::sqrt(perpSq));
					}
				}
				const float shade = (0.55f + 0.45f * std::fabs(ringNormalView.Dot(keyL))) * shadow;
				outZ = zHit;
				outRgb = vector3f(
					Clamp(ringBaseRgb.x * starLightRgb.x * shade * (0.85f + 0.25f * bandA), 0.0f, 1.0f),
					Clamp(ringBaseRgb.y * starLightRgb.y * shade * (0.85f + 0.25f * bandA), 0.0f, 1.0f),
					Clamp(ringBaseRgb.z * starLightRgb.z * shade * (0.85f + 0.25f * bandA), 0.0f, 1.0f));
				outAlpha = alpha;
				return true;
			};

			m_result->texSize = kTexSize;
			m_result->sphereRadiusFrac = sphereFrac;
			m_result->rgba.assign(size_t(kTexSize * kTexSize * 4), 0);

			for (int iy = 0; iy < kTexSize; ++iy) {
				// UV y=0 is bottom in OpenGL, matching our atlas quad UVs
				const float v = (float(iy) + 0.5f) / float(kTexSize);
				const float py = (v * 2.0f - 1.0f) / sphereFrac;
				for (int ix = 0; ix < kTexSize; ++ix) {
					const float u = (float(ix) + 0.5f) / float(kTexSize);
					const float px = (u * 2.0f - 1.0f) / sphereFrac;
					const float r2 = px * px + py * py;
					const float r = std::sqrt(r2);

					float ringZ = -10.0f;
					vector3f ringRgb(0.0f);
					float ringA = 0.0f;
					const bool hitRing = evalRing(px, py, ringZ, ringRgb, ringA);

					vector3f outRgb(0.0f);
					float outA = 0.0f;

					// Back half of ring (behind sphere center plane)
					if (hitRing && ringZ < 0.0f) {
						outRgb = ringRgb;
						outA = ringA;
					}

					// Planet sphere + soft atmospheric outer halo
					if (r < 1.15f) {
						vector3f pRgb(0.0f);
						float pA = 0.0f;

						if (r < 1.0f) {
							const float nz = std::sqrt(std::max(0.0f, 1.0f - r2));
							const vector3f N(px, py, nz);
							const vector3f Nr = (invViewRot * N).Normalized();

							vector3f albedo;
							float specStrength = 0.10f;
							float emissive = 0.0f;
							sampleEq(Nr, albedo, specStrength, emissive);

							if (hasStaticClouds) {
								const float w1 = std::sin(Nr.x * 5.2f + Nr.z * 3.8f + ringSeedPhase) * std::cos(Nr.y * 6.4f - Nr.x * 2.1f);
								const float w2 = std::sin(Nr.z * 9.7f - Nr.y * 7.3f + ringSeedPhase * 1.4f);
								const float cloudMask = SimpleSmoothStep(0.18f, 0.72f, 0.55f * w1 + 0.45f * w2 + 0.15f) * 0.26f;
								const vector3f cloudRgb(0.95f, 0.96f, 0.99f);
								albedo = albedo * (1.0f - cloudMask) + cloudRgb * cloudMask;
								specStrength *= (1.0f - cloudMask * 0.85f);
							}

							const float ndotl = std::max(0.0f, N.Dot(keyL));
							const float diff = std::pow(ndotl, 0.88f);
							const float amb = 0.045f;

							const float specPow = (specStrength > 0.6f) ? 42.0f : 14.0f;
							const float ndoth = std::max(0.0f, N.Dot(halfH));
							const float spec = std::pow(ndoth, specPow) * specStrength * SimpleSmoothStep(0.0f, 0.25f, ndotl) * 0.72f;

							pRgb.x = albedo.x * (starLightRgb.x * diff + amb) + starLightRgb.x * spec + albedo.x * emissive;
							pRgb.y = albedo.y * (starLightRgb.y * diff + amb) + starLightRgb.y * spec + albedo.y * emissive;
							pRgb.z = albedo.z * (starLightRgb.z * diff + amb) + starLightRgb.z * spec + albedo.z * emissive;

							if (atmoStrength > 0.01f) {
								const float fres = std::pow(Clamp(1.0f - nz, 0.0f, 1.0f), 2.7f);
								const float dayTerm = SimpleSmoothStep(-0.22f, 0.55f, N.Dot(keyL));
								const float hazeMix = Clamp(atmoStrength * (0.09f + 0.68f * fres) * dayTerm, 0.0f, 0.85f);
								const vector3f hazeCol(
									atmoRgb.x * (0.35f + 0.65f * starLightRgb.x),
									atmoRgb.y * (0.35f + 0.65f * starLightRgb.y),
									atmoRgb.z * (0.35f + 0.65f * starLightRgb.z));
								pRgb = pRgb * (1.0f - hazeMix) + hazeCol * (0.95f * hazeMix);
							}

							pA = 1.0f - SimpleSmoothStep(0.965f, 1.0f, r);
						} else if (atmoStrength > 0.01f) {
							const float halo = (1.0f - SimpleSmoothStep(0.965f, 1.15f, r)) * atmoStrength * 0.42f;
							const float ndotlHalo = SimpleSmoothStep(-0.30f, 0.55f, (px / std::max(0.01f, r)) * keyL.x + (py / std::max(0.01f, r)) * keyL.y);
							pRgb = vector3f(
								atmoRgb.x * starLightRgb.x,
								atmoRgb.y * starLightRgb.y,
								atmoRgb.z * starLightRgb.z);
							pA = halo * (0.20f + 0.80f * ndotlHalo);
						}

						if (pA > 0.001f) {
							const float invA = 1.0f - pA;
							const float newA = pA + outA * invA;
							if (newA > 1e-4f) {
								outRgb = (pRgb * pA + outRgb * (outA * invA)) * (1.0f / newA);
							}
							outA = newA;
						}
					}

					// Front half of ring (in front of sphere center plane)
					if (hitRing && ringZ >= 0.0f) {
						const float invA = 1.0f - ringA;
						const float newA = ringA + outA * invA;
						if (newA > 1e-4f) {
							outRgb = (ringRgb * ringA + outRgb * (outA * invA)) * (1.0f / newA);
						}
						outA = newA;
					}

					const size_t idx = size_t((iy * kTexSize + ix) * 4);
					m_result->rgba[idx + 0] = uint8_t(Clamp(outRgb.x * 255.0f, 0.0f, 255.0f));
					m_result->rgba[idx + 1] = uint8_t(Clamp(outRgb.y * 255.0f, 0.0f, 255.0f));
					m_result->rgba[idx + 2] = uint8_t(Clamp(outRgb.z * 255.0f, 0.0f, 255.0f));
					m_result->rgba[idx + 3] = uint8_t(Clamp(outA * 255.0f, 0.0f, 255.0f));
				}
			}
		}
		if (m_result) {
			m_result->done.store(true, std::memory_order_release);
		}
	}

	void OnFinish() override {}

private:
	RefCountedPtr<StarSystem> m_system;
	const SystemBody *m_sbody = nullptr;
	std::shared_ptr<SystemMapViewport::AtlasSimplePlanetResult> m_result;
};
#endif

vector3d GetAtlasSpherePointFromCorners(const double x, const double y, const vector3d *corners)
{
	return (corners[0] + x * (1.0 - y) * (corners[1] - corners[0]) + x * y * (corners[2] - corners[0]) + (1.0 - x) * y * (corners[3] - corners[0])).Normalized();
}

class AtlasLivePrepJob : public Job {
public:
	AtlasLivePrepJob(
		RefCountedPtr<StarSystem> system,
		const SystemBody *sbody,
		std::shared_ptr<SystemMapViewport::AtlasBodyPrepResult> result,
		bool atmosOnly,
		int gasThumbSize) :
		m_system(std::move(system)),
		m_sbody(sbody),
		m_result(std::move(result)),
		m_atmosOnly(atmosOnly),
		m_gasThumbSize(gasThumbSize)
	{
	}

	void OnRun() override
	{
		if (m_sbody && m_result) {
			const bool needsAtmos = (m_sbody->GetSuperType() != SystemBody::SUPERTYPE_STAR) &&
				(m_sbody->HasAtmosphere() || m_sbody->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT);
			if (needsAtmos) {
				m_sbody->CalcAtmosphereParams(m_result->initData.atmosParams);
				m_result->initData.hasAtmosParams = true;
			}

			if (!m_atmosOnly) {
				m_result->initData.terrain.Reset(Terrain::InstanceThumbnailTerrain(m_sbody));
				if (m_result->initData.terrain.Valid()) {
					if (m_sbody->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT) {
						const int dim = std::max(8, m_gasThumbSize);
						const double fracStep = 1.0 / double(dim - 1);
						const Terrain *pTerrain = m_result->initData.terrain.Get();
						for (int i = 0; i < NUM_PATCHES; ++i) {
							Color *colors = new Color[size_t(dim) * size_t(dim)];
							const vector3d *corners = &GasGiantJobs::GetPatchFaces(i, 0);
							for (int v = 0; v < dim; ++v) {
								const double vstep = double(v) * fracStep;
								for (int u = 0; u < dim; ++u) {
									const double ustep = double(u) * fracStep;
									const vector3d p = GetAtlasSpherePointFromCorners(ustep, vstep, corners);
									const vector3d colour = pTerrain->GetColor(p, 0.0, p);
									Color &col = colors[u + v * dim];
									col.r = Uint8(Clamp(colour.x * 255.0, 0.0, 255.0));
									col.g = Uint8(Clamp(colour.y * 255.0, 0.0, 255.0));
									col.b = Uint8(Clamp(colour.z * 255.0, 0.0, 255.0));
									col.a = 255;
								}
							}
							m_result->initData.gasFaceColors[i].reset(colors);
						}
						m_result->initData.gasThumbSize = dim;
					} else {
						const vector3d probeDir(0.0, 1.0, 0.0);
						double probeHeight = 0.0;
						m_result->initData.terrain->GetHeights(&probeDir, &probeHeight, 1);
					}
				}
			}
		}
		if (m_result) {
			m_result->done.store(true, std::memory_order_release);
		}
	}

	void OnFinish() override {}

private:
	RefCountedPtr<StarSystem> m_system;
	const SystemBody *m_sbody = nullptr;
	std::shared_ptr<SystemMapViewport::AtlasBodyPrepResult> m_result;
	bool m_atmosOnly = false;
	int m_gasThumbSize = 16;
};

std::string ResolveAtlasStationModelName(const SystemBody *sbody)
{
	if (!sbody)
		return std::string();
	const SpaceStationType *stType = nullptr;
	const std::string &stationTypeName = sbody->GetSpaceStationType();
	if (!stationTypeName.empty()) {
		stType = SpaceStationType::FindByName(stationTypeName);
	}
	if (!stType) {
		Random rand(sbody->GetSeed());
		stType = SpaceStationType::RandomStationType(rand, false);
	}
	return stType ? stType->ModelName() : std::string();
}

} // namespace

static constexpr Uint16 N_VERTICES_MAX = 100;
static const float MIN_ZOOM = 1e-30f; // Just to avoid having 0
static const float MAX_ZOOM = 1e30f;
static const float MIN_ATLAS_ZOOM = 0.5f; // Just to avoid having 0
static const float MAX_ATLAS_ZOOM = 2.0f;
static const float ZOOM_IN_SPEED = 3;
static const float ZOOM_OUT_SPEED = 3;
static const float WHEEL_SENSITIVITY = .1f; // Should be a variable in user settings.
static const double DEFAULT_VIEW_DISTANCE = 10.0;
static const int MAX_TRANSITION_FRAMES = 60;

static const float ATLAS_SCROLL_SENS = .1f;

namespace {
	static bool too_near(const vector3f &a, const vector3f &b, const vector2f &gain, float width)
	{
		return std::abs(a.x - b.x) < gain.x && std::abs(a.y - b.y) < gain.y
			// Gliese852:
			// we don’t want to group objects that simply overlap and are located at different distances
			// therefore, depth is also taken into account, we have z_NDC (normalized device coordinates)
			// in order to make a strict translation of delta z_NDC into delta "pixels", one also needs to know
			// the z coordinates in the camera space. I plan to implement this later
			// at the moment I just picked up a number that works well (6.0)
			&& std::abs(a.z - b.z) * width * 6.0 < gain.x;
	}
}

// ─── System View ─────────────────────────────────────────────────────────────

SystemView::SystemView(Game *game) :
	View("SystemView"),
	m_game(game),
	m_displayMode(Mode::Orrery),
	m_systemSelectionMode(SystemSelectionMode::SELECTED_SYSTEM),
	m_viewingCurrentSystem(false),
	m_unexplored(true)
{
	m_map.reset(new SystemMapViewport(Pi::GetApp()));
	m_map->GetStarportHeightAboveTerrain = sigc::mem_fun(this, &SystemView::CalculateStarportHeight);

	RefreshShips();
	m_planner = Pi::planner;
}

SystemView::~SystemView()
{
}

void SystemView::CalculateShipPositionAtTime(const Ship *s, const Orbit &o, double t, vector3d &pos)
{
	pos = vector3d(0., 0., 0.);
	FrameId shipFrameId = s->GetFrame();
	Frame *sFrame = Frame::GetFrame(shipFrameId);
	if (!sFrame) return;
	FrameId shipNonRotFrameId = sFrame->GetNonRotFrame();
	// if the ship is in a rotating frame, we will rotate it with the frame
	if (sFrame->IsRotFrame()) {
		vector3d rpos(0.0);
		Frame *rotframe = Frame::GetFrame(shipFrameId);
		if (t == m_game->GetTime()) {
			pos = s->GetPositionRelTo(m_game->GetSpace()->GetRootFrame());
			return;
		} else
			rpos = s->GetPositionRelTo(shipNonRotFrameId) * rotframe->GetOrient() * matrix3x3d::RotateY(rotframe->GetAngSpeed() * (t - m_game->GetTime())) * rotframe->GetOrient().Transpose();
		vector3d fpos(0.0);
		CalculateFramePositionAtTime(shipNonRotFrameId, t, fpos);
		pos += fpos + rpos;
	} else {
		vector3d fpos(0.0);
		CalculateFramePositionAtTime(shipNonRotFrameId, t, fpos);
		pos += (fpos + o.OrbitalPosAtTime(t - m_game->GetTime()));
	}
}

//frame must be nonrotating
void SystemView::CalculateFramePositionAtTime(FrameId frameId, double t, vector3d &pos)
{
	if (frameId == m_game->GetSpace()->GetRootFrame())
		pos = vector3d(0., 0., 0.);
	else {
		Frame *frame = Frame::GetFrame(frameId);
		CalculateFramePositionAtTime(frame->GetParent(), t, pos);
		pos += frame->GetSystemBody()->GetOrbit().OrbitalPosAtTime(t);
	}
}

double SystemView::CalculateStarportHeight(const SystemBody *body)
{
	if (!body)
		return 0.0;

	// if we look at the current system, the relief is known, we take the height from the physical body
	if (m_viewingCurrentSystem && m_game->IsNormalSpace()) {
		if (Body *physBody = m_game->GetSpace()->FindBodyForPath(&(body->GetPath()))) {
			return physBody->GetPosition().Length();
		}
	}

	// if the remote system (or older save missing a newly generated starport) - take the radius of the planet
	return body->GetParent() ? body->GetParent()->GetRadius() : body->GetRadius();
}

void SystemView::RefreshShips(void)
{
	m_contacts.clear();
	auto bs = m_game->GetSpace()->GetBodies();
	for (auto s = bs.begin(); s != bs.end(); s++) {
		if ((*s) != Pi::player &&
			(*s)->GetType() == ObjectType::SHIP) {

			const auto c = static_cast<Ship *>(*s);
			if (!SupercruiseController::IsShipVisibleToPlayer(Pi::player, c))
				continue;
			m_contacts.push_back(std::make_pair(c, c->ComputeOrbit()));
		}
	}
}

void SystemView::RefreshClouds(void)
{
	m_clouds.clear();
	for (auto body : m_game->GetSpace()->GetBodies()) {
		if (body->GetType() == ObjectType::HYPERSPACECLOUD) {
			const auto cloud = static_cast<HyperspaceCloud *>(body);
			// Never show cloud remnants
			if (cloud->GetShip() != nullptr) {
				m_clouds.push_back(cloud);
			}
		}
	}
}

void SystemView::AddShipTracks(double time)
{
	using Col = SystemMapViewport::ColorIndex;

	// offset - translate vector to selected object, scaled to camera scale
	for (auto s = m_contacts.begin(); s != m_contacts.end(); s++) {
		vector3d pos(0.0);
		CalculateShipPositionAtTime((*s).first, (*s).second, time, pos);
		//draw highlighted orbit for selected ship
		Projectable p = { Projectable::OBJECT, Projectable::SHIP, s->first, pos };
		const bool isSelected = *m_map->GetSelectedObject() == p;
		m_map->AddObjectTrack(p);

		if (m_map->GetShipDrawing() == ORBITS && s->first->GetFlightState() == Ship::FlightState::FLYING) {
			const Color orbitColor = isSelected ? m_map->svColor[Col::SELECTED_SHIP_ORBIT] : m_map->svColor[Col::SHIP_ORBIT];
			vector3d framepos(0.0);
			CalculateFramePositionAtTime(s->first->GetFrame(), time, framepos);
			m_map->AddOrbitTrack({ Projectable::ORBIT, Projectable::SHIP, s->first, framepos }, &s->second, orbitColor, 0);
		}
	}
}

void SystemView::AddCloudTracks(double time)
{
	auto mode = m_map->GetCloudDrawing();
	auto frame = m_game->GetSpace()->GetRootFrame();
	for (auto cloud : m_clouds) {
		Projectable p = { Projectable::OBJECT, Projectable::BODY, cloud, cloud->GetPositionRelTo(frame) };
		if (cloud->IsArrival() && (mode == CLOUD_ON || mode == CLOUD_ARRIVAL)) {
			m_map->AddObjectTrack(p);
		} else if(!cloud->IsArrival() && (mode == CLOUD_ON || mode == CLOUD_DEPARTURE)) {
			m_map->AddObjectTrack(p);
		}
	}
}

void SystemView::RefreshBeltClusters(void)
{
	m_beltClusters.clear();
	if (!m_game || !m_game->GetSpace())
		return;
	for (Body *body : m_game->GetSpace()->GetBeltClusters()) {
		if (body && !body->IsDead()) {
			m_beltClusters.push_back(body);
		}
	}
}

void SystemView::AddBeltClusterTracks(double atTime)
{
	if (!m_game || !m_game->GetSpace() || !m_game->GetSpace()->GetStarSystem())
		return;
	const StarSystem *sys = m_game->GetSpace()->GetStarSystem().Get();
	const auto &belts = sys->GetAsteroidBelts();
	for (Body *cluster : m_beltClusters) {
		if (!cluster || cluster->IsDead() || !cluster->IsType(ObjectType::BELTCLUSTER))
			continue;
		const BeltClusterBody *cb = static_cast<const BeltClusterBody *>(cluster);
		vector3d framePos(0.0);
		CalculateFramePositionAtTime(cluster->GetFrame(), atTime, framePos);

		vector3d localPos = cluster->GetPosition();
		for (const AsteroidBelt &belt : belts) {
			if (belt.id != cb->GetBeltId())
				continue;
			for (const BeltCluster &cl : belt.clusters) {
				if (cl.id == cb->GetClusterId()) {
					const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
					localPos = belt.GetClusterPosInHostFrame(cl, atTime, hostMassKg);
					break;
				}
			}
			break;
		}
		Projectable p = { Projectable::OBJECT, Projectable::BODY, cluster, framePos + localPos };
		m_map->AddObjectTrack(p);
	}
}

void SystemView::Update()
{
	const float ft = Pi::GetFrameTime();
	m_map->SetReferenceTime(m_game->GetTime());

	SystemPath path;
	if (m_systemSelectionMode == SystemSelectionMode::CURRENT_SYSTEM) {
		if (m_game->IsNormalSpace()) {
			path = m_game->GetSpace()->GetStarSystem()->GetPath();
		} else {
			//path = m_game->GetSectorView()->GetCurrent();
			path = m_game->GetHyperspaceSource();
		}
		m_viewingCurrentSystem = true;
	} else {
		path = m_game->GetSectorView()->GetSelected().SystemOnly();
		m_viewingCurrentSystem = m_game->IsNormalSpace() && m_game->GetSpace()->GetStarSystem()->GetPath().IsSameSystem(path);
	}

	RefCountedPtr<StarSystem> system = m_map->GetCurrentSystem();
	if (m_viewingCurrentSystem && m_game->IsNormalSpace() && m_game->GetSpace()->GetStarSystem() &&
		m_game->GetSpace()->GetStarSystem()->IsInterstellarVoid()) {
		RefCountedPtr<StarSystem> voidSys = m_game->GetSpace()->GetStarSystem();
		if (system != voidSys) {
			system = voidSys;
			m_unexplored = system->GetUnexplored();
			m_map->SetCurrentSystem(system);
		}
	} else if (!system || (system->GetUnexplored() != m_unexplored || !system->GetPath().IsSameSystem(path))) {
		system = m_game->GetGalaxy()->GetStarSystem(path);
		m_unexplored = system->GetUnexplored();
		m_map->SetCurrentSystem(system);
	}

	const uint64_t discVer = m_game->GetGalaxy() ? m_game->GetGalaxy()->GetBodyDiscoveryVersion() : 0;
	if (discVer != m_lastDiscoveryVersion) {
		m_lastDiscoveryVersion = discVer;
		m_map->RefreshDiscoveryLayout();
	}

	m_map->Update(ft);
	m_map->HandleInput(ft);

	if (m_map->GetShipDrawing() != OFF) {
		RefreshShips();

		Projectable *viewed = m_map->GetViewedObject();
		// if we are attached to the ship, check if we not deleted it in the previous frame
		if (viewed->type != Projectable::NONE && viewed->base == Projectable::SHIP) {
			auto bs = m_game->GetSpace()->GetBodies();
			if (std::find(bs.begin(), bs.end(), viewed->ref.body) == bs.end())
				m_map->ResetViewpoint();
		}

		Projectable *selected = m_map->GetSelectedObject();
		if (selected->type != Projectable::NONE && selected->base == Projectable::SHIP) {
			auto bs = m_game->GetSpace()->GetBodies();
			if (std::find(bs.begin(), bs.end(), selected->ref.body) == bs.end())
				selected->type = Projectable::NONE;
		}
	}

	if (m_map->GetCloudDrawing() != CLOUD_OFF) {
		RefreshClouds();
	}

	if (m_game->IsNormalSpace() && m_viewingCurrentSystem) {
		RefreshBeltClusters();
		Projectable *viewed = m_map->GetViewedObject();
		if (viewed->type != Projectable::NONE && viewed->base == Projectable::BODY) {
			auto bs = m_game->GetSpace()->GetBodies();
			if (std::find(bs.begin(), bs.end(), viewed->ref.body) == bs.end())
				m_map->ResetViewpoint();
		}
		Projectable *selected = m_map->GetSelectedObject();
		if (selected->type != Projectable::NONE && selected->base == Projectable::BODY) {
			auto bs = m_game->GetSpace()->GetBodies();
			if (std::find(bs.begin(), bs.end(), selected->ref.body) == bs.end())
				selected->type = Projectable::NONE;
		}
	}

	if (m_game->IsNormalSpace() && m_viewingCurrentSystem) {
		using Col = SystemMapViewport::ColorIndex;

		double time = m_map->GetTime();

		// draw ships
		if (m_map->GetShipDrawing() != OFF) {
			AddShipTracks(time);
		}

		// draw clouds
		if (m_map->GetCloudDrawing() != CLOUD_OFF) {
			AddCloudTracks(time);
		}

		// draw asteroid belt clusters (only if system is explored)
		if (system && !system->GetUnexplored()) {
			AddBeltClusterTracks(time);
		}

		// draw player and planner
		vector3d ppos(0.0);
		Orbit playerOrbit = Pi::player->ComputeOrbit();
		Body *PlayerBody = static_cast<Body *>(Pi::player);

		CalculateShipPositionAtTime(static_cast<Ship *>(Pi::player), playerOrbit, time, ppos);
		m_map->AddObjectTrack({ Projectable::OBJECT, Projectable::PLAYER, PlayerBody, ppos });

		FrameId playerNonRotFrameId = Frame::GetFrame(PlayerBody->GetFrame())->GetNonRotFrame();
		Frame *playerNonRotFrame = Frame::GetFrame(playerNonRotFrameId);
		SystemBody *playerAround = playerNonRotFrame->GetSystemBody();

		vector3d offset(0.0);
		CalculateFramePositionAtTime(playerNonRotFrameId, time, offset);

		if (Pi::player->GetFlightState() == Ship::FlightState::FLYING) {
			const double planetRadius = playerAround->GetRadius();
			m_map->AddOrbitTrack({ Projectable::ORBIT, Projectable::PLAYER, PlayerBody, offset }, &playerOrbit, m_map->svColor[Col::PLAYER_ORBIT], planetRadius);
		}
	}
}

void SystemView::Draw3D()
{
	PROFILE_SCOPED()
	m_renderer->ClearScreen();

	auto *background = m_game->GetSpace()->GetBackground();
	Uint32 cachedFlags = background->GetDrawFlags();

	if (!m_game->IsNormalSpace() || !m_viewingCurrentSystem)
		background->SetDrawFlags(Background::Container::DRAW_SKYBOX);

	m_map->SetBackground(background);

	m_map->SetDisplayMode(m_displayMode);
	m_map->Draw3D();

	background->SetDrawFlags(cachedFlags);
}

void SystemView::OnSwitchTo()
{
	if (m_map)
		m_map->ActivateInput();
}

void SystemView::OnSwitchFrom()
{
	// because ships from the previous system may remain after last update
	// m_projected.clear();
	if (m_map) {
		m_map->DeactivateInput();
		m_map->ReleaseMouseCapture();
	}
}

void SystemView::SetSystemSelectionMode(SystemSelectionMode systemMode)
{
	if (m_systemSelectionMode != systemMode) {
		m_systemSelectionMode = systemMode;
	}
}

// ─── System Map Input ────────────────────────────────────────────────────────

void SystemMapViewport::InputBindings::RegisterBindings()
{
	mapViewMoveForward = AddAxis("BindMapViewMoveForward");
	mapViewMoveLeft = AddAxis("BindMapViewMoveLeft");
	mapViewPitch = AddAxis("BindMapViewPitch");
	mapViewYaw = AddAxis("BindMapViewYaw");
	mapViewZoom = AddAxis("BindMapViewZoom");
}

void SystemMapViewport::ActivateInput()
{
	if (m_inputActive || !m_app || !m_app->GetInput())
		return;
	m_app->GetInput()->AddInputFrame(&m_input);
	m_inputActive = true;
}

void SystemMapViewport::DeactivateInput()
{
	if (!m_inputActive || !m_app || !m_app->GetInput())
		return;
	m_app->GetInput()->RemoveInputFrame(&m_input);
	m_inputActive = false;
}

// ─── System Map Display ──────────────────────────────────────────────────────

SystemMapViewport::SystemMapViewport(GuiApplication *app) :
	m_input(app->GetInput()),
	m_app(app),
	m_renderer(app->GetRenderer()),
	m_displayMode(SystemView::Mode::Orrery),
	m_atlasZoom(1.0f),
	m_atlasZoomTo(1.0f),
	m_atlasPos(vector2f()),
	m_showGravpoints(false),
	m_showL4L5(LAG_OFF),
	m_shipDrawing(OFF),
	m_cloudDrawing(CLOUD_ON),
	m_gridDrawing(GridDrawing::OFF),
	m_rot_x(50),
	m_rot_y(0),
	m_zoom(1.0f / float(AU)),
	m_trans(0.0),
	m_transTo(0.0),
	m_realtime(true)
{
	m_input.RegisterBindings();

	Graphics::MaterialDescriptor lineMatDesc;

	Graphics::RenderStateDesc rsd;
	rsd.primitiveType = Graphics::LINE_STRIP;

	Graphics::VertexFormatDesc vfmt = m_lines.GetVertexFormat();

	m_lineMat.reset(m_renderer->CreateMaterial("vtxColor", lineMatDesc, rsd, vfmt));

	rsd.primitiveType = Graphics::LINE_SINGLE;
	m_gridMat.reset(m_renderer->CreateMaterial("vtxColor", lineMatDesc, rsd, vfmt));

	ResetViewpoint();

	m_orbitVts.reset(new vector3f[N_VERTICES_MAX + 1]);
	m_orbitColors.reset(new Color[N_VERTICES_MAX + 1]);
}

SystemMapViewport::~SystemMapViewport()
{
	DeactivateInput();
	m_atlasEntries.clear();
}

void SystemMapViewport::AccelerateTime(float step)
{
	m_realtime = false;
	m_timeStep = step;
}

void SystemMapViewport::SetRealTime()
{
	m_realtime = true;
}

Body *SystemMapViewport::GetCachedAtlasRemoteBody(const SystemBody *sbody) const
{
	(void)sbody;
	return nullptr;
}

void SystemMapViewport::ResetViewpoint()
{
	m_viewedObject.type = Projectable::NONE;
	m_rot_y_to = 0;
	m_rot_x_to = 50;
	m_zoomTo = 1.0f / float(AU);

	SystemBody *rootBody = m_system ? m_system->GetRootBody().Get() : nullptr;
	if (rootBody && rootBody->HasChildren()) {
		m_zoomTo = 1.0f / (rootBody->GetChildren()[rootBody->GetNumChildren() - 1]->GetOrbMax() * float(AU) * 0.5f);
	}

	m_timeStep = 1.0f;
	m_time = m_refTime;
	m_transTo *= 0.0;
	m_panOffset = vector3d(0.0);
	m_animateTransition = MAX_TRANSITION_FRAMES;

	m_viewedObject = {};

	if (!m_renderer) return;

	float height = tan(DEG2RAD(CAMERA_FOV)) * 30.0f;
	m_atlasViewW = height * m_renderer->GetDisplayAspect();
	m_atlasViewH = height;

	bool hasChildren = !m_atlasLayout.children.empty();
	bool isBinary = m_atlasLayout.isBinary;
	vector2f size = m_atlasLayout.size;
	vector2f avail = vector2f(m_atlasViewW, m_atlasViewH) * 0.85f;

	m_atlasZoomDefault = Clamp(std::max(size.x / avail.x, size.y / avail.y), 1.0f, MAX_ATLAS_ZOOM);

	// This framing algorithm doesn't produce perfect results, but it works in 95% of cases.
	// Future developers can tweak it for prettier results in the SystemView.
	m_atlasPosDefault = 0.5f * vector2f(hasChildren ? std::min(size.x / avail.x, 1.0f) * avail.x : 0, isBinary ? std::min(size.y / avail.y, 1.0f) * avail.y : 0);

	m_atlasPosTo *= 0.0;
	m_atlasZoomTo = m_atlasZoomDefault;
}

RefCountedPtr<StarSystem> SystemMapViewport::GetCurrentSystem()
{
	return m_system;
}

void SystemMapViewport::SetCurrentSystem(RefCountedPtr<StarSystem> system)
{
	const bool sameSystem = (m_system.Get() == system.Get()) && (system.Get() != nullptr);
	ClearSelectedObject();

	m_system = system;
	if (!sameSystem) {
		m_atlasEntries.clear();
	}
	m_atlasViewFrames = 0;

	if (m_system) {
		SystemBody *body = m_system->GetRootBody().Get();
		m_atlasLayout = {};
		m_atlasLayout.isVertical = body->GetType() == SystemBody::TYPE_GRAVPOINT;
		LayoutSystemBody(body, m_atlasLayout);
	}

	ResetViewpoint();
}

void SystemMapViewport::RefreshDiscoveryLayout()
{
	if (!m_system || !m_system->GetRootBody())
		return;
	const bool wasEmpty = (m_atlasLayout.body == nullptr || (m_atlasLayout.isVirtualContainer && m_atlasLayout.children.empty()));
	SystemBody *body = m_system->GetRootBody().Get();
	m_atlasLayout = {};
	m_atlasLayout.isVertical = body->GetType() == SystemBody::TYPE_GRAVPOINT;
	LayoutSystemBody(body, m_atlasLayout);
	if (wasEmpty) {
		ResetViewpoint();
	}
}

void SystemMapViewport::RenderOrbit(const Projectable &p, const ProjectedOrbit *orbitData, const vector3d &offset)
{
	PROFILE_SCOPED()

	double ecc = orbitData->orbit.GetEccentricity();
	double timeshift = ecc > 0.6 ? 0.0 : 0.5;
	double maxT = 1.;
	unsigned short num_vertices = 0;
	for (unsigned short i = 0; i < N_VERTICES_MAX; ++i) {
		const double t = (double(i) + timeshift) / double(N_VERTICES_MAX);
		const vector3d pos = orbitData->orbit.EvenSpacedPosTrajectory(t);
		if (pos.Length() < orbitData->planetRadius) {
			maxT = t;
			break;
		}
	}

	static const float startTrailPercent = 0.85;
	static const float fadedColorParameter = 0.8;

	Uint16 fadingColors = 0;
	const double tMinust0 = p.base == Projectable::SYSTEMBODY ? m_time : m_time - m_refTime;
	for (unsigned short i = 0; i < N_VERTICES_MAX; ++i) {
		const double t = (double(i) + timeshift) / double(N_VERTICES_MAX) * maxT;
		if (fadingColors == 0 && t >= startTrailPercent * maxT)
			fadingColors = i;
		const vector3d pos = orbitData->orbit.EvenSpacedPosTrajectory(t, tMinust0);
		m_orbitVts[i] = vector3f(offset + pos);
		++num_vertices;
		if (pos.Length() < orbitData->planetRadius)
			break;
	}

	if (num_vertices > 1) {
		//close the loop for thin ellipses
		if (!(maxT < 1. || ecc > 1.0 || ecc < 0.6)) {
			m_orbitVts[num_vertices] = m_orbitVts[0];
			m_orbitColors[num_vertices] = m_orbitColors[0];
			++num_vertices;
		}

		// fade trail
		const Color fadedColor = orbitData->color * fadedColorParameter;
		std::fill_n(m_orbitColors.get(), num_vertices, fadedColor);
		const Uint16 trailLength = num_vertices - fadingColors;
		for (Uint16 currentColor = 0; currentColor < trailLength; ++currentColor) {
			float scalingParameter = (1.f - static_cast<float>(currentColor) / (trailLength - 1));
			m_orbitColors[currentColor + fadingColors] = fadedColor * scalingParameter;
		}

		m_orbits.SetData(num_vertices, m_orbitVts.get(), m_orbitColors.get());
		m_orbits.Draw(m_renderer, m_lineMat.get());
	}

	AddProjected(p, Projectable::PERIAPSIS, offset + orbitData->orbit.Perigeum());
	AddProjected(p, Projectable::APOAPSIS, offset + orbitData->orbit.Apogeum());

	if (p.base != Projectable::SYSTEMBODY || !p.getRef())
		return;

	const SystemBody::BodySuperType bst = p.ref.sbody->GetSuperType();
	const bool showLagrange = (bst == SystemBody::SUPERTYPE_ROCKY_PLANET || bst == SystemBody::SUPERTYPE_GAS_GIANT);

	if (showLagrange && m_showL4L5 != LAG_OFF) {
		const vector3d posL4 = orbitData->orbit.EvenSpacedPosTrajectory((1.0 / 360.0) * 60.0, tMinust0);
		AddProjected(p, Projectable::L4, offset + posL4);

		const vector3d posL5 = orbitData->orbit.EvenSpacedPosTrajectory((1.0 / 360.0) * 300.0, tMinust0);
		AddProjected(p, Projectable::L5, offset + posL5);
	}
}

// returns the position of the ground spaceport relative to the center of the planet at the specified time
static vector3d position_of_surface_starport_relative_to_parent(const SystemBody *starport, double time, double radius)
{
	const SystemBody *parent = starport->GetParent();
	// planet axis tilt
	return matrix3x3d::RotateX(parent->GetAxialTilt()) *
		// the angle the planet has turned since the beginning of time
		matrix3x3d::RotateY(-2 * M_PI / parent->GetRotationPeriod() * time + parent->GetRotationPhaseAtStart()) *
		// the original coordinates of the starport are saved as a 3x3 matrix,
		starport->GetOrbit().GetPlane() *
		// to get the direction to the station, you need to multiply them by 0.0, 1.0, 0.0
		vector3d(0.0, 1.0, 0.0) * radius;
}

void SystemMapViewport::AddBodyTrack(const SystemBody *b, const vector3d &offset)
{
	if (b->GetType() == SystemBody::TYPE_STARPORT_SURFACE)
		return;

	const bool discovered = !m_system || m_system->IsBodyDiscovered(b);
	const bool hasDescendant = !m_system || m_system->HasDiscoveredDescendant(b);
	if (!hasDescendant)
		return;

	if ((b->GetType() != SystemBody::TYPE_GRAVPOINT && discovered) || (b->GetType() == SystemBody::TYPE_GRAVPOINT && m_showGravpoints))
		AddObjectTrack({ Projectable::OBJECT, Projectable::SYSTEMBODY, b, offset });

	// Recurse child bodies (emitting tracks/orbits only for discovered bodies)
	if (b->HasChildren()) {
		for (const SystemBody *kid : b->GetChildren()) {
			if (kid->GetType() == SystemBody::TYPE_STARPORT_SURFACE) {
				if (!m_system || m_system->IsBodyDiscovered(kid)) {
					double radius = GetStarportHeightAboveTerrain ? GetStarportHeightAboveTerrain(kid) : b->GetRadius();
					AddObjectTrack({ Projectable::OBJECT, Projectable::SYSTEMBODY, kid,
						offset + position_of_surface_starport_relative_to_parent(kid, m_time, radius) });
				}
				continue;
			}

			if (!m_system || m_system->HasDiscoveredDescendant(kid)) {
				if ((!m_system || m_system->IsBodyDiscovered(kid)) && !is_zero_general(kid->GetOrbit().GetSemiMajorAxis())) {
					Projectable p(Projectable::ORBIT, Projectable::SYSTEMBODY, kid);
					p.worldpos = offset;
					AddOrbitTrack(p, &kid->GetOrbit(), svColor[SYSTEMBODY_ORBIT], 0.0);
				}

				AddBodyTrack(kid, offset + kid->GetOrbit().OrbitalPosAtTime(m_time));
			}
		}
	}
}

void SystemMapViewport::RenderBody(const SystemBody *b, const vector3d &position, const matrix4x4f &trans)
{
	if (b->GetSuperType() == SystemBody::SUPERTYPE_STARPORT)
		return;

	const double radius = b->GetRadius();

	matrix4x4f invRot = trans;
	invRot.ClearToRotOnly();
	invRot.Renormalize();
	invRot = invRot.Inverse();

	// Bodies are pre-transformed in double precision to use 0,0,0 as view-space center
	matrix4x4f bodyTrans = trans;
	bodyTrans.Translate(vector3f(position));
	bodyTrans.Scale(radius);

	m_renderer->SetTransform(bodyTrans * invRot);
	m_bodyMat->diffuse = svColor[SYSTEMBODY];
	m_bodyIcon->Draw(m_renderer, m_bodyMat.get());
}

void SystemMapViewport::RenderAsteroidBelts()
{
	if (!m_system || !m_system->HasAsteroidBelts() || !m_beltAnnulusMat || !m_beltLineMat)
		return;

	const int beltStyle = Pi::config ? Clamp(Pi::config->Int("OrreryBeltStyle", 0), 0, 4) : 0;
	if (beltStyle == 4)
		return;

	Graphics::VertexArray fillVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
	Graphics::VertexArray lineVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
	constexpr int SEGMENTS = 160;
	constexpr int HATCH_COUNT = 120;

	auto splitMix64 = [](uint64_t x) -> uint64_t {
		x += 0x9E3779B97F4A7C15ULL;
		x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
		x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
		return x ^ (x >> 31);
	};
	auto nextRand01 = [&](uint64_t &st) -> double {
		st = splitMix64(st);
		return double(st >> 11) * (1.0 / 9007199254740992.0);
	};

	constexpr int CIRCLE_SEGS = 16;
	double circleCos[CIRCLE_SEGS + 1];
	double circleSin[CIRCLE_SEGS + 1];
	if (beltStyle == 0) {
		for (int k = 0; k <= CIRCLE_SEGS; ++k) {
			const double a = (2.0 * M_PI * double(k)) / double(CIRCLE_SEGS);
			circleCos[k] = std::cos(a);
			circleSin[k] = std::sin(a);
		}
	}

	for (const AsteroidBelt &belt : m_system->GetAsteroidBelts()) {
		vector3d parentWorldPos(0.0);
		for (const Projectable &tr : m_objectTracks) {
			if (tr.type == Projectable::OBJECT && tr.base == Projectable::SYSTEMBODY &&
				tr.ref.sbody && tr.ref.sbody->GetPath() == belt.parentStarPath) {
				parentWorldPos = tr.worldpos;
				break;
			}
		}

		const vector3d offset = parentWorldPos - m_trans;
		const double hostMassKg = AsteroidBelt::ResolveHostMassKg(m_system.Get(), belt);
		const matrix3x3d plane = belt.GetPlaneOrientationAtTime(m_time, hostMassKg);
		const double innerM = belt.innerRadiusAU * AU;
		const double outerM = belt.outerRadiusAU * AU;
		const double midM = 0.5 * (innerM + outerM);
		const double spanM = std::max(1.0, outerM - innerM);

		// Flat red fill (style 0 = translucent red band, style 1 = subtle hatched red fill, style 3 = solid translucent red band; style 2 = no fill)
		if (beltStyle == 0 || beltStyle == 1 || beltStyle == 3) {
			const uint8_t fillAlpha = (beltStyle == 0) ? 76 : ((beltStyle == 1) ? 22 : 48);
			const Color colFill(
				(beltStyle == 0) ? 175 : 205,
				(beltStyle == 0) ? 38 : 42,
				(beltStyle == 0) ? 32 : 38,
				fillAlpha);

			auto addQuad = [&](const vector3f &a, const vector3f &b, const vector3f &c, const vector3f &d) {
				fillVerts.Add(a, colFill); fillVerts.Add(b, colFill); fillVerts.Add(c, colFill);
				fillVerts.Add(a, colFill); fillVerts.Add(c, colFill); fillVerts.Add(d, colFill);
			};

			for (int s = 0; s < SEGMENTS; ++s) {
				const double a0 = (2.0 * M_PI * double(s)) / double(SEGMENTS);
				const double a1 = (2.0 * M_PI * double(s + 1)) / double(SEGMENTS);
				const double c0 = std::cos(a0), s0 = std::sin(a0);
				const double c1 = std::cos(a1), s1 = std::sin(a1);

				const vector3f i0 = vector3f(offset + plane * vector3d(innerM * c0, 0.0, innerM * s0));
				const vector3f o0 = vector3f(offset + plane * vector3d(outerM * c0, 0.0, outerM * s0));
				const vector3f i1 = vector3f(offset + plane * vector3d(innerM * c1, 0.0, innerM * s1));
				const vector3f o1 = vector3f(offset + plane * vector3d(outerM * c1, 0.0, outerM * s1));

				addQuad(i0, o0, o1, i1);
			}
		}

		// Red boundary rings
		const Color colBoundary = (beltStyle == 0)
			? Color(235, 68, 60, 210)
			: Color(220, 56, 50, (beltStyle == 2) ? 215 : 200);
		for (int s = 0; s < SEGMENTS; ++s) {
			const double a0 = (2.0 * M_PI * double(s)) / double(SEGMENTS);
			const double a1 = (2.0 * M_PI * double(s + 1)) / double(SEGMENTS);
			const double c0 = std::cos(a0), s0 = std::sin(a0);
			const double c1 = std::cos(a1), s1 = std::sin(a1);

			const vector3f i0 = vector3f(offset + plane * vector3d(innerM * c0, 0.0, innerM * s0));
			const vector3f i1 = vector3f(offset + plane * vector3d(innerM * c1, 0.0, innerM * s1));
			const vector3f o0 = vector3f(offset + plane * vector3d(outerM * c0, 0.0, outerM * s0));
			const vector3f o1 = vector3f(offset + plane * vector3d(outerM * c1, 0.0, outerM * s1));

			lineVerts.Add(i0, colBoundary); lineVerts.Add(i1, colBoundary);
			lineVerts.Add(o0, colBoundary); lineVerts.Add(o1, colBoundary);
		}

		// Style 0: Flat belt-plane red circles with solid dark fill + higher density near BeltCluster points
		if (beltStyle == 0) {
			auto emitCircle = [&](const vector3d &posLocal, double rCircle, double darkTone) {
				const Color colFillDark(14, 4, 4, 245);
				const Color colRing(
					uint8_t(200 + 35 * darkTone),
					uint8_t(36 + 14 * darkTone),
					uint8_t(32 + 12 * darkTone),
					255);
				const double rIn = rCircle * 0.72;
				const double rOut = rCircle;
				const vector3f centerV = vector3f(offset + plane * posLocal);
				for (int k = 0; k < CIRCLE_SEGS; ++k) {
					const double c0 = circleCos[k], s0 = circleSin[k];
					const double c1 = circleCos[k + 1], s1 = circleSin[k + 1];
					const vector3f i0 = vector3f(offset + plane * vector3d(posLocal.x + rIn * c0, posLocal.y, posLocal.z + rIn * s0));
					const vector3f o0 = vector3f(offset + plane * vector3d(posLocal.x + rOut * c0, posLocal.y, posLocal.z + rOut * s0));
					const vector3f i1 = vector3f(offset + plane * vector3d(posLocal.x + rIn * c1, posLocal.y, posLocal.z + rIn * s1));
					const vector3f o1 = vector3f(offset + plane * vector3d(posLocal.x + rOut * c1, posLocal.y, posLocal.z + rOut * s1));
					fillVerts.Add(centerV, colFillDark); fillVerts.Add(i0, colFillDark); fillVerts.Add(i1, colFillDark);
					fillVerts.Add(i0, colRing); fillVerts.Add(o0, colRing); fillVerts.Add(o1, colRing);
					fillVerts.Add(i0, colRing); fillVerts.Add(o1, colRing); fillVerts.Add(i1, colRing);
				}
			};

			uint64_t st = splitMix64(uint64_t(belt.seed) ^ 0xD077ED00ULL);
			constexpr int N_RINGS = 4;
			const int dotsPerRing = Clamp(int(std::round((2.0 * M_PI * midM) / std::max(1.0, spanM * 0.42))), 60, 120);
			const double halfThickM = belt.thicknessKm * 500.0;

			for (int ri = 0; ri < N_RINGS; ++ri) {
				const double laneMin = 0.12 + (0.76 * double(ri)) / double(N_RINGS);
				const double laneMax = 0.12 + (0.76 * double(ri + 1)) / double(N_RINGS);
				const double angStep = (2.0 * M_PI) / double(dotsPerRing);
				const double angPhase = (ri % 2 == 1) ? (0.5 * angStep) : 0.0;

				for (int ai = 0; ai < dotsPerRing; ++ai) {
					const double u = laneMin + (0.18 + 0.64 * nextRand01(st)) * (laneMax - laneMin);
					const double r = innerM + u * spanM;
					const double ang = angPhase + (double(ai) + 0.18 + 0.64 * nextRand01(st)) * angStep;
					const double y = (nextRand01(st) * 2.0 - 1.0) * halfThickM * 0.45;
					const double rCircle = spanM * (0.020 + 0.026 * nextRand01(st));
					const double darkTone = nextRand01(st);
					emitCircle(vector3d(r * std::cos(ang), y, r * std::sin(ang)), rCircle, darkTone);
				}
			}

			for (const BeltCluster &cl : belt.clusters) {
				uint64_t cst = splitMix64(uint64_t(cl.seed) ^ 0xC1057E2ULL);
				const double clR = cl.radiusAU * AU;
				const double spreadAng = Clamp(0.08 * spanM / std::max(1.0, clR), 0.025, 0.16);
				for (int d = 0; d < 14; ++d) {
					const double r = Clamp(clR + (nextRand01(cst) - nextRand01(cst)) * spanM * 0.14, innerM + spanM * 0.06, outerM - spanM * 0.06);
					const double ang = cl.orbitalAngleRad + (nextRand01(cst) - nextRand01(cst)) * spreadAng;
					const double y = cl.verticalOffsetKm * 1000.0 + (nextRand01(cst) * 2.0 - 1.0) * halfThickM * 0.40;
					const double rCircle = spanM * (0.018 + 0.028 * nextRand01(cst));
					const double darkTone = nextRand01(cst);
					emitCircle(vector3d(r * std::cos(ang), y, r * std::sin(ang)), rCircle, darkTone);
				}
			}
		}

		// Style 1: Diagonal red hatch stripes across the band
		if (beltStyle == 1) {
			const Color colHatch(225, 62, 54, 130);
			const double skewRad = Clamp((spanM / std::max(1.0, midM)) * 0.45, 0.03, 0.22);
			for (int h = 0; h < HATCH_COUNT; ++h) {
				const double aIn = (2.0 * M_PI * double(h)) / double(HATCH_COUNT);
				const double aOut = aIn + skewRad;
				const vector3f pIn = vector3f(offset + plane * vector3d(innerM * std::cos(aIn), 0.0, innerM * std::sin(aIn)));
				const vector3f pOut = vector3f(offset + plane * vector3d(outerM * std::cos(aOut), 0.0, outerM * std::sin(aOut)));
				lineVerts.Add(pIn, colHatch);
				lineVerts.Add(pOut, colHatch);
			}
		}
	}

	if (!fillVerts.IsEmpty()) {
		m_renderer->SetTransform(m_cameraSpace);
		m_renderer->DrawBuffer(&fillVerts, m_beltAnnulusMat.get());
	}
	if (!lineVerts.IsEmpty()) {
		m_renderer->SetTransform(m_cameraSpace);
		m_renderer->DrawBuffer(&lineVerts, m_beltLineMat.get());
	}
}

void SystemMapViewport::Draw3D()
{
	PROFILE_SCOPED()
	m_viewportSize = m_renderer->GetViewport();

	if (!m_bodyIcon) {
		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc rsd;
		rsd.primitiveType = Graphics::TRIANGLE_FAN;

		m_bodyIcon.reset(new Graphics::Drawables::Disk(m_renderer));
		m_bodyMat.reset(m_renderer->CreateMaterial("unlit", desc, rsd, m_bodyIcon->GetVertexFormat()));
	}

	if (!m_atlasMat) {
		Graphics::MaterialDescriptor desc;
		desc.textures = 1;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA;
		rsd.primitiveType = Graphics::TRIANGLE_FAN;
		rsd.depthTest = false;

		m_atlasMat.reset(m_renderer->CreateMaterial("unlit", desc, rsd, m_bodyIcon->GetVertexFormat()));
		m_atlasMat->SetTexture(Graphics::Renderer::GetName("texture0"), TextureBuilder::GetWhiteTexture(m_renderer));
	}

	if (!m_atlasQuad) {
		Graphics::VertexArray quadVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_UV0);
		quadVerts.Add(vector3f(-1.0f, -1.0f, 0.0f), vector2f(0.0f, 0.0f));
		quadVerts.Add(vector3f(1.0f, -1.0f, 0.0f), vector2f(1.0f, 0.0f));
		quadVerts.Add(vector3f(1.0f, 1.0f, 0.0f), vector2f(1.0f, 1.0f));
		quadVerts.Add(vector3f(-1.0f, -1.0f, 0.0f), vector2f(0.0f, 0.0f));
		quadVerts.Add(vector3f(1.0f, 1.0f, 0.0f), vector2f(1.0f, 1.0f));
		quadVerts.Add(vector3f(-1.0f, 1.0f, 0.0f), vector2f(0.0f, 1.0f));
		m_atlasQuad.reset(m_renderer->CreateMeshObjectFromArray(&quadVerts));
	}

	if (!m_atlasGridOrbMat && m_atlasQuad) {
		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA;
		rsd.depthTest = false;
		rsd.depthWrite = false;
		rsd.cullMode = Graphics::CULL_NONE;
		m_atlasGridOrbMat.reset(m_renderer->CreateMaterial("atlas_grid_orb", desc, rsd, m_atlasQuad->GetFormat()));
	}

	if (!m_beltAnnulusMat) {
		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA;
		rsd.depthWrite = false;
		rsd.cullMode = Graphics::CULL_NONE;
		rsd.primitiveType = Graphics::TRIANGLES;

		auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		m_beltAnnulusMat.reset(m_renderer->CreateMaterial("vtxColor", desc, rsd, vfmt));
	}

	if (!m_beltLineMat) {
		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA;
		rsd.depthWrite = false;
		rsd.primitiveType = Graphics::LINE_SINGLE;

		auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		m_beltLineMat.reset(m_renderer->CreateMaterial("vtxColor", desc, rsd, vfmt));
	}

	if (m_displayMode == SystemView::Mode::Orrery)
		DrawOrreryView();
	else
		DrawAtlasView();
}

double SystemMapViewport::GetEffectiveSurfaceDistance() const
{
	if (m_viewedObject.type == Projectable::OBJECT && m_viewedObject.base == Projectable::SYSTEMBODY && m_viewedObject.getRef()) {
		const double r = m_viewedObject.ref.sbody->GetRadius();
		return std::max(0.0, r - m_panOffset.Length());
	}
	return 0.0;
}

void SystemMapViewport::DrawOrreryView()
{
	PROFILE_SCOPED()

	// Set up the perspective projection for the background stars
	m_renderer->SetPerspectiveProjection(CAMERA_FOV, float(m_viewportSize.w) / m_viewportSize.h, 1.f, 1500.f);

	// Background is rotated around (0,0,0) and drawn
	matrix4x4d trans2bg = matrix4x4d::Identity;
	trans2bg.RotateX(DEG2RAD(-m_rot_x));
	trans2bg.RotateY(DEG2RAD(-m_rot_y));

	trans2bg.Scale(.5);

	m_background->SetIntensity(0.6);
	m_background->Draw(trans2bg);

	if (!m_system)
		return;

	m_renderer->ClearDepthBuffer();

	// We need to adjust the "far" cutoff plane, so that at high magnifications you can see
	// distant objects in the background.
	m_renderer->SetPerspectiveProjection(CAMERA_FOV, float(m_viewportSize.w) / m_viewportSize.h, 1.f, 1000.f * m_zoom * float(AU) + DEFAULT_VIEW_DISTANCE * 2);
	//TODO add reserve

	const double surfaceDistance = GetEffectiveSurfaceDistance();

	// The matrix is shifted from the (0,0,0) by DEFAULT_VIEW_DISTANCE
	// and then rotated (around 0,0,0) and scaled by m_zoom, shift doesn't scale.
	// m_zoom default value is 1/AU.
	// { src/gameconsts.h:static const double AU = 149598000000.0; // m }
	// The coordinates of the objects are given in meters; they are multiplied by m_zoom,
	// therefore dy default, 1.0 AU (in meters) in the coordinate turns into 1.0 in camera space.
	// Since the *shift doesn't scale*, it always equals to DEFAULT_VIEW_DISTANCE,
	// in camera space.
	// So, the "apparent" view distance, is DEFAULT_VIEW_DISTANCE / m_zoom * AU (AU)
	// Therefore the default "apparent" view distance is DEFAULT_VIEW_DISTANCE, in AU
	// When we change m_zoom, we actually change the "apparent" view distance, because
	// the coordinates of the objects are scaled, but the shift is not.
	// The surface distance translation ensures the view does not go inside of a planet.
	// This matrix operation is read in reverse order (bottom-to-top).
	m_cameraSpace = matrix4x4f::Identity;
	m_cameraSpace.Translate(0, 0, -DEFAULT_VIEW_DISTANCE);
	m_cameraSpace.Translate(0, 0, -surfaceDistance * m_zoom); // apply scale from m_zoom
	m_cameraSpace.Rotate(DEG2RAD(m_rot_x), 1, 0, 0);
	m_cameraSpace.Rotate(DEG2RAD(m_rot_y), 0, 1, 0);
	m_cameraSpace.Scale(m_zoom);
	m_renderer->SetTransform(m_cameraSpace);

	// smooth transition animation
	if (m_animateTransition) {
		// initialize animation target position - m_viewedObject is not guaranteed
		// to have position data until after object tracks are generated
		if (m_animateTransition == MAX_TRANSITION_FRAMES)
			m_transTo = m_viewedObject.worldpos;

		// since the object being approached can move, we need to compensate for its movement
		// making an imprint of the old value (from previous frame)
		m_trans -= m_transTo;
		// calculate the new value
		// GetTransformTo(m_viewedObject, m_transTo);
		m_transTo = m_viewedObject.worldpos;
		// now the difference between the new and the old value is added to m_trans
		m_trans += m_transTo;
		const float ft = m_app->DeltaTime();
		m_animateTransition--;
		AnimationCurves::Approach(m_trans.x, m_transTo.x, ft);
		AnimationCurves::Approach(m_trans.y, m_transTo.y, ft);
		AnimationCurves::Approach(m_trans.z, m_transTo.z, ft);
	} else {
		m_trans = m_viewedObject.worldpos + m_panOffset;
	}

	// Transform all tracks + render system bodies
	for (auto &track : m_objectTracks) {
		m_renderer->SetTransform(m_cameraSpace);
		const vector3d viewpos = track.worldpos - m_trans;

		if (track.type == Projectable::ORBIT) {
			ProjectedOrbit *orbitData = &m_orbitTracks[track.orbitIdx];
			const double axisZoom = orbitData->orbit.GetSemiMajorAxis();

			//semimajor axis radius should be at least 1% of screen width to show the orbit
			//FIXME: this has never worked, the returned size is not in screen %
			if (ProjectedSize(axisZoom, viewpos) > 0.01) {
				RenderOrbit(track, orbitData, viewpos);
			}
		} else {
			AddProjected(track, track.type, viewpos);

			if (track.type == Projectable::OBJECT && track.base == Projectable::SYSTEMBODY) {
				RenderBody(track.ref.sbody, viewpos, m_cameraSpace);
			}
		}
	}

	m_renderer->SetTransform(m_cameraSpace);

	if (!m_system->GetUnexplored())
		RenderAsteroidBelts();

	if (m_gridDrawing != GridDrawing::OFF) {
		// calculate lines for this system:
		DrawGrid(std::floor(m_system->GetRootBody()->GetMaxChildOrbitalDistance() * 1.2 / AU));
	}
}

static constexpr double SCALE_EXPONENT = 1.0 / 1.9;
static constexpr double STAR_SCALE_EXPONENT = 1.0 / 3.8;

// Return a logarithmic visual radius for every non-gravpoint body in Hierarchical Tree View
double get_body_radius(SystemBody *b)
{
	if (!b || b->GetType() == SystemBody::TYPE_GRAVPOINT)
		return 0.0;
	if (b->GetSuperType() == SystemBody::SUPERTYPE_STARPORT)
		return 0.62;
	const double rKm = std::max(b->GetRadius() / 1000.0, 100.0);
	const double logR = std::log10(rKm);
	return Clamp(0.45 + (logR - 2.0) * 0.36, 0.45, 2.35);
}

// LayoutSystemBody accumulates the size of all children bodies into the passed
// layout parameter. The size of the layout is measured from the center of the
// root body to the trailing edge of the furthest child body in both directions.
// The offset and isVertical layout fields are reserved for the caller to set.
void SystemMapViewport::LayoutSystemBody(SystemBody *body, AtlasBodyLayout &layout)
{
	const bool isGrav = (body->GetType() == SystemBody::TYPE_GRAVPOINT);
	const bool isDisc = !m_system || m_system->IsBodyDiscovered(body);

	layout.body = body;
	layout.isBinary = isGrav;
	layout.isVirtualContainer = isGrav || !isDisc;
	layout.radius = layout.isVirtualContainer ? 0.0f : float(get_body_radius(body));
	float visualHalfX = layout.radius;
	float visualHalfY = layout.radius;
	if (!layout.isVirtualContainer && body->HasRings()) {
		const float ringOuter = Clamp(float(body->GetRings().maxRadius.ToDouble()), 1.15f, 2.85f);
		visualHalfX = std::max(visualHalfX, layout.radius * ringOuter * 1.06f);
		visualHalfY = std::max(visualHalfY, layout.radius * (1.0f + (ringOuter - 1.0f) * 0.45f));
	}
	layout.visualHalf = vector2f(visualHalfX, visualHalfY);
	layout.size = layout.visualHalf;

	const int orient = layout.isVertical ? 1 : 0;
	const int crossdir = layout.isVertical ? 0 : 1;

	if (!body->GetNumChildren())
		return;

	float maxRadius = layout.radius;
	for (auto *child : body->GetChildren()) {
		if (child->GetType() == SystemBody::TYPE_STARPORT_SURFACE)
			continue;
		if (m_system && !m_system->HasDiscoveredDescendant(child))
			continue;

		AtlasBodyLayout child_layout{};

		// if this is a binary host gravpoint, don't alter the layout direction
		if (child->GetType() == SystemBody::TYPE_GRAVPOINT)
			child_layout.isVertical = layout.isVertical;
		else
			child_layout.isVertical = !layout.isVertical;

		LayoutSystemBody(child, child_layout);

		// layout.size measures to the edge of the last encountered body
		// so we add the visual half-extent of the current child body plus a gap
		float offset = layout.size[orient];
		if (offset > 0)
			offset += child_layout.visualHalf[orient] + AtlasViewPlanetGap(child_layout.radius);
		child_layout.offset[orient] = offset;

		layout.size[orient] = offset + child_layout.size[orient];
		layout.size[crossdir] = std::max(layout.size[crossdir], child_layout.size[crossdir]);

		maxRadius = std::max(child_layout.radius, maxRadius);
		layout.children.push_back(child_layout);
	}

	if (layout.isVirtualContainer) {
		layout.radius = maxRadius;
		layout.visualHalf = vector2f(maxRadius);
	}
}

void SystemMapViewport::RenderAtlasBody(const AtlasBodyLayout &layout, vector3f pos, const matrix4x4f &cameraTrans, const matrix4x4f &atlasOrtho)
{
	pos += vector3f(layout.offset.x, -layout.offset.y, 0.f);

	if (!layout.isVirtualContainer && layout.body) {
		const float halfW = std::max(0.001f, m_atlasViewW * m_atlasZoom * 0.5f);
		const float halfH = std::max(0.001f, m_atlasViewH * m_atlasZoom * 0.5f);
		const vector2f ndcCenter(
			(pos.x + m_atlasPos.x) / halfW,
			(pos.y - m_atlasPos.y) / halfH);
		const float rPxWin = layout.radius * AtlasViewPixelPerUnit();
		const float sceneH = float(std::max(1, m_viewportSize.h));
		const float rPxScene = layout.radius * (sceneH / (m_atlasViewH * m_atlasZoom));

		// Ensure projection/transform are set to Atlas ortho space before AddProjected
		m_renderer->SetProjection(atlasOrtho);
		matrix4x4f bodyTrans = matrix4x4f::Identity;
		bodyTrans.Translate(pos);
		bodyTrans.Scale(layout.radius);
		m_renderer->SetTransform(cameraTrans * bodyTrans);
		AddProjected({ Projectable::OBJECT, Projectable::SYSTEMBODY, layout.body }, Projectable::OBJECT, vector3d(), rPxWin);

		const bool onScreen = (std::abs(ndcCenter.x) <= 1.35f && std::abs(ndcCenter.y) <= 1.35f && rPxWin >= 2.0f);
		if (onScreen && layout.body->GetSuperType() == SystemBody::SUPERTYPE_STARPORT) {
			bool drewStation = false;
			const std::string modelName = ResolveAtlasStationModelName(layout.body);
			const bool modelLoaded = !modelName.empty() && Pi::modelCache && Pi::modelCache->HasModel(modelName);
			const bool allowColdLoad = !modelLoaded &&
				m_atlasViewFrames >= 2 &&
				(m_atlasFrameCounter - m_atlasLastColdStationFrame >= 3) &&
				m_atlasCreatedThisFrame == 0 &&
				m_atlasMaterialInitsThisFrame == 0;

			if (modelLoaded || allowColdLoad) {
				AtlasBody3DParams params;
				params.ndcCenter = ndcCenter;
				params.pixelRadius = rPxScene;
				params.simTime = 0.0;
				params.staticOrientation = true;
				drewStation = PlanetGlobeRenderer::RenderAtlasStationLive3D(m_renderer, m_system.Get(), layout.body, params);
				if (!modelLoaded) {
					m_atlasLastColdStationFrame = m_atlasFrameCounter;
					++m_atlasCreatedThisFrame;
				}
			}

			if (!drewStation && m_atlasQuad && m_atlasGridOrbMat) {
				m_renderer->SetProjection(atlasOrtho);
				matrix4x4f orbTrans = matrix4x4f::Identity;
				orbTrans.Translate(pos);
				orbTrans.Scale(layout.radius * 1.19f);
				m_renderer->SetTransform(cameraTrans * orbTrans);

				m_atlasGridOrbMat->SetPushConstant("orbColor"_hash, vector3f(0.32f, 0.78f, 0.96f), 1.0f);
				m_atlasGridOrbMat->SetPushConstant("orbParams"_hash, vector3f(float(m_atlasAnimTime), 0.0f, 0.0f), 0.0f);
				m_renderer->DrawMesh(m_atlasQuad.get(), m_atlasGridOrbMat.get());
			}
		} else if (onScreen && layout.body->GetSuperType() != SystemBody::SUPERTYPE_STARPORT) {
			const bool hasOrbitalVisual = !m_system || m_system->HasBodyOrbitalVisual(layout.body);
			bool drewLive3D = false;

#ifdef __ANDROID__
			if (hasOrbitalVisual && layout.body->GetSuperType() == SystemBody::SUPERTYPE_ROCKY_PLANET) {
				auto countActiveSimplePreps = [&]() -> int {
					int n = 0;
					for (const auto &kv : m_atlasEntries) {
						if (kv.second.simplePrepResult && !kv.second.simplePrepResult->done.load(std::memory_order_acquire))
							++n;
					}
					return n;
				};

				AtlasLiveEntry &entry = m_atlasEntries[layout.body];
				if (!entry.simpleTex.Valid() && !entry.simplePrepResult) {
					if (countActiveSimplePreps() < 4) {
						entry.simplePrepResult = std::make_shared<AtlasSimplePlanetResult>();
						entry.prepJob = Pi::GetAsyncJobQueue()->Queue(new AtlasSimplePlanetJob(
							m_system, layout.body, entry.simplePrepResult));
					}
				} else if (!entry.simpleTex.Valid() && entry.simplePrepResult &&
					entry.simplePrepResult->done.load(std::memory_order_acquire) &&
					m_atlasSimpleUploadsThisFrame < 4 && m_atlasQuad) {
					const int dim = entry.simplePrepResult->texSize;
					const vector3f texSize(float(dim), float(dim), 0.0f);
					const Graphics::TextureDescriptor texDesc(
						Graphics::TEXTURE_RGBA_8888, texSize, Graphics::LINEAR_CLAMP, false, false, false, 0, Graphics::TEXTURE_2D);
					entry.simpleTex.Reset(m_renderer->CreateTexture(texDesc));
					if (entry.simpleTex.Valid()) {
						entry.simpleTex->Update(entry.simplePrepResult->rgba.data(), texSize, Graphics::TEXTURE_RGBA_8888);

						Graphics::MaterialDescriptor desc;
						desc.textures = 1;
						Graphics::RenderStateDesc rsd;
						rsd.blendMode = Graphics::BLEND_ALPHA;
						rsd.depthTest = false;
						rsd.depthWrite = false;
						rsd.cullMode = Graphics::CULL_NONE;
						rsd.primitiveType = Graphics::TRIANGLES;

						entry.simpleMat.reset(m_renderer->CreateMaterial("unlit", desc, rsd, m_atlasQuad->GetFormat()));
						entry.simpleMat->diffuse = Color::WHITE;
						entry.simpleMat->SetTexture("texture0"_hash, entry.simpleTex.Get());
						entry.simpleQuadScale = 1.0f / std::max(0.1f, entry.simplePrepResult->sphereRadiusFrac);
					}
					entry.prepJob = Job::Handle();
					entry.simplePrepResult.reset();
					++m_atlasSimpleUploadsThisFrame;
				}

				if (entry.simpleTex.Valid() && entry.simpleMat && m_atlasQuad) {
					m_renderer->SetProjection(atlasOrtho);
					matrix4x4f spriteTrans = matrix4x4f::Identity;
					spriteTrans.Translate(pos);
					spriteTrans.Scale(layout.radius * entry.simpleQuadScale);
					m_renderer->SetTransform(cameraTrans * spriteTrans);
					m_renderer->DrawMesh(m_atlasQuad.get(), entry.simpleMat.get());
					drewLive3D = true;
				}
			} else
#endif
			if (hasOrbitalVisual) {
				Body *renderBody = nullptr;
				int waitFrames = 0;
				const bool isGasGiant = (layout.body->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT);

				// Reuse ready live Space bodies for non-gas-giants (never touch unready live GasGiants)
				if (!isGasGiant && Pi::game && Pi::game->GetSpace() && Pi::game->GetSpace()->GetStarSystem() &&
					m_system && Pi::game->GetSpace()->GetStarSystem()->GetPath().IsSameSystem(m_system->GetPath())) {
					Body *candidate = Pi::game->GetSpace()->FindBodyForPath(&layout.body->GetPath());
					if (candidate) {
						TerrainBody *tbLive = candidate->IsType(ObjectType::TERRAINBODY)
							? static_cast<TerrainBody *>(candidate)
							: nullptr;
						if (!tbLive || tbLive->IsBaseSphereReady()) {
							renderBody = candidate;
						}
					}
				}

				auto countActivePreps = [&]() -> int {
					int n = 0;
					for (const auto &kv : m_atlasEntries) {
						if (kv.second.prepResult && !kv.second.prepResult->done.load(std::memory_order_acquire))
							++n;
					}
					return n;
				};

				if (renderBody) {
					TerrainBody *tbLive = renderBody->IsType(ObjectType::TERRAINBODY)
						? static_cast<TerrainBody *>(renderBody)
						: nullptr;
					const bool needsMat = tbLive && tbLive->GetBaseSphere() && !tbLive->GetBaseSphere()->GetSurfaceMaterial().Valid();
					if (needsMat && layout.body->HasAtmosphere()) {
						AtlasLiveEntry &entry = m_atlasEntries[layout.body];
						if (!entry.atmosInjected) {
							if (!entry.prepResult) {
								if (countActivePreps() < 3) {
									entry.liveAtmosOnly = true;
									entry.prepResult = std::make_shared<AtlasBodyPrepResult>();
									entry.prepJob = Pi::GetAsyncJobQueue()->Queue(new AtlasLivePrepJob(
										m_system, layout.body, entry.prepResult, true, 16));
								}
								renderBody = nullptr;
							} else if (!entry.prepResult->done.load(std::memory_order_acquire)) {
								renderBody = nullptr;
							} else {
								if (entry.prepResult->initData.hasAtmosParams) {
									tbLive->GetBaseSphere()->SetPrebuiltAtmosphereParams(entry.prepResult->initData.atmosParams);
								}
								entry.prepJob = Job::Handle();
								entry.prepResult.reset();
								entry.atmosInjected = true;
							}
						}
					}
					if (renderBody)
						waitFrames = 90;
				} else {
					AtlasLiveEntry &entry = m_atlasEntries[layout.body];
					if (!entry.ownedBody && !entry.prepResult) {
						if (countActivePreps() < 3) {
							const int gasThumbSize = m_renderer->IsEnhancedGraphicsEnabled() ? 16 : 32;
							entry.liveAtmosOnly = false;
							entry.prepResult = std::make_shared<AtlasBodyPrepResult>();
							entry.prepJob = Pi::GetAsyncJobQueue()->Queue(new AtlasLivePrepJob(
								m_system, layout.body, entry.prepResult, false, gasThumbSize));
						}
					} else if (!entry.ownedBody && entry.prepResult &&
						entry.prepResult->done.load(std::memory_order_acquire) &&
						m_atlasCreatedThisFrame < 1) {
						++m_atlasCreatedThisFrame;
						GeoSphere::SetThumbnailBakeMode(true);
						BaseSphere::SetPrebuiltInitData(&entry.prepResult->initData);
						Body *created = (layout.body->GetSuperType() == SystemBody::SUPERTYPE_STAR)
							? static_cast<Body *>(new Star(layout.body))
							: static_cast<Body *>(new Planet(layout.body));
						BaseSphere::SetPrebuiltInitData(nullptr);
						GeoSphere::SetThumbnailBakeMode(false);
						created->SetLabel(layout.body->GetName());
						entry.ownedBody.reset(created);
						entry.prepJob = Job::Handle();
						entry.prepResult.reset();
						entry.waitFrames = 0;

						TerrainBody *tbOwned = created->IsType(ObjectType::TERRAINBODY)
							? static_cast<TerrainBody *>(created)
							: nullptr;
						if (tbOwned && tbOwned->GetBaseSphere()) {
							tbOwned->GetBaseSphere()->EnsureInitialized();
							tbOwned->GetBaseSphere()->Update();
						}
					}

					if (entry.ownedBody) {
						renderBody = entry.ownedBody.get();
						TerrainBody *tbOwned = renderBody->IsType(ObjectType::TERRAINBODY)
							? static_cast<TerrainBody *>(renderBody)
							: nullptr;
						if (tbOwned && tbOwned->GetBaseSphere()) {
							tbOwned->GetBaseSphere()->EnsureInitialized();
							tbOwned->GetBaseSphere()->Update();
						}
						++entry.waitFrames;
						waitFrames = entry.waitFrames;
					}
				}

				if (renderBody) {
					TerrainBody *tb = renderBody->IsType(ObjectType::TERRAINBODY) ? static_cast<TerrainBody *>(renderBody) : nullptr;
					const bool ready = !tb || tb->IsBaseSphereReady() || (waitFrames >= 90 && tb->HasBaseSphereFallback());
					const bool needsMaterialInit = tb && tb->GetBaseSphere() && !tb->GetBaseSphere()->GetSurfaceMaterial().Valid();
					if (ready && (!needsMaterialInit || m_atlasMaterialInitsThisFrame < 1)) {
						if (needsMaterialInit)
							++m_atlasMaterialInitsThisFrame;
						AtlasBody3DParams params;
						params.ndcCenter = ndcCenter;
						params.pixelRadius = rPxScene;
						params.simTime = 0.0;
						params.staticOrientation = true;
						drewLive3D = PlanetGlobeRenderer::RenderAtlasBodyLive3D(m_renderer, m_system.Get(), renderBody, layout.body, params);
					}
				}
			}

			if (!drewLive3D && m_atlasQuad && m_atlasGridOrbMat) {
				m_renderer->SetProjection(atlasOrtho);
				matrix4x4f orbTrans = matrix4x4f::Identity;
				orbTrans.Translate(pos);
				orbTrans.Scale(layout.radius * 1.19f);
				m_renderer->SetTransform(cameraTrans * orbTrans);

				m_atlasGridOrbMat->SetPushConstant("orbColor"_hash, vector3f(0.32f, 0.78f, 0.96f), 1.0f);
				m_atlasGridOrbMat->SetPushConstant("orbParams"_hash, vector3f(float(m_atlasAnimTime), 0.0f, 0.0f), 0.0f);
				m_renderer->DrawMesh(m_atlasQuad.get(), m_atlasGridOrbMat.get());
			}
		}
	}

	for (const auto &child : layout.children) {
		RenderAtlasBody(child, pos, cameraTrans, atlasOrtho);
	}
}

void SystemMapViewport::DrawAtlasView()
{
	++m_atlasFrameCounter;
	++m_atlasViewFrames;
	m_atlasCreatedThisFrame = 0;
	m_atlasSimpleUploadsThisFrame = 0;
	m_atlasMaterialInitsThisFrame = 0;

	// Set up the perspective projection for the background stars
	m_renderer->SetPerspectiveProjection(CAMERA_FOV, float(m_viewportSize.w) / m_viewportSize.h, 1.f, 1500.f);

	// Background is rotated around (0,0,0), adjusted for parallax effect, and drawn
	matrix4x4d trans2bg = matrix4x4d::Identity;

	// parallax effect
	trans2bg.Translate(m_atlasPos.x, -m_atlasPos.y, 0.0);
	trans2bg.RotateY(DEG2RAD(m_atlasPos.x * 0.05));

	// rotate, tilt, tilt
	trans2bg.RotateZ(DEG2RAD(35.f));
	trans2bg.RotateX(DEG2RAD(-5.f));
	trans2bg.RotateY(DEG2RAD(-45.f));

	trans2bg.Scale(.5);

	m_background->SetIntensity(0.6);
	m_background->Draw(trans2bg);

	m_renderer->ClearDepthBuffer();

	// Pick an orthographic projection scale that has the same apparent size as a perspective projection at 30m.
	const matrix4x4f atlasOrtho = matrix4x4f::OrthoMatrix(m_atlasViewW * m_atlasZoom, m_atlasViewH * m_atlasZoom, 1.0, 1000.0);
	m_renderer->SetProjection(atlasOrtho);

	matrix4x4f cameraTrans = matrix4x4f::Identity;
	cameraTrans.Translate(vector3f(m_atlasPos.x, -m_atlasPos.y, -10.0));

	matrix4x4f gridTransform = matrix4x4f::Identity;
	gridTransform.Translate(vector3f(0, 0, -1.0f));
	gridTransform.RotateX(M_PI / 2.0);
	gridTransform.Scale(4.0 / float(AU)); // one grid square = one earth diameter = two units
	m_renderer->SetTransform(cameraTrans * gridTransform);
	DrawGrid(64.0);

	// Don't draw bodies when no bodies have been discovered in this system
	if (!m_system->HasAnyDiscoveredBody())
		return;

	// Draw the system atlas layout, offsetting the position to ensure it's roughly centered on the grid
	RenderAtlasBody(m_atlasLayout, vector3f{ -m_atlasPosDefault.x, m_atlasPosDefault.y, 0.0f }, cameraTrans, atlasOrtho);
}

void SystemMapViewport::ReleaseMouseCapture()
{
	m_rotateWithMouseButton = false;
	m_rightMouseDown = false;
	m_panWithMouseButton = false;
	m_rightMouseDragged = false;
	m_rightDragAccum = vector2f(0.0f);
	m_rotateView = false;
	m_zoomView = false;
	m_touchDragActive = false;
	m_touchPinchPanActive = false;
	m_touchHadMultiTouch = false;
	m_touchDragId = -1;
	if (m_app && m_app->GetInput())
		m_app->GetInput()->SetCapturingMouse(false);
}

void SystemMapViewport::HandleInput(float ft)
{
	Input::Manager *inputMgr = m_app->GetInput();
	const float winW = float(std::max(1, m_renderer->GetWindowWidth()));
	const float winH = float(std::max(1, m_renderer->GetWindowHeight()));

	// to capture mouse when button was pressed and release when released
	if (inputMgr->MouseButtonState(SDL_BUTTON_MIDDLE) != m_rotateWithMouseButton) {
		m_rotateWithMouseButton = !m_rotateWithMouseButton;
		if (m_rotateWithMouseButton)
			inputMgr->SetCapturingMouse(true);
		else if (!m_panWithMouseButton && !m_rotateView && !m_zoomView)
			inputMgr->SetCapturingMouse(false);
	}

	float speedMod = inputMgr->KeyState(SDLK_LSHIFT) ? 10.f : (inputMgr->KeyState(SDLK_LCTRL) ? 0.1f : 1.f);

	const bool rmbDown = (m_displayMode == SystemView::Mode::Orrery) && inputMgr->MouseButtonState(SDL_BUTTON_RIGHT);
	if (!rmbDown && !m_rightMouseDown) {
		m_rightMouseDragged = false;
	}
	if (rmbDown && !m_rightMouseDown) {
		m_rightMouseDown = true;
		m_panWithMouseButton = false;
		m_rightMouseDragged = false;
		m_rightDragAccum = vector2f(0.0f);
	} else if (!rmbDown && m_rightMouseDown) {
		m_rightMouseDown = false;
		if (m_panWithMouseButton) {
			m_panWithMouseButton = false;
			if (!m_rotateWithMouseButton && !m_rotateView && !m_zoomView)
				inputMgr->SetCapturingMouse(false);
		}
		// Keep m_rightMouseDragged for this frame so PiGui's isMouseReleased(1) suppresses the context menu,
		// then clear on the following idle frame.
	}

	if (m_rotateWithMouseButton || m_rotateView) {
		int motion[2];
		inputMgr->GetMouseMotion(motion);
		if (m_displayMode == SystemView::Mode::Orrery) {
			m_rot_x_to += motion[1] * 20 * ft * speedMod;
			m_rot_y_to += motion[0] * 20 * ft * speedMod;
		} else {
			const double pixToUnits = double(winH) / double(m_atlasViewH);
			const double mouseAcceleration = m_rotateWithMouseButton ? 1.0 : 1.5;
			m_atlasPosTo.x += static_cast<double>(motion[0]) * m_atlasZoom / pixToUnits * mouseAcceleration;
			m_atlasPosTo.y += static_cast<double>(motion[1]) * m_atlasZoom / pixToUnits * mouseAcceleration;
		}
	} else if (m_zoomView) {
		inputMgr->SetCapturingMouse(true);
		int motion[2];
		inputMgr->GetMouseMotion(motion);
		if (m_displayMode == SystemView::Mode::Orrery)
			m_zoomTo *= pow(ZOOM_IN_SPEED * 0.003 * speedMod + 1, -motion[1]);
		else
			m_atlasZoomTo += motion[1] * 0.005 * speedMod * Clamp(m_atlasZoomTo, MIN_ATLAS_ZOOM, MAX_ATLAS_ZOOM);
	} else if (rmbDown && m_rightMouseDown) {
		int motion[2];
		inputMgr->GetMouseMotion(motion);
		float panDx = 0.0f;
		float panDy = 0.0f;
		if (!m_panWithMouseButton) {
			m_rightDragAccum.x += float(motion[0]);
			m_rightDragAccum.y += float(motion[1]);
			if (m_rightDragAccum.LengthSqr() >= 16.0f) {
				m_panWithMouseButton = true;
				m_rightMouseDragged = true;
				inputMgr->SetCapturingMouse(true);
				if (m_animateTransition > 0) {
					m_panOffset = m_trans - m_viewedObject.worldpos;
					m_animateTransition = 0;
				}
				panDx = m_rightDragAccum.x;
				panDy = m_rightDragAccum.y;
			}
		} else {
			panDx = float(motion[0]);
			panDy = float(motion[1]);
		}

		if (panDx != 0.0f || panDy != 0.0f) {
			const double rx = DEG2RAD(double(m_rot_x));
			const double ry = DEG2RAD(double(m_rot_y));
			const vector3d camRightHoriz(std::cos(ry), 0.0, std::sin(ry));
			const vector3d camUpHoriz(std::sin(ry), 0.0, -std::cos(ry));
			const double minSin = std::sin(DEG2RAD(15.0));
			const double sinRx = std::sin(rx);
			const double pitchDiv = (sinRx >= 0.0) ? std::max(sinRx, minSin) : std::min(sinRx, -minSin);

			const double surfaceDistance = GetEffectiveSurfaceDistance();
			const double viewDistCam = DEFAULT_VIEW_DISTANCE + surfaceDistance * double(m_zoom);
			const double viewportH = double(winH);
			const double metersPerPixel = (2.0 * viewDistCam * std::tan(double(CAMERA_FOV_RADIANS) * 0.5)) /
				(viewportH * std::max(double(m_zoom), 1e-30));

			m_panOffset += (-camRightHoriz * double(panDx) + camUpHoriz * (double(panDy) / pitchDiv)) * (metersPerPixel * double(speedMod));
		}
	}

	// camera control signals from devices (gamepad joysticks & triggers / numpad)
	if (!PiGui::IsGamepadNavEnabled()) {
		if (m_input.mapViewZoom->IsActive()) {
			const double zVal = double(m_input.mapViewZoom->GetValue());
			if (m_displayMode == SystemView::Mode::Orrery)
				m_zoomTo *= float(std::pow(3.0, zVal * double(ft) * double(speedMod)));
			else
				m_atlasZoomTo *= float(std::pow(2.5, -zVal * double(ft) * double(speedMod)));
		}

		const float moveLeft = m_input.mapViewMoveLeft->IsActive() ? m_input.mapViewMoveLeft->GetValue() : 0.0f;
		const float moveFwd = m_input.mapViewMoveForward->IsActive() ? m_input.mapViewMoveForward->GetValue() : 0.0f;
		const float yawVal = m_input.mapViewYaw->IsActive() ? m_input.mapViewYaw->GetValue() : 0.0f;
		const float pitchVal = m_input.mapViewPitch->IsActive() ? m_input.mapViewPitch->GetValue() : 0.0f;

		if (m_displayMode == SystemView::Mode::Orrery) {
			if (yawVal != 0.0f)
				m_rot_y_to += yawVal * ft * 90.0f * speedMod;
			if (pitchVal != 0.0f)
				m_rot_x_to += pitchVal * ft * 90.0f * speedMod;
			if (moveLeft != 0.0f || moveFwd != 0.0f) {
				if (m_animateTransition > 0) {
					m_panOffset = m_trans - m_viewedObject.worldpos;
					m_animateTransition = 0;
				}
				const double ry = DEG2RAD(double(m_rot_y));
				const vector3d camRightHoriz(std::cos(ry), 0.0, std::sin(ry));
				const vector3d camUpHoriz(std::sin(ry), 0.0, -std::cos(ry));
				const double surfaceDistance = GetEffectiveSurfaceDistance();
				const double viewDistCam = DEFAULT_VIEW_DISTANCE + surfaceDistance * double(m_zoom);
				const double metersPerPixel = (2.0 * viewDistCam * std::tan(double(CAMERA_FOV_RADIANS) * 0.5)) /
					(double(winH) * std::max(double(m_zoom), 1e-30));
				const double panDist = metersPerPixel * double(winH) * 0.55 * double(ft) * double(speedMod);
				m_panOffset += (-camRightHoriz * double(moveLeft) + camUpHoriz * double(moveFwd)) * panDist;
			}
		} else {
			const float panX = (moveLeft != 0.0f) ? moveLeft : yawVal;
			const float panY = (moveFwd != 0.0f) ? moveFwd : pitchVal;
			if (panX != 0.0f || panY != 0.0f) {
				const double panUnits = double(m_atlasViewH) * 0.55 * double(m_atlasZoom) * double(ft) * double(speedMod);
				m_atlasPosTo.x += double(panX) * panUnits;
				m_atlasPosTo.y += double(panY) * panUnits;
			}
		}
	}

	// Multi-touch gestures matching Galaxy Map: 1-finger orbit (Orrery) / pan (Atlas), 2-finger pinch zoom + pan
	if (Pi::pigui) {
		std::vector<PiGui::Instance::TouchPoint> activeTouches;
		for (const auto &tp : Pi::pigui->GetActiveTouches()) {
			if (!tp.released) activeTouches.push_back(tp);
		}
		const float dragThresh = std::max(12.0f, std::min(winW, winH) * 0.014f);
		if (activeTouches.size() >= 2) {
			const vector2f p0(activeTouches[0].x, activeTouches[0].y);
			const vector2f p1(activeTouches[1].x, activeTouches[1].y);
			const vector2f mid = (p0 + p1) * 0.5f;
			const float dist = std::max((p1 - p0).Length(), 10.0f);
			if (!m_touchPinchPanActive) {
				if (m_touchDragActive || !PiGui::WantCaptureMouse()) {
					m_touchPinchPanActive = true;
					m_touchDragActive = false;
					m_touchHadMultiTouch = true;
					m_touchLastMid = mid;
					m_touchLastDist = dist;
					if (m_displayMode == SystemView::Mode::Orrery && m_animateTransition > 0) {
						m_panOffset = m_trans - m_viewedObject.worldpos;
						m_animateTransition = 0;
					}
				}
			} else {
				const vector2f dMid = mid - m_touchLastMid;
				if (m_displayMode == SystemView::Mode::Orrery) {
					m_zoomTo = Clamp(m_zoomTo * (dist / m_touchLastDist), MIN_ZOOM, MAX_ZOOM);
					if (dMid.x != 0.0f || dMid.y != 0.0f) {
						const double rx = DEG2RAD(double(m_rot_x));
						const double ry = DEG2RAD(double(m_rot_y));
						const vector3d camRightHoriz(std::cos(ry), 0.0, std::sin(ry));
						const vector3d camUpHoriz(std::sin(ry), 0.0, -std::cos(ry));
						const double minSin = std::sin(DEG2RAD(15.0));
						const double sinRx = std::sin(rx);
						const double pitchDiv = (sinRx >= 0.0) ? std::max(sinRx, minSin) : std::min(sinRx, -minSin);

						const double surfaceDistance = GetEffectiveSurfaceDistance();
						const double viewDistCam = DEFAULT_VIEW_DISTANCE + surfaceDistance * double(m_zoom);
						const double metersPerPixel = (2.0 * viewDistCam * std::tan(double(CAMERA_FOV_RADIANS) * 0.5)) /
							(double(winH) * std::max(double(m_zoom), 1e-30));

						m_panOffset += (-camRightHoriz * double(dMid.x) + camUpHoriz * (double(dMid.y) / pitchDiv)) * metersPerPixel;
					}
				} else {
					m_atlasZoomTo = Clamp(m_atlasZoomTo * (m_touchLastDist / dist), MIN_ATLAS_ZOOM, MAX_ATLAS_ZOOM);
					if (dMid.x != 0.0f || dMid.y != 0.0f) {
						const double pixToUnits = std::max(1.0, double(winH) / double(m_atlasViewH));
						m_atlasPosTo.x += double(dMid.x) * m_atlasZoom / pixToUnits;
						m_atlasPosTo.y += double(dMid.y) * m_atlasZoom / pixToUnits;
					}
				}
				m_touchLastMid = mid;
				m_touchLastDist = dist;
			}
		} else if (activeTouches.size() == 1) {
			m_touchPinchPanActive = false;
			if (!m_touchHadMultiTouch) {
				const auto &t = activeTouches[0];
				const float dxStart = t.x - t.startX;
				const float dyStart = t.y - t.startY;
				if (!m_touchDragActive) {
					if (!PiGui::WantCaptureMouse() && (dxStart * dxStart + dyStart * dyStart) >= (dragThresh * dragThresh)) {
						m_touchDragActive = true;
						m_touchDragId = static_cast<long long>(t.id);
						m_touchLastPos = vector2f(t.x, t.y);
					}
				} else if (m_touchDragId == static_cast<long long>(t.id)) {
					const float dx = t.x - m_touchLastPos.x;
					const float dy = t.y - m_touchLastPos.y;
					m_touchLastPos = vector2f(t.x, t.y);
					if (m_displayMode == SystemView::Mode::Orrery) {
						const float rotScale = 180.0f / std::max(400.0f, std::min(winW, winH));
						m_rot_y_to += dx * rotScale;
						m_rot_x_to += dy * rotScale;
					} else {
						const double pixToUnits = std::max(1.0, double(winH) / double(m_atlasViewH));
						m_atlasPosTo.x += double(dx) * m_atlasZoom / pixToUnits;
						m_atlasPosTo.y += double(dy) * m_atlasZoom / pixToUnits;
					}
				}
			}
		} else {
			m_touchDragActive = false;
			m_touchPinchPanActive = false;
			m_touchHadMultiTouch = false;
			m_touchDragId = -1;
		}
	} else {
		m_touchDragActive = false;
		m_touchPinchPanActive = false;
		m_touchHadMultiTouch = false;
		m_touchDragId = -1;
	}

	m_rot_x_to = Clamp(m_rot_x_to, -80.0f, 80.0f);

	int scroll = inputMgr->GetMouseWheel();

	if (scroll && m_displayMode == SystemView::Mode::Orrery) {
		if (scroll < 0)
			m_zoomTo *= 1 / ((ZOOM_OUT_SPEED - 1) * WHEEL_SENSITIVITY * speedMod + 1);
		else
			m_zoomTo *= ((ZOOM_IN_SPEED - 1) * WHEEL_SENSITIVITY * speedMod + 1);
	} else if (scroll) {
		m_atlasZoomTo -= (scroll > 0 ? 1.0 : -1.0) * ATLAS_SCROLL_SENS;
	}
}

void SystemMapViewport::Update(float ft)
{
	m_objectTracks.clear();
	m_orbitTracks.clear();
	m_projected.clear();

	// TODO: add "true" lower/upper bounds to m_zoomTo / m_zoom
	m_zoomTo = Clamp(m_zoomTo, MIN_ZOOM, MAX_ZOOM);
	m_zoom = Clamp(m_zoom, MIN_ZOOM, MAX_ZOOM);
	m_atlasZoomTo = Clamp(m_atlasZoomTo, MIN_ATLAS_ZOOM, MAX_ATLAS_ZOOM);

	auto prevAtlasZoom = m_atlasZoom;
	// Since m_zoom changes over multiple orders of magnitude, any fixed linear factor will not be appropriate
	// at some of them.
	AnimationCurves::Approach(m_zoom, m_zoomTo, ft, 10.f, m_zoomTo / 60.f);
	AnimationCurves::Approach(m_atlasZoom, m_atlasZoomTo, ft, 10.f, m_atlasZoomTo / 60.f);

	AnimationCurves::Approach(m_rot_x, m_rot_x_to, ft);
	AnimationCurves::Approach(m_rot_y, m_rot_y_to, ft);

	AnimationCurves::Approach(m_atlasPos.x, m_atlasPosTo.x, ft);
	AnimationCurves::Approach(m_atlasPos.y, m_atlasPosTo.y, ft);

	// make panning so that the zoom occurs on the mouse cursor (or pinch midpoint)
	// NOTE: if viewportSize is not yet set, divide-by-zero occurs
	const float winW = float(std::max(1, m_renderer->GetWindowWidth()));
	const float winH = float(std::max(1, m_renderer->GetWindowHeight()));
	if (prevAtlasZoom != m_atlasZoom && winH > 0.0f) {
		const ImVec2 mposIm = ImGui::GetMousePos();
		float ax = m_touchPinchPanActive ? m_touchLastMid.x : mposIm.x;
		float ay = m_touchPinchPanActive ? m_touchLastMid.y : mposIm.y;
		ax = Clamp(ax, 0.f, winW);
		ay = Clamp(ay, 0.f, winH);
		auto cpos = vector2f(ax, ay) - vector2f(winW / 2.f, winH / 2.f);
		auto shift = cpos * (m_atlasZoom - prevAtlasZoom) * m_atlasViewH / winH;
		m_atlasPosTo += shift;
		m_atlasPos = m_atlasPosTo;
	}

	if (m_realtime) {
		m_time = m_refTime;
	} else {
		m_time += m_timeStep * ft;
	}
#ifdef __ANDROID__
	m_atlasAnimTime = 0.0;
#else
	m_atlasAnimTime += double(ft);
#endif

	if (m_displayMode == SystemView::Mode::Orrery) {
		if (m_system && m_system->HasAnyDiscoveredBody() && m_system->GetRootBody()) {
			// all discovered systembodies draw here
			AddBodyTrack(m_system->GetRootBody().Get(), vector3d::Zero);
		}
	}
}

void SystemMapViewport::DrawGrid(uint32_t radius)
{
	int half_lines = radius + 1;

	m_lineVerts.reset(new Graphics::VertexArray(Graphics::ATTRIB_POSITION, half_lines * 4 + (m_gridDrawing == GridDrawing::GRID_AND_LEGS ? m_projected.size() * 2 : 0)));

	const double gridStep = double(AU);
	const double extent = double(half_lines) * gridStep;

	for (int i = -half_lines; i < half_lines + 1; i++) {
		const double z = double(i) * gridStep;
		m_lineVerts->Add(vector3f(vector3d(-extent, 0.0, z) - m_trans), svColor[GRID]);
		m_lineVerts->Add(vector3f(vector3d(+extent, 0.0, z) - m_trans), svColor[GRID]);
	}

	for (int i = -half_lines; i < half_lines + 1; i++) {
		const double x = double(i) * gridStep;
		m_lineVerts->Add(vector3f(vector3d(x, 0.0, -extent) - m_trans), svColor[GRID]);
		m_lineVerts->Add(vector3f(vector3d(x, 0.0, +extent) - m_trans), svColor[GRID]);
	}

	if (m_gridDrawing == GridDrawing::GRID_AND_LEGS)
		for (Projectable &p : m_objectTracks) {
			vector3d offset(p.worldpos - m_trans);
			offset.y = -m_trans.y;
			m_lineVerts->Add(vector3f(p.worldpos - m_trans), svColor[GRID_LEG] * 0.5);
			m_lineVerts->Add(vector3f(offset), svColor[GRID_LEG] * 0.5);
		}

	m_lines.SetData(m_lineVerts->GetNumVerts(), &m_lineVerts->position[0], &m_lineVerts->diffuse[0]);
	m_lines.Draw(m_renderer, m_gridMat.get());
}

std::vector<Projectable::GroupInfo> SystemMapViewport::GroupProjectables(vector2f groupThreshold, const std::vector<Projectable> &specialObjects)
{
	PROFILE_SCOPED()

	std::vector<Projectable::GroupInfo> outGroups;
	std::vector<std::pair<int, int>> overlappingSpecial;

	const int winW = std::max(1, m_renderer->GetWindowWidth());

	// Loop over all projectables and assemble groups
	for (size_t idx = 0; idx < m_projected.size(); idx++) {
		Projectable &p = m_projected[idx];

		bool intersect = false;
		std::pair<int, int> specialIdx = { -1, -1 };
		for (size_t sidx = 0; sidx < specialObjects.size(); sidx++) {
			if (p == specialObjects[sidx]) {
				// Special objects are evaluated in a second pass to determine
				// which group they should be added to
				specialIdx = { sidx, idx };
				break;
			}
		}

		for (auto &group : outGroups) {
			if (group.type == p.type && too_near(p.screenpos, group.screenpos, groupThreshold, winW)) {
				// Regular objects are added to a group if intersecting,
				// special objects are reserved for later
				if (specialIdx.first == -1)
					group.tracks.push_back(idx);
				else
					overlappingSpecial.push_back(specialIdx);
				intersect = true;
				break;
			}
		}

		if (!intersect) {
			// object is not intersecting with any group, so it starts a new group
			outGroups.emplace_back(idx, p.screenpos, p.type);
			if (specialIdx.first != -1)
				outGroups.back().setSpecial(specialIdx.first);
		}
	}

	// Insert special objects into groups if overlapping or add new groups
	for (auto [sidx, idx] : overlappingSpecial) {
		Projectable &p = m_projected[idx];
		Projectable::GroupInfo *nearest = nullptr;
		double min_length = 1e64;

		// Find any groups this special object might be overlapping
		for (auto &group : outGroups) {
			double screendist = (group.screenpos - p.screenpos).LengthSqr();
			if (screendist < min_length && group.type == p.type && too_near(p.screenpos, group.screenpos, groupThreshold, winW)) {
				nearest = &group;
				min_length = screendist;
			}
		}

		if (nearest) {
			// Overlapping a group, mark the group as special and add the object
			nearest->setSpecial(sidx);
			nearest->tracks.push_back(idx);
		} else {
			// Make a new group
			outGroups.emplace_back(idx, p.screenpos, p.type);
			outGroups.back().setSpecial(sidx);
		}
	}

	//shuffle groups so Object groups are drawn after other groups
	std::stable_sort(outGroups.begin(), outGroups.end(), [](const auto &a, const auto &b){ return a.type > b.type; });

	return outGroups;
}

void SystemMapViewport::AddObjectTrack(const Projectable &p)
{
	m_objectTracks.push_back(p);

	// Projectables are ephemeral, but we need to know about the position of
	// our current selected/viewed track each frame - copy the position from
	// a matching submitted object track

	if (m_selectedObject == p)
		m_selectedObject.worldpos = p.worldpos;

	if (m_viewedObject == p)
		m_viewedObject.worldpos = p.worldpos;
}

void SystemMapViewport::AddOrbitTrack(Projectable p, const Orbit *orbit, Color color, double planetRadius)
{
	p.type = Projectable::ORBIT;
	p.orbitIdx = int(m_orbitTracks.size());
	m_objectTracks.push_back(p);

	m_orbitTracks.push_back({ *orbit, color, planetRadius });
}

void SystemMapViewport::AddProjected(Projectable p, Projectable::types type, const vector3d &transformedPos, float screensize)
{
	const vector3d vVP = Graphics::ProjectToScreen(
		matrix4x4d(m_renderer->GetTransform()) * transformedPos,
		matrix4x4d(m_renderer->GetProjection()));
	if (vVP.z > 0.0) return; // reject back-projected objects
	const double winW = double(std::max(1, m_renderer->GetWindowWidth()));
	const double winH = double(std::max(1, m_renderer->GetWindowHeight()));

	p.type = type;
	p.screenpos = vector3f(float(vVP.x * winW), float((1.0 - vVP.y) * winH), float(vVP.z));
	p.screensize = screensize;
	m_projected.push_back(p);
}

void SystemMapViewport::SetVisibility(const std::string &param)
{
	if (param == "RESET_VIEW") {
		ResetViewpoint();
	} else if (param == "GRID_OFF") {
		m_gridDrawing = GridDrawing::OFF;
	} else if (param == "GRID_ON") {
		m_gridDrawing = GridDrawing::GRID;
	} else if (param == "GRID_AND_LEGS") {
		m_gridDrawing = GridDrawing::GRID_AND_LEGS;
	} else if (param == "LAG_OFF") {
		m_showL4L5 = LAG_OFF;
	} else if (param == "LAG_ICON") {
		m_showL4L5 = LAG_ICON;
	} else if (param == "LAG_ICONTEXT") {
		m_showL4L5 = LAG_ICONTEXT;
	} else if (param == "SHIPS_OFF") {
		m_shipDrawing = ShipDrawing::OFF;
		// if we are attached to the ship, reset view, since the ship was hidden
		if (m_selectedObject.type != Projectable::NONE && m_selectedObject.base == Projectable::SHIP)
			m_selectedObject.type = Projectable::NONE;
		if (m_viewedObject.type != Projectable::NONE && m_viewedObject.base == Projectable::SHIP)
			ResetViewpoint();
	} else if (param == "SHIPS_ON") {
		m_shipDrawing = ShipDrawing::BOXES;
	} else if (param == "SHIPS_ORBITS") {
		m_shipDrawing = ShipDrawing::ORBITS;
	} else if (param == "CLOUDS_OFF") {
		m_cloudDrawing = CLOUD_OFF;
	} else if (param == "CLOUDS_ON") {
		m_cloudDrawing = CLOUD_ON;
	} else if (param == "CLOUDS_ARRIVAL") {
		m_cloudDrawing = CLOUD_ARRIVAL;
	} else if (param == "CLOUDS_DEPARTURE") {
		m_cloudDrawing = CLOUD_DEPARTURE;
	} else {
		Output("Unknown visibility: %s\n", param.c_str());
	}
}

void SystemMapViewport::SetZoomMode(bool enable)
{
	if (enable != m_zoomView) {
		m_app->GetInput()->SetCapturingMouse(enable);
		m_zoomView = enable;
		if (m_zoomView) m_rotateView = false;
	}
}

void SystemMapViewport::SetRotateMode(bool enable)
{
	if (enable != m_rotateView) {
		m_app->GetInput()->SetCapturingMouse(enable);
		m_rotateView = enable;
		if (m_rotateView) m_zoomView = false;
	}
}

void SystemMapViewport::ClearSelectedObject()
{
	m_selectedObject.type = Projectable::NONE;
}

void SystemMapViewport::SetViewedObject(const Projectable &p)
{
	// we will immediately determine the coordinates of the viewed body so that
	// there is a correct starting point of the transition animation, otherwise
	// there may be an unwanted shift in the next frame
	m_viewedObject = p;
	m_panOffset = vector3d(0.0);
	m_animateTransition = MAX_TRANSITION_FRAMES;
}

double SystemMapViewport::ProjectedSize(double size, vector3d pos)
{
	matrix4x4d dtrans = matrix4x4d(m_cameraSpace);
	pos = dtrans * pos; //position in camera space to know distance
	double result = size / pos.Length() / CAMERA_FOV_RADIANS;
	return result;
}

bool SystemMapViewport::ProjectBodyOffset(const SystemBody *sbody, const vector3d &offset, bool rotating, vector3f &outScreenPos) const
{
	if (!sbody || !m_system || !m_renderer || m_displayMode != SystemView::Mode::Orrery)
		return false;

	const Projectable *foundTrack = nullptr;
	for (const auto &track : m_objectTracks) {
		if (track.type == Projectable::OBJECT && track.base == Projectable::SYSTEMBODY && track.ref.sbody == sbody) {
			foundTrack = &track;
			break;
		}
	}
	if (!foundTrack)
		return false;

	vector3d worldOffset = offset;
	if (rotating) {
		const SystemBody::BodySuperType st = sbody->GetSuperType();
		if (st == SystemBody::SUPERTYPE_ROCKY_PLANET || st == SystemBody::SUPERTYPE_GAS_GIANT) {
			matrix3x3d rot = matrix3x3d::RotateX(sbody->GetAxialTilt());
			if (sbody->HasRotationPhase())
				rot = rot * matrix3x3d::RotateY(sbody->GetRotationPhaseAtStart());
			if (sbody->GetRotationPeriod() > 0.0) {
				const double ang = std::fmod((2.0 * M_PI / sbody->GetRotationPeriod()) * m_time, 2.0 * M_PI);
				if (!is_zero_exact(ang))
					rot = rot * matrix3x3d::RotateY(-ang);
			}
			worldOffset = rot * offset;
		}
	}

	const vector3d viewpos = (foundTrack->worldpos + worldOffset) - m_trans;
	m_renderer->SetTransform(m_cameraSpace);
	const vector3d vVP = Graphics::ProjectToScreen(
		matrix4x4d(m_renderer->GetTransform()) * viewpos,
		matrix4x4d(m_renderer->GetProjection()));
	if (vVP.z > 0.0)
		return false;
	const double winW = double(std::max(1, m_renderer->GetWindowWidth()));
	const double winH = double(std::max(1, m_renderer->GetWindowHeight()));
	outScreenPos = vector3f(float(vVP.x * winW), float((1.0 - vVP.y) * winH), float(vVP.z));
	return true;
}

float SystemMapViewport::GetZoom() const
{
	return m_displayMode == SystemView::Mode::Orrery ? 1.0 / m_zoom : m_atlasZoom;
}

float SystemMapViewport::AtlasViewPixelPerUnit()
{
	return float(std::max(1, m_renderer->GetWindowHeight())) / (m_atlasViewH * m_atlasZoom);
}
