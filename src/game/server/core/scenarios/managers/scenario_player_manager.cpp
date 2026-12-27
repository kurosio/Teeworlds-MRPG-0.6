#include "scenario_player_manager.h"

bool CScenarioPlayerManager::HandleCutsceneCommand(int ClientID, bool Skip, bool Support)
{
	const auto It = m_ClientScenarios.find(ClientID);
	if(It == m_ClientScenarios.end())
		return false;
	for(const int ID : It->second)
		if(auto* pScenario = GetScenario(ClientID, ID); pScenario && pScenario->HandleCutsceneCommand(ClientID, Skip, Support))
			return true;
	return false;
}

void CScenarioPlayerManager::UpdateClientScenarios(int ClientID)
{
	auto clientIt = m_ClientScenarios.find(ClientID);
	if(clientIt == m_ClientScenarios.end())
		return;

	// An item or quest callback can register scenarios and rehash both maps during Tick().
	const auto Update = [this, ClientID](int ScenarioID)
	{
		auto* pScenario = GetScenario(ClientID, ScenarioID);
		if(pScenario)
		{
			pScenario->Tick();
			if(pScenario->IsRunning())
				return;
			m_vScenarios.erase({ ClientID, ScenarioID });
		}

		auto Client = m_ClientScenarios.find(ClientID);
		if(Client != m_ClientScenarios.end())
		{
			Client->second.erase(ScenarioID);
			if(Client->second.empty())
				m_ClientScenarios.erase(Client);
		}
	};

	const auto& IDs = clientIt->second;
	if(IDs.size() == 1)
		Update(*IDs.begin());
	else
	{
		const std::vector<int> Snapshot(IDs.begin(), IDs.end());
		for(int ScenarioID : Snapshot)
			Update(ScenarioID);
	}
}

void CScenarioPlayerManager::StopAll(int ClientID)
{
	auto clientIt = m_ClientScenarios.find(ClientID);
	if(clientIt == m_ClientScenarios.end())
		return;

	std::vector<int> scenarioIDsToRemove(clientIt->second.begin(), clientIt->second.end());
	for(int scenarioID : scenarioIDsToRemove)
		RemoveScenarioInternal(ClientID, scenarioID);
}

bool CScenarioPlayerManager::IsActive(int ClientID, int ScenarioID) const noexcept
{
	auto it = m_vScenarios.find({ ClientID, ScenarioID });
	return it != m_vScenarios.end() && it->second && it->second->IsRunning();
}

bool CScenarioPlayerManager::HasActiveScenarios(int ClientID) const noexcept
{
	auto it = m_ClientScenarios.find(ClientID);
	return it != m_ClientScenarios.end() && !it->second.empty();
}

ScenarioBase* CScenarioPlayerManager::GetActiveScenarioByPlayer(int ClientID) const
{
	const auto ClientIt = m_ClientScenarios.find(ClientID);
	if(ClientIt == m_ClientScenarios.end())
		return nullptr;

	for(const int ScenarioID : ClientIt->second)
	{
		const auto ScenarioIt = m_vScenarios.find({ ClientID, ScenarioID });
		if(ScenarioIt != m_vScenarios.end() && ScenarioIt->second && ScenarioIt->second->IsRunning())
			return ScenarioIt->second.get();
	}

	return nullptr;
}

bool CScenarioPlayerManager::RemoveScenarioInternal(int ClientID, int ScenarioID)
{
	const ScenarioKey key = { ClientID, ScenarioID };
	auto scenarioIt = m_vScenarios.find(key);
	if(scenarioIt == m_vScenarios.end())
		return false;

	if(scenarioIt->second && scenarioIt->second->IsRunning())
		scenarioIt->second->Stop();
	m_vScenarios.erase(scenarioIt);

	auto clientIt = m_ClientScenarios.find(ClientID);
	if(clientIt != m_ClientScenarios.end())
	{
		auto& scenarioIDs = clientIt->second;
		scenarioIDs.erase(ScenarioID);
		if(scenarioIDs.empty())
			m_ClientScenarios.erase(clientIt);
		return true;
	}
	return false;
}