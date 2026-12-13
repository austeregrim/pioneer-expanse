// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _ASTEROIDBELT_H
#define _ASTEROIDBELT_H

#include "Color.h"
#include "galaxy/RingStyle.h"
#include "galaxy/SystemPath.h"
#include "gameconsts.h"
#include "matrix3x3.h"
#include "vector3.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

class StarSystem;
namespace GalaxyGeneratorImpl {
	class StarSystemGeneratorAPI;
}

enum class AsteroidBeltType : uint8_t {
	MAIN_BELT = 0,
	KUIPER_BELT = 1
};

struct BeltCluster {
	uint32_t id = 0;
	uint32_t beltId = 0;
	std::string name;
	double orbitalAngleRad = 0.0;
	double radiusAU = 0.0;
	double verticalOffsetKm = 0.0;
	double anchorRadiusM = 3500.0;
	double clusterRadiusKm = 14.0;
	double densityBoost = 1.6;
	RingComposition composition = RingComposition::ROCKY_SILICATE;
	RingReserveGrade reserveGrade = RingReserveGrade::COMMON;
	uint32_t seed = 0;
};

struct AsteroidBelt {
	uint32_t id = 0;
	std::string name;
	AsteroidBeltType beltType = AsteroidBeltType::MAIN_BELT;
	SystemPath parentStarPath;
	double innerRadiusAU = 0.0;
	double outerRadiusAU = 0.0;
	double thicknessKm = 0.42; // dense pocket total vertical thickness in km (0.32 - 0.56 km; <= 2x planetary ring height)
	double inclinationRad = 0.0;
	double ascendingNodeRad = 0.0;
	double opticalDepth = 0.85;
	Color baseColor = Color(165, 148, 130, 255);
	RingComposition composition = RingComposition::ROCKY_SILICATE;
	RingReserveGrade reserveGrade = RingReserveGrade::COMMON;
	uint32_t seed = 0;
	std::vector<BeltCluster> clusters;

	matrix3x3d GetPlaneOrientation() const
	{
		return matrix3x3d::RotateY(ascendingNodeRad) * matrix3x3d::RotateX(inclinationRad);
	}

	double ComputeAngularSpeedRadPerSec(double hostMassKg) const;
	matrix3x3d GetPlaneOrientationAtTime(double timeSec, double hostMassKg) const;
	vector3d GetPointPosInHostFrame(const vector3d &posBeltLocal, double timeSec, double hostMassKg) const;
	vector3d GetPointVelInHostFrame(const vector3d &posBeltLocal, double timeSec, double hostMassKg) const;

	vector3d GetClusterPosInBeltLocal(const BeltCluster &c) const
	{
		const double rM = c.radiusAU * AU;
		return vector3d(
			rM * std::cos(c.orbitalAngleRad),
			c.verticalOffsetKm * 1000.0,
			rM * std::sin(c.orbitalAngleRad));
	}

	vector3d GetClusterPosInHostFrame(const BeltCluster &c, double timeSec = 0.0, double hostMassKg = 0.0) const
	{
		return GetPointPosInHostFrame(GetClusterPosInBeltLocal(c), timeSec, hostMassKg);
	}

	vector3d GetClusterVelInHostFrame(const BeltCluster &c, double timeSec, double hostMassKg) const
	{
		return GetPointVelInHostFrame(GetClusterPosInBeltLocal(c), timeSec, hostMassKg);
	}

	static double ResolveHostMassKg(const StarSystem *sys, const AsteroidBelt &belt);

	static bool IsIcyComposition(RingComposition comp)
	{
		return comp == RingComposition::ICE_WATER || comp == RingComposition::ICE_AMMONIA_METHANE;
	}

	static const char *GetBeltTypeName(AsteroidBeltType t)
	{
		return (t == AsteroidBeltType::KUIPER_BELT) ? "Kuiper Belt" : "Main Belt";
	}

	static Color ComputeBeltBaseColor(RingComposition comp, uint32_t seed);
};

namespace AsteroidBeltGen {

struct OrbitObstacle {
	double semiMajorAxisAU = 0.0;
	double eccentricity = 0.0;
	double massKg = 0.0;
	double radiusM = 0.0;
	bool isGasGiant = false;
	bool isMinorBody = false;
};

struct OrbitInterval {
	double minAU = 0.0;
	double maxAU = 0.0;
};

double ComputeFrostLineAU(double starLuminositySolar);
double ComputeHillExclusionMarginAU(double periapsisAU, double semiMajorAxisAU, double planetMassKg, double hostMassKg);
std::vector<OrbitInterval> BuildForbiddenIntervals(const std::vector<OrbitObstacle> &obstacles, double hostMassKg);
bool FindBestInnerGap(
	const std::vector<OrbitInterval> &forbidden,
	const std::vector<OrbitObstacle> &obstacles,
	double minBoundAU,
	double maxBoundAU,
	double &outInnerAU,
	double &outOuterAU,
	bool &outIsTerrestrialGasBoundary);
bool FindOuterKuiperZone(
	const std::vector<OrbitInterval> &forbidden,
	double frostLineAU,
	double maxStableAU,
	double &outInnerAU,
	double &outOuterAU);

// Seed-safe post-pass generator: uses only an isolated local Random instance.
// Must never mutate StarSystem::m_bodies or consume any external RNG.
void GenerateForSystem(StarSystem *system);

} // namespace AsteroidBeltGen

#endif /* _ASTEROIDBELT_H */
