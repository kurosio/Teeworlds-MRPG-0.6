#include "scenario_universal.h"

#include <game/server/gamecontext.h>

bool CUniversalScenario::OnStopConditions()
{
	if(PlayerScenarioBase::OnStopConditions())
		return true;
	if(GS()->GetPlayerChar(m_ClientID))
	{
		m_WaitingForRespawn = false;
		return false;
	}
	if(!m_WaitingForRespawn)
		m_WaitingForRespawn = ConsumeLife();
	return !m_WaitingForRespawn;
}
