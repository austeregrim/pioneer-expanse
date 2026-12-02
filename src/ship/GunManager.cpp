// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "GunManager.h"

#include "Beam.h"
#include "DynamicBody.h"
#include "Game.h"
#include "JsonUtils.h"
#include "ModelBody.h"
#include "Pi.h"
#include "Projectile.h"
#include "Ship.h"
#include "Space.h"
#include "lua/LuaBodyComponent.h"
#include "matrix4x4.h"
#include "scenegraph/Tag.h"

REGISTER_COMPONENT_TYPE(GunManager) {
	BodyComponentDB::RegisterComponent<GunManager>("GunManager");
	BodyComponentDB::RegisterSerializer<GunManager>();
	BodyComponentDB::RegisterLuaInterface<GunManager>();
}

// =============================================================================

// Forward-declared serialization code
void from_json(const Json &obj, GunManager::WeaponData &data);
void to_json(Json &out, const GunManager::WeaponData &data);
void from_json(const Json &obj, GunManager::WeaponState &weapon);
void to_json(Json &out, const GunManager::WeaponState &weapon);
void from_json(const Json &obj, GunManager::WeaponMount &mount);
void to_json(Json &out, const GunManager::WeaponMount &mount);
void from_json(const Json &obj, GunManager::GroupState &group);
void to_json(Json &out, const GunManager::GroupState &group);

// =============================================================================

void GunManager::Init(ModelBody *b)
{
	m_parent = b;

	// Ensure we always have a default group for weapons
	if (m_groups.empty()) {
		m_groups.push_back({});
	}
}

void GunManager::SaveToJson(Json &out, Space *space)
{
	out["isAnyFiring"] = m_isAnyFiring;
	out["coolingBoost"] = m_coolingBoost;
	out["turretMode"] = int(m_turretMode);

	Json &mounts = (out["mounts"] = Json::object());
	for (auto &pair : m_mounts) {
		mounts.emplace(pair.first, pair.second);
	}

	Json &weapons = (out["weapons"] = Json::array());
	for (auto &weapon : m_weapons) {
		weapons.push_back(weapon);
	}

	Json &groups = (out["groups"] = Json::array());
	for (auto &group : m_groups) {
		groups.push_back(group);

		if (group.target) {
			groups.back()["target"] = space->GetIndexForBody(group.target);
		}
	}
}

void GunManager::LoadFromJson(const Json &jsonObj, Space *space)
{
	m_isAnyFiring = jsonObj.value<bool>("isAnyFiring", false);
	m_coolingBoost = jsonObj.value<float>("coolingBoost", 1.0);
	m_turretMode = TurretMode(Clamp(jsonObj.value<int>("turretMode", int(TURRET_TARGET_ONLY)), 0, int(TURRET_HOLD_FIRE)));

	const Json &mounts = jsonObj["mounts"];
	for (const auto &[key, value] : mounts.items()) {
		WeaponMount mount = value.get<WeaponMount>();

		// Find the tag for this weapon mount
		mount.tag = m_parent->GetModel()->FindTagByName(value["tag"].get<std::string_view>());

		m_mounts.try_emplace(std::string_view(key), std::move(mount));
	}

	const Json &weapons = jsonObj["weapons"];
	for (const auto &weapon : weapons) {
		m_weapons.push_back(weapon.get<WeaponState>());

		// Fixup the mount pointer
		StringName mount = weapon["mount"].get<std::string_view>();
		m_weapons.back().mount = &m_mounts[mount];
	}

	m_groups.clear();

	const Json &groups = jsonObj["groups"];
	for (const auto &group : groups) {
		m_groups.push_back(group.get<GroupState>());
	}
}

void GunManager::PostLoadFixup(Space *space)
{
	for (size_t groupIdx = 0; groupIdx < m_groups.size(); groupIdx++) {
		GroupState &gs = m_groups[groupIdx];

		if (gs.target_idx == 0)
			continue;

		Body *target = space->GetBodyByIndex(gs.target_idx);

		if (!target) {
			Log::Warning("Could not find target body index {} for ship {} (weapon group {})",
				gs.target_idx, m_parent->GetLabel(), groupIdx);
			continue;
		}

		SetGroupTarget(groupIdx, target);
	}
}

bool GunManager::AddWeaponMount(const StringName &id, const StringName &tagName, vector2f gimbalLimit)
{
	WeaponMount mount = {};

	mount.id = id;
	mount.tag = m_parent->GetModel()->FindTagByName(tagName);
	mount.gimbalLimitTan = vector2f(
		tan(DEG2RAD(gimbalLimit.x)),
		tan(DEG2RAD(gimbalLimit.y))
	);

	m_mounts.insert_or_assign(id, mount);
	return true;
}

bool GunManager::RemoveWeaponMount(const StringName &id)
{
	auto iter = m_mounts.find(id);
	if (iter == m_mounts.end())
		return false;

	if (IsWeaponMounted(id))
		return false;

	m_mounts.erase(iter);
	return true;
}

bool GunManager::MountWeapon(const StringName &hardpoint, const WeaponData &gunData)
{
	auto iter = m_mounts.find(hardpoint);
	if (iter == m_mounts.end())
		return false;

	if (IsWeaponMounted(hardpoint))
		return false;

	WeaponState ws = {};

	ws.mount = &iter->second;
	ws.data = gunData;

	// TODO: render weapon models on hardpoint
	// if (!gunData.modelPath.empty()) {
	// 	ws.model = Pi::FindModel(gunData.modelPath);
	// }

	// assign the new weapon to group zero
	// TODO: make a new group for this weapon?
	m_groups.front().weapons[m_weapons.size()] = true;
	m_weapons.push_back(ws);

	return true;
}

void GunManager::UnmountWeapon(const StringName &hardpoint)
{
	auto iter = std::find_if(m_weapons.begin(), m_weapons.end(), [&](const WeaponState &ws) {
		return ws.mount->id == hardpoint;
	});

	if (iter != m_weapons.end()) {
		uint32_t index = std::distance(m_weapons.begin(), iter);

		// Update all group weapon assignments
		for (auto &group : m_groups) {
			RemoveGroupIndex(group.weapons, index);
		}

		// TODO: any additional cleanup needed for other systems that hook into GunManager, e.g. heat, targeting, etc.
		m_weapons.erase(iter);
	}
}

bool GunManager::IsWeaponMounted(const StringName &hardpoint) const
{
	return std::find_if(m_weapons.begin(), m_weapons.end(), [&](const WeaponState &ws) {
		return ws.mount->id == hardpoint;
	}) != m_weapons.end();
}

void GunManager::RemoveGroupIndex(WeaponIndexSet &group, uint32_t index)
{
	// Mask containing all of the indices below index
	WeaponIndexSet keep = WeaponIndexSet().set() >> (NUM_WEAPON_INDICES - index);
	// Mask containing all of the indices above index
	WeaponIndexSet mask = WeaponIndexSet().set() << (index + 1);

	// Decrement all contained indices in the set above the removed index down by one
	group = (group & keep) | ((group & mask) >> 1);
}

uint32_t GunManager::GetWeaponIndexForHardpoint(const StringName &hardpoint) const
{
	auto iter = std::find_if(m_weapons.begin(), m_weapons.end(), [&](const WeaponState &ws) {
		return ws.mount->id == hardpoint;
	});

	if (iter == m_weapons.end()) {
		return UINT32_MAX;
	}

	return std::distance(m_weapons.begin(), iter);
}

bool GunManager::GetMountLocalPosition(const StringName &hardpoint, vector3d &outPos) const
{
	auto iter = m_mounts.find(hardpoint);
	if (iter == m_mounts.end() || !iter->second.tag)
		return false;

	outPos = vector3d(iter->second.tag->GetGlobalTransform().GetTranslate());
	return true;
}

void GunManager::SetWeaponHealth(const StringName &hardpoint, float health)
{
	const float clamped = Clamp(health, 0.0f, 1.0f);
	for (WeaponState &ws : m_weapons) {
		if (ws.mount && ws.mount->id == hardpoint) {
			ws.health = clamped;
			ws.disabled = (clamped <= 0.001f);
		}
	}
}

void GunManager::SetWeaponDisabled(const StringName &hardpoint, bool disabled)
{
	for (WeaponState &ws : m_weapons) {
		if (ws.mount && ws.mount->id == hardpoint) {
			ws.disabled = disabled;
			if (!disabled && ws.health <= 0.001f)
				ws.health = 0.15f;
			else if (disabled)
				ws.health = 0.0f;
		}
	}
}

bool GunManager::IsWeaponDisabled(const StringName &hardpoint) const
{
	for (const WeaponState &ws : m_weapons) {
		if (ws.mount && ws.mount->id == hardpoint) {
			return ws.disabled;
		}
	}
	return false;
}

void GunManager::SetMountTurret(const StringName &hardpoint, bool isTurret, const vector3d &normal)
{
	auto iter = m_mounts.find(hardpoint);
	if (iter == m_mounts.end())
		return;
	iter->second.isTurretMount = isTurret;
	if (normal.LengthSqr() > 1e-6) {
		iter->second.mountNormal = vector3f(normal.Normalized());
	}
}

void GunManager::SetWeaponPowerOffline(const StringName &hardpoint, bool offline)
{
	for (WeaponState &ws : m_weapons) {
		if (ws.mount && ws.mount->id == hardpoint) {
			ws.powerOffline = offline;
		}
	}
}

bool GunManager::IsWeaponPowerOffline(const StringName &hardpoint) const
{
	for (const WeaponState &ws : m_weapons) {
		if (ws.mount && ws.mount->id == hardpoint) {
			return ws.powerOffline;
		}
	}
	return false;
}

void GunManager::SetTurretMode(uint32_t mode)
{
	m_turretMode = TurretMode(Clamp(int(mode), 0, int(TURRET_HOLD_FIRE)));
}

uint32_t GunManager::CycleTurretMode()
{
	m_turretMode = TurretMode((static_cast<uint32_t>(m_turretMode) + 1) % 4);
	return static_cast<uint32_t>(m_turretMode);
}

void GunManager::CoolAllWeapons(float fraction)
{
	const float mult = Clamp(1.0f - fraction, 0.0f, 1.0f);
	for (WeaponState &ws : m_weapons) {
		ws.temperature *= mult;
	}
}

void GunManager::SetupDefaultGroups()
{
	m_groups.clear();

	GroupState group = {};

	for (size_t i = 0; i < m_weapons.size(); i++) {
		group.weapons[i] = true;
	}

	m_groups.push_back(group);
}

void GunManager::SetAllGroupsFiring(bool firing)
{
	for (size_t idx = 0; idx < m_groups.size(); idx++) {
		SetGroupFiring(idx, firing);
	}

	m_isAnyFiring = firing;
}

void GunManager::AssignWeaponToGroup(uint32_t numWeapon, uint32_t group)
{
	if (numWeapon > m_weapons.size())
		return;

	if (group >= m_groups.size()) {
		m_groups.resize(group + 1);
	}

	WeaponState &ws = m_weapons[numWeapon];

	uint32_t oldGroup = ws.group;
	m_groups[oldGroup].weapons[numWeapon] = false;

	// Prune empty groups when the last weapon is removed
	if (m_groups[oldGroup].weapons.none()) {
		RemoveGroup(oldGroup);
	}

	ws.group = group;
	m_groups[group].weapons[numWeapon] = true;
}

void GunManager::RemoveGroup(uint32_t group)
{
	if (group == 0 || group >= m_groups.size())
		return;

	GroupState &gzero = m_groups[0];

	for (size_t idx = 0; idx < m_weapons.size(); idx++) {
		WeaponState &weapon = m_weapons[idx];

		// Reassign weapons from this group to group zero
		if (weapon.group == group) {
			weapon.group = 0;
			gzero.weapons[idx] = true;
		}

		// Reduce index of all groups above this
		if (weapon.group > group) {
			weapon.group--;
		}
	}

	// Finally, clear the group from the list
	m_groups.erase(m_groups.begin() + group);
}

const Body *GunManager::GetGroupTarget(uint32_t group)
{
	if (group >= m_groups.size())
		return nullptr;

	return m_groups[group].target;
}

void GunManager::SetGroupTarget(uint32_t group, const Body *target)
{
	if (group >= m_groups.size())
		return;

	GroupState &gs = m_groups[group];
	// No weapons at all, ignore
	if (!gs.weapons.any())
		return;

	const bool targetChanged = (gs.target != target);

	// Clear the prior callback, if any
	if (gs.target)
		gs.onTargetDestroyed.disconnect();

	gs.target = target;
	if (targetChanged || !target) {
		gs.hasTargetOffset = false;
		gs.targetLocalOffset = vector3d::Zero;
	}

	if (target) {
		gs.onTargetDestroyed = target->onDelete.connect([=]() {
			this->SetGroupTarget(group, nullptr);
		});
	}
}

void GunManager::SetGroupTargetOffset(uint32_t group, const vector3d &localOffset)
{
	if (group >= m_groups.size())
		return;

	m_groups[group].targetLocalOffset = localOffset;
	m_groups[group].hasTargetOffset = true;
}

void GunManager::ClearGroupTargetOffset(uint32_t group)
{
	if (group >= m_groups.size())
		return;

	m_groups[group].targetLocalOffset = vector3d::Zero;
	m_groups[group].hasTargetOffset = false;
}

void GunManager::SetTrackingTargetOffset(const vector3d &localOffset)
{
	for (size_t i = 0; i < m_groups.size(); ++i) {
		if (m_groups[i].target) {
			m_groups[i].targetLocalOffset = localOffset;
			m_groups[i].hasTargetOffset = true;
		}
	}
}

void GunManager::ClearTrackingTargetOffset()
{
	for (size_t i = 0; i < m_groups.size(); ++i) {
		m_groups[i].targetLocalOffset = vector3d::Zero;
		m_groups[i].hasTargetOffset = false;
	}
}

void GunManager::SetGroupFiring(uint32_t group, bool firing)
{
	if (group >= m_groups.size())
		return;

	GroupState &gs = m_groups[group];
	// No weapons at all, ignore
	if (!gs.weapons.any())
		return;

	gs.firing = firing;
	m_isAnyFiring |= firing;

	if (firing) {
		// Update the next-firing time for all weapons in this group so they actually fire
		// (Ensures you can't spam the fire command to shoot more rapidly than the weapon's rate of fire)
		for (size_t idx = 0; idx < m_weapons.size(); idx++) {
			if (gs.weapons[idx]) {
				m_weapons[idx].nextFireTime = std::max(m_weapons[idx].nextFireTime, Pi::game->GetTime());
			}
		}
	} else {
		m_stoppedNextFrame |= gs.weapons;
	}
}

void GunManager::SetGroupFireWithoutTargeting(uint32_t group, bool enabled)
{
	if (group >= m_groups.size())
		return;

	GroupState &gs = m_groups[group];
	gs.fireWithoutTargeting = enabled;
}

vector3d GunManager::GetGroupLeadPos(uint32_t group)
{
	if (group >= m_groups.size() || !m_groups[group].target || m_groups[group].weapons.none())
		return vector3d::Zero;

	GroupState &gs = m_groups[group];
	double inv_count = 1.0 / double(gs.weapons.count());
	vector3d lead_pos = vector3d::Zero;

	for (size_t idx = 0; idx < m_weapons.size(); idx++) {
		if (gs.weapons[idx]) {
			lead_pos += m_weapons[idx].currentLeadPos * inv_count;
		}
	}

	return lead_pos;
}

float GunManager::GetGroupTemperatureState(uint32_t group)
{
	if (group >= m_groups.size() || m_groups[group].weapons.none())
		return 0.f;

	GroupState &gs = m_groups[group];
	double inv_count = 1.0 / double(gs.weapons.count());
	float temperature = 0.f;

	for (size_t idx = 0; idx < m_weapons.size(); idx++) {
		if (gs.weapons[idx]) {
			temperature += inv_count * (m_weapons[idx].temperature / m_weapons[idx].data.overheatThreshold);
		}
	}

	return temperature;
}

void GunManager::StaticUpdate(float deltaTime)
{
	bool isAnyFiring = false;

	m_stoppedThisFrame = m_stoppedNextFrame;
	m_stoppedNextFrame.reset();
	m_firedThisFrame.reset();
	m_jitterPhase += deltaTime * 9.5f;

	const Ship *parentShip = m_parent && m_parent->IsType(ObjectType::SHIP) ? static_cast<const Ship *>(m_parent) : nullptr;
	const bool hardpointsReady = !parentShip || parentShip->AreHardpointsReady();
	const bool parentEcmJammed = parentShip && parentShip->IsEcmJammed();

	const Body *fireAtWillTarget = nullptr;
	bool scannedHostiles = false;

	for (size_t weaponIdx = 0; weaponIdx < m_weapons.size(); ++weaponIdx) {
		WeaponState &gun = m_weapons[weaponIdx];
		GroupState &gs = m_groups[gun.group];

		const Body *effectiveTarget = gs.target;
		const bool isTurret = (gun.data.mountMode == MOUNT_TURRETED);

		if (isTurret && m_turretMode == TURRET_FIRE_AT_WILL) {
			bool targetHostile = false;
			if (effectiveTarget && !effectiveTarget->IsDead() && effectiveTarget != m_parent) {
				if (parentShip && effectiveTarget->IsType(ObjectType::SHIP)) {
					const Ship *tShip = static_cast<const Ship *>(effectiveTarget);
					targetHostile = (parentShip->GetRelations(const_cast<Body *>(effectiveTarget)) == 0) || tShip->IsAIAttacking(parentShip);
				} else {
					targetHostile = true;
				}
			}
			if (!targetHostile) {
				if (!scannedHostiles && parentShip && Pi::game && Pi::game->GetSpace()) {
					scannedHostiles = true;
					double bestDistSq = 3500.0 * 3500.0;
					Space::BodyNearList nearby = Pi::game->GetSpace()->GetBodiesMaybeNear(m_parent, 3500.0);
					for (Body *b : nearby) {
						if (!b || b == m_parent || b->IsDead() || b->GetFrame() != m_parent->GetFrame())
							continue;
						if (!b->IsType(ObjectType::SHIP))
							continue;
						const Ship *other = static_cast<const Ship *>(b);
						if (other->GetFlightState() != Ship::FLYING)
							continue;
						const bool isHostile = (parentShip->GetRelations(b) == 0) || other->IsAIAttacking(parentShip);
						if (!isHostile)
							continue;
						const double d2 = (b->GetPosition() - m_parent->GetPosition()).LengthSqr();
						if (d2 < bestDistSq) {
							bestDistSq = d2;
							fireAtWillTarget = b;
						}
					}
				}
				effectiveTarget = fireAtWillTarget;
			}
		}

		// Compute weapon lead direction
		if (effectiveTarget) {
			const matrix3x3d &orient = m_parent->GetOrient();
			vector3d relPosition = effectiveTarget->GetPositionRelTo(m_parent);
			if (gs.hasTargetOffset && effectiveTarget == gs.target) {
				const matrix3x3d targOrient = effectiveTarget->GetOrientRelTo(m_parent->GetFrame());
				relPosition += targOrient * gs.targetLocalOffset;
			}
			const vector3d relVelocity = effectiveTarget->GetVelocityRelTo(m_parent->GetFrame()) - m_parent->GetVelocity();
			vector3d relAccel = vector3d::Zero;

			if (effectiveTarget->IsType(ObjectType::DYNAMICBODY)) {
				relAccel = static_cast<const DynamicBody *>(effectiveTarget)->GetLastForce() / effectiveTarget->GetMass();
			}

			// bring position, velocity and acceleration into ship-space
			CalcWeaponLead(gun, relPosition * orient, relVelocity * orient, relAccel * orient);

			const Ship *targetShip = effectiveTarget->IsType(ObjectType::SHIP) ? static_cast<const Ship *>(effectiveTarget) : nullptr;
			const bool targetDisrupted = parentEcmJammed || (targetShip && targetShip->IsChaffActive());
			EvaluateAimSolution(gun, GetMountTransform(gun), gun.currentLeadPos, targetDisrupted, m_jitterPhase, weaponIdx, m_turretMode);
		} else {
			gun.currentLead = vector3f(0, 0, 1);
			gun.currentLeadPos = vector3d::Zero;
			gun.withinGimbalLimit = false;
		}

		// Update gun cooling per tick
		gun.temperature = std::max(0.0f, gun.temperature - gun.data.coolingPerSecond * m_coolingBoost * deltaTime);
		double currentTime = Pi::game->GetTime();

		bool wantFire = gs.firing;
		if (isTurret) {
			if (m_turretMode == TURRET_HOLD_FIRE) {
				wantFire = false;
			} else if (m_turretMode == TURRET_TARGET_ONLY || m_turretMode == TURRET_FIRE_AT_WILL) {
				if (effectiveTarget && gun.withinGimbalLimit) {
					const double maxRange = (gun.data.projectileType == PROJECTILE_BEAM || gun.data.projectile.beam)
						? std::max(double(gun.data.projectile.length), 3500.0)
						: double(gun.data.projectile.speed) * double(gun.data.projectile.lifespan);
					const double distSq = gun.currentLeadPos.LengthSqr();
					if (distSq <= maxRange * maxRange)
						wantFire = true;
				}
			}
		}

		// determine if we should fire this update
		isAnyFiring |= wantFire;

		// determine if something prevents this gun from firing
		// Component integrity, power budget, hardpoints, temperature, gimbal checks
		bool canFire = hardpointsReady && !gun.disabled && !gun.powerOffline && gun.temperature < gun.data.overheatThreshold &&
			(gs.fireWithoutTargeting || (effectiveTarget && gun.withinGimbalLimit));

		if (isTurret && (m_turretMode == TURRET_TARGET_ONLY || m_turretMode == TURRET_FIRE_AT_WILL) && !gs.firing) {
			canFire = hardpointsReady && !gun.disabled && !gun.powerOffline && gun.temperature < gun.data.overheatThreshold &&
				(effectiveTarget && gun.withinGimbalLimit);
		}

		if (wantFire && canFire && currentTime >= gun.nextFireTime) {

			// Determine how much time we missed since the gun was supposed to fire
			double missedTime = currentTime - gun.nextFireTime;
			// time between shots, used to determine how many shots we need to 'catch up' on this timestep
			double deltaShot = 60.0 / gun.data.firingRPM;
			// only fire multiple shots per timestep if the accumulated error and the length of the timestep require it
			// given that timescale is set to 1 while in combat, this is likely not going to be required except for NPCs
			uint32_t numShots = 1 + floor((missedTime + deltaTime) / deltaShot);

			for (uint32_t i = 0; i < numShots; ++i) {
				Fire(gun);
			}

			// set the next fire time, making sure to preserve accumulated (fractional) shot time
			gun.nextFireTime += deltaShot * numShots;

			m_firedThisFrame[weaponIdx] = true;

		}

		// ensure next fire time is properly handled when the gun is meant to be firing
		// but unable to fire (e.g. during gun overheat)
		if (wantFire)
			gun.nextFireTime = std::max(gun.nextFireTime, currentTime);

	}

	m_isAnyFiring = isAnyFiring;
}

void GunManager::Fire(WeaponState &weapon)
{
	WeaponData *data = &weapon.data;

	// either fire the next barrel in sequence or fire all at the same time
	size_t firstBarrel = 0;
	size_t numBarrels = 1;
	if (data->staggerBarrels || data->numBarrels == 1) {
		firstBarrel = (weapon.lastBarrel + 1) % data->numBarrels;
		weapon.lastBarrel = firstBarrel;
	} else {
		numBarrels = data->numBarrels;
	}

	const matrix4x4f &xform = GetMountTransform(weapon);
	const vector3d wpn_pos = vector3d(xform.GetTranslate());
	const matrix3x3f wpn_orient = xform.GetOrient();

	const matrix3x3d &orient = m_parent->GetOrient();

	// mount-relative aiming direction
	const vector3d leadDir = vector3d(wpn_orient * weapon.currentLead).Normalized();

	const float heatPenalty = (!weapon.disabled && weapon.health < 0.75f) ? (1.0f + (0.75f - weapon.health) * 0.6f) : 1.0f;
	for (size_t idx = firstBarrel; idx < firstBarrel + numBarrels; idx++) {
		weapon.temperature += data->firingHeat * heatPenalty;
		// TODO: get individual barrel locations from gun model and cache them
		const vector3d dir = orient * leadDir;
		const vector3d pos = orient * wpn_pos + m_parent->GetPosition();

		// TODO: projectile system using new ProjectileDef data
		if (data->projectile.beam) {
			Beam::Add(m_parent, data->projectile, pos, m_parent->GetVelocity(), dir);
		} else {
			Projectile::Add(m_parent, data->projectile, pos, m_parent->GetVelocity(), data->projectile.speed * dir);
		}
	}
}

// Note that position and relative velocity are in the coordinate system of the host body
void GunManager::CalcWeaponLead(WeaponState &state, vector3d position, vector3d relativeVelocity, vector3d relativeAccel)
{
	// Compute the forward vector for the weapon mount
	// NOTE: weapons by convention use +Z as their "forward" vector,
	// as this is the most natural mapping to the content authoring pipeline for ships
	const matrix4x4f &xform = GetMountTransform(state);

	if (state.data.projectileType == PROJECTILE_BALLISTIC) {
		// Calculate firing solution and relative velocity along our z axis by
		// computing the position along the enemy ship's lead vector at which to aim
		const double projspeed = state.data.projectile.speed;
		// Account for the distance between the weapon mount and the center of the parent
		position -= vector3d(xform.GetTranslate());

		//Exact lead calculation. We start with:
		// |targpos * l + targvel| = projspeed
		//we solve for l which can be interpreted as 1/time for the projectile to reach the target
		//it gives:
		// |targpos|^2 * l^2 + targpos*targvel * 2l + |targvel|^2 - projspeed^2 = 0;
		// so it gives scalar quadratic equation with two possible solutions - we care only about the positive one - shooting forward
		// A basic math for solving, there is probably more elegant and efficient way to do this:
		double a = position.LengthSqr();
		double b = position.Dot(relativeVelocity) * 2;
		double c = relativeVelocity.LengthSqr() - projspeed * projspeed;
		double delta = b * b - 4 * a * c;

		vector3d leadPos = position;

		if (delta >= 0) {
			//l = (-b + sqrt(delta)) / 2a; t=1/l; a>0
			double t = 2 * a / (-b + sqrt(delta));

			if (t < 0 || t > state.data.projectile.lifespan) {
				//no positive solution or target too far
			} else {
				//This is an exact solution as opposed to 2 step approximation used before.
				//It does not improve the accuracy as expected though.
				//If the target is accelerating and is far enough then this aim assist will
				//actually make sure that it is mpossible to hit..
				leadPos = position + relativeVelocity * t;

				//lets try to adjust for acceleration of the target ship
				//s=a*t^2/2 -> hitting steadily accelerating ships works at much greater distance
				leadPos += relativeAccel * t * t * 0.5;
			}
		} else {
			//no solution
		}

		state.currentLeadPos = leadPos;
	} else if (state.data.projectileType == PROJECTILE_BEAM) {
		// Beam weapons should just aim at the target
		state.currentLeadPos = position;
	}
}

void GunManager::EvaluateAimSolution(
	WeaponState &state,
	const matrix4x4f &xform,
	const vector3d &shipLeadPos,
	bool targetDisrupted,
	float jitterPhase,
	size_t weaponIndex,
	TurretMode turretMode)
{
	const vector3f forward = vector3f(0, 0, 1);
	if (!state.mount || shipLeadPos.LengthSqr() <= 1e-12) {
		state.withinGimbalLimit = false;
		state.currentLead = forward;
		return;
	}

	const vector3f shipDir = vector3f(shipLeadPos.Normalized());
	const vector3f targetDir = shipDir * xform.GetOrient();

	if (state.data.mountMode == MOUNT_FIXED ||
		(state.data.mountMode == MOUNT_TURRETED && turretMode == TURRET_FORWARD_ONLY)) {
		// Fixed weapons always fire straight ahead along the mount axis and are immune to chaff/ECM
		state.withinGimbalLimit = (targetDir.z > 0.996f); // within ~5 deg of boresight
		state.currentLead = forward;
		return;
	}

	if (state.data.mountMode == MOUNT_TURRETED) {
		if (turretMode == TURRET_HOLD_FIRE) {
			state.withinGimbalLimit = false;
			state.currentLead = forward;
			return;
		}
		// Hemisphere occlusion: dedicated turret mounts check ship-space outward normal;
		// standard forward hardpoints fitted with a turret check forward hemisphere (+Z in mount space)
		bool inHemisphere = false;
		if (state.mount->isTurretMount) {
			inHemisphere = (shipDir.Dot(state.mount->mountNormal) >= -0.08f);
		} else {
			inHemisphere = (targetDir.z >= -0.08f);
		}
		state.withinGimbalLimit = inHemisphere;
		if (!inHemisphere) {
			state.currentLead = forward;
			return;
		}

		vector3f aimDir = targetDir;
		if (targetDisrupted) {
			const float phase = jitterPhase + float(weaponIndex) * 1.73f;
			const float maxJitterRad = DEG2RAD(10.0f);
			const float yawOff = std::sin(phase) * maxJitterRad;
			const float pitchOff = std::cos(phase * 1.37f) * maxJitterRad;
			aimDir = (matrix3x3f::RotateY(yawOff) * matrix3x3f::RotateX(pitchOff) * aimDir).Normalized();
		}
		state.currentLead = aimDir;
		return;
	}

	// MOUNT_GIMBALLED: ±22 deg default cone (or larger if hull mount specifies wider)
	const float coneDeg = state.data.gimbalConeDeg > 0.0f ? state.data.gimbalConeDeg : 22.0f;
	const float coneTan = std::tan(DEG2RAD(coneDeg));
	const vector2f effLimitTan(
		std::max(state.mount->gimbalLimitTan.x, coneTan),
		std::max(state.mount->gimbalLimitTan.y, coneTan)
	);

	if (targetDir.z <= 0.0f) {
		state.withinGimbalLimit = false;
		state.currentLead = forward;
		return;
	}

	const vector2f traverseRel = (targetDir * (1.0f / targetDir.z)).xy() / effLimitTan;
	state.withinGimbalLimit = (traverseRel.LengthSqr() <= 1.0f);
	if (!state.withinGimbalLimit) {
		state.currentLead = forward;
		return;
	}

	vector3f aimDir = targetDir;
	if (targetDisrupted) {
		const float phase = jitterPhase + float(weaponIndex) * 1.73f;
		const float maxJitterRad = DEG2RAD(10.0f);
		const float yawOff = std::sin(phase) * maxJitterRad;
		const float pitchOff = std::cos(phase * 1.37f) * maxJitterRad;
		aimDir = (matrix3x3f::RotateY(yawOff) * matrix3x3f::RotateX(pitchOff) * aimDir).Normalized();
	}
	state.currentLead = aimDir;
}

// Default matrix to use +Z as weapon forward
static const matrix4x4f s_noMountTransform = matrix4x4f::RotateXMatrix(M_PI);

const matrix4x4f &GunManager::GetMountTransform(WeaponState &state)
{
	if (state.mount->tag) {
		return state.mount->tag->GetGlobalTransform();
	}

	return s_noMountTransform;
}

// =============================================================================

// JSON serialization functions

void from_json(const Json &obj, GunManager::WeaponData &data)
{
	data.firingRPM = obj.value("rpm", 1.f);
	data.firingHeat = obj.value("heat", 0.f);
	data.coolingPerSecond = obj.value("cooling", 0.f);
	data.overheatThreshold = obj.value("overheat", 1.f);

	data.projectileType = GunManager::ProjectileType(obj.value("type", 0));
	data.numBarrels = obj.value("numBarrels", 1);
	data.staggerBarrels = obj.value("staggerBarrels", false);
	data.mountMode = GunManager::MountMode(Clamp(obj.value<int>("mountMode", int(GunManager::MOUNT_FIXED)), 0, int(GunManager::MOUNT_TURRETED)));
	data.gimbalConeDeg = obj.value("gimbalConeDeg", 0.0f);

	data.modelPath = obj.value("modelPath", std::string());

	data.projectile = {};

	if (const Json &pr = obj.value("projectile", Json()); pr.is_object()) {
		ProjectileData &out = data.projectile;
		out.lifespan = pr.value("lifespan", 0.f);
		out.damage = pr.value("damage", 0.f);
		out.length = pr.value("length", 0.f);
		out.width = pr.value("width", 0.f);
		out.speed = pr.value("speed", 0.f);
		out.color = pr.value("color", Color());
		out.mining = pr.value("mining", false);
		out.beam = pr.value("beam", false);
	}
}

void to_json(Json &out, const GunManager::WeaponData &data)
{
	out["rpm"] = data.firingRPM;
	out["heat"] = data.firingHeat;
	out["cooling"] = data.coolingPerSecond;
	out["overheat"] = data.overheatThreshold;

	out["type"] = int(data.projectileType);
	out["numBarrels"] = data.numBarrels;
	out["staggerBarrels"] = data.staggerBarrels;
	out["mountMode"] = int(data.mountMode);
	out["gimbalConeDeg"] = data.gimbalConeDeg;

	if (!data.modelPath.empty()) {
		out["modelPath"] = data.modelPath;
	}

	Json &outProj = (out["projectile"] = Json::object());
	const ProjectileData &pr = data.projectile;

	outProj["lifespan"] = pr.lifespan;
	outProj["damage"] = pr.damage;
	outProj["length"] = pr.length;
	outProj["width"] = pr.width;
	outProj["speed"] = pr.speed;
	outProj["color"] = pr.color;
	outProj["mining"] = pr.mining;
	outProj["beam"] = pr.beam;
}

void from_json(const Json &obj, GunManager::WeaponState &weapon)
{
	weapon.group = obj.value("group", 0);
	weapon.lastBarrel = obj.value("lastBarrel", 0);
	weapon.temperature = obj.value("temperature", 0.f);
	weapon.nextFireTime = obj.value("nextFireTime", 0.0);
	weapon.health = obj.value("health", 1.0f);
	weapon.disabled = obj.value("disabled", weapon.health <= 0.001f);
	weapon.powerOffline = obj.value("powerOffline", false);
	weapon.data = obj["data"].get<GunManager::WeaponData>();
}

void to_json(Json &out, const GunManager::WeaponState &weapon)
{
	out["mount"] = weapon.mount->id;
	out["group"] = weapon.group;
	out["lastBarrel"] = weapon.lastBarrel;
	out["temperature"] = weapon.temperature;
	out["nextFireTime"] = weapon.nextFireTime;
	out["health"] = weapon.health;
	out["disabled"] = weapon.disabled;
	out["powerOffline"] = weapon.powerOffline;

	// All lead calculation variables are transient and will be recreated on next timestep
	// Weapon model is reconstructed from WeaponData
	out["data"] = weapon.data;
}

void from_json(const Json &obj, GunManager::WeaponMount &mount)
{
	mount.id = obj["id"].get<StringName>();
	// mount tag will be fixed up on load
	mount.tag = nullptr;
	mount.gimbalLimitTan = obj["gimbalLimit"].get<vector2f>();
	mount.isTurretMount = obj.value("isTurretMount", false);
	mount.mountNormal = obj.value("mountNormal", vector3f(0.f, 0.f, -1.f));
}

void to_json(Json &out, const GunManager::WeaponMount &mount)
{
	out["id"] = mount.id;
	out["tag"] = mount.tag ? mount.tag->GetName() : "";
	out["gimbalLimit"] = mount.gimbalLimitTan;
	out["isTurretMount"] = mount.isTurretMount;
	out["mountNormal"] = mount.mountNormal;
}

void from_json(const Json &obj, GunManager::GroupState &group)
{
	if (const Json &weapons = obj.value("weapons", Json()); weapons.is_array()) {
		for (const auto &index : weapons) {
			group.weapons[index.get<size_t>()] = true;
		}
	}

	// Target will be fixed up externally
	group.target_idx = obj.value<uint32_t>("target", 0);
	group.target = nullptr;
	group.firing = obj.value("firing", false);
	group.fireWithoutTargeting = obj.value("fireWithoutTargeting", false);
}

void to_json(Json &out, const GunManager::GroupState &group)
{
	Json &weapons = (out["weapons"] = Json::array());
	for (size_t idx = 0; idx < group.weapons.size(); idx++) {
		if (group.weapons[idx]) {
			weapons.push_back(idx);
		}
	}

	// Target is added externally, needs a reference to Space
	out["firing"] = group.firing;
	out["fireWithoutTargeting"] = group.fireWithoutTargeting;
}
