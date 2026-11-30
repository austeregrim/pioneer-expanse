// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "MaterialsInventory.h"
#include "Json.h"
#include <algorithm>

uint32_t MaterialsInventory::Add(const std::string &id, uint32_t qty, uint32_t cap)
{
	if (id.empty() || qty == 0 || cap == 0)
		return 0;

	uint32_t &cur = m_materials[id];
	if (cur >= cap)
		return 0;

	const uint32_t room = cap - cur;
	const uint32_t added = std::min(qty, room);
	cur += added;
	return added;
}

uint32_t MaterialsInventory::Get(const std::string &id) const
{
	auto it = m_materials.find(id);
	return it != m_materials.end() ? it->second : 0;
}

bool MaterialsInventory::Has(const std::string &id, uint32_t qty) const
{
	return Get(id) >= qty;
}

bool MaterialsInventory::Consume(const std::string &id, uint32_t qty)
{
	if (qty == 0)
		return true;
	auto it = m_materials.find(id);
	if (it == m_materials.end() || it->second < qty)
		return false;

	it->second -= qty;
	if (it->second == 0)
		m_materials.erase(it);
	return true;
}

uint32_t MaterialsInventory::AddConsumable(const std::string &id, uint32_t qty, uint32_t cap)
{
	if (id.empty() || qty == 0 || cap == 0)
		return 0;

	uint32_t &cur = m_consumables[id];
	if (cur >= cap)
		return 0;

	const uint32_t room = cap - cur;
	const uint32_t added = std::min(qty, room);
	cur += added;
	return added;
}

uint32_t MaterialsInventory::GetConsumable(const std::string &id) const
{
	auto it = m_consumables.find(id);
	return it != m_consumables.end() ? it->second : 0;
}

bool MaterialsInventory::ConsumeConsumable(const std::string &id, uint32_t qty)
{
	if (qty == 0)
		return true;
	auto it = m_consumables.find(id);
	if (it == m_consumables.end() || it->second < qty)
		return false;

	it->second -= qty;
	if (it->second == 0)
		m_consumables.erase(it);
	return true;
}

void MaterialsInventory::Clear()
{
	m_materials.clear();
	m_consumables.clear();
}

void MaterialsInventory::SaveToJson(Json &jsonObj) const
{
	Json obj = Json::object();
	Json mats = Json::object();
	for (const auto &kv : m_materials) {
		if (kv.second > 0)
			mats[kv.first] = kv.second;
	}
	Json cons = Json::object();
	for (const auto &kv : m_consumables) {
		if (kv.second > 0)
			cons[kv.first] = kv.second;
	}
	obj["materials"] = std::move(mats);
	obj["consumables"] = std::move(cons);
	jsonObj["materials_inventory"] = std::move(obj);
}

void MaterialsInventory::LoadFromJson(const Json &jsonObj)
{
	Clear();
	if (!jsonObj.is_object() || !jsonObj.contains("materials_inventory"))
		return;

	const Json &obj = jsonObj["materials_inventory"];
	if (!obj.is_object())
		return;

	if (obj.contains("materials") && obj["materials"].is_object()) {
		for (auto it = obj["materials"].begin(); it != obj["materials"].end(); ++it) {
			if (it.value().is_number_unsigned() || it.value().is_number_integer()) {
				const int64_t val = it.value().get<int64_t>();
				if (val > 0)
					m_materials[it.key()] = static_cast<uint32_t>(std::min<int64_t>(val, DEFAULT_CAP));
			}
		}
	}

	if (obj.contains("consumables") && obj["consumables"].is_object()) {
		for (auto it = obj["consumables"].begin(); it != obj["consumables"].end(); ++it) {
			if (it.value().is_number_unsigned() || it.value().is_number_integer()) {
				const int64_t val = it.value().get<int64_t>();
				if (val > 0)
					m_consumables[it.key()] = static_cast<uint32_t>(std::min<int64_t>(val, DEFAULT_CONSUMABLE_CAP));
			}
		}
	}
}
