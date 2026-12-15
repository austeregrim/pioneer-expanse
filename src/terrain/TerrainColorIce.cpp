// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Terrain.h"
#include "TerrainNoise.h"

using namespace TerrainNoise;

template <>
const char *TerrainColorFractal<TerrainColorIce>::GetColorFractalName() const { return "Ice"; }

template <>
TerrainColorFractal<TerrainColorIce>::TerrainColorFractal(const SystemBody *body) :
	Terrain(body)
{
}

template <>
vector3d TerrainColorFractal<TerrainColorIce>::GetColor(const vector3d &p, double height, const vector3d &norm) const
{
	const double hNorm = Clamp(m_invMaxHeight * height, 0.0, 1.0);
	if (hNorm <= 0.0)
		return vector3d(0.88, 0.92, 0.96);

	const double flatness = Clamp(p.Dot(norm), 0.0, 1.0);
	const double steepness = Clamp(1.0 - pow(flatness, 6.0), 0.0, 1.0);
	const double iceFactor = Clamp(m_icyness, 0.0, 1.0);

	const double regional = octavenoise(5, 0.52, 2.0, p * 3.0);
	const double detail = octavenoise(4, 0.50, 2.1, p * 8.5);

	const vector3d pureIce(0.86, 0.87, 0.90);
	const vector3d frostedIce = interpolate_color(detail, vector3d(0.75, 0.76, 0.79), vector3d(0.89, 0.89, 0.91));
	// Mineral / tholin-stained chaos terrain & dark troughs (Europa Conamara Chaos / ridged plains)
	const vector3d mineralDark = interpolate_color(
		detail,
		m_darkrockColor[0] * 0.35 + vector3d(0.36, 0.23, 0.16),
		m_rockColor[0] * 0.35 + vector3d(0.46, 0.35, 0.27));
	const vector3d freshIceCliff(0.92, 0.96, 1.00);

	// Low troughs and chaos basins carry warm mineral/tholin staining; elevated ridges/plains are bright ice
	const double basinMask = Clamp((0.52 - hNorm) / 0.40, 0.0, 1.0);
	const double chaosRegion = Clamp((regional - 0.38) * 2.4, 0.0, 1.0);
	const double mineralPatch = Clamp(chaosRegion * (0.48 + 0.52 * basinMask) + basinMask * 0.35 * (1.10 - 0.30 * iceFactor), 0.0, 1.0);
	vector3d col = interpolate_color(mineralPatch, frostedIce, mineralDark);
	col = interpolate_color(Clamp((hNorm - 0.50) / 0.42, 0.0, 1.0) * 0.45, col, pureIce);
	col = interpolate_color(steepness * 0.65, col, freshIceCliff);

	// Smooth polar frost caps
	const double polar = Clamp((fabs(p.y) - 0.72) * 3.5, 0.0, 1.0);
	col = interpolate_color(polar * 0.45, col, vector3d(0.90, 0.92, 0.96));
	return col;
}
