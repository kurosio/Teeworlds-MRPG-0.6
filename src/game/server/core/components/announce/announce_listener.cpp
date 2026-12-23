#include "announce_listener.h"

#include <engine/console.h>
#include <engine/server.h>
#include <engine/shared/config.h>
#include <game/server/gamecontext.h>
#include <game/server/playerbot.h>
#include <game/server/core/components/accounts/profession.h>
#include <game/server/core/components/duties/dungeon_data.h>
#include <game/server/core/components/events/mini_events_manager.h>

CAnnounceListener g_AnnounceListener;

namespace
{
	using Announce::Json;

	constexpr int64_t MINI_EVENT_DEDUP_MS = 60 * 1000;
	constexpr int64_t PRUNE_INTERVAL_MS = 5 * 60 * 1000;
	constexpr int TOP_DAMAGERS = 3;
	constexpr size_t MAX_LISTED_NAMES = 8;
	constexpr const char* DIAGNOSTIC_SYSTEM = "announcer";

	std::string SafeName(const char* pName)
	{
		return Announce::SanitizeText(pName ? pName : "?");
	}

	bool IsPlayerIngame(int ClientID)
	{
		return ClientID >= 0 && ClientID < MAX_PLAYERS && Instance::Server()->ClientIngame(ClientID);
	}

	std::string PlayerName(int ClientID)
	{
		return SafeName(Instance::Server()->ClientName(ClientID));
	}

	std::string WorldName(int WorldID)
	{
		return SafeName(Instance::Server()->GetWorldName(WorldID));
	}

	bool IsDungeonWorld(int WorldID)
	{
		return Instance::Server()->IsWorldType(WorldID, WorldType::Dungeon);
	}

	int CountOnline()
	{
		int Count = 0;
		for(int i = 0; i < MAX_PLAYERS; ++i)
		{
			if(Instance::Server()->ClientIngame(i))
				++Count;
		}
		return Count;
	}
}

void CAnnounceListener::Initialize(IConsole* pConsole)
{
	m_pConsole = pConsole;
	g_EventListenerManager.RegisterListener(IEventListener::MiniEventStart, this);
	g_EventListenerManager.RegisterListener(IEventListener::BossSpawn, this);
	g_EventListenerManager.RegisterListener(IEventListener::BossDeath, this);
	g_EventListenerManager.RegisterListener(IEventListener::DungeonFinish, this);
	g_EventListenerManager.RegisterListener(IEventListener::PlayerProfessionLevelUp, this);

	if(m_Started)
		return;
	m_Started = true;
	m_StartTime = std::chrono::steady_clock::now();
}

bool CAnnounceListener::Enabled() const
{
	return m_pConsole != nullptr && g_Config.m_SvAnnounce != 0;
}

int64_t CAnnounceListener::NowMs() const
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - m_StartTime).count();
}

bool CAnnounceListener::Emit(const char* pType, Json Fields)
{
	const auto Payload = Announce::BuildPayload(pType, std::move(Fields));
	if(!Payload)
	{
		m_pConsole->PrintFormat(IConsole::OUTPUT_LEVEL_STANDARD, DIAGNOSTIC_SYSTEM, "'%s' does not fit into one econ line, skipped", pType);
		return false;
	}

	m_pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, Announce::CONSOLE_SYSTEM, Payload->c_str());
	return true;
}

void CAnnounceListener::OnMiniEventStart(int WorldID, MiniEventType EventType, int BonusPercent, int DurationMinutes, int ChainLevel)
{
	if(!Enabled())
		return;

	if(!m_Cooldowns.TryAcquire("mini:" + std::to_string(WorldID), NowMs(), MINI_EVENT_DEDUP_MS))
		return;

	Json Fields = {{"event", SafeName(CMiniEventsManager::GetMiniEventName(EventType))}, {"world", WorldName(WorldID)},
		{"bonus", BonusPercent}, {"minutes", DurationMinutes}};
	if(ChainLevel > 0)
		Fields["chain"] = ChainLevel;
	Fields["online"] = CountOnline();
	Emit("mini_event", std::move(Fields));
}

void CAnnounceListener::OnBossSpawn(CPlayerBot* pBoss)
{
	if(!Enabled() || !pBoss)
		return;

	const auto& MobInfo = pBoss->GetMobInfo();
	if(IsDungeonWorld(MobInfo.m_WorldID))
		return;

	const int64_t Now = NowMs();
	if(Now < static_cast<int64_t>(g_Config.m_SvAnnounceStartupGrace) * 1000)
		return;

	if(Now >= m_NextPruneMs)
	{
		m_Cooldowns.Prune(Now);
		m_NextPruneMs = Now + PRUNE_INTERVAL_MS;
	}
	const int64_t CooldownMs = static_cast<int64_t>(g_Config.m_SvAnnounceBossCooldown) * 60 * 1000;
	if(!m_Cooldowns.TryAcquire("boss:" + std::to_string(MobInfo.m_WorldID) + ":" + std::to_string(MobInfo.m_BotID), Now, CooldownMs))
		return;

	Emit("boss_spawn", Json {{"world", WorldName(MobInfo.m_WorldID)}, {"boss", SafeName(MobInfo.GetName())},
		{"level", MobInfo.m_Level}, {"online", CountOnline()}});
}

void CAnnounceListener::OnBossDeath(CPlayerBot* pBoss, const std::vector<std::pair<int, int>>& vSortedDamage, int TotalDamage)
{
	if(!Enabled() || !pBoss || vSortedDamage.empty())
		return;

	const auto& MobInfo = pBoss->GetMobInfo();
	if(IsDungeonWorld(MobInfo.m_WorldID))
		return;

	Json Top = Json::array();
	for(const auto& [ClientID, Damage] : vSortedDamage)
	{
		if(static_cast<int>(Top.size()) == TOP_DAMAGERS)
			break;
		if(!IsPlayerIngame(ClientID))
			continue;
		Top.push_back(Json {{"name", PlayerName(ClientID)}, {"pct", Announce::Percent(Damage, TotalDamage)}});
	}

	Emit("boss_kill", Json {{"world", WorldName(MobInfo.m_WorldID)}, {"boss", SafeName(MobInfo.GetName())},
		{"players", static_cast<int>(vSortedDamage.size())}, {"top", std::move(Top)}});
}

void CAnnounceListener::OnDungeonFinish(CDungeonData* pDungeon, const std::vector<int>& vFinishers, int DurationSeconds)
{
	if(!Enabled() || !pDungeon || vFinishers.empty())
		return;

	Json Names = Json::array();
	int More = 0;
	for(const int ClientID : vFinishers)
	{
		if(!IsPlayerIngame(ClientID))
			continue;
		if(Names.size() < MAX_LISTED_NAMES)
			Names.push_back(PlayerName(ClientID));
		else
			++More;
	}
	if(Names.empty())
		return;

	Json Fields = {{"dungeon", SafeName(pDungeon->GetName())}, {"names", std::move(Names)}, {"more", More}};
	if(DurationSeconds > 0)
		Fields["seconds"] = DurationSeconds;
	Emit("dungeon", std::move(Fields));
}

void CAnnounceListener::OnPlayerProfessionLevelUp(CPlayer* pPlayer, CProfession* pProfession, int OldLevel, int NewLevel)
{
	if(!Enabled() || !pPlayer || !pProfession)
		return;

	const auto Milestone = Announce::CrossedMilestone(OldLevel, NewLevel, g_Config.m_SvAnnounceLevelStep);
	if(!Milestone)
		return;

	Emit("level", Json {{"name", PlayerName(pPlayer->GetCID())}, {"profession", SafeName(GetProfessionName(pProfession->GetProfessionID()))},
		{"level", *Milestone}});
}

bool CAnnounceListener::Test(const char* pText)
{
	if(!Enabled())
		return false;
	return Emit("test", Json {{"text", Announce::SanitizeText(pText ? pText : "", Announce::MAX_TEXT_BYTES)}});
}
