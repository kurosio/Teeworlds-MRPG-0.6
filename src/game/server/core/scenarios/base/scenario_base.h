#ifndef GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_H
#define GAME_SERVER_CORE_SCENARIOS_BASE_SCENARIO_BASE_H

#include <base/types.h>
#include "component.h"

#include <functional>
#include <memory>
#include <vector>

class CGS;
class IServer;
class CPlayer;

/**
 * @brief Common part of every scenario blueprint runner.
 *
 * The class does not know whether it drives one player (tutorial, quest scene) or a
 * group (dungeon, world). Everything the scenario kinds differ in is expressed with
 * virtual queries below (GetPlayers/ForEachClientID/GetClientsMask), so components and
 * shared objective entities never need to inspect the concrete scenario type.
 */
class ScenarioBase
{
	friend class CScenarioPlayerManager;
	friend class CScenarioGroupManager;
	friend class CScenarioWorldManager;
	CGS* m_pGS {};

protected:
	struct Step
	{
		StepId m_ID {};
		std::vector<std::unique_ptr<IStepComponent>> m_vComponents {};
		ConditionPriority m_Priority { ConditionPriority::CONDITION_AND_TIMER };
		StepCompletionLogic m_CompletionLogic { StepCompletionLogic::ALL_OF };
		std::string m_MsgInfo {};
		int m_DelayTick {};
		size_t m_CurrentComponentIndex { 0 };

		explicit Step(StepId ID, std::string msgInfo, int delayTick) noexcept
		{
			m_ID = std::move(ID);
			m_DelayTick = delayTick;
			m_MsgInfo = std::move(msgInfo);
		}

		void AddComponent(std::unique_ptr<IStepComponent> pComponent)
		{
			if(pComponent)
				m_vComponents.push_back(std::move(pComponent));
		}
	};

	int m_ScenarioID {};
	std::map<StepId, Step, std::less<>> m_mSteps {};
	std::vector<StepId> m_vStepOrder {};
	StepId m_StartStepId {};
	StepId m_CurrentStepId {};
	int m_LastStepTimeTick {};
	bool m_Running {};
	int m_Flags {};

	virtual void OnSetupScenario() {}
	virtual void OnScenarioStart() {}
	virtual void OnScenarioEnd() {}
	virtual bool OnPauseConditions() { return false; }
	virtual bool OnStopConditions() { return false; }

	void AdvanceStep();
	bool CanConcludeCurrentStep() const;
	void ExecuteStepStartActions();
	void ExecuteStepActiveActions();
	void ExecuteStepEndActions();
	void TryAdvanceSequentialComponent();
	void SetupStep(Step& NewStep, const nlohmann::json& StepJson);

	[[nodiscard]] Step& AddStep(StepId id, std::string MsgInfo = "", int delayTick = -1);

private:
	void Start();
	void Tick();
	void Stop();
	bool IsFinished() const noexcept { return m_CurrentStepId == END_SCENARIO_STEP_ID; }

public:
	CGS* GS() const;
	IServer* Server() const;

	/**
	 * @brief Players this scenario currently drives.
	 *
	 * Empty for a scenario without participants (a group that was registered before the
	 * players were added, for example). Derived kinds override it once instead of every
	 * caller repeating a dynamic_cast.
	 */
	virtual std::vector<CPlayer*> GetPlayers() const { return {}; }
	//! Client ids of the players above, without building a player list.
	virtual void ForEachClientID(const std::function<void(int)>& /*Func*/) const { }
	//! Bit mask of the participating clients, used for broadcasts and objective entities.
	virtual int64_t GetClientsMask() const;
	//! Whether the client takes part in the scenario right now.
	virtual bool IsParticipant(int ClientID) const { return false; }
	//! Whether the scenario drives a group (dungeon, world) instead of a single player.
	virtual bool IsGroupScenario() const { return false; }
	/**
	 * @brief Client id to bind scenario objective entities to.
	 *
	 * A single-player scenario owns its entities by that player (they disappear with him),
	 * a group scenario returns -1: an objective has to survive the leave of one member.
	 */
	virtual int GetObjectiveOwnerID() const { return -1; }

	enum Flags { FLAG_NONE = 0, FLAG_REPEATABLE = 1 << 0 };
	explicit ScenarioBase(int Flags = FLAG_NONE) noexcept : m_Flags(Flags) { }
	virtual ~ScenarioBase();

	bool IsRunning() const noexcept { return m_Running; }
};

#endif
