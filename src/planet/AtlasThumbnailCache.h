// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _ATLASTHUMBNAILCACHE_H
#define _ATLASTHUMBNAILCACHE_H

#include "Color.h"
#include "RefCounted.h"
#include "galaxy/SystemPath.h"

#include <cstdint>
#include <deque>
#include <map>
#include <memory>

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
	static constexpr uint16_t THUMB_SIZE = 256;
	static constexpr size_t MAX_CACHED = 96;
	static constexpr size_t MAX_CONCURRENT_WARMUP = 4;

	struct LookupResult {
		bool ready = false;
		Graphics::Texture *texture = nullptr;
		float sphereRadiusUV = 0.0f;
		bool isBlackHole = false;
		bool isStar = false;
	};

	AtlasThumbnailCache();
	~AtlasThumbnailCache();

	LookupResult RequestOrGet(Graphics::Renderer *renderer, RefCountedPtr<StarSystem> system, SystemBody *sbody);
	void ProcessQueue(Graphics::Renderer *renderer, int maxBakesPerFrame = 2);
	void Clear();

private:
	struct CacheEntry {
		SystemPath path;
		std::unique_ptr<Graphics::RenderTarget> renderTarget;
		float sphereRadiusUV = 0.0f;
		bool isBlackHole = false;
		bool isStar = false;
		uint64_t lastUsedFrame = 0;
	};

	struct PendingEntry {
		SystemPath path;
		RefCountedPtr<StarSystem> system;
		SystemBody *sbody = nullptr;
		Body *liveBody = nullptr;
		std::unique_ptr<Body> ownedBody;
		Color starTint = Color::WHITE;
		int waitFrames = 0;
	};

	void EvictIfNeeded();
	static Color ResolveStarTint(const StarSystem *system, const SystemBody *sbody);

	std::map<SystemPath, CacheEntry> m_cache;
	std::deque<PendingEntry> m_pending;
	uint64_t m_frameCounter = 0;
};

#endif /* _ATLASTHUMBNAILCACHE_H */
