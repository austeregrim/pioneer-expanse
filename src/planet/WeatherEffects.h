// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _WEATHEREFFECTS_H
#define _WEATHEREFFECTS_H

#include "graphics/Material.h"
#include "graphics/VertexArray.h"
#include "matrix4x4.h"
#include "vector3.h"

#include <memory>
#include <vector>

namespace Graphics {
	class Renderer;
} // namespace Graphics

class Planet;
class Ship;
struct LightningFlash;
struct LightningPalette;
struct WorldLightningStrike;

class WeatherEffects {
public:
	explicit WeatherEffects(Ship *ship);

	void Update(float timeStep);
	void Render(Graphics::Renderer *r);

	void SetTransform(const matrix4x4d &t) { m_transform = t; }
	void SetCameraPosition(const vector3d &posInFrame)
	{
		m_cameraPos = posInFrame;
		m_hasCameraPos = true;
	}

private:
	static constexpr int NUM_PARTICLES = 2520;
	static constexpr int NEAR_PARTICLES = 1600;
	static constexpr int NUM_VOLCANIC_PARTICLES = 504;
	static constexpr float NEAR_BOUNDS = 18.0f;
	static constexpr float BOX_BOUNDS = 40.0f;
	static constexpr float VOLCANIC_BOUNDS = 34.0f;

	void InitMaterials(Graphics::Renderer *r);
	void InitSpriteAtlas(Graphics::Renderer *r);
	void AppendLightningBolt(const Planet *planet, const vector3d &camPosRotFrame, double viewerAltM,
		const WorldLightningStrike &strike, const LightningPalette &palette);

	Ship *m_ship;
	std::vector<vector3f> m_particles;
	std::vector<vector3f> m_volcanicParticles;

	RefCountedPtr<Graphics::Texture> m_spriteAtlasTex;
	RefCountedPtr<Graphics::Material> m_precipMaterial;
	RefCountedPtr<Graphics::Material> m_flakeMaterial;
	RefCountedPtr<Graphics::Material> m_lightningMaterial;
	RefCountedPtr<Graphics::Material> m_lightningBloomMaterial;
	Graphics::VertexArray m_precipVerts;
	Graphics::VertexArray m_flakeVerts;
	Graphics::VertexArray m_emberVerts;
	Graphics::VertexArray m_volcanicVerts;
	Graphics::VertexArray m_lightningVerts;
	Graphics::VertexArray m_lightningBloomVerts;

	matrix4x4d m_transform;
	vector3d m_cameraPos = vector3d(0.0);
	bool m_hasCameraPos = false;
	bool m_precipVisible;
	bool m_flakeVisible = false;
	bool m_emberVisible = false;
	bool m_volcanicVisible;
	bool m_lightningVisible;
};

#endif /* _WEATHEREFFECTS_H */
