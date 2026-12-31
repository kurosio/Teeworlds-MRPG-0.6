#ifndef ENGINE_SERVER_WORLD_H
#define ENGINE_SERVER_WORLD_H

#include "map_detail.h"
#include "world_state.h"
#include <engine/shared/world_detail.h>

class IGameServer;
class IKernel;

class CWorld
{
	friend class CMultiWorlds;
	CMapDetail m_Map;
	std::unique_ptr<IGameServer> m_pGameServer;
	CWorldState m_State;
	std::string m_Name;
	std::string m_Path;
	CWorldDetail m_Detail;

public:
	CWorld();
	~CWorld();
	bool Init(IKernel* pKernel, int ID, bool Reload);
	IGameServer* GameServer() const { return m_pGameServer.get(); }
	CMapDetail* MapDetail() { return &m_Map; }
	const char* GetName() const { return m_Name.c_str(); }
	const char* GetPath() const { return m_Path.c_str(); }
	CWorldDetail* GetDetail() { return &m_Detail; }
};

#endif
