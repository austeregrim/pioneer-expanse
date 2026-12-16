// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "PlanetaryGeology.h"

#include "MathUtil.h"
#include "Random.h"
#include "Terrain.h"
#include "TerrainFeature.h"
#include "TerrainNoise.h"
#include "galaxy/SystemBody.h"
#include "perlin.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr double kPi = 3.14159265358979323846;

inline double QuinticSmoothstep(double edge0, double edge1, double x)
{
	const double denom = edge1 - edge0;
	if (std::abs(denom) < 1e-12)
		return (x >= edge1) ? 1.0 : 0.0;
	const double t = Clamp((x - edge0) / denom, 0.0, 1.0);
	return t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
}

inline double SmoothWarpedRidgeFbm(const vector3d &p, int octaves, double persistence, double lacunarity)
{
	const vector3d warp(
		TerrainNoise::octavenoise(2, 0.5, 2.0, p * 0.45 + vector3d(3.7, 9.1, 2.3)) - 0.5,
		TerrainNoise::octavenoise(2, 0.5, 2.0, p * 0.45 + vector3d(8.3, 1.9, 6.7)) - 0.5,
		TerrainNoise::octavenoise(2, 0.5, 2.0, p * 0.45 + vector3d(5.1, 4.3, 7.9)) - 0.5);
	vector3d q = p + warp * 0.14;
	double sum = 0.0;
	double amp = persistence;
	double norm = 0.0;
	constexpr double kPeak = 1.0 - 0.244948974278; // 1.0 - sqrt(0.06)
	for (int i = 0; i < octaves; ++i) {
		const double n = noise(q);
		const double r = Clamp((1.0 - std::sqrt(n * n + 0.06)) / kPeak, 0.0, 1.0);
		sum += amp * (r * r);
		norm += amp;
		amp *= persistence;
		q = vector3d(
			 0.80 * q.x - 0.48 * q.y + 0.36 * q.z,
			 0.60 * q.x + 0.64 * q.y - 0.48 * q.z,
			 0.00 * q.x + 0.60 * q.y + 0.80 * q.z) * lacunarity;
	}
	return (norm > 1e-9) ? Clamp(sum / norm, 0.0, 1.0) : 0.5;
}

inline int DirToPrimaryFace(const vector3d &d, double &outU, double &outV)
{
	const double ax = std::abs(d.x);
	const double ay = std::abs(d.y);
	const double az = std::abs(d.z);

	if (ax >= ay && ax >= az) {
		if (d.x >= 0.0) {
			outU = -d.z / ax;
			outV = d.y / ax;
			return 0;
		}
		outU = d.z / ax;
		outV = d.y / ax;
		return 1;
	}
	if (ay >= ax && ay >= az) {
		if (d.y >= 0.0) {
			outU = d.x / ay;
			outV = -d.z / ay;
			return 2;
		}
		outU = d.x / ay;
		outV = d.z / ay;
		return 3;
	}
	if (d.z >= 0.0) {
		outU = d.x / az;
		outV = d.y / az;
		return 4;
	}
	outU = -d.x / az;
	outV = d.y / az;
	return 5;
}

inline bool ProjectToFace(int face, const vector3d &d, double &outU, double &outV)
{
	switch (face) {
	case 0:
		if (d.x <= 1e-6) return false;
		outU = -d.z / d.x;
		outV = d.y / d.x;
		return true;
	case 1:
		if (d.x >= -1e-6) return false;
		outU = d.z / (-d.x);
		outV = d.y / (-d.x);
		return true;
	case 2:
		if (d.y <= 1e-6) return false;
		outU = d.x / d.y;
		outV = -d.z / d.y;
		return true;
	case 3:
		if (d.y >= -1e-6) return false;
		outU = d.x / (-d.y);
		outV = d.z / (-d.y);
		return true;
	case 4:
		if (d.z <= 1e-6) return false;
		outU = d.x / d.z;
		outV = d.y / d.z;
		return true;
	default:
		if (d.z >= -1e-6) return false;
		outU = -d.x / (-d.z);
		outV = d.y / (-d.z);
		return true;
	}
}

inline uint32_t MixHash(uint32_t a, uint32_t b)
{
	uint32_t h = a ^ (b * 0x9E3779B9u + 0x7F4A7C15u);
	h ^= h >> 16;
	h *= 0x85EBCA6Bu;
	h ^= h >> 13;
	h *= 0xC2B2AE35u;
	return h ^ (h >> 16);
}

inline vector3d RandomUnitVec(Random &rng)
{
	const double z = rng.Double(-1.0, 1.0);
	const double phi = rng.Double(0.0, 2.0 * kPi);
	const double r = std::sqrt(std::max(0.0, 1.0 - z * z));
	return vector3d(r * std::cos(phi), z, r * std::sin(phi)).Normalized();
}

} // namespace

void PlanetaryGeology::GetTangentBasis(const vector3d &unitDir, vector3d &outEast, vector3d &outNorth)
{
	const double hLen = std::hypot(unitDir.x, unitDir.z);
	if (hLen > 1e-6) {
		outEast = vector3d(unitDir.z / hLen, 0.0, -unitDir.x / hLen);
	} else {
		outEast = vector3d(1.0, 0.0, 0.0);
	}
	outNorth = unitDir.Cross(outEast).Normalized();
}

PlanetaryGeology::PlanetaryGeology(const SystemBody *body, double maxHeightInMeters)
{
	if (!body)
		return;

	m_seed = body->GetSeed();
	m_planetRadiusM = std::max(body->GetRadius(), 100.0);
	m_maxHeightM = std::max(maxHeightInMeters, 100.0);
	m_maxHeightFrac = m_maxHeightM / m_planetRadiusM;
	m_gravityG = std::max(0.005, body->CalcSurfaceGravity() / 9.80665);
	m_atmosPressure = std::max(0.0, body->GetAtmSurfacePressure());
	if (m_atmosPressure <= 0.0 && body->GetVolatileGas() > 0.0) {
		m_atmosPressure = body->GetVolatileGas() * 0.5;
	}
	m_atmosDensity = std::max(0.0, body->GetAtmSurfaceDensity());
	if (m_atmosDensity <= 0.0 && body->GetVolatileGas() > 0.0) {
		m_atmosDensity = body->GetVolatileGas() * 0.6;
	}
	m_sealevel = Clamp(body->GetVolatileLiquid(), 0.0, 1.0);
	m_icyness = Clamp(body->GetVolatileIces(), 0.0, 1.0);
	m_volcanicity = Clamp(body->GetVolcanicity(), 0.0, 1.0);
	m_metallicity = Clamp(body->GetMetallicity(), 0.0, 1.0);
	m_life = Clamp(body->GetLife(), 0.0, 1.0);
	m_avgTempK = body->GetAverageTemp();
	m_isAsteroid = (body->GetType() == SystemBody::TYPE_PLANET_ASTEROID);
	m_hasRings = body->HasRings();

	m_hasLiquidSea = !m_isAsteroid && m_sealevel >= 0.08 &&
		((m_avgTempK >= 245 && m_avgTempK <= 395 && m_atmosPressure > 0.03) ||
		 (m_avgTempK >= 82 && m_avgTempK <= 135 && m_atmosPressure > 0.15));

	m_hasLava = !m_isAsteroid && !m_hasLiquidSea &&
		(m_volcanicity > 0.68 || (m_volcanicity > 0.42 && m_avgTempK > 580));

	m_isAirless = !m_isAsteroid && !m_hasLiquidSea && !m_hasLava &&
		(m_atmosPressure < 0.04 || (m_planetRadiusM < 1200000.0 && m_atmosPressure < 0.08));
	m_hasBasalticMaria = m_isAirless && m_planetRadiusM >= 500000.0 && m_icyness < 0.45;

	m_bombardmentIndex = Clamp(
		1.0 - 0.55 * std::tanh(m_atmosPressure * 1.4) - 0.48 * m_sealevel - 0.32 * m_volcanicity,
		0.08, 1.0);

	if (m_isAsteroid || m_isAirless || (!m_hasLiquidSea && m_avgTempK > 420)) {
		m_fluvialStrength = 0.0;
	} else if (m_hasLiquidSea || m_sealevel > 0.08) {
		m_fluvialStrength = Clamp(0.55 + 0.45 * m_sealevel, 0.45, 1.0);
	} else {
		m_fluvialStrength = Clamp(0.22 + 0.30 * std::tanh(m_atmosPressure * 1.5) + 0.20 * m_icyness, 0.12, 0.65);
	}
}

void PlanetaryGeology::EnsureGenerated() const
{
	std::call_once(m_onceFlag, [this]() {
		GenerateInternal();
	});
}

void PlanetaryGeology::GenerateInternal() const
{
	m_features.clear();
	m_rifts.clear();
	for (auto &b : m_faceFeatureBuckets)
		b.clear();

	Random rng(m_seed ^ 0x47454F4Cu);

	auto pushFeature = [&](const GeologicalFeature &feat) {
		const uint32_t idx = uint32_t(m_features.size());
		m_features.push_back(feat);
		const double margin = 1.0 + feat.angularRadiusRad * 6.5;
		for (int f = 0; f < 6; ++f) {
			double u = 0.0, v = 0.0;
			if (ProjectToFace(f, feat.unitDir, u, v) && std::max(std::abs(u), std::abs(v)) < margin) {
				m_faceFeatureBuckets[f].push_back(idx);
			}
		}
	};

	m_dichotomyAxis = RandomUnitVec(rng);
	const double waX = rng.Double(-20.0, 20.0);
	const double waY = rng.Double(-20.0, 20.0);
	const double waZ = rng.Double(-20.0, 20.0);
	m_warpOffA = vector3d(waX, waY, waZ);
	const double wbX = rng.Double(-20.0, 20.0);
	const double wbY = rng.Double(-20.0, 20.0);
	const double wbZ = rng.Double(-20.0, 20.0);
	m_warpOffB = vector3d(wbX, wbY, wbZ);
	const double wcX = rng.Double(-20.0, 20.0);
	const double wcY = rng.Double(-20.0, 20.0);
	const double wcZ = rng.Double(-20.0, 20.0);
	m_warpOffC = vector3d(wcX, wcY, wcZ);

	if (m_isAsteroid) {
		const int numCraters = rng.Int32(4, 8);
		for (int i = 0; i < numCraters; ++i) {
			GeologicalFeature feat;
			feat.unitDir = RandomUnitVec(rng);
			vector3d e, n;
			GetTangentBasis(feat.unitDir, e, n);
			const double ang = rng.Double(0.0, 2.0 * kPi);
			feat.strikeDir = (e * std::cos(ang) + n * std::sin(ang)).Normalized();
			feat.angularRadiusRad = rng.Double(0.10, 0.28);
			feat.radiusMeters = feat.angularRadiusRad * m_planetRadiusM;
			feat.reliefMeters = feat.radiusMeters * 0.18;
			feat.freshness = float(rng.Double(0.25, 0.95));
			feat.isMajorSignature = (i < 2);
			feat.kind = (i % 2 == 0) ? GeoFeatureKind::IMPACT_CRATER_MAJOR : GeoFeatureKind::IMPACT_CRATER_MINERAL;
			feat.hasPreciousMetals = (m_metallicity > 0.40 && rng.Double() < 0.6);
			feat.hasDiamondDeposit = (rng.Double() < 0.25);
			feat.hasIceMonolith = (m_icyness > 0.45 && rng.Double() < 0.5);
			feat.featureSeed = MixHash(m_seed, uint32_t(i + 1));
			feat.cosOuter = std::cos(std::min(kPi, feat.angularRadiusRad * 2.5));
			const uint32_t idx = uint32_t(m_features.size());
			m_features.push_back(feat);
			for (int f = 0; f < 6; ++f) {
				m_faceFeatureBuckets[f].push_back(idx);
			}
		}
		m_datumHeightM = 0.42 * m_maxHeightM;
		return;
	}

	m_sealevelOffset = m_hasLiquidSea ? (-(m_sealevel - 0.48) * 0.42) : 0.0;
	m_mareLevel = 0.24 + 0.08 * rng.Double();

	// 0. Tectonic Rift Chasmata (Valles Marineris / Beta Regio scale) on dry atmospheric worlds
	if (!m_hasLiquidSea && !m_isAirless) {
		const int numRifts = rng.Int32(2, 3);
		for (int ri = 0; ri < numRifts; ++ri) {
			const vector3d startDir = RandomUnitVec(rng);
			vector3d e, n;
			GetTangentBasis(startDir, e, n);
			const double az = rng.Double(0.0, 2.0 * kPi);
			const vector3d tang = (e * std::cos(az) + n * std::sin(az)).Normalized();
			const double arcLen = rng.Double(0.30, 0.68);
			const vector3d endDir = (startDir * std::cos(arcLen) + tang * std::sin(arcLen)).Normalized();
			const vector3d pNorm = startDir.Cross(endDir).NormalizedSafe();
			if (pNorm.LengthSqr() > 0.5) {
				TectonicRiftArc arc;
				arc.startDir = startDir;
				arc.endDir = endDir;
				arc.planeNorm = pNorm;
				const double physHalfWM = rng.Double(22000.0, 78000.0);
				arc.halfWidthRad = Clamp(physHalfWM / m_planetRadiusM, 0.0025, 0.028);
				arc.depthFrac = rng.Double(0.28, 0.44);
				arc.arcLenRad = arcLen;
				m_rifts.push_back(arc);
			}
		}
	}

	// 1. Volcanic Shield Calderas & Geyser/Fumarole Basins
	const int numVolc = int(std::round(2.0 + 10.0 * m_volcanicity + (m_icyness > 0.45 ? 3.0 : 0.0)));
	for (int vi = 0; vi < numVolc; ++vi) {
		const vector3d vDir = RandomUnitVec(rng);
		const double physRadM = rng.Double(35000.0, 180000.0);
		const double angR = Clamp(physRadM / m_planetRadiusM, 0.006, 0.065);
		const bool isGeyser = (m_icyness > 0.40 && rng.Double() < 0.55) || (vi >= numVolc / 2);

		GeologicalFeature feat;
		feat.kind = isGeyser ? GeoFeatureKind::GEYSER_FUMAROLE_BASIN : GeoFeatureKind::VOLCANIC_SHIELD_CALDERA;
		feat.unitDir = vDir;
		vector3d e, n;
		GetTangentBasis(vDir, e, n);
		feat.strikeDir = e;
		feat.angularRadiusRad = angR;
		feat.radiusMeters = angR * m_planetRadiusM;
		feat.reliefMeters = angR * m_maxHeightM * (isGeyser ? 0.9 : 2.8);
		feat.freshness = float(rng.Double(0.4, 1.0));
		feat.isMajorSignature = true;
		feat.hasActivePlume = (m_volcanicity > 0.18 || m_icyness > 0.45);
		feat.featureSeed = MixHash(m_seed ^ 0x701Cu, uint32_t(vi));
		feat.cosOuter = std::cos(std::min(kPi, angR * 2.0));
		pushFeature(feat);
	}

	// 2. Multi-Age Major & Mineral Impact Craters
	const int numCraters = int(std::round(8.0 + 30.0 * m_bombardmentIndex));
	for (int ci = 0; ci < numCraters; ++ci) {
		const vector3d cDir = RandomUnitVec(rng);
		const bool isAncientBasin = (ci < 3);
		const double physRadM = isAncientBasin
			? rng.Double(140000.0, 420000.0)
			: rng.Double(22000.0, 95000.0);
		const double angR = isAncientBasin
			? Clamp(physRadM / m_planetRadiusM, 0.022, 0.130)
			: Clamp(physRadM / m_planetRadiusM, 0.0035, 0.055);
		const float freshness = isAncientBasin
			? float(rng.Double(0.15, 0.45))
			: float(rng.Double(0.45, 1.0));
		const double depthFrac = angR * (1.8 + 1.5 * freshness) * (1.0 - 0.30 * m_icyness);
		const bool isMajor = isAncientBasin || (angR > 0.042);
		const bool isMineral = (!isMajor && freshness > 0.52 && rng.Double() < (0.35 + 0.45 * m_metallicity));

		GeologicalFeature feat;
		feat.kind = isMineral ? GeoFeatureKind::IMPACT_CRATER_MINERAL : GeoFeatureKind::IMPACT_CRATER_MAJOR;
		feat.unitDir = cDir;
		vector3d e, n;
		GetTangentBasis(cDir, e, n);
		const double sAng = rng.Double(0.0, 2.0 * kPi);
		feat.strikeDir = (e * std::cos(sAng) + n * std::sin(sAng)).Normalized();
		feat.angularRadiusRad = angR;
		feat.radiusMeters = angR * m_planetRadiusM;
		feat.reliefMeters = depthFrac * m_maxHeightM;
		feat.freshness = freshness;
		feat.isMajorSignature = isMajor && (freshness > 0.40);
		feat.hasIceMonolith = (m_icyness > 0.35 && freshness > 0.45 && rng.Double() < 0.65);
		feat.hasDiamondDeposit = (freshness > 0.50 && rng.Double() < (0.28 + 0.35 * m_metallicity));
		feat.hasPreciousMetals = (m_metallicity > 0.30 && rng.Double() < (0.35 + 0.45 * m_metallicity));
		feat.featureSeed = MixHash(m_seed ^ 0xC4A7u, uint32_t(ci));
		feat.cosOuter = std::cos(std::min(kPi, angR * 1.85));
		pushFeature(feat);
	}

	// 3. Sample 384 candidate directions to pick real extreme geography & canyon/hogback landmarks
	vector3d maxDir(0.0, 1.0, 0.0), minDir(0.0, -1.0, 0.0);
	vector3d hogDir(0.0), canDir(0.0), slotDir(0.0);
	double maxElev = -1e9, minElev = 1e9, bestHog = 0.25, bestCan = 0.25, bestSlot = 0.20;
	double hogDipE = 1.0, hogDipN = 0.0;
	bool hasHog = false, hasCan = false, hasSlot = false;

	double hSumNorm = 0.0;
	for (int i = 0; i < 384; ++i) {
		const double t = (double(i) + 0.5) / 384.0;
		const double y = 1.0 - 2.0 * t;
		const double r = std::sqrt(std::max(0.0, 1.0 - y * y));
		const double phi = double(i) * 2.39996322972865332;
		const vector3d dir(r * std::cos(phi), y, r * std::sin(phi));
		const MacroSample ms = EvaluateContinuousMacro(dir);
		const double hNorm = ms.heightFrac / std::max(m_maxHeightFrac, 1e-9);
		hSumNorm += Clamp(hNorm, 0.0, 1.0);

		if (hNorm > maxElev) {
			maxElev = hNorm;
			maxDir = dir;
		}
		if (hNorm < minElev && (!m_hasLiquidSea || hNorm > 0.02)) {
			minElev = hNorm;
			minDir = dir;
		}
		if (ms.hogback > bestHog && (!m_hasLiquidSea || hNorm > 0.02)) {
			bestHog = ms.hogback;
			hogDir = dir;
			hogDipE = ms.dipEast;
			hogDipN = ms.dipNorth;
			hasHog = true;
		}
		if (ms.riverFlow > bestCan && (!m_hasLiquidSea || hNorm > 0.04)) {
			bestCan = ms.riverFlow;
			canDir = dir;
			hasCan = true;
		}
		if (ms.slotCanyon > bestSlot && (!m_hasLiquidSea || hNorm > 0.04)) {
			bestSlot = ms.slotCanyon;
			slotDir = dir;
			hasSlot = true;
		}
	}

	auto addLandmark = [&](const vector3d &dir, GeoFeatureKind kind, double radM, double elevFrac, double dE, double dN, bool major) {
		GeologicalFeature feat;
		feat.kind = kind;
		feat.unitDir = dir.Normalized();
		vector3d e, n;
		GetTangentBasis(feat.unitDir, e, n);
		const vector3d dip(e * dE + n * dN);
		feat.strikeDir = (dip.LengthSqr() > 1e-6) ? feat.unitDir.Cross(dip).Normalized() : e;
		feat.radiusMeters = radM;
		feat.angularRadiusRad = radM / m_planetRadiusM;
		feat.reliefMeters = std::abs(elevFrac) * m_maxHeightM;
		feat.freshness = 0.85f;
		feat.dipAngleRad = 0.78f;
		feat.isMajorSignature = major;
		feat.featureSeed = MixHash(m_seed ^ 0xA1B2u, uint32_t(kind));
		feat.cosOuter = -1.0;
		pushFeature(feat);
	};

	addLandmark(maxDir, GeoFeatureKind::ALPINE_SUMMIT, 4500.0, maxElev, 1.0, 0.0, true);
	addLandmark(minDir, GeoFeatureKind::ABYSSAL_TRENCH, 5500.0, minElev, 1.0, 0.0, true);
	if (hasHog) addLandmark(hogDir, GeoFeatureKind::HOGBACK_ESCARPMENT, 3800.0, 0.4, hogDipE, hogDipN, true);
	if (hasCan) addLandmark(canDir, GeoFeatureKind::ENTRENCHED_CANYON, 6000.0, 0.35, 1.0, 0.0, true);
	else if (!m_rifts.empty()) {
		const vector3d midRift = (m_rifts[0].startDir + m_rifts[0].endDir).NormalizedSafe();
		if (midRift.LengthSqr() > 0.5)
			addLandmark(midRift, GeoFeatureKind::ENTRENCHED_CANYON, 6000.0, 0.35, 1.0, 0.0, true);
	}
	if (hasSlot) addLandmark(slotDir, GeoFeatureKind::SLOT_CANYON_GORGE, 2600.0, 0.3, 1.0, 0.0, false);

	m_datumHeightM = m_hasLiquidSea ? 0.0 : ((hSumNorm / 384.0) * m_maxHeightM);

	if (m_hasRings || maxElev > 0.35) {
		vector3d vDir = maxDir;
		if (m_hasRings) {
			vDir.y = Clamp(vDir.y, -0.55, 0.55);
			vDir.Normalize();
		}
		addLandmark(vDir, GeoFeatureKind::ASTRONOMICAL_VISTA, 2500.0, 0.5, 1.0, 0.0, true);
	}
}

MacroSample PlanetaryGeology::EvaluateContinuousMacro(const vector3d &unitDir) const
{
	MacroSample res{};
	const vector3d p = unitDir;
	double h = 0.0;
	double uplift = 0.0;
	double hogback = 0.0;
	double riverFlow = 0.0;
	double slotCanyon = 0.0;
	double volcAlt = 0.0;
	double mareMask = 0.0;
	double highlandMask = 1.0;
	vector3d dipVec(0.0);

	auto evalRiftChasmata = [&]() {
		for (const TectonicRiftArc &arc : m_rifts) {
			const double sDot = p.Dot(arc.startDir);
			const double eDot = p.Dot(arc.endDir);
			if (sDot < 0.25 && eDot < 0.25)
				continue;
			const double perpDist = std::abs(p.Dot(arc.planeNorm));
			const double riftMeanderFreq = Clamp(m_planetRadiusM / 240000.0, 10.0, 48.0);
			const double riftWidthFreq = Clamp(m_planetRadiusM / 150000.0, 16.0, 72.0);
			const double meander = (TerrainNoise::octavenoise(4, 0.50, 2.05, p * riftMeanderFreq + arc.planeNorm * 2.0) - 0.5) * arc.halfWidthRad * 0.9;
			const double wScale = 0.72 + 0.50 * TerrainNoise::octavenoise(3, 0.50, 2.0, p * riftWidthFreq);
			const double effHalfW = arc.halfWidthRad * wScale;
			if (perpDist > effHalfW * 2.5 + std::abs(meander))
				continue;

			const vector3d proj = (p - arc.planeNorm * p.Dot(arc.planeNorm)).NormalizedSafe();
			const vector3d tangentStart = arc.planeNorm.Cross(arc.startDir).Normalized();
			const double angAlong = std::atan2(proj.Dot(tangentStart), proj.Dot(arc.startDir));
			const double alongGate = QuinticSmoothstep(-0.02, 0.06, angAlong) * (1.0 - QuinticSmoothstep(arc.arcLenRad - 0.06, arc.arcLenRad + 0.02, angAlong));
			if (alongGate <= 1e-4)
				continue;

			const double d = std::abs(p.Dot(arc.planeNorm) + meander) / std::max(effHalfW, 1e-5);
			if (d < 1.35) {
				const double wall = 1.0 - QuinticSmoothstep(0.58, 1.02, d);
				const double scallopFreq = Clamp(m_planetRadiusM / 55000.0, 40.0, 220.0);
				const double scallop = TerrainNoise::ridged_octavenoise(3, 0.50, 2.1, p * scallopFreq) * 0.22;
				const double riftCut = wall * alongGate * (1.0 - scallop * (1.0 - wall));
				h -= riftCut * arc.depthFrac;
				riverFlow = std::max(riverFlow, riftCut * 0.85);
			}
		}
	};

	if (m_isAsteroid) {
		vector3d axE, axN;
		GetTangentBasis(m_dichotomyAxis, axE, axN);
		const double px = p.Dot(m_dichotomyAxis);
		const double py = p.Dot(axE);
		const double pz = p.Dot(axN);
		const double radKm = m_planetRadiusM * 0.001;
		const double irreg = 1.0 - 0.65 * QuinticSmoothstep(35.0, 200.0, radKm);
		const double triax = (0.20 * (px * px - 0.5 * py * py - 0.5 * pz * pz) + 0.07 * (py * py - pz * pz)) * irreg;
		const double lump = (TerrainNoise::octavenoise(3, 0.45, 2.0, p * 1.45 + m_warpOffA * 0.1) - 0.5) * (0.22 + 0.20 * irreg);
		h = 0.42 + triax + lump;
		mareMask = 0.0;
		highlandMask = 1.0;
	} else if (m_isAirless) {
		// Case A: Airless / Trace-Atmosphere Worlds (Moon / Mercury / Pluto / Europa / Rhea)
		const double macro = TerrainNoise::octavenoise(4, 0.45, 2.0, p * 1.9 + m_warpOffA * 0.1);
		if (m_hasBasalticMaria) {
			h = 0.10 + macro * 0.62;
			mareMask = QuinticSmoothstep(m_mareLevel + 0.06, m_mareLevel - 0.02, h);
			highlandMask = 1.0 - mareMask;
		} else {
			const double macroAmp = (m_icyness >= 0.45) ? 0.34 : 0.56;
			h = 0.24 + macro * macroAmp;
			mareMask = 0.0;
			highlandMask = 1.0;
		}
		uplift = Clamp((h - 0.28) * 1.6, -0.3, 0.8);

		// Craggy multi-fractal cryovolcanic chasma rifts only on icy cryo-moons
		if (m_icyness > 0.42) {
			const double regMask = Clamp((TerrainNoise::octavenoise(5, 0.48, 2.0, p * 2.2 + m_warpOffB * 0.1) - 0.55) * 3.4, 0.0, 1.0);
			if (regMask > 0.01) {
				const double rift = SmoothWarpedRidgeFbm(p * 4.2 + m_warpOffB * 0.1, 7, 0.48, 2.05);
				if (rift > 0.78) {
					const double t = (rift - 0.78) / 0.22;
					const double iceW = Clamp((m_icyness - 0.42) / 0.45, 0.0, 1.0);
					h -= 0.10 * iceW * regMask * t * t * (3.0 - 2.0 * t);
				}
			}
		}
	} else if (!m_hasLiquidSea && !m_hasLava && m_atmosPressure < 1.2 && m_avgTempK <= 420 && m_volcanicity <= 0.60) {
		// Case B1: Mars-like Thin Atmosphere (Hemispheric dichotomy + flat lowlands + rift chasmata)
		const double dich = p.Dot(m_dichotomyAxis)
			+ (TerrainNoise::octavenoise(5, 0.50, 2.04, p * 2.2 + m_warpOffA) - 0.5) * 0.52
			+ (TerrainNoise::octavenoise(3, 0.50, 2.1, p * 8.5 - m_warpOffB) - 0.5) * 0.09;
		highlandMask = QuinticSmoothstep(-0.10, 0.10, dich);
		const double basinVar = TerrainNoise::octavenoise(5, 0.48, 2.02, p * 2.6 + m_warpOffB) - 0.5;
		h = 0.14 + highlandMask * 0.34 + basinVar * (0.08 + 0.10 * highlandMask);

		const double ridgeN = SmoothWarpedRidgeFbm(p * 3.8 + m_warpOffC, 6, 0.52, 2.06);
		uplift = Clamp(highlandMask * QuinticSmoothstep(0.42, 0.85, ridgeN), 0.0, 1.0);
		h += uplift * 0.22;

		const double hogProv = TerrainNoise::octavenoise(4, 0.50, 2.05, p * 3.6 + m_warpOffA);
		hogback = QuinticSmoothstep(0.56, 0.82, hogProv) * highlandMask * (1.0 - uplift * 0.5);
		if (hogback > 0.01) {
			dipVec = (p.Cross(m_dichotomyAxis)).NormalizedSafe() * hogback;
		}
		evalRiftChasmata();
	} else if (!m_hasLiquidSea) {
		// Case B2: Hot Dense / Venusian / Volcanic (80% smooth basaltic plains + discrete fractured tessera continents)
		const double plainN = TerrainNoise::octavenoise(4, 0.46, 2.0, p * 2.0 + m_warpOffA) - 0.5;
		h = 0.18 + plainN * 0.08;
		const double tess = QuinticSmoothstep(0.55, 0.72, TerrainNoise::octavenoise(5, 0.50, 2.02, p * 1.85 - m_warpOffB));
		highlandMask = tess;
		const double tessRidge = std::pow(SmoothWarpedRidgeFbm(p * 4.5 + m_warpOffC, 6, 0.52, 2.06), 1.4);
		uplift = Clamp(tess * tessRidge, 0.0, 1.0);
		h += tess * 0.36 + uplift * 0.24;
		evalRiftChasmata();
	} else {
		// Case B3: Ocean / Biosphere Worlds (flat alluvial plains + narrow sharp orogenic chains)
		const vector3d warp(
			TerrainNoise::octavenoise(4, 0.52, 2.1, p * 2.4 + m_warpOffA) - 0.5,
			TerrainNoise::octavenoise(4, 0.52, 2.1, p * 2.4 + m_warpOffB) - 0.5,
			TerrainNoise::octavenoise(4, 0.52, 2.1, p * 2.4 + m_warpOffC) - 0.5);
		const vector3d pw = (p + warp * 0.045).Normalized();

		const double cont = TerrainNoise::octavenoise(9, 0.52, 2.06, pw * 1.65) - 0.5;
		double rawH = cont * 1.12 + m_sealevelOffset;
		const double coastZone = std::exp(-std::abs(rawH) * 7.0);
		if (coastZone > 0.02) {
			rawH += (noise(p * 320.0 + m_warpOffC) * 0.010 + noise(p * 680.0 - m_warpOffA) * 0.005) * coastZone;
		}
		h = (rawH > 0.0) ? (0.92 * rawH + 0.08 * std::pow(rawH, 1.25)) : rawH;

		// Narrow crisp orogenic mountain chains (~15% of land)
		const double mtnReg = TerrainNoise::octavenoise(5, 0.50, 2.05, pw * 2.3 - m_warpOffB);
		const double mtnSpine = SmoothWarpedRidgeFbm(pw * 3.1 + m_warpOffC, 7, 0.53, 2.07);
		const double belt = QuinticSmoothstep(0.56, 0.80, mtnReg) * std::pow(mtnSpine, 1.85);
		const double contGate = QuinticSmoothstep(0.005, 0.055, rawH);
		uplift = Clamp(belt * contGate * 1.45, 0.0, 1.0);
		h += uplift * 0.66;
		highlandMask = Clamp(uplift + QuinticSmoothstep(0.18, 0.45, h) * 0.45, 0.0, 1.0);

		const double hogProv = TerrainNoise::octavenoise(5, 0.50, 2.05, p * 3.6 + m_warpOffA);
		hogback = QuinticSmoothstep(0.54, 0.80, hogProv) * (1.0 - uplift * 0.6) * contGate;
		if (hogback > 0.01) {
			dipVec = (pw - p * pw.Dot(p)).NormalizedSafe() * hogback;
		}

		if (m_fluvialStrength > 0.02) {
			const double plateauMask = QuinticSmoothstep(0.44, 0.72, TerrainNoise::octavenoise(5, 0.50, 2.0, p * 2.5 - m_warpOffC));
			const double canN = SmoothWarpedRidgeFbm(pw * 3.8 + m_warpOffB, 7, 0.55, 2.06);
			const double canyonCut = QuinticSmoothstep(0.68, 0.88, canN) * plateauMask * m_fluvialStrength;
			const double aboveSea = QuinticSmoothstep(0.010, 0.06, h);
			riverFlow = Clamp(canyonCut * aboveSea * 1.35, 0.0, 1.0);
			h -= riverFlow * (0.08 + 0.12 * Clamp(h, 0.0, 0.6));
		}
	}

	// Catalog Large Basins & Volcanic Shields with 4-octave rim perturbation
	double ejecta = 0.0;
	double pu = 0.0, pv = 0.0;
	const int pf = DirToPrimaryFace(p, pu, pv);
	for (uint32_t idx : m_faceFeatureBuckets[pf]) {
		const GeologicalFeature &feat = m_features[idx];
		const double dotP = p.Dot(feat.unitDir);
		if (dotP < feat.cosOuter)
			continue;

		if (feat.kind == GeoFeatureKind::IMPACT_CRATER_MAJOR || feat.kind == GeoFeatureKind::IMPACT_CRATER_MINERAL) {
			const double seaGate = m_hasLiquidSea ? QuinticSmoothstep(-0.12, 0.02, h) : 1.0;
			if (seaGate <= 1e-4)
				continue;
			const double rimFreq = Clamp(m_planetRadiusM / 140000.0, 14.0, 96.0);
			const double rimPerturb = (TerrainNoise::octavenoise(4, 0.52, 2.1, p * rimFreq + feat.unitDir * 3.0) - 0.5) * 0.045;
			const double angR_eff = feat.angularRadiusRad * (1.0 + rimPerturb);
			const double ang = std::acos(Clamp(dotP, -1.0, 1.0));
			const double q = ang / std::max(angR_eff, 1e-5);
			const double weather = 1.0 - 0.55 * m_fluvialStrength * (1.0 - double(feat.freshness));
			const double radM = feat.angularRadiusRad * m_planetRadiusM;
			const double simpleDepthM = 0.22 * radM;
			const double complexDepthM = 0.22 * 7500.0 * std::pow(std::max(radM, 7500.0) / 7500.0, 0.34);
			const double physDepthM = ((radM <= 7500.0) ? simpleDepthM : complexDepthM)
				* (0.65 + 0.55 * double(feat.freshness)) * (1.0 - 0.30 * m_icyness) * weather;
			const double depthFrac = Clamp(physDepthM / std::max(m_maxHeightM, 100.0), 0.04, 0.42);

			if (q < 1.68) {
				const double q2 = q * q;
				double crDh = 0.0;
				if (q < 1.0) {
					const double floorLvl = -0.84 + 0.18 * (1.0 - double(feat.freshness));
					const double wallRaw = -std::pow(std::max(0.0, 1.0 - q2), 1.50);
					const double k = 0.12;
					const double diff = wallRaw - floorLvl;
					const double wallAtRim = 0.5 * (floorLvl + std::sqrt(floorLvl * floorLvl + k * k)) - 0.5 * k;
					const double bowl = ((0.5 * (wallRaw + floorLvl + std::sqrt(diff * diff + k * k)) - 0.5 * k) - wallAtRim) * depthFrac;
					const double tp = Clamp((0.45 - q) / 0.15, 0.0, 1.0);
					const double pFade = tp * tp * (3.0 - 2.0 * tp);
					const double peak = (feat.freshness > 0.45f && q < 0.45)
						? (depthFrac * 0.24 * double(feat.freshness) * std::exp(-q2 * 38.0) * pFade)
						: 0.0;
					crDh += bowl + peak;
				}
				const double rimAmp = depthFrac * 0.46 * (0.38 + 0.62 * double(feat.freshness));
				if (q >= 0.58 && q < 1.0) {
					const double tIn = (q - 0.58) / 0.42;
					crDh += rimAmp * QuinticSmoothstep(0.0, 1.0, tIn);
				} else if (q >= 1.0 && q < 1.68) {
					const double tOut = (1.68 - q) / 0.68;
					const double sOut = tOut * tOut * (3.0 - 2.0 * tOut);
					crDh += rimAmp * (0.60 * std::pow(sOut, 2.0) + 0.40 * sOut * sOut);
				}
				h += crDh * seaGate;
				if ((m_isAirless || m_isAsteroid) && feat.freshness > 0.65f) {
					if (q < 1.0) {
						const double rimGlow = 0.14 + 0.18 * q2;
						ejecta = std::max(ejecta, rimGlow * double(feat.freshness) * seaGate);
					} else if (q < 1.35) {
						const double halo = (1.35 - q) / 0.35;
						const double rockPatch = 0.55 + 0.45 * TerrainNoise::octavenoise(3, 0.5, 2.1, p * 42.0);
						ejecta = std::max(ejecta, 0.32 * double(feat.freshness) * halo * halo * rockPatch * seaGate);
					}
				}
			}
		} else if (feat.kind == GeoFeatureKind::VOLCANIC_SHIELD_CALDERA) {
			const double flankPerturb = (TerrainNoise::octavenoise(4, 0.52, 2.1, p * 24.0 + feat.unitDir * 2.0) - 0.5) * 0.04;
			const double ang = std::acos(Clamp(dotP, -1.0, 1.0));
			const double q = ang / std::max(feat.angularRadiusRad * (1.0 + flankPerturb), 1e-5);
			if (q < 1.65) {
				const double coneH = 0.34 + 0.42 * m_volcanicity;
				const double outerFade = QuinticSmoothstep(1.65, 1.05, q);
				const double shield = coneH * std::exp(-q * q * 1.9) * outerFade;
				const double caldera = (q < 0.22) ? (-coneH * 0.48 * std::cos(q / 0.22 * kPi * 0.5)) : 0.0;
				h += shield + caldera;
				if (q < 1.15) {
					volcAlt = std::max(volcAlt, Clamp((1.15 - q) / 1.15, 0.0, 1.0));
				}
			}
		}
	}

	vector3d east, north;
	GetTangentBasis(p, east, north);

	res.heightFrac = h * m_maxHeightFrac;
	res.riverFlow = Clamp(riverFlow, 0.0, 1.0);
	res.uplift = Clamp(uplift, -1.0, 1.0);
	res.hogback = Clamp(hogback, 0.0, 1.0);
	res.slotCanyon = Clamp(slotCanyon, 0.0, 1.0);
	res.talus = Clamp(std::abs(uplift) * 0.55 + hogback * 0.35, 0.0, 1.0);
	res.ejecta = Clamp(ejecta, 0.0, 1.0);
	res.volcanicAlt = Clamp(volcAlt, 0.0, 1.0);
	res.dipEast = dipVec.Dot(east);
	res.dipNorth = dipVec.Dot(north);
	res.mareMask = mareMask;
	res.highlandMask = highlandMask;
	return res;
}

MacroSample PlanetaryGeology::SampleMacro(const vector3d &unitDir) const
{
	EnsureGenerated();
	return EvaluateContinuousMacro(unitDir);
}

double PlanetaryGeology::SampleMareMaskFast(const vector3d &unitDir) const
{
	EnsureGenerated();
	if (!m_isAirless || !m_hasBasalticMaria)
		return 0.0;
	const double macro = TerrainNoise::octavenoise(4, 0.45, 2.0, unitDir * 1.9 + m_warpOffA * 0.1);
	const double h = 0.10 + macro * 0.62;
	return QuinticSmoothstep(m_mareLevel + 0.06, m_mareLevel - 0.02, h);
}

double PlanetaryGeology::SampleHighlandMaskFast(const vector3d &unitDir) const
{
	EnsureGenerated();
	if (m_isAirless)
		return 1.0 - SampleMareMaskFast(unitDir);
	const double dich = unitDir.Dot(m_dichotomyAxis)
		+ (TerrainNoise::octavenoise(5, 0.50, 2.04, unitDir * 2.2 + m_warpOffA) - 0.5) * 0.52
		+ (TerrainNoise::octavenoise(3, 0.50, 2.1, unitDir * 8.5 - m_warpOffB) - 0.5) * 0.09;
	return QuinticSmoothstep(-0.10, 0.10, dich);
}

void PlanetaryGeology::GetFeaturesNear(const vector3d &unitDir, double maxAngularDistRad, std::vector<const GeologicalFeature *> &out) const
{
	EnsureGenerated();
	out.clear();
	const double cosThresh = std::cos(Clamp(maxAngularDistRad, 0.0, kPi));
	for (const GeologicalFeature &f : m_features) {
		if (f.unitDir.Dot(unitDir) >= cosThresh) {
			out.push_back(&f);
		}
	}
}

void PlanetaryGeology::BuildStratigraphicColumnRGBA8(std::vector<uint8_t> &outPixels, int &outW, int &outH, float &outInvPeriodM, float &outStrength) const
{
	outW = 256;
	outH = 4;
	outPixels.resize(size_t(outW * outH * 4));

	Random rng(m_seed ^ 0x57A7A001u);

	const bool isIcy = (m_icyness > 0.55 && m_avgTempK < 230);
	const bool isVolc = (m_volcanicity > 0.55);
	const bool isAirless = m_isAirless;
	const bool isAridRed = (!isIcy && !isVolc && !m_hasLiquidSea && !m_isAirless) ||
		(!isIcy && m_sealevel < 0.35 && m_metallicity > 0.35 && rng.Double() < 0.45);

	outInvPeriodM = isIcy ? 0.0045f : (isAridRed ? 0.0085f : 0.0060f);
	outStrength = isAirless ? 0.42f : (isAridRed ? 0.92f : 0.75f);

	const int numBeds = rng.Int32(20, 34);
	struct Bed {
		float r, g, b, hard;
	};
	std::vector<Bed> beds(numBeds);
	for (int i = 0; i < numBeds; ++i) {
		Bed b{};
		const double roll = rng.Double();
		if (isAridRed) {
			if (roll < 0.42) {
				b = { float(rng.Double(1.08, 1.30)), float(rng.Double(0.76, 0.94)), float(rng.Double(0.62, 0.78)), float(rng.Double(0.70, 0.98)) };
			} else if (roll < 0.75) {
				b = { float(rng.Double(1.05, 1.24)), float(rng.Double(0.98, 1.15)), float(rng.Double(0.84, 1.02)), float(rng.Double(0.55, 0.85)) };
			} else {
				b = { float(rng.Double(0.68, 0.86)), float(rng.Double(0.58, 0.72)), float(rng.Double(0.56, 0.68)), float(rng.Double(0.12, 0.38)) };
			}
		} else if (isIcy) {
			if (roll < 0.60) {
				b = { float(rng.Double(0.94, 1.16)), float(rng.Double(1.00, 1.20)), float(rng.Double(1.06, 1.26)), float(rng.Double(0.65, 0.95)) };
			} else {
				b = { float(rng.Double(0.78, 0.96)), float(rng.Double(0.74, 0.90)), float(rng.Double(0.72, 0.86)), float(rng.Double(0.20, 0.50)) };
			}
		} else if (isVolc) {
			if (roll < 0.55) {
				b = { float(rng.Double(0.62, 0.84)), float(rng.Double(0.60, 0.82)), float(rng.Double(0.64, 0.86)), float(rng.Double(0.65, 0.95)) };
			} else if (roll < 0.82) {
				b = { float(rng.Double(1.02, 1.22)), float(rng.Double(0.78, 0.96)), float(rng.Double(0.64, 0.80)), float(rng.Double(0.25, 0.55)) };
			} else {
				b = { float(rng.Double(0.96, 1.15)), float(rng.Double(0.92, 1.10)), float(rng.Double(0.84, 1.00)), float(rng.Double(0.45, 0.75)) };
			}
		} else {
			if (roll < 0.45) {
				b = { float(rng.Double(0.76, 0.96)), float(rng.Double(0.80, 0.98)), float(rng.Double(0.84, 1.04)), float(rng.Double(0.65, 0.95)) };
			} else if (roll < 0.80) {
				b = { float(rng.Double(0.96, 1.16)), float(rng.Double(0.94, 1.12)), float(rng.Double(0.88, 1.06)), float(rng.Double(0.45, 0.78)) };
			} else {
				b = { float(rng.Double(0.60, 0.78)), float(rng.Double(0.62, 0.80)), float(rng.Double(0.66, 0.82)), float(rng.Double(0.15, 0.40)) };
			}
		}
		beds[i] = b;
	}

	for (int x = 0; x < outW; ++x) {
		const double pos = (double(x) / double(outW)) * double(numBeds);
		const int b0 = int(std::floor(pos)) % numBeds;
		const int b1 = (b0 + 1) % numBeds;
		const double frac = pos - std::floor(pos);
		const double blend = QuinticSmoothstep(0.78, 1.0, frac);

		const float r = float(beds[b0].r * (1.0 - blend) + beds[b1].r * blend);
		const float g = float(beds[b0].g * (1.0 - blend) + beds[b1].g * blend);
		const float b = float(beds[b0].b * (1.0 - blend) + beds[b1].b * blend);
		const float a = float(beds[b0].hard * (1.0 - blend) + beds[b1].hard * blend);

		const uint8_t cr = uint8_t(Clamp(r * 128.0f + 0.5f, 0.0f, 255.0f));
		const uint8_t cg = uint8_t(Clamp(g * 128.0f + 0.5f, 0.0f, 255.0f));
		const uint8_t cb = uint8_t(Clamp(b * 128.0f + 0.5f, 0.0f, 255.0f));
		const uint8_t ca = uint8_t(Clamp(a * 255.0f + 0.5f, 0.0f, 255.0f));

		for (int y = 0; y < outH; ++y) {
			const size_t idx = size_t(y * outW + x) * 4;
			outPixels[idx + 0] = cr;
			outPixels[idx + 1] = cg;
			outPixels[idx + 2] = cb;
			outPixels[idx + 3] = ca;
		}
	}
}
