// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Terrain.h"
#include "TerrainNoise.h"

using namespace TerrainNoise;

template <>
const char *TerrainColorFractal<TerrainColorStarWhiteDwarf>::GetColorFractalName() const { return "StarWhiteDwarf"; }

template <>
TerrainColorFractal<TerrainColorStarWhiteDwarf>::TerrainColorFractal(const SystemBody *body) :
	Terrain(body)
{
	const double height = m_maxHeightInMeters * 0.1;
	const double r = std::max(m_planetRadius, 1.0);
	SetFracDef(0, height, r * 0.55, r * 0.55 / 32.0);
	SetFracDef(1, height, r * 0.22, r * 0.22 / 32.0);
	SetFracDef(2, height, r * 0.08, r * 0.08 / 32.0);
	SetFracDef(3, height, r * 0.03, r * 0.03 / 16.0);
}

template <>
vector3d TerrainColorFractal<TerrainColorStarWhiteDwarf>::GetColor(const vector3d &p, double height, const vector3d &norm) const
{
	const vector3d warp(
		noise(p * 3.1),
		noise(p * 3.1 + vector3d(5.2, 1.3, 2.8)),
		noise(p * 3.1 + vector3d(-2.7, 4.9, 6.1)));
	const vector3d pw = p + warp * 0.08;

	const double macro = octavenoise(m_fracdef[0], 0.55, pw);
	const double cells = billow_octavenoise(m_fracdef[1], 0.55, pw) * 0.5;
	const double r1 = ridged_octavenoise(m_fracdef[1], 0.65, pw);
	const double r2 = ridged_octavenoise(m_fracdef[2], 0.65, p);
	const double micro = octavenoise(m_fracdef[3], 0.55, p);

	const double ridges = Clamp(r1 * 0.6 + r2 * 0.4, 0.0, 1.0);
	const double ridgeBoost = ridges * ridges;
	const double t = Clamp(macro * 0.40 + cells * 0.24 + micro * 0.20 + ridgeBoost * 0.16, 0.0, 1.0);

	vector3d col;
	if (t < 0.45) {
		col = interpolate_color(t / 0.45, vector3d(0.22, 0.36, 0.78), vector3d(0.62, 0.78, 0.98));
	} else {
		col = interpolate_color((t - 0.45) / 0.55, vector3d(0.62, 0.78, 0.98), vector3d(0.94, 0.97, 1.0));
	}
	return interpolate_color(ridgeBoost * 0.65, col, vector3d(0.96, 0.99, 1.0));
}
