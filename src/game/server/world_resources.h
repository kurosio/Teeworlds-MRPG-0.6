#ifndef GAME_SERVER_WORLD_RESOURCES_H
#define GAME_SERVER_WORLD_RESOURCES_H

#include <game/collision.h>
#include <memory>
#include "core/components/worlds/world_db.h"

class CPathFinder;

class CWorldResources
{
public:
	CWorldResources();
	~CWorldResources();
	bool Prepare(class IKernel* pKernel, int WorldID);

	Db::CResultSet m_Nodes;
	CCollision m_Collision;
	std::unique_ptr<CPathFinder> m_pPathFinder;
};

#endif
