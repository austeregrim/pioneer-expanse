// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _BELTCLUSTERBODY_H
#define _BELTCLUSTERBODY_H

#include "Body.h"
#include "galaxy/AsteroidBelt.h"

class BeltClusterBody : public Body {
public:
	OBJDEF(BeltClusterBody, Body, BELTCLUSTER);
	BeltClusterBody() = delete;
	BeltClusterBody(const AsteroidBelt &belt, const BeltCluster &cluster);
	BeltClusterBody(const Json &jsonObj, Space *space);
	~BeltClusterBody() override = default;

	double GetMass() const override { return 0.0; }
	vector3d GetVelocity() const override { return m_vel; }
	void SetOrbitalState(const vector3d &pos, const vector3d &vel, bool snap = false);
	void TimeStepUpdate(const float timeStep) override;
	void Render(Graphics::Renderer *, const Camera *, const vector3d &, const matrix4x4d &) override {}
	void UpdateInterpTransform(double alpha) override
	{
		m_interpPos = alpha * GetPosition() + (1.0 - alpha) * m_oldPos;
		m_interpOrient = GetOrient();
	}

	uint32_t GetBeltId() const { return m_beltId; }
	uint32_t GetClusterId() const { return m_clusterId; }
	const std::string &GetBeltName() const { return m_beltName; }
	AsteroidBeltType GetBeltType() const { return m_beltType; }
	RingComposition GetComposition() const { return m_composition; }
	RingReserveGrade GetReserveGrade() const { return m_reserveGrade; }
	double GetRadiusAU() const { return m_radiusAU; }
	double GetAnchorRadiusM() const { return m_anchorRadiusM; }
	double GetClusterRadiusM() const { return m_clusterRadiusM; }
	void SyncFromCluster(const AsteroidBelt &belt, const BeltCluster &cluster);

protected:
	void SaveToJson(Json &jsonObj, Space *space) override;

private:
	uint32_t m_beltId = 0;
	uint32_t m_clusterId = 0;
	std::string m_beltName;
	AsteroidBeltType m_beltType = AsteroidBeltType::MAIN_BELT;
	RingComposition m_composition = RingComposition::ROCKY_SILICATE;
	RingReserveGrade m_reserveGrade = RingReserveGrade::COMMON;
	double m_radiusAU = 0.0;
	double m_anchorRadiusM = 3500.0;
	double m_clusterRadiusM = 14000.0;
	vector3d m_vel = vector3d::Zero;
	vector3d m_oldPos = vector3d::Zero;
};

#endif /* _BELTCLUSTERBODY_H */
