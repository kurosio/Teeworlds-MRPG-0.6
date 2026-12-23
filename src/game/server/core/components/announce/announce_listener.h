#ifndef GAME_SERVER_CORE_COMPONENTS_ANNOUNCE_ANNOUNCE_LISTENER_H
#define GAME_SERVER_CORE_COMPONENTS_ANNOUNCE_ANNOUNCE_LISTENER_H

#include <game/server/core/tools/event_listener.h>

#include "announce_protocol.h"

#include <chrono>
#include <cstdint>

class IConsole;

// Prints the interesting game events to the console under the system "announce" (one JSON line
// each); the Discord bridge reads them over econ. No network, no threads: events come from the
// game tick, the game code only notifies them through g_EventListenerManager.
class CAnnounceListener : public IEventListener
{
public:
	void Initialize(IConsole* pConsole);
	bool Test(const char* pText);

protected:
	void OnMiniEventStart(int WorldID, MiniEventType EventType, int BonusPercent, int DurationMinutes, int ChainLevel) override;
	void OnBossSpawn(CPlayerBot* pBoss) override;
	void OnBossDeath(CPlayerBot* pBoss, const std::vector<std::pair<int, int>>& vSortedDamage, int TotalDamage) override;
	void OnDungeonFinish(CDungeonData* pDungeon, const std::vector<int>& vFinishers, int DurationSeconds) override;
	void OnPlayerProfessionLevelUp(CPlayer* pPlayer, CProfession* pProfession, int OldLevel, int NewLevel) override;

private:
	bool Enabled() const;
	int64_t NowMs() const;
	bool Emit(const char* pType, Announce::Json Fields);

	IConsole* m_pConsole = nullptr;
	bool m_Started = false;
	std::chrono::steady_clock::time_point m_StartTime {};
	Announce::CCooldowns m_Cooldowns;
	int64_t m_NextPruneMs = 0;
};

extern CAnnounceListener g_AnnounceListener;

#endif // GAME_SERVER_CORE_COMPONENTS_ANNOUNCE_ANNOUNCE_LISTENER_H
