// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "GeoPatchContext.h"

#include "Pi.h"
#include "graphics/Graphics.h"
#include "graphics/Renderer.h"
#include "utils.h"

#include "perlin.h"
#include "vcacheopt/vcacheopt.h"
#include <algorithm>
#include <cstddef>
#include <deque>

void GeoPatchContext::GenerateIndices()
{
	const int numQuads = (m_edgeLen - 1) * (m_edgeLen - 1);
	const int tri_count = numQuads * 2;
	std::vector<Uint32> pl_short(size_t(tri_count) * 3, 0);

	Output("GenerateIndices: edgeLen = %i, triangles count = %i, mid indexes = %i, hi edges = %i\n", m_edgeLen, tri_count, VBO_COUNT_MID_IDX(), VBO_COUNT_HI_EDGE());

	// Checkerboard alternating quad diagonals eliminate directional sawtooth bias on circular crater rims and ridges.
	Uint32 *idx = &pl_short[0];
	for (int x = 0; x < m_edgeLen - 1; x++) {
		for (int y = 0; y < m_edgeLen - 1; y++) {
			const Uint32 v00 = Uint32(x + m_edgeLen * y);
			const Uint32 v10 = Uint32((x + 1) + m_edgeLen * y);
			const Uint32 v01 = Uint32(x + m_edgeLen * (y + 1));
			const Uint32 v11 = Uint32((x + 1) + m_edgeLen * (y + 1));
			if (((x + y) & 1) == 0) {
				// 1st tri
				idx[0] = v00;
				idx[1] = v10;
				idx[2] = v01;
				idx += 3;

				// 2nd tri
				idx[0] = v10;
				idx[1] = v11;
				idx[2] = v01;
				idx += 3;
			} else {
				// 1st tri
				idx[0] = v00;
				idx[1] = v10;
				idx[2] = v11;
				idx += 3;

				// 2nd tri
				idx[0] = v00;
				idx[1] = v11;
				idx[2] = v01;
				idx += 3;
			}
		}
	}
	// Optimize vertex cache ordering and upload to GPU index buffer
	{
		VertexCacheOptimizerUInt vco;
#ifndef NDEBUG
		VertexCacheOptimizerUInt::Result res = vco.Optimize(&pl_short[0], tri_count);
		assert(0 == res);
#else
		vco.Optimize(&pl_short[0], tri_count);
#endif
		//create buffer & copy
		m_indices.Reset(Pi::renderer->CreateIndexBuffer(pl_short.size(), Graphics::BUFFER_USAGE_STATIC));
		Uint32 *idxPtr = m_indices->Map(Graphics::BUFFER_MAP_WRITE);
		for (Uint32 j = 0; j < pl_short.size(); j++) {
			idxPtr[j] = pl_short[j];
		}
		m_indices->Unmap();
	}

	// Build two water-tight coarse interior grids (4x4 and 8x8 quads per cube face) for progressive low-poly load-in
	const int inner = m_edgeLen - 3;
	static constexpr int kCoarseDivs[2] = { 4, 8 };
	for (int lvl = 0; lvl < 2; ++lvl) {
		const int divs = std::min(kCoarseDivs[lvl], std::max(1, inner));
		const int step = std::max(1, inner / divs);
		const int effDivs = std::max(1, inner / step);
		const int cTris = effDivs * effDivs * 2;
		std::vector<Uint32> cIdx(size_t(cTris) * 3, 0);
		Uint32 *dst = cIdx.data();
		for (int gx = 0; gx < effDivs; ++gx) {
			const int x0 = 1 + gx * step;
			const int x1 = (gx + 1 == effDivs) ? (m_edgeLen - 2) : (x0 + step);
			for (int gy = 0; gy < effDivs; ++gy) {
				const int y0 = 1 + gy * step;
				const int y1 = (gy + 1 == effDivs) ? (m_edgeLen - 2) : (y0 + step);
				const Uint32 v00 = Uint32(x0 + m_edgeLen * y0);
				const Uint32 v10 = Uint32(x1 + m_edgeLen * y0);
				const Uint32 v01 = Uint32(x0 + m_edgeLen * y1);
				const Uint32 v11 = Uint32(x1 + m_edgeLen * y1);
				if (((gx + gy) & 1) == 0) {
					dst[0] = v00; dst[1] = v10; dst[2] = v01; dst += 3;
					dst[0] = v10; dst[1] = v11; dst[2] = v01; dst += 3;
				} else {
					dst[0] = v00; dst[1] = v10; dst[2] = v11; dst += 3;
					dst[0] = v00; dst[1] = v11; dst[2] = v01; dst += 3;
				}
			}
		}
		m_coarseNumTris[lvl] = cTris;
		m_coarseIndices[lvl].Reset(Pi::renderer->CreateIndexBuffer(cIdx.size(), Graphics::BUFFER_USAGE_STATIC));
		Uint32 *cPtr = m_coarseIndices[lvl]->Map(Graphics::BUFFER_MAP_WRITE);
		std::copy(cIdx.begin(), cIdx.end(), cPtr);
		m_coarseIndices[lvl]->Unmap();
	}
}

void GeoPatchContext::Init()
{
	m_frac = 1.0 / double(m_edgeLen - 3);
	m_numTris = 2 * (m_edgeLen - 1) * (m_edgeLen - 1);

	GenerateIndices();
}

Graphics::VertexFormatDesc GeoPatchContext::GetVertexFormatDesc()
{
	Graphics::VertexFormatDesc vbd = Graphics::VertexFormatDesc::FromAttribSet(
		Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0);
	// Upgrade location 3 (a_uv0) to FLOAT4: xy = patch UV, z = talusScree, w = impactEjecta
	assert(vbd.attribs[3].location == 3);
	vbd.attribs[3] = { Graphics::ATTRIB_FORMAT_FLOAT4, 3, 0, uint16_t(offsetof(VBOVertex, uv)) };
	// Bind location 4 (a_uv1) to FLOAT4: x = shoreDistM, y = strataCoordM, z = fluvialSilt, w = volcanicAlt
	assert(vbd.attribs[4].format == Graphics::ATTRIB_FORMAT_NONE);
	vbd.attribs[4] = { Graphics::ATTRIB_FORMAT_FLOAT4, 4, 0, uint16_t(offsetof(VBOVertex, geoData)) };
	vbd.bindings[0].stride = sizeof(VBOVertex);
	return vbd;
}
