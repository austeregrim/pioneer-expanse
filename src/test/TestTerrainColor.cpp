// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "galaxy/SystemBody.h"
#include "terrain/Terrain.h"

#include <algorithm>
#include <cmath>

namespace {

	class TestSystemBody : public SystemBody {
	public:
		TestSystemBody() :
			SystemBody(SystemPath(0, 0, 0, 0, 0), nullptr)
		{
			m_type = SystemBody::TYPE_PLANET_TERRESTRIAL;
			m_aspectRatio = fixed(1, 1);
			m_radius = fixed(1057, 1000);
			m_mass = fixed(1507, 1000);
			m_averageTemp = 284;
			m_metallicity = fixed(5, 10);
			m_volcanicity = fixed(2, 10);
			m_volatileGas = fixed(2104, 1000);
			m_volatileLiquid = fixed(630, 1000);
			m_volatileIces = fixed(111, 1000);
			m_life = fixed(55, 100);
			m_seed = 0x5A818AD9u;
			m_name = "TestBody";
		}

		void SetParams(uint32_t seed, int tempK, fixed life, fixed liquid, fixed ices, fixed gas)
		{
			m_seed = seed;
			m_averageTemp = tempK;
			m_life = life;
			m_volatileLiquid = liquid;
			m_volatileIces = ices;
			m_volatileGas = gas;
		}
	};

	void VerifyTerrainColorContinuity(const Terrain *terrain, const vector3d &p, double maxAllowedDelta)
	{
		REQUIRE(terrain != nullptr);
		const double maxH = terrain->GetMaxHeight();
		REQUIRE(maxH > 0.0);

		const int steps = 500;
		vector3d prevCol;
		for (int i = 1; i <= steps; ++i) {
			const double frac = double(i) / double(steps);
			const double h = frac * maxH;
			const vector3d col = terrain->GetColor(p, h, p);

			CHECK(std::isfinite(col.x));
			CHECK(std::isfinite(col.y));
			CHECK(std::isfinite(col.z));
			CHECK(col.x >= 0.0);
			CHECK(col.y >= 0.0);
			CHECK(col.z >= 0.0);
			CHECK(col.x <= 1.0);
			CHECK(col.y <= 1.0);
			CHECK(col.z <= 1.0);

			// Ensure no pitch-black dead band on dry land
			const double maxChan = std::max({ col.x, col.y, col.z });
			CHECK(maxChan > 0.05);

			if (i > 1) {
				const double dR = std::abs(col.x - prevCol.x);
				const double dG = std::abs(col.y - prevCol.y);
				const double dB = std::abs(col.z - prevCol.z);
				CHECK(dR < maxAllowedDelta);
				CHECK(dG < maxAllowedDelta);
				CHECK(dB < maxAllowedDelta);
			}
			prevCol = col;
		}
	}

} // namespace

TEST_CASE("TerrainColorContinuity")
{
	const vector3d p = vector3d(0.62, 0.15, 0.77).Normalized();

	SUBCASE("TFGood (Manna II profile)")
	{
		TestSystemBody body;
		// Manna II: volatileGas=2.104, liquid=0.630, ices=0.111, temp=284K, life=0.55 -> Geological
		RefCountedPtr<Terrain> terrain(Terrain::InstanceTerrain(&body));
		CHECK(std::string(terrain->GetColorFractalName()) == "Geological");
		VerifyTerrainColorContinuity(terrain.Get(), p, 0.08);
	}

	SUBCASE("EarthLike")
	{
		TestSystemBody body;
		body.SetParams(123456u, 288, fixed(85, 100), fixed(70, 100), fixed(3, 100), fixed(1225, 1000));
		RefCountedPtr<Terrain> terrain(Terrain::InstanceTerrain(&body));
		CHECK(std::string(terrain->GetColorFractalName()) == "Geological");
		VerifyTerrainColorContinuity(terrain.Get(), p, 0.08);
	}

	SUBCASE("TFPoor")
	{
		TestSystemBody body;
		body.SetParams(654321u, 275, fixed(25, 100), fixed(40, 100), fixed(15, 100), fixed(50, 100));
		RefCountedPtr<Terrain> terrain(Terrain::InstanceTerrain(&body));
		CHECK(std::string(terrain->GetColorFractalName()) == "Geological");
		VerifyTerrainColorContinuity(terrain.Get(), p, 0.08);
	}

	SUBCASE("Desert")
	{
		TestSystemBody body;
		body.SetParams(998877u, 230, fixed(80, 100), fixed(5, 100), fixed(5, 100), fixed(80, 100));
		RefCountedPtr<Terrain> terrain(Terrain::InstanceTerrain(&body));
		CHECK(std::string(terrain->GetColorFractalName()) == "Geological");
		VerifyTerrainColorContinuity(terrain.Get(), p, 0.08);
	}

	SUBCASE("Methane")
	{
		TestSystemBody body;
		body.SetParams(776655u, 110, fixed(0, 100), fixed(45, 100), fixed(10, 100), fixed(150, 100));
		RefCountedPtr<Terrain> terrain(new TerrainGenerator<TerrainHeightHillsDunes, TerrainColorMethane>(&body));
		CHECK(std::string(terrain->GetColorFractalName()) == "Methane");
		VerifyTerrainColorContinuity(terrain.Get(), p, 0.08);
	}
}

TEST_CASE("Terrain signed shore field continuity and zero-sawtooth shoreline")
{
	auto verifySignAgreement = [](Terrain *terrain, int numSamples) {
		std::vector<vector3d> pts(numSamples);
		std::vector<double> heights(numSamples);
		std::vector<double> shores(numSamples);
		for (int i = 0; i < numSamples; ++i) {
			const double t = (i + 0.5) / double(numSamples);
			const double y = 1.0 - 2.0 * t;
			const double r = std::sqrt(std::max(0.0, 1.0 - y * y));
			const double phi = i * 2.39996322972865332;
			pts[i] = vector3d(r * std::cos(phi), y, r * std::sin(phi)).Normalized();
		}
		terrain->GetHeights(pts.data(), heights.data(), numSamples);
		terrain->GetShoreField(pts.data(), shores.data(), numSamples);

		int landCount = 0;
		int waterCount = 0;
		for (int i = 0; i < numSamples; ++i) {
			if (heights[i] > 1e-12) {
				++landCount;
				CHECK(shores[i] > -1e-12);
			} else {
				++waterCount;
				CHECK(shores[i] <= 1e-12);
			}
		}
		CHECK(landCount > 10);
		CHECK(waterCount > 10);
	};

	SUBCASE("Manna II HillsDunes sign agreement & 20m grid zero-sawtooth")
	{
		TestSystemBody body;
		RefCountedPtr<Terrain> terrain(new TerrainGenerator<TerrainHeightHillsDunes, TerrainColorTFGood>(&body));
		verifySignAgreement(terrain.Get(), 500);

		// Locate a real coastline crossing along the equator on Manna II
		const double planetRad = terrain->GetPlanetRadius();
		vector3d coastPt(1.0, 0.0, 0.0);
		bool foundCoast = false;
		double prevH = -1.0;
		vector3d prevP(1.0, 0.0, 0.0);
		for (int step = 0; step < 3600; ++step) {
			const double ang = (double(step) / 3600.0) * 2.0 * M_PI;
			const vector3d p(std::cos(ang), 0.01 * std::sin(ang * 3.0), std::sin(ang));
			const vector3d pn = p.Normalized();
			double h = 0.0;
			terrain->GetHeights(&pn, &h, 1);
			if (step > 0 && ((prevH <= 0.0 && h > 0.0) || (prevH > 0.0 && h <= 0.0))) {
				// Bisect to find exact coastline point
				vector3d a = prevP;
				vector3d b = pn;
				double ha = prevH;
				for (int bi = 0; bi < 24; ++bi) {
					vector3d m = (a + b).Normalized();
					double hm = 0.0;
					terrain->GetHeights(&m, &hm, 1);
					if ((ha > 0.0) == (hm > 0.0)) {
						a = m;
						ha = hm;
					} else {
						b = m;
					}
				}
				coastPt = (a + b).Normalized();
				foundCoast = true;
				break;
			}
			prevH = h;
			prevP = pn;
		}
		REQUIRE(foundCoast);

		// Build a 35x35 tangent grid with 20m spacing (33x33 inner vertices + 1-ring for gradients)
		constexpr int W = 35;
		constexpr double kStepM = 20.0;
		const vector3d up = coastPt;
		const vector3d tx = up.Cross(vector3d(0.0, 1.0, 0.0)).Normalized();
		const vector3d ty = up.Cross(tx).Normalized();

		std::vector<vector3d> gridPts(W * W);
		std::vector<double> gridShores(W * W);
		for (int gy = 0; gy < W; ++gy) {
			for (int gx = 0; gx < W; ++gx) {
				const double dx = (gx - W / 2) * kStepM / planetRad;
				const double dy = (gy - W / 2) * kStepM / planetRad;
				gridPts[gx + gy * W] = (up + tx * dx + ty * dy).Normalized();
			}
		}
		terrain->GetShoreField(gridPts.data(), gridShores.data(), W * W);

		std::vector<double> rawGrad(W * W, 0.0);
		for (int gy = 1; gy < W - 1; ++gy) {
			for (int gx = 1; gx < W - 1; ++gx) {
				const int idx = gx + gy * W;
				const double dsdx = (gridShores[idx + 1] - gridShores[idx - 1]) / (2.0 * kStepM);
				const double dsdy = (gridShores[idx + W] - gridShores[idx - W]) / (2.0 * kStepM);
				rawGrad[idx] = std::hypot(dsdx, dsdy);
			}
		}

		std::vector<double> distM(W * W, 0.0);
		for (int gy = 2; gy < W - 2; ++gy) {
			for (int gx = 2; gx < W - 2; ++gx) {
				const int idx = gx + gy * W;
				const double sg = (rawGrad[idx - W - 1] + 2.0 * rawGrad[idx - W] + rawGrad[idx - W + 1]
					+ 2.0 * rawGrad[idx - 1] + 4.0 * rawGrad[idx] + 2.0 * rawGrad[idx + 1]
					+ rawGrad[idx + W - 1] + 2.0 * rawGrad[idx + W] + rawGrad[idx + W + 1]) / 16.0;
				distM[idx] = gridShores[idx] / std::max(sg, 1e-15);
			}
		}

		// Measure perpendicular deviation (in meters) between the 20m grid's linearly-interpolated
		// zero-crossings and the true analytic GetShoreField == 0 coastline.
		int crossingCount = 0;
		double maxPerpErrorM = 0.0;
		for (int gy = 3; gy < W - 4; ++gy) {
			for (int gx = 3; gx < W - 4; ++gx) {
				const int idx = gx + gy * W;
				const double d0 = distM[idx];
				const int neighbors[2] = { idx + 1, idx + W };
				for (int nIdx : neighbors) {
					const double d1 = distM[nIdx];
					if ((d0 <= 0.0 && d1 > 0.0) || (d0 > 0.0 && d1 <= 0.0)) {
						const double t = d0 / (d0 - d1);
						const vector3d pInterp = (gridPts[idx] * (1.0 - t) + gridPts[nIdx] * t).Normalized();
						double sTrue = 0.0;
						terrain->GetShoreField(&pInterp, &sTrue, 1);
						const double sg = (rawGrad[idx - W - 1] + 2.0 * rawGrad[idx - W] + rawGrad[idx - W + 1]
							+ 2.0 * rawGrad[idx - 1] + 4.0 * rawGrad[idx] + 2.0 * rawGrad[idx + 1]
							+ rawGrad[idx + W - 1] + 2.0 * rawGrad[idx + W] + rawGrad[idx + W + 1]) / 16.0;
						const double perpErrM = std::abs(sTrue) / std::max(sg, 1e-15);
						maxPerpErrorM = std::max(maxPerpErrorM, perpErrM);
						++crossingCount;
					}
				}
			}
		}
		REQUIRE(crossingCount >= 10);
		CHECK(maxPerpErrorM < 0.60);
	}

	SUBCASE("EarthLike MountainsNormal sign agreement")
	{
		TestSystemBody body;
		body.SetParams(123456u, 288, fixed(85, 100), fixed(45, 100), fixed(3, 100), fixed(1225, 1000));
		RefCountedPtr<Terrain> terrain(new TerrainGenerator<TerrainHeightMountainsNormal, TerrainColorEarthLike>(&body));
		verifySignAgreement(terrain.Get(), 500);
	}

	SUBCASE("Unified Geological Manna II & EarthLike sign agreement & 20m zero-sawtooth")
	{
		TestSystemBody manna;
		RefCountedPtr<Terrain> tManna(Terrain::InstanceTerrain(&manna));
		CHECK(std::string(tManna->GetHeightFractalName()) == "Geological");
		verifySignAgreement(tManna.Get(), 500);

		TestSystemBody earth;
		earth.SetParams(123456u, 288, fixed(85, 100), fixed(45, 100), fixed(3, 100), fixed(1225, 1000));
		RefCountedPtr<Terrain> tEarth(Terrain::InstanceTerrain(&earth));
		verifySignAgreement(tEarth.Get(), 500);

		// Locate a real coastline crossing on the Geological planet and verify 20m grid perpendicular error < 0.60m
		const double planetRad = tEarth->GetPlanetRadius();
		vector3d coastPt(1.0, 0.0, 0.0);
		bool foundCoast = false;
		double prevH = -1.0;
		vector3d prevP(1.0, 0.0, 0.0);
		for (int step = 0; step < 3600; ++step) {
			const double ang = (double(step) / 3600.0) * 2.0 * M_PI;
			const vector3d pn = vector3d(std::cos(ang), 0.01 * std::sin(ang * 3.0), std::sin(ang)).Normalized();
			double h = 0.0;
			tEarth->GetHeights(&pn, &h, 1);
			if (step > 0 && ((prevH <= 0.0 && h > 0.0) || (prevH > 0.0 && h <= 0.0))) {
				vector3d a = prevP, b = pn;
				double ha = prevH;
				for (int bi = 0; bi < 24; ++bi) {
					vector3d m = (a + b).Normalized();
					double hm = 0.0;
					tEarth->GetHeights(&m, &hm, 1);
					if ((ha > 0.0) == (hm > 0.0)) {
						a = m;
						ha = hm;
					} else {
						b = m;
					}
				}
				coastPt = (a + b).Normalized();
				foundCoast = true;
				break;
			}
			prevH = h;
			prevP = pn;
		}
		REQUIRE(foundCoast);

		constexpr int W = 35;
		constexpr double kStepM = 20.0;
		const vector3d up = coastPt;
		const vector3d tx = up.Cross(vector3d(0.0, 1.0, 0.0)).Normalized();
		const vector3d ty = up.Cross(tx).Normalized();

		std::vector<vector3d> gridPts(W * W);
		std::vector<double> gridShores(W * W);
		for (int gy = 0; gy < W; ++gy) {
			for (int gx = 0; gx < W; ++gx) {
				const double dx = (gx - W / 2) * kStepM / planetRad;
				const double dy = (gy - W / 2) * kStepM / planetRad;
				gridPts[gx + gy * W] = (up + tx * dx + ty * dy).Normalized();
			}
		}
		tEarth->GetShoreField(gridPts.data(), gridShores.data(), W * W);

		std::vector<double> rawGrad(W * W, 0.0);
		for (int gy = 1; gy < W - 1; ++gy) {
			for (int gx = 1; gx < W - 1; ++gx) {
				const int idx = gx + gy * W;
				const double dsdx = (gridShores[idx + 1] - gridShores[idx - 1]) / (2.0 * kStepM);
				const double dsdy = (gridShores[idx + W] - gridShores[idx - W]) / (2.0 * kStepM);
				rawGrad[idx] = std::hypot(dsdx, dsdy);
			}
		}

		std::vector<double> distM(W * W, 0.0);
		for (int gy = 2; gy < W - 2; ++gy) {
			for (int gx = 2; gx < W - 2; ++gx) {
				const int idx = gx + gy * W;
				const double sg = (rawGrad[idx - W - 1] + 2.0 * rawGrad[idx - W] + rawGrad[idx - W + 1]
					+ 2.0 * rawGrad[idx - 1] + 4.0 * rawGrad[idx] + 2.0 * rawGrad[idx + 1]
					+ rawGrad[idx + W - 1] + 2.0 * rawGrad[idx + W] + rawGrad[idx + W + 1]) / 16.0;
				distM[idx] = gridShores[idx] / std::max(sg, 1e-15);
			}
		}

		int crossingCount = 0;
		double maxPerpErrorM = 0.0;
		for (int gy = 3; gy < W - 4; ++gy) {
			for (int gx = 3; gx < W - 4; ++gx) {
				const int idx = gx + gy * W;
				const double d0 = distM[idx];
				const int neighbors[2] = { idx + 1, idx + W };
				for (int nIdx : neighbors) {
					const double d1 = distM[nIdx];
					if ((d0 <= 0.0 && d1 > 0.0) || (d0 > 0.0 && d1 <= 0.0)) {
						const double t = d0 / (d0 - d1);
						const vector3d pInterp = (gridPts[idx] * (1.0 - t) + gridPts[nIdx] * t).Normalized();
						double sTrue = 0.0;
						tEarth->GetShoreField(&pInterp, &sTrue, 1);
						const double sg = (rawGrad[idx - W - 1] + 2.0 * rawGrad[idx - W] + rawGrad[idx - W + 1]
							+ 2.0 * rawGrad[idx - 1] + 4.0 * rawGrad[idx] + 2.0 * rawGrad[idx + 1]
							+ rawGrad[idx + W - 1] + 2.0 * rawGrad[idx + W] + rawGrad[idx + W + 1]) / 16.0;
						const double perpErrM = std::abs(sTrue) / std::max(sg, 1e-15);
						maxPerpErrorM = std::max(maxPerpErrorM, perpErrM);
						++crossingCount;
					}
				}
			}
		}
		REQUIRE(crossingCount >= 10);
		CHECK(maxPerpErrorM < 0.60);
	}
}
