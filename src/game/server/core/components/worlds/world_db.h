#ifndef GAME_SERVER_CORE_COMPONENTS_WORLDS_WORLD_DB_H
#define GAME_SERVER_CORE_COMPONENTS_WORLDS_WORLD_DB_H

#include <engine/server/db/db_async.h>

struct GatheringNode;

namespace WorldDb
{
	bool ReadDrops(const std::string& Properties, GatheringNode& Node);
	Db::CRequest ListCollectingNodes(int WorldID);
	Db::CResultSet ListSwappers(int WorldID);
}

#endif // GAME_SERVER_COMPONENT_WORLDS_WORLD_DB_H
