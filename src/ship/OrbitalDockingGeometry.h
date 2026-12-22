// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _ORBITALDOCKINGGEOMETRY_H
#define _ORBITALDOCKINGGEOMETRY_H

#include "matrix3x3.h"
#include "vector3.h"

/**
 * Compute a deterministic 2-stage detour in station-local coordinates if the
 * straight path from p0Local to p1Local intersects an orbital station's disc/ring
 * envelope, while leaving front approaches and open airlock cones unobstructed.
 */
bool ComputeOrbitalStationDetourLocal(
	const vector3d &p0Local,
	const vector3d &p1Local,
	const vector3d &portPos,
	const vector3d &corridorDir,
	const vector3d &fallbackRadialDir,
	double stationClipRadius,
	vector3d &outDetourLocal);

/**
 * Determine whether a vessel is safely aligned inside the front corridor cone
 * with low lateral velocity so it may skip APPROACH1 and proceed directly to APPROACH2.
 */
bool CanSkipOrbitalApproach1(
	double axialDist,
	double lateralDist,
	double lateralSpeed,
	double relSpeed);

struct OrbitalCorridorGuidance {
	vector3d desiredVelInStation;
	double fwdSpeed;
	bool resetToApproach1;
	bool readyForDockingSequence;
};

/**
 * Compute alignment-gated, critically damped final corridor ingress guidance in
 * station-local coordinates for orbital starports.
 */
OrbitalCorridorGuidance ComputeOrbitalCorridorGuidance(
	const vector3d &shipPosInStation,
	const vector3d &portPos,
	const vector3d &corridorDir,
	const vector3d &desiredLateralOffset,
	double baseForwardSpeed,
	double trafficSpeedMult,
	double lateralAccel,
	double forwardDecel,
	double noseErrRad,
	double rollErrRad,
	bool manualDocking,
	double timeStep = 0.0);

struct SupercruiseDropResult {
	vector3d position;
	matrix3x3d orient;
	bool preservedApproachVector;
};

/**
 * Construct an orthonormal orientation matrix facing forwardDir (-Z) while
 * preserving the caller's cockpit upHint as closely as possible.
 */
matrix3x3d BuildDropOrientPreservingUp(
	const vector3d &forwardDir,
	const vector3d &upHint);

/**
 * Compute orbital station Supercruise drop-in pose preserving the ship's exact
 * Supercruise approach vector and orientation whenever approaching within 60 degrees.
 */
SupercruiseDropResult ComputeOrbitalStationDropIn(
	const vector3d &stationPos,
	const vector3d &shipPos,
	const matrix3x3d &shipOrient,
	double safeDropDist,
	double minClearDist);

/**
 * Compute surface starport Supercruise drop-in pose preserving the ship's exact
 * Supercruise glide angle and roll, lifting only below minElevationSin if needed.
 */
SupercruiseDropResult ComputeSurfaceStationDropIn(
	const vector3d &stationPos,
	const vector3d &upDir,
	const vector3d &shipPos,
	const matrix3x3d &shipOrient,
	double safeDropDist,
	double minElevationSin = 0.25);

enum class SupercruiseTargetKind {
	Station,
	ShipOrCloud,
	TerrainBody,
	Waypoint
};

/**
 * Minimum distance (m) beyond which AI ships engage Supercruise instead of
 * remaining in sublight flight, matching player drop-in / docking envelopes.
 */
double ComputeSupercruiseMinEngageDist(
	SupercruiseTargetKind kind,
	bool targetInSupercruise);

/**
 * Alignment check for safe Supercruise station drop-in, matching player
 * Supercruise Assist (within ~10 deg nose alignment or <= 25 km proximity).
 */
bool IsAlignedForStationSupercruiseDrop(
	const vector3d &shipFwd,
	const vector3d &relToStation,
	double distToStation);

/**
 * Compute same-direction corridor follow speed multiplier [0.0, 1.0].
 * Ships laterally clear of our flight lane (or parked in the outer holding queue)
 * never block centerline corridor traffic.
 */
double ComputeSameDirectionCorridorYield(
	double axialAheadDist,
	double lateralSep,
	double myRadius,
	double otherRadius,
	bool otherIsHoldingQueue);

/**
 * Arrival distance threshold (m) for AICmdFlyTo so high time-accel steps do
 * not terminate tens of kilometers early while still converging cleanly at 1x.
 */
double ComputeFlyToArrivalThreshold(
	double minAccel,
	double timestep,
	bool nearStation);

/**
 * Scale an AI/docking timeout by timestep during high time-accel so multi-second
 * simulation steps still allow a reasonable number of frames to elapse.
 */
double ComputeHighAccelTimeout(
	double baseTimeoutSec,
	double timestep,
	double minStepCount);

/**
 * Radial terrain-escape speed (m/s) when a ship is below local terrain/feature
 * height so high time-accel steps clear terrain in 1-2 steps instead of crawling.
 */
double ComputeHighAccelEscapeSpeed(
	double deficitMeters,
	double timestep);

/**
 * Completion condition for AICmdFlyTo when m_endvel > 0.0 (tangent/detour).
 * At high time-accel, maxStepSpeed prevents overshoot, so also complete when
 * within 2x arrivalThreshold. Never completes while a station detour is active.
 */
bool ShouldCompleteFlyToWithEndVel(
	bool stationDetourActive,
	double alignDot,
	double targdist,
	double arrivalThreshold,
	double timestep);

/**
 * Mass-lock radius (m) around a space station, expanding beyond baseMassLockDist
 * for large orbital stations so ships cannot charge FSD inside the outer ring.
 */
double ComputeStationMassLockRadius(
	double stationClipRadius,
	double baseMassLockDist);

/**
 * Sub-light forward exit momentum (m/s) after Supercruise disengage.
 * Preserves manual player drop-in speed while preventing NPC / auto-docking
 * ships from tunneling into stations under high time acceleration.
 */
double ComputeSupercruiseExitSpeed(
	bool isPlayer,
	bool autoDocking,
	bool isStationTarget,
	double baseExitSpeed,
	double timeStep);

/**
 * Redirects desiredDir around an orbital station's collision envelope when the
 * forward ray within lookaheadDist enters (stationClipRadius + shipClipRadius + 400m).
 * Returns true and writes outSafeDir when redirected.
 */
bool ComputeStationEscapeDirection(
	const vector3d &shipPos,
	const vector3d &stationPos,
	double stationClipRadius,
	double shipClipRadius,
	const vector3d &desiredDir,
	double lookaheadDist,
	vector3d &outSafeDir);

/**
 * Sub-stepped RK4 integrator for orbital gravity, rotating-frame Coriolis/centrifugal,
 * atmospheric drag, and constant thrust acceleration over large time steps.
 */
void IntegrateGravityStepRK4(
	vector3d &pos,
	vector3d &vel,
	const vector3d &thrustAccel,
	double gm,
	bool isRotFrame,
	double frameAngSpeed,
	double dragRatePerSec,
	double totalDt,
	double maxSubDt = 4.0);

/**
 * Compute a safe circular parking-orbit radius outside terrain, rotating frame,
 * and planetary FSD mass-lock altitude while staying well inside the non-rotating frame.
 */
double ComputeSafeParkingOrbitRadius(
	double physRadius,
	double maxFeatureRadius,
	double rotFrameRadius,
	double nonRotFrameRadius,
	double massLockAlt);

/**
 * Determine whether a holding ship should yield corridor claim priority to another
 * holding ship of larger size, with strict readiness and anti-starvation guarantees.
 */
bool ShouldYieldInOrbitalHoldingQueue(
	bool otherReadyToClaim,
	bool otherIsLarge,
	double otherSize,
	double otherWaitSec,
	bool selfIsLarge,
	double selfSize,
	double selfWaitSec);

/**
 * Combined orbital docking approach progress metric (axial + lateral distance),
 * ensuring pure lateral centering counts as steady forward progress.
 */
double ComputeOrbitalDockProgressMetric(
	double axialDist,
	double offAxisDist);

/**
 * Compute a bounded interior docking/undocking stage duration (s), preventing
 * zero/NaN stalls or multi-day animations from cross-frame coordinates.
 */
double ComputeBoundedDockAnimDuration(
	double stageLengthMeters,
	double averageVelocityMps);

/**
 * Check that a captured docking/undocking animation starting offset is finite
 * and within the station's local envelope (not a cross-frame coordinate).
 */
bool IsDockAnimFromPosValid(
	const vector3d &fromPos,
	double stationClipRadius);

#endif /* _ORBITALDOCKINGGEOMETRY_H */
