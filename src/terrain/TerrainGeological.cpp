// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "PlanetaryGeology.h"
#include "Terrain.h"
#include "TerrainFeature.h"
#include "TerrainNoise.h"
#include "galaxy/SystemBody.h"
#include "perlin.h"

#include <algorithm>
#include <cmath>

using namespace TerrainNoise;
using namespace TerrainFeature;

namespace {

inline double QuinticSmooth(double e0, double e1, double x)
{
	const double denom = e1 - e0;
	if (std::abs(denom) < 1e-12)
		return (x >= e1) ? 1.0 : 0.0;
	const double t = Clamp((x - e0) / denom, 0.0, 1.0);
	return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

// 8 orthonormal 3x3 rotation matrices for crater layers so every layer evaluates on |p| == 1.0
struct Mat3 {
	double m[9];
};

static constexpr Mat3 kLayerRots[8] = {
	{ {  1.00,  0.00,  0.00,  0.00,  1.00,  0.00,  0.00,  0.00,  1.00 } },
	{ {  0.80,  0.00,  0.60,  0.36,  0.80, -0.48, -0.48,  0.60,  0.64 } },
	{ {  0.80,  0.36, -0.48,  0.00,  0.80,  0.60,  0.60, -0.48,  0.64 } },
	{ {  0.36,  0.80, -0.48, -0.48,  0.60,  0.64,  0.80,  0.00,  0.60 } },
	{ { -0.48,  0.60,  0.64,  0.80,  0.00,  0.60,  0.36,  0.80, -0.48 } },
	{ {  0.64, -0.48,  0.60,  0.60,  0.80,  0.00, -0.48,  0.36,  0.80 } },
	{ {  0.00,  0.60,  0.80, -0.80,  0.48, -0.36, -0.60, -0.64,  0.48 } },
	{ { -0.60, -0.64,  0.48,  0.00,  0.60,  0.80, -0.80,  0.48, -0.36 } },
};

inline vector3d RotateLayer(const vector3d &p, int idx)
{
	const Mat3 &r = kLayerRots[idx & 7];
	return vector3d(
		r.m[0] * p.x + r.m[1] * p.y + r.m[2] * p.z,
		r.m[3] * p.x + r.m[4] * p.y + r.m[5] * p.z,
		r.m[6] * p.x + r.m[7] * p.y + r.m[8] * p.z);
}

inline vector3d UnrotateLayer(const vector3d &p, int idx)
{
	const Mat3 &r = kLayerRots[idx & 7];
	return vector3d(
		r.m[0] * p.x + r.m[3] * p.y + r.m[6] * p.z,
		r.m[1] * p.x + r.m[4] * p.y + r.m[7] * p.z,
		r.m[2] * p.x + r.m[5] * p.y + r.m[8] * p.z);
}

struct CraterMaskCtx {
	const PlanetaryGeology *geo = nullptr;
	int layerIdx = 0;
};

double AirlessPostMareCenterMask(const vector3d &unitCenter, const void *userData)
{
	const auto *ctx = static_cast<const CraterMaskCtx *>(userData);
	const vector3d trueCenter = UnrotateLayer(unitCenter, ctx->layerIdx);
	return 1.0 - 0.72 * ctx->geo->SampleMareMaskFast(trueCenter);
}

double MarsHighlandCenterMask(const vector3d &unitCenter, const void *userData)
{
	const auto *ctx = static_cast<const CraterMaskCtx *>(userData);
	const vector3d trueCenter = UnrotateLayer(unitCenter, ctx->layerIdx);
	return 0.22 + 0.78 * ctx->geo->SampleHighlandMaskFast(trueCenter);
}

// Fast domain-warped, octave-rotated natural terrain FBM in [0..1] (zero axis-aligned Perlin grid or sharp V-creases)
inline double EvalNaturalTerrainFbm(const vector3d &p, double freq, int octaves, double erosionDamp)
{
	const double wf = freq * 0.38;
	const vector3d warp(
		noise(p * wf + vector3d(3.7, 9.1, 2.3)),
		noise(p * wf + vector3d(8.3, 1.9, 6.7)),
		noise(p * wf + vector3d(5.1, 4.3, 7.9)));
	vector3d q = (p * freq) + warp * 0.28;
	double sum = 0.0;
	double amp = 0.50;
	double norm = 0.0;
	double prev = 0.5;
	constexpr double kPeak = 1.0 - 0.282842712475; // 1.0 - sqrt(0.08)

	for (int i = 0; i < octaves; ++i) {
		const double n = noise(q);
		const double smooth = 0.5 * (n + 1.0);
		const double roundRidge = Clamp((1.0 - std::sqrt(n * n + 0.08)) / kPeak, 0.0, 1.0);
		const double ridgeBlend = Clamp(0.55 - 0.45 * erosionDamp, 0.12, 0.55);
		const double shaped = smooth * (1.0 - ridgeBlend) + roundRidge * ridgeBlend;
		const double weight = Clamp(0.35 + 0.65 * prev, 0.25, 1.0);
		sum += amp * shaped * weight;
		norm += amp;
		prev = shaped;
		amp *= 0.52;
		q = RotateLayer(q, 1) * 2.06;
	}
	return (norm > 1e-9) ? Clamp(sum / norm, 0.0, 1.0) : 0.5;
}

inline double PhysicalCraterDepth(double freq, double maxHeight, double targetDepthToRadius, double maxFracOfMaxH)
{
	// Average cellular crater angular radius is ~0.28 / freq; scale depth physically by radius,
	// capped at maxFracOfMaxH * maxHeight so huge low-frequency basins stay within terrain bounds.
	const double physDepth = targetDepthToRadius * (0.28 / std::max(freq, 0.5));
	return std::min(physDepth, maxFracOfMaxH * maxHeight);
}

inline double PhysicalFreqFromDiameter(double planetR, double diamM)
{
	// cellular_crater_layer_ex average crater radius is ~0.32 / freq -> diameter ~0.64 * R / freq
	return (0.64 * planetR) / std::max(diamM, 50.0);
}

inline double PikeCraterDepthFrac(double diamM, double planetR, double maxHeight, double bomb, double iceRelax, double maxFracOfMaxH)
{
	// Simple-to-complex transition at ~10 km diameter (Pike's Law)
	const double baseM = (diamM <= 10000.0)
		? (0.10 * diamM)
		: (0.10 * 10000.0 * std::pow(diamM / 10000.0, 0.34));
	const double physDepthFrac = (baseM * bomb * iceRelax) / std::max(planetR, 100.0);
	return std::min(physDepthFrac, maxFracOfMaxH * maxHeight);
}

// Evaluate signed height fraction in planet-radius units (GetHeights clamps >= 0; GetShoreField keeps < 0)
double EvaluateGeologicalSignedHeight(const PlanetaryGeology &geo, const vector3d &p, double maxHeight, uint32_t seed, MacroSample *outMacro = nullptr)
{
	const double detailMaxH = std::min(maxHeight, 0.022);
	const MacroSample ms = geo.SampleMacro(p);
	if (outMacro)
		*outMacro = ms;

	if (geo.IsAsteroid()) {
		double h = ms.heightFrac;
		const double regolith = (octavenoise(4, 0.46, 2.05, p * 5.5) - 0.5) * 0.14 * detailMaxH
			+ (octavenoise(3, 0.45, 2.05, p * 16.0) - 0.5) * 0.05 * detailMaxH;
		h += regolith;

		const double rimRough = octavenoise(3, 0.50, 2.1, p * 48.0) - 0.5;
		const double iceRelax = 1.0 - 0.20 * geo.GetIcyness();
		static constexpr double kAstFreq[4] = { 3.5, 8.0, 18.0, 42.0 };
		static constexpr double kAstDepth[4] = { 0.13, 0.068, 0.034, 0.017 };
		static constexpr double kAstDens[4] = { 0.65, 0.72, 0.78, 0.80 };
		for (int i = 0; i < 4; ++i) {
			const double d = PhysicalCraterDepth(kAstFreq[i], maxHeight * iceRelax, 0.20 * iceRelax, kAstDepth[i]);
			h += cellular_crater_layer_ex(RotateLayer(p, i), kAstFreq[i], kAstDens[i],
				d, 0.34, (i == 0) ? 0.12 : 0.0,
				(seed ^ 0xA57Eu) + uint32_t(i) * 997u, rimRough, 0.10, nullptr);
		}
		h = smooth_basin_floor(h, 0.006 * maxHeight, 0.016 * maxHeight);
		return Clamp(h, 0.0, maxHeight);
	}

	const double baseH = ms.heightFrac;
	const bool hasSea = geo.HasLiquidSea();
	const double landGate = hasSea
		? QuinticSmooth(0.0, 0.0075 * maxHeight, baseH)
		: 1.0;

	double h = baseH;
	if (landGate > 1e-5) {
		const double atmosP = geo.GetAtmosPressure();
		const int tempK = geo.GetAvgTempK();
		const double volc = geo.GetVolcanicity();
		const bool isAirless = geo.IsAirless();
		const bool isHotDense = (!hasSea && (geo.HasLava() || atmosP >= 1.2 || tempK > 420 || volc > 0.60));
		const double bomb = geo.GetBombardmentIndex();
		const double planetR = geo.GetPlanetRadius();
		const double rimFreq = Clamp(planetR / 55000.0, 36.0, 220.0);
		const double rimRough = octavenoise(3, 0.50, 2.1, p * rimFreq) - 0.5;
		const double maxCraterFreq = std::max(28.0, planetR / 3800.0);
		const double cordFreq = Clamp(planetR / 160000.0, 6.0, 72.0);
		const double horizonFreq = Clamp(planetR / 22000.0, 20.0, 520.0);
		const double horizonMaxFrac = std::min(1200.0 / planetR, 0.22 * maxHeight);

		if (isAirless) {
			// Regime 1: Airless / Lunar / Mercury — pre-mare cratered highlands flooded by flat Mare + crisp post-mare craters
			const double iceRelax = 1.0 - 0.25 * geo.GetIcyness();
			const vector3d brecciaWarp(
				noise(p * 8.0 + vector3d(2.1, 5.7, 3.3)),
				noise(p * 8.0 + vector3d(7.4, 1.2, 8.9)),
				noise(p * 8.0 + vector3d(4.6, 6.8, 1.5)));
			const double breccia = ((octavenoise(5, 0.50, 2.05, p * 14.0 + brecciaWarp * 0.35) - 0.5) * 0.068) * (1.0 - 0.50 * geo.GetIcyness());
			double hHigh = baseH + breccia * detailMaxH * (1.0 - 0.85 * ms.mareMask);

			if (planetR > 900000.0) {
				const double airlessMassifMask = Clamp(ms.uplift * 1.15, 0.0, 1.0) * (1.0 - ms.mareMask);
				if (airlessMassifMask > 0.04) {
					hHigh += (EvalNaturalTerrainFbm(p, horizonFreq, 4, 0.18) - 0.42) * std::min(750.0 / planetR, 0.18 * maxHeight) * airlessMassifMask;
				}

				static constexpr double kPreDiamM[3] = { 220000.0, 95000.0, 40000.0 };
				static constexpr double kPreMaxFrac[3] = { 0.16, 0.095, 0.055 };
				static constexpr double kPreDens[3] = { 0.72, 0.78, 0.82 };
				for (int i = 0; i < 3; ++i) {
					if (kPreDiamM[i] > 0.35 * planetR)
						continue;
					double atten = 1.0;
					const double freq = PhysicalFreqFromDiameter(planetR, kPreDiamM[i]);
					const double depth = PikeCraterDepthFrac(kPreDiamM[i], planetR, maxHeight, bomb, iceRelax, kPreMaxFrac[i]);
					const double cr = cellular_crater_layer_ex(RotateLayer(p, i), freq, kPreDens[i],
						depth, 0.44, (i == 0) ? 0.24 : 0.0,
						(seed ^ 0xD4AFu) + uint32_t(i) * 997u, rimRough, 0.25, &atten);
					hHigh = hHigh * (0.45 + 0.55 * atten) + cr;
				}
			} else {
				static constexpr double kPreFreq[3] = { 5.5, 12.0, 26.0 };
				static constexpr double kPreMaxFrac[3] = { 0.16, 0.090, 0.052 };
				static constexpr double kPreDens[3] = { 0.72, 0.78, 0.82 };
				for (int i = 0; i < 3; ++i) {
					double atten = 1.0;
					const double cr = cellular_crater_layer_ex(RotateLayer(p, i), kPreFreq[i], kPreDens[i],
						PhysicalCraterDepth(kPreFreq[i], maxHeight * bomb * iceRelax, 0.16 * bomb * iceRelax, kPreMaxFrac[i]),
						0.44, (i == 0) ? 0.24 : 0.0,
						(seed ^ 0xD4AFu) + uint32_t(i) * 997u, rimRough, 0.25, &atten);
					hHigh = hHigh * (0.45 + 0.55 * atten) + cr;
				}
			}

			const bool hasMaria = geo.HasBasalticMaria();
			if (hasMaria) {
				// Hard-capped smooth basaltic Mare flooding
				const double mareLvl = (0.10 + 0.26 * 0.62) * maxHeight;
				const double wrinkle = (octavenoise(3, 0.48, 2.02, p * 16.0) - 0.5) * 0.010 * detailMaxH;
				const double smoothK = (0.022 + 0.018 * geo.GetIcyness()) * maxHeight;
				h = smooth_basin_floor(hHigh, mareLvl + wrinkle, smoothK);
			} else {
				h = hHigh;
			}

			if (planetR > 900000.0) {
				// Post-mare young sharp craters (6 physical diameter bands from orbital to rover scale, center-masked on Maria)
				static constexpr double kPostDiamM[6] = { 65000.0, 24000.0, 9500.0, 4200.0, 2000.0, 1100.0 };
				static constexpr double kPostMaxFrac[6] = { 0.095, 0.068, 0.048, 0.036, 0.026, 0.018 };
				static constexpr double kPostDens[6] = { 0.56, 0.66, 0.76, 0.78, 0.72, 0.66 };
				for (int i = 0; i < 6; ++i) {
					if (kPostDiamM[i] > 0.28 * planetR)
						continue;
					const int layerIdx = (i + 3) & 7;
					CraterMaskCtx maskCtx{ &geo, layerIdx };
					const double freq = PhysicalFreqFromDiameter(planetR, kPostDiamM[i]);
					const double depth = PikeCraterDepthFrac(kPostDiamM[i], planetR, maxHeight, bomb, iceRelax, kPostMaxFrac[i]);
					h += cellular_crater_layer_ex(RotateLayer(p, layerIdx), freq, kPostDens[i],
						depth, 0.48, (i == 0) ? 0.22 : 0.0,
						(seed ^ 0x51A9u) + uint32_t(i) * 997u, rimRough, 0.0, nullptr,
						hasMaria ? AirlessPostMareCenterMask : nullptr, hasMaria ? &maskCtx : nullptr);
				}
			} else {
				// Post-mare young sharp craters (small moons)
				static constexpr double kPostFreq[4] = { 22.0, 48.0, 105.0, 230.0 };
				static constexpr double kPostMaxFrac[4] = { 0.085, 0.060, 0.045, 0.035 };
				static constexpr double kPostDens[4] = { 0.56, 0.68, 0.78, 0.84 };
				for (int i = 0; i < 4; ++i) {
					if (kPostFreq[i] > maxCraterFreq)
						continue;
					const int layerIdx = (i + 3) & 7;
					CraterMaskCtx maskCtx{ &geo, layerIdx };
					h += cellular_crater_layer_ex(RotateLayer(p, layerIdx), kPostFreq[i], kPostDens[i],
						PhysicalCraterDepth(kPostFreq[i], maxHeight * bomb * iceRelax, 0.18 * bomb * iceRelax, kPostMaxFrac[i]),
						0.48, (i == 0) ? 0.22 : 0.0,
						(seed ^ 0x51A9u) + uint32_t(i) * 997u, rimRough, 0.0, nullptr,
						hasMaria ? AirlessPostMareCenterMask : nullptr, hasMaria ? &maskCtx : nullptr);
				}
			}
		} else {
			double detail = 0.0;
			const double erosionDamp = 0.20 + 0.65 * geo.GetFluvialStrength();

			if (!hasSea && !isHotDense) {
				// Regime 2: Mars-like thin atmosphere — flat northern lowlands, rugged southern highlands, physical-scale craters & massifs
				const double alpine = EvalNaturalTerrainFbm(p, cordFreq, 5, erosionDamp);
				const double amp = (0.025 + 0.30 * ms.highlandMask + 0.48 * std::abs(ms.uplift)) * detailMaxH;
				detail += (alpine - 0.38) * amp;

				const double horizonMask = Clamp(
					std::abs(ms.uplift) * 1.15 + ms.hogback * 0.85 + ms.riverFlow * 0.90 + ms.volcanicAlt * 0.65 + QuinticSmooth(0.35, 0.85, ms.highlandMask) * 0.42,
					0.0, 1.0);
				if (horizonMask > 0.02) {
					detail += (EvalNaturalTerrainFbm(p, horizonFreq, 4, erosionDamp * 0.70) - 0.42) * horizonMaxFrac * horizonMask;
				}

				if (planetR > 900000.0) {
					static constexpr double kMarsDiamM[6] = { 140000.0, 50000.0, 18000.0, 6200.0, 2200.0, 780.0 };
					static constexpr double kMarsMaxFrac[6] = { 0.12, 0.080, 0.056, 0.040, 0.028, 0.020 };
					static constexpr double kMarsDens[6] = { 0.56, 0.66, 0.74, 0.76, 0.70, 0.62 };
					for (int i = 0; i < 6; ++i) {
						if (kMarsDiamM[i] > 0.32 * planetR)
							continue;
						const int layerIdx = i & 7;
						CraterMaskCtx maskCtx{ &geo, layerIdx };
						const double freq = PhysicalFreqFromDiameter(planetR, kMarsDiamM[i]);
						const double depth = PikeCraterDepthFrac(kMarsDiamM[i], planetR, maxHeight, bomb, 1.0, kMarsMaxFrac[i]);
						detail += cellular_crater_layer_ex(RotateLayer(p, layerIdx), freq, kMarsDens[i],
							depth, 0.42, (i <= 1) ? 0.18 : 0.0,
							(seed ^ 0x9E37u) + uint32_t(i) * 997u, rimRough, 0.0, nullptr,
							MarsHighlandCenterMask, &maskCtx);
					}
				} else {
					static constexpr double kMarsFreq[5] = { 8.0, 18.0, 40.0, 88.0, 195.0 };
					static constexpr double kMarsMaxFrac[5] = { 0.11, 0.070, 0.050, 0.038, 0.028 };
					static constexpr double kMarsDens[5] = { 0.56, 0.66, 0.74, 0.78, 0.82 };
					for (int i = 0; i < 5; ++i) {
						if (kMarsFreq[i] > maxCraterFreq)
							continue;
						const int layerIdx = i & 7;
						CraterMaskCtx maskCtx{ &geo, layerIdx };
						detail += cellular_crater_layer_ex(RotateLayer(p, layerIdx), kMarsFreq[i], kMarsDens[i],
							PhysicalCraterDepth(kMarsFreq[i], maxHeight * bomb, 0.16 * bomb, kMarsMaxFrac[i]),
							0.42, (i <= 1) ? 0.18 : 0.0,
							(seed ^ 0x9E37u) + uint32_t(i) * 997u, rimRough, 0.0, nullptr,
							MarsHighlandCenterMask, &maskCtx);
					}
				}
			} else if (isHotDense) {
				// Regime 3: Hot dense / Venusian / Volcanic — 80% smooth basaltic plains + discrete fractured tessera ridges
				const double plainMicro = (octavenoise(4, 0.48, 2.05, p * 10.0) - 0.5) * 0.035 * detailMaxH;
				const double tess = EvalNaturalTerrainFbm(p, cordFreq, 5, 0.25);
				const double tessAmp = (0.04 + 0.55 * ms.highlandMask + 0.40 * std::abs(ms.uplift)) * detailMaxH;
				detail += plainMicro + (tess - 0.38) * tessAmp;

				const double horizonMask = Clamp(
					std::abs(ms.uplift) * 1.10 + ms.highlandMask * 0.72 + ms.riverFlow * 0.80 + ms.volcanicAlt * 0.55,
					0.0, 1.0);
				if (horizonMask > 0.02) {
					detail += (EvalNaturalTerrainFbm(p, horizonFreq, 4, 0.25) - 0.42) * horizonMaxFrac * horizonMask;
				}

				if (planetR > 900000.0) {
					static constexpr double kVenDiamM[3] = { 160000.0, 55000.0, 20000.0 };
					static constexpr double kVenMaxFrac[3] = { 0.075, 0.045, 0.028 };
					for (int i = 0; i < 3; ++i) {
						if (kVenDiamM[i] > 0.32 * planetR)
							continue;
						const double freq = PhysicalFreqFromDiameter(planetR, kVenDiamM[i]);
						const double depth = PikeCraterDepthFrac(kVenDiamM[i], planetR, maxHeight, bomb, 1.0, kVenMaxFrac[i]);
						detail += cellular_crater_layer_ex(RotateLayer(p, i), freq, 0.42,
							depth, 0.38, (i == 0) ? 0.14 : 0.0,
							(seed ^ 0x7F4Au) + uint32_t(i) * 997u, rimRough, 0.15, nullptr);
					}
				} else {
					static constexpr double kVenFreq[3] = { 4.2, 9.0, 19.0 };
					static constexpr double kVenMaxFrac[3] = { 0.065, 0.038, 0.022 };
					for (int i = 0; i < 3; ++i) {
						if (kVenFreq[i] > maxCraterFreq)
							continue;
						detail += cellular_crater_layer_ex(RotateLayer(p, i), kVenFreq[i], 0.42,
							PhysicalCraterDepth(kVenFreq[i], maxHeight * bomb, 0.13 * bomb, kVenMaxFrac[i]),
							0.38, (i == 0) ? 0.14 : 0.0,
							(seed ^ 0x7F4Au) + uint32_t(i) * 997u, rimRough, 0.15, nullptr);
					}
				}
			} else {
				// Regime 4: Ocean / Biosphere — flat alluvial plains + narrow sharp orogenic mountain chains
				const double alpine = EvalNaturalTerrainFbm(p, cordFreq, 5, erosionDamp);
				const double amp = (0.025 + 0.62 * std::abs(ms.uplift)) * detailMaxH;
				detail += (alpine - 0.38) * amp;

				const double horizonMask = Clamp(
					std::abs(ms.uplift) * 1.25 + ms.hogback * 0.70 + ms.riverFlow * 0.85,
					0.0, 1.0);
				if (horizonMask > 0.02) {
					detail += (EvalNaturalTerrainFbm(p, horizonFreq, 4, erosionDamp * 0.65) - 0.42) * horizonMaxFrac * horizonMask;
				}

				const double microAmp = bomb * (1.0 - 0.75 * Clamp(ms.riverFlow + ms.talus, 0.0, 1.0));
				const double microW = QuinticSmooth(0.08, 0.25, microAmp);
				if (microW > 1e-4) {
					const double crFreq = (planetR > 900000.0) ? PhysicalFreqFromDiameter(planetR, 45000.0) : 16.0;
					const double crDepth = (planetR > 900000.0)
						? PikeCraterDepthFrac(45000.0, planetR, maxHeight, microAmp, 1.0, 0.032)
						: PhysicalCraterDepth(16.0, maxHeight * microAmp, 0.12 * microAmp, 0.032);
					detail += cellular_crater_layer_ex(p, crFreq, 0.40,
						crDepth * microW, 0.32, 0.10,
						seed ^ 0x31C2u, rimRough, 0.20, nullptr);
				}
			}

			// Stepped canyon walls (multi-octave only, smooth-faded, zero periodic stripes)
			const double rfW = QuinticSmooth(0.05, 0.18, ms.riverFlow);
			if (rfW > 1e-4) {
				const double wallFreq = Clamp(planetR / 50000.0, 32.0, 240.0);
				const double wallN = octavenoise(5, 0.52, 2.1, p * wallFreq);
				const double bench = smooth_terrace(wallN, 0.16, 0.65) - wallN;
				detail += bench * ms.riverFlow * rfW * detailMaxH * 0.085;
			}

			// Discrete sphere-projected volcanic cinder cones (smooth-faded, constant cell density)
			const double volcWeight = Clamp(volc * 0.30 + ms.volcanicAlt * 0.85, 0.0, 1.0);
			const double vw = QuinticSmooth(0.25, 0.55, volcWeight);
			if (vw > 1e-4) {
				const double coneFreq = Clamp(planetR / 70000.0, 28.0, 180.0);
				detail += cellular_cinder_cones(p, coneFreq, 0.32, 0.045 * volcWeight * vw * detailMaxH, seed ^ 0xC1D3u);
			}

			h += detail * landGate;
			if (hasSea && baseH > 0.0) {
				h = std::max(baseH * 0.12, h);
			}
		}
	}

	if (!hasSea) {
		h = smooth_basin_floor(h, 0.008 * maxHeight, 0.018 * maxHeight);
		return Clamp(h, 0.0, maxHeight);
	}

	return Clamp(h, -maxHeight, maxHeight);
}

} // namespace

template <>
const char *TerrainHeightFractal<TerrainHeightGeological>::GetHeightFractalName() const { return "Geological"; }

template <>
TerrainHeightFractal<TerrainHeightGeological>::TerrainHeightFractal(const SystemBody *body) :
	Terrain(body)
{
	m_geology = std::make_shared<PlanetaryGeology>(body, m_maxHeightInMeters);
}

template <>
void TerrainHeightFractal<TerrainHeightGeological>::GetHeights(const vector3d *vP, double *heightsOut, const size_t count) const
{
	for (size_t i = 0; i < count; ++i) {
		const double h = EvaluateGeologicalSignedHeight(*m_geology, vP[i], m_maxHeight, m_seed);
		heightsOut[i] = (h > 0.0) ? h : 0.0;
	}
}

template <>
void TerrainHeightFractal<TerrainHeightGeological>::GetShoreField(const vector3d *vP, double *shoreOut, const size_t count) const
{
	for (size_t i = 0; i < count; ++i) {
		shoreOut[i] = EvaluateGeologicalSignedHeight(*m_geology, vP[i], m_maxHeight, m_seed);
	}
}

template <>
const char *TerrainColorFractal<TerrainColorGeological>::GetColorFractalName() const { return "Geological"; }

template <>
TerrainColorFractal<TerrainColorGeological>::TerrainColorFractal(const SystemBody *body) :
	Terrain(body)
{
	if (!m_geology) {
		m_geology = std::make_shared<PlanetaryGeology>(body, m_maxHeightInMeters);
	}
	if (m_geology->HasLava()) {
		m_surfaceEffects |= Terrain::EFFECT_LAVA;
	} else if (m_geology->HasLiquidSea()) {
		m_surfaceEffects |= Terrain::EFFECT_WATER;
	}
}

template <>
vector3d TerrainColorFractal<TerrainColorGeological>::GetColor(const vector3d &p, double height, const vector3d &norm) const
{
	const PlanetaryGeology &geo = *m_geology;
	const double n = Clamp(m_invMaxHeight * height, 0.0, 1.0);
	const double flatDot = Clamp(p.Dot(norm), 0.0, 1.0);
	const double steepness = Clamp(1.0 - std::pow(flatDot, 16.0), 0.0, 1.0);

	const double regional = octavenoise(6, 0.52, 2.04, p * 3.5);
	const double detail = octavenoise(7, 0.50, 2.12, p * 18.0);

	const double icy = geo.GetIcyness();
	const double life = geo.GetLife();
	const double volc = geo.GetVolcanicity();
	const int tempK = geo.GetAvgTempK();

	const double polarFactor = icy * 0.48 + std::fabs(p.y * p.y * p.y * 0.40);
	const double alpineFactor = n * (0.45 + 0.55 * icy) + polarFactor;
	const double coldBias = Clamp((265.0 - double(tempK)) / 90.0, 0.0, 1.0);
	const double icePresent = QuinticSmooth(0.02, 0.12, icy);
	const double iceMask = icePresent * QuinticSmooth(0.56, 0.84, alpineFactor + coldBias * 0.25 + (regional - 0.5) * 0.08);

	// 1. Liquid Sea / Polar Pack Ice Contract (rawCol.x < 0.15 for liquid, > 0.75 for sea ice)
	if ((m_surfaceEffects & Terrain::EFFECT_WATER) && height <= 0.0) {
		const bool isHydrocarbonSea = (tempK < 150);
		if (!isHydrocarbonSea && iceMask >= 0.85) {
			return vector3d(0.92, 0.95, 0.98);
		}
		const double shelf = Clamp(octavenoise(5, 0.55, 2.0, p * 4.0) - m_sealevel * 0.45, 0.0, 1.0);
		const double t = QuinticSmooth(0.0, 0.55, shelf) * 0.65;
		vector3d col = isHydrocarbonSea
			? interpolate_color(t, vector3d(0.06, 0.04, 0.02), vector3d(0.11, 0.08, 0.04))
			: interpolate_color(t, vector3d(0.0, 0.03, 0.16), vector3d(0.0, 0.44, 0.49));
		if (!isHydrocarbonSea && iceMask > 0.55) {
			col = interpolate_color(QuinticSmooth(0.55, 0.85, iceMask), col, vector3d(0.92, 0.95, 0.98));
		}
		return col;
	}

	const MacroSample ms = geo.SampleMacro(p);
	const double latAbs = std::abs(p.y);
	const double atmosP = geo.GetAtmosPressure();
	const bool hasSea = geo.HasLiquidSea();
	const bool isLavaWorld = (m_surfaceEffects & Terrain::EFFECT_LAVA) != 0;

	// 2. Cohesive, satellite-calibrated planetary palettes (zero random-green blotches on sterile worlds)
	const double seedShift = (double((m_seed >> 8) & 0xFFu) / 255.0 - 0.5) * 0.06;
	const vector3d warmth(seedShift, seedShift * 0.35, -seedShift * 0.5);
	vector3d rockBase(0.35, 0.32, 0.28);
	vector3d cliffCol(0.28, 0.26, 0.25);

	if (!geo.IsAsteroid() && (isLavaWorld || volc > 0.52 || (!hasSea && (atmosP >= 1.2 || tempK > 420)))) {
		// Venusian / Hot Dense / Volcanic: Magellan charcoal-basalt plains vs oxidized bronze/sienna tessera plateaus
		const vector3d basaltPlain = interpolate_color(detail, vector3d(0.16, 0.14, 0.13), vector3d(0.24, 0.19, 0.16)) + warmth * 0.5;
		const vector3d tessPlateau = interpolate_color(regional, vector3d(0.38, 0.26, 0.18), vector3d(0.48, 0.33, 0.22)) + warmth;
		const double tessMask = Clamp(ms.highlandMask * 0.75 + QuinticSmooth(0.28, 0.68, n) * 0.25, 0.0, 1.0);
		rockBase = interpolate_color(tessMask, basaltPlain, tessPlateau);
		cliffCol = vector3d(0.13, 0.12, 0.12);

		if (ms.volcanicAlt > 0.72) {
			const double sulfurW = QuinticSmooth(0.72, 0.94, ms.volcanicAlt);
			const vector3d sulfur = interpolate_color(detail, vector3d(0.68, 0.58, 0.18), vector3d(0.82, 0.72, 0.26));
			rockBase = interpolate_color(sulfurW * 0.72, rockBase, sulfur);
		}
	} else if (icy >= 0.45 && tempK < 245) {
		if (geo.GetSealevel() > 0.15 || volc > 0.15) {
			// Cryo-Ice world (Europa / Enceladus): bright ice plains, pale-blue resurfaced basins, craggy multi-fractal tholin lineae
			const vector3d icePlain = interpolate_color(regional, vector3d(0.76, 0.82, 0.88), vector3d(0.91, 0.94, 0.97));
			const vector3d iceBasin = interpolate_color(detail, vector3d(0.56, 0.68, 0.78), vector3d(0.72, 0.80, 0.88));
			rockBase = interpolate_color(QuinticSmooth(0.10, 0.45, n), iceBasin, icePlain);
			const double linN = ridged_octavenoise(6, 0.50, 2.05, p * 5.5);
			const double lineae = QuinticSmooth(0.72, 0.94, linN);
			const vector3d tholin = interpolate_color(detail, vector3d(0.46, 0.28, 0.18), vector3d(0.62, 0.42, 0.28));
			rockBase = interpolate_color(lineae * 0.72, rockBase, tholin);
			cliffCol = vector3d(0.62, 0.70, 0.78);
		} else {
			// Ancient cratered icy moon (Rhea / Tethys / Dione / Ariel / Titania / Oberon):
			// Neutral silver-grey / frosty white cratered water ice with bright wisps
			const vector3d iceLow = interpolate_color(detail, vector3d(0.58, 0.59, 0.61), vector3d(0.68, 0.69, 0.71));
			const vector3d iceHigh = interpolate_color(regional, vector3d(0.76, 0.77, 0.79), vector3d(0.88, 0.89, 0.91));
			rockBase = interpolate_color(QuinticSmooth(0.15, 0.70, n), iceLow, iceHigh);
			const double wispN = ridged_octavenoise(5, 0.50, 2.05, p * 4.5);
			const double wisps = QuinticSmooth(0.76, 0.95, wispN);
			const vector3d frost = interpolate_color(detail, vector3d(0.90, 0.91, 0.93), vector3d(0.94, 0.95, 0.96));
			rockBase = interpolate_color(wisps * 0.45, rockBase, frost);
			cliffCol = vector3d(0.72, 0.74, 0.77);
		}
	} else if (geo.IsAirless() || geo.IsAsteroid()) {
		if (geo.HasBasalticMaria()) {
			// Airless rocky / cratered world (Moon / Mercury): dark basaltic Maria vs lighter anorthositic highlands
			const vector3d mareCol = interpolate_color(detail, vector3d(0.17, 0.17, 0.18), vector3d(0.23, 0.22, 0.22)) + warmth * 0.25;
			const vector3d highlandCol = interpolate_color(regional, vector3d(0.38, 0.37, 0.36), vector3d(0.48, 0.47, 0.45)) + warmth * 0.4;
			const double highlandMix = Clamp(1.0 - ms.mareMask * 0.85 - (1.0 - QuinticSmooth(0.18, 0.45, n)) * 0.15, 0.0, 1.0);
			rockBase = interpolate_color(highlandMix, mareCol, highlandCol);
			cliffCol = interpolate_color(detail, vector3d(0.24, 0.24, 0.25), vector3d(0.30, 0.30, 0.31));
		} else {
			// Small rocky moon / asteroid (Phoebe / Phobos / Nereid): dusty charcoal-brown regolith & brighter crater ejecta
			const vector3d darkReg = interpolate_color(detail, vector3d(0.19, 0.18, 0.17), vector3d(0.24, 0.23, 0.22)) + warmth * 0.25;
			const vector3d lightReg = interpolate_color(regional, vector3d(0.34, 0.33, 0.31), vector3d(0.44, 0.42, 0.40)) + warmth * 0.35;
			const double highlandMix = QuinticSmooth(0.15, 0.75, n);
			rockBase = interpolate_color(highlandMix, darkReg, lightReg);
			cliffCol = interpolate_color(detail, vector3d(0.23, 0.22, 0.21), vector3d(0.29, 0.28, 0.27));
		}
	} else if (hasSea && life > 0.15 && tempK > 235 && tempK < 345 && atmosP > 0.05) {
		// Living biosphere ocean world: cohesive Earth-like satellite palette
		const double desertBelt = std::exp(-std::pow((latAbs - 0.40) / 0.22, 2.0));
		const double aridity = Clamp((0.26 + 0.56 * desertBelt) * (0.65 + 0.35 * regional) * (1.0 - icy * 0.6) - ms.riverFlow * 0.45, 0.0, 1.0);
		const vector3d beach = interpolate_color(detail, vector3d(0.57, 0.52, 0.41), vector3d(0.65, 0.59, 0.47));
		const vector3d grass = interpolate_color(regional, vector3d(0.18, 0.26, 0.13), vector3d(0.26, 0.32, 0.17));
		const vector3d forest = interpolate_color(detail, vector3d(0.08, 0.15, 0.07), vector3d(0.13, 0.21, 0.10));
		const vector3d desert = interpolate_color(regional, vector3d(0.54, 0.45, 0.33), vector3d(0.64, 0.54, 0.40));
		const vector3d veg = interpolate_color(QuinticSmooth(0.15, 0.65, ms.riverFlow * 1.4 + geo.GetSealevel() * 0.4), grass, forest);
		const vector3d lowland = interpolate_color(QuinticSmooth(0.45, 0.86, aridity), veg, desert);
		const vector3d alpine = interpolate_color(regional, vector3d(0.34, 0.33, 0.31), vector3d(0.48, 0.47, 0.46));

		rockBase = interpolate_color(QuinticSmooth(0.004, 0.028, n), beach, lowland);
		rockBase = interpolate_color(QuinticSmooth(0.30, 0.58, n + ms.uplift * 0.25), rockBase, alpine);
		cliffCol = interpolate_color(detail, vector3d(0.22, 0.21, 0.20), vector3d(0.32, 0.30, 0.28));
	} else if (hasSea) {
		// Sterile / Hot CO2 Ocean world: cohesive dark coastal basalt -> warm terracotta/taupe plains -> weathered slate mountains (ZERO random green)
		const vector3d coastBasalt = interpolate_color(detail, vector3d(0.20, 0.18, 0.17), vector3d(0.25, 0.22, 0.20)) + warmth * 0.5;
		const vector3d taupePlain = interpolate_color(regional, vector3d(0.37, 0.30, 0.24), vector3d(0.45, 0.37, 0.30)) + warmth;
		const vector3d slateMtn = interpolate_color(detail, vector3d(0.28, 0.27, 0.26), vector3d(0.46, 0.44, 0.42)) + warmth * 0.4;

		rockBase = interpolate_color(QuinticSmooth(0.008, 0.08, n), coastBasalt, taupePlain);
		rockBase = interpolate_color(QuinticSmooth(0.26, 0.58, n + ms.uplift * 0.28), rockBase, slateMtn);
		cliffCol = interpolate_color(detail, vector3d(0.20, 0.19, 0.19), vector3d(0.29, 0.27, 0.26));
	} else {
		// Mars-like / Arid world: cohesive dark basaltic lowlands vs iron-oxide ochre/terracotta cratered highlands
		const vector3d basaltLow = interpolate_color(detail, vector3d(0.30, 0.21, 0.17), vector3d(0.38, 0.26, 0.20)) + warmth * 0.8;
		const vector3d ochreHigh = interpolate_color(regional, vector3d(0.49, 0.30, 0.20), vector3d(0.58, 0.37, 0.25)) + warmth;
		const double highMix = Clamp(ms.highlandMask * 0.78 + QuinticSmooth(0.25, 0.65, n) * 0.22, 0.0, 1.0);
		rockBase = interpolate_color(highMix, basaltLow, ochreHigh);
		if (life > 0.01 && tempK < 355 && ms.riverFlow > 0.05) {
			const double matMask = Clamp(ms.riverFlow * 0.65 * Clamp(life * 2.5, 0.2, 0.8), 0.0, 0.26);
			rockBase = interpolate_color(matMask, rockBase, vector3d(0.25, 0.27, 0.18));
		}
		cliffCol = interpolate_color(detail, vector3d(0.21, 0.16, 0.14), vector3d(0.28, 0.21, 0.17));
	}

	// 4. Steep cliff exposure, crater ejecta rays & localized volcanic alteration
	vector3d col = interpolate_color(steepness * 0.82, rockBase, cliffCol);

	if (ms.ejecta > 0.02) {
		const vector3d rayCol = interpolate_color(icy, vector3d(0.72, 0.70, 0.66), vector3d(0.90, 0.94, 0.98));
		col = interpolate_color(ms.ejecta * 0.58, col, rayCol);
	}

	// 5. Polar & alpine snow/ice cap
	if (iceMask > 0.02 && tempK < 330) {
		const double snowAmt = iceMask * (1.0 - steepness * 0.55);
		col = interpolate_color(snowAmt, col, vector3d(0.91, 0.94, 0.97));
	}

	// 6. Craggy multi-fractal Lava Fissures & Caldera Throats (rawAlbedo.r > 0.72, g < 0.06, b < 0.06 contract)
	if (isLavaWorld) {
		const double rift = ridged_octavenoise(6, 0.52, 2.05, p * 9.5);
		const double fissure = QuinticSmooth(0.76, 0.94, rift);
		const double elevGate = QuinticSmooth(0.28, 0.04, n);
		const double volcGate = QuinticSmooth(0.35, 0.75, ms.volcanicAlt);
		const double lavaAmt = Clamp(elevGate * volcGate * fissure, 0.0, 1.0);
		col = interpolate_color(lavaAmt, col, vector3d(0.98, 0.03, 0.0));
	}

	// Guarantee non-zero luminance on dry land
	col.x = Clamp(col.x, 0.055, 1.0);
	col.y = Clamp(col.y, 0.055, 1.0);
	col.z = Clamp(col.z, 0.055, 1.0);
	return col;
}

template <>
TerrainVertexProvenance TerrainColorFractal<TerrainColorGeological>::GetVertexProvenance(const vector3d &p, double height, const vector3d &norm) const
{
	TerrainVertexProvenance out{};
	if (!m_geology || m_geology->IsAsteroid()) {
		out.strataCoordM = float(height * m_planetRadius);
		return out;
	}

	const MacroSample ms = m_geology->SampleMacro(p);
	const double dipSpanM = m_maxHeightInMeters * 1.8;
	const double foldAmpM = m_maxHeightInMeters * 0.65;
	const double dipOffsetM = (p.x * ms.dipEast + p.z * ms.dipNorth + p.y * 0.35 * (ms.dipEast - ms.dipNorth)) * dipSpanM;
	out.strataCoordM = float(height * m_planetRadius + dipOffsetM + ms.uplift * foldAmpM);

	const double slope = 1.0 - Clamp(p.Dot(norm), 0.0, 1.0);
	const double scree = Clamp(ms.talus * 0.85 + QuinticSmooth(0.06, 0.25, slope) * 0.45, 0.0, 1.0);
	out.talusScree = uint8_t(Clamp(scree * 255.0 + 0.5, 0.0, 255.0));
	out.impactEjecta = uint8_t(Clamp(ms.ejecta * 255.0 + 0.5, 0.0, 255.0));
	out.fluvialSilt = uint8_t(Clamp(ms.riverFlow * 2.2 * 255.0 + 0.5, 0.0, 255.0));
	out.volcanicAlt = uint8_t(Clamp(ms.volcanicAlt * 255.0 + 0.5, 0.0, 255.0));
	return out;
}

template <>
bool TerrainColorFractal<TerrainColorGeological>::BuildStratigraphicLutRGBA8(std::vector<uint8_t> &outPixels, int &outW, int &outH, float &outInvPeriodM, float &outStrength) const
{
	if (!m_geology || m_geology->IsAsteroid())
		return false;
	m_geology->BuildStratigraphicColumnRGBA8(outPixels, outW, outH, outInvPeriodM, outStrength);
	return true;
}
