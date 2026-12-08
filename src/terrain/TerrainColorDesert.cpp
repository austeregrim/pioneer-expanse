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
const char *TerrainColorFractal<TerrainColorDesert>::GetColorFractalName() const { return "Desert"; }

template <>
TerrainColorFractal<TerrainColorDesert>::TerrainColorFractal(const SystemBody *body) :
	Terrain(body)
{
}

template <>
vector3d TerrainColorFractal<TerrainColorDesert>::GetColor(const vector3d &p, double height, const vector3d &norm) const
{
	const double n = Clamp(m_invMaxHeight * height * 0.5, 0.0, 1.0);
	const double flatDot = Clamp(p.Dot(norm), 0.0, 1.0);
	const double steepness = Clamp(1.0 - pow(flatDot, 6.0), 0.0, 1.0);

	const double regional = octavenoise(6, 0.52, 2.0, p * 4.0);
	const double detail = octavenoise(5, 0.50, 2.2, p * 18.0);
	const double h = Clamp(n + (regional - 0.5) * 0.05 + (detail - 0.5) * 0.015, 0.0, 1.0);

	const vector3d sandTint = m_sandColor[0] * 0.25;
	const vector3d duneBasin = interpolate_color(detail, vector3d(0.68, 0.55, 0.36), vector3d(0.78, 0.66, 0.45)) * 0.78 + sandTint;
	const vector3d desertPlain = interpolate_color(regional, vector3d(0.62, 0.46, 0.28), vector3d(0.74, 0.58, 0.36));
	const vector3d mesaSandstone = interpolate_color(detail, m_dirtColor[0] * 0.85 + vector3d(0.10, 0.06, 0.04), m_rockColor[2] * 0.80);
	const vector3d highBedrock = interpolate_color(regional, m_darkrockColor[4] * 0.80 + vector3d(0.14, 0.11, 0.09), m_rockColor[1] * 0.85);
	const vector3d cliffCol = interpolate_color(detail, m_darkrockColor[1] * 0.80 + vector3d(0.08, 0.06, 0.05), m_rockColor[1] * 0.85);

	vector3d col = interpolate_color(Smoothstep(0.08, 0.24, h), duneBasin, desertPlain);
	col = interpolate_color(Smoothstep(0.22, 0.44, h), col, mesaSandstone);
	col = interpolate_color(Smoothstep(0.42, 0.75, h), col, highBedrock);
	col = interpolate_color(steepness * 0.82, col, cliffCol);

	// Smooth polar frost / ice cap
	const double iceField = fabs(m_icyness * p.y) + m_icyness * n + (regional - 0.5) * 0.12;
	const double iceMask = Smoothstep(0.82, 1.06, iceField);
	col = interpolate_color(iceMask * (1.0 - steepness * 0.55), col, vector3d(0.95, 0.96, 0.98));

	return col;
}
