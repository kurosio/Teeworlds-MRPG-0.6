#include "scenario_player_manager.h"

void CScenarioPlayerManager::UpdateClientScenarios(int ClientID)
{
	auto clientIt = m_ClientScenarios.find(ClientID);
	if(clientIt == m_ClientScenarios.end())
		return;

	// An item or quest callback can register scenarios and rehash both maps during Tick().
	const auto Update = [this, ClientID](int ScenarioID)
	{
		auto ScenarioIt = m_vScenarios.find({ ClientID, ScenarioID });
		if(ScenarioIt != m_vScenarios.end() && ScenarioIt->second)
		{
			// A callback may StopAll during Tick; retain the run until Tick returns.
			auto pScenario = ScenarioIt->second;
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

	// Copy the ID before Tick: even the single-run path can register children and rehash.
	if(clientIt->second.size() == 1)
	{
		const int ScenarioID = *clientIt->second.begin();
		Update(ScenarioID);
	}
	else
	{
		const std::vector<int> Snapshot(clientIt->second.begin(), clientIt->second.end());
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

	// Detach before Stop: OnEnd/OnScenarioEnd may register a child (rehashing the
	// map) or call StopAll recursively. Keep the run alive until its hooks return.
	auto pScenario = std::move(scenarioIt->second);
	m_vScenarios.erase(scenarioIt);
	auto clientIt = m_ClientScenarios.find(ClientID);
	if(clientIt != m_ClientScenarios.end())
	{
		clientIt->second.erase(ScenarioID);
		if(clientIt->second.empty())
			m_ClientScenarios.erase(clientIt);
	}
	if(pScenario && pScenario->IsRunning())
		pScenario->Stop();
	return true;
}