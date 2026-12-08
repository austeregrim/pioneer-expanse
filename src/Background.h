// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _BACKGROUND_H
#define _BACKGROUND_H

#include "galaxy/SystemPath.h"
#include "graphics/Drawables.h"

class Random;
class Galaxy;
class Space;

namespace Graphics {
	class Renderer;
	class Material;
	class RenderState;
	class Texture;

} // namespace Graphics

/*
 * Classes to draw background stars and the milky way
 */

namespace Background {
	void Uninit();

	class BackgroundElement {
	public:
		void SetIntensity(float intensity);

	protected:
		Graphics::Renderer *m_renderer;
		RefCountedPtr<Graphics::Material> m_material;
		RefCountedPtr<Graphics::Material> m_materialStreaks;

		float m_rMin;
		float m_rMax;
		float m_gMin;
		float m_gMax;
		float m_bMin;
		float m_bMax;
	};

	class UniverseBox : public BackgroundElement {
	public:
		UniverseBox(Graphics::Renderer *r);
		~UniverseBox();

		void Draw();
		void LoadCubeMap(Random &rand);
		void PrepareProceduralSkybox(const SystemPath *systemPath, RefCountedPtr<Galaxy> galaxy);
		Graphics::Texture *GetCubemap() const;
		bool IsUsingProceduralSkybox() const;

	private:
		void Init();
		void BakeProceduralCubemap();

		std::unique_ptr<Graphics::MeshObject> m_universeBox;
		RefCountedPtr<Graphics::Texture> m_cubemap;

		Uint32 m_numCubemaps;
		Sint32 m_sectorX = 0;
		Sint32 m_sectorY = 0;
		Sint32 m_sectorZ = 0;
		bool m_hasSectorContext = false;
		RefCountedPtr<Galaxy> m_galaxy;
	};

	struct SkyCatalogStar {
		vector3f dirSpace;
		SystemPath path;
		float distLy;
		float appMag;
	};

	class Starfield : public BackgroundElement {
	public:
		//does not Fill the starfield
		Starfield(Graphics::Renderer *r);
		void Draw();
		//create or recreate the starfield
		void Fill(Random &rand, const SystemPath *const systemPath, RefCountedPtr<Galaxy> galaxy, const vector3f *overrideSourcePosLy = nullptr);
		bool FindClosestSkyStar(const vector3f &dirSpaceUnit, float maxAngleDeg, SkyCatalogStar &outStar, float &outAngleDeg) const;

	private:
		void Init();
		void GenerateFillerStars();

		std::unique_ptr<Graphics::Drawables::PointSprites> m_pointSprites;
		std::unique_ptr<Graphics::Drawables::PointSprites> m_fillerPointSprites;
		std::vector<SkyCatalogStar> m_skyCatalogStars;
		Uint32 m_fillerSeed = 0;
		Uint32 m_fillerCount = 0;
		bool m_fillerGenerated = false;
		bool m_fillerProceduralAligned = false;
		vector3f m_galacticPosRelCore = vector3f(25000.0f, 0.0f, 0.0f);

		//hyperspace animation vertex data
		std::unique_ptr<vector3f[]> m_hyperVtx; // BG_STAR_MAX * 3
		std::unique_ptr<Color[]> m_hyperCol;	// BG_STAR_MAX * 3
		std::unique_ptr<Graphics::MeshObject> m_animMesh;
	};

	class MilkyWay : public BackgroundElement {
	public:
		MilkyWay(Graphics::Renderer *);
		void Draw();

	private:
		std::unique_ptr<Graphics::MeshObject> m_meshObject;
	};

	// contains starfield, milkyway, possibly other Background elements
	class Container {
	public:
		enum BackgroundDrawFlags {
			DRAW_STARS = 1 << 0,
			DRAW_MILKY = 1 << 1,
			DRAW_SKYBOX = 1 << 2
		};

		Container(Graphics::Renderer *, Random &rand);
		~Container();
		void Draw(const matrix4x4d &transform);
		static Container *GetLastDrawn();

		void SetIntensity(float intensity);
		void SetDrawFlags(const Uint32 flags);
		Uint32 GetDrawFlags() const { return m_drawFlags; }

		Starfield *GetStarfield() { return &m_starField; }
		void PrepareProceduralSkybox(const SystemPath *systemPath, RefCountedPtr<Galaxy> galaxy);
		bool IsUsingProceduralSkybox() const { return m_universeBox.IsUsingProceduralSkybox(); }
		Graphics::Texture *GetSkyboxCubemap() const { return m_universeBox.GetCubemap(); }
		const matrix4x4d &GetLastTransform() const { return m_lastTransform; }
		float GetIntensity() const { return m_intensity; }

	private:
		Graphics::Renderer *m_renderer;
		MilkyWay m_milkyWay;
		Starfield m_starField;
		UniverseBox m_universeBox;
		matrix4x4d m_lastTransform = matrix4x4d::Identity;
		Uint32 m_drawFlags;
		float m_intensity = 1.0f;
	};

} //namespace Background

#endif
