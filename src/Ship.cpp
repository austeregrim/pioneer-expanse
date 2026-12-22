// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "Ship.h"

#include "Background.h"
#include "CargoBody.h"
#include "EnumStrings.h"
#include "FileSystem.h"
#include "Frame.h"
#include "Game.h"
#include "GameConfig.h"
#include "GameSaveError.h"
#include "HyperspaceCloud.h"
#include "JsonUtils.h"
#include "Missile.h"
#include "NavLights.h"
#include "Pi.h"
#include "Planet.h"
#include "Player.h" // <-- Here only for 1 occurrence of "Pi::player" in Ship::Explode
#include "Sensors.h"
#include "Sfx.h"
#include "Shields.h"
#include "ShipAICmd.h"
#include "Space.h"
#include "SpaceStation.h"
#include "ThrusterExhaust.h"
#include "WorldView.h"
#include "collider/CollisionContact.h"
#include "collider/CollisionSpace.h"
#include "galaxy/SystemBody.h"
#include "graphics/RenderState.h"
#include "graphics/Renderer.h"
#include "graphics/TextureBuilder.h"
#include "graphics/Types.h"
#include "graphics/VertexBuffer.h"
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "lua/LuaEvent.h"
#include "lua/LuaObject.h"
#include "perlin.h"
#include "planet/WeatherSystem.h"
#include "scenegraph/Animation.h"
#include "scenegraph/CollisionGeometry.h"
#include "scenegraph/MatrixTransform.h"
#include "scenegraph/Model.h"
#include "scenegraph/NodeVisitor.h"
#include "scenegraph/StaticGeometry.h"
#include "scenegraph/Tag.h"
#include "ship/GunManager.h"
#include "ship/PlayerShipController.h"
#include "ship/ShipLights.h"
#include "ship/SublightBooster.h"
#include "ship/SupercruiseController.h"
#include "ship/Visibility.h"
#include "sound/CockpitVoice.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

static const float TONS_HULL_PER_SHIELD = 10.f;
const float Ship::DEFAULT_SHIELD_COOLDOWN_TIME = 1.0f;
const double Ship::DEFAULT_LIFT_TO_DRAG_RATIO = 0.001;

namespace {
	static constexpr size_t s_heatingNormalParam = "heatingNormal"_hash;
	static constexpr size_t s_heatGradientTexParam = "heatGradient"_hash;

	static constexpr size_t s_reentryFlightParam = "ReentryFlight"_hash;
	static constexpr size_t s_reentryTimeParam = "ReentryTime"_hash;

	static RefCountedPtr<Graphics::Material> s_reentryGlowTemplate;

	bool TryGetLandingPadDustOverride(const Ship *ship, double *outGroundRadius, Color *outDustTint)
	{
		PROFILE_SCOPED()

		if (!ship || !outGroundRadius || !outDustTint || !Pi::game) return false;
		Space *space = Pi::game->GetSpace();
		if (!space) return false;

		// Keep this local query cheap - we only need stations close enough to plausibly be beneath the ship.
		constexpr double PAD_QUERY_RADIUS = 2000.0;
		constexpr double PAD_MAX_VERTICAL_ABOVE_M = 350.0;
		constexpr double PAD_MIN_VERTICAL_BELOW_M = -20.0;
		constexpr double PAD_BASE_LATERAL_RADIUS_M = 120.0;

		const Space::BodyNearList nearby = space->GetBodiesMaybeNear(ship, PAD_QUERY_RADIUS);
		bool foundPad = false;
		double bestPadDistSq = std::numeric_limits<double>::max();
		double bestPadRadius = 0.0;
		for (Body *body : nearby) {
			if (!body || !body->IsType(ObjectType::SPACESTATION)) continue;
			SpaceStation *station = static_cast<SpaceStation *>(body);
			if (!station->IsGroundStation()) continue;
			if (station->GetFrame() != ship->GetFrame()) continue;

			const SpaceStationType *stationType = station->GetStationType();
			if (!stationType) continue;

			for (Uint32 bay = 0; bay < stationType->NumDockingPorts(); ++bay) {
				const matrix4x4f bayDocked = stationType->GetStageTransform(int(bay), DockStage::DOCKED);
				const vector3d bayLocal = vector3d(bayDocked.GetTranslate());
				const vector3d bayWorld = station->GetPosition() + station->GetOrient() * bayLocal;
				const vector3d padUp = bayWorld.NormalizedSafe();

				const vector3d shipRel = ship->GetPosition() - bayWorld;
				const double vertical = shipRel.Dot(padUp);
				if (vertical < PAD_MIN_VERTICAL_BELOW_M || vertical > PAD_MAX_VERTICAL_ABOVE_M)
					continue;

				const vector3d lateralVec = shipRel - padUp * vertical;
				double padLateralRadius = PAD_BASE_LATERAL_RADIUS_M;
				if (const SpaceStationType::SPort *port = stationType->FindPortByBay(int(bay)))
					padLateralRadius = std::max(padLateralRadius, 0.5 * double(port->maxShipSize));

				const double lateralDistSq = lateralVec.LengthSqr();
				if (lateralDistSq > padLateralRadius * padLateralRadius)
					continue;

				if (lateralDistSq < bestPadDistSq) {
					bestPadDistSq = lateralDistSq;
					bestPadRadius = bayWorld.Length();
					foundPad = true;
				}
			}
		}
		if (!foundPad) return false;

		*outGroundRadius = bestPadRadius;
		// Concrete or landing pad dust colour. We make this lower alpha because it's less intense than a dusty planet surface.
		*outDustTint = Color(128, 128, 128, 63);
		return true;
	}
} // namespace

struct ReentryGlowSetupVisitor : SceneGraph::NodeVisitor {
	Ship *ship;
	Graphics::Renderer *renderer;
	ReentryGlowSetupVisitor(Ship *s, Graphics::Renderer *r) :
		ship(s), renderer(r) {}
	void ApplyStaticGeometry(SceneGraph::StaticGeometry &sg) override
	{
		ship->m_reentryGlowGeoms.push_back(&sg);
		sg.SetNodeMask(SceneGraph::NODE_TRANSPARENT);
		for (Uint32 i = 0; i < sg.GetNumMeshes(); ++i) {
			SceneGraph::StaticGeometry::Mesh &mesh = sg.GetMeshAt(i);
			mesh.material = ship->FindOrCreateReentryGlowMats(renderer, mesh.meshObject->GetFormat())->frontShellPass;
		}
	}
};

Ship::Ship(const ShipType::Id &shipId) :
	DynamicBody(),
	m_controller(0),
	m_flightState(FLYING),
	m_alertState(ALERT_NONE),
	m_landingGearAnimation(nullptr)
{
	/*
		THIS CODE DOES NOT RUN WHEN LOADING SAVEGAMES!!
	*/
	m_propulsion = AddComponent<Propulsion>();
	m_shields = AddComponent<Shields>();
	m_gunManager = AddComponent<GunManager>();
	Properties().Set("flightState", EnumStrings::GetString("ShipFlightState", m_flightState));
	Properties().Set("alertStatus", EnumStrings::GetString("ShipAlertStatus", m_alertState));

	SetFuel(1.0);
	SetFuelReserve(0.0);
	m_latestSpawnTime = 0.0;
	m_lastAlertUpdate = 0.0;
	m_lastFiringAlert = 0.0;
	m_shipNear = false;
	m_shipFiring = false;
	m_missileDetected = false;
	m_lastDamageSound = 0.f;

	m_testLanded = false;
	m_launchLockTimeout = 0;
	m_wheelTransition = 0;
	m_wheelState = 0;
	m_forceWheelUpdate = false;
	m_dockedWith = nullptr;
	m_dockedWithPort = 0;
	SetShipId(shipId);
	ClearAngThrusterState();
	ClearLinThrusterState();

	m_hyperspace.countdown = 0;
	m_hyperspace.now = false;
	m_hyperspace.waitingForAlign = false;
	m_hyperspace.isEmergency = false;
	m_hyperspace.jumpSurgeTimer = 0.0f;
	m_hyperspace.jumpSurgeDuration = 0.0f;
	m_ecmRecharge = 0;
	m_shieldCooldown = 0.0f;
	m_curAICmd = 0;
	m_aiMessage = AIERROR_NONE;
	m_decelerating = false;

	SetModel(m_type->modelName.c_str());
	SetupShields();

	// Setting thrusters colors
	if (m_type->isGlobalColorDefined) GetModel()->SetThrusterColor(m_type->globalThrusterColor);
	for (int i = 0; i < THRUSTER_MAX; i++) {
		if (!m_type->isDirectionColorDefined[i]) continue;
		vector3f dir;
		switch (i) {
		case THRUSTER_FORWARD: dir = vector3f(0.0, 0.0, 1.0); break;
		case THRUSTER_REVERSE: dir = vector3f(0.0, 0.0, -1.0); break;
		case THRUSTER_LEFT: dir = vector3f(1.0, 0.0, 0.0); break;
		case THRUSTER_RIGHT: dir = vector3f(-1.0, 0.0, 0.0); break;
		case THRUSTER_UP: dir = vector3f(1.0, 0.0, 0.0); break;
		case THRUSTER_DOWN: dir = vector3f(-1.0, 0.0, 0.0); break;
		}
		GetModel()->SetThrusterColor(dir, m_type->directionThrusterColor[i]);
	}
	SetLabel("UNLABELED_SHIP");
	m_skin.SetRandomColors(Pi::rng);
	m_skin.SetDecal(m_type->manufacturer);
	m_skin.Apply(GetModel());
	if (GetModel()->SupportsPatterns())
		GetModel()->SetPattern(Pi::rng.Int32(0, GetModel()->GetNumPatterns() - 1));

	Init();
	SetController(new ShipController());
}

Ship::Ship(const Json &jsonObj, Space *space) :
	DynamicBody(jsonObj, space)
{
	m_propulsion = AddComponent<Propulsion>();
	m_shields = AddComponent<Shields>();
	m_gunManager = AddComponent<GunManager>();

	try {
		Json shipObj = jsonObj["ship"];

		m_propulsion->LoadFromJson(shipObj, space);

		SetShipId(shipObj["ship_type_id"]); // XXX handle missing thirdparty ship
		m_propulsion->SetFuelTankMass(GetShipType()->fuelTankMass);
		m_stats.fuel_tank_mass_left = m_propulsion->FuelTankMassLeft();

		m_skin.LoadFromJson(shipObj);
		m_skin.Apply(GetModel());
		// needs fixups
		m_wheelTransition = shipObj["wheel_transition"];
		m_wheelState = shipObj["wheel_state"];
		m_forceWheelUpdate = true;
		m_launchLockTimeout = shipObj["launch_lock_timeout"];
		m_testLanded = shipObj["test_landed"];
		m_flightState = shipObj["flight_state"];

		m_lastAlertUpdate = 0.0;   // alertstate check cache timer
		m_shipNear = false;		   // alertstate check cache value
		m_shipFiring = false;	   // alertstate check cache value
		m_missileDetected = false; // alertstate check cache value
		m_lastDamageSound = 0.f;

		m_alertState = shipObj["alert_state"];
		m_lastFiringAlert = shipObj["last_firing_alert"];

		Json hyperspaceDestObj = shipObj["hyperspace_destination"];
		m_hyperspace.dest = SystemPath::FromJson(hyperspaceDestObj);
		m_hyperspace.countdown = shipObj["hyperspace_countdown"];
		m_hyperspace.jumpSurgeTimer = shipObj.value("hyperspace_surge_timer", 0.0f);
		m_hyperspace.jumpSurgeDuration = shipObj.value("hyperspace_surge_duration", 0.0f);
		m_hyperspace.duration = 0;
		m_hyperspace.sounds.warmup_sound = shipObj.value("hyperspace_warmup_sound", "");
		m_hyperspace.sounds.abort_sound = shipObj.value("hyperspace_abort_sound", "");
		m_hyperspace.sounds.jump_sound = shipObj.value("hyperspace_jump_sound", "");

		m_ecmRecharge = shipObj["ecm_recharge"];
		SetShipId(shipObj["ship_type_id"]); // XXX handle missing thirdparty ship
		m_dockedWithPort = shipObj["docked_with_port"];
		m_dockedWithIndex = shipObj["index_for_body_docked_with"];
		Init();
		m_stats.hull_mass_left = shipObj["hull_mass_left"]; // must be after Init()...
		m_stats.shield_mass_left = shipObj["shield_mass_left"];
		m_shieldCooldown = shipObj["shield_cooldown"];
		m_curAICmd = 0;
		m_curAICmd = AICommand::LoadFromJson(shipObj);
		m_aiMessage = AIError(shipObj["ai_message"]);

		m_latestSpawnTime = 0.0;

		// NOTE: needs to happen before shield data is loaded from JSON
		SetupShields();

		PropertyMap &p = Properties();
		Properties().Set("flightState", EnumStrings::GetString("ShipFlightState", m_flightState));
		Properties().Set("alertStatus", EnumStrings::GetString("ShipAlertStatus", m_alertState));

		p.Set("hullMassLeft", m_stats.hull_mass_left);
		p.Set("hullPercent", 100.0f * (m_stats.hull_mass_left / float(m_type->hullMass)));
		p.Set("shieldMassLeft", m_stats.shield_mass_left);
		p.Set("fuelMassLeft", m_stats.fuel_tank_mass_left);

		m_controller = 0;
		const ShipController::Type ctype = shipObj["controller_type"];
		if (ctype == ShipController::PLAYER)
			SetController(new PlayerShipController());
		else
			SetController(new ShipController());
		m_controller->LoadFromJson(shipObj);

		m_navLights->LoadFromJson(shipObj);
		m_beaconsEnabled = shipObj.value("beacons_enabled", true);
		m_forwardLightsEnabled = shipObj.value("forward_lights_enabled", false);
		m_landingLightsEnabled = shipObj.value("landing_lights_enabled", m_wheelState > 0.01f);
		m_transponder.requested = shipObj.value("transponder_requested", true);
		m_transponder.active = shipObj.value("transponder_active", true);
		m_transponder.warmupRemaining = Clamp(shipObj.value("transponder_warmup", 0.0f), 0.0f, Visibility::TransponderState::WARMUP_TIME);
		if (m_supercruise)
			m_supercruise->LoadFromJson(shipObj);
		if (m_sublightBooster)
			m_sublightBooster->LoadFromJson(shipObj);
		if (m_flightState == SUPERCRUISE) {
			SetMoving(true);
			if (m_supercruise && m_supercruise->GetSpeed() > 0.0 && GetVelocity().LengthSqr() < 1.0)
				SetVelocity(-GetOrient().VectorZ() * m_supercruise->GetSpeed());
		}

		m_shields->LoadFromJson(shipObj["shields"]);

		m_shipName = shipObj["name"].get<std::string>();
		Properties().Set("shipName", m_shipName);
		m_wanted = shipObj.value("wanted", false);
		m_bounty = shipObj.value("bounty", 0.0);
		Properties().Set("wanted", m_wanted);
		Properties().Set("bounty", m_bounty);
		m_thrusterHealth = Clamp(shipObj.value("thruster_health", 1.0f), 0.0f, 1.0f);
		m_hyperdriveHealth = Clamp(shipObj.value("hyperdrive_health", 1.0f), 0.0f, 1.0f);
		m_shieldHealth = Clamp(shipObj.value("shield_health", 1.0f), 0.0f, 1.0f);
		m_sensorHealth = Clamp(shipObj.value("sensor_health", 1.0f), 0.0f, 1.0f);

		m_hardpointsDeployed = shipObj.value("hardpoints_deployed", false);
		m_hardpointDeployProgress = Clamp(shipObj.value("hardpoint_deploy_progress", m_hardpointsDeployed ? 1.0f : 0.0f), 0.0f, 1.0f);
		m_chaffActiveTimer = std::max(0.0f, shipObj.value("chaff_active", 0.0f));
		m_chaffCooldown = std::max(0.0f, shipObj.value("chaff_cooldown", 0.0f));
		m_chaffAmmo = std::max(0, shipObj.value("chaff_ammo", 0));
		m_heatSinkActiveTimer = std::max(0.0f, shipObj.value("heatsink_active", 0.0f));
		m_heatSinkCooldown = std::max(0.0f, shipObj.value("heatsink_cooldown", 0.0f));
		m_heatSinkAmmo = std::max(0, shipObj.value("heatsink_ammo", 0));
		m_ecmJammedTimer = std::max(0.0f, shipObj.value("ecm_jammed", 0.0f));

		UpdateEquipStats();
	} catch (Json::type_error &) {
		throw SavedGameCorruptException();
	}
}

Ship::~Ship()
{
	if (m_curAICmd) delete m_curAICmd;
	delete m_controller;
}

void Ship::Init()
{
	m_invulnerable = false;
	m_lastCollision = { 0.0, "", "", 0.0, vector3d(0.0), false };
	m_blackBoxRecordTimer = 0.0;
	m_blackBox.clear();

	m_sensors.reset(new Sensors(this));

	m_navLights.reset(new NavLights(GetModel()));
	m_navLights->SetEnabled(m_beaconsEnabled);
	m_shipLights.reset(new ShipLights(GetModel(), GetPhysRadius()));
	m_supercruise.reset(new SupercruiseController(this));
	m_sublightBooster.reset(new SublightBooster(this));

	SetMassDistributionFromModel();
	UpdateEquipStats();
	m_stats.hull_mass_left = float(m_type->hullMass);
	m_stats.shield_mass_left = 0;

	PropertyMap &p = Properties();
	p.Set("hullMassLeft", m_stats.hull_mass_left);
	p.Set("hullPercent", 100.0f * (m_stats.hull_mass_left / float(m_type->hullMass)));
	p.Set("shieldMassLeft", m_stats.shield_mass_left);
	p.Set("fuelMassLeft", m_stats.fuel_tank_mass_left);

	// Init of GunManager
	m_gunManager->Init(this);

	// Init of Propulsion:
	m_propulsion->Init(this, GetModel(), m_type->fuelTankMass, m_type->effectiveExhaustVelocity, m_type->linThrust, m_type->angThrust, m_type->linAccelerationCap);

	p.Set("shipName", m_shipName);

	m_hyperspace.now = false; // TODO: move this on next savegame change, maybe
	m_hyperspace.waitingForAlign = false;
	m_hyperspace.isEmergency = false;
	m_hyperspace.jumpSurgeTimer = 0.0f;
	m_hyperspace.jumpSurgeDuration = 0.0f;
	m_hyperspaceCloud = 0;

	m_landingGearAnimation = GetModel()->FindAnimation("gear_down");
	m_forceWheelUpdate = true;

	// If we've got the tag_landing set then use it for an offset
	// otherwise use zero so that it will dock but look clearly incorrect
	const SceneGraph::Tag *tagNode = GetModel()->FindTagByName("tag_landing");
	if (tagNode) {
		m_landingMinOffset = tagNode->GetGlobalTransform().GetTranslate().y;
	} else {
		m_landingMinOffset = 0.0; // GetAabb().min.y;
	}

	InitMaterials();

	m_exhaustSpawner.RefreshMounts(GetModel());
}

void Ship::PostLoadFixup(Space *space)
{
	DynamicBody::PostLoadFixup(space);
	m_dockedWith = static_cast<SpaceStation *>(space->GetBodyByIndex(m_dockedWithIndex));
	if (m_supercruise) m_supercruise->PostLoadFixup(space);
	if (m_curAICmd) m_curAICmd->PostLoadFixup(space);
	m_controller->PostLoadFixup(space);
	m_gunManager->PostLoadFixup(space);
}

void Ship::SaveToJson(Json &jsonObj, Space *space)
{
	DynamicBody::SaveToJson(jsonObj, space);

	Json shipObj({}); // Create JSON object to contain ship data.

	m_propulsion->SaveToJson(shipObj, space);

	m_skin.SaveToJson(shipObj);
	shipObj["wheel_transition"] = m_wheelTransition;
	shipObj["wheel_state"] = m_wheelState;
	shipObj["launch_lock_timeout"] = m_launchLockTimeout;
	shipObj["test_landed"] = m_testLanded;
	shipObj["flight_state"] = int(m_flightState);
	shipObj["alert_state"] = int(m_alertState);
	shipObj["last_firing_alert"] = m_lastFiringAlert;

	// XXX make sure all hyperspace attrs and the cloud get saved
	Json hyperspaceDestObj({}); // Create JSON object to contain hyperspace destination data.
	m_hyperspace.dest.ToJson(hyperspaceDestObj);
	shipObj["hyperspace_destination"] = hyperspaceDestObj; // Add hyperspace destination object to ship object.
	shipObj["hyperspace_countdown"] = m_hyperspace.countdown;
	shipObj["hyperspace_surge_timer"] = m_hyperspace.jumpSurgeTimer;
	shipObj["hyperspace_surge_duration"] = m_hyperspace.jumpSurgeDuration;
	shipObj["hyperspace_warmup_sound"] = m_hyperspace.sounds.warmup_sound;
	shipObj["hyperspace_abort_sound"] = m_hyperspace.sounds.abort_sound;
	shipObj["hyperspace_jump_sound"] = m_hyperspace.sounds.jump_sound;

	shipObj["ecm_recharge"] = m_ecmRecharge;
	shipObj["ship_type_id"] = m_type->id;
	shipObj["docked_with_port"] = m_dockedWithPort;
	shipObj["index_for_body_docked_with"] = space->GetIndexForBody(m_dockedWith);
	shipObj["hull_mass_left"] = m_stats.hull_mass_left;
	shipObj["shield_mass_left"] = m_stats.shield_mass_left;
	shipObj["shield_cooldown"] = m_shieldCooldown;
	if (m_curAICmd) m_curAICmd->SaveToJson(shipObj);
	shipObj["ai_message"] = int(m_aiMessage);

	shipObj["controller_type"] = static_cast<int>(m_controller->GetType());
	m_controller->SaveToJson(shipObj, space);

	m_navLights->SaveToJson(shipObj);
	shipObj["beacons_enabled"] = m_beaconsEnabled;
	shipObj["forward_lights_enabled"] = m_forwardLightsEnabled;
	shipObj["landing_lights_enabled"] = m_landingLightsEnabled;
	shipObj["transponder_requested"] = m_transponder.requested;
	shipObj["transponder_active"] = m_transponder.active;
	shipObj["transponder_warmup"] = m_transponder.warmupRemaining;
	if (m_supercruise)
		m_supercruise->SaveToJson(shipObj, space);
	if (m_sublightBooster)
		m_sublightBooster->SaveToJson(shipObj);

	m_shields->SaveToJson(shipObj["shields"]);

	shipObj["name"] = m_shipName;
	shipObj["wanted"] = m_wanted;
	shipObj["bounty"] = m_bounty;
	shipObj["thruster_health"] = m_thrusterHealth;
	shipObj["hyperdrive_health"] = m_hyperdriveHealth;
	shipObj["shield_health"] = m_shieldHealth;
	shipObj["sensor_health"] = m_sensorHealth;

	shipObj["hardpoints_deployed"] = m_hardpointsDeployed;
	shipObj["hardpoint_deploy_progress"] = m_hardpointDeployProgress;
	shipObj["chaff_active"] = m_chaffActiveTimer;
	shipObj["chaff_cooldown"] = m_chaffCooldown;
	shipObj["chaff_ammo"] = m_chaffAmmo;
	shipObj["heatsink_active"] = m_heatSinkActiveTimer;
	shipObj["heatsink_cooldown"] = m_heatSinkCooldown;
	shipObj["heatsink_ammo"] = m_heatSinkAmmo;
	shipObj["ecm_jammed"] = m_ecmJammedTimer;

	jsonObj["ship"] = shipObj; // Add ship object to supplied object.
}

void Ship::SetWanted(bool wanted, double bounty)
{
	m_wanted = wanted;
	m_bounty = wanted ? std::max(0.0, bounty) : 0.0;
	Properties().Set("wanted", m_wanted);
	Properties().Set("bounty", m_bounty);
}

const Subsystems::SubsystemNode *Ship::FindSubsystem(const std::string &id) const
{
	if (id.empty())
		return nullptr;
	for (const auto &node : m_subsystems) {
		if (node.id == id)
			return &node;
	}
	return nullptr;
}

void Ship::EnsureDefaultSubsystems()
{
	if (!m_subsystems.empty())
		return;

	const Aabb &aabb = GetAabb();
	auto addNode = [&](const std::string &id, const std::string &name, const std::string &slotId, const std::string &category, float integrity, const vector3d *overridePos) {
		Subsystems::SubsystemNode node;
		node.id = id;
		node.name = name;
		node.slotId = slotId;
		node.category = category;
		Subsystems::ComputeDefaultZoneForCategory(category, aabb, node.localPos, node.radius);
		if (overridePos)
			node.localPos = *overridePos;
		node.integrity = Clamp(integrity, 0.0f, 1.0f);
		node.disabled = (node.integrity <= 0.001f);
		m_subsystems.push_back(std::move(node));
	};

	addNode("thrusters", "Thrusters", "", "thrusters", m_thrusterHealth, nullptr);
	addNode("hyperdrive", "Hyperdrive", "", "hyperdrive", m_hyperdriveHealth, nullptr);
	if (m_stats.shield_mass > 0.0f || Properties().Get("shield_cap").get_integer() > 0) {
		addNode("shields", "Shield Generator", "", "shields", m_shieldHealth, nullptr);
	}
	addNode("sensors", "Sensors", "", "sensors", m_sensorHealth, nullptr);

	if (m_gunManager) {
		for (const auto &ws : m_gunManager->GetWeapons()) {
			if (!ws.mount)
				continue;
			const std::string slotStr = ws.mount->id.c_str();
			vector3d mountPos;
			const bool hasPos = m_gunManager->GetMountLocalPosition(ws.mount->id, mountPos);
			addNode("weapon:" + slotStr, "Weapon (" + slotStr + ")", slotStr, "weapon", ws.health, hasPos ? &mountPos : nullptr);
		}
	}
}

void Ship::SetSubsystems(std::vector<Subsystems::SubsystemNode> &&nodes, const std::vector<std::string> &tags)
{
	const Aabb &aabb = GetAabb();
	SceneGraph::Model *model = GetModel();

	for (size_t i = 0; i < nodes.size(); ++i) {
		auto &node = nodes[i];
		Subsystems::ComputeDefaultZoneForCategory(node.category, aabb, node.localPos, node.radius);
		bool resolved = false;
		if (model && i < tags.size() && !tags[i].empty()) {
			if (const SceneGraph::Tag *t = model->FindTagByName(tags[i])) {
				node.localPos = vector3d(t->GetGlobalTransform().GetTranslate());
				resolved = true;
			}
		}
		if (!resolved && node.category == "weapon" && m_gunManager && !node.slotId.empty()) {
			vector3d mountPos;
			if (m_gunManager->GetMountLocalPosition(StringName(node.slotId), mountPos)) {
				node.localPos = mountPos;
			}
		}
		node.integrity = Clamp(node.integrity, 0.0f, 1.0f);
		node.disabled = (node.integrity <= 0.001f);
	}

	m_subsystems = std::move(nodes);
}

void Ship::SetSubsystemHealthSummary(float thrusterHealth, float hyperdriveHealth, float shieldHealth, float sensorHealth)
{
	m_thrusterHealth = Clamp(thrusterHealth, 0.0f, 1.0f);
	m_hyperdriveHealth = Clamp(hyperdriveHealth, 0.0f, 1.0f);
	m_shieldHealth = Clamp(shieldHealth, 0.0f, 1.0f);
	m_sensorHealth = Clamp(sensorHealth, 0.0f, 1.0f);

	if (m_supercruise) {
		m_supercruise->SetFsdOffline(IsHyperdriveOffline());
		if (IsHyperdriveOffline() && IsHyperspaceActive())
			AbortHyperjump();
	}

	UpdateEquipStats();
}

void Ship::InitMaterials()
{
	SceneGraph::Model *pModel = GetModel();
	assert(pModel);

	Graphics::Texture *tex = Graphics::TextureBuilder::Decal("textures/heat_gradient.dds").GetOrCreateTexture(Pi::renderer, "model");
	const Uint32 numMats = pModel->GetNumMaterials();
	for (Uint32 m = 0; m < numMats; m++) {
		RefCountedPtr<Graphics::Material> mat = pModel->GetMaterialByIndex(m);
		mat->SetTexture(s_heatGradientTexParam, tex);
	}
}

void Ship::SetController(ShipController *c)
{
	assert(c != 0);
	if (m_controller) delete m_controller;
	m_controller = c;
	m_controller->m_ship = this;
}

float Ship::GetPercentHull() const
{
	return 100.0f * (m_stats.hull_mass_left / float(m_type->hullMass));
}

float Ship::GetPercentShields() const
{
	if (m_stats.shield_mass <= 0)
		return 100.0f;
	else
		return 100.0f * (m_stats.shield_mass_left / m_stats.shield_mass);
}

float Ship::GetAtmosphericPressureLimit() const
{
	return m_type->atmosphericPressureLimit * std::max(m_stats.atmo_shield_cap, 1); //default to base limit if no shield installed
}

void Ship::SetPercentHull(float p)
{
	m_stats.hull_mass_left = 0.01f * Clamp(p, 0.0f, 100.0f) * float(m_type->hullMass);
	Properties().Set("hullMassLeft", m_stats.hull_mass_left);
	Properties().Set("hullPercent", 100.0f * (m_stats.hull_mass_left / float(m_type->hullMass)));
}

void Ship::UpdateMass()
{
	SetMass(((double)m_stats.static_mass + m_propulsion->FuelTankMassLeft()) * 1000);
}

template <typename T>
inline int sign(T num)
{
	return (num >= 0) - (num < 0);
}

static double CalcShipNoisePhase(const std::string &label, double scale)
{
	uint32_t h = 2166136261u;
	for (unsigned char c : label) {
		h = (h ^ c) * 16777619u;
	}
	return double(h & 0xFFFFu) * scale;
}

static double CalcGroundTurbulenceAtten(const Ship *ship)
{
	if (!ship || ship->GetWheelState() <= 0.1f)
		return 1.0;

	const Frame *f = Frame::GetFrame(ship->GetFrame());
	const Body *astro = (f && f->IsRotFrame()) ? f->GetBody() : nullptr;
	if (!astro || !astro->IsType(ObjectType::TERRAINBODY))
		return 1.0;

	const TerrainBody *terrain = static_cast<const TerrainBody *>(astro);
	const vector3d pos = ship->GetPosition();
	const double dist = pos.Length();
	if (dist <= 1e-6)
		return 1.0;

	const double groundRadius = terrain->GetTerrainHeight(pos / dist);
	const double agl = std::max(0.0, dist - groundRadius);
	if (agl >= 50.0)
		return 1.0;

	return 0.40 + 0.60 * Clamp(agl / 50.0, 0.0, 1.0);
}

bool Ship::GetCurrentWeatherState(WeatherState &outWeather) const
{
	if (m_flightState == SUPERCRUISE || m_flightState == HYPERSPACE)
		return false;

	Frame *f = Frame::GetFrame(GetFrame());
	if (!f || !f->IsRotFrame())
		return false;

	Body *astro = f->GetBody();
	if (!astro || !astro->IsType(ObjectType::PLANET))
		return false;

	const double gameTime = Pi::game ? Pi::game->GetTime() : 0.0;
	outWeather = static_cast<const Planet *>(astro)->GetWeatherState(GetPosition(), gameTime);
	return outWeather.hasAtmosphere;
}

vector3d Ship::CalcAtmosphericForce() const
{
	// Data from ship.
	const double topCrossSec = GetShipType()->topCrossSection;
	const double sideCrossSec = GetShipType()->sideCrossSection;
	const double frontCrossSec = GetShipType()->frontCrossSection;

	// TODO: vary drag coefficient based on Reynolds number, specifically by
	// atmospheric composition (viscosity) and airspeed (mach number).
	const double topDragCoeff = GetShipType()->topDragCoeff;
	const double sideDragCoeff = GetShipType()->sideDragCoeff;
	const double frontDragCoeff = GetShipType()->frontDragCoeff;

	const double shipLiftCoeff = GetShipType()->shipLiftCoefficient;

	// Get current atmosphere parameters
	double pressure, density;
	GetCurrentAtmosphericState(pressure, density);
	if (is_zero_exact(density))
		return vector3d(0.0);

	WeatherState weather;
	const bool applyWeather = (m_flightState == FLYING || m_flightState == DOCKING || m_flightState == UNDOCKING) && GetCurrentWeatherState(weather);
	const vector3d relAirVel = applyWeather ? (GetVelocity() - weather.windVec) : GetVelocity();

	// By converting the relative airspeed into local space, we can apply drag and lift individually to each component.
	const vector3d localVel = relAirVel * GetOrient();

	// Precalculate common part of drag components calculation (rho / 2)
	const auto rho_2 = density / 2.;
	// Vector, which components are square of local airspeed vector components
	const vector3d lv2(localVel * localVel);
	const vector3d fAtmosDrag(
		-sign(localVel.x) * rho_2 * lv2.x * sideCrossSec * sideDragCoeff,
		-sign(localVel.y) * rho_2 * lv2.y * topCrossSec * topDragCoeff,
		-sign(localVel.z) * rho_2 * lv2.z * frontCrossSec * frontDragCoeff);

	// The amount of lift produced by air pressure differential across the top and bottom of the lifting surfaces.
	vector3d fAtmosLift(0.0);

	double AoAMultiplier = localVel.NormalizedSafe().y;

	// There's no lift produced once the wing hits the stall angle.
	if (std::abs(AoAMultiplier) < 0.61) {
		// Pioneer simulates non-cambered wings, with equal air displacement on either side of AoA.

		// Generated lift peaks at around 20 degrees here, and falls off fully at 35-ish.
		// TODO: handle AoA better / more gracefully with an actual angle- and curve-based implementation.
		AoAMultiplier = cos((std::abs(AoAMultiplier) - 0.31) * 5.0) * sign(AoAMultiplier);

		// TODO: verify dimensional accuracy and that we're not generating more lift than physically possible.
		// We scale down the lift contribution because fAtmosDrag handles deflection-based lift.
		fAtmosLift.y = CalcAtmosphericDrag(pow(localVel.z, 2), topCrossSec, shipLiftCoeff) * -AoAMultiplier * 0.2;
	}

	vector3d totalForce = GetOrient() * (fAtmosDrag + fAtmosLift);

	// Balanced aviation-feel aerodynamic gust buffeting in turbulent weather
	if (applyWeather && weather.turbulence > 0.02) {
		const double densityFactor = Clamp(density / 1.225, 0.0, 2.2);
		const double airspeedFactor = 0.60 + 0.40 * Clamp(relAirVel.Length() / 120.0, 0.0, 1.0);
		const double aiAtten = (m_curAICmd != nullptr || m_flightState == DOCKING || m_flightState == UNDOCKING) ? 0.35 : 1.0;
		const double groundAtten = CalcGroundTurbulenceAtten(this);
		const double areaMassScale = Clamp((topCrossSec + sideCrossSec) / std::max(GetMass() * 0.002, 1.0), 0.55, 1.45);
		const double gustAccel = Clamp((0.20 + 1.35 * weather.turbulence + 0.025 * weather.gustSpeed) *
				densityFactor * airspeedFactor * areaMassScale * aiAtten * groundAtten,
			0.0, 1.8);

		const double phase = CalcShipNoisePhase(GetLabel(), 0.0173);
		const double tFreq = (Pi::game ? Pi::game->GetTime() : 0.0) * (1.1 + 1.4 * weather.turbulence);
		const vector3d gustNoise(
			noise(vector3d(tFreq + phase, 1.3, 4.7)),
			noise(vector3d(2.9, tFreq * 1.13 + phase, 7.1)) * 0.65,
			noise(vector3d(5.3, 8.2, tFreq * 0.94 + phase)));
		totalForce += gustNoise * (gustAccel * GetMass());
	}

	return totalForce;
}

//calculates torque to force the spacecraft go nose-first in atmosphere
vector3d Ship::CalcAtmoTorque() const
{
	double m_topCrossSec = GetShipType()->topCrossSection;
	double m_sideCrossSec = GetShipType()->sideCrossSection;
	double m_frontCrossSec = GetShipType()->frontCrossSection;
	double m_aeroStabilityMultiplier = GetShipType()->atmoStability;

	WeatherState weather;
	const bool applyWeather = (m_flightState == FLYING || m_flightState == DOCKING || m_flightState == UNDOCKING) && GetCurrentWeatherState(weather);
	const vector3d relAirVel = applyWeather ? (GetVelocity() - weather.windVec) : GetVelocity();
	const double airSpeed = relAirVel.Length();

	vector3d forward = GetOrient().VectorZ();
	vector3d m_vel = relAirVel.NormalizedSafe();
	vector3d m_torqueDir = -m_vel.Cross(-forward); // <--- This is correct

	// TODO: evaluate this function and properly implement based upon ship cross-section.
	double m_drag = CalcAtmosphericDrag(relAirVel.LengthSqr(), m_topCrossSec, DEFAULT_DRAG_COEFF);
	vector3d fAtmoTorque = vector3d(0.0);

	if (airSpeed > 100.0) { //don't apply full weathercock torque at minimal speeds
		fAtmoTorque = m_drag * m_torqueDir * ((m_topCrossSec + m_sideCrossSec) / (m_frontCrossSec * 4)) * 0.3 * m_aeroStabilityMultiplier * Pi::game->GetInvTimeAccelRate();
	} else if (applyWeather && airSpeed > 15.0) {
		const double blend = Clamp((airSpeed - 15.0) / 85.0, 0.0, 1.0);
		fAtmoTorque = m_drag * m_torqueDir * ((m_topCrossSec + m_sideCrossSec) / (m_frontCrossSec * 4)) * (0.18 * blend) * m_aeroStabilityMultiplier * Pi::game->GetInvTimeAccelRate();
	}

	if (applyWeather && weather.turbulence > 0.02 && weather.densityKgM3 > 1e-4) {
		const double densityFactor = Clamp(weather.densityKgM3 / 1.225, 0.0, 1.8);
		const double aiAtten = (m_curAICmd != nullptr || m_flightState == DOCKING || m_flightState == UNDOCKING) ? 0.30 : 1.0;
		const double groundAtten = CalcGroundTurbulenceAtten(this);
		const double invTimeScale = Pi::game ? std::min(1.0, double(Pi::game->GetInvTimeAccelRate())) : 1.0;

		const double phase = CalcShipNoisePhase(GetLabel(), 0.0197);
		const double tFreq = (Pi::game ? Pi::game->GetTime() : 0.0) * (1.2 + 1.8 * weather.turbulence);
		const vector3d turbLocal(
			noise(vector3d(tFreq + phase, 3.1, 6.4)),
			noise(vector3d(7.2, tFreq * 0.87 + phase, 2.3)) * 0.65,
			noise(vector3d(1.8, 9.5, tFreq * 1.18 + phase)) * 1.15);

		const double angAccelMax = Clamp(0.18 * weather.turbulence * densityFactor * aiAtten * groundAtten * invTimeScale, 0.0, 0.18);
		fAtmoTorque += (GetOrient() * turbLocal) * (GetAngularInertia() * angAccelMax);
	}

	return fAtmoTorque;
}

bool Ship::OnDamage(Body *attacker, float kgDamage, const CollisionContact &contactData)
{
	if (m_invulnerable) {
		return true;
	}

	if (!IsDead()) {
		float dam = kgDamage * 0.001f;
		if (m_stats.shield_mass_left > 0.0f) {
			if (m_stats.shield_mass_left > dam) {
				m_stats.shield_mass_left -= dam;
				dam = 0;
			} else {
				dam -= m_stats.shield_mass_left;
				m_stats.shield_mass_left = 0;
				if (IsType(ObjectType::PLAYER))
					Sound::CockpitVoice::Enqueue("shields_offline", Sound::CockpitVoice::Priority::CRITICAL, 8.0f);
			}
			Properties().Set("shieldMassLeft", m_stats.shield_mass_left);
		}

		m_shieldCooldown = DEFAULT_SHIELD_COOLDOWN_TIME;
		// transform the collision location into the models local space (from world space) and add it as a hit.
		matrix4x4d mtx = GetOrient();
		mtx.SetTranslate(GetPosition());
		const matrix4x4d invmtx = mtx.Inverse();
		const vector3d localPos = invmtx * contactData.pos;
		m_shields->AddHit(localPos);

		if (dam > 0.0f) {
			EnsureDefaultSubsystems();
			const Subsystems::HitResult subHit = Subsystems::ResolveHit(m_subsystems, localPos);
			if (subHit.index >= 0 && size_t(subHit.index) < m_subsystems.size()) {
				Subsystems::SubsystemNode &sub = m_subsystems[subHit.index];
				const float subDam = Subsystems::CalcSubsystemDamage(dam, float(m_type->hullMass), subHit.proximityFactor);
				const bool wasDisabled = sub.disabled;
				sub.integrity = Clamp(sub.integrity - subDam, 0.0f, 1.0f);
				sub.disabled = (sub.integrity <= 0.001f);

				// Localize kinetic/energy absorption into the struck subsystem so focused fire disables before hull fails
				dam *= 0.70f;

				if (sub.category == "thrusters") {
					m_thrusterHealth = sub.integrity;
					UpdateEquipStats();
				} else if (sub.category == "shields") {
					m_shieldHealth = sub.integrity;
					UpdateEquipStats();
				} else if (sub.category == "sensors") {
					m_sensorHealth = sub.integrity;
				} else if (sub.category == "hyperdrive") {
					m_hyperdriveHealth = sub.integrity;
					if (sub.disabled) {
						if (m_supercruise)
							m_supercruise->SetFsdOffline(true);
						if (IsHyperspaceActive())
							AbortHyperjump();
					}
				} else if (sub.category == "weapon" && m_gunManager && !sub.slotId.empty()) {
					m_gunManager->SetWeaponHealth(StringName(sub.slotId), sub.integrity);
				}

				if (subDam > 0.0f) {
					LuaEvent::Queue("onShipSubsystemHit", this, attacker, sub.id, sub.slotId, double(sub.integrity), sub.disabled && !wasDisabled);
				}
			}
		}

		if (dam > 0.0f) {
			const float hullTuning = Clamp(float(Properties().Get("hull_tuning_mult").get_number(1.0)), 1.0f, 3.0f);
			dam /= hullTuning;
		}
		m_stats.hull_mass_left -= dam;
		Properties().Set("hullMassLeft", m_stats.hull_mass_left);
		Properties().Set("hullPercent", 100.0f * (m_stats.hull_mass_left / float(m_type->hullMass)));
		if (m_stats.hull_mass_left < 0) {
			if (attacker) {
				m_lastAttackerLabel = attacker->GetLabel();
				LuaEvent::Queue("onShipDestroyed", this, attacker);
			}

			Explode();
		} else {
			if (Pi::rng.Double() < kgDamage)
				SfxManager::Add(this, TYPE_DAMAGE);

			if (dam > float(GetShipType()->hullMass / 1000.) && m_lastDamageSound > k_damageSoundInterval) {
				if (dam < 0.01 * float(GetShipType()->hullMass))
					Sound::BodyMakeNoise(this, "Hull_hit_Small", 1.0f);
				else
					Sound::BodyMakeNoise(this, "Hull_Hit_Medium", 1.0f);

				m_lastDamageSound = 0.f;
			}
		}
	}

	//Output("Ouch! %s took %.1f kilos of damage from %s! (%.1f t hull left)\n", GetLabel().c_str(), kgDamage, attacker->GetLabel().c_str(), m_stats.hull_mass_left);
	return true;
}

void Ship::RecordCollision(const Body *other, const std::string &surface, double relVel)
{
	m_lastCollision.time = Pi::game ? Pi::game->GetTime() : 0.0;
	m_lastCollision.otherLabel = other ? other->GetLabel() : "Unknown";
	m_lastCollision.surface = surface;
	m_lastCollision.relVel = relVel;
	m_lastCollision.pos = GetPosition();
	m_lastCollision.valid = true;
}

void Ship::ClearBlackBoxLog()
{
	if (!Pi::config || Pi::config->Int("EnableBlackBox", 0) == 0)
		return;

	FILE *f = fopen(FileSystem::JoinPath(FileSystem::GetUserDir(), "blackbox_diagnostics.log").c_str(), "w");
	if (f) {
		fprintf(f,
			"================================================================================\n"
			"[BLACK BOX FLIGHT RECORDER] LOG INITIALIZED - GAME SESSION STARTED\n"
			"================================================================================\n\n");
		fclose(f);
	}
}

void Ship::DumpBlackBoxReport()
{
	if (!Pi::config || Pi::config->Int("EnableBlackBox", 0) == 0)
		return;

	char header[512];
	const char *fstateHeader = EnumStrings::GetString("ShipFlightState", m_flightState);
	snprintf(header, sizeof(header),
		"\n================================================================================\n"
		"[BLACK BOX FLIGHT RECORDER] SHIP EXPLOSION DIAGNOSTIC REPORT\n"
		"Ship Label: \"%s\" | Model: %s | FlightState: %s\n",
		GetLabel().c_str(), GetShipType() ? GetShipType()->name.c_str() : "Unknown",
		fstateHeader ? fstateHeader : "Unknown");

	char aiBuf[256] = "None";
	std::string aiCmdName = "CMD_NONE";
	if (m_curAICmd) {
		const char *cName = EnumStrings::GetString("ShipAICmdName", m_curAICmd->GetType());
		aiCmdName = cName ? cName : "Unknown";
		m_curAICmd->GetStatusText(aiBuf);
	}

	double distToStation = -1.0;
	std::string stationLabel = "None";
	if (Pi::game && Pi::game->GetSpace()) {
		for (Body *b : Pi::game->GetSpace()->GetBodies()) {
			if (b->IsType(ObjectType::SPACESTATION)) {
				double d = GetPositionRelTo(b).Length();
				if (distToStation < 0 || d < distToStation) {
					distToStation = d;
					stationLabel = b->GetLabel();
				}
			}
		}
	}

	char details[1024];
	snprintf(details, sizeof(details),
		"AI Command: %s | AI Status Text: %s\n"
		"Nearest Station: \"%s\" (Distance: %.1f m)\n"
		"Last Impact: Object: \"%s\" | Surface: %s | Impact Vel: %.1f m/s\n"
		"Velocity at Death: (%.1f, %.1f, %.1f) [Speed: %.1f m/s]\n"
		"--------------------------------------------------------------------------------\n"
		"Flight Path Telemetry (Last %zu snapshots leading to explosion):\n",
		aiCmdName.c_str(), aiBuf,
		stationLabel.c_str(), distToStation,
		m_lastCollision.valid ? m_lastCollision.otherLabel.c_str() : "Unknown",
		m_lastCollision.valid ? m_lastCollision.surface.c_str() : "Unknown",
		m_lastCollision.valid ? m_lastCollision.relVel : 0.0,
		GetVelocity().x, GetVelocity().y, GetVelocity().z, GetVelocity().Length(),
		m_blackBox.size());

	std::string breadcrumbs;
	int idx = 0;
	for (const auto &rec : m_blackBox) {
		char line[384];
		snprintf(line, sizeof(line),
			"  [%02d] T=%.1fs | Pos: (%.1f, %.1f, %.1f) | Vel: (%.1f, %.1f, %.1f) [%.1f m/s] | StDist: %.1fm | State: %s | Cmd: %s (%s)\n",
			idx++, rec.time,
			rec.pos.x, rec.pos.y, rec.pos.z,
			rec.vel.x, rec.vel.y, rec.vel.z, rec.speed,
			rec.distToStation, rec.flightState.c_str(), rec.aiCmd.c_str(), rec.aiTarget.c_str());
		breadcrumbs += line;
	}

	Output("%s%s%s================================================================================\n\n",
		header, details, breadcrumbs.c_str());

	FILE *f = fopen(FileSystem::JoinPath(FileSystem::GetUserDir(), "blackbox_diagnostics.log").c_str(), "a");
	if (f) {
		fprintf(f, "%s%s%s================================================================================\n\n",
			header, details, breadcrumbs.c_str());
		fclose(f);
	}
}

bool Ship::OnCollision(Body *b, Uint32 flags, double relVel)
{
	RecordCollision(b, b->GetLabel(), relVel);

	// Collision with SpaceStation docking or entrance surface is
	// completely handled by SpaceStations, you only
	// need to return a "true" value in order to trigger
	// a bounce in Space::OnCollision
	if (b->IsType(ObjectType::SPACESTATION) && (flags & (SceneGraph::CollisionGeometry::DOCKING | SceneGraph::CollisionGeometry::ENTRANCE))) {
		return true;
	}

	// hitting cargo scoop surface shouldn't do damage
	int cargoscoop_cap = Properties().Get("cargo_scoop_cap");
	if (cargoscoop_cap > 0 && b->IsType(ObjectType::CARGOBODY) && !b->IsDead()) {
		CargoBody *cb = static_cast<CargoBody *>(b);
		bool scooped = LuaObject<Ship>::CallMethod<bool>(this, "OnScoopCargo",
			cb->GetCargoType(), cb->GetCargoQuantity(), cb->GetSourceTag());

		if (scooped) {
			Pi::game->GetSpace()->KillBody(b);
			return true;
		}
	}

	if (b->IsType(ObjectType::PLANET)) {
		// geoms still enabled when landed
		if (m_flightState != FLYING)
			return false;
		else {
			if (GetVelocity().Length() < MAX_LANDING_SPEED) {
				m_testLanded = true;
				return true;
			}
		}
	}

	if (b->IsType(ObjectType::SHIP) ||
		b->IsType(ObjectType::PLAYER) ||
		b->IsType(ObjectType::SPACESTATION) ||
		b->IsType(ObjectType::PLANET) ||
		b->IsType(ObjectType::STAR) ||
		b->IsType(ObjectType::CARGOBODY)) {
		LuaEvent::Queue("onShipCollided", this, b);
	}

	return DynamicBody::OnCollision(b, flags, relVel);
}

//destroy ship in an explosion
void Ship::Explode()
{
	if (m_invulnerable) return;

	DumpBlackBoxReport();

	if (IsType(ObjectType::PLAYER)) {
		std::string cause;
		double speed = 0.0;
		if (!m_lastAttackerLabel.empty()) {
			cause = "Combat: Hostile Fire from " + m_lastAttackerLabel;
			speed = GetVelocity().Length();
		} else if (m_lastCollision.valid) {
			cause = "Collision: " + m_lastCollision.surface + " (" + m_lastCollision.otherLabel + ")";
			speed = m_lastCollision.relVel;
		} else {
			cause = "Catastrophic Structural Failure";
			speed = GetVelocity().Length();
		}
		LuaEvent::Queue("onPlayerShipDestroyed", this, cause, speed);
		LuaEvent::Emit();
	} else {
		std::string cause = m_lastCollision.valid ? m_lastCollision.surface : "Impact / Collision";
		double speed = m_lastCollision.valid ? m_lastCollision.relVel : GetVelocity().Length();
		LuaEvent::Queue("onShipExploded", this, cause, speed);
		LuaEvent::Emit();
	}

	const bool hasValidFrames = (Pi::player && !Pi::player->IsDead() && GetFrame().valid() && Pi::player->GetFrame().valid());
	const double distToPlayer = hasValidFrames ? GetPositionRelTo(Pi::player).Length() : 1e9;
	if (hasValidFrames && (distToPlayer < 50000.0 || this->GetFrame() == Pi::player->GetFrame())) {
		SfxManager::AddExplosion(this);
		Sound::BodyMakeNoise(this, "Explosion_1", 1.0f);
	}

	Pi::game->GetSpace()->KillBody(this);
	ClearThrusterState();
	AIClearInstructions();
	if (m_supercruise) {
		m_supercruise->Reset();
	}
	if (m_sublightBooster) {
		m_sublightBooster->Reset();
	}
	if (IsType(ObjectType::PLAYER)) {
		if (Pi::input) {
			Pi::input->ClearAllInput();
		}
		if (Player *p = static_cast<Player *>(this)) {
			if (PlayerShipController *psc = p->GetPlayerController()) {
				psc->ResetMouseCapture();
			}
		}
		auto gm = GetComponent<GunManager>();
		if (gm) {
			gm->SetAllGroupsFiring(false);
		}
		ImGui::GetIO().ClearInputKeys();
		ImGui::GetIO().ClearInputMouse();
		ImGui::ClearActiveID();
		ImGui::SetWindowFocus(nullptr);
		ImGui::SetMouseCursor(ImGuiMouseCursor_Arrow);
	}
}

void Ship::Revive()
{
	Body::Revive();
	m_thrusterHealth = 1.0f;
	m_hyperdriveHealth = 1.0f;
	m_shieldHealth = 1.0f;
	m_sensorHealth = 1.0f;
	for (auto &sub : m_subsystems) {
		sub.integrity = 1.0f;
		sub.disabled = false;
		if (sub.category == "weapon" && m_gunManager && !sub.slotId.empty()) {
			m_gunManager->SetWeaponHealth(StringName(sub.slotId), 1.0f);
		}
	}
	UpdateEquipStats();
	m_stats.hull_mass_left = float(m_type->hullMass);
	m_stats.shield_mass_left = m_stats.shield_mass;
	Properties().Set("hullMassLeft", m_stats.hull_mass_left);
	Properties().Set("hullPercent", 100.0f);
	Properties().Set("shieldMassLeft", m_stats.shield_mass_left);
	ClearThrusterState();
	SetVelocity(vector3d::Zero);
	SetAngVelocity(vector3d::Zero);
	SetTorque(vector3d::Zero);
	AIClearInstructions();
	m_wheelTransition = 0;
	m_wheelState = 1.0f;
	m_forceWheelUpdate = true;
	if (m_landingGearAnimation) {
		m_landingGearAnimation->SetProgress(1.0f);
		m_landingGearAnimation->Interpolate();
	}
	if (m_supercruise) {
		m_supercruise->Reset();
	}
	if (m_sublightBooster) {
		m_sublightBooster->Reset();
	}
	if (IsType(ObjectType::PLAYER)) {
		if (Pi::input) {
			Pi::input->ClearAllInput();
		}
		if (Player *p = static_cast<Player *>(this)) {
			if (PlayerShipController *psc = p->GetPlayerController()) {
				psc->ResetMouseCapture();
			}
		}
		auto gm = GetComponent<GunManager>();
		if (gm) {
			gm->SetAllGroupsFiring(false);
		}
		ImGui::GetIO().ClearInputKeys();
		ImGui::GetIO().ClearInputMouse();
		ImGui::ClearActiveID();
		ImGui::SetWindowFocus(nullptr);
		ImGui::SetMouseCursor(ImGuiMouseCursor_Arrow);
	}
}

bool Ship::DoDamage(float kgDamage)
{
	PROFILE_SCOPED()
	if (m_invulnerable) {
		return true;
	}

	if (!IsDead()) {
		float dam = kgDamage * 0.01f;
		if (m_stats.shield_mass_left > 0.0f) {
			if (m_stats.shield_mass_left > dam) {
				m_stats.shield_mass_left -= dam;
				dam = 0;
			} else {
				dam -= m_stats.shield_mass_left;
				m_stats.shield_mass_left = 0;
				if (IsType(ObjectType::PLAYER))
					Sound::CockpitVoice::Enqueue("shields_offline", Sound::CockpitVoice::Priority::CRITICAL, 8.0f);
			}
			Properties().Set("shieldMassLeft", m_stats.shield_mass_left);
		}

		m_shieldCooldown = DEFAULT_SHIELD_COOLDOWN_TIME;
		// create a collision location in the models local space and add it as a hit.
		Random rnd;
		rnd.seed(time(0));
		const vector3d randPos(
			rnd.Double() * 2.0 - 1.0,
			rnd.Double() * 2.0 - 1.0,
			rnd.Double() * 2.0 - 1.0);
		m_shields->AddHit(randPos * (GetPhysRadius() * 0.75));

		if (dam > 0.0f) {
			const float hullTuning = Clamp(float(Properties().Get("hull_tuning_mult").get_number(1.0)), 1.0f, 3.0f);
			dam /= hullTuning;
		}
		m_stats.hull_mass_left -= dam;
		Properties().Set("hullMassLeft", m_stats.hull_mass_left);
		Properties().Set("hullPercent", 100.0f * (m_stats.hull_mass_left / float(m_type->hullMass)));
		if (m_stats.hull_mass_left < 0) {
			Explode();
		} else {
			if (!IsType(ObjectType::PLAYER) && dam > 0.0f && m_supercruise && !m_supercruise->IsFsdOffline()) {
				const float hullFrac = m_stats.hull_mass_left / float(m_type->hullMass);
				if (hullFrac < 0.25f && Pi::rng.Double() < 0.35) {
					m_supercruise->SetFsdOffline(true);
				}
			}
			if (Pi::rng.Double() < dam)
				SfxManager::Add(this, TYPE_DAMAGE);
		}
	}

	//Output("Ouch! %s took %.1f kilos of damage from %s! (%.1f t hull left)\n", GetLabel().c_str(), kgDamage, attacker->GetLabel().c_str(), m_stats.hull_mass_left);
	return true;
}

void Ship::UpdateEquipStats()
{
	PropertyMap &p = Properties();

	m_stats.loaded_mass = p.Get("mass_cap");
	m_stats.static_mass = m_stats.loaded_mass + m_type->hullMass;

	m_stats.used_cargo = p.Get("usedCargo").get_integer();
	m_stats.free_cargo = p.Get("cargo_cap").get_integer() - m_stats.used_cargo;

	p.Set("loadedMass", m_stats.loaded_mass);
	p.Set("staticMass", m_stats.static_mass);

	float shield_cap = p.Get("shield_cap");
	const float shieldEff = Subsystems::CalcPerformanceMultiplier(m_shieldHealth);
	const float shieldTuning = Clamp(float(p.Get("shield_tuning_mult").get_number(1.0)), 1.0f, 3.0f);
	const float shieldPower = m_shieldPowerOffline ? 0.0f : Clamp(m_shieldPowerMult, 0.0f, 1.0f);
	m_stats.shield_mass = TONS_HULL_PER_SHIELD * shield_cap * shieldEff * shieldTuning * shieldPower;
	m_stats.shield_mass_left = std::min(m_stats.shield_mass_left, m_stats.shield_mass);
	p.Set("shieldMass", m_stats.shield_mass);
	p.Set("shieldMassLeft", m_stats.shield_mass_left);

	UpdateFuelStats();

	unsigned int thruster_power_cap = p.Get("thruster_power_cap");
	const double thrusterEff = m_thrusterPowerOffline ? 0.0 : double(Subsystems::CalcPerformanceMultiplier(m_thrusterHealth));
	const double power_mul = m_type->thrusterUpgrades[Clamp(thruster_power_cap, 0U, 3U)] * thrusterEff;
	m_propulsion->SetThrustPowerMult(power_mul, m_type->linThrust, m_type->angThrust);
	m_propulsion->SetDisabled(thrusterEff <= 0.001);

	m_stats.hyperspace_range = m_stats.hyperspace_range_max = 0;
	p.Set("hyperspaceRange", m_stats.hyperspace_range);
	p.Set("maxHyperspaceRange", m_stats.hyperspace_range_max);

	m_stats.atmo_shield_cap = p.Get("atmo_shield_cap");
	m_stats.radar_cap = m_sensorPowerOffline ? 0 : int(p.Get("radar_cap"));
	m_stats.sublight_sensor_cap = m_sensorPowerOffline ? 0 : int(p.Get("sublight_sensor_cap"));
	m_stats.sensor_tuning_mult = Clamp(float(p.Get("sensor_tuning_mult").get_number(1.0)), 1.0f, 3.0f);
	m_stats.warrant_scanner_cap = p.Get("warrant_scanner_cap");
	m_stats.scan_detector_cap = p.Get("scan_detector_cap");
	m_stats.wake_tracer_cap = p.Get("wake_tracer_cap");
	m_stats.fuel_scoop_cap = p.Get("fuel_scoop_cap");
	m_stats.cargo_life_support_cap = p.Get("cargo_life_support_cap");
	m_stats.hull_autorepair_cap = p.Get("hull_autorepair_cap");

	const int prevChaffMax = m_chaffAmmoMax;
	const int prevHeatSinkMax = m_heatSinkAmmoMax;
	m_stats.chaff_launcher_cap = p.Get("chaff_launcher_cap");
	m_stats.heatsink_launcher_cap = p.Get("heatsink_launcher_cap");
	m_stats.point_defense_cap = p.Get("point_defense_cap");

	m_chaffAmmoMax = std::max(0, m_stats.chaff_launcher_cap) * 10;
	m_heatSinkAmmoMax = std::max(0, m_stats.heatsink_launcher_cap) * 4;
	if (m_chaffAmmoMax > prevChaffMax)
		m_chaffAmmo += (m_chaffAmmoMax - prevChaffMax);
	m_chaffAmmo = Clamp(m_chaffAmmo, 0, m_chaffAmmoMax);

	if (m_heatSinkAmmoMax > prevHeatSinkMax)
		m_heatSinkAmmo += (m_heatSinkAmmoMax - prevHeatSinkMax);
	m_heatSinkAmmo = Clamp(m_heatSinkAmmo, 0, m_heatSinkAmmoMax);
}

void Ship::UpdateLuaStats()
{
	// This code cannot be in UpdateEquipStats itself because *Equip* needs to be
	// called in Init(), which is itself called in the constructor, but we absolutely
	// cannot use LuaObject<Ship>::* in a constructor, or else we'd fix the type of the
	// object to Ship forever, even though it could very well be a Player.
	// Updates at Gen 2019: Indeed, this function has been removed from
	// loading because loading is now a ctor: see Body.cpp
	UpdateEquipStats();
	PropertyMap &p = Properties();
	m_stats.hyperspace_range = m_stats.hyperspace_range_max = 0;
	int hyperclass = p.Get("hyperclass_cap");
	if (hyperclass) {
		std::tie(m_stats.hyperspace_range, m_stats.hyperspace_range_max) =
			LuaObject<Ship>::CallMethod<double, double>(this, "GetHyperspaceRange");
	}

	p.Set("hyperspaceRange", m_stats.hyperspace_range);
	p.Set("maxHyperspaceRange", m_stats.hyperspace_range_max);
}

void Ship::UpdateFuelStats()
{
	m_stats.fuel_tank_mass_left = m_propulsion->FuelTankMassLeft();
	Properties().Set("fuelMassLeft", m_stats.fuel_tank_mass_left);

	UpdateMass();
}

Ship::HyperjumpStatus Ship::CheckHyperjumpCapability() const
{
	if (GetFlightState() == HYPERSPACE)
		return HYPERJUMP_DRIVE_ACTIVE;

	if (IsHyperdriveOffline() || m_fsdPowerOffline || AreHardpointsDeployed() || (m_supercruise && m_supercruise->IsFsdOffline()) || AreThrustersDisabled())
		return HYPERJUMP_SAFETY_LOCKOUT;

	if (GetFlightState() != FLYING && GetFlightState() != JUMPING && GetFlightState() != SUPERCRUISE)
		return HYPERJUMP_SAFETY_LOCKOUT;

	return HYPERJUMP_OK;
}

Ship::HyperjumpStatus Ship::InitiateHyperjumpTo(const SystemPath &dest, int warmup_time, double duration, const HyperdriveSoundsTable &sounds, LuaRef checks)
{
	if (!dest.HasValidSystem() || (GetFlightState() != FLYING && GetFlightState() != SUPERCRUISE) || warmup_time < 1 || m_fsdPowerOffline || AreHardpointsDeployed())
		return HYPERJUMP_SAFETY_LOCKOUT;
	StarSystem *s = Pi::game->GetSpace()->GetStarSystem().Get();
	if (s && s->GetPath().IsSameSystem(dest))
		return HYPERJUMP_CURRENT_SYSTEM;

	m_hyperspace.dest = dest;
	m_hyperspace.countdown = warmup_time;
	m_hyperspace.now = false;
	m_hyperspace.waitingForAlign = false;
	m_hyperspace.isEmergency = false;
	m_hyperspace.jumpSurgeTimer = 0.0f;
	m_hyperspace.jumpSurgeDuration = 0.0f;
	m_hyperspace.duration = duration;
	m_hyperspace.checks = checks;
	m_hyperspace.sounds = sounds;

	if (IsType(ObjectType::PLAYER))
		Sound::CockpitVoice::Enqueue("hyperspace_charging", Sound::CockpitVoice::Priority::ADVISORY, 5.0f);

	return Ship::HYPERJUMP_OK;
}

Ship::HyperjumpStatus Ship::InitiateEmergencyHyperjump(int warmup_time, const HyperdriveSoundsTable &sounds, LuaRef checks)
{
	if ((GetFlightState() != FLYING && GetFlightState() != SUPERCRUISE) || warmup_time < 1 || m_fsdPowerOffline || AreHardpointsDeployed())
		return HYPERJUMP_SAFETY_LOCKOUT;

	m_hyperspace.dest = SystemPath();
	m_hyperspace.countdown = warmup_time;
	m_hyperspace.now = false;
	m_hyperspace.waitingForAlign = false;
	m_hyperspace.isEmergency = true;
	m_hyperspace.jumpSurgeTimer = 0.0f;
	m_hyperspace.jumpSurgeDuration = 0.0f;
	m_hyperspace.duration = 0.0;
	m_hyperspace.checks = checks;
	m_hyperspace.sounds = sounds;

	if (IsType(ObjectType::PLAYER))
		Sound::CockpitVoice::Enqueue("hyperspace_charging", Sound::CockpitVoice::Priority::ADVISORY, 5.0f);

	return Ship::HYPERJUMP_OK;
}

void Ship::AbortHyperjump()
{
	m_hyperspace.countdown = 0;
	m_hyperspace.now = false;
	m_hyperspace.waitingForAlign = false;
	m_hyperspace.isEmergency = false;
	m_hyperspace.jumpSurgeTimer = 0.0f;
	m_hyperspace.jumpSurgeDuration = 0.0f;
	m_hyperspace.duration = 0;
	m_hyperspace.checks = LuaRef();
}

bool Ship::GetHyperspaceTargetDirection(const SystemPath &dest, vector3d &outDirInShipFrame) const
{
	if (!Pi::game || !Pi::game->GetSpace())
		return false;

	Space *space = Pi::game->GetSpace();
	vector3d dirRoot;
	if (!space->GetHyperspaceTargetDirection(dest, dirRoot))
		return false;

	Frame *rootFrame = Frame::GetFrame(space->GetRootFrame());
	if (!rootFrame || !GetFrame().valid()) {
		outDirInShipFrame = dirRoot;
		return true;
	}

	outDirInShipFrame = (rootFrame->GetOrientRelTo(GetFrame()) * dirRoot).NormalizedSafe();
	return true;
}

bool Ship::IsHyperspaceTargetAligned(const SystemPath &dest, double *outAngleDeg) const
{
	if (outAngleDeg)
		*outAngleDeg = 180.0;

	if (!Pi::game || !Pi::game->GetSpace())
		return false;

	Space *space = Pi::game->GetSpace();
	vector3d dirRoot;
	if (!space->GetHyperspaceTargetDirection(dest, dirRoot))
		return false;

	const vector3d shipFwdRoot = -GetOrientRelTo(space->GetRootFrame()).VectorZ();
	const double dot = Clamp(shipFwdRoot.Dot(dirRoot), -1.0, 1.0);
	const double angleDeg = RAD2DEG(std::acos(dot));
	if (outAngleDeg)
		*outAngleDeg = angleDeg;

	return angleDeg <= HYPERJUMP_ALIGN_MAX_ANGLE_DEG;
}

const Body *Ship::GetHyperspaceTargetObscuredBy(const SystemPath &dest) const
{
	if (!Pi::game || !Pi::game->GetSpace())
		return nullptr;

	Space *space = Pi::game->GetSpace();
	vector3d dirRoot;
	if (!space->GetHyperspaceTargetDirection(dest, dirRoot))
		return nullptr;

	return space->CheckHyperspaceTargetObstructed(this, dirRoot);
}

float Ship::GetECMRechargeTime()
{
	float ecm_recharge_cap = Properties().Get("ecm_recharge_cap");
	return ecm_recharge_cap;
}

Ship::ECMResult Ship::UseECM()
{
	int ecm_power_cap = Properties().Get("ecm_power_cap");
	if (ecm_power_cap <= 0)
		return ECM_NOT_INSTALLED;
	if (m_ecmPowerOffline)
		return ECM_RECHARGING;
	if (m_ecmRecharge > 0.0f) return ECM_RECHARGING;

	Sound::BodyMakeNoise(this, "ECM", 1.0f);
	m_ecmRecharge = GetECMRechargeTime();

	// damage nearby missiles & jam nearby hostile ship gimbals/turrets
	const float ECM_RADIUS = 4000.0f;
	const float ECM_JAM_SHIP_RADIUS = 2500.0f;

	Space::BodyNearList nearby = Pi::game->GetSpace()->GetBodiesMaybeNear(this, ECM_RADIUS);
	for (Body *body : nearby) {
		if (body == this || body->GetFrame() != GetFrame()) continue;

		double dist = (body->GetPosition() - GetPosition()).Length();
		if (body->IsType(ObjectType::MISSILE)) {
			if (dist < ECM_RADIUS) {
				// increasing chance of destroying it with proximity
				if (Pi::rng.Double() > (dist / ECM_RADIUS)) {
					static_cast<Missile *>(body)->ECMAttack(ecm_power_cap);
				}
			}
		} else if (body->IsType(ObjectType::SHIP) && dist < ECM_JAM_SHIP_RADIUS) {
			Ship *other = static_cast<Ship *>(body);
			if (GetRelations(other) == 0 || other->IsAIAttacking(this)) {
				other->ApplyEcmJam(4.0f);
			}
		} else if (body->IsType(ObjectType::SPACESTATION) && dist < ECM_RADIUS) {
			LuaEvent::Queue("unlawfulDischargeECM", this);
		}
	}
	return ECM_ACTIVATED;
}

void Ship::SetHardpointsDeployed(bool deployed)
{
	if (deployed && (m_flightState == DOCKED || m_flightState == LANDED || m_flightState == SUPERCRUISE || m_flightState == HYPERSPACE))
		deployed = false;

	if (m_hardpointsDeployed == deployed)
		return;

	m_hardpointsDeployed = deployed;
	if (!deployed && m_gunManager) {
		m_gunManager->SetAllGroupsFiring(false);
	}
	if (IsType(ObjectType::PLAYER)) {
		Sound::BodyMakeNoise(this, "notify_beep", 0.55f);
	}
	LuaEvent::Queue("onShipHardpointsChanged", this, deployed);
}

bool Ship::ToggleHardpoints()
{
	SetHardpointsDeployed(!m_hardpointsDeployed);
	return m_hardpointsDeployed;
}

void Ship::SetPowerOfflineState(bool fsdOff, float shieldMult, bool ecmOff, bool pdOff, bool chaffOff, bool hsOff, float thermalMult, bool thrusterOff, bool sensorOff, float poweredDrawMW)
{
	m_fsdPowerOffline = fsdOff;
	m_shieldPowerMult = Clamp(shieldMult, 0.0f, 1.0f);
	m_shieldPowerOffline = (m_shieldPowerMult <= 0.001f);
	m_ecmPowerOffline = ecmOff;
	m_pointDefensePowerOffline = pdOff;
	m_chaffPowerOffline = chaffOff;
	m_heatSinkPowerOffline = hsOff;
	m_reactorThermalMult = Clamp(thermalMult, 0.5f, 2.0f);
	m_thrusterPowerOffline = thrusterOff;
	m_sensorPowerOffline = sensorOff;
	m_poweredDrawMW = std::max(0.0f, poweredDrawMW);

	if (m_supercruise) {
		m_supercruise->SetFsdOffline(IsHyperdriveOffline());
		if ((IsHyperdriveOffline() || AreThrustersDisabled()) && m_supercruise->IsActive()) {
			m_supercruise->EmergencyDrop(AreThrustersDisabled() ? "THRUSTERS UNPOWERED" : "FSD UNPOWERED");
		}
	}
	if ((IsHyperdriveOffline() || AreThrustersDisabled()) && IsHyperspaceActive()) {
		AbortHyperjump();
	}

	UpdateEquipStats();
}

int Ship::DeployChaff()
{
	if (m_stats.chaff_launcher_cap <= 0)
		return CM_NOT_INSTALLED;
	if (m_chaffPowerOffline)
		return CM_UNPOWERED;
	if (m_chaffAmmo <= 0)
		return CM_NO_AMMO;
	if (m_chaffCooldown > 0.0f)
		return CM_RECHARGING;

	m_chaffAmmo--;
	m_chaffActiveTimer = 10.0f;
	m_chaffCooldown = 10.0f;
	Sound::BodyMakeNoise(this, "ECM", 0.65f);
	return CM_OK;
}

int Ship::DeployHeatSink()
{
	if (m_stats.heatsink_launcher_cap <= 0)
		return CM_NOT_INSTALLED;
	if (m_heatSinkPowerOffline)
		return CM_UNPOWERED;
	if (m_heatSinkAmmo <= 0)
		return CM_NO_AMMO;
	if (m_heatSinkCooldown > 0.0f)
		return CM_RECHARGING;

	m_heatSinkAmmo--;
	m_heatSinkActiveTimer = 6.0f;
	m_heatSinkCooldown = 8.0f;
	if (m_gunManager)
		m_gunManager->CoolAllWeapons(0.85f);
	if (m_supercruise)
		m_supercruise->ClearHeatSpike();
	if (m_sublightBooster)
		m_sublightBooster->ClearHeat();
	Sound::BodyMakeNoise(this, "notify_beep", 0.7f);
	return CM_OK;
}

void Ship::RestockCountermeasures()
{
	m_chaffAmmo = m_chaffAmmoMax;
	m_heatSinkAmmo = m_heatSinkAmmoMax;
}

Missile *Ship::SpawnMissile(const MissileDef &missileStats, Body *target)
{
	if (GetFlightState() != FLYING)
		return 0;

	Missile *missile = new Missile(this, missileStats);
	missile->SetOrient(GetOrient());
	missile->SetFrame(GetFrame());
	const vector3d pos = GetOrient() * vector3d(0, GetAabb().min.y - 10, GetAabb().min.z);
	const vector3d vel = -40.0 * GetOrient().VectorZ();
	missile->SetPosition(GetPosition() + pos);
	missile->SetVelocity(GetVelocity() + vel);
	Pi::game->GetSpace()->AddBody(missile);

	if (target) {
		missile->AIKamikaze(target);
	}

	return missile;
}

void Ship::SetFlightState(Ship::FlightState newState)
{
	if (m_flightState == newState) return;
	if (IsHyperspaceActive() && (newState != FLYING) && (newState != SUPERCRUISE))
		AbortHyperjump();

	if (newState == FLYING) {
		m_testLanded = false;
		if (m_flightState == DOCKING || m_flightState == DOCKED || m_flightState == UNDOCKING)
			onUndock.emit();

		const bool wasDockedOrLanded = (m_flightState == DOCKING || m_flightState == DOCKED || m_flightState == UNDOCKING || m_flightState == LANDED);
		m_dockedWith = nullptr;

		if (wasDockedOrLanded) {
			// lock thrusters on for amount of time needed to push us out of station / off terrain
			static const double MASS_LOCK_REFERENCE(40000.0); // based purely on experimentation
			// limit the time to between 1.5 and 3.5 seconds of thrust, the player can override
			m_launchLockTimeout = std::min(std::max(1.5, 1.5 * (GetMass() / MASS_LOCK_REFERENCE)), 3.5);
		} else {
			m_launchLockTimeout = 0.0;
		}
	}

	if (newState == DOCKED || newState == LANDED || newState == SUPERCRUISE) {
		SetHardpointsDeployed(false);
	}

	if (newState == DOCKED || newState == LANDED) {
		m_launchLockTimeout = 0.0;
		ClearLinThrusterState();
		ClearAngThrusterState();
		if (m_sublightBooster)
			m_sublightBooster->Reset();
		if (newState == LANDED) {
			m_dockedWith = nullptr;
		}
	}

	m_flightState = newState;
	Properties().Set("flightState", EnumStrings::GetString("ShipFlightState", m_flightState));

	switch (m_flightState) {
	case FLYING:
		SetMoving(true);
		SetColliding(true);
		SetStatic(false);
		break;
	case DOCKING:
		SetMoving(false);
		SetColliding(false);
		SetStatic(false);
		break;
	case UNDOCKING:
		SetMoving(false);
		SetColliding(false);
		SetStatic(false);
		break;
		// TODO: set collision index? dynamic stations... use landed for open-air?
	case DOCKED:
		SetMoving(false);
		SetColliding(false);
		SetStatic(false);
		if (m_supercruise) m_supercruise->SetFsdOffline(false);
		break;
	case LANDED:
		SetMoving(false);
		SetColliding(true);
		SetStatic(true);
		break;
	case JUMPING:
		SetMoving(true);
		SetColliding(false);
		SetStatic(false);
		break;
	case HYPERSPACE:
		SetMoving(false);
		SetColliding(false);
		SetStatic(false);
		break;
	case SUPERCRUISE:
		SetMoving(true);
		SetColliding(false);
		SetStatic(false);
		break;
	}
}

void Ship::Blastoff()
{
	if (m_flightState != LANDED) return;

	vector3d up = GetPosition().Normalized();

	Frame *f = Frame::GetFrame(GetFrame());

	assert(f->GetBody()->IsType(ObjectType::PLANET));

	if (ManualDocking()) {
		if (!IsType(ObjectType::PLAYER)) {
			Log::Warning("It wasn't the player's ship that tried to take off without an autopilot!");
			return;
		}
		auto p = static_cast<Player *>(this);
		p->DoFixspeedTakeoff();
	} else {
		const double planetRadius = 2.0 + static_cast<Planet *>(f->GetBody())->GetTerrainHeight(up);
		SetVelocity(vector3d::Zero);
		SetAngVelocity(vector3d::Zero);
		SetFlightState(FLYING);

		SetPosition(up * planetRadius - GetAabb().min.y * up);
		CalcExternalForce();
		SetThrusterState(1, 1.0); // thrust upwards
	}

	OnTakeoff(f->GetBody());
}

void Ship::TestLanded()
{
	PROFILE_SCOPED()
	m_testLanded = false;
	if (m_launchLockTimeout > 0.0f) return;
	if (m_wheelState < 1.0f) return;
	if (IsType(ObjectType::PLAYER) && static_cast<const Player *>(this)->IsTakingOff()) return;

	Frame *f = Frame::GetFrame(GetFrame());

	if (f->GetBody()->IsType(ObjectType::PLANET)) {
		double speed = GetVelocity().Length();
		vector3d up = GetPosition().Normalized();
		if (GetVelocity().Dot(up) > 0.5) return;
		const double planetRadius = static_cast<Planet *>(f->GetBody())->GetTerrainHeight(up);

		if (speed < MAX_LANDING_SPEED) {
			// check player is sortof sensibly oriented for landing
			if (GetOrient().VectorY().Dot(up) > 0.99) {
				// position at zero altitude
				SetPosition(up * (planetRadius - GetAabb().min.y));

				// position facing in roughly the same direction
				vector3d right = up.Cross(GetOrient().VectorZ()).Normalized();
				SetOrient(matrix3x3d::FromVectors(right, up));

				SetVelocity(vector3d::Zero);
				SetAngVelocity(vector3d::Zero);
				ClearThrusterState();
				SetFlightState(LANDED);
				Sound::BodyMakeNoise(this, "Rough_Landing", 1.0f);
				OnLanded(f->GetBody());
				onLanded.emit();
			}
		}
	}
}

void Ship::SetLandedOn(Planet *p, float latitude, float longitude)
{
	m_wheelTransition = 0;
	m_wheelState = 1.0f;
	m_forceWheelUpdate = true;
	Frame *f_non_rot = Frame::GetFrame(p->GetFrame());
	SetFrame(f_non_rot->GetRotFrame());

	vector3d up = vector3d(cos(double(latitude)) * sin(double(longitude)), sin(double(latitude)), cos(double(latitude)) * cos(double(longitude)));
	const double planetRadius = p->GetTerrainHeight(up);
	SetPosition(up * (planetRadius - GetAabb().min.y));
	vector3d right = up.Cross(vector3d(0, 0, 1)).Normalized();
	SetOrient(matrix3x3d::FromVectors(right, up));
	SetVelocity(vector3d::Zero);
	SetAngVelocity(vector3d::Zero);
	ClearThrusterState();
	SetFlightState(LANDED);
	OnLanded(p);
	onLanded.emit();
}

void Ship::SetFrame(FrameId fId)
{
	if (fId != GetFrame()) {
		m_exhaustSpawner.ClearChannelState();
	}
	DynamicBody::SetFrame(fId);
}

void Ship::TimeStepUpdate(const float timeStep)
{
	PROFILE_SCOPED()

	m_lastDamageSound += timeStep;
	m_transponder.Update(timeStep);

	if (m_flightState == SUPERCRUISE) {
		// In Supercruise, cancel Newtonian forces/torques so DynamicBody integrates kinematic FSD velocity cleanly
		SetForce(-GetExternalForce());
		SetTorque(vector3d(0.0));
		ClearThrusterState();
	} else {
		// If docked, station is responsible for updating position/orient of ship
		// but we call this crap anyway and hope it doesn't do anything bad
		const vector3d thrust = m_propulsion->GetActualLinThrust();
		AddRelForce(thrust);
		AddRelTorque(m_propulsion->GetActualAngThrust());

		//apply extra atmospheric flight forces
		AddTorque(CalcAtmoTorque());

		if (m_sublightBooster) {
			if (m_flightState == FLYING)
				m_sublightBooster->Update(timeStep);
			else
				m_sublightBooster->Reset();
		}
	}

	if (m_landingGearAnimation) {
		m_landingGearAnimation->SetProgress(m_wheelState);
		if (m_forceWheelUpdate) {
			m_landingGearAnimation->Interpolate();
			m_forceWheelUpdate = false;
		}
	}

	if (!m_cargoSpawnQueue.empty()) {
		ProcessSpawnQueue();
	}

	m_dragCoeff = DynamicBody::DEFAULT_DRAG_COEFF * (1.0 + 0.25 * m_wheelState);
	DynamicBody::TimeStepUpdate(timeStep);

	// fuel use decreases mass, so do this as the last thing in the frame
	if (m_flightState != SUPERCRUISE) {
		UpdateFuel(timeStep);
	}

	const bool beaconsActive = m_beaconsEnabled && (m_flightState != HYPERSPACE);
	m_navLights->SetEnabled(beaconsActive);
	m_navLights->Update(timeStep);
	if (m_shipLights)
		m_shipLights->Update(timeStep);
	if (m_sensors.get()) m_sensors->Update(timeStep);

	// Black Box periodic flight path snapshot every 0.5s for ships in flight
	if (Pi::config && Pi::config->Int("EnableBlackBox", 0) != 0) {
		m_blackBoxRecordTimer += timeStep;
		if (m_blackBoxRecordTimer >= 0.5) {
			m_blackBoxRecordTimer = 0.0;
			if (m_flightState == FLYING || m_flightState == DOCKING || m_flightState == UNDOCKING) {
				BlackBoxRecord rec;
				rec.time = Pi::game ? Pi::game->GetTime() : 0.0;
				rec.pos = GetPosition();
				rec.vel = GetVelocity();
				rec.speed = rec.vel.Length();

				rec.distToStation = -1.0;
				if (Pi::game && Pi::game->GetSpace()) {
					Frame *f = Frame::GetFrame(GetFrame());
					if (f && f->GetBody() && f->GetBody()->IsType(ObjectType::SPACESTATION)) {
						rec.distToStation = GetPositionRelTo(f->GetBody()).Length();
					}
				}

				const char *fstateStr = EnumStrings::GetString("ShipFlightState", m_flightState);
				rec.flightState = fstateStr ? fstateStr : "Unknown";

				const char *cmdStr = m_curAICmd ? EnumStrings::GetString("ShipAICmdName", m_curAICmd->GetType()) : "None";
				rec.aiCmd = cmdStr ? cmdStr : "None";

				char aiTargetBuf[128] = "None";
				if (m_curAICmd) {
					m_curAICmd->GetStatusText(aiTargetBuf);
				}
				rec.aiTarget = aiTargetBuf;

				m_blackBox.push_back(rec);
				while (m_blackBox.size() > 30) {
					m_blackBox.pop_front();
				}
			}
		}
	}
}

void Ship::DoThrusterSounds() const
{
	// XXX any ship being the current camera body should emit sounds
	// also, ship sounds could be split to internal and external sounds

	// XXX sound logic could be part of a bigger class (ship internal sounds)
	/* Ship engine noise. less loud inside */
	float v_env = (Pi::game->GetWorldView()->shipView->IsExteriorView() ? 1.0f : 0.5f);
	static Sound::Event sndev;
	float volBoth = 0.0f;
	volBoth += 0.5f * fabs(m_propulsion->GetLinThrusterState().y);
	volBoth += 0.5f * fabs(m_propulsion->GetLinThrusterState().z);

	float targetVol[2] = { volBoth, volBoth };
	if (m_propulsion->GetLinThrusterState().x > 0.0)
		targetVol[0] += 0.5f * float(m_propulsion->GetLinThrusterState().x);
	else
		targetVol[1] += -0.5f * float(m_propulsion->GetLinThrusterState().x);

	targetVol[0] = v_env * Clamp(targetVol[0], 0.0f, 1.0f);
	targetVol[1] = v_env * Clamp(targetVol[1], 0.0f, 1.0f);
	float dv_dt[2] = { 4.0f, 4.0f };
	if (!sndev.VolumeAnimate(targetVol, dv_dt)) {
		sndev.Play("Thruster_large", 0.0f, 0.0f, Sound::OP_REPEAT);
		sndev.VolumeAnimate(targetVol, dv_dt);
	}
	float angthrust = 0.1f * v_env * float(m_propulsion->GetAngThrusterState().Length());

	static Sound::Event angThrustSnd;
	if (!angThrustSnd.VolumeAnimate(angthrust, angthrust, 5.0f, 5.0f)) {
		angThrustSnd.Play("Thruster_Small", 0.0f, 0.0f, Sound::OP_REPEAT);
		angThrustSnd.VolumeAnimate(angthrust, angthrust, 5.0f, 5.0f);
	}

	static Sound::Event boosterLoopSnd;
	const bool boostActive = !IsDead() && (GetFlightState() == FLYING) && m_sublightBooster && m_sublightBooster->IsActive();
	const bool overdrive = boostActive && (m_sublightBooster->GetOverdriveTimer() > 0.0f);
	const float boostEnv = Pi::game->GetWorldView()->shipView->IsExteriorView() ? 1.0f : 0.72f;
	const float targetBoostVol = boostActive ? Clamp((overdrive ? 0.95f : 0.78f) * boostEnv, 0.0f, 1.0f) : 0.0f;
	if (targetBoostVol > 0.01f) {
		if (!boosterLoopSnd.IsPlaying()) {
			boosterLoopSnd.Play("Booster_Loop", 0.05f, 0.05f, Sound::OP_REPEAT);
		}
		boosterLoopSnd.VolumeAnimate(targetBoostVol, targetBoostVol, 6.0f, 6.0f);
	} else if (boosterLoopSnd.IsPlaying()) {
		boosterLoopSnd.FadeOut(4.5f, Sound::OP_REPEAT);
	}
}

// for timestep changes, to stop autopilot overshoot
// either adds half of current accel if decelerating
void Ship::TimeAccelAdjust(const float timeStep)
{
	if (!AIIsActive() || GetFlightState() != Ship::FLYING)
		return;
	if (timeStep > 0.25f)
		return;
	if (m_curAICmd && (m_curAICmd->GetType() == AICommand::CMD_DOCK || m_curAICmd->GetType() == AICommand::CMD_DEPART))
		return;
#ifdef DEBUG_AUTOPILOT
	if (this->IsType(ObjectType::PLAYER))
		Output("Time accel adjustment, step = %.1f, decel = %s\n", double(timeStep),
			m_decelerating ? "true" : "false");
#endif
	vector3d vdiff = double(timeStep) * GetLastForce() * (1.0 / GetMass());
	if (!m_decelerating) vdiff = -2.0 * vdiff;
	const double maxKick = std::min(25.0, GetVelocity().Length() * 0.25);
	const double vLen = vdiff.Length();
	if (vLen > maxKick && vLen > 1e-6)
		vdiff *= (maxKick / vLen);
	SetVelocity(GetVelocity() + vdiff);
}

void Ship::DepleteShieldsForEmergencyDrop(float cooldownTime)
{
	if (m_invulnerable || IsDead())
		return;

	if (m_stats.shield_mass > 0.0f && m_stats.shield_mass_left > 0.01f) {
		m_stats.shield_mass_left = 0.0f;
		m_shieldCooldown = cooldownTime;
		Properties().Set("shieldMassLeft", m_stats.shield_mass_left);
		Sound::BodyMakeNoise(this, "Shieldhit", 1.0f);
		if (IsType(ObjectType::PLAYER))
			Sound::CockpitVoice::Enqueue("shields_offline", Sound::CockpitVoice::Priority::CRITICAL, 8.0f);
	} else {
		// No shields or shields already down: emergency drop shock damages hull by 10%
		const float newHullPct = std::max(1.0f, GetPercentHull() - 10.0f);
		SetPercentHull(newHullPct);
		Sound::BodyMakeNoise(this, "Hull_hit_Small", 1.0f);
	}
}

double Ship::GetHullTemperature() const
{
	// TODO: fix this to calculate appropriate skin friction and heating.
	//const double dragCoeff = DynamicBody::DEFAULT_DRAG_COEFF * 1.25;
	//const double dragGs = CalcAtmosphericDrag(GetVelocity().LengthSqr(), GetClipRadius(), dragCoeff) / (GetMass() * 9.81);
	//return dragGs / 25.0;
	// TODO: fix this to properly account for heating due to air friction instead of G-force.
	double dragGs = GetAtmosForce().Length() / (GetMass() * 9.81);
	double atmoTemp = dragGs / (15.0 * (1.0 + m_stats.atmo_shield_cap + (2.0 * (1.0 - m_wheelState))));
	double temp = atmoTemp;
	if (m_supercruise)
		temp = std::max(temp, m_supercruise->GetHeatSpike());
	if (m_sublightBooster)
		temp = std::max(temp, double(m_sublightBooster->GetHeat()) * 0.55);
	temp *= double(m_reactorThermalMult);
	if (m_heatSinkActiveTimer > 0.0f)
		temp *= 0.15;
	return temp;
}

void Ship::SetAlertState(AlertState as)
{
	m_alertState = as;
	Properties().Set("alertStatus", EnumStrings::GetString("ShipAlertStatus", as));
}

void Ship::UpdateAlertState()
{
	// no alerts if no radar
	if (m_stats.radar_cap <= 0) {
		// clear existing alert state if there was one
		if (GetAlertState() != ALERT_NONE) {
			SetAlertState(ALERT_NONE);
			LuaEvent::Queue("onShipAlertChanged", this, EnumStrings::GetString("ShipAlertStatus", ALERT_NONE));
		}
		return;
	}

	// Docked or landed ships do not run active 100 km proximity radar alerts
	if (m_flightState == DOCKED || m_flightState == LANDED) {
		if (GetAlertState() != ALERT_NONE) {
			SetAlertState(ALERT_NONE);
			LuaEvent::Queue("onShipAlertChanged", this, EnumStrings::GetString("ShipAlertStatus", ALERT_NONE));
		}
		m_shipNear = false;
		m_shipFiring = false;
		m_missileDetected = false;
		return;
	}

	bool ship_is_near = false, ship_is_firing = false, missile_detected = false;

	// sanity check: m_lastAlertUpdate should not be in the future.
	// reset and re-check if it is.
	if (m_lastAlertUpdate > Pi::game->GetTime()) {
		m_lastAlertUpdate = 0;
		m_shipNear = false;
		m_shipFiring = false;
		m_missileDetected = false;
	}

	const double alertInterval = (Pi::game && Pi::game->GetTimeStep() > 0.25f)
		? std::max(1.0, double(Pi::game->GetTimeStep()) * 4.0)
		: 1.0;
	if (m_lastAlertUpdate + alertInterval <= Pi::game->GetTime()) {
		// time to update the list again, once per second should suffice
		m_lastAlertUpdate = Pi::game->GetTime();

		static const double ALERT_DISTANCE = 100000.0; // 100km
		Space::BodyNearList nearbyBodies = Pi::game->GetSpace()->GetBodiesMaybeNear(this, ALERT_DISTANCE);

		// handle the results
		for (auto i : nearbyBodies) {
			if ((i) == this) continue;

			if ((i)->IsType(ObjectType::SHIP)) {
				// TODO: Here there were a const on Ship*, now it cannot remain because of ship->firing and so, this open a breach...
				// A solution is to put a member on ship: true if is firing, false if is not
				Ship *ship = static_cast<Ship *>(i);

				if (ship->GetShipType()->tag == ShipType::TAG_STATIC_SHIP) continue;
				if (ship->GetFlightState() == LANDED || ship->GetFlightState() == DOCKED) continue;

				Uint32 gunstate = ship->m_gunManager->IsFiring();
				if (!SupercruiseController::IsShipVisibleToSensors(this, ship) && !gunstate)
					continue;
				if (!gunstate && !SupercruiseController::HasTrackedLock(this, ship) && !SupercruiseController::IsShipFTL(ship) && ship->IsTransponderActive()) {
					const double radarRange = Visibility::GetRadarDisplayRange(this);
					if (radarRange <= 0.0 || GetPositionRelTo(ship).LengthSqr() > radarRange * radarRange)
						continue;
				}

				if (GetPositionRelTo(ship).LengthSqr() < ALERT_DISTANCE * ALERT_DISTANCE) {
					ship_is_near = true;

					if (gunstate) {
						ship_is_firing = true;
						break;
					}
				}
			} else if ((i)->IsType(ObjectType::MISSILE)) {
				Missile *missile = static_cast<Missile *>(i);

				if (missile->GetOwner() != this) {
					if (GetPositionRelTo(missile).LengthSqr() < ALERT_DISTANCE * ALERT_DISTANCE) {
						missile_detected = true;
						break;
					}
				}
			}
		}

		// store
		m_shipNear = ship_is_near;
		m_shipFiring = ship_is_firing;
		m_missileDetected = missile_detected;
	} else {
		ship_is_near = m_shipNear;
		ship_is_firing = m_shipFiring;
		missile_detected = m_missileDetected;
	}

	bool changed = false;
	switch (m_alertState) {
	case ALERT_NONE:
		if (ship_is_near) {
			SetAlertState(ALERT_SHIP_NEARBY);
			changed = true;
		}
		if (ship_is_firing) {
			m_lastFiringAlert = Pi::game->GetTime();
			SetAlertState(ALERT_SHIP_FIRING);
			changed = true;
		}
		if (missile_detected) {
			m_lastFiringAlert = Pi::game->GetTime();
			SetAlertState(ALERT_MISSILE_DETECTED);
			changed = true;
		}
		break;

	case ALERT_SHIP_NEARBY:
		if (!ship_is_near && !missile_detected) {
			SetAlertState(ALERT_NONE);
			changed = true;
		} else if (ship_is_firing) {
			m_lastFiringAlert = Pi::game->GetTime();
			SetAlertState(ALERT_SHIP_FIRING);
			changed = true;
		} else if (missile_detected) {
			m_lastFiringAlert = Pi::game->GetTime();
			SetAlertState(ALERT_MISSILE_DETECTED);
			changed = true;
		}
		break;

	case ALERT_SHIP_FIRING:
	case ALERT_MISSILE_DETECTED:
		if (!ship_is_near && !missile_detected) {
			SetAlertState(ALERT_NONE);
			changed = true;
		} else if (ship_is_firing || missile_detected) {
			m_lastFiringAlert = Pi::game->GetTime();
		} else if (m_lastFiringAlert + 60.0 <= Pi::game->GetTime()) {
			SetAlertState(ALERT_SHIP_NEARBY);
			changed = true;
		}
		break;
	}

	if (changed)
		LuaEvent::Queue("onShipAlertChanged", this, EnumStrings::GetString("ShipAlertStatus", GetAlertState()));
}

void Ship::UpdateFuel(const float timeStep)
{
	m_propulsion->UpdateFuel(timeStep);
	UpdateFuelStats();
	Properties().Set("fuel", GetFuel() * 100); // XXX to match SetFuelPercent

	if (m_propulsion->IsFuelStateChanged())
		LuaEvent::Queue("onShipFuelChanged", this, EnumStrings::GetString("PropulsionFuelStatus", m_propulsion->GetFuelState()));
}

void Ship::ConsumeFuelTons(double tons)
{
	m_propulsion->ConsumeFuelTons(tons);
	UpdateFuelStats();
	Properties().Set("fuel", GetFuel() * 100);

	if (m_propulsion->IsFuelStateChanged())
		LuaEvent::Queue("onShipFuelChanged", this, EnumStrings::GetString("PropulsionFuelStatus", m_propulsion->GetFuelState()));
}

void Ship::StaticUpdate(const float timeStep)
{
	PROFILE_SCOPED()
	// do player sounds before dead check, so they also turn off
	if (IsType(ObjectType::PLAYER)) DoThrusterSounds();

	if (IsDead()) return;

	if (m_supercruise) m_supercruise->StaticUpdate(timeStep);
	if (m_controller) m_controller->StaticUpdate(timeStep);

	const double hullTemp = GetHullTemperature();
	if (hullTemp > 1.0) {
		DoDamage(hullTemp);
	}

	if (m_flightState == FLYING) {
		Frame *frame = Frame::GetFrame(GetFrame());
		Body *astro = frame->GetBody();
		if (astro && astro->IsType(ObjectType::PLANET)) {
			Planet *p = static_cast<Planet *>(astro);
			double dist = GetPosition().Length();
			double pressure, density;
			p->GetAtmosphericState(dist, &pressure, &density);

			int atmo_shield_cap = std::max(m_stats.atmo_shield_cap, 1); // needs to have some shielding by default
			if (pressure > (m_type->atmosphericPressureLimit * atmo_shield_cap)) {
				float damage = float(pressure - m_type->atmosphericPressureLimit);
				DoDamage(damage);
			}

			SpawnThrusterExhaustParticles(timeStep);
		}
	}

	UpdateAlertState();

	/* FUEL SCOOPING!!!!!!!!! */
	if (m_flightState == FLYING && m_stats.fuel_scoop_cap > 0) {
		// TODO: this isn't the cleanest, but at least it's performant and the
		// fiddly bits are delegated to Lua
		Frame *frame = Frame::GetFrame(GetFrame());
		Body *astro = frame->GetBody();
		if (astro && astro->IsType(ObjectType::PLANET)) {
			Planet *p = static_cast<Planet *>(astro);
			if (p->GetSystemBody()->IsScoopable()) {
				const double dist = GetPosition().Length();
				double pressure, density;
				p->GetAtmosphericState(dist, &pressure, &density);

				const double speed = GetVelocity().Length();
				const vector3d vdir = GetVelocity().Normalized();
				const vector3d pdir = -GetOrient().VectorZ();
				const double dot = vdir.Dot(pdir);
				const double speed_times_density = speed * density;
				/*
				 * speed = m/s, density = g/cm^3 -> T/m^3, pressure = Pa -> N/m^2 -> kg/(m*s^2)
				 * m    T      kg         m*kg^2           kg^2
				 * - * --- * ----- = 1000 ------- = 1000 -------
				 * s   m^3   m*s^2        m^4*s^3        m^3*s^3
				 *
				 * fuel_scoop_cap = area, m^2. rate = kg^2/(m*s^3) = (Pa*kg)/s^2
				 */
				const double hydrogen_density = 0.0002;
				if ((m_stats.free_cargo > 0) && (dot > 0.90) && speed_times_density > (100.0 * 0.3)) {
					const double rate = speed_times_density * hydrogen_density * double(m_stats.fuel_scoop_cap);
					m_hydrogenScoopedAccumulator += rate * timeStep;
					if (m_hydrogenScoopedAccumulator > 1) {
						const double scoopedTons = floor(m_hydrogenScoopedAccumulator);
						LuaEvent::Queue("onShipScoopFuel", this, p, scoopedTons);
						m_hydrogenScoopedAccumulator -= scoopedTons;
					}
				}
			}
		}
	}

	if (m_flightState == FLYING)
		m_launchLockTimeout -= timeStep;
	if (m_launchLockTimeout < 0) m_launchLockTimeout = 0;
	if (m_flightState == JUMPING || m_flightState == HYPERSPACE || m_flightState == SUPERCRUISE)
		m_launchLockTimeout = 0;

	// lasers
	GetComponent<GunManager>()->StaticUpdate(timeStep);

	// TODO: this is abominable.
	// It will lead to multiple sound cutouts with more than a single beam laser
	// Unfortunately, I don't have the time or inclination to completely rewrite the sound system at this juncture

	GunManager::WeaponIndexSet firedGuns = m_gunManager->GetGunsFiredThisFrame();
	GunManager::WeaponIndexSet stoppedGuns = m_gunManager->GetGunsStoppedThisFrame();

	for (size_t i = 0; i < m_gunManager->GetNumWeapons(); i++) {
		const GunManager::WeaponState *ws = m_gunManager->GetWeaponState(i);
		if (ws->data.projectileType == GunManager::PROJECTILE_BEAM) {
			if (m_gunManager->GetWeaponGroups()[ws->group].firing) {
				float vl, vr;
				Sound::CalculateStereo(this, 1.0f, &vl, &vr);
				if (firedGuns[i]) {
					m_beamLaser[i % 2].Play("Beam_laser", vl, vr, Sound::OP_REPEAT);
				} else {
					// update volume
					m_beamLaser[i % 2].SetVolume(vl, vr);
				}
			} else if (stoppedGuns[i]) {
				m_beamLaser[i % 2].Stop();
			}
		} else if (firedGuns[i]) {
			Sound::BodyMakeNoise(this, "Pulse_Laser", 1.0f);
		}
	}

	if (firedGuns.any())
		LuaEvent::Queue("onShipFiring", this);

	if (m_ecmRecharge > 0.0f) {
		m_ecmRecharge = std::max(0.0f, m_ecmRecharge - timeStep);
	}

	if (m_chaffActiveTimer > 0.0f) {
		m_chaffActiveTimer = std::max(0.0f, m_chaffActiveTimer - timeStep);
	}
	if (m_chaffCooldown > 0.0f) {
		m_chaffCooldown = std::max(0.0f, m_chaffCooldown - timeStep);
	}
	if (m_heatSinkActiveTimer > 0.0f) {
		m_heatSinkActiveTimer = std::max(0.0f, m_heatSinkActiveTimer - timeStep);
		if (m_gunManager)
			m_gunManager->CoolAllWeapons(Clamp(timeStep * 0.8f, 0.0f, 1.0f));
	}
	if (m_heatSinkCooldown > 0.0f) {
		m_heatSinkCooldown = std::max(0.0f, m_heatSinkCooldown - timeStep);
	}
	if (m_ecmJammedTimer > 0.0f) {
		m_ecmJammedTimer = std::max(0.0f, m_ecmJammedTimer - timeStep);
	}

	// Hardpoint deployment animation state
	const float deployRate = 1.0f / 0.8f;
	if (m_hardpointsDeployed && m_hardpointDeployProgress < 1.0f) {
		m_hardpointDeployProgress = std::min(1.0f, m_hardpointDeployProgress + deployRate * timeStep);
	} else if (!m_hardpointsDeployed && m_hardpointDeployProgress > 0.0f) {
		m_hardpointDeployProgress = std::max(0.0f, m_hardpointDeployProgress - deployRate * timeStep);
	}

	// Automated Point Defense Turret missile interception
	if (m_pointDefenseCooldown > 0.0f) {
		m_pointDefenseCooldown = std::max(0.0f, m_pointDefenseCooldown - timeStep);
	}
	if (GetFlightState() == FLYING && m_stats.point_defense_cap > 0 && !m_pointDefensePowerOffline && m_pointDefenseCooldown <= 0.0f && Pi::game && Pi::game->GetSpace()) {
		const double PD_RANGE = 2500.0;
		Space::BodyNearList nearby = Pi::game->GetSpace()->GetBodiesMaybeNear(this, PD_RANGE);
		Missile *closestMissile = nullptr;
		double closestDistSq = PD_RANGE * PD_RANGE;
		for (Body *b : nearby) {
			if (!b || b->IsDead() || b->GetFrame() != GetFrame() || !b->IsType(ObjectType::MISSILE))
				continue;
			Missile *m = static_cast<Missile *>(b);
			if (m->GetOwner() == this)
				continue;
			const double d2 = (m->GetPosition() - GetPosition()).LengthSqr();
			if (d2 < closestDistSq) {
				closestDistSq = d2;
				closestMissile = m;
			}
		}
		if (closestMissile) {
			const int pdCount = Clamp(m_stats.point_defense_cap, 1, 3);
			m_pointDefenseCooldown = 0.35f / float(pdCount);
			const vector3d rel = closestMissile->GetPosition() - GetPosition();
			const vector3d dir = rel.NormalizedSafe();
			ProjectileData pdProj;
			pdProj.lifespan = 0.45f;
			pdProj.speed = 6000.0f;
			pdProj.damage = 0.0f; // Direct intercept damage applied cleanly below
			pdProj.length = 18.0f;
			pdProj.width = 2.0f;
			pdProj.color = Color(255, 220, 120, 255);
			pdProj.mining = false;
			pdProj.beam = false;
			Projectile::Add(this, pdProj, GetPosition() + dir * (GetClipRadius() + 4.0), GetVelocity(), dir * pdProj.speed);
			CollisionContact dummy;
			closestMissile->OnDamage(this, 40.0f, dummy);
			Sound::BodyMakeNoise(this, "Pulse_Laser", 0.35f);
		}
	}

	if (m_shieldCooldown > 0.0f) {
		m_shieldCooldown = std::max(0.0f, m_shieldCooldown - timeStep);
	}

	if (m_stats.shield_mass > 0.0f && m_stats.shield_mass_left < m_stats.shield_mass) {
		const float prevFrac = m_stats.shield_mass_left / m_stats.shield_mass;
		// 250 second recharge, scaled by shield generator integrity
		float recharge_rate = 0.004f * Subsystems::CalcPerformanceMultiplier(m_shieldHealth);
		float booster = Properties().Get("shield_energy_booster_cap");
		recharge_rate *= booster ? booster : 1.0f;
		m_stats.shield_mass_left = Clamp(m_stats.shield_mass_left + m_stats.shield_mass * recharge_rate * timeStep, 0.0f, m_stats.shield_mass);
		Properties().Set("shieldMassLeft", m_stats.shield_mass_left);
		const float newFrac = m_stats.shield_mass_left / m_stats.shield_mass;
		if (IsType(ObjectType::PLAYER) && GetFlightState() == FLYING && prevFrac < 0.15f && newFrac >= 0.15f)
			Sound::CockpitVoice::Enqueue("shields_online", Sound::CockpitVoice::Priority::ADVISORY, 20.0f);
	}

	if (m_wheelTransition) {
		m_wheelState += m_wheelTransition * 0.3f * timeStep;
		m_wheelState = Clamp(m_wheelState, 0.0f, 1.0f);
		if (is_equal_exact(m_wheelState, 0.0f) || is_equal_exact(m_wheelState, 1.0f)) {
			m_wheelTransition = 0;
			// TODO: this really needs to be driven by the animation; work around it by forcing an update for the last frame of the animation
			m_forceWheelUpdate = true;
			if (m_landingGearAnimation)
				GetModel()->SetAnimationActive(GetModel()->FindAnimationIndex(m_landingGearAnimation), false);
		}
	}

	if (m_testLanded) TestLanded();

	if (m_stats.hull_autorepair_cap && m_stats.hull_mass_left < float(m_type->hullMass)) {
		m_stats.hull_mass_left = std::min(m_stats.hull_mass_left + 0.1f * timeStep, float(m_type->hullMass));
		Properties().Set("hullMassLeft", m_stats.hull_mass_left);
		Properties().Set("hullPercent", 100.0f * (m_stats.hull_mass_left / float(m_type->hullMass)));
	}

	// After calling StartHyperspaceTo this Ship must not spawn objects
	// holding references to it (eg missiles), as StartHyperspaceTo
	// removes the ship from Space::bodies and so the missile will not
	// have references to this cleared by NotifyRemoved()
	if (m_hyperspace.now) {
		m_hyperspace.now = false;
		EnterHyperspace();
	}

	if (m_flightState == JUMPING && m_hyperspace.jumpSurgeDuration > 0.0f) {
		m_hyperspace.jumpSurgeTimer += timeStep;
		const float surgeProgress = Clamp(m_hyperspace.jumpSurgeTimer / m_hyperspace.jumpSurgeDuration, 0.0f, 1.0f);

		// Perform final alignment perfection toward the exact target system vector
		vector3d targetDirInFrame;
		if (GetHyperspaceTargetDirection(m_hyperspace.dest, targetDirInFrame) && targetDirInFrame.LengthSqr() > 0.5) {
			const vector3d fwd = (-GetOrient().VectorZ()).NormalizedSafe();
			const vector3d axis = fwd.Cross(targetDirInFrame);
			const double axisLen = axis.Length();
			const double dot = Clamp(fwd.Dot(targetDirInFrame), -1.0, 1.0);
			const double angle = std::acos(dot);
			if (angle > 1e-4 && axisLen > 1e-7) {
				const double frac = (surgeProgress > 0.75f) ? 1.0 : Clamp(1.0 - std::exp(-10.0 * double(timeStep)), 0.0, 1.0);
				const matrix3x3d rot = matrix3x3d::Rotate(angle * frac, axis / axisLen);
				SetOrient((rot * GetOrient()).Normalized());
				m_interpOrient = GetOrient();
			}
		}

		// Surge velocity forward along the aligned jump vector
		SetAngVelocity(vector3d::Zero);
		ClearThrusterState();
		const vector3d alignedFwd = (-GetOrient().VectorZ()).NormalizedSafe();
		const double baseSpeed = std::max(GetVelocity().Length(), 2500.0);
		SetVelocity(alignedFwd * std::min(baseSpeed * (1.0 + double(timeStep) * 4.5), 2.5e7));

		if (m_hyperspace.jumpSurgeTimer >= m_hyperspace.jumpSurgeDuration) {
			m_hyperspace.jumpSurgeTimer = 0.0f;
			m_hyperspace.jumpSurgeDuration = 0.0f;
			m_hyperspace.now = true;
			// Fire OnBeforeEnterHyperspace one tick before EnterHyperspace removes the body
			OnBeforeEnterHyperspace();
		}
		return;
	}

	if (m_hyperspace.countdown > 0.0f) {
		// Check the Lua function
		bool abort = false;
		lua_State *l = m_hyperspace.checks.GetLua();
		if (l) {
			m_hyperspace.checks.PushCopyToStack();
			if (lua_isfunction(l, -1)) {
				lua_call(l, 0, 1);
				abort = !lua_toboolean(l, -1);
				lua_pop(l, 1);
			}
		}
		if (abort) {
			AbortHyperjump();
		} else if (this->IsType(ObjectType::PLAYER)) {
			if (!is_equal_exact(m_wheelState, 0.0f)) {
				AbortHyperjump();
				Sound::BodyMakeNoise(this, "notify_beep", 0.7f);
			} else if (m_hyperspace.isEmergency) {
				m_hyperspace.countdown = std::max(0.0f, m_hyperspace.countdown - timeStep);
				if (m_hyperspace.countdown <= 0.0f) {
					Space *space = Pi::game ? Pi::game->GetSpace() : nullptr;
					Background::Container *bg = space ? space->GetBackground() : nullptr;
					Background::SkyCatalogStar star;
					float angleDeg = 0.0f;
					const vector3d shipFwdRoot = space ? -GetOrientRelTo(space->GetRootFrame()).VectorZ() : vector3d(0, 0, -1);
					if (!bg || !bg->GetStarfield()->FindClosestSkyStar(vector3f(shipFwdRoot), 45.0f, star, angleDeg)) {
						AbortHyperjump();
						Sound::BodyMakeNoise(this, "notify_beep", 0.7f);
						if (m_supercruise)
							m_supercruise->ShowStatusMessage("EMERGENCY JUMP ABORTED: NO STAR IN RETICLE", 4.5f);
					} else if (const Body *blocker = GetHyperspaceTargetObscuredBy(star.path)) {
						AbortHyperjump();
						Sound::BodyMakeNoise(this, "notify_beep", 0.7f);
						if (m_supercruise)
							m_supercruise->ShowStatusMessage("EMERGENCY JUMP ABORTED: OBSCURED BY " + blocker->GetLabel(), 4.5f);
					} else {
						const bool committed = LuaObject<Ship>::CallMethod<bool>(this, "CommitEmergencyHyperjump", &star.path);
						if (!committed) {
							AbortHyperjump();
							Sound::BodyMakeNoise(this, "notify_beep", 0.7f);
						} else {
							m_hyperspace.dest = star.path;
							m_hyperspace.countdown = 0;
							m_hyperspace.waitingForAlign = false;
							m_hyperspace.jumpSurgeTimer = 0.0f;
							m_hyperspace.jumpSurgeDuration = HYPERJUMP_SURGE_DURATION;
							SetAngVelocity(vector3d::Zero);
							SetFlightState(JUMPING);
							OnStartHyperspaceJumpSurge();
						}
					}
				}
			} else if (const Body *blocker = GetHyperspaceTargetObscuredBy(m_hyperspace.dest)) {
				AbortHyperjump();
				Sound::BodyMakeNoise(this, "notify_beep", 0.7f);
				if (m_supercruise)
					m_supercruise->ShowStatusMessage("HYPERJUMP ABORTED: TARGET OBSCURED BY " + blocker->GetLabel(), 4.5f);
			} else {
				m_hyperspace.countdown = std::max(0.0f, m_hyperspace.countdown - timeStep);
				if (m_hyperspace.countdown <= 0.0f) {
					if (!IsHyperspaceTargetAligned(m_hyperspace.dest)) {
						// Hold FSD at full charge until the ship aligns with the target system vector
						m_hyperspace.countdown = 0.001f;
						m_hyperspace.waitingForAlign = true;
					} else {
						m_hyperspace.countdown = 0;
						m_hyperspace.waitingForAlign = false;
						m_hyperspace.jumpSurgeTimer = 0.0f;
						m_hyperspace.jumpSurgeDuration = HYPERJUMP_SURGE_DURATION;
						SetAngVelocity(vector3d::Zero);
						SetFlightState(JUMPING);
						OnStartHyperspaceJumpSurge();
					}
				}
			}
		} else {
			m_hyperspace.countdown = m_hyperspace.countdown - timeStep;
			if (!abort && m_hyperspace.countdown <= 0.0f && (is_equal_exact(m_wheelState, 0.0f))) {
				m_hyperspace.countdown = 0;
				m_hyperspace.now = true;
				SetFlightState(JUMPING);

				// We have to fire it here, because the event isn't actually fired until
				// after the whole physics update, which means the flight state on next
				// step would be HYPERSPACE, thus breaking quite a few things.
				OnBeforeEnterHyperspace();
			}
		}
	}
}

void Ship::SpawnThrusterExhaustParticles(float timeStep)
{
	if (IsDead()) return;
	if (m_flightState != FLYING) return;

	Frame *frame = Frame::GetFrame(GetFrame());
	Body *astro = frame->GetBody();
	if (!astro || !astro->IsType(ObjectType::PLANET)) return;

	Planet *p = static_cast<Planet *>(astro);
	const double dist = GetPosition().Length();
	double pressureAtDist, density;
	p->GetAtmosphericState(dist, &pressureAtDist, &density);
	(void)pressureAtDist;

	const SystemBody *sbody = p->GetSystemBody();
	// Terrestrial worlds / asteroids / moons with terrain (exclude gas giants and non-planet types).
	const bool landableNaturalWorld = sbody && (sbody->GetSuperType() == SystemBodyType::SUPERTYPE_ROCKY_PLANET);
	const double altitudeM = sbody ? (dist - sbody->GetRadius()) : 0.0;
	const double plumeAltitudeCapM = sbody ? std::max(sbody->GetAtmRadius(), 1000.0) : 0.0;
	double groundRadiusAtShip = landableNaturalWorld ? p->GetTerrainHeight(GetPosition().NormalizedSafe()) : 0.0;
	Color dustTint = landableNaturalWorld ? sbody->CalcSurfaceDustColor() : Color(128, 128, 128, 255);
	(void)TryGetLandingPadDustOverride(this, &groundRadiusAtShip, &dustTint);

	// Slight per-spawn dust colour variation so dust clouds are less uniform.
	const float shade = float(Pi::rng.Double(0.95, 1.05));
	dustTint.r = Uint8(Clamp(int(dustTint.r * shade), 0, 255));
	dustTint.g = Uint8(Clamp(int(dustTint.g * shade), 0, 255));
	dustTint.b = Uint8(Clamp(int(dustTint.b * shade), 0, 255));

	// Exhaust plumes shown if the ship is within the atmosphere height, or within 1 km of the surface for ground-hugging / surface dust.
	const bool lowAltitudePlumes = landableNaturalWorld && ((altitudeM <= plumeAltitudeCapM) || (dist <= groundRadiusAtShip + 1000.0));

	// Atmospheric exhaust plume - spawn only for ships close enough to the player.
	constexpr double EXHAUST_MAX_PLAYER_DISTANCE_SQR = SfxParams::EXHAUST_MAX_PLAYER_DISTANCE * SfxParams::EXHAUST_MAX_PLAYER_DISTANCE;
	const bool spawnExhaustForShip = !Pi::player || this == Pi::player || (GetPositionRelTo(Pi::player).LengthSqr() <= EXHAUST_MAX_PLAYER_DISTANCE_SQR);

	if (!spawnExhaustForShip || !lowAltitudePlumes) {
		// We're not adding any exhaust this tick. Clear the thruster exhaust channels so there is no stale state.
		m_exhaustSpawner.ClearChannelState();
		return;
	}

	WeatherState weather;
	vector3f windVel(0.f);
	if (GetCurrentWeatherState(weather)) {
		vector3d wv = weather.windVec;
		const double wSpeed = wv.Length();
		if (wSpeed > 60.0)
			wv = wv * (60.0 / wSpeed);
		windVel = vector3f(wv);
	}

	ExhaustEnvironment env;
	env.density = density;
	env.opacityAtmosphereFactor = float(Clamp(density / 1.225, 0.0, 1.0)) * 0.65f;
	env.windVel = windVel;
	env.groundRadius = groundRadiusAtShip;
	env.dustTint = dustTint;

	m_exhaustSpawner.Spawn(this, m_propulsion, timeStep, env, SfxParams::EXHAUST_PARTICLES_PER_SHIP_PER_SEC);
}

void Ship::NotifyRemoved(const Body *const removedBody)
{
	if (m_supercruise) m_supercruise->OnDeleted(removedBody);
	if (m_curAICmd) m_curAICmd->OnDeleted(removedBody);
	if (m_sensors) m_sensors->OnDeleted(removedBody);
	m_relationsMap.erase(const_cast<Body *>(removedBody));
}

void Ship::OnDocked(SpaceStation *s, int port)
{
	if (m_supercruise)
		m_supercruise->ClearSupercruiseLock();
	LuaEvent::Queue("onShipDocked", this, s, port);
}

void Ship::OnUndocked(SpaceStation *s, int port)
{
	LuaEvent::Queue("onShipUndocked", this, s, port);
}

void Ship::OnLanded(Body *b)
{
	LuaEvent::Queue("onShipLanded", this, b);
}

void Ship::OnTakeoff(Body *b)
{
	LuaEvent::Queue("onShipTakeOff", this, b);
}

bool Ship::IsOnSurface() const
{
	if (IsLanded())
		return true;
	if (IsDocked()) {
		const SpaceStation *station = GetDockedWith();
		return station && station->IsGroundStation();
	}
	return false;
}

bool Ship::Undock()
{
	return (m_dockedWith && m_dockedWith->LaunchShip(this, m_dockedWithPort));
}

bool Ship::TakeoverUndocking()
{
	if (m_flightState != UNDOCKING) return false;

	SpaceStation *st = m_dockedWith;
	if (!st) {
		Frame *f = Frame::GetFrame(GetFrame());
		if (f && f->GetBody() && f->GetBody()->IsType(ObjectType::SPACESTATION)) {
			st = static_cast<SpaceStation *>(f->GetBody());
		}
	}

	if (st) {
		st->TakeoverUndock(this);
		return true;
	}

	SetFlightState(FLYING);
	m_launchLockTimeout = 0.0f;
	return true;
}

void Ship::SetDockedWith(SpaceStation *s, int port)
{
	if (s) {
		if (m_dockedWith && m_dockedWith != s) {
			m_dockedWith->ReleaseShipFromBays(this);
		}
		if (Pi::game && Pi::game->GetSpace()) {
			for (Body *stBody : Pi::game->GetSpace()->GetStations()) {
				if (!stBody || stBody == s || !stBody->IsType(ObjectType::SPACESTATION)) continue;
				SpaceStation *otherSt = static_cast<SpaceStation *>(stBody);
				if (otherSt->GetMyDockingPort(this) >= 0) {
					otherSt->ReleaseShipFromBays(this);
				}
			}
		}
		if (GetFrame() != s->GetFrame()) {
			SetFrame(s->GetFrame());
		}
		m_dockedWith = s;
		m_dockedWithPort = port;
		m_wheelTransition = 0;
		m_wheelState = 1.0f;
		m_forceWheelUpdate = true;
		if (m_landingGearAnimation) {
			m_landingGearAnimation->SetProgress(1.0f);
			m_landingGearAnimation->Interpolate();
		}
		// hand position/state responsibility over to station
		m_dockedWith->SetDocked(this, port);
		onDock.emit();
	} else {
		Undock();
	}
}

void Ship::SetGunState(int idx, int state)
{
	if (m_flightState != FLYING)
		return;

	m_gunManager->SetGroupFiring(idx, state);
}

bool Ship::SetWheelState(bool down)
{
	if (m_flightState != FLYING) return false;
	if (is_equal_exact(m_wheelState, down ? 1.0f : 0.0f)) return false;
	int newWheelTransition = (down ? 1 : -1);
	if (newWheelTransition == m_wheelTransition) return false;
	m_wheelTransition = newWheelTransition;
	m_landingLightsEnabled = down;
	if (m_landingGearAnimation)
		GetModel()->SetAnimationActive(GetModel()->FindAnimationIndex(m_landingGearAnimation), true);
	return true;
}

float Ship::CalcLightBeamScatter() const
{
	float scatter = 0.26f;
	WeatherState weather;
	if (GetCurrentWeatherState(weather) && weather.hasAtmosphere && weather.densityKgM3 > 0.002) {
		const float densFactor = float(Clamp(weather.densityKgM3 / 1.225, 0.0, 1.5));
		const float weatherBoost = float(Clamp(weather.precipIntensity * 0.45 + weather.stormIntensity * 0.25 + weather.cloudCover * 0.12, 0.0, 0.55));
		scatter = Clamp(0.30f + 0.18f * densFactor + weatherBoost, 0.26f, 0.85f);
	}
	return scatter;
}

void Ship::CollectSpotLights(const matrix4x4d &shipToCam, std::vector<Graphics::SpotLight> &outLights) const
{
	if (!m_shipLights || IsDead() || m_flightState == HYPERSPACE)
		return;
	m_shipLights->CollectSpotLights(shipToCam, m_forwardLightsEnabled, m_landingLightsEnabled, outLights);
}

void Ship::RenderCockpitLights(Graphics::Renderer *r, const matrix4x4d &shipToCam)
{
	if (!m_shipLights || IsDead() || m_flightState == HYPERSPACE)
		return;
	m_shipLights->RenderCockpitBeams(r, shipToCam, m_forwardLightsEnabled, m_landingLightsEnabled, CalcLightBeamScatter());
}

void Ship::Render(Graphics::Renderer *renderer, const Camera *camera, const vector3d &viewCoords, const matrix4x4d &viewTransform)
{
	if (IsDead()) return;

	m_propulsion->Render(renderer, camera, viewCoords, viewTransform);

	// transpose the interpolated orient to convert velocity into shipspace, then into view space
	// FIXME: this produces a vector oriented to the top of the ship when velocity is forward.
	vector3f heatingNormal = matrix3x3f(viewTransform.GetOrient()).Inverse().Transpose() * vector3f(GetVelocity().Normalized());
	float heatingAmount = Clamp(GetHullTemperature(), 0.0, 1.0);

	for (Uint32 m = 0; m < GetModel()->GetNumMaterials(); m++) {
		GetModel()->GetMaterialByIndex(m)->SetPushConstant(s_heatingNormalParam, heatingNormal, heatingAmount);
	}

	// This has to be done per-model with a shield and just before it's rendered
	const bool shieldsVisible = m_shieldCooldown > 0.01f && m_stats.shield_mass_left > (m_stats.shield_mass / 100.0f);
	m_shields->SetEnabled(shieldsVisible);
	m_shields->Update(m_shieldCooldown, 0.01f * GetPercentShields());

	//strncpy(params.pText[0], GetLabel().c_str(), sizeof(params.pText));
	RenderModel(renderer, camera, viewCoords, viewTransform);
	m_navLights->Render(renderer);
	if (m_shipLights && m_flightState != HYPERSPACE) {
		const matrix4x4d shipToCam = viewTransform * GetInterpMatrix();
		m_shipLights->RenderExterior(renderer, shipToCam, m_beaconsEnabled, m_forwardLightsEnabled, m_landingLightsEnabled, CalcLightBeamScatter());
	}

	if (m_shieldModel && shieldsVisible)
		m_shieldModel->Render(matrix4x4f(viewTransform * GetInterpMatrix()));

	// Atmospheric reentry / high-speed glow (shield ellipsoid, alpha-blended; two-pass sort)
	vector3d vel = GetVelocity();
	if (m_reentryGlowModel && (m_flightState == FLYING) && (vel.LengthSqr() > 1.0)) {
		const float glow = CalcReentryGlowIntensity();
		const Uint32 glowMask = (glow > 0.02f) ? SceneGraph::NODE_TRANSPARENT : 0u;
		for (SceneGraph::StaticGeometry *geom : m_reentryGlowGeoms)
			geom->SetNodeMask(glowMask);
		if (glow > 0.02f) {
			vector3f flight = matrix3x3f(viewTransform.GetOrient()).Inverse().Transpose() * vector3f(vel);
			flight = flight.Normalized();
			// Use Game::GetTime() as the streak seed to achieve a highly variable random streak distribution effect.
			// If the game is paused we don't draw streaks at all - pass in -1 to signify this.
			const double simT = Pi::game->GetTime();
			const float reentryPhaseT = Pi::game->IsPaused() ? -1.f : float(std::fmod(simT, 2048.0));
			for (ReentryGlowMatPair &mats : m_reentryGlowMaterials) {
				mats.backShellPass->SetPushConstant(s_reentryFlightParam, flight, glow);
				mats.backShellPass->SetPushConstant(s_reentryTimeParam, reentryPhaseT);
				mats.frontShellPass->SetPushConstant(s_reentryFlightParam, flight, glow);
				mats.frontShellPass->SetPushConstant(s_reentryTimeParam, reentryPhaseT);
			}
			m_reentryGlowModel->SetRenderTime(simT);
			const matrix4x4f glowMtx(matrix4x4f(viewTransform * GetInterpMatrix()));
			// Convex translucent shell: draw back faces first, then front
			BindReentryGlowMaterials(true);
			m_reentryGlowModel->Render(glowMtx);
			BindReentryGlowMaterials(false);
			m_reentryGlowModel->Render(glowMtx);
		}
	}

	renderer->GetStats().AddToStatCount(Graphics::Stats::STAT_SHIPS, 1);

	if (m_ecmRecharge > 0.0f) {
		constexpr uint32_t NUM_ECM_PARTICLES = 100;
		// ECM effect: a cloud of particles for a sparkly effect
		Graphics::VertexArray particles(Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL, NUM_ECM_PARTICLES);
		for (uint32_t i = 0; i < NUM_ECM_PARTICLES; i++) {
			const double r1 = Pi::rng.Double() - 0.5;
			const double r2 = Pi::rng.Double() - 0.5;
			const double r3 = Pi::rng.Double() - 0.5;
			vector3f pos(GetPhysRadius() * vector3d(r1, r2, r3).NormalizedSafe());
			particles.Add(pos, vector3f(0.f, 0.f, 50.f));
		}

		Color c(128, 128, 255, 255);
		float totalRechargeTime = GetECMRechargeTime();
		if (totalRechargeTime >= 0.0f) {
			c.a = (m_ecmRecharge / totalRechargeTime) * 255;
		}

		SfxManager::ecmParticle->diffuse = c;

		matrix4x4f t(viewTransform);
		t.SetTranslate(vector3f(viewCoords));

		renderer->SetTransform(t);
		renderer->DrawBuffer(&particles, SfxManager::ecmParticle.get());
	}
}

bool Ship::SpawnCargo(CargoBody *c_body)
{
	if (m_flightState != FLYING) {
		// cleanup the allocated CargoBody
		delete c_body;
		return false;
	}

	// don't actually spawn the cargo just yet, add it to a queue for spawning later
	m_cargoSpawnQueue.push_back(c_body);
	return true;
}

void Ship::ProcessSpawnQueue()
{
	// check we're due to spawn something
	const double latestTime = Pi::game->GetTime();
	if (m_latestSpawnTime > latestTime)
		m_latestSpawnTime = 0.0; // don't allow time to be in the future, reset it

	if (m_latestSpawnTime + 0.2 <= latestTime) {
		// time to spawn again
		m_latestSpawnTime = latestTime;
	} else {
		return; // not ready to spawn
	}

	// add one CargoBody to space at a time per timestep, this will happen over several steps
	// and spread out the bodies in physical space
	CargoBody *c_body = m_cargoSpawnQueue.front();
	m_cargoSpawnQueue.pop_front();
	if (!c_body)
		return; // sanity check

	const double r1 = (Pi::rng.Double() - 0.5);
	const double r2 = (Pi::rng.Double() - 0.5);
	const double r3 = (Pi::rng.Double() - 0.5);
	vector3d pos = GetOrient() * vector3d(0., GetAabb().min.y - 5., 0.);
	c_body->SetFrame(GetFrame());
	c_body->SetPosition(GetPosition() + pos);
	c_body->SetVelocity(GetVelocity() + GetOrient() * vector3d(r1, -10. + r2, r3));
	Pi::game->GetSpace()->AddBody(c_body);
}

void Ship::EnterHyperspace()
{
	assert(GetFlightState() != Ship::HYPERSPACE);
	m_hyperspace.jumpSurgeTimer = 0.0f;
	m_hyperspace.jumpSurgeDuration = 0.0f;

	// Is it still a good idea, with the onLeaveSystem moved elsewhere?
	Ship::HyperjumpStatus status = CheckHyperjumpCapability();
	if (status != HYPERJUMP_OK && status != HYPERJUMP_INITIATED) {
		if (m_flightState == JUMPING)
			SetFlightState(FLYING);
		return;
	}
	if (m_supercruise)
		m_supercruise->OnEnterHyperspace();
	AIClearInstructions();
	SetFlightState(Ship::HYPERSPACE);

	// virtual call, do class-specific things
	OnEnterHyperspace();
}

void Ship::OnBeforeEnterHyperspace()
{
	LuaEvent::Queue("onShipLeaveSystem", this);
}

void Ship::OnEnterHyperspace()
{
	Sound::BodyMakeNoise(this, m_hyperspace.sounds.jump_sound.c_str(), 1.f);
	m_hyperspaceCloud = new HyperspaceCloud(this, Pi::game->GetTime() + m_hyperspace.duration, false);
	m_hyperspaceCloud->SetFrame(GetFrame());
	m_hyperspaceCloud->SetPosition(GetPosition());

	Space *space = Pi::game->GetSpace();

	space->RemoveBody(this);
	space->AddBody(m_hyperspaceCloud);
}

void Ship::EnterSystem()
{
	PROFILE_SCOPED()
	assert(GetFlightState() == Ship::HYPERSPACE);

	// virtual call, do class-specific things
	OnEnterSystem();

	SetFlightState(Ship::FLYING);

	LuaEvent::Queue("onShipEnterSystem", this);
}

void Ship::OnEnterSystem()
{
	m_hyperspaceCloud = 0;
	m_hyperspace.isEmergency = false;
}

void Ship::BindReentryGlowMaterials(bool backShellPass)
{
	for (SceneGraph::StaticGeometry *geom : m_reentryGlowGeoms) {
		for (Uint32 i = 0; i < geom->GetNumMeshes(); ++i) {
			SceneGraph::StaticGeometry::Mesh &mesh = geom->GetMeshAt(i);
			const uint64_t h = mesh.meshObject->GetFormat().Hash();
			for (ReentryGlowMatPair &mats : m_reentryGlowMaterials) {
				if (mats.formatHash != h)
					continue;
				mesh.material = backShellPass ? mats.backShellPass : mats.frontShellPass;
				break;
			}
		}
	}
}

Ship::ReentryGlowMatPair *Ship::FindOrCreateReentryGlowMats(Graphics::Renderer *r, const Graphics::VertexFormatDesc &vfmt)
{
	// We draw the shield re-entry glow in two passes - first all the back faces, then the front ones. If we didn't do this
	// then the faces would be drawn in mesh order and from some angles the rear of the shield bubble would be drawn over
	// the top of the front and look wrong.

	if (!s_reentryGlowTemplate.Valid()) {
		Graphics::MaterialDescriptor desc;
		desc.textures = 0;
		desc.lighting = false;
		Graphics::RenderStateDesc rsd;
		rsd.blendMode = Graphics::BLEND_ALPHA;
		rsd.depthWrite = false;
		rsd.depthTest = true;
		rsd.cullMode = Graphics::CULL_BACK;
		const auto vtxFormat = Graphics::VertexFormatDesc::FromAttribSet(
			Graphics::ATTRIB_POSITION | Graphics::ATTRIB_NORMAL | Graphics::ATTRIB_UV0 | Graphics::ATTRIB_TANGENT);
		s_reentryGlowTemplate.Reset(r->CreateMaterial("reentry_glow", desc, rsd, vtxFormat));
	}

	const uint64_t h = vfmt.Hash();
	for (ReentryGlowMatPair &mats : m_reentryGlowMaterials) {
		if (mats.formatHash == h)
			return &mats;
	}
	Graphics::Material *tpl = s_reentryGlowTemplate.Get();
	const Graphics::RenderStateDesc rsdBase = r->GetMaterialRenderState(tpl);

	Graphics::RenderStateDesc rsdBack = rsdBase;
	rsdBack.cullMode = Graphics::CULL_FRONT;
	RefCountedPtr<Graphics::Material> backMat(r->CloneMaterial(tpl, tpl->GetDescriptor(), rsdBack, vfmt));

	Graphics::RenderStateDesc rsdFront = rsdBase;
	rsdFront.cullMode = Graphics::CULL_BACK;
	RefCountedPtr<Graphics::Material> frontMat(r->CloneMaterial(tpl, tpl->GetDescriptor(), rsdFront, vfmt));

	ReentryGlowMatPair pair;
	pair.formatHash = h;
	pair.backShellPass = backMat;
	pair.frontShellPass = frontMat;
	m_reentryGlowMaterials.push_back(std::move(pair));
	return &m_reentryGlowMaterials.back();
}

float Ship::CalcReentryGlowIntensity() const
{
	if (m_flightState != FLYING)
		return 0.0f;
	double pressure, density;
	GetCurrentAtmosphericState(pressure, density);
	if (density <= 0.01)
		return 0.0f;

	// Thinner atmosphere translates to a higher required speed before re-entry glow is seen
	const double vel = GetVelocity().Length();
	const double vel_adj = vel * std::pow(density, 0.5);

	if (vel_adj < SfxParams::REENTRY_GLOW_MIN_SPEED) return 0.0f;
	if (vel_adj > SfxParams::REENTRY_GLOW_MAX_SPEED) return 1.0f;
	return (vel_adj - SfxParams::REENTRY_GLOW_MIN_SPEED) / (SfxParams::REENTRY_GLOW_MAX_SPEED - SfxParams::REENTRY_GLOW_MIN_SPEED);
}

void Ship::SetupShields()
{
	SceneGraph::Model *sm = Pi::FindModel(m_type->shieldName, false);

	if (sm) {
		m_shieldModel.reset(sm->MakeInstance());
		m_shields->ApplyModel(m_shieldModel.get());
		m_reentryGlowModel.reset(sm->MakeInstance());
		m_reentryGlowMaterials.clear();
		m_reentryGlowGeoms.clear();
		ReentryGlowSetupVisitor visitor(this, m_reentryGlowModel->GetRenderer());
		m_reentryGlowModel->GetRoot()->Accept(visitor);
	} else {
		m_shieldModel.reset();
		m_shields->ClearModel();
		m_reentryGlowModel.reset();
		m_reentryGlowMaterials.clear();
		m_reentryGlowGeoms.clear();
	}
}

void Ship::SetShipId(const ShipType::Id &shipId)
{
	m_type = &ShipType::types[shipId];

	Properties().Set("shipId", shipId);
}

void Ship::SetShipType(const ShipType::Id &shipId)
{
	SetShipId(shipId);
	SetModel(m_type->modelName.c_str());
	SetupShields();

	// Recreate our GunManager for the new ship type
	// Its init method will be called later
	RemoveComponent<GunManager>();
	m_gunManager = AddComponent<GunManager>();

	m_skin.SetDecal(m_type->manufacturer);
	m_skin.Apply(GetModel());
	Init();
	onFlavourChanged.emit();
	if (IsType(ObjectType::PLAYER))
		Pi::game->GetWorldView()->shipView->GetCameraController()->Reset();

	if (m_dockedWith) {
		m_wheelTransition = 0;
		m_wheelState = 1.0f;
		m_forceWheelUpdate = true;
		if (m_landingGearAnimation) {
			m_landingGearAnimation->SetProgress(1.0f);
			m_landingGearAnimation->Interpolate();
		}
		m_dockedWith->SetDocked(this, m_dockedWithPort);
		UpdateInterpTransform(1.0);
		if (GetFrame()) {
			Frame::GetFrame(GetFrame())->GetCollisionSpace()->RebuildObjectTrees();
		}
	}

	LuaObject<Ship>::CallMethod(this, "OnShipTypeChanged");

	LuaEvent::Queue("onShipTypeChanged", this);
}

void Ship::SetLabel(const std::string &label)
{
	DynamicBody::SetLabel(label);
	m_skin.SetLabel(label);
	m_skin.Apply(GetModel());
}

void Ship::SetShipName(const std::string &shipName)
{
	m_shipName = shipName;
	Properties().Set("shipName", shipName);
}

void Ship::SetSkin(const SceneGraph::ModelSkin &skin)
{
	m_skin = skin;
	m_skin.Apply(GetModel());
}

void Ship::SetPattern(const unsigned int num)
{
	GetModel()->SetPattern(num);
}

Uint8 Ship::GetRelations(Body *other) const
{
	auto it = m_relationsMap.find(other);
	if (it != m_relationsMap.end())
		return it->second;

	return 50;
}

void Ship::SetRelations(Body *other, Uint8 percent)
{
	m_relationsMap[other] = percent;
	if (m_sensors.get()) m_sensors->UpdateIFF(other);
}
