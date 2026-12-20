#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_H

#include <base/types.h>

#include <optional>
#include <string_view>

class ScenarioBase;
class CGS;
class IServer;

/**
 * @file component.h
 * @brief The two building blocks of a scenario step: the component interface and its typed base.
 *
 * @par From JSON to code
 * A blueprint step is a list of components, each one named by its JSON `type`:
 * @code{.json}
 * "steps": [ { "id": "intro", "components": [
 *     { "type": "message",  "mode": "chat", "text": "Hello" },
 *     { "type": "teleport", "position": { "x": 100, "y": 200 } } ] } ]
 * @endcode
 * Every `type` maps to exactly one class under
 * `game/server/core/scenarios/impl/components/` (the file layout is listed in default.h).
 * The class reads its fields in the constructor and exposes the JSON name as a
 * `static constexpr std::string_view Name`, so a component and its blueprint name are always
 * readable side by side. See component_registry.h for creation and scenario_step.h for the
 * lifecycle.
 *
 * @par Lifecycle
 * @code
 * AttachTo(scenario)          // once, by the registry, before the step starts
 * OnStart()                   // step starts (or the component becomes active in "sequential")
 * OnActive()                  // every server tick while the component is active
 * OnEnd()                     // step ends, component finished or the scenario stopped
 * @endcode
 *
 * A component reports progress with Finish(). On the same tick it may point the runner to a
 * different step through m_NextStepId (see branch_random and the condition gates).
 */
class IStepComponent
{
public:
	virtual ~IStepComponent() = default;

	/**
	 * @brief Binds the scenario this component lives in.
	 *
	 * Called once by the registry, right after construction and before any other hook.
	 */
	virtual void AttachTo(ScenarioBase* pScenario) { (void)pScenario; }

	/**
	 * @brief Whether the attached scenario is of a kind this component can drive.
	 *
	 * A blueprint may be opened by a scenario it was not written for (a player objective
	 * inside a dungeon, for instance). The registry drops the component with a log line
	 * instead of handing it a null scenario.
	 */
	virtual bool SupportsScenario() const { return true; }

	virtual void OnStart() { }
	virtual void OnActive() { }
	virtual void OnEnd() { }

	//! True once the component did its job and its optional `execution_time` delay ran out.
	virtual bool IsFinished() const noexcept { return true; }

	//! Step to jump to instead of the next blueprint step, when the component asks for it.
	virtual std::optional<StepId> GetNextStepId() const { return std::nullopt; }
};

/**
 * @class StepComponent
 * @brief Base of every component that talks to its scenario.
 *
 * @tparam TScenario Scenario kind the component works with: `CUniversalScenario`,
 *         `CDungeonScenario`, `CWorldScenario`, `GroupScenarioBase`, ... Components that
 *         work with any scenario kind derive from PlayerAwareComponent instead.
 *
 * The base does the plumbing, so a component only declares its fields, its JSON name and the
 * hooks it needs:
 * @code
 * class MyGroupComponent final : public StepComponent<GroupScenarioBase>
 * {
 *     int m_Value {};
 *
 * public:
 *     explicit MyGroupComponent(const nlohmann::json& j)
 *     {
 *         InitCommonFields(j);          // `execution_time` and `next_step_id`, both optional
 *         m_Value = j.value("value", 0);
 *     }
 *     static constexpr std::string_view Name = "my_group_component";
 *
 * private:
 *     void OnStartImpl() override { Scenario()->SetGroupLives(m_Value); Finish(); }
 * };
 * @endcode
 *
 * Conventions used by every component:
 *  - `Scenario()` returns `TScenario*` and is never null for a component the registry accepted;
 *  - `GS()` / `Server()` shorten the two most used server calls;
 *  - `Finish()` marks the component done, `IsFinished()` is what the step runner polls;
 *  - `InitCommonFields()` must be called by the constructor, it reads the shared fields.
 */
template<typename TScenario>
class StepComponent : public IStepComponent
{
	//! Delay from the optional `execution_time` field: OnActive is not called while it lasts.
	int m_StartExecutionTimeTick {};
	std::optional<StepId> m_ConfiguredNextStepId {};

protected:
	TScenario* m_pScenario {};
	bool m_bIsFinished {};
	std::optional<StepId> m_NextStepId {};
	int m_ExecutionTimeTick {};

	TScenario* Scenario() const { return m_pScenario; }
	CGS* GS() const { return m_pScenario ? m_pScenario->GS() : nullptr; }
	IServer* Server() const { return m_pScenario ? m_pScenario->Server() : nullptr; }

	virtual void OnStartImpl() { }
	virtual void OnActiveImpl() { }
	virtual void OnEndImpl() { }

	//! Marks the component as done: the step runner may end it (and the step) from now on.
	void Finish() { m_bIsFinished = true; }

	/**
	 * @brief Reads the fields every component shares.
	 *
	 * `execution_time` (ticks): delay the active phase; `next_step_id` (string): default
	 * branch target. Both are optional, a blueprint without them behaves as before.
	 */
	void InitCommonFields(const nlohmann::json& j)
	{
		if(j.contains("execution_time"))
			m_StartExecutionTimeTick = j.value("execution_time", 0);

		m_ExecutionTimeTick = m_StartExecutionTimeTick;

		if(j.contains("next_step_id"))
			m_ConfiguredNextStepId = j.value("next_step_id", "");
	}

public:
	StepComponent() = default;
	explicit StepComponent(const nlohmann::json& /*j*/) { }

	void AttachTo(ScenarioBase* pScenario) override
	{
		m_pScenario = dynamic_cast<TScenario*>(pScenario);
	}

	bool SupportsScenario() const override
	{
		return m_pScenario != nullptr;
	}

	void OnStart() final
	{
		m_ExecutionTimeTick = m_StartExecutionTimeTick;
		m_NextStepId = m_ConfiguredNextStepId;
		m_bIsFinished = false;
		OnStartImpl();
	}

	void OnActive() final
	{
		if(m_ExecutionTimeTick > 0)
			m_ExecutionTimeTick--;

		if(IsFinished())
			return;

		OnActiveImpl();
	}

	void OnEnd() final
	{
		OnEndImpl();
	}

	//! Ticks left before the active phase starts (`execution_time`, 0 = no delay).
	int GetExecutionTimeTick() const noexcept { return m_ExecutionTimeTick; }

	bool IsFinished() const noexcept override
	{
		return m_ExecutionTimeTick <= 0 && m_bIsFinished;
	}

	std::optional<StepId> GetNextStepId() const override
	{
		return IsFinished() ? m_NextStepId : std::nullopt;
	}
};

#endif
