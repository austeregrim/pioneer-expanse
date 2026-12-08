// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Background.h"

#include "FileSystem.h"
#include "FloatComparison.h"
#include "Game.h"
#include "GameConfig.h"
#include "MathUtil.h"
#include "Pi.h"
#include "Player.h"
#include "Space.h"
#include "StringF.h"

#include "core/TaskGraph.h"

#include "galaxy/Galaxy.h"
#include "galaxy/GalaxyGenerator.h"
#include "galaxy/StarSystem.h"

#include "graphics/Graphics.h"
#include "graphics/RenderState.h"
#include "graphics/RenderTarget.h"
#include "graphics/TextureBuilder.h"
#include "graphics/Types.h"
#include "graphics/VertexArray.h"
#include "graphics/VertexBuffer.h"
#include "perlin.h"
#include "profiler/Profiler.h"
#include "utils.h"

#include <SDL_stdinc.h>
#include <iostream>
#include <sstream>
#include <numeric>

using namespace Graphics;

namespace {
	constexpr Uint32 BG_STAR_MAX = 500000;
	constexpr Uint32 BG_STAR_MIN = 1;
	constexpr Sint32 BG_STAR_RADIUS_MAX = 500;
	constexpr Uint32 NUM_HYPERSPACE_STARS = 8000;
	static RefCountedPtr<Graphics::Texture> s_defaultCubeMap;
	static RefCountedPtr<Graphics::Texture> s_procCubeMap;
	static RefCountedPtr<Graphics::Texture> s_galaxyDensityTex;
	static std::unique_ptr<Graphics::RenderTarget> s_bakeRT;
	static RefCountedPtr<Graphics::Material> s_bakeMat;
	static std::unique_ptr<Graphics::MeshObject> s_bakeQuad;
	static Sint32 s_procSectorX = 0;
	static Sint32 s_procSectorY = 0;
	static Sint32 s_procSectorZ = 0;
	static bool s_procCubeValid = false;
	static Background::Container *s_lastDrawnBackground = nullptr;

	static void EnsureGalaxyDensityTexture(Graphics::Renderer *renderer, Galaxy *galaxy)
	{
		if (s_galaxyDensityTex.Valid() || !renderer || !galaxy)
			return;

		constexpr int kTexSize = 256;
		const vector3f corePos(-galaxy->SOL_OFFSET_X, galaxy->SOL_OFFSET_Y, 0.0f);
		const float galRad = galaxy->GALAXY_RADIUS;

		std::vector<float> rawD(kTexSize * kTexSize, 0.0f);
		for (int iy = 0; iy < kTexSize; ++iy) {
			const float wy = corePos.y + (((float(iy) + 0.5f) / float(kTexSize)) * 2.0f - 1.0f) * galRad;
			const int sy = int(std::floor(wy / Sector::SIZE));
			for (int ix = 0; ix < kTexSize; ++ix) {
				const float wx = corePos.x + (((float(ix) + 0.5f) / float(kTexSize)) * 2.0f - 1.0f) * galRad;
				const int sx = int(std::floor(wx / Sector::SIZE));
				rawD[iy * kTexSize + ix] = float(galaxy->GetSectorDensity(sx, sy, 0)) / 255.0f;
			}
		}

		auto boxBlurPass = [&](const std::vector<float> &src, int radius) {
			std::vector<float> horiz(kTexSize * kTexSize);
			std::vector<float> dst(kTexSize * kTexSize);
			const float invSpan = 1.0f / float(2 * radius + 1);
			for (int y = 0; y < kTexSize; ++y) {
				const int row = y * kTexSize;
				for (int x = 0; x < kTexSize; ++x) {
					float sum = 0.0f;
					for (int dx = -radius; dx <= radius; ++dx)
						sum += src[row + Clamp(x + dx, 0, kTexSize - 1)];
					horiz[row + x] = sum * invSpan;
				}
			}
			for (int y = 0; y < kTexSize; ++y) {
				for (int x = 0; x < kTexSize; ++x) {
					float sum = 0.0f;
					for (int dy = -radius; dy <= radius; ++dy)
						sum += horiz[Clamp(y + dy, 0, kTexSize - 1) * kTexSize + x];
					dst[y * kTexSize + x] = sum * invSpan;
				}
			}
			return dst;
		};

		auto smoothBlur = [&](const std::vector<float> &src, int radius) {
			return boxBlurPass(boxBlurPass(src, radius), radius);
		};

		std::vector<float> dKnot = smoothBlur(rawD, 1);
		std::vector<float> dArm = smoothBlur(rawD, 4);
		std::vector<float> dBroad = smoothBlur(rawD, 18);

		std::vector<uint8_t> rgba(kTexSize * kTexSize * 4);
		for (int i = 0; i < kTexSize * kTexSize; ++i) {
			const float kPeak = Clamp((dKnot[i] - dArm[i] * 1.02f) * 9.0f, 0.0f, 1.0f);
			rgba[i * 4 + 0] = Uint8(Clamp(rawD[i] * 255.0f, 0.0f, 255.0f));
			rgba[i * 4 + 1] = Uint8(Clamp(dArm[i] * 255.0f, 0.0f, 255.0f));
			rgba[i * 4 + 2] = Uint8(Clamp(dBroad[i] * 255.0f, 0.0f, 255.0f));
			rgba[i * 4 + 3] = Uint8(Clamp(kPeak * 255.0f, 0.0f, 255.0f));
		}

		const vector3f texSize(static_cast<float>(kTexSize), static_cast<float>(kTexSize), 0.f);
		const Graphics::TextureDescriptor texDesc(
			Graphics::TEXTURE_RGBA_8888, texSize, Graphics::LINEAR_CLAMP, false, false, false, 0, Graphics::TEXTURE_2D);
		s_galaxyDensityTex.Reset(renderer->CreateTexture(texDesc));
		s_galaxyDensityTex->Update(rgba.data(), texSize, Graphics::TEXTURE_RGBA_8888);
	}

	static Uint32 GetNumSkyboxes()
	{
		char filename[1024];
		snprintf(filename, sizeof(filename), "textures/skybox");
		std::vector<FileSystem::FileInfo> fileList;
		FileSystem::gameDataFiles.ReadDirectory(filename, fileList);

		const char *itemMask = "ub";

		Uint32 num_matching = 0;
		for (std::vector<FileSystem::FileInfo>::const_iterator it = fileList.begin(), itEnd = fileList.end(); it != itEnd; ++it) {
			if (starts_with((*it).GetName(), itemMask)) {
				++num_matching;
			}
		}
		return num_matching;
	}
} // namespace

namespace Background {

	void Uninit()
	{
		s_defaultCubeMap.Reset();
		s_procCubeMap.Reset();
		s_galaxyDensityTex.Reset();
		s_bakeRT.reset();
		s_bakeMat.Reset();
		s_bakeQuad.reset();
		s_procCubeValid = false;
		s_lastDrawnBackground = nullptr;
	}

#pragma pack(push, 4)
	struct MilkyWayVert {
		vector3f pos;
		Color4ub col;
	};

	struct StarVert {
		vector3f pos;
		Color4ub col;
	};

	struct SkyboxVert {
		vector3f pos;
		vector2f uv;
	};
#pragma pack(pop)

	void BackgroundElement::SetIntensity(float intensity)
	{
		const Uint8 c = Uint8(Clamp(intensity, 0.0f, 1.0f) * 255.0f);
		m_material->emissive = Color(c, c, c, c);
	}

	UniverseBox::UniverseBox(Graphics::Renderer *renderer)
	{
		m_renderer = renderer;
		Init();
	}

	UniverseBox::~UniverseBox()
	{
	}

	void UniverseBox::Init()
	{
		// Load default cubemap
		if (!s_defaultCubeMap.Valid()) {
			TextureBuilder texture_builder = TextureBuilder::Cube("textures/skybox/skybox.dds");
			s_defaultCubeMap.Reset(texture_builder.GetOrCreateTexture(m_renderer, std::string("cube")));
		}

		// Create skybox geometry
		std::unique_ptr<Graphics::VertexArray> box(new VertexArray(ATTRIB_POSITION | ATTRIB_UV0, 36));
		const float vp = 1000.0f;
		// Top +Y
		box->Add(vector3f(-vp, vp, vp), vector2f(0.0f, 0.0f));
		box->Add(vector3f(-vp, vp, -vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(vp, vp, vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(vp, vp, vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(-vp, vp, -vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(vp, vp, -vp), vector2f(1.0f, 1.0f));
		// Bottom -Y
		box->Add(vector3f(-vp, -vp, -vp), vector2f(0.0f, 0.0f));
		box->Add(vector3f(-vp, -vp, vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(vp, -vp, -vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(vp, -vp, -vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(-vp, -vp, vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(vp, -vp, vp), vector2f(1.0f, 1.0f));
		// Front -Z
		box->Add(vector3f(-vp, vp, -vp), vector2f(0.0f, 0.0f));
		box->Add(vector3f(-vp, -vp, -vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(vp, vp, -vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(vp, vp, -vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(-vp, -vp, -vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(vp, -vp, -vp), vector2f(1.0f, 1.0f));
		// Back +Z
		box->Add(vector3f(vp, vp, vp), vector2f(0.0f, 0.0f));
		box->Add(vector3f(vp, -vp, vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(-vp, vp, vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(-vp, vp, vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(vp, -vp, vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(-vp, -vp, vp), vector2f(1.0f, 1.0f));
		// Right +X
		box->Add(vector3f(vp, vp, -vp), vector2f(0.0f, 0.0f));
		box->Add(vector3f(vp, -vp, -vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(vp, vp, vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(vp, vp, vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(vp, -vp, -vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(vp, -vp, vp), vector2f(1.0f, 1.0f));
		// Left -X
		box->Add(vector3f(-vp, vp, vp), vector2f(0.0f, 0.0f));
		box->Add(vector3f(-vp, -vp, vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(-vp, vp, -vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(-vp, vp, -vp), vector2f(1.0f, 0.0f));
		box->Add(vector3f(-vp, -vp, vp), vector2f(0.0f, 1.0f));
		box->Add(vector3f(-vp, -vp, -vp), vector2f(1.0f, 1.0f));

		//create buffer and upload data
		Graphics::VertexFormatDesc fmt = Graphics::VertexFormatDesc::FromAttribSet(box->GetAttributeSet());
		Graphics::VertexBuffer *vertexBuf = m_renderer->CreateVertexBuffer(Graphics::BUFFER_USAGE_STATIC, box->GetNumVerts(), fmt.bindings[0].stride);

		box->Populate(vertexBuf);

		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc stateDesc;
		stateDesc.depthTest = false;
		stateDesc.depthWrite = false;

		m_material.Reset(m_renderer->CreateMaterial("skybox", desc, stateDesc, fmt));
		m_material->diffuse = Color4f(0.8, 0.8, 0.8, 1.0);
		m_material->SetPushConstant("skyParams"_hash, vector3f(0.0f, 0.0f, 0.0f), 0.0f);

		m_universeBox.reset(m_renderer->CreateMeshObject(fmt, vertexBuf));
		m_numCubemaps = GetNumSkyboxes();

		SetIntensity(1.0f);
	}

	bool UniverseBox::IsUsingProceduralSkybox() const
	{
		return Pi::IsProceduralMilkyWayEnabled() && m_hasSectorContext && m_galaxy.Valid() && s_procCubeValid && s_procCubeMap.Valid();
	}

	Graphics::Texture *UniverseBox::GetCubemap() const
	{
		if (IsUsingProceduralSkybox())
			return s_procCubeMap.Get();
		return m_cubemap.Get();
	}

	void UniverseBox::BakeProceduralCubemap()
	{
		if (!m_renderer || !m_galaxy.Valid())
			return;

		constexpr int kCubeSize = 512;
		EnsureGalaxyDensityTexture(m_renderer, m_galaxy.Get());
		if (!s_galaxyDensityTex.Valid())
			return;

		if (!s_procCubeMap.Valid()) {
			const vector3f cubeSize{ static_cast<float>(kCubeSize), static_cast<float>(kCubeSize), 0.0f };
			const Graphics::TextureDescriptor cubeDesc(
				Graphics::TEXTURE_RGBA_8888, cubeSize, Graphics::LINEAR_CLAMP, false, false, false, 0, Graphics::TEXTURE_CUBE_MAP);
			s_procCubeMap.Reset(m_renderer->CreateTexture(cubeDesc));
		}

		if (!s_bakeRT) {
			Graphics::RenderTargetDesc rtDesc(kCubeSize, kCubeSize, Graphics::TEXTURE_NONE, Graphics::TEXTURE_NONE, false);
			s_bakeRT.reset(m_renderer->CreateRenderTarget(rtDesc));
		}

		if (!s_bakeMat.Valid()) {
			Graphics::MaterialDescriptor desc;
			Graphics::RenderStateDesc rsd;
			rsd.depthTest = false;
			rsd.depthWrite = false;
			const Graphics::VertexFormatDesc vfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION);
			s_bakeMat.Reset(m_renderer->CreateMaterial("milkyway_bake", desc, rsd, vfmt));
		}

		if (!s_bakeQuad) {
			std::unique_ptr<Graphics::VertexArray> va(new Graphics::VertexArray(Graphics::ATTRIB_POSITION, 6));
			va->Add(vector3f(-1.0f, -1.0f, 0.0f));
			va->Add(vector3f(1.0f, -1.0f, 0.0f));
			va->Add(vector3f(1.0f, 1.0f, 0.0f));
			va->Add(vector3f(-1.0f, -1.0f, 0.0f));
			va->Add(vector3f(1.0f, 1.0f, 0.0f));
			va->Add(vector3f(-1.0f, 1.0f, 0.0f));
			s_bakeQuad.reset(m_renderer->CreateMeshObjectFromArray(va.get()));
		}

		const vector3f sectorCenterLy = Sector::SIZE * vector3f(float(m_sectorX) + 0.5f, float(m_sectorY) + 0.5f, float(m_sectorZ) + 0.5f);
		const vector3f corePosLy(-m_galaxy->SOL_OFFSET_X, m_galaxy->SOL_OFFSET_Y, 0.0f);
		const vector3f ro = sectorCenterLy - corePosLy;

		m_renderer->FlushCommandBuffers();
		{
			Graphics::Renderer::StateTicket ticket(m_renderer);
			m_renderer->SetRenderTarget(s_bakeRT.get());
			s_bakeMat->SetTexture("texture0"_hash, s_galaxyDensityTex.Get());
			s_bakeMat->SetPushConstant("uGalPos"_hash, ro, m_galaxy->GALAXY_RADIUS);
			for (Uint32 face = 0; face < 6; ++face) {
				s_bakeRT->SetCubeFaceTexture(face, s_procCubeMap.Get());
				m_renderer->SetViewport({ 0, 0, kCubeSize, kCubeSize });
				s_bakeMat->SetPushConstant("uFaceInfo"_hash, vector3f(float(face), 0.0f, 0.0f), 0.0f);
				m_renderer->DrawMesh(s_bakeQuad.get(), s_bakeMat.Get());
				m_renderer->FlushCommandBuffers();
			}
			s_bakeRT->SetCubeFaceTexture(0, nullptr);
		}

		s_procSectorX = m_sectorX;
		s_procSectorY = m_sectorY;
		s_procSectorZ = m_sectorZ;
		s_procCubeValid = true;
		Output("Baked procedural Milky Way cubemap for sector (%d, %d, %d)\n", m_sectorX, m_sectorY, m_sectorZ);
	}

	void UniverseBox::PrepareProceduralSkybox(const SystemPath *systemPath, RefCountedPtr<Galaxy> galaxy)
	{
		m_galaxy = galaxy;
		if (systemPath && galaxy.Valid()) {
			m_sectorX = systemPath->sectorX;
			m_sectorY = systemPath->sectorY;
			m_sectorZ = systemPath->sectorZ;
			m_hasSectorContext = true;
		} else {
			m_hasSectorContext = false;
		}

		if (Pi::IsProceduralMilkyWayEnabled() && m_hasSectorContext) {
			if (!s_procCubeValid || s_procSectorX != m_sectorX || s_procSectorY != m_sectorY || s_procSectorZ != m_sectorZ) {
				BakeProceduralCubemap();
			}
		}
	}

	void UniverseBox::Draw()
	{
		if (Pi::IsProceduralMilkyWayEnabled() && m_hasSectorContext && m_galaxy.Valid()) {
			if (!s_procCubeValid || s_procSectorX != m_sectorX || s_procSectorY != m_sectorY || s_procSectorZ != m_sectorZ) {
				BakeProceduralCubemap();
			}
			if (s_procCubeValid && s_procCubeMap.Valid()) {
				m_material->SetTexture("texture0"_hash, s_procCubeMap.Get());
				const float sx = std::fmod(float(m_sectorX) * 0.004f, 64.0f);
				const float sy = std::fmod(float(m_sectorY) * 0.004f, 64.0f);
				const float sz = std::fmod(float(m_sectorZ) * 0.004f, 64.0f);
				m_material->SetPushConstant("skyParams"_hash, vector3f(1.0f, sx, sy), sz);
				m_renderer->DrawMesh(m_universeBox.get(), m_material.Get());
				return;
			}
		}

		if (m_cubemap.Valid()) {
			m_material->SetTexture("texture0"_hash, m_cubemap.Get());
			m_material->SetPushConstant("skyParams"_hash, vector3f(0.0f, 0.0f, 0.0f), 0.0f);
			m_renderer->DrawMesh(m_universeBox.get(), m_material.Get());
		}
	}

	void UniverseBox::LoadCubeMap(Random &rand)
	{
		if (m_numCubemaps > 0) {
			const int new_ubox_index = rand.Int32(1, m_numCubemaps);
			if (new_ubox_index > 0) {
				// Load new one
				const std::string os = stringf("textures/skybox/ub%0{d}.dds", (new_ubox_index - 1));
				TextureBuilder texture_builder = TextureBuilder::Cube(os.c_str());
				m_cubemap.Reset(texture_builder.GetOrCreateTexture(m_renderer, std::string("cube")));
			}
		} else {
			// use default cubemap
			m_cubemap.Reset(s_defaultCubeMap.Get());
		}

		m_material->SetTexture("texture0"_hash, m_cubemap.Get());
	}

	Starfield::Starfield(Graphics::Renderer *renderer)
	{
		m_renderer = renderer;
		Init();
	}

	void Starfield::Init()
	{
		PROFILE_SCOPED()

		m_pointSprites.reset(new Graphics::Drawables::PointSprites);
		m_fillerPointSprites.reset(new Graphics::Drawables::PointSprites);
		m_fillerGenerated = false;
		m_fillerCount = 0;

		// Create material to be used with starfield points
		Graphics::MaterialDescriptor desc;

		Graphics::RenderStateDesc stateDesc;
		stateDesc.depthTest = false;
		stateDesc.depthWrite = false;
		stateDesc.blendMode = Graphics::BLEND_ADDITIVE;
		stateDesc.primitiveType = Graphics::POINTS;

		m_material.Reset(m_renderer->CreateMaterial("starfield", desc, stateDesc, m_pointSprites->GetVertexFormat()));
		Graphics::Texture *texture = Graphics::TextureBuilder::Billboard("textures/star_point.png").GetOrCreateTexture(m_renderer, "billboard");
		m_material->SetTexture("texture0"_hash, texture);
		m_material->emissive = Color::WHITE;
		m_material->SetPushConstant("starBoost"_hash, vector3f(1.0f, 1.0f, 0.0f), 1.0f);

		// Create material to be used with hyperjump 'star streaks'
		Graphics::MaterialDescriptor descStreaks;
		Graphics::RenderStateDesc stateDescStreaks = stateDesc;
		Graphics::VertexFormatDesc vtxFormatStreaks = Graphics::VertexFormatDesc::FromAttribSet(ATTRIB_POSITION | ATTRIB_DIFFUSE);
		stateDescStreaks.primitiveType = Graphics::LINE_SINGLE;
		m_materialStreaks.Reset(m_renderer->CreateMaterial("vtxColor", descStreaks, stateDescStreaks, vtxFormatStreaks));
		m_materialStreaks->emissive = Color::WHITE;

		IniConfig cfg;
		cfg.Read(FileSystem::gameDataFiles, "configs/Starfield.ini");
		// NB: limit the ranges of all values loaded from the file
		m_rMin = Clamp(cfg.Float("rMin", 0.6), 0.2f, 1.0f);
		m_rMax = Clamp(cfg.Float("rMax", 1.0), 0.2f, 1.0f);
		m_gMin = Clamp(cfg.Float("gMin", 0.6), 0.2f, 1.0f);
		m_gMax = Clamp(cfg.Float("gMax", 1.0), 0.2f, 1.0f);
		m_bMin = Clamp(cfg.Float("bMin", 0.6), 0.2f, 1.0f);
		m_bMax = Clamp(cfg.Float("bMax", 1.0), 0.2f, 1.0f);
	}

	struct StarInfo {
		std::vector<vector3f> pos;
		std::vector<Color> color;
		std::vector<float> brightness;
	};

	struct StarQueryInfo {
		const SystemPath *systemPath;
		vector3f sourcePos;
		int32_t sectorMin;
		int32_t sectorMax;
		int32_t visibleRadiusSqr;
	};

	static vector3f GetBlackbodyStarColor(SystemBody::BodyType type)
	{
		switch (type) {
		case SystemBody::TYPE_BROWN_DWARF:
			return vector3f(0.86f, 0.44f, 0.30f);
		case SystemBody::TYPE_WHITE_DWARF:
			return vector3f(0.86f, 0.91f, 1.00f);
		case SystemBody::TYPE_STAR_M:
		case SystemBody::TYPE_STAR_M_GIANT:
		case SystemBody::TYPE_STAR_M_SUPER_GIANT:
		case SystemBody::TYPE_STAR_M_HYPER_GIANT:
		case SystemBody::TYPE_STAR_M_WF:
			return vector3f(1.00f, 0.78f, 0.62f);
		case SystemBody::TYPE_STAR_K:
		case SystemBody::TYPE_STAR_K_GIANT:
		case SystemBody::TYPE_STAR_K_SUPER_GIANT:
		case SystemBody::TYPE_STAR_K_HYPER_GIANT:
			return vector3f(1.00f, 0.89f, 0.76f);
		case SystemBody::TYPE_STAR_G:
		case SystemBody::TYPE_STAR_G_GIANT:
		case SystemBody::TYPE_STAR_G_SUPER_GIANT:
		case SystemBody::TYPE_STAR_G_HYPER_GIANT:
			return vector3f(1.00f, 0.97f, 0.91f);
		case SystemBody::TYPE_STAR_F:
		case SystemBody::TYPE_STAR_F_GIANT:
		case SystemBody::TYPE_STAR_F_SUPER_GIANT:
		case SystemBody::TYPE_STAR_F_HYPER_GIANT:
			return vector3f(0.99f, 0.99f, 1.00f);
		case SystemBody::TYPE_STAR_A:
		case SystemBody::TYPE_STAR_A_GIANT:
		case SystemBody::TYPE_STAR_A_SUPER_GIANT:
		case SystemBody::TYPE_STAR_A_HYPER_GIANT:
			return vector3f(0.90f, 0.94f, 1.00f);
		case SystemBody::TYPE_STAR_B:
		case SystemBody::TYPE_STAR_B_GIANT:
		case SystemBody::TYPE_STAR_B_SUPER_GIANT:
		case SystemBody::TYPE_STAR_B_HYPER_GIANT:
		case SystemBody::TYPE_STAR_B_WF:
			return vector3f(0.76f, 0.86f, 1.00f);
		case SystemBody::TYPE_STAR_O:
		case SystemBody::TYPE_STAR_O_GIANT:
		case SystemBody::TYPE_STAR_O_SUPER_GIANT:
		case SystemBody::TYPE_STAR_O_HYPER_GIANT:
		case SystemBody::TYPE_STAR_O_WF:
			return vector3f(0.68f, 0.80f, 1.00f);
		default:
			return vector3f(0.85f, 0.90f, 1.00f);
		}
	}

	static float GetSkyboxStarLuminosity(SystemBody::BodyType type)
	{
		// SectorGenerator promotes ~10% of systems beyond 40 ly to M giants/supergiants;
		// keep real main-sequence luminosities while compressing procedural giant classes
		// so they don't flood the skybox with thousands of oversized orange beacons.
		switch (type) {
		case SystemBody::TYPE_STAR_M_GIANT:
			return 2.5f;
		case SystemBody::TYPE_STAR_M_SUPER_GIANT:
			return 10.0f;
		case SystemBody::TYPE_STAR_M_HYPER_GIANT:
			return 28.0f;
		case SystemBody::TYPE_STAR_K_GIANT:
			return 12.0f;
		case SystemBody::TYPE_STAR_G_GIANT:
			return 18.0f;
		case SystemBody::TYPE_STAR_F_GIANT:
			return 26.0f;
		case SystemBody::TYPE_STAR_A_GIANT:
			return 36.0f;
		case SystemBody::TYPE_STAR_B_GIANT:
			return 55.0f;
		case SystemBody::TYPE_STAR_O_GIANT:
			return 75.0f;
		case SystemBody::TYPE_STAR_K_SUPER_GIANT:
		case SystemBody::TYPE_STAR_G_SUPER_GIANT:
		case SystemBody::TYPE_STAR_F_SUPER_GIANT:
		case SystemBody::TYPE_STAR_A_SUPER_GIANT:
		case SystemBody::TYPE_STAR_B_SUPER_GIANT:
		case SystemBody::TYPE_STAR_O_SUPER_GIANT:
		case SystemBody::TYPE_STAR_M_WF:
		case SystemBody::TYPE_STAR_B_WF:
		case SystemBody::TYPE_STAR_O_WF:
			return 90.0f;
		case SystemBody::TYPE_STAR_K_HYPER_GIANT:
		case SystemBody::TYPE_STAR_G_HYPER_GIANT:
		case SystemBody::TYPE_STAR_F_HYPER_GIANT:
		case SystemBody::TYPE_STAR_A_HYPER_GIANT:
		case SystemBody::TYPE_STAR_B_HYPER_GIANT:
		case SystemBody::TYPE_STAR_O_HYPER_GIANT:
			return 160.0f;
		default:
			return float(StarSystem::starLuminosities[type]);
		}
	}

	class SampleStarsTask : public Task {
	public:
		SampleStarsTask(RefCountedPtr<Galaxy> galaxy, const StarQueryInfo &info, int32_t starsLimit, StarInfo &stars, std::vector<SkyCatalogStar> &catalogStars, TaskRange range) :
			Task(range),
			galaxy(galaxy),
			info(info),
			starsLimit(starsLimit),
			stars(stars),
			catalogStars(catalogStars)
		{
			stars.pos.reserve(starsLimit);
			stars.color.reserve(starsLimit);
			stars.brightness.reserve(starsLimit);
		}

		void OnExecute(TaskRange range) override
		{
			PROFILE_SCOPED()
			const SystemPath *systemPath = info.systemPath;

			int32_t minZ = info.sectorMin + int32_t(range.begin);
			int32_t maxZ = info.sectorMin + int32_t(range.end);

			// fill star array
			for (Sint32 x = info.sectorMin; x <= info.sectorMax; ++x) {
				for (Sint32 y = info.sectorMin; y <= info.sectorMax; ++y) {
					for (Sint32 z = minZ; z <= maxZ; ++z) {
						SystemPath sys(systemPath->sectorX + x, systemPath->sectorY + y, systemPath->sectorZ + z);

						if (SystemPath::SectorDistanceSqr(sys, *systemPath) * Sector::SIZE * Sector::SIZE >= info.visibleRadiusSqr)
							continue; // early out

						// TODO: we're generating these sectors manually and not caching for two reasons:
						// - Sectors are culled from the cache as soon as they don't have any external references
						//   (so this isn't a performance regression from prior versions of this code)
						// - SectorCache isn't thread-safe, as slave caches modify the master cache when you
						//   generate sectors. SectorCache in general isn't designed for use on multiple threads.
						// Resolving the above issues in future versions of the galaxy code should allow this
						//   generation step to pay performance dividends for later code that needs to use the sectors.
						RefCountedPtr<const Sector> sec = galaxy->GetGenerator()->Generate<Sector, SectorCache>(galaxy, sys, nullptr);

						// add systems within visible radius; always include nearby jumpable stars (< 60 ly)
						const bool sectorNear = SystemPath::SectorDistanceSqr(sys, *systemPath) * Sector::SIZE * Sector::SIZE < (68 * 68);
						if (!sectorNear && stars.pos.size() >= size_t(starsLimit))
							continue;

						for (size_t systemIndex = 0; systemIndex < sec->m_systems.size(); systemIndex++) {
							const Sector::System *ss = &(sec->m_systems[systemIndex]);

							const vector3f distance = ss->GetFullPosition() - info.sourcePos;
							const float distSqr = distance.LengthSqr();
							if (distSqr < 1e-6f || distSqr >= info.visibleRadiusSqr)
								continue; // current system or too far

							// add the colors and luminosities of all stars in a system together
							float luminositySystemSum = 0.0f;
							vector3f colorSystemSum(0.0f, 0.0f, 0.0f);
							for (size_t i = 0; i < ss->GetNumStars(); ++i) {
								const SystemBody::BodyType stype = ss->GetStarType(i);
								const float lumPart = GetSkyboxStarLuminosity(stype);
								luminositySystemSum += lumPart;
								colorSystemSum += GetBlackbodyStarColor(stype) * lumPart;
							}

							if (luminositySystemSum <= 0.0f)
								continue;

							// Physical apparent visual magnitude: m = -2.737 - 2.5 * log10(L / d^2)
							const float fluxPerLy2 = luminositySystemSum / distSqr;
							const float appMag = -2.737f - 2.5f * std::log10(fluxPerLy2);

							const bool isVeryNear = distSqr < (25.0f * 25.0f);
							constexpr float MAG_CUTOFF = 9.4f;
							const float cutoff = isVeryNear ? 11.0f : MAG_CUTOFF;
							if (appMag > cutoff)
								continue;

							const bool isNear = distSqr < (60.0f * 60.0f);
							if (!isNear && stars.pos.size() >= size_t(starsLimit))
								continue;

							// Photographic Pogson flux -> filmic linear intensity -> sRGB luminance with smooth tail fade
							const float relFlux = std::pow(10.0f, -0.4f * (appMag - 2.6f));
							const float linIntensity = relFlux / (relFlux + 0.32f);
							float lum = std::pow(Clamp(linIntensity, 0.0f, 1.0f), 0.43f);
							const float fadeOut = Clamp((cutoff - appMag) / 1.2f, 0.0f, 1.0f);
							lum *= fadeOut;
							if (lum < 0.025f)
								continue;

							// Continuous apparent visual size in 1080p reference pixels
							float sizeRef;
							if (appMag < 2.0f) {
								const float excess = 2.0f - appMag;
								sizeRef = Clamp(0.95f + 0.25f * std::pow(excess, 1.05f), 0.95f, 1.85f);
							} else {
								const float t = Clamp((appMag - 2.0f) / 7.4f, 0.0f, 1.0f);
								sizeRef = 0.95f - 0.43f * t; // 0.95 at m=2.0 down to 0.52 at m=9.4
							}

							// Normalize blackbody color and apply subtle scotopic desaturation for faint stars
							colorSystemSum /= luminositySystemSum;
							const float maxCh = std::max({ colorSystemSum.x, colorSystemSum.y, colorSystemSum.z });
							if (maxCh > 0.0f)
								colorSystemSum /= maxCh;
							const float faintDesat = Clamp((appMag - 4.5f) / 4.5f, 0.0f, 1.0f) * 0.40f;
							const vector3f finalRgb = (colorSystemSum * (1.0f - faintDesat) + vector3f(1.0f, 1.0f, 1.0f) * faintDesat) * lum;
							const Color col(
								Uint8(Clamp(finalRgb.x * 255.0f, 0.0f, 255.0f)),
								Uint8(Clamp(finalRgb.y * 255.0f, 0.0f, 255.0f)),
								Uint8(Clamp(finalRgb.z * 255.0f, 0.0f, 255.0f)),
								255);

							stars.pos.push_back(distance.Normalized() * 1000.0f);
							stars.color.push_back(col);
							stars.brightness.push_back(sizeRef);

							if (distSqr < (250.0f * 250.0f) || appMag <= 7.5f) {
								const vector3f dirSpace = vector3f(distance.y, distance.z, distance.x).NormalizedSafe();
								if (dirSpace.LengthSqr() > 0.5f) {
									catalogStars.push_back(SkyCatalogStar {
										dirSpace,
										ss->GetPath(),
										std::sqrt(distSqr),
										appMag
									});
								}
							}
						}
					}
				}
			}
		}

		RefCountedPtr<Galaxy> galaxy;
		const StarQueryInfo info;
		const size_t starsLimit;
		StarInfo &stars;
		std::vector<SkyCatalogStar> &catalogStars;
	};

	// https://en.wikipedia.org/wiki/Spherical_segment
	static double spherical_segment_volume(double h, double r1_sq, double r2_sq)
	{
		return M_PI * h / 6.0 * (3 * r1_sq + 3 * r2_sq + h * h);
	}

	static double spherical_circle_radius_sq(double h, double R)
	{
		// distance to sphere center
		double l = std::abs(R - h);
		return R * R - l * l;
	}

	static double task_spherical_segment_volume(uint32_t begin, uint32_t end, double r)
	{
		double h = end - begin;
		double r1_sq = spherical_circle_radius_sq(begin, r);
		double r2_sq = spherical_circle_radius_sq(end, r);
		return spherical_segment_volume(h, r1_sq, r2_sq);
	}

	void Starfield::GenerateFillerStars()
	{
		m_fillerPointSprites.reset(new Graphics::Drawables::PointSprites);
		if (m_fillerCount == 0) {
			m_fillerGenerated = true;
			return;
		}

		PROFILE_SCOPED_DESC("Generate Random Stars")
		Random fillerRand(m_fillerSeed);
		m_fillerProceduralAligned = Pi::IsProceduralMilkyWayEnabled();

		StarInfo filler;
		filler.pos.resize(m_fillerCount);
		filler.color.resize(m_fillerCount);
		filler.brightness.resize(m_fillerCount);

		float coreAzimuth = std::atan2(0.985f, 0.161f);
		float coreLat = -0.061f;
		float planeTilt = 0.052f;
		float coreWrap = 0.0f;
		if (m_fillerProceduralAligned) {
			const vector3f toCore = -m_galacticPosRelCore;
			const float len = toCore.Length();
			coreWrap = Clamp(1.0f - (len - 1500.0f) / 6500.0f, 0.0f, 1.0f);
			if (len > 1.0f) {
				coreAzimuth = std::atan2(toCore.y, toCore.x);
				coreLat = std::asin(Clamp(toCore.z / len, -1.0f, 1.0f));
			} else {
				coreAzimuth = 0.0f;
				coreLat = 0.0f;
			}
			planeTilt = 0.0f;
		}

		// Pre-generate 14 open star clusters / stellar nurseries along the aligned galactic plane
		struct StarCluster {
			float theta;
			float lat;
			float spread;
			bool blueTint;
		};
		constexpr int NUM_CLUSTERS = 14;
		StarCluster clusters[NUM_CLUSTERS];
		for (int c = 0; c < NUM_CLUSTERS; ++c) {
			clusters[c].theta = float(fillerRand.Double(0.0, 2.0 * M_PI));
			clusters[c].lat = Clamp(float(fillerRand.Double(-0.16, 0.16)) - planeTilt * std::sin(clusters[c].theta), -1.55f, 1.55f);
			clusters[c].spread = float(fillerRand.Double(0.06, 0.14));
			clusters[c].blueTint = (c % 3 != 0);
		}

		// Fill remaining sky with galactic disc, central bulge, and open cluster 1px pinpoints
		Output("Generating %u random filler stars\n", m_fillerCount);
		for (Uint32 i = 0; i < m_fillerCount; ++i) {
			const double pop = fillerRand.Double(0.0, 1.0);
			float theta = 0.0f;
			float lat = 0.0f;
			double magBias = 1.0;
			bool warmBulge = false;
			bool coolCluster = false;

			if (pop < 0.705) {
				// Galactic disc: tight exponential falloff toward galactic north/south poles
				const float sign = (fillerRand.Double(0.0, 1.0) < 0.5) ? -1.0f : 1.0f;
				const float scale = (fillerRand.Double(0.0, 1.0) < 0.70) ? 0.095f : 0.26f;
				const float uLat = float(std::max(fillerRand.Double(0.0, 1.0), 1e-4));

				// Stronger longitudinal concentration from outer rim toward galactic core
				theta = float(fillerRand.Double(0.0, 2.0 * M_PI));
				if (fillerRand.Double(0.0, 1.0) < 0.48 * double(1.0f - coreWrap)) {
					const float dCore = std::cos(theta - coreAzimuth) * 0.5f + 0.5f;
					if (fillerRand.Double(0.0, 1.0) > 0.25 + 0.75 * dCore)
						theta = coreAzimuth + float(fillerRand.Double(-0.85, 0.85));
				}
				lat = Clamp(sign * (-std::log(uLat)) * scale - planeTilt * std::sin(theta), -1.55f, 1.55f);
			} else if (pop < 0.985) {
				// Galactic core bulge aligned with active skybox core
				const float uLon = float(fillerRand.Double(-1.0, 1.0) + fillerRand.Double(-1.0, 1.0)) * 0.5f;
				const float uLat = float(fillerRand.Double(-1.0, 1.0) + fillerRand.Double(-1.0, 1.0)) * 0.5f;
				theta = coreAzimuth + uLon * (0.55f + coreWrap * (float(M_PI) - 0.55f));
				lat = Clamp(coreLat + uLat * (0.17f + coreWrap * 0.22f), -1.55f, 1.55f);
				magBias = 1.18;
				warmBulge = true;
			} else {
				// Open star clusters / stellar nurseries with radial Gaussian falloff
				const StarCluster &cl = clusters[i % NUM_CLUSTERS];
				const float ang = float(fillerRand.Double(0.0, 2.0 * M_PI));
				const float uR = float(std::max(fillerRand.Double(0.0, 1.0), 1e-4));
				const float r = Clamp(cl.spread * std::sqrt(-2.0f * std::log(uR)) * 0.42f, 0.0f, cl.spread * 1.8f);
				theta = cl.theta + std::cos(ang) * r;
				lat = Clamp(cl.lat + std::sin(ang) * r * 0.85f, -1.55f, 1.55f);
				magBias = 1.05;
				coolCluster = cl.blueTint;
			}

			const float cosLat = std::cos(lat);
			const vector3f unitDir(cosLat * std::cos(theta), cosLat * std::sin(theta), std::sin(lat));
			const vector3f skyDir(unitDir.y, unitDir.z, unitDir.x);

			// Dark equatorial dust rift attenuation matching active skybox plane
			double dustAtten = 1.0;
			const double planeDist = m_fillerProceduralAligned
				? std::abs(double(unitDir.z))
				: std::abs(double(skyDir.x) * 0.052 + double(skyDir.y) * 0.999);
			if (planeDist < 0.18) {
				const double riftN = noise(vector3d(skyDir * 5.0));
				if (riftN > 0.15) {
					const double latW = 1.0 - planeDist / 0.18;
					dustAtten = Clamp(1.0 - ((riftN - 0.15) / 0.55) * 0.78 * latW, 0.18, 1.0);
				}
			}

			const double uMag = fillerRand.Double(0.0, 1.0);
			const double mag = std::pow(uMag, 4.8);
			const double colScale = Clamp((14.0 + mag * 155.0) * magBias * dustAtten, 10.0, 180.0);

			double rW = fillerRand.Double(m_rMin, m_rMax);
			double gW = fillerRand.Double(m_gMin, m_gMax);
			double bW = fillerRand.Double(m_bMin, m_bMax);
			if (warmBulge) {
				rW = Clamp(rW * 1.10, 0.2, 1.0);
				bW = Clamp(bW * 0.86, 0.2, 1.0);
			} else if (coolCluster) {
				bW = Clamp(bW * 1.12, 0.2, 1.0);
				rW = Clamp(rW * 0.88, 0.2, 1.0);
			}

			const Color col(
				Uint8(rW * colScale),
				Uint8(gW * colScale),
				Uint8(bW * colScale),
				255);

			filler.pos[i] = unitDir * 1000.0f;
			filler.color[i] = col;
			filler.brightness[i] = Clamp(0.52f + 0.22f * float(mag), 0.52f, 0.74f);
		}

		m_fillerPointSprites->SetData(m_fillerCount, std::move(filler.pos), std::move(filler.color), std::move(filler.brightness));
		m_fillerGenerated = true;
	}

	void Starfield::Fill(Random &rand, const SystemPath *const systemPath, RefCountedPtr<Galaxy> galaxy, const vector3f *overrideSourcePosLy)
	{
		PROFILE_SCOPED()

		// Statically calibrated astronomical starfield (~9,000 crisp stars per 65 deg FOV):
		// samples real nearby galaxy catalog stars plus abundant distant 1px pinpoints.
		constexpr Uint32 NUM_BG_STARS = 115000;
		constexpr int32_t MAX_CATALOG_STARS = 300000;
		constexpr Uint32 NUM_FILLER_STARS = 45000;
		m_animMesh.reset();
		m_pointSprites.reset(new Graphics::Drawables::PointSprites);
		m_fillerPointSprites.reset(new Graphics::Drawables::PointSprites);
		m_skyCatalogStars.clear();
		m_fillerGenerated = false;
		m_fillerCount = 0;

		m_hyperVtx.reset(new vector3f[NUM_HYPERSPACE_STARS * 3]);
		m_hyperCol.reset(new Color[NUM_HYPERSPACE_STARS * 3]);
		{
			Graphics::VertexFormatDesc fmt = VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
			// this vertex buffer will be owned by the animMesh object
			Graphics::VertexBuffer *vtxBuffer = m_renderer->CreateVertexBuffer(Graphics::BUFFER_USAGE_DYNAMIC, NUM_HYPERSPACE_STARS * 2, fmt.bindings[0].stride);
			m_animMesh.reset(m_renderer->CreateMeshObject(fmt, vtxBuffer));
		}

		assert(sizeof(StarVert) == 16);

		StarInfo stars;
		stars.pos.reserve(MAX_CATALOG_STARS);
		stars.color.reserve(MAX_CATALOG_STARS);
		stars.brightness.reserve(MAX_CATALOG_STARS);

		//fill the array
		Uint32 num = 0;
		m_galacticPosRelCore = vector3f(25000.0f, 0.0f, 0.0f);
		if (systemPath && galaxy.Valid()) {
			const vector3f secPos = overrideSourcePosLy
				? *overrideSourcePosLy
				: (Sector::SIZE * vector3f(float(systemPath->sectorX) + 0.5f, float(systemPath->sectorY) + 0.5f, float(systemPath->sectorZ) + 0.5f));
			const vector3f corePos(-galaxy->SOL_OFFSET_X, galaxy->SOL_OFFSET_Y, 0.0f);
			m_galacticPosRelCore = secPos - corePos;
			PROFILE_SCOPED_DESC("Pick Stars from Galaxy")

			TaskGraph *graph = Pi::GetApp()->GetTaskGraph();

			// judging by the current sector generator, maximum average number
			// of stars in a sector is 6
			// It’s easy to express what the radius of a ball should be so that
			// at such a density it would contain approximately NUM_BG_STARS stars:
			const double density = 6.0;
			const double maxBall = pow(3.0 / 4.0 / M_PI * (double)NUM_BG_STARS / density, 1.0 / 3.0);
			const int32_t visibleRadius = std::min<int32_t>(BG_STAR_RADIUS_MAX, maxBall * Sector::SIZE);

			vector3f sourcePos = Sector::SIZE * vector3f(systemPath->sectorX, systemPath->sectorY, systemPath->sectorZ);
			if (overrideSourcePosLy) {
				sourcePos = *overrideSourcePosLy;
			} else if (systemPath->HasValidSystem() && !systemPath->IsInterstellarVoid()) {
				RefCountedPtr<const Sector> homeSec = galaxy->GetGenerator()->Generate<Sector, SectorCache>(galaxy, *systemPath, nullptr);
				if (homeSec && systemPath->systemIndex < homeSec->m_systems.size()) {
					sourcePos = homeSec->m_systems[systemPath->systemIndex].GetFullPosition();
				}
			}

			StarQueryInfo info;
			info.systemPath = systemPath;
			info.sourcePos = sourcePos;
			info.sectorMin = -(visibleRadius / Sector::SIZE); // lyrs_radius / sector_size_in_lyrs
			info.sectorMax = visibleRadius / Sector::SIZE;	  // lyrs_radius / sector_size_in_lyrs
			info.visibleRadiusSqr = (visibleRadius * visibleRadius);

			// We want the main thread to participate in this work as well,
			// but don't split the number of stars too much that we have visible brightness "patches"
			// also we want a piece of at least size 1
			const uint32_t numTasks = std::min({ graph->GetNumWorkerThreads() + 1, 8U, uint32_t(info.sectorMax - info.sectorMin) });

			TaskSet *sampleStarsTaskSet = new TaskSet();

			int32_t starsLeft = MAX_CATALOG_STARS;
			const double realRadius = info.sectorMax;
			const double realDensity = MAX_CATALOG_STARS / (M_PI / 0.75 * realRadius * realRadius * realRadius);

			std::vector<StarInfo> taskStars(numTasks);
			std::vector<std::vector<SkyCatalogStar>> taskCatalog(numTasks);

			// Split the visible area of the galaxy up into separate tasks
			uint32_t current = 0;
			// divide the ball more evenly into tasks, when the number of tasks
			// is comparable to the diameter of the ball (in sectors)
			float range_step = (info.sectorMax - info.sectorMin) / (float)numTasks;

			for (size_t i = 0; i < numTasks; i++) {
				int32_t starsLimit;
				uint32_t end = std::max(uint32_t(range_step * (i + 1)), current + 1);
				if (i + 1 == numTasks) {
					end = (info.sectorMax - info.sectorMin);
					starsLimit = starsLeft;
				} else {
					starsLimit = realDensity * task_spherical_segment_volume(current, end, realRadius);
					starsLeft -= starsLimit;
				}

				// in the task the loop runs from current to end inclusive
				sampleStarsTaskSet->AddTask(new SampleStarsTask(galaxy, info, starsLimit, taskStars[i], taskCatalog[i], { current, end - 1 }));
				current = end;
			}

			// We can't make progress until all stars are gathered, so run the
			// star collection on the 'main' thread as well.
			auto sampleHandle = graph->QueueTaskSet(sampleStarsTaskSet);
			graph->WaitForTaskSet(sampleHandle);

			for (auto &item : taskStars) {
				stars.pos.insert(stars.pos.end(), item.pos.begin(), item.pos.end());
				stars.color.insert(stars.color.end(), item.color.begin(), item.color.end());
				stars.brightness.insert(stars.brightness.end(), item.brightness.begin(), item.brightness.end());
			}
			for (auto &cat : taskCatalog) {
				m_skyCatalogStars.insert(m_skyCatalogStars.end(), cat.begin(), cat.end());
			}
		}
		num = stars.pos.size();
		Output("Stars picked from galaxy: %d\n", num);

		if (num > 0) {
			m_pointSprites->SetData(num, std::move(stars.pos), std::move(stars.color), std::move(stars.brightness));
		}

		m_fillerCount = NUM_FILLER_STARS;
		m_fillerSeed = rand.Int32();
		if (Pi::AreSkyboxFillerStarsEnabled() && m_fillerCount > 0) {
			GenerateFillerStars();
		} else {
			Output("Skipping %u random filler stars (disabled)\n", m_fillerCount);
		}

		PROFILE_START_DESC("Fill Hyperspace Stars")
		for (uint32_t i = 0; i < NUM_HYPERSPACE_STARS; i++) {
			// this is proper random distribution on a sphere's surface
			const float theta = float(rand.Double(0.0, 2.0 * M_PI));
			const float u = float(rand.Double(-1.0, 1.0));

			// squeeze the starfield a bit to get more density near horizon using matrix3x3f::Scale
			const auto star = matrix3x3f::Scale(1.0, 0.4, 1.0) * (vector3f(sqrt(1.0f - u * u) * cos(theta), u, sqrt(1.0f - u * u) * sin(theta)).Normalized() * 1000.0f);

			m_hyperVtx[NUM_HYPERSPACE_STARS * 2 + i] = star;
			m_hyperCol[NUM_HYPERSPACE_STARS * 2 + i] = Color::WHITE * 0.8;
		}
		PROFILE_STOP()

		Output("Final stars number: %d (catalog: %u, filler: %u)\n", num + (m_fillerGenerated ? m_fillerCount : 0), num, m_fillerGenerated ? m_fillerCount : 0);
	}

	bool Starfield::FindClosestSkyStar(const vector3f &dirSpaceUnit, float maxAngleDeg, SkyCatalogStar &outStar, float &outAngleDeg) const
	{
		if (m_skyCatalogStars.empty())
			return false;

		const vector3f dir = dirSpaceUnit.NormalizedSafe();
		if (dir.LengthSqr() < 0.5f)
			return false;

		const float primaryConeDeg = std::min(maxAngleDeg, 12.0f);
		const float minCosPrimary = std::cos(DEG2RAD(primaryConeDeg));
		const float minCosFallback = std::cos(DEG2RAD(maxAngleDeg));

		bool foundPrimary = false;
		float bestPrimaryScore = FLT_MAX;
		float bestPrimaryAngle = FLT_MAX;
		const SkyCatalogStar *bestPrimaryStar = nullptr;

		bool foundFallback = false;
		float bestFallbackAngle = FLT_MAX;
		const SkyCatalogStar *bestFallbackStar = nullptr;

		for (const SkyCatalogStar &star : m_skyCatalogStars) {
			const float dot = Clamp(dir.Dot(star.dirSpace), -1.0f, 1.0f);
			if (dot < minCosFallback)
				continue;

			const float angleDeg = RAD2DEG(std::acos(dot));
			if (dot >= minCosPrimary) {
				const float magPenalty = (angleDeg < 1.2f) ? 0.0f : Clamp((star.appMag - 2.0f) * 0.22f, 0.0f, 1.8f);
				const float score = angleDeg + magPenalty;
				if (!foundPrimary || score < bestPrimaryScore) {
					foundPrimary = true;
					bestPrimaryScore = score;
					bestPrimaryAngle = angleDeg;
					bestPrimaryStar = &star;
				}
			} else if (!foundPrimary) {
				if (!foundFallback || angleDeg < bestFallbackAngle) {
					foundFallback = true;
					bestFallbackAngle = angleDeg;
					bestFallbackStar = &star;
				}
			}
		}

		if (foundPrimary && bestPrimaryStar) {
			outStar = *bestPrimaryStar;
			outAngleDeg = bestPrimaryAngle;
			return true;
		}
		if (foundFallback && bestFallbackStar) {
			outStar = *bestFallbackStar;
			outAngleDeg = bestFallbackAngle;
			return true;
		}
		return false;
	}

	void Starfield::Draw()
	{
		PROFILE_SCOPED()
		// XXX would be nice to get rid of the Pi:: stuff here
		if (!Pi::game || !Pi::player || Pi::player->GetFlightState() != Ship::HYPERSPACE) {
			float surge = 0.0f;
			if (Pi::player && Pi::player->IsHyperspaceJumpSurging()) {
				surge = Pi::player->GetHyperspaceJumpSurgeProgress();
			} else if (Pi::game) {
				surge = Pi::game->GetHyperspaceEntryFovFactor();
			}
			const float s2 = surge * surge;
			const float baseFov = Clamp(Pi::config ? Pi::config->Float("FOVVertical") : 65.0f, 30.0f, 120.0f);
			const float curFov = Clamp(Graphics::GetFov(), 10.0f, 150.0f);
			const float zoomMag = Clamp(baseFov / curFov, 0.70f, 2.50f);
			const float sizeScale = std::pow(zoomMag, 0.35f);
			const float zoomLift = 1.0f + 0.22f * std::max(0.0f, zoomMag - 1.0f);
			const float emitBoost = (1.18f * zoomLift) + 3.0f * s2;
			const float faintLift = Clamp(surge + 0.08f * std::max(0.0f, zoomMag - 1.0f), 0.0f, 1.0f);
			const Graphics::ViewportExtents vp = m_renderer->GetViewport();
			const int vpHeight = (vp.h > 0) ? vp.h : (m_renderer->GetWindowHeight() > 0 ? m_renderer->GetWindowHeight() : 1080);
			const float resScale = Clamp(float(vpHeight) / 1080.0f, 0.40f, 4.0f);
			m_material->SetPushConstant("starBoost"_hash, vector3f(sizeScale, emitBoost, faintLift), resScale);
			m_pointSprites->Draw(m_renderer, m_material.Get());
			if (Pi::AreSkyboxFillerStarsEnabled() && m_fillerCount > 0) {
				if (!m_fillerGenerated || m_fillerProceduralAligned != Pi::IsProceduralMilkyWayEnabled())
					GenerateFillerStars();
				m_fillerPointSprites->Draw(m_renderer, m_material.Get());
			}
		}
		// During hyperspace transit, screen transitions to pure white (no old tunnel streak animation).
	}

	MilkyWay::MilkyWay(Graphics::Renderer *renderer)
	{
		m_renderer = renderer;

		//build milky way model in two strips (about 256 verts)
		std::unique_ptr<Graphics::VertexArray> bottom(new VertexArray(ATTRIB_POSITION | ATTRIB_DIFFUSE));
		std::unique_ptr<Graphics::VertexArray> top(new VertexArray(ATTRIB_POSITION | ATTRIB_DIFFUSE));

		const Color dark(Color::BLANK);
		const Color bright(13, 13, 13, 13);

		//bottom
		float theta;
		for (theta = 0.0; theta < 2.f * float(M_PI); theta += 0.1f) {
			bottom->Add(
				vector3f(100.0f * sin(theta), float(-40.0 - 30.0 * noise(vector3d(sin(theta), 1.0, cos(theta)))), 100.0f * cos(theta)),
				dark);
			bottom->Add(
				vector3f(100.0f * sin(theta), float(5.0 * noise(vector3d(sin(theta), 0.0, cos(theta)))), 100.0f * cos(theta)),
				bright);
		}
		theta = 2.f * float(M_PI);
		bottom->Add(
			vector3f(100.0f * sin(theta), float(-40.0 - 30.0 * noise(vector3d(sin(theta), 1.0, cos(theta)))), 100.0f * cos(theta)),
			dark);
		bottom->Add(
			vector3f(100.0f * sin(theta), float(5.0 * noise(vector3d(sin(theta), 0.0, cos(theta)))), 100.0f * cos(theta)),
			bright);
		//top
		for (theta = 0; theta < 2.f * float(M_PI); theta += 0.1f) {
			top->Add(
				vector3f(100.0f * sin(theta), float(5.0 * noise(vector3d(sin(theta), 0.0, cos(theta)))), 100.0f * cos(theta)),
				bright);
			top->Add(
				vector3f(100.0f * sin(theta), float(40.0 + 30.0 * noise(vector3d(sin(theta), -1.0, cos(theta)))), 100.0f * cos(theta)),
				dark);
		}
		theta = 2.f * float(M_PI);
		top->Add(
			vector3f(100.0f * sin(theta), float(5.0 * noise(vector3d(sin(theta), 0.0, cos(theta)))), 100.0f * cos(theta)),
			bright);
		top->Add(
			vector3f(100.0f * sin(theta), float(40.0 + 30.0 * noise(vector3d(sin(theta), -1.0, cos(theta)))), 100.0f * cos(theta)),
			dark);

		Graphics::VertexFormatDesc fmt = VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
		//two strips in one buffer, but seems to work ok without degenerate triangles
		Graphics::VertexBuffer *vtxBuffer = renderer->CreateVertexBuffer(Graphics::BUFFER_USAGE_STATIC, bottom->GetNumVerts() + top->GetNumVerts(), fmt.bindings[0].stride);

		uint8_t *vtxPtr = vtxBuffer->Map<uint8_t>(Graphics::BUFFER_MAP_WRITE);
		size_t topSize = top->GetNumVerts() * fmt.bindings[0].stride;
		size_t bottomSize = bottom->GetNumVerts() * fmt.bindings[0].stride;

		top->PopulateRange(fmt, vtxPtr, topSize);
		bottom->PopulateRange(fmt, vtxPtr + topSize, bottomSize);

		vtxBuffer->Unmap();

		Graphics::MaterialDescriptor desc;
		Graphics::RenderStateDesc stateDesc;
		stateDesc.depthTest = false;
		stateDesc.depthWrite = false;
		stateDesc.primitiveType = Graphics::TRIANGLE_STRIP;

		m_material.Reset(m_renderer->CreateMaterial("starfield", desc, stateDesc, fmt));
		m_material->emissive = Color::WHITE;
		m_material->SetPushConstant("starBoost"_hash, vector3f(1.0f, 1.0f, 0.0f), 0.0f);

		m_meshObject.reset(m_renderer->CreateMeshObject(fmt, vtxBuffer));
	}

	void MilkyWay::Draw()
	{
		assert(m_meshObject);
		assert(m_material);
		m_renderer->DrawMesh(m_meshObject.get(), m_material.Get());
	}

	Container::Container(Graphics::Renderer *renderer, Random &rand) :
		m_renderer(renderer),
		m_milkyWay(renderer),
		m_starField(renderer),
		m_universeBox(renderer),
		m_drawFlags(DRAW_SKYBOX | DRAW_STARS)
	{
		m_universeBox.LoadCubeMap(rand);
	}

	Container::~Container()
	{
		if (s_lastDrawnBackground == this)
			s_lastDrawnBackground = nullptr;
	}

	Container *Container::GetLastDrawn()
	{
		return s_lastDrawnBackground;
	}

	void Container::PrepareProceduralSkybox(const SystemPath *systemPath, RefCountedPtr<Galaxy> galaxy)
	{
		m_universeBox.PrepareProceduralSkybox(systemPath, galaxy);
	}

	void Container::Draw(const matrix4x4d &transform)
	{
		PROFILE_SCOPED()
		s_lastDrawnBackground = this;
		m_lastTransform = transform;
		if (m_intensity <= 0.005f)
			return;
		m_renderer->SetTransform(matrix4x4f(transform));
		if (DRAW_SKYBOX & m_drawFlags) {
			m_universeBox.Draw();
		}
		if (DRAW_MILKY & m_drawFlags) {
			m_milkyWay.Draw();
		}
		if (DRAW_STARS & m_drawFlags) {
			auto Zup_to_Yup = matrix4x4f::FromRowMajor({
				0, 1, 0, 0,
				0, 0, 1, 0,
				1, 0, 0, 0,
				0, 0, 0, 1
			});
			m_renderer->SetTransform(matrix4x4f(transform) * Zup_to_Yup);
			m_starField.Draw();
		}
	}

	void Container::SetIntensity(float intensity)
	{
		PROFILE_SCOPED()
		intensity = Clamp(intensity, 0.0f, 1.0f);
		m_intensity = intensity;
		m_universeBox.SetIntensity(intensity);
		m_starField.SetIntensity(intensity);
		m_milkyWay.SetIntensity(intensity);
	}

	void Container::SetDrawFlags(const Uint32 flags)
	{
		m_drawFlags = flags;
	}

} //namespace Background
