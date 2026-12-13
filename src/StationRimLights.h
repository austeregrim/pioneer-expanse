// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _STATIONRIMLIGHTS_H
#define _STATIONRIMLIGHTS_H

#include "Color.h"
#include "graphics/Material.h"
#include "graphics/Renderer.h"
#include "graphics/VertexArray.h"
#include "matrix4x4.h"
#include "vector3.h"

#include <vector>

namespace SceneGraph {
	class Model;
} // namespace SceneGraph

class StationRimLights {
public:
	struct RimFixture {
		vector3f localPos;
		vector3f glareOrigin;
		vector3f outwardNormal;
		vector3f radialDir;
		float brightnessScale = 1.0f;
		bool isOuterRim = false;
		float sideSign = 1.0f;
	};

	struct GlareEval {
		float intensity = 0.0f;
		float glareFactor = 0.0f;
		float worldRadiusM = 0.0f;
		bool visible = false;
	};

	explicit StationRimLights(SceneGraph::Model *model);

	bool HasFixtures() const { return !m_fixtures.empty(); }
	const std::vector<RimFixture> &GetFixtures() const { return m_fixtures; }

	void Render(Graphics::Renderer *r, const matrix4x4d &stationToCam);

	static std::vector<RimFixture> BuildFixturesFromPoints(const std::vector<vector3f> &staticNavlightPoints);
	static GlareEval EvalGlareParams(float lightDistM, float outwardAlign, float brightnessScale = 1.0f);

private:
	void EnsureMaterial(Graphics::Renderer *r);
	static void AppendGlareQuad(Graphics::VertexArray &va, const vector3f &viewPos, float worldRadius, const Color &col);

	std::vector<RimFixture> m_fixtures;
	RefCountedPtr<Graphics::Material> m_glareMat;
	Graphics::VertexArray m_glareVerts;
};

#endif /* _STATIONRIMLIGHTS_H */
