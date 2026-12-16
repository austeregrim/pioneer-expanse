// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#ifndef _PLANETARYGEOLOGY_H
#define _PLANETARYGEOLOGY_H

#include "vector3.h"

#include <array>
#include <cstdint>
#include <mutex>
#include <vector>

class SystemBody;

enum class GeoFeatureKind : uint8_t {
	IMPACT_CRATER_MAJOR,
	IMPACT_CRATER_MINERAL,   // Rich diamond / precious-metal / shatter-monolith secondary crater
	VOLCANIC_SHIELD_CALDERA,
	GEYSER_FUMAROLE_BASIN,
	HOGBACK_ESCARPMENT,      // Vasquez Rocks / Red Rock tilted slab ridge
	ENTRENCHED_CANYON,       // Grand Canyon tiered gorge
	SLOT_CANYON_GORGE,       // Antelope Canyon narrow sculpted gorge
	ALPINE_SUMMIT,           // Highest mountain peak
	ABYSSAL_TRENCH,          // Deepest dry canyon/basin
	ASTRONOMICAL_VISTA       // Ring-arch / polar / high-ridge vista
};

struct GeologicalFeature {
	GeoFeatureKind kind = GeoFeatureKind::IMPACT_CRATER_MAJOR;
	vector3d unitDir = vector3d(0.0, 1.0, 0.0);
	vector3d strikeDir = vector3d(1.0, 0.0, 0.0);
	double angularRadiusRad = 0.01;
	double radiusMeters = 1000.0;
	double reliefMeters = 100.0;
	float freshness = 0.5f;
	float dipAngleRad = 0.7f;
	bool isMajorSignature = true;
	bool hasIceMonolith = false;
	bool hasDiamondDeposit = false;
	bool hasPreciousMetals = false;
	bool hasActivePlume = false;
	uint32_t featureSeed = 0;
	double cosOuter = -1.0;
};

struct MacroSample {
	double heightFrac = 0.0;  // Signed normalized height fraction (in planet-radius units; < 0 below sea level on wet worlds)
	double riverFlow = 0.0;   // Fluvial drainage / canyon intensity [0..1]
	double uplift = 0.0;      // Tectonic uplift / alpine belt [-1..1]
	double hogback = 0.0;     // Asymmetric tilted cuesta/hogback zone [0..1]
	double slotCanyon = 0.0;  // Narrow sculpted slot canyon zone [0..1]
	double talus = 0.0;       // Talus scree / slope debris [0..1]
	double ejecta = 0.0;      // Fresh crater ejecta blanket / rays [0..1]
	double volcanicAlt = 0.0; // Volcanic basalt / hydrothermal sulfur alteration [0..1]
	double dipEast = 0.0;     // Tangent bedding dip E component
	double dipNorth = 0.0;    // Tangent bedding dip N component
	double mareMask = 0.0;    // Basaltic mare / flooded basin mask [0..1]
	double highlandMask = 1.0;// Elevated plateau / highland / tessera mask [0..1]
};

class PlanetaryGeology {
public:
	PlanetaryGeology(const SystemBody *body, double maxHeightInMeters);

	// Thread-safe lazy initialization (no-op after first call)
	void EnsureGenerated() const;

	// C2 seamless cubed-sphere evaluation
	MacroSample SampleMacro(const vector3d &unitDir) const;
	double SampleMareMaskFast(const vector3d &unitDir) const;
	double SampleHighlandMaskFast(const vector3d &unitDir) const;

	// Feature catalog access (for Phase 3A mega-outcrops & Phase 3B POIs)
	const std::vector<GeologicalFeature> &GetFeatureCatalog() const
	{
		EnsureGenerated();
		return m_features;
	}
	void GetFeaturesNear(const vector3d &unitDir, double maxAngularDistRad, std::vector<const GeologicalFeature *> &out) const;

	// Per-planet 256x4 RGBA8 stratigraphic column texture (RGB = 1.0-centered tint * 128, A = bed hardness)
	void BuildStratigraphicColumnRGBA8(std::vector<uint8_t> &outPixels, int &outW, int &outH, float &outInvPeriodM, float &outStrength) const;

	// Consistent tangent basis on unit sphere
	static void GetTangentBasis(const vector3d &unitDir, vector3d &outEast, vector3d &outNorth);

	// Physical parameters cached at construction
	uint32_t GetSeed() const { return m_seed; }
	double GetPlanetRadius() const { return m_planetRadiusM; }
	double GetMaxHeightMeters() const { return m_maxHeightM; }
	double GetDatumHeightMeters() const
	{
		EnsureGenerated();
		return m_datumHeightM;
	}
	double GetMaxHeightFrac() const { return m_maxHeightFrac; }
	double GetGravityG() const { return m_gravityG; }
	double GetAtmosPressure() const { return m_atmosPressure; }
	double GetAtmosDensity() const { return m_atmosDensity; }
	double GetSealevel() const { return m_sealevel; }
	double GetIcyness() const { return m_icyness; }
	double GetVolcanicity() const { return m_volcanicity; }
	double GetMetallicity() const { return m_metallicity; }
	double GetLife() const { return m_life; }
	int GetAvgTempK() const { return m_avgTempK; }
	bool IsAsteroid() const { return m_isAsteroid; }
	bool HasLiquidSea() const { return m_hasLiquidSea; }
	bool HasLava() const { return m_hasLava; }
	bool HasRings() const { return m_hasRings; }
	bool IsAirless() const { return m_isAirless; }
	bool HasBasalticMaria() const { return m_hasBasalticMaria; }
	double GetBombardmentIndex() const { return m_bombardmentIndex; }
	double GetFluvialStrength() const { return m_fluvialStrength; }

private:
	struct TectonicRiftArc {
		vector3d startDir;
		vector3d endDir;
		vector3d planeNorm;
		double halfWidthRad = 0.015;
		double depthFrac = 0.28;
		double arcLenRad = 0.4;
	};

	void GenerateInternal() const;
	MacroSample EvaluateContinuousMacro(const vector3d &unitDir) const;

	// Immutable physical parameters
	uint32_t m_seed = 0;
	double m_planetRadiusM = 6371000.0;
	double m_maxHeightM = 9000.0;
	double m_maxHeightFrac = 0.0014;
	double m_gravityG = 1.0;
	double m_atmosPressure = 1.0;
	double m_atmosDensity = 1.0;
	double m_sealevel = 0.0;
	double m_icyness = 0.0;
	double m_volcanicity = 0.0;
	double m_metallicity = 0.5;
	double m_life = 0.0;
	int m_avgTempK = 288;
	bool m_isAsteroid = false;
	bool m_hasLiquidSea = false;
	bool m_hasLava = false;
	bool m_hasRings = false;
	bool m_isAirless = false;
	bool m_hasBasalticMaria = false;
	double m_bombardmentIndex = 0.5;
	double m_fluvialStrength = 0.0;

	mutable std::once_flag m_onceFlag;
	mutable vector3d m_warpOffA = vector3d(0.0);
	mutable vector3d m_warpOffB = vector3d(0.0);
	mutable vector3d m_warpOffC = vector3d(0.0);
	mutable double m_sealevelOffset = 0.0;
	mutable double m_mareLevel = 0.28;
	mutable double m_datumHeightM = 0.0;
	mutable vector3d m_dichotomyAxis = vector3d(0.0, 1.0, 0.0);
	mutable std::vector<TectonicRiftArc> m_rifts;
	mutable std::vector<GeologicalFeature> m_features;
	mutable std::array<std::vector<uint32_t>, 6> m_faceFeatureBuckets;
};

#endif /* _PLANETARYGEOLOGY_H */
