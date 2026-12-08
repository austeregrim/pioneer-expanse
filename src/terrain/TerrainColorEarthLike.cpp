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
const char *TerrainColorFractal<TerrainColorEarthLike>::GetColorFractalName() const { return "EarthLike"; }

template <>
TerrainColorFractal<TerrainColorEarthLike>::TerrainColorFractal(const SystemBody *body) :
	Terrain(body)
{
	m_surfaceEffects |= Terrain::EFFECT_WATER;
}

template <>
vector3d TerrainColorFractal<TerrainColorEarthLike>::GetColor(const vector3d &p, double height, const vector3d &norm) const
{
	const double n = Clamp(m_invMaxHeight * height, 0.0, 1.0);
	const double flatDot = Clamp(p.Dot(norm), 0.0, 1.0);
	const double steepness = Clamp(1.0 - pow(flatDot, 8.0), 0.0, 1.0);

	const double regional = octavenoise(5, 0.52, 2.0, p * 4.2);
	const double detail = octavenoise(4, 0.50, 2.2, p * 24.0);
	const double aridity = Clamp((1.0 - p.y * p.y) * (0.65 + 0.35 * regional) * (1.0 - m_icyness * 0.6), 0.0, 1.0);

	const double polarFactor = m_icyness * 0.5 + fabs(p.y * p.y * p.y * 0.38);
	const double alpineFactor = n * m_icyness * 0.85 + polarFactor;
	const double iceMask = Smoothstep(0.58, 0.82, alpineFactor + (regional - 0.5) * 0.10);

	// Liquid ocean / polar sea ice
	if (height <= 0.0) {
		if (iceMask >= 0.85) {
			return vector3d(0.92, 0.95, 0.98);
		}
		const double shelf = Clamp(octavenoise(6, 0.55, 2.0, p * 4.0) - m_sealevel * 0.45, 0.0, 1.0);
		vector3d col = interpolate_color(Smoothstep(0.0, 0.55, shelf) * 0.65, vector3d(0.0, 0.03, 0.16), vector3d(0.0, 0.46, 0.50));
		if (iceMask > 0.55) {
			col = interpolate_color(Smoothstep(0.55, 0.85, iceMask), col, vector3d(0.92, 0.95, 0.98));
		}
		return col;
	}

	const double h = Clamp(n + (regional - 0.5) * 0.035 + (detail - 0.5) * 0.012, 0.0, 1.0);

	const vector3d beachSand = interpolate_color(detail, m_sandColor[0] * 0.85, m_sandColor[1] * 0.85);
	const vector3d grassPlain = interpolate_color(regional, m_plantColor[1] * 0.85, m_plantColor[0] * 0.88);
	const vector3d forestLow = interpolate_color(detail, m_darkplantColor[2] * 0.90 + vector3d(0.04, 0.06, 0.02), m_darkplantColor[0] * 0.95 + vector3d(0.03, 0.05, 0.02));
	const vector3d savanna = interpolate_color(regional, m_sandColor[2] * 0.82, m_darksandColor[1] * 0.88);
	const vector3d lowland = interpolate_color(Smoothstep(0.45, 0.88, aridity), interpolate_color(Smoothstep(0.02, 0.10, h), grassPlain, forestLow), savanna);
	const vector3d foothill = interpolate_color(detail, m_darkrockColor[3] * 0.85 + vector3d(0.08, 0.07, 0.05), m_darkdirtColor[3] * 0.90 + vector3d(0.06, 0.05, 0.04));
	const vector3d highland = interpolate_color(regional, m_rockColor[2] * 0.85, m_rockColor[4] * 0.85);
	const vector3d alpine = interpolate_color(detail, m_darkrockColor[2] * 0.85 + vector3d(0.08, 0.08, 0.08), m_darkrockColor[6] * 0.85 + vector3d(0.10, 0.10, 0.10));
	const vector3d cliffCol = interpolate_color(detail, m_darkrockColor[5] * 0.85 + vector3d(0.05, 0.05, 0.05), m_rockColor[3] * 0.85);

	vector3d col = interpolate_color(Smoothstep(0.002, 0.015, h), beachSand, lowland);
	col = interpolate_color(Smoothstep(0.05, 0.22, h), col, foothill);
	col = interpolate_color(Smoothstep(0.22, 0.48, h), col, highland);
	col = interpolate_color(Smoothstep(0.46, 0.80, h), col, alpine);
	col = interpolate_color(steepness * 0.85, col, cliffCol);
	col = interpolate_color(iceMask * (1.0 - steepness * 0.55), col, vector3d(0.95, 0.96, 0.98));

	return col;
}
