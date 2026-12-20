#include "scenario_universal.h"

#include <game/server/gamecontext.h>

#include <game/server/core/scenarios/base/component_registry.h>

CUniversalScenario::CUniversalScenario(const nlohmann::json& jsonData)
	: PlayerScenarioBase()
{
	m_JsonData = jsonData;
}

CUniversalScenario::~CUniversalScenario()
{
	m_vpPersonalDoors.clear();
}

bool CUniversalScenario::OnStopConditions()
{
	return PlayerScenarioBase::OnStopConditions() || !GS()->GetPlayerChar(m_ClientID);
}

void CUniversalScenario::OnSetupScenario()
{
	SetupFromBlueprint(m_JsonData);
}

void CUniversalScenario::CreatePersonalDoor(const std::string& key, const vec2& pos)
{
	PersonalDoor& Door = m_vpPersonalDoors[key];
	Door.m_Pos = pos;
	Door.m_EntPtr = std::make_unique<CEntityPersonalDoor>(&GS()->m_World, GetClientID(), pos, vec2(0, -1));
}

void CUniversalScenario::RemovePersonalDoor(const std::string& key)
{
	m_vpPersonalDoors.erase(key);
}
