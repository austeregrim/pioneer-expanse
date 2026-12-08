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
const char *TerrainColorFractal<TerrainColorTFGood>::GetColorFractalName() const { return "TFGood"; }

template <>
TerrainColorFractal<TerrainColorTFGood>::TerrainColorFractal(const SystemBody *body) :
	Terrain(body)
{
	m_surfaceEffects |= Terrain::EFFECT_WATER;
}

template <>
vector3d TerrainColorFractal<TerrainColorTFGood>::GetColor(const vector3d &p, double height, const vector3d &norm) const
{
	const double n = Clamp(m_invMaxHeight * height, 0.0, 1.0);
	const double flatDot = Clamp(p.Dot(norm), 0.0, 1.0);
	const double steepness = Clamp(1.0 - pow(flatDot, 6.0), 0.0, 1.0);

	const double moisture = Clamp(octavenoise(6, 0.52, 2.0, p * 3.6) * (1.0 - 0.35 * p.y * p.y), 0.0, 1.0);
	const double regional = octavenoise(5, 0.50, 2.1, p * 9.5);
	const double detail = octavenoise(4, 0.50, 2.2, p * 28.0);

	const double iceField = fabs(m_icyness * p.y) * 0.92 + m_icyness * n * 0.85 + (regional - 0.5) * 0.14;
	const double iceMask = Smoothstep(0.76, 1.02, iceField);

	// Liquid ocean / polar sea ice
	if (height <= 0.0) {
		if (iceMask >= 0.85) {
			return vector3d(0.92, 0.95, 0.98);
		}
		const double shelf = Clamp(octavenoise(6, 0.55, 2.0, p * 4.2) - m_sealevel * 0.48, 0.0, 1.0);
		vector3d col = interpolate_color(moisture, vector3d(0.0, 0.02, 0.15), vector3d(0.0, 0.04, 0.24));
		col = interpolate_color(Smoothstep(0.0, 0.55, shelf) * 0.65, col, vector3d(0.0, 0.42, 0.48));
		if (iceMask > 0.55) {
			col = interpolate_color(Smoothstep(0.55, 0.85, iceMask), col, vector3d(0.92, 0.95, 0.98));
		}
		return col;
	}

	// Organic biome elevation with multi-scale noise jitter
	const double h = Clamp(n + (regional - 0.5) * 0.045 + (detail - 0.5) * 0.015, 0.0, 1.0);

	const vector3d coastalSand = interpolate_color(detail, m_darksandColor[0] * 0.75 + vector3d(0.14, 0.12, 0.08), m_sandColor[0] * 0.62 + vector3d(0.10, 0.09, 0.07));
	const vector3d aridLowland = interpolate_color(detail, m_dirtColor[1] * 0.85 + vector3d(0.06, 0.04, 0.03), m_darksandColor[2] * 0.75 + vector3d(0.12, 0.09, 0.05));
	const vector3d vegLowland = interpolate_color(detail, m_darkplantColor[0] * 0.85 + vector3d(0.06, 0.09, 0.04), m_plantColor[0] * 0.65 + vector3d(0.06, 0.08, 0.04));
	const vector3d lowland = interpolate_color(Smoothstep(0.28, 0.72, moisture), aridLowland, vegLowland);
	const vector3d midland = interpolate_color(regional, m_darkdirtColor[2] * 0.85 + vector3d(0.14, 0.11, 0.08), m_dirtColor[0] * 0.78 + vector3d(0.08, 0.07, 0.05));
	const vector3d highland = interpolate_color(detail, m_darkrockColor[5] * 0.85 + vector3d(0.12, 0.11, 0.10), m_rockColor[1] * 0.82);
	const vector3d alpine = interpolate_color(regional, m_rockColor[2] * 0.85, m_darkrockColor[6] * 0.75 + m_greyrockColor[1] * 0.25);
	const vector3d cliffCol = interpolate_color(detail, m_darkrockColor[1] * 0.85 + vector3d(0.08, 0.07, 0.07), m_rockColor[5] * 0.80);

	vector3d col = interpolate_color(Smoothstep(0.002, 0.022, h), coastalSand, lowland);
	col = interpolate_color(Smoothstep(0.06, 0.22, h), col, midland);
	col = interpolate_color(Smoothstep(0.20, 0.48, h), col, highland);
	col = interpolate_color(Smoothstep(0.46, 0.80, h), col, alpine);
	col = interpolate_color(steepness * 0.85, col, cliffCol);
	col = interpolate_color(iceMask * (1.0 - steepness * 0.55), col, vector3d(0.95, 0.96, 0.98));

	return col;
}
