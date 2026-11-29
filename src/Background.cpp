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

		m_universeBox.reset(m_renderer->CreateMeshObject(fmt, vertexBuf));
		m_numCubemaps = GetNumSkyboxes();

		SetIntensity(1.0f);
	}

	void UniverseBox::Draw()
	{
		if (m_cubemap.Valid())
			m_renderer->DrawMesh(m_universeBox.get(), m_material.Get());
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
		m_material->SetPushConstant("starBoost"_hash, vector3f(1.0f, 1.0f, 0.0f), 0.0f);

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
		Color colorMin;
		Color colorMax;
		float brightnessFactor;
	};

	class SampleStarsTask : public Task {
	public:
		SampleStarsTask(RefCountedPtr<Galaxy> galaxy, const StarQueryInfo &info, int32_t starsLimit, StarInfo &stars, double &medianBrightness, TaskRange range) :
			Task(range),
			galaxy(galaxy),
			info(info),
			starsLimit(starsLimit),
			stars(stars),
			medianBrightness(medianBrightness)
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

							const bool isNear = distSqr < (60.0f * 60.0f);
							if (!isNear && stars.pos.size() >= size_t(starsLimit))
								continue;

							// add the colors and luminosities of all stars in a system together
							float luminositySystemSum = 0.0f;
							vector3f colorSystemSum(0.0f, 0.0f, 0.0f);
							for (size_t i = 0; i < ss->GetNumStars(); ++i) {
								luminositySystemSum += StarSystem::starLuminosities[ss->GetStarType(i)];
								Color col = StarSystem::starRealColors[ss->GetStarType(i)];
								colorSystemSum += vector3f(col.r, col.g, col.b) * StarSystem::starLuminosities[ss->GetStarType(i)];
							}

							if (!is_zero_exact(luminositySystemSum))
								colorSystemSum /= luminositySystemSum;

							Color col(colorSystemSum.x, colorSystemSum.y, colorSystemSum.z);
							col.r = Clamp(col.r, info.colorMin.r, info.colorMax.r);
							col.g = Clamp(col.g, info.colorMin.g, info.colorMax.g);
							col.b = Clamp(col.b, info.colorMin.b, info.colorMax.b);
							//const Color col(Color::PINK); // debug pink

							// Use positive logarithmic apparent flux scale so brighter/closer stars have larger positive values
							const float flux = luminositySystemSum / (4.0f * float(M_PI) * distSqr);
							const float brightness = (luminositySystemSum > 0.0f && flux > 0.0f) ? std::max(0.05f, logf(flux) + 24.0f) : 0.0f;

							stars.pos.push_back(distance.Normalized() * 1000.0f);
							stars.color.push_back(col);
							stars.brightness.push_back(brightness);
						}
					}
				}
			}

			// find the median brightness of all visible stars
			const size_t numStars = stars.pos.size();
			std::vector<uint32_t> sortedBrightnessIndex;
			sortedBrightnessIndex.reserve(numStars);

			for (uint32_t i = 0; i < numStars; ++i) {
				sortedBrightnessIndex.push_back(i);
			}

			std::sort(sortedBrightnessIndex.begin(), sortedBrightnessIndex.end(), [&](const uint32_t a, const uint32_t b) {
				return stars.brightness[a] > stars.brightness[b];
			});

			constexpr float medianPosition = 0.7;
			if (numStars > 0) {
				medianBrightness = stars.brightness[sortedBrightnessIndex[Clamp<uint32_t>(medianPosition * numStars, 0, numStars - 1)]];
			}
		}

		RefCountedPtr<Galaxy> galaxy;
		const StarQueryInfo info;
		const size_t starsLimit;
		StarInfo &stars;
		double &medianBrightness;
	};

	class SortStarsTask : public Task {
	public:
		SortStarsTask(const StarQueryInfo &info, StarInfo &stars, double medianBrightness) :
			info(info),
			stars(stars),
			medianBrightness(medianBrightness)
		{}

		// Do the brightness sort on worker threads using the worker's subset
		// of stars rather than on the main thread with all stars.
		void OnExecute(TaskRange) override
		{
			PROFILE_SCOPED()
			const size_t numStars = stars.pos.size();

			for (size_t i = 0; i < numStars; ++i) {
				// dividing through the median helps bringing the logarithmic brightnesses to a scale that is easier to work with
				const float ratio = (medianBrightness > 0.0) ? Clamp(stars.brightness[i] / float(medianBrightness), 0.0f, 2.3f) : 1.0f;
				constexpr float brightnessPower = 2.4f;
				const float brightness = std::pow(ratio, brightnessPower);

				// Keep almost all stars as exact 1px pinpoints (0.0); only brightest landmark stars get a subtle halo
				stars.brightness[i] = (brightness > 1.8f) ? Clamp(std::pow(brightness - 1.75f, 0.45f) * 0.65f * info.brightnessFactor, 0.3f, 1.6f) : 0.0f;

				// convert temporarily to floats to prevent narrowing errors
				Color4f colorF = stars.color[i].ToColor4f();

				// Keep dense stars delicate & balanced in brightness while preserving true spectral hue
				float colorMax = std::max({ colorF.r, colorF.g, colorF.b });
				if (colorMax > 0.0f) {
					float lumBoost = Clamp(0.09f + 0.80f * brightness, 0.09f, 0.92f);
					float scaledColorMax = colorMax * lumBoost;
					const float colorFactor = std::min(scaledColorMax, 1.0f) / colorMax;
					colorF *= colorFactor;
				}
				colorF.a = 1.0f;

				stars.color[i] = Color4ub(colorF);
			}
		}

		const StarQueryInfo info;
		StarInfo &stars;
		const double medianBrightness;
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

	void Starfield::Fill(Random &rand, const SystemPath *const systemPath, RefCountedPtr<Galaxy> galaxy)
	{
		PROFILE_SCOPED()

		// Statically calibrated astronomical starfield (~9,000 crisp stars per 65 deg FOV):
		// samples real nearby galaxy catalog stars plus abundant distant 1px pinpoints.
		constexpr Uint32 NUM_BG_STARS = 115000;
		m_animMesh.reset();

		constexpr float brightnessApparentSizeFactor = 1.0f;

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
		stars.pos.reserve(NUM_BG_STARS);
		stars.color.reserve(NUM_BG_STARS);
		stars.brightness.reserve(NUM_BG_STARS);

		//fill the array
		Uint32 num = 0;
		if (systemPath && galaxy.Valid()) {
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
			if (systemPath->HasValidSystem()) {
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
			info.colorMin = Color((Uint8)(m_rMin * 255), (Uint8)(m_gMin * 255), (Uint8)(m_bMin * 255));
			info.colorMax = Color((Uint8)(m_rMax * 255), (Uint8)(m_gMax * 255), (Uint8)(m_bMax * 255));
			info.brightnessFactor = brightnessApparentSizeFactor;

			// We want the main thread to participate in this work as well,
			// but don't split the number of stars too much that we have visible brightness "patches"
			// also we want a piece of at least size 1
			const uint32_t numTasks = std::min({ graph->GetNumWorkerThreads() + 1, 8U, uint32_t(info.sectorMax - info.sectorMin) });

			TaskSet *sampleStarsTaskSet = new TaskSet();

			int32_t starsLeft = NUM_BG_STARS;
			const double realRadius = info.sectorMax;
			const double realDensity = NUM_BG_STARS / (M_PI / 0.75 * realRadius * realRadius * realRadius);

			std::vector<StarInfo> taskStars(numTasks);
			std::vector<double> taskMedians(numTasks, 0.0);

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
				sampleStarsTaskSet->AddTask(new SampleStarsTask(galaxy, info, starsLimit, taskStars[i], taskMedians[i], { current, end - 1 }));
				current = end;
			}

			// We can't make progress until all stars are gathered, so run the
			// star collection on the 'main' thread as well.
			auto sampleHandle = graph->QueueTaskSet(sampleStarsTaskSet);
			graph->WaitForTaskSet(sampleHandle);

			double medianSum = 0.0;
			size_t medianCount = 0;
			for (size_t i = 0; i < numTasks; ++i) {
				if (!taskStars[i].pos.empty() && taskMedians[i] > 0.0) {
					medianSum += taskMedians[i];
					++medianCount;
				}
			}
			double medianBrightness = (medianCount > 0) ? (medianSum / double(medianCount)) : 12.0;

			TaskSet *sortStarsTaskSet = new TaskSet();
			for (size_t i = 0; i < numTasks; i++) {
				sortStarsTaskSet->AddTask(new SortStarsTask(info, taskStars[i], medianBrightness));
			}
			auto sortHandle = graph->QueueTaskSet(sortStarsTaskSet);
			graph->WaitForTaskSet(sortHandle);

			for(auto &item : taskStars) {
				stars.pos.insert(stars.pos.end(), item.pos.begin(), item.pos.end());
				stars.color.insert(stars.color.end(), item.color.begin(), item.color.end());
				stars.brightness.insert(stars.brightness.end(), item.brightness.begin(), item.brightness.end());
			}
		}
		num = stars.pos.size();
		Output("Stars picked from galaxy: %d\n", stars.pos.size());

		const Uint32 totalStars = std::max<Uint32>(NUM_BG_STARS, num);
		stars.pos.resize(totalStars);
		stars.color.resize(totalStars);
		stars.brightness.resize(totalStars);

		PROFILE_START_DESC("Generate Random Stars")
		// Lock procedural galactic plane, core bulge, and clusters to skybox.dds
		// Measured skybox.dds: plane normal = (0.052, 0.999, 0.000), core = (0.985, -0.061, 0.161).
		// Under Container::Draw's Zup_to_Yup transform (x_sky=y_star, y_sky=z_star, z_sky=x_star):
		const float coreAzimuth = std::atan2(0.985f, 0.161f);
		const float coreLat = -0.061f;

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
			clusters[c].theta = float(rand.Double(0.0, 2.0 * M_PI));
			clusters[c].lat = Clamp(float(rand.Double(-0.16, 0.16)) - 0.052f * std::sin(clusters[c].theta), -1.55f, 1.55f);
			clusters[c].spread = float(rand.Double(0.06, 0.14));
			clusters[c].blueTint = (c % 3 != 0);
		}

		// Fill remaining sky with galactic disc, central bulge, and open cluster 1px pinpoints
		Output("Generating %d random stars\n", totalStars - num);
		for (Uint32 i = num; i < totalStars; i++) {
			const double pop = rand.Double(0.0, 1.0);
			float theta = 0.0f;
			float lat = 0.0f;
			double magBias = 1.0;
			bool warmBulge = false;
			bool coolCluster = false;

			if (pop < 0.705) {
				// Galactic disc: tight exponential falloff toward galactic north/south poles
				const float sign = (rand.Double(0.0, 1.0) < 0.5) ? -1.0f : 1.0f;
				const float scale = (rand.Double(0.0, 1.0) < 0.70) ? 0.095f : 0.26f;
				const float uLat = float(std::max(rand.Double(0.0, 1.0), 1e-4));

				// Stronger longitudinal concentration from outer rim toward galactic core
				theta = float(rand.Double(0.0, 2.0 * M_PI));
				if (rand.Double(0.0, 1.0) < 0.48) {
					const float dCore = std::cos(theta - coreAzimuth) * 0.5f + 0.5f;
					if (rand.Double(0.0, 1.0) > 0.25 + 0.75 * dCore)
						theta = coreAzimuth + float(rand.Double(-0.85, 0.85));
				}
				lat = Clamp(sign * (-std::log(uLat)) * scale - 0.052f * std::sin(theta), -1.55f, 1.55f);
			} else if (pop < 0.985) {
				// Galactic core bulge locked to skybox.dds (+0.985, -0.061, +0.161)
				const float uLon = float(rand.Double(-1.0, 1.0) + rand.Double(-1.0, 1.0)) * 0.5f;
				const float uLat = float(rand.Double(-1.0, 1.0) + rand.Double(-1.0, 1.0)) * 0.5f;
				theta = coreAzimuth + uLon * 0.55f;
				lat = Clamp(coreLat + uLat * 0.17f, -1.55f, 1.55f);
				magBias = 1.18;
				warmBulge = true;
			} else {
				// Open star clusters / stellar nurseries with radial Gaussian falloff
				const StarCluster &cl = clusters[i % NUM_CLUSTERS];
				const float ang = float(rand.Double(0.0, 2.0 * M_PI));
				const float uR = float(std::max(rand.Double(0.0, 1.0), 1e-4));
				const float r = Clamp(cl.spread * std::sqrt(-2.0f * std::log(uR)) * 0.42f, 0.0f, cl.spread * 1.8f);
				theta = cl.theta + std::cos(ang) * r;
				lat = Clamp(cl.lat + std::sin(ang) * r * 0.85f, -1.55f, 1.55f);
				magBias = 1.05;
				coolCluster = cl.blueTint;
			}

			const float cosLat = std::cos(lat);
			const vector3f unitDir(cosLat * std::cos(theta), cosLat * std::sin(theta), std::sin(lat));
			const vector3f skyDir(unitDir.y, unitDir.z, unitDir.x);

			// Dark equatorial dust rift attenuation matching skybox-space plane
			double dustAtten = 1.0;
			const double planeDist = std::abs(double(skyDir.x) * 0.052 + double(skyDir.y) * 0.999);
			if (planeDist < 0.18) {
				const double riftN = noise(vector3d(skyDir * 5.0));
				if (riftN > 0.15) {
					const double latW = 1.0 - planeDist / 0.18;
					dustAtten = Clamp(1.0 - ((riftN - 0.15) / 0.55) * 0.78 * latW, 0.18, 1.0);
				}
			}

			const double uMag = rand.Double(0.0, 1.0);
			const double mag = std::pow(uMag, 3.6);
			const double colScale = Clamp((16.0 + mag * 155.0) * magBias * dustAtten, 12.0, 200.0);

			double rW = rand.Double(m_rMin, m_rMax);
			double gW = rand.Double(m_gMin, m_gMax);
			double bW = rand.Double(m_bMin, m_bMax);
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

			stars.pos[i] = unitDir * 1000.0f;
			stars.color[i] = col;
			stars.brightness[i] = 0.0f;
			num++;
		}
		PROFILE_STOP()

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

		Output("Final stars number: %d\n", num);

		m_pointSprites->SetData(totalStars, std::move(stars.pos), std::move(stars.color), std::move(stars.brightness));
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
			const float emitBoost = (0.95f * zoomLift) + 3.0f * s2;
			const float faintLift = Clamp(surge + 0.08f * std::max(0.0f, zoomMag - 1.0f), 0.0f, 1.0f);
			m_material->SetPushConstant("starBoost"_hash, vector3f(sizeScale, emitBoost, faintLift), 0.0f);
			m_pointSprites->Draw(m_renderer, m_material.Get());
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

	void Container::Draw(const matrix4x4d &transform)
	{
		PROFILE_SCOPED()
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
