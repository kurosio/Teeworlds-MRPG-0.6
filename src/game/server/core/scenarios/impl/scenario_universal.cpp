#include "scenario_universal.h"

#include <game/server/gamecontext.h>

bool CUniversalScenario::OnStopConditions()
{
	return PlayerScenarioBase::OnStopConditions() || !GS()->GetPlayerChar(m_ClientID);
}

void CUniversalScenario::OnSetupScenario()
{
	SetupFromBlueprint(m_JsonData);
}
