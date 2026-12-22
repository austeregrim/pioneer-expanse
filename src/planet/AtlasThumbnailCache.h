// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _ATLASTHUMBNAILCACHE_H
#define _ATLASTHUMBNAILCACHE_H

#include "Color.h"
#include "JobQueue.h"
#include "RefCounted.h"
#include "galaxy/SystemPath.h"

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>

class Body;
class StarSystem;
class SystemBody;

namespace Graphics {
	class RenderTarget;
	class Renderer;
	class Texture;
} // namespace Graphics

// Amortized offscreen RenderTarget cache for procedural Tree View (Atlas) planet/star thumbnails.
class AtlasThumbnailCache {
public:
	struct PrepResult;

	static constexpr uint16_t THUMB_SIZE = 192;
	static constexpr size_t MAX_CACHED = 160;
	static constexpr size_t MAX_CONCURRENT_WARMUP = 3;
	static constexpr size_t MAX_PENDING_QUEUE = 128;

	struct LookupResult {
		bool ready = false;
		Graphics::Texture *texture = nullptr;
		float sphereRadiusUV = 0.0f;
		bool isBlackHole = false;
		bool isStar = false;
		bool isStation = false;
		uint64_t bakedFrame = 0;
	};

	AtlasThumbnailCache();
	~AtlasThumbnailCache();

	LookupResult RequestOrGet(Graphics::Renderer *renderer, RefCountedPtr<StarSystem> system, SystemBody *sbody);
	void ProcessQueue(Graphics::Renderer *renderer, int maxBakesPerFrame = 1);
	void Clear();
	void NotifyViewEntered();
	uint64_t GetFrameCounter() const { return m_frameCounter; }

private:
	struct CacheEntry {
		SystemPath path;
		std::unique_ptr<Graphics::RenderTarget> renderTarget;
		float sphereRadiusUV = 0.0f;
		bool isBlackHole = false;
		bool isStar = false;
		bool isStation = false;
		uint64_t bakedFrame = 0;
		uint64_t lastUsedFrame = 0;
	};

	struct PendingEntry {
		SystemPath path;
		RefCountedPtr<StarSystem> system;
		SystemBody *sbody = nullptr;
		Body *liveBody = nullptr;
		std::unique_ptr<Body> ownedBody;
		Color starTint = Color::WHITE;
		bool isStation = false;
		std::string stationModelName;
		bool liveAtmosOnly = false;
		bool started = false;
		int waitFrames = 0;
		std::shared_ptr<PrepResult> prepResult;
		Job::Handle prepJob;
	};

	void EvictIfNeeded();
	static Color ResolveStarTint(const StarSystem *system, const SystemBody *sbody);
	static std::string ResolveStationModelName(const SystemBody *sbody);

	std::map<SystemPath, CacheEntry> m_cache;
	std::map<std::string, CacheEntry> m_stationCache;
	std::deque<PendingEntry> m_pending;
	uint64_t m_frameCounter = 0;
	uint64_t m_viewFrames = 0;
	uint64_t m_lastColdStationLoadFrame = 0;
};

#endif /* _ATLASTHUMBNAILCACHE_H */
