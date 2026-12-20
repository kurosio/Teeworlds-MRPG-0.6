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

void CUniversalScenario::ProcessStep(const nlohmann::json& stepJson)
{
	if(!stepJson.is_object())
		return;

	const StepId id = stepJson.value("id", "");
	if(id.empty() || !stepJson.contains("components") || !stepJson["components"].is_array())
		return;

	auto& NewStep = AddStep(id, stepJson.value("msg_info", ""), stepJson.value("delay", -1));
	SetupStep(NewStep, stepJson);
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
