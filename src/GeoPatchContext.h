// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _GEOPATCHCONTEXT_H
#define _GEOPATCHCONTEXT_H

#include <SDL_stdinc.h>

#include "Color.h"
#include "graphics/VertexBuffer.h"
#include "vector3.h"

#include <deque>

// maximumpatch depth
#define GEOPATCH_MAX_DEPTH 18

class GeoPatchContext : public RefCounted {
public:
	struct VBOVertex {
		vector3f pos;
		vector3f norm;
		Color4ub col;
		struct Float4 {
			float x, y, z, w;
		};
		Float4 uv;      // xy = patch UV, z = talusScree [0..1], w = impactEjecta [0..1]
		Float4 geoData; // x = shoreDistM, y = strataCoordM, z = fluvialSilt [0..1], w = volcanicAlt [0..1]
	};

	static Graphics::VertexFormatDesc GetVertexFormatDesc();

	GeoPatchContext(const int _edgeLen) :
		m_edgeLen(_edgeLen + 2), // +2 for the skirt
		m_numTris(0),
		m_frac(0.0)
	{
		Init();
	}

	void Init();

	inline Graphics::IndexBuffer *GetIndexBuffer() const { return m_indices.Get(); }
	inline Graphics::IndexBuffer *GetCoarseIndexBuffer(int lvl) const { return (lvl >= 0 && lvl < 2) ? m_coarseIndices[lvl].Get() : nullptr; }

	inline int NUMVERTICES() const { return m_edgeLen * m_edgeLen; }

	inline int GetEdgeLen() const { return m_edgeLen; }
	inline int GetNumTris() const { return m_numTris; }
	inline int GetCoarseNumTris(int lvl) const { return (lvl >= 0 && lvl < 2) ? m_coarseNumTris[lvl] : m_numTris; }
	inline double GetFrac() const { return m_frac; }

private:
	int m_edgeLen;
	int m_numTris;
	int m_coarseNumTris[2] = { 0, 0 };

	double m_frac;

	inline int VBO_COUNT_HI_EDGE() const { return 3 * (m_edgeLen - 1); }
	inline int VBO_COUNT_MID_IDX() const { return (4 * 3 * (m_edgeLen - 3)) + 2 * (m_edgeLen - 3) * (m_edgeLen - 3) * 3; }
	//                                            ^^ serrated teeth bit  ^^^ square inner bit

	RefCountedPtr<Graphics::IndexBuffer> m_indices;
	RefCountedPtr<Graphics::IndexBuffer> m_coarseIndices[2];

	void GenerateIndices();
};

#endif /* _GEOPATCHCONTEXT_H */
