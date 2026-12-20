#include "scenario_doors.h"

#include <game/server/gamecontext.h>

bool ScenarioDoors::Create(CGameWorld* pGameWorld, const std::string& Key, vec2 Position, int64_t ClientMask)
{
	if(!pGameWorld || Key.empty())
		return false;

	// the entity registers itself in the world, so the unique_ptr that owns it creates it;
	// a replaced door is destroyed here and clears its collision tiles
	m_DoorsByKey.insert_or_assign(Key, std::make_unique<CEntityScenarioDoor>(pGameWorld, Position, ClientMask));
	m_ClientMask = ClientMask;
	return true;
}

bool ScenarioDoors::Remove(std::string_view Key)
{
	// find + erase(item) keeps the heterogeneous lookup (map::erase(string_view) is C++23)
	const auto It = m_DoorsByKey.find(Key);
	if(It == m_DoorsByKey.end())
		return false;

	m_DoorsByKey.erase(It);
	return true;
}

bool ScenarioDoors::Has(std::string_view Key) const
{
	return m_DoorsByKey.contains(Key);
}

void ScenarioDoors::Clear()
{
	// the destructor of every door removes its collision tiles
	m_DoorsByKey.clear();
}

void ScenarioDoors::SetClientMask(int64_t ClientMask)
{
	if(m_ClientMask == ClientMask)
		return;

	m_ClientMask = ClientMask;
	for(auto& [Key, pDoor] : m_DoorsByKey)
	{
		if(pDoor)
			pDoor->SetClientMask(ClientMask);
	}
}
