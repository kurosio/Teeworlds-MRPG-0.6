#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_OBJECTIVES_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_OBJECTIVES_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/entities/item_pickup_objective.h>
#include <scenarios/entities/shootmarker_objective.h>

#include <game/server/core/balance/balance.h>
#include <game/server/core/tools/event_listener.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include "base.h"

#include <unordered_map>

/**
 * @file objectives.h
 * @brief Components that own a goal in the world and report when the participants reached it.
 *
 * Unlike a plain condition, these create something — markers, item drops, mobs, a point to
 * stand on — and keep its state for the step: they spawn it on start, update the progress in
 * their tick and clean it up on end. One file for all of them, because the shape (spawn /
 * track / clean up) is the same and only the goal differs.
 *
 * Components that only read state are in conditions.h, immediate effects in actions.h, the
 * bases in base.h.
 */

// -------------------------------------------------------
// Markers and items
// -------------------------------------------------------

/**
 * @class ScenarioShootmarkersComponent
 * @brief Step: destroy every shooting marker of the step.
 *
 * JSON: { "type": "universal_shootmarkers", "markers": [ { "position": {x, y}, "health": 3 } ] }
 *
 * The JSON name is the original one and is kept for backwards compatibility: existing
 * blueprints and stored ScenarioData reference it.
 */
class ScenarioShootmarkersComponent final : public PlayerAwareComponent
{
	CShootmarkerObjective m_Objective {};
	std::vector<CShootmarkerObjective::Marker> m_vMarkers {};

public:
	explicit ScenarioShootmarkersComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		if(const auto it = j.find("markers"); it != j.end() && it->is_array())
		{
			m_vMarkers.reserve(it->size());
			for(const auto& MarkerJson : *it)
			{
				const int Health = MarkerJson.value("health", 1);
				if(Health <= 0)
					continue;

				m_vMarkers.emplace_back(MarkerJson.value("position", vec2 {}), Health);
			}
		}
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "universal_shootmarkers";

private:
	int64_t m_LastHits { -1 };

	void UpdateProgress(bool AudienceChanged)
	{
		const auto& Progress = m_Objective.GetProgress();
		if(Progress.m_Targets > 0 && (AudienceChanged || m_LastHits != Progress.m_Hits || Scenario()->IsSecondBoundary()))
		{
			BroadcastToParticipants(BroadcastPriority::GameAlert, "Targets: {}/{} | Hits: {}/{}",
				Progress.m_Destroyed, Progress.m_Targets, Progress.m_Hits, Progress.m_RequiredHits);
			m_LastHits = Progress.m_Hits;
		}

		if(m_Objective.IsCompleted())
			Finish();
	}

	void OnStartImpl() override
	{
		m_Objective.Setup(GS(), m_vMarkers, Scenario()->GetObjectiveOwnerID(), Scenario()->GetClientsMask());
		UpdateProgress(true);
	}

	void OnActiveImpl() override
	{
		// A late joiner gets the current score immediately, without restarting targets.
		UpdateProgress(m_Objective.SetMask(Scenario()->GetClientsMask()));
	}

	void OnEndImpl() override
	{
		// the step is over: no marker may stay in the world for the next step
		m_Objective.Reset();
	}
};

/**
 * @class ScenarioPickItemTaskComponent
 * @brief Step: participants have to pick up a dropped item.
 *
 * JSON: { "type": "universal_pick_item_task", "position": {x, y}, "item": { "id": 5, "value": 1 },
 *         "chat": "...", "broadcast": "..." }
 *
 * Every participant gets a personal drop. By default everyone must collect it.
 * With entire_group=false the first completed pickup ends the objective.
 */
class ScenarioPickItemTaskComponent final : public PlayerAwareComponent
{
	vec2 m_Pos {};
	CItem m_Item {};
	std::string m_Chat {};
	std::string m_Broadcast {};

	CItemPickupObjective m_Objective {};
	bool m_ObjectiveStarted {};
	int m_InitialParticipants {};

public:
	explicit ScenarioPickItemTaskComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_EntireGroup = j.value("entire_group", true);
		m_Pos = j.value("position", vec2 {});
		m_Chat = j.value("chat", "");
		m_Broadcast = j.value("broadcast", "");
		if(j.contains("item"))
			j["item"].get_to(m_Item);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "universal_pick_item_task";

private:
	/**
	 * @brief Creates the drops once the participant list is known.
	 * @return false while the step has nothing to do yet (waiting for participants, or the
	 *         step finished because every participant already owns the item).
	 */
	bool TryStartObjective()
	{
		// a group scenario is registered before its participants are added
		const auto Participants = GetParticipants();
		if(Participants.Empty())
			return false;

		// the objective keeps the list itself, so it is built once, when the step starts
		std::vector<CPlayer*> vpPlayers;
		vpPlayers.reserve(Participants.Count());
		Participants.ForEach([&vpPlayers](CPlayer* pPlayer)
		{
			vpPlayers.push_back(pPlayer);
		});

		m_InitialParticipants = Participants.Count();
		m_ObjectiveStarted = true;
		if(!m_Objective.Setup(GS(), m_Pos, m_Item, vpPlayers))
		{
			Finish();
			return false;
		}

		GS()->CreatePlayerSpawn(m_Pos, Scenario()->GetClientsMask());
		if(!m_Chat.empty())
		{
			ForEachScenarioPlayer([this](CPlayer* pPlayer)
			{
				GS()->Chat(pPlayer->GetCID(), m_Chat.c_str());
			});
		}

		return true;
	}

	void AnnounceObjective() const
	{
		if(m_Broadcast.empty())
			return;

		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::GameAlert, Server()->TickSpeed(), m_Broadcast.c_str());
		});
	}

	void OnStartImpl() override
	{
		m_ObjectiveStarted = false;
		if(!m_Item.IsValid())
			Finish();
	}

	void OnActiveImpl() override
	{
		if(!m_Item.IsValid())
		{
			Finish();
			return;
		}

		if(!m_ObjectiveStarted && !TryStartObjective())
			return;

		m_Objective.RefreshLifetime(Server()->TickSpeed() * g_Config.m_SvDroppedItemLifetime);

		if(Scenario()->IsSecondBoundary())
			AnnounceObjective();

		// Participants already owning a unique item also count as ready.
		if(m_Objective.IsCompleted() || (!m_EntireGroup && m_Objective.GetRemaining() < m_InitialParticipants))
			Finish();
	}

	void OnEndImpl() override
	{
		// an aborted step must not leave the objective items on the ground
		m_Objective.Reset();
	}
};

// -------------------------------------------------------
// Mobs
// -------------------------------------------------------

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
	int m_ConfiguredKills {};
	int m_TargetKills {};
	int m_Duration {};
	int m_KillsMade {};
	int64_t m_TargetTick {};
	// A client slot may be reused while a step is running. Pair it with the
	// reserved spawn ID so cleanup cannot remove another scenario's bot.
	std::unordered_map<int, int> m_SpawnedBotIds {};
	vec2 m_Position {};
	float m_Radius {};
	float m_ActiveRadius {};
	float m_WanderRadius {};
	struct MobGroup
	{
		MobBotInfo m_Info {};
		int m_Count {};
	};
	std::vector<MobGroup> m_vMobs {};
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

	static bool MatchesSpawn(const CPlayer* pPlayer, int SpawnID)
	{
		if(!pPlayer || !pPlayer->IsBot())
			return false;
		const auto* pBot = static_cast<const CPlayerBot*>(pPlayer);
		return pBot->GetBotType() == TYPE_BOT_MOB && pBot->GetBotMobID() == SpawnID;
	}

	static void DestroyScenarioMob(CPlayer* pPlayer, bool KillCharacter)
	{

		// forbid a respawn before the character is killed, otherwise the bot comes back
		pPlayer->m_WantSpawn = false;
		if(KillCharacter && pPlayer->GetCharacter() && pPlayer->GetCharacter()->IsAlive())
			pPlayer->KillCharacter(WEAPON_WORLD);
		pPlayer->m_WantSpawn = false;
		pPlayer->MarkForDestroy();
	}

	template<typename... Args>
	void BroadcastObjective(const char* pFormat, const Args&... args) const
	{
		BroadcastToParticipants(BroadcastPriority::GameWarning, pFormat, args...);
	}

	void Reset()
	{
		m_KillsMade = 0;
		m_TargetKills = m_ConfiguredKills;
		m_TargetTick = Server()->Tick() + int64_t(m_Duration) * Server()->TickSpeed();
		m_SpawnedBotIds.clear();
	}

	/**
	 * @brief Drops the mobs that no longer exist from the kill count.
	 *
	 * A scenario mob can be gone without a death event: the bot despawns, the engine removes
	 * the character, the player record disappears with the world. Such a mob can never be
	 * killed, so counting it left the annihilation objective waiting forever — the "one mob
	 * left and the dungeon is stuck" case. A client id reused by a player or by another kind
	 * of bot is not a mob of this step either.
	 */
	void PruneVanishedMobs()
	{
		std::erase_if(m_SpawnedBotIds, [this](const auto& Entry)
		{
			return !MatchesSpawn(GS()->GetPlayer(Entry.first), Entry.second);
		});
	}

	// Decode nested JSON while validating the blueprint. No JSON reads on spawn.
	void ReadMobs(const nlohmann::json::array_t& Mobs)
	{
		m_vMobs.reserve(Mobs.size());
		for(const auto& Data : Mobs)
		{
			auto& Group = m_vMobs.emplace_back();
			Group.m_Count = Data.value("count", 1);
			auto& Info = Group.m_Info;
			Info.m_BotID = Data.value("bot_id", (int)NOPE);
			Info.m_Level = Data.value("level", 1);
			Info.m_Power = Data.value("power", 1);
			Info.m_Boss = Data.value("boss", false);
			ApplyBehaviors(Info, Data);
			ApplyDebuffs(Info, Data);
			ApplyDrops(Info, Data);
		}
	}

	void SpawnMobs(const std::vector<CPlayer*>& vpPlayers)
	{
		const bool IsGroup = Scenario()->IsGroupScenario();
		for(const auto& Group : m_vMobs)
		{
			if(!DataBotInfo::IsDataBotValid(Group.m_Info.m_BotID))
				continue;

			const int SpawnMobID = ms_NextReservedMobID.fetch_sub(1);
			auto MobInfo = Group.m_Info;
			MobInfo.m_Power = Balance::Get().CalculateScenarioMobPower(vpPlayers, Group.m_Info.m_Power, IsGroup);
			MobInfo.m_Position = m_Position;
			MobInfo.m_Radius = m_Radius;
			MobInfo.m_LimitMoving = true;
			MobInfo.m_ActiveRadius = m_ActiveRadius;
			MobInfo.m_WanderRadius = m_WanderRadius;
			MobInfo.m_WorldID = GS()->GetWorldID();

			for(int i = 0; i < Group.m_Count; ++i)
			{
				auto* pPlayerBot = GS()->CreateBot(TYPE_BOT_MOB, MobInfo.m_BotID, SpawnMobID);
				if(!pPlayerBot)
					break;

				pPlayerBot->InitBotMobInfo(MobInfo);
				m_SpawnedBotIds.emplace(pPlayerBot->GetCID(), SpawnMobID);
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
		if(j.contains("mobs"))
			ReadMobs(j.at("mobs").get_ref<const nlohmann::json::array_t&>());
		m_ConfiguredKills = j.value("kill_target", 0);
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
		if(!pVictim)
			return;
		const auto It = m_SpawnedBotIds.find(pVictim->GetCID());
		if(It == m_SpawnedBotIds.end() || !MatchesSpawn(pVictim, It->second))
			return;

		if(m_Mode == EMode::Annihilation)
		{
			m_SpawnedBotIds.erase(It);
			DestroyScenarioMob(pVictim, false);
			return;
		}

		if(m_Mode == EMode::Wave)
			++m_KillsMade;
	}

	void OnActiveImpl() override
	{
		// the kill count has to follow the world: a mob that vanished is not a mob to kill
		PruneVanishedMobs();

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
				const auto TimeLeft = (m_TargetTick - Server()->Tick()) / Server()->TickSpeed();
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
		for(const auto& [ClientID, SpawnID] : m_SpawnedBotIds)
		{
			if(auto* pPlayer = GS()->GetPlayer(ClientID); MatchesSpawn(pPlayer, SpawnID))
				DestroyScenarioMob(pPlayer, true);
		}

		m_SpawnedBotIds.clear();
	}
};

// -------------------------------------------------------
// Capture point
// -------------------------------------------------------

/**
 * @class ScenarioActivatePointComponent
 * @brief Capture point: the group (or one member) has to stand in the area for N seconds.
 *
 * JSON fields: position (vec2), entire_group (bool), duration (int seconds), action_text (string).
 */
class ScenarioActivatePointComponent final : public PlayerAwareComponent
{
	static constexpr float CAPTURE_RADIUS = 128.f;
	static constexpr int PROGRESS_UPDATES_PER_SECOND = 5;

	vec2 m_Position {};
	int m_Duration {};
	int64_t m_TargetTick {};
	int m_ActivationTick {};
	std::string m_ActionText {};

	template<typename... Args>
	void Broadcast(const char* pFormat, const Args&... args) const
	{
		BroadcastToParticipants(BroadcastPriority::TitleInformation, pFormat, args...);
	}

	void AnnounceCaptureProgress() const
	{
		const int TickSpeed = Server()->TickSpeed();
		const int64_t TicksLeft = m_TargetTick - Server()->Tick();
		const int SecLeft = static_cast<int>(TicksLeft / TickSpeed);
		const int CentiSecLeft = static_cast<int>((TicksLeft % TickSpeed) * 100 / TickSpeed);
		const auto Progress = 100LL * (Server()->Tick() - m_ActivationTick) / (m_TargetTick - m_ActivationTick);

		char aTimeFormat[32] {};
		str_format(aTimeFormat, sizeof(aTimeFormat), "%d.%.2ds", SecLeft, CentiSecLeft);
		const std::string ProgressBar = mystd::string::progressBar(100, static_cast<int>(Progress), 10, "\u25B0", "\u25B1");
		Broadcast("{}\n< {~} > {~} - Action", m_ActionText, aTimeFormat, ProgressBar);
	}

	bool IsConditionMet(const ScenarioParticipants& Participants) const
	{
		return MatchesParticipants(Participants, [this](CPlayer* pPlayer)
		{
			return IsCharacterNear(pPlayer, m_Position, CAPTURE_RADIUS);
		});
	}

public:
	explicit ScenarioActivatePointComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Position = j.value("position", vec2 {});
		m_Duration = j.value("duration", 0);
		m_ActionText = j.value("action_text", "Activating Point");
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "activate_point";
	static constexpr std::string_view LegacyName = "dungeon_activate_point";

private:
	void OnStartImpl() override
	{
		m_ActivationTick = 0;
	}

	void OnActiveImpl() override
	{
		const int TickSpeed = Server()->TickSpeed();

		if(Scenario()->IsHalfSecondBoundary())
			GS()->CreateHammerHit(m_Position, Scenario()->GetClientsMask());

		if(!IsConditionMet(GetParticipants()))
		{
			// losing the point cancels the capture, the group has to start over
			if(m_ActivationTick != 0)
			{
				m_ActivationTick = 0;
				Broadcast("< Capture interrupted! >");
			}

			return;
		}

		if(m_Duration <= 0)
		{
			Finish();
			return;
		}

		if(m_ActivationTick == 0)
		{
			m_ActivationTick = Server()->Tick();
			m_TargetTick = m_ActivationTick + int64_t(m_Duration) * TickSpeed;
		}

		if(Server()->Tick() >= m_TargetTick)
		{
			Finish();
			return;
		}

		if(Scenario()->IsTickOf(PROGRESS_UPDATES_PER_SECOND))
			AnnounceCaptureProgress();
	}
};

#endif
