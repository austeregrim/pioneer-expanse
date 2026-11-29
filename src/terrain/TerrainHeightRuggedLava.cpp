// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Terrain.h"
#include "TerrainFeature.h"
#include "TerrainNoise.h"

using namespace TerrainNoise;
using namespace TerrainFeature;

template <>
const char *TerrainHeightFractal<TerrainHeightRuggedLava>::GetHeightFractalName() const { return "RuggedLava"; }

template <>
TerrainHeightFractal<TerrainHeightRuggedLava>::TerrainHeightFractal(const SystemBody *body) :
	Terrain(body)
{
	SetFracDef(0, m_maxHeightInMeters, m_planetRadius * m_rand.Double(0.32, 0.58));
	double height = m_maxHeightInMeters * 1.0;
	SetFracDef(1, m_maxHeightInMeters, m_planetRadius * m_rand.Double(0.18, 0.34));
	SetFracDef(2, height, m_planetRadius * m_rand.Double(0.08, 0.16));
	SetFracDef(3, height, m_planetRadius * m_rand.Double(0.14, 0.28));

	height = m_maxHeightInMeters * 0.3;
	SetFracDef(4, m_maxHeightInMeters, m_planetRadius * m_rand.Double(0.10, 0.20));
	SetFracDef(5, height, m_planetRadius * m_rand.Double(0.03, 0.06));

	// broad shield volcanoes & secondary calderas scaled to planet radius
	SetFracDef(6, height, m_planetRadius * 0.42, std::max(1000.0, m_planetRadius * 0.012));
	SetFracDef(7, height, m_planetRadius * 0.22, std::max(500.0, m_planetRadius * 0.002));

	// tectonic rifts & canyons
	SetFracDef(8, m_maxHeightInMeters * 0.4, m_planetRadius * 0.35, std::max(100.0, m_planetRadius * 0.0005));
	// fine surface rocks
	SetFracDef(9, height * 0.002, m_rand.Double(80.0, 220.0), 4.0);
}

template <>
void TerrainHeightFractal<TerrainHeightRuggedLava>::GetHeights(const vector3d *vP, double *heightsOut, const size_t count) const
{
	for (size_t i = 0; i < count; i++) {
		const vector3d &p = vP[i];
		double continents = octavenoise(m_fracdef[0], Clamp(0.68 - (m_sealevel * 0.45), 0.15, 0.68), p) - m_sealevel;
		double basinMask = Clamp(continents * 2.4, 0.0, 1.0);
		if (continents <= 0.0) {
			// Smooth low-lying basaltic lava plains rather than an abrupt flat clip
			double plain = octavenoise(m_fracdef[5], 0.5, p) * 0.04;
			heightsOut[i] = std::max(0.0, m_maxHeight * plain * Clamp(1.0 + continents * 2.0, 0.0, 1.0));
			continue;
		}

		double mountain_distrib = octavenoise(m_fracdef[1], 0.52, p);
		double ridge = ridged_octavenoise(m_fracdef[2], 0.55, p);
		double mountains = octavenoise(m_fracdef[2], 0.5, p) * ridge * ridge;
		double mountains2 = octavenoise(m_fracdef[3], 0.5, p);
		double hill_distrib = octavenoise(m_fracdef[4], 0.5, p);
		double hills = hill_distrib * m_fracdef[5].amplitude * octavenoise(m_fracdef[5], 0.5, p);
		double rocks = octavenoise(m_fracdef[9], 0.5, p);

		double n = continents * 0.38;

		// Broad shield volcanoes and volcanic calderas
		double megaV = megavolcano_function(m_fracdef[6], p);
		double secV = volcano_function(m_fracdef[7], p);
		n += megaV * (0.35 + 0.30 * mountains2);
		n += secV * (0.28 + 0.25 * mountains);

		// Tectonic rift valleys carved smoothly into highlands
		double rift = canyon3_ridged_function(m_fracdef[8], p) * 0.55 + canyon2_ridged_function(m_fracdef[8], p) * 0.35;
		n += rift * Clamp(n * 8.0, 0.0, 1.0);

		// Ridged mountain chains & rolling ash/basalt hills
		n += basinMask * mountains * mountain_distrib * m_fracdef[2].amplitude * 0.95;
		n += basinMask * mountains2 * mountains2 * m_fracdef[3].amplitude * 0.32;
		n += basinMask * hills * 0.65;

		// Fine surface rock texture
		n += basinMask * mountain_distrib * m_fracdef[9].amplitude * rocks * rocks * 1.4;

		n = Clamp(n, 0.0, 1.35);
		heightsOut[i] = m_maxHeight * n;
	}
}
