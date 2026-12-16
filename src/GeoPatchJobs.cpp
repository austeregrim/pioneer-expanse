// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "GeoPatchJobs.h"

#include "GeoSphere.h"
#include "MathUtil.h"
#include "perlin.h"
#include "profiler/Profiler.h"

#include <algorithm>
#include <cmath>

inline void setColour(Color3ub &r, const vector3d &v)
{
	r.r = static_cast<unsigned char>(Clamp(v.x * 255.0, 0.0, 255.0));
	r.g = static_cast<unsigned char>(Clamp(v.y * 255.0, 0.0, 255.0));
	r.b = static_cast<unsigned char>(Clamp(v.z * 255.0, 0.0, 255.0));
}

static void ComputeBorderRawShoreGradients(
	const Terrain *pTerrain,
	const vector3d *unitVerts,
	double *borderShore,
	float *borderRawGrad,
	const int borderedEdgeLen)
{
	const int numBorderedVerts = borderedEdgeLen * borderedEdgeLen;
	pTerrain->GetShoreField(unitVerts, borderShore, numBorderedVerts);
	const double planetRad = std::max(pTerrain->GetPlanetRadius(), 1.0);

	std::fill_n(borderRawGrad, numBorderedVerts, 0.0f);
	for (int gy = 1; gy < borderedEdgeLen - 1; ++gy) {
		for (int gx = 1; gx < borderedEdgeLen - 1; ++gx) {
			const int idx = gx + gy * borderedEdgeLen;
			const double spanX = std::max(1e-3, (unitVerts[idx + 1] - unitVerts[idx - 1]).Length() * planetRad);
			const double spanY = std::max(1e-3, (unitVerts[idx + borderedEdgeLen] - unitVerts[idx - borderedEdgeLen]).Length() * planetRad);
			const double dsdx = (borderShore[idx + 1] - borderShore[idx - 1]) / spanX;
			const double dsdy = (borderShore[idx + borderedEdgeLen] - borderShore[idx - borderedEdgeLen]) / spanY;
			borderRawGrad[idx] = float(std::hypot(dsdx, dsdy));
		}
	}
}

static float EvaluateVertexShoreAndColor(
	const Terrain *pTerrain,
	const bool hasWater,
	const double *borderShore,
	const float *borderRawGrad,
	const int bx,
	const int by,
	const int borderedEdgeLen,
	const double cellSpanM,
	const vector3d &p,
	const double height,
	const vector3d &n,
	Color3ub &outCol)
{
	if (!hasWater) {
		setColour(outCol, pTerrain->GetColor(p, height, n));
		return 1000.0f;
	}

	static constexpr float kKernel[3][3] = {
		{ 1.0f / 16.0f, 2.0f / 16.0f, 1.0f / 16.0f },
		{ 2.0f / 16.0f, 4.0f / 16.0f, 2.0f / 16.0f },
		{ 1.0f / 16.0f, 2.0f / 16.0f, 1.0f / 16.0f }
	};
	double smoothedGrad = 0.0;
	for (int ky = -1; ky <= 1; ++ky) {
		for (int kx = -1; kx <= 1; ++kx) {
			smoothedGrad += double(borderRawGrad[(bx + kx) + (by + ky) * borderedEdgeLen]) * double(kKernel[ky + 1][kx + 1]);
		}
	}

	double s = borderShore[bx + by * borderedEdgeLen];
	// Guarantee strict sign agreement with terrain height > 0 while preserving smooth magnitude
	if (height > 0.0 && s <= 0.0) {
		s = 1e-9;
	} else if (height <= 0.0 && s > 0.0) {
		s = -1e-9;
	}

	constexpr double kMaxShoreDistM = 50000.0;
	const double denom = std::max({ smoothedGrad, std::abs(s) / kMaxShoreDistM, 1e-15 });
	float distM = float(Clamp(s / denom, -kMaxShoreDistM, kMaxShoreDistM));

	vector3d rawCol = pTerrain->GetColor(p, height, n);
	if (height <= 0.0) {
		// Polar sea ice has high red channel (rawCol.x -> 0.85..0.95), whereas liquid ocean has rawCol.x == 0.0
		const double seaIceT = Clamp((rawCol.x - 0.15) / 0.60, 0.0, 1.0);
		if (seaIceT > 0.01) {
			distM = float(MathUtil::mix(double(distM), 120.0, seaIceT));
		} else {
			bool nearLand = (distM > -200.0f);
			if (!nearLand) {
				for (int ky = -1; ky <= 1 && !nearLand; ++ky) {
					for (int kx = -1; kx <= 1; ++kx) {
						if (borderShore[(bx + kx) + (by + ky) * borderedEdgeLen] > 0.0) {
							nearLand = true;
							break;
						}
					}
				}
			}
			if (nearLand) {
				// Prevent dark ocean blue bleeding onto coastal land triangles while avoiding
				// a wide yellow sand fringe at coarse orbital LODs.
				const double orbitalT = Clamp((cellSpanM - 80.0) / 400.0, 0.0, 1.0);
				const double coastH = MathUtil::mix(1e-6, 35.0 / std::max(pTerrain->GetPlanetRadius(), 1.0), orbitalT);
				rawCol = pTerrain->GetColor(p, coastH, n);
			}
		}
	}

	setColour(outCol, rawCol);
	return distM;
}

// in patch surface coords, [0,1]
inline vector3d GetSpherePoint(const vector3d &v0, const vector3d &v1, const vector3d &v2, const vector3d &v3, const double x, const double y)
{
	return (v0 + x * (1.0 - y) * (v1 - v0) + x * y * (v2 - v0) + (1.0 - x) * y * (v3 - v0)).Normalized();
}

// ********************************************************************************
// Overloaded PureJob class to handle generating the mesh for each patch
// ********************************************************************************

// Generates full-detail vertices, and also non-edge normals and colors
void SSingleSplitRequest::GenerateMesh() const
{
	PROFILE_SCOPED()
	const int borderedEdgeLen = edgeLen + (BORDER_SIZE * 2);
	const int numBorderedVerts = borderedEdgeLen * borderedEdgeLen;

	// generate heights plus a 1 unit border
	vector3d *fill_verts = borderVertexs.get();
	for (int y = -BORDER_SIZE; y < borderedEdgeLen - BORDER_SIZE; y++) {
		const double yfrac = double(y) * fracStep;
		for (int x = -BORDER_SIZE; x < borderedEdgeLen - BORDER_SIZE; x++) {
			const double xfrac = double(x) * fracStep;
			const vector3d p = GetSpherePoint(v0, v1, v2, v3, xfrac, yfrac);
			*(fill_verts++) = p;
		}
	}

	vector3d *vrts = borderVertexs.get();
	double *bhts = borderHeights.get();
	pTerrain->GetHeights(vrts, bhts, numBorderedVerts);

	const bool hasWater = (pTerrain->GetSurfaceEffects() & Terrain::EFFECT_WATER) != 0;
	if (hasWater) {
		ComputeBorderRawShoreGradients(pTerrain.Get(), vrts, borderShore.get(), borderRawGrad.get(), borderedEdgeLen);
	}

	for (int iHeights = 0; iHeights < numBorderedVerts; iHeights++)
	{
		vrts[iHeights] *= (bhts[iHeights] + 1.0);
	}

	// Generate normals, colors & shoreline distances for non-edge vertices since they never change
	Color3ub *col = colors;
	vector3f *nrm = normals;
	double *hts = heights;
	float *sd = shoreDists;
	TerrainVertexProvenance *prv = provenance;
	vrts = borderVertexs.get();
	for (int y = BORDER_SIZE; y < borderedEdgeLen - BORDER_SIZE; y++) {
		for (int x = BORDER_SIZE; x < borderedEdgeLen - BORDER_SIZE; x++) {
			// height
			const double height = borderHeights[x + y * borderedEdgeLen];
			assert(hts != &heights[edgeLen * edgeLen]);
			*(hts++) = height;

			// normal
			const vector3d &x1 = vrts[(x - 1) + y * borderedEdgeLen];
			const vector3d &x2 = vrts[(x + 1) + y * borderedEdgeLen];
			const vector3d &y1 = vrts[x + (y - 1) * borderedEdgeLen];
			const vector3d &y2 = vrts[x + (y + 1) * borderedEdgeLen];
			const vector3d n = ((x2 - x1).Cross(y2 - y1)).Normalized();
			assert(nrm != &normals[edgeLen * edgeLen]);
			*(nrm++) = vector3f(n);

			// color & 32-bit signed shoreline distance
			const double cellSpanM = 0.25 * ((x2 - x1).Length() + (y2 - y1).Length()) * pTerrain->GetPlanetRadius();
			const vector3d p = GetSpherePoint(v0, v1, v2, v3, (x - BORDER_SIZE) * fracStep, (y - BORDER_SIZE) * fracStep);
			assert(col != &colors[edgeLen * edgeLen]);
			assert(sd != &shoreDists[edgeLen * edgeLen]);
			*(sd++) = EvaluateVertexShoreAndColor(
				pTerrain.Get(), hasWater, borderShore.get(), borderRawGrad.get(),
				x, y, borderedEdgeLen, cellSpanM, p, height, n, *col);
			++col;
			*(prv++) = pTerrain->GetVertexProvenance(p, height, n);
		}
	}
	assert(hts == &heights[edgeLen * edgeLen]);
	assert(nrm == &normals[edgeLen * edgeLen]);
	assert(col == &colors[edgeLen * edgeLen]);
	assert(sd == &shoreDists[edgeLen * edgeLen]);
}

// ********************************************************************************
// Overloaded PureJob class to handle generating the mesh for each patch
// ********************************************************************************
void SinglePatchJob::OnFinish() // runs in primary thread of the context
{
	GeoSphere::OnAddSingleSplitResult(mData->instanceId, mpResults);
	mpResults = nullptr;
	BasePatchJob::OnFinish();
}

void SinglePatchJob::OnRun() // RUNS IN ANOTHER THREAD!! MUST BE THREAD SAFE!
{
	PROFILE_SCOPED()
	BasePatchJob::OnRun();

	const SSingleSplitRequest &srd = *mData;

	// fill out the data
	mData->GenerateMesh();

	// add this patches data
	SSingleSplitResult *sr = new SSingleSplitResult(srd.patchID.GetPatchFaceIdx(), srd.depth);
	sr->addResult(srd.heights, srd.normals, srd.colors, srd.shoreDists, srd.provenance,
		srd.v0, srd.v1, srd.v2, srd.v3,
		srd.patchID.NextPatchID(srd.depth + 1, 0));
	// store the result
	mpResults = sr;
}

SinglePatchJob::~SinglePatchJob()
{
	if (mpResults) {
		mpResults->OnCancel();
		delete mpResults;
		mpResults = nullptr;
	}
}

// ********************************************************************************
// Overloaded PureJob class to handle generating the mesh for each patch
// ********************************************************************************
void QuadPatchJob::OnFinish() // runs in primary thread of the context
{
	GeoSphere::OnAddQuadSplitResult(mData->instanceId, mpResults);
	mpResults = nullptr;
	BasePatchJob::OnFinish();
}

void QuadPatchJob::OnRun() // RUNS IN ANOTHER THREAD!! MUST BE THREAD SAFE!
{
	PROFILE_SCOPED()
	BasePatchJob::OnRun();

	const SQuadSplitRequest &srd = *mData;

	mData->GenerateBorderedData();

	const vector3d v01 = (srd.v0 + srd.v1).Normalized();
	const vector3d v12 = (srd.v1 + srd.v2).Normalized();
	const vector3d v23 = (srd.v2 + srd.v3).Normalized();
	const vector3d v30 = (srd.v3 + srd.v0).Normalized();
	const vector3d cn = (srd.centroid).Normalized();
	const vector3d vecs[4][4] = {
		{ srd.v0, v01, cn, v30 },
		{ v01, srd.v1, v12, cn },
		{ cn, v12, srd.v2, v23 },
		{ v30, cn, v23, srd.v3 }
	};

	const int borderedEdgeLen = (srd.edgeLen * 2) + (BORDER_SIZE * 2) - 1;
	const int offxy[4][2] = {
		{ 0, 0 },
		{ srd.edgeLen - 1, 0 },
		{ srd.edgeLen - 1, srd.edgeLen - 1 },
		{ 0, srd.edgeLen - 1 }
	};

	SQuadSplitResult *sr = new SQuadSplitResult(srd.patchID.GetPatchFaceIdx(), srd.depth);
	for (int i = 0; i < 4; i++) {
		// fill out the data
		mData->GenerateSubPatchData(i,
			vecs[i][0], vecs[i][1], vecs[i][2], vecs[i][3],
			srd.edgeLen, offxy[i][0], offxy[i][1],
			borderedEdgeLen);

		// add this patches data
		sr->addResult(i, srd.heights[i], srd.normals[i], srd.colors[i], srd.shoreDists[i], srd.provenance[i],
			vecs[i][0], vecs[i][1], vecs[i][2], vecs[i][3],
			srd.patchID.NextPatchID(srd.depth + 1, i));
	}
	mpResults = sr;
}

QuadPatchJob::~QuadPatchJob()
{
	if (mpResults) {
		mpResults->OnCancel();
		delete mpResults;
		mpResults = NULL;
	}
}

// Generates full-detail vertices, and also non-edge normals and colors
void SQuadSplitRequest::GenerateBorderedData() const
{
	PROFILE_SCOPED()
	const int borderedEdgeLen = (edgeLen * 2) + (BORDER_SIZE * 2) - 1;
	const int numBorderedVerts = borderedEdgeLen * borderedEdgeLen;

	// generate heights plus a N=BORDER_SIZE unit border
	vector3d *fill_verts = borderVertexs.get();
	for (int y = -BORDER_SIZE; y < (borderedEdgeLen - BORDER_SIZE); y++) {
		const double yfrac = double(y) * (fracStep * 0.5);
		for (int x = -BORDER_SIZE; x < (borderedEdgeLen - BORDER_SIZE); x++) {
			const double xfrac = double(x) * (fracStep * 0.5);
			const vector3d p = GetSpherePoint(v0, v1, v2, v3, xfrac, yfrac);
			*(fill_verts++) = p;
		}
	}

	vector3d *vrts = borderVertexs.get();
	double *bhts = borderHeights.get();
	pTerrain->GetHeights(vrts, bhts, numBorderedVerts);

	if ((pTerrain->GetSurfaceEffects() & Terrain::EFFECT_WATER) != 0) {
		ComputeBorderRawShoreGradients(pTerrain.Get(), vrts, borderShore.get(), borderRawGrad.get(), borderedEdgeLen);
	}

	for (int iHeights = 0; iHeights < numBorderedVerts; iHeights++) {
		vrts[iHeights] *= (bhts[iHeights] + 1.0);
	}
}

void SQuadSplitRequest::GenerateSubPatchData(
	const int quadrantIndex,
	const vector3d &v0,
	const vector3d &v1,
	const vector3d &v2,
	const vector3d &v3,
	const int edgeLen,
	const int xoff,
	const int yoff,
	const int borderedEdgeLen) const
{
	PROFILE_SCOPED()
	// Generate normals & colors for vertices
	vector3d *vrts = borderVertexs.get();
	Color3ub *col = colors[quadrantIndex];
	vector3f *nrm = normals[quadrantIndex];
	double *hts = heights[quadrantIndex];
	float *sd = shoreDists[quadrantIndex];
	TerrainVertexProvenance *prv = provenance[quadrantIndex];
	const bool hasWater = (pTerrain->GetSurfaceEffects() & Terrain::EFFECT_WATER) != 0;

	// step over the small square
	for (int y = 0; y < edgeLen; y++) {
		const int by = (y + BORDER_SIZE) + yoff;
		for (int x = 0; x < edgeLen; x++) {
			const int bx = (x + BORDER_SIZE) + xoff;

			// height
			const double height = borderHeights[bx + (by * borderedEdgeLen)];
			assert(hts != &heights[quadrantIndex][edgeLen * edgeLen]);
			*(hts++) = height;

			// normal
			const vector3d &x1 = vrts[(bx - 1) + (by * borderedEdgeLen)];
			const vector3d &x2 = vrts[(bx + 1) + (by * borderedEdgeLen)];
			const vector3d &y1 = vrts[bx + ((by - 1) * borderedEdgeLen)];
			const vector3d &y2 = vrts[bx + ((by + 1) * borderedEdgeLen)];
			const vector3d n = ((x2 - x1).Cross(y2 - y1)).Normalized();
			assert(nrm != &normals[quadrantIndex][edgeLen * edgeLen]);
			*(nrm++) = vector3f(n);

			// color & 32-bit signed shoreline distance
			const double cellSpanM = 0.25 * ((x2 - x1).Length() + (y2 - y1).Length()) * pTerrain->GetPlanetRadius();
			const vector3d p = GetSpherePoint(v0, v1, v2, v3, x * fracStep, y * fracStep);
			assert(col != &colors[quadrantIndex][edgeLen * edgeLen]);
			assert(sd != &shoreDists[quadrantIndex][edgeLen * edgeLen]);
			*(sd++) = EvaluateVertexShoreAndColor(
				pTerrain.Get(), hasWater, borderShore.get(), borderRawGrad.get(),
				bx, by, borderedEdgeLen, cellSpanM, p, height, n, *col);
			++col;
			*(prv++) = pTerrain->GetVertexProvenance(p, height, n);
		}
	}
	assert(hts == &heights[quadrantIndex][edgeLen * edgeLen]);
	assert(nrm == &normals[quadrantIndex][edgeLen * edgeLen]);
	assert(col == &colors[quadrantIndex][edgeLen * edgeLen]);
	assert(sd == &shoreDists[quadrantIndex][edgeLen * edgeLen]);
}
