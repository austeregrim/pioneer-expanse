// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Star.h"

#include "Background.h"
#include "Game.h"
#include "Pi.h"
#include "Space.h"
#include "galaxy/StarSystem.h"
#include "galaxy/SystemBody.h"
#include "graphics/Material.h"
#include "graphics/Renderer.h"
#include "graphics/RenderState.h"
#include "graphics/Types.h"
#include "graphics/VertexArray.h"
#include "graphics/VertexBuffer.h"

Star::Star(SystemBody *sbody) :
	TerrainBody(sbody)
{
	InitStar();
}

Star::Star(const Json &jsonObj, Space *space) :
	TerrainBody(jsonObj, space)
{
	InitStar();
}

Star::~Star()
{
}

void Star::InitStar()
{
	// this one should be atmosphere radius when stars have atmosphere
	SetPhysRadius(GetMaxFeatureRadius());

	// this one is much larger because stars have halo effect
	// if star is wolf-rayet it gets a very large halo effect
	const SystemBody *sbody = GetSystemBody();
	const float wf = (sbody->GetType() < SystemBody::TYPE_STAR_S_BH && sbody->GetType() > SystemBody::TYPE_STAR_O_HYPER_GIANT) ? 100.0f : 1.0f;
	SetClipRadius(sbody->GetRadius() * 8 * wf);

	Graphics::MaterialDescriptor desc;
	desc.vertexColors = true;

	Graphics::RenderStateDesc rsd;
	rsd.blendMode = Graphics::BLEND_ALPHA;
	rsd.depthWrite = false;
	rsd.primitiveType = Graphics::TRIANGLE_FAN;

	auto vtxFormat = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
	m_haloMat.reset(Pi::renderer->CreateMaterial("vtxColor", desc, rsd, vtxFormat));

	Graphics::MaterialDescriptor coronaDesc;
	Graphics::RenderStateDesc coronaRsd;
	coronaRsd.blendMode = Graphics::BLEND_ALPHA_ONE;
	coronaRsd.depthWrite = false;
	coronaRsd.cullMode = Graphics::CULL_NONE;
	auto coronaVfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_UV0);
	m_coronaMat.reset(Pi::renderer->CreateMaterial("star_corona", coronaDesc, coronaRsd, coronaVfmt));

	Graphics::MaterialDescriptor cmeDesc;
	Graphics::RenderStateDesc cmeRsd;
	cmeRsd.blendMode = Graphics::BLEND_ALPHA_ONE;
	cmeRsd.depthWrite = false;
	cmeRsd.depthTest = true;
	cmeRsd.cullMode = Graphics::CULL_NONE;
	cmeRsd.primitiveType = Graphics::TRIANGLES;
	auto cmeVfmt = Graphics::VertexFormatDesc::FromAttribSet(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_UV0);
	m_cmeMat.reset(Pi::renderer->CreateMaterial("star_cme", cmeDesc, cmeRsd, cmeVfmt));

	Graphics::MaterialDescriptor bhDesc;
	Graphics::RenderStateDesc bhRsd;
	bhRsd.blendMode = Graphics::BLEND_ALPHA_PREMULT;
	bhRsd.depthWrite = false;
	bhRsd.depthTest = true;
	bhRsd.cullMode = Graphics::CULL_NONE;
	m_blackHoleMat.reset(Pi::renderer->CreateMaterial("black_hole", bhDesc, bhRsd, coronaVfmt));
}

void Star::BuildCmeBuffer(Graphics::Renderer *renderer)
{
	const SystemBody *sbody = GetSystemBody();
	Random rng(sbody ? sbody->GetSeed() : 1337u);

	Graphics::VertexArray va(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_UV0);
	constexpr int kNumCmes = 8;
	constexpr int kSegs = 24;

	auto addRibbon = [&](const std::vector<vector3f> &centers, const std::vector<vector3f> &offsets, float phase, float speed) {
		for (int s = 0; s < kSegs; ++s) {
			const float u0 = float(s) / float(kSegs);
			const float u1 = float(s + 1) / float(kSegs);

			const vector3f p00 = centers[s] - offsets[s];
			const vector3f p01 = centers[s] + offsets[s];
			const vector3f p10 = centers[s + 1] - offsets[s + 1];
			const vector3f p11 = centers[s + 1] + offsets[s + 1];

			const vector3f m00(phase, speed, std::max(0.0f, p00.Length() - 1.0f));
			const vector3f m01(phase, speed, std::max(0.0f, p01.Length() - 1.0f));
			const vector3f m10(phase, speed, std::max(0.0f, p10.Length() - 1.0f));
			const vector3f m11(phase, speed, std::max(0.0f, p11.Length() - 1.0f));

			va.Add(p00, m00, vector2f(u0, 0.0f));
			va.Add(p10, m10, vector2f(u1, 0.0f));
			va.Add(p11, m11, vector2f(u1, 1.0f));

			va.Add(p00, m00, vector2f(u0, 0.0f));
			va.Add(p11, m11, vector2f(u1, 1.0f));
			va.Add(p01, m01, vector2f(u0, 1.0f));
		}
	};

	std::vector<vector3f> centers(kSegs + 1);
	std::vector<vector3f> offsets1(kSegs + 1);
	std::vector<vector3f> offsets2(kSegs + 1);

	for (int i = 0; i < kNumCmes; ++i) {
		const double lon = (2.0 * M_PI * (double(i) + rng.Double(0.15, 0.85))) / double(kNumCmes);
		const double signLat = (i % 2 == 0) ? 1.0 : -1.0;
		const double lat = DEG2RAD(rng.Double(10.0, 52.0) * signLat);

		const vector3d N(std::cos(lat) * std::cos(lon), std::sin(lat), std::cos(lat) * std::sin(lon));
		const vector3d ref = (std::abs(N.y) < 0.9) ? vector3d(0.0, 1.0, 0.0) : vector3d(1.0, 0.0, 0.0);
		const vector3d eEast = ref.Cross(N).NormalizedSafe();
		const vector3d eNorth = N.Cross(eEast).NormalizedSafe();

		const double azim = rng.Double(0.0, 2.0 * M_PI);
		const vector3d T = (eEast * std::cos(azim) + eNorth * std::sin(azim)).NormalizedSafe();
		const vector3d B = N.Cross(T).NormalizedSafe();

		const double halfSpan = rng.Double(0.11, 0.19);
		const double peakHeight = rng.Double(0.055, 0.125);
		const float ribbonHalfWidth = float(rng.Double(0.028, 0.048));
		const float phase = float(rng.Double(0.0, 1.0));
		const float speed = float(rng.Double(0.55, 1.25));

		const double ar = (sbody && sbody->GetAspectRatio() > 1.0) ? sbody->GetAspectRatio() : 1.0;

		for (int s = 0; s <= kSegs; ++s) {
			const double frac = double(s) / double(kSegs);
			const double u = 2.0 * frac - 1.0;
			const double theta = u * halfSpan;
			const vector3d dir = (N * std::cos(theta) + T * std::sin(theta)).Normalized();
			const double archShape = std::pow(std::max(0.0, 1.0 - u * u), 0.85);
			const double surfaceR = ar / std::sqrt(dir.x * dir.x + dir.z * dir.z + ar * ar * dir.y * dir.y);
			const double r = surfaceR * (0.985 + peakHeight * archShape);
			centers[s] = vector3f(dir * r);
		}

		const vector3f bVec(B);
		for (int s = 0; s <= kSegs; ++s) {
			const int prevIdx = std::max(0, s - 1);
			const int nextIdx = std::min(kSegs, s + 1);
			const vector3f tang = (centers[nextIdx] - centers[prevIdx]).NormalizedSafe();
			const vector3f e1 = bVec.Cross(tang).NormalizedSafe();
			offsets1[s] = e1 * ribbonHalfWidth;
			offsets2[s] = bVec * (0.85f * ribbonHalfWidth);
		}

		addRibbon(centers, offsets1, phase, speed);
		addRibbon(centers, offsets2, phase, speed);
	}

	m_cmeMesh.reset(renderer->CreateMeshObjectFromArray(&va));
}

void Star::BuildCoronaBuffer(Graphics::Renderer *renderer)
{
	Graphics::VertexArray va(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_UV0);
	va.Add(vector3f(-1.f, -1.f, 0.f), vector2f(0.f, 0.f));
	va.Add(vector3f(1.f, -1.f, 0.f), vector2f(1.f, 0.f));
	va.Add(vector3f(1.f, 1.f, 0.f), vector2f(1.f, 1.f));
	va.Add(vector3f(-1.f, -1.f, 0.f), vector2f(0.f, 0.f));
	va.Add(vector3f(1.f, 1.f, 0.f), vector2f(1.f, 1.f));
	va.Add(vector3f(-1.f, 1.f, 0.f), vector2f(0.f, 1.f));
	m_coronaMesh.reset(renderer->CreateMeshObjectFromArray(&va));
}

void Star::BuildHaloBuffer(Graphics::Renderer *renderer, double rad)
{
	// build halo vertex buffer
	Random rand;
	Graphics::VertexArray va(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE);
	const Color bright(GetSystemBody()->GetStarColor());
	const Color dark(Color::BLANK);

	va.Add(vector3f(0.f), bright);
	for (float ang = 0; ang < 2 * M_PI; ang += 0.26183 + rand.Double(0, 0.4)) {
		va.Add(vector3f(sin(ang), cos(ang), 0), dark);
	}
	va.Add(vector3f(0.f, 1.f, 0.f), dark);

	//create buffer and upload data
	m_haloMesh.reset(renderer->CreateMeshObjectFromArray(&va));
}

void Star::SubRender(Graphics::Renderer *r, const matrix4x4d &modelView, const vector3d &camPos)
{
	if (!r->IsEnhancedGraphicsEnabled() || !m_cmeMat)
		return;

	const SystemBody *sbody = GetSystemBody();
	if (sbody && sbody->IsBlackHole())
		return;

	if (!m_cmeMesh) {
		BuildCmeBuffer(r);
	}

	const Color4f col = sbody ? sbody->GetStarColor().ToColor4f() : Color4f(1.0f, 0.85f, 0.65f, 1.0f);
	static const size_t s_starColorName = "starColor"_hash;
	m_cmeMat->SetPushConstant(s_starColorName, vector3f(col.r, col.g, col.b), 0.62f);

	r->SetTransform(matrix4x4f(modelView));
	r->DrawMesh(m_cmeMesh.get(), m_cmeMat.get());
}

void Star::Render(Graphics::Renderer *renderer, const Camera *camera, const vector3d &viewCoords, const matrix4x4d &viewTransform)
{
	double rad = GetClipRadius();
	vector3d fpos = viewCoords;
	double len = fpos.Length();

	while (len > 1000.0f) {
		rad *= 0.25;
		fpos = 0.25 * fpos;
		len *= 0.25;
	}

	matrix4x4d trans = matrix4x4d::Identity;
	trans.Translate(float(fpos.x), float(fpos.y), float(fpos.z));

	// face the camera dammit
	vector3d zaxis = viewCoords.NormalizedSafe();
	vector3d xaxis = vector3d(0, 1, 0).Cross(zaxis).Normalized();
	vector3d yaxis = zaxis.Cross(xaxis);
	matrix4x4d rot = matrix4x4d::MakeRotMatrix(xaxis, yaxis, zaxis).Inverse();

	// Generate the halo if we don't have one
	if (!m_haloMesh) {
		BuildHaloBuffer(renderer, rad);
	}

	const SystemBody *sbody = GetSystemBody();
	const bool isBlackHole = sbody && sbody->IsBlackHole();

	auto makeStarBillboardBasis = [&](const vector3d &forward) {
		vector3d starUp = viewTransform.ApplyRotationOnly(vector3d(0.0, 1.0, 0.0)).NormalizedSafe();
		if (std::abs(starUp.Dot(forward)) > 0.995) {
			starUp = viewTransform.ApplyRotationOnly(vector3d(1.0, 0.0, 0.0)).NormalizedSafe();
		}
		vector3d cx = starUp.Cross(forward).NormalizedSafe();
		vector3d cy = forward.Cross(cx).NormalizedSafe();
		return std::make_pair(cx, cy);
	};

	if (isBlackHole) {
		if (renderer->IsEnhancedGraphicsEnabled() && m_blackHoleMat) {
			if (!m_coronaMesh) {
				BuildCoronaBuffer(renderer);
			}

			constexpr float kBhExtentRadii = 6.5f;
			const double baseRad = std::max(GetPhysRadius(), sbody ? sbody->GetRadius() : GetPhysRadius());
			double bhRad = baseRad * kBhExtentRadii;
			vector3d cfpos = viewCoords;
			double clen = cfpos.Length();
			const double camDistRadii = Clamp(clen / std::max(baseRad, 1.0), 1.35, 400.0);
			while (clen > 1000.0) {
				bhRad *= 0.25;
				cfpos = 0.25 * cfpos;
				clen *= 0.25;
			}
			matrix4x4d ctrans = matrix4x4d::Identity;
			ctrans.Translate(float(cfpos.x), float(cfpos.y), float(cfpos.z));

			const auto [cxaxis, cyaxis] = makeStarBillboardBasis(zaxis);
			matrix4x4d bhRot = matrix4x4d::MakeRotMatrix(cxaxis, cyaxis, zaxis).Inverse();

			const vector3d localX = viewTransform.ApplyRotationOnly(vector3d(1.0, 0.0, 0.0)).NormalizedSafe();
			const vector3d localY = viewTransform.ApplyRotationOnly(vector3d(0.0, 1.0, 0.0)).NormalizedSafe();
			const vector3f bhX(float(localX.Dot(cxaxis)), float(localX.Dot(cyaxis)), float(localX.Dot(zaxis)));
			const vector3f bhY(float(localY.Dot(cxaxis)), float(localY.Dot(cyaxis)), float(localY.Dot(zaxis)));
			const float seedPhase = float((sbody ? sbody->GetSeed() : 1u) & 0xFFFFu) / 65536.0f;

			const Color4f col = sbody ? sbody->GetStarColor().ToColor4f() : Color4f(1.0f, 0.77f, 0.52f, 1.0f);
			static const size_t s_bhColorName = "bhColor"_hash;
			static const size_t s_bhBasisXName = "bhBasisX"_hash;
			static const size_t s_bhBasisYName = "bhBasisY"_hash;
			static const size_t s_bhSkyXName = "bhSkyX"_hash;
			static const size_t s_bhSkyYName = "bhSkyY"_hash;
			static const size_t s_texture0Name = "texture0"_hash;
			m_blackHoleMat->SetPushConstant(s_bhColorName, vector3f(col.r, col.g, col.b), kBhExtentRadii);
			m_blackHoleMat->SetPushConstant(s_bhBasisXName, bhX, float(camDistRadii));
			m_blackHoleMat->SetPushConstant(s_bhBasisYName, bhY, seedPhase);

			Background::Container *bg = Background::Container::GetLastDrawn();
			if (!bg && Pi::game && Pi::game->GetSpace())
				bg = Pi::game->GetSpace()->GetBackground();
			Graphics::Texture *skyCube = bg ? bg->GetSkyboxCubemap() : nullptr;
			if (skyCube) {
				m_blackHoleMat->SetTexture(s_texture0Name, skyCube);
			}
			const matrix3x3d skyInv = bg ? bg->GetLastTransform().GetOrient().Transpose() : matrix3x3d::Identity;
			const vector3f skyX(skyInv * localX);
			const vector3f skyY(skyInv * localY);
			const float bgIntensity = bg ? bg->GetIntensity() : 1.0f;
			m_blackHoleMat->SetPushConstant(s_bhSkyXName, skyX, bgIntensity);
			const float cubeMode = !skyCube ? 0.0f : (bg->IsUsingProceduralSkybox() ? 2.0f : 1.0f);
			m_blackHoleMat->SetPushConstant(s_bhSkyYName, skyY, cubeMode);

			renderer->SetTransform(matrix4x4f(ctrans * matrix4x4d::ScaleMatrix(bhRad) * bhRot));
			renderer->DrawMesh(m_coronaMesh.get(), m_blackHoleMat.get());
		} else {
			TerrainBody::Render(renderer, camera, viewCoords, viewTransform);
		}
	} else if (renderer->IsEnhancedGraphicsEnabled() && m_coronaMat) {
		if (!m_coronaMesh) {
			BuildCoronaBuffer(renderer);
		}
		// Render the star photosphere first, then layer the animated chromosphere, corona streamers, and solar flares
		TerrainBody::Render(renderer, camera, viewCoords, viewTransform);

		constexpr float kCoronaExtentRadii = 2.6f;
		double coronaRad = std::max(GetPhysRadius(), sbody ? sbody->GetRadius() : GetPhysRadius()) * kCoronaExtentRadii;
		vector3d cfpos = viewCoords;
		double clen = cfpos.Length();
		while (clen > 1000.0) {
			coronaRad *= 0.25;
			cfpos = 0.25 * cfpos;
			clen *= 0.25;
		}
		matrix4x4d ctrans = matrix4x4d::Identity;
		ctrans.Translate(float(cfpos.x), float(cfpos.y), float(cfpos.z));

		const Color4f col = sbody ? sbody->GetStarColor().ToColor4f() : Color4f(1.0f, 0.85f, 0.65f, 1.0f);
		static const size_t s_starColorName = "starColor"_hash;
		static const size_t s_starBasisXName = "starBasisX"_hash;
		static const size_t s_starBasisYName = "starBasisY"_hash;
		m_coronaMat->SetPushConstant(s_starColorName, vector3f(col.r, col.g, col.b), kCoronaExtentRadii);

		// Anchor the corona billboard's up-axis to the star's own 3D rotational pole in camera space
		// and map the billboard axes into star-local 3D space so flares rotate with the star
		const auto [cxaxis, cyaxis] = makeStarBillboardBasis(zaxis);
		matrix4x4d coronaRot = matrix4x4d::MakeRotMatrix(cxaxis, cyaxis, zaxis).Inverse();

		const vector3d localX = viewTransform.ApplyRotationOnly(vector3d(1.0, 0.0, 0.0)).NormalizedSafe();
		const vector3d localY = viewTransform.ApplyRotationOnly(vector3d(0.0, 1.0, 0.0)).NormalizedSafe();
		const vector3d localZ = localX.Cross(localY).NormalizedSafe();
		const vector3f cxLocal(float(cxaxis.Dot(localX)), float(cxaxis.Dot(localY)), float(cxaxis.Dot(localZ)));
		const vector3f cyLocal(float(cyaxis.Dot(localX)), float(cyaxis.Dot(localY)), float(cyaxis.Dot(localZ)));
		const double ar = (sbody && sbody->GetAspectRatio() > 1.0) ? sbody->GetAspectRatio() : 1.0;
		const double cosTheta = Clamp(std::abs(localY.Dot(zaxis)), 0.0, 1.0);
		const double bProj = std::sqrt((1.0 + (ar * ar - 1.0) * cosTheta * cosTheta) / (ar * ar));
		m_coronaMat->SetPushConstant(s_starBasisXName, cxLocal, float(bProj));
		m_coronaMat->SetPushConstant(s_starBasisYName, cyLocal, 0.0f);

		renderer->SetTransform(matrix4x4f(ctrans * matrix4x4d::ScaleMatrix(coronaRad) * coronaRot));
		renderer->DrawMesh(m_coronaMesh.get(), m_coronaMat.get());
	} else {
		// Classic Pioneer fallback
		renderer->SetTransform(matrix4x4f(trans * matrix4x4d::ScaleMatrix(rad) * rot));
		renderer->DrawMesh(m_haloMesh.get(), m_haloMat.get());
		TerrainBody::Render(renderer, camera, viewCoords, viewTransform);
	}

	renderer->GetStats().AddToStatCount(Graphics::Stats::STAT_STARS, 1);
}
