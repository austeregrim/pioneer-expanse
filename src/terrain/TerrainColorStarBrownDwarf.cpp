// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Terrain.h"
#include "TerrainNoise.h"

using namespace TerrainNoise;

template <>
const char *TerrainColorFractal<TerrainColorStarBrownDwarf>::GetColorFractalName() const { return "StarBrownDwarf"; }

template <>
TerrainColorFractal<TerrainColorStarBrownDwarf>::TerrainColorFractal(const SystemBody *body) :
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
vector3d TerrainColorFractal<TerrainColorStarBrownDwarf>::GetColor(const vector3d &p, double height, const vector3d &norm) const
{
	const vector3d warp(
		noise(p * 3.1),
		noise(p * 3.1 + vector3d(5.2, 1.3, 2.8)),
		noise(p * 3.1 + vector3d(-2.7, 4.9, 6.1)));
	const vector3d pw = p + warp * 0.14;

	const double macro = octavenoise(m_fracdef[0], 0.55, pw);
	const double cells = billow_octavenoise(m_fracdef[1], 0.55, pw) * 0.5;
	const double r1 = ridged_octavenoise(m_fracdef[1], 0.65, pw);
	const double r2 = ridged_octavenoise(m_fracdef[2], 0.65, p);
	const double micro = octavenoise(m_fracdef[3], 0.55, p);

	// Gentle warped latitude cloud banding with glowing ridged thermal fissures
	const double bandSignal = 0.5 + 0.5 * sin(p.y * 14.0 + (macro - 0.5) * 4.5 + (micro - 0.5) * 1.8);
	const double ridges = Clamp(r1 * 0.55 + r2 * 0.45, 0.0, 1.0);
	const double fissures = Clamp(ridges * ridges * (0.45 + 0.55 * (1.0 - bandSignal)), 0.0, 1.0);
	const double t = Clamp(bandSignal * 0.52 + cells * 0.28 + micro * 0.20, 0.0, 1.0);

	const vector3d col = interpolate_color(t, vector3d(0.07, 0.04, 0.05), vector3d(0.26, 0.11, 0.08));
	return interpolate_color(fissures * 0.85, col, vector3d(0.82, 0.28, 0.14));
}
