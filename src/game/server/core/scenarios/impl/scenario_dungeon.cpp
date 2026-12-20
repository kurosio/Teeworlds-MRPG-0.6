#include "scenario_dungeon.h"

#include <game/server/gamecontext.h>
#include <game/server/worldmodes/dungeon/dungeon.h>

void CDungeonScenario::OnSetupScenario()
{
	SetupFromBlueprint(m_JsonData);
}

void CDungeonScenario::OnScenarioComplete()
{
	if(auto* pController = dynamic_cast<CGameControllerDungeon*>(GS()->m_pController))
		pController->FinishDungeon();
}
