// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Terrain.h"
#include "TerrainNoise.h"

using namespace TerrainNoise;

template <>
const char *TerrainColorFractal<TerrainColorVolcanic>::GetColorFractalName() const { return "Volcanic"; }

template <>
TerrainColorFractal<TerrainColorVolcanic>::TerrainColorFractal(const SystemBody *body) :
	Terrain(body)
{
	// percent chance of there being exposed lava based on planets volcanicity
	if (m_rand.Double(1.0) > (1.0 - m_volcanic)) {
		m_surfaceEffects |= Terrain::EFFECT_LAVA;
	}

	SetFracDef(0, m_maxHeightInMeters, m_planetRadius * m_rand.Double(0.30, 0.55));
	SetFracDef(1, m_maxHeightInMeters, m_planetRadius * m_rand.Double(0.12, 0.24));
}

template <>
vector3d TerrainColorFractal<TerrainColorVolcanic>::GetColor(const vector3d &p, double height, const vector3d &norm) const
{
	const double n = Clamp(m_invMaxHeight * height, 0.0, 1.0);
	const double flatness = pow(Clamp(p.Dot(norm), 0.0, 1.0), 6.0);
	const double equator = Clamp(1.0 - p.y * p.y, 0.0, 1.0);
	const double detail = octavenoise(m_fracdef[0], 0.5, (0.45 + n * 1.4) * p);

	// Realistic volcanic geology: dark cooled basalt/obsidian lowlands -> weathered ash/tuff -> pale highland ridges
	const vector3d basaltLow = interpolate_color(0.55, m_darkrockColor[0], vector3d(0.09, 0.085, 0.095));
	const vector3d basaltMid = interpolate_color(0.45, m_rockColor[0], vector3d(0.17, 0.15, 0.145));
	const vector3d ashPlains = interpolate_color(0.45, m_rockColor[1], vector3d(0.28, 0.21, 0.17));
	const vector3d peakStone = interpolate_color(0.50, m_rockColor[2], vector3d(0.42, 0.34, 0.28));

	vector3d colBasalt = interpolate_color(detail, basaltLow, basaltMid);
	vector3d colPlains = interpolate_color(detail, basaltMid, ashPlains);
	vector3d colHigh = interpolate_color(detail, ashPlains, peakStone);

	vector3d col = interpolate_color(Clamp(n * 2.8, 0.0, 1.0), colBasalt, colPlains);
	col = interpolate_color(Clamp((n - 0.35) * 1.65, 0.0, 1.0), col, colHigh);
	col = interpolate_color(equator * 0.20, col, ashPlains * 1.12);
	col = interpolate_color(flatness, col, colBasalt * 0.92 + ashPlains * 0.08);

	if (m_surfaceEffects & Terrain::EFFECT_LAVA) {
		const double lavaNoise = octavenoise(m_fracdef[0], 0.55, p * 1.8);
		const double riftRidge = 1.0 - std::abs(octavenoise(m_fracdef[1], 0.52, p * 2.2) * 2.0 - 1.0);
		const double elevFactor = Clamp((0.12 - n) / 0.10, 0.0, 1.0);
		const double riftBand = Clamp((riftRidge - 0.58) / 0.30, 0.0, 1.0);
		const double lavaPool = Clamp((lavaNoise - 0.52) / 0.24, 0.0, 1.0);
		const double basinFactor = Clamp(lavaPool * 0.65 + riftBand * 0.85, 0.0, 1.0);
		const double lavaAmount = Clamp(elevFactor * basinFactor * (0.65 + 0.55 * m_volcanic), 0.0, 1.0);
		col = interpolate_color(lavaAmount, col, vector3d(0.98, 0.03, 0.0));
	}
	return col;
}
