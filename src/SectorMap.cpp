// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "SectorMap.h"
#include "Pi.h"
#include "pigui/PiGui.h"

#include "GameSaveError.h"
#include "Input.h"
#include "Json.h"
#include "MathUtil.h"
#include "core/Log.h"
#include "core/StringUtils.h"
#include "pigui/PiGuiRenderer.h"
#include "galaxy/Sector.h"
#include "galaxy/Galaxy.h"
#include "GameConfig.h"
#include "Random.h"
#include "graphics/Material.h"
#include "graphics/RenderState.h"
#include "graphics/Renderer.h"
#include "graphics/TextureBuilder.h"
#include "matrix3x3.h"
#include "matrix4x4.h"
#include "vector3.h"
#include "pigui/PiGui.h"
#include "profiler/Profiler.h"

#include <SDL_timer.h>
#include <float.h>
#include <array>
#include <cmath>
#include <sstream>
#include <unordered_map>

using namespace Graphics;

static const std::vector<vector2f> &GetUnitCircle(int segments)
{
	static std::unordered_map<int, std::vector<vector2f>> s_unitCircles;
	auto it = s_unitCircles.find(segments);
	if (it != s_unitCircles.end())
		return it->second;

	std::vector<vector2f> &pts = s_unitCircles[segments];
	pts.reserve(size_t(segments) + 1);
	for (int s = 0; s <= segments; ++s) {
		const float ang = (2.0f * float(M_PI) * float(s)) / float(segments);
		pts.emplace_back(std::cos(ang), std::sin(ang));
	}
	return pts;
}

static const int DRAW_RAD = 5;
#define INNER_RADIUS (Sector::SIZE * 1.5f)
#define OUTER_RADIUS (Sector::SIZE * float(DRAW_RAD))
static const float FAR_THRESHOLD = 7.5f;
static const float FAR_LIMIT = 36.f;
static const float FAR_MAX = 14000.f;
static const float ZOOM_VORONOI_START = 9.0f;
static const float ZOOM_VORONOI_FULL = 20.0f;
static const float ZOOM_MACRO_START = 22.0f;
static const float ZOOM_MACRO_FULL = 65.0f;

class SectorMap::Label {
public:
	virtual ~Label() {}
	// check if the cursor has hit the label, and if so, also save the boxes to select the text
	// should run inside imgui context
	virtual bool Hovered(const ImVec2 &p) = 0;
	virtual void Draw(ImDrawList &dl, bool hovered = false) = 0;
	virtual void OnClick() = 0;
	virtual void OnTap() { OnClick(); }
	virtual float TouchHitDistSq(const ImVec2 &p, float pad) const
	{
		const float dx = p.x - pos.x;
		const float dy = p.y - pos.y;
		const float dSq = dx * dx + dy * dy;
		return dSq <= pad * pad ? dSq : FLT_MAX;
	}
	ImVec2 GetPos() { return ImVec2{ pos.x, pos.y }; }
	float Depth() const { return pos.z; }
	Label(Labels &host, const vector3f &pos, ImU32 color) :
		pos(pos), color(color), host(host){};

protected:
	vector3f pos;
	ImU32 color;
	Labels &host;
};

// the Label type must be complete for this constructor to work, because we
// have a unique_ptr<Label> here
SectorMap::Labels::Labels(SectorMap &map) :
	map(map) {}

// helper functions to detect when the cursor hits the label
static bool inbox(ImRect b, ImVec2 p)
{
	return p.x > b.Min.x && p.x < b.Max.x && p.y > b.Min.y && p.y < b.Max.y;
}

static bool incircle(ImVec2 c, float r, ImVec2 p)
{
	return (p.x - c.x) * (p.x - c.x) + (p.y - c.y) * (p.y - c.y) < r * r;
}

static bool indiamond(ImVec2 c, float r, ImVec2 p)
{
	float dx = p.x - c.x;
	float dy1 = p.y - (c.y - r);
	float dy2 = p.y - (c.y + r);
	return dy1 > dx && dy1 > -dx && dy2 < dx && dy2 < -dx;
}

static float distToRectSq(const ImRect &r, const ImVec2 &p)
{
	const float dx = std::max(std::max(r.Min.x - p.x, 0.0f), p.x - r.Max.x);
	const float dy = std::max(std::max(r.Min.y - p.y, 0.0f), p.y - r.Max.y);
	return dx * dx + dy * dy;
}

class SectorMap::StarLabel : public SectorMap::Label {

	std::string name;
	ImVec2 namePos;
	// screen radius of the star
	float radius;
	// the height of the text of each label is different
	float textHeight;
	float scaledGap;
	SystemPath path;

	//  how much we will increase the original font so that it is less blurry for heavily enlarged labels
	static constexpr float fontScale = 5.f;

public:
	StarLabel(Labels &host, const vector3f &pos, const Color &color_, const std::string &name, const float radius, const SystemPath &path) :
		Label(host, pos, 0),
		name(name),
		radius(radius),
		path(path)
	{
		ImFont *font = host.starLabelFont;
		// we want to shade more distant labels, and make the closer ones transparent
		const float far = -0.001;
		// at a given depth, we see a label with a nominal font size
		const float mid = -0.03;
		const float near = -0.08;
		// the font may not exist in the very first frame
		const float fsize = host.fontSize;
		textHeight = std::min(fsize / mid * pos.z, 72.f);
		scaledGap = host.gap / mid * pos.z;
		const int alpha = pos.z > near ? 255 : std::max(int(near / pos.z * 255), 0);
		const float shad = pos.z < mid ? 1.0f : std::max((far - pos.z) / (far - mid), .0f);
		namePos = ImVec2(pos.x + radius + scaledGap + scaledGap, pos.y - textHeight / 2);
		color = IM_COL32(color_.r * shad, color_.g * shad, color_.b * shad, alpha);
	};

	bool Hovered(const ImVec2 &p) override
	{
		if (!host.starLabelFont) return false;
		// something we can weed out right away
		if (p.x < pos.x - radius) return false;
		if (p.y < std::min(pos.y - radius, namePos.y)) return false;
		if (p.y > std::max(pos.y + radius, namePos.y + textHeight)) return false;
		ImVec2 ts = host.starLabelFont->CalcTextSizeA(host.fontSize, FLT_MAX, -1, name.c_str(), name.c_str() + name.size());
		// scale the size
		ts.x = (ts.y > 0.0f) ? (textHeight / ts.y * ts.x) : 0.0f;
		ts.y = textHeight;
		// sift out by last dimension
		if (p.x > namePos.x + ts.x + scaledGap) return false;
		// so, the cursor is somewhere in the dimensions of this label
		if (incircle(ImVec2(pos.x, pos.y), radius, p) ||
			inbox(ImRect(namePos.x - scaledGap, namePos.y - scaledGap, namePos.x + ts.x + scaledGap, namePos.y + ts.y + scaledGap), p)) {
			// so the cursor really covers this label
			// save the boxes for further highlighting the label
			host.starLabelHoverArea = ImRect(namePos.x - scaledGap, namePos.y - scaledGap, namePos.x + ts.x + scaledGap, namePos.y + ts.y + scaledGap);
			return true;
		} else
			return false;
	}

	float TouchHitDistSq(const ImVec2 &p, float pad) const override
	{
		if (!host.starLabelFont) return FLT_MAX;
		ImVec2 ts = host.starLabelFont->CalcTextSizeA(host.fontSize, FLT_MAX, -1, name.c_str(), name.c_str() + name.size());
		ts.x = (ts.y > 0.0f) ? (textHeight / ts.y * ts.x) : 0.0f;
		ts.y = textHeight;
		const float dStar = std::max(0.0f, std::hypot(p.x - pos.x, p.y - pos.y) - radius);
		const float dRectSq = distToRectSq(ImRect(namePos.x - scaledGap, namePos.y - scaledGap, namePos.x + ts.x + scaledGap, namePos.y + ts.y + scaledGap), p);
		const float dSq = std::min(dStar * dStar, dRectSq);
		return dSq <= pad * pad ? dSq : FLT_MAX;
	}

	void Draw(ImDrawList &dl, bool hovered = false) override
	{
		if (hovered) {
			dl.AddCircleFilled(ImVec2(pos.x, pos.y), radius + scaledGap, host.highlightColor);
			auto &box = host.starLabelHoverArea;
			dl.AddRectFilled(box.Min, box.Max, host.shadeColor, scaledGap);
		}
		ImFont *font = host.starLabelFont;
		dl.AddText(font, textHeight, namePos, color, name.c_str());
	}

	void OnClick() override
	{
		host.map.OnClickLabel(path);
	}

	void OnTap() override
	{
		host.map.OnTapLabel(path);
	}

	static void InitFonts(Labels &host, ImDrawList &dl)
	{
		ImFont *&font = host.starLabelFont;
		font = host.map.GetContext().pigui->GetFont(host.fontName);
		if (!font) font = ImGui::GetFont();
	}
};

class SectorMap::FactionLabel : public SectorMap::Label {

	// how much the font of the name of the faction is smaller than the font of the name of the homeworld
	constexpr static float nameScale = .8f;
	std::string home;
	ImVec2 homePos;
	std::string name;
	ImVec2 namePos;
	// half the width of the rhombus
	float radius;
	SystemPath path;

public:
	FactionLabel(Labels &host, const vector3f &pos, const Color &color, const std::string &home, const std::string &name, const float radius, const SystemPath &path) :
		Label(host, pos, IM_COL32(color.r, color.g, color.b, color.a)),
		home(home),
		homePos(pos.x + radius + host.gap, pos.y - host.fontSize - host.gap),
		name(name),
		namePos(pos.x + radius + host.gap, pos.y + host.gap),
		radius(radius),
		path(path){};

	bool Hovered(const ImVec2 &p) override
	{
		// something we can weed out right away
		auto &gap = host.gap;
		if (p.x < pos.x - radius) return false;
		if (p.y < std::min(pos.y - radius, homePos.y - gap)) return false;
		if (p.y > std::max(pos.y + radius, namePos.y + host.fontSize * nameScale + gap)) return false;

		ImVec2 ts1 = host.factionHomeFont->CalcTextSizeA(host.fontSize, FLT_MAX, -1, home.c_str());
		ImVec2 ts2 = host.factionNameFont->CalcTextSizeA(host.fontSize * nameScale, FLT_MAX, -1, name.c_str());
		// sift out by last dimension
		if (p.x > std::max(homePos.x + ts1.x + gap, namePos.x + ts2.x + gap)) return false;
		// so, the cursor is somewhere in the dimensions of this label
		if (indiamond(ImVec2(pos.x, pos.y), radius + gap * 1.4142, p) ||
			inbox(ImRect(homePos.x - gap, homePos.y - gap, homePos.x + ts1.x + gap, homePos.y + ts1.y + gap), p) ||
			inbox(ImRect(namePos.x - gap, namePos.y - gap, namePos.x + ts2.x + gap, namePos.y + ts2.y + gap), p)) {
			// so the cursor really covers this label
			// save the boxes for further highlighting the label
			host.factionHomeHoverArea = { homePos.x - gap, homePos.y - gap, homePos.x + ts1.x + gap, homePos.y + ts1.y + gap };
			host.factionNameHoverArea = { namePos.x - gap, namePos.y - gap, namePos.x + ts2.x + gap, namePos.y + ts2.y + gap };
			return true;
		} else
			return false;
	}

	void Draw(ImDrawList &dl, bool hovered = false) override
	{
		const float x = pos.x;
		const float y = pos.y;
		// rhombus
		ImVec2 points[] = {
			{ x, y - radius }, { x + radius, y }, { x, y + radius }, { x - radius, y }
		};
		dl.AddConvexPolyFilled(points, 4, color);

		if (hovered) {
			auto hcolor = host.highlightColor;
			auto scolor = host.shadeColor;
			auto &box1 = host.factionHomeHoverArea;
			auto &box2 = host.factionNameHoverArea;
			dl.AddRectFilled(box1.Min, box1.Max, scolor, host.gap);
			dl.AddRectFilled(box2.Min, box2.Max, scolor, host.gap);
			// 1.4142 ~ sqrt(2)
			float diaGap = host.gap * 1.4142;
			// rhombus enlarged by the gap and cut off from the side of the text, so as not to run over the text boxes
			ImVec2 pointsWithGap[] = {
				{ x, y - radius - diaGap }, { x + radius, y - diaGap }, { x + radius, y + diaGap }, { x, y + radius + diaGap }, { x - radius - diaGap, y }
			};
			dl.AddConvexPolyFilled(pointsWithGap, 5, hcolor);
		}
		dl.AddText(host.factionHomeFont, host.fontSize, homePos, color, home.c_str());
		dl.AddText(host.factionNameFont, host.fontSize * nameScale, namePos, color, name.c_str());
	}

	float TouchHitDistSq(const ImVec2 &p, float pad) const override
	{
		if (!host.factionHomeFont || !host.factionNameFont) return FLT_MAX;
		const float &gap = host.gap;
		const ImVec2 ts1 = host.factionHomeFont->CalcTextSizeA(host.fontSize, FLT_MAX, -1, home.c_str());
		const ImVec2 ts2 = host.factionNameFont->CalcTextSizeA(host.fontSize * nameScale, FLT_MAX, -1, name.c_str());
		const float dDiamond = std::max(0.0f, std::hypot(p.x - pos.x, p.y - pos.y) - (radius + gap));
		const ImRect homeBox(homePos.x - gap, homePos.y - gap, homePos.x + ts1.x + gap, homePos.y + ts1.y + gap);
		const ImRect nameBox(namePos.x - gap, namePos.y - gap, namePos.x + ts2.x + gap, namePos.y + ts2.y + gap);
		const float dSq = std::min(dDiamond * dDiamond, std::min(distToRectSq(homeBox, p), distToRectSq(nameBox, p)));
		return dSq <= pad * pad ? dSq : FLT_MAX;
	}

	void OnClick() override
	{
		host.map.OnClickLabel(path);
	}

	void OnTap() override
	{
		host.map.OnTapLabel(path);
	}

	static void InitFonts(Labels &host, ImDrawList &dl)
	{
		auto *&factionHomeFont = host.factionHomeFont;
		auto *&factionNameFont = host.factionNameFont;
		auto &fontName = host.fontName;
		auto &fontSize = host.fontSize;
		factionHomeFont = host.map.GetContext().pigui->GetFont(fontName);
		if (!factionHomeFont) factionHomeFont = ImGui::GetFont();
		factionNameFont = host.map.GetContext().pigui->GetFont(fontName);
		if (!factionNameFont) factionNameFont = ImGui::GetFont();
	}
};

class SectorMap::MacroMarkerLabel : public SectorMap::Label {
	std::string title;
	std::string subtitle;
	float radius;
	vector3f worldPosLy;
	const Faction *faction;
	ImRect hoverBox;

public:
	MacroMarkerLabel(Labels &host, const vector3f &screenPos, const Color &color_, const std::string &title_, const std::string &subtitle_, float radius_, const vector3f &worldPosLy_, const Faction *faction_ = nullptr) :
		Label(host, screenPos, IM_COL32(color_.r, color_.g, color_.b, color_.a)),
		title(title_),
		subtitle(subtitle_),
		radius(radius_),
		worldPosLy(worldPosLy_),
		faction(faction_)
	{}

	ImRect CalcBox() const
	{
		ImFont *font = host.starLabelFont ? host.starLabelFont : ImGui::GetFont();
		const float fsize = float(host.fontSize);
		const ImVec2 ts1 = font->CalcTextSizeA(fsize, FLT_MAX, -1.0f, title.c_str());
		const ImVec2 ts2 = subtitle.empty() ? ImVec2(0, 0) : font->CalcTextSizeA(fsize * 0.85f, FLT_MAX, -1.0f, subtitle.c_str());
		const float boxW = std::max(ts1.x, ts2.x) + 12.0f;
		const float boxH = ts1.y + (subtitle.empty() ? 0.0f : ts2.y + 2.0f) + 6.0f;
		float boxX = pos.x + radius + 6.0f;
		if (boxX + boxW > host.map.m_size.x - 6.0f) {
			boxX = std::max(4.0f, pos.x - radius - 6.0f - boxW);
		}
		const float boxY = Clamp(pos.y - boxH * 0.5f, 4.0f, std::max(4.0f, host.map.m_size.y - boxH - 4.0f));
		return ImRect(ImVec2(boxX, boxY), ImVec2(boxX + boxW, boxY + boxH));
	}

	bool Hovered(const ImVec2 &p) override
	{
		hoverBox = CalcBox();
		if (indiamond(ImVec2(pos.x, pos.y), radius + 4.0f, p) || inbox(hoverBox, p)) {
			return true;
		}
		return false;
	}

	void Draw(ImDrawList &dl, bool hovered = false) override
	{
		ImFont *font = host.starLabelFont ? host.starLabelFont : ImGui::GetFont();
		const float fsize = float(host.fontSize);
		const ImVec2 ts1 = font->CalcTextSizeA(fsize, FLT_MAX, -1.0f, title.c_str());
		const ImRect box = CalcBox();
		const ImVec2 &boxMin = box.Min;
		const ImVec2 &boxMax = box.Max;

		const float x = pos.x;
		const float y = pos.y;
		ImVec2 pts[] = {
			{ x, y - radius },
			{ x + radius, y },
			{ x, y + radius },
			{ x - radius, y }
		};
		dl.AddQuad(pts[0], pts[1], pts[2], pts[3], color, hovered ? 2.5f : 1.5f);
		dl.AddCircleFilled(ImVec2(x, y), hovered ? 3.5f : 2.5f, color);

		ImU32 bgCol = hovered ? IM_COL32(30, 65, 95, 230) : IM_COL32(10, 18, 28, 195);
		dl.AddRectFilled(boxMin, boxMax, bgCol, 3.0f);
		dl.AddRect(boxMin, boxMax, color, 3.0f, 0, hovered ? 2.0f : 1.0f);

		dl.AddText(font, fsize, ImVec2(boxMin.x + 6.0f, boxMin.y + 3.0f), color, title.c_str());
		if (!subtitle.empty()) {
			ImU32 subCol = IM_COL32(190, 210, 225, (color >> IM_COL32_A_SHIFT) & 0xFF);
			dl.AddText(font, fsize * 0.85f, ImVec2(boxMin.x + 6.0f, boxMin.y + 3.0f + ts1.y + 1.0f), subCol, subtitle.c_str());
		}
	}

	float TouchHitDistSq(const ImVec2 &p, float pad) const override
	{
		const float dMarker = std::max(0.0f, std::hypot(p.x - pos.x, p.y - pos.y) - (radius + 4.0f));
		const float dRectSq = distToRectSq(CalcBox(), p);
		const float dSq = std::min(dMarker * dMarker, dRectSq);
		return dSq <= pad * pad ? dSq : FLT_MAX;
	}

	void OnClick() override
	{
		if (faction) {
			host.map.SetSelectedFaction(faction);
		}
		host.map.GotoPositionLy(worldPosLy);
	}

	void OnTap() override
	{
		if (faction && host.map.GetSelectedFaction() != faction) {
			host.map.SetSelectedFaction(faction);
			return;
		}
		if (faction) {
			host.map.SetSelectedFaction(faction);
		}
		host.map.GotoPositionLy(worldPosLy);
	}
};

enum DetailSelection {
	DETAILBOX_NONE = 0,
	DETAILBOX_INFO = 1,
	DETAILBOX_FACTION = 2
};

static const float ZOOM_SPEED = 15;
static const float WHEEL_SENSITIVITY = .03f; // Should be a variable in user settings.

#define FFRAC(_x) ((_x)-floor(_x))

enum Side {
	XMIN,
	XMAX,
	YMIN,
	YMAX,
	ZMIN,
	ZMAX,
	SIDES
};

using box_t = std::array<int, SIDES>;

static bool in_box(int x, int y, int z, const box_t &box)
{
	return x >= box[XMIN] && x < box[XMAX] &&
		y >= box[YMIN] && y < box[YMAX] &&
		z >= box[ZMIN] && z < box[ZMAX];
}

static int box_max_size(const box_t &box)
{
	return std::max(std::max(box[XMAX] - box[XMIN], box[YMAX] - box[YMIN]), box[ZMAX] - box[ZMIN]);
}

// helper function
// cache - source of sector and system data
// crd - coordinates of the origin point in the sector, l.y.
// originSector - coordinates of the sector containing the origin point
// targetSector - coordinates of the sector in which we are looking for the nearest system
// min_dist_sq - here we will accumulate the minimum distance
// best_sys - here we will accumulate the nearest system
static void try_sector_for_nearer_system(SectorCache::Slave *cache, const vector3f &crd, const SystemPath &originSector, const SystemPath &targetSector, float &min_dist_sq, SystemPath &best_sys)
{
	RefCountedPtr<Sector> ps = cache->GetCached(targetSector);
	vector3f base(
		targetSector.sectorX - originSector.sectorX,
		targetSector.sectorY - originSector.sectorY,
		targetSector.sectorZ - originSector.sectorZ);
	base *= Sector::SIZE;
	for (unsigned int i = 0; i < ps->m_systems.size(); i++) {
		Sector::System *ss = &ps->m_systems[i];
		vector3f dx = crd - (ss->GetPosition() + base);
		float dist = dx.LengthSqr();
		if (dist < min_dist_sq) {
			min_dist_sq = dist;
			best_sys = ss->GetPath();
		}
	}
}

// helper function
// return true, if at least one system is found
// cache - source of sector and system data
// sectorPos - coordinates of the sector containing the origin point
// crd - coordinates of the origin point in the sector, l.y.
// searchBox - we should search inside this box
// prevSearchBox - we shouldn't search inside this box (because already searched)
// min_dist_sq - here we will accumulate the minimum distance
// best_sys - here we will accumulate the nearest system
static bool search_nearest_in_box(SectorCache::Slave *cache, const SystemPath &sectorPos, const vector3f &crd, box_t &searchBox, box_t &prevSearchBox, float &min_dist_sq, SystemPath &best_sys)
{
	for (int x = searchBox[XMIN]; x < searchBox[XMAX]; ++x)
		for (int y = searchBox[YMIN]; y < searchBox[YMAX]; ++y)
			for (int z = searchBox[ZMIN]; z < searchBox[ZMAX]; ++z)
				if (!in_box(x, y, z, prevSearchBox)) // we are not looking where we have already looked
					try_sector_for_nearer_system(cache, crd, sectorPos, SystemPath(x, y, z), min_dist_sq, best_sys);
	// we will not search next time where already searched
	prevSearchBox = searchBox;
	return min_dist_sq != FLT_MAX;
}

// the function searches for the closest star to the given coordinates
// cache - source of sector and system data
// pos -  absolute coordinates of a point (in sectors, float)
// returns the found SystemPath, (system closest to the given position)
// if returned !SystemPath.IsSystemPath(), it means that nothing was found
SystemPath SectorMap::NearestSystemToPos(const vector3f &pos)
{
	// maximum size in sectors of the search box
	const int MAX_SEARCH_BOX = 10;
	// extract the coordinates of the sector, and the coordinates of the position within the sector
	SystemPath sectorPos(floor(pos.x), floor(pos.y), floor(pos.z));
	vector3f crd(FFRAC(pos.x), FFRAC(pos.y), FFRAC(pos.z));
	crd *= Sector::SIZE; // convert to l.y.
	// directions of "growth" of the search box, if necessary
	box_t enlarge = { -1, 1, -1, 1, -1, 1 };
	// remember the initial sector coordinates and point coordinates as boxes with size 0, for ease of comparison
	box_t originBox = {
		sectorPos.sectorX, sectorPos.sectorX,
		sectorPos.sectorY, sectorPos.sectorY,
		sectorPos.sectorZ, sectorPos.sectorZ
	};
	std::array<float, SIDES> posBox = { crd.x, crd.x, crd.y, crd.y, crd.z, crd.z };
	// we will remember in which box we were already looked, so as not to repeat the search
	box_t prevSearchBox = originBox;
	// here we will accumulate the minimum distance
	float min_dist_sq = FLT_MAX;
	// here we will accumulate the nearest system (this will be the result of the function)
	SystemPath best_sys;

	// the first iteration of the search - only in the sector where the base point is located
	box_t searchBox = {
		sectorPos.sectorX, sectorPos.sectorX + 1,
		sectorPos.sectorY, sectorPos.sectorY + 1,
		sectorPos.sectorZ, sectorPos.sectorZ + 1
	};
	// scan sectors, and expand the search box until we find at least one nearest system
	while (!search_nearest_in_box(m_sectorCache.Get(), sectorPos, crd, searchBox, prevSearchBox, min_dist_sq, best_sys)) {
		// expand the search box
		for (int side = 0; side < SIDES; ++side) {
			searchBox[side] += enlarge[side];
		}
		// could not find anything, within the maximum search range - we return an empty path
		if (box_max_size(searchBox) > MAX_SEARCH_BOX)
			return SystemPath();
	}

	// we found a system, but it may not be the closest one - let's check all the
	// edges of the search box, whether they are closer than the found star
	bool search_complete = true;
	for (int side = 0; side < SIDES; ++side) {
		float dist_to_edge = posBox[side] - (searchBox[side] - originBox[side]) * Sector::SIZE;
		if (dist_to_edge * dist_to_edge < min_dist_sq) {
			// the origin is closer to this edge of the search box than to the nearest found - we expand in this direction
			searchBox[side] += enlarge[side];
			search_complete = false;
		}
	}
	// if we enlarged the box, we will finally look for the closest system once again
	if (!search_complete)
		search_nearest_in_box(m_sectorCache.Get(), sectorPos, crd, searchBox, prevSearchBox, min_dist_sq, best_sys);
	return best_sys;
}

REGISTER_INPUT_BINDING(SectorMap)
{
	using namespace InputBindings;
	using B = GamepadButtonId;
	using A = GamepadAxisId;
	auto *mapView = input->GetBindingPage("MapControls");
	Input::BindingGroup *group;

#define BINDING_GROUP(n) group = mapView->GetBindingGroup(#n);
#define KEY_BINDING(name, k1, k2) \
	input->AddActionBinding(name, group, InputBindings::Action({ k1 }, { k2 }));
#define AXIS_BINDING(name, k1, k2) \
	input->AddAxisBinding(name, group, InputBindings::Axis({}, { k1 }, { k2 }));

	BINDING_GROUP(GeneralViewControls)
	input->AddActionBinding("BindResetOrientationAndZoom", group, InputBindings::Action({ SDLK_t }, {}, { KeyBinding::Gamepad(B::L3) }));
	input->AddAxisBinding("BindMapViewYaw", group, InputBindings::Axis({}, { SDLK_KP_4 }, { SDLK_KP_6 }).WithPad(JoyAxis::Gamepad(A::RightX, 1)));
	input->AddAxisBinding("BindMapViewPitch", group, InputBindings::Axis({}, { SDLK_KP_8 }, { SDLK_KP_2 }).WithPad(JoyAxis::Gamepad(A::RightY, 1)));
	input->AddAxisBinding("BindMapViewZoom", group, InputBindings::Axis({}, { SDLK_KP_PLUS }, { SDLK_KP_MINUS }).WithPad({}, { KeyBinding::Gamepad(B::R2) }, { KeyBinding::Gamepad(B::L2) }));
	input->AddAxisBinding("BindMapViewMoveUp", group, InputBindings::Axis({}, { SDLK_r }, { SDLK_f }).WithPad({}, { KeyBinding::Gamepad(B::R1) }, { KeyBinding::Gamepad(B::L1) }));
	input->AddAxisBinding("BindMapViewMoveLeft", group, InputBindings::Axis({}, { SDLK_a }, { SDLK_d }).WithPad(JoyAxis::Gamepad(A::LeftX, 1)));
	input->AddAxisBinding("BindMapViewMoveForward", group, InputBindings::Axis({}, { SDLK_w }, { SDLK_s }).WithPad(JoyAxis::Gamepad(A::LeftY, 1)));

	BINDING_GROUP(SectorMapViewControls)
	input->AddActionBinding("BindMapToggleSelectionFollowView", group, InputBindings::Action({ SDLK_RETURN }, { SDLK_KP_ENTER }));
	input->AddActionBinding("BindMapWarpToSelectedSystem", group, InputBindings::Action({ SDLK_g }, {}));

#undef KEY_BINDING
#undef AXIS_BINDING
#undef BINDING_GROUP
}

void SectorMap::InputBinding::RegisterBindings()
{
	mapViewMoveForward = AddAxis("BindMapViewMoveForward");
	mapViewMoveLeft = AddAxis("BindMapViewMoveLeft");
	mapViewMoveUp = AddAxis("BindMapViewMoveUp");

	mapViewYaw = AddAxis("BindMapViewYaw");
	mapViewPitch = AddAxis("BindMapViewPitch");
	mapViewZoom = AddAxis("BindMapViewZoom");
}

SectorMap::SectorMap(SectorMapContext &&context) :
	InputBindings(context.input),
	m_context(std::move(context)),
	m_pos{},
	m_posMovingTo{},
	m_labels(*this)
{
	InitDefaults();

	m_rotX = m_rotXMovingTo = m_rotXDefault;
	m_rotZ = m_rotZMovingTo = m_rotZDefault;
	m_zoom = m_zoomMovingTo = m_zoomDefault;
	m_zoomClamped = Clamp(m_zoom, 1.f, FAR_LIMIT);

	m_detailBoxVisible = DETAILBOX_INFO;
	m_toggledFaction = false;

	InitObject();
}

SectorMap::SectorMap(const Json &jsonObj, SectorMapContext &&context) :
	InputBindings(context.input),
	m_context(std::move(context)),
	m_labels(*this)
{
	InitDefaults();

	try {
		Json sectorViewObj = jsonObj["sector_map"];

		m_pos.x = m_posMovingTo.x = sectorViewObj["pos_x"];
		m_pos.y = m_posMovingTo.y = sectorViewObj["pos_y"];
		m_pos.z = m_posMovingTo.z = sectorViewObj["pos_z"];
		m_rotX = m_rotXMovingTo = sectorViewObj["rot_x"];
		m_rotZ = m_rotZMovingTo = sectorViewObj["rot_z"];
		m_zoom = m_zoomMovingTo = sectorViewObj["zoom"];
		m_zoomClamped = Clamp(m_zoom, 1.f, FAR_LIMIT);
		m_visibleSphereScale = sectorViewObj.value("sphere_scale", 0.75f);
		m_detailBoxVisible = sectorViewObj["detail_box_visible"];
	} catch (Json::type_error &) {
		throw SavedGameCorruptException();
	}

	InitObject();
}

void SectorMap::InitDefaults()
{
	m_rotXDefault = m_context.config->Float("SectorViewXRotation");
	m_rotZDefault = m_context.config->Float("SectorViewZRotation");
	m_zoomDefault = m_context.config->Float("SectorViewZoom");
	m_rotXDefault = Clamp(m_rotXDefault, -170.0f, -10.0f);
	m_zoomDefault = Clamp(m_zoomDefault, 0.1f, 5.0f);
	m_visibleSphereScale = m_context.config->Float("SectorViewSphereScale", 0.75f);
	m_visibleSphereScale = Clamp(m_visibleSphereScale, 0.35f, 1.0f);

	// Note: INT_MAX != (int) ((float) INT_MAX)
	const float farPos = static_cast<float>(INT_MAX);
	m_secPosFar = vector3f(farPos, farPos, farPos);
	m_radiusFar = 0;
	m_cacheXMin = 0;
	m_cacheXMax = 0;
	m_cacheYMin = 0;
	m_cacheYMax = 0;
	m_cacheYMin = 0;
	m_cacheYMax = 0;

	m_sectorCache = m_context.galaxy->NewSectorSlaveCache();
	InputBindings.RegisterBindings();
	m_size.x = m_context.renderer->GetWindowWidth();
	m_size.y = m_context.renderer->GetWindowHeight();
}

void SectorMap::InitObject()
{
	m_lineVerts.reset(new Graphics::VertexArray(Graphics::ATTRIB_POSITION, 500));
	m_customLineVerts.reset(new Graphics::VertexArray(Graphics::ATTRIB_POSITION, 500));
	m_secLineVerts.reset(new Graphics::VertexArray(Graphics::ATTRIB_POSITION, 500));
	m_macroLineVerts.reset(new Graphics::VertexArray(Graphics::ATTRIB_POSITION, 2000));
	m_overlayLineVerts.reset(new Graphics::VertexArray(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE, 1500));
	m_starVerts.reset(new Graphics::VertexArray(
		Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0, 500));
	m_galaxyVolumeVerts.reset(new Graphics::VertexArray(Graphics::ATTRIB_POSITION, 6));
	m_galaxyVolumeVerts->Add(vector3f(-1.0f, -1.0f, 0.0f));
	m_galaxyVolumeVerts->Add(vector3f( 1.0f, -1.0f, 0.0f));
	m_galaxyVolumeVerts->Add(vector3f( 1.0f,  1.0f, 0.0f));
	m_galaxyVolumeVerts->Add(vector3f(-1.0f, -1.0f, 0.0f));
	m_galaxyVolumeVerts->Add(vector3f( 1.0f,  1.0f, 0.0f));
	m_galaxyVolumeVerts->Add(vector3f(-1.0f,  1.0f, 0.0f));

	m_galaxyDiscVerts.reset(new Graphics::VertexArray(
		Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0, 64));
	m_galaxyGlowVerts.reset(new Graphics::VertexArray(
		Graphics::ATTRIB_POSITION | Graphics::ATTRIB_DIFFUSE | Graphics::ATTRIB_UV0, 6000));

	Graphics::RenderStateDesc rsd{};
	rsd.blendMode = Graphics::BLEND_ALPHA;

	Graphics::MaterialDescriptor bbMatDesc;

	auto vfmt = Graphics::VertexFormatDesc::FromAttribSet(m_starVerts->GetAttributeSet());
	m_starMaterial.Reset(m_context.renderer->CreateMaterial("sphereimpostor", bbMatDesc, rsd, vfmt));

	rsd.depthWrite = false;
	rsd.cullMode = CULL_NONE;

	Graphics::MaterialDescriptor starPointDesc;
	starPointDesc.vertexColors = true;
	m_farStarsMat.Reset(m_context.renderer->CreateMaterial("unlit", starPointDesc, rsd, m_farstarsPoints.GetVertexFormat()));

	Graphics::RenderStateDesc macroCloudRsd{};
	macroCloudRsd.blendMode = Graphics::BLEND_ALPHA;
	macroCloudRsd.depthWrite = false;
	macroCloudRsd.depthTest = true;
	macroCloudRsd.primitiveType = Graphics::POINTS;
	Graphics::MaterialDescriptor macroCloudDesc;
	m_macroStarCloudMat.Reset(m_context.renderer->CreateMaterial(
		"starfield", macroCloudDesc, macroCloudRsd, Graphics::Drawables::PointSprites().GetVertexFormat()));
	Graphics::Texture *starPointTex = Graphics::TextureBuilder::Billboard("textures/star_point.png").GetOrCreateTexture(m_context.renderer, "billboard");
	m_macroStarCloudMat->SetTexture("texture0"_hash, starPointTex);
	m_macroStarCloudMat->emissive = Color::WHITE;
	m_macroStarCloudMat->SetPushConstant("starBoost"_hash, vector3f(1.0f, 1.0f, 0.0f), 0.0f);

	Graphics::RenderStateDesc volRsd{};
	volRsd.blendMode = Graphics::BLEND_ALPHA;
	volRsd.depthWrite = false;
	volRsd.depthTest = false;
	volRsd.cullMode = CULL_NONE;
	Graphics::MaterialDescriptor volMatDesc;
	auto volVfmt = Graphics::VertexFormatDesc::FromAttribSet(m_galaxyVolumeVerts->GetAttributeSet());
	m_galaxyVolumeMat.Reset(m_context.renderer->CreateMaterial("galaxy_volume", volMatDesc, volRsd, volVfmt));

	Graphics::RenderStateDesc discRsd{};
	discRsd.blendMode = Graphics::BLEND_ALPHA;
	discRsd.depthWrite = false;
	discRsd.depthTest = true;
	discRsd.cullMode = CULL_NONE;
	Graphics::MaterialDescriptor discMatDesc;
	discMatDesc.textures = 1;
	discMatDesc.vertexColors = true;
	auto discVfmt = Graphics::VertexFormatDesc::FromAttribSet(m_galaxyDiscVerts->GetAttributeSet());
	m_galaxyDiscMat.Reset(m_context.renderer->CreateMaterial("unlit", discMatDesc, discRsd, discVfmt));
	Graphics::TextureBuilder tb("galaxy_4k.png", Graphics::LINEAR_CLAMP, true, false, false, false, true);
	Graphics::Texture *galTex = tb.GetOrCreateTexture(m_context.renderer, "galaxy_4k");
	m_galaxyDiscMat->SetTexture("texture0"_hash, galTex);

	Graphics::RenderStateDesc glowRsd = discRsd;
	glowRsd.blendMode = Graphics::BLEND_ALPHA_ONE;
	m_galaxyGlowMat.Reset(m_context.renderer->CreateMaterial("unlit", discMatDesc, glowRsd, discVfmt));
	Graphics::Texture *glowTex = Graphics::TextureBuilder::Billboard("textures/halo.dds").GetOrCreateTexture(m_context.renderer, "billboard");
	m_galaxyGlowMat->SetTexture("texture0"_hash, glowTex);

	rsd.primitiveType = Graphics::LINE_SINGLE;

	Graphics::MaterialDescriptor lineDesc;
	m_lineMat.Reset(m_context.renderer->CreateMaterial("vtxColor", lineDesc, rsd, m_lines.GetVertexFormat()));

	m_drawList.reset(new ImDrawList(ImGui::GetDrawListSharedData()));
}

SectorMap::~SectorMap()
{
	ReleaseMouseCapture();
}

void SectorMap::ReleaseMouseCapture()
{
	const bool wasCapturing = m_rotateWithMouseButton || m_panWithMouseButton || m_rotateView || m_zoomView;
	m_rotateWithMouseButton = false;
	m_panWithMouseButton = false;
	m_rotateView = false;
	m_zoomView = false;
	m_touchRotateActive = false;
	m_touchPinchPanActive = false;
	m_touchHadMultiTouch = false;
	m_touchSuppressClick = false;
	m_touchPendingTap = false;
	m_touchRotateId = -1;
	if (wasCapturing && m_context.input)
		m_context.input->SetCapturingMouse(false);
}

void SectorMap::SaveToJson(Json &jsonObj)
{
	Json sectorMapObj{};

	sectorMapObj["pos_x"] = m_pos.x;
	sectorMapObj["pos_y"] = m_pos.y;
	sectorMapObj["pos_z"] = m_pos.z;
	sectorMapObj["rot_x"] = m_rotX;
	sectorMapObj["rot_z"] = m_rotZ;
	sectorMapObj["zoom"] = m_zoom;
	sectorMapObj["sphere_scale"] = m_visibleSphereScale;

	sectorMapObj["detail_box_visible"] = m_detailBoxVisible;

	jsonObj["sector_map"] = sectorMapObj; // Add sector view object to supplied object.
}

matrix4x4f SectorMap::PointOfView() {
	matrix4x4f result = matrix4x4f::Identity;
	// units are lightyears, my friend
	result.Translate(0.f, 0.f, -10.f - 10.f * m_zoom); // not zoomClamped, let us zoom out a bit beyond what we're drawing
	result.Rotate(DEG2RAD(m_rotX), 1.f, 0.f, 0.f);
	result.Rotate(DEG2RAD(m_rotZ), 0.f, 0.f, 1.f);
	return result;
}

void SectorMap::Draw3D()
{
	PROFILE_SCOPED()

	auto &renderer = m_context.renderer;
	if (!m_renderTarget) {
		m_size.x = float(renderer->GetWindowWidth());
		m_size.y = float(renderer->GetWindowHeight());
	}
	m_secLineVerts->Clear();
	m_labels.array.clear();

	float aspect = m_size.x / m_size.y;

	const float camDist = 10.f + 10.f * m_zoom;
	if (m_zoom <= FAR_THRESHOLD) {
		renderer->SetPerspectiveProjection(40.f, aspect, 1.f, 300.f);
	} else {
		const float nearClip = std::max(1.f, camDist * 0.005f);
		const float farClip = std::max(600.f, camDist * 4.5f + 150000.f);
		renderer->SetPerspectiveProjection(40.f, aspect, nearClip, farClip);
	}

	renderer->ClearScreen();

	Graphics::Renderer::MatrixTicket ticket(renderer);

	matrix4x4f modelview = PointOfView();

	// Render true 3D volumetric galaxy (or 2D classic fallback) behind all sector/regional stars
	matrix4x4f macroModelview = modelview;
	macroModelview.Translate(-m_pos * Sector::SIZE);
	if (m_macroAlpha > 0.01f) {
		DrawMacroGalaxyBackground(macroModelview);
	}

	// sector drawing expects only the fractional part of the position,
	// and handles sector offset internally
	matrix4x4f sectorTrans = modelview;
	sectorTrans.Translate(-FFRAC(m_pos.x) * Sector::SIZE, -FFRAC(m_pos.y) * Sector::SIZE, -FFRAC(m_pos.z) * Sector::SIZE);
	renderer->SetTransform(sectorTrans);

	if (m_macroAlpha < 0.99f) {
		if (m_zoomClamped <= FAR_THRESHOLD)
			DrawNearSectors(sectorTrans);
		else
			DrawFarSectors(sectorTrans);
	}

	modelview.Translate(-m_pos * Sector::SIZE);

	if (m_voronoiAlpha > 0.01f || m_macroAlpha > 0.01f || m_regionalAlpha > 0.01f) {
		DrawMacroGalaxy(modelview);
	}

	DrawOverlays3D(modelview);

	//draw custom line verts in one go
	renderer->SetTransform(modelview);
	if (!m_customLineVerts->IsEmpty() && m_macroAlpha < 0.95f) {
		if(m_updateCustomLines) {
			m_customlines.SetData(m_customLineVerts->GetNumVerts(), &m_customLineVerts->position[0], &m_customLineVerts->diffuse[0]);
			m_updateCustomLines = false;
		}
		m_customlines.Draw(renderer, m_lineMat.Get());
	}

	renderer->SetTransform(matrix4x4f::Identity);

	//draw star billboards in one go
	renderer->SetAmbientColor(Color(30, 30, 30));
	if (!m_starVerts->IsEmpty()) {
		renderer->DrawBuffer(m_starVerts.get(), m_starMaterial.Get());
		m_starVerts->Clear();
	}

	//draw sector legs in one go
	if (!m_lineVerts->IsEmpty() && m_macroAlpha < 0.95f) {
		m_lines.SetData(m_lineVerts->GetNumVerts(), &m_lineVerts->position[0], &m_lineVerts->diffuse[0]);
		m_lines.Draw(renderer, m_lineMat.Get());
	}

	if (!m_secLineVerts->IsEmpty() && m_macroAlpha < 0.95f) {
		m_sectorlines.SetData(m_secLineVerts->GetNumVerts(), &m_secLineVerts->position[0], &m_secLineVerts->diffuse[0]);
		m_sectorlines.Draw(renderer, m_lineMat.Get());
	}

	if (!m_sphereParams.empty() && m_macroAlpha < 0.85f) {
		for (const auto& s : m_sphereParams) {
			m_context.renderer->SetTransform(s.trans);
			m_fresnelMat->diffuse = s.color;
			m_fresnelMat->diffuse.a = Uint8(float(s.color.a) * (1.0f - m_macroAlpha));
			m_sphere->Draw(m_context.renderer, m_fresnelMat.Get());
		}
	}
}

void SectorMap::DrawLabels(bool interactive, const ImVec2 &imagePos)
{
	if (!m_hideLabels) DrawLabelsInternal(interactive, imagePos);
}

void SectorMap::SetSize(vector2d size)
{
	ImVec2 new_size(size.x, size.y);
	if (new_size.x == m_size.x && new_size.y == m_size.y) return;

	m_size = new_size;
	m_needsResize = true;
}

void SectorMap::CreateRenderTarget()
{
	if (m_renderTarget)
		m_renderTarget.reset();

	Graphics::RenderTargetDesc rtDesc{
		uint16_t(m_size.x), uint16_t(m_size.y),
		Graphics::TextureFormat::TEXTURE_RGB_888,
		Graphics::TextureFormat::TEXTURE_DEPTH, true
	};

	m_renderTarget.reset(m_context.renderer->CreateRenderTarget(rtDesc));
	if (!m_renderTarget) Error("Error creating render target for model viewer.");

	m_needsResize = false;
}

// render to image and insert
void SectorMap::DrawEmbed()
{
	PROFILE_SCOPED()

	if (m_needsResize) CreateRenderTarget();
	if (!m_renderTarget) return;

	// Draw the image and stretch it over the available region.
	// ImGui inverts the vertical axis to get top-left coordinates, so we need to invert our UVs to match.
	ImVec2 imagePos = ImGui::GetCursorScreenPos();
	ImGui::Image(reinterpret_cast<ImTextureID>(m_renderTarget->GetColorTexture()), m_size, ImVec2(0, 1), ImVec2(1, 0));

	auto *r = m_context.renderer;
	const auto &desc = m_renderTarget.get()->GetDesc();

	{
		// state ticket resets all draw state at the end of the scope
		Graphics::Renderer::StateTicket ticket(r);

		r->SetRenderTarget(m_renderTarget.get());
		r->SetViewport({ 0, 0, desc.width, desc.height });

		Draw3D();
		DrawLabels(ImGui::IsItemHovered(), imagePos);
	}

	if (ImGui::IsItemHovered()) {
		ImGui::SetNextFrameWantCaptureMouse(false);
	}
}

// function is used to pass label parameters from lua
void SectorMap::SetLabelParams(std::string fontName, int fontSize, float gap, Color highlight, Color shade)
{
	m_labels.fontName = fontName;
	m_labels.fontSize = fontSize;
	m_labels.gap = gap;
	m_labels.highlightColor = IM_COL32(highlight.r, highlight.g, highlight.b, highlight.a);
	m_labels.shadeColor = IM_COL32(shade.r, shade.g, shade.b, shade.a);
}

// function should run inside imgui context
void SectorMap::DrawLabelsInternal(bool interactive, const ImVec2 &imagePos)
{
	// sort the labels to draw them starting from the farthest
	std::sort(m_labels.array.begin(), m_labels.array.end(), [](const std::unique_ptr<Label> &a, const std::unique_ptr<Label> &b) {
		return a->Depth() > b->Depth();
	});

	const size_t NOT_FOUND = m_labels.array.size();
	// the index of the label the cursor is hovering over
	size_t hovered_i = NOT_FOUND;
	m_hoveredOverlayDotIdx = -1;

	m_drawList->_ResetForNewFrame();
	StarLabel::InitFonts(m_labels, *m_drawList);
	FactionLabel::InitFonts(m_labels, *m_drawList);
	m_drawList->PushClipRect({ 0.f, 0.f }, m_size);
	m_drawList->PushTexture(ImGui::GetFont()->OwnerAtlas->TexRef);

	// iterate over the labels starting with the closest one until we find the one over which the cursor is hanging
	bool consumedOverlayClick = false;
	const bool touchBlocksMouseClick = m_touchPendingTap || m_touchRotateActive || m_touchPinchPanActive || m_touchHadMultiTouch ||
		(m_touchHasReleased && (SDL_GetTicks() - m_touchLastReleaseTicks) < 120);
	if (interactive && m_touchPendingTap) {
		m_touchPendingTap = false;
		const ImVec2 tapPos(m_touchPendingTapPos.x - imagePos.x, m_touchPendingTapPos.y - imagePos.y);
		const float touchPad = std::max(22.0f, std::min(m_size.x, m_size.y) * 0.025f);
		size_t tapped_i = NOT_FOUND;
		// Pass 1: exact hit (closest depth first)
		for (int i = int(m_labels.array.size()) - 1; i >= 0; --i) {
			if (m_labels.array[i]->Hovered(tapPos)) {
				tapped_i = size_t(i);
				break;
			}
		}
		// Pass 2: finger-radius fallback
		if (tapped_i == NOT_FOUND) {
			float bestDistSq = FLT_MAX;
			for (int i = int(m_labels.array.size()) - 1; i >= 0; --i) {
				const float dSq = m_labels.array[i]->TouchHitDistSq(tapPos, touchPad);
				if (dSq < bestDistSq) {
					bestDistSq = dSq;
					tapped_i = size_t(i);
				}
			}
		}
		if (tapped_i != NOT_FOUND) {
			m_labels.array[tapped_i]->OnTap();
		} else if (!m_overlayDots.empty()) {
			float bestDotDistSq = FLT_MAX;
			int tappedDotIdx = -1;
			for (size_t i = 0; i < m_overlayDots.size(); ++i) {
				const MapOverlayDot &dot = m_overlayDots[i];
				if (!dot.screenVisible) continue;
				const float hitR = std::max(touchPad, dot.radius + 8.0f);
				const float dx = tapPos.x - dot.screenX;
				const float dy = tapPos.y - dot.screenY;
				const float dSq = dx * dx + dy * dy;
				if (dSq <= hitR * hitR && dSq < bestDotDistSq) {
					bestDotDistSq = dSq;
					tappedDotIdx = int(i);
				}
			}
			if (tappedDotIdx >= 0 && m_overlayDots[size_t(tappedDotIdx)].systemPath.HasValidSystem()) {
				OnTapLabel(m_overlayDots[size_t(tappedDotIdx)].systemPath);
				consumedOverlayClick = true;
			}
		}
		if (tapped_i == NOT_FOUND && !consumedOverlayClick && m_voronoiAlpha > 0.1f) {
			HandleMacroClick(tapPos, true);
		}
	} else if (interactive && !touchBlocksMouseClick) {
		ImVec2 mpos = ImGui::GetMousePos();
		mpos.x -= imagePos.x;
		mpos.y -= imagePos.y;
		for (int i = m_labels.array.size() - 1; i >= 0; --i) {
			Label &label = *m_labels.array[i];
			if (hovered_i == NOT_FOUND && !m_rotateWithMouseButton && !m_panWithMouseButton && label.Hovered(mpos)) {
				hovered_i = i;
				if (m_context.input->IsMouseButtonReleased(SDL_BUTTON_LEFT)) {
					label.OnClick();
				}
				break;
			}
		}

		// Overlay dot hover picking (works across near, far, and macro zooms)
		if (!m_rotateWithMouseButton && !m_panWithMouseButton && !m_overlayDots.empty()) {
			float bestDistSq = 1e9f;
			for (size_t i = 0; i < m_overlayDots.size(); ++i) {
				const MapOverlayDot &dot = m_overlayDots[i];
				if (!dot.screenVisible) continue;
				const float hitR = std::max(11.0f, dot.radius + 5.0f);
				const float dx = mpos.x - dot.screenX;
				const float dy = mpos.y - dot.screenY;
				const float distSq = dx * dx + dy * dy;
				if (distSq <= hitR * hitR && distSq < bestDistSq) {
					bestDistSq = distSq;
					m_hoveredOverlayDotIdx = int(i);
				}
			}
			if (hovered_i == NOT_FOUND && m_hoveredOverlayDotIdx >= 0 && m_context.input->IsMouseButtonReleased(SDL_BUTTON_LEFT)) {
				const MapOverlayDot &dot = m_overlayDots[size_t(m_hoveredOverlayDotIdx)];
				if (dot.systemPath.HasValidSystem()) {
					OnClickLabel(dot.systemPath);
					consumedOverlayClick = true;
				}
			}
		}

		if (!consumedOverlayClick && hovered_i == NOT_FOUND && !m_rotateWithMouseButton && !m_panWithMouseButton && m_voronoiAlpha > 0.1f && m_context.input->IsMouseButtonReleased(SDL_BUTTON_LEFT)) {
			HandleMacroClick(mpos, false);
		}
	} else {
		m_touchPendingTap = false;
	}

	// Render wide-scale overlay dots (News Activity Dots, Growth Reticles, Outpost Diamonds, Crisis Beacons)
	if (!m_overlayDots.empty()) {
		bool anyVisibleDot = false;
		for (const auto &dot : m_overlayDots) {
			if (dot.screenVisible) { anyVisibleDot = true; break; }
		}
		if (anyVisibleDot) {
			const float tSec = float(SDL_GetTicks()) * 0.001f;
			m_drawList->AddDrawCmd();
			m_drawList->CmdBuffer.back().PrimDepth = 0.92f;
			for (size_t i = 0; i < m_overlayDots.size(); ++i) {
				const MapOverlayDot &dot = m_overlayDots[i];
				if (!dot.screenVisible) continue;
				const ImVec2 center(dot.screenX, dot.screenY);
				const bool isHov = (int(i) == m_hoveredOverlayDotIdx);
				const float r = dot.radius * (isHov ? 1.25f : 1.0f);
				const ImU32 coreCol = IM_COL32(dot.color.r, dot.color.g, dot.color.b, dot.color.a);

				if (dot.pulse || isHov) {
					const float pPhase = 0.5f + 0.5f * std::sin(tSec * 4.5f + float(i) * 0.7f);
					const float haloR = r + 3.0f + pPhase * 4.5f;
					const Uint8 haloA = Uint8((isHov ? 200.0f : 120.0f) * (1.0f - 0.5f * pPhase));
					m_drawList->AddCircle(center, haloR, IM_COL32(dot.color.r, dot.color.g, dot.color.b, haloA), 20, 1.5f);
				}

				if (dot.shape == OverlayDotShape::DIAMOND) {
					const float d = r + 1.0f;
					ImVec2 pts[4] = {
						ImVec2(center.x, center.y - d),
						ImVec2(center.x + d, center.y),
						ImVec2(center.x, center.y + d),
						ImVec2(center.x - d, center.y),
					};
					m_drawList->AddConvexPolyFilled(pts, 4, coreCol);
					m_drawList->AddPolyline(pts, 4, IM_COL32(8, 12, 20, 220), ImDrawFlags_Closed, 1.4f);
				} else if (dot.shape == OverlayDotShape::RING) {
					m_drawList->AddCircle(center, r + 1.5f, coreCol, 20, 2.0f);
					const float tick = std::max(2.5f, r * 0.45f);
					m_drawList->AddLine(ImVec2(center.x - r - tick, center.y), ImVec2(center.x - r + 1.0f, center.y), coreCol, 1.4f);
					m_drawList->AddLine(ImVec2(center.x + r - 1.0f, center.y), ImVec2(center.x + r + tick, center.y), coreCol, 1.4f);
					m_drawList->AddLine(ImVec2(center.x, center.y - r - tick), ImVec2(center.x, center.y - r + 1.0f), coreCol, 1.4f);
					m_drawList->AddLine(ImVec2(center.x, center.y + r - 1.0f), ImVec2(center.x, center.y + r + tick), coreCol, 1.4f);
				} else {
					m_drawList->AddCircleFilled(center, r + 1.5f, IM_COL32(8, 12, 20, 210), 16);
					m_drawList->AddCircleFilled(center, r, coreCol, 16);
					m_drawList->AddCircleFilled(center, std::max(1.5f, r * 0.35f), IM_COL32(255, 255, 255, 210), 10);
				}

				if (isHov) {
					m_drawList->AddCircle(center, r + 3.5f, IM_COL32(255, 255, 255, 235), 20, 1.8f);
				}
			}
		}
	}

	// draw labels
	for (size_t i = 0; i < m_labels.array.size(); ++i) {
		if (i == hovered_i) continue;
		Label &label = *m_labels.array[i];
		m_drawList->AddDrawCmd();
		m_drawList->CmdBuffer.back().PrimDepth = std::min(0.999f, -label.Depth() * 1.01f);
		label.Draw(*m_drawList);
	}

	// draw the label over which the cursor is hovering the most recent
	if (hovered_i != NOT_FOUND) {
		Label &hovered = *m_labels.array[hovered_i];
		m_drawList->AddDrawCmd();
		// seems with this depth, the label will be drawn on top of all objects
		m_drawList->CmdBuffer.back().PrimDepth = 1.0f;
		hovered.Draw(*m_drawList, true);
	}

	ImDrawData drawData{};
	ImDrawList *dl = m_drawList.get();

	drawData.Valid = true;
	drawData.CmdLists.push_back(dl);
	drawData.CmdListsCount = 1;
	drawData.TotalVtxCount = dl->VtxBuffer.size();
	drawData.TotalIdxCount = dl->IdxBuffer.size();

	drawData.DisplayPos = ImVec2(0.0f, 0.0f);
	drawData.DisplaySize = ImVec2(m_size.x, m_size.y);
	drawData.FramebufferScale = ImVec2(1.0f, 1.0f);
	// Have to get the TexList here because we're midframe and PlatformIO hasn't been updated yet
    drawData.Textures = &ImGui::GetIO().Fonts->TexList;

	m_context.pigui->GetRenderer()->RenderDrawData(&drawData);
}

void SectorMap::GotoSector(const SystemPath &path)
{
	m_manualMove = false;
	m_posMovingTo = vector3f(path.sectorX, path.sectorY, path.sectorZ);
}

void SectorMap::GotoSystem(const SystemPath &path)
{
	m_manualMove = false;
	if (path.IsInterstellarVoid()) {
		vector3f posLy;
		if (StarSystem::ResolveSystemGalacticPosLy(m_context.galaxy, path, posLy))
			m_posMovingTo = posLy * (1.0f / Sector::SIZE);
		return;
	}
	RefCountedPtr<Sector> ps = GetCached(path);
	const vector3f &p = ps->m_systems[path.systemIndex].GetPosition();
	m_posMovingTo.x = path.sectorX + p.x / Sector::SIZE;
	m_posMovingTo.y = path.sectorY + p.y / Sector::SIZE;
	m_posMovingTo.z = path.sectorZ + p.z / Sector::SIZE;
}

bool SectorMap::IsCenteredOn(const SystemPath &path)
{
	vector3f targetPos;
	if (path.IsInterstellarVoid()) {
		if (!StarSystem::ResolveSystemGalacticPosLy(m_context.galaxy, path, targetPos))
			return false;
		targetPos = targetPos * (1.0f / Sector::SIZE);
	} else {
		RefCountedPtr<Sector> ps = GetCached(path);
		const vector3f &p = ps->m_systems[path.systemIndex].GetPosition();
		targetPos = vector3f(path.sectorX + p.x / Sector::SIZE, path.sectorY + p.y / Sector::SIZE, path.sectorZ + p.z / Sector::SIZE);
	}
	vector3f diff = vector3f(
		fabs(m_pos.x - targetPos.x),
		fabs(m_pos.y - targetPos.y),
		fabs(m_pos.z - targetPos.z));
	return ((diff.x < 0.005f && diff.y < 0.005f && diff.z < 0.005f));
}

void SectorMap::OnClickLabel(const SystemPath &path)
{
	// redirect to the real host
	m_context.callbacks->OnClickLabel(path);
}

void SectorMap::OnTapLabel(const SystemPath &path)
{
	// redirect to the real host
	m_context.callbacks->OnTapLabel(path);
}

vector3d SectorMap::ProjectToMapScreen(const vector3d &in) const
{
	const vector3d vVP = Graphics::ProjectToScreen(
		matrix4x4d(m_context.renderer->GetTransform()) * in,
		matrix4x4d(m_context.renderer->GetProjection()));
	return vector3d(
		vVP.x * double(m_size.x),
		vVP.y * double(m_size.y),
		vVP.z);
}

void SectorMap::PutSystemLabel(const Sector::System &sys, bool shadow)
{
	PROFILE_SCOPED()

	// place the label
	//vector3d systemPos = vector3d((*sys).GetFullPosition() - origin);
	vector3d screenPos = ProjectToMapScreen(vector3d(0.0));
	// reject back-projected labels (negative Z in clipspace is in front of the view plane)
	if (screenPos.z < 0.0f && (sys.GetPopulation() > 0 || m_drawUninhabitedLabels)) {
		vector3d screenStarEdge = ProjectToMapScreen(vector3d(0.25, 0.0, 0.0));
		float screenStarRadius = screenStarEdge.x - screenPos.x;
		// work out the colour
		Color labelColor = sys.GetFaction()->AdjustedColour(sys.GetPopulation(), shadow);
		// get a system path to pass to the event handler when the label is clicked
		SystemPath sysPath = sys.GetPath();
		// label text
		std::string text = sys.GetName();
		const float x = screenPos.x;
		const float y = m_size.y - screenPos.y;
		const float z = screenPos.z;
		m_labels.array.emplace_back(std::make_unique<StarLabel>(m_labels, vector3f(x, y, z), labelColor, text, screenStarRadius, sysPath));
	}
}

void SectorMap::PutFactionLabels(const vector3f &origin)
{
	PROFILE_SCOPED()
	for (auto it = m_visibleFactions.begin(); it != m_visibleFactions.end(); ++it) {
		const Faction *f = *it;
		if (!f || !f->IsValid() || f->IsEliminated() || !f->hasHomeworld) continue;
		if (m_hiddenFactions.find(f) == m_hiddenFactions.end()) {
			RefCountedPtr<Sector> homeSec = GetCached(f->homeworld);
			if (!homeSec || f->homeworld.systemIndex >= homeSec->m_systems.size()) continue;
			Sector::System sys = homeSec->m_systems[f->homeworld.systemIndex];
			const float maxCap = 7.5f + (25.0f - 7.5f) * m_visibleSphereScale;
			const float effectiveZoom = std::min(m_zoomClamped, maxCap);
			if ((m_pos * Sector::SIZE - sys.GetFullPosition()).Length() > (effectiveZoom / FAR_THRESHOLD) * OUTER_RADIUS) continue;

			vector3d pos = ProjectToMapScreen(vector3d(sys.GetFullPosition() - origin));
			if (pos.z < 0.0f) { // reject back-projected stars
				pos.y = m_size.y - pos.y;

				std::string factionHome = sys.GetName();
				std::string factionName = f->name;
				Color labelColor = f->colour;

				m_labels.array.emplace_back(std::make_unique<FactionLabel>(m_labels, vector3f(pos), labelColor, factionHome, factionName, 15.f, sys.GetPath()));
			}
		}
	}
}

void SectorMap::AddSphere(const matrix4x4f &trans, const Color &color)
{
	m_sphereParams.push_back({ trans, color });
}

void SectorMap::AddStarBillboard(const matrix4x4f &trans, const vector3f &pos, const Color &col, float size)
{
	const matrix3x3f rot = trans.GetOrient().Transpose();

	const vector3f offset = trans * pos;

	const vector3f rotv1 = rot * vector3f(size / 2.f, -size / 2.f, 0.0f);
	const vector3f rotv2 = rot * vector3f(size / 2.f, size / 2.f, 0.0f);

	Graphics::VertexArray &va = *m_starVerts;
	va.Add(offset - rotv1, col, vector2f(0.f, 0.f)); //top left
	va.Add(offset - rotv2, col, vector2f(0.f, 1.f)); //bottom left
	va.Add(offset + rotv2, col, vector2f(1.f, 0.f)); //top right

	va.Add(offset + rotv2, col, vector2f(1.f, 0.f)); //top right
	va.Add(offset - rotv2, col, vector2f(0.f, 1.f)); //bottom left
	va.Add(offset + rotv1, col, vector2f(1.f, 1.f)); //bottom right
}

void SectorMap::AddLineVert(const vector3f &v, const Color &c)
{
	m_customLineVerts->Add(v, c);
}

void SectorMap::ClearLineVerts()
{
	m_customLineVerts->Clear();
	m_updateCustomLines = true;
}

void SectorMap::DrawNearSectors(const matrix4x4f &modelview)
{
	PROFILE_SCOPED()
	m_visibleFactions.clear();

	for (int sx = -DRAW_RAD; sx <= DRAW_RAD; sx++) {
		for (int sy = -DRAW_RAD; sy <= DRAW_RAD; sy++) {
			for (int sz = -DRAW_RAD; sz <= DRAW_RAD; sz++) {
				DrawNearSector(int(floorf(m_pos.x)) + sx, int(floorf(m_pos.y)) + sy, int(floorf(m_pos.z)) + sz,
					modelview * matrix4x4f::Translation(Sector::SIZE * sx, Sector::SIZE * sy, Sector::SIZE * sz));
			}
		}
	}
}

void SectorMap::DrawNearSector(const int sx, const int sy, const int sz, const matrix4x4f &trans)
{
	PROFILE_SCOPED()
	m_context.renderer->SetTransform(trans);
	RefCountedPtr<Sector> ps = GetCached(SystemPath(sx, sy, sz));

	const int cz = int(floor(m_pos.z + 0.5f));

	if (cz == sz) {
		static const Color darkgreen(0, 51, 0, 255);
		const vector3f vts[] = {
			trans * vector3f(0.f, 0.f, 0.f),
			trans * vector3f(0.f, Sector::SIZE, 0.f),
			trans * vector3f(Sector::SIZE, Sector::SIZE, 0.f),
			trans * vector3f(Sector::SIZE, 0.f, 0.f)
		};

		// reserve some more space
		const size_t newNum = m_secLineVerts->GetNumVerts() + 8;
		m_secLineVerts->position.reserve(newNum);
		m_secLineVerts->diffuse.reserve(newNum);

		m_secLineVerts->Add(vts[0], darkgreen); // line segment 1
		m_secLineVerts->Add(vts[1], darkgreen);
		m_secLineVerts->Add(vts[1], darkgreen); // line segment 2
		m_secLineVerts->Add(vts[2], darkgreen);
		m_secLineVerts->Add(vts[2], darkgreen); // line segment 3
		m_secLineVerts->Add(vts[3], darkgreen);
		m_secLineVerts->Add(vts[3], darkgreen); // line segment 4
		m_secLineVerts->Add(vts[0], darkgreen);
	}

	const size_t numLineVerts = ps->m_systems.size() * 8;
	m_lineVerts->position.reserve(numLineVerts);
	m_lineVerts->diffuse.reserve(numLineVerts);

	Uint32 sysIdx = 0;
	for (std::vector<Sector::System>::iterator i = ps->m_systems.begin(); i != ps->m_systems.end(); ++i, ++sysIdx) {
		// calculate where the system is in relation the centre of the view...
		const vector3f sysAbsPos = Sector::SIZE * vector3f(float(sx), float(sy), float(sz)) + i->GetPosition();
		const vector3f toCentreOfView = m_pos * Sector::SIZE - sysAbsPos;

		// ...and skip the system if it doesn't fall within the sphere we're viewing.
		if (toCentreOfView.Length() > OUTER_RADIUS) continue;

		auto showMode = m_context.callbacks->GetDisplayMode(i->GetPath());

		bool can_skip = !(showMode & m_context.ALWAYS);

		// if the system belongs to a faction we've chosen to temporarily hide
		// then skip it if we can
		m_visibleFactions.insert(i->GetFaction());
		if (can_skip && m_hiddenFactions.find(i->GetFaction()) != m_hiddenFactions.end()) continue;

		// don't worry about looking for inhabited systems if they're
		// unexplored (same calculation as in StarSystem.cpp) or we've
		// already retrieved their population.
		const int64_t distSqSec = int64_t(sx) * sx + int64_t(sy) * sy + int64_t(sz) * sz;
		if (i->GetPopulation() < 0 && distSqSec <= 90 * 90) {

			// only do this once we've pretty much stopped moving.
			vector3f diff = vector3f(
				fabs(m_posMovingTo.x - m_pos.x),
				fabs(m_posMovingTo.y - m_pos.y),
				fabs(m_posMovingTo.z - m_pos.z));

			// Ideally, since this takes so f'ing long, it wants to be done as a threaded job but haven't written that yet.
			if (!m_panWithMouseButton && !m_touchPinchPanActive && (diff.x < 0.001f && diff.y < 0.001f && diff.z < 0.001f)) {
				SystemPath current = SystemPath(sx, sy, sz, sysIdx);
				RefCountedPtr<StarSystem> pSS = m_context.galaxy->GetStarSystem(current);
				i->SetPopulation(pSS->GetTotalPop());
			}
		}

		matrix4x4f systrans = trans * matrix4x4f::Translation(i->GetPosition().x, i->GetPosition().y, i->GetPosition().z);
		m_context.renderer->SetTransform(systrans);

		if (m_drawUnchartedOverlay) {
			// Only draw diamond markers on charted systems (green for discovered by player, cyan for pre-charted)
			// Unexplored/uncharted systems do not get diamond markers
			if (i->IsExplored()) {
				Color markerCol = (i->GetExplored() == StarSystem::eEXPLORED_BY_PLAYER)
					? Color(75, 255, 145, 210) // Emerald: Discovered by player
					: Color(55, 215, 255, 175); // Cyan: Pre-charted

				const float d = 0.28f;
				const vector3f px = systrans * vector3f(d, 0.f, 0.f);
				const vector3f nx = systrans * vector3f(-d, 0.f, 0.f);
				const vector3f py = systrans * vector3f(0.f, d, 0.f);
				const vector3f ny = systrans * vector3f(0.f, -d, 0.f);
				const vector3f pz = systrans * vector3f(0.f, 0.f, d);
				const vector3f nz = systrans * vector3f(0.f, 0.f, -d);
				// Equatorial diamond
				m_lineVerts->Add(px, markerCol); m_lineVerts->Add(py, markerCol);
				m_lineVerts->Add(py, markerCol); m_lineVerts->Add(nx, markerCol);
				m_lineVerts->Add(nx, markerCol); m_lineVerts->Add(ny, markerCol);
				m_lineVerts->Add(ny, markerCol); m_lineVerts->Add(px, markerCol);
				// Vertical struts
				m_lineVerts->Add(pz, markerCol); m_lineVerts->Add(px, markerCol);
				m_lineVerts->Add(pz, markerCol); m_lineVerts->Add(nx, markerCol);
				m_lineVerts->Add(nz, markerCol); m_lineVerts->Add(py, markerCol);
				m_lineVerts->Add(nz, markerCol); m_lineVerts->Add(ny, markerCol);
			}
		}

		if (m_drawConflictOverlay) {
			auto it = m_conflictSystems.find(i->GetName());
			if (it != m_conflictSystems.end()) {
				Color markerCol;
				switch (it->second) {
				case 1: // Frontline Combat / Blockade
					markerCol = Color(255, 45, 45, 240); // Bright Red
					break;
				case 2: // Humanitarian / Outbreak / Famine
					markerCol = Color(45, 215, 255, 240); // Bright Cyan
					break;
				case 3: // Market Embargo / Deficit
					markerCol = Color(255, 185, 30, 240); // Amber
					break;
				case 4: // Political Unrest / Summit
				default:
					markerCol = Color(210, 80, 255, 240); // Purple
					break;
				}

				// Larger octahedron (0.42f) so it nests cleanly around charted diamond (0.28f)
				const float d = 0.42f;
				const vector3f px = systrans * vector3f(d, 0.f, 0.f);
				const vector3f nx = systrans * vector3f(-d, 0.f, 0.f);
				const vector3f py = systrans * vector3f(0.f, d, 0.f);
				const vector3f ny = systrans * vector3f(0.f, -d, 0.f);
				const vector3f pz = systrans * vector3f(0.f, 0.f, d);
				const vector3f nz = systrans * vector3f(0.f, 0.f, -d);

				// Equatorial diamond
				m_lineVerts->Add(px, markerCol); m_lineVerts->Add(py, markerCol);
				m_lineVerts->Add(py, markerCol); m_lineVerts->Add(nx, markerCol);
				m_lineVerts->Add(nx, markerCol); m_lineVerts->Add(ny, markerCol);
				m_lineVerts->Add(ny, markerCol); m_lineVerts->Add(px, markerCol);
				// Top pyramid struts (all 4 sides)
				m_lineVerts->Add(pz, markerCol); m_lineVerts->Add(px, markerCol);
				m_lineVerts->Add(pz, markerCol); m_lineVerts->Add(nx, markerCol);
				m_lineVerts->Add(pz, markerCol); m_lineVerts->Add(py, markerCol);
				m_lineVerts->Add(pz, markerCol); m_lineVerts->Add(ny, markerCol);
				// Bottom pyramid struts (all 4 sides)
				m_lineVerts->Add(nz, markerCol); m_lineVerts->Add(px, markerCol);
				m_lineVerts->Add(nz, markerCol); m_lineVerts->Add(nx, markerCol);
				m_lineVerts->Add(nz, markerCol); m_lineVerts->Add(py, markerCol);
				m_lineVerts->Add(nz, markerCol); m_lineVerts->Add(ny, markerCol);

				// Outer hazard bracket ring around octahedron
				const float rd = 0.54f;
				const vector3f r_px = systrans * vector3f(rd, 0.f, 0.f);
				const vector3f r_nx = systrans * vector3f(-rd, 0.f, 0.f);
				const vector3f r_py = systrans * vector3f(0.f, rd, 0.f);
				const vector3f r_ny = systrans * vector3f(0.f, -rd, 0.f);
				Color ringCol = markerCol;
				ringCol.a = 150;
				m_lineVerts->Add(r_px, ringCol); m_lineVerts->Add(r_py, ringCol);
				m_lineVerts->Add(r_py, ringCol); m_lineVerts->Add(r_nx, ringCol);
				m_lineVerts->Add(r_nx, ringCol); m_lineVerts->Add(r_ny, ringCol);
				m_lineVerts->Add(r_ny, ringCol); m_lineVerts->Add(r_px, ringCol);
			}
		}

		if ((m_drawVerticalLines && (i->GetPopulation() > 0 || m_drawUninhabitedLabels)) || !can_skip) {

			const Color light(128, 128, 128);
			const Color dark(51, 51, 51);

			// draw system "leg"
			float z = -i->GetPosition().z;
			if (sz <= cz)
				z = z + abs(cz - sz) * Sector::SIZE;
			else
				z = z - abs(cz - sz) * Sector::SIZE;
			m_lineVerts->Add(systrans * vector3f(0.f, 0.f, z), light);
			m_lineVerts->Add(systrans * vector3f(0.f, 0.f, z * 0.5f), dark);
			m_lineVerts->Add(systrans * vector3f(0.f, 0.f, z * 0.5f), dark);
			m_lineVerts->Add(systrans * vector3f(0.f, 0.f, 0.f), light);

			//cross at other end
			m_lineVerts->Add(systrans * vector3f(-0.1f, -0.1f, z), light);
			m_lineVerts->Add(systrans * vector3f(0.1f, 0.1f, z), light);
			m_lineVerts->Add(systrans * vector3f(-0.1f, 0.1f, z), light);
			m_lineVerts->Add(systrans * vector3f(0.1f, -0.1f, z), light);
		}

		// draw star blob itself
		systrans.Rotate(DEG2RAD(-m_rotZ), 0, 0, 1);
		systrans.Rotate(DEG2RAD(-m_rotX), 1, 0, 0);

		// fallback to M-class star scaling if the system doesn't have any stars (degenerate case)
		SystemBodyType::BodyType starType = (*i).GetNumStars() > 0 ? (*i).GetStarType(0) : SystemBodyType::TYPE_STAR_M;
		systrans.Scale((StarSystem::starScale[starType]));
		m_context.renderer->SetTransform(systrans);

		const Uint8 *col = StarSystem::starColors[starType];
		AddStarBillboard(systrans, vector3f(0.f), Color(col[0], col[1], col[2], 255), 0.5f);

		// add label
		if (!(showMode & m_context.HIDE_LABEL)) PutSystemLabel(*i, showMode & m_context.SHADOW_LABEL);
	}
}

void SectorMap::DrawFarSectors(const matrix4x4f &modelview)
{
	PROFILE_SCOPED()
	const float maxCap = 7.5f + (25.0f - 7.5f) * m_visibleSphereScale;
	int buildRadius = ceilf((std::min(m_zoomClamped, maxCap) / FAR_THRESHOLD) * DRAW_RAD);
	if (buildRadius <= DRAW_RAD) buildRadius = DRAW_RAD;

	const vector3f secOrigin = vector3f(int(floorf(m_pos.x)), int(floorf(m_pos.y)), int(floorf(m_pos.z)));

	// Rebuild far sector cache whenever the camera moves sectors, zoom level shifts the sector build radius, or factions toggle
	if (m_zoom < 65.0f && (m_toggledFaction || buildRadius != m_radiusFar || !secOrigin.ExactlyEqual(m_secPosFar))) {
		m_farstars.clear();
		m_farstarsColor.clear();
		m_visibleFactions.clear();

		for (int sx = secOrigin.x - buildRadius; sx <= secOrigin.x + buildRadius; sx++) {
			for (int sy = secOrigin.y - buildRadius; sy <= secOrigin.y + buildRadius; sy++) {
				for (int sz = secOrigin.z - buildRadius; sz <= secOrigin.z + buildRadius; sz++) {
					if ((vector3f(sx, sy, sz) - secOrigin).Length() <= buildRadius) {
						BuildFarSector(GetCached(SystemPath(sx, sy, sz)), Sector::SIZE * secOrigin, m_farstars, m_farstarsColor);
					}
				}
			}
		}

		m_secPosFar = secOrigin;
		m_radiusFar = buildRadius;
		m_toggledFaction = false;
	}

	// always draw the stars, slightly altering their size for different resolutions, so they still look okay
	if (m_farstars.size() > 0 && m_macroAlpha < 0.99f) {
		float sizeFactor = 0.25f * (m_context.renderer->GetWindowHeight() / 720.f);
		matrix4x4f farTrans = modelview;
		const vector3f curSecOrigin(int(floorf(m_pos.x)), int(floorf(m_pos.y)), int(floorf(m_pos.z)));
		farTrans.Translate((m_secPosFar - curSecOrigin) * Sector::SIZE);
		if (m_macroAlpha > 0.01f) {
			m_farstarsDrawColor.resize(m_farstarsColor.size());
			const float fade = 1.0f - m_macroAlpha;
			for (size_t i = 0; i < m_farstarsColor.size(); ++i) {
				m_farstarsDrawColor[i] = m_farstarsColor[i];
				m_farstarsDrawColor[i].a = Uint8(float(m_farstarsColor[i].a) * fade);
			}
			m_farstarsPoints.SetData(m_context.renderer, m_farstars.size(), &m_farstars[0], &m_farstarsDrawColor[0], farTrans, sizeFactor);
		} else {
			m_farstarsPoints.SetData(m_context.renderer, m_farstars.size(), &m_farstars[0], &m_farstarsColor[0], farTrans, sizeFactor);
		}
		m_farstarsPoints.Draw(m_context.renderer, m_farStarsMat.Get());
	}

	// also add labels for any faction homeworlds among the systems we've drawn when not in macro mode
	if (m_macroAlpha < 0.35f) {
		PutFactionLabels(Sector::SIZE * secOrigin);
	}
}

void SectorMap::BuildFarSector(RefCountedPtr<Sector> sec, const vector3f &origin, std::vector<vector3f> &points, std::vector<Color> &colors)
{
	PROFILE_SCOPED()
	const float maxCap = 7.5f + (25.0f - 7.5f) * m_visibleSphereScale;
	const float effectiveZoom = std::min(m_zoomClamped, maxCap);
	Color starColor;
	for (std::vector<Sector::System>::iterator i = sec->m_systems.begin(); i != sec->m_systems.end(); ++i) {
		// skip the system if it doesn't fall within the sphere we're viewing.
		if ((m_pos * Sector::SIZE - (*i).GetFullPosition()).Length() > (effectiveZoom / FAR_THRESHOLD) * OUTER_RADIUS) continue;

		if (m_drawConflictOverlay) {
			auto it = m_conflictSystems.find(i->GetName());
			if (it != m_conflictSystems.end()) {
				points.push_back((*i).GetFullPosition() - origin);
				Color cCol;
				switch (it->second) {
				case 1: cCol = Color(255, 45, 45, 255); break; // Red
				case 2: cCol = Color(45, 215, 255, 255); break; // Cyan
				case 3: cCol = Color(255, 185, 30, 255); break; // Amber
				case 4:
				default: cCol = Color(210, 80, 255, 255); break; // Purple
				}
				colors.push_back(cCol);
				continue;
			}
		}

		if (m_drawUnchartedOverlay) {
			points.push_back((*i).GetFullPosition() - origin);
			if (!i->IsExplored()) {
				colors.push_back({ 100, 100, 100, 140 }); // Natural dim gray for unexplored systems
			} else if (i->GetExplored() == StarSystem::eEXPLORED_BY_PLAYER) {
				colors.push_back({ 75, 255, 145, 215 }); // Emerald: Discovered by player
			} else {
				colors.push_back({ 55, 215, 255, 185 }); // Cyan: Pre-charted
			}
			continue;
		}

		if (!i->IsExplored()) {
			points.push_back((*i).GetFullPosition() - origin);
			colors.push_back({ 100, 100, 100, 155 }); // flat gray for unexplored systems
			continue;
		}

		// if the system belongs to a faction we've chosen to hide also skip it, if it's not selectd in some way
		m_visibleFactions.insert(i->GetFaction());
		if (m_hiddenFactions.find(i->GetFaction()) != m_hiddenFactions.end()) continue;

		// otherwise add the system's position (origin must be m_pos's *sector* or we get judder)
		// and faction color to the list to draw
		starColor = i->GetFaction()->colour;
		starColor.a = 120;

		points.push_back((*i).GetFullPosition() - origin);
		colors.push_back(starColor);
	}
}

void SectorMap::Update(float frameTime)
{
	PROFILE_SCOPED()

	auto input = m_context.input;

	matrix4x4f rot = matrix4x4f::Identity;
	rot.RotateX(DEG2RAD(-m_rotX));
	rot.RotateZ(DEG2RAD(-m_rotZ));

	matrix3x3f shiftRot = matrix3x3f::Rotate(DEG2RAD(m_rotZ), { 0, 0, 1 });

	const float moveSpeed = input->GetMoveSpeedShiftModifier();
	float move = moveSpeed * frameTime * std::max(1.0f, m_zoom);
	vector3f shift(0.0f);
	if (m_manualMove && (m_pos - m_posMovingTo).LengthSqr() < 0.001f)
		m_manualMove = false; // used so that when you click on a system and move there, passing systems are not selected
	if (!PiGui::IsGamepadNavEnabled()) {
		if (InputBindings.mapViewMoveLeft->IsActive()) {
			shift.x -= move * InputBindings.mapViewMoveLeft->GetValue();
			m_manualMove = true;
		}
		if (InputBindings.mapViewMoveForward->IsActive()) {
			shift.y += move * InputBindings.mapViewMoveForward->GetValue();
			m_manualMove = true;
		}
		if (InputBindings.mapViewMoveUp->IsActive()) {
			shift.z += move * InputBindings.mapViewMoveUp->GetValue();
			m_manualMove = true;
		}
	}
	m_posMovingTo += shift * shiftRot;

	const float zoomScale = std::max(1.0f, m_zoomMovingTo * 0.35f);
	int wheel = input->GetMouseWheel();
	if (wheel != 0) {
		m_zoomMovingTo -= wheel * ZOOM_SPEED * WHEEL_SENSITIVITY * zoomScale * input->GetMoveSpeedShiftModifier();
	}

	if (!PiGui::IsGamepadNavEnabled() && InputBindings.mapViewZoom->IsActive()) {
		m_zoomMovingTo -= moveSpeed * frameTime * ZOOM_SPEED * 0.25f * zoomScale * InputBindings.mapViewZoom->GetValue();
	}

	m_zoomMovingTo = Clamp(m_zoomMovingTo, 0.1f, FAR_MAX);

	if (!PiGui::IsGamepadNavEnabled()) {
		if (InputBindings.mapViewYaw->IsActive()) m_rotZMovingTo += 0.5f * moveSpeed * InputBindings.mapViewYaw->GetValue();
		if (InputBindings.mapViewPitch->IsActive()) m_rotXMovingTo += 0.5f * moveSpeed * InputBindings.mapViewPitch->GetValue();
	}

	// Capture mouse while middle-dragging (rotate) or right-dragging (view-plane pan)
	const bool mmbDown = input->MouseButtonState(SDL_BUTTON_MIDDLE);
	const bool rmbDown = input->MouseButtonState(SDL_BUTTON_RIGHT);
	const bool captureChanged = (mmbDown != m_rotateWithMouseButton) || (rmbDown != m_panWithMouseButton);
	if (mmbDown != m_rotateWithMouseButton) {
		m_rotateWithMouseButton = mmbDown;
	}
	if (rmbDown != m_panWithMouseButton) {
		m_panWithMouseButton = rmbDown;
		if (m_panWithMouseButton) {
			// Cancel any ongoing fly-to lerp so dragging starts cleanly from the current focal point
			m_posMovingTo = m_pos;
			m_manualMove = false;
		}
	}
	if (captureChanged) {
		input->SetCapturingMouse(m_rotateWithMouseButton || m_panWithMouseButton || m_rotateView || m_zoomView);
	}

	if (m_rotateWithMouseButton || m_rotateView) {
		int motion[2];
		input->GetMouseMotion(motion);
		m_rotXMovingTo += 0.2f * float(motion[1]);
		m_rotZMovingTo += 0.2f * float(motion[0]);
	} else if (m_zoomView) {
		input->SetCapturingMouse(true);
		int motion[2];
		input->GetMouseMotion(motion);
		m_zoomMovingTo += ZOOM_SPEED * 0.002f * zoomScale * motion[1];
	} else if (m_panWithMouseButton) {
		int motion[2];
		input->GetMouseMotion(motion);
		if (motion[0] != 0 || motion[1] != 0) {
			// Extract camera view-plane basis in world (galactic XYZ) space.
			// Top-down view (rotX -> 0): spans XY plane. Side view (rotX = -90): spans horizontal-perp & Z.
			const matrix3x3f camOrient = PointOfView().GetOrient().Transpose();
			const vector3f camRight = camOrient * vector3f(1.0f, 0.0f, 0.0f);
			const vector3f camUp = camOrient * vector3f(0.0f, 1.0f, 0.0f);

			// Scale displacement 1:1 with screen pixels at the observed focal plane (40 deg vertical FOV)
			const float camDist = 10.0f + 10.0f * m_zoom;
			const float tanHalfFov = std::tan(DEG2RAD(20.0f));
			const float viewportH = std::max(1.0f, m_size.y);
			const float lyPerPixel = (2.0f * camDist * tanHalfFov) / viewportH;
			const float panSpeedMod = input->KeyState(SDLK_LSHIFT) ? 10.0f : (input->KeyState(SDLK_LCTRL) ? 0.1f : 1.0f);
			const float sectorsPerPixel = (lyPerPixel / Sector::SIZE) * panSpeedMod;

			// Grab-and-drag sign: dragging right (+dx) moves focus along -camRight; dragging down (+dy) moves focus along +camUp
			const vector3f deltaSectors = (-camRight * float(motion[0]) + camUp * float(motion[1])) * sectorsPerPixel;
			m_pos += deltaSectors;
			m_posMovingTo += deltaSectors;
		}
	}

	// Multi-touch gestures: 1-finger drag orbits around m_pos, 2-finger pinch zooms + pans, clean tap selects/centers
	m_touchPendingTap = false;
	if (Pi::pigui) {
		std::vector<PiGui::Instance::TouchPoint> activeTouches;
		std::vector<PiGui::Instance::TouchPoint> releasedTouches;
		for (const auto &tp : Pi::pigui->GetActiveTouches()) {
			if (tp.released) releasedTouches.push_back(tp);
			else activeTouches.push_back(tp);
		}
		const float dragThresh = std::max(12.0f, std::min(m_size.x, m_size.y) * 0.014f);
		if (activeTouches.size() >= 2) {
			const vector2f p0(activeTouches[0].x, activeTouches[0].y);
			const vector2f p1(activeTouches[1].x, activeTouches[1].y);
			const vector2f mid = (p0 + p1) * 0.5f;
			const float dist = std::max((p1 - p0).Length(), 10.0f);
			if (!m_touchPinchPanActive) {
				if (m_touchRotateActive || !PiGui::WantCaptureMouse()) {
					m_touchPinchPanActive = true;
					m_touchRotateActive = false;
					m_touchHadMultiTouch = true;
					m_touchSuppressClick = true;
					m_touchLastMid = mid;
					m_touchLastDist = dist;
					m_posMovingTo = m_pos;
					m_manualMove = false;
				}
			} else {
				const float ratio = m_touchLastDist / dist;
				m_zoomMovingTo = Clamp(m_zoomMovingTo * ratio, 0.1f, FAR_MAX);
				const vector2f dMid = mid - m_touchLastMid;
				if (dMid.x != 0.0f || dMid.y != 0.0f) {
					const matrix3x3f camOrient = PointOfView().GetOrient().Transpose();
					const vector3f camRight = camOrient * vector3f(1.0f, 0.0f, 0.0f);
					const vector3f camUp = camOrient * vector3f(0.0f, 1.0f, 0.0f);
					const float camDist = 10.0f + 10.0f * m_zoom;
					const float tanHalfFov = std::tan(DEG2RAD(20.0f));
					const float viewportH = std::max(1.0f, m_size.y);
					const float lyPerPixel = (2.0f * camDist * tanHalfFov) / viewportH;
					const float sectorsPerPixel = lyPerPixel / Sector::SIZE;

					vector3f panUp = camUp;
					if (m_macroAlpha > 0.05f) {
						vector3f horizUp(camUp.x, camUp.y, 0.0f);
						const float horizLen = horizUp.Length();
						if (horizLen > 1e-4f) {
							horizUp *= (1.0f / std::max(0.35f, horizLen));
						} else {
							const float rz = DEG2RAD(m_rotZ);
							const float signX = (std::cos(DEG2RAD(m_rotX)) >= 0.0f) ? 1.0f : -1.0f;
							horizUp = vector3f(std::sin(rz) * signX, std::cos(rz) * signX, 0.0f);
						}
						panUp = camUp * (1.0f - m_macroAlpha) + horizUp * m_macroAlpha;
					}
					const vector3f deltaSectors = (-camRight * dMid.x + panUp * dMid.y) * sectorsPerPixel;
					m_pos += deltaSectors;
					if (m_macroAlpha > 0.2f) {
						m_pos.z *= std::max(0.0f, 1.0f - m_macroAlpha * 0.15f);
					}
					m_posMovingTo = m_pos;
					m_manualMove = false;
				}
				m_touchLastMid = mid;
				m_touchLastDist = dist;
			}
		} else if (activeTouches.size() == 1) {
			m_touchPinchPanActive = false;
			if (!m_touchHadMultiTouch) {
				const auto &t = activeTouches[0];
				const float dxStart = t.x - t.startX;
				const float dyStart = t.y - t.startY;
				if (!m_touchRotateActive) {
					if (!PiGui::WantCaptureMouse() && (dxStart * dxStart + dyStart * dyStart) >= (dragThresh * dragThresh)) {
						m_touchRotateActive = true;
						m_touchSuppressClick = true;
						m_touchRotateId = static_cast<long long>(t.id);
						m_touchLastPos = vector2f(t.x, t.y);
					}
				} else if (m_touchRotateId == static_cast<long long>(t.id)) {
					const float dx = t.x - m_touchLastPos.x;
					const float dy = t.y - m_touchLastPos.y;
					m_touchLastPos = vector2f(t.x, t.y);
					const float rotScale = 180.0f / std::max(400.0f, std::min(m_size.x, m_size.y));
					m_rotZMovingTo += dx * rotScale;
					m_rotXMovingTo += dy * rotScale;
				}
			} else {
				m_touchSuppressClick = true;
			}
		} else {
			if (!releasedTouches.empty()) {
				m_touchHasReleased = true;
				m_touchLastReleaseTicks = SDL_GetTicks();
				if (releasedTouches.size() == 1 && !m_touchHadMultiTouch && !m_touchRotateActive && !m_touchPinchPanActive && !m_touchSuppressClick) {
					const auto &rt = releasedTouches[0];
					const float dx = rt.x - rt.startX;
					const float dy = rt.y - rt.startY;
					if ((dx * dx + dy * dy) < (dragThresh * dragThresh)) {
						m_touchPendingTap = true;
						m_touchPendingTapPos = vector2f(rt.x, rt.y);
					}
				}
			}
			m_touchRotateActive = false;
			m_touchPinchPanActive = false;
			m_touchHadMultiTouch = false;
			m_touchSuppressClick = false;
			m_touchRotateId = -1;
		}
	} else {
		m_touchRotateActive = false;
		m_touchPinchPanActive = false;
		m_touchHadMultiTouch = false;
		m_touchSuppressClick = false;
		m_touchRotateId = -1;
	}

	m_rotXMovingTo = Clamp(m_rotXMovingTo, -170.0f, -10.0f);

	{
		vector3f diffPos = m_posMovingTo - m_pos;
		vector3f travelPos = diffPos * 10.0f * frameTime;
		if (travelPos.Length() > diffPos.Length())
			m_pos = m_posMovingTo;
		else
			m_pos = m_pos + travelPos;

		float diffX = m_rotXMovingTo - m_rotX;
		float travelX = diffX * 10.0f * frameTime;
		if (fabs(travelX) > fabs(diffX))
			m_rotX = m_rotXMovingTo;
		else
			m_rotX = m_rotX + travelX;

		float diffZ = m_rotZMovingTo - m_rotZ;
		float travelZ = diffZ * 10.0f * frameTime;
		if (fabs(travelZ) > fabs(diffZ))
			m_rotZ = m_rotZMovingTo;
		else
			m_rotZ = m_rotZ + travelZ;

		float diffZoom = m_zoomMovingTo - m_zoom;
		float travelZoom = diffZoom * ZOOM_SPEED * frameTime;
		if (fabs(travelZoom) > fabs(diffZoom))
			m_zoom = m_zoomMovingTo;
		else
			m_zoom = m_zoom + travelZoom;
		m_zoomClamped = Clamp(m_zoom, 1.f, FAR_LIMIT);
	}

	// Compute smooth cross-fade LOD alphas for Voronoi borders, Regional Star Field, and Macro Galactic View
	{
		float tVor = Clamp((m_zoom - ZOOM_VORONOI_START) / (ZOOM_VORONOI_FULL - ZOOM_VORONOI_START), 0.0f, 1.0f);
		m_voronoiAlpha = tVor * tVor * (3.0f - 2.0f * tVor);

		float tMac = Clamp((m_zoom - ZOOM_MACRO_START) / (ZOOM_MACRO_FULL - ZOOM_MACRO_START), 0.0f, 1.0f);
		m_macroAlpha = tMac * tMac * (3.0f - 2.0f * tMac);

		// Regional Star Field LOD: smoothly fades in as camera zooms from macro toward regional clusters (15 ly to 950 ly)
		const float regIn = Clamp((m_zoom - 14.0f) / 10.0f, 0.0f, 1.0f);
		const float regOut = Clamp((950.0f - m_zoom) / 650.0f, 0.0f, 1.0f);
		m_regionalAlpha = (regIn * regIn * (3.0f - 2.0f * regIn)) * (regOut * regOut * (3.0f - 2.0f * regOut));
	}

	if (m_macroAlpha < 0.95f) {
		ShrinkCache();
	}

	if (!m_sphere) {
		m_sphere.reset(new Graphics::Drawables::Sphere3D(m_context.renderer, 4, 1.0f));

		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA;
		rsd.depthTest = false;
		rsd.depthWrite = false;
		rsd.cullMode = Graphics::CULL_NONE;

		Graphics::MaterialDescriptor matdesc;

		m_fresnelMat.Reset(m_context.renderer->CreateMaterial("fresnel_sphere", matdesc, rsd, m_sphere->GetVertexFormat()));
		m_fresnelMat->diffuse = Color::WHITE;

		Graphics::RenderStateDesc bubbleRsd;
		bubbleRsd.blendMode = Graphics::BLEND_ALPHA;
		bubbleRsd.depthTest = true;
		bubbleRsd.depthWrite = false;
		bubbleRsd.cullMode = Graphics::CULL_BACK;
		m_bubbleMat.Reset(m_context.renderer->CreateMaterial("fresnel_sphere", matdesc, bubbleRsd, m_sphere->GetVertexFormat()));
		m_bubbleMat->diffuse = Color::WHITE;

		Graphics::RenderStateDesc bubbleGlowRsd = bubbleRsd;
		bubbleGlowRsd.blendMode = Graphics::BLEND_ALPHA_ONE;
		m_bubbleGlowMat.Reset(m_context.renderer->CreateMaterial("fresnel_sphere", matdesc, bubbleGlowRsd, m_sphere->GetVertexFormat()));
		m_bubbleGlowMat->diffuse = Color::WHITE;
	}
	m_sphereParams.clear();
	m_lineVerts->Clear();
}

void SectorMap::ShrinkCache()
{
	PROFILE_SCOPED()
	// we're going to use these to determine if our sectors are within the range that we'll ever render
	const float maxCap = 7.5f + (25.0f - 7.5f) * m_visibleSphereScale;
	const int drawRadius = (m_zoomClamped <= FAR_THRESHOLD) ? DRAW_RAD : ceilf((std::min(m_zoomClamped, maxCap) / FAR_THRESHOLD) * DRAW_RAD);

	const int xmin = int(floorf(m_pos.x)) - drawRadius;
	const int xmax = int(floorf(m_pos.x)) + drawRadius;
	const int ymin = int(floorf(m_pos.y)) - drawRadius;
	const int ymax = int(floorf(m_pos.y)) + drawRadius;
	const int zmin = int(floorf(m_pos.z)) - drawRadius;
	const int zmax = int(floorf(m_pos.z)) + drawRadius;

	if (xmin != m_cacheXMin || xmax != m_cacheXMax || ymin != m_cacheYMin || ymax != m_cacheYMax || zmin != m_cacheZMin || zmax != m_cacheZMax) {
		auto iter = m_sectorCache->Begin();
		while (iter != m_sectorCache->End()) {
			RefCountedPtr<Sector> s = iter->second;
			//check_point_in_box
			if (!s->WithinBox(xmin, xmax, ymin, ymax, zmin, zmax)) {
				m_sectorCache->Erase(iter++);
			} else {
				iter++;
			}
		}

		m_cacheXMin = xmin;
		m_cacheXMax = xmax;
		m_cacheYMin = ymin;
		m_cacheYMax = ymax;
		m_cacheZMin = zmin;
		m_cacheZMax = zmax;
	}
}

double SectorMap::GetZoomLevel() const
{
	const float maxCap = 7.5f + (25.0f - 7.5f) * m_visibleSphereScale;
	const float effectiveZoom = std::min(m_zoomClamped, maxCap);
	return ((effectiveZoom / FAR_THRESHOLD) * (OUTER_RADIUS)) + 0.5 * Sector::SIZE;
}

std::vector<SystemPath> SectorMap::GetNearbyStarSystemsByName(std::string pattern)
{
	std::vector<SystemPath> result;
	for (auto i = m_sectorCache->Begin(); i != m_sectorCache->End(); ++i) {
		for (unsigned int systemIndex = 0; systemIndex < (*i).second->m_systems.size(); systemIndex++) {
			const Sector::System *ss = &((*i).second->m_systems[systemIndex]);

			// compare with the start of the current system
			if (strncasecmp(pattern.c_str(), ss->GetName().c_str(), pattern.size()) == 0
				// look for the pattern term somewhere within the current system
				|| pi_strcasestr(ss->GetName().c_str(), pattern.c_str())) {
				SystemPath match((*i).first);
				match.systemIndex = systemIndex;
				result.push_back(match);
				continue; // only need to add once
			} else {
				// If we didn't match the main name also check other names of this system, if there are any
				for (const std::string &other_name : ss->GetOtherNames()) {
					if (strncasecmp(pattern.c_str(), other_name.c_str(), pattern.size()) == 0
						// look for the pattern term somewhere within the current system
						|| pi_strcasestr(other_name.c_str(), pattern.c_str())) {
						SystemPath match((*i).first);
						match.systemIndex = systemIndex;
						result.push_back(match);
						continue; // only need to add once
					}
				}
			}
		}
	}
	return result;
}

void SectorMap::SetFactionVisible(const Faction *faction, bool visible)
{
	if (visible)
		m_hiddenFactions.erase(faction);
	else
		m_hiddenFactions.insert(faction);
	m_toggledFaction = true;
}

void SectorMap::SetZoomMode(bool enable)
{
	if (enable != m_zoomView) {
		m_zoomView = enable;
		if (m_zoomView) m_rotateView = false;
		m_context.input->SetCapturingMouse(m_rotateWithMouseButton || m_panWithMouseButton || m_rotateView || m_zoomView);
	}
}

void SectorMap::SetRotateMode(bool enable)
{
	if (enable != m_rotateView) {
		m_rotateView = enable;
		if (m_rotateView) m_zoomView = false;
		m_context.input->SetCapturingMouse(m_rotateWithMouseButton || m_panWithMouseButton || m_rotateView || m_zoomView);
	}
}

void SectorMap::ResetView()
{
	while (m_rotZ < -180.0f)
		m_rotZ += 360.0f;
	while (m_rotZ > 180.0f)
		m_rotZ -= 360.0f;
	m_rotXMovingTo = m_rotXDefault;
	m_rotZMovingTo = m_rotZDefault;
	m_zoomMovingTo = m_zoomDefault;
}

vector3f SectorMap::GetSystemPosition(const SystemPath &path)
{
	if (path.IsInterstellarVoid()) {
		vector3f posLy;
		if (StarSystem::ResolveSystemGalacticPosLy(m_context.galaxy, path, posLy))
			return posLy;
		return Sector::SIZE * vector3f(float(path.sectorX) + 0.5f, float(path.sectorY) + 0.5f, float(path.sectorZ) + 0.5f);
	}
	const Sector::System sys = GetCached(path)->m_systems[path.systemIndex];
	return Sector::SIZE * vector3f(float(path.sectorX), float(path.sectorY), float(path.sectorZ)) + sys.GetPosition();
}

void SectorMap::GotoPositionLy(const vector3f &posLy)
{
	m_manualMove = false;
	m_posMovingTo = posLy * (1.0f / Sector::SIZE);
}

void SectorMap::GotoSol()
{
	m_manualMove = false;
	m_posMovingTo = vector3f(0.0f, 0.0f, 0.0f);
}

void SectorMap::GotoGalacticCore()
{
	m_manualMove = false;
	m_posMovingTo = GetGalacticCorePositionLy() * (1.0f / Sector::SIZE);
}

void SectorMap::SetMacroZoom(float zoom)
{
	m_zoomMovingTo = Clamp(zoom, 0.1f, FAR_MAX);
}

vector3f SectorMap::GetPositionLy() const
{
	return m_pos * Sector::SIZE;
}

vector3f SectorMap::GetGalacticCorePositionLy() const
{
	if (!m_context.galaxy) return vector3f(-25000.0f, 0.0f, 0.0f);
	return vector3f(-m_context.galaxy->SOL_OFFSET_X, m_context.galaxy->SOL_OFFSET_Y, 0.0f);
}

float SectorMap::GetGalaxyRadiusLy() const
{
	if (!m_context.galaxy) return 50000.0f;
	return m_context.galaxy->GALAXY_RADIUS;
}

void SectorMap::SetMacroMarkers(const vector3f &playerPosLy, const vector3f &selectedPosLy, bool hasSelected)
{
	m_playerPosLy = playerPosLy;
	m_selectedPosLy = selectedPosLy;
	m_hasSelectedMarker = hasSelected;
}

const Faction *SectorMap::GetFactionAtPositionLy(const vector3f &posLy) const
{
	if (!m_context.galaxy) return nullptr;
	FactionsDatabase *factionsDb = m_context.galaxy->GetFactions();
	if (!factionsDb) return nullptr;

	const Faction *bestFaction = nullptr;
	float bestDist = FLT_MAX;

	if (!m_factionSites.empty()) {
		for (const auto &site : m_factionSites) {
			const float dist3D = (posLy - site.homePosLy).Length();
			if (dist3D <= site.radiusLy && dist3D < bestDist) {
				bestDist = dist3D;
				bestFaction = site.faction;
			}
		}
	} else {
		const Uint32 numFactions = factionsDb->GetNumFactions();
		for (Uint32 i = 0; i < numFactions; ++i) {
			const Faction *f = factionsDb->GetFaction(i);
			if (!f || !f->hasHomeworld || f->IsEliminated() || f->Radius() <= 0.0) continue;
			const vector3f fpos = Sector::SIZE * vector3f(float(f->homeworld.sectorX), float(f->homeworld.sectorY), float(f->homeworld.sectorZ));
			const float dist3D = (posLy - fpos).Length();
			if (dist3D <= float(f->Radius()) && dist3D < bestDist) {
				bestDist = dist3D;
				bestFaction = f;
			}
		}
	}

	if (!bestFaction) {
		bestFaction = factionsDb->GetFaction("Independent");
	}
	return bestFaction;
}

void SectorMap::RebuildMacroGalaxy()
{
	m_macroInitialized = false;
	m_visibleFactions.clear();
	m_hiddenFactions.clear();
	m_selectedFaction = nullptr;
	m_labels.array.clear();
	m_toggledFaction = true;
	InitMacroGalaxy();
}

vector3f SectorMap::ResolvePathToPosLy(const SystemPath &path)
{
	vector3f pos = Sector::SIZE * vector3f(float(path.sectorX), float(path.sectorY), float(path.sectorZ));
	if (path.HasValidSystem()) {
		RefCountedPtr<Sector> sec = GetCached(path);
		if (sec && path.systemIndex < sec->m_systems.size()) {
			pos += sec->m_systems[path.systemIndex].GetPosition();
		}
	}
	return pos;
}

void SectorMap::AddExpansionCorridor(const SystemPath &fromPath, const SystemPath &toPath, const Color &col, float progress, bool inTransit)
{
	if (!fromPath.HasValidSystem() || !toPath.HasValidSystem()) return;
	m_expansionCorridors.push_back({
		ResolvePathToPosLy(fromPath),
		ResolvePathToPosLy(toPath),
		col,
		std::clamp(progress, 0.0f, 1.0f),
		inTransit
	});
}

void SectorMap::ClearOverlayDots()
{
	m_overlayDots.clear();
	m_hoveredOverlayDotIdx = -1;
}

void SectorMap::AddOverlayDot(const SystemPath &path, const std::string &systemName, const Color &col, float radius, bool pulse, int shape, const std::string &category, int count, const std::string &key)
{
	if (!path.HasValidSystem() && path.sectorX == 0 && path.sectorY == 0 && path.sectorZ == 0 && systemName.empty()) {
		return;
	}
	MapOverlayDot dot;
	dot.posLy = ResolvePathToPosLy(path);
	dot.systemPath = path;
	dot.systemName = systemName;
	dot.color = col;
	dot.radius = std::clamp(radius, 3.0f, 14.0f);
	dot.pulse = pulse;
	dot.shape = (shape == 1) ? OverlayDotShape::DIAMOND : ((shape == 2) ? OverlayDotShape::RING : OverlayDotShape::CIRCLE);
	dot.category = category;
	dot.count = std::max(1, count);
	dot.key = key;
	m_overlayDots.push_back(std::move(dot));
}

void SectorMap::ClearOverlayArcs()
{
	m_overlayArcs.clear();
}

void SectorMap::AddOverlayArc(const SystemPath &fromPath, const SystemPath &toPath, const Color &col, int style, float progress, bool pulse)
{
	if (!fromPath.HasValidSystem() || !toPath.HasValidSystem()) return;
	MapOverlayArc arc;
	arc.fromLy = ResolvePathToPosLy(fromPath);
	arc.toLy = ResolvePathToPosLy(toPath);
	arc.color = col;
	arc.style = (style == 1) ? OverlayArcStyle::DASHED : ((style == 2) ? OverlayArcStyle::ANIMATED : OverlayArcStyle::SOLID);
	arc.progress = std::clamp(progress, 0.0f, 1.0f);
	arc.pulse = pulse;
	m_overlayArcs.push_back(arc);
}

void SectorMap::SetFactionTintOverride(const std::string &factionName, const Color &col, float alphaScale, bool highlight)
{
	if (factionName.empty()) return;
	m_factionTintOverrides[factionName] = { col, std::clamp(alphaScale, 0.05f, 2.0f), highlight };
}

void SectorMap::ClearFactionTintOverrides()
{
	m_factionTintOverrides.clear();
}

void SectorMap::SetNeutralBubbleDim(float factor)
{
	m_neutralBubbleDimFactor = std::clamp(factor, 0.05f, 1.0f);
}

const SectorMap::MapOverlayDot *SectorMap::GetHoveredOverlayDot() const
{
	if (m_hoveredOverlayDotIdx < 0 || size_t(m_hoveredOverlayDotIdx) >= m_overlayDots.size()) return nullptr;
	return &m_overlayDots[size_t(m_hoveredOverlayDotIdx)];
}

void SectorMap::DrawOverlays3D(const matrix4x4f &modelview)
{
	if (m_overlayArcs.empty() && m_overlayDots.empty()) return;

	auto &renderer = m_context.renderer;
	renderer->SetTransform(modelview);

	if (!m_overlayArcs.empty() && m_overlayLineVerts) {
		m_overlayLineVerts->Clear();
		const float tSec = float(SDL_GetTicks()) * 0.001f;
		const float pulseWave = 0.72f + 0.28f * std::sin(tSec * 4.2f);
		const float animPhase = std::fmod(tSec * 0.65f, 1.0f);

		auto addCircleXYOverlay = [&](const vector3f &center, float r, int segs, const Color &col) {
			for (int i = 0; i < segs; ++i) {
				const float a0 = (2.0f * float(M_PI) * float(i)) / float(segs);
				const float a1 = (2.0f * float(M_PI) * float(i + 1)) / float(segs);
				m_overlayLineVerts->Add(center + vector3f(std::cos(a0) * r, std::sin(a0) * r, 0.0f), col);
				m_overlayLineVerts->Add(center + vector3f(std::cos(a1) * r, std::sin(a1) * r, 0.0f), col);
			}
		};

		const float targetRingR = Clamp(m_zoom * 0.05f, 1.2f, 24.0f);
		for (const auto &arc : m_overlayArcs) {
			const vector3f delta = arc.toLy - arc.fromLy;
			if (delta.LengthSqr() < 0.001f) continue;

			if (arc.style == OverlayArcStyle::SOLID) {
				Color c = arc.color;
				if (arc.pulse) c.a = Uint8(Clamp(float(c.a) * pulseWave, 20.0f, 255.0f));
				m_overlayLineVerts->Add(arc.fromLy, c);
				m_overlayLineVerts->Add(arc.toLy, c);
				addCircleXYOverlay(arc.toLy, targetRingR, 14, c);
			} else if (arc.style == OverlayArcStyle::DASHED) {
				const int totalDashes = 16;
				for (int d = 0; d < totalDashes; ++d) {
					const float t0 = float(d) / float(totalDashes);
					const float t1 = (float(d) + 0.55f) / float(totalDashes);
					Color segCol = arc.color;
					const float baseA = (t0 <= arc.progress) ? float(arc.color.a) : float(arc.color.a) * 0.45f;
					segCol.a = Uint8(Clamp(baseA * (arc.pulse ? pulseWave : 1.0f), 20.0f, 255.0f));
					m_overlayLineVerts->Add(arc.fromLy + delta * t0, segCol);
					m_overlayLineVerts->Add(arc.fromLy + delta * t1, segCol);
				}
				Color ringCol = arc.color;
				ringCol.a = Uint8(Clamp(float(arc.color.a) * (arc.pulse ? pulseWave : 0.85f), 20.0f, 255.0f));
				addCircleXYOverlay(arc.toLy, targetRingR, 14, ringCol);
			} else { // ANIMATED
				const int totalDashes = 18;
				for (int d = 0; d < totalDashes; ++d) {
					const float t0 = float(d) / float(totalDashes);
					const float t1 = (float(d) + 0.58f) / float(totalDashes);
					float distPhase = std::fabs(t0 - animPhase);
					if (distPhase > 0.5f) distPhase = 1.0f - distPhase;
					const float waveBoost = (distPhase < 0.18f) ? (1.0f + (0.18f - distPhase) * 3.0f) : 0.65f;
					Color segCol = arc.color;
					segCol.a = Uint8(Clamp(float(arc.color.a) * waveBoost, 25.0f, 255.0f));
					m_overlayLineVerts->Add(arc.fromLy + delta * t0, segCol);
					m_overlayLineVerts->Add(arc.fromLy + delta * t1, segCol);
				}
				Color ringCol = arc.color;
				ringCol.a = Uint8(Clamp(float(arc.color.a) * pulseWave, 30.0f, 255.0f));
				addCircleXYOverlay(arc.toLy, targetRingR * 1.15f, 16, ringCol);
			}
		}

		if (!m_overlayLineVerts->IsEmpty()) {
			m_overlayLines.SetData(m_overlayLineVerts->GetNumVerts(), &m_overlayLineVerts->position[0], &m_overlayLineVerts->diffuse[0]);
			m_overlayLines.Draw(renderer, m_lineMat.Get());
		}
	}

	for (auto &dot : m_overlayDots) {
		vector3d sp = ProjectToMapScreen(vector3d(dot.posLy));
		const bool vis = (sp.z < 0.0 && sp.x >= -30.0 && sp.x <= m_size.x + 30.0 && sp.y >= -30.0 && sp.y <= m_size.y + 30.0);
		dot.screenVisible = vis;
		dot.screenX = float(sp.x);
		dot.screenY = float(m_size.y - sp.y);
		dot.depth = float(sp.z);
	}
}

void SectorMap::InitMacroGalaxy()
{
	if (m_macroInitialized) return;
	m_macroInitialized = true;

	if (!m_context.galaxy) return;

	// 1. Gather faction sites and compute 3D Bubble territorial shells & 3D intersection rings
	m_factionSites.clear();
	m_voronoiEdges.clear();

	FactionsDatabase *factionsDb = m_context.galaxy->GetFactions();
	if (factionsDb) {
		const Uint32 numFactions = factionsDb->GetNumFactions();
		m_factionSites.reserve(numFactions);
		for (Uint32 i = 0; i < numFactions; ++i) {
			const Faction *f = factionsDb->GetFaction(i);
			if (!f || !f->hasHomeworld || f->IsEliminated() || f->Radius() <= 0.0) continue;
			RefCountedPtr<Sector> sec = GetCached(f->homeworld);
			vector3f homePos = Sector::SIZE * vector3f(float(f->homeworld.sectorX), float(f->homeworld.sectorY), float(f->homeworld.sectorZ));
			if (f->homeworld.systemIndex < sec->m_systems.size()) {
				homePos += sec->m_systems[f->homeworld.systemIndex].GetPosition();
			}
			m_factionSites.push_back({ f, homePos, float(f->Radius()) });
		}

		const size_t nSites = m_factionSites.size();

		// Pass 1: 3D Sphere-Sphere Intersection Rings where two faction bubbles meet in 3D space
		for (size_t i = 0; i < nSites; ++i) {
			const vector3f pi = m_factionSites[i].homePosLy;
			const float ri = m_factionSites[i].radiusLy;
			const Faction *fa = m_factionSites[i].faction;

			for (size_t j = i + 1; j < nSites; ++j) {
				const Faction *fb = m_factionSites[j].faction;
				if ((!fa->IsMajor() && fa->GetParentFaction() == fb->name) ||
					(!fb->IsMajor() && fb->GetParentFaction() == fa->name)) {
					continue;
				}
				const vector3f pj = m_factionSites[j].homePosLy;
				const float rj = m_factionSites[j].radiusLy;
				const vector3f diff = pj - pi;
				const float dist = diff.Length();
				const float rMin = std::min(ri, rj);
				if (dist < 0.1f || dist * 0.5f >= rMin) continue;

				// 3D Voronoi bisector plane between pi and pj
				const vector3f mid = (pi + pj) * 0.5f;
				const vector3f normal = diff * (1.0f / dist);
				const float ringRadius = std::sqrt(rMin * rMin - (dist * 0.5f) * (dist * 0.5f));

				// Orthonormal basis (uAxis, vAxis) in the 3D bisector plane
				vector3f refUp = (std::fabs(normal.z) < 0.85f) ? vector3f(0.0f, 0.0f, 1.0f) : vector3f(1.0f, 0.0f, 0.0f);
				const vector3f uAxis = normal.Cross(refUp).Normalized();
				const vector3f vAxis = normal.Cross(uAxis).Normalized();

				const int steps = 36;
				for (int s = 0; s < steps; ++s) {
					const float a0 = (2.0f * float(M_PI) * float(s)) / float(steps);
					const float a1 = (2.0f * float(M_PI) * float(s + 1)) / float(steps);
					const float aMid = 0.5f * (a0 + a1);
					const vector3f qMid = mid + (uAxis * std::cos(aMid) + vAxis * std::sin(aMid)) * ringRadius;
					const float d_ij = (qMid - pi).Length();

					bool occluded = false;
					for (size_t k = 0; k < nSites; ++k) {
						if (k == i || k == j) continue;
						const float dk = (qMid - m_factionSites[k].homePosLy).Length();
						if (dk < m_factionSites[k].radiusLy && dk < d_ij - 0.05f) {
							occluded = true;
							break;
						}
					}
					if (!occluded) {
						const vector3f q0 = mid + (uAxis * std::cos(a0) + vAxis * std::sin(a0)) * ringRadius;
						const vector3f q1 = mid + (uAxis * std::cos(a1) + vAxis * std::sin(a1)) * ringRadius;
						m_voronoiEdges.push_back({
							q0,
							q1,
							m_factionSites[i].faction,
							m_factionSites[j].faction
						});
					}
				}
			}
		}

		// Pass 2: 3D Spherical Bubble Contour Rings (Equatorial, Orthogonal Meridians & Latitude Rings)
		for (size_t i = 0; i < nSites; ++i) {
			const vector3f pi = m_factionSites[i].homePosLy;
			const float ri = m_factionSites[i].radiusLy;
			const Faction *fac = m_factionSites[i].faction;

			auto addClippedRing3D = [&](const vector3f &ringCenter, const vector3f &uAxis, const vector3f &vAxis, float ringRad, int arcSteps) {
				for (int s = 0; s < arcSteps; ++s) {
					const float a0 = (2.0f * float(M_PI) * float(s)) / float(arcSteps);
					const float a1 = (2.0f * float(M_PI) * float(s + 1)) / float(arcSteps);
					const float aMid = 0.5f * (a0 + a1);
					const vector3f qMid = ringCenter + (uAxis * std::cos(aMid) + vAxis * std::sin(aMid)) * ringRad;

					bool occluded = false;
					for (size_t k = 0; k < nSites; ++k) {
						if (k == i) continue;
						const Faction *fk = m_factionSites[k].faction;
						if (fac->IsMajor() && !fk->IsMajor() && fk->GetParentFaction() == fac->name) continue;
						if (!fac->IsMajor() && fk->IsMajor() && fac->GetParentFaction() == fk->name) continue;
						const float dk = (qMid - m_factionSites[k].homePosLy).Length();
						if (dk < m_factionSites[k].radiusLy && dk < ri - 0.05f) {
							occluded = true;
							break;
						}
					}
					if (!occluded) {
						const vector3f q0 = ringCenter + (uAxis * std::cos(a0) + vAxis * std::sin(a0)) * ringRad;
						const vector3f q1 = ringCenter + (uAxis * std::cos(a1) + vAxis * std::sin(a1)) * ringRad;
						m_voronoiEdges.push_back({ q0, q1, fac, nullptr });
					}
				}
			};

			const bool isMajor = fac->IsMajor();
			const bool isMinor = !isMajor && !fac->GetParentFaction().empty();

			// Equatorial ring (XY plane at faction homeworld Z)
			addClippedRing3D(pi, vector3f(1.0f, 0.0f, 0.0f), vector3f(0.0f, 1.0f, 0.0f), ri, 48);
			// Meridian ring 1 (XZ plane)
			addClippedRing3D(pi, vector3f(1.0f, 0.0f, 0.0f), vector3f(0.0f, 0.0f, 1.0f), ri, 40);
			if (!isMinor) {
				// Meridian ring 2 (YZ plane) for Major Powers & Independent States
				addClippedRing3D(pi, vector3f(0.0f, 1.0f, 0.0f), vector3f(0.0f, 0.0f, 1.0f), ri, 40);
			}
			if (isMajor) {
				// Upper & lower latitude rings (+/- 42 degrees) + crisp outer equatorial halo for Major Powers
				const float latSin = std::sin(DEG2RAD(42.0f));
				const float latCos = std::cos(DEG2RAD(42.0f));
				addClippedRing3D(pi + vector3f(0.0f, 0.0f, ri * latSin), vector3f(1.0f, 0.0f, 0.0f), vector3f(0.0f, 1.0f, 0.0f), ri * latCos, 36);
				addClippedRing3D(pi - vector3f(0.0f, 0.0f, ri * latSin), vector3f(1.0f, 0.0f, 0.0f), vector3f(0.0f, 1.0f, 0.0f), ri * latCos, 36);
				addClippedRing3D(pi, vector3f(1.0f, 0.0f, 0.0f), vector3f(0.0f, 1.0f, 0.0f), ri * 1.025f, 48);
			}
		}
	}

	const vector3f corePos = GetGalacticCorePositionLy();
	const float galRad = GetGalaxyRadiusLy();

	// 2. Build 4-Channel Pioneer Density GPU Texture (512x512 RGBA8) for 3D Volumetric Raymarching
	if (!m_galaxyDensityTex.Valid()) {
		constexpr int kTexSize = 512;
		std::vector<float> rawD(kTexSize * kTexSize);
		for (int iy = 0; iy < kTexSize; ++iy) {
			const float wy = corePos.y + (((float(iy) + 0.5f) / float(kTexSize)) * 2.0f - 1.0f) * galRad;
			const int sy = int(std::floor(wy / Sector::SIZE));
			for (int ix = 0; ix < kTexSize; ++ix) {
				const float wx = corePos.x + (((float(ix) + 0.5f) / float(kTexSize)) * 2.0f - 1.0f) * galRad;
				const int sx = int(std::floor(wx / Sector::SIZE));
				rawD[iy * kTexSize + ix] = float(m_context.galaxy->GetSectorDensity(sx, sy, 0)) / 255.0f;
			}
		}

		auto boxBlurPass = [&](const std::vector<float> &src, int radius) {
			std::vector<float> horiz(kTexSize * kTexSize);
			std::vector<float> dst(kTexSize * kTexSize);
			const float invSpan = 1.0f / float(2 * radius + 1);
			for (int y = 0; y < kTexSize; ++y) {
				const int row = y * kTexSize;
				for (int x = 0; x < kTexSize; ++x) {
					float sum = 0.0f;
					for (int dx = -radius; dx <= radius; ++dx)
						sum += src[row + Clamp(x + dx, 0, kTexSize - 1)];
					horiz[row + x] = sum * invSpan;
				}
			}
			for (int y = 0; y < kTexSize; ++y) {
				for (int x = 0; x < kTexSize; ++x) {
					float sum = 0.0f;
					for (int dy = -radius; dy <= radius; ++dy)
						sum += horiz[Clamp(y + dy, 0, kTexSize - 1) * kTexSize + x];
					dst[y * kTexSize + x] = sum * invSpan;
				}
			}
			return dst;
		};

		auto smoothBlur = [&](const std::vector<float> &src, int radius) {
			return boxBlurPass(boxBlurPass(src, radius), radius);
		};

		std::vector<float> dKnot = smoothBlur(rawD, 1);
		std::vector<float> dArm = smoothBlur(rawD, 4);
		std::vector<float> dBroad = smoothBlur(rawD, 18);

		std::vector<uint8_t> rgba(kTexSize * kTexSize * 4);
		for (int i = 0; i < kTexSize * kTexSize; ++i) {
			const float kPeak = Clamp((dKnot[i] - dArm[i] * 1.02f) * 9.0f, 0.0f, 1.0f);
			rgba[i * 4 + 0] = Uint8(Clamp(rawD[i] * 255.0f, 0.0f, 255.0f));
			rgba[i * 4 + 1] = Uint8(Clamp(dArm[i] * 255.0f, 0.0f, 255.0f));
			rgba[i * 4 + 2] = Uint8(Clamp(dBroad[i] * 255.0f, 0.0f, 255.0f));
			rgba[i * 4 + 3] = Uint8(Clamp(kPeak * 255.0f, 0.0f, 255.0f));
		}

		const vector3f texSize(static_cast<float>(kTexSize), static_cast<float>(kTexSize), 0.f);
		const Graphics::TextureDescriptor texDesc(
			Graphics::TEXTURE_RGBA_8888, texSize, Graphics::LINEAR_CLAMP, false, false, false, 0, Graphics::TEXTURE_2D);
		m_galaxyDensityTex.Reset(m_context.renderer->CreateTexture(texDesc));
		m_galaxyDensityTex->Update(rgba.data(), texSize, Graphics::TEXTURE_RGBA_8888);
		if (m_galaxyVolumeMat.Valid()) {
			m_galaxyVolumeMat->SetTexture("texture0"_hash, m_galaxyDensityTex.Get());
		}
	}

	// 3. Generate LOD 0 3D Volumetric Galactic Star Cloud from Galaxy Density Map (60,000 points)
	m_galaxyCloudPos.clear();
	m_galaxyCloudBaseColor.clear();
	std::vector<float> galaxyCloudSizes;

	Random rng(0x50104E34);
	const int targetParticles = 60000;
	m_galaxyCloudPos.reserve(targetParticles);
	m_galaxyCloudBaseColor.reserve(targetParticles);
	galaxyCloudSizes.reserve(targetParticles);

	for (int attempt = 0; attempt < targetParticles * 5 && int(m_galaxyCloudPos.size()) < targetParticles; ++attempt) {
		const float u = float(rng.Double());
		// Bias slightly toward inner and mid disc while covering outer arms
		const float r = galRad * std::pow(u, 0.65f);
		const float theta = float(rng.Double()) * 2.0f * float(M_PI);

		const float wx = corePos.x + r * std::cos(theta);
		const float wy = corePos.y + r * std::sin(theta);
		const int sx = int(std::floor(wx / Sector::SIZE));
		const int sy = int(std::floor(wy / Sector::SIZE));

		const Uint8 density = m_context.galaxy->GetSectorDensity(sx, sy, 0);
		const float normDens = float(density) / 255.0f;
		const float bulgeBoost = std::exp(-(r * r) / (8500.0f * 8500.0f)) * 0.22f;

		if (float(rng.Double()) > (normDens * 0.85f + bulgeBoost)) continue;

		// 3D vertical thickness: thicker central bulge (~1500 ly), thinner spiral disc (~280 ly)
		const float sigmaZ = 260.0f + 1350.0f * std::exp(-(r * r) / (8000.0f * 8000.0f));
		const float g1 = float(rng.Double()) + float(rng.Double()) + float(rng.Double()) - 1.5f;
		const float wz = g1 * sigmaZ;

		m_galaxyCloudPos.push_back(vector3f(wx, wy, wz));

		// Color temperature gradient: warm golden-amber core to crisp blue-white spiral arms
		const float coreFactor = std::exp(-(r * r) / (11000.0f * 11000.0f));
		const float armFactor = Clamp((normDens - 0.35f) * 1.6f, 0.0f, 1.0f) * (1.0f - coreFactor);
		const Uint8 cr = Uint8(Clamp(175.0f + 80.0f * coreFactor - 25.0f * armFactor + float(rng.Int32(-12, 12)), 120.0f, 255.0f));
		const Uint8 cg = Uint8(Clamp(185.0f + 35.0f * coreFactor + 15.0f * armFactor + float(rng.Int32(-10, 10)), 140.0f, 255.0f));
		const Uint8 cb = Uint8(Clamp(210.0f - 55.0f * coreFactor + 45.0f * armFactor + float(rng.Int32(-10, 10)), 135.0f, 255.0f));
		const Uint8 ca = Uint8(Clamp(95.0f + 100.0f * normDens + 35.0f * armFactor - 18.0f * coreFactor, 65.0f, 225.0f));

		m_galaxyCloudBaseColor.push_back(Color(cr, cg, cb, ca));

		// Varied point sizes so bright O/B arm peaks and supergiants emit strong bloom halos via starfield.frag
		const float sizeRoll = float(rng.Double());
		float starSize = 0.55f + 0.55f * normDens;
		if (sizeRoll < 0.03f) {
			starSize = 2.40f + 1.40f * float(rng.Double());
		} else if (sizeRoll < 0.06f + 0.08f * armFactor) {
			starSize = 1.60f + 0.80f * float(rng.Double());
		} else if (sizeRoll < 0.24f) {
			starSize = 0.95f + 0.55f * float(rng.Double());
		}
		galaxyCloudSizes.push_back(Clamp(starSize, 0.55f, 3.80f));
	}
	if (!m_galaxyCloudPos.empty()) {
		m_galaxyCloudPoints.reset(new Graphics::Drawables::PointSprites());
		m_galaxyCloudPoints->SetData(int(m_galaxyCloudPos.size()), m_galaxyCloudPos.data(), m_galaxyCloudBaseColor.data(), galaxyCloudSizes.data());
	} else {
		m_galaxyCloudPoints.reset();
	}

	// 3. Generate 3D Volumetric Galactic Glow Billboards (Central Bulge & Spiral Arm Stellar Nurseries)
	m_galaxyGlowBillboards.clear();
	m_galaxyGlowBillboards.reserve(280);

	// A. Gentle 3D Central Bulge & Sagittarius A* Warm Glow (kept subtle to avoid core blowout)
	m_galaxyGlowBillboards.push_back({ corePos, 14000.0f, Color(255, 195, 125, 22) });
	m_galaxyGlowBillboards.push_back({ corePos, 5800.0f,  Color(255, 225, 175, 28) });

	// B. 3D Ellipsoidal Galactic Bulge Glow Cloud (28 subtle puffs for 3D tilt depth)
	Random glowRng(0x610A9E4B);
	for (int i = 0; i < 28; ++i) {
		const float u = float(glowRng.Double());
		const float rXY = 9500.0f * std::pow(u, 0.7f);
		const float theta = float(glowRng.Double()) * 2.0f * float(M_PI);
		const float gZ = float(glowRng.Double()) + float(glowRng.Double()) + float(glowRng.Double()) - 1.5f;
		const float sigmaZ = 1450.0f * std::exp(-(rXY * rXY) / (7500.0f * 7500.0f)) + 350.0f;
		const vector3f pos(
			corePos.x + rXY * std::cos(theta),
			corePos.y + rXY * std::sin(theta),
			gZ * sigmaZ);
		const float puffRad = 3200.0f + float(glowRng.Double()) * 3600.0f;
		const float warm = std::exp(-(rXY * rXY) / (8000.0f * 8000.0f));
		const Uint8 cr = Uint8(Clamp(225.0f + 30.0f * warm, 200.0f, 255.0f));
		const Uint8 cg = Uint8(Clamp(175.0f + 45.0f * warm, 150.0f, 235.0f));
		const Uint8 cb = Uint8(Clamp(125.0f + 35.0f * warm, 100.0f, 190.0f));
		const Uint8 ca = Uint8(Clamp(8.0f + 10.0f * warm, 8.0f, 18.0f));
		m_galaxyGlowBillboards.push_back({ pos, puffRad, Color(cr, cg, cb, ca) });
	}

	// C. 3D Spiral Arm & Star-Forming Nursery Glow Puffs anchored to local density peaks
	const int targetArmGlows = 240;
	for (int attempt = 0; attempt < targetArmGlows * 12 && int(m_galaxyGlowBillboards.size()) < 30 + targetArmGlows; ++attempt) {
		const float u = float(glowRng.Double());
		const float r = 7200.0f + (galRad * 0.92f - 7200.0f) * std::pow(u, 0.62f);
		const float theta = float(glowRng.Double()) * 2.0f * float(M_PI);
		const float wx = corePos.x + r * std::cos(theta);
		const float wy = corePos.y + r * std::sin(theta);
		const int sx = int(std::floor(wx / Sector::SIZE));
		const int sy = int(std::floor(wy / Sector::SIZE));

		const Uint8 density = m_context.galaxy->GetSectorDensity(sx, sy, 0);
		const float normDens = float(density) / 255.0f;
		if (normDens < 0.24f) continue;

		// Compare against 4 cardinal neighbors +/- 32 sectors (+/- 256 ly) for local peak prominence
		const float dN = float(m_context.galaxy->GetSectorDensity(sx, sy + 32, 0)) / 255.0f;
		const float dS = float(m_context.galaxy->GetSectorDensity(sx, sy - 32, 0)) / 255.0f;
		const float dE = float(m_context.galaxy->GetSectorDensity(sx + 32, sy, 0)) / 255.0f;
		const float dW = float(m_context.galaxy->GetSectorDensity(sx - 32, sy, 0)) / 255.0f;
		const float prominence = normDens - 0.25f * (dN + dS + dE + dW);

		const bool isNurseryKnot = (prominence > 0.035f && normDens > 0.32f);
		const float acceptProb = isNurseryKnot ? Clamp(normDens * 0.85f + prominence * 2.5f, 0.2f, 0.95f) : (normDens * 0.35f);
		if (float(glowRng.Double()) > acceptProb) continue;

		const float sigmaZ = 280.0f + 620.0f * std::exp(-(r * r) / (15000.0f * 15000.0f));
		const float gZ = float(glowRng.Double()) + float(glowRng.Double()) - 1.0f;
		const float wz = gZ * sigmaZ;
		const float puffRad = 1200.0f + float(glowRng.Double()) * 1400.0f;

		const float coreBlend = std::exp(-(r * r) / (14000.0f * 14000.0f));
		Uint8 cr, cg, cb, ca;
		if (isNurseryKnot) {
			if (glowRng.Double() < 0.12) {
				// Rare subtle warm dusty-rose H-II accent matching galaxy_colour.png
				cr = 210;
				cg = 162;
				cb = 155;
				ca = Uint8(Clamp(10.0f + 4.0f * Clamp(prominence * 8.0f, 0.0f, 1.0f), 10.0f, 14.0f));
			} else {
				// Crisp ice-blue / silver-white OB star-forming complex glow
				cr = Uint8(Clamp(172.0f + 30.0f * coreBlend, 165.0f, 215.0f));
				cg = Uint8(Clamp(206.0f + 16.0f * normDens, 195.0f, 232.0f));
				cb = Uint8(Clamp(248.0f - 18.0f * coreBlend, 225.0f, 255.0f));
				ca = Uint8(Clamp(11.0f + 9.0f * Clamp(prominence * 8.0f, 0.0f, 1.0f), 11.0f, 20.0f));
			}
		} else {
			// Subtle silver-blue spiral arm ridge starlight glow
			cr = Uint8(Clamp(135.0f + 80.0f * coreBlend, 125.0f, 225.0f));
			cg = Uint8(Clamp(170.0f + 38.0f * coreBlend + 18.0f * normDens, 155.0f, 230.0f));
			cb = Uint8(Clamp(235.0f - 55.0f * coreBlend, 175.0f, 250.0f));
			ca = Uint8(Clamp(10.0f + 10.0f * normDens, 10.0f, 18.0f));
		}
		m_galaxyGlowBillboards.push_back({ vector3f(wx, wy, wz), puffRad, Color(cr, cg, cb, ca) });
	}

	// 4. Generate 3D Blooming Beacons: Large Supergiants/Hypergiants, Pulsars with Jets & Stellar Nursery Halos
	m_galaxyBeacons.clear();
	m_galaxyBeacons.reserve(300);
	Random beaconRng(0xB3A0C47D);

	// 4A. ~180 Blooming Large Supergiant / Hypergiant Stars across spiral arms & inner disc
	for (int attempt = 0; attempt < 2400 && int(m_galaxyBeacons.size()) < 180; ++attempt) {
		const float u = float(beaconRng.Double());
		const float r = 2400.0f + (galRad * 0.93f - 2400.0f) * std::pow(u, 0.62f);
		const float theta = float(beaconRng.Double()) * 2.0f * float(M_PI);
		const float wx = corePos.x + r * std::cos(theta);
		const float wy = corePos.y + r * std::sin(theta);
		const int sx = int(std::floor(wx / Sector::SIZE));
		const int sy = int(std::floor(wy / Sector::SIZE));

		const float normDens = float(m_context.galaxy->GetSectorDensity(sx, sy, 0)) / 255.0f;
		if (normDens < 0.20f || float(beaconRng.Double()) > normDens * 0.90f) continue;

		const float sigmaZ = 240.0f + 680.0f * std::exp(-(r * r) / (12000.0f * 12000.0f));
		const float wz = (float(beaconRng.Double()) + float(beaconRng.Double()) - 1.0f) * sigmaZ;
		const float coreRad = 85.0f + 95.0f * float(beaconRng.Double());
		const float haloRad = 300.0f + 380.0f * float(beaconRng.Double());

		const double typeRoll = beaconRng.Double();
		Color coreCol, haloCol;
		if (typeRoll < 0.48) {
			// Blue Supergiant
			coreCol = Color(240, 250, 255, 225);
			haloCol = Color(135, 205, 255, 110);
		} else if (typeRoll < 0.78) {
			// Golden Hypergiant
			coreCol = Color(255, 248, 225, 225);
			haloCol = Color(255, 210, 105, 105);
		} else {
			// Red Supergiant
			coreCol = Color(255, 215, 180, 220);
			haloCol = Color(255, 105, 55, 100);
		}
		m_galaxyBeacons.push_back({ vector3f(wx, wy, wz), coreRad, haloRad, coreCol, haloCol, 0.0f, 0.0f, 0.0f });
	}

	// 4B. ~45 Blooming Pulsar / Neutron Stars with bipolar relativistic jets
	int pulsarCount = 0;
	for (int attempt = 0; attempt < 1500 && pulsarCount < 45; ++attempt) {
		const float u = float(beaconRng.Double());
		const float r = 3800.0f + (galRad * 0.90f - 3800.0f) * std::pow(u, 0.65f);
		const float theta = float(beaconRng.Double()) * 2.0f * float(M_PI);
		const float wx = corePos.x + r * std::cos(theta);
		const float wy = corePos.y + r * std::sin(theta);
		const int sx = int(std::floor(wx / Sector::SIZE));
		const int sy = int(std::floor(wy / Sector::SIZE));

		const float normDens = float(m_context.galaxy->GetSectorDensity(sx, sy, 0)) / 255.0f;
		if (normDens < 0.30f || float(beaconRng.Double()) > normDens * 0.85f) continue;

		const float sigmaZ = 260.0f + 540.0f * std::exp(-(r * r) / (12000.0f * 12000.0f));
		const float wz = (float(beaconRng.Double()) + float(beaconRng.Double()) - 1.0f) * sigmaZ;
		const float coreRad = 95.0f + 70.0f * float(beaconRng.Double());
		const float haloRad = 340.0f + 280.0f * float(beaconRng.Double());
		const float jetLen = 420.0f + 480.0f * float(beaconRng.Double());
		const float jetAng = float(beaconRng.Double()) * float(M_PI);
		const float phase = float(beaconRng.Double()) * 2.0f * float(M_PI);

		const bool violetTint = (beaconRng.Double() < 0.32);
		const Color coreCol(230, 252, 255, 235);
		const Color haloCol = violetTint ? Color(180, 165, 255, 120) : Color(95, 235, 255, 125);
		m_galaxyBeacons.push_back({ vector3f(wx, wy, wz), coreRad, haloRad, coreCol, haloCol, jetLen, jetAng, phase });
		++pulsarCount;
	}

	// 4C. ~75 Bright Stellar Nursery 3D Bloom Halos anchored to local density peaks
	int nurseryCount = 0;
	for (int attempt = 0; attempt < 3600 && nurseryCount < 75; ++attempt) {
		const float u = float(beaconRng.Double());
		const float r = 7000.0f + (galRad * 0.90f - 7000.0f) * std::pow(u, 0.60f);
		const float theta = float(beaconRng.Double()) * 2.0f * float(M_PI);
		const float wx = corePos.x + r * std::cos(theta);
		const float wy = corePos.y + r * std::sin(theta);
		const int sx = int(std::floor(wx / Sector::SIZE));
		const int sy = int(std::floor(wy / Sector::SIZE));

		const float normDens = float(m_context.galaxy->GetSectorDensity(sx, sy, 0)) / 255.0f;
		if (normDens < 0.30f) continue;

		const float dN = float(m_context.galaxy->GetSectorDensity(sx, sy + 32, 0)) / 255.0f;
		const float dS = float(m_context.galaxy->GetSectorDensity(sx, sy - 32, 0)) / 255.0f;
		const float dE = float(m_context.galaxy->GetSectorDensity(sx + 32, sy, 0)) / 255.0f;
		const float dW = float(m_context.galaxy->GetSectorDensity(sx - 32, sy, 0)) / 255.0f;
		const float prominence = normDens - 0.25f * (dN + dS + dE + dW);
		if (prominence <= 0.040f) continue;

		const float sigmaZ = 180.0f + 320.0f * std::exp(-(r * r) / (15000.0f * 15000.0f));
		const float wz = (float(beaconRng.Double()) + float(beaconRng.Double()) - 1.0f) * sigmaZ;
		const float coreRad = 240.0f + 180.0f * float(beaconRng.Double());
		const float haloRad = 650.0f + 600.0f * float(beaconRng.Double());

		const bool hAlpha = (beaconRng.Double() < 0.58);
		const Color coreCol = hAlpha ? Color(255, 215, 225, 145) : Color(235, 248, 255, 145);
		const Color haloCol = hAlpha ? Color(255, 95, 130, 82)   : Color(125, 215, 255, 82);
		m_galaxyBeacons.push_back({ vector3f(wx, wy, wz), coreRad, haloRad, coreCol, haloCol, 0.0f, 0.0f, 0.0f });
		++nurseryCount;
	}
}

void SectorMap::UpdateRegionalStarField(const vector3f &centerLy)
{
	m_regionalStarPos.clear();
	m_regionalStarBaseColor.clear();
	m_lastRegionalCenterLy = centerLy;

	if (!m_context.galaxy)
		return;

	const int targetRegionalStars = 28000;
	m_regionalStarPos.reserve(targetRegionalStars);
	m_regionalStarBaseColor.reserve(targetRegionalStars);
	std::vector<float> regionalStarSizes;
	regionalStarSizes.reserve(targetRegionalStars);

	Random rng(0x7A1F2C5B);
	const float maxRadiusLy = 4200.0f;

	for (int attempt = 0; attempt < targetRegionalStars * 5 && int(m_regionalStarPos.size()) < targetRegionalStars; ++attempt) {
		const float u = float(rng.Double());
		// Bias slightly toward the focal center for crisp regional star density
		const float r = maxRadiusLy * std::pow(u, 0.45f);
		const float theta = float(rng.Double()) * 2.0f * float(M_PI);
		const float phi = std::acos(2.0f * float(rng.Double()) - 1.0f);

		const float x = centerLy.x + r * std::sin(phi) * std::cos(theta);
		const float y = centerLy.y + r * std::sin(phi) * std::sin(theta);
		// Flatten vertically to match realistic galactic disc scale height (~320 ly)
		const float z = (centerLy.z + r * std::cos(phi)) * 0.35f;

		const int sx = int(std::floor(x / Sector::SIZE));
		const int sy = int(std::floor(y / Sector::SIZE));
		const int sz = int(std::floor(z / Sector::SIZE));

		const Uint8 dens = m_context.galaxy->GetSectorDensity(sx, sy, sz);
		if (dens == 0)
			continue;

		const float normDens = float(dens) / 255.0f;
		if (float(rng.Double()) > normDens * 1.15f)
			continue;

		// Exact star position with sub-sector jitter
		const float ox = float(rng.Double() * Sector::SIZE);
		const float oy = float(rng.Double() * Sector::SIZE);
		const float oz = float(rng.Double() * Sector::SIZE);
		m_regionalStarPos.push_back(vector3f(float(sx) * Sector::SIZE + ox, float(sy) * Sector::SIZE + oy, float(sz) * Sector::SIZE + oz));

		// Spectral type determination matching stellar population distribution
		const double stRoll = rng.Double();
		Uint8 cr, cg, cb, ca;
		float starSize = 0.65f;
		if (stRoll < 0.05) {
			// Type O/B: luminous blue giant with strong bloom halo
			cr = 180; cg = 210; cb = 255; ca = 245;
			starSize = (rng.Double() < 0.35) ? (2.40f + 1.40f * float(rng.Double())) : (1.65f + 0.95f * float(rng.Double()));
		} else if (stRoll < 0.18) {
			// Type A: bright white star
			cr = 225; cg = 235; cb = 255; ca = 225;
			starSize = (rng.Double() < 0.10) ? (2.40f + 1.10f * float(rng.Double())) : (1.10f + 0.70f * float(rng.Double()));
		} else if (stRoll < 0.38) {
			// Type F/G: yellow-white / solar type
			cr = 255; cg = 245; cb = 195; ca = 205;
			starSize = 0.80f + 0.45f * float(rng.Double());
		} else if (stRoll < 0.68) {
			// Type K: orange star
			cr = 255; cg = 190; cb = 115; ca = 185;
			starSize = 0.65f + 0.35f * float(rng.Double());
		} else {
			// Type M: red dwarf
			cr = 255; cg = 135; cb = 90; ca = 160;
			starSize = 0.60f + 0.25f * float(rng.Double());
		}

		m_regionalStarBaseColor.push_back(Color(cr, cg, cb, ca));
		regionalStarSizes.push_back(Clamp(starSize, 0.60f, 3.80f));
	}

	if (!m_regionalStarPos.empty()) {
		m_regionalStarPoints.reset(new Graphics::Drawables::PointSprites());
		m_regionalStarPoints->SetData(int(m_regionalStarPos.size()), m_regionalStarPos.data(), m_regionalStarBaseColor.data(), regionalStarSizes.data());
	} else {
		m_regionalStarPoints.reset();
	}
}

void SectorMap::DrawMacroGalaxyBackground(const matrix4x4f &modelview)
{
	PROFILE_SCOPED()
	InitMacroGalaxy();

	if (m_macroAlpha <= 0.01f)
		return;

	auto &renderer = m_context.renderer;
	const vector3f corePos = GetGalacticCorePositionLy();
	const float galRad = GetGalaxyRadiusLy();

	if (renderer->IsEnhancedGraphicsEnabled() && m_galaxyVolumeMat.Valid() && m_galaxyDensityTex.Valid()) {
		const float aspect = m_size.x / std::max(m_size.y, 1.0f);
		const float tanHalfFov = std::tan(DEG2RAD(20.0f));
		const float camDist = 10.0f + 10.0f * m_zoom;
		const matrix3x3f invRot = modelview.GetOrient().Transpose();
		const vector3f camOriginLy = m_pos * Sector::SIZE + invRot * vector3f(0.0f, 0.0f, camDist);
		const vector3f camRight = invRot * vector3f(1.0f, 0.0f, 0.0f);
		const vector3f camUp    = invRot * vector3f(0.0f, 1.0f, 0.0f);
		const vector3f camFwd   = invRot * vector3f(0.0f, 0.0f, -1.0f);

		m_galaxyVolumeMat->SetPushConstant("uCamPos"_hash, camOriginLy, m_zoom);
		m_galaxyVolumeMat->SetPushConstant("uCamRight"_hash, camRight * (aspect * tanHalfFov), m_macroAlpha);
		m_galaxyVolumeMat->SetPushConstant("uCamUp"_hash, camUp * tanHalfFov, m_regionalAlpha);
		m_galaxyVolumeMat->SetPushConstant("uCamFwd"_hash, camFwd, galRad);
		m_galaxyVolumeMat->SetPushConstant("uCorePos"_hash, corePos, 0.0f);

		renderer->SetTransform(matrix4x4f::Identity);
		renderer->DrawBuffer(m_galaxyVolumeVerts.get(), m_galaxyVolumeMat.Get());
		return;
	}

	// Classic Fallback: 2D multi-plane disc stack using galaxy_4k.png
	const matrix3x3f camOrient = modelview.GetOrient().Transpose();
	m_galaxyDiscVerts->Clear();

	auto addDiscLayer = [&](float zOffset, float radialScale, const Color &tint, float alphaScale) {
		const Uint8 a = Uint8(Clamp(m_macroAlpha * alphaScale * 255.0f, 0.0f, 255.0f));
		if (a == 0) return;
		const Color c(tint.r, tint.g, tint.b, a);
		const float rScaled = galRad * radialScale;
		const float xMin = corePos.x - rScaled;
		const float xMax = corePos.x + rScaled;
		const float yMin = corePos.y - rScaled;
		const float yMax = corePos.y + rScaled;

		const vector3f pTL(xMin, yMax, zOffset);
		const vector3f pBL(xMin, yMin, zOffset);
		const vector3f pBR(xMax, yMin, zOffset);
		const vector3f pTR(xMax, yMax, zOffset);

		m_galaxyDiscVerts->Add(pTL, c, vector2f(0.0f, 0.0f));
		m_galaxyDiscVerts->Add(pBL, c, vector2f(0.0f, 1.0f));
		m_galaxyDiscVerts->Add(pBR, c, vector2f(1.0f, 1.0f));

		m_galaxyDiscVerts->Add(pTL, c, vector2f(0.0f, 0.0f));
		m_galaxyDiscVerts->Add(pBR, c, vector2f(1.0f, 1.0f));
		m_galaxyDiscVerts->Add(pTR, c, vector2f(1.0f, 0.0f));
	};

	const float discAlphaScale = Clamp((m_zoom - 35.0f) / 120.0f, 0.15f, 1.0f);
	struct DiscLayer {
		float zOffset;
		float radialScale;
		Color tint;
		float alpha;
	};
	const DiscLayer layers[5] = {
		{ -480.0f, 0.96f, Color(230, 220, 245), 0.10f },
		{ -200.0f, 0.99f, Color(245, 242, 255), 0.18f },
		{    0.0f, 1.00f, Color(255, 255, 255), 0.92f },
		{  200.0f, 0.99f, Color(245, 242, 255), 0.18f },
		{  480.0f, 0.96f, Color(230, 220, 245), 0.10f },
	};
	const float camViewZ = (camOrient * vector3f(0.0f, 0.0f, 1.0f)).z;
	if (camViewZ >= 0.0f) {
		for (int i = 0; i < 5; ++i)
			addDiscLayer(layers[i].zOffset, layers[i].radialScale, layers[i].tint, discAlphaScale * layers[i].alpha);
	} else {
		for (int i = 4; i >= 0; --i)
			addDiscLayer(layers[i].zOffset, layers[i].radialScale, layers[i].tint, discAlphaScale * layers[i].alpha);
	}

	renderer->SetTransform(modelview);
	renderer->DrawBuffer(m_galaxyDiscVerts.get(), m_galaxyDiscMat.Get());
}

void SectorMap::DrawMacroGalaxy(const matrix4x4f &modelview)
{
	PROFILE_SCOPED()
	InitMacroGalaxy();

	auto &renderer = m_context.renderer;
	const vector3f corePos = GetGalacticCorePositionLy();

	// 1. 3D Volumetric Glow Billboards & Global 3D Star Cloud
	const matrix3x3f camOrient = modelview.GetOrient().Transpose();
	const vector3f camRight = camOrient * vector3f(1.0f, 0.0f, 0.0f);
	const vector3f camUp    = camOrient * vector3f(0.0f, 1.0f, 0.0f);

	auto addGlowQuad = [&](const vector3f &centerLy, float radiusLy, const Color &col) {
		if (col.a == 0) return;
		const vector3f r1 = (camRight - camUp) * radiusLy;
		const vector3f r2 = (camRight + camUp) * radiusLy;
		m_galaxyGlowVerts->Add(centerLy - r1, col, vector2f(0.0f, 0.0f));
		m_galaxyGlowVerts->Add(centerLy - r2, col, vector2f(0.0f, 1.0f));
		m_galaxyGlowVerts->Add(centerLy + r2, col, vector2f(1.0f, 0.0f));

		m_galaxyGlowVerts->Add(centerLy + r2, col, vector2f(1.0f, 0.0f));
		m_galaxyGlowVerts->Add(centerLy - r2, col, vector2f(0.0f, 1.0f));
		m_galaxyGlowVerts->Add(centerLy + r1, col, vector2f(1.0f, 1.0f));
	};

	m_galaxyGlowVerts->Clear();

	if (m_macroAlpha > 0.01f) {
		// Only emit legacy halo.dds core/arm puffs when Enhanced Graphics is OFF
		if (!renderer->IsEnhancedGraphicsEnabled()) {
			const float glowFade = Clamp((m_zoom - 25.0f) / 90.0f, 0.2f, 1.0f) * m_macroAlpha;
			for (const auto &gb : m_galaxyGlowBillboards) {
				Color gc = gb.color;
				gc.a = Uint8(Clamp(float(gb.color.a) * glowFade, 0.0f, 255.0f));
				addGlowQuad(gb.posLy, gb.radiusLy, gc);
			}
		}

		// Render 3D Blooming Large Stars, Pulsars with Relativistic Jets & Stellar Nursery Halos
		const float beaconFade = Clamp((m_zoom - 30.0f) / 110.0f, 0.15f, 1.0f) * m_macroAlpha;
		const float timeSec = float(SDL_GetTicks()) * 0.001f;
		for (const auto &b : m_galaxyBeacons) {
			const bool isPulsar = (b.jetLengthLy > 0.0f);
			const float shimmer = isPulsar ? (0.78f + 0.22f * std::sin(timeSec * 3.8f + b.pulsePhase)) : 1.0f;

			Color hc = b.haloColor;
			hc.a = Uint8(Clamp(float(b.haloColor.a) * beaconFade * shimmer, 0.0f, 255.0f));
			addGlowQuad(b.posLy, b.haloRadiusLy, hc);

			Color cc = b.coreColor;
			cc.a = Uint8(Clamp(float(b.coreColor.a) * beaconFade * shimmer, 0.0f, 255.0f));
			addGlowQuad(b.posLy, b.coreRadiusLy, cc);

			if (isPulsar && hc.a > 2) {
				const float cAng = std::cos(b.jetAngleRad);
				const float sAng = std::sin(b.jetAngleRad);
				const vector3f dir = camRight * cAng + camUp * sAng;
				const vector3f perp = camRight * (-sAng) + camUp * cAng;
				const float halfLen = b.jetLengthLy * (0.85f + 0.15f * shimmer);
				const float halfWid = b.jetLengthLy * 0.08f;

				Color jc = b.haloColor;
				jc.a = Uint8(Clamp(float(b.haloColor.a) * 1.15f * beaconFade * shimmer, 0.0f, 255.0f));

				const vector3f p0 = b.posLy - dir * halfLen - perp * halfWid;
				const vector3f p1 = b.posLy - dir * halfLen + perp * halfWid;
				const vector3f p2 = b.posLy + dir * halfLen + perp * halfWid;
				const vector3f p3 = b.posLy + dir * halfLen - perp * halfWid;

				m_galaxyGlowVerts->Add(p0, jc, vector2f(0.0f, 0.0f));
				m_galaxyGlowVerts->Add(p1, jc, vector2f(0.0f, 1.0f));
				m_galaxyGlowVerts->Add(p2, jc, vector2f(1.0f, 1.0f));

				m_galaxyGlowVerts->Add(p0, jc, vector2f(0.0f, 0.0f));
				m_galaxyGlowVerts->Add(p2, jc, vector2f(1.0f, 1.0f));
				m_galaxyGlowVerts->Add(p3, jc, vector2f(1.0f, 0.0f));
			}
		}

		// Draw 3D volumetric star particle cloud (LOD 0 - Global Milky Way Cloud - 60,000 points)
		if (m_galaxyCloudPoints && m_macroStarCloudMat) {
			const float ptScale = Clamp(1.15f * (renderer->GetWindowHeight() / 720.0f), 0.75f, 3.0f);
			m_macroStarCloudMat->emissive = Color(255, 255, 255, Uint8(Clamp(m_macroAlpha * 255.0f, 0.0f, 255.0f)));
			m_macroStarCloudMat->SetPushConstant("starBoost"_hash, vector3f(ptScale, 1.45f, 0.0f), 0.0f);
			renderer->SetTransform(modelview);
			m_galaxyCloudPoints->Draw(renderer, m_macroStarCloudMat.Get());
		}
	}

	// Add 3D interior glow for visible Faction Bubbles & Sol so regional space has warm 3D volume
	if (m_voronoiAlpha > 0.01f) {
		const float bubbleScaleFade = Clamp(1.0f - (m_zoom - 750.0f) / 1600.0f, 0.0f, 1.0f);
		const float fGlowAlpha = m_voronoiAlpha * bubbleScaleFade;
		if (fGlowAlpha > 0.01f) {
			for (const auto &site : m_factionSites) {
				if (m_hiddenFactions.find(site.faction) != m_hiddenFactions.end()) continue;
				const bool isSelected = (site.faction == m_selectedFaction);
				Color gc = site.faction->colour;
				gc.a = Uint8(Clamp((isSelected ? 75.0f : 32.0f) * fGlowAlpha, 0.0f, 255.0f));
				addGlowQuad(site.homePosLy, site.radiusLy * (isSelected ? 1.85f : 1.45f), gc);
			}
		}
	}

	if (!m_galaxyGlowVerts->IsEmpty()) {
		renderer->SetTransform(modelview);
		renderer->DrawBuffer(m_galaxyGlowVerts.get(), m_galaxyGlowMat.Get());
	}

	// 2. Render Regional 3D Star Cloud (LOD 1 - 150 to 4,200 ly, 28,000 points)
	if (m_regionalAlpha > 0.01f) {
		const vector3f curCenterLy = m_pos * Sector::SIZE;
		if ((curCenterLy - m_lastRegionalCenterLy).Length() > 350.0f || m_regionalStarPos.empty()) {
			UpdateRegionalStarField(curCenterLy);
		}
		if (m_regionalStarPoints && m_macroStarCloudMat) {
			const float ptScale = Clamp(1.40f * (renderer->GetWindowHeight() / 720.0f), 0.85f, 3.5f);
			m_macroStarCloudMat->emissive = Color(255, 255, 255, Uint8(Clamp(m_regionalAlpha * 255.0f, 0.0f, 255.0f)));
			m_macroStarCloudMat->SetPushConstant("starBoost"_hash, vector3f(ptScale, 1.30f, 0.0f), 0.0f);
			renderer->SetTransform(modelview);
			m_regionalStarPoints->Draw(renderer, m_macroStarCloudMat.Get());
		}
	}

	// 2. Build 3D Galactic Plane Grid, Range Rings, Voronoi Borders & 3D Beacons
	m_macroLineVerts->Clear();

	auto addCircleXY = [&](const vector3f &center, float radius, int segments, const Color &col) {
		const std::vector<vector2f> &unit = GetUnitCircle(segments);
		for (int s = 0; s < segments; ++s) {
			m_macroLineVerts->Add(center + vector3f(unit[s].x * radius, unit[s].y * radius, 0.0f), col);
			m_macroLineVerts->Add(center + vector3f(unit[s + 1].x * radius, unit[s + 1].y * radius, 0.0f), col);
		}
	};

	// A. Galactic Core Polar Coordinate Grid & Light-Year Range Rings
	if (m_macroAlpha > 0.01f) {
		const Uint8 gridAlpha = Uint8(95.0f * m_macroAlpha);
		const Uint8 solOrbitAlpha = Uint8(150.0f * m_macroAlpha);
		const Color gridCol(50, 110, 155, gridAlpha);
		const Color cardinalCol(75, 155, 210, Uint8(135.0f * m_macroAlpha));
		const Color solOrbitCol(70, 185, 220, solOrbitAlpha);

		const float coreRings[] = { 10000.0f, 20000.0f, 30000.0f, 40000.0f, 50000.0f };
		for (float r : coreRings) {
			addCircleXY(corePos, r, 128, gridCol);
		}
		// Sol's 25,000 ly Galactic Orbit Ring
		addCircleXY(corePos, 25000.0f, 144, solOrbitCol);

		// 12 Polar Radial Azimuth Spokes every 30 degrees
		for (int i = 0; i < 12; ++i) {
			const float ang = DEG2RAD(float(i * 30));
			const vector3f dir(std::cos(ang), std::sin(ang), 0.0f);
			const Color &c = (i % 3 == 0) ? cardinalCol : gridCol;
			m_macroLineVerts->Add(corePos + dir * 2500.0f, c);
			m_macroLineVerts->Add(corePos + dir * 50000.0f, c);
		}
	}

	// B. Sol / Human Bubble Range Rings (100 ly, 250 ly, 500 ly, 1000 ly, 2500 ly)
	if (m_voronoiAlpha > 0.01f) {
		const float bubbleFade = Clamp(1.0f - (m_zoom - 600.0f) / 1800.0f, 0.15f, 1.0f);
		const Uint8 bAlpha = Uint8(120.0f * m_voronoiAlpha * bubbleFade);
		const Color bubbleRingCol(65, 155, 145, bAlpha);
		const Color bubbleOuterCol(95, 200, 185, Uint8(165.0f * m_voronoiAlpha));

		addCircleXY(vector3f(0.0f), 100.0f, 64, bubbleRingCol);
		addCircleXY(vector3f(0.0f), 250.0f, 72, bubbleRingCol);
		addCircleXY(vector3f(0.0f), 500.0f, 96, bubbleOuterCol);
		if (m_macroAlpha > 0.05f) {
			addCircleXY(vector3f(0.0f), 1000.0f, 96, bubbleRingCol);
			addCircleXY(vector3f(0.0f), 2500.0f, 96, bubbleRingCol);
		}
	}

	// C. 3D Faction Territory Bubbles (Translucent Fresnel 3D Spheres + 3D Spherical Contours & Anchor Stems)
	auto resolveFactionVisual = [&](const Faction *f, Color &colOut, float &alphaMultOut, bool &highlightOut) {
		if (!f) {
			colOut = Color::WHITE;
			alphaMultOut = m_neutralBubbleDimFactor;
			highlightOut = false;
			return;
		}
		auto it = m_factionTintOverrides.find(f->name);
		if (it != m_factionTintOverrides.end()) {
			colOut = it->second.color;
			alphaMultOut = it->second.alphaScale;
			highlightOut = it->second.highlight;
		} else {
			colOut = f->colour;
			alphaMultOut = m_neutralBubbleDimFactor;
			highlightOut = false;
		}
	};

	if (m_voronoiAlpha > 0.01f) {
		const float bubbleZoomFade = Clamp(1.0f - (m_zoom - 900.0f) / 1800.0f, 0.10f, 1.0f);
		const float effBubbleAlpha = m_voronoiAlpha * bubbleZoomFade;

		// 1) Render 3D Translucent Fresnel Spheres at each faction's 3D Homeworld coordinates
		if (m_sphere && m_bubbleMat && effBubbleAlpha > 0.02f) {
			struct SortedBubble {
				const FactionSite *site;
				float eyeZ;
			};
			std::vector<SortedBubble> sortedBubbles;
			sortedBubbles.reserve(m_factionSites.size());
			for (const auto &site : m_factionSites) {
				if (m_hiddenFactions.find(site.faction) != m_hiddenFactions.end()) continue;
				const vector3f eyePos = modelview * site.homePosLy;
				sortedBubbles.push_back({ &site, eyePos.z });
			}
			// Sort back-to-front in camera space (more negative Z is farther from camera)
			std::sort(sortedBubbles.begin(), sortedBubbles.end(), [](const SortedBubble &a, const SortedBubble &b) {
				return a.eyeZ < b.eyeZ;
			});

			for (const auto &sb : sortedBubbles) {
				const FactionSite &site = *sb.site;
				const bool isSelected = (site.faction == m_selectedFaction);
				const bool isMajor = site.faction->IsMajor();
				const bool isMinor = !isMajor && !site.faction->GetParentFaction().empty();

				const matrix4x4f bubbleTrans = modelview * matrix4x4f::Translation(site.homePosLy) * matrix4x4f::ScaleMatrix(site.radiusLy);
				renderer->SetTransform(bubbleTrans);

				Color bCol;
				float alphaMult = 1.0f;
				bool isHighlighted = false;
				resolveFactionVisual(site.faction, bCol, alphaMult, isHighlighted);
				if (isSelected) {
					bCol.r = Uint8(std::min(255, int(bCol.r) + 50));
					bCol.g = Uint8(std::min(255, int(bCol.g) + 50));
					bCol.b = Uint8(std::min(255, int(bCol.b) + 50));
					bCol.a = Uint8(Clamp(225.0f * effBubbleAlpha, 0.0f, 255.0f));
				} else if (isMajor) {
					bCol.a = Uint8(Clamp(170.0f * effBubbleAlpha * alphaMult, 0.0f, 255.0f));
				} else if (isMinor) {
					bCol.a = Uint8(Clamp(118.0f * effBubbleAlpha * alphaMult, 0.0f, 255.0f));
				} else {
					bCol.a = Uint8(Clamp(115.0f * effBubbleAlpha * alphaMult, 0.0f, 255.0f));
				}

				m_bubbleMat->diffuse = bCol;
				m_sphere->Draw(renderer, m_bubbleMat.Get());

				// Additive rim glow pass for selected, highlighted, or major superpower bubbles
				if (m_bubbleGlowMat && (isSelected || isMajor || isHighlighted)) {
					Color gCol = bCol;
					const float glowBase = isSelected ? 150.0f : (isHighlighted ? 120.0f : 85.0f);
					gCol.a = Uint8(Clamp(glowBase * effBubbleAlpha * (isSelected ? 1.0f : alphaMult), 0.0f, 255.0f));
					m_bubbleGlowMat->diffuse = gCol;
					m_sphere->Draw(renderer, m_bubbleGlowMat.Get());
				}
			}
		}

		// 2) Render 3D Spherical Bubble Contours & 3D Intersection Rings
		auto blocName = [](const Faction *f) -> const std::string & {
			return f->GetParentFaction().empty() ? f->name : f->GetParentFaction();
		};
		for (const auto &edge : m_voronoiEdges) {
			if (m_hiddenFactions.find(edge.factionA) != m_hiddenFactions.end()) continue;
			if (edge.factionB && m_hiddenFactions.find(edge.factionB) != m_hiddenFactions.end()) continue;

			const bool isSelected = (m_selectedFaction != nullptr) &&
				(edge.factionA == m_selectedFaction || edge.factionB == m_selectedFaction);
			const bool isIntersection = (edge.factionB != nullptr);
			const bool isCrossBloc = isIntersection && (blocName(edge.factionA) != blocName(edge.factionB));

			Color colA, colB;
			float alphaA = 1.0f, alphaB = 1.0f;
			bool hlA = false, hlB = false;
			resolveFactionVisual(edge.factionA, colA, alphaA, hlA);
			if (isIntersection) resolveFactionVisual(edge.factionB, colB, alphaB, hlB);
			const float edgeDim = isSelected ? 1.0f : (isIntersection ? std::max(alphaA, alphaB) : alphaA);

			Color col = colA;
			if (isIntersection && !isSelected) {
				col.r = Uint8((int(colA.r) + int(colB.r)) / 2);
				col.g = Uint8((int(colA.g) + int(colB.g)) / 2);
				col.b = Uint8((int(colA.b) + int(colB.b)) / 2);
			}
			if (isSelected) {
				col = m_selectedFaction->colour;
				col.r = Uint8(std::min(255, int(col.r) + 65));
				col.g = Uint8(std::min(255, int(col.g) + 65));
				col.b = Uint8(std::min(255, int(col.b) + 65));
				col.a = Uint8(Clamp((isIntersection ? 255.0f : 220.0f) * effBubbleAlpha, 0.0f, 255.0f));
			} else if (isCrossBloc) {
				col.a = Uint8(Clamp(220.0f * effBubbleAlpha * edgeDim, 0.0f, 255.0f));
			} else if (!isIntersection) {
				float edgeAlpha = 125.0f;
				if (edge.factionA->IsMajor()) {
					edgeAlpha = 165.0f;
				} else if (edge.factionA->GetParentFaction().empty()) {
					edgeAlpha = 125.0f;
				}
				col.a = Uint8(Clamp(edgeAlpha * effBubbleAlpha * edgeDim, 0.0f, 255.0f));
			} else {
				col.a = Uint8(Clamp(95.0f * effBubbleAlpha * edgeDim, 0.0f, 255.0f));
			}

			m_macroLineVerts->Add(edge.p0, col);
			m_macroLineVerts->Add(edge.p1, col);
		}

		// 3) Draw 3D vertical reference stems from faction bubble centers to the Z=0 galactic plane
		for (const auto &site : m_factionSites) {
			if (m_hiddenFactions.find(site.faction) != m_hiddenFactions.end()) continue;
			const bool isSelected = (site.faction == m_selectedFaction);
			const bool isMajor = site.faction->IsMajor();
			const bool isDistantEnclave = (site.homePosLy.Length() > 1000.0f);
			if (!isSelected && !isMajor && !isDistantEnclave && std::fabs(site.homePosLy.z) < 15.0f) continue;

			Color hCol;
			float alphaMult = 1.0f;
			bool hl = false;
			resolveFactionVisual(site.faction, hCol, alphaMult, hl);
			hCol.a = Uint8(Clamp((isSelected ? 235.0f : ((isMajor || isDistantEnclave || hl) ? 140.0f : 65.0f)) * effBubbleAlpha * (isSelected ? 1.0f : alphaMult), 0.0f, 255.0f));
			const vector3f planePt(site.homePosLy.x, site.homePosLy.y, 0.0f);
			m_macroLineVerts->Add(planePt, hCol);
			m_macroLineVerts->Add(site.homePosLy, hCol);
			if (isSelected || isMajor || isDistantEnclave) {
				const float rRet = std::max(6.0f, m_zoom * (isSelected ? 0.12f : 0.07f));
				addCircleXY(planePt, rRet, 24, hCol);
			}
		}
	}

	// D. 3D Scale-Adaptive Reticles & Stems for Player ("YOU ARE HERE"), Sol, and Selected System
	if (m_voronoiAlpha > 0.01f) {
		const float markerScale = std::max(4.0f, m_zoom * 0.14f);
		const Color playerCol(65, 225, 255, Uint8(245.0f * m_voronoiAlpha));
		const vector3f playerPlane(m_playerPosLy.x, m_playerPosLy.y, 0.0f);

		// Vertical stem from galactic plane to player's 3D position + elevated beacon stem
		const float beaconHeight = std::max(20.0f, m_zoom * 0.35f);
		m_macroLineVerts->Add(playerPlane, playerCol);
		m_macroLineVerts->Add(m_playerPosLy + vector3f(0.0f, 0.0f, beaconHeight), playerCol);

		// Concentric reticle rings on the galactic plane around Player position
		addCircleXY(playerPlane, markerScale, 32, playerCol);
		addCircleXY(playerPlane, markerScale * 1.8f, 32, Color(65, 225, 255, Uint8(140.0f * m_voronoiAlpha)));

		if (m_hasSelectedMarker && (m_selectedPosLy - m_playerPosLy).Length() > 1.0f) {
			const Color selCol(80, 255, 130, Uint8(220.0f * m_voronoiAlpha));
			const vector3f selPlane(m_selectedPosLy.x, m_selectedPosLy.y, 0.0f);
			m_macroLineVerts->Add(selPlane, selCol);
			m_macroLineVerts->Add(m_selectedPosLy + vector3f(0.0f, 0.0f, beaconHeight * 0.75f), selCol);
			addCircleXY(selPlane, markerScale * 0.85f, 24, selCol);
			// Direct navigation line from Player to Selected target
			m_macroLineVerts->Add(m_playerPosLy, playerCol);
			m_macroLineVerts->Add(m_selectedPosLy, selCol);
		}
	}

	// E. Plan K: Dashed Expansion Corridors (Staging Depot -> Target Prospect)
	if (m_drawExpansionOverlay && !m_expansionCorridors.empty() && m_voronoiAlpha > 0.01f) {
		const float corrFade = m_voronoiAlpha * Clamp(1.0f - (m_zoom - 650.0f) / 1400.0f, 0.0f, 1.0f);
		if (corrFade > 0.02f) {
			const float pulse = 0.75f + 0.25f * std::sin(float(SDL_GetTicks()) * 0.004f);
			const int totalDashes = 16;
			for (const auto &c : m_expansionCorridors) {
				const vector3f delta = c.toLy - c.fromLy;
				if (delta.LengthSqr() < 0.01f) continue;

				for (int d = 0; d < totalDashes; ++d) {
					const float t0 = float(d) / float(totalDashes);
					const float t1 = (float(d) + 0.55f) / float(totalDashes);
					const bool doneSeg = (t0 <= c.progress);

					Color segCol = c.color;
					float alphaBase = doneSeg ? 185.0f : 75.0f;
					if (c.inTransit) {
						alphaBase = 215.0f * pulse;
					}
					segCol.a = Uint8(Clamp(alphaBase * corrFade, 0.0f, 255.0f));
					m_macroLineVerts->Add(c.fromLy + delta * t0, segCol);
					m_macroLineVerts->Add(c.fromLy + delta * t1, segCol);
				}

				Color ringCol = c.color;
				ringCol.a = Uint8(Clamp((c.inTransit ? 225.0f * pulse : 140.0f) * corrFade, 0.0f, 255.0f));
				addCircleXY(c.toLy, std::max(2.0f, m_zoom * 0.06f), 16, ringCol);
			}
		}
	}

	if (!m_macroLineVerts->IsEmpty()) {
		renderer->SetTransform(modelview);
		m_macroLines.SetData(m_macroLineVerts->GetNumVerts(), &m_macroLineVerts->position[0], &m_macroLineVerts->diffuse[0]);
		m_macroLines.Draw(renderer, m_lineMat.Get());
	}

	PutMacroLabels(modelview);
}

void SectorMap::PutMacroLabels(const matrix4x4f &modelview)
{
	PROFILE_SCOPED()
	if (m_voronoiAlpha < 0.25f) return;

	auto &renderer = m_context.renderer;
	renderer->SetTransform(modelview);

	std::vector<ImRect> placedBoxes;
	ImFont *labelFont = m_labels.starLabelFont ? m_labels.starLabelFont : ImGui::GetFont();
	const float labelFSize = float(m_labels.fontSize);

	auto estimateBox = [&](const vector3f &sp, float radius, const std::string &title, const std::string &subtitle) -> ImRect {
		const ImVec2 ts1 = labelFont->CalcTextSizeA(labelFSize, FLT_MAX, -1.0f, title.c_str());
		const ImVec2 ts2 = subtitle.empty() ? ImVec2(0, 0) : labelFont->CalcTextSizeA(labelFSize * 0.85f, FLT_MAX, -1.0f, subtitle.c_str());
		const float boxW = std::max(ts1.x, ts2.x) + 12.0f;
		const float boxH = ts1.y + (subtitle.empty() ? 0.0f : ts2.y + 2.0f) + 6.0f;
		float boxX = sp.x + radius + 6.0f;
		if (boxX + boxW > m_size.x - 6.0f) {
			boxX = std::max(4.0f, sp.x - radius - 6.0f - boxW);
		}
		const float boxY = Clamp(sp.y - boxH * 0.5f, 4.0f, std::max(4.0f, m_size.y - boxH - 4.0f));
		return ImRect(ImVec2(boxX - 6.0f, boxY - 6.0f), ImVec2(boxX + boxW + 6.0f, boxY + boxH + 6.0f));
	};

	auto overlapsPlaced = [&](const ImRect &cand) -> bool {
		for (const auto &b : placedBoxes) {
			if (cand.Overlaps(b)) return true;
		}
		return false;
	};

	auto addMarker = [&](const vector3f &worldPosLy, const Color &col, const std::string &title, const std::string &subtitle, float radius, const Faction *fac = nullptr) {
		vector3d sp = ProjectToMapScreen(vector3d(worldPosLy));
		if (sp.z < 0.0 && sp.x >= -100.0 && sp.x <= m_size.x + 100.0 && sp.y >= -100.0 && sp.y <= m_size.y + 100.0) {
			sp.y = m_size.y - sp.y;
			const vector3f spf(sp);
			placedBoxes.push_back(estimateBox(spf, radius, title, subtitle));
			m_labels.array.emplace_back(std::make_unique<MacroMarkerLabel>(
				m_labels, spf, col, title, subtitle, radius, worldPosLy, fac));
		}
	};

	const Uint8 alpha = Uint8(Clamp(m_voronoiAlpha * 255.0f, 0.0f, 255.0f));
	const float distPlayerToSol = m_playerPosLy.Length();

	// 1. YOU ARE HERE (Player Marker)
	char coordBuf[96];
	snprintf(coordBuf, sizeof(coordBuf), "Sol Dist: %.0f ly  |  XYZ: (%.0f, %.0f, %.0f)",
		distPlayerToSol, m_playerPosLy.x, m_playerPosLy.y, m_playerPosLy.z);
	if (distPlayerToSol < 4.0f) {
		addMarker(m_playerPosLy, Color(75, 230, 255, alpha), "YOU ARE HERE [SOL]", coordBuf, 9.0f);
	} else {
		addMarker(m_playerPosLy, Color(75, 230, 255, alpha), "YOU ARE HERE", coordBuf, 9.0f);
		if (m_zoom > 18.0f) {
			addMarker(vector3f(0.0f, 0.0f, 0.0f), Color(255, 215, 95, alpha), "SOL [EARTH / MARS]", "Humanity Birthplace (0, 0, 0)", 7.5f);
		}
	}

	// 2. SAGITTARIUS A* (Galactic Core)
	if (m_macroAlpha > 0.15f) {
		const vector3f corePos = GetGalacticCorePositionLy();
		const float distToCore = (m_playerPosLy - corePos).Length();
		char coreBuf[96];
		snprintf(coreBuf, sizeof(coreBuf), "Galactic Center  |  %.0f ly from Ship", distToCore);
		const Uint8 coreAlpha = Uint8(Clamp(m_macroAlpha * 255.0f, 0.0f, 255.0f));
		addMarker(corePos, Color(255, 205, 115, coreAlpha), "SAGITTARIUS A*", coreBuf, 10.0f);
	}

	// 3. Distant Frontier Enclaves (visible across full galactic disc scale)
	for (const auto &site : m_factionSites) {
		const Faction *f = site.faction;
		if (!f || m_hiddenFactions.find(f) != m_hiddenFactions.end()) continue;
		const float distSol = site.homePosLy.Length();
		if (distSol <= 1000.0f) continue;

		const bool isSelected = (f == m_selectedFaction);
		char distBuf[96];
		snprintf(distBuf, sizeof(distBuf), "Distant Enclave  |  %.0f ly from Sol", distSol);
		Color fCol = f->colour;
		fCol.a = alpha;
		addMarker(site.homePosLy, fCol, f->name, distBuf, isSelected ? 9.0f : 7.5f, f);
	}

	// 4. Major Superpowers, Selected Factions, and Zoom-Scoped Core-Viewport Labels
	if (m_zoom < 600.0f) {
		const bool isCompactViewport = (m_size.x < 750.0f || m_size.y < 550.0f);
		const int maxFactionLabels = isCompactViewport ? 5 : 10;
		int placedFactionCount = 0;

		auto makeSubtitle = [](const Faction *f, float radLy, bool isSelected, char *buf, size_t bufSz) {
			const bool isMajor = f->IsMajor();
			const bool isMinor = !isMajor && !f->GetParentFaction().empty();
			if (isMajor) {
				snprintf(buf, bufSz, "%s  •  %.0f ly", isSelected ? "Selected Major Power" : "Major Power", radLy);
			} else if (isMinor) {
				snprintf(buf, bufSz, "%s  •  %s", isSelected ? "Minor Faction" : "Minor", f->GetParentFaction().c_str());
			} else {
				snprintf(buf, bufSz, "%s  •  %.0f ly", isSelected ? "Independent State" : "Independent", radLy);
			}
		};

		// Always try to place the currently selected faction first
		for (const auto &site : m_factionSites) {
			const Faction *f = site.faction;
			if (!f || f != m_selectedFaction || m_hiddenFactions.find(f) != m_hiddenFactions.end()) continue;
			if (site.homePosLy.Length() > 1000.0f) break;

			Color fCol = f->colour;
			fCol.a = alpha;
			char subBuf[128];
			makeSubtitle(f, site.radiusLy, true, subBuf, sizeof(subBuf));
			addMarker(site.homePosLy, fCol, f->name, subBuf, 8.5f, f);
			++placedFactionCount;
			break;
		}

		// Gather candidate labels inside the core viewport, prioritizing center focus & tier
		struct LabelCand {
			const FactionSite *site;
			vector3f sp;
			int tierBucket;
			float centerDist;
		};
		std::vector<LabelCand> candidates;
		const vector3f focusLy = m_pos * Sector::SIZE;
		const float halfW = std::max(1.0f, m_size.x * 0.5f);
		const float halfH = std::max(1.0f, m_size.y * 0.5f);
		const bool tightZoom = (m_zoom < 55.0f);

		for (const auto &site : m_factionSites) {
			const Faction *f = site.faction;
			if (!f || f == m_selectedFaction || m_hiddenFactions.find(f) != m_hiddenFactions.end()) continue;
			if (site.homePosLy.Length() > 1000.0f) continue;

			const bool isMajor = f->IsMajor();
			const bool isMinor = !isMajor && !f->GetParentFaction().empty();
			const bool isIndep = !isMajor && !isMinor;

			if (isIndep && m_zoom >= 95.0f) continue;
			if (isMinor && m_zoom >= 65.0f) continue;
			if (!isMajor && (site.homePosLy - focusLy).Length() > m_zoom * 2.4f) continue;
			if ((site.homePosLy - m_playerPosLy).Length() < m_zoom * 0.45f) continue;

			vector3d sp = ProjectToMapScreen(vector3d(site.homePosLy));
			if (sp.z >= 0.0) continue;
			sp.y = m_size.y - sp.y;
			if (sp.x < m_size.x * 0.08f || sp.x > m_size.x * 0.92f ||
				sp.y < m_size.y * 0.10f || sp.y > m_size.y * 0.90f) {
				continue;
			}

			const float nx = (float(sp.x) - halfW) / halfW;
			const float ny = (float(sp.y) - halfH) / halfH;
			const float centerDist = std::sqrt(nx * nx + ny * ny);
			const int tierBucket = tightZoom ? 0 : (isMajor ? 0 : (isIndep ? 1 : 2));
			candidates.push_back({ &site, vector3f(sp), tierBucket, centerDist });
		}

		std::sort(candidates.begin(), candidates.end(), [](const LabelCand &a, const LabelCand &b) {
			if (a.tierBucket != b.tierBucket) return a.tierBucket < b.tierBucket;
			return a.centerDist < b.centerDist;
		});

		for (const auto &cand : candidates) {
			if (placedFactionCount >= maxFactionLabels) break;
			const FactionSite &site = *cand.site;
			const Faction *f = site.faction;
			char subBuf[128];
			makeSubtitle(f, site.radiusLy, false, subBuf, sizeof(subBuf));
			const float rad = f->IsMajor() ? 6.5f : 5.5f;
			const ImRect box = estimateBox(cand.sp, rad, f->name, subBuf);
			if (overlapsPlaced(box)) continue;

			Color fCol = f->colour;
			fCol.a = alpha;
			placedBoxes.push_back(box);
			m_labels.array.emplace_back(std::make_unique<MacroMarkerLabel>(
				m_labels, cand.sp, fCol, f->name, subBuf, rad, site.homePosLy, f));
			++placedFactionCount;
		}
	}
}

void SectorMap::HandleMacroClick(const ImVec2 &mpos, bool isTouchTap)
{
	if (m_size.x <= 1.0f || m_size.y <= 1.0f) return;

	const float aspect = m_size.x / m_size.y;
	const float tanHalfFov = std::tan(DEG2RAD(20.0f)); // 40 deg vertical FOV
	const float ndcX = (2.0f * mpos.x) / m_size.x - 1.0f;
	const float ndcY = 1.0f - (2.0f * mpos.y) / m_size.y;

	vector3f rayCam(ndcX * aspect * tanHalfFov, ndcY * tanHalfFov, -1.0f);
	rayCam = rayCam.Normalized();

	const float camDist = 10.0f + 10.0f * m_zoom;
	matrix4x4f invRot = matrix4x4f::Identity;
	invRot.Rotate(DEG2RAD(-m_rotZ), 0.0f, 0.0f, 1.0f);
	invRot.Rotate(DEG2RAD(-m_rotX), 1.0f, 0.0f, 0.0f);

	const vector3f targetLy = m_pos * Sector::SIZE;
	const vector3f camOriginLy = targetLy + invRot * vector3f(0.0f, 0.0f, camDist);
	const vector3f rayDirLy = (invRot * rayCam).Normalized();

	// 1. Raycast against 3D Faction Bubbles in 3D space when viewing regional/bubble scale
	if (m_zoom < 1200.0f && !m_factionSites.empty()) {
		const FactionSite *bestSite = nullptr;
		float bestT = FLT_MAX;

		for (const auto &site : m_factionSites) {
			if (m_hiddenFactions.find(site.faction) != m_hiddenFactions.end()) continue;
			const vector3f oc = camOriginLy - site.homePosLy;
			const float b = oc.Dot(rayDirLy);
			const float c = oc.Dot(oc) - site.radiusLy * site.radiusLy;
			const float disc = b * b - c;
			if (disc < 0.0f) continue;

			const float sqrtDisc = std::sqrt(disc);
			float tHit = -b - sqrtDisc;
			if (tHit <= 0.0f) tHit = -b + sqrtDisc;
			if (tHit > 0.0f && tHit < bestT) {
				// Check if the 3D entry point is actually claimed by a closer overlapping bubble
				const vector3f hitPt = camOriginLy + rayDirLy * tHit;
				const Faction *owner = GetFactionAtPositionLy(hitPt);
				if (owner == site.faction) {
					bestT = tHit;
					bestSite = &site;
				}
			}
		}

		if (bestSite) {
			if (isTouchTap && m_selectedFaction != bestSite->faction) {
				m_selectedFaction = bestSite->faction;
				return;
			}
			m_selectedFaction = bestSite->faction;
			GotoPositionLy(bestSite->homePosLy);
			return;
		}
	}

	// 2. Fallback: Raycast onto the Z=0 Galactic Plane
	if (std::fabs(rayDirLy.z) < 1e-4f) return;
	const float t = -camOriginLy.z / rayDirLy.z;
	if (t <= 0.0f) return;

	const vector3f hitLy = camOriginLy + rayDirLy * t;
	const vector3f corePos = GetGalacticCorePositionLy();
	const float maxGalDist = GetGalaxyRadiusLy() * 1.15f;
	if ((hitLy - corePos).Length() > maxGalDist) return;

	const Faction *clickedFaction = GetFactionAtPositionLy(hitLy);
	if (clickedFaction && clickedFaction->hasHomeworld) {
		m_selectedFaction = clickedFaction;
	} else {
		m_selectedFaction = nullptr;
	}

	GotoPositionLy(vector3f(hitLy.x, hitLy.y, 0.0f));
}
