// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "BeltClusterBody.h"

#include "Game.h"
#include "GameSaveError.h"
#include "Json.h"
#include "Pi.h"
#include "Space.h"
#include "galaxy/StarSystem.h"

BeltClusterBody::BeltClusterBody(const AsteroidBelt &belt, const BeltCluster &cluster) :
	Body(),
	m_beltId(belt.id),
	m_clusterId(cluster.id),
	m_beltName(belt.name),
	m_beltType(belt.beltType),
	m_composition(cluster.composition),
	m_reserveGrade(cluster.reserveGrade),
	m_radiusAU(cluster.radiusAU),
	m_anchorRadiusM(cluster.anchorRadiusM),
	m_clusterRadiusM(cluster.clusterRadiusKm * 1000.0)
{
	SetLabel(cluster.name);
	SetPhysRadius(m_anchorRadiusM);
	SetClipRadius(std::max(m_anchorRadiusM * 2.0, m_clusterRadiusM));
}

BeltClusterBody::BeltClusterBody(const Json &jsonObj, Space *space) :
	Body(jsonObj, space)
{
	try {
		const Json &obj = jsonObj["belt_cluster"];
		m_beltId = obj.value("belt_id", uint32_t(0));
		m_clusterId = obj.value("cluster_id", uint32_t(0));
		m_beltName = obj.value("belt_name", std::string());
		m_beltType = static_cast<AsteroidBeltType>(obj.value("belt_type", uint8_t(0)));
		m_composition = static_cast<RingComposition>(obj.value("composition", uint8_t(2)));
		m_reserveGrade = static_cast<RingReserveGrade>(obj.value("reserve_grade", uint8_t(2)));
		m_radiusAU = obj.value("radius_au", 0.0);
		m_anchorRadiusM = obj.value("anchor_radius_m", 3500.0);
		m_clusterRadiusM = obj.value("cluster_radius_m", 14000.0);
		SetPhysRadius(m_anchorRadiusM);
		SetClipRadius(std::max(m_anchorRadiusM * 2.0, m_clusterRadiusM));
		m_oldPos = GetPosition();
	} catch (Json::type_error &) {
		throw SavedGameCorruptException();
	}
}

void BeltClusterBody::SaveToJson(Json &jsonObj, Space *space)
{
	Body::SaveToJson(jsonObj, space);

	Json obj = Json::object();
	obj["belt_id"] = m_beltId;
	obj["cluster_id"] = m_clusterId;
	obj["belt_name"] = m_beltName;
	obj["belt_type"] = static_cast<uint8_t>(m_beltType);
	obj["composition"] = static_cast<uint8_t>(m_composition);
	obj["reserve_grade"] = static_cast<uint8_t>(m_reserveGrade);
	obj["radius_au"] = m_radiusAU;
	obj["anchor_radius_m"] = m_anchorRadiusM;
	obj["cluster_radius_m"] = m_clusterRadiusM;
	jsonObj["belt_cluster"] = obj;
}

void BeltClusterBody::SyncFromCluster(const AsteroidBelt &belt, const BeltCluster &cluster)
{
	SetLabel(cluster.name);
	m_beltName = belt.name;
	m_beltType = belt.beltType;
	m_composition = cluster.composition;
	m_reserveGrade = cluster.reserveGrade;
	m_radiusAU = cluster.radiusAU;
	m_anchorRadiusM = cluster.anchorRadiusM;
	m_clusterRadiusM = cluster.clusterRadiusKm * 1000.0;
	SetPhysRadius(m_anchorRadiusM);
	SetClipRadius(std::max(m_anchorRadiusM * 2.0, m_clusterRadiusM));
}

void BeltClusterBody::SetOrbitalState(const vector3d &pos, const vector3d &vel, bool snap)
{
	m_oldPos = snap ? pos : GetPosition();
	SetPosition(pos);
	m_vel = vel;
	if (snap) {
		UpdateInterpTransform(1.0);
	}
}

void BeltClusterBody::TimeStepUpdate(const float timeStep)
{
	if (!Pi::game || !Pi::game->GetSpace() || !Pi::game->GetSpace()->GetStarSystem())
		return;

	const StarSystem *sys = Pi::game->GetSpace()->GetStarSystem().Get();
	const double t = Pi::game->GetTime();
	for (const AsteroidBelt &belt : sys->GetAsteroidBelts()) {
		if (belt.id != m_beltId)
			continue;
		for (const BeltCluster &cl : belt.clusters) {
			if (cl.id != m_clusterId)
				continue;
			const double hostMassKg = AsteroidBelt::ResolveHostMassKg(sys, belt);
			SetOrbitalState(
				belt.GetClusterPosInHostFrame(cl, t, hostMassKg),
				belt.GetClusterVelInHostFrame(cl, t, hostMassKg),
				false);
			return;
		}
	}
}
