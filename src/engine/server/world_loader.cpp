#include <base/logger.h>
#include "world_loader.h"
#include "map_detail.h"
#include <game/server/core/components/worlds/world_db.h>
#include <game/server/world_resources.h>

CWorldLoader::CWorldLoader() = default;
CWorldLoader::~CWorldLoader() = default;

std::unique_ptr<CWorldResources> CWorldLoader::Prepare(int WorldID, CMapDetail* pMap, IKernel* pKernel, IStorageEngine* pStorage)
{
	try
	{
		auto pResources = std::make_unique<CWorldResources>();
		if(pMap->Load(pStorage) && pResources->Prepare(pKernel, WorldID))
			return pResources;
	}
	catch(const std::exception& Error)
	{
		log_error("world", "Preparing world %d: %s", WorldID, Error.what());
	}
	return nullptr;
}

bool CWorldLoader::Start(int WorldID, CMapDetail* pMap, IKernel* pKernel, IStorageEngine* pStorage)
{
	if(m_WorldID >= 0)
		return false;

	try
	{
		auto pNodes = std::make_shared<std::optional<Db::CResultSet>>();
		m_Query = WorldDb::ListCollectingNodes(WorldID);
		if(!m_Query)
			return false;
		m_Query.Then([pNodes](Db::CResultSet&& Nodes) {
			pNodes->emplace(std::move(Nodes));
		});

		// Launch last so a failed submission cannot leave a worker using the map.
		m_Job = std::async(std::launch::async, Prepare, WorldID, pMap, pKernel, pStorage);
		m_pNodes = std::move(pNodes);
		m_WorldID = WorldID;
		return true;
	}
	catch(const std::exception& Error)
	{
		Cancel();
		log_error("world", "Starting loader for world %d: %s", WorldID, Error.what());
		return false;
	}
}

std::optional<CWorldLoader::CResult> CWorldLoader::TryFinish(bool Requested)
{
	if(m_WorldID < 0)
		return std::nullopt;

	if(m_Job.valid())
	{
		if(m_Job.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
			return std::nullopt;
		m_pPrepared = m_Job.get();
	}

	CResult Result{m_WorldID, nullptr};
	if(Requested && m_pPrepared)
	{
		if(!m_pNodes->has_value())
			return std::nullopt;
		if(m_pNodes->value().Ok())
		{
			m_pPrepared->m_Nodes = std::move(m_pNodes->value());
			Result.m_pResources = std::move(m_pPrepared);
		}
	}

	Cancel();
	return Result;
}

void CWorldLoader::Cancel()
{
	m_Query.Cancel();
	m_Query = {};
	m_pNodes.reset();
	m_pPrepared.reset();
	if(m_Job.valid())
	{
		m_Job.wait();
		m_Job = {};
	}
	m_WorldID = -1;
}
