// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _ASTEROIDBELTFIELD_H
#define _ASTEROIDBELTFIELD_H

#include "FrameId.h"
#include "JsonFwd.h"
#include "galaxy/AsteroidBelt.h"
#include "graphics/VertexArray.h"
#include "matrix3x3.h"
#include "matrix4x4.h"
#include "vector3.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class Camera;
class Space;
class StarSystem;

namespace Graphics {
	class Material;
	class MeshObject;
	class Renderer;
} // namespace Graphics

class AsteroidBeltField {
public:
	struct BeltProximityInfo {
		bool inBelt = false;
		bool inCluster = false;
		bool isIcy = false;
		double immersion = 0.0;
		uint32_t beltId = 0;
		std::string beltName;
		std::string clusterName;
		RingComposition composition = RingComposition::ROCKY_SILICATE;
		RingReserveGrade reserveGrade = RingReserveGrade::COMMON;
		AsteroidBeltType beltType = AsteroidBeltType::MAIN_BELT;
	};

	explicit AsteroidBeltField(Space *space);
	~AsteroidBeltField();

	static inline double GetRockHalfThicknessM(const AsteroidBelt &belt)
	{
		return std::clamp(belt.thicknessKm * 500.0, 140.0, 300.0); // <= 2x planetary ring height
	}
	static inline double GetDustHalfThicknessM(const AsteroidBelt &belt)
	{
		const double rHalfM = 0.5 * std::max(0.05, belt.outerRadiusAU - belt.innerRadiusAU) * AU;
		return std::clamp(rHalfM * 0.0025, 45000.0, 220000.0);
	}
	static inline double EvaluateTorusDensity(const AsteroidBelt &belt, const vector3d &posBelt)
	{
		const double innerM = belt.innerRadiusAU * AU;
		const double outerM = belt.outerRadiusAU * AU;
		const double rMid = 0.5 * (innerM + outerM);
		const double rHalf = std::max(1.0, 0.5 * (outerM - innerM));
		const double yHalf = GetDustHalfThicknessM(belt);
		const double r = std::hypot(posBelt.x, posBelt.z);
		const double ur = (r - rMid) / rHalf;
		const double uy = posBelt.y / yHalf;
		const double d = std::hypot(ur, uy);
		if (d >= 1.0)
			return 0.0;
		const double t = std::clamp(d, 0.0, 1.0);
		return 1.0 - (t * t * (3.0 - 2.0 * t));
	}

	BeltProximityInfo EvaluateProximity(FrameId frameId, const vector3d &pos) const;
	bool ComputeLocalBeltOrbitalVelocity(FrameId frameId, const vector3d &pos, vector3d &outVelInFrame) const;
	vector3d FindSafeDropPosition(FrameId hostFrameId, const vector3d &desiredPosHost, double clearanceRadiusM) const;

	void TimeStepUpdate(float timeStep);
	void Render(Graphics::Renderer *r, const Camera *camera, FrameId camFrameId);
	void RenderRemote(Graphics::Renderer *r, const StarSystem *sys, const vector3d &camWorldPos, const matrix3x3d &worldToCam, const vector3d &sunDirCam, double activeTime);
	bool TraceRay(FrameId rayFrameId, const vector3d &startPos, const vector3d &dir, double maxLen, bool isMining, double &outHitDist);
	bool IsRayOccluded(FrameId camFrameId, const vector3d &dirCam, double maxDist) const;

	void ToJson(Json &out) const;
	void FromJson(const Json &in);

private:
	enum class RockTier : uint8_t {
		PEBBLE = 0,
		SMALL = 1,
		MEDIUM = 2,
		LARGE = 3,
		MEGA = 4
	};

	struct RockInstance {
		uint64_t id;
		vector3d pos;	  // position in beltLocal (meters)
		vector3d posView; // camera-relative position in camera space (meters)
		double scale;	  // visual radius in meters
		double collRadius;
		vector3d spinAxis;
		double spinRate;
		double phase;
		Color color;
		uint8_t variant;
		RockTier tier;
	};

	struct RockInstanceGPU {
		matrix4x4f modelView;
		Color4f diffuse;
		Color4f emissive;
	};

	struct CellKey {
		int64_t gx;
		int64_t gy;
		int64_t gz;
		uint32_t beltIdx;
		uint8_t tier;

		bool operator==(const CellKey &o) const
		{
			return gx == o.gx && gy == o.gy && gz == o.gz && beltIdx == o.beltIdx && tier == o.tier;
		}
	};

	struct CellKeyHash {
		size_t operator()(const CellKey &k) const noexcept;
	};

	struct SparsePocket {
		bool occupied = false;
		vector3d center = vector3d::Zero;
		double radius = 0.0;
		std::vector<RockInstance> rocks;
	};

	struct CachedCell {
		SparsePocket pocket;
		std::list<CellKey>::iterator lruIt;
	};

	static constexpr int NUM_VARIANTS = 12;
	static constexpr int NUM_ANCHOR_VARIANTS = 4;
	static constexpr size_t MAX_CACHED_CELLS = 4096;
	static constexpr double CELL_LONE_POCKET = 250000.0;      // 250 km -> 3-10 boulders (~500-800 km spacing)
	static constexpr double CELL_MEDIUM_CLUSTER = 2500000.0; // 2,500 km -> 40-100 boulders (~4,000-6,000 km spacing)

	struct AnchorCrater {
		vector3d dir;
		double angRad = 0.2;
		double depth = 0.05;
	};

	struct AnchorCleavePlane {
		vector3d n;
		double d = 0.85;
	};

	struct AnchorShapeDesc {
		bool isIcy = false;
		vector3d noiseOff = vector3d::Zero;
		vector3f axisScale = vector3f(1.0f);
		double taperX = 0.0;
		int craterCount = 0;
		std::array<AnchorCrater, 48> craters;
		int planeCount = 0;
		std::array<AnchorCleavePlane, 14> planes;

		double EvalDisp(const vector3d &dir, double *outCraterShade = nullptr, double *outDustMask = nullptr) const;
		vector3d EvalPoint(const vector3d &dir, double scaleM) const;
		void EvalSurfaceAndNormal(const vector3d &pLocal, double scaleM, vector3d &outSurfLocal, vector3d &outNormalLocal) const;
	};

	static AnchorShapeDesc BuildAnchorShapeDesc(uint32_t seed, int variantIdx, bool isIcy);
	const AnchorShapeDesc &GetAnchorShape(uint32_t sysSeed, int variantIdx, bool isIcy) const;

	struct HeadlightBeam {
		bool active = false;
		bool nearCamera = true;
		bool hasPlayerVel = false;
		vector3d originCam = vector3d::Zero;
		vector3d dirCam = vector3d(0.0, 0.0, -1.0);
		vector3d playerVelHost = vector3d::Zero;
		float strength = 0.0f;
	};

	void InitGraphics(Graphics::Renderer *r, int quality, bool enhanced, uint32_t sysSeed);
	void RenderBelt(Graphics::Renderer *r, const StarSystem *sys, uint32_t beltIdx, const AsteroidBelt &belt,
		const vector3d &camInHost, const matrix3x3d &hostToCamRot, const vector3d &sunDirCam,
		const HeadlightBeam &headlight, double tRender, int ringQuality, int maxVisible, int dustRangeXZ, int dustRangeY, int moteCount);
	double GetRenderInterpTime() const;
	std::unique_ptr<Graphics::MeshObject> BuildRockMesh(Graphics::Renderer *r, uint32_t seed, int variantIdx, int subdivs, bool withTangents, vector3f *outAxisScale = nullptr) const;
	std::unique_ptr<Graphics::MeshObject> BuildIceMesh(Graphics::Renderer *r, uint32_t seed, int variantIdx, int subdivs, bool withTangents, vector3f *outAxisScale = nullptr) const;
	std::unique_ptr<Graphics::MeshObject> BuildAnchorPlanetoidMesh(Graphics::Renderer *r, uint32_t seed, int variantIdx, int subdivs, bool withTangents, vector3f *outAxisScale = nullptr) const;
	std::unique_ptr<Graphics::MeshObject> BuildAnchorIcePlanetoidMesh(Graphics::Renderer *r, uint32_t seed, int variantIdx, int subdivs, bool withTangents, vector3f *outAxisScale = nullptr) const;

	const std::vector<RockInstance> &GetOrBuildClusterPocket(const AsteroidBelt &belt, uint32_t beltIdx, uint32_t clIdx) const;
	const SparsePocket &GetOrBuildSparsePocket(const AsteroidBelt &belt, uint32_t beltIdx, int64_t gx, int64_t gy, int64_t gz, bool isMediumCluster) const;
	Color ComputeRockColor(const AsteroidBelt &belt, uint64_t seed) const;
	void SpawnMiningFragment(FrameId hostFrameId, const vector3d &hitPosHost, const vector3d &normalHost, const vector3d &rockVelHost, const AsteroidBelt &belt, RingReserveGrade grade);

	Space *m_space = nullptr;
	double m_elapsedTime = 0.0;
	double m_lastSimTimeStep = 0.0;
	int m_builtQuality = -1;
	bool m_builtEnhanced = false;
	uint32_t m_builtSysSeed = 0;

	std::unique_ptr<Graphics::Material> m_rockMaterial;
	std::unique_ptr<Graphics::Material> m_iceMaterial;
	std::unique_ptr<Graphics::Material> m_dustMaterial;
	std::unique_ptr<Graphics::Material> m_headlightDustMaterial;
	std::unique_ptr<Graphics::MeshObject> m_rockMeshes[NUM_VARIANTS];
	std::unique_ptr<Graphics::MeshObject> m_iceMeshes[NUM_VARIANTS];
	std::array<vector3f, NUM_VARIANTS> m_rockAxisScale;
	std::array<vector3f, NUM_VARIANTS> m_iceAxisScale;
	std::unique_ptr<Graphics::MeshObject> m_anchorMeshes[NUM_ANCHOR_VARIANTS];
	std::unique_ptr<Graphics::MeshObject> m_anchorIceMeshes[NUM_ANCHOR_VARIANTS];
	std::array<vector3f, NUM_ANCHOR_VARIANTS> m_anchorAxisScale;
	std::array<vector3f, NUM_ANCHOR_VARIANTS> m_anchorIceAxisScale;
	Graphics::VertexArray m_ribbonVerts;
	Graphics::VertexArray m_dustVerts;
	Graphics::VertexArray m_moteVerts;
	Graphics::VertexArray m_headlightVerts;

	mutable std::list<CellKey> m_lruList;
	mutable std::unordered_map<CellKey, CachedCell, CellKeyHash> m_cellCache;
	mutable std::unordered_map<uint64_t, std::vector<RockInstance>> m_clusterPocketCache;
	std::array<std::vector<RockInstanceGPU>, NUM_VARIANTS> m_variantBuckets;

	mutable std::array<AnchorShapeDesc, NUM_ANCHOR_VARIANTS> m_anchorShapes;
	mutable std::array<AnchorShapeDesc, NUM_ANCHOR_VARIANTS> m_anchorIceShapes;
	mutable uint32_t m_shapeSysSeed = 0;
	mutable bool m_shapesBuilt = false;

	std::unordered_map<uint64_t, float> m_depletedYield;
};

#endif /* _ASTEROIDBELTFIELD_H */
