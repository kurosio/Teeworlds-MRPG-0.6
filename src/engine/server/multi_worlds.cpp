#include <base/logger.h>
#include "multi_worlds.h"

#include <engine/map.h>
#include <game/server/world_resources.h>
#include <engine/server.h>
#include <engine/storage.h>

#include <components/tunes/tune_zone_manager.h>

bool CMultiWorlds::LoadFromDB(IKernel* pKernel, IStorageEngine* pStorage)
{
	Clear();
	CTuneZoneManager::GetInstance().LoadSoundsFromDirectory("server_data/sounds", pStorage);

	auto Worlds = Db::Query(Db::KindOfTable("tw_worlds"), "SELECT * FROM tw_worlds ORDER BY ID").Result();
	while(Worlds.Next())
	{
		const int WorldID = Worlds.GetInt("ID");
		if(WorldID != m_Count || WorldID >= ENGINE_MAX_WORLDS)
		{
			log_error("world", "Expected consecutive world ID %d, received %d", m_Count, WorldID);
			return false;
		}

		if (g_Config.m_SvDevInitDefaultWorld && WorldID > BASE_GAME_WORLD_ID)
			break;

		std::string Name = Worlds.GetString("Name");
		std::string Path = Worlds.GetString("Path");
		std::string Type = Worlds.GetString("Type");
		const auto FlagsSet = DBSet(Worlds.GetString("Flags"));
		const int RespawnWorldID = Worlds.GetInt("RespawnWorldID");
		const int JailWorldID = Worlds.GetInt("JailWorldID");
		const int RequiredLevel = Worlds.GetInt("RequiredLevel");

		auto& pWorld = m_apWorlds[WorldID];
		const bool Reload = pWorld != nullptr;
		if(!pWorld)
			pWorld = std::make_unique<CWorld>();
		pWorld->m_Name = std::move(Name);
		pWorld->m_Path = std::move(Path);
		pWorld->m_Detail = CWorldDetail(Type, FlagsSet, RespawnWorldID, JailWorldID, RequiredLevel);
		if(!pWorld->Init(pKernel, WorldID, Reload))
			return false;
		++m_Count;
	}

	return m_Count > BASE_GAME_WORLD_ID;
}

void CMultiWorlds::Clear()
{
	m_Loader.Cancel();
	for(int i = m_Count - 1; i >= 0; --i)
	{
		if(Active(i))
			GetWorld(i)->GameServer()->DeactivateWorld();
	}
	for(int i = m_Count - 1; i >= 0; --i)
	{
		m_apWorlds[i]->m_pGameServer.reset();
		m_apWorlds[i]->MapDetail()->Unload();
		m_apWorlds[i]->m_State = {};
	}

	m_Count = 0;
}

bool CMultiWorlds::Activate(int ID, std::unique_ptr<CWorldResources> pResources)
{
	auto* pWorld = GetWorld(ID);
	if(!pResources)
	{
		log_error("world", "Could not load %s", pWorld->GetPath());
		pWorld->MapDetail()->Unload();
		pWorld->m_State.Complete(false);
		return false;
	}
	pWorld->MapDetail()->SetDownloadUrl(g_Config.m_SvMapsBaseUrl);
	pWorld->GameServer()->ActivateWorld(std::move(pResources));
	pWorld->m_State.Complete(true);
	return true;
}

bool CMultiWorlds::LoadNow(int ID, IKernel* pKernel, IStorageEngine* pStorage)
{
	if(!IsValid(ID) || Active(ID))
		return Active(ID);
	auto pResources = CWorldLoader::Prepare(ID, GetWorld(ID)->MapDetail(), pKernel, pStorage);
	if(pResources)
	{
		pResources->m_Nodes = WorldDb::ListCollectingNodes(ID).Result();
		if(!pResources->m_Nodes.Ok())
			pResources.reset();
	}
	return Activate(ID, std::move(pResources));
}

void CMultiWorlds::Update(IKernel* pKernel, IStorageEngine* pStorage, const std::bitset<ENGINE_MAX_WORLDS>& Occupied)
{
	// A single worker serializes writes to the prepared map cache. Requests are
	// renewed by live players each tick, never by a captured client pointer.
	for(int ID = 0; ID < Size(); ++ID)
	{
		auto* pWorld = GetWorld(ID);
		auto& State = pWorld->m_State;
		const bool Requested = State.Requested();
		if(State.EndTick(ID == INITIALIZER_WORLD_ID || ID == BASE_GAME_WORLD_ID, Occupied[ID]))
		{
			pWorld->GameServer()->DeactivateWorld();
			pWorld->MapDetail()->Unload();
			dbg_msg("world", "Unloaded world %d", ID);
		}
		if(m_Loader.WorldID() == ID && m_Loader.Finished())
		{
			auto pResources = m_Loader.Take();
			if(Requested)
				Activate(ID, std::move(pResources));
			else
			{
				pResources.reset();
				pWorld->MapDetail()->Unload();
			}
		}
		else if(Requested && !State.Active() && m_Loader.WorldID() < 0)
		{
			if(!m_Loader.Start(ID, pWorld->MapDetail(), pKernel, pStorage))
				State.Complete(false);
		}
	}
}
