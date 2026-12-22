// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "AtlasThumbnailCache.h"

#include "BaseSphere.h"
#include "Game.h"
#include "GasGiant.h"
#include "GasGiantJobs.h"
#include "GeoSphere.h"
#include "ModelCache.h"
#include "Pi.h"
#include "Planet.h"
#include "Random.h"
#include "Space.h"
#include "SpaceStationType.h"
#include "Star.h"
#include "TerrainBody.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "graphics/RenderTarget.h"
#include "graphics/Renderer.h"
#include "planet/PlanetGlobeRenderer.h"
#include "terrain/Terrain.h"

#include <algorithm>
#include <atomic>

struct AtlasThumbnailCache::PrepResult {
	std::atomic<bool> done{ false };
	BaseSphere::PrebuiltInitData initData;
};

namespace {

vector3d GetSpherePointFromCorners(const double x, const double y, const vector3d *corners)
{
	return (corners[0] + x * (1.0 - y) * (corners[1] - corners[0]) + x * y * (corners[2] - corners[0]) + (1.0 - x) * y * (corners[3] - corners[0])).Normalized();
}

class AtlasThumbnailPrepJob : public Job {
public:
	AtlasThumbnailPrepJob(
		RefCountedPtr<StarSystem> system,
		const SystemBody *sbody,
		std::shared_ptr<AtlasThumbnailCache::PrepResult> result,
		bool atmosOnly,
		int gasThumbSize) :
		m_system(std::move(system)),
		m_sbody(sbody),
		m_result(std::move(result)),
		m_atmosOnly(atmosOnly),
		m_gasThumbSize(gasThumbSize)
	{
	}

	void OnRun() override
	{
		if (m_sbody && m_result) {
			const bool needsAtmos = (m_sbody->GetSuperType() != SystemBody::SUPERTYPE_STAR) &&
				(m_sbody->HasAtmosphere() || m_sbody->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT);
			if (needsAtmos) {
				m_sbody->CalcAtmosphereParams(m_result->initData.atmosParams);
				m_result->initData.hasAtmosParams = true;
			}

			if (!m_atmosOnly) {
				m_result->initData.terrain.Reset(Terrain::InstanceThumbnailTerrain(m_sbody));
				if (m_result->initData.terrain.Valid()) {
					if (m_sbody->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT) {
						const int dim = std::max(8, m_gasThumbSize);
						const double fracStep = 1.0 / double(dim - 1);
						const Terrain *pTerrain = m_result->initData.terrain.Get();
						for (int i = 0; i < NUM_PATCHES; ++i) {
							Color *colors = new Color[size_t(dim) * size_t(dim)];
							const vector3d *corners = &GasGiantJobs::GetPatchFaces(i, 0);
							for (int v = 0; v < dim; ++v) {
								const double vstep = double(v) * fracStep;
								for (int u = 0; u < dim; ++u) {
									const double ustep = double(u) * fracStep;
									const vector3d p = GetSpherePointFromCorners(ustep, vstep, corners);
									const vector3d colour = pTerrain->GetColor(p, 0.0, p);
									Color &col = colors[u + v * dim];
									col.r = Uint8(Clamp(colour.x * 255.0, 0.0, 255.0));
									col.g = Uint8(Clamp(colour.y * 255.0, 0.0, 255.0));
									col.b = Uint8(Clamp(colour.z * 255.0, 0.0, 255.0));
									col.a = 255;
								}
							}
							m_result->initData.gasFaceColors[i].reset(colors);
						}
						m_result->initData.gasThumbSize = dim;
					} else {
						const vector3d probeDir(0.0, 1.0, 0.0);
						double probeHeight = 0.0;
						m_result->initData.terrain->GetHeights(&probeDir, &probeHeight, 1);
					}
				}
			}
		}
		if (m_result) {
			m_result->done.store(true, std::memory_order_release);
		}
	}

	void OnFinish() override {}

private:
	RefCountedPtr<StarSystem> m_system;
	const SystemBody *m_sbody = nullptr;
	std::shared_ptr<AtlasThumbnailCache::PrepResult> m_result;
	bool m_atmosOnly = false;
	int m_gasThumbSize = 16;
};

} // namespace

AtlasThumbnailCache::AtlasThumbnailCache() = default;
AtlasThumbnailCache::~AtlasThumbnailCache()
{
	Clear();
}

void AtlasThumbnailCache::Clear()
{
	m_pending.clear();
	m_cache.clear();
	m_stationCache.clear();
}

void AtlasThumbnailCache::NotifyViewEntered()
{
	m_viewFrames = 0;
}

Color AtlasThumbnailCache::ResolveStarTint(const StarSystem *system, const SystemBody *sbody)
{
	if (!system)
		return Color::WHITE;
	if (sbody && sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR)
		return sbody->GetStarColor();
	for (const SystemBody *star : system->GetStars()) {
		if (star)
			return star->GetStarColor();
	}
	return Color::WHITE;
}

std::string AtlasThumbnailCache::ResolveStationModelName(const SystemBody *sbody)
{
	if (!sbody)
		return std::string();
	const SpaceStationType *stType = nullptr;
	const std::string &stationTypeName = sbody->GetSpaceStationType();
	if (!stationTypeName.empty()) {
		stType = SpaceStationType::FindByName(stationTypeName);
	}
	if (!stType) {
		Random rand(sbody->GetSeed());
		stType = SpaceStationType::RandomStationType(rand, false);
	}
	return stType ? stType->ModelName() : std::string();
}

void AtlasThumbnailCache::EvictIfNeeded()
{
	while (m_cache.size() >= MAX_CACHED) {
		auto oldestIt = m_cache.begin();
		for (auto it = m_cache.begin(); it != m_cache.end(); ++it) {
			if (it->second.lastUsedFrame < oldestIt->second.lastUsedFrame) {
				oldestIt = it;
			}
		}
		if (oldestIt != m_cache.end())
			m_cache.erase(oldestIt);
		else
			break;
	}
}

AtlasThumbnailCache::LookupResult AtlasThumbnailCache::RequestOrGet(
	Graphics::Renderer *renderer,
	RefCountedPtr<StarSystem> system,
	SystemBody *sbody)
{
	LookupResult out;
	if (!renderer || !system || !sbody)
		return out;

	if (sbody->GetSuperType() == SystemBody::SUPERTYPE_STARPORT) {
		const std::string modelName = ResolveStationModelName(sbody);
		if (modelName.empty())
			return out;

		auto stationIt = m_stationCache.find(modelName);
		if (stationIt != m_stationCache.end() && stationIt->second.renderTarget) {
			stationIt->second.lastUsedFrame = m_frameCounter;
			out.ready = true;
			out.texture = stationIt->second.renderTarget->GetColorTexture();
			out.sphereRadiusUV = stationIt->second.sphereRadiusUV;
			out.isBlackHole = false;
			out.isStar = false;
			out.isStation = true;
			out.bakedFrame = stationIt->second.bakedFrame;
			return out;
		}

		for (const PendingEntry &pe : m_pending) {
			if (pe.isStation && pe.stationModelName == modelName)
				return out;
		}

		if (m_pending.size() >= MAX_PENDING_QUEUE)
			return out;

		PendingEntry entry;
		entry.path = sbody->GetPath();
		entry.system = system;
		entry.sbody = sbody;
		entry.isStation = true;
		entry.stationModelName = modelName;
		m_pending.push_back(std::move(entry));
		return out;
	}

	const SystemPath path = sbody->GetPath();
	auto cachedIt = m_cache.find(path);
	if (cachedIt != m_cache.end() && cachedIt->second.renderTarget) {
		cachedIt->second.lastUsedFrame = m_frameCounter;
		out.ready = true;
		out.texture = cachedIt->second.renderTarget->GetColorTexture();
		out.sphereRadiusUV = cachedIt->second.sphereRadiusUV;
		out.isBlackHole = cachedIt->second.isBlackHole;
		out.isStar = cachedIt->second.isStar;
		out.isStation = cachedIt->second.isStation;
		out.bakedFrame = cachedIt->second.bakedFrame;
		return out;
	}

	// Already queued?
	for (const PendingEntry &pe : m_pending) {
		if (!pe.isStation && pe.path == path)
			return out;
	}

	if (m_pending.size() >= MAX_PENDING_QUEUE)
		return out;

	PendingEntry entry;
	entry.path = path;
	entry.system = system;
	entry.sbody = sbody;
	entry.isStation = false;
	entry.starTint = ResolveStarTint(system.Get(), sbody);

	m_pending.push_back(std::move(entry));
	return out;
}

void AtlasThumbnailCache::ProcessQueue(Graphics::Renderer *renderer, int maxBakesPerFrame)
{
	++m_frameCounter;
	++m_viewFrames;
	if (!renderer || m_pending.empty())
		return;

	size_t activeWarmups = 0;
	for (const PendingEntry &pe : m_pending) {
		if (!pe.isStation && (pe.started || pe.prepResult))
			++activeWarmups;
	}

	int bakesDone = 0;
	bool createdOwnedThisFrame = false;
	size_t checked = 0;
	const size_t initialCount = m_pending.size();

	while (!m_pending.empty() && checked < initialCount) {
		++checked;
		PendingEntry entry = std::move(m_pending.front());
		m_pending.pop_front();

		if (entry.isStation) {
			if (entry.stationModelName.empty())
				continue;
			if (m_stationCache.find(entry.stationModelName) != m_stationCache.end())
				continue;

			const bool modelLoaded = Pi::modelCache && Pi::modelCache->HasModel(entry.stationModelName);
			if (!modelLoaded) {
				if (bakesDone > 0 || createdOwnedThisFrame || m_viewFrames < 2 || (m_frameCounter - m_lastColdStationLoadFrame < 3)) {
					m_pending.push_back(std::move(entry));
					continue;
				}
			} else if (bakesDone >= maxBakesPerFrame) {
				m_pending.push_back(std::move(entry));
				continue;
			}

			Graphics::RenderTargetDesc rtDesc(THUMB_SIZE, THUMB_SIZE, Graphics::TEXTURE_RGBA_8888, Graphics::TEXTURE_DEPTH, false, 0);
			std::unique_ptr<Graphics::RenderTarget> rt(renderer->CreateRenderTarget(rtDesc));
			if (rt) {
				const PlanetThumbnailRenderResult res = PlanetGlobeRenderer::RenderStationThumbnail(
					renderer, rt.get(), entry.system.Get(), entry.sbody);
				if (res.rendered) {
					CacheEntry ce;
					ce.path = entry.path;
					ce.renderTarget = std::move(rt);
					ce.sphereRadiusUV = res.sphereRadiusUV;
					ce.isBlackHole = false;
					ce.isStar = false;
					ce.isStation = true;
					ce.bakedFrame = m_frameCounter;
					ce.lastUsedFrame = m_frameCounter;
					m_stationCache[entry.stationModelName] = std::move(ce);
					++bakesDone;
					if (!modelLoaded) {
						m_lastColdStationLoadFrame = m_frameCounter;
					}
				}
			}
			continue;
		}

		if (!entry.started && !entry.prepResult) {
			// Reuse live Space body if viewing the active system and it is already ready
			Body *candidateLive = nullptr;
			if (Pi::game && Pi::game->GetSpace() && Pi::game->GetSpace()->GetStarSystem() && entry.system) {
				if (Pi::game->GetSpace()->GetStarSystem()->GetPath().IsSameSystem(entry.system->GetPath())) {
					candidateLive = Pi::game->GetSpace()->FindBodyForPath(&entry.path);
				}
			}

			if (candidateLive) {
				TerrainBody *tbLive = candidateLive->IsType(ObjectType::TERRAINBODY)
					? static_cast<TerrainBody *>(candidateLive)
					: nullptr;
				const bool isLiveGasGiant = (entry.sbody->GetSuperType() == SystemBody::SUPERTYPE_GAS_GIANT);
				const bool liveReady = tbLive && tbLive->IsBaseSphereReady();
				const bool liveMatReady = tbLive && tbLive->GetBaseSphere() && tbLive->GetBaseSphere()->GetSurfaceMaterial().Valid();

				if (isLiveGasGiant) {
					// Never force-initialize an unready live GasGiant on the main thread
					if (liveReady && liveMatReady) {
						entry.liveBody = candidateLive;
						entry.started = true;
						++activeWarmups;
					}
				} else if (!tbLive || liveReady) {
					entry.liveBody = candidateLive;
					if (tbLive && !liveMatReady && entry.sbody->HasAtmosphere()) {
						if (activeWarmups >= MAX_CONCURRENT_WARMUP) {
							entry.liveBody = nullptr;
							m_pending.push_back(std::move(entry));
							continue;
						}
						entry.liveAtmosOnly = true;
						entry.prepResult = std::make_shared<PrepResult>();
						entry.prepJob = Pi::GetAsyncJobQueue()->Queue(new AtlasThumbnailPrepJob(
							entry.system, entry.sbody, entry.prepResult, true, 16));
						++activeWarmups;
					} else {
						entry.started = true;
						++activeWarmups;
					}
				}
			}

			if (!entry.started && !entry.prepResult) {
				if (activeWarmups >= MAX_CONCURRENT_WARMUP) {
					m_pending.push_back(std::move(entry));
					continue;
				}
				const int gasThumbSize = renderer->IsEnhancedGraphicsEnabled() ? 16 : 32;
				entry.prepResult = std::make_shared<PrepResult>();
				entry.prepJob = Pi::GetAsyncJobQueue()->Queue(new AtlasThumbnailPrepJob(
					entry.system, entry.sbody, entry.prepResult, false, gasThumbSize));
				++activeWarmups;
			}
		}

		if (entry.prepResult && !entry.prepResult->done.load(std::memory_order_acquire)) {
			m_pending.push_back(std::move(entry));
			continue;
		}

		if (!entry.started && entry.prepResult) {
			if (entry.liveBody && entry.liveAtmosOnly) {
				TerrainBody *tbLive = entry.liveBody->IsType(ObjectType::TERRAINBODY)
					? static_cast<TerrainBody *>(entry.liveBody)
					: nullptr;
				if (tbLive && tbLive->GetBaseSphere() && entry.prepResult->initData.hasAtmosParams) {
					tbLive->GetBaseSphere()->SetPrebuiltAtmosphereParams(entry.prepResult->initData.atmosParams);
				}
				entry.prepJob = Job::Handle();
				entry.prepResult.reset();
				entry.started = true;
			} else if (!createdOwnedThisFrame) {
				createdOwnedThisFrame = true;
				GeoSphere::SetThumbnailBakeMode(true);
				BaseSphere::SetPrebuiltInitData(&entry.prepResult->initData);
				if (entry.sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR) {
					entry.ownedBody.reset(new Star(entry.sbody));
				} else {
					entry.ownedBody.reset(new Planet(entry.sbody));
				}
				entry.ownedBody->SetLabel(entry.sbody->GetName());
				BaseSphere::SetPrebuiltInitData(nullptr);
				GeoSphere::SetThumbnailBakeMode(false);
				entry.prepJob = Job::Handle();
				entry.prepResult.reset();
				entry.started = true;

				TerrainBody *tbOwned = entry.ownedBody->IsType(ObjectType::TERRAINBODY)
					? static_cast<TerrainBody *>(entry.ownedBody.get())
					: nullptr;
				if (tbOwned && tbOwned->GetBaseSphere()) {
					tbOwned->GetBaseSphere()->EnsureInitialized();
					tbOwned->GetBaseSphere()->Update();
				}
			} else {
				m_pending.push_back(std::move(entry));
				continue;
			}
		}

		Body *body = entry.liveBody ? entry.liveBody : entry.ownedBody.get();
		if (!body)
			continue;

		TerrainBody *tb = body->IsType(ObjectType::TERRAINBODY) ? static_cast<TerrainBody *>(body) : nullptr;
		if (entry.ownedBody && tb && tb->GetBaseSphere()) {
			// Ensure lightweight thumbnail GeoSphere/GasGiant patches advance even when Game is paused
			tb->GetBaseSphere()->EnsureInitialized();
			tb->GetBaseSphere()->Update();
		}

		++entry.waitFrames;
		const bool ready = !tb || tb->IsBaseSphereReady() || (entry.waitFrames >= 90 && tb->HasBaseSphereFallback());

		if (!ready || bakesDone >= maxBakesPerFrame) {
			m_pending.push_back(std::move(entry));
			continue;
		}

		EvictIfNeeded();

		Graphics::RenderTargetDesc rtDesc(THUMB_SIZE, THUMB_SIZE, Graphics::TEXTURE_RGBA_8888, Graphics::TEXTURE_DEPTH, false, 0);
		std::unique_ptr<Graphics::RenderTarget> rt(renderer->CreateRenderTarget(rtDesc));
		if (rt) {
			const PlanetThumbnailRenderResult res = PlanetGlobeRenderer::RenderBodyThumbnail(
				renderer, rt.get(), body, entry.sbody, entry.starTint);
			if (res.rendered) {
				CacheEntry ce;
				ce.path = entry.path;
				ce.renderTarget = std::move(rt);
				ce.sphereRadiusUV = res.sphereRadiusUV;
				ce.isBlackHole = res.isBlackHole;
				ce.isStar = res.isStar;
				ce.isStation = false;
				ce.bakedFrame = m_frameCounter;
				ce.lastUsedFrame = m_frameCounter;
				m_cache[entry.path] = std::move(ce);
				++bakesDone;
			}
		}
		// entry.ownedBody (if any) is destroyed immediately after baking
	}
}
