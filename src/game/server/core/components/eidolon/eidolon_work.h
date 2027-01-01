#pragma once

#include "eidolon_catalog.h"

class CPlayer;
class CPlayerBot;
class CCharacterBotAI;

namespace EidolonWork
{
	const CEidolonSite* Current(int ClientID);
	bool IsWorker(const CPlayerBot* pBot);
	bool KeepActive(const CPlayerBot* pBot);
	bool CanHunt(const CPlayerBot* pBot, CPlayerBot* pMob);
	void Start(CPlayer* pOwner, int ItemID, const CEidolonSite& Site);
	void Recall(CPlayer* pOwner);
	void Reset();
	void Tick();
	void Process(CPlayerBot* pBot, CCharacterBotAI* pCharacter);
	bool CatchFish(CPlayerBot* pBot, int Source, int ItemID, int Amount);
	void OnDeath(CPlayerBot* pBot, int Killer);
	void OnMobKilled(CPlayerBot* pBot, CPlayerBot* pMob);
}
