// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef SURFACE_POI_RENDERER_H
#define SURFACE_POI_RENDERER_H

#include "FrameId.h"
#include "SurfaceFeatureGenerator.h"
#include "matrix3x3.h"
#include "matrix4x4.h"
#include "vector3.h"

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
	struct MineralNode {
		vector3d localOffset; // local tangent-space offset from POI center (meters)
		double scale = 1.0;
		matrix3x3d orient;
	};

	struct POIRenderEntry {
		SurfacePOI poi;
		vector3d posRotM;
		matrix3x3d tangentOrient;
		std::vector<MineralNode> nodes;
	};

	void EnsureInitialized();
	void EnsureGraphicsResources(Graphics::Renderer *r);
	void UpdateWreckCollision(const vector3d &playerPosRotM);
	void ClearWreckCollision();

	Planet *m_planet;
	bool m_poisInitialized = false;
	bool m_gpuInitialized = false;
	std::vector<POIRenderEntry> m_entries;

	double m_animTime = 0.0;

	std::unique_ptr<Graphics::MeshObject> m_diamondMesh;
	std::unique_ptr<Graphics::MeshObject> m_metalMesh;
	std::unique_ptr<Graphics::MeshObject> m_plumeMesh;
	std::unique_ptr<Graphics::MeshObject> m_wreckMesh;
	std::unique_ptr<Graphics::MeshObject> m_trenchMesh;
	std::unique_ptr<Graphics::MeshObject> m_lifePodMesh;
	std::unique_ptr<Graphics::MeshObject> m_beaconMesh;

	std::unique_ptr<Graphics::Material> m_solidMat;
	std::unique_ptr<Graphics::Material> m_plumeMat;
	std::unique_ptr<Graphics::Material> m_beaconMat;

	std::unique_ptr<GeomTree> m_wreckGeomTree;
	std::unordered_map<uint32_t, Geom *> m_wreckGeoms;
	FrameId m_wreckGeomFrame;
};

#endif // SURFACE_POI_RENDERER_H
