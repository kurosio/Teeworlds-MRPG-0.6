#include "scenario_dungeon.h"

#include <game/server/gamecontext.h>

#include <game/server/core/scenarios/base/component_registry.h>

CDungeonScenario::CDungeonScenario(const nlohmann::json& jsonData)
	: GroupScenarioBase(), m_JsonData(jsonData)
{
}

void CDungeonScenario::CreateGroupDoor(const std::string& Key, const vec2& Pos)
{
	GroupDoor& Door = m_vpDoors[Key];
	Door.m_Pos = Pos;
	Door.m_EntPtr = std::make_unique<CEntityBaseDoor>(&GS()->m_World, CGameWorld::ENTTYPE_DEFAULT_DOOR, Pos, vec2(0, -1));
}

void CDungeonScenario::RemoveGroupDoor(const std::string& Key)
{
	m_vpDoors.erase(Key);
}

void CDungeonScenario::OnSetupScenario()
{
	SetupFromBlueprint(m_JsonData);
}

