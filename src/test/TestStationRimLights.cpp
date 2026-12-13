// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "doctest.h"
#include "StationRimLights.h"

#include <cmath>
#include <vector>

namespace {

	void AppendRing(std::vector<vector3f> &pts, float radius, float axialOffset, int count, bool zUp)
	{
		for (int i = 0; i < count; ++i) {
			const float a = (2.0f * float(M_PI) * float(i)) / float(count);
			const float c = radius * std::cos(a);
			const float s = radius * std::sin(a);
			if (zUp)
				pts.emplace_back(c, s, axialOffset);
			else
				pts.emplace_back(c, axialOffset, s);
		}
	}

	std::vector<vector3f> BuildSyntheticRing22kPoints(bool zUp)
	{
		std::vector<vector3f> pts;
		// 4 x 32 rim lights (matching station_ring_2-2k.dae shifted by -15m along spin axis)
		AppendRing(pts, 1976.4f,  224.0f, 32, zUp);
		AppendRing(pts, 1976.4f, -283.5f, 32, zUp);
		AppendRing(pts, 2026.1f,  179.8f, 32, zUp);
		AppendRing(pts, 2026.1f, -239.3f, 32, zUp);

		// Spoke lights (r = 656m and 1123m)
		AppendRing(pts,  656.0f,  15.0f, 16, zUp);
		AppendRing(pts, 1123.0f, -15.0f, 16, zUp);

		// Hub lights (r = 95m)
		AppendRing(pts, 95.0f,   86.0f, 32, zUp);
		AppendRing(pts, 95.0f, -118.0f, 32, zUp);
		return pts;
	}

} // namespace

TEST_CASE("StationRimLights")
{
	SUBCASE("Detects 128 rim fixtures in Y-up orientation with outward normals and subtle variation")
	{
		const auto pts = BuildSyntheticRing22kPoints(false);
		const auto fixtures = StationRimLights::BuildFixturesFromPoints(pts);

		REQUIRE(fixtures.size() == 128);

		int outerCount = 0;
		int innerCount = 0;
		int frontCount = 0;
		int backCount = 0;
		const vector3f axisDir(0.0f, 1.0f, 0.0f);

		for (const auto &fx : fixtures) {
			if (fx.isOuterRim) ++outerCount;
			else ++innerCount;

			if (fx.sideSign > 0.0f) ++frontCount;
			else ++backCount;

			CHECK(fx.outwardNormal.Dot(fx.radialDir) > 0.65f);
			CHECK(fx.outwardNormal.Dot(axisDir) * fx.sideSign > 0.65f);
			CHECK((fx.glareOrigin - fx.localPos).Length() == doctest::Approx(2.0f).epsilon(0.01));
			CHECK(fx.brightnessScale >= 0.88f);
			CHECK(fx.brightnessScale <= 1.00f);
		}

		CHECK(outerCount == 64);
		CHECK(innerCount == 64);
		CHECK(frontCount == 64);
		CHECK(backCount == 64);
	}

	SUBCASE("Detects identical 128 rim fixtures in Z-up orientation")
	{
		const auto pts = BuildSyntheticRing22kPoints(true);
		const auto fixtures = StationRimLights::BuildFixturesFromPoints(pts);

		REQUIRE(fixtures.size() == 128);

		int outerCount = 0;
		int innerCount = 0;
		const vector3f axisDir(0.0f, 0.0f, 1.0f);

		for (const auto &fx : fixtures) {
			if (fx.isOuterRim) ++outerCount;
			else ++innerCount;

			CHECK(fx.outwardNormal.Dot(fx.radialDir) > 0.65f);
			CHECK(fx.outwardNormal.Dot(axisDir) * fx.sideSign > 0.65f);
		}

		CHECK(outerCount == 64);
		CHECK(innerCount == 64);
	}

	SUBCASE("Hub-only outpost stations produce zero rim fixtures")
	{
		std::vector<vector3f> hubOnly;
		AppendRing(hubOnly, 95.0f,  86.0f, 32, false);
		AppendRing(hubOnly, 95.0f, -118.0f, 32, false);
		AppendRing(hubOnly, 70.0f,  159.0f, 16, false);

		const auto fixtures = StationRimLights::BuildFixturesFromPoints(hubOnly);
		CHECK(fixtures.empty());
	}

	SUBCASE("Omnidirectional starburst glare stays crisp across front and grazing rim angles")
	{
		const auto front = StationRimLights::EvalGlareParams(4300.0f, 0.85f);
		const auto grazing = StationRimLights::EvalGlareParams(4300.0f, 0.0f);
		const auto behind = StationRimLights::EvalGlareParams(4300.0f, -0.90f);
		const auto midFar = StationRimLights::EvalGlareParams(26000.0f, 0.85f);
		const auto tooFar = StationRimLights::EvalGlareParams(33000.0f, 0.85f);

		CHECK(front.visible);
		CHECK(grazing.visible);
		CHECK(front.glareFactor > 0.5f);
		CHECK(grazing.glareFactor > 0.5f);
		CHECK(front.intensity > grazing.intensity);
		CHECK(front.worldRadiusM > grazing.worldRadiusM);
		CHECK(grazing.intensity > behind.intensity);
		CHECK(midFar.visible);
		CHECK(midFar.intensity < front.intensity);
		CHECK_FALSE(tooFar.visible);
	}
}
