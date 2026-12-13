// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "StationRimLights.h"

#include "MathUtil.h"
#include "graphics/RenderState.h"
#include "graphics/Types.h"
#include "scenegraph/FindNodeVisitor.h"
#include "scenegraph/MatrixTransform.h"
#include "scenegraph/Model.h"
#include "scenegraph/SceneGraph.h"
#include "utils.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace {

	inline float SmoothStep01(float edge0, float edge1, float x)
	{
		const float denom = edge1 - edge0;
		const float t = (std::abs(denom) > 1e-6f) ? Clamp((x - edge0) / denom, 0.0f, 1.0f) : 0.0f;
		return t * t * (3.0f - 2.0f * t);
	}

	inline Color MakeEncodedColor(const vector3f &rgb, float intensity, float glareFactor)
	{
		return Color(
			uint8_t(Clamp(rgb.x * intensity, 0.0f, 1.0f) * 255.0f),
			uint8_t(Clamp(rgb.y * intensity, 0.0f, 1.0f) * 255.0f),
			uint8_t(Clamp(rgb.z * intensity, 0.0f, 1.0f) * 255.0f),
			uint8_t(Clamp(glareFactor, 0.0f, 1.0f) * 255.0f));
	}

} // namespace

StationRimLights::StationRimLights(SceneGraph::Model *model) :
	m_glareVerts(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0, 1024)
{
	if (!model || !model->GetRoot())
		return;

	SceneGraph::FindNodeVisitor lightFinder(SceneGraph::FindNodeVisitor::MATCH_NAME_STARTSWITH, "navlight_");
	model->GetRoot()->Accept(lightFinder);

	std::vector<vector3f> staticPoints;
	const std::vector<SceneGraph::Node *> &results = lightFinder.GetResults();
	staticPoints.reserve(results.size());

	for (SceneGraph::Node *node : results) {
		const std::string &name = node->GetName();
		if (starts_with(name, "navlight_red") || starts_with(name, "navlight_green") || starts_with(name, "navlight_pad"))
			continue;

		if (auto *mt = dynamic_cast<SceneGraph::MatrixTransform *>(node))
			staticPoints.push_back(mt->CalcGlobalTransform().GetTranslate());
	}

	m_fixtures = BuildFixturesFromPoints(staticPoints);
}

std::vector<StationRimLights::RimFixture> StationRimLights::BuildFixturesFromPoints(const std::vector<vector3f> &staticNavlightPoints)
{
	std::vector<RimFixture> fixtures;
	if (staticNavlightPoints.size() < 16)
		return fixtures;

	vector3f bmin(FLT_MAX);
	vector3f bmax(-FLT_MAX);
	for (const vector3f &p : staticNavlightPoints) {
		bmin.x = std::min(bmin.x, p.x);
		bmin.y = std::min(bmin.y, p.y);
		bmin.z = std::min(bmin.z, p.z);
		bmax.x = std::max(bmax.x, p.x);
		bmax.y = std::max(bmax.y, p.y);
		bmax.z = std::max(bmax.z, p.z);
	}

	const float spans[3] = { bmax.x - bmin.x, bmax.y - bmin.y, bmax.z - bmin.z };
	int axisIdx = 0;
	if (spans[1] < spans[axisIdx]) axisIdx = 1;
	if (spans[2] < spans[axisIdx]) axisIdx = 2;

	const float o1 = spans[(axisIdx + 1) % 3];
	const float o2 = spans[(axisIdx + 2) % 3];
	const float minOtherSpan = std::min(o1, o2);
	if (minOtherSpan < 2400.0f || spans[axisIdx] >= 0.5f * minOtherSpan)
		return fixtures;

	vector3f axisDir(0.0f);
	if (axisIdx == 0) axisDir.x = 1.0f;
	else if (axisIdx == 1) axisDir.y = 1.0f;
	else axisDir.z = 1.0f;

	std::vector<float> radials(staticNavlightPoints.size(), 0.0f);
	std::vector<float> axials(staticNavlightPoints.size(), 0.0f);
	float maxR = 0.0f;

	for (size_t i = 0; i < staticNavlightPoints.size(); ++i) {
		const float axial = staticNavlightPoints[i].Dot(axisDir);
		const float r = (staticNavlightPoints[i] - axisDir * axial).Length();
		axials[i] = axial;
		radials[i] = r;
		maxR = std::max(maxR, r);
	}

	if (maxR < 1200.0f)
		return fixtures;

	const float rThreshold = maxR * 0.85f;
	std::vector<size_t> candidateIndices;
	candidateIndices.reserve(staticNavlightPoints.size());

	float minAxial = FLT_MAX;
	float maxAxial = -FLT_MAX;
	float rMin = FLT_MAX;
	float rMax = -FLT_MAX;

	for (size_t i = 0; i < staticNavlightPoints.size(); ++i) {
		if (radials[i] >= rThreshold) {
			candidateIndices.push_back(i);
			minAxial = std::min(minAxial, axials[i]);
			maxAxial = std::max(maxAxial, axials[i]);
			rMin = std::min(rMin, radials[i]);
			rMax = std::max(rMax, radials[i]);
		}
	}

	if (candidateIndices.size() < 16)
		return fixtures;

	const float axialMid = 0.5f * (minAxial + maxAxial);
	const float rMid = 0.5f * (rMin + rMax);
	const bool hasSplit = (rMax - rMin) > 15.0f;

	fixtures.reserve(candidateIndices.size());
	for (size_t idx : candidateIndices) {
		const vector3f &pos = staticNavlightPoints[idx];
		const float axial = axials[idx];
		const vector3f radialVec = pos - axisDir * axial;
		const vector3f radialDir = radialVec.NormalizedSafe();
		if (radialDir.LengthSqr() < 1e-6f)
			continue;

		const float sideSign = (axial >= axialMid) ? 1.0f : -1.0f;
		const bool isOuterRim = !hasSplit || (radials[idx] >= rMid);

		RimFixture fx;
		fx.localPos = pos;
		fx.radialDir = radialDir;
		fx.isOuterRim = isOuterRim;
		fx.sideSign = sideSign;
		fx.outwardNormal = (radialDir * 0.7071f + axisDir * (sideSign * 0.7071f)).Normalized();
		fx.glareOrigin = pos + fx.outwardNormal * 2.0f;
		fx.brightnessScale = 0.88f + 0.12f * std::abs(std::sin(float(idx) * 1.732f + radialDir.x * 3.1f));

		fixtures.push_back(fx);
	}

	return fixtures;
}

StationRimLights::GlareEval StationRimLights::EvalGlareParams(float lightDistM, float outwardAlign, float brightnessScale)
{
	GlareEval out;
	if (lightDistM < 2.0f || lightDistM > 32000.0f)
		return out;

	const float distFade = 1.0f - SmoothStep01(20000.0f, 32000.0f, lightDistM);
	const float backFade = SmoothStep01(-0.85f, -0.15f, outwardAlign);
	const float facing = SmoothStep01(-0.25f, 0.85f, outwardAlign);
	const float scale = Clamp(brightnessScale, 0.5f, 1.2f);

	out.glareFactor = Clamp((0.52f + 0.48f * facing) * backFade * distFade * scale, 0.0f, 1.0f);
	out.intensity = Clamp((0.68f + 0.32f * facing) * (0.25f + 0.75f * backFade) * distFade * scale, 0.0f, 1.0f);
	out.worldRadiusM = Clamp(lightDistM * 0.017f, 6.5f, 88.0f) * (0.76f + 0.34f * facing) * (0.90f + 0.10f * scale);
	out.visible = (out.intensity > 0.01f);
	return out;
}

void StationRimLights::AppendGlareQuad(Graphics::VertexArray &va, const vector3f &viewPos, float worldRadius, const Color &col)
{
	const vector3f camFwd = (-viewPos).NormalizedSafe();
	vector3f right = vector3f(0.0f, 1.0f, 0.0f).Cross(camFwd);
	if (right.LengthSqr() < 1e-5f)
		right = vector3f(1.0f, 0.0f, 0.0f);
	else
		right = right.Normalized();
	const vector3f up = camFwd.Cross(right).NormalizedSafe();

	const vector3f rx = right * worldRadius;
	const vector3f uy = up * worldRadius;

	const vector3f bl = viewPos - rx - uy;
	const vector3f br = viewPos + rx - uy;
	const vector3f tr = viewPos + rx + uy;
	const vector3f tl = viewPos - rx + uy;

	va.Add(bl, col, vector2f(-1.0f, -1.0f));
	va.Add(br, col, vector2f(+1.0f, -1.0f));
	va.Add(tr, col, vector2f(+1.0f, +1.0f));

	va.Add(bl, col, vector2f(-1.0f, -1.0f));
	va.Add(tr, col, vector2f(+1.0f, +1.0f));
	va.Add(tl, col, vector2f(-1.0f, +1.0f));
}

void StationRimLights::EnsureMaterial(Graphics::Renderer *r)
{
	if (!r || m_glareMat.Valid())
		return;

	Graphics::MaterialDescriptor desc;
	desc.vertexColors = true;
	Graphics::RenderStateDesc rsd;
	rsd.blendMode = Graphics::BLEND_ADDITIVE;
	rsd.depthTest = true;
	rsd.depthWrite = false;
	rsd.cullMode = Graphics::CULL_NONE;
	rsd.primitiveType = Graphics::TRIANGLES;
	const auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(
		Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0);
	m_glareMat.Reset(r->CreateMaterial("station_rim_glare", desc, rsd, vfmt));
}

void StationRimLights::Render(Graphics::Renderer *r, const matrix4x4d &stationToCam)
{
	if (!r || m_fixtures.empty() || !r->IsEnhancedGraphicsEnabled())
		return;

	if (stationToCam.GetTranslate().Length() > 34000.0)
		return;

	EnsureMaterial(r);
	if (!m_glareMat.Valid())
		return;

	m_glareVerts.Clear();
	const matrix3x3d rot = stationToCam.GetOrient();
	const vector3f glareRGB(0.86f, 0.94f, 1.0f);

	for (const RimFixture &fx : m_fixtures) {
		const vector3f viewPos = vector3f(stationToCam * vector3d(fx.glareOrigin));
		const float dist = viewPos.Length();
		if (dist < 2.0f || dist > 32000.0f)
			continue;

		const vector3f toCam = (-viewPos) / dist;
		const vector3f viewOutward = vector3f((rot * vector3d(fx.outwardNormal)).NormalizedSafe());
		const GlareEval eval = EvalGlareParams(dist, viewOutward.Dot(toCam), fx.brightnessScale);
		if (!eval.visible)
			continue;

		const vector3f glarePos = viewPos + toCam * 2.0f;
		AppendGlareQuad(m_glareVerts, glarePos, eval.worldRadiusM,
			MakeEncodedColor(glareRGB, eval.intensity, eval.glareFactor));
	}

	if (!m_glareVerts.IsEmpty()) {
		r->SetTransform(matrix4x4f::Identity);
		r->DrawBuffer(&m_glareVerts, m_glareMat.Get());
	}
}
