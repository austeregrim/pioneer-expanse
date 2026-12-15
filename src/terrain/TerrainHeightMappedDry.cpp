// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Terrain.h"
#include "TerrainNoise.h"

using namespace TerrainNoise;

template <>
const char *TerrainHeightFractal<TerrainHeightMappedDry>::GetHeightFractalName() const { return "MappedDry"; }

template <>
TerrainHeightFractal<TerrainHeightMappedDry>::TerrainHeightFractal(const SystemBody *body) :
	Terrain(body)
{
	const double regionScale = Clamp(m_planetRadius * 0.012, 4000.0, 28000.0);
	const double roverMedScale = Clamp(m_planetRadius * 0.0012, 450.0, 2200.0);
	const double roverFineScale = Clamp(m_planetRadius * 0.00014, 65.0, 220.0);

	// [0] subtle regional ridges & crater rim roughness (preserve real DEM topography)
	SetFracDef(0, m_maxHeightInMeters * 0.004, regionScale, std::max(80.0, regionScale * 0.04));
	// [1] medium rolling rocky terrain for rover driving
	SetFracDef(1, Clamp(m_maxHeightInMeters * 0.004, 12.0, 95.0), roverMedScale, std::max(18.0, roverMedScale * 0.04));
	// [2] fine micro-undulations
	SetFracDef(2, Clamp(m_maxHeightInMeters * 0.0006, 2.5, 14.0), roverFineScale, 6.0);
}

template <>
void TerrainHeightFractal<TerrainHeightMappedDry>::GetHeights(const vector3d *vP, double *heightsOut, const size_t count) const
{
	for (size_t i = 0; i < count; i++) {
		const vector3d &p = vP[i];
		double v = BiCubicInterpolation(p);

		// Add smooth, drivable multi-scale rocky/cratered micro-relief on top of DEM
		const double reg = ridged_octavenoise(m_fracdef[0], 0.45, p) - 0.35;
		const double med = octavenoise(m_fracdef[1], 0.50, p) - 0.50;
		const double fine = dunes_octavenoise(m_fracdef[2], 0.50, p) - 0.50;

		v += m_fracdef[0].amplitude * reg;
		v += m_fracdef[1].amplitude * med;
		v += m_fracdef[2].amplitude * fine;

		heightsOut[i] = (v > 0.0) ? (v * m_invPlanetRadius) : 0.0;
	}
}
