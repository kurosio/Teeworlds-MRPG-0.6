#include "scenario_world.h"

#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include <game/server/core/scenarios/base/component_registry.h>

CWorldScenario::CWorldScenario(const nlohmann::json& jsonData)
	: WorldScenarioBase(), m_JsonData(jsonData)
{
}

void CWorldScenario::OnSetupScenario()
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

void CWorldScenario::OnScenarioStart()
{
	m_EventListener.Init(this, IEventListener::CharacterDeath);
	m_EventListener.Register();
}

void CWorldScenario::OnScenarioEnd()
{
	m_EventListener.Unregister();
	WorldScenarioBase::OnScenarioEnd();
}

void CWorldScenario::OnCharacterDeath(CPlayer* pVictim, CPlayer* pKiller, int Weapon)
{
	if(!pVictim || pVictim->IsBot() || !HasPlayer(pVictim))
		return;

	if(ConsumeGroupLife())
	{
		GS()->ChatWorld(GetWorldID(), "World scenario", "Group lives left: {}.", GetGroupLives());
		return;
	}

	RemoveParticipant(pVictim->GetCID());
}

void CWorldScenario::ProcessStep(const nlohmann::json& stepJson)
{
	if(!stepJson.is_object())
		return;

	const StepId id = stepJson.value("id", "");
	if(id.empty() || !stepJson.contains("components") || !stepJson["components"].is_array())
		return;

	auto& NewStep = AddStep(id, stepJson.value("msg_info", ""), stepJson.value("delay", -1));
	SetupStep(NewStep, stepJson);
}
