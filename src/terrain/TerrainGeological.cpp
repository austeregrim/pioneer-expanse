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

// Fast Jordan/Swiss analytical derivative FBM in [0..1]
inline double EvalErosionFbm(const vector3d &p, double freq, int octaves, double erosionDamp)
{
	double sum = 0.0;
	double amp = 0.5;
	double norm = 0.0;
	double f = freq;
	vector3d gradSum(0.0);

	for (int i = 0; i < octaves; ++i) {
		vector3d grad(0.0);
		const double n = noise_with_deriv(p * f, grad);
		const double ridge = 1.0 - std::abs(n);
		const double shaped = ridge * ridge;
		gradSum += grad * amp;
		const double damp = 1.0 / (1.0 + erosionDamp * gradSum.LengthSqr());
		sum += amp * shaped * damp;
		norm += amp;
		amp *= 0.52;
		f *= 2.06;
	}
	return (norm > 1e-9) ? Clamp(sum / norm, 0.0, 1.0) : 0.5;
}

// Asymmetric cuesta / hogback wave in [0..1] (gentle dip slope, steep scarp face)
inline double EvalCuestaWave(double phase)
{
	const double f = phase - std::floor(phase);
	if (f < 0.78) {
		const double t = f / 0.78;
		return t * t * (3.0 - 2.0 * t);
	}
	const double t = (1.0 - f) / 0.22;
	return t * t * (3.0 - 2.0 * t);
}

// Evaluate signed height fraction in planet-radius units (GetHeights clamps >= 0; GetShoreField keeps < 0)
double EvaluateGeologicalSignedHeight(const PlanetaryGeology &geo, const vector3d &p, double maxHeight, uint32_t seed, MacroSample *outMacro = nullptr)
{
	if (geo.IsAsteroid()) {
		const double triax = 0.14 * (p.x * p.x - 0.5 * p.y * p.y - 0.5 * p.z * p.z)
			+ 0.08 * std::sin(p.x * 3.1 + p.z * 2.4);
		const double ridge = EvalErosionFbm(p, 2.2, 4, 0.15);
		const double craters = multi_scale_craters(p, 3.2, 4, 0.16, 0.65, 0.15, seed ^ 0xA57Eu);
		const double h = (0.28 + triax + ridge * 0.42 + craters) * maxHeight;
		return Clamp(h, 0.0, maxHeight);
	}

	const MacroSample ms = geo.SampleMacro(p);
	if (outMacro)
		*outMacro = ms;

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
		const bool isAirless = (atmosP < 0.03 && !hasSea);
		const bool isHotDense = (!hasSea && (atmosP >= 1.2 || tempK > 420 || volc > 0.60));
		const double rimRough = octavenoise(3, 0.50, 2.1, p * 68.0) - 0.5;
		const double bomb = geo.GetBombardmentIndex();

		if (isAirless) {
			// Regime 1: Airless / Lunar / Mercury — pre-mare cratered highlands flooded by flat Mare + crisp post-mare craters
			const double breccia = (octavenoise(5, 0.50, 2.05, p * 14.0) - 0.5) * 0.060
				+ (ridged_octavenoise(4, 0.50, 2.08, p * 26.0) - 0.35) * 0.042;
			double hHigh = baseH + breccia * maxHeight * (1.0 - 0.85 * ms.mareMask);

			static constexpr double kPreFreq[3] = { 5.5, 12.0, 26.0 };
			static constexpr double kPreDepth[3] = { 0.14, 0.072, 0.038 };
			static constexpr double kPreDens[3] = { 0.72, 0.78, 0.82 };
			for (int i = 0; i < 3; ++i) {
				const vector3d offP(p.x + 0.17 * i, p.y - 0.23 * i, p.z + 0.31 * i);
				double atten = 1.0;
				const double cr = cellular_crater_layer_ex(offP, kPreFreq[i], kPreDens[i],
					kPreDepth[i] * maxHeight * bomb, 0.28, (i == 0) ? 0.24 : 0.0,
					(seed ^ 0xD4AFu) + uint32_t(i) * 997u, rimRough, 0.25, &atten);
				hHigh = hHigh * (0.45 + 0.55 * atten) + cr;
			}

			// Hard-capped smooth basaltic Mare flooding
			const double mareLvl = (0.10 + 0.26 * 0.62) * maxHeight;
			const double wrinkle = (ridged_octavenoise(3, 0.50, 2.05, p * 18.0) - 0.35) * 0.012 * maxHeight;
			const double smoothK = (0.022 + 0.018 * geo.GetIcyness()) * maxHeight;
			h = smooth_basin_floor(hHigh, mareLvl + wrinkle, smoothK);
			const double mareFlood = QuinticSmooth(mareLvl + 0.055 * maxHeight, mareLvl - 0.01 * maxHeight, hHigh);

			// Post-mare young sharp craters (sparse on Mare, dense on Highlands)
			static constexpr double kPostFreq[4] = { 22.0, 48.0, 105.0, 230.0 };
			static constexpr double kPostDepth[4] = { 0.058, 0.030, 0.015, 0.0075 };
			static constexpr double kPostDens[4] = { 0.42, 0.58, 0.72, 0.80 };
			const double postGate = 1.0 - 0.76 * mareFlood;
			for (int i = 0; i < 4; ++i) {
				const vector3d offP(p.x - 0.13 * i, p.y + 0.29 * i, p.z - 0.19 * i);
				double atten = 1.0;
				const double cr = cellular_crater_layer_ex(offP, kPostFreq[i], kPostDens[i] * postGate,
					kPostDepth[i] * maxHeight * bomb, 0.30, (i == 0) ? 0.22 : 0.0,
					(seed ^ 0x51A9u) + uint32_t(i) * 997u, rimRough, 0.0, &atten);
				h = h * (0.65 + 0.35 * atten) + cr;
			}
		} else {
			double detail = 0.0;
			const double erosionDamp = 0.20 + 0.65 * geo.GetFluvialStrength();

			if (!hasSea && !isHotDense) {
				// Regime 2: Mars-like thin atmosphere — flat northern lowlands, rugged southern highlands, 5 crater layers
				const double alpine = EvalErosionFbm(p, 11.0, 8, erosionDamp);
				const double amp = (0.035 + 0.28 * ms.highlandMask + 0.42 * std::abs(ms.uplift)) * maxHeight;
				detail += (alpine - 0.32) * amp;

				static constexpr double kMarsFreq[5] = { 8.0, 18.0, 40.0, 88.0, 195.0 };
				static constexpr double kMarsDepth[5] = { 0.095, 0.050, 0.026, 0.013, 0.0065 };
				static constexpr double kMarsDens[5] = { 0.52, 0.62, 0.70, 0.76, 0.80 };
				const double densMod = 0.18 + 0.82 * ms.highlandMask;
				for (int i = 0; i < 5; ++i) {
					const vector3d offP(p.x + 0.21 * i, p.y + 0.11 * i, p.z - 0.17 * i);
					detail += cellular_crater_layer_ex(offP, kMarsFreq[i], kMarsDens[i] * densMod,
						kMarsDepth[i] * maxHeight * bomb, 0.26, (i <= 1) ? 0.18 : 0.0,
						(seed ^ 0x9E37u) + uint32_t(i) * 997u, rimRough, 0.0, nullptr);
				}
			} else if (isHotDense) {
				// Regime 3: Hot dense / Venusian / Volcanic — 80% smooth basaltic plains + discrete fractured tessera ridges
				const double plainMicro = (octavenoise(4, 0.48, 2.05, p * 10.0) - 0.5) * 0.035 * maxHeight;
				const double tess = EvalErosionFbm(p, 9.5, 8, 0.25);
				const double tessAmp = (0.04 + 0.55 * ms.highlandMask + 0.40 * std::abs(ms.uplift)) * maxHeight;
				detail += plainMicro + (tess - 0.32) * tessAmp;

				static constexpr double kVenFreq[3] = { 4.2, 9.0, 19.0 };
				static constexpr double kVenDepth[3] = { 0.060, 0.030, 0.015 };
				for (int i = 0; i < 3; ++i) {
					const vector3d offP(p.x + 0.19 * i, p.y - 0.15 * i, p.z + 0.23 * i);
					detail += cellular_crater_layer_ex(offP, kVenFreq[i], 0.42,
						kVenDepth[i] * maxHeight * bomb, 0.24, (i == 0) ? 0.14 : 0.0,
						(seed ^ 0x7F4Au) + uint32_t(i) * 997u, rimRough, 0.15, nullptr);
				}
			} else {
				// Regime 4: Ocean / Biosphere — flat alluvial plains + narrow sharp orogenic mountain chains
				const double alpine = EvalErosionFbm(p, 10.5, 9, erosionDamp);
				const double amp = (0.025 + 0.62 * std::abs(ms.uplift)) * maxHeight;
				detail += (alpine - 0.32) * amp;

				const double microAmp = bomb * (1.0 - 0.75 * Clamp(ms.riverFlow + ms.talus, 0.0, 1.0));
				if (microAmp > 0.08) {
					detail += cellular_crater_layer_ex(p, 16.0, 0.42 * microAmp,
						0.032 * microAmp * maxHeight, 0.22, 0.10,
						seed ^ 0x31C2u, rimRough, 0.20, nullptr);
				}
			}

			// Stepped canyon walls & cuesta hogbacks (multi-octave only, zero single-octave contours)
			if (ms.riverFlow > 0.05) {
				const double wallN = octavenoise(5, 0.52, 2.1, p * 65.0);
				const double bench = smooth_terrace(wallN, 0.16, 0.65) - wallN;
				detail += bench * ms.riverFlow * maxHeight * 0.085;
			}
			if (ms.hogback > 0.05) {
				vector3d east, north;
				PlanetaryGeology::GetTangentBasis(p, east, north);
				const vector3d dipDir = east * ms.dipEast + north * ms.dipNorth;
				const double dipFreq = std::max(60.0, geo.GetPlanetRadius() / 750.0);
				const double phase = p.Dot(dipDir) * dipFreq + octavenoise(3, 0.5, 2.0, p * 22.0) * 0.45;
				const double cuesta = EvalCuestaWave(phase);
				detail += (cuesta - 0.35) * ms.hogback * maxHeight * 0.075;
			}

			// Discrete sphere-projected volcanic cinder cones (replaces macaroni noise)
			const double volcWeight = Clamp(volc * 0.30 + ms.volcanicAlt * 0.85, 0.0, 1.0);
			if (volcWeight > 0.25) {
				detail += cellular_cinder_cones(p, 48.0, 0.35 * volcWeight, 0.045 * volcWeight * maxHeight, seed ^ 0xC1D3u);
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
	const double iceMask = QuinticSmooth(0.56, 0.84, alpineFactor + coldBias * 0.25 + (regional - 0.5) * 0.08);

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

	if (isLavaWorld || volc > 0.52 || (!hasSea && (atmosP >= 1.2 || tempK > 420))) {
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
		// Cryo-Ice world (Europa / Enceladus): bright ice plains, pale-blue resurfaced basins, craggy multi-fractal tholin lineae
		const vector3d icePlain = interpolate_color(regional, vector3d(0.76, 0.82, 0.88), vector3d(0.91, 0.94, 0.97));
		const vector3d iceBasin = interpolate_color(detail, vector3d(0.56, 0.68, 0.78), vector3d(0.72, 0.80, 0.88));
		rockBase = interpolate_color(QuinticSmooth(0.10, 0.45, n), iceBasin, icePlain);
		const double linN = ridged_octavenoise(6, 0.50, 2.05, p * 5.5);
		const double lineae = QuinticSmooth(0.72, 0.94, linN);
		const vector3d tholin = interpolate_color(detail, vector3d(0.46, 0.28, 0.18), vector3d(0.62, 0.42, 0.28));
		rockBase = interpolate_color(lineae * 0.72, rockBase, tholin);
		cliffCol = vector3d(0.62, 0.70, 0.78);
	} else if (atmosP < 0.03 && !hasSea) {
		// Airless rocky / cratered world (Moon / Mercury): dark basaltic Maria vs lighter anorthositic highlands
		const vector3d mareCol = interpolate_color(detail, vector3d(0.17, 0.17, 0.18), vector3d(0.23, 0.22, 0.22)) + warmth * 0.25;
		const vector3d highlandCol = interpolate_color(regional, vector3d(0.38, 0.37, 0.36), vector3d(0.48, 0.47, 0.45)) + warmth * 0.4;
		const double highlandMix = Clamp(1.0 - ms.mareMask * 0.85 - (1.0 - QuinticSmooth(0.18, 0.45, n)) * 0.15, 0.0, 1.0);
		rockBase = interpolate_color(highlandMix, mareCol, highlandCol);
		cliffCol = interpolate_color(detail, vector3d(0.24, 0.24, 0.25), vector3d(0.30, 0.30, 0.31));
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
