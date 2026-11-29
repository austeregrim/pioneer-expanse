// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _STAR_H
#define _STAR_H

#include "TerrainBody.h"

class Camera;
class Space;
class SystemBody;

namespace Graphics {
	class Material;
	class MeshObject;
	class Renderer;
} // namespace Graphics

class Star : public TerrainBody {
public:
	OBJDEF(Star, TerrainBody, STAR);
	Star() = delete;
	Star(SystemBody *sbody);
	Star(const Json &jsonObj, Space *space);
	virtual ~Star();

	void Render(Graphics::Renderer *r, const Camera *camera, const vector3d &viewCoords, const matrix4x4d &viewTransform) override;
	void SubRender(Graphics::Renderer *r, const matrix4x4d &modelView, const vector3d &camPos) override;

protected:
	void InitStar();
	void BuildHaloBuffer(Graphics::Renderer *renderer, double rad);
	void BuildCoronaBuffer(Graphics::Renderer *renderer);
	void BuildCmeBuffer(Graphics::Renderer *renderer);

	std::unique_ptr<Graphics::Material> m_haloMat;
	std::unique_ptr<Graphics::MeshObject> m_haloMesh;
	std::unique_ptr<Graphics::Material> m_coronaMat;
	std::unique_ptr<Graphics::MeshObject> m_coronaMesh;
	std::unique_ptr<Graphics::Material> m_cmeMat;
	std::unique_ptr<Graphics::MeshObject> m_cmeMesh;
	std::unique_ptr<Graphics::Material> m_blackHoleMat;
};

#endif /* _STAR_H */
