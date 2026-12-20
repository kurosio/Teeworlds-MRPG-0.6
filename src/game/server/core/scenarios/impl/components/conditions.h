#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_CONDITIONS_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_CONDITIONS_H

#include <scenarios/base/scenario_base.h>

#include <game/server/player.h>

#include "condition_branch.h"
#include "player_aware.h"

/**
 * @file conditions.h
 * @brief "Gate" components that hold a step until its condition is met.
 *
 * Both conditions take the participant list on evaluation, so a tick fetches the
 * participants once and reuses the list for the check, the timeout and the progress text.
 */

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
class ScenarioDynamicConditionComponent final : public ConditionBranchComponent<ScenarioDynamicConditionComponent>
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
		InitBaseJsonField(j);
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
	DECLARE_COMPONENT_NAME("dynamic_condition")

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

		if(m_ShowProgress && Server()->Tick() % Server()->TickSpeed() == 0)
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
class ScenarioMovementConditionComponent final : public ConditionBranchComponent<ScenarioMovementConditionComponent>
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
		InitBaseJsonField(j);
		InitBranchFields(j);
		m_Position = j.value("position", vec2 {});
		m_EntireGroup = j.value("entire_group", false);
	}
	DECLARE_COMPONENT_NAME("condition_movement")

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
		const int HalfSecond = std::max(1, Server()->TickSpeed() / 2);
		if(Server()->Tick() % HalfSecond == 0)
			GS()->CreateHammerHit(m_Position, Scenario()->GetClientsMask());

		if(m_EntireGroup && Server()->Tick() % Server()->TickSpeed() == 0)
			AnnounceProgress(vpPlayers);

		TickBranch(vpPlayers);
	}
};

#endif
