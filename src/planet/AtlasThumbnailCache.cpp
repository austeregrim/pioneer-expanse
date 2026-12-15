// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "AtlasThumbnailCache.h"

#include "BaseSphere.h"
#include "Game.h"
#include "Pi.h"
#include "Planet.h"
#include "Space.h"
#include "Star.h"
#include "TerrainBody.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "graphics/RenderTarget.h"
#include "graphics/Renderer.h"
#include "planet/PlanetGlobeRenderer.h"

AtlasThumbnailCache::AtlasThumbnailCache() = default;
AtlasThumbnailCache::~AtlasThumbnailCache()
{
	Clear();
}

void AtlasThumbnailCache::Clear()
{
	m_pending.clear();
	m_cache.clear();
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

	const SystemPath path = sbody->GetPath();
	auto cachedIt = m_cache.find(path);
	if (cachedIt != m_cache.end() && cachedIt->second.renderTarget) {
		cachedIt->second.lastUsedFrame = m_frameCounter;
		out.ready = true;
		out.texture = cachedIt->second.renderTarget->GetColorTexture();
		out.sphereRadiusUV = cachedIt->second.sphereRadiusUV;
		out.isBlackHole = cachedIt->second.isBlackHole;
		out.isStar = cachedIt->second.isStar;
		return out;
	}

	// Already queued?
	for (const PendingEntry &pe : m_pending) {
		if (pe.path == path)
			return out;
	}

	PendingEntry entry;
	entry.path = path;
	entry.system = system;
	entry.sbody = sbody;
	entry.starTint = ResolveStarTint(system.Get(), sbody);

	// Reuse live Space body if viewing the active system
	if (Pi::game && Pi::game->GetSpace() && Pi::game->GetSpace()->GetStarSystem()) {
		if (Pi::game->GetSpace()->GetStarSystem()->GetPath().IsSameSystem(system->GetPath())) {
			entry.liveBody = Pi::game->GetSpace()->FindBodyForPath(&path);
		}
	}

	if (!entry.liveBody) {
		if (m_pending.size() >= MAX_CONCURRENT_WARMUP * 2)
			return out;
		if (sbody->GetSuperType() == SystemBody::SUPERTYPE_STAR) {
			entry.ownedBody.reset(new Star(sbody));
		} else {
			entry.ownedBody.reset(new Planet(sbody));
		}
	}

	m_pending.push_back(std::move(entry));
	return out;
}

void AtlasThumbnailCache::ProcessQueue(Graphics::Renderer *renderer, int maxBakesPerFrame)
{
	++m_frameCounter;
	if (!renderer || m_pending.empty())
		return;

	int bakesDone = 0;
	size_t checked = 0;
	const size_t initialCount = m_pending.size();

	while (!m_pending.empty() && checked < initialCount) {
		++checked;
		PendingEntry entry = std::move(m_pending.front());
		m_pending.pop_front();

		Body *body = entry.liveBody ? entry.liveBody : entry.ownedBody.get();
		if (!body)
			continue;

		TerrainBody *tb = body->IsType(ObjectType::TERRAINBODY) ? static_cast<TerrainBody *>(body) : nullptr;
		if (entry.ownedBody && tb && tb->GetBaseSphere()) {
			// Ensure remote GeoSphere/GasGiant patches advance even when Game is paused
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
				ce.lastUsedFrame = m_frameCounter;
				m_cache[entry.path] = std::move(ce);
				++bakesDone;
			}
		}
		// entry.ownedBody (if any) is destroyed immediately after baking
	}
}
