// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef SURFACE_POI_RENDERER_H
#define SURFACE_POI_RENDERER_H

#include "FrameId.h"
#include "SurfaceFeatureGenerator.h"
#include "matrix3x3.h"
#include "matrix4x4.h"
#include "vector3.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

class Geom;
class GeomTree;
class Planet;

namespace Graphics {
	class Material;
	class MeshObject;
	class Renderer;
} // namespace Graphics

class SurfacePOIRenderer {
public:
	explicit SurfacePOIRenderer(Planet *planet);
	~SurfacePOIRenderer();

	void TimeStepUpdate(float timeStep);
	void Render(Graphics::Renderer *r, const matrix4x4d &viewTran, const vector3d &camPos);

private:
	enum class MeshSlot : uint8_t {
		DIAMOND_CRYSTAL = 0,
		METAL_LODE,
		VENT_MOUND_CRYO,
		VENT_CHIMNEY_SULFUR,
		VENT_THROAT_GLOW,
		PLUME_CRYO,
		PLUME_VOLCANIC,
		HOGBACK_FIN,
		SLOT_BUTTRESS,
		BASALT_CLUSTER,
		MONOLITH_SPIRE,
		CALDERA_CRAG,
		MAGMA_CRUST,
		WRECK_HULL,
		WRECK_DEBRIS,
		TRENCH_SEG,
		LIFE_POD,
		BEACON_STROBE,
		FLARE_BEAM,
		COUNT
	};

	enum class ColliderSlot : uint8_t {
		NONE = 0,
		WRECK_HULL,
		HOGBACK_FIN,
		SLOT_BUTTRESS,
		BASALT_CLUSTER,
		MONOLITH_SPIRE,
		CRYSTAL_SPIRE
	};

	struct POIElement {
		vector3d posRotM;
		matrix3x3d orient;
		vector3d scale = vector3d(1.0, 1.0, 1.0);
		MeshSlot mesh = MeshSlot::DIAMOND_CRYSTAL;
		ColliderSlot collider = ColliderSlot::NONE;
		bool isEmissive = false;
		bool isPlume = false;
		bool isStrobe = false;
		double animPhase = 0.0;
	};

	struct POIRenderEntry {
		SurfacePOI poi;
		vector3d posRotM;
		matrix3x3d tangentOrient;
		double maxRenderDistM = 35000.0;
		std::vector<POIElement> elements;
	};

	void EnsureInitialized();
	void EnsureGraphicsResources(Graphics::Renderer *r);
	void UpdatePOICollision(const vector3d &playerPosRotM);
	void ClearPOICollision();

	Planet *m_planet;
	bool m_poisInitialized = false;
	bool m_gpuInitialized = false;
	std::vector<POIRenderEntry> m_entries;

	double m_animTime = 0.0;

	std::unique_ptr<Graphics::MeshObject> m_meshes[static_cast<size_t>(MeshSlot::COUNT)];

	std::unique_ptr<Graphics::Material> m_solidMat;
	std::unique_ptr<Graphics::Material> m_plumeMat;
	std::unique_ptr<Graphics::Material> m_emissiveMat;

	std::unique_ptr<GeomTree> m_wreckGeomTree;
	std::unique_ptr<GeomTree> m_hogbackGeomTree;
	std::unique_ptr<GeomTree> m_slotGeomTree;
	std::unique_ptr<GeomTree> m_basaltGeomTree;
	std::unique_ptr<GeomTree> m_monolithGeomTree;
	std::unique_ptr<GeomTree> m_crystalGeomTree;

	std::unordered_map<uint64_t, Geom *> m_activeGeoms;
	FrameId m_geomFrame;
};

#endif // SURFACE_POI_RENDERER_H
