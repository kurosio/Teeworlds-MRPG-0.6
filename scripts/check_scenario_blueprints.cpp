// Offline smoke test. Link with the server objects in place of its main entry point.
// Input: one JSON object per line, with "mode" and "steps" for a single event.
#include <scenarios/base/scenario_base.h>
#include <scenarios/entities/shootmarker_objective.h>
#include <scenarios/base/scenario_base_group.h>
#include <scenarios/base/component_registry.h>

#include <iostream>

namespace
{
class BlueprintCheck final : public ScenarioBase
{
	std::string_view m_Finish;

public:
	explicit BlueprintCheck(std::string_view Mode) :
		m_Finish(Mode == "world" ? "world_complete" : Mode == "dungeon" ? "dungeon_complete" : "") {}
	std::string_view CompletionComponent() const override { return m_Finish; }
	bool IsGroupScenario() const override { return !m_Finish.empty(); }
	using ScenarioBase::SetupFromBlueprint;
};

class Once final : public StepComponent
{
	void OnActiveImpl() override
	{
		++m_Calls;
		Finish();
	}

public:
	int m_Calls {};
	Once() { InitCommonFields({{"execution_time", 3}}); }
};

bool CheckSharedTargets()
{
	GroupScenarioBase Group;
	Group.AddParticipant(1);
	Group.AddParticipant(2);
	CShootmarkerObjective::Progress Score;
	int First = 2;
	int Second = 1;
	Score.AddTarget(First);
	Score.AddTarget(Second);
	auto Shoot = [&](int ClientID, int& Health) { return Score.Hit(ClientID, Group.GetClientsMask(), Health); };
	if(Group.GetObjectiveOwnerID() != -1 || Shoot(-1, First) || Shoot(3, First) || !Shoot(1, First))
		return false;
	if(!Shoot(2, First) || Shoot(2, First) || Score.m_Hits != 2 || Score.m_Destroyed != 1)
		return false;

	Group.RemoveParticipant(1);
	Group.AddParticipant(3);
	return !Shoot(1, Second) && Shoot(3, Second) && Score.m_Hits == 3 &&
		Score.m_Hits == Score.m_RequiredHits && Score.m_Destroyed == Score.m_Targets;
}

bool CheckLifecycle()
{
	Once Action;
	for(int Run = 1; Run <= 2; ++Run)
	{
		Action.OnStart();
		Action.OnActive();
		Action.OnActive();
		if(Action.IsFinished())
			return false;
		Action.OnActive();
		if(!Action.IsFinished() || Action.m_Calls != Run)
			return false;
		Action.OnEnd();
	}
	return true;
}
}

int main()
{
	if(!CheckLifecycle() || !CheckSharedTargets())
		return 1;

	BlueprintCheck Solo("universal");
	for(const auto* Invalid : {
		R"({"steps":[{"id":"a"},{"id":"a"}]})",
		R"({"steps":[{"id":"a","components":[{"type":"wait","duration":"bad"}]}]})",
		R"({"steps":[{"id":"a","components":[{"type":"dungeon_complete"}]}]})",
		R"({"steps":[{"id":"a","completion_logic":"any_of","components":[]}]})"})
	{
		if(Solo.SetupFromBlueprint(nlohmann::json::parse(Invalid)))
			return 1;
	}

	int Blocks = 0;
	int Steps = 0;
	int Components = 0;
	for(std::string Line; std::getline(std::cin, Line);)
	{
		const auto Block = nlohmann::json::parse(Line, nullptr, false);
		if(!Block.is_object() || !BlueprintCheck(Block.value("mode", "")).SetupFromBlueprint(Block))
		{
			std::cerr << "Invalid block on line " << Blocks + 1 << '\n';
			return 1;
		}
		++Blocks;
		for(const auto& Step : Block.at("steps"))
		{
			++Steps;
			if(Step.contains("components"))
				Components += static_cast<int>(Step.at("components").size());
		}
	}

	std::cout << Blocks << " blocks, " << Steps << " steps, " << Components << " components\n";
	return Blocks == 0 ? 1 : 0;
}
