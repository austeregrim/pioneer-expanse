// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef SECTORCACHE_H
#define SECTORCACHE_H

#include "JobQueue.h"
#include "RefCounted.h"
#include "galaxy/SystemPath.h"
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

class GalaxyGenerator;
class Galaxy;

template <typename T, typename CompareT>
class GalaxyObjectCache {
	friend T;

public:
	static const std::string CACHE_NAME;

	using Self = GalaxyObjectCache<T, CompareT>;

	GalaxyObjectCache(Galaxy *galaxy) :
		m_galaxy(galaxy),
		m_cacheHits(0),
		m_cacheHitsSlave(0),
		m_cacheMisses(0) {}
	~GalaxyObjectCache();

	RefCountedPtr<T> GetCached(const SystemPath &path);
	RefCountedPtr<T> GetIfCached(const SystemPath &path) const;

	void ClearCache(); // Completely clear slave caches
	void ErasePath(const SystemPath &path);
	bool IsEmpty() { return m_attic.empty(); }

	template <typename Fn>
	void ForEachAlive(Fn &&fn)
	{
		for (auto &kv : m_attic) {
			if (kv.second) fn(kv.second);
		}
	}

	void OutputCacheStatistics(bool reset = true);

	typedef std::vector<SystemPath> PathVector;
	typedef std::map<SystemPath, RefCountedPtr<T>, CompareT> CacheMap;
	typedef std::map<SystemPath, T *, CompareT> AtticMap;
	typedef std::function<void()> CacheFilledCallback;

	class Slave : public RefCounted {
		friend class GalaxyObjectCache<T, CompareT>;

	public:
		RefCountedPtr<T> GetCached(const SystemPath &path);
		RefCountedPtr<T> GetIfCached(const SystemPath &path);
		typename CacheMap::const_iterator Begin() const { return m_cache.begin(); }
		typename CacheMap::const_iterator End() const { return m_cache.end(); }

		void FillCache(const PathVector &paths, CacheFilledCallback callback = CacheFilledCallback());
		void Erase(const SystemPath &path);
		void Erase(const typename CacheMap::const_iterator &it);
		void ClearCache();
		bool IsEmpty() { return m_cache.empty(); }
		~Slave();

	private:
		GalaxyObjectCache *m_master;
		RefCountedPtr<Galaxy> m_galaxy;
		CacheMap m_cache;
		JobSet m_jobs;

		Slave(GalaxyObjectCache *master, RefCountedPtr<Galaxy> galaxy, JobQueue *jobQueue);
		void MasterDeleted();
		void AddToCache(std::vector<RefCountedPtr<T>> &objects);
	};

	RefCountedPtr<Slave> NewSlaveCache();

private:
	static const unsigned CACHE_JOB_SIZE = 100;
	static const size_t PIN_CACHE_SIZE;

	void AddToCache(std::vector<RefCountedPtr<T>> &objects);
	void PinInCache(const SystemPath &path, const RefCountedPtr<T> &obj);
	bool HasCached(const SystemPath &path) const;
	void RemoveFromAttic(const SystemPath &path);

	// ********************************************************************************
	// Overloaded Job class to handle generating a collection of sectors
	// ********************************************************************************
	class CacheJob : public Job {
	public:
		CacheJob(std::unique_ptr<std::vector<SystemPath>> path, Slave *slaveCache, RefCountedPtr<Galaxy> galaxy, CacheFilledCallback callback = CacheFilledCallback());

		virtual void OnRun(); // RUNS IN ANOTHER THREAD!! MUST BE THREAD SAFE!
		virtual void OnFinish(); // runs in primary thread of the context
		virtual void OnCancel() {} // runs in primary thread of the context

	protected:
		std::unique_ptr<std::vector<SystemPath>> m_paths;
		std::vector<RefCountedPtr<T>> m_objects;
		Slave *m_slaveCache;
		RefCountedPtr<Galaxy> m_galaxy;
		RefCountedPtr<GalaxyGenerator> m_galaxyGenerator;
		CacheFilledCallback m_callback;
	};

	Galaxy *m_galaxy;
	std::set<Slave *> m_slaves;
	AtticMap m_attic; // Those contains non-refcounted pointers which are kept alive by RefCountedPtrs in slave caches
		// or elsewhere. The Sector destructor ensures that it is removed from here.
		// This ensures, that there is only ever one object for each Sector.

	using PinEntry = std::pair<SystemPath, RefCountedPtr<T>>;
	using PinList = std::list<PinEntry>;
	PinList m_pinList;
	std::map<SystemPath, typename PinList::iterator, CompareT> m_pinIndex;

	unsigned long long m_cacheHits;
	unsigned long long m_cacheHitsSlave;
	unsigned long long m_cacheMisses;
};

class Sector;
typedef GalaxyObjectCache<Sector, SystemPath::LessSectorOnly> SectorCache;

class StarSystem;
typedef GalaxyObjectCache<StarSystem, SystemPath::LessSystemOnly> StarSystemCache;

#endif
