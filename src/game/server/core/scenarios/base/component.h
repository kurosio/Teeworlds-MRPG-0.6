#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_H

#include <base/types.h>

#include <scenarios/base/scenario_kind.h>

#include <memory>
#include "scenario_expr.h"

#include <optional>
#include <variant>
#include <string_view>

using ScenarioNumberField = std::variant<int, CScenarioExpr>;

ScenarioNumberField ParseScenarioNumberField(const nlohmann::json& j, const char* pKey, int Default, bool AllowEventValue = false, bool AllowMobAttackDamage = false);
int EvalScenarioNumberField(const ScenarioNumberField& Field, IScenarioExprContext& Context);

class ScenarioBase;
class CGS;
class IServer;

/**
 * @file component.h
 * @brief The two building blocks of a scenario step: the component interface and its base.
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
 *
 * @par Scenario kind
 * A component is never bound to a scenario class. Whatever it needs from the run — the
 * participants, the doors, the lives, the flags, the respawn point, "the scenario is
 * completed" — it asks ScenarioBase, so the same class serves a single-player scene, a
 * dungeon and a world.
 *
 * @par Who may use it
 * Two masks say where a component may be created, and the registry checks both before the
 * constructor runs:
 *
 * SceneKinds and SceneForms default to all kinds and both forms. The built-in
 * components share these defaults, including those with historical prefixes.
 */
class IStepComponent
{
protected:
	bool m_ImmediateBranch {};

public:
	virtual bool ChainImmediateBranch() const { return false; }
	bool HasImmediateBranch() const { return m_ImmediateBranch; }
	virtual ~IStepComponent() = default;

	/**
	 * @brief Binds the scenario this component lives in.
	 *
	 * Called once by the registry, right after construction and before any other hook.
	 */
	virtual void AttachTo(ScenarioBase* pScenario) { (void)pScenario; }

	virtual void OnStart() { }
	virtual void OnActive() { }
	virtual void OnEnd() { }

	/**
	 * @brief Scenario kinds the component may be created in, as a mask of SceneKind.
	 *
	 * Default is every kind: a universal component works in a tutorial, a dungeon and a world.
	 * A targeted component redefines it with its own kind.
	 */
	static constexpr int SceneKinds = SCENEKIND_ALL;

	/**
	 * @brief Scenario forms the component may be created in, as a mask of ScenarioForm.
	 *
	 * Default is both: a component that works for a participant works for one player and for a
	 * group alike.
	 */
	static constexpr int SceneForms = SCENARIOFORM_ANY;

	//! True once the component did its job and its optional `execution_time` delay ran out.
	virtual bool IsFinished() const noexcept { return true; }

	//! Step to jump to instead of the next blueprint step, when the component asks for it.
	virtual std::optional<StepId> GetNextStepId() const { return std::nullopt; }
};

/**
 * @class StepComponent
 * @brief Base of every step component: scenario access, shared JSON fields, lifecycle plumbing.
 *
 * A component never asks which scenario kind it runs in. Everything kind specific is answered
 * by ScenarioBase (participants, doors, lives, flags, completion), so the same class runs in a
 * single-player scene, a dungeon and a world. There is therefore no template parameter and no
 * type check anywhere: a blueprint that uses a component gets that component.
 *
 * A component declares its fields, its JSON name and the hooks it needs:
 * @code
 * class ScenarioGroupLivesComponent final : public PlayerAwareComponent
 * {
 *     int m_Value {};
 *
 * public:
 *     explicit ScenarioGroupLivesComponent(const nlohmann::json& j)
 *     {
 *         InitCommonFields(j);          // `execution_time` and `next_step_id`, both optional
 *         m_Value = j.value("value", 0);
 *     }
 *     static constexpr std::string_view Name = "group_set_lives";
 *
 * private:
 *     void OnStartImpl() override { Scenario()->SetLives(m_Value); Finish(); }
 * };
 * @endcode
 *
 * Conventions used by every component:
 *  - `Scenario()` returns the scenario the component was created for and is never null;
 *  - `GS()` / `Server()` shorten the two most used server calls;
 *  - `Finish()` marks the component done, `IsFinished()` is what the step runner polls;
 *  - `InitCommonFields()` must be called by the constructor, it reads the shared fields:
 *    `execution_time`, `next_step_id`, `entire_group`.
 *
 * Naming inside the scenario code:
 *  - `m_Value`, `m_Position` — state of the component or of the step;
 *  - `m_pScenario`, `m_pGS` — pointers;
 *  - `m_vMarkers`, `m_vComponents` — containers (vector, set, map);
 *  - `...ID` — identifiers (`ClientID`, `ItemID`, `QuestID`); `StepId` is a type name.
 */
class StepComponent : public IStepComponent
{
	//! The optional `execution_time`: the component keeps its step open at least this many ticks.
	int m_StartExecutionTimeTick {};
	std::optional<StepId> m_ConfiguredNextStepId {};
	struct VariableOptions
	{
		std::string m_Time;
		std::string m_Route;
		std::string m_Source;
		int m_Value {};
		StepId m_Less, m_Equal, m_Greater;
		bool m_CompareOnStart {};
	};
	std::unique_ptr<VariableOptions> m_pVariables;
	void InitVariables(const nlohmann::json& j);
	int VariableTime() const;
	std::optional<StepId> VariableTarget() const;

protected:
	ScenarioBase* m_pScenario {};
	bool m_Finished {};
	std::optional<StepId> m_NextStepId {};
	int m_ExecutionTimeTick {};
	//! Optional `entire_group`: a component that checks participants knows who has to pass.
	bool m_EntireGroup {};

	// Out of line: this header only forward declares ScenarioBase (component.cpp defines them).
	static std::string VariableName(const nlohmann::json& j, const char* pField, bool Required = false);
	static int VariableValue(const nlohmann::json& j, const char* pField);
	static ScenarioNumberField ParseNumberField(const nlohmann::json& j, const char* pKey, int Default, bool AllowMobAttackDamage = false);
	int EvalNumberField(const ScenarioNumberField& Field) const;
	ScenarioBase* Scenario() const;
	CGS* GS() const;
	IServer* Server() const;

	virtual void OnStartImpl() { }
	virtual void OnActiveImpl() { }
	virtual void OnEndImpl() { }

	//! Marks the component as done: the step runner may end it (and the step) from now on.
	void Finish() { m_Finished = true; }

	void FinishVariableBranch();

	void FinishBranch(const StepId& Target)
	{
		if(!Target.empty())
		{
			m_NextStepId = Target;
			m_ImmediateBranch = true;
		}
		Finish();
	}

	/**
	 * @brief Reads the fields every component shares.
	 *
	 * `execution_time` (ticks): how long the step stays open after the work is done;
	 * `next_step_id` (string): default
	 * branch target; `entire_group` (bool): whether a participant check needs everyone or one.
	 * All of them are optional, a blueprint without them behaves as before, and an empty
	 * `next_step_id` means "no jump" — the same rule the gates use for their branches.
	 */
	void InitCommonFields(const nlohmann::json& j)
	{
		if(j.contains("route_variable") || j.contains("execution_time_variable"))
			InitVariables(j);
		m_StartExecutionTimeTick = j.value("execution_time", 0);

		m_ExecutionTimeTick = m_StartExecutionTimeTick;

		if(const auto NextStepId = j.value("next_step_id", std::string {}); !NextStepId.empty())
			m_ConfiguredNextStepId = NextStepId;

		m_EntireGroup = j.value("entire_group", false);
	}

public:
	StepComponent() = default;
	explicit StepComponent(const nlohmann::json& /*j*/) { }

	void AttachTo(ScenarioBase* pScenario) override { m_pScenario = pScenario; }

	void OnStart() final
	{
		m_ExecutionTimeTick = m_pVariables && !m_pVariables->m_Time.empty() ? VariableTime() : m_StartExecutionTimeTick;
		m_NextStepId = m_ConfiguredNextStepId;
		m_ImmediateBranch = false;
		m_Finished = false;
		OnStartImpl();
	}

	void OnActive() final
	{
		if(m_ExecutionTimeTick > 0)
			m_ExecutionTimeTick--;

		// The work of a component happens once: a component that finished keeps the step open
		// for the rest of `execution_time`, but it must not run its active phase again (a
		// completion would fire twice, a message would be sent twice).
		if(m_Finished)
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
		return m_ExecutionTimeTick <= 0 && m_Finished;
	}

	std::optional<StepId> GetNextStepId() const override;
};

#endif
