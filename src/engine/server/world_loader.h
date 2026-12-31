#ifndef ENGINE_SERVER_WORLD_LOADER_H
#define ENGINE_SERVER_WORLD_LOADER_H

#include <game/server/world_resources.h>
#include "db/db_async.h"
#include <optional>
#include <future>
#include <memory>

class CWorldResources;
class CMapDetail;
class IKernel;
class IStorageEngine;

class CWorldLoader
{
	std::future<std::unique_ptr<CWorldResources>> m_Job;
	int m_WorldID = -1;
	Db::CRequest m_Query;
	std::shared_ptr<std::optional<Db::CResultSet>> m_pNodes;

public:
	int WorldID() const { return m_WorldID; }
	bool Finished() const;
	void Cancel();
	bool Start(int WorldID, CMapDetail* pMap, IKernel* pKernel, IStorageEngine* pStorage);
	std::unique_ptr<CWorldResources> Take();
	static std::unique_ptr<CWorldResources> Prepare(int WorldID, CMapDetail* pMap, IKernel* pKernel, IStorageEngine* pStorage);
};

#endif
