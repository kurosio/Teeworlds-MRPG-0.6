#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_OBJECTIVES_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_OBJECTIVES_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/entities/item_pickup_objective.h>
#include <scenarios/entities/shootmarker_objective.h>
#include <scenarios/entities/world_objective.h>

#include <game/server/core/balance/balance.h>
#include <game/server/core/tools/event_listener.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include "base.h"
#include "mobs_common.h"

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
 * JSON: { "type": "shootmarkers", "markers": [ { "position": {x, y}, "health": 3 } ] }
 *
 * The markers belong to the whole scenario, so every participant of a group can damage them
 * and every participant sees the same progress — the counters are read from the markers, not
 * from a per-player state, which is what makes a late joiner see the current numbers at once.
 * A group therefore shares one objective; `entire_group` is not a field of this type, the
 * remaining health of the markers is what decides when the step is done.
 *
 * The JSON name is the original one and is kept for backwards compatibility: existing
 * blueprints and stored ScenarioData reference it.
 */
class ScenarioShootmarkersComponent final : public TimedObjectiveComponent
{
	CShootmarkerObjective m_Objective {};
	std::vector<CShootmarkerObjective::Marker> m_vMarkers {};

public:
	explicit ScenarioShootmarkersComponent(const nlohmann::json& j)
	{
		InitObjectiveFields(j);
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
	static constexpr std::string_view Name = "shootmarkers";

private:
	//! Destroyed markers first, taken hits second: a marker with health 3 needs three hits.
	void AnnounceObjective() const
	{
		const int Total = m_Objective.GetTotal();
		BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "Destroy the targets ({}/{}). Hits {}/{}.",
			Total - m_Objective.GetRemaining(), Total, m_Objective.GetHits(), m_Objective.GetTotalHits());
	}

	void StartObjective() override
	{
		m_Objective.Setup(GS(), m_vMarkers, Scenario()->GetObjectiveOwnerID(), Scenario()->GetClientsMask());

		// nothing to shoot: the step must not stall on an empty or invalid marker list
		if(m_Objective.IsCompleted())
		{
			FinishObjective();
			return;
		}

		AnnounceObjective();
	}

	void TickObjective() override
	{
		// participants of a group scenario can join after the markers were created: the mask
		// brings them into the objective, and the counter line below shows them where it stands
		m_Objective.SetMask(Scenario()->GetClientsMask());

		if(m_Objective.IsCompleted())
			FinishObjective();
		else if(Scenario()->IsSecondBoundary())
			AnnounceObjective();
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
 * Every participant gets his own drop, so a teammate cannot collect it for him. `entire_group`
 * decides how many of them have to collect: `true` — everybody, `false` — the first one is
 * enough. A blueprint without the field keeps the historical meaning of this type (`everybody`).
 *
 * JSON: { "type": "pick_item_task", "position": {x, y}, "item": { "id": 5, "value": 1 },
 *         "chat": "...", "broadcast": "...", "entire_group": true }
 *
 * The objective works for one participant and for a group alike, so the name carries no scope
 * prefix; `universal_pick_item_task` is its alias.
 */
class ScenarioPickItemTaskComponent final : public TimedObjectiveComponent
{
	vec2 m_Pos {};
	CItem m_Item {};
	std::string m_Chat {};
	std::string m_Broadcast {};

	CItemPickupObjective m_Objective {};
	bool m_ObjectiveStarted {};
	//! Drops created for this step: with `entire_group: false` one collected drop is enough.
	int m_InitialDrops {};

public:
	explicit ScenarioPickItemTaskComponent(const nlohmann::json& j)
	{
		InitObjectiveFields(j);
		m_Pos = j.value("position", vec2 {});
		m_Chat = j.value("chat", "");
		m_Broadcast = j.value("broadcast", "");
		if(j.contains("item"))
			j["item"].get_to(m_Item);

		// the type always meant "everybody" before the choice existed
		if(!j.contains("entire_group"))
			m_EntireGroup = true;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "pick_item_task";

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

		m_ObjectiveStarted = true;
		if(!m_Objective.Setup(GS(), m_Pos, m_Item, vpPlayers))
		{
			FinishObjective();
			return false;
		}

		m_InitialDrops = m_Objective.GetRemaining();

		GS()->CreatePlayerSpawn(m_Pos, Scenario()->GetClientsMask());
		if(!m_Chat.empty())
		{
			const auto Text = Scenario()->ExpandVariables(m_Chat);
			ForEachScenarioPlayer([this, &Text](CPlayer* pPlayer)
			{
				GS()->Chat(pPlayer->GetCID(), Text.c_str());
			});
		}

		return true;
	}

	void AnnounceObjective() const
	{
		if(m_Broadcast.empty())
			return;

		const auto Text = Scenario()->ExpandVariables(m_Broadcast);
		if(m_EntireGroup)
		{
			const int Required = Scenario()->RequiredGroupParticipants(m_InitialDrops);
			BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "{} ({}/{} required).", Text,
				m_Objective.GetCollectedCount(), Required);
		}
		else
			BroadcastObjectiveProgress(ObjectiveSecondsLeft(), Text.c_str());
	}

	void StartObjective() override
	{
		m_ObjectiveStarted = false;
		m_InitialDrops = 0;
		if(!m_Item.IsValid())
			Finish();
	}

	void TickObjective() override
	{
		if(!m_Item.IsValid())
		{
			Finish();
			return;
		}

		const bool Starting = !m_ObjectiveStarted;
		if(Starting && !TryStartObjective())
			return;

		m_Objective.RefreshLifetime(Server()->TickSpeed() * g_Config.m_SvDroppedItemLifetime);

		// everybody collected, or — for entire_group: false — the first one did
		const int Required = m_EntireGroup
			? Scenario()->RequiredGroupParticipants(m_InitialDrops)
			: 1;
		const bool Collected = m_EntireGroup
			? m_Objective.GetCollectedCount() >= Required
			: m_Objective.GetRemaining() < m_InitialDrops;
		if(Collected)
			FinishObjective();
		else if(Starting || Scenario()->IsSecondBoundary())
			AnnounceObjective();
	}

	void OnEndImpl() override
	{
		// an aborted step must not leave the objective items on the ground
		m_Objective.Reset();
	}
};

class ScenarioWorldObjectiveComponent final : public TimedObjectiveComponent
{
	enum class EMode { Defend, Escort, Boss };
	EMode m_Mode;
	CWorldObjective m_Marker;
	vec2 m_Start {}, m_End {};
	std::string m_Tag;
	int m_Radius {}, m_Duration {}, m_Threshold {};
	int64_t m_ProgressTicks {}, m_GoalTicks {};
	int m_InitialHealth {};

	static vec2 Point(const nlohmann::json& j, const char* pKey)
	{
		const auto& PointJson = j.at(pKey);
		const vec2 Pos(PointJson.at("x").get<float>(), PointJson.at("y").get<float>());
		if(!(Pos.x >= -99999 && Pos.x <= 99999 && Pos.y >= -99999 && Pos.y <= 99999))
			throw std::invalid_argument(pKey);
		return Pos;
	}

public:
	static constexpr std::string_view Name = "world_objective";

	explicit ScenarioWorldObjectiveComponent(const nlohmann::json& j)
	{
		InitObjectiveFields(j);
		m_Start = Point(j, "position");
		const auto Mode = j.at("mode").get<std::string>();
		if(Mode == "escort")
		{
			m_Mode = EMode::Escort;
			m_End = Point(j, "destination");
			if(distance(m_Start, m_End) == 0.f)
				throw std::invalid_argument("destination must differ from position");
		}
		else if(Mode == "defend" || Mode == "boss")
		{
			m_Mode = Mode == "boss" ? EMode::Boss : EMode::Defend;
			m_Tag = j.value("tag", "");
			if(m_Tag.empty())
				throw std::invalid_argument("tag is required");
		}
		else
			throw std::invalid_argument("world_objective mode");

		if(m_Mode == EMode::Boss)
		{
			m_Threshold = VariableValue(j, "hp_target");
			if(m_Threshold < 0 || m_Threshold > 99)
				throw std::invalid_argument("hp_target");
		}
		else
		{
			m_Radius = VariableValue(j, "radius");
			m_Duration = VariableValue(j, "duration");
			if(m_Radius < 1 || m_Radius > 99999 || m_Duration < 1 || m_Duration > 86400)
				throw std::invalid_argument("world_objective radius or duration");
		}
	}

private:
	void StartObjective() override
	{
		m_ProgressTicks = 0;
		m_GoalTicks = m_Mode == EMode::Boss ? 0 : static_cast<int64_t>(m_Duration) * Server()->TickSpeed();
		m_InitialHealth = -1;
		m_Marker.Setup(GS(), Scenario()->GetObjectiveOwnerID(), Scenario()->GetClientsMask(),
			m_Start, m_Mode == EMode::Escort ? &m_End : nullptr,
			m_Mode == EMode::Boss ? 0.f : static_cast<float>(m_Radius));

		if(m_Mode == EMode::Escort)
		{
			if(m_EntireGroup)
				BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "ESCORT: follow the dotted route. Keep every player within {} units of the moving cargo.", m_Radius);
			else
				BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "ESCORT: follow the dotted route. Keep at least one player within {} units of the moving cargo.", m_Radius);
		}
		else if(m_Mode == EMode::Defend)
		{
			if(m_EntireGroup)
				BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "DEFEND: keep every player inside the marked circle and clear enemies from it.");
			else
				BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "DEFEND: keep at least one player inside the marked circle and clear enemies from it.");
		}
		else if(m_Threshold > 0)
			BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "BOSS: damage the boss until its health reaches {}%.", m_Threshold);
		else
			BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "BOSS: defeat the boss.");
	}

	vec2 Position() const
	{
		if(m_Mode != EMode::Escort)
			return m_Start;
		const float Progress = clamp(static_cast<float>(m_ProgressTicks) / std::max<int64_t>(1, m_GoalTicks), 0.f, 1.f);
		return m_Start + (m_End - m_Start) * Progress;
	}

	void TickObjective() override
	{
		bool Done = false;
		float Progress = 0.f;
		if(m_Mode == EMode::Boss)
		{
			if(Scenario()->WasTagSpawned(m_Tag))
			{
				const int Health = Scenario()->TagHealth(m_Tag);
				if(m_InitialHealth < 0)
					m_InitialHealth = Health;
				Done = m_Threshold ? Health <= m_Threshold : Scenario()->TagAlive(m_Tag) == 0;
				Progress = Done ? 1.f : clamp(static_cast<float>(m_InitialHealth - Health) /
					std::max(1, m_InitialHealth - m_Threshold), 0.f, 1.f);
				if(!Done && Scenario()->IsSecondBoundary())
					BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "Boss health: {}%. Target: {}%.", Health, m_Threshold);
			}
		}
		else
		{
			const auto Pos = Position();
			const auto Participants = GetParticipants();
			const int NearCount = Participants.CountIf([&](CPlayer* pPlayer) { return IsCharacterNear(pPlayer, Pos, m_Radius); });
			const int Required = m_EntireGroup ? Scenario()->RequiredGroupParticipants(Participants.Count()) : 1;
			const bool Near = m_EntireGroup ? (Required > 0 && NearCount >= Required) : NearCount > 0;
			bool Contested = false;
			if(m_Mode == EMode::Defend)
				Scenario()->ForEachTagged(m_Tag, [&](CPlayerBot& Bot) { Contested |= IsCharacterNear(&Bot, Pos, m_Radius); });
			if(Contested && m_ProgressTicks > 0)
				--m_ProgressTicks;
			else if(Near && !Contested)
				++m_ProgressTicks;
			Done = m_ProgressTicks >= m_GoalTicks;
			Progress = static_cast<float>(m_ProgressTicks) / std::max<int64_t>(1, m_GoalTicks);
			if(!Done && Scenario()->IsSecondBoundary())
			{
				const int Percent = static_cast<int>(100 * m_ProgressTicks / m_GoalTicks);
				if(m_Mode == EMode::Escort)
				{
					if(!Near)
					{
						if(m_EntireGroup && Required >= Participants.Count())
							BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "ESCORT PAUSED: bring every player within {} units of the cargo. Route progress: {}%.", m_Radius, Percent);
						else if(m_EntireGroup)
							BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "ESCORT PAUSED: bring at least {} players within {} units of the cargo ({}/{}). Route progress: {}%.", Required, m_Radius, NearCount, Required, Percent);
						else
							BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "ESCORT PAUSED: bring at least one player within {} units of the cargo. Route progress: {}%.", m_Radius, Percent);
					}
					else
						BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "ESCORT: stay inside the moving cargo ring and follow the dotted route. Progress: {}%.", Percent);
				}
				else if(Contested)
					BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "DEFEND BLOCKED: clear enemies from the marked circle. Progress: {}%.", Percent);
				else if(!Near)
				{
					if(m_EntireGroup && Required >= Participants.Count())
						BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "DEFEND: every player must enter the marked circle. Progress: {}%.", Percent);
					else if(m_EntireGroup)
						BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "DEFEND: at least {} players must enter the marked circle ({}/{}). Progress: {}%.", Required, NearCount, Required, Percent);
					else
						BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "DEFEND: at least one player must enter the marked circle. Progress: {}%.", Percent);
				}
				else
					BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "DEFEND: hold the marked circle and keep it clear. Progress: {}%.", Percent);
			}
		}
		m_Marker.Update(Scenario()->GetClientsMask(), Position(), Progress);
		if(Done)
			FinishObjective();
	}

	void OnEndImpl() override { m_Marker.Reset(); }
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
 * @param kill_target (integer or expression) for wave, duration (integer or expression seconds) for survival; both are evaluated once when the objective starts.
 * @param mobs (array): bot_id, level, power, count, boss, Behavior, Debuffs, drops.
 */
class ScenarioDefeatMobsComponent final : public TimedObjectiveComponent, public IEventListener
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
	//! Kill target and duration are evaluated once when the objective starts.
	ScenarioNumberField m_KillTarget {static_cast<int>(NOPE)};
	ScenarioNumberField m_Duration {0};
	int m_KillsMade {};
	int64_t m_TargetTick{};
	std::map<int, int> m_SpawnedBotIds {};
	ScenarioMobSpawn m_Spawn;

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
			const auto* pBot = Scenario()->FindScenarioMob(Entry.first, Entry.second);
			return !pBot || pBot->IsMarkedForDestroy();
		});
	}

public:
	explicit ScenarioDefeatMobsComponent(const nlohmann::json& j) : m_Spawn(j)
	{
		InitObjectiveFields(j);
		m_Mode = ParseMode(j.value("mode", ""));
		m_KillTarget = ParseNumberField(j, "kill_target", static_cast<int>(NOPE));
		m_Duration = ParseNumberField(j, "duration", 0);
		m_ListenerScope.Init(this, IEventListener::CharacterDeath);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "defeat_mobs";

private:
	void StartObjective() override
	{
		if(m_Mode == EMode::Survival)
		{
			const int Duration = std::max(0, EvalNumberField(m_Duration));
			m_TargetTick = Server() ? Deadline(Server()->Tick(), Server()->TickSpeed(), Duration) : 0;
			m_Spawn.SpawnMobs(*Scenario());
			return;
		}

		m_ListenerScope.Register();
		m_SpawnedBotIds.clear();
		m_KillsMade = 0;
		m_TargetKills = EvalNumberField(m_KillTarget);
		m_Spawn.SpawnMobs(*Scenario(), [this](const CPlayerBot& Bot)
		{
			m_SpawnedBotIds.insert_or_assign(Bot.GetCID(), Bot.GetBotMobID());
		});
		if(m_Mode == EMode::Wave && m_TargetKills <= 0)
			m_TargetKills = static_cast<int>(m_SpawnedBotIds.size());
	}

	void OnCharacterDeath(CPlayer* pVictim, CPlayer* pKiller, int Weapon) override
	{
		if(!pVictim)
			return;
		const auto It = m_SpawnedBotIds.find(pVictim->GetCID());
		if(It == m_SpawnedBotIds.end() || Scenario()->FindScenarioMob(It->first, It->second) != pVictim)
			return;

		if(m_Mode == EMode::Annihilation)
		{
			const auto [ClientID, MobID] = *It;
			m_SpawnedBotIds.erase(It);
			Scenario()->DespawnScenarioMob(ClientID, MobID, false);
			return;
		}

		if(m_Mode == EMode::Wave)
			++m_KillsMade;
	}

	void TickObjective() override
	{
		if(m_Mode != EMode::Survival)
			PruneVanishedMobs();
		const bool ShouldBroadcast = Scenario()->IsSecondBoundary();
		bool ShouldFinish = false;

		switch(m_Mode)
		{
			case EMode::Annihilation:
				ShouldFinish = m_SpawnedBotIds.empty();
				if(ShouldBroadcast && !ShouldFinish)
					BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "Defeat the remaining enemies ({} left).", m_SpawnedBotIds.size());
				break;

			case EMode::Wave:
				ShouldFinish = (m_TargetKills <= 0) || (m_KillsMade >= m_TargetKills);
				if(ShouldBroadcast && !ShouldFinish)
					BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "Defeat the wave ({}/{}).", m_KillsMade, m_TargetKills);
				break;

			case EMode::Survival:
			{
				ShouldFinish = !Server() || Server()->Tick() >= m_TargetTick;
				if(ShouldBroadcast && !ShouldFinish)
					BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "Survive for {} more seconds.", SecondsUntil(m_TargetTick));
				break;
			}
		}

		if(ShouldFinish)
			FinishObjective();
	}

	void OnEndImpl() override
	{
		m_ListenerScope.Unregister();
		m_SpawnedBotIds.clear();
	}
};

// -------------------------------------------------------
// Ranked ending
// -------------------------------------------------------

/**
 * @class ScenarioRankEndingComponent
 * @brief Ends the scenario by score: reads a variable and jumps to the ending step its
 * value meets.
 *
 * The component samples the score once, when the step starts (like `branch_random` and
 * `branch_variable`): the scenario author has to make sure the score variable is final by
 * then. The highest `min_score` the value meets wins; the rank index (0-based) is stored
 * into `result_variable` and the scenario jumps to the rank's `step_id`.
 *
 * JSON fields:
 * @param score_variable (string): variable holding the score (default "score").
 * @param ranks (array, 1+): each rank is `{min_score, step_id, label}`:
 *   `min_score` — the score has to be at least this value,
 *   `step_id` — ending step to jump to when this rank wins,
 *   `label` — optional name of the rank (for the editor and the guide).
 * @param result_variable (string): optional variable the winning rank index is stored into.
 * @param default_step_id (string): optional step to jump to when no rank matches.
 */
class ScenarioRankEndingComponent final : public StepComponent
{
	struct Rank
	{
		int m_MinScore {};
		StepId m_StepId {};
		std::string m_Label;
	};
	std::string m_ScoreVariable { "score" };
	std::vector<Rank> m_vRanks;
	std::string m_ResultVariable;
	StepId m_DefaultStepId {};

public:
	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "rank_ending";

	explicit ScenarioRankEndingComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_ScoreVariable = j.value("score_variable", std::string("score"));
		m_ResultVariable = j.value("result_variable", std::string());
		m_DefaultStepId = j.value("default_step_id", StepId {});

		const auto Ranks = j.find("ranks");
		if(Ranks == j.end() || !Ranks->is_array() || Ranks->empty())
			throw std::invalid_argument("ranks must be a non-empty array");
		for(const auto& RankJson : *Ranks)
		{
			if(!RankJson.is_object())
				throw std::invalid_argument("each rank must be an object");
			Rank Rank {};
			Rank.m_MinScore = RankJson.value("min_score", 0);
			Rank.m_StepId = RankJson.value("step_id", StepId {});
			Rank.m_Label = RankJson.value("label", std::string());
			if(Rank.m_StepId.empty())
				throw std::invalid_argument("each rank needs a step_id");
			m_vRanks.push_back(std::move(Rank));
		}
	}

private:
	void OnStartImpl() override
	{
		const int Score = Scenario()->GetVariable(m_ScoreVariable);

		// the highest threshold the score meets wins; ties keep the blueprint order
		int BestIndex = -1;
		for(size_t i = 0; i < m_vRanks.size(); ++i)
		{
			if(Score >= m_vRanks[i].m_MinScore)
				BestIndex = static_cast<int>(i);
		}

		if(BestIndex >= 0)
		{
			if(!m_ResultVariable.empty())
				Scenario()->SetVariable(m_ResultVariable, BestIndex);
			FinishBranch(m_vRanks[BestIndex].m_StepId);
			return;
		}

		if(!m_DefaultStepId.empty())
			FinishBranch(m_DefaultStepId);
		else
			Finish();
	}
};

// -------------------------------------------------------
// Capture point
// -------------------------------------------------------

/**
 * @class ActivatePointComponent
 * @brief A capture point: one participant or the whole group stands in the area for N seconds.
 *
 * The capture uses only the participants of the run (see ScenarioBase), so one class serves a
 * tutorial, a dungeon and a world event: `entire_group` decides whether one participant or all
 * of them have to hold the point.
 *
 * JSON fields: position (vec2), entire_group (bool), duration (int seconds), action_text (string).
 */
class ActivatePointComponent final : public TimedObjectiveComponent
{
	static constexpr float CAPTURE_RADIUS = 128.f;
	static constexpr int PROGRESS_UPDATES_PER_SECOND = 5;

	vec2 m_Position {};
	int m_Duration {};
	int64_t m_TargetTick{};
	int m_ActivationTick{ -1 };
	std::string m_ActionText {};

	void AnnounceCaptureProgress() const
	{
		const int TickSpeed = Server()->TickSpeed();
		const int64_t TicksLeft = m_TargetTick - Server()->Tick();
		const int SecLeft = static_cast<int>(TicksLeft / TickSpeed);
		const int CentiSecLeft = static_cast<int>((TicksLeft % TickSpeed) * 100 / TickSpeed);

		// the bar counts from the moment the capture started, not from the server start
		const auto Progress = translate_to_percent(m_TargetTick - m_ActivationTick, int64_t(Server()->Tick()) - m_ActivationTick);

		char aTimeFormat[32] {};
		str_format(aTimeFormat, sizeof(aTimeFormat), "%d.%.2ds", SecLeft, CentiSecLeft);
		const std::string ProgressBar = mystd::string::progressBar(100, static_cast<int>(Progress), 10, "\u25B0", "\u25B1");
		const auto ActionText = Scenario()->ExpandVariables(m_ActionText);
		BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "{}\n{~}  {~}", ActionText, aTimeFormat, ProgressBar);
	}

	bool IsConditionMet(const ScenarioParticipants& Participants) const
	{
		return MatchesParticipants(Participants, [this](CPlayer* pPlayer)
		{
			return IsCharacterNear(pPlayer, m_Position, CAPTURE_RADIUS);
		});
	}

public:
	explicit ActivatePointComponent(const nlohmann::json& j)
	{
		InitObjectiveFields(j);
		m_Position = j.value("position", vec2 {});
		m_Duration = j.value("duration", 0);
		m_ActionText = j.value("action_text", "Activating Point");
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "activate_point";

private:
	void StartObjective() override
	{
		m_ActivationTick = -1;
	}

	void TickObjective() override
	{
		const int TickSpeed = Server()->TickSpeed();

		if(Scenario()->IsHalfSecondBoundary())
			GS()->CreateHammerHit(m_Position, Scenario()->GetClientsMask());

		if(!IsConditionMet(GetParticipants()))
		{
			// losing the point cancels the capture, the group has to start over
			if (m_ActivationTick >= 0)
			{
				m_ActivationTick = -1;
				BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "Capture interrupted. Return to the marked point.");
			}
			else if(Scenario()->IsSecondBoundary())
			{
				const auto Participants = GetParticipants();
				const int Required = Scenario()->RequiredGroupParticipants(Participants.Count());
				if(m_EntireGroup && Required < Participants.Count())
					BroadcastObjectiveProgress(ObjectiveSecondsLeft(), "Gather at the marked point: {} participants required.", Required);
				else
					BroadcastObjectiveProgress(ObjectiveSecondsLeft(), m_EntireGroup ? "Gather at the marked point." : "Reach the marked point.");
			}

			return;
		}

		if(m_Duration <= 0)
		{
			FinishObjective();
			return;
		}

		const bool Starting = m_ActivationTick < 0;
		if(Starting)
		{
			m_ActivationTick = Server()->Tick();
			m_TargetTick = Deadline(m_ActivationTick, TickSpeed, m_Duration);
		}

		if(Server()->Tick() >= m_TargetTick)
		{
			FinishObjective();
			return;
		}

		if(Starting || Scenario()->IsTickOf(PROGRESS_UPDATES_PER_SECOND))
			AnnounceCaptureProgress();
	}
};

#endif
