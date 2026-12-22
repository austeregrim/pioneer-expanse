// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _PLANETGLOBERENDERER_H
#define _PLANETGLOBERENDERER_H

#include "Color.h"
#include "vector2.h"

class Body;
class StarSystem;
class SystemBody;

namespace Graphics {
	class RenderTarget;
	class Renderer;
} // namespace Graphics

struct PlanetThumbnailRenderResult {
	float sphereRadiusUV = 0.0f;
	bool isBlackHole = false;
	bool isStar = false;
	bool rendered = false;
};

struct AtlasBody3DParams {
	vector2f ndcCenter;
	float pixelRadius = 32.0f;
	double simTime = 0.0; // In-system simulation time for real body spin & star positions
	bool staticOrientation = false;
};

// Shared standalone planet/star renderer for offscreen thumbnails, Tree View live 3D, and Surface View.
class PlanetGlobeRenderer {
public:
	static PlanetThumbnailRenderResult RenderBodyThumbnail(
		Graphics::Renderer *renderer,
		Graphics::RenderTarget *target,
		Body *body,
		const SystemBody *sbody,
		const Color &starTint = Color::WHITE);

	static PlanetThumbnailRenderResult RenderStationThumbnail(
		Graphics::Renderer *renderer,
		Graphics::RenderTarget *target,
		const StarSystem *system,
		const SystemBody *sbody);

	static bool RenderAtlasBodyLive3D(
		Graphics::Renderer *renderer,
		const StarSystem *system,
		Body *body,
		const SystemBody *sbody,
		const AtlasBody3DParams &params);

	static bool RenderAtlasStationLive3D(
		Graphics::Renderer *renderer,
		const StarSystem *system,
		const SystemBody *sbody,
		const AtlasBody3DParams &params);
};

#endif /* _PLANETGLOBERENDERER_H */
