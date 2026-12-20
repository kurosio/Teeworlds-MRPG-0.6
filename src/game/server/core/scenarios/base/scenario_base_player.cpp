#include "scenario_base_player.h"

#include <game/server/gamecontext.h>
#include <game/server/player.h>

bool PlayerScenarioBase::OnPauseConditions()
{
	const auto* p = GetPlayer();
	return !p || !p->GetCharacter();
}

bool PlayerScenarioBase::OnStopConditions()
{
	return !GetPlayer();
}

CPlayer* PlayerScenarioBase::GetPlayer() const
{
	CGS* pGS = GS();
	return pGS ? pGS->GetPlayer(m_ClientID) : nullptr;
}

void PlayerScenarioBase::ForEachClientID(const std::function<void(int)>& Func) const
{
	if(m_ClientID >= 0 && m_ClientID < MAX_PLAYERS)
		Func(m_ClientID);
}
