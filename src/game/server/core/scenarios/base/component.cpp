#include "component.h"

#include <scenarios/base/scenario_base.h>
#include <game/server/gamecontext.h>

#include <cmath>
#include <limits>

double ParseScenarioSeconds(const nlohmann::json& j, const char* pKey, double Default)
{
	const auto It = j.find(pKey);
	if(It == j.end())
		return Default;
	const double Seconds = It->is_number() ? It->get<double>() : -1;
	if(!std::isfinite(Seconds) || Seconds < 0 || Seconds > 86400)
		throw std::invalid_argument(pKey);
	return Seconds;
}

int ScenarioSecondsToTicks(double Seconds, int TickSpeed)
{
	return static_cast<int>(std::min(std::round(Seconds * TickSpeed), double(std::numeric_limits<int>::max())));
}

void StepComponent::OnStart()
{
	const auto* pServer = Server();
	const int TickSpeed = pServer ? pServer->TickSpeed() : 0;
	m_StartAt = Scenario()->CurrentStepStartTick() + ScenarioSecondsToTicks(m_AtSeconds, TickSpeed);
	m_StartPending = pServer && m_AtSeconds > 0 && pServer->Tick() < m_StartAt;
	m_ExecutionTimeTick = m_pVariables && !m_pVariables->m_Time.empty() ? VariableTime() :
		m_StartExecutionTimeTick + ScenarioSecondsToTicks(m_ExecutionSeconds, TickSpeed);
	m_NextStepId = m_ConfiguredNextStepId;
	m_ImmediateBranch = false;
	m_Finished = false;
	if(!m_StartPending)
		OnStartImpl();
}

void StepComponent::OnActive()
{
	if(m_StartPending)
	{
		if(Server()->Tick() < m_StartAt)
			return;
		m_StartPending = false;
		OnStartImpl();
		return;
	}
	if(m_ExecutionTimeTick > 0)
		m_ExecutionTimeTick--;
	if(!m_Finished)
		OnActiveImpl();
}

void StepComponent::OnEnd()
{
	if(!m_StartPending)
		OnEndImpl();
}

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

std::string StepComponent::VariableName(const nlohmann::json& j, const char* pField, bool Required)
{
	const auto Name = j.value(pField, std::string {});
	if(Name.empty() && !Required)
		return {};
	constexpr std::string_view Letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_";
	if(Name.empty() || Name.size() > 48 || Letters.find(Name.front()) == Letters.npos ||
		Name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") != Name.npos)
		throw std::invalid_argument(pField);
	return Name;
}

int StepComponent::VariableValue(const nlohmann::json& j, const char* pField)
{
	const auto It = j.find(pField);
	if(It == j.end())
		return 0;
	if(!It->is_number_integer() || (It->is_number_unsigned() ? !std::in_range<int>(It->get<uint64_t>()) :
		!std::in_range<int>(It->get<int64_t>())))
		throw std::invalid_argument(pField);
	return It->get<int>();
}

void StepComponent::InitVariables(const nlohmann::json& j)
{
	m_pVariables = std::make_unique<VariableOptions>();
	auto& Options = *m_pVariables;
	Options.m_Time = VariableName(j, "execution_time_variable");
	Options.m_CompareOnStart = j.value("type", "") == "branch_variable";
	Options.m_Route = VariableName(j, "route_variable", Options.m_CompareOnStart);
	Options.m_Source = VariableName(j, "route_source");
	Options.m_Value = VariableValue(j, "route_value");
	Options.m_Less = j.value("less_step_id", "");
	Options.m_Equal = j.value("equal_step_id", "");
	Options.m_Greater = j.value("greater_step_id", "");
}

int StepComponent::VariableTime() const
{
	return std::max(0, Scenario()->GetVariable(m_pVariables->m_Time));
}

std::optional<StepId> StepComponent::VariableTarget() const
{
	const auto& Options = *m_pVariables;
	const int Left = Scenario()->GetVariable(Options.m_Route);
	const int Right = Options.m_Source.empty() ? Options.m_Value : Scenario()->GetVariable(Options.m_Source);
	const auto& Target = Left < Right ? Options.m_Less : Left > Right ? Options.m_Greater : Options.m_Equal;
	if(Target.empty())
		return std::nullopt;
	return Target;
}

void StepComponent::FinishVariableBranch()
{
	FinishBranch(VariableTarget().value_or(StepId {}));
}

std::optional<StepId> StepComponent::GetNextStepId() const
{
	if(m_ImmediateBranch)
		return m_NextStepId;
	if(!IsFinished())
		return std::nullopt;
	if(m_pVariables && !m_pVariables->m_CompareOnStart && !m_pVariables->m_Route.empty())
	{
		if(auto Target = VariableTarget())
			return Target;
	}
	return m_NextStepId;
}

ScenarioNumberField ParseScenarioNumberField(const nlohmann::json& j, const char* pKey, int Default, bool AllowEventValue, bool AllowMobAttackDamage)
{
	const auto It = j.find(pKey);
	if(It == j.end())
		return Default;

	if(It->is_number_integer() && (It->is_number_unsigned() ? std::in_range<int>(It->get<uint64_t>()) :
		std::in_range<int>(It->get<int64_t>())))
		return It->get<int>();

	std::string Error = "expected an integer or expression";
	if(It->is_string())
	{
		auto Expression = CScenarioExpr::Parse(It->get_ref<const std::string&>(), &Error, AllowEventValue, AllowMobAttackDamage);
		if(Expression)
			return std::move(*Expression);
	}
	throw std::invalid_argument(std::string(pKey) + ": " + Error);
}

int EvalScenarioNumberField(const ScenarioNumberField& Field, IScenarioExprContext& Context)
{
	if(const auto* pNumber = std::get_if<int>(&Field))
		return *pNumber;
	return std::get<CScenarioExpr>(Field).Eval(Context);
}

ScenarioNumberField StepComponent::ParseNumberField(const nlohmann::json& j, const char* pKey, int Default, bool AllowMobAttackDamage)
{
	return ParseScenarioNumberField(j, pKey, Default, false, AllowMobAttackDamage);
}

int StepComponent::EvalNumberField(const ScenarioNumberField& Field) const
{
	return EvalScenarioNumberField(Field, *Scenario());
}
