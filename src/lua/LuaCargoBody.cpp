// Copyright © 2008-2026 Pioneer Developers. See AUTHORS.txt for details
// Licensed under the terms of the GPL v3. See licenses/GPL-3.txt

#include "CargoBody.h"
#include "LuaObject.h"
#include "LuaUtils.h"

/*
 * Class: CargoBody
 *
 * Class representing an item of cargo floating in space. Inherits from
 * <ModelBody>.
 */

template <>
const char *LuaObject<CargoBody>::s_type = "CargoBody";

static int l_cargobody_get_source_tag(lua_State *l)
{
	CargoBody *cb = LuaObject<CargoBody>::CheckFromLua(1);
	LuaPush(l, cb->GetSourceTag());
	return 1;
}

static int l_cargobody_set_source_tag(lua_State *l)
{
	CargoBody *cb = LuaObject<CargoBody>::CheckFromLua(1);
	cb->SetSourceTag(LuaPull<std::string>(l, 2));
	return 0;
}

template <>
void LuaObject<CargoBody>::RegisterClass()
{
	const char *l_parent = "ModelBody";

	static const luaL_Reg l_methods[] = {
		{ "GetSourceTag", l_cargobody_get_source_tag },
		{ "SetSourceTag", l_cargobody_set_source_tag },
		{ 0, 0 }
	};

	LuaObjectBase::CreateClass(s_type, l_parent, l_methods, 0, 0);
	LuaObjectBase::RegisterPromotion(l_parent, s_type, LuaObject<CargoBody>::DynamicCastPromotionTest);
}
