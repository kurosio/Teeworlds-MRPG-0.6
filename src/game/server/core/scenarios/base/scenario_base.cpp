#include "scenario_base.h"
#include "scenario_events.h"
#include "scenario_base_player.h"

#include <scenarios/managers/scenario_player_manager.h>

#include <game/server/gamecontext.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <utility>

namespace
{
	class CutsceneContinuation final : public PlayerScenarioBase
	{
		int m_Kind;
		std::function<void(CutsceneContinuation&)> m_Setup;

		bool OnStopConditions() override { return !GS()->GetPlayerChar(m_ClientID); }
		void OnSetupScenario() override
		{
			PlayerScenarioBase::OnSetupScenario();
			m_Setup(*this);
			m_Setup = {};
		}

	public:
		CutsceneContinuation(int Kind, const nlohmann::json& Blueprint, std::function<void(CutsceneContinuation&)> Setup)
			: m_Kind(Kind), m_Setup(std::move(Setup)) { SetBlueprint(Blueprint); }
		int GetSceneKind() const override { return m_Kind; }
		bool IsGroupScenario() const override { return true; }
	};
	//! Guard for the timing helpers: a broken tick speed must not turn into a division by zero.
	int GetSafeInterval(int TickSpeed, int Rate)
	{
		if(TickSpeed <= 0 || Rate <= 0)
			return 0;

		return std::max(1, TickSpeed / Rate);
	}
}

ScenarioBase::ScenarioBase() noexcept = default;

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

int ScenarioBase::GetVariable(std::string_view Name) const
{
	const auto It = m_Variables.find(Name);
	return It == m_Variables.end() ? 0 : It->second;
}

void ScenarioBase::UpdateMobAttackPreview(const void* Owner, int64_t StrikeTick)
{
	if(Owner)
		m_MobAttackPreviewTicks.insert_or_assign(Owner, StrikeTick);
}

void ScenarioBase::RemoveMobAttackPreview(const void* Owner)
{
	if(Owner)
		m_MobAttackPreviewTicks.erase(Owner);
}

bool ScenarioBase::IsNextMobAttackPreview(const void* Owner) const
{
	if(!Owner || m_MobAttackPreviewTicks.empty())
		return false;

	const auto It = m_MobAttackPreviewTicks.find(Owner);
	if(It == m_MobAttackPreviewTicks.end())
		return false;

	const auto Earliest = std::min_element(m_MobAttackPreviewTicks.begin(), m_MobAttackPreviewTicks.end(),
		[](const auto& A, const auto& B) { return A.second < B.second; });

	// All attacks scheduled for the same server tick are one impact group.
	// Let every owner in that group show its own danger area simultaneously.
	return Earliest != m_MobAttackPreviewTicks.end() && It->second == Earliest->second;
}

int ScenarioBase::Name(std::string_view Name) const
{
	if(Name == "step_time")
	{
		const auto* pStep = GetCurrentStep();
		const auto* pServer = Server();
		return pStep && pServer ? (pServer->Tick() - pStep->m_StartTick) / std::max(1, pServer->TickSpeed()) : 0;
	}

	if(Name == "players")
	{
		int Count = 0;
		ForEachClientID([&](int) { ++Count; });
		return Count;
	}

	const auto* pGS = GS();
	if(!pGS)
		return 0;

	if(Name == "alive")
	{
		int Alive = 0;
		ForEachClientID([&](int ClientID)
		{
			if(pGS->GetPlayerChar(ClientID))
				++Alive;
		});
		return Alive;
	}

	int64_t Total = 0;
	int Max = 0;
	int Count = 0;
	ForEachClientID([&](int ClientID)
	{
		if(const auto* pPlayer = pGS->GetPlayer(ClientID))
		{
			const auto* pAccount = pPlayer->Account();
			const int Level = pAccount ? pAccount->GetLevel() : 0;
			Total += Level;
			Max = std::max(Max, Level);
			++Count;
		}
	});
	return Name == "max_level" ? Max : Count == 0 ? 0 : static_cast<int>(Total / Count);
}

int ScenarioBase::Random(int Min, int Max)
{
	static thread_local std::mt19937 Generator(std::random_device{}());
	return std::uniform_int_distribution<int>(Min, Max)(Generator);
}

void ScenarioBase::UpdateVariable(const std::string& Name, std::string_view Operation, int Value)
{
	const int64_t Current = GetVariable(Name);
	int64_t Result = Value;
	if(Operation == "add")
		Result = Current + Value;
	else if(Operation == "sub")
		Result = Current - Value;
	else if(Operation == "min")
		Result = std::min<int64_t>(Current, Value);
	else if(Operation == "max")
		Result = std::max<int64_t>(Current, Value);
	SetVariable(Name, static_cast<int>(std::clamp<int64_t>(Result, INT32_MIN, INT32_MAX)));
}

std::string ScenarioBase::ExpandVariables(std::string_view Text)
{
	// closing brace of the `${` at Start, nested `${name}` included
	const auto FindEnd = [&Text](size_t Start)
	{
		int Depth = 0;
		for(size_t Pos = Start + 2; Pos < Text.size(); ++Pos)
		{
			if(Text.compare(Pos, 2, "${") == 0)
			{
				++Depth;
				++Pos;
			}
			else if(Text[Pos] == '}' && Depth-- == 0)
				return Pos;
		}
		return Text.npos;
	};

	std::string Result;
	while(!Text.empty())
	{
		const auto Start = Text.find("${");
		if(Start == Text.npos)
			break;
		const auto End = FindEnd(Start);
		if(End == Text.npos)
			break;
		Result += Text.substr(0, Start);
		const auto Key = Text.substr(Start + 2, End - Start - 2);
		if(const auto It = m_Variables.find(Key); It != m_Variables.end())
			Result += std::to_string(It->second);
		else if(const auto Formula = CScenarioExpr::Parse(Key))
			Result += std::to_string(Formula->Eval(*this));
		else
			Result += Text.substr(Start, End - Start + 1);
		Text.remove_prefix(End + 1);
	}
	Result += Text;
	return Result;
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

std::string ScenarioBase::ExpandCurrentObjective()
{
	const auto* pStep = GetCurrentStep();
	return pStep ? ExpandVariables(pStep->GetMessage()) : std::string {};
}

ScenarioStep& ScenarioBase::AddStep(StepId ID, std::string Message, int DelayTicks)
{
	// insert_or_assign would need a default-constructible step; try_emplace keeps the
	// existing one and only records the order once
	auto [it, Inserted] = m_mSteps.try_emplace(ID, std::move(ID), std::move(Message), DelayTicks);
	if(Inserted)
	{
		it->second.AttachTo(this);
		it->second.m_OrderIndex = m_vStepOrder.size();
		m_vStepOrder.push_back(it->first);
	}

	return it->second;
}

int64_t ScenarioBase::CurrentStepStartTick() const
{
	const auto* pStep = GetCurrentStep();
	return pStep ? pStep->m_StartTick : 0;
}

void ScenarioBase::SetupFromBlueprint(const nlohmann::json& Blueprint)
{
	m_GroupPolicy.reset();
	if(Blueprint.is_object() && Blueprint.contains("group_policy"))
	{
		const auto& Policy = Blueprint["group_policy"];
		const auto Invalid = [this](const char* pReason)
		{
			m_InvalidBlueprint = true;
			dbg_msg("scenario", "scenario %d has invalid group_policy: %s", m_ScenarioID, pReason);
		};
		if(!IsGroupScenario())
			Invalid("only group scenarios (dungeon/world) may use it");
		else if(!Policy.is_object() || Policy.size() != 3 ||
			!Policy.contains("resolve_after") || !Policy.contains("min_participants") || !Policy.contains("min_ratio"))
			Invalid("expected exactly resolve_after, min_participants and min_ratio");
		else
		{
			const auto ReadBoundedInteger = [](const nlohmann::json& Value, int Min, int Max, int& Out)
			{
				if(!Value.is_number_integer())
					return false;
				if(Value.is_number_unsigned())
				{
					const uint64_t Number = Value.get<uint64_t>();
					if(Number < static_cast<uint64_t>(Min) || Number > static_cast<uint64_t>(Max))
						return false;
					Out = static_cast<int>(Number);
					return true;
				}
				const int64_t Number = Value.get<int64_t>();
				if(Number < Min || Number > Max)
					return false;
				Out = static_cast<int>(Number);
				return true;
			};

			int ResolveAfter = 0;
			int MinParticipants = 0;
			const auto& RatioValue = Policy["min_ratio"];
			double MinRatio = RatioValue.is_number() ? RatioValue.get<double>() : -1.0;
			// Authors think in percent: a value above 1 up to 100 is read as a percentage.
			if(MinRatio > 1.0 && MinRatio <= 100.0)
				MinRatio /= 100.0;
			if(!ReadBoundedInteger(Policy["resolve_after"], 1, 86400, ResolveAfter) ||
				!ReadBoundedInteger(Policy["min_participants"], 1, MAX_PLAYERS, MinParticipants) ||
				!std::isfinite(MinRatio) || MinRatio < 0.0 || MinRatio > 1.0)
				Invalid("resolve_after must be 1..86400, min_participants 1..MAX_PLAYERS and min_ratio 0..1 (or 0..100 as percent)");
			else
				m_GroupPolicy = GroupPolicy{ResolveAfter, MinParticipants, MinRatio};
		}
	}

	// parsing replaces the steps: a blueprint is read from scratch, never merged into
	// a previous run of the same object
	m_mSteps.clear();
	m_vStepOrder.clear();
	m_StartStepId.clear();

	if(!Blueprint.is_object() || !Blueprint.contains("steps") || !Blueprint["steps"].is_array())
	{
		m_InvalidBlueprint = true;
		dbg_msg("scenario", "scenario %d blueprint must contain a steps array", m_ScenarioID);
		return;
	}

	const auto& Steps = Blueprint["steps"];
	if(Steps.empty())
		return;

	for(size_t Index = 0; Index < Steps.size(); ++Index)
	{
		const auto& StepJson = Steps[Index];
		if(!StepJson.is_object())
		{
			m_InvalidBlueprint = true;
			dbg_msg("scenario", "scenario %d step %zu must be an object", m_ScenarioID, Index);
			continue;
		}

		try
		{
			const auto ID = StepJson.value("id", "");
			if(ID.empty() || ID == END_SCENARIO_STEP_ID || m_mSteps.contains(ID))
			{
				m_InvalidBlueprint = true;
				dbg_msg("scenario", "scenario %d step %zu has an empty, reserved or duplicate id '%s'", m_ScenarioID, Index, ID.c_str());
				continue;
			}

			const auto Message = StepJson.value("msg_info", "");
			const auto DelayIt = StepJson.find("delay");
			if(DelayIt != StepJson.end() && (!DelayIt->is_number_integer() ||
				(DelayIt->is_number_unsigned() ? DelayIt->get<uint64_t>() > std::numeric_limits<int>::max() :
					!std::in_range<int>(DelayIt->get<int64_t>()))))
			{
				m_InvalidBlueprint = true;
				dbg_msg("scenario", "scenario %d step '%s' has an invalid delay", m_ScenarioID, ID.c_str());
				continue;
			}
			int Delay = DelayIt == StepJson.end() ? -1 : DelayIt->get<int>();
			if(StepJson.contains("delay_s"))
			{
				if(DelayIt != StepJson.end())
					throw std::invalid_argument("delay_s conflicts with delay");
				Delay = ScenarioSecondsToTicks(ParseScenarioSeconds(StepJson, "delay_s"), Server() ? Server()->TickSpeed() : 0);
			}
			ScenarioStep& Step = AddStep(ID, Message, Delay);
			Step.Setup(StepJson);
		}
		catch(const std::exception& e)
		{
			m_InvalidBlueprint = true;
			dbg_msg("scenario", "scenario %d has invalid step fields at index %zu: %s", m_ScenarioID, Index, e.what());
		}
	}

	// call_step_id is a subroutine edge, not an ordinary branch. Reject recursive
	// call graphs before any component OnStart side effects can run. Ordinary scenario
	// loops remain valid because only the explicit call_step_id edges are traversed.
	std::map<StepId, uint8_t, std::less<>> CallVisitState;
	std::function<bool(const StepId&)> HasRecursivePhaseCall = [&](const StepId& StepID)
	{
		auto& State = CallVisitState[StepID];
		if(State == 1)
			return true;
		if(State == 2)
			return false;

		State = 1;
		const auto It = m_mSteps.find(StepID);
		if(It != m_mSteps.end())
		{
			const auto& CalledStepID = It->second.GetCallStepId();
			if(!CalledStepID.empty() && m_mSteps.contains(CalledStepID) && HasRecursivePhaseCall(CalledStepID))
			{
				dbg_msg("scenario", "scenario %d has a recursive phase call at step '%s' -> '%s'",
					m_ScenarioID, StepID.c_str(), CalledStepID.c_str());
				return true;
			}
		}
		State = 2;
		return false;
	};
	for(const auto& [StepID, Step] : m_mSteps)
	{
		(void)Step;
		if(HasRecursivePhaseCall(StepID))
		{
			m_InvalidBlueprint = true;
			break;
		}
	}

	// the first step of the blueprint starts the scenario
	if(!m_vStepOrder.empty())
		m_StartStepId = m_vStepOrder.front();
	try
	{
		SetupCutscenes(Blueprint);
	}
	catch(const std::exception& Error)
	{
		m_InvalidBlueprint = true;
		dbg_msg("cutscene", "scenario=%d invalid groups: %s", m_ScenarioID, Error.what());
	}
	const auto Triggers = Blueprint.find("triggers");
	if(Triggers != Blueprint.end() && Triggers->is_array() && !Triggers->empty())
		m_pEvents = std::make_unique<ScenarioEvents>(*this, *Triggers);
}

bool ScenarioBase::IsParticipantActive(int ClientID) const
{
	if(!IsParticipant(ClientID) || !GS())
		return false;
	const auto* pPlayer = GS()->GetPlayer(ClientID);
	const auto* pCharacter = pPlayer ? pPlayer->GetCharacter() : nullptr;
	return pCharacter && pCharacter->IsAlive();
}

bool ScenarioBase::IsGroupQuorumActive() const
{
	const IServer* pServer = Server();
	if(!m_GroupPolicy || !IsGroupScenario() || !m_Running || !pServer)
		return false;

	const int64_t ResolveAfterTicks = int64_t(m_GroupPolicy->m_ResolveAfterSeconds) *
		std::max(1, pServer->TickSpeed());
	return int64_t(pServer->Tick()) - m_ScenarioStartTick >= ResolveAfterTicks;
}

int ScenarioBase::GetParticipantCount() const
{
	int Count = 0;
	ForEachClientID([&Count](int) { ++Count; });
	return Count;
}

int ScenarioBase::GetEntireGroupRequired(int TotalParticipants) const
{
	if(TotalParticipants <= 0)
		return 0;
	if(!m_GroupPolicy)
		return TotalParticipants;

	// The denominator is the current scenario roster, not just survivors. This prevents
	// a large group from collapsing to a one-player quorum when most members are dead.
	// The requirement is clamped to the roster: with fewer participants than the
	// configured minimum, everyone present is required instead of an unreachable count.
	const int RequiredByRatio = static_cast<int>(std::ceil(TotalParticipants * m_GroupPolicy->m_MinRatio));
	return std::clamp(std::max(m_GroupPolicy->m_MinParticipants, RequiredByRatio), 1, TotalParticipants);
}

bool ScenarioBase::IsEntireGroupSatisfied(int TotalParticipants, int ActiveParticipants, int SatisfiedParticipants) const
{
	if(TotalParticipants <= 0 || ActiveParticipants < 0 || ActiveParticipants > TotalParticipants ||
		SatisfiedParticipants < 0 || SatisfiedParticipants > ActiveParticipants)
		return false;
	if(!IsGroupQuorumActive())
		return SatisfiedParticipants == TotalParticipants;

	const int Required = GetEntireGroupRequired(TotalParticipants);
	return ActiveParticipants >= Required && SatisfiedParticipants >= Required;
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

	m_InvalidBlueprint = false;
	m_PlayedSounds.clear();
	m_DetachedClients.clear();
	m_SkippedCutscenes.clear();
	m_Variables.clear();
	m_SpawnedTags.clear();
	m_pEvents.reset();
	m_QueuedStep.reset();
	m_PhaseReturnStepId.reset();
	OnSetupScenario();
	if(m_InvalidBlueprint)
	{
		dbg_msg("scenario", "scenario %d was not started because its blueprint contains invalid steps or components", m_ScenarioID);
		m_pEvents.reset();
		m_mSteps.clear();
		m_vStepOrder.clear();
		m_StartStepId.clear();
		return;
	}

	if(m_StartStepId.empty() && !m_vStepOrder.empty())
		m_StartStepId = m_vStepOrder.front();

	if(m_StartStepId.empty() || !m_mSteps.contains(m_StartStepId))
		return;

	m_CompleteRequested = false;
	m_ScenarioStartTick = Server() ? int64_t(Server()->Tick()) : 0;
	m_Running = true;
	m_CurrentStepId = m_StartStepId;
	if(m_pEvents)
		m_pEvents->Start();
	OnScenarioStart();

	EnterStep(m_StartStepId);
}

CPlayerBot* ScenarioBase::FindScenarioMob(int ClientID, int MobID) const
{
	auto* pBot = GS() ? dynamic_cast<CPlayerBot*>(GS()->GetPlayer(ClientID)) : nullptr;
	return pBot && pBot->GetBotType() == TYPE_BOT_MOB && pBot->GetBotMobID() == MobID ? pBot : nullptr;
}

void ScenarioBase::DespawnScenarioMob(int ClientID, int MobID, bool KillCharacter) const
{
	auto* pBot = FindScenarioMob(ClientID, MobID);
	if(!pBot || pBot->IsMarkedForDestroy())
		return;
	pBot->m_WantSpawn = false;
	if(KillCharacter && pBot->GetCharacter() && pBot->GetCharacter()->IsAlive())
		pBot->KillCharacter(WEAPON_WORLD);
	// the death prepares a respawn (PrepareRespawnTick): cancel it again
	pBot->m_WantSpawn = false;
	pBot->MarkForDestroy();
}

void ScenarioBase::AddTagged(const std::string& Tag, const CPlayerBot& Bot, bool KeepScenario)
{
	m_TaggedMobs[Tag].insert_or_assign(Bot.GetCID(), TaggedMob{Bot.GetBotMobID(), KeepScenario});
	if(!Tag.empty())
		m_SpawnedTags.emplace(Tag);
}

int ScenarioBase::TagAlive(std::string_view Tag) const
{
	const auto It = m_TaggedMobs.find(Tag);
	if(It == m_TaggedMobs.end())
		return 0;
	return static_cast<int>(std::ranges::count_if(It->second, [this](const auto& Entry)
	{
		const auto* pBot = FindScenarioMob(Entry.first, Entry.second.m_MobID);
		if(!pBot || pBot->IsMarkedForDestroy())
			return false;
		const auto* pCharacter = pBot->GetCharacter();
		return pCharacter ? pCharacter->IsAlive() : pBot->m_WantSpawn;
	}));
}

int ScenarioBase::TagHealth(std::string_view Tag) const
{
	if(!WasTagSpawned(Tag))
		return 100;
	const auto It = m_TaggedMobs.find(Tag);
	if(It == m_TaggedMobs.end())
		return 0;
	std::optional<int> Lowest;
	bool Pending = false;
	for(const auto& [ClientID, Mob] : It->second)
	{
		const auto* pBot = FindScenarioMob(ClientID, Mob.m_MobID);
		if(!pBot || pBot->IsMarkedForDestroy())
			continue;
		const auto* pCharacter = pBot->GetCharacter();
		if(!pCharacter)
		{
			Pending |= pBot->m_WantSpawn;
			continue;
		}
		if(!pCharacter->IsAlive())
			continue;
		const int64_t MaxHealth = std::max(1, pBot->GetMaxHealth());
		const int Percent = static_cast<int>(std::clamp<int64_t>(int64_t{pCharacter->Health()} * 100 / MaxHealth, 0, 100));
		Lowest = Lowest ? std::min(*Lowest, Percent) : Percent;
	}
	// a group still waiting to spawn is untouched
	return Lowest.value_or(Pending ? 100 : 0);
}

int ScenarioBase::TagPending(std::string_view Tag) const
{
	const auto It = m_TaggedMobs.find(Tag);
	if(It == m_TaggedMobs.end())
		return 0;
	return static_cast<int>(std::ranges::count_if(It->second, [this](const auto& Entry)
	{
		const auto* pBot = FindScenarioMob(Entry.first, Entry.second.m_MobID);
		return pBot && !pBot->IsMarkedForDestroy() && !pBot->GetCharacter() && pBot->m_WantSpawn;
	}));
}

void ScenarioBase::ForEachTagged(std::string_view Tag, const std::function<void(CPlayerBot&)>& Func)
{
	const auto It = m_TaggedMobs.find(Tag);
	if(It == m_TaggedMobs.end())
		return;
	std::erase_if(It->second, [this, &Func](const auto& Entry)
	{
		auto* pBot = FindScenarioMob(Entry.first, Entry.second.m_MobID);
		if(!pBot || pBot->IsMarkedForDestroy())
			return true;
		if(const auto* pCharacter = pBot->GetCharacter())
		{
			if(!pCharacter->IsAlive())
				return true;
			Func(*pBot);
		}
		return false;
	});
	if(It->second.empty())
		m_TaggedMobs.erase(It);
}

int ScenarioBase::CountTagged(std::string_view Tag)
{
	int Count = 0;
	ForEachTagged(Tag, [&](CPlayerBot&) { ++Count; });
	return Count;
}

bool ScenarioBase::HasPendingTagged(std::string_view Tag) const
{
	const auto It = m_TaggedMobs.find(Tag);
	return It != m_TaggedMobs.end() && std::ranges::any_of(It->second, [this](const auto& Entry)
	{
		const auto* pBot = FindScenarioMob(Entry.first, Entry.second.m_MobID);
		return pBot && !pBot->IsMarkedForDestroy() && !pBot->GetCharacter() && pBot->m_WantSpawn;
	});
}

bool ScenarioBase::IsTagged(std::string_view Tag, const CPlayer& Player) const
{
	const auto It = m_TaggedMobs.find(Tag);
	if(It == m_TaggedMobs.end())
		return false;
	const auto Mob = It->second.find(Player.GetCID());
	return Mob != It->second.end() && FindScenarioMob(Player.GetCID(), Mob->second.m_MobID) == &Player;
}

void ScenarioBase::DespawnTagged(std::string_view Tag)
{
	const auto It = m_TaggedMobs.find(Tag);
	if(It == m_TaggedMobs.end())
		return;
	auto Mobs = std::move(It->second);
	m_TaggedMobs.erase(It);
	for(const auto& [ClientID, Mob] : Mobs)
		DespawnScenarioMob(ClientID, Mob.m_MobID, true);
}

ScenarioBase::MobPin& ScenarioBase::FreshMobPin(CPlayerBot& Bot)
{
	auto& Pin = m_MobPins[Bot.GetCID()];
	// the slot can already belong to another mob: a stored pointer of a dead mob is never restored
	if(Pin.m_pBot != &Bot)
		Pin = MobPin{&Bot, {}, 0, 0, false, false};
	return Pin;
}

void ScenarioBase::RestoreMobPin(CPlayerBot& Bot, const MobPin& Pin) const
{
	auto* pChr = Bot.GetCharacter();
	if(!pChr || !pChr->IsAlive())
		return;
	pChr->SetScenarioPositionPinned(false, Pin.m_Pos);
	pChr->SetScenarioMovementDisabled(Pin.m_MovementDisabled);
}

void ScenarioBase::PinMob(CPlayerBot& Bot)
{
	auto* pChr = Bot.GetCharacter();
	if(!pChr || !pChr->IsAlive())
		return;

	auto& Pin = FreshMobPin(Bot);
	if(!Pin.m_Pins)
	{
		Pin.m_Pos = pChr->GetPos();
		Pin.m_MovementDisabled = pChr->m_Core.m_MovingDisabled;
	}
	++Pin.m_Pins;
	pChr->SetScenarioPositionPinned(true, Pin.m_Pos);
}

void ScenarioBase::UnpinMob(CPlayerBot& Bot)
{
	const auto It = m_MobPins.find(Bot.GetCID());
	if(It == m_MobPins.end() || It->second.m_pBot != &Bot || !It->second.m_Pins)
		return;

	It->second.m_Pins = std::max(0, It->second.m_Pins - 1);
	if(It->second.m_Pins)
		return;
	RestoreMobPin(Bot, It->second);
	if(!It->second.m_Shields)
		m_MobPins.erase(It);
}

void ScenarioBase::EnforceMobPin(CPlayerBot& Bot)
{
	const auto It = m_MobPins.find(Bot.GetCID());
	if(It == m_MobPins.end() || It->second.m_pBot != &Bot || !It->second.m_Pins)
		return;

	if(auto* pChr = Bot.GetCharacter(); pChr && pChr->IsAlive())
		pChr->PinPosition(It->second.m_Pos);
}

void ScenarioBase::ShieldMob(CPlayerBot& Bot, bool Invulnerable)
{
	auto& Pin = FreshMobPin(Bot);
	if(!Pin.m_Shields)
		Pin.m_Invulnerable = Bot.GetMobInfo().m_Invulnerable;
	++Pin.m_Shields;
	Bot.GetMobInfo().m_Invulnerable = Invulnerable;
}

void ScenarioBase::UnshieldMob(CPlayerBot& Bot)
{
	const auto It = m_MobPins.find(Bot.GetCID());
	if(It == m_MobPins.end() || It->second.m_pBot != &Bot || !It->second.m_Shields)
		return;

	It->second.m_Shields = std::max(0, It->second.m_Shields - 1);
	if(!It->second.m_Shields)
		Bot.GetMobInfo().m_Invulnerable = It->second.m_Invulnerable;
	if(!It->second.m_Pins && !It->second.m_Shields)
		m_MobPins.erase(It);
}

void ScenarioBase::PruneMobPins()
{
	for(auto It = m_MobPins.begin(); It != m_MobPins.end(); )
	{
		auto* pBot = GS() ? dynamic_cast<CPlayerBot*>(GS()->GetPlayer(It->first)) : nullptr;
		if(!pBot || pBot != It->second.m_pBot || pBot->IsMarkedForDestroy() || !pBot->GetCharacter() ||
			!pBot->GetCharacter()->IsAlive())
		{
			// a mob that died or left must not leave its counts behind
			if(pBot && pBot == It->second.m_pBot)
			{
				if(It->second.m_Shields)
					pBot->GetMobInfo().m_Invulnerable = It->second.m_Invulnerable;
				RestoreMobPin(*pBot, It->second);
			}
			It = m_MobPins.erase(It);
			continue;
		}
		++It;
	}
}

void ScenarioBase::ClearMobPins()
{
	for(const auto& [ClientID, Pin] : m_MobPins)
	{
		auto* pBot = GS() ? dynamic_cast<CPlayerBot*>(GS()->GetPlayer(ClientID)) : nullptr;
		if(!pBot || pBot != Pin.m_pBot)
			continue;
		if(Pin.m_Shields)
			pBot->GetMobInfo().m_Invulnerable = Pin.m_Invulnerable;
		RestoreMobPin(*pBot, Pin);
	}
	m_MobPins.clear();
}

void ScenarioBase::ClearTagged(bool KeepScenario)
{
	std::vector<std::pair<int, int>> vCleanup;
	for(auto& [Tag, Mobs] : m_TaggedMobs)
	{
		std::erase_if(Mobs, [&](const auto& Entry)
		{
			if(KeepScenario && Entry.second.m_KeepScenario)
				return false;
			vCleanup.emplace_back(Entry.first, Entry.second.m_MobID);
			return true;
		});
	}
	std::erase_if(m_TaggedMobs, [](const auto& Entry) { return Entry.second.empty(); });
	for(const auto& [ClientID, MobID] : vCleanup)
		DespawnScenarioMob(ClientID, MobID, true);
}

CPlayerBot* ScenarioBase::CreateActor(const std::string& Tag, ScenarioActors::CreateParams Params)
{
	CPlayerBot* pBot = m_Actors.Create(GS(), Tag, std::move(Params), GetClientsMask());
	if(pBot)
		SyncActors();
	return pBot;
}

std::optional<vec2> ScenarioBase::ActorPosition(std::string_view Tag) const
{
	const CPlayerBot* pBot = m_Actors.Find(Tag);
	const CCharacter* pChr = pBot ? pBot->GetCharacter() : nullptr;
	return pChr && pChr->IsAlive() ? std::optional<vec2>(pChr->GetPos()) : std::nullopt;
}

std::optional<vec2> ScenarioBase::ResolveActorRef(ActorRef& Ref, vec2 From) const
{
	Ref.m_ClientID = -1;
	switch(Ref.m_Kind)
	{
		case ActorRef::EKind::Point:
			return Ref.m_Pos;

		case ActorRef::EKind::Actor:
		{
			const CPlayerBot* pBot = m_Actors.Find(Ref.m_Tag);
			const CCharacter* pChr = pBot ? pBot->GetCharacter() : nullptr;
			if(!pChr || !pChr->IsAlive())
				return std::nullopt;
			Ref.m_ClientID = pBot->GetCID();
			return pChr->GetPos();
		}

		case ActorRef::EKind::Player:
		{
			// the nearest participant with a character: in a group the actor turns to whoever
			// is closest, in a single-player scenario it is always the one player
			std::optional<vec2> Best;
			float BestDistance = 0.0f;
			ForEachClientID([&](int ClientID)
			{
				const CPlayer* pPlayer = GS()->GetPlayer(ClientID);
				const CCharacter* pChr = pPlayer ? pPlayer->GetCharacter() : nullptr;
				if(!pChr || !pChr->IsAlive())
					return;
				const float Distance = distance_squared(From, pChr->GetPos());
				if(!Best || Distance < BestDistance)
				{
					Best = pChr->GetPos();
					BestDistance = Distance;
					Ref.m_ClientID = ClientID;
				}
			});
			return Best;
		}

		case ActorRef::EKind::Group:
		{
			// the participant nearest to the middle of the group: a real tee on the floor (the
			// middle itself may be in the air or in a wall), and the same one for every actor
			std::array<std::pair<int, vec2>, MAX_PLAYERS> aMembers;
			size_t Count = 0;
			vec2 Middle {};
			ForEachClientID([&](int ClientID)
			{
				const CPlayer* pPlayer = GS()->GetPlayer(ClientID);
				const CCharacter* pChr = pPlayer ? pPlayer->GetCharacter() : nullptr;
				if(!pChr || !pChr->IsAlive() || Count >= aMembers.size())
					return;
				aMembers[Count++] = {ClientID, pChr->GetPos()};
				Middle += pChr->GetPos();
			});
			if(Count == 0)
				return std::nullopt;
			Middle /= static_cast<float>(Count);
			const auto Best = std::ranges::min_element(aMembers.begin(), aMembers.begin() + Count,
				{}, [&](const auto& Member) { return distance_squared(Member.second, Middle); });
			Ref.m_ClientID = Best->first;
			return Best->second;
		}
	}
	return std::nullopt;
}

void ScenarioBase::SyncActors()
{
	m_Actors.ForEach([this](const std::string&, CPlayerBot& Bot, ScenarioActorState& State)
	{
		const CCharacter* pChr = Bot.GetCharacter();
		const vec2 From = pChr ? pChr->GetPos() : State.m_SpawnPos;

		if(State.m_Move && !State.m_Move->m_Target.IsPoint())
			ResolveActorRef(State.m_Move->m_Target, From);
		if(State.m_LookAt && !State.m_LookAt->IsPoint())
			ResolveActorRef(*State.m_LookAt, From);

		auto& Behavior = State.m_Behavior;
		if(Behavior.m_Mode == ActorBehavior::EMode::Follow)
			ResolveActorRef(Behavior.m_Target, From);

		// a participant reading the hammer dialogue holds the role (a scenario dialogue does not:
		// it is read at any distance)
		State.m_TalkingTo = -1;
		if(State.m_pDialog && !State.m_pDialog->empty())
		{
			ForEachClientID([&](int ClientID)
			{
				const CPlayer* pPlayer = GS()->GetPlayer(ClientID);
				if(State.m_TalkingTo < 0 && pPlayer && pPlayer->m_Dialog.IsTalkingTo(Bot.GetCID()))
					State.m_TalkingTo = ClientID;
			});
		}

		State.m_vEnemies.clear();
		if(!Behavior.m_Fight)
			return;

		// the mobs of this scenario only: a fighter never touches the mobs of the world
		const auto Collect = [&](const std::map<int, TaggedMob>& Mobs)
		{
			for(const auto& [ClientID, Mob] : Mobs)
			{
				const CPlayerBot* pMob = FindScenarioMob(ClientID, Mob.m_MobID);
				const CCharacter* pMobChr = pMob && !pMob->IsMarkedForDestroy() ? pMob->GetCharacter() : nullptr;
				if(pMobChr && pMobChr->IsAlive())
					State.m_vEnemies.emplace_back(ClientID, Mob.m_MobID);
			}
		};
		if(Behavior.m_FightTag.empty())
		{
			for(const auto& [Tag, Mobs] : m_TaggedMobs)
				Collect(Mobs);
		}
		else if(const auto It = m_TaggedMobs.find(Behavior.m_FightTag); It != m_TaggedMobs.end())
		{
			Collect(It->second);
		}
	});
}

void ScenarioBase::SetupCutscenes(const nlohmann::json& Blueprint)
{
	m_vCutscenes.clear();
	m_CutsceneSteps.clear();
	if(!Blueprint.contains("groups"))
		return;
	const auto& Groups = Blueprint.at("groups");
	if(!Groups.is_array() || Groups.size() > m_vStepOrder.size())
		throw std::invalid_argument("groups must be an array");

	std::set<std::string> IDs;
	for(const auto& Json : Groups)
	{
		if(!Json.value("skippable", false))
			continue;

		CutsceneGroup Group;
		Group.m_ID = Json.at("id").get<std::string>();
		Group.m_Invoke = Json.value("invoke", "immediately");
		const auto Awards = Json.value("awards", "none");
		const auto SkipMode = Json.value("skip_mode", "personal");
		Group.m_Vote = SkipMode == "vote";
		if(Group.m_ID.empty() || !IDs.insert(Group.m_ID).second || (SkipMode != "personal" && !Group.m_Vote) ||
			(Group.m_Vote && !Json.contains("skip_after")) ||
			(Awards != "none" && Awards != "grant"))
			throw std::invalid_argument("invalid id, skip_mode or awards");
		const int Speed = Server()->TickSpeed();
		Group.m_SkipAfter = ScenarioSecondsToTicks(ParseScenarioSeconds(Json, "skip_after", 3), Speed);
		Group.m_InvokeAfter = ScenarioSecondsToTicks(ParseScenarioSeconds(Json, "invoke_after", 3), Speed);
		const auto& Steps = Json.at("steps");
		if(!Steps.is_array() || Steps.empty())
			throw std::invalid_argument("group needs steps");
		size_t Last = 0;
		for(const auto& Value : Steps)
		{
			const auto ID = Value.get<StepId>();
			const auto It = m_mSteps.find(ID);
			if(It == m_mSteps.end() || !m_CutsceneSteps.emplace(ID, m_vCutscenes.size()).second)
				throw std::invalid_argument("unknown or shared group step");
			Last = std::max(Last, It->second.m_OrderIndex);
		}
		Group.m_SkipTo = Json.value("skip_to", Last + 1 < m_vStepOrder.size() ? m_vStepOrder[Last + 1] : END_SCENARIO_STEP_ID);
		if((Group.m_SkipTo != END_SCENARIO_STEP_ID && !m_mSteps.contains(Group.m_SkipTo)) ||
			std::find(Steps.begin(), Steps.end(), nlohmann::json(Group.m_SkipTo)) != Steps.end())
			throw std::invalid_argument("invalid skip_to");
		if(Group.m_Invoke == "enter_area")
		{
			const auto& Area = Json.at("area");
			Group.m_Center = vec2(Area.at("x").get<float>(), Area.at("y").get<float>());
			Group.m_Radius = Area.at("radius").get<float>();
			if(!std::isfinite(Group.m_Center->x) || !std::isfinite(Group.m_Center->y) ||
				!(Group.m_Radius > 0 && Group.m_Radius <= 32768))
				throw std::invalid_argument("invalid invocation area");
		}
		else if(Group.m_Invoke == "interact")
		{
			Group.m_Tag = Json.at("tag").get<std::string>();
			if(Group.m_Tag.empty())
				throw std::invalid_argument("interact needs an actor tag");
		}
		else if(Group.m_Invoke != "immediately" && Group.m_Invoke != "timer" && Group.m_Invoke != "event")
			throw std::invalid_argument("unknown invoke mode");
		for(const auto& Step : Blueprint.at("steps"))
		{
			if(std::find(Steps.begin(), Steps.end(), Step.at("id")) == Steps.end())
				continue;
			const auto Logic = Step.value("completion_logic", "all_of");
			const auto Components = Step.value("components", nlohmann::json::array());
			int64_t Length = Logic == "any_of" && !Components.empty() ? std::numeric_limits<int64_t>::max() : 0;
			for(const auto& Component : Components)
			{
				const auto Ticks = Component.find("execution_time");
				int64_t Duration = Ticks != Component.end() && Ticks->is_number_integer() ?
					std::max(0, Ticks->get<int>()) : ScenarioSecondsToTicks(ParseScenarioSeconds(Component, "execution_time_s"), Speed);
				const auto Type = Component.value("type", "");
				if(Type == "wait" && Component.contains("duration") && Component["duration"].is_number_integer())
					Duration = std::max(Duration, int64_t(Component["duration"].get<int>()) * Speed);
				if(Type == "camera" && Component.contains("keys"))
				{
					const auto& Keys = Component.at("keys");
					Duration = std::max(Duration, int64_t(ScenarioSecondsToTicks(ParseScenarioSeconds(Keys.back(), "t"), Speed)));
				}
				if(Type == "choice" && Component.value("mode", "") == "vote" && GetParticipantCount() > 1)
					Duration = std::max(Duration, int64_t(Component.at("timeout").get<int>()) * Speed);
				const int64_t At = ScenarioSecondsToTicks(ParseScenarioSeconds(Component, "at"), Speed);
				if(Logic == "sequential")
					Length = std::max(Length, At) + std::max<int64_t>(1, Duration);
				else if(Logic == "any_of")
					Length = std::min(Length, At + Duration);
				else
					Length = std::max(Length, At + Duration);
				Group.m_Grant |= Awards == "grant" && Component.value("type", "") == "scenario_complete" && Component.value("successful", true);
			}
			Group.m_PlannedTicks += std::max<int64_t>(std::max<int64_t>(1, Length), m_mSteps.at(Step.at("id").get<StepId>()).m_DelayTicks);
		}
		m_vCutscenes.push_back(std::move(Group));
	}
}

bool ScenarioBase::ClaimSound(const IStepComponent* pComponent)
{
	const auto* pStep = GetCurrentStep();
	const auto It = std::ranges::find_if(pStep->m_vComponents, [pComponent](const auto& pEntry) { return pEntry.get() == pComponent; });
	return m_PlayedSounds.emplace(m_CurrentStepId, It - pStep->m_vComponents.begin()).second;
}

void ScenarioBase::GrantCompletionRewards(CPlayer* pPlayer) const
{
	for(const auto& Reward : m_vRewards)
	{
		if(!CItemDescription::Data().contains(Reward.m_ItemID))
			continue;
		auto* pItem = pPlayer->GetItem(Reward.m_ItemID);
		if(!pItem || random_float(100.0f) > Reward.m_Chance)
			continue;

		pItem->Add(Reward.m_Value, 0, 0, 0, false);
		GS()->Chat(pPlayer->GetCID(), "Scenario reward: {} x{}.", pItem->Info()->GetName(), Reward.m_Value);
	}
}

StepId ScenarioBase::ResolveCutsceneTarget(StepId Target) const
{
	for(size_t Count = 0; Count <= m_vCutscenes.size(); ++Count)
	{
		const auto It = m_CutsceneSteps.find(Target);
		if(It == m_CutsceneSteps.end() || !m_SkippedCutscenes.contains(It->second))
			return Target;
		Target = m_vCutscenes[It->second].m_SkipTo;
	}
	return END_SCENARIO_STEP_ID;
}

void ScenarioBase::EnterStep(const StepId& ID, bool Invoked)
{
	const auto It = m_CutsceneSteps.find(ID);
	if(m_ActiveCutscene && (It == m_CutsceneSteps.end() || It->second != *m_ActiveCutscene))
		EndCutscene("ended");
	m_CurrentStepId = ID;
	m_StepArrivalTick = Server() ? Server()->Tick() : 0;
	m_CutsceneInvoked = Invoked;
	m_StepStarted = false;
	TryStartStep();
}

bool ScenarioBase::TryStartStep()
{
	if(m_StepStarted)
		return true;
	if(const auto It = m_CutsceneSteps.find(m_CurrentStepId); It != m_CutsceneSteps.end() && !m_ActiveCutscene)
	{
		const auto& Group = m_vCutscenes[It->second];
		bool Ready = Group.m_Invoke == "immediately" ||
			(Group.m_Invoke == "timer" && Server()->Tick() - m_StepArrivalTick >= Group.m_InvokeAfter) ||
			((Group.m_Invoke == "event" || Group.m_Invoke == "interact") && m_CutsceneInvoked);
		if(Group.m_Center)
			ForEachClientID([&](int ClientID)
			{
				if(const auto* pCharacter = GS()->GetPlayerChar(ClientID))
					Ready |= distance(pCharacter->GetPos(), *Group.m_Center) <= Group.m_Radius;
			});
		if(!Ready)
			return false;
		m_ActiveCutscene = It->second;
		m_SkipBallot.Clear();
		m_CutsceneTick = Server()->Tick();
		dbg_msg("cutscene", "scenario=%d group=%s event=start tick=%d planned_ticks=%lld", m_ScenarioID,
			Group.m_ID.c_str(), Server()->Tick(), static_cast<long long>(Group.m_PlannedTicks));
		ForEachClientID([this, &Group](int ClientID)
		{
			GS()->Chat(ClientID, "Use /skip to skip this cutscene after {} seconds.",
				double(Group.m_SkipAfter) / Server()->TickSpeed());
		});
	}
	m_StepStarted = true;
	if(auto* pStep = GetCurrentStep())
		pStep->Start();
	return true;
}

void ScenarioBase::EndCutscene(const char* pEvent)
{
	if(!m_ActiveCutscene)
		return;
	const auto& Group = m_vCutscenes[*m_ActiveCutscene];
	dbg_msg("cutscene", "scenario=%d group=%s event=%s tick=%d elapsed_ticks=%lld planned_ticks=%lld", m_ScenarioID,
		Group.m_ID.c_str(), pEvent, Server()->Tick(), static_cast<long long>(Server()->Tick() - m_CutsceneTick),
		static_cast<long long>(Group.m_PlannedTicks));
	m_ActiveCutscene.reset();
	ClearCinematic();
}

unsigned ScenarioBase::ParticipantRevision(int ClientID) const
{
	const auto It = m_ParticipantRevisions.find(ClientID);
	return It == m_ParticipantRevisions.end() ? 0 : It->second;
}

bool ScenarioBase::IsVoteEligible(int ClientID, unsigned Revision) const
{
	return ParticipantRevision(ClientID) == Revision && IsParticipantActive(ClientID);
}

void ScenarioBase::SkipCutsceneGroup()
{
	const size_t Index = *m_ActiveCutscene;
	const auto& Group = m_vCutscenes[Index];
	ForEachClientID([&](int ClientID)
	{
		dbg_msg("cutscene", "scenario=%d group=%s event=skipped client=%d tick=%d elapsed_ticks=%lld",
			m_ScenarioID, Group.m_ID.c_str(), ClientID, Server()->Tick(), static_cast<long long>(Server()->Tick() - m_CutsceneTick));
		if(Group.m_Grant)
			if(auto* pPlayer = GS()->GetPlayer(ClientID))
				GrantCompletionRewards(pPlayer);
	});
	m_SkippedCutscenes.insert(Index);
	m_QueuedStep.reset();
	EndCutscene("ended");
	AdvanceStep(Group.m_SkipTo);
}

bool ScenarioBase::TickCutsceneVote(bool Announce)
{
	if(!m_ActiveCutscene || m_CompleteRequested || !m_vCutscenes[*m_ActiveCutscene].m_Vote ||
		Server()->Tick() - m_CutsceneTick < m_vCutscenes[*m_ActiveCutscene].m_SkipAfter)
		return false;

	const auto Counts = m_SkipBallot.Count([this](int ID, unsigned Revision) { return IsVoteEligible(ID, Revision); });
	int Active = 0;
	ForEachClientID([&](int ID) { Active += IsParticipantActive(ID); });
	if(Counts[0] > Active / 2)
	{
		dbg_msg("cutscene", "scenario=%d group=%s event=majority yes=%d no=%d active=%d tick=%d",
			m_ScenarioID, m_vCutscenes[*m_ActiveCutscene].m_ID.c_str(), Counts[0], Counts[1], Active, Server()->Tick());
		SkipCutsceneGroup();
		return true;
	}
	if(Announce && IsSecondBoundary())
		ForEachClientID([&](int ID)
		{
			GS()->Broadcast(ID, BroadcastPriority::GameAlert, Server()->TickSpeed(),
				"Skip cutscene: {} / {}. /skip or /skip no", Counts[0], Active);
		});
	return false;
}

bool ScenarioBase::HandleCutsceneCommand(int ClientID, bool Skip, bool Support)
{
	if(!m_Running || m_CompleteRequested || !IsParticipantActive(ClientID))
		return false;
	if(!Skip)
	{
		const auto It = m_CutsceneSteps.find(m_CurrentStepId);
		if(m_StepStarted || It == m_CutsceneSteps.end() || m_vCutscenes[It->second].m_Invoke != "interact")
			return false;
		const auto Position = ActorPosition(m_vCutscenes[It->second].m_Tag);
		m_CutsceneInvoked = Position && distance(GS()->GetPlayerChar(ClientID)->GetPos(), *Position) <= 96;
		return m_CutsceneInvoked;
	}
	if(!m_ActiveCutscene)
		return false;

	const size_t Index = *m_ActiveCutscene;
	const auto& Group = m_vCutscenes[Index];
	if(Server()->Tick() - m_CutsceneTick < Group.m_SkipAfter)
	{
		GS()->Chat(ClientID, "This cutscene cannot be skipped yet.");
		return true;
	}

	if(Group.m_Vote)
	{
		m_SkipBallot.Cast(ClientID, Support ? 0 : 1, ParticipantRevision(ClientID));
		dbg_msg("cutscene", "scenario=%d group=%s event=vote client=%d support=%d tick=%d",
			m_ScenarioID, Group.m_ID.c_str(), ClientID, Support, Server()->Tick());
		TickCutsceneVote(false);
		return true;
	}
	if(!Support)
		return false;

	const bool Shared = GetParticipantCount() > 1;
	if(Shared && Group.m_SkipTo != END_SCENARIO_STEP_ID)
	{
		m_DetachedClients.insert(ClientID);
		const int ID = GS()->ScenarioPlayerManager()->RegisterScenario<CutsceneContinuation>(ClientID, GetSceneKind(), m_Blueprint,
			[&](CutsceneContinuation& Run)
			{
				Run.m_SkippedCutscenes = m_SkippedCutscenes;
				Run.m_SkippedCutscenes.insert(Index);
				Run.m_StartStepId = Run.ResolveCutsceneTarget(Group.m_SkipTo);
				Run.m_Variables = m_Variables;
				Run.m_PlayedSounds = m_PlayedSounds;
				Run.m_Lives = m_Lives;
				Run.m_ScenarioFlags = m_ScenarioFlags;
				Run.m_SpawnPos = m_SpawnPos;
				Run.m_vRewards = m_vRewards;
			});
		if(ID < 0)
		{
			m_DetachedClients.erase(ClientID);
			GS()->Chat(ClientID, "The cutscene continuation could not start.");
			return true;
		}
	}
	else if(Shared)
		m_DetachedClients.insert(ClientID);

	dbg_msg("cutscene", "scenario=%d group=%s event=skipped client=%d tick=%d elapsed_ticks=%lld",
		m_ScenarioID, Group.m_ID.c_str(), ClientID, Server()->Tick(),
		static_cast<long long>(Server()->Tick() - m_CutsceneTick));
	if(Group.m_Grant)
		GrantCompletionRewards(GS()->GetPlayer(ClientID));
	ClearCinematic(ClientID);
	if(!Shared)
	{
		m_SkippedCutscenes.insert(Index);
		m_QueuedStep.reset();
		EndCutscene("ended");
		AdvanceStep(Group.m_SkipTo);
	}
	return true;
}

void ScenarioBase::SetCinematic(bool On)
{
	ForEachClientID([&](int ClientID)
	{
		auto* pCharacter = GS()->GetPlayerChar(ClientID);
		if(On)
		{
			if(pCharacter)
			{
				m_CinematicClients.insert(ClientID);
				pCharacter->PushCinematic(this);
			}
		}
		else if(pCharacter)
			pCharacter->PopCinematic(this);
	});
}

void ScenarioBase::ClearCinematic(int ClientID)
{
	if(!m_CinematicClients.erase(ClientID))
		return;
	if(auto* pCharacter = GS()->GetPlayerChar(ClientID))
		pCharacter->ClearCinematic(this);
}

void ScenarioBase::ClearCinematic()
{
	while(!m_CinematicClients.empty())
		ClearCinematic(*m_CinematicClients.begin());
}

void ScenarioBase::Stop()
{
	if(!m_Running)
		return;

	m_pEvents.reset();
	m_QueuedStep.reset();
	m_PhaseReturnStepId.reset();

	if(m_StepStarted && !IsFinished())
	{
		if(ScenarioStep* pStep = GetCurrentStep())
			pStep->End();
	}
	m_StepStarted = false;
	EndCutscene("stopped");
	m_MobAttackPreviewTicks.clear();
	// an attack that never ended (finished scenario, stopped run) must not keep a mob pinned
	ClearMobPins();
	ClearCinematic();

	// the doors and the actors belong to the scenario, not to a step: they disappear with it
	m_Doors.Clear();
	m_Actors.Clear();
	ClearTagged(false);
	m_SpawnedTags.clear();

	m_Running = false;
	m_CurrentStepId = END_SCENARIO_STEP_ID;
	m_GroupPolicy.reset();
	m_ScenarioStartTick = 0;
	OnScenarioEnd();
}

void ScenarioBase::Tick()
{
	if(!m_Running || IsFinished())
		return;

	// participants can join or leave while the scenario runs; the doors and the actors follow
	// them even while the steps are paused, so a door never stops the wrong players and an actor
	// is seen by the participants only. Without either there is nothing to sync, so the mask is
	// not built at all (most steps never create one).
	if(!m_Doors.IsEmpty() || !m_Actors.IsEmpty())
	{
		const int64_t ClientsMask = GetClientsMask();
		m_Doors.SetClientMask(ClientsMask);
		m_Actors.SetClientMask(ClientsMask);
	}
	if(!m_Actors.IsEmpty())
		SyncActors();
	// a mob that died or was despawned mid-round leaves its pins behind: drop them here, the
	// attack component only returns the state of the mobs it still sees
	if(!m_MobPins.empty())
		PruneMobPins();

	if(OnStopConditions())
	{
		Stop();
		return;
	}

	if(TickCutsceneVote())
		return;

	constexpr size_t MAX_IMMEDIATE_TRANSITIONS = 64;
	std::array<std::string_view, 8> aRecentSteps {};
	size_t ImmediateTransitions = 0;
	const auto RecordTransition = [&](const StepId& ID)
	{
		aRecentSteps[ImmediateTransitions % aRecentSteps.size()] = ID;
		++ImmediateTransitions;
	};
	if(m_QueuedStep)
	{
		if(const auto* pStep = GetCurrentStep())
			RecordTransition(pStep->GetID());
		AdvanceStep(std::exchange(m_QueuedStep, std::nullopt), true);
		if(!m_Running)
			return;
	}

	if(!TryStartStep())
		return;

	if(auto* pStep = GetCurrentStep(); pStep && pStep->m_TimeoutTick && Server()->Tick() >= pStep->m_TimeoutTick)
	{
		AdvanceStep(pStep->m_TimeoutStepId.empty() ? std::nullopt : std::optional<StepId>(pStep->m_TimeoutStepId));
		return;
	}

	if(OnPauseConditions())
		return;

	while(m_Running)
	{
		ScenarioStep* pStep = GetCurrentStep();
		if(!pStep)
		{
			Stop();
			return;
		}

		if(!TryStartStep())
			return;
		pStep->Tick();
		if(m_CompleteRequested)
		{
			m_CompleteRequested = false;
			EndCutscene("ended");
			OnScenarioComplete();
			Stop();
			return;
		}
		if(!pStep->IsCompleted())
			return;

		const bool ChainImmediate = pStep->m_ChainImmediate;
		if(ChainImmediate)
		{
			if(ImmediateTransitions == MAX_IMMEDIATE_TRANSITIONS)
			{
				std::string Chain;
				for(size_t Index = ImmediateTransitions - aRecentSteps.size(); Index < ImmediateTransitions; ++Index)
				{
					Chain += aRecentSteps[Index % aRecentSteps.size()];
					Chain += " -> ";
				}
				dbg_msg("scenario", "scenario %d exceeded 64 immediate transitions: %s%s",
					m_ScenarioID, Chain.c_str(), m_CurrentStepId.c_str());
				Stop();
				return;
			}
			RecordTransition(pStep->GetID());
		}
		AdvanceStep();
		if(!ChainImmediate)
			return;
	}
}

void ScenarioBase::AdvanceStep(std::optional<StepId> Target, bool EventInvocation)
{
	if(IsFinished())
		return;

	ScenarioStep* pStep = GetCurrentStep();
	if(!pStep)
	{
		Stop();
		return;
	}

	if(m_StepStarted)
		pStep->End();
	ClearTagged(true);

	// An explicit transition (a component link, the step timeout target, a trigger goto) wins
	// over the return address of a phase and leaves it.
	const bool Redirected = Target.has_value();
	std::optional<StepId> NextStepId = Redirected ? std::move(Target) : m_StepStarted ? pStep->GetBranchTarget() : std::nullopt;
	std::optional<StepId> ReturnStepId = std::exchange(m_PhaseReturnStepId, std::nullopt);
	if(!NextStepId)
	{
		const size_t NextIndex = pStep->m_OrderIndex + 1;
		if(ReturnStepId)
			NextStepId = std::move(ReturnStepId);
		else if(NextIndex < m_vStepOrder.size())
			NextStepId = m_vStepOrder[NextIndex];
	}

	// call_step_id: a completed step runs the called step first and continues afterwards. A phase
	// calling another phase passes its own return address on, so one address is always enough.
	if(const StepId& CalledStepId = pStep->GetCallStepId(); !Redirected && m_mSteps.contains(CalledStepId))
	{
		m_PhaseReturnStepId = NextStepId.value_or(END_SCENARIO_STEP_ID);
		NextStepId = CalledStepId;
	}

	if(NextStepId)
		NextStepId = ResolveCutsceneTarget(std::move(*NextStepId));
	if(!NextStepId || *NextStepId == END_SCENARIO_STEP_ID || !m_mSteps.contains(*NextStepId))
	{
		// The current step has already ended above.
		if(!NextStepId || *NextStepId == END_SCENARIO_STEP_ID)
			EndCutscene("ended");
		m_CurrentStepId = END_SCENARIO_STEP_ID;
		Stop();
		return;
	}

	EnterStep(*NextStepId, EventInvocation);
}
