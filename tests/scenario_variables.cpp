#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <scenarios/base/scenario_base.h>
#include <scenarios/base/component_registry.h>
#include <scenarios/managers/scenario_player_manager.h>

class TestScenario final : public ScenarioBase
{
	int m_Kind;

public:
	explicit TestScenario(int Kind) : m_Kind(Kind) { }
	int GetSceneKind() const override { return m_Kind; }
	bool IsGroupScenario() const override { return m_Kind != SCENEKIND_UNIVERSAL; }
	using ScenarioBase::SetBlueprint;
	using ScenarioBase::GetCurrentStep;
};

class NestedScenario final : public PlayerScenarioBase
{
	CScenarioPlayerManager* m_pManager;
	bool m_StartChild;

public:
	explicit NestedScenario(CScenarioPlayerManager* pManager = nullptr, bool StartChild = false)
		: m_pManager(pManager), m_StartChild(StartChild)
	{
		SetBlueprint(nlohmann::json::parse(R"({"steps":[{"id":"only"}]})"));
	}

	int GetSceneKind() const override { return SCENEKIND_UNIVERSAL; }
	void OnScenarioStart() override
	{
		if(m_StartChild)
			assert(m_pManager->RegisterScenario<NestedScenario>(GetClientID()) != GetScenarioID());
	}
	bool OnPauseConditions() override { return false; }
	bool OnStopConditions() override
	{
		if(m_pManager)
			for(int i = 0; i < 32; ++i)
				assert(m_pManager->RegisterScenario<NestedScenario>(GetClientID()) > 0);
		return true;
	}
};

int main()
{
	{
		CScenarioPlayerManager Manager(nullptr);
		const int Parent = Manager.RegisterScenario<NestedScenario>(0, &Manager, true);
		assert(Parent > 0 && Manager.IsActive(0, Parent));
		Manager.StopAll(0);
		assert(!Manager.HasActiveScenarios(0));
	}

	for(int Count : {1, 2})
	{
		CScenarioPlayerManager Manager(nullptr);
		for(int i = 0; i < Count; ++i)
			assert(Manager.RegisterScenario<NestedScenario>(0, &Manager) > 0);
		Manager.UpdateClientScenarios(0);
		for(int ID = 1; ID <= Count * 33; ++ID)
			assert(Manager.IsActive(0, ID) == (ID > Count));
		Manager.UpdateClientScenarios(0);
		assert(!Manager.HasActiveScenarios(0));
	}

	for(int Kind : {SCENEKIND_UNIVERSAL, SCENEKIND_WORLD, SCENEKIND_DUNGEON})
	{
		TestScenario Run(Kind);
		auto& Registry = ComponentRegistry::GetInstance();
		for(const char* pType : {"message", "emote", "follow_camera", "teleport", "moving_disable", "restore_resources",
			"quest_action", "door_control", "group_set_flags", "group_set_lives", "group_set_spawn", "scenario_complete",
			"dungeon_complete", "wait", "dynamic_condition", "condition_movement", "branch_random", "use_chat_code",
			"item_condition", "shootmarkers", "pick_item_task", "defeat_mobs", "activate_point", "set_variable", "branch_variable", "random_variable"})
		{
			assert(Registry.Create(pType, {{"type", pType}, {"variable", "x"}, {"route_variable", "x"}}, &Run));
		}

		for(const char* pLogic : {"all_of", "any_of", "sequential"})
		{
			for(int Choice = 0; Choice < 3; ++Choice)
			{
				auto Data = nlohmann::json::parse(R"({"steps":[
					{"id":"check","delay":100,"components":[
						{"type":"branch_random","true_step_id":"yes","false_step_id":"no","execution_time":100},
						{"type":"dynamic_condition","condition_type":"players_count","value":0,"pass_step_id":"wrong"}]},
					{"id":"wrong"},{"id":"yes"},{"id":"no"}]})");
				Data["steps"][0]["completion_logic"] = pLogic;
				auto& Branch = Data["steps"][0]["components"][0];
				if(Choice == 2)
					Branch = {{"type","branch_variable"}, {"route_variable","score"}, {"equal_step_id","yes"}};
				else
					Branch["chance_percent"] = Choice * 100;
				Run.SetBlueprint(Data);
				Run.Start();
				Run.Tick();
				assert(Run.GetCurrentStep()->GetID() == (Choice ? "yes" : "no"));
				Run.Stop();
			}
		}

		for(const bool Passed : {false, true})
		{
			for(int Links = 0; Links < 4; ++Links)
			{
				auto Data = nlohmann::json::parse(R"({"steps":[
					{"id":"check","completion_logic":"sequential","components":[
						{"type":"dynamic_condition","condition_type":"players_count","compare":"=="},
						{"type":"set_variable","variable":"continued","value":1}]},
					{"id":"normal"},{"id":"yes"},{"id":"no"}]})");
				auto& Gate = Data["steps"][0]["components"][0];
				Gate["value"] = Passed ? 0 : 1;
				if(Links & 1)
					Gate["pass_step_id"] = "yes";
				if(Links & 2)
					Gate["fail_step_id"] = "no";
				Run.SetBlueprint(Data);
				Run.Start();
				Run.Tick();
				const bool Jump = Links & (Passed ? 1 : 2);
				assert(Run.GetCurrentStep()->GetID() == (Jump ? (Passed ? "yes" : "no") : "check"));
				assert(Run.GetVariable("continued") == int(!Jump && Passed));
				if(!Jump)
				{
					Run.Tick();
					assert(Run.GetCurrentStep()->GetID() == (Passed ? "normal" : "check"));
				}
				Run.Stop();
			}
		}

		Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[
			{"id":"roll","components":[{"type":"random_variable","variable":"die","minimum":1,"maximum":6,"next_step_id":"roll"}]}
		]})"));
		Run.Start();
		for(int i = 0; i < 100; ++i)
		{
			assert(Run.GetVariable("die") >= 1 && Run.GetVariable("die") <= 6);
			Run.Tick();
		}
		Run.Stop();

		Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[
			{"id":"loop","components":[{"type":"set_variable","variable":"n","operation":"add","value":1,
				"route_variable":"n","route_value":3,"less_step_id":"loop","equal_step_id":"copy","greater_step_id":"::end"}]},
			{"id":"wrong"},
			{"id":"copy","completion_logic":"sequential","components":[
				{"type":"set_variable","variable":"limit","source_variable":"n"},
				{"type":"set_variable","variable":"n","operation":"add","value":2147483647},
				{"type":"branch_variable","route_variable":"n","route_source":"limit","greater_step_id":"last"}]},
			{"id":"wrong2"},
			{"id":"last","components":[{"type":"group_set_lives","value":2,"execution_time_variable":"limit"}]}
		]})"));
		Run.Start();
		assert(Run.GetVariable("n") == 1);
		TestScenario Other(Kind);
		assert(Other.GetVariable("n") == 0);
		Run.Tick();
		Run.Tick();
		assert(Run.GetVariable("n") == 3);
		Run.Tick();
		assert(Run.GetCurrentStep()->GetID() == "copy");
		Run.Tick();
		Run.Tick();
		Run.Tick();
		assert(Run.GetCurrentStep()->GetID() == "last");
		assert(Run.GetLives() == 2 && Run.GetVariable("n") == INT32_MAX);
		assert(Run.ExpandVariables("${limit}/${n}") == "3/2147483647");
		Run.Tick();
		Run.Tick();
		assert(Run.IsRunning());
		Run.Tick();
		assert(!Run.IsRunning());
		Run.Start();
		assert(Run.GetVariable("n") == 1 && Run.GetVariable("limit") == 0);
		Run.Stop();

		Run.SetBlueprint(nlohmann::json::parse(R"({"steps":[
			{"id":"first","components":[
				{"type":"set_variable","variable":"x","value":-2147483648},
				{"type":"set_variable","variable":"x","operation":"sub","value":1},
				{"type":"set_variable","variable":"high","operation":"max","value":8},
				{"type":"set_variable","variable":"low","operation":"min","value":-2},
				{"type":"branch_variable","route_variable":"high","route_value":3,"next_step_id":"done","less_step_id":"wrong"}]},
			{"id":"wrong"},
			{"id":"done","components":[{"type":"dungeon_complete"}]}
		]})"));
		Run.Start();
		assert(Run.GetVariable("x") == INT32_MIN);
		assert(Run.GetVariable("high") == 8 && Run.GetVariable("low") == -2);
		Run.Tick();
		assert(Run.GetCurrentStep()->GetID() == "done");
		Run.Tick();
		assert(!Run.IsRunning());
	}
}
