#ifndef ENGINE_SERVER_WORLD_LOADER_H
#define ENGINE_SERVER_WORLD_LOADER_H

#include "db/db_async.h"
#include <future>
#include <memory>
#include <optional>

class CMapDetail;
class CWorldResources;
class IKernel;
class IStorageEngine;

class CWorldLoader
{
	std::future<std::unique_ptr<CWorldResources>> m_Job;
	std::unique_ptr<CWorldResources> m_pPrepared;
	int m_WorldID = -1;
	Db::CRequest m_Query;
	std::shared_ptr<std::optional<Db::CResultSet>> m_pNodes;

public:
	CWorldLoader();
	~CWorldLoader();

	struct CResult
	{
		int m_WorldID;
		std::unique_ptr<CWorldResources> m_pResources;
	};

	int WorldID() const { return m_WorldID; }
	std::optional<CResult> TryFinish(bool Requested);
	void Cancel();
	bool Start(int WorldID, CMapDetail* pMap, IKernel* pKernel, IStorageEngine* pStorage);
	static std::unique_ptr<CWorldResources> Prepare(int WorldID, CMapDetail* pMap, IKernel* pKernel, IStorageEngine* pStorage);
};

#endif
