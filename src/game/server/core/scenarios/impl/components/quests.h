#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_QUESTS_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_QUESTS_H

#include <scenarios/base/scenario_base.h>

#include <game/server/player.h>

#include "condition_branch.h"
#include "player_aware.h"

/**
 * @file quests.h
 * @brief Components that act on player quests: accept/reset and wait for a quest state.
 */

/**
 * @class ScenarioQuestActionComponent
 * @brief Accepts or resets a quest for every participant.
 */
class ScenarioQuestActionComponent final : public PlayerAwareComponent
{
	enum class EAction { Reset, Accept };

	int m_QuestID {};
	EAction m_Action { EAction::Reset };

public:
	explicit ScenarioQuestActionComponent(const nlohmann::json& j)
	{
		InitCommonFields(j);
		m_QuestID = j.value("quest_id", -1);
		m_Action = j.value("action", "reset") == "accept" ? EAction::Accept : EAction::Reset;
	}

	//! JSON `type` of this component in a scenario blueprint.
	static constexpr std::string_view Name = "quest_action";

private:
	void OnStartImpl() override
	{
		if(m_QuestID <= 0)
		{
			Finish();
			return;
		}

		ForEachScenarioPlayer([this](CPlayer* pPlayer)
		{
			auto* pQuest = pPlayer->GetQuest(m_QuestID);
			if(!pQuest)
				return;

			if(m_Action == EAction::Reset)
			{
				pQuest->Reset();
				return;
			}

			if(pQuest->IsAccepted())
				pQuest->Reset();
			pQuest->Accept();
		});
		Finish();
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

#endif
