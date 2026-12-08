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
const char *TerrainColorFractal<TerrainColorTFPoor>::GetColorFractalName() const { return "TFPoor"; }

template <>
TerrainColorFractal<TerrainColorTFPoor>::TerrainColorFractal(const SystemBody *body) :
	Terrain(body)
{
	m_surfaceEffects |= Terrain::EFFECT_WATER;
}

template <>
vector3d TerrainColorFractal<TerrainColorTFPoor>::GetColor(const vector3d &p, double height, const vector3d &norm) const
{
	const double n = Clamp(m_invMaxHeight * height, 0.0, 1.0);
	const double flatDot = Clamp(p.Dot(norm), 0.0, 1.0);
	const double steepness = Clamp(1.0 - pow(flatDot, 6.0), 0.0, 1.0);

	const double regional = octavenoise(5, 0.52, 2.0, p * 4.5);
	const double detail = octavenoise(4, 0.50, 2.2, p * 22.0);
	const double iceField = fabs(m_icyness * p.y) * 0.96 + m_icyness * n * 0.85 + (regional - 0.5) * 0.14;
	const double iceMask = Smoothstep(0.68, 0.98, iceField);

	// Liquid ocean / polar sea ice
	if (height <= 0.0) {
		if (iceMask >= 0.85) {
			return vector3d(0.92, 0.95, 0.98);
		}
		const double shelf = Clamp(octavenoise(6, 0.55, 2.0, p * 4.0) - m_sealevel * 0.45, 0.0, 1.0);
		vector3d col = interpolate_color(Smoothstep(0.0, 0.55, shelf) * 0.65, vector3d(0.0, 0.02, 0.12), vector3d(0.0, 0.44, 0.48));
		if (iceMask > 0.55) {
			col = interpolate_color(Smoothstep(0.55, 0.85, iceMask), col, vector3d(0.92, 0.95, 0.98));
		}
		return col;
	}

	const double h = Clamp(n + (regional - 0.5) * 0.035 + (detail - 0.5) * 0.012, 0.0, 1.0);

	const vector3d shoreSand = interpolate_color(detail, m_darksandColor[0] * 0.85 + vector3d(0.10, 0.08, 0.05), m_sandColor[0] * 0.78);
	const vector3d scrubPlain = interpolate_color(regional, m_darkplantColor[0] * 0.85 + vector3d(0.06, 0.08, 0.04), m_sandColor[1] * 0.75);
	const vector3d lowland = interpolate_color(detail, m_darksandColor[2] * 0.85 + vector3d(0.08, 0.06, 0.04), m_plantColor[0] * 0.75);
	const vector3d midland = interpolate_color(regional, m_darkrockColor[4] * 0.85 + vector3d(0.10, 0.08, 0.06), m_darksandColor[6] * 0.85);
	const vector3d highland = interpolate_color(detail, m_rockColor[2] * 0.85, m_rockColor[6] * 0.85);
	const vector3d alpine = interpolate_color(regional, m_rockColor[6] * 0.80, m_darkrockColor[6] * 0.85 + vector3d(0.12, 0.12, 0.12));
	const vector3d cliffCol = interpolate_color(detail, m_darkrockColor[5] * 0.85 + vector3d(0.06, 0.06, 0.06), m_rockColor[3] * 0.85);

	vector3d col = interpolate_color(Smoothstep(0.002, 0.015, h), shoreSand, scrubPlain);
	col = interpolate_color(Smoothstep(0.015, 0.065, h), col, lowland);
	col = interpolate_color(Smoothstep(0.06, 0.25, h), col, midland);
	col = interpolate_color(Smoothstep(0.24, 0.50, h), col, highland);
	col = interpolate_color(Smoothstep(0.48, 0.82, h), col, alpine);
	col = interpolate_color(steepness * 0.85, col, cliffCol);
	col = interpolate_color(iceMask * (1.0 - steepness * 0.55), col, vector3d(0.95, 0.96, 0.98));

	return col;
}
