#include <base/logger.h>
#include "multi_worlds.h"

#include <engine/map.h>
#include <game/server/core/components/worlds/world_db.h>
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
	m_NextWorldID = 0;
}

bool CMultiWorlds::Activate(int ID, std::unique_ptr<CWorldResources> pResources)
{
	auto* pWorld = GetWorld(ID);
	if(pResources)
	{
		pWorld->MapDetail()->SetDownloadUrl(g_Config.m_SvMapsBaseUrl);
		try
		{
			pWorld->GameServer()->ActivateWorld(std::move(pResources));
			pWorld->m_State.Complete(true);
			return true;
		}
		catch(const std::exception& Error)
		{
			log_error("world", "Activating world %d: %s", ID, Error.what());
			pWorld->GameServer()->DeactivateWorld();
		}
	}
	else
		log_error("world", "Could not prepare world %d (%s)", ID, pWorld->GetPath());

	pWorld->MapDetail()->Unload();
	pWorld->m_State.Complete(false);
	return false;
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

void CMultiWorlds::FinishLoading(bool Requested)
{
	auto Result = m_Loader.TryFinish(Requested);
	if(!Result)
		return;

	if(Requested)
		Activate(Result->m_WorldID, std::move(Result->m_pResources));
	else
		GetWorld(Result->m_WorldID)->MapDetail()->Unload();
}

void CMultiWorlds::Update(IKernel* pKernel, IStorageEngine* pStorage, const std::bitset<ENGINE_MAX_WORLDS>& Occupied)
{
	// Live clients renew demand each tick. Rotate priority so repeated requests
	// for low IDs cannot starve the rest of the catalog.
	int Next = -1;
	bool StillRequested = false;
	for(int Offset = 0; Offset < Size(); ++Offset)
	{
		const int ID = (m_NextWorldID + Offset) % Size();
		auto* pWorld = GetWorld(ID);
		const bool Pinned = ID == INITIALIZER_WORLD_ID || ID == BASE_GAME_WORLD_ID;
		switch(pWorld->m_State.EndTick(Pinned, Occupied[ID]))
		{
		case CWorldState::EAction::Prepare:
			if(ID == m_Loader.WorldID())
				StillRequested = true;
			else if(Next < 0)
				Next = ID;
			break;
		case CWorldState::EAction::Release:
			pWorld->GameServer()->DeactivateWorld();
			pWorld->MapDetail()->Unload();
			dbg_msg("world", "Unloaded world %d", ID);
			break;
		case CWorldState::EAction::None:
			break;
		}
	}

	// Only one worker may write to the prepared map cache at a time.
	FinishLoading(StillRequested);
	if(Next < 0 || m_Loader.WorldID() >= 0)
		return;

	m_NextWorldID = Next + 1;
	auto* pWorld = GetWorld(Next);
	if(!m_Loader.Start(Next, pWorld->MapDetail(), pKernel, pStorage))
		pWorld->m_State.Complete(false);
}
