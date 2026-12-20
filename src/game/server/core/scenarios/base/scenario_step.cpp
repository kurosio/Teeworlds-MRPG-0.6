#include "scenario_step.h"

#include <scenarios/base/component_registry.h>
#include <scenarios/base/scenario_base.h>

#include <game/server/gamecontext.h>

#include <algorithm>
#include <iterator>
#include <ranges>
#include <utility>

ScenarioStep::ScenarioStep(StepId ID, std::string Message, int DelayTicks)
	: m_ID(std::move(ID)), m_MsgInfo(std::move(Message)), m_DelayTick(DelayTicks)
{
}

void ScenarioStep::AddComponent(std::unique_ptr<IStepComponent> pComponent)
{
	if(pComponent)
		m_vComponents.push_back(std::move(pComponent));
}

void ScenarioStep::Setup(const nlohmann::json& StepJson)
{
	if(!StepJson.is_object())
		return;

	// completion_logic: "all_of" (default), "any_of", "sequential"
	const auto Logic = StepJson.value("completion_logic", "all_of");
	if(Logic == "any_of")
		m_CompletionLogic = StepCompletionLogic::ANY_OF;
	else if(Logic == "sequential")
		m_CompletionLogic = StepCompletionLogic::SEQUENTIAL;

	if(m_pScenario && StepJson.contains("components") && StepJson["components"].is_array())
	{
		for(const auto& ComponentJson : StepJson["components"])
		{
			if(!ComponentJson.is_object())
				continue;

			const auto Type = ComponentJson.value("type", "");
			if(Type.empty())
				continue;

			AddComponent(ComponentRegistry::GetInstance().Create(Type, ComponentJson, m_pScenario));
		}
	}
}

void ScenarioStep::Start()
{
	const IServer* pServer = m_pScenario ? m_pScenario->Server() : nullptr;
	m_StartTick = pServer ? pServer->Tick() : 0;
	m_ActiveComponentIndex = 0;

	if(m_CompletionLogic != StepCompletionLogic::SEQUENTIAL)
	{
		for(const auto& pComponent : m_vComponents)
			pComponent->OnStart();

		return;
	}

	// "sequential": only the first component runs, the next one starts when it finishes
	if(IStepComponent* pComponent = GetActiveComponent())
		pComponent->OnStart();
}

void ScenarioStep::Tick()
{
	BroadcastMessage();

	if(m_CompletionLogic != StepCompletionLogic::SEQUENTIAL)
	{
		for(const auto& pComponent : m_vComponents)
			pComponent->OnActive();

		return;
	}

	if(IStepComponent* pComponent = GetActiveComponent())
		pComponent->OnActive();

	AdvanceSequentialComponent();
}

void ScenarioStep::End()
{
	if(m_CompletionLogic != StepCompletionLogic::SEQUENTIAL)
	{
		for(const auto& pComponent : m_vComponents)
			pComponent->OnEnd();

		return;
	}

	// "sequential": the components before the active one were ended when they finished
	if(IStepComponent* pComponent = GetActiveComponent())
		pComponent->OnEnd();
}

IStepComponent* ScenarioStep::GetActiveComponent() const
{
	if(m_ActiveComponentIndex >= m_vComponents.size())
		return nullptr;

	return m_vComponents[m_ActiveComponentIndex].get();
}

void ScenarioStep::AdvanceSequentialComponent()
{
	IStepComponent* pComponent = GetActiveComponent();
	if(!pComponent || !pComponent->IsFinished())
		return;

	pComponent->OnEnd();
	++m_ActiveComponentIndex;

	if(IStepComponent* pNextComponent = GetActiveComponent())
		pNextComponent->OnStart();
}

bool ScenarioStep::IsConditionMet() const
{
	if(m_CompletionLogic == StepCompletionLogic::SEQUENTIAL)
		return m_ActiveComponentIndex >= m_vComponents.size();

	auto IsComponentFinished = [](const auto& pComponent) { return pComponent->IsFinished(); };
	return (m_CompletionLogic == StepCompletionLogic::ANY_OF)
		? std::ranges::any_of(m_vComponents, IsComponentFinished)
		: std::ranges::all_of(m_vComponents, IsComponentFinished);
}

bool ScenarioStep::IsTimerElapsed() const
{
	// no `delay` in the blueprint: the timer only exists for "condition OR timer" steps
	if(m_DelayTick < 0)
		return m_Priority == ConditionPriority::CONDITION_OR_TIMER;

	const IServer* pServer = m_pScenario ? m_pScenario->Server() : nullptr;
	const int CurrentTick = pServer ? pServer->Tick() : 0;
	return (CurrentTick - m_StartTick) >= m_DelayTick;
}

bool ScenarioStep::IsCompleted() const
{
	const bool ConditionMet = IsConditionMet();

	if(m_Priority == ConditionPriority::CONDITION_OR_TIMER)
		return ConditionMet || IsTimerElapsed();

	// "condition AND timer": the delay is only an additional requirement when one is set
	return ConditionMet && (m_DelayTick < 0 || IsTimerElapsed());
}

std::optional<StepId> ScenarioStep::GetBranchTarget() const
{
	for(const auto& pComponent : m_vComponents)
	{
		if(std::optional<StepId> NextStepId = pComponent->GetNextStepId())
			return NextStepId;
	}

	return std::nullopt;
}

void ScenarioStep::BroadcastMessage() const
{
	if(m_MsgInfo.empty() || !m_pScenario || !m_pScenario->IsSecondBoundary())
		return;

	CGS* pGS = m_pScenario->GS();
	IServer* pServer = m_pScenario->Server();
	if(!pGS || !pServer)
		return;

	const int TickSpeed = pServer->TickSpeed();
	const auto& Message = m_MsgInfo;
	m_pScenario->ForEachClientID([pGS, TickSpeed, &Message](int ClientID)
	{
		pGS->Broadcast(ClientID, BroadcastPriority::GameHighlight, TickSpeed, Message.c_str());
	});
}
