/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_CORE_COMPONENTS_EIDOLONS_EIDOLON_MANAGER_H
#define GAME_SERVER_CORE_COMPONENTS_EIDOLONS_EIDOLON_MANAGER_H
#include <game/server/core/mmo_component.h>

#include "eidolon_info_data.h"
#include "eidolon_fishing.h"

class CEidolonManager : public MmoComponent, public IEventListener
{
	EidolonWork::FishingSpots m_FishingSpots;
	ScopedEventListener m_Events;
	void OnPreInit() override;
	void OnTick() override;
	bool OnPlayerVoteCommand(CPlayer* pPlayer, const char* pCmd, const std::vector<std::any>& Extras, int ReasonNumber, const char* pReason) override;
	void OnPlayerProfessionExperience(CPlayer* pPlayer, CProfession* pProfession, uint64_t& Experience) override;
	bool OnSendMenuVotes(CPlayer* pPlayer, int Menulist) override;

public:
	void InitFishing(CGS* pGS) { m_FishingSpots = EidolonWork::FindFishingSpots(pGS); }
	void ClearFishing() { m_FishingSpots.clear(); }
	const auto& FishingSpots() const { return m_FishingSpots; }
};

#endif
