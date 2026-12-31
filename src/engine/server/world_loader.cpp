#include <base/logger.h>
#include "world_loader.h"
#include "multi_worlds.h"
#include <game/server/world_resources.h>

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
	if(m_Job.valid())
		return false;
	try
	{
		m_Job = std::async(std::launch::async, Prepare, WorldID, pMap, pKernel, pStorage);
		m_WorldID = WorldID;
		m_pNodes = std::make_shared<std::optional<Db::CResultSet>>();
		m_Query = WorldDb::ListCollectingNodes(WorldID);
		m_Query.Then([pNodes = m_pNodes](Db::CResultSet&& Nodes) {
			pNodes->emplace(std::move(Nodes));
		});
		return true;
	}
	catch(const std::system_error& Error)
	{
		log_error("world", "Starting loader: %s", Error.what());
		return false;
	}
}

bool CWorldLoader::Finished() const
{
	return m_Job.valid() && m_pNodes->has_value() && m_Job.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

std::unique_ptr<CWorldResources> CWorldLoader::Take()
{
	m_WorldID = -1;
	auto pResources = m_Job.get();
	auto pNodes = std::move(m_pNodes);
	m_Query = {};
	if(!pResources || !pNodes->value().Ok())
		return nullptr;
	pResources->m_Nodes = std::move(pNodes->value());
	return pResources;
}

void CWorldLoader::Cancel()
{
	m_Query.Cancel();
	m_Query = {};
	m_pNodes.reset();
	if(m_Job.valid())
		m_Job.get();
	m_WorldID = -1;
}
