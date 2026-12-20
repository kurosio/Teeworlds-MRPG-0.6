#ifndef GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_BASE_H
#define GAME_SERVER_CORE_SCENARIOS_IMPL_COMPONENTS_BASE_H

#include <scenarios/base/scenario_base.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>

/**
 * @file base.h
 * @brief The bases a scenario component derives from. No JSON `type` lives here.
 *
 * This is the starting point for a new component: pick a base, then put the class into
 * actions.h ("does something and ends") or conditions.h ("waits for something and decides
 * when the step continues"). Both files are organised by kind of component, not by one file
 * per component, and default.cpp registers a new class with a single line.
 *
 *  - PlayerAwareComponent    — participants of any scenario kind (player, group, world);
 *  - ConditionBranchComponent — the same, plus pass_step_id / timeout / fail_step_id.
 */

/**
 * @class PlayerAwareComponent
 * @brief Base of every scenario component: scenario access plus the participants of the run.
 *
 * Every component derives from this class, in every scenario kind — the type of the scenario
 * is never part of a component's type, the scenario answers everything kind specific itself
 * (participants, doors, lives, flags, completion). The helpers below are the only way a
 * component should reach the players: the scenario decides who participates, so the same
 * component serves a tutorial, a dungeon and a world.
 *
 * @code
 * class ScenarioWaitComponent final : public PlayerAwareComponent
 * {
 *     ...
 *     void OnActiveImpl() override { Finish(); }
 * };
 * @endcode
 *
 * Iteration helpers are templates on purpose: the lambdas stay inline, and a per-tick loop
 * neither builds a player vector nor pays the std::function indirection. Use GetPlayers()
 * only when the list itself is needed (counting, std::all_of / std::any_of).
 */
class PlayerAwareComponent : public StepComponent
{
protected:
	//! Participants as a list. Allocates; prefer ForEachScenarioPlayer() in per-tick code.
	std::vector<CPlayer*> GetPlayers() const
	{
		const ScenarioBase* pScenario = Scenario();
		return pScenario ? pScenario->GetPlayers() : std::vector<CPlayer*>();
	}

	//! Visits every participant that is currently connected. No allocation.
	template<typename F>
	void ForEachScenarioPlayer(F&& Func) const
	{
		const ScenarioBase* pScenario = Scenario();
		if(!pScenario)
			return;

		CGS* pGS = pScenario->GS();
		if(!pGS)
			return;

		pScenario->ForEachClientID([&Func, pGS](int ClientID)
		{
			if(CPlayer* pPlayer = pGS->GetPlayer(ClientID))
				Func(pPlayer);
		});
	}

	//! Visits the client ids of the participants (for broadcasts that do not need a player).
	template<typename F>
	void ForEachScenarioClientID(F&& Func) const
	{
		if(const ScenarioBase* pScenario = Scenario())
			pScenario->ForEachClientID(Func);
	}
};

// -------------------------------------------------------
// Condition with branches
// -------------------------------------------------------

/**
 * @class ConditionBranchComponent
 * @brief Base of the "gate" components: they hold the step until a condition is met.
 *
 * The three optional JSON fields are shared by every gate, so they are implemented once:
 *
 * | field          | meaning                                                        |
 * | -------------- | -------------------------------------------------------------- |
 * | `pass_step_id` | step to jump to when the condition is met (default: next step)  |
 * | `timeout`      | seconds before the gate gives up (default: wait forever)        |
 * | `fail_step_id` | step to jump to when the timeout expires (default: next step)    |
 *
 * A concrete gate writes only the condition itself:
 * @code
 * class ScenarioQuestConditionComponent final : public ConditionBranchComponent
 * {
 * protected:
 *     bool EvaluateCondition(const std::vector<CPlayer*>& vpPlayers) const override;
 *
 * private:
 *     void OnStartImpl() override { StartBranchTimer(); }
 *     void OnActiveImpl() override { TickBranch(GetPlayers()); }
 * };
 * @endcode
 *
 * The participant list is passed in, so one tick fetches it once and reuses it for the
 * condition, the timeout and the progress text.
 */
class ConditionBranchComponent : public PlayerAwareComponent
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

	//! Arms the timeout; call it from OnStartImpl().
	void StartBranchTimer()
	{
		const IServer* pServer = Server();
		const int64_t Tick = pServer ? pServer->Tick() : 0;
		m_TimeoutTick = (m_TimeoutSeconds > 0 && pServer)
			? Tick + int64_t(m_TimeoutSeconds) * pServer->TickSpeed()
			: 0;
	}

	//! Seconds left before the gate gives up; -1 when no timeout is configured.
	int GetTimeoutSecondsLeft() const
	{
		if(m_TimeoutSeconds <= 0)
			return -1;

		const IServer* pServer = Server();
		const int64_t Tick = pServer ? pServer->Tick() : 0;
		const int TickSpeed = pServer ? std::max(1, pServer->TickSpeed()) : 1;
		return static_cast<int>(std::max<int64_t>(0, (m_TimeoutTick - Tick) / TickSpeed));
	}

	bool IsTimedOut() const
	{
		if(m_TimeoutSeconds <= 0)
			return false;

		const IServer* pServer = Server();
		return pServer && pServer->Tick() >= m_TimeoutTick;
	}

	//! Ends the gate as passed, optionally jumping to `pass_step_id`.
	void FinishPassed()
	{
		if(!m_PassStepId.empty())
			m_NextStepId = m_PassStepId;

		Finish();
	}

	//! Ends the gate as timed out, optionally jumping to `fail_step_id`.
	void FinishTimedOut()
	{
		if(!m_FailStepId.empty())
			m_NextStepId = m_FailStepId;

		Finish();
	}

	//! The condition itself, evaluated for the given participants.
	virtual bool EvaluateCondition(const std::vector<CPlayer*>& vpPlayers) const = 0;

	//! Evaluates the condition and the timeout for one tick. Returns true when the gate ended.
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
