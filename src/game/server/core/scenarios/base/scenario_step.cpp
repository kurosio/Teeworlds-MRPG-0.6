#include "scenario_step.h"

#include <scenarios/base/component_registry.h>
#include <scenarios/base/scenario_base.h>

#include <game/server/gamecontext.h>

#include <algorithm>
#include <iterator>
#include <ranges>
#include <utility>

namespace
{
	bool HasConfiguredStepTarget(const nlohmann::json& Component)
	{
		if(!Component.is_object())
			return false;

		for(auto It = Component.begin(); It != Component.end(); ++It)
		{
			const auto& Key = It.key();
			if(Key.size() >= 8 && Key.ends_with("_step_id") &&
				It.value().is_string() && !It.value().get_ref<const std::string&>().empty())
				return true;
		}

		const auto HasNestedTarget = [](const auto& self, const nlohmann::json& Value) -> bool
		{
			if(Value.is_object())
			{
				const auto Target = Value.find("step_id");
				if(Target != Value.end() && Target->is_string() && !Target->get_ref<const std::string&>().empty())
					return true;
				for(auto It = Value.begin(); It != Value.end(); ++It)
					if((It.value().is_object() || It.value().is_array()) && self(self, It.value()))
						return true;
			}
			else if(Value.is_array())
			{
				for(const auto& Entry : Value)
					if(self(self, Entry))
						return true;
			}
			return false;
		};

		for(const char* pField : {"options", "ranks", "ranges"})
		{
			const auto It = Component.find(pField);
			if(It != Component.end() && HasNestedTarget(HasNestedTarget, *It))
				return true;
		}
		return false;
	}
}

ScenarioStep::ScenarioStep(StepId ID, std::string Message, int DelayTicks)
	: m_ID(std::move(ID)), m_Message(std::move(Message)), m_DelayTicks(DelayTicks)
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
	{
		if(m_pScenario)
			m_pScenario->m_InvalidBlueprint = true;
		dbg_msg("scenario", "step '%s' is not an object", m_ID.c_str());
		return;
	}

	try
	{
		m_Timeout = ParseScenarioNumberField(StepJson, "timeout", 0);
		m_TimeoutStepId = StepJson.value("timeout_step_id", StepId {});
	}
	catch(const std::exception& Error)
	{
		if(m_pScenario)
			m_pScenario->m_InvalidBlueprint = true;
		dbg_msg("scenario", "step '%s' has an invalid timeout: %s", m_ID.c_str(), Error.what());
	}

	// call_step_id: the step runs as a subroutine call when this step completes.
	try
	{
		m_CallStepId = StepJson.value("call_step_id", StepId {});
	}
	catch(const std::exception& Error)
	{
		if(m_pScenario)
			m_pScenario->m_InvalidBlueprint = true;
		dbg_msg("scenario", "step '%s' has an invalid call_step_id: %s", m_ID.c_str(), Error.what());
	}

	// completion_logic: "all_of" (default), "any_of", "sequential".
	const auto LogicIt = StepJson.find("completion_logic");
	if(LogicIt != StepJson.end())
	{
		if(!LogicIt->is_string())
		{
			if(m_pScenario)
				m_pScenario->m_InvalidBlueprint = true;
			dbg_msg("scenario", "step '%s' completion_logic must be a string", m_ID.c_str());
		}
		else
		{
			const auto Logic = LogicIt->get<std::string>();
			if(Logic == "any_of")
				m_CompletionLogic = StepCompletionLogic::ANY_OF;
			else if(Logic == "sequential")
				m_CompletionLogic = StepCompletionLogic::SEQUENTIAL;
			else if(Logic != "all_of")
			{
				if(m_pScenario)
					m_pScenario->m_InvalidBlueprint = true;
				dbg_msg("scenario", "step '%s' has unknown completion_logic '%s'", m_ID.c_str(), Logic.c_str());
			}
		}
	}

	const auto ComponentsIt = StepJson.find("components");
	if(ComponentsIt == StepJson.end())
		return; // Explicitly component-less steps remain supported (for example, timed pauses).
	if(!ComponentsIt->is_array())
	{
		if(m_pScenario)
			m_pScenario->m_InvalidBlueprint = true;
		dbg_msg("scenario", "step '%s' components must be an array", m_ID.c_str());
		return;
	}

	m_vComponents.reserve(ComponentsIt->size());
	int ConfiguredBranchComponents = 0;
	for(size_t Index = 0; Index < ComponentsIt->size(); ++Index)
	{
		const auto& ComponentJson = (*ComponentsIt)[Index];
		if(!ComponentJson.is_object())
		{
			if(m_pScenario)
				m_pScenario->m_InvalidBlueprint = true;
			dbg_msg("scenario", "step '%s' component %zu must be an object", m_ID.c_str(), Index);
			continue;
		}

		const auto TypeIt = ComponentJson.find("type");
		if(TypeIt == ComponentJson.end() || !TypeIt->is_string() || TypeIt->get_ref<const std::string&>().empty())
		{
			if(m_pScenario)
				m_pScenario->m_InvalidBlueprint = true;
			dbg_msg("scenario", "step '%s' component %zu is missing a valid type", m_ID.c_str(), Index);
			continue;
		}

		const auto& Type = TypeIt->get_ref<const std::string&>();
		if(HasConfiguredStepTarget(ComponentJson))
			++ConfiguredBranchComponents;
		auto Result = ComponentRegistry::GetInstance().Create(Type, ComponentJson, m_pScenario);
		if(Result.m_Status == ComponentCreateStatus::InvalidBlueprint)
		{
			if(m_pScenario)
				m_pScenario->m_InvalidBlueprint = true;
			dbg_msg("scenario", "step '%s' component '%s' is invalid; refusing to run a partial blueprint", m_ID.c_str(), Type.c_str());
			continue;
		}
		if(Result.m_Component)
			AddComponent(std::move(Result.m_Component));
	}

	if(m_CompletionLogic == StepCompletionLogic::ALL_OF && ConfiguredBranchComponents > 1)
	{
		if(m_pScenario)
			m_pScenario->m_InvalidBlueprint = true;
		dbg_msg("scenario", "step '%s' has %d components with branch targets; parallel steps allow only one (use sequential)", 
			m_ID.c_str(), ConfiguredBranchComponents);
	}
}

void ScenarioStep::Start()
{
	const IServer* pServer = m_pScenario ? m_pScenario->Server() : nullptr;
	m_StartTick = pServer ? pServer->Tick() : 0;
	m_ImmediateTarget.reset();
	m_ChainImmediate = false;
	const int Seconds = pServer ? EvalScenarioNumberField(m_Timeout, *m_pScenario) : 0;
	m_TimeoutTick = Seconds > 0 ? m_StartTick + int64_t{Seconds} * pServer->TickSpeed() : 0;
	m_ActiveComponentIndex = 0;
	m_StartedComponentCount = 0;

	BroadcastMessage();
	if(m_CompletionLogic == StepCompletionLogic::ANY_OF)
	{
		// Start candidates in list order. Once one finishes on entry, later alternatives
		// must not start and leak side effects from a step that is already complete.
		for(const auto& pComponent : m_vComponents)
		{
			pComponent->OnStart();
			++m_StartedComponentCount;
			if(pComponent->IsFinished() || pComponent->HasImmediateBranch())
				break;
		}
	}
	else
	{
		m_StartedComponentCount = m_vComponents.size();
		// "sequential": only the first component runs, the next one starts when it finishes
		ForEachRunningComponent([](const auto& pComponent) { pComponent->OnStart(); });
	}
}

void ScenarioStep::Tick()
{
	if(m_pScenario && m_pScenario->IsSecondBoundary() && m_pScenario->Server()->Tick() != m_StartTick)
		BroadcastMessage();
	if(m_CompletionLogic == StepCompletionLogic::ANY_OF)
	{
		for(size_t Index = 0; Index < m_StartedComponentCount; ++Index)
		{
			const auto& pComponent = m_vComponents[Index];
			if(pComponent->HasImmediateBranch())
			{
				m_ImmediateTarget = pComponent->GetNextStepId();
				m_ChainImmediate = pComponent->ChainImmediateBranch();
				break;
			}
			if(pComponent->IsFinished())
				break;
			pComponent->OnActive();
			if(pComponent->HasImmediateBranch())
			{
				m_ImmediateTarget = pComponent->GetNextStepId();
				m_ChainImmediate = pComponent->ChainImmediateBranch();
				break;
			}
			if(pComponent->IsFinished())
				break;
		}
	}
	else
	{
		ForEachRunningComponent([this](const auto& pComponent)
		{
			if(m_ImmediateTarget)
				return;
			pComponent->OnActive();
			if(pComponent->HasImmediateBranch())
			{
				m_ImmediateTarget = pComponent->GetNextStepId();
				m_ChainImmediate = pComponent->ChainImmediateBranch();
			}
		});
	}
	if(m_ImmediateTarget)
		return;

	// "sequential": the finished component hands the step over to the next one
	if(IsSequential() && (!m_pScenario || !m_pScenario->m_CompleteRequested))
		AdvanceSequentialComponent();
}

void ScenarioStep::End()
{
	// "sequential": the components before the active one were ended when they finished
	ForEachRunningComponent([](const auto& pComponent) { pComponent->OnEnd(); });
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
	if(m_CompletionLogic == StepCompletionLogic::ANY_OF)
	{
		// only the started candidates count: an unstarted tail keeps the finished
		// state of a previous visit and must not complete the step sight unseen
		const size_t Count = std::min(m_StartedComponentCount, m_vComponents.size());
		return std::any_of(m_vComponents.begin(), m_vComponents.begin() + Count,
			[](const auto& pComponent) { return pComponent->IsFinished(); });
	}
	return std::ranges::all_of(m_vComponents, IsComponentFinished);
}

bool ScenarioStep::IsTimerElapsed() const
{
	if(m_DelayTicks < 0)
		return false;

	const IServer* pServer = m_pScenario ? m_pScenario->Server() : nullptr;
	const int CurrentTick = pServer ? pServer->Tick() : 0;
	return (CurrentTick - m_StartTick) >= m_DelayTicks;
}

bool ScenarioStep::IsCompleted() const
{
	if(m_ImmediateTarget)
		return true;
	if(!IsConditionMet())
		return false;

	// the delay is only an additional requirement, and only when the blueprint sets one
	return m_DelayTicks < 0 || IsTimerElapsed();
}

std::optional<StepId> ScenarioStep::GetBranchTarget() const
{
	if(m_ImmediateTarget)
		return m_ImmediateTarget;
	const size_t Started = IsSequential() ? std::min(m_ActiveComponentIndex + 1, m_vComponents.size())
		: m_CompletionLogic == StepCompletionLogic::ANY_OF ? std::min(m_StartedComponentCount, m_vComponents.size())
		: m_vComponents.size();
	for(size_t Index = 0; Index < Started; ++Index)
	{
		if(auto NextStepId = m_vComponents[Index]->GetNextStepId())
			return NextStepId;
	}

	return std::nullopt;
}

void ScenarioStep::BroadcastMessage() const
{
	if(m_Message.empty() || !m_pScenario)
		return;

	CGS* pGS = m_pScenario->GS();
	IServer* pServer = m_pScenario->Server();
	if(!pGS || !pServer)
		return;

	const int TickSpeed = pServer->TickSpeed();
	const auto Message = m_pScenario->ExpandVariables(m_Message);
	m_pScenario->ForEachClientID([pGS, TickSpeed, &Message](int ClientID)
	{
		pGS->Broadcast(ClientID, BroadcastPriority::GameHighlight, TickSpeed, Message.c_str());
	});
}
