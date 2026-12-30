#ifndef GAME_SERVER_CORE_TOOLS_SCENARIO_GROUP_MANAGER_H
#define GAME_SERVER_CORE_TOOLS_SCENARIO_GROUP_MANAGER_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/base/scenario_base_group.h>

#include <unordered_map>
#include <vector>

class CGS;

class CScenarioGroupManager
{
private:
	using ScenarioMap = std::unordered_map<int, std::shared_ptr<GroupScenarioBase>>;

	CGS* m_pGS {};
	int m_NextScenarioID = 1;
	ScenarioMap m_vScenarios {};

public:
	explicit CScenarioGroupManager(CGS* pGS) : m_pGS(pGS) { };
	~CScenarioGroupManager() = default;

	/**
	 * @brief Creates and starts a group scenario. The group joins before the start, so formulas of
	 * the first step already see its size and levels.
	 * @return The new scenario id, or -1 when the blueprint is empty or invalid.
	 */
	template<typename T, typename... Args>
	int RegisterScenario(const std::vector<int>& vClientIDs, Args&&... args) requires std::derived_from<T, GroupScenarioBase>
	{
		// OnScenarioStart may register another group run before this one is inserted.
		const int ScenarioID = m_NextScenarioID++;
		auto pScenario = std::make_shared<T>(std::forward<Args>(args)...);
		pScenario->Bind(m_pGS, ScenarioID);

		for(const int ClientID : vClientIDs)
			pScenario->AddParticipant(ClientID);

		pScenario->Start();
		if(!pScenario->IsRunning())
			return -1;

		auto [it, inserted] = m_vScenarios.emplace(ScenarioID, pScenario);
		if(!inserted)
			return -1;

		return ScenarioID;
	}

	void UpdateScenarios();
	void RemoveClient(int ClientID);
	void StopScenario(int ScenarioID);

	template<typename T = GroupScenarioBase>
	std::shared_ptr<T> GetScenario(int ScenarioID) requires std::derived_from<T, GroupScenarioBase>
	{
		auto it = m_vScenarios.find(ScenarioID);
		if(it != m_vScenarios.end())
			return std::dynamic_pointer_cast<T>(it->second);
		return nullptr;
	}

	bool IsActive(int ScenarioID) const;

	std::shared_ptr<GroupScenarioBase> GetActiveScenarioByPlayer(int ClientID) const
	{
		for(const auto& [id, pScenario] : m_vScenarios)
		{
			if(pScenario && pScenario->IsRunning() && pScenario->GetParticipants().contains(ClientID))
				return pScenario;
		}

		return nullptr;
	}
};

#endif // GAME_SERVER_CORE_TOOLS_SCENARIO_GROUP_MANAGER_H