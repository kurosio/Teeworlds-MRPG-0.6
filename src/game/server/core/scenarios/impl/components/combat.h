#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_COMBAT_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_COMBAT_H

#include <scenarios/base/scenario_base.h>

#include <game/server/core/balance/balance.h>
#include <game/server/core/tools/event_listener.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include "player_aware.h"

/**
 * @file combat.h
 * @brief Combat objectives: spawn scenario mobs and wait until they are gone.
 */

/**
 * @class ScenarioDefeatMobsComponent
 * @brief A component that spawns mobs and completes once defeat conditions are met.
 *
 * JSON fields:
 * @param mode (string): annihilation (default), wave, survival.
 * @param position (vec2), radius (float), activeradius (float), wanderradius (float).
 * @param kill_target (int) for wave, duration (int seconds) for survival.
 * @param mobs (array): bot_id, level, power, count, boss, Behavior, Debuffs, drops.
 */
class ScenarioDefeatMobsComponent final : public PlayerAwareComponent, public IEventListener
{
	enum class EMode { Annihilation, Wave, Survival };

	static EMode ParseMode(std::string_view Mode)
	{
		if(Mode == "wave")
			return EMode::Wave;
		if(Mode == "survival")
			return EMode::Survival;
		return EMode::Annihilation;
	}

	ScopedEventListener m_ListenerScope {};
	EMode m_Mode { EMode::Annihilation };
	int m_TargetKills {};
	int m_Duration {};
	int m_KillsMade {};
	int m_TargetTick {};
	std::unordered_set<int> m_SpawnedBotIds {};
	std::unordered_set<int> m_AllSpawnedBotIds {};
	vec2 m_Position {};
	float m_Radius {};
	float m_ActiveRadius {};
	float m_WanderRadius {};
	nlohmann::json m_MobsData {};
	static inline std::atomic<int> ms_NextReservedMobID { -1 };

	static std::string JoinStringValues(const nlohmann::json& JsonValues)
	{
		if(!JsonValues.is_array())
			return {};

		std::string Joined {};
		for(const auto& Value : JsonValues)
		{
			if(!Value.is_string())
				continue;

			if(!Joined.empty())
				Joined.append(",");
			Joined.append(Value.get<std::string>());
		}

		return Joined;
	}

	static void ApplyBehaviors(MobBotInfo& MobInfo, const nlohmann::json& MobsJson)
	{
		if(const auto Behavior = JoinStringValues(MobsJson.value("Behavior", nlohmann::json::array())); !Behavior.empty())
			MobInfo.InitBehaviors(DBSet(Behavior));
	}

	static void ApplyDebuffs(MobBotInfo& MobInfo, const nlohmann::json& MobsJson)
	{
		if(const auto Debuffs = JoinStringValues(MobsJson.value("Debuffs", nlohmann::json::array())); !Debuffs.empty())
			MobInfo.InitDebuffs(5, 5, 5.0f, DBSet(Debuffs));
	}

	static void ApplyDrops(MobBotInfo& MobInfo, const nlohmann::json& MobsJson)
	{
		const auto DropsJson = MobsJson.value("drops", nlohmann::json::array());
		if(!DropsJson.is_array())
			return;

		for(int i = 0; i < MAX_DROPPED_FROM_MOBS; ++i)
		{
			MobInfo.m_aDropItem[i] = 0;
			MobInfo.m_aValueItem[i] = 0;
			MobInfo.m_aRandomItem[i] = 0.f;
		}

		int Slot = 0;
		for(const auto& DropData : DropsJson)
		{
			if(Slot >= MAX_DROPPED_FROM_MOBS)
				break;

			const int ItemID = DropData.value("item_id", 0);
			if(ItemID <= 0)
				continue;

			MobInfo.m_aDropItem[Slot] = ItemID;
			MobInfo.m_aValueItem[Slot] = maximum(1, DropData.value("count", 1));
			MobInfo.m_aRandomItem[Slot] = maximum(0.0f, DropData.value("chance", 0.0f));
			++Slot;
		}
	}

	void DestroyScenarioMob(int ClientID, bool KillCharacter) const
	{
		auto* pPlayer = GS()->GetPlayer(ClientID);
		if(!pPlayer)
			return;

		// forbid a respawn before the character is killed, otherwise the bot comes back
		pPlayer->m_WantSpawn = false;
		if(KillCharacter && pPlayer->GetCharacter() && pPlayer->GetCharacter()->IsAlive())
			pPlayer->KillCharacter(WEAPON_WORLD);
		pPlayer->m_WantSpawn = false;
		pPlayer->MarkForDestroy();
	}

	template<typename... Args>
	void BroadcastObjective(const char* pFormat, Args&&... args) const
	{
		ForEachScenarioPlayer([&](CPlayer* pPlayer)
		{
			GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::GameWarning, Server()->TickSpeed(),
				pFormat, std::forward<Args>(args)...);
		});
	}

	void Reset()
	{
		m_KillsMade = 0;
		m_TargetTick = Server()->Tick() + m_Duration * Server()->TickSpeed();
		m_SpawnedBotIds.clear();
		m_AllSpawnedBotIds.clear();
	}

	void SpawnMobs(const std::vector<CPlayer*>& vpPlayers)
	{
		const bool IsGroup = Scenario()->IsGroupScenario();
		for(const auto& MobData : m_MobsData)
		{
			const int BotID = MobData.value("bot_id", (int)NOPE);
			if(!DataBotInfo::IsDataBotValid(BotID))
				continue;

			const int SpawnMobID = ms_NextReservedMobID.fetch_sub(1);
			MobBotInfo MobInfo {};
			MobInfo.m_BotID = BotID;
			MobInfo.m_Level = MobData.value("level", 1);
			MobInfo.m_Power = Balance::Get().CalculateScenarioMobPower(vpPlayers, MobData.value("power", 1), IsGroup);
			MobInfo.m_Boss = MobData.value("boss", false);
			MobInfo.m_Position = m_Position;
			MobInfo.m_Radius = m_Radius;
			MobInfo.m_LimitMoving = true;
			MobInfo.m_ActiveRadius = m_ActiveRadius;
			MobInfo.m_WanderRadius = m_WanderRadius;
			MobInfo.m_WorldID = GS()->GetWorldID();

			ApplyBehaviors(MobInfo, MobData);
			ApplyDebuffs(MobInfo, MobData);
			ApplyDrops(MobInfo, MobData);

			for(int i = 0, Count = MobData.value("count", 1); i < Count; ++i)
			{
				auto* pPlayerBot = GS()->CreateBot(TYPE_BOT_MOB, MobInfo.m_BotID, SpawnMobID);
				if(!pPlayerBot)
					continue;

				pPlayerBot->InitBotMobInfo(MobInfo);
				m_SpawnedBotIds.insert(pPlayerBot->GetCID());
				m_AllSpawnedBotIds.insert(pPlayerBot->GetCID());
			}
		}

		if(m_Mode == EMode::Wave && m_TargetKills <= 0)
			m_TargetKills = static_cast<int>(m_SpawnedBotIds.size());
	}

public:
	explicit ScenarioDefeatMobsComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Mode = ParseMode(j.value("mode", ""));
		m_Radius = j.value("radius", 800.f);

		// active radius: field of view in which the scenario mobs are active
		const float ConfigActiveRadius = static_cast<float>(g_Config.m_SvMapDistanceActveBot);
		m_ActiveRadius = j.value("activeradius", ConfigActiveRadius);
		m_ActiveRadius = m_ActiveRadius > 1.f ? m_ActiveRadius : ConfigActiveRadius;

		// wander radius: max distance from the spawn point, 0 disables the teleport back
		m_WanderRadius = j.value("wanderradius", 0.f);
		m_Position = j.value("position", vec2 {});
		m_MobsData = j.value("mobs", nlohmann::json::array());
		m_TargetKills = j.value("kill_target", (int)NOPE);
		m_Duration = j.value("duration", 0);
		m_ListenerScope.Init(this, IEventListener::CharacterDeath);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "defeat_mobs";

private:
	void OnStartImpl() override
	{
		m_ListenerScope.Register();
		Reset();
		SpawnMobs(GetPlayers());
	}

	void OnCharacterDeath(CPlayer* pVictim, CPlayer* pKiller, int Weapon) override
	{
		if(!pVictim || !m_SpawnedBotIds.contains(pVictim->GetCID()))
			return;

		if(m_Mode == EMode::Annihilation)
		{
			m_SpawnedBotIds.erase(pVictim->GetCID());
			DestroyScenarioMob(pVictim->GetCID(), false);
			return;
		}

		if(m_Mode == EMode::Wave)
			++m_KillsMade;
	}

	void OnActiveImpl() override
	{
		const bool ShouldBroadcast = Scenario()->IsSecondBoundary();
		bool ShouldFinish = false;

		switch(m_Mode)
		{
			case EMode::Annihilation:
				if(ShouldBroadcast)
					BroadcastObjective("Objective: Defeat all the mobs. Remaining: {} mobs.", m_SpawnedBotIds.size());

				ShouldFinish = m_SpawnedBotIds.empty();
				break;

			case EMode::Wave:
				if(ShouldBroadcast)
					BroadcastObjective("Objective: Defeat wave mobs '{} of {}'", m_KillsMade, m_TargetKills);

				ShouldFinish = (m_TargetKills <= 0) || (m_KillsMade >= m_TargetKills);
				break;

			case EMode::Survival:
			{
				const int TimeLeft = (m_TargetTick - Server()->Tick()) / Server()->TickSpeed();
				if(ShouldBroadcast && TimeLeft >= 0)
					BroadcastObjective("Objective: Survive! Time left: {}s", TimeLeft);

				ShouldFinish = Server()->Tick() >= m_TargetTick;
				break;
			}
		}

		if(ShouldFinish)
			Finish();
	}

	void OnEndImpl() override
	{
		m_ListenerScope.Unregister();
		for(const int ClientID : m_AllSpawnedBotIds)
			DestroyScenarioMob(ClientID, true);

		m_SpawnedBotIds.clear();
		m_AllSpawnedBotIds.clear();
	}
};

#endif
