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
	if(!m_JsonData.is_object() || !m_JsonData.contains("steps") || !m_JsonData["steps"].is_array())
		return;

	const auto& Steps = m_JsonData["steps"];
	if(Steps.empty())
		return;

	// the first step of the blueprint starts the scenario
	m_StartStepId = Steps[0].value("id", "");
	for(const auto& StepJson : Steps)
		ProcessStep(StepJson);
}

void CDungeonScenario::ProcessStep(const nlohmann::json& stepJson)
{
	if(!stepJson.is_object())
		return;

	const StepId id = stepJson.value("id", "");
	if(id.empty() || !stepJson.contains("components") || !stepJson["components"].is_array())
		return;

	auto& NewStep = AddStep(id, stepJson.value("msg_info", ""), stepJson.value("delay", -1));
	SetupStep(NewStep, stepJson);
}
