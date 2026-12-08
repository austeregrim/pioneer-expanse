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
const char *TerrainColorFractal<TerrainColorMethane>::GetColorFractalName() const { return "Methane"; }

template <>
TerrainColorFractal<TerrainColorMethane>::TerrainColorFractal(const SystemBody *body) :
	Terrain(body)
{
}

template <>
vector3d TerrainColorFractal<TerrainColorMethane>::GetColor(const vector3d &p, double height, const vector3d &norm) const
{
	if (height <= 0.0)
		return vector3d(0.28, 0.04, 0.02);

	const double n = Clamp(m_invMaxHeight * height, 0.0, 1.0);
	const double detail = octavenoise(4, 0.5, 2.1, p * 12.0);
	const double h = Clamp(n + (detail - 0.5) * 0.03, 0.0, 1.0);

	vector3d col = interpolate_color(Smoothstep(0.0, 0.08, h), vector3d(0.30, 0.12, 0.03), vector3d(0.48, 0.24, 0.04));
	col = interpolate_color(Smoothstep(0.08, 0.85, h), col, vector3d(0.62, 0.34, 0.08));
	return col;
}
