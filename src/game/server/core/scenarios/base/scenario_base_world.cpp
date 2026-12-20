#include "scenario_base_world.h"

#include <game/server/gamecontext.h>
#include <game/server/player.h>

std::vector<CPlayer*> WorldScenarioBase::GetPlayers() const
{
	auto view = m_vParticipantIDs
		| std::views::transform([this](int CID) { return GS()->GetPlayer(CID); })
		| std::views::filter([this](CPlayer* pPtr) { return pPtr && pPtr->GetCurrentWorldID() == m_WorldID; });
	return { view.begin(), view.end() };
}

void WorldScenarioBase::ForEachClientID(const std::function<void(int)>& Func) const
{
	for(const int ClientID : m_vParticipantIDs)
	{
		const auto* pPlayer = GS()->GetPlayer(ClientID);
		if(pPlayer && pPlayer->GetCurrentWorldID() == m_WorldID)
			Func(ClientID);
	}
}

int64_t WorldScenarioBase::GetClientsMask() const
{
	int64_t Mask = 0;
	ForEachClientID([&Mask](int ClientID)
	{
		Mask |= CmaskOne(ClientID);
	});
	return Mask;
}

bool WorldScenarioBase::IsParticipant(int ClientID) const
{
	const auto* pPlayer = GS()->GetPlayer(ClientID);
	return pPlayer && pPlayer->GetCurrentWorldID() == m_WorldID && GroupScenarioBase::IsParticipant(ClientID);
}

bool WorldScenarioBase::AddParticipant(int ClientID)
{
	auto* pPlayer = GS()->GetPlayer(ClientID);
	if(!pPlayer || pPlayer->GetCurrentWorldID() != m_WorldID)
		return false;

	return GroupScenarioBase::AddParticipant(ClientID);
}
