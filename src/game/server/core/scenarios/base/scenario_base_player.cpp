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
	return GS()->GetPlayer(m_ClientID);
}

std::vector<CPlayer*> PlayerScenarioBase::GetPlayers() const
{
	std::vector<CPlayer*> vpPlayers;
	if(auto* pPlayer = GetPlayer())
		vpPlayers.push_back(pPlayer);

	return vpPlayers;
}

void PlayerScenarioBase::ForEachClientID(const std::function<void(int)>& Func) const
{
	if(m_ClientID >= 0 && m_ClientID < MAX_PLAYERS)
		Func(m_ClientID);
}

int64_t PlayerScenarioBase::GetClientsMask() const
{
	if(m_ClientID < 0 || m_ClientID >= MAX_PLAYERS)
		return 0;

	return CmaskOne(m_ClientID);
}
