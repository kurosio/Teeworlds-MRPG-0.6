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
	SetupFromBlueprint(m_JsonData);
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

	// a death spends a group life; without lives left the participant leaves the scenario
	if(SpendParticipantLife(pVictim->GetCID()))
		GS()->ChatWorld(GetWorldID(), "World scenario", "Group lives left: {}.", GetLives());
}

