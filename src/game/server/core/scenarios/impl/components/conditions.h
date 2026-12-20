#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_CONDITIONS_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_CONDITIONS_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/base/scenario_base_player.h>

#include <game/server/core/tools/event_listener.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include "base.h"

/**
 * @file conditions.h
 * @brief Components that wait: they watch the players and decide whether the step continues.
 *
 * The step stays active while they are not satisfied; `Finish()` or `m_NextStepId` is the only
 * thing that moves the scenario forward. Timers, conditions with branches and gates (chat,
 * items) are all "wait for something" components, so they share this file.
 *
 * A component that owns a goal in the world (markers, item drops, mob waves) belongs to
 * objectives.h; one that acts and ends immediately belongs to actions.h; the bases are in
 * base.h.
 */

// -------------------------------------------------------
// Timers
// -------------------------------------------------------

/**
 * @class ScenarioWaitComponent
 * @brief A simple component that pauses a scenario's progression for a specified duration.
 */
class ScenarioWaitComponent final : public PlayerAwareComponent
{
	int m_Duration {};
	int64_t m_TargetTick {};

public:
	explicit ScenarioWaitComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_Duration = j.value("duration", 0);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "wait";

private:
	void OnStartImpl() override
	{
		m_TargetTick = int64_t(Server()->Tick()) + int64_t(Server()->TickSpeed()) * m_Duration;
	}

	void OnActiveImpl() override
	{
		if(m_Duration <= 0 || Server()->Tick() >= m_TargetTick)
			Finish();
	}
};

// -------------------------------------------------------
// Conditions
// -------------------------------------------------------

/**
 * @class ScenarioDynamicConditionComponent
 * @brief Step gate: compares a scenario counter (players, alive players, items, quest).
 *
 * JSON fields:
 * @param condition_type (string): players_count, alive_players_count, item_count, quest_state.
 * @param compare (string): ==, !=, >=, <=, >, <.
 * @param value (int): right-hand value for numeric conditions.
 * @param item_id (int): item id for item_count.
 * @param item_scope (string): any_player, all_players, total for item_count.
 * @param quest_id (int), quest_state (string), step (int), entire_group (bool): quest condition fields.
 * @param invert (bool): invert final result.
 *
 * Dynamic branching (optional, see ConditionBranchComponent):
 * @param pass_step_id (string): jump here when the condition is satisfied.
 * @param timeout (int seconds): give up after N seconds (0 = wait forever).
 * @param fail_step_id (string): jump here on timeout.
 */
class ScenarioDynamicConditionComponent final : public ConditionBranchComponent
{
	enum class EConditionType
	{
		PlayersCount,
		AlivePlayersCount,
		ItemCount,
		QuestState,
	};

	enum class ECompare
	{
		Equal,
		NotEqual,
		Greater,
		GreaterOrEqual,
		Less,
		LessOrEqual,
	};

	enum class EItemScope
	{
		AnyPlayer,
		AllPlayers,
		Total,
	};

	enum class EQuestState
	{
		Accepted,
		Finished,
		StepFinished,
	};

	EConditionType m_ConditionType { EConditionType::PlayersCount };
	ECompare m_Compare { ECompare::GreaterOrEqual };
	EItemScope m_ItemScope { EItemScope::AnyPlayer };
	EQuestState m_QuestState { EQuestState::Accepted };
	int m_Value { 1 };
	int m_ItemID { 0 };
	int m_QuestID { -1 };
	int m_Step { 0 };
	bool m_EntireGroup { false };
	bool m_Invert { false };
	bool m_ShowProgress { true };
	bool m_CheckOnce { false };

	static EConditionType ParseConditionType(const std::string& Type)
	{
		if(Type == "alive_players_count")
			return EConditionType::AlivePlayersCount;
		if(Type == "item_count")
			return EConditionType::ItemCount;
		if(Type == "quest_state")
			return EConditionType::QuestState;
		return EConditionType::PlayersCount;
	}

	static ECompare ParseCompare(const std::string& Compare)
	{
		if(Compare == "!=")
			return ECompare::NotEqual;
		if(Compare == ">")
			return ECompare::Greater;
		if(Compare == "<")
			return ECompare::Less;
		if(Compare == "<=")
			return ECompare::LessOrEqual;
		if(Compare == "==" || Compare == "=")
			return ECompare::Equal;
		return ECompare::GreaterOrEqual;
	}

	static EItemScope ParseItemScope(const std::string& Scope)
	{
		if(Scope == "all_players")
			return EItemScope::AllPlayers;
		if(Scope == "total")
			return EItemScope::Total;
		return EItemScope::AnyPlayer;
	}

	static EQuestState ParseQuestState(const std::string& State)
	{
		if(State == "finished")
			return EQuestState::Finished;
		if(State == "step_finished")
			return EQuestState::StepFinished;
		return EQuestState::Accepted;
	}

	bool CompareInt(int Left, int Right) const
	{
		switch(m_Compare)
		{
			case ECompare::Equal: return Left == Right;
			case ECompare::NotEqual: return Left != Right;
			case ECompare::Greater: return Left > Right;
			case ECompare::GreaterOrEqual: return Left >= Right;
			case ECompare::Less: return Left < Right;
			case ECompare::LessOrEqual: return Left <= Right;
		}
		return false;
	}

	int GetPlayerItemCount(CPlayer* pPlayer) const
	{
		if(!pPlayer || m_ItemID <= 0)
			return 0;

		const auto* pItem = pPlayer->GetItem(m_ItemID);
		return pItem ? pItem->GetValue() : 0;
	}

	bool CheckQuest(CPlayer* pPlayer) const
	{
		if(!pPlayer || m_QuestID <= 0)
			return false;

		const auto* pQuest = pPlayer->GetQuest(m_QuestID);
		if(!pQuest)
			return false;

		switch(m_QuestState)
		{
			case EQuestState::Accepted: return pQuest->IsAccepted();
			case EQuestState::Finished: return pQuest->IsCompleted();
			case EQuestState::StepFinished: return pQuest->GetStepPos() > m_Step;
		}
		return false;
	}

	int CountAlivePlayers(const std::vector<CPlayer*>& vpPlayers) const
	{
		return static_cast<int>(std::count_if(vpPlayers.begin(), vpPlayers.end(), [](CPlayer* pPlayer)
		{
			const auto* pChr = pPlayer ? pPlayer->GetCharacter() : nullptr;
			return pChr && pChr->IsAlive();
		}));
	}

	bool EvaluatePlayers(const std::vector<CPlayer*>& vpPlayers) const
	{
		return CompareInt(static_cast<int>(vpPlayers.size()), m_Value);
	}

	bool EvaluateAlivePlayers(const std::vector<CPlayer*>& vpPlayers) const
	{
		return CompareInt(CountAlivePlayers(vpPlayers), m_Value);
	}

	bool EvaluateItems(const std::vector<CPlayer*>& vpPlayers) const
	{
		if(vpPlayers.empty() || m_ItemID <= 0)
			return false;

		if(m_ItemScope == EItemScope::Total)
		{
			int64_t Total = 0;
			for(auto* pPlayer : vpPlayers)
				Total += GetPlayerItemCount(pPlayer);

			return CompareInt(static_cast<int>(std::clamp<int64_t>(Total, INT32_MIN, INT32_MAX)), m_Value);
		}

		auto HasRequiredItems = [this](CPlayer* pPlayer)
		{
			return CompareInt(GetPlayerItemCount(pPlayer), m_Value);
		};

		if(m_ItemScope == EItemScope::AllPlayers)
			return std::all_of(vpPlayers.begin(), vpPlayers.end(), HasRequiredItems);

		return std::any_of(vpPlayers.begin(), vpPlayers.end(), HasRequiredItems);
	}

	bool EvaluateQuests(const std::vector<CPlayer*>& vpPlayers) const
	{
		if(vpPlayers.empty() || m_QuestID <= 0)
			return false;

		auto CompletedQuest = [this](CPlayer* pPlayer)
		{
			return CheckQuest(pPlayer);
		};

		if(m_EntireGroup)
			return std::all_of(vpPlayers.begin(), vpPlayers.end(), CompletedQuest);

		return std::any_of(vpPlayers.begin(), vpPlayers.end(), CompletedQuest);
	}

	void AnnounceProgress() const
	{
		const int SecondsLeft = GetTimeoutSecondsLeft();
		ForEachScenarioPlayer([this, SecondsLeft](CPlayer* pPlayer)
		{
			if(SecondsLeft >= 0)
			{
				GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::GameWarning, Server()->TickSpeed(),
					"Objective: condition is not met yet. Time left: {}s", SecondsLeft);
				return;
			}

			GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::GameWarning, Server()->TickSpeed(),
				"Objective: condition is not met yet.");
		});
	}

protected:
	bool EvaluateCondition(const std::vector<CPlayer*>& vpPlayers) const override
	{
		bool Result = false;
		switch(m_ConditionType)
		{
			case EConditionType::PlayersCount: Result = EvaluatePlayers(vpPlayers); break;
			case EConditionType::AlivePlayersCount: Result = EvaluateAlivePlayers(vpPlayers); break;
			case EConditionType::ItemCount: Result = EvaluateItems(vpPlayers); break;
			case EConditionType::QuestState: Result = EvaluateQuests(vpPlayers); break;
		}

		return m_Invert ? !Result : Result;
	}

public:
	explicit ScenarioDynamicConditionComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		InitBranchFields(j);
		m_ConditionType = ParseConditionType(j.value("condition_type", "players_count"));
		m_Compare = ParseCompare(j.value("compare", ">="));
		m_ItemScope = ParseItemScope(j.value("item_scope", "any_player"));
		m_QuestState = ParseQuestState(j.value("quest_state", j.value("condition", "accepted")));
		m_Value = j.value("value", j.value("required", 1));
		m_ItemID = j.value("item_id", 0);
		m_QuestID = j.value("quest_id", -1);
		m_Step = j.value("step", 0);
		m_EntireGroup = j.value("entire_group", false);
		m_Invert = j.value("invert", false);
		m_ShowProgress = j.value("show_progress", true);
		m_CheckOnce = j.value("check_once", false);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "dynamic_condition";

private:
	void OnStartImpl() override
	{
		StartBranchTimer();
	}

	void OnActiveImpl() override
	{
		const auto vpPlayers = GetPlayers();

		// A one-shot decision chooses the failure path immediately; the default still waits.
		if(m_CheckOnce)
		{
			if(EvaluateCondition(vpPlayers))
				FinishPassed();
			else
				FinishTimedOut();
			return;
		}

		if(TickBranch(vpPlayers))
			return;

		if(m_ShowProgress && Scenario()->IsSecondBoundary())
			AnnounceProgress();
	}
};

/**
 * @class ScenarioMovementConditionComponent
 * @brief A conditional component that finishes only when participants have moved to a designated area.
 *
 * JSON fields:
 * @param position (vec2): The center of the target destination area.
 * @param entire_group (bool): wait for ALL players (true) or ANY player (false).
 *
 * Dynamic branching (optional): pass_step_id, timeout, fail_step_id.
 */
class ScenarioMovementConditionComponent final : public ConditionBranchComponent
{
	static constexpr float ANY_PLAYER_RADIUS = 128.f;
	static constexpr float ENTIRE_GROUP_RADIUS = 256.f;

	vec2 m_Position {};
	bool m_EntireGroup {};

	static bool IsInside(CPlayer* pPlayer, vec2 Position, float Radius)
	{
		const auto* pChr = pPlayer ? pPlayer->GetCharacter() : nullptr;
		return pChr && distance(pChr->GetPos(), Position) < Radius;
	}

	float GetZoneRadius() const
	{
		return m_EntireGroup ? ENTIRE_GROUP_RADIUS : ANY_PLAYER_RADIUS;
	}

	void AnnounceProgress(const std::vector<CPlayer*>& vpPlayers) const
	{
		const float Radius = ENTIRE_GROUP_RADIUS;
		const size_t InZone = std::count_if(vpPlayers.begin(), vpPlayers.end(), [this, Radius](CPlayer* pPlayer)
		{
			return IsInside(pPlayer, m_Position, Radius);
		});
		const int SecondsLeft = GetTimeoutSecondsLeft();

		ForEachScenarioPlayer([this, InZone, Total = vpPlayers.size(), SecondsLeft](CPlayer* pPlayer)
		{
			if(SecondsLeft >= 0)
			{
				GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::GameWarning, Server()->TickSpeed(),
					"Move to the designated area! ({}/{}) Time left: {}s", InZone, Total, SecondsLeft);
				return;
			}

			GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::GameWarning, Server()->TickSpeed(),
				"Move to the designated area! ({}/{})", InZone, Total);
		});
	}

public:
	explicit ScenarioMovementConditionComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		InitBranchFields(j);
		m_Position = j.value("position", vec2 {});
		m_EntireGroup = j.value("entire_group", false);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "condition_movement";

protected:
	bool EvaluateCondition(const std::vector<CPlayer*>& vpPlayers) const override
	{
		if(vpPlayers.empty())
			return false;

		const float Radius = GetZoneRadius();
		auto IsInsideFunc = [this, Radius](CPlayer* pPlayer)
		{
			return IsInside(pPlayer, m_Position, Radius);
		};

		if(m_EntireGroup)
			return std::all_of(vpPlayers.begin(), vpPlayers.end(), IsInsideFunc);

		return std::any_of(vpPlayers.begin(), vpPlayers.end(), IsInsideFunc);
	}

private:
	void OnStartImpl() override
	{
		StartBranchTimer();
	}

	void OnActiveImpl() override
	{
		const auto vpPlayers = GetPlayers();
		if(vpPlayers.empty())
			return;

		// the marker and the progress text are cosmetic, one update per half second is enough
		if(Scenario()->IsHalfSecondBoundary())
			GS()->CreateHammerHit(m_Position, Scenario()->GetClientsMask());

		if(m_EntireGroup && Scenario()->IsSecondBoundary())
			AnnounceProgress(vpPlayers);

		TickBranch(vpPlayers);
	}
};

/**
 * @class ScenarioQuestConditionComponent
 * @brief Waits until a quest reaches a given state for scenario participants.
 *
 * JSON fields:
 * @param quest_id (int), condition (string: accepted/finished/step_finished), step (int), entire_group (bool).
 *
 * Dynamic branching (optional): pass_step_id, timeout, fail_step_id.
 */
class ScenarioQuestConditionComponent final : public ConditionBranchComponent
{
	enum class ECondition { Accepted, Finished, StepFinished };

	int m_QuestID {};
	int m_Step {};
	ECondition m_Condition { ECondition::Accepted };
	bool m_EntireGroup {};

	static ECondition ParseCondition(const std::string& Condition)
	{
		if(Condition == "finished")
			return ECondition::Finished;
		if(Condition == "step_finished")
			return ECondition::StepFinished;
		return ECondition::Accepted;
	}

	bool CheckQuest(CPlayer* pPlayer) const
	{
		const auto* pQuest = pPlayer ? pPlayer->GetQuest(m_QuestID) : nullptr;
		if(!pQuest)
			return false;

		switch(m_Condition)
		{
			case ECondition::Accepted: return pQuest->IsAccepted();
			case ECondition::Finished: return pQuest->IsCompleted();
			case ECondition::StepFinished: return pQuest->GetStepPos() > m_Step;
		}

		return false;
	}

public:
	explicit ScenarioQuestConditionComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		InitBranchFields(j);
		m_QuestID = j.value("quest_id", -1);
		m_Step = j.value("step", -1);
		m_EntireGroup = j.value("entire_group", false);
		m_Condition = ParseCondition(j.value("condition", "accepted"));
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "quest_condition";

protected:
	bool EvaluateCondition(const std::vector<CPlayer*>& vpPlayers) const override
	{
		if(m_QuestID <= 0 || vpPlayers.empty())
			return false;

		auto IsConditionComplete = [this](CPlayer* pPlayer)
		{
			return CheckQuest(pPlayer);
		};

		return m_EntireGroup
			? std::all_of(vpPlayers.begin(), vpPlayers.end(), IsConditionComplete)
			: std::any_of(vpPlayers.begin(), vpPlayers.end(), IsConditionComplete);
	}

private:
	void OnStartImpl() override
	{
		StartBranchTimer();
	}

	void OnActiveImpl() override
	{
		TickBranch(GetPlayers());
	}
};

// -------------------------------------------------------
// Gates
// -------------------------------------------------------

/**
 * @class ScenarioBranchRandomComponent
 * @brief Random branch node (blueprint-style branch with chance).
 *
 * JSON fields:
 * @param chance_percent (int): chance [0..100] to take true_step_id.
 * @param true_step_id (string): step id when random check passes.
 * @param false_step_id (string): step id when random check fails.
 */
class ScenarioBranchRandomComponent final : public PlayerAwareComponent
{
	int m_ChancePercent {};
	StepId m_TrueStepId {};
	StepId m_FalseStepId {};

public:
	explicit ScenarioBranchRandomComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_ChancePercent = clamp(j.value("chance_percent", 50), 0, 100);
		m_TrueStepId = j.value("true_step_id", StepId {});
		m_FalseStepId = j.value("false_step_id", StepId {});
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "branch_random";

private:
	void OnStartImpl() override
	{
		// one roll of the shared RNG instead of a modulo of rand()
		const bool Passed = random_float(100.0f) < static_cast<float>(m_ChancePercent);
		m_NextStepId = Passed ? m_TrueStepId : m_FalseStepId;
		Finish();
	}
};

/**
 * @class ScenarioUseChatComponent
 * @brief A component that requires players to write a specific message in chat to complete the scenario.
 *
 * JSON fields:
 * @param code (string): the exact chat message to write.
 * @param hidden (bool): do not show the objective in the broadcast (default true).
 */
class ScenarioUseChatComponent final : public PlayerAwareComponent, public IEventListener
{
	ScopedEventListener m_ListenerScope {};
	std::string m_ChatCode {};
	bool m_Hidden {};

public:
	explicit ScenarioUseChatComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_ChatCode = j.value("code", "");
		m_Hidden = j.value("hidden", true);
		m_ListenerScope.Init(this, IEventListener::PlayerChat);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "use_chat_code";

private:
	void OnStartImpl() override
	{
		m_ListenerScope.Register();
	}

	void OnActiveImpl() override
	{
		if(m_Hidden || !Scenario()->IsSecondBoundary())
			return;

		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::GameAlert, Server()->TickSpeed(),
				"Objective: Write in the chat '{}'", m_ChatCode);
		});
	}

	void OnPlayerChat(CPlayer* pFrom, const char* pMessage) override
	{
		if(!pFrom || std::string_view(pMessage) != m_ChatCode)
			return;

		// the author has to be a participant: no player list is built for that check
		if(Scenario()->IsParticipant(pFrom->GetCID()))
			Finish();
	}

	void OnEndImpl() override
	{
		m_ListenerScope.Unregister();
	}
};

/**
 * @class UniversalConditionItemComponent
 * @brief Waits until every participant owns a required amount of an item.
 *
 * For a single player that is exactly "the player has the item"; in a dungeon or a world the
 * same component waits for the whole group, so the blueprint does not care which kind it runs
 * in. With `remove` the items are taken from the participants that have them.
 *
 * JSON fields: item_id (int), required (int), remove (bool), show_progress (bool).
 */
class UniversalConditionItemComponent final : public PlayerAwareComponent
{
	int m_ItemID { -1 };
	int m_Required {};
	bool m_Remove {};
	bool m_ShowProgress {};

public:
	explicit UniversalConditionItemComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_ItemID = j.value("item_id", -1);
		// omitted required means "at least one": zero used to finish the step instantly
		m_Required = std::max(1, j.value("required", 0));
		m_Remove = j.value("remove", false);
		m_ShowProgress = j.value("show_progress", false);
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "universal_condition_item";

private:
	void OnActiveImpl() override
	{
		if(m_ItemID < 0)
			return;

		const bool ShowProgress = m_ShowProgress && Scenario()->IsSecondBoundary();
		bool AnyParticipant = false;
		bool EveryParticipantReady = true;

		ForEachScenarioPlayer([this, ShowProgress, &AnyParticipant, &EveryParticipantReady](CPlayer* pPlayer)
		{
			AnyParticipant = true;

			const auto* pItem = pPlayer->GetItem(m_ItemID);
			if(!pItem)
			{
				EveryParticipantReady = false;
				return;
			}

			if(ShowProgress)
			{
				GS()->Broadcast(pPlayer->GetCID(), BroadcastPriority::GameBasicStats, Server()->TickSpeed(),
					"Objective: to get {} ({} of {}).", pItem->Info()->GetName(), pItem->GetValue(), m_Required);
			}

			if(pItem->GetValue() < m_Required)
				EveryParticipantReady = false;
		});

		// nobody to check yet: the step must not complete on an empty participant set
		if(!AnyParticipant || !EveryParticipantReady)
			return;

		if(m_Remove)
			ForEachScenarioPlayer([this](CPlayer* pPlayer)
			{
				if(auto* pItem = pPlayer->GetItem(m_ItemID))
					pItem->Remove(m_Required);
			});

		Finish();
	}
};

#endif
