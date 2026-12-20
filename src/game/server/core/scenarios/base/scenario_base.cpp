#include "scenario_base.h"

#include <game/server/gamecontext.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

namespace
{
	//! Guard for the timing helpers: a broken tick speed must not turn into a division by zero.
	int GetSafeInterval(int TickSpeed, int Rate)
	{
		if(TickSpeed <= 0 || Rate <= 0)
			return 0;

		return std::max(1, TickSpeed / Rate);
	}
}

ScenarioBase::~ScenarioBase()
{
	// A scenario destroyed while running still has to release its step entities (objective
	// markers, drops, mobs). Managers Stop() first whenever they can; this is the safety net.
	if(m_Running)
		Stop();
}

void ScenarioBase::Bind(CGS* pGS, int ScenarioID) noexcept
{
	m_pGS = pGS;
	m_ScenarioID = ScenarioID;
}

IServer* ScenarioBase::Server() const noexcept
{
	return m_pGS ? m_pGS->Server() : nullptr;
}

bool ScenarioBase::CreateDoor(const std::string& Key, vec2 Position)
{
	CGS* pGS = GS();
	if(!pGS)
		return false;

	return m_Doors.Create(&pGS->m_World, Key, Position, GetClientsMask());
}

bool ScenarioBase::RemoveDoor(std::string_view Key)
{
	return m_Doors.Remove(Key);
}

std::vector<CPlayer*> ScenarioBase::GetPlayers() const
{
	std::vector<CPlayer*> vpPlayers;
	CGS* pGS = GS();
	if(!pGS)
		return vpPlayers;

	ForEachClientID([pGS, &vpPlayers](int ClientID)
	{
		if(CPlayer* pPlayer = pGS->GetPlayer(ClientID))
			vpPlayers.push_back(pPlayer);
	});
	return vpPlayers;
}

int64_t ScenarioBase::GetClientsMask() const
{
	int64_t Mask = 0;
	ForEachClientID([&Mask](int ClientID)
	{
		if(ClientID >= 0 && ClientID < MAX_PLAYERS)
			Mask |= CmaskOne(ClientID);
	});
	return Mask;
}

bool ScenarioBase::ConsumeLife()
{
	if(m_Lives <= 0)
		return false;

	--m_Lives;
	return true;
}

void ScenarioBase::CompleteScenario()
{
	if(!m_Running)
		return;

	m_CompleteRequested = true;
}

ScenarioStep* ScenarioBase::GetCurrentStep()
{
	const auto it = m_mSteps.find(m_CurrentStepId);
	return it == m_mSteps.end() ? nullptr : &it->second;
}

const ScenarioStep* ScenarioBase::GetCurrentStep() const
{
	const auto it = m_mSteps.find(m_CurrentStepId);
	return it == m_mSteps.end() ? nullptr : &it->second;
}

ScenarioStep& ScenarioBase::AddStep(StepId ID, std::string Message, int DelayTicks)
{
	// insert_or_assign would need a default-constructible step; try_emplace keeps the
	// existing one and only records the order once
	auto [it, Inserted] = m_mSteps.try_emplace(ID, ID, std::move(Message), DelayTicks);
	if(Inserted)
	{
		it->second.AttachTo(this);
		m_vStepOrder.push_back(it->first);
	}

	return it->second;
}

bool ScenarioBase::SetupFromBlueprint(const nlohmann::json& Blueprint)
{
	m_mSteps.clear();
	m_vStepOrder.clear();
	m_StartStepId.clear();

	const auto Steps = Blueprint.find("steps");
	if(Steps == Blueprint.end() || !Steps->is_array() || Steps->empty())
		return false;

	// Build all steps before starting any effects. Skipping a broken gate would
	// let the next step (including completion and rewards) run unconditionally.
	std::map<StepId, ScenarioStep, std::less<>> Parsed;
	std::vector<StepId> Order;
	Order.reserve(Steps->size());
	for(const auto& Json : *Steps)
	{
		try
		{
			const auto ID = Json.value("id", "");
			if(ID.empty() || ID == END_SCENARIO_STEP_ID || Parsed.contains(ID))
			{
				dbg_msg("scenario", "invalid or duplicate step at index %zu", Order.size());
				return false;
			}
			auto It = Parsed.try_emplace(ID, ID, Json.value("msg_info", ""), Json.value("delay", -1)).first;
			It->second.AttachTo(this);
			if(!It->second.Setup(Json))
			{
				dbg_msg("scenario", "invalid component or completion rule in step '%s'", ID.c_str());
				return false;
			}
			Order.push_back(ID);
		}
		catch(const nlohmann::json::exception& Error)
		{
			dbg_msg("scenario", "invalid JSON in step %zu: %s", Order.size(), Error.what());
			return false;
		}
	}

	m_mSteps = std::move(Parsed);
	m_vStepOrder = std::move(Order);
	m_StartStepId = m_vStepOrder.front();
	return true;
}

bool ScenarioBase::IsTickOf(int Rate) const
{
	const IServer* pServer = Server();
	if(!pServer)
		return false;

	const int Interval = GetSafeInterval(pServer->TickSpeed(), Rate);
	if(Interval <= 0)
		return false;

	return pServer->Tick() % Interval == 0;
}

void ScenarioBase::Start()
{
	if(m_Running)
		return;

	OnSetupScenario();

	if(m_StartStepId.empty() && !m_vStepOrder.empty())
		m_StartStepId = m_vStepOrder.front();

	if(m_StartStepId.empty() || !m_mSteps.contains(m_StartStepId))
		return;

	m_Running = true;
	m_CurrentStepId = m_StartStepId;
	OnScenarioStart();

	if(ScenarioStep* pStep = GetCurrentStep())
		pStep->Start();
}

void ScenarioBase::Stop()
{
	if(!m_Running)
		return;

	if(!IsFinished())
	{
		if(ScenarioStep* pStep = GetCurrentStep())
			pStep->End();
	}

	// the doors belong to the scenario, not to a step: they disappear with it
	m_Doors.Clear();

	m_Running = false;
	m_CurrentStepId = END_SCENARIO_STEP_ID;
	OnScenarioEnd();
}

void ScenarioBase::Tick()
{
	if(!m_Running || IsFinished())
		return;

	// participants can join or leave while the scenario runs; the doors follow them even while
	// the steps are paused, so a door never stops the wrong players. Without doors there is
	// nothing to sync, so the mask is not built at all (most steps never create one).
	if(!m_Doors.IsEmpty())
		m_Doors.SetClientMask(GetClientsMask());

	if(OnStopConditions())
	{
		Stop();
		return;
	}

	if(OnPauseConditions())
		return;

	ScenarioStep* pStep = GetCurrentStep();
	if(!pStep)
	{
		// the blueprint points at a step that does not exist
		Stop();
		return;
	}

	pStep->Tick();

	// a completion component ended the scenario: the kind reacts, then the step is closed
	if(m_CompleteRequested)
	{
		m_CompleteRequested = false;
		OnScenarioComplete();
		Stop();
		return;
	}

	if(pStep->IsCompleted())
		AdvanceStep();
}

void ScenarioBase::AdvanceStep()
{
	if(IsFinished())
		return;

	ScenarioStep* pStep = GetCurrentStep();
	if(!pStep)
	{
		Stop();
		return;
	}

	pStep->End();

	// a component of the step may redirect the scenario (branch_random, condition gates)
	std::optional<StepId> NextStepId = pStep->GetBranchTarget();

	if(!NextStepId)
	{
		const auto NextStepIt = std::find(m_vStepOrder.begin(), m_vStepOrder.end(), m_CurrentStepId);
		if(NextStepIt != m_vStepOrder.end() && std::next(NextStepIt) != m_vStepOrder.end())
			NextStepId = *std::next(NextStepIt);
	}

	if(!NextStepId || *NextStepId == END_SCENARIO_STEP_ID || !m_mSteps.contains(*NextStepId))
	{
		Stop();
		return;
	}

	m_CurrentStepId = *NextStepId;
	if(ScenarioStep* pNextStep = GetCurrentStep())
		pNextStep->Start();
}
