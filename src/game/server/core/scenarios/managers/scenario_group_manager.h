#ifndef GAME_SERVER_CORE_TOOLS_SCENARIO_GROUP_MANAGER_H
#define GAME_SERVER_CORE_TOOLS_SCENARIO_GROUP_MANAGER_H

#include <scenarios/base/scenario_base.h>
#include <scenarios/base/scenario_base_group.h>

#include <unordered_map>
#include <limits>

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
	 * @brief Creates and starts a group scenario; ClientID may be -1 for a group that joins later.
	 * @return The new scenario id, or -1 when the blueprint is empty.
	 */
	template<typename T, typename... Args>
	int RegisterScenario(int ClientID, Args&&... args) requires std::derived_from<T, GroupScenarioBase>
	{
		const int ScenarioID = m_NextScenarioID++;
		auto pScenario = std::make_shared<T>(std::forward<Args>(args)...);
		pScenario->Bind(m_pGS, ScenarioID);

		if(ClientID != -1 && (ClientID < 0 || ClientID >= MAX_PLAYERS))
			return -1;
		if(!m_vScenarios.emplace(ScenarioID, pScenario).second)
			return -1;
		if(ClientID != -1 && !pScenario->AddParticipant(ClientID))
		{
			m_vScenarios.erase(ScenarioID);
			return -1;
		}
		pScenario->Start();
		if(!pScenario->IsRunning())
		{
			m_vScenarios.erase(ScenarioID);
			return -1;
		}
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
	bool HasParticipant(int ClientID, int ExceptScenarioID = -1) const
	{
		for(const auto& [ID, pScenario] : m_vScenarios)
			if(ID != ExceptScenarioID && pScenario && pScenario->IsParticipant(ClientID))
				return true;
		return false;
	}


	std::shared_ptr<GroupScenarioBase> GetActiveScenarioByPlayer(int ClientID) const
	{
		std::shared_ptr<GroupScenarioBase> Best;
		int BestID = std::numeric_limits<int>::max();
		for(const auto& [ID, pScenario] : m_vScenarios)
		{
			if(ID < BestID && pScenario && pScenario->IsRunning() && pScenario->IsParticipant(ClientID))
			{
				Best = pScenario;
				BestID = ID;
			}
		}
		return Best;
	}
};

#endif // GAME_SERVER_CORE_TOOLS_SCENARIO_GROUP_MANAGER_H