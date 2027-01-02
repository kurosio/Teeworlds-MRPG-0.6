#pragma once

#include "eidolon_catalog.h"
#include <base/vmath.h>

class CPlayer;
class CPlayerBot;
class CCharacterBotAI;

namespace EidolonWork
{
	const CEidolonSite* Current(int ClientID);
	CPlayer* Owner(const CPlayerBot* pBot);
	bool IsWorker(const CPlayerBot* pBot);
	bool KeepActive(const CPlayerBot* pBot);
	bool CanHunt(const CPlayerBot* pBot, CPlayerBot* pMob);
	void Start(CPlayer* pOwner, int ItemID, const CEidolonSite& Site);
	void Recall(CPlayer* pOwner);
	void Reset();
	void Tick();
	void Process(CPlayerBot* pBot, CCharacterBotAI* pCharacter);
	const CEidolonSite* FishingSite(const CPlayerBot* pBot, vec2 Water);
	bool CatchFish(CPlayerBot* pBot, vec2 Water, int ItemID, int Amount);
	void OnDeath(CPlayerBot* pBot, int Killer);
	void OnMobKilled(CPlayerBot* pBot, CPlayerBot* pMob);
}
