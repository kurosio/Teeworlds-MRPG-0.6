#include "component.h"

#include <scenarios/base/scenario_base.h>

ScenarioBase* StepComponent::Scenario() const
{
	return m_pScenario;
}

CGS* StepComponent::GS() const
{
	return m_pScenario ? m_pScenario->GS() : nullptr;
}

IServer* StepComponent::Server() const
{
	return m_pScenario ? m_pScenario->Server() : nullptr;
}
