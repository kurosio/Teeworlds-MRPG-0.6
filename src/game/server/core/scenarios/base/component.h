#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_COMPONENT_H

#include <base/types.h>
#include <optional>
#include <string>

class ScenarioBase;
class CGS;
class IServer;

#define DECLARE_COMPONENT_NAME(str) \
    static constexpr std::string_view Name = str;

class IStepComponent
{
public:
	virtual ~IStepComponent() = default;
	virtual void Init(ScenarioBase* pScenario) { }
	/**
	 * @brief Whether the component found a scenario it can work with.
	 *
	 * A step may be reused by several scenario kinds (a component authored for a
	 * player scenario inside a dungeon blueprint, for example). The registry drops
	 * components that report false here instead of handing them a null scenario,
	 * which used to end up in a crash on the first GS() call.
	 */
	virtual bool IsScenarioAccepted() const { return true; }
	virtual void OnStart() { }
	virtual void OnActive() { }
	virtual void OnEnd() { }
	virtual bool IsFinished() const noexcept { return true; }
	virtual std::optional<StepId> GetNextStepId() const { return std::nullopt; }
};

template<typename TBase, typename T>
class Component : public IStepComponent
{
	int m_StartExecutionTimeTick {};
	std::optional<StepId> m_ConfiguredNextStepId {};

protected:
	TBase* m_pScenario {};
	bool m_bIsFinished {};
	std::optional<StepId> m_NextStepId {};
	int m_ExecutionTimeTick {};

	CGS* GS() const { return m_pScenario ? m_pScenario->GS() : nullptr; }
	IServer* Server() const { return m_pScenario ? m_pScenario->Server() : nullptr; }
	TBase* Scenario() const { return m_pScenario; }

	virtual void OnStartImpl() {}
	virtual void OnActiveImpl() {}
	virtual void OnEndImpl() {}
	void Finish() { m_bIsFinished = true; }

public:
	Component() = default;
	explicit Component(const nlohmann::json& j) { }

	void InitBaseJsonField(const nlohmann::json& j)
	{
		if(j.contains("execution_time"))
			m_StartExecutionTimeTick = j.value("execution_time", 0);

		m_ExecutionTimeTick = m_StartExecutionTimeTick;

		if(j.contains("next_step_id"))
			m_ConfiguredNextStepId = j.value("next_step_id", "");
	}

	void Init(ScenarioBase* pScenario) override
	{
		m_pScenario = dynamic_cast<TBase*>(pScenario);
	}

	bool IsScenarioAccepted() const override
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
		if(m_ExecutionTimeTick)
			m_ExecutionTimeTick--;
		if(!IsFinished())
			OnActiveImpl();
	}

	void OnEnd() final
	{
		OnEndImpl();
	}

	int GetExecutionTimeTick() const noexcept
	{
		return m_ExecutionTimeTick;
	}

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
