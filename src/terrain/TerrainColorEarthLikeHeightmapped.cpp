// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Terrain.h"
#include "TerrainNoise.h"

using namespace TerrainNoise;

static inline double Smoothstep(double e0, double e1, double x)
{
	const double t = Clamp((x - e0) / (e1 - e0), 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}

template <>
const char *TerrainColorFractal<TerrainColorEarthLikeHeightmapped>::GetColorFractalName() const { return "EarthLikeHeightmapped"; }

template <>
TerrainColorFractal<TerrainColorEarthLikeHeightmapped>::TerrainColorFractal(const SystemBody *body) :
	Terrain(body)
{
	m_surfaceEffects |= Terrain::EFFECT_WATER;
}

template <>
vector3d TerrainColorFractal<TerrainColorEarthLikeHeightmapped>::GetColor(const vector3d &p, double height, const vector3d &norm) const
{
	const double n = Clamp(m_invMaxHeight * height, 0.0, 1.0);
	const double flatDot = Clamp(p.Dot(norm), 0.0, 1.0);
	const double steepness = Clamp(1.0 - pow(flatDot, 8.0), 0.0, 1.0);

	const double regional = octavenoise(5, 0.52, 2.0, p * 4.2);
	const double detail = octavenoise(4, 0.50, 2.2, p * 24.0);
	// Subtropical arid belt peaking around 18-32 deg latitude rather than browning temperate coasts
	const double absLatSin = fabs(p.y);
	const double desertBelt = exp(-pow((absLatSin - 0.40) / 0.22, 2.0));
	const double aridity = Clamp((0.28 + 0.58 * desertBelt) * (0.65 + 0.35 * regional) * (1.0 - m_icyness * 0.6), 0.0, 1.0);

	// Liquid ocean
	if (height <= 0.0) {
		const double shelf = Clamp(octavenoise(6, 0.55, 2.0, p * 4.0) - m_sealevel * 0.45, 0.0, 1.0);
		return interpolate_color(Smoothstep(0.0, 0.55, shelf) * 0.65, vector3d(0.0, 0.03, 0.16), vector3d(0.0, 0.46, 0.50));
	}

	const double heightMeters = height * m_planetRadius;
	const double h = Clamp(n + (regional - 0.5) * 0.030 + (detail - 0.5) * 0.012, 0.0, 1.0);

	// Differentiate Earth (sealevel ~0.70) from terraformed Mars (sealevel ~0.10) with satellite-calibrated pigments
	const double marsT = Clamp((0.35 - m_sealevel) / 0.25, 0.0, 1.0);

	const vector3d beachSand = interpolate_color(marsT,
		interpolate_color(detail, vector3d(0.57, 0.52, 0.41), vector3d(0.65, 0.59, 0.47)),
		vector3d(0.50, 0.34, 0.22));
	const vector3d grassPlain = interpolate_color(marsT,
		interpolate_color(regional, vector3d(0.18, 0.26, 0.13), vector3d(0.26, 0.32, 0.17)),
		vector3d(0.24, 0.26, 0.16));
	const vector3d forestLow = interpolate_color(marsT,
		interpolate_color(detail, vector3d(0.08, 0.15, 0.07), vector3d(0.13, 0.21, 0.10)),
		vector3d(0.16, 0.21, 0.12));
	const vector3d desert = interpolate_color(marsT,
		interpolate_color(regional, vector3d(0.55, 0.46, 0.34), vector3d(0.66, 0.56, 0.42)),
		vector3d(0.58, 0.34, 0.20));
	const vector3d lowland = interpolate_color(Smoothstep(0.45, 0.88, aridity), interpolate_color(Smoothstep(0.02, 0.10, h), grassPlain, forestLow), desert);
	const vector3d foothill = interpolate_color(marsT,
		interpolate_color(detail, vector3d(0.28, 0.25, 0.19), vector3d(0.36, 0.31, 0.24)),
		vector3d(0.50, 0.28, 0.17));
	const vector3d highland = interpolate_color(marsT,
		interpolate_color(regional, vector3d(0.38, 0.35, 0.31), vector3d(0.47, 0.44, 0.40)),
		vector3d(0.56, 0.31, 0.18));
	const vector3d alpine = interpolate_color(marsT,
		interpolate_color(detail, vector3d(0.47, 0.46, 0.45), vector3d(0.57, 0.57, 0.58)),
		vector3d(0.46, 0.32, 0.24));
	const vector3d cliffCol = interpolate_color(marsT,
		interpolate_color(detail, vector3d(0.22, 0.21, 0.20), vector3d(0.32, 0.30, 0.28)),
		vector3d(0.34, 0.19, 0.13));

	vector3d col = interpolate_color(Smoothstep(2.0, 18.0, heightMeters), beachSand, lowland);
	col = interpolate_color(Smoothstep(0.05, 0.22, h), col, foothill);
	col = interpolate_color(Smoothstep(0.22, 0.48, h), col, highland);
	col = interpolate_color(Smoothstep(0.46, 0.80, h), col, alpine);
	col = interpolate_color(steepness * 0.85, col, cliffCol);

	const double polarFactor = m_icyness * 0.5 + fabs(p.y * p.y * p.y * 0.38);
	const double alpineFactor = n * m_icyness * 0.85 + polarFactor;
	const double iceMask = Smoothstep(0.58, 0.82, alpineFactor + (regional - 0.5) * 0.10);
	col = interpolate_color(iceMask * (1.0 - steepness * 0.55), col, vector3d(0.88, 0.90, 0.93));

	return col;
}
