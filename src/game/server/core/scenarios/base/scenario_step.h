#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_STEP_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_STEP_H

#include "component.h"

#include <algorithm>

#include <memory>
#include <optional>
#include <string>
#include <vector>

class ScenarioBase;
class CGS;
class IServer;

/**
 * @file scenario_step.h
 * @brief One step of a scenario blueprint and the component lifecycle it owns.
 *
 * A step answers three questions and nothing else:
 *  - which components belong to it (built from its JSON),
 *  - when it is completed (its `completion_logic` plus the optional `delay` timer),
 *  - where the scenario goes next (a component branch, otherwise the next step in order).
 *
 * ScenarioBase only moves between steps; all per-step bookkeeping lives here.
 *
 * Timing rule, in one place: `delay` is an additional requirement, never an alternative. A
 * step ends when its `completion_logic` is satisfied, and — if the blueprint sets a delay —
 * not before that many ticks have passed.
 */
class ScenarioStep
{
public:
	ScenarioStep(StepId ID, std::string Message, int DelayTicks);

	// --- identity ---------------------------------------------------------------------

	const StepId& GetID() const noexcept { return m_ID; }
	//! Text broadcast to the participants once per second while the step runs.
	const std::string& GetMessage() const noexcept { return m_Message; }
	size_t GetComponentCount() const noexcept { return m_vComponents.size(); }
	StepCompletionLogic GetCompletionLogic() const noexcept { return m_CompletionLogic; }
	bool IsSequential() const noexcept { return m_CompletionLogic == StepCompletionLogic::SEQUENTIAL; }

	// --- building (before the scenario starts) ----------------------------------------

	//! Binds the step to its scenario; ScenarioBase::AddStep() calls it.
	void AttachTo(ScenarioBase* pScenario) noexcept { m_pScenario = pScenario; }
	//! Builds the components of the step from its blueprint JSON (`completion_logic` + `components`).
	void Setup(const nlohmann::json& StepJson);
	void AddComponent(std::unique_ptr<IStepComponent> pComponent);

	// --- running ----------------------------------------------------------------------

	//! Starts (or restarts) the step: resets the delay timer and calls OnStart.
	void Start();
	//! One server tick: broadcasts the step message and calls OnActive on the active components.
	void Tick();
	//! Calls OnEnd for the components that were started (a finished step or a stopped scenario).
	void End();

	//! Whether the completion rule of the step is satisfied (condition and/or delay timer).
	bool IsCompleted() const;
	//! Step a component asks to jump to, if any (`branch_random`, condition gates).
	std::optional<StepId> GetBranchTarget() const;

	// --- phase subroutines -----------------------------------------------------------

	//! `call_step_id` of the blueprint: the step the scenario jumps into when this step
	//! completes, running it as a subroutine.
	const StepId& GetCallStepId() const noexcept { return m_CallStepId; }
	//! True while this step runs as a subroutine body (entered through another step's
	//! `call_step_id`): it returns to the caller instead of continuing in order.
	bool IsPhaseBody() const noexcept { return m_IsPhaseBody; }
	//! Marks the step as a subroutine body; ScenarioBase::AdvanceStep() calls it when it
	//! jumps into the step through a `call_step_id`.
	void SetPhaseBody(bool IsBody) noexcept { m_IsPhaseBody = IsBody; }

private:
	friend class ScenarioBase;
	size_t m_OrderIndex {};

	//! Component whose turn it is in "sequential" mode, nullptr when there is none left.
	IStepComponent* GetActiveComponent() const;
	/**
	 * @brief Visits the components the lifecycle hook belongs to.
	 *
	 * "all_of"/"any_of" steps run every component, a "sequential" step only the one whose turn
	 * it is, so Start/Tick/End share this one rule instead of repeating the branch three times.
	 */
	template<typename F>
	void ForEachRunningComponent(F&& Func)
	{
		if(m_CompletionLogic != StepCompletionLogic::SEQUENTIAL)
		{
			const size_t Count = m_CompletionLogic == StepCompletionLogic::ANY_OF
				? std::min(m_StartedComponentCount, m_vComponents.size())
				: m_vComponents.size();
			for(size_t Index = 0; Index < Count; ++Index)
				Func(m_vComponents[Index]);

			return;
		}

		if(IStepComponent* pComponent = GetActiveComponent())
			Func(pComponent);
	}

	//! Ends the finished component of a "sequential" step and starts the next one.
	void AdvanceSequentialComponent();

	bool IsConditionMet() const;
	bool IsTimerElapsed() const;
	void BroadcastMessage() const;

	ScenarioBase* m_pScenario {};
	StepId m_ID {};
	std::vector<std::unique_ptr<IStepComponent>> m_vComponents {};
	StepCompletionLogic m_CompletionLogic { StepCompletionLogic::ALL_OF };
	std::string m_Message {};
	//! `delay` of the blueprint in ticks, -1 when the step has no timer.
	int m_DelayTicks { -1 };
	int m_StartTick {};
	ScenarioNumberField m_Timeout {};
	StepId m_TimeoutStepId {};
	int64_t m_TimeoutTick {};
	bool m_ChainImmediate {};
	std::optional<StepId> m_ImmediateTarget;
	size_t m_ActiveComponentIndex { 0 };
	//! Number of components whose OnStart hook ran in any_of mode.
	size_t m_StartedComponentCount {};
	//! `call_step_id` of the blueprint: when the step completes, the scenario jumps into this
	//! step as a subroutine and returns to the step's own successor once it finishes.
	StepId m_CallStepId {};
	//! True while the step runs as a subroutine body (entered through another step's
	//! `call_step_id`); such a step returns to the caller instead of continuing in order.
	bool m_IsPhaseBody { false };
};

#endif
