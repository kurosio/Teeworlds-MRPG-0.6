#include "scenario_group_manager.h"

void CScenarioGroupManager::UpdateScenarios()
{
	// Callbacks during Tick can register another run and rehash the map. Keep each
	// visited run alive and do not tick newly registered runs until the next update.
	const auto Update = [this](int ID)
	{
		auto It = m_vScenarios.find(ID);
		if(It == m_vScenarios.end())
			return;
		auto pScenario = It->second;
		if(pScenario)
			pScenario->Tick();
		if(!pScenario || !pScenario->IsRunning())
			m_vScenarios.erase(ID);
	};
	if(m_vScenarios.size() == 1)
	{
		const int ID = m_vScenarios.begin()->first;
		Update(ID);
	}
	else
	{
		std::vector<int> IDs;
		IDs.reserve(m_vScenarios.size());
		for(const auto& [ID, pScenario] : m_vScenarios)
			IDs.push_back(ID);
		for(int ID : IDs)
			Update(ID);
	}
}

void CScenarioGroupManager::RemoveClient(int ClientID)
{
	for(auto& [id, pScenario] : m_vScenarios)
	{
		if(pScenario)
			pScenario->RemoveParticipant(ClientID);
	}
}

void CScenarioGroupManager::StopScenario(int ScenarioID)
{
	auto it = m_vScenarios.find(ScenarioID);
	if(it == m_vScenarios.end() || !it->second)
		return;

	it->second->Stop();
}

bool CScenarioGroupManager::IsActive(int ScenarioID) const
{
	auto it = m_vScenarios.find(ScenarioID);
	return (it != m_vScenarios.end() && it->second && it->second->IsRunning());
}