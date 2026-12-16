// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _SURFACESCATTER_H
#define _SURFACESCATTER_H

#include "Color.h"
#include "FrameId.h"
#include "graphics/VertexArray.h"
#include "matrix3x3.h"
#include "matrix4x4.h"
#include "vector3.h"

#include <array>
#include <cstdint>
#include <list>
#include <memory>
#include <unordered_map>
#include <vector>

class Planet;
class Geom;
class GeomTree;

namespace Graphics {
	class Material;
	class MeshObject;
	class Renderer;
} // namespace Graphics

// Deterministic procedural 3D boulder, outcrop, and cobble scatter for rocky planet surfaces.
class SurfaceScatter {
public:
	explicit SurfaceScatter(Planet *planet);
	~SurfaceScatter();

	void Render(Graphics::Renderer *r, const matrix4x4d &viewTran, const vector3d &camPos);

private:
	struct RockInstance {
		vector3d groundPosRotM; // Exact terrain surface position in planet rotating frame (meters)
		vector3d unitDir;       // Normalized radial up direction in planet rotating frame
		vector3d surfNormal;    // Local terrain surface normal in planet rotating frame
		matrix3x3d orient;      // Orientation aligned to local terrain normal + yaw/tilt
		double scale;           // Visual scale in meters
		double maxDist;         // Tier cull distance in meters
		double slope;           // Local terrain slope (1 - cos(theta))
		Color color;            // Biome-tinted vertex modulation color
		uint64_t instanceId = 0;
		uint8_t variant = 0;    // Mesh variant index [0..NUM_VARIANTS-1] or [0..NUM_MEGA_ARCHETYPES-1]
		uint8_t sizeBucket = 0; // Quantized collision size bucket [0..NUM_MEGA_BUCKETS-1]
		bool isIce = false;     // True for fractured glacial ice chunks / ice monoliths
		bool isMega = false;    // True for Tier-2 overhanging 3D geological mega-outcrops
	};

	struct RockInstanceGPU {
		matrix4x4f modelView;
		Color4f diffuse;
		Color4f emissive; // rgb = 0 (no post-ACES glow), a = primary star terrain visibility
	};

	struct CellKey {
		int64_t gx;
		int64_t gz;
		uint8_t face;
		uint8_t tier;

		bool operator==(const CellKey &o) const
		{
			return gx == o.gx && gz == o.gz && face == o.face && tier == o.tier;
		}
	};

	struct CellKeyHash {
		size_t operator()(const CellKey &k) const noexcept;
	};

	struct CachedCell {
		std::vector<RockInstance> rocks;
		std::list<CellKey>::iterator lruIt;
		vector3d centerPosRotM = vector3d::Zero;
		float cachedSunVis = 1.0f;
		double sunVisGameTime = -1e30;
		vector3d sunVisStarDir = vector3d::Zero;
	};

	static constexpr int NUM_VARIANTS = 6;
	static constexpr int NUM_MEGA_ARCHETYPES = 4;
	static constexpr int NUM_MEGA_BUCKETS = 4;
	static constexpr int MAX_VISIBLE_ROCKS = 1400;
	static constexpr size_t MAX_CACHED_CELLS = 4096;
	static constexpr int MAX_NEW_CELLS_PER_FRAME = 24;
	static constexpr double CELL_LARGE = 64.0;
	static constexpr double CELL_SMALL = 24.0;
	static constexpr double CELL_MEGA = 256.0;

	enum MegaArchetype : uint8_t {
		MEGA_HOGBACK_SLAB = 0,
		MEGA_SLOT_CANYON_RIB = 1,
		MEGA_BASALT_PILLAR_CLUSTER = 2,
		MEGA_CRATER_MONOLITH = 3
	};

	void InitGraphics(Graphics::Renderer *r, int quality, bool enhanced);
	std::unique_ptr<Graphics::MeshObject> BuildRockMesh(Graphics::Renderer *r, uint32_t seed, int variant, int subdivs, bool withTangents, std::vector<vector3f> &outShadowHull) const;
	std::unique_ptr<Graphics::MeshObject> BuildIceMesh(Graphics::Renderer *r, uint32_t seed, int variant, int subdivs, bool withTangents, std::vector<vector3f> &outShadowHull) const;
	std::unique_ptr<Graphics::MeshObject> BuildMegaOutcropMesh(Graphics::Renderer *r, int archetype, bool withTangents, std::vector<vector3f> &outShadowHull, std::vector<vector3f> &outColVerts, std::vector<uint32_t> &outColIndices) const;
	void ClearActiveCollisionGeoms();
	void UpdateMegaCollision(const vector3d &camRotM, uint64_t frameTick);
	vector3d CubeMetersToUnit(int face, double uM, double vM) const;
	CachedCell *GetOrBuildCell(int face, uint8_t tier, int64_t gx, int64_t gz, int &newCellsBuilt);

	Planet *m_planet;
	double m_planetRadius;
	double m_invPlanetRadius;
	uint32_t m_baseSeed;
	bool m_hasOcean;
	bool m_hasLava;
	double m_icyness;
	double m_volcanicity;
	double m_iceSupport;
	double m_iceWorldBias;
	bool m_hasAtmosphere;
	double m_atmosDensity;
	Color m_atmosColor;
	Color m_dustColor;
	int m_builtQuality = -1;
	bool m_builtEnhanced = false;

	std::unique_ptr<Graphics::Material> m_rockMaterial;
	std::unique_ptr<Graphics::Material> m_iceMaterial;
	std::unique_ptr<Graphics::Material> m_shadowMaterial;
	std::array<std::unique_ptr<Graphics::MeshObject>, NUM_VARIANTS> m_rockMeshes;
	std::array<std::unique_ptr<Graphics::MeshObject>, NUM_VARIANTS> m_iceMeshes;
	std::array<std::unique_ptr<Graphics::MeshObject>, NUM_MEGA_ARCHETYPES> m_megaMeshes;
	std::array<std::vector<vector3f>, NUM_VARIANTS> m_rockShadowHulls;
	std::array<std::vector<vector3f>, NUM_VARIANTS> m_iceShadowHulls;
	std::array<std::vector<vector3f>, NUM_MEGA_ARCHETYPES> m_megaShadowHulls;
	std::array<std::array<std::unique_ptr<GeomTree>, NUM_MEGA_BUCKETS>, NUM_MEGA_ARCHETYPES> m_megaGeomTrees;
	struct ActiveMegaGeom {
		Geom *geom = nullptr;
		uint64_t lastSeenFrame = 0;
	};
	std::unordered_map<uint64_t, ActiveMegaGeom> m_activeMegaGeoms;
	FrameId m_registeredRotFrameId;
	uint64_t m_frameCounter = 0;
	Graphics::VertexArray m_shadowVerts;
	std::list<CellKey> m_lruList;
	std::unordered_map<CellKey, CachedCell, CellKeyHash> m_cellCache;
	std::array<std::vector<RockInstanceGPU>, NUM_VARIANTS> m_rockBuckets;
	std::array<std::vector<RockInstanceGPU>, NUM_VARIANTS> m_iceBuckets;
	std::array<std::vector<RockInstanceGPU>, NUM_MEGA_ARCHETYPES> m_megaRockBuckets;
	std::array<std::vector<RockInstanceGPU>, NUM_MEGA_ARCHETYPES> m_megaIceBuckets;
};

#endif /* _SURFACESCATTER_H */
