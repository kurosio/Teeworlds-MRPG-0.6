#include "world.h"
#include <engine/map.h>
#include <engine/server.h>

CWorld::CWorld() : m_Map(this) {}
CWorld::~CWorld() = default;

bool CWorld::Init(IKernel* pKernel, int ID, bool Reload)
{
	m_pGameServer.reset(CreateGameServer());
	if(Reload)
		return pKernel->ReregisterInterface(GameServer(), ID);

	auto* pMap = m_Map.GetMap();
	return pKernel->RegisterInterface(pMap, false, ID) &&
		pKernel->RegisterInterface(static_cast<IMap*>(pMap), false, ID) &&
		pKernel->RegisterInterface(GameServer(), false, ID);
}
