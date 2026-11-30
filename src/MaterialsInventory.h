// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#pragma once

#include "JsonFwd.h"
#include <cstdint>
#include <string>
#include <unordered_map>

// Zero-mass ledger of flat crafting materials and onboard fabricated consumables
// carried with the player across ship swaps and persisted in save JSON.
class MaterialsInventory {
public:
	static constexpr uint32_t DEFAULT_CAP = 250;
	static constexpr uint32_t DEFAULT_CONSUMABLE_CAP = 20;

	uint32_t Add(const std::string &id, uint32_t qty, uint32_t cap = DEFAULT_CAP);
	uint32_t Get(const std::string &id) const;
	bool Has(const std::string &id, uint32_t qty) const;
	bool Consume(const std::string &id, uint32_t qty);
	const std::unordered_map<std::string, uint32_t> &GetAll() const { return m_materials; }

	uint32_t AddConsumable(const std::string &id, uint32_t qty, uint32_t cap = DEFAULT_CONSUMABLE_CAP);
	uint32_t GetConsumable(const std::string &id) const;
	bool ConsumeConsumable(const std::string &id, uint32_t qty);
	const std::unordered_map<std::string, uint32_t> &GetAllConsumables() const { return m_consumables; }

	void Clear();

	void SaveToJson(Json &jsonObj) const;
	void LoadFromJson(const Json &jsonObj);

private:
	std::unordered_map<std::string, uint32_t> m_materials;
	std::unordered_map<std::string, uint32_t> m_consumables;
};
