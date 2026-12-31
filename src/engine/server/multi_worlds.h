#ifndef ENGINE_SERVER_MULTI_WORLDS_H
#define ENGINE_SERVER_MULTI_WORLDS_H
#include "world.h"
#include "world_loader.h"
#include <bitset>

class CMultiWorlds
{
	CWorldLoader m_Loader;
	int m_Count {};
	int m_NextWorldID {};
	std::unique_ptr<CWorld> m_apWorlds[ENGINE_MAX_WORLDS] {};

public:
	bool LoadNow(int ID, IKernel* pKernel, IStorageEngine* pStorage);
	void Update(IKernel* pKernel, IStorageEngine* pStorage, const std::bitset<ENGINE_MAX_WORLDS>& Occupied);
	EWorldStatus Request(int ID) { return IsValid(ID) ? m_apWorlds[ID]->m_State.Request() : EWorldStatus::Failed; }
	bool Active(int ID) const { return IsValid(ID) && m_apWorlds[ID]->m_State.Active(); }

	~CMultiWorlds()
	{
		Clear();
	}

	void StopLoading() { m_Loader.Cancel(); }
	bool LoadFromDB(IKernel* pKernel, IStorageEngine* pStorage);

	CWorld* GetWorld(int WorldID) const
	{
		return IsValid(WorldID) ? m_apWorlds[WorldID].get() : nullptr;
	}

	bool IsValid(int WorldID) const
	{
		return WorldID >= 0 && WorldID < m_Count
			&& m_apWorlds[WorldID] && m_apWorlds[WorldID]->m_pGameServer;
	}

	int Size() const
	{
		return m_Count;
	}

private:
	void FinishLoading(bool Requested);
	bool Activate(int ID, std::unique_ptr<CWorldResources> pResources);
	void Clear();
};


#endif
