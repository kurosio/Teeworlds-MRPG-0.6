#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_CONDITION_BRANCH_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_CONDITION_BRANCH_H

#include <scenarios/base/scenario_base.h>

#include <game/server/player.h>

#include "player_aware.h"

/**
 * @class ConditionBranchComponent
 * @brief Adds optional dynamic branching + timeout to "gate" style conditions.
 *
 * Editor counterpart: the `pass_step_id`, `timeout`, `fail_step_id` fields exposed
 * on condition components in the scenario editor (dynamic_condition, quest_condition,
 * condition_movement). All of them are OPTIONAL and fully backward compatible:
 *
 *  - pass_step_id (string): when the condition is satisfied, jump to this step
 *    instead of simply continuing the current step. Empty -> normal continuation.
 *  - timeout (int, seconds): if > 0, the condition gives up after this many seconds.
 *  - fail_step_id (string): step to jump to when the timeout expires. Empty -> the
 *    component simply finishes (the step continues as usual) once time runs out.
 *
 * Components derive from this mixin and implement EvaluateCondition() for the participant
 * list the runner hands in: the list is fetched once per tick instead of once per check.
 * They must call StartBranchTimer() from OnStartImpl() and TickBranch() from OnActiveImpl().
 */
template<typename T>
class ConditionBranchComponent : public PlayerAwareComponent<T>
{
protected:
	StepId m_PassStepId {};
	StepId m_FailStepId {};
	int m_TimeoutSeconds { 0 };
	int64_t m_TimeoutTick { 0 };

	void InitBranchFields(const nlohmann::json& j)
	{
		m_PassStepId = j.value("pass_step_id", StepId {});
		m_FailStepId = j.value("fail_step_id", StepId {});
		m_TimeoutSeconds = std::max(0, j.value("timeout", 0));
	}

	void StartBranchTimer()
	{
		m_TimeoutTick = (m_TimeoutSeconds > 0)
			? int64_t(this->Server()->Tick()) + int64_t(m_TimeoutSeconds) * this->Server()->TickSpeed()
			: 0;
	}

	// Seconds left before the timeout (negative means "no timeout configured").
	int GetTimeoutSecondsLeft() const
	{
		if(m_TimeoutSeconds <= 0)
			return -1;

		return static_cast<int>(std::max<int64_t>(0, (m_TimeoutTick - this->Server()->Tick()) / this->Server()->TickSpeed()));
	}

	bool IsTimedOut() const
	{
		return m_TimeoutSeconds > 0 && this->Server()->Tick() >= m_TimeoutTick;
	}

	// Finish on success: optionally branch to pass_step_id.
	void FinishPassed()
	{
		if(!m_PassStepId.empty())
			this->m_NextStepId = m_PassStepId;

		this->Finish();
	}

	// Finish on timeout: optionally branch to fail_step_id.
	void FinishTimedOut()
	{
		if(!m_FailStepId.empty())
			this->m_NextStepId = m_FailStepId;

		this->Finish();
	}

	//! Derived classes implement the actual condition test for the given participant list.
	virtual bool EvaluateCondition(const std::vector<CPlayer*>& vpPlayers) const = 0;

	//! Runs one evaluation tick. Returns true when the component finished.
	bool TickBranch(const std::vector<CPlayer*>& vpPlayers)
	{
		if(EvaluateCondition(vpPlayers))
		{
			FinishPassed();
			return true;
		}

		if(IsTimedOut())
		{
			FinishTimedOut();
			return true;
		}

		return false;
	}
};

#endif
