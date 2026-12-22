// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Terrain.h"
#include "PlanetaryGeology.h"

#include "FileSystem.h"
#include "FloatComparison.h"
#include "GameConfig.h"
#include "MathUtil.h"
#include "perlin.h"
#include "core/macros.h"
#include "core/Log.h"
#include "../galaxy/SystemBody.h"

#include <cstring>
#include <mutex>
#include <unordered_map>

namespace {
	thread_local bool s_terrainThumbnailMode = false;

	struct TerrainThumbnailModeGuard {
		bool prev;
		explicit TerrainThumbnailModeGuard(bool enable) :
			prev(s_terrainThumbnailMode)
		{
			s_terrainThumbnailMode = enable;
		}
		~TerrainThumbnailModeGuard()
		{
			s_terrainThumbnailMode = prev;
		}
	};

	struct CachedThumbHeightMap {
		int width = 0;
		int height = 0;
		bool isI16 = false;
		double heightScaling = 0.0;
		double minh = 0.0;
		std::vector<Sint16> dataI16;
		std::vector<Uint16> dataU16;
	};

	std::mutex s_thumbHmapMutex;
	std::unordered_map<std::string, CachedThumbHeightMap> s_thumbHmapCache;
} // namespace

// static instancer. selects the best height and color classes for the body
Terrain *Terrain::InstanceTerrain(const SystemBody *body)
{
	// special case for heightmaps
	// XXX this is terrible but will do for now until we get a unified
	// heightmap setup. if you add another height fractal, remember to change
	// the check in CustomSystem::l_height_map / SystemBodyData::LoadFromJson
	if (!body->GetHeightMapFilename().empty()) {
		const GeneratorInstancer choices[] = {
			InstanceGenerator<TerrainHeightMapped, TerrainColorEarthLikeHeightmapped>,
			InstanceGenerator<TerrainHeightMapped2, TerrainColorRock2>,
			InstanceGenerator<TerrainHeightMappedDry, TerrainColorDwarfPlanet>,
			InstanceGenerator<TerrainHeightMappedDry, TerrainColorVolcanic>
		};
		assert(body->GetHeightMapFractal() < COUNTOF(choices));
		return choices[body->GetHeightMapFractal()](body);
	}

	Random rand(body->GetSeed());

	GeneratorInstancer gi = 0;

	switch (body->GetType()) {

	case SystemBody::TYPE_BROWN_DWARF:
		gi = InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarBrownDwarf>;
		break;

	case SystemBody::TYPE_WHITE_DWARF:
		gi = InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarWhiteDwarf>;
		break;

	case SystemBody::TYPE_STAR_M:
	case SystemBody::TYPE_STAR_M_GIANT:
	case SystemBody::TYPE_STAR_M_SUPER_GIANT:
	case SystemBody::TYPE_STAR_M_HYPER_GIANT: {
		const GeneratorInstancer choices[] = {
			InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarM>,
			InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarM>,
			InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarK>,
			InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarG>
		};
		gi = choices[rand.Int32(COUNTOF(choices))];
		break;
	}

	case SystemBody::TYPE_STAR_K:
	case SystemBody::TYPE_STAR_K_GIANT:
	case SystemBody::TYPE_STAR_K_SUPER_GIANT:
	case SystemBody::TYPE_STAR_K_HYPER_GIANT: {
		const GeneratorInstancer choices[] = {
			InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarM>,
			InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarK>,
			InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarK>,
			InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarG>
		};
		gi = choices[rand.Int32(COUNTOF(choices))];
		break;
	}

	case SystemBody::TYPE_STAR_G:
	case SystemBody::TYPE_STAR_G_GIANT:
	case SystemBody::TYPE_STAR_G_SUPER_GIANT:
	case SystemBody::TYPE_STAR_G_HYPER_GIANT:
		gi = InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarG>;
		break;

	case SystemBody::TYPE_STAR_F:
	case SystemBody::TYPE_STAR_F_GIANT:
	case SystemBody::TYPE_STAR_F_HYPER_GIANT:
	case SystemBody::TYPE_STAR_F_SUPER_GIANT:
	case SystemBody::TYPE_STAR_A:
	case SystemBody::TYPE_STAR_A_GIANT:
	case SystemBody::TYPE_STAR_A_HYPER_GIANT:
	case SystemBody::TYPE_STAR_A_SUPER_GIANT:
	case SystemBody::TYPE_STAR_B:
	case SystemBody::TYPE_STAR_B_GIANT:
	case SystemBody::TYPE_STAR_B_SUPER_GIANT:
	case SystemBody::TYPE_STAR_B_WF:
	case SystemBody::TYPE_STAR_O:
	case SystemBody::TYPE_STAR_O_GIANT:
	case SystemBody::TYPE_STAR_O_HYPER_GIANT:
	case SystemBody::TYPE_STAR_O_SUPER_GIANT:
	case SystemBody::TYPE_STAR_O_WF:
		gi = InstanceGenerator<TerrainHeightEllipsoid, TerrainColorStarWhiteDwarf>;
		break;

	case SystemBody::TYPE_STAR_S_BH:
	case SystemBody::TYPE_STAR_IM_BH:
	case SystemBody::TYPE_STAR_SM_BH:
		gi = InstanceGenerator<TerrainHeightEllipsoid, TerrainColorBlack>;
		break;

	case SystemBody::TYPE_PLANET_GAS_GIANT: {
		const GeneratorInstancer choices[] = {
			InstanceGenerator<TerrainHeightFlat, TerrainColorGGJupiter>,
			InstanceGenerator<TerrainHeightFlat, TerrainColorGGSaturn>,
			InstanceGenerator<TerrainHeightFlat, TerrainColorGGSaturn2>,
			InstanceGenerator<TerrainHeightFlat, TerrainColorGGNeptune>,
			InstanceGenerator<TerrainHeightFlat, TerrainColorGGNeptune2>,
			InstanceGenerator<TerrainHeightFlat, TerrainColorGGUranus>,
			InstanceGenerator<TerrainHeightFlat, TerrainColorGGSaturn>
		};
		gi = choices[rand.Int32(COUNTOF(choices))];
		break;
	}

	case SystemBody::TYPE_PLANET_ASTEROID:
	case SystemBody::TYPE_PLANET_TERRESTRIAL:
		gi = InstanceGenerator<TerrainHeightGeological, TerrainColorGeological>;
		break;

	default:
		gi = InstanceGenerator<TerrainHeightFlat, TerrainColorWhite>;
		break;
	}

	return gi(body);
}

Terrain *Terrain::InstanceThumbnailTerrain(const SystemBody *body)
{
	TerrainThumbnailModeGuard guard(true);
	return InstanceTerrain(body);
}

static size_t bufread_or_die(void *ptr, size_t size, size_t nmemb, ByteRange &buf)
{
	size_t read_count = buf.read(static_cast<char *>(ptr), size, nmemb);
	if (read_count < nmemb) {
		Output("Error: failed to read file (truncated)\n");
		abort();
	}
	return read_count;
}

// XXX this sucks, but there isn't a reliable cross-platform way to get them
#ifndef INT16_MIN
#define INT16_MIN (-32767 - 1)
#endif
#ifndef INT16_MAX
#define INT16_MAX (32767)
#endif
#ifndef UINT16_MAX
#define UINT16_MAX (65535)
#endif

Terrain::Terrain(const SystemBody *body) :
	m_seed(body->GetSeed()),
	m_rand(body->GetSeed()),
	m_heightScaling(0),
	m_minh(0),
	m_minBody(body)
{

	// load the heightmap
	if (!body->GetHeightMapFilename().empty()) {
		if (s_terrainThumbnailMode) {
			const std::string cacheKey = body->GetHeightMapFilename() + "#" + std::to_string(body->GetHeightMapFractal());
			CachedThumbHeightMap cached;
			bool found = false;
			{
				std::lock_guard<std::mutex> lock(s_thumbHmapMutex);
				auto it = s_thumbHmapCache.find(cacheKey);
				if (it != s_thumbHmapCache.end()) {
					cached = it->second;
					found = true;
				}
			}

			if (!found) {
				RefCountedPtr<FileSystem::FileData> fdata = FileSystem::gameDataFiles.ReadFile(body->GetHeightMapFilename());
				if (!fdata) {
					Output("Error: could not open file '%s'\n", body->GetHeightMapFilename().c_str());
					abort();
				}

				ByteRange databuf = fdata->AsByteRange();
				int srcW = 0;
				int srcH = 0;
				switch (body->GetHeightMapFractal()) {
				case 0: {
					Uint16 v;
					bufread_or_die(&v, 2, 1, databuf);
					srcW = v;
					bufread_or_die(&v, 2, 1, databuf);
					srcH = v;
					const Uint32 pixelArea = Uint32(srcW) * Uint32(srcH);
					if (databuf.Size() < size_t(pixelArea) * sizeof(Sint16)) {
						Output("Error: failed to read file (truncated)\n");
						abort();
					}
					const Sint16 *srcPtr = reinterpret_cast<const Sint16 *>(databuf.begin);
					const int dstW = std::max(1, std::min<int>(srcW, 256));
					const int dstH = std::max(1, std::min<int>(srcH, 128));
					cached.width = dstW;
					cached.height = dstH;
					cached.isI16 = true;
					cached.dataI16.resize(size_t(dstW) * size_t(dstH));
					for (int dy = 0; dy < dstH; ++dy) {
						const int sy = (dy * srcH) / dstH;
						for (int dx = 0; dx < dstW; ++dx) {
							const int sx = (dx * srcW) / dstW;
							cached.dataI16[size_t(dy) * size_t(dstW) + size_t(dx)] = srcPtr[size_t(sy) * size_t(srcW) + size_t(sx)];
						}
					}
					break;
				}

				case 1:
				case 2:
				case 3: {
					Uint16 v;
					// XXX x and y reversed from above *sigh*
					bufread_or_die(&v, 2, 1, databuf);
					srcH = v;
					bufread_or_die(&v, 2, 1, databuf);
					srcW = v;

					double te;
					bufread_or_die(&te, 8, 1, databuf);
					cached.heightScaling = te;
					bufread_or_die(&te, 8, 1, databuf);
					cached.minh = te;

					const Uint32 pixelArea = Uint32(srcW) * Uint32(srcH);
					if (databuf.Size() < size_t(pixelArea) * sizeof(Uint16)) {
						Output("Error: failed to read file (truncated)\n");
						abort();
					}
					const Uint16 *srcPtr = reinterpret_cast<const Uint16 *>(databuf.begin);
					const int dstW = std::max(1, std::min<int>(srcW, 256));
					const int dstH = std::max(1, std::min<int>(srcH, 128));
					cached.width = dstW;
					cached.height = dstH;
					cached.isI16 = false;
					cached.dataU16.resize(size_t(dstW) * size_t(dstH));
					for (int dy = 0; dy < dstH; ++dy) {
						const int sy = (dy * srcH) / dstH;
						for (int dx = 0; dx < dstW; ++dx) {
							const int sx = (dx * srcW) / dstW;
							cached.dataU16[size_t(dy) * size_t(dstW) + size_t(dx)] = srcPtr[size_t(sy) * size_t(srcW) + size_t(sx)];
						}
					}
					break;
				}

				default:
					assert(0);
				}

				std::lock_guard<std::mutex> lock(s_thumbHmapMutex);
				auto inserted = s_thumbHmapCache.emplace(cacheKey, cached);
				if (!inserted.second)
					cached = inserted.first->second;
			}

			m_heightMapSizeX = cached.width;
			m_heightMapSizeY = cached.height;
			m_heightScaling = cached.heightScaling;
			m_minh = cached.minh;
			const size_t area = size_t(m_heightMapSizeX) * size_t(m_heightMapSizeY);
			if (cached.isI16) {
				m_heightMapI16.reset(new Sint16[area]);
				std::memcpy(m_heightMapI16.get(), cached.dataI16.data(), area * sizeof(Sint16));
			} else {
				m_heightMapU16.reset(new Uint16[area]);
				std::memcpy(m_heightMapU16.get(), cached.dataU16.data(), area * sizeof(Uint16));
			}
		} else {
			RefCountedPtr<FileSystem::FileData> fdata = FileSystem::gameDataFiles.ReadFile(body->GetHeightMapFilename());
			if (!fdata) {
				Output("Error: could not open file '%s'\n", body->GetHeightMapFilename().c_str());
				abort();
			}

			ByteRange databuf = fdata->AsByteRange();

			Sint16 minHMap = INT16_MAX, maxHMap = INT16_MIN;
			Uint16 minHMapScld = UINT16_MAX, maxHMapScld = 0;

			// XXX unify heightmap types
			switch (body->GetHeightMapFractal()) {
			case 0: {
				Uint16 v;
				bufread_or_die(&v, 2, 1, databuf);
				m_heightMapSizeX = v;
				bufread_or_die(&v, 2, 1, databuf);
				m_heightMapSizeY = v;
				const Uint32 heightmapPixelArea = (m_heightMapSizeX * m_heightMapSizeY);

				m_heightMapI16.reset(new Sint16[heightmapPixelArea]);
				bufread_or_die(m_heightMapI16.get(), sizeof(Sint16), heightmapPixelArea, databuf);
				break;
			}

			case 1:
			case 2:
			case 3: {
				Uint16 v;
				// XXX x and y reversed from above *sigh*
				bufread_or_die(&v, 2, 1, databuf);
				m_heightMapSizeY = v;
				bufread_or_die(&v, 2, 1, databuf);
				m_heightMapSizeX = v;
				const Uint32 heightmapPixelArea = (m_heightMapSizeX * m_heightMapSizeY);

				// read height scaling and min height which are doubles
				double te;
				bufread_or_die(&te, 8, 1, databuf);
				m_heightScaling = te;
				bufread_or_die(&te, 8, 1, databuf);
				m_minh = te;

				m_heightMapU16.reset(new Uint16[heightmapPixelArea]);
				bufread_or_die(m_heightMapU16.get(), sizeof(Uint16), heightmapPixelArea, databuf);
				break;
			}

			default:
				assert(0);
			}
			(void)minHMap;
			(void)maxHMap;
			(void)minHMapScld;
			(void)maxHMapScld;
		}
	}

	m_sealevel = Clamp(body->GetVolatileLiquid(), 0.0, 1.0);
	m_icyness = Clamp(body->GetVolatileIces(), 0.0, 1.0);
	m_volcanic = Clamp(body->GetVolcanicity(), 0.0, 1.0); // height scales with volcanicity as well
	m_surfaceEffects = 0;

	const double rad = m_minBody.m_radius;

	// calculate max height
	if (!body->GetHeightMapFilename().empty() && body->GetHeightMapFractal() >= 1) { // if scaled heightmap
		m_maxHeightInMeters = std::max(100.0, 1.05 * 65535.0 * m_heightScaling);
	} else {
		// max mountain height for earth-like planet (same mass, radius)
		const double safeMass = std::max(body->GetMass(), 1.0);
		const double radKm = rad * 0.001;
		const double boostU = Clamp((radKm - 1100.0) / (3200.0 - 1100.0), 0.0, 1.0);
		const double boostS = boostU * boostU * boostU * (boostU * (boostU * 6.0 - 15.0) + 10.0);
		const double planetBoost = 1.0 + 0.95 * boostS;
		m_maxHeightInMeters = std::max(100.0, ((9000.0 * rad * rad * (m_volcanic + 0.5 + 0.18 * boostS)) / (safeMass * 6.64e-12)) * planetBoost);

		// Physically-calibrated radius-dependent hydrostatic relief ceiling:
		// Hydrostatic bodies (R >= 380 km) scale smoothly from ~3.6% at 380 km to ~1.2% at Earth-scale,
		// with Mars/Earth-scale planetary relief boost (1.1k..3.2k km) for dramatic cordilleras & rifts,
		// while sub-hydrostatic potato asteroids (R < 380 km) transition smoothly up to 36%.
		const double iceRelax = 1.0 - 0.30 * Clamp((m_icyness - 0.35) / 0.65, 0.0, 1.0);
		double maxAllowedFrac = 0.36;
		if (radKm >= 380.0) {
			double hydroFrac = 0.012 + 0.024 * std::pow(380.0 / radKm, 0.85);
			hydroFrac *= (1.0 + 0.35 * m_volcanic);
			hydroFrac *= (1.0 + 0.45 * boostS);
			hydroFrac *= iceRelax;
			maxAllowedFrac = hydroFrac;
		} else {
			const double u = Clamp((std::log(std::max(radKm, 1.0)) - std::log(20.0)) / (std::log(380.0) - std::log(20.0)), 0.0, 1.0);
			const double s = u * u * u * (u * (u * 6.0 - 15.0) + 10.0);
			const double edgeHydro = 0.036 * iceRelax;
			maxAllowedFrac = 0.36 * (1.0 - s) + edgeHydro * s;
		}
		m_maxHeightInMeters = std::min(m_maxHeightInMeters, std::max(100.0, rad * maxAllowedFrac));
	}
	// and then in sphere normalized jizz
	m_maxHeight = m_maxHeightInMeters / rad;
	//Output("%s: max terrain height: %fm [%f]\n", m_minBody.name.c_str(), m_maxHeightInMeters, m_maxHeight);
	m_invMaxHeight = 1.0 / m_maxHeight;
	m_planetRadius = rad;
	m_invPlanetRadius = 1.0 / rad;
	m_planetEarthRadii = rad / EARTH_RADIUS;

	// NB: I don't know what this does but only the 1st entry was ever used, and only for Neptune and Jupiter colours
	m_entropy = m_rand.Double();

	// Pick some colors, mainly reds and greens
	for (int i = 0; i < int(COUNTOF(m_rockColor)); i++) {
		double r, g, b;
		r = m_rand.Double(0.3, 1.0);
		g = m_rand.Double(0.3, r);
		b = m_rand.Double(0.3, g);
		r = std::max(b, r * body->GetMetallicity());
		g = std::max(b, g * body->GetMetallicity());
		m_rockColor[i] = vector3d(r, g, b);
	}

	// Pick some darker colours mainly reds and greens
	for (int i = 0; i < int(COUNTOF(m_darkrockColor)); i++) {
		double r, g, b;
		r = m_rand.Double(0.05, 0.3);
		g = m_rand.Double(0.05, r);
		b = m_rand.Double(0.05, g);
		r = std::max(b, r * body->GetMetallicity());
		g = std::max(b, g * body->GetMetallicity());
		m_darkrockColor[i] = vector3d(r, g, b);
	}

	// grey colours, in case you simply must have a grey colour on a world with high metallicity
	for (int i = 0; i < int(COUNTOF(m_greyrockColor)); i++) {
		double g;
		g = m_rand.Double(0.3, 0.9);
		m_greyrockColor[i] = vector3d(g, g, g);
	}

	// Pick some plant colours, mainly greens
	// TODO take star class into account
	for (int i = 0; i < int(COUNTOF(m_plantColor)); i++) {
		double r, g, b;
		g = m_rand.Double(0.3, 1.0);
		r = m_rand.Double(0.3, g);
		b = m_rand.Double(0.2, r);
		g = std::max(r, g * body->GetLife());
		b *= (1.0 - body->GetLife());
		m_plantColor[i] = vector3d(r, g, b);
	}

	// Pick some darker plant colours mainly greens
	// TODO take star class into account
	for (int i = 0; i < int(COUNTOF(m_darkplantColor)); i++) {
		double r, g, b;
		g = m_rand.Double(0.05, 0.3);
		r = m_rand.Double(0.00, g);
		b = m_rand.Double(0.00, r);
		g = std::max(r, g * body->GetLife());
		b *= (1.0 - body->GetLife());
		m_darkplantColor[i] = vector3d(r, g, b);
	}

	// Pick some sand colours, mainly yellow
	// TODO let some planetary value scale this colour
	for (int i = 0; i < int(COUNTOF(m_sandColor)); i++) {
		double r, g, b;
		r = m_rand.Double(0.6, 1.0);
		g = m_rand.Double(0.6, r);
		//b = m_rand.Double(0.0, g/2.0);
		b = 0;
		m_sandColor[i] = vector3d(r, g, b);
	}

	// Pick some darker sand colours mainly yellow
	// TODO let some planetary value scale this colour
	for (int i = 0; i < int(COUNTOF(m_darksandColor)); i++) {
		double r, g, b;
		r = m_rand.Double(0.05, 0.6);
		g = m_rand.Double(0.00, r);
		//b = m_rand.Double(0.00, g/2.0);
		b = 0;
		m_darksandColor[i] = vector3d(r, g, b);
	}

	// Pick some dirt colours, mainly red/brown
	// TODO let some planetary value scale this colour
	for (int i = 0; i < int(COUNTOF(m_dirtColor)); i++) {
		double r, g, b;
		r = m_rand.Double(0.3, 0.7);
		g = m_rand.Double(r - 0.1, 0.75);
		b = m_rand.Double(0.0, r / 2.0);
		m_dirtColor[i] = vector3d(r, g, b);
	}

	// Pick some darker dirt colours mainly red/brown
	// TODO let some planetary value scale this colour
	for (int i = 0; i < int(COUNTOF(m_darkdirtColor)); i++) {
		double r, g, b;
		r = m_rand.Double(0.05, 0.3);
		g = m_rand.Double(r - 0.05, 0.35);
		b = m_rand.Double(0.0, r / 2.0);
		m_darkdirtColor[i] = vector3d(r, g, b);
	}

	// These are used for gas giant colours, they are more m_random and *should* really use volatileGasses - TODO
	for (int i = 0; i < int(COUNTOF(m_gglightColor)); i++) {
		double r, g, b;
		r = m_rand.Double(0.0, 0.5);
		g = m_rand.Double(0.0, 0.5);
		b = m_rand.Double(0.0, 0.5);
		m_gglightColor[i] = vector3d(r, g, b);
	}
	//darker gas giant colours, more reds and greens
	for (int i = 0; i < int(COUNTOF(m_ggdarkColor)); i++) {
		double r, g, b;
		r = m_rand.Double(0.0, 0.3);
		g = m_rand.Double(0.0, r);
		b = m_rand.Double(0.0, std::min(r, g));
		m_ggdarkColor[i] = vector3d(r, g, b);
	}
}

Terrain::~Terrain()
{
}

/**
 * Feature width means roughly one perlin noise blob or grain.
 * This will end up being one hill, mountain or continent, roughly.
 */
void Terrain::SetFracDef(const unsigned int index, const double featureHeightMeters, const double featureWidthMeters, const double smallestOctaveMeters)
{
	assert(index < MAX_FRACDEFS);
	// feature
	m_fracdef[index].amplitude = featureHeightMeters / (m_maxHeight * m_planetRadius);
	m_fracdef[index].frequency = m_planetRadius / featureWidthMeters;
	m_fracdef[index].octaves = std::max(1, int(ceil(log(featureWidthMeters / smallestOctaveMeters) / log(2.0))));
	m_fracdef[index].lacunarity = 2.0;
	//Output("%d octaves\n", m_fracdef[index].octaves); //print
}

double Terrain::BiCubicInterpolation(const vector3d &p) const
{
	double latitude = -asin(p.y);
	if (p.y < -1.0) latitude = -0.5 * M_PI;
	if (p.y > 1.0) latitude = 0.5 * M_PI;
	//	if (!isfinite(latitude)) {
	//		// p.y is just n of asin domain [-1,1]
	//		latitude = (p.y < 0 ? -0.5*M_PI : M_PI*0.5);
	//	}
	const double longitude = atan2(p.x, p.z);
	const double px = (((m_heightMapSizeX - 1) * (longitude + M_PI)) / (2 * M_PI));
	const double py = ((m_heightMapSizeY - 1) * (latitude + 0.5 * M_PI)) / M_PI;
	int ix = int(floor(px));
	int iy = int(floor(py));
	ix = Clamp(ix, 0, m_heightMapSizeX - 1);
	iy = Clamp(iy, 0, m_heightMapSizeY - 1);
	const double dx = px - ix;
	const double dy = py - iy;

	// p0,3 p1,3 p2,3 p3,3
	// p0,2 p1,2 p2,2 p3,2
	// p0,1 p1,1 p2,1 p3,1
	// p0,0 p1,0 p2,0 p3,0
	double map[4][4];
	for (int x = -1; x < 3; x++) {
		for (int y = -1; y < 3; y++) {
			map[x + 1][y + 1] = SampleHeightMapPixel(ix + x, iy + y);
		}
	}

	double c[4];
	for (int j = 0; j < 4; j++) {
		const double p0 = map[0][j];
		const double p1 = map[1][j];
		const double p2 = map[2][j];
		const double p3 = map[3][j];
		const double a0 = p1;
		const double a1 = 0.5 * (p2 - p0);
		const double a2 = p0 - 2.5 * p1 + 2.0 * p2 - 0.5 * p3;
		const double a3 = -0.5 * p0 + 1.5 * p1 - 1.5 * p2 + 0.5 * p3;
		c[j] = a0 + a1 * dx + a2 * dx * dx + a3 * dx * dx * dx;
	}

	const double p0 = c[0];
	const double p1 = c[1];
	const double p2 = c[2];
	const double p3 = c[3];
	const double a0 = p1;
	const double a1 = 0.5 * (p2 - p0);
	const double a2 = p0 - 2.5 * p1 + 2.0 * p2 - 0.5 * p3;
	const double a3 = -0.5 * p0 + 1.5 * p1 - 1.5 * p2 + 0.5 * p3;
	return (0.1 + a0 + a1 * dy + a2 * dy * dy + a3 * dy * dy * dy);
}

Terrain::MinBodyData::MinBodyData(const SystemBody *body)
{
	m_radius = body->GetRadius();
	m_radiusEarthRatio = body->GetRadiusAsFixed().ToDouble();
	m_aspectRatio = body->GetAspectRatio();
	m_path = body->GetPath();
	m_name = body->GetName();
}

double Terrain::GetDatumHeightInMeters() const
{
	return m_geology ? m_geology->GetDatumHeightMeters() : 0.0;
}
