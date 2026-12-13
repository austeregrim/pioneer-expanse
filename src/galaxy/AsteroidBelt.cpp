// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "galaxy/AsteroidBelt.h"

#include "MathUtil.h"
#include "Random.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"

#include <algorithm>
#include <cmath>

namespace {

static const char *kGreekClusterNames[] = {
	"Alpha", "Beta", "Gamma", "Delta", "Epsilon", "Zeta"
};

RingReserveGrade PickReserveGrade(Random &rng, double humanProx, double totalPop)
{
	const double r = rng.Double();
	if (totalPop <= 0.001) {
		if (r < 0.48) return RingReserveGrade::PRISTINE;
		if (r < 0.85) return RingReserveGrade::MAJOR;
		return RingReserveGrade::COMMON;
	}
	if (humanProx > 0.55 || totalPop > 1.0) {
		if (r < 0.18) return RingReserveGrade::DEPLETED;
		if (r < 0.52) return RingReserveGrade::LOW;
		if (r < 0.86) return RingReserveGrade::COMMON;
		return RingReserveGrade::MAJOR;
	}
	if (r < 0.08) return RingReserveGrade::LOW;
	if (r < 0.46) return RingReserveGrade::COMMON;
	if (r < 0.82) return RingReserveGrade::MAJOR;
	return RingReserveGrade::PRISTINE;
}

struct CustomPlanetoidDesc {
	const char *name;
	double radiusAU;
	double anchorRadiusM;
	double clusterRadiusKm;
	RingComposition composition;
};

void PopulateClusters(AsteroidBelt &belt, Random &rng, int count, const CustomPlanetoidDesc *customDescs = nullptr)
{
	belt.clusters.clear();
	belt.clusters.reserve(size_t(count));
	const double midAU = 0.5 * (belt.innerRadiusAU + belt.outerRadiusAU);
	const double halfSpanAU = std::max(0.02, 0.5 * (belt.outerRadiusAU - belt.innerRadiusAU));
	const double minAngSep = 0.45;
	std::vector<double> usedAngles;
	usedAngles.reserve(size_t(count));

	for (int i = 0; i < count; ++i) {
		BeltCluster cl;
		cl.beltId = belt.id;
		cl.id = (belt.id << 8) | uint32_t(i + 1);

		double ang = rng.Double(0.0, 2.0 * M_PI);
		for (int attempt = 0; attempt < 24; ++attempt) {
			bool ok = true;
			for (double prev : usedAngles) {
				double diff = std::abs(ang - prev);
				if (diff > M_PI)
					diff = 2.0 * M_PI - diff;
				if (diff < minAngSep) {
					ok = false;
					break;
				}
			}
			if (ok)
				break;
			ang = rng.Double(0.0, 2.0 * M_PI);
		}
		usedAngles.push_back(ang);
		cl.orbitalAngleRad = ang;

		if (customDescs) {
			const CustomPlanetoidDesc &d = customDescs[i];
			cl.name = d.name;
			cl.radiusAU = Clamp(d.radiusAU, belt.innerRadiusAU + 0.04 * halfSpanAU, belt.outerRadiusAU - 0.04 * halfSpanAU);
			cl.anchorRadiusM = d.anchorRadiusM;
			cl.clusterRadiusKm = d.clusterRadiusKm;
			cl.composition = d.composition;
		} else {
			cl.name = belt.name + " Planetoid " + kGreekClusterNames[i % 6];
			cl.radiusAU = Clamp(midAU + rng.Double(-0.76 * halfSpanAU, 0.76 * halfSpanAU),
				belt.innerRadiusAU + 0.12 * halfSpanAU,
				belt.outerRadiusAU - 0.12 * halfSpanAU);
			cl.anchorRadiusM = rng.Double(1200.0, 7800.0);
			cl.clusterRadiusKm = Clamp(cl.anchorRadiusM * 0.001 + rng.Double(4.5, 12.5), 6.0, 20.0);
			cl.composition = belt.composition;
		}

		cl.verticalOffsetKm = rng.Double(-8.0, 8.0);
		cl.densityBoost = rng.Double(1.45, 2.35);
		cl.reserveGrade = belt.reserveGrade;
		// Occasional rich vein / depleted pocket
		const double gradeRoll = rng.Double();
		if (gradeRoll > 0.82 && belt.reserveGrade < RingReserveGrade::PRISTINE) {
			cl.reserveGrade = static_cast<RingReserveGrade>(static_cast<uint8_t>(belt.reserveGrade) + 1);
		} else if (gradeRoll < 0.14 && belt.reserveGrade > RingReserveGrade::DEPLETED) {
			cl.reserveGrade = static_cast<RingReserveGrade>(static_cast<uint8_t>(belt.reserveGrade) - 1);
		}
		cl.seed = rng.Int32();
		belt.clusters.push_back(std::move(cl));
	}
}

bool IsCompactRemnant(SystemBody::BodyType t)
{
	return t == SystemBody::TYPE_STAR_S_BH ||
		t == SystemBody::TYPE_STAR_IM_BH ||
		t == SystemBody::TYPE_STAR_SM_BH;
}

double GetHostLuminositySolar(const SystemBody *host)
{
	if (!host)
		return 1.0;
	if (host->GetType() == SystemBody::TYPE_GRAVPOINT) {
		double sum = 0.0;
		for (const SystemBody *c : host->GetChildren()) {
			if (c && c->GetSuperType() == SystemBody::SUPERTYPE_STAR && c->GetType() <= SystemBody::TYPE_STAR_MAX) {
				sum += StarSystem::starLuminosities[c->GetType()];
			}
		}
		return std::max(0.01, sum);
	}
	if (host->GetSuperType() == SystemBody::SUPERTYPE_STAR && host->GetType() <= SystemBody::TYPE_STAR_MAX) {
		return std::max(0.0001, StarSystem::starLuminosities[host->GetType()]);
	}
	return 1.0;
}

} // namespace

Color AsteroidBelt::ComputeBeltBaseColor(RingComposition comp, uint32_t seed)
{
	Random rng(seed ^ 0x3D9A1B27u);
	switch (comp) {
	case RingComposition::ICE_WATER:
		return Color(uint8_t(rng.Int32(185, 225)), uint8_t(rng.Int32(210, 240)), uint8_t(rng.Int32(230, 255)), 255);
	case RingComposition::ICE_AMMONIA_METHANE:
		return Color(uint8_t(rng.Int32(130, 170)), uint8_t(rng.Int32(150, 185)), uint8_t(rng.Int32(175, 215)), 255);
	case RingComposition::ROCKY_SILICATE:
		return Color(uint8_t(rng.Int32(138, 178)), uint8_t(rng.Int32(115, 148)), uint8_t(rng.Int32(92, 122)), 255);
	case RingComposition::METAL_RICH:
		return Color(uint8_t(rng.Int32(140, 175)), uint8_t(rng.Int32(132, 162)), uint8_t(rng.Int32(124, 152)), 255);
	case RingComposition::METALLIC_PRECIOUS:
		return Color(uint8_t(rng.Int32(168, 204)), uint8_t(rng.Int32(152, 182)), uint8_t(rng.Int32(120, 148)), 255);
	default:
		return Color(165, 148, 130, 255);
	}
}

double AsteroidBelt::ComputeAngularSpeedRadPerSec(double hostMassKg) const
{
	const double midM = 0.5 * (innerRadiusAU + outerRadiusAU) * AU;
	if (hostMassKg <= 0.0 || midM <= 1.0)
		return 0.0;
	return std::sqrt(G * hostMassKg / (midM * midM * midM));
}

matrix3x3d AsteroidBelt::GetPlaneOrientationAtTime(double timeSec, double hostMassKg) const
{
	const double omega = ComputeAngularSpeedRadPerSec(hostMassKg);
	if (omega <= 0.0 || timeSec == 0.0)
		return GetPlaneOrientation();
	const double phase = std::fmod(omega * timeSec, 2.0 * M_PI);
	return GetPlaneOrientation() * matrix3x3d::RotateY(phase);
}

vector3d AsteroidBelt::GetPointPosInHostFrame(const vector3d &posBeltLocal, double timeSec, double hostMassKg) const
{
	return GetPlaneOrientationAtTime(timeSec, hostMassKg) * posBeltLocal;
}

vector3d AsteroidBelt::GetPointVelInHostFrame(const vector3d &posBeltLocal, double timeSec, double hostMassKg) const
{
	const double omega = ComputeAngularSpeedRadPerSec(hostMassKg);
	if (omega <= 0.0)
		return vector3d::Zero;
	// Exact analytical derivative of RotateY(+omega * t) * posBeltLocal:
	// RotateY(theta) * (x, y, z) = (x*cos - z*sin, y, x*sin + z*cos)
	// d/dt = RotateY(theta) * (-z * omega, 0, x * omega)
	return GetPlaneOrientationAtTime(timeSec, hostMassKg) * vector3d(-posBeltLocal.z * omega, 0.0, posBeltLocal.x * omega);
}

double AsteroidBelt::ResolveHostMassKg(const StarSystem *sys, const AsteroidBelt &belt)
{
	if (!sys)
		return SOL_MASS;
	const SystemBody *host = nullptr;
	if (belt.parentStarPath.IsBodyPath())
		host = sys->GetBodyByPath(belt.parentStarPath);
	if (!host)
		host = sys->GetRootBody().Get();
	if (!host)
		return SOL_MASS;
	if (host->GetType() == SystemBody::TYPE_GRAVPOINT) {
		double sum = 0.0;
		for (const SystemBody *kid : host->GetChildren()) {
			if (kid && kid->GetSuperType() == SystemBody::SUPERTYPE_STAR)
				sum += kid->GetMass();
		}
		return (sum > 0.0) ? sum : SOL_MASS;
	}
	const double m = host->GetMass();
	return (m > 0.0) ? m : SOL_MASS;
}

namespace AsteroidBeltGen {

double ComputeFrostLineAU(double starLuminositySolar)
{
	return 2.7 * std::sqrt(Clamp(starLuminositySolar, 1e-4, 1e6));
}

double ComputeHillExclusionMarginAU(double periapsisAU, double semiMajorAxisAU, double planetMassKg, double hostMassKg)
{
	double hillAU = 0.0;
	if (hostMassKg > 0.0 && planetMassKg > 0.0 && periapsisAU > 0.0) {
		hillAU = periapsisAU * std::cbrt(planetMassKg / (3.0 * hostMassKg));
	}
	return std::max({ 3.5 * hillAU, 0.08 * semiMajorAxisAU, 0.04 });
}

std::vector<OrbitInterval> BuildForbiddenIntervals(const std::vector<OrbitObstacle> &obstacles, double hostMassKg)
{
	std::vector<OrbitInterval> raw;
	raw.reserve(obstacles.size());

	for (const OrbitObstacle &ob : obstacles) {
		if (ob.isMinorBody || ob.semiMajorAxisAU <= 0.0)
			continue;
		const double e = Clamp(ob.eccentricity, 0.0, 0.95);
		const double q = ob.semiMajorAxisAU * (1.0 - e);
		const double Q = ob.semiMajorAxisAU * (1.0 + e);
		const double margin = ComputeHillExclusionMarginAU(q, ob.semiMajorAxisAU, ob.massKg, hostMassKg);
		raw.push_back({ std::max(0.0, q - margin), Q + margin });
	}

	if (raw.empty())
		return {};

	std::sort(raw.begin(), raw.end(), [](const OrbitInterval &a, const OrbitInterval &b) {
		return a.minAU < b.minAU;
	});

	std::vector<OrbitInterval> merged;
	merged.reserve(raw.size());
	merged.push_back(raw.front());
	for (size_t i = 1; i < raw.size(); ++i) {
		if (raw[i].minAU <= merged.back().maxAU) {
			merged.back().maxAU = std::max(merged.back().maxAU, raw[i].maxAU);
		} else {
			merged.push_back(raw[i]);
		}
	}
	return merged;
}

bool FindBestInnerGap(
	const std::vector<OrbitInterval> &forbidden,
	const std::vector<OrbitObstacle> &obstacles,
	double minBoundAU,
	double maxBoundAU,
	double &outInnerAU,
	double &outOuterAU,
	bool &outIsTerrestrialGasBoundary)
{
	outInnerAU = 0.0;
	outOuterAU = 0.0;
	outIsTerrestrialGasBoundary = false;

	if (maxBoundAU <= minBoundAU)
		return false;

	// Build clear intervals inside [minBoundAU, maxBoundAU]
	std::vector<OrbitInterval> clearGaps;
	double cursor = minBoundAU;
	for (const OrbitInterval &f : forbidden) {
		if (f.maxAU <= cursor)
			continue;
		if (f.minAU >= maxBoundAU)
			break;
		if (f.minAU > cursor) {
			clearGaps.push_back({ cursor, std::min(f.minAU, maxBoundAU) });
		}
		cursor = std::max(cursor, f.maxAU);
	}
	if (cursor < maxBoundAU) {
		clearGaps.push_back({ cursor, maxBoundAU });
	}

	double bestScore = -1.0;
	for (const OrbitInterval &gap : clearGaps) {
		const double width = gap.maxAU - gap.minAU;
		const double mid = 0.5 * (gap.minAU + gap.maxAU);
		const double minRequired = std::max(0.18, 0.14 * mid);
		if (width < minRequired)
			continue;

		bool hasInnerRocky = false;
		bool hasOuterGas = false;
		for (const OrbitObstacle &ob : obstacles) {
			if (ob.isMinorBody)
				continue;
			if (ob.semiMajorAxisAU < gap.minAU && !ob.isGasGiant)
				hasInnerRocky = true;
			if (ob.semiMajorAxisAU > gap.maxAU && ob.isGasGiant)
				hasOuterGas = true;
		}
		const bool isBoundary = hasInnerRocky && hasOuterGas;
		const double score = width * (isBoundary ? 3.0 : 1.0);
		if (score > bestScore) {
			bestScore = score;
			const double beltWidth = Clamp(width * 0.72, 0.15, std::min(1.6, std::max(0.22, 0.55 * mid)));
			outInnerAU = mid - 0.5 * beltWidth;
			outOuterAU = mid + 0.5 * beltWidth;
			outIsTerrestrialGasBoundary = isBoundary;
		}
	}

	return bestScore > 0.0;
}

bool FindOuterKuiperZone(
	const std::vector<OrbitInterval> &forbidden,
	double frostLineAU,
	double maxStableAU,
	double &outInnerAU,
	double &outOuterAU)
{
	outInnerAU = 0.0;
	outOuterAU = 0.0;

	double outermostForbidden = 0.0;
	for (const OrbitInterval &f : forbidden) {
		outermostForbidden = std::max(outermostForbidden, f.maxAU);
	}

	const double startAU = std::max(frostLineAU * 1.6, outermostForbidden);
	const double capAU = std::min(maxStableAU, 65.0);
	const double avail = capAU - startAU;
	if (avail < std::max(1.5, 0.20 * startAU))
		return false;

	const double beltWidth = Clamp(avail * 0.45, 1.5, 16.0);
	outInnerAU = startAU + 0.15 * avail;
	outOuterAU = std::min(capAU - 0.2, outInnerAU + beltWidth);
	return outOuterAU > outInnerAU + 0.5;
}

void GenerateForSystem(StarSystem *sysBase)
{
	if (!sysBase || sysBase->IsInterstellarVoid())
		return;

	StarSystem::GeneratorAPI *system = static_cast<StarSystem::GeneratorAPI *>(sysBase);
	system->ClearAsteroidBelts();

	const SystemPath &path = system->GetPath();
	Uint32 seedInit[5] = {
		uint32_t(system->GetSeed()) ^ 0xA57E201Du,
		uint32_t(path.sectorX),
		uint32_t(path.sectorY),
		uint32_t(path.sectorZ),
		UNIVERSE_SEED
	};
	Random beltRng(seedInit, 5);

	// Canonical Sol Asteroid Belts
	if (path.IsSameSystem(SystemPath(0, 0, 0, 0)) && system->GetName() == "Sol") {
		SystemPath solStarPath = path;
		for (const SystemBody *st : system->GetStars()) {
			if (st) {
				solStarPath = st->GetPath();
				break;
			}
		}

		static const CustomPlanetoidDesc kSolMainPlanetoids[4] = {
			{ "16 Psyche",  2.92, 7200.0, 18.5, RingComposition::METALLIC_PRECIOUS },
			{ "10 Hygiea",  3.14, 6500.0, 16.5, RingComposition::ROCKY_SILICATE },
			{ "3 Juno",     2.67, 5400.0, 14.0, RingComposition::METAL_RICH },
			{ "15 Eunomia", 2.64, 4800.0, 12.5, RingComposition::METAL_RICH }
		};
		AsteroidBelt mainBelt;
		mainBelt.id = 1;
		mainBelt.name = "Sol Main Asteroid Belt";
		mainBelt.beltType = AsteroidBeltType::MAIN_BELT;
		mainBelt.parentStarPath = solStarPath;
		mainBelt.innerRadiusAU = 2.15;
		mainBelt.outerRadiusAU = 3.25;
		mainBelt.thicknessKm = 0.42;
		mainBelt.inclinationRad = 0.032;
		mainBelt.ascendingNodeRad = 1.15;
		mainBelt.opticalDepth = 1.15;
		mainBelt.composition = RingComposition::METAL_RICH;
		mainBelt.reserveGrade = RingReserveGrade::COMMON;
		mainBelt.seed = beltRng.Int32();
		mainBelt.baseColor = AsteroidBelt::ComputeBeltBaseColor(mainBelt.composition, mainBelt.seed);
		PopulateClusters(mainBelt, beltRng, 4, kSolMainPlanetoids);
		system->AddAsteroidBelt(std::move(mainBelt));

		static const CustomPlanetoidDesc kSolKuiperPlanetoids[3] = {
			{ "50000 Quaoar",    43.7, 7500.0, 19.0, RingComposition::ICE_AMMONIA_METHANE },
			{ "90482 Orcus",     39.4, 6200.0, 16.0, RingComposition::ICE_WATER },
			{ "486958 Arrokoth", 44.5, 3200.0, 10.5, RingComposition::ICE_AMMONIA_METHANE }
		};
		AsteroidBelt kuiperBelt;
		kuiperBelt.id = 2;
		kuiperBelt.name = "Kuiper Belt";
		kuiperBelt.beltType = AsteroidBeltType::KUIPER_BELT;
		kuiperBelt.parentStarPath = solStarPath;
		kuiperBelt.innerRadiusAU = 32.0;
		kuiperBelt.outerRadiusAU = 48.0;
		kuiperBelt.thicknessKm = 0.50;
		kuiperBelt.inclinationRad = 0.045;
		kuiperBelt.ascendingNodeRad = 2.45;
		kuiperBelt.opticalDepth = 0.90;
		kuiperBelt.composition = RingComposition::ICE_AMMONIA_METHANE;
		kuiperBelt.reserveGrade = RingReserveGrade::MAJOR;
		kuiperBelt.seed = beltRng.Int32();
		kuiperBelt.baseColor = AsteroidBelt::ComputeBeltBaseColor(kuiperBelt.composition, kuiperBelt.seed);
		PopulateClusters(kuiperBelt, beltRng, 3, kSolKuiperPlanetoids);
		system->AddAsteroidBelt(std::move(kuiperBelt));
		return;
	}

	// Build candidate hosts: all stars + root gravpoint if it has direct planetary children
	std::vector<const SystemBody *> hosts;
	for (const SystemBody *st : system->GetStars()) {
		if (st)
			hosts.push_back(st);
	}
	if (const SystemBody *root = system->GetRootBody().Get()) {
		if (root->GetType() == SystemBody::TYPE_GRAVPOINT) {
			bool hasDirectPlanet = false;
			for (const SystemBody *kid : root->GetChildren()) {
				if (kid && (kid->GetSuperType() == SystemBody::SUPERTYPE_ROCKY_PLANET ||
							kid->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT)) {
					hasDirectPlanet = true;
					break;
				}
			}
			if (hasDirectPlanet)
				hosts.push_back(root);
		}
	}

	const double metallicity = system->GetMetallicity().ToDouble();
	const double humanProx = system->GetHumanProx().ToDouble();
	const double totalPop = system->GetTotalPop().ToDouble();

	uint32_t nextBeltId = 1;
	constexpr size_t MAX_BELTS_PER_SYSTEM = 3;

	for (const SystemBody *host : hosts) {
		if (system->GetAsteroidBelts().size() >= MAX_BELTS_PER_SYSTEM)
			break;

		std::vector<OrbitObstacle> obstacles;
		double maxChildStarOrbMaxAU = 0.0;
		for (const SystemBody *kid : host->GetChildren()) {
			if (!kid)
				continue;
			if (kid->GetSuperType() == SystemBody::SUPERTYPE_STAR) {
				maxChildStarOrbMaxAU = std::max(maxChildStarOrbMaxAU, kid->GetOrbMax());
				continue;
			}
			if (kid->GetSuperType() != SystemBody::SUPERTYPE_ROCKY_PLANET &&
				kid->GetSuperType() != SystemBody::SUPERTYPE_GAS_GIANT) {
				continue;
			}
			OrbitObstacle ob;
			ob.semiMajorAxisAU = kid->GetSemiMajorAxis();
			ob.eccentricity = kid->GetEccentricity();
			ob.massKg = kid->GetMass();
			ob.radiusM = kid->GetRadius();
			ob.isGasGiant = (kid->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT);
			ob.isMinorBody = (kid->GetType() == SystemBody::TYPE_PLANET_ASTEROID) ||
				(ob.massKg < 0.002 * EARTH_MASS) ||
				(ob.radiusM < 600000.0);
			obstacles.push_back(ob);
		}

		if (IsCompactRemnant(host->GetType()) && obstacles.empty())
			continue;

		double hostMassKg = host->GetMass();
		if (host->GetType() == SystemBody::TYPE_GRAVPOINT) {
			hostMassKg = 0.0;
			for (const SystemBody *c : host->GetChildren()) {
				if (c && c->GetSuperType() == SystemBody::SUPERTYPE_STAR)
					hostMassKg += c->GetMass();
			}
		}

		const double lumSolar = GetHostLuminositySolar(host);
		const double frostLineAU = ComputeFrostLineAU(lumSolar);

		double maxStableAU = 65.0;
		if (host->GetParent() && host->GetParent()->GetType() == SystemBody::TYPE_GRAVPOINT && host->GetOrbMin() > 0.0) {
			maxStableAU = std::min(65.0, 0.30 * host->GetOrbMin());
		}

		double minBoundAU = 0.25;
		if (host->GetType() == SystemBody::TYPE_GRAVPOINT) {
			minBoundAU = std::max(0.35, 2.5 * maxChildStarOrbMaxAU);
		} else {
			minBoundAU = std::max(0.25, 15.0 * (host->GetRadius() / AU));
		}

		const std::vector<OrbitInterval> forbidden = BuildForbiddenIntervals(obstacles, hostMassKg);
		const std::string hostPrefix = (hosts.size() > 1 && host->GetType() != SystemBody::TYPE_GRAVPOINT)
			? (host->GetName() + " ")
			: "";

		bool addedInner = false;
		double innerA = 0.0, outerA = 0.0;
		bool isBoundary = false;
		const double innerSearchMaxAU = std::min(maxStableAU, std::max(6.0, frostLineAU * 2.2));
		if (FindBestInnerGap(forbidden, obstacles, minBoundAU, innerSearchMaxAU, innerA, outerA, isBoundary)) {
			const double prob = isBoundary ? ((metallicity > 0.65) ? 1.0 : 0.85) : 0.65;
			if (beltRng.Double() < prob) {
				AsteroidBelt belt;
				belt.id = nextBeltId++;
				belt.name = hostPrefix + "Main Belt";
				belt.beltType = AsteroidBeltType::MAIN_BELT;
				belt.parentStarPath = host->GetPath();
				belt.innerRadiusAU = innerA;
				belt.outerRadiusAU = outerA;
				belt.thicknessKm = beltRng.Double(0.32, 0.48);
				belt.inclinationRad = beltRng.Double(0.0, 0.048);
				belt.ascendingNodeRad = beltRng.Double(0.0, 2.0 * M_PI);
				belt.opticalDepth = beltRng.Double(0.55, 1.45);

				const double midAU = 0.5 * (innerA + outerA);
				const double compRoll = beltRng.Double();
				if (metallicity > 0.72 && compRoll < 0.35) {
					belt.composition = RingComposition::METALLIC_PRECIOUS;
				} else if (metallicity > 0.45 || compRoll < 0.48) {
					belt.composition = RingComposition::METAL_RICH;
				} else if (midAU > frostLineAU * 1.15 && compRoll > 0.72) {
					belt.composition = RingComposition::ICE_WATER;
				} else {
					belt.composition = RingComposition::ROCKY_SILICATE;
				}
				belt.reserveGrade = PickReserveGrade(beltRng, humanProx, totalPop);
				belt.seed = beltRng.Int32();
				belt.baseColor = AsteroidBelt::ComputeBeltBaseColor(belt.composition, belt.seed);
				const int clusterCount = beltRng.Int32(2, 4);
				PopulateClusters(belt, beltRng, clusterCount);
				system->AddAsteroidBelt(std::move(belt));
				addedInner = true;
			}
		}

		if (system->GetAsteroidBelts().size() >= MAX_BELTS_PER_SYSTEM)
			break;

		double kuiperInner = 0.0, kuiperOuter = 0.0;
		if ((!obstacles.empty() || addedInner) &&
			FindOuterKuiperZone(forbidden, frostLineAU, maxStableAU, kuiperInner, kuiperOuter)) {
			if (beltRng.Double() < 0.55) {
				AsteroidBelt belt;
				belt.id = nextBeltId++;
				belt.name = hostPrefix + "Outer Belt";
				belt.beltType = AsteroidBeltType::KUIPER_BELT;
				belt.parentStarPath = host->GetPath();
				belt.innerRadiusAU = kuiperInner;
				belt.outerRadiusAU = kuiperOuter;
				belt.thicknessKm = beltRng.Double(0.38, 0.56);
				belt.inclinationRad = beltRng.Double(0.01, 0.065);
				belt.ascendingNodeRad = beltRng.Double(0.0, 2.0 * M_PI);
				belt.opticalDepth = beltRng.Double(0.45, 1.20);
				belt.composition = (kuiperInner < frostLineAU * 3.0 && beltRng.Double() < 0.45)
					? RingComposition::ICE_WATER
					: RingComposition::ICE_AMMONIA_METHANE;
				belt.reserveGrade = PickReserveGrade(beltRng, humanProx * 0.5, totalPop * 0.5);
				belt.seed = beltRng.Int32();
				belt.baseColor = AsteroidBelt::ComputeBeltBaseColor(belt.composition, belt.seed);
				const int clusterCount = beltRng.Int32(2, 4);
				PopulateClusters(belt, beltRng, clusterCount);
				system->AddAsteroidBelt(std::move(belt));
			}
		}
	}
}

} // namespace AsteroidBeltGen
